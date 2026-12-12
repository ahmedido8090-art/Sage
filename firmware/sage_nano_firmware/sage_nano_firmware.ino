/*
  SAGE band firmware - Arduino Nano (ATmega328P) + HC-05 + MPU6050 + MAX30100
  ---------------------------------------------------------------------------
  Wiring (verified by I2C scan / pin probe):
    MPU6050   0x68  SDA=A4 SCL=A5
    MAX30100  0x57  SDA=A4 SCL=A5
    HC-05     Arduino D10 <- module TXD,  Arduino D11 -> module RXD (SoftwareSerial, 9600, verified)

  Output line (USB 115200 and Bluetooth, 5 Hz), parsed by bluetooth_service.dart:
    HR:72,AX:123,AY:-45,AZ:8192,GX:3,GY:-2,GZ:0,ST:1234,SP:98
    HR  beats/min (0 = no finger / no valid reading yet)
    AX..AZ accelerometer, 8192 LSB = 1 g (scale-calibrated)
    GX..GZ gyro, bias removed, 65.5 LSB = 1 deg/s
    ST  step count   SP  SpO2 % (0 = none)   (the app ignores keys it doesn't know)

  Commands (USB serial or over Bluetooth, single char):
    C  recalibrate IMU (keep the band still for ~3 s)
    R  reset step counter
    D  toggle debug lines (raw IR/RED, finger, LED currents)
*/
#include <Wire.h>
#include <EEPROM.h>
#include <SoftwareSerial.h>

// ------------------------------- config -----------------------------------
#define BT_RX_PIN 10          // Arduino receives here  (module TXD)  -- verified by BLE sweep test
#define BT_TX_PIN 11          // Arduino transmits here (module RXD)  -- verified, 9600 baud
#define BT_BAUD   9600        // HC-05 default data baud
#define USB_BAUD  115200
#define OUTPUT_PERIOD_MS 200

#define MPU_ADDR 0x68
#define HRM_ADDR 0x57

SoftwareSerial bt(BT_RX_PIN, BT_TX_PIN);

// =============================== MPU6050 ===================================
// +-4 g (8192 LSB/g), +-500 deg/s (65.5 LSB/dps), DLPF 44 Hz, 50 Hz output
static int16_t gBias[3] = {0, 0, 0};
static float   aScale   = 1.0f;       // normalises |gravity| to exactly 8192
static int16_t ax, ay, az, gx, gy, gz;

static bool wr8(uint8_t addr, uint8_t reg, uint8_t v) {
  Wire.beginTransmission(addr); Wire.write(reg); Wire.write(v);
  return Wire.endTransmission() == 0;
}
static uint8_t rd8(uint8_t addr, uint8_t reg) {
  Wire.beginTransmission(addr); Wire.write(reg); Wire.endTransmission(false);
  Wire.requestFrom(addr, (uint8_t)1);
  return Wire.available() ? Wire.read() : 0xFF;
}

static bool mpuInit() {
  if (!wr8(MPU_ADDR, 0x6B, 0x80)) return false;   // reset
  delay(100);
  wr8(MPU_ADDR, 0x6B, 0x01);                      // wake, PLL gyro X
  wr8(MPU_ADDR, 0x1A, 0x03);                      // DLPF 44 Hz
  wr8(MPU_ADDR, 0x19, 19);                        // 1 kHz/(1+19) = 50 Hz
  wr8(MPU_ADDR, 0x1B, 0x08);                      // gyro +-500 dps
  wr8(MPU_ADDR, 0x1C, 0x08);                      // accel +-4 g
  wr8(MPU_ADDR, 0x1D, 0x03);                      // accel DLPF 44 Hz (only exists on MPU6500 clones; harmless on 6050)
  delay(50);
  return true;
}

static bool mpuReadRaw(int16_t* a, int16_t* g) {
  Wire.beginTransmission(MPU_ADDR); Wire.write(0x3B);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom((uint8_t)MPU_ADDR, (uint8_t)14) != 14) return false;
  for (int i = 0; i < 3; i++) { uint8_t h = Wire.read(), l = Wire.read(); a[i] = (int16_t)((h << 8) | l); }
  Wire.read(); Wire.read();                       // temperature
  for (int i = 0; i < 3; i++) { uint8_t h = Wire.read(), l = Wire.read(); g[i] = (int16_t)((h << 8) | l); }
  return true;
}

// ---- EEPROM persistence of IMU calibration ----
struct Calib { uint16_t magic; int16_t gb[3]; float scale; uint8_t crc; };
static uint8_t crc8(const uint8_t* d, uint8_t n) { uint8_t c = 0x5A; while (n--) { c ^= *d++; for (uint8_t i = 0; i < 8; i++) c = (c & 0x80) ? (c << 1) ^ 0x07 : (c << 1); } return c; }
static void saveCalib() { Calib c = {0x5A6E, {gBias[0], gBias[1], gBias[2]}, aScale, 0}; c.crc = crc8((uint8_t*)&c, sizeof(c) - 1); EEPROM.put(0, c); }
static bool loadCalib() {
  Calib c; EEPROM.get(0, c);
  if (c.magic != 0x5A6E || c.crc != crc8((uint8_t*)&c, sizeof(c) - 1)) return false;
  if (!(c.scale > 0.8f && c.scale < 1.25f)) return false;
  for (int i = 0; i < 3; i++) gBias[i] = c.gb[i];
  aScale = c.scale; return true;
}

// Average ~3 s of data; accept only if the band was really still. Returns true on success.
static bool calibrateImu(bool verbose) {
  const int N = 150;                     // 150 samples @ 50 Hz = 3 s
  long sg[3] = {0, 0, 0}; double sa2 = 0; long sa[3] = {0, 0, 0};
  int32_t gmin[3] = {32767, 32767, 32767}, gmax[3] = { -32768, -32768, -32768};
  int n = 0; unsigned long t = micros();
  while (n < N) {
    if ((long)(micros() - t) < 20000) continue;
    t += 20000;
    int16_t a[3], g[3];
    if (!mpuReadRaw(a, g)) continue;
    for (int i = 0; i < 3; i++) {
      sg[i] += g[i]; sa[i] += a[i];
      if (g[i] < gmin[i]) gmin[i] = g[i]; if (g[i] > gmax[i]) gmax[i] = g[i];
    }
    n++;
  }
  (void)sa2;
  // stillness: gyro peak-to-peak under ~3 dps on each axis
  for (int i = 0; i < 3; i++) if ((gmax[i] - gmin[i]) > 200) { if (verbose) Serial.println(F("CAL: moved, retry")); return false; }
  float mg[3], ma[3];
  for (int i = 0; i < 3; i++) { mg[i] = (float)sg[i] / n; ma[i] = (float)sa[i] / n; }
  float mag = sqrt(ma[0] * ma[0] + ma[1] * ma[1] + ma[2] * ma[2]);
  float sc = 8192.0f / mag;
  if (sc < 0.8f || sc > 1.25f) { if (verbose) Serial.println(F("CAL: gravity out of range")); return false; }
  for (int i = 0; i < 3; i++) gBias[i] = (int16_t)(mg[i] + (mg[i] >= 0 ? 0.5f : -0.5f));
  aScale = sc; saveCalib();
  if (verbose) { Serial.print(F("CAL ok gyroBias=")); Serial.print(gBias[0]); Serial.print(','); Serial.print(gBias[1]); Serial.print(','); Serial.print(gBias[2]); Serial.print(F(" accelScale=")); Serial.println(aScale, 4); }
  return true;
}

// ---- step detector ----
static unsigned long steps = 0;
static float gLp = 8192;                 // slow gravity estimate (counts)
static float dynLp = 0, dynPrev = 0, dynPrev2 = 0;
static float peakAvg = 0.15f;            // g, adaptive average step peak
static unsigned long lastStepMs = 0;
static uint8_t cand = 0; static unsigned long candStart = 0;
static bool armed = true;

static void stepUpdate(float magCounts, unsigned long now) {
  gLp += (magCounts - gLp) * 0.05f;      // ~0.4 s time const @ 50 Hz
  float dyn = (magCounts - gLp) / 8192.0f;     // in g
  dynLp += (dyn - dynLp) * 0.5f;         // smoothing (~ 8 Hz)
  float thr = peakAvg * 0.50f; if (thr < 0.055f) thr = 0.055f; if (thr > 0.30f) thr = 0.30f;
  // local maximum above threshold
  if (dynPrev > dynPrev2 && dynPrev >= dynLp && dynPrev > thr && armed) {
    unsigned long dt = now - lastStepMs;
    if (dt >= 250) {                      // <= ~240 steps/min
      peakAvg += (dynPrev - peakAvg) * 0.15f;
      steps++;                            // count every step immediately (1 by 1)
      lastStepMs = now;
      armed = false;
    }
  }
  if (dynPrev < thr * 0.3f) armed = true;
  if (now - lastStepMs > 2000) cand = 0;
  dynPrev2 = dynPrev; dynPrev = dynLp;
}

// ============================== MAX30100 ===================================
static bool    hrmOk = false;
static uint8_t ledIR = 8, ledRED = 8;    // 0..15 (27.1 mA)
static uint16_t irRaw, redRaw;

// Chip on the board reports part ID 0x15 => MAX30102 family (register map differs from MAX30100)
static void hrmSetLed() { wr8(HRM_ADDR, 0x0C, ledRED * 17); wr8(HRM_ADDR, 0x0D, ledIR * 17); }   // 0..15 -> 0..51 mA
static bool hrmInit() {
  uint8_t id = rd8(HRM_ADDR, 0xFF);
  Serial.print(F("MAX part id=0x")); Serial.println(id, HEX);
  if (id != 0x15) return false;
  wr8(HRM_ADDR, 0x09, 0x40); delay(100);        // reset
  wr8(HRM_ADDR, 0x08, 0x10);                    // no averaging, FIFO rollover on
  wr8(HRM_ADDR, 0x09, 0x03);                    // SpO2 mode (RED+IR)
  wr8(HRM_ADDR, 0x0A, 0x67);                    // ADC 16384 nA, 100 Hz, 411 us (18 bit)
  hrmSetLed();
  wr8(HRM_ADDR, 0x04, 0); wr8(HRM_ADDR, 0x05, 0); wr8(HRM_ADDR, 0x06, 0);
  return true;
}

static bool hrmRead(uint16_t* ir, uint16_t* red) {   // pops one sample; 18-bit scaled to 16-bit
  uint8_t wp = rd8(HRM_ADDR, 0x04) & 0x1F, rp = rd8(HRM_ADDR, 0x06) & 0x1F;
  if (wp == rp) return false;
  Wire.beginTransmission(HRM_ADDR); Wire.write(0x07); Wire.endTransmission(false);
  if (Wire.requestFrom((uint8_t)HRM_ADDR, (uint8_t)6) != 6) return false;
  uint32_t r = 0, i = 0;
  r = ((uint32_t)Wire.read() << 16) | ((uint32_t)Wire.read() << 8) | Wire.read();
  i = ((uint32_t)Wire.read() << 16) | ((uint32_t)Wire.read() << 8) | Wire.read();
  *red = (uint16_t)((r & 0x3FFFF) >> 2); *ir = (uint16_t)((i & 0x3FFFF) >> 2);
  return true;
}

// ---- heart-rate / SpO2 pipeline (100 Hz) ----
#define FINGER_ON  6000     // IR counts above which a finger is assumed (tuned: no finger ~ <1500)
#define FINGER_OFF 3500
static bool   finger = false;
static float  dcIr = 0, dcRed = 0, lp = 0, lpPrev = 0, lpPrev2 = 0, env = 40;
static float  accIr2 = 0, accRed2 = 0;               // running mean-square of AC
static unsigned long lastBeat = 0, fingerSince = 0, lastLedAdj = 0;
static unsigned int ibi[7]; static uint8_t ibiN = 0, ibiIdx = 0;
static float  spo2F = 0, hrVal = 0; static int hrOut = 0, spo2Out = 0;
static unsigned long lastGoodMs = 0;

static void hrmReset(unsigned long now) {
  dcIr = dcRed = lp = lpPrev = lpPrev2 = 0; env = 40; accIr2 = accRed2 = 0;
  lastBeat = 0; ibiN = ibiIdx = 0; hrVal = 0; hrOut = 0; spo2Out = 0; spo2F = 0; fingerSince = now;
}

static unsigned int medianIbi() {
  unsigned int t[7]; for (uint8_t i = 0; i < ibiN; i++) t[i] = ibi[i];
  for (uint8_t i = 1; i < ibiN; i++) { unsigned int k = t[i]; int j = i - 1; while (j >= 0 && t[j] > k) { t[j + 1] = t[j]; j--; } t[j + 1] = k; }
  return t[ibiN / 2];
}

static void hrmProcess(uint16_t ir, uint16_t red, unsigned long now) {
  if (!finger && ir > FINGER_ON) { finger = true; hrmReset(now); dcIr = ir; dcRed = red; }
  else if (finger && ir < FINGER_OFF) { finger = false; hrOut = 0; spo2Out = 0; }
  if (!finger) return;

  // slow DC tracker (~2 s) and band-limited AC (inverted so a beat is a positive peak)
  dcIr  += ((float)ir  - dcIr)  * 0.01f;
  dcRed += ((float)red - dcRed) * 0.01f;
  float acIr = dcIr - (float)ir, acRed = dcRed - (float)red;
  lp += (acIr - lp) * 0.22f;                         // ~3.5 Hz low-pass
  accIr2  += (acIr  * acIr  - accIr2)  * 0.004f;     // ~2.5 s RMS windows
  accRed2 += (acRed * acRed - accRed2) * 0.004f;

  if (now - fingerSince < 2500) { lpPrev2 = lpPrev; lpPrev = lp; return; }   // settle

  env = (lp > env) ? lp : env * 0.998f; if (env < 25) env = 25;
  // local maximum of lp at the previous sample
  if (lpPrev > lpPrev2 && lpPrev >= lp && lpPrev > 0.45f * env && lpPrev > 20) {
    if (lastBeat == 0) lastBeat = now;
    else {
      unsigned long d = now - lastBeat;
      if (d >= 330 && d <= 1600) {
        bool ok = true;
        if (ibiN >= 3) { unsigned int m = medianIbi(); if (d < m * 0.7f || d > m * 1.35f) ok = false; }
        if (ok) { ibi[ibiIdx] = d; ibiIdx = (ibiIdx + 1) % 7; if (ibiN < 7) ibiN++; }
        lastBeat = now;
        if (ibiN >= 4) {
          float h = 60000.0f / medianIbi();
          hrVal = (hrVal == 0) ? h : hrVal * 0.7f + h * 0.3f;
          hrOut = (int)(hrVal + 0.5f); lastGoodMs = now;
        }
      } else if (d > 1600) lastBeat = now;           // lost rhythm, restart interval timing
    }
  }
  lpPrev2 = lpPrev; lpPrev = lp;
  if (hrOut && now - lastGoodMs > 5000) { hrOut = 0; hrVal = 0; ibiN = 0; spo2Out = 0; }

  // SpO2 from ratio-of-ratios (empirical line; verify against a reference oximeter)
  if (hrOut && accIr2 > 4 && dcIr > 1 && dcRed > 1) {
    float R = (sqrt(accRed2) / dcRed) / (sqrt(accIr2) / dcIr);
    float s = 110.0f - 25.0f * R;
    if (s > 100) s = 100; if (s < 70) s = 70;
    spo2F = spo2F > 0 ? spo2F + (s - spo2F) * 0.004f : s; spo2Out = (int)(spo2F + 0.5f);   // ~2.5 s smoothing
  }

  // auto LED current: keep DC of both channels in a healthy mid-range
  if (now - fingerSince > 1500 && now - lastLedAdj > 1500) {
    bool ch = false;
    if (dcIr > 48000 && ledIR > 1) { ledIR--; ch = true; } else if (dcIr < 20000 && ledIR < 15) { ledIR++; ch = true; }
    if (dcRed > 48000 && ledRED > 1) { ledRED--; ch = true; } else if (dcRed < 14000 && ledRED < 15) { ledRED++; ch = true; }
    if (ch) { hrmSetLed(); lastLedAdj = now; fingerSince = now; /* re-settle */ lpPrev = lpPrev2 = lp = 0; accIr2 = accRed2 = 0; }
  }
}

// ============================= output / loop ===============================
static char    txBuf[160]; static uint8_t txLen = 0, txPos = 0;
static bool    debug = false;
static unsigned long tIMU = 0, tOut = 0;
#define HOLD_MS 20000UL                  // keep last HR/SpO2 on screen this long after finger removal
static int heldHr = 0, heldSp = 0; static unsigned long heldMs = 0;
static bool    mpuOk = false;
static bool    needCal = false;

static void handleCmd(char c) {
  if (c == 'C' || c == 'c') needCal = true;
  else if (c == 'R' || c == 'r') { steps = 0; cand = 0; }
  else if (c == 'D' || c == 'd') debug = !debug;
}

// Free a slave that is holding SDA low after a reset mid-transfer (9 clocks + STOP).
static void i2cRecover() {
  pinMode(A4, INPUT_PULLUP); pinMode(A5, INPUT_PULLUP); delay(2);
  for (uint8_t i = 0; i < 9; i++) { pinMode(A5, OUTPUT); digitalWrite(A5, LOW); delayMicroseconds(10); pinMode(A5, INPUT_PULLUP); delayMicroseconds(10); }
  pinMode(A4, OUTPUT); digitalWrite(A4, LOW); delayMicroseconds(10);
  pinMode(A5, INPUT_PULLUP); delayMicroseconds(10); pinMode(A4, INPUT_PULLUP); delayMicroseconds(10);
}

void setup() {
  Serial.begin(USB_BAUD);
  bt.begin(BT_BAUD);
  i2cRecover();
  Wire.begin(); Wire.setClock(100000);
  Wire.setWireTimeout(30000, true);   // never hang on a stuck bus (100 kHz: long breadboard jumpers)
  Serial.println(F("SAGE firmware boot"));
  delay(600);                      // sensors need time after power-up

  mpuOk = mpuInit();
  Serial.print(F("WHO_AM_I=0x")); Serial.println(rd8(MPU_ADDR,0x75),HEX);
  Serial.println(mpuOk ? F("MPU6050 ok") : F("MPU6050 NOT FOUND"));
  hrmOk = hrmInit();
  Serial.println(hrmOk ? F("MAX30100 ok") : F("MAX30100 NOT FOUND"));

  if (mpuOk) {
    bool ok = false;
    for (uint8_t i = 0; i < 3 && !ok; i++) ok = calibrateImu(true);
    if (!ok) { if (loadCalib()) Serial.println(F("CAL: using saved EEPROM values")); else Serial.println(F("CAL: defaults")); }
  }
  tIMU = tOut = micros();
}

void loop() {
  unsigned long now = millis();

  // --- commands ---
  while (Serial.available()) handleCmd(Serial.read());
  bt.listen();
  while (bt.available()) handleCmd(bt.read());
  if (needCal) { needCal = false; if (mpuOk) calibrateImu(true); }

  // --- IMU @ 50 Hz ---
  if (mpuOk && (long)(micros() - tIMU) >= 20000) {
    tIMU += 20000;
    int16_t a[3], g[3];
    if (mpuReadRaw(a, g)) {
      float fx = a[0] * aScale, fy = a[1] * aScale, fz = a[2] * aScale;
      ax = (int16_t)fx; ay = (int16_t)fy; az = (int16_t)fz;
      gx = g[0] - gBias[0]; gy = g[1] - gBias[1]; gz = g[2] - gBias[2];
      stepUpdate(sqrt(fx * fx + fy * fy + fz * fz), now);
    }
  }

  // --- MAX30100: drain FIFO ---
  if (hrmOk) {
    for (uint8_t k = 0; k < 16; k++) { if (!hrmRead(&irRaw, &redRaw)) break; hrmProcess(irRaw, redRaw, now); }
  }

  // --- feed 1-2 bytes of pending line to HC-05 / USB per pass (keeps loop responsive) ---
  if (txPos < txLen) {
    uint8_t n = 2;
    while (n-- && txPos < txLen) { bt.write(txBuf[txPos]); txPos++; }
  }

  // --- build a new line ---
  if (now - tOut >= OUTPUT_PERIOD_MS) {
    tOut = now;
    if (finger && hrOut > 0) { heldHr = hrOut; heldSp = spo2Out; heldMs = now; }
    int outHr = 0, outSp = 0;
    if (finger && hrOut > 0) { outHr = hrOut; outSp = spo2Out; }
    else if (heldHr > 0 && now - heldMs < HOLD_MS) { outHr = heldHr; outSp = heldSp; }
    char line[110];
    int n = snprintf(line, sizeof(line), "HR:%d,AX:%d,AY:%d,AZ:%d,GX:%d,GY:%d,GZ:%d,ST:%lu,SP:%d\n",
                     outHr, ax, ay, az, gx, gy, gz, steps, outSp);
    Serial.write((uint8_t*)line, n);
    if (txPos >= txLen && n > 0 && n < (int)sizeof(txBuf)) { memcpy(txBuf, line, n); txLen = n; txPos = 0; }
    if (debug) {
      Serial.print(F("#DBG ir=")); Serial.print(irRaw); Serial.print(F(" red=")); Serial.print(redRaw);
      Serial.print(F(" finger=")); Serial.print(finger); Serial.print(F(" dcIr=")); Serial.print((long)dcIr);
      Serial.print(F(" env=")); Serial.print((int)env); Serial.print(F(" ledIR=")); Serial.print(ledIR);
      Serial.print(F(" ledRED=")); Serial.print(ledRED); Serial.print(F(" ibiN=")); Serial.println(ibiN);
    }
  }
}
