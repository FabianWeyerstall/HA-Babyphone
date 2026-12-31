#include "playback.h"

#include "esphome/core/defines.h"
#ifdef USE_STATION_SPEAKER

#include "esphome/components/audio/audio.h"
#include "esphome/core/hal.h"

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <algorithm>
#include <cmath>

namespace esphome::elternstation {

static constexpr size_t BYTES_PER_MS = 32;                  // 16 kHz, 16 Bit
static constexpr size_t BUFFER = 3000 * BYTES_PER_MS;
// Vorrat, damit Funkluecken nicht zu hoeren sind. Reisst der Ton trotzdem ab, wird er groesser, wie in der iPhone-App.
// Gemessen am C3 bei schwachem WLAN: Pausen meist unter 2 s.
static constexpr size_t PREROLL_FIRST = 600 * BYTES_PER_MS;
static constexpr size_t PREROLL_MORE = 500 * BYTES_PER_MS;
static constexpr size_t PREROLL_MOST = 2100 * BYTES_PER_MS;
static constexpr uint32_t IDLE_MS = 1500;
static constexpr float GAIN = 4.0f;                         // wie die 12 dB in der iPhone-App

/// Leises lauter, Lautes weich begrenzt statt uebersteuert
static int16_t louder(int16_t in) {
  const float x = in * GAIN / 32768.0f;
  return (int16_t) (32767.0f * x / std::sqrt(1.0f + x * x));
}

bool Playback::begin(speaker::Speaker *speaker, std::function<void(bool)> amplifier,
                     std::function<void(bool)> heard) {
  this->speaker_ = speaker;
  this->amplifier_ = std::move(amplifier);
  this->heard_ = std::move(heard);
  this->speaker_->set_audio_stream_info(audio::AudioStreamInfo(16, 1, 16000));
  this->buffer_ = ring_buffer::RingBuffer::create(BUFFER);
  return this->buffer_ != nullptr &&
         xTaskCreate(Playback::task_, "eltern_laut", 4096, this, 7, nullptr) == pdPASS;
}

size_t Playback::feed(const uint8_t *data, size_t len, uint32_t wait_ms) {
  int16_t out[256];
  len = std::min(len & ~size_t(1), sizeof(out));
  if (this->tone_.load())
    return len;  // der Signalton geht vor
  const auto *in = reinterpret_cast<const int16_t *>(data);
  // Erst nachsehen, dann schreiben: Ein halb uebernommenes Stueck waere beim zweiten Mal doppelt da
  if (this->buffer_->free() < len) {
    if (wait_ms == 0)
      return 0;
    vTaskDelay(pdMS_TO_TICKS(wait_ms));
    if (this->buffer_->free() < len)
      return 0;
  }
  for (size_t i = 0; i < len / 2; i++)
    out[i] = louder(in[i]);
  this->buffer_->write_without_replacement(out, len, 0);
  return len;
}

void Playback::beep(const uint16_t (*notes)[2], size_t count) {
  // Ein noch offenes clear() wuerde den Signalton gleich wieder loeschen
  for (int i = 0; i < 25 && this->clear_.load(); i++)
    vTaskDelay(pdMS_TO_TICKS(10));
  this->tone_ = true;
  int16_t out[160];
  for (size_t n = 0; n < count; n++) {
    const size_t total = notes[n][1] * 16;
    for (size_t at = 0; at < total;) {
      const size_t part = std::min(total - at, sizeof(out) / 2);
      for (size_t i = 0; i < part; i++) {
        const size_t s = at + i;
        // weich ein- und ausblenden, sonst knackt es
        const float edge = std::min(1.0f, std::min(s, total - s) / 160.0f);
        out[i] = (int16_t) (14000 * edge * std::sin(6.2831853f * notes[n][0] * s / 16000.0f));
      }
      this->buffer_->write_without_replacement(out, part * 2, 0);
      at += part;
    }
  }
}

void Playback::loop() {
  const bool on = this->sounding_.load();
  if (on != this->amplifier_on_) {
    this->amplifier_on_ = on;
    this->amplifier_(on);
  }
}

void Playback::task_(void *self) { static_cast<Playback *>(self)->run_(); }

void Playback::run_() {
  uint8_t chunk[1024];
  uint32_t last = 0;
  size_t preroll = PREROLL_FIRST;
  bool playing = false;
  while (true) {
    if (this->clear_.exchange(false)) {
      this->buffer_->reset();
      this->tone_ = false;
      preroll = PREROLL_FIRST;
      if (playing)
        this->speaker_->stop();
      playing = false;
    }
    const size_t ready = this->buffer_->available();
    if (!playing) {
      if (ready < preroll && !(this->tone_.load() && ready > 0)) {
        if (this->sounding_.load() && millis() - last > IDLE_MS)
          this->sounding_ = false;
        vTaskDelay(pdMS_TO_TICKS(20));
        continue;
      }
      playing = true;
      this->sounding_ = true;
      vTaskDelay(pdMS_TO_TICKS(60));  // der Verstaerker braucht einen Moment
    }
    const size_t n = this->buffer_->read(chunk, sizeof(chunk), pdMS_TO_TICKS(60));
    if (n == 0) {
      // Leer: wieder Vorrat sammeln, statt jedes Stueckchen einzeln zu spielen
      if (!this->tone_.exchange(false))
        preroll = std::min(preroll + PREROLL_MORE, PREROLL_MOST);
      playing = false;
      this->speaker_->finish();
      last = millis();
      continue;
    }
    size_t done = 0;
    while (done < n && !this->clear_.load())
      done += this->speaker_->play(chunk + done, n - done, pdMS_TO_TICKS(100));
    if (done == n && !this->tone_.load())
      this->heard_(std::all_of(chunk, chunk + n, [](uint8_t b) { return b == 0; }));
  }
}

}  // namespace esphome::elternstation

#endif
