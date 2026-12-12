// services/wellness_quote_service.dart
import 'dart:math';

import '../models/health_data.dart';
import '../models/bella_data.dart';

/// Emotional state bucket used to pick a contextually appropriate quote.
enum _QuoteBucket { highStress, lowEnergy, poorSleep, thriving, coasting }

class WellnessQuoteService {
  // ── Quote pool ─────────────────────────────────────────────────────────────
  // Each quote carries a bucket tag so the selector can weight toward the
  // right emotional register. A null bucket = general / works anywhere.

  static final List<_TaggedQuote> _pool = [
    _TaggedQuote(
      quote: Quote(
        text: 'Breathing in, I calm my body. Breathing out, I smile.',
        author: 'Thich Nhat Hanh',
        category: 'Mindfulness',
      ),
      bucket: _QuoteBucket.highStress,
    ),
    _TaggedQuote(
      quote: Quote(
        text: 'Calm mind brings inner strength and self-confidence.',
        author: 'Dalai Lama',
        category: 'Mental Health',
      ),
      bucket: _QuoteBucket.highStress,
    ),
    _TaggedQuote(
      quote: Quote(
        text:
            'Almost everything will work again if you unplug it for a few minutes, including you.',
        author: 'Anne Lamott',
        category: 'Rest',
      ),
      bucket: _QuoteBucket.highStress,
    ),
    _TaggedQuote(
      quote: Quote(
        text:
            'Within you there is a stillness and a sanctuary to which you can retreat at any time and be yourself.',
        author: 'Hermann Hesse',
        category: 'Mindfulness',
      ),
      bucket: _QuoteBucket.highStress,
    ),
    _TaggedQuote(
      quote: Quote(
        text:
            'Rest when you\'re weary. Refresh and renew yourself, your body, your mind, your spirit.',
        author: 'Ralph Marston',
        category: 'Rest',
      ),
      bucket: _QuoteBucket.lowEnergy,
    ),
    _TaggedQuote(
      quote: Quote(
        text: 'A journey of a thousand miles begins with a single step.',
        author: 'Lao Tzu',
        category: 'Motivation',
      ),
      bucket: _QuoteBucket.lowEnergy,
    ),
    _TaggedQuote(
      quote: Quote(
        text: 'Take care of your body. It\'s the only place you have to live.',
        author: 'Jim Rohn',
        category: 'Physical Health',
      ),
      bucket: _QuoteBucket.lowEnergy,
    ),
    _TaggedQuote(
      quote: Quote(
        text: 'Nature does not hurry, yet everything is accomplished.',
        author: 'Lao Tzu',
        category: 'Patience',
      ),
      bucket: _QuoteBucket.lowEnergy,
    ),
    _TaggedQuote(
      quote: Quote(
        text:
            'Sleep is the golden chain that ties health and our bodies together.',
        author: 'Thomas Dekker',
        category: 'Sleep',
      ),
      bucket: _QuoteBucket.poorSleep,
    ),
    _TaggedQuote(
      quote: Quote(
        text:
            'A good laugh and a long sleep are the two best cures for anything.',
        author: 'Irish Proverb',
        category: 'Sleep',
      ),
      bucket: _QuoteBucket.poorSleep,
    ),
    _TaggedQuote(
      quote: Quote(
        text: 'Sleep, that knits up the ravell\'d sleave of care.',
        author: 'William Shakespeare',
        category: 'Sleep',
      ),
      bucket: _QuoteBucket.poorSleep,
    ),
    _TaggedQuote(
      quote: Quote(
        text:
            'There is a time for many words, and there is also a time for sleep.',
        author: 'Homer',
        category: 'Sleep',
      ),
      bucket: _QuoteBucket.poorSleep,
    ),
    _TaggedQuote(
      quote: Quote(
        text: 'The part can never be well unless the whole is well.',
        author: 'Plato',
        category: 'Holistic Health',
      ),
      bucket: _QuoteBucket.thriving,
    ),
    _TaggedQuote(
      quote: Quote(
        text:
            'Walking is the best possible exercise. Habituate yourself to walk very far.',
        author: 'Thomas Jefferson',
        category: 'Exercise',
      ),
      bucket: _QuoteBucket.thriving,
    ),
    _TaggedQuote(
      quote: Quote(
        text:
            'Movement is a medicine for creating change in a person\'s physical, emotional, and mental states.',
        author: 'Carol Welch',
        category: 'Exercise',
      ),
      bucket: _QuoteBucket.thriving,
    ),
    _TaggedQuote(
      quote: Quote(
        text: 'The first wealth is health.',
        author: 'Ralph Waldo Emerson',
        category: 'Physical Health',
      ),
      bucket: _QuoteBucket.thriving,
    ),
    _TaggedQuote(
      quote: Quote(
        text: 'Why should a man die who has sage in his garden?',
        author: 'Medieval Salernitan proverb',
        category: 'Sage',
      ),
      bucket: _QuoteBucket.coasting,
    ),
    _TaggedQuote(
      quote: Quote(
        text:
            'Knowing others is intelligence; knowing yourself is true wisdom.',
        author: 'Lao Tzu',
        category: 'Wisdom',
      ),
      bucket: _QuoteBucket.coasting,
    ),
    _TaggedQuote(
      quote: Quote(
        text:
            'It is health that is real wealth, and not pieces of gold and silver.',
        author: 'Mahatma Gandhi',
        category: 'Holistic Health',
      ),
      bucket: _QuoteBucket.coasting,
    ),
    _TaggedQuote(
      quote: Quote(
        text: 'Walking is man\'s best medicine.',
        author: 'Hippocrates',
        category: 'Exercise',
      ),
      bucket: _QuoteBucket.coasting,
    ),
  ];

  // ── Public API ─────────────────────────────────────────────────────────────

  /// Returns a quote matched to the user's current wellbeing state.
  /// Falls back to a random quote if no Bella data is available.
  ///
  /// [totalActivityMinutesToday] is the sum of walking + meditation minutes
  /// logged today. A high value is treated as a strong positive signal and
  /// pushes the bucket toward [_QuoteBucket.thriving] regardless of check-in
  /// scores, because the activity itself is the clearest sign of a good day.
  static Quote getQuoteForState({
    CheckinEntry? lastCheckin,
    SleepEntry? lastSleep,
    double? avgSleepQuality,
    int totalActivityMinutesToday = 0,
  }) {
    final bucket = _resolveBucket(
      lastCheckin: lastCheckin,
      lastSleep: lastSleep,
      avgSleepQuality: avgSleepQuality,
      totalActivityMinutesToday: totalActivityMinutesToday,
    );
    return _pickFromBucket(bucket);
  }

  /// Legacy random pick — kept so existing call sites compile unchanged.
  static Quote getRandomQuote() => _pickFromBucket(_QuoteBucket.coasting);

  static Quote getQuoteByCategory(String category) {
    final filtered = _pool
        .where((t) => t.quote.category == category)
        .map((t) => t.quote)
        .toList();
    if (filtered.isNotEmpty) {
      return filtered[_pseudoRandom(filtered.length)];
    }
    return getRandomQuote();
  }

  // ── Internal ───────────────────────────────────────────────────────────────

  static _QuoteBucket _resolveBucket({
    CheckinEntry? lastCheckin,
    SleepEntry? lastSleep,
    double? avgSleepQuality,
    int totalActivityMinutesToday = 0,
  }) {
    // Use recent check-in if it's from today or yesterday
    final now = DateTime.now();
    final checkinRecent =
        lastCheckin != null && now.difference(lastCheckin.time).inHours <= 28;

    final stress = checkinRecent ? lastCheckin.stress : 3;
    final energy = checkinRecent ? lastCheckin.energy : 3;
    final mood = checkinRecent ? lastCheckin.mood : 3;

    final sleepQuality = lastSleep?.quality;
    final poorSleepNight = sleepQuality != null && sleepQuality <= 2;
    final poorSleepAvg = (avgSleepQuality ?? 3.0) < 2.5;

    // Activity is the strongest positive signal: >=30 min logged today
    // means the user is already moving well, so lift toward thriving
    // before checking negative signals — except when stress is critically high.
    if (totalActivityMinutesToday >= 30 && stress < 4) {
      return _QuoteBucket.thriving;
    }

    // Priority order: most urgent signal wins
    if (stress >= 4) return _QuoteBucket.highStress;
    if (energy <= 2 && mood <= 2) return _QuoteBucket.lowEnergy;
    if (poorSleepNight || poorSleepAvg) return _QuoteBucket.poorSleep;
    if (energy <= 2) return _QuoteBucket.lowEnergy;

    // Any meaningful activity today also lifts the bucket.
    if (totalActivityMinutesToday >= 10) return _QuoteBucket.thriving;

    // Thriving: good check-in AND/OR decent sleep
    final goodCheckin =
        checkinRecent && mood >= 4 && energy >= 4 && stress <= 2;
    final goodSleep = sleepQuality != null && sleepQuality >= 4;
    if (goodCheckin && goodSleep) return _QuoteBucket.thriving;
    if (goodCheckin || goodSleep) return _QuoteBucket.thriving;

    return _QuoteBucket.coasting;
  }

  static final Random _rng = Random();
  static String? _lastText;

  static Quote _pickFromBucket(_QuoteBucket bucket) {
    var candidates = _pool.where((t) => t.bucket == bucket).toList();
    if (candidates.isEmpty) candidates = List.of(_pool);
    // Never show the same quote twice in a row (so Refresh always changes it).
    final fresh = candidates.where((t) => t.quote.text != _lastText).toList();
    final from = fresh.isEmpty ? candidates : fresh;
    final picked = from[_rng.nextInt(from.length)].quote;
    _lastText = picked.text;
    return picked;
  }

  static int _pseudoRandom(int length) => _rng.nextInt(length);
}

class _TaggedQuote {
  final Quote quote;
  final _QuoteBucket bucket;
  const _TaggedQuote({required this.quote, required this.bucket});
}
