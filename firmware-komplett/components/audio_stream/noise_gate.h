#pragma once
// "Rauschen ausblenden": entscheidet, wann der Ton stumm wird. Ohne ESPHome-Abhängigkeiten, damit es sich am Rechner testen lässt.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace esphome::audio_stream {

/// Kurze Knackser im Rauschen dürfen den Ton nicht öffnen, sonst bleibt er wegen des Nachlaufs dauernd offen.
/// Deutliche Geräusche öffnen sofort, leise erst, wenn sie anhalten.
class NoiseGate {
 public:
  static constexpr uint32_t BLOCK_MS = 100;
  static constexpr uint8_t WINDOW_BLOCKS = 10;   // betrachtet wird die letzte Sekunde
  static constexpr uint8_t SOFT_BLOCKS = 3;      // davon müssen 300 ms über der Grenze liegen, wie bei der Geräuschmeldung
  static constexpr float CLEAR_DB = 4.0f;        // so weit darüber genügt ein Block
  static constexpr float SUDDEN_DB = 8.0f;       // so weit darüber genügt ein einzelnes Stück Ton

  void reset() {
    this->sum_ = 0;
    this->count_ = 0;
    this->over_ = 0;
    this->quiet_ms_ = UINT32_MAX / 2;
  }

  /// `alarm`: Es ist gerade laut genug für eine Meldung. Dann bleibt der Ton immer offen.
  bool process(const int16_t *samples, size_t n, uint32_t sample_rate, float limit_db, uint32_t hold_ms, bool alarm) {
    int64_t sum = 0;
    for (size_t i = 0; i < n; i++)
      sum += (int32_t) samples[i] * samples[i];
    bool loud = alarm || (n > 0 && db(sum, n) > limit_db + SUDDEN_DB);
    this->sum_ += sum;
    this->count_ += n;
    if (this->count_ >= sample_rate * BLOCK_MS / 1000) {
      const float block = db(this->sum_, this->count_);
      this->sum_ = 0;
      this->count_ = 0;
      this->over_ = ((this->over_ << 1) | (block > limit_db ? 1 : 0)) & ((1u << WINDOW_BLOCKS) - 1);
      loud |= block > limit_db + CLEAR_DB || (block > limit_db && __builtin_popcount(this->over_) >= SOFT_BLOCKS);
    }
    if (loud)
      this->quiet_ms_ = 0;
    else if (this->quiet_ms_ < UINT32_MAX / 2)
      this->quiet_ms_ += n * 1000 / sample_rate;
    return this->quiet_ms_ < hold_ms;
  }

 protected:
  static float db(int64_t sum, size_t n) { return 20.0f * std::log10(std::max(std::sqrt((double) sum / n), 1.0) / 32768.0); }

  int64_t sum_{0};
  uint32_t count_{0};
  uint32_t over_{0};  // ein Bit je Block, das jüngste ganz rechts
  uint32_t quiet_ms_{UINT32_MAX / 2};
};

}  // namespace esphome::audio_stream
