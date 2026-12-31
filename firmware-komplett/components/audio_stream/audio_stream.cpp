#include "audio_stream.h"

#ifdef USE_ESP32

#include "esphome/core/hal.h"
#include "esphome/core/log.h"

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <esp_heap_caps.h>
#include <esp_random.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace esphome::audio_stream {

static const char *const TAG = "audio_stream";

// ---------------------------------------------------------------------
void AudioStreamComponent::setup() {
  this->sample_rate_ = this->mic_source_->get_audio_stream_info().get_sample_rate();
  this->detector_.configure(this->sample_rate_, this->level_offset_db_);
  this->boot_id_ = esp_random();
  if (!this->active_)
    return;

  // Microfoondata naar de buffer van elke verbonden luisteraar kopieren.
  // RingBuffer::write overschrijft de oudste data als hij vol is: bij een
  // trage verbinding hoor je dus het nu, niet een steeds grotere vertraging.
  // Hier moeglichst keinen Speicher anfordern: Ist gerade keiner frei, stuerzt das Babyphone ab.
  // Der Platz fuer ein Stueck Ton wird deshalb gleich hier belegt.
  for (auto *buffer : {&this->filtered_, &this->gated_, &this->test_buffer_})
    buffer->reserve(2048);
  this->mic_source_->add_data_callback([this](const microphone::AudioCapture &capture) {
    this->watch_mic_(capture.data);
    // Ein Testgeräusch ersetzt das Mikrofon ganz am Anfang und durchläuft so den echten Weg
    std::span<const uint8_t> src = capture.data;
    if (this->fill_test_(src.size()))
      src = this->test_buffer_;
    if (this->high_pass_hz_ > 0.0f) {
      this->apply_high_pass_(src, this->filtered_);
      src = this->filtered_;
    }
    this->detect_sound_(src);

    std::shared_ptr<ring_buffer::RingBuffer> targets[MAX_LISTENERS], packed[MAX_LISTENERS];
    bool any = false, any_packed = false;
    {
      std::lock_guard<std::mutex> lock(this->listeners_mutex_);
      for (uint8_t i = 0; i < MAX_LISTENERS; i++) {
        const auto &l = this->listeners_[i];
        (l.adpcm ? packed : targets)[i] = l.buffer;
        any |= l.buffer != nullptr;
        any_packed |= l.adpcm && l.buffer != nullptr;
      }
    }
    if (!any)
      return;  // niemand luistert: geen werk doen

    const uint32_t now_ms = millis();
    if (this->is_muted_(now_ms)) {
      // Beim Hineinsprechen Stille schicken, sonst hoert man sich selbst
      this->gated_.assign(src.size(), 0);
      this->gate_gain_ = 0.0f;
      src = this->gated_;
    } else if (this->gate_enabled_.load()) {
      this->apply_gate_(src, this->gated_);
      src = this->gated_;
    } else {
      this->gate_gain_ = 1.0f;
    }
    for (auto &rb : targets) {
      if (rb != nullptr)
        rb->write(src.data(), src.size());
    }
    if (any_packed) {
      this->send_adpcm_(src, packed);
    } else {
      this->adpcm_have_ = 0;
    }
  });

  this->setup_high_pass_();

  // De microfoon blijft altijd aan (de geluidssensor gebruikt hem ook).
  this->mic_source_->start();

}

// Hoogdoorlaatfilter: twee identieke 2e-orde Butterworth-secties (RBJ-formules).
// Bij 150 Hz: 50 Hz netbrom ~ -38 dB, 100 Hz ~ -14 dB; huilen (300+ Hz) blijft.
void AudioStreamComponent::setup_high_pass_() {
  if (this->high_pass_hz_ <= 0.0f)
    return;
  const float fs = (float) this->sample_rate_;
  const float w0 = 2.0f * (float) M_PI * this->high_pass_hz_ / fs;
  const float cosw = std::cos(w0);
  const float alpha = std::sin(w0) / (2.0f * 0.70710678f);
  const float a0 = 1.0f + alpha;
  for (auto &bq : this->hp_) {
    bq.b0 = ((1.0f + cosw) / 2.0f) / a0;
    bq.b1 = (-(1.0f + cosw)) / a0;
    bq.b2 = ((1.0f + cosw) / 2.0f) / a0;
    bq.a1 = (-2.0f * cosw) / a0;
    bq.a2 = (1.0f - alpha) / a0;
    bq.z1 = bq.z2 = 0.0f;
  }
}

void AudioStreamComponent::apply_high_pass_(std::span<const uint8_t> in, std::vector<uint8_t> &out) {
  const size_t n = in.size() / 2;
  out.resize(n * 2);
  const int16_t *src = reinterpret_cast<const int16_t *>(in.data());
  int16_t *dst = reinterpret_cast<int16_t *>(out.data());
  for (size_t i = 0; i < n; i++) {
    float x = (float) src[i];
    for (auto &bq : this->hp_) {
      // Transposed direct form II
      float y = bq.b0 * x + bq.z1;
      bq.z1 = bq.b1 * x - bq.a1 * y + bq.z2;
      bq.z2 = bq.b2 * x - bq.a2 * y;
      x = y;
    }
    if (x > 32767.0f)
      x = 32767.0f;
    else if (x < -32768.0f)
      x = -32768.0f;
    dst[i] = (int16_t) x;
  }
}

// Ruisonderdrukking: is het stukje geluid zachter dan de grens (en al even
// stil), dan fade de stream naar stilte. Boven de grens direct weer open.
// Er blijft altijd data komen, dus de app ziet geen "verbinding kwijt".
void AudioStreamComponent::apply_gate_(std::span<const uint8_t> in, std::vector<uint8_t> &out) {
  const size_t n = in.size() / 2;
  out.resize(n * 2);
  const int16_t *src = reinterpret_cast<const int16_t *>(in.data());
  int16_t *dst = reinterpret_cast<int16_t *>(out.data());

  double sum = 0;
  for (size_t i = 0; i < n; i++)
    sum += (double) src[i] * src[i];
  double rms = n > 0 ? std::sqrt(sum / n) : 0.0;
  float db = 20.0f * std::log10(std::max(rms, 1.0) / 32768.0);

  const uint32_t now = millis();
  // Was laut genug für einen Alarm ist, darf nie stumm bleiben, auch wenn jemand die Alarmschwelle später senkt
  const float limit = std::min(this->gate_threshold_db_.load(), this->sound_threshold_db_.load() - this->level_offset_db_ - 3.0f);
  if (db > limit) {
    this->gate_loud_at_ = now;
    this->gate_open_ = true;
  } else if (now - this->gate_loud_at_ >= this->gate_hold_ms_) {
    this->gate_open_ = false;
  }
  const float target = this->gate_open_ ? 1.0f : 0.0f;

  const float up = 1.0f / (this->sample_rate_ * 0.01f);    // 10 ms open
  const float down = 1.0f / (this->sample_rate_ * 0.4f);   // 400 ms dicht
  float g = this->gate_gain_;
  for (size_t i = 0; i < n; i++) {
    if (g < target)
      g = std::min(target, g + up);
    else if (g > target)
      g = std::max(target, g - down);
    dst[i] = (int16_t) (src[i] * g);
  }
  this->gate_gain_ = g;
}

// Ein echtes Mikrofon rauscht immer. Bleiben alle Werte gleich, ist die Leitung ab oder das Mikrofon tot.
// Ohne diese Pruefung saehe das in der App wie ein ruhiges Zimmer aus.
void AudioStreamComponent::watch_mic_(std::span<const uint8_t> data) {
  const uint32_t now = millis();
  this->mic_data_ms_ = now;
  const auto *samples = reinterpret_cast<const int16_t *>(data.data());
  for (size_t i = 1; i < data.size() / 2; i++) {
    if (samples[i] != samples[0]) {
      this->mic_alive_ms_ = now;
      return;
    }
  }
}

void AudioStreamComponent::set_muted(bool on, uint32_t tail_ms) {
  this->mute_from_ = millis();
  this->mute_tail_ms_ = tail_ms;
  this->muted_ = on;
}

/// Beginn und Dauer statt eines Endzeitpunkts: Ein Endzeitpunkt 0 laege nach 25 Tagen Laufzeit in der Zukunft
bool AudioStreamComponent::is_muted_(uint32_t now) {
  uint32_t tail = this->mute_tail_ms_.load();
  if (this->muted_.load())
    return true;
  if (tail == 0)
    return false;
  const uint32_t passed = now - this->mute_from_.load();
  if (passed < tail || passed > UINT32_MAX - 1000)  // `now` kann eine Spur aelter sein
    return true;
  this->mute_tail_ms_.compare_exchange_strong(tail, 0);
  return false;
}

bool AudioStreamComponent::is_sound_active() const {
  if (!this->sound_active_.load())
    return false;
  const char *mic = this->mic_state();
  // Das Testgeraeusch ersetzt das Mikrofon, dann ist egal, ob von dort etwas kommt
  return strcmp(mic, "ok") == 0 || (this->testing_.load() && strcmp(mic, "silent") == 0);
}

const char *AudioStreamComponent::mic_state() const {
  if (!this->active_)
    return "ok";
  const uint32_t data = this->mic_data_ms_.load(), alive = this->mic_alive_ms_.load();
  const uint32_t now = millis();  // erst nach dem Lesen, sonst koennte die Differenz negativ werden
  if (now - data > 3000)
    return "stalled";
  return now - alive > 5000 ? "silent" : "ok";
}

bool AudioStreamComponent::fill_test_(size_t bytes) {
  const uint8_t cries = this->test_requested_.exchange(0);
  if (cries > 0 && !this->test_.settling()) {
    if (cries == LEVEL_TEST) {
      this->test_.start_levels(this->sample_rate_);
    } else {
      this->test_.start(cries, this->sample_rate_);
    }
  }
  this->testing_ = this->test_.running() || this->test_.settling();
  if (!this->test_.running()) {
    if (this->test_.settling())
      this->test_.skip(bytes / 2);
    return false;
  }
  this->test_buffer_.resize(bytes);
  auto *out = reinterpret_cast<int16_t *>(this->test_buffer_.data());
  for (size_t i = 0; i < bytes / 2; i++)
    out[i] = this->test_.next();
  return true;
}

void AudioStreamComponent::detect_sound_(std::span<const uint8_t> data) {
  const auto *samples = reinterpret_cast<const int16_t *>(data.data());
  const bool event = this->detector_.process(samples, data.size() / 2, this->sound_threshold_db_.load());
  this->level_db_ = this->detector_.level_db();
  this->shown_level_db_ = this->detector_.shown_db();
  this->sound_active_ = this->detector_.active();
  if (event) {
    std::lock_guard<std::mutex> lock(this->events_mutex_);
    SoundEvent &e = this->events_[this->last_event_id_ % MAX_SOUND_EVENTS];
    e.id = ++this->last_event_id_;
    e.at_ms = millis();
    e.db = this->detector_.event_db();
  }
}

void AudioStreamComponent::loop() {
  const float threshold = this->requested_threshold_.exchange(NAN);
  if (!std::isnan(threshold)) {
    this->sound_threshold_db_ = threshold;
    if (this->threshold_trigger_ != nullptr)
      this->threshold_trigger_->trigger(threshold);
  }
  const int8_t gate = this->requested_gate_.exchange(-1);
  if (gate >= 0) {
    this->gate_enabled_ = gate == 1;
    if (this->gate_trigger_ != nullptr)
      this->gate_trigger_->trigger(gate == 1);
  }

  if (this->tune_requested_.exchange(false) && this->tune_trigger_ != nullptr)
    this->tune_trigger_->trigger();

  // Wie knapp war es seit dem Start? Nur melden, wenn es knapper wurde als je zuvor.
  const uint32_t now = millis();
  if (now - this->memory_checked_ >= 10 * 1000) {
    this->memory_checked_ = now;
    const size_t least = heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL);
    if (least + 1024 <= this->least_memory_) {
      this->least_memory_ = least;
      ESP_LOGI(TAG, "Kleinster freier Speicher seit dem Start: %u, jetzt %u, groesster Block %u", (unsigned) least,
               (unsigned) heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
               (unsigned) heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
    }
  }

  int n = this->listener_count_.load();
  if (n != this->last_published_) {
    this->last_published_ = n;
    ESP_LOGI(TAG, "Zuhoerer: %d", n);
    if (this->clients_sensor_ != nullptr)
      this->clients_sensor_->publish_state(n);
  }
}

void AudioStreamComponent::dump_config() {
  ESP_LOGCONFIG(TAG,
                "Mikrofon (Kern):\n"
                "  Max luisteraars: %u\n"
                "  Sample rate: %u Hz, 16 bit mono\n"
                "  Buffer: %u ms\n"
                "  Ruisonderdrukking: %s (grens %.0f dB)\n"
                "  Bromfilter: %.0f Hz",
                this->max_clients_, (unsigned) this->sample_rate_,
                (unsigned) this->buffer_ms_, this->gate_enabled_.load() ? "aan" : "uit", this->gate_threshold_db_.load(),
                this->high_pass_hz_);
}

// ---------------------------------------------------------------------
//  Meldungen
// ---------------------------------------------------------------------
std::vector<SoundEvent> AudioStreamComponent::sounds_since(uint32_t &last_id) {
  std::lock_guard<std::mutex> lock(this->events_mutex_);
  const uint32_t oldest = this->last_event_id_ > MAX_SOUND_EVENTS ? this->last_event_id_ - MAX_SOUND_EVENTS : 0;
  std::vector<SoundEvent> fresh;
  for (uint32_t id = std::max(last_id, oldest) + 1; id <= this->last_event_id_; id++)
    fresh.push_back(this->events_[(id - 1) % MAX_SOUND_EVENTS]);
  last_id = this->last_event_id_;
  return fresh;
}

bool AudioStreamComponent::take_sound(uint32_t &last_id, float &db) {
  const auto fresh = this->sounds_since(last_id);
  if (!fresh.empty())
    db = fresh.back().db;
  return !fresh.empty();
}

// ---------------------------------------------------------------------
//  Zuhoerer
// ---------------------------------------------------------------------
static constexpr size_t MEMORY_RESERVE = 16 * 1024;      // stockt der Funk, braucht jede Verbindung bis zu 5,7 KB
static constexpr size_t PACKED_BUFFER = 40 * ADPCM_BLOCK;  // 1,3 s

bool AudioStreamComponent::has_memory(size_t extra) {
  return heap_caps_get_free_size(MALLOC_CAP_INTERNAL) >= MEMORY_RESERVE + extra;
}

void AudioStreamComponent::wait_for_memory(uint32_t limit_ms) {
  for (uint32_t waited = 0; waited < limit_ms && !has_memory(); waited += 20)
    vTaskDelay(pdMS_TO_TICKS(20));
}

int AudioStreamComponent::open_listener(Via via, bool adpcm) {
  // 16 bit mono = 2 bytes per sample
  size_t size = adpcm ? PACKED_BUFFER : (size_t) this->sample_rate_ * 2 * this->buffer_ms_ / 1000 & ~(size_t) 1;
  std::lock_guard<std::mutex> lock(this->listeners_mutex_);
  if (!this->active_ || this->listener_count_.load() >= this->max_clients_)
    return -1;
  if (!has_memory(size)) {
    ESP_LOGW(TAG, "Zu wenig Speicher fuer einen weiteren Zuhoerer (%u frei)",
             (unsigned) heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    return -1;
  }
  for (uint8_t i = 0; i < MAX_LISTENERS; i++) {
    auto &l = this->listeners_[i];
    if (l.buffer != nullptr)
      continue;
    l.buffer = ring_buffer::RingBuffer::create(size);
    if (l.buffer == nullptr)  // kein so grosses Stueck am Block frei: lieber weniger Vorrat als gar nicht
      l.buffer = ring_buffer::RingBuffer::create(size / 2);
    if (l.buffer == nullptr)
      return -1;
    l.via = via;
    l.adpcm = adpcm;
    if (via == Via::WIFI)
      this->wifi_listeners_++;
    this->listener_count_++;
    ESP_LOGI(TAG, "Zuhoerer %u%s, freier Speicher %u, groesster Block %u", i, adpcm ? " (verdichtet)" : "",
             (unsigned) heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned) heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
    return i;
  }
  return -1;
}

void AudioStreamComponent::send_adpcm_(std::span<const uint8_t> data, std::shared_ptr<ring_buffer::RingBuffer> *targets) {
  const auto *samples = reinterpret_cast<const int16_t *>(data.data());
  for (size_t left = data.size() / 2; left > 0;) {
    const size_t n = std::min(left, ADPCM_SAMPLES - this->adpcm_have_);
    std::copy_n(samples, n, this->adpcm_in_.begin() + this->adpcm_have_);
    samples += n;
    left -= n;
    this->adpcm_have_ += n;
    if (this->adpcm_have_ < ADPCM_SAMPLES)
      return;
    this->adpcm_have_ = 0;
    // Immer ganze Bloecke, und der Vorrat ist ein Vielfaches davon: So faellt bei Stau auch nur Ganzes weg
    const auto block = adpcm_block(this->adpcm_, this->adpcm_in_.data());
    for (uint8_t i = 0; i < MAX_LISTENERS; i++) {
      if (targets[i] != nullptr)
        targets[i]->write(block.data(), block.size());
    }
  }
}

void AudioStreamComponent::close_listener(int handle) {
  std::shared_ptr<ring_buffer::RingBuffer> old;  // letzten Verweis erst nach der Sperre freigeben
  std::lock_guard<std::mutex> lock(this->listeners_mutex_);
  auto &l = this->listeners_[handle];
  old.swap(l.buffer);
  if (old == nullptr)
    return;
  if (l.via == Via::WIFI)
    this->wifi_listeners_--;
  this->listener_count_--;
}

std::shared_ptr<ring_buffer::RingBuffer> AudioStreamComponent::buffer_of_(int handle) {
  std::lock_guard<std::mutex> lock(this->listeners_mutex_);
  return this->listeners_[handle].buffer;
}

bool AudioStreamComponent::read_listener(int handle, uint8_t *out, size_t len) {
  const auto rb = this->buffer_of_(handle);
  return rb != nullptr && rb->available() >= len && rb->read(out, len, 0) == len;
}

size_t AudioStreamComponent::wait_listener(int handle, uint8_t *out, size_t len, uint32_t wait_ms) {
  const auto rb = this->buffer_of_(handle);
  return rb == nullptr ? 0 : rb->read(out, len, pdMS_TO_TICKS(wait_ms));
}

}  // namespace esphome::audio_stream

#endif
