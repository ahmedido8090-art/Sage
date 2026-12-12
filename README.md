# Sage

**Sage** is a wellness companion for a custom wearable band. A Flutter app reads heart rate, SpO₂, motion and step data from an Arduino Nano–based band over Bluetooth and turns it into a simple dashboard, daily insights and guided wellness activities.

> Sage is an academic project for general wellness awareness. It is **not** a medical device and must not be used for diagnosis.

## What's in the repo

| Path | Contents |
| --- | --- |
| `lib/` | Flutter app: screens, widgets, services, theme |
| `firmware/sage_nano_firmware/` | Arduino sketch for the wearable band |
| `third_party/flutter_bluetooth_serial/` | Patched copy of `flutter_bluetooth_serial` that builds on current Android toolchains |
| `assets/` | App logo and sleep-sound audio |
| `android/`, `ios/`, `macos/`, `linux/`, `web/` | Platform runners |

## App features

- Live dashboard with heart rate, SpO₂, movement and step count from the band, plus a band-free mode
- Wellness score and insights built from the day's readings
- Guided activities: breathwork, meditation, walking, sleep sounds
- Nutrition logging and reports ("Pure Plate")
- Daily check-in, chronic-care rules and recommendations, achievements
- Local storage with Hive and SharedPreferences

## The band

- **Hardware:** Arduino Nano (ATmega328P), MPU6050 (accelerometer and gyro), MAX30100 (pulse and SpO₂), HC-05 Bluetooth module
- **Wiring:** MPU6050 and MAX30100 on I²C (A4/A5); HC-05 TXD to D10, RXD to D11 (SoftwareSerial, 9600 baud)
- **Output:** one line at 5 Hz over USB (115200) and Bluetooth, parsed by `lib/services/bluetooth_service.dart`:

  ```
  HR:72,AX:123,AY:-45,AZ:8192,GX:3,GY:-2,GZ:0,ST:1234,SP:98
  ```

- **Commands** (single character): `C` recalibrate IMU, `R` reset step counter, `D` toggle debug output

Flash `firmware/sage_nano_firmware/sage_nano_firmware.ino` with the Arduino IDE (it uses only `Wire`, `EEPROM` and `SoftwareSerial`).

## Run the app

Requires Flutter (Dart `>=3.3.0 <4.0.0`).

```bash
flutter pub get
flutter run
```

Android builds use JDK 21, Gradle 9.3.1 and AGP 9.1.1. On iOS, run `pod install` in `ios/` if CocoaPods asks for it. Bluetooth needs a physical device.

## Tech

Flutter · flutter_blue_plus · flutter_bluetooth_serial · Hive · google_fonts · audioplayers · Arduino
