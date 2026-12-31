#pragma once
// Geräuscherkennung. Bewusst ohne ESPHome-Abhängigkeiten, damit sie sich am Rechner testen lässt.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace esphome::audio_stream {

/// Beruhigt nur die angezeigte Zahl. Gemeldet wird weiter nach den ungefilterten Pegeln.
/// Deutliche Spruenge zeigt sie sofort, das uebliche Zappeln um wenige dB mittelt sie weg.
class CalmLevel {
 public:
  static constexpr float JUMP_DB = 6.0f;   // so weit nach oben: sofort uebernehmen
  static constexpr float SLOW = 0.03f;     // je 100 ms, also rund 3 s Mittelung
  static constexpr float FAST = 0.15f;     // nach einem Geraeusch zuegig wieder herunter
  static constexpr float HOLD_DB = 1.0f;   // erst ab dieser Abweichung wechselt die Zahl

  float add(float db) {
    if (!this->started_ || db - this->mean_ >= JUMP_DB) {
      this->started_ = true;
      this->mean_ = this->shown_ = db;
      return this->shown_;
    }
    this->mean_ += (this->mean_ - db >= JUMP_DB ? FAST : SLOW) * (db - this->mean_);
    if (std::fabs(this->mean_ - this->shown_) >= HOLD_DB)
      this->shown_ = this->mean_;
    return this->shown_;
  }

 protected:
  float mean_{0};
  float shown_{0};
  bool started_{false};
};

class SoundDetector {
 public:
  static constexpr uint32_t BLOCK_MS = 100;         // Pegel je 100 ms
  static constexpr uint8_t WINDOW_BLOCKS = 10;      // Betrachtet wird die letzte Sekunde
  static constexpr uint8_t TRIGGER_BLOCKS = 3;      // davon müssen 300 ms laut sein
  static constexpr uint32_t HOLD_MS = 10000;        // "Geräusch" bleibt 10 s nach dem letzten lauten Block an
  static constexpr uint32_t REPEAT_MS = 60000;      // dauert es an: jede Minute erneut melden
  static constexpr uint32_t WARMUP_MS = 2000;       // Einschwingen des Mikrofons ignorieren

  void configure(uint32_t sample_rate, float offset_db) {
    this->block_samples_ = sample_rate * BLOCK_MS / 1000;
    this->offset_db_ = offset_db;
  }

  /// Gibt true zurück, wenn in diesen Daten eine neue Meldung entstanden ist.
  bool process(const int16_t *samples, size_t n, float threshold_db) {
    bool event = false;
    for (size_t i = 0; i < n; i++) {
      this->sum_ += (int32_t) samples[i] * samples[i];
      if (++this->count_ >= this->block_samples_) {
        event |= this->finish_block_(threshold_db);
        this->sum_ = 0;
        this->count_ = 0;
      }
    }
    return event;
  }

  float level_db() const { return this->level_db_; }          // lautester Block der letzten halben Sekunde
  float shown_db() const { return this->shown_db_; }          // dasselbe, fuer die Anzeige beruhigt
  float event_db() const { return this->event_db_; }          // Pegel der letzten Meldung
  bool active() const { return this->active_; }

 protected:
  bool finish_block_(float threshold_db) {
    const double rms = std::sqrt((double) this->sum_ / this->count_);
    const float db = 20.0f * std::log10(std::max(rms, 0.5) / 32768.0) + this->offset_db_;
    this->time_ms_ += BLOCK_MS;
    this->window_[this->pos_] = db;
    this->pos_ = (this->pos_ + 1) % WINDOW_BLOCKS;

    float recent = -200.0f, loudest = -200.0f;
    uint8_t loud = 0;
    for (uint8_t i = 0; i < WINDOW_BLOCKS; i++) {
      const float v = this->window_[(this->pos_ + WINDOW_BLOCKS - 1 - i) % WINDOW_BLOCKS];
      if (i < 5)
        recent = std::max(recent, v);
      loudest = std::max(loudest, v);
      if (v > threshold_db)
        loud++;
    }
    if (this->time_ms_ <= WARMUP_MS) {
      for (auto &v : this->window_)
        v = -200.0f;
      this->level_db_ = this->shown_db_ = db;
      return false;
    }
    this->level_db_ = recent;
    this->shown_db_ = this->calm_.add(recent);

    if (db > threshold_db)
      this->last_loud_ms_ = this->time_ms_;
    if (loud >= TRIGGER_BLOCKS && (!this->active_ || this->time_ms_ - this->last_event_ms_ >= REPEAT_MS)) {
      this->active_ = true;
      this->last_event_ms_ = this->time_ms_;
      this->event_db_ = loudest;
      return true;
    }
    if (this->active_ && this->time_ms_ - this->last_loud_ms_ >= HOLD_MS)
      this->active_ = false;
    return false;
  }

  uint32_t block_samples_{1600};
  float offset_db_{0};
  int64_t sum_{0};  // ganzzahlig, weil der ESP32-C3 keine Gleitkommaeinheit hat
  uint32_t count_{0};
  float window_[WINDOW_BLOCKS]{};
  uint8_t pos_{0};
  uint64_t time_ms_{0};
  uint64_t last_loud_ms_{0};
  uint64_t last_event_ms_{0};
  float level_db_{0};
  float shown_db_{0};
  CalmLevel calm_;
  float event_db_{0};
  bool active_{false};
};

}  // namespace esphome::audio_stream
