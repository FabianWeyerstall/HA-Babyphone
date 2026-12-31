#pragma once
// Reicht Bluetooth an diesem Ort? Zaehlt den Ton, der wirklich ankommt.
// Luecken in den Paketnummern genuegen nicht: Kommt das Babyphone mit dem Senden nicht nach, laeuft dort der Vorrat
// ueber, bevor nummeriert wird. Also zaehlt, wie viele Abtastwerte je Sekunde fehlen.

#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace esphome::elternstation {

class RangeMeter {
 public:
  enum class Verdict : uint8_t { NONE, MEASURING, BUSY, GOOD, TIGHT, BAD };

  static constexpr uint32_t SAMPLE_RATE = 16000;
  static constexpr size_t WINDOW_S = 10;
  static constexpr float GOOD_MISSING = 0.02f;
  static constexpr float TIGHT_MISSING = 0.10f;
  static constexpr uint32_t NO_AUDIO_MS = 10 * 1000;   // verbunden, aber es kommt gar kein Ton
  static constexpr uint32_t MAX_MS = 30 * 60 * 1000;   // vergessen: danach gelten wieder die normalen Warnungen

  void start(uint32_t now) {
    *this = RangeMeter{};
    this->running_ = true;
    this->started_ = now;
  }
  void stop() { this->running_ = false; }
  bool running() const { return this->running_; }

  void add_audio(size_t samples) {
    if (this->running_)
      this->pending_ += samples;
  }

  /// Mehrmals je Sekunde. `rssi` 0: unbekannt
  /// `busy`: Das Babyphone hat keinen Platz fuer einen weiteren Zuhoerer, ueber die Reichweite sagt das nichts
  void update(uint32_t now, bool up, float rssi, bool busy) {
    if (!this->running_)
      return;
    this->elapsed_ = now - this->started_;
    if (this->elapsed_ >= MAX_MS) {
      this->running_ = false;
      return;
    }
    if (up && !this->up_) {
      this->up_since_ = now;
      this->ever_up_ = true;
    }
    if (!up && this->up_) {
      this->drops_++;
      this->restart_window_();  // eine Luecke durch einen Abriss zaehlt als Abriss
      this->hearing_ = false;
    }
    this->up_ = up;
    this->busy_ = busy;
    if (!up) {
      this->pending_ = 0;
      return;
    }
    if (rssi < 0) {
      this->rssi_ = rssi;
      this->weakest_ = std::min(this->weakest_, rssi);
    }
    if (!this->hearing_) {
      // Erst ab dem ersten Ton messen: Bis das Babyphone zu senden beginnt, vergeht ein Moment
      if (this->pending_ > 0) {
        this->hearing_ = true;
        this->bucket_at_ = now;
        this->pending_ = 0;
      } else if (busy) {
        this->up_since_ = now;  // die Frist beginnt erst, wenn ein Platz frei ist
      } else if (this->is_silent()) {
        this->worst_ = 1;
      }
      return;
    }
    while (now - this->bucket_at_ >= 1000) {
      // Bleibt die Hauptschleife haengen, gehoert der angestaute Ton zu allen vergangenen Sekunden
      const uint32_t seconds = (now - this->bucket_at_) / 1000;
      const uint32_t share = this->pending_ / seconds;
      this->pending_ -= share;
      this->bucket_at_ += 1000;
      this->buckets_[this->next_] = share;
      this->next_ = (this->next_ + 1) % WINDOW_S;
      this->filled_ = std::min(this->filled_ + 1, WINDOW_S);
      if (this->filled_ == WINDOW_S)
        this->worst_ = std::max(this->worst_, this->missing());
    }
  }

  /// Fehlender Ton der letzten 10 s, 0 bis 1
  float missing() const {
    if (this->filled_ == 0)
      return 0;
    uint32_t sum = 0;
    for (size_t i = 0; i < this->filled_; i++)
      sum += this->buckets_[i];
    return std::clamp(1.0f - (float) sum / (this->filled_ * SAMPLE_RATE), 0.0f, 1.0f);
  }
  /// Verbunden, aber es kommt gar kein Ton an
  bool is_silent() const {
    return this->up_ && !this->hearing_ && this->started_ + this->elapsed_ - this->up_since_ > NO_AUDIO_MS;
  }
  float worst() const { return this->worst_; }
  float rssi() const { return this->rssi_; }
  float weakest() const { return this->weakest_; }
  uint32_t drops() const { return this->drops_; }
  uint32_t elapsed_ms() const { return this->elapsed_; }
  bool connected() const { return this->up_; }

  /// Wie es gerade ist
  Verdict now_verdict() const {
    if (this->elapsed_ == 0 && !this->running_)
      return Verdict::NONE;
    if (!this->up_)
      return this->ever_up_ || this->elapsed_ > NO_AUDIO_MS ? Verdict::BAD : Verdict::MEASURING;
    if (!this->hearing_)
      return this->busy_ ? Verdict::BUSY : this->is_silent() ? Verdict::BAD : Verdict::MEASURING;
    return this->filled_ < WINDOW_S ? Verdict::MEASURING : judge_(this->missing());
  }
  /// Ergebnis der ganzen Messung: das schlechteste Fenster, ein Abriss ist immer "reicht nicht"
  Verdict total_verdict() const {
    if (this->drops_ > 0)
      return Verdict::BAD;
    const Verdict now = this->now_verdict();
    if (this->worst_ >= 1)
      return Verdict::BAD;
    return now == Verdict::BAD || this->filled_ < WINDOW_S ? now : judge_(this->worst_);
  }

 protected:
  static Verdict judge_(float missing) {
    if (missing < GOOD_MISSING)
      return Verdict::GOOD;
    return missing <= TIGHT_MISSING ? Verdict::TIGHT : Verdict::BAD;
  }
  void restart_window_() {
    this->filled_ = this->next_ = 0;
    this->pending_ = 0;
  }

  bool running_{false};
  bool up_{false};
  bool ever_up_{false};
  bool hearing_{false};
  bool busy_{false};
  uint32_t started_{0};
  uint32_t elapsed_{0};
  uint32_t up_since_{0};
  uint32_t bucket_at_{0};
  uint32_t pending_{0};
  uint32_t buckets_[WINDOW_S]{};
  size_t next_{0};
  size_t filled_{0};
  uint32_t drops_{0};
  float worst_{0};
  float rssi_{0};
  float weakest_{0};
};

}  // namespace esphome::elternstation
