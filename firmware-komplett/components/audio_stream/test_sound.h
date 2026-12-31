#pragma once
// Künstliches Weinen zum Testen ohne Mikrofon. Bewusst ohne ESPHome-Abhängigkeiten,
// das simulierte Babyphone benutzt es ebenfalls.

#include <algorithm>
#include <array>
#include <cstdint>

namespace esphome::audio_stream {

/// Eine Sinusperiode in 256 Schritten, Werte bis 32767 (Taylorreihe, damit sie der Compiler berechnet)
constexpr std::array<int16_t, 256> make_sine_table() {
  std::array<int16_t, 256> table{};
  for (int i = 0; i < 256; i++) {
    const int k = i < 128 ? i : i - 128;  // zweite Hälfte ist die erste mit umgekehrtem Vorzeichen
    const double x = 3.14159265358979 * (k <= 64 ? k : 128 - k) / 128, q = x * x;
    const double y = x * (1 - q / 6 * (1 - q / 20 * (1 - q / 42 * (1 - q / 72))));
    table[i] = (int16_t) ((i < 128 ? y : -y) * 32767);
  }
  return table;
}
inline constexpr std::array<int16_t, 256> SINE_TABLE = make_sine_table();

/// Auf- und abschwellender Ton um 500 Hz, mit level_offset 108 etwa 78 dB.
/// Rechnet nur mit ganzen Zahlen: Eine volle Schwingung entspricht dem Überlauf von uint32_t.
class CrySound {
 public:
  explicit CrySound(uint32_t sample_rate = 16000)
      : tone_(step_(5000, sample_rate)), vibrato_(step_(50, sample_rate)), swell_(step_(12, sample_rate)) {}

  static constexpr uint32_t NORMAL_PEAK = 1700 << 8;

  /// peak: Spitzenwert in 1/256, damit auch sehr leise Töne stimmen
  int16_t at(uint32_t n, uint32_t peak = NORMAL_PEAK) const {
    const int32_t swell = 18022 + ((sine_(n * this->swell_) * 14746) >> 15);  // 0,55 + 0,45 * sin
    const int32_t volume = (int32_t) (((int64_t) peak * swell) >> 15);
    const uint32_t bend = (uint32_t) (sine_(n * this->vibrato_) * 41722);                     // +/- 2 rad
    return (int16_t) (((int64_t) volume * sine_(n * this->tone_ + bend) + (1 << 22)) >> 23);
  }

 protected:
  static uint32_t step_(uint32_t deci_hz, uint32_t sample_rate) {
    return (uint32_t) (((uint64_t) deci_hz << 32) / (10ULL * sample_rate));
  }
  /// Zwischen den Tabellenwerten gerade verbunden. Ohne das springt der Ton in kleinen Stufen und klingt kratzig.
  static int32_t sine_(uint32_t phase) {
    const int32_t a = SINE_TABLE[phase >> 24], b = SINE_TABLE[((phase >> 24) + 1) & 255];
    return a + ((b - a) * (int32_t) (phase >> 9 & 0x7FFF) >> 15);
  }

  uint32_t tone_, vibrato_, swell_;
};

/// Ablauf eines Tests: ein oder mehrere Geräusche mit fast stillen Pausen
class TestSound {
 public:
  static constexpr uint32_t CRY_SECONDS = 3;
  // Länger als SoundDetector::HOLD_MS, damit jedes Geräusch eine eigene Meldung ergibt
  static constexpr uint32_t PAUSE_SECONDS = 13;

  /// Lautstärketest: etwa 20, 55, 65 und 80 dB. Die Stufen der App liegen bei 50, 60 und 70 dB,
  /// also melden sich Hoch, Mittel und Niedrig genau 3-, 2- und 1-mal.
  static constexpr std::array<uint32_t, 4> LEVEL_PEAKS{430, 27100, 85800, 482700};

  void start_levels(uint32_t sample_rate) {
    this->start(LEVEL_PEAKS.size(), sample_rate);
    this->levels_ = true;
  }

  void start(uint8_t cries, uint32_t sample_rate) {
    this->levels_ = false;
    this->cry_ = CrySound(sample_rate);
    this->cycle_ = (CRY_SECONDS + PAUSE_SECONDS) * sample_rate;
    this->loud_ = CRY_SECONDS * sample_rate;
    this->pos_ = 0;
    this->end_ = cries == 0 ? 0 : (cries * (CRY_SECONDS + PAUSE_SECONDS) - PAUSE_SECONDS) * sample_rate;
  }

  bool running() const { return this->pos_ < this->end_; }

  /// Nach dem letzten Geräusch: Erst wenn die Erkennung wieder ruht, ergibt ein neuer Test eine eigene Meldung
  bool settling() const { return this->pos_ < this->end_ + this->cycle_ - this->loud_; }
  void skip(uint32_t samples) { this->pos_ += samples; }

  int16_t next() {
    const uint32_t index = this->pos_ / this->cycle_;
    const uint32_t in_cycle = this->pos_++ % this->cycle_;
    // Leises Rauschen von etwa 35 dB, beim Lautstärketest etwa 16 dB, damit auch das leiseste Geräusch herauskommt
    this->noise_ = this->noise_ * 1664525u + 1013904223u;
    int32_t v = this->levels_ ? (int32_t) ((this->noise_ >> 16) * 3 >> 16) - 1
                              : (int32_t) ((this->noise_ >> 16) * 25 >> 16) - 12;
    if (in_cycle < this->loud_) {
      // Weich ein- und ausblenden (16 ms bei 16 kHz), sonst knackt es am Anfang und am Ende
      const uint32_t fade = std::min<uint32_t>({in_cycle, this->loud_ - 1 - in_cycle, 256u});
      const uint32_t peak = this->levels_ ? LEVEL_PEAKS[index % LEVEL_PEAKS.size()] : CrySound::NORMAL_PEAK;
      v += this->cry_.at(in_cycle, peak * fade >> 8);
    }
    return (int16_t) v;
  }

 protected:
  CrySound cry_;
  bool levels_{false};
  uint32_t cycle_{0};
  uint32_t loud_{0};
  uint32_t pos_{0};
  uint32_t end_{0};
  uint32_t noise_{1};
};

}  // namespace esphome::audio_stream
