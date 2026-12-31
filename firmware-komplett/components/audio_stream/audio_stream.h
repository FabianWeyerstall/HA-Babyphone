#pragma once
// Aus github.com/aukeboskma/esp32-babyfoon (MIT, siehe LICENSE.esp32-babyfoon.md), Version 2.3.0.
//
// Der Kern: Mikrofon, Filter, Geraeuscherkennung, Testgeraeusche und Zuhoererplaetze. Kennt weder WLAN noch Bluetooth
// noch Home Assistant. Die Wege nach draussen holen sich hier ab, was sie brauchen:
//   App und Elternstation  Komponente babyphone (wlan_server, live_ble)
//   Home Assistant         packages/home-assistant.yaml, fuer den Ton die Komponente ha_audio

#ifdef USE_ESP32

#include "esphome/components/microphone/microphone_source.h"
#include "esphome/components/ring_buffer/ring_buffer.h"
#include "esphome/components/sensor/sensor.h"
#include "esphome/core/automation.h"
#include "esphome/core/component.h"
#include "esphome/core/hal.h"

#include "adpcm.h"
#include "noise_gate.h"
#include "sound_detector.h"
#include "test_sound.h"

#include <atomic>
#include <cmath>
#include <functional>
#include <memory>
#include <mutex>
#include <span>
#include <vector>

namespace esphome::audio_stream {

class TuneTrigger : public Trigger<> {};

class ThresholdTrigger : public Trigger<float> {};
class GateTrigger : public Trigger<bool> {};

static const uint8_t MAX_LISTENERS = 8;
static const uint8_t MAX_SOUND_EVENTS = 16;

struct SoundEvent {
  uint32_t id{0};
  uint32_t at_ms{0};
  float db{0};
};

/// Auf welchem Weg jemand zuhoert. WLAN und Bluetooth teilen sich die Antenne, deshalb ist das nicht egal.
enum class Via : uint8_t { WIFI, BLUETOOTH };

struct Listener {
  std::shared_ptr<ring_buffer::RingBuffer> buffer;  // leer: Platz frei
  Via via{Via::WIFI};
  bool adpcm{false};  // bekommt fertige Bloecke (adpcm.h) statt Abtastwerten
};

class AudioStreamComponent : public Component {
 public:
  void setup() override;
  void loop() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::AFTER_WIFI; }

  void set_microphone_source(microphone::MicrophoneSource *source) { this->mic_source_ = source; }
  void set_max_clients(uint8_t n) { this->max_clients_ = n; }
  void set_buffer_duration(uint32_t ms) { this->buffer_ms_ = ms; }
  void set_clients_sensor(sensor::Sensor *s) { this->clients_sensor_ = s; }

  /// Ruisonderdrukking (noise gate): onder deze grens wordt de stream stil.
  void set_gate_enabled(bool on) { this->gate_enabled_ = on; }
  void set_gate_threshold(float db) { this->gate_threshold_db_ = db; }
  void set_gate_hold(uint32_t ms) { this->gate_hold_ms_ = ms; }
  /// Brom-filter: hoogdoorlaatfilter (0 = uit). Haalt 50 Hz netbrom en lage dreun weg.
  void set_high_pass(float hz) { this->high_pass_hz_ = hz; }

  /// Drempel voor "geluid" (in dB)
  void set_sound_threshold(float db) { this->sound_threshold_db_ = db; }
  /// Wordt afgevuurd als de app om "ruis inmeten" vraagt
  void add_tune_trigger(Trigger<> *t) { this->tune_trigger_ = t; }

  void add_threshold_trigger(Trigger<float> *t) { this->threshold_trigger_ = t; }
  void add_gate_trigger(Trigger<bool> *t) { this->gate_trigger_ = t; }
  /// Umrechnung dBFS -> ungefährer Schallpegel in dB (abhängig von Mikrofon und gain_factor)
  void set_level_offset(float db) { this->level_offset_db_ = db; }

  /// Geräuscherkennung (läuft immer, auch ohne Zuhörer)
  float get_level_db() const { return this->level_db_.load(); }
  /// Derselbe Pegel, fuer Anzeigen beruhigt
  float get_shown_level_db() const { return this->shown_level_db_.load(); }
  bool has_wifi_listeners() const { return this->wifi_listeners_.load() > 0; }
  /// Zuhoerer insgesamt, auf allen Wegen
  uint8_t listener_count() const { return this->listener_count_.load(); }
  uint8_t max_listeners() const { return this->max_clients_; }
  float get_sound_threshold() const { return this->sound_threshold_db_.load(); }
  uint32_t sample_rate() const { return this->sample_rate_; }
  /// Zufaellig je Start: Danach zaehlen die Meldungen wieder ab 1
  uint32_t boot_id() const { return this->boot_id_; }

  /// Alle Meldungen nach `last_id`, hoechstens die letzten MAX_SOUND_EVENTS; `last_id` rueckt weiter
  std::vector<SoundEvent> sounds_since(uint32_t &last_id);
  /// Fuer YAML: true, wenn es seit `last_id` etwas Neues gab. `db` ist die Lautstaerke der letzten Meldung.
  bool take_sound(uint32_t &last_id, float &db);

  /// Mithoeren (16 bit mono). -1, wenn alle Plaetze belegt sind. Ist jemand zu langsam, faellt das Aelteste weg.
  /// Verdichtet passt in denselben Speicher viermal so viel Vorrat. Dann nur in ganzen Bloecken lesen.
  int open_listener(Via via, bool adpcm = false);
  /// Reicht der Speicher fuer noch eine Verbindung? Ganz ohne Reserve stuerzt das Babyphone ab.
  static bool has_memory(size_t extra = 0);
  /// Wartet bei knappem Speicher kurz, damit der Funk erst loswird, was sich schon staut. Hoechstens `limit_ms`.
  static void wait_for_memory(uint32_t limit_ms);
  void close_listener(int handle);
  /// Liest genau `len` Bytes oder nichts
  bool read_listener(int handle, uint8_t *out, size_t len);
  /// Liest bis zu `len` Bytes und wartet darauf. Nicht in der Hauptschleife benutzen.
  size_t wait_listener(int handle, uint8_t *out, size_t len, uint32_t wait_ms);
  /// Zuhoerer bekommen Stille, solange jemand hineinspricht und kurz danach
  void set_muted(bool on, uint32_t tail_ms = 0);

  void request_threshold(float db) { this->requested_threshold_ = db; }
  void request_gate(bool on) { this->requested_gate_ = on ? 1 : 0; }
  void request_tune() { this->tune_requested_ = true; }

  /// false: Mikrofon gar nicht erst starten (rundes Display als Elternstation). Vor setup() aufrufen.
  void set_active(bool on) { this->active_ = on; }
  bool is_active() const { return this->active_; }
  /// "ok", "silent" (Leitung tot, nur konstante Werte) oder "stalled" (Mikrofontreiber liefert nichts mehr)
  const char *mic_state() const;
  /// Fuer Home Assistant: Das Mikrofon liefert nichts mehr
  bool has_mic_fault() const { return this->mic_state()[0] != 'o'; }
  /// Haengt das Mikrofon mitten im Geraeusch, bliebe es sonst fuer immer laut
  bool is_sound_active() const;

  /// Testgeräusch statt Mikrofon: so viele Geräusche nacheinander. Während eines Tests ohne Wirkung.
  void play_test(uint8_t cries) { this->test_requested_ = cries; }
  /// Vier Geräusche mit etwa 20, 55, 65 und 80 dB
  void play_level_test() { this->test_requested_ = LEVEL_TEST; }
  /// Die Taste am Geraet kann gerade etwas anderes bedeuten (Koppeln). Dann loest sie keinen Test aus.
  void set_button_taken(std::function<bool()> taken) { this->button_taken_ = std::move(taken); }
  bool is_button_free() const { return !this->button_taken_ || !this->button_taken_(); }

  bool is_gate_enabled() const { return this->gate_enabled_; }
  float get_gate_threshold() const { return this->gate_threshold_db_; }

 protected:
  void apply_gate_(std::span<const uint8_t> in, std::vector<uint8_t> &out);
  void apply_high_pass_(std::span<const uint8_t> in, std::vector<uint8_t> &out);
  void setup_high_pass_();
  void detect_sound_(std::span<const uint8_t> data);
  void watch_mic_(std::span<const uint8_t> data);
  bool fill_test_(size_t bytes);
  std::function<bool()> button_taken_;
  std::atomic<uint32_t> mic_data_ms_{0};   // zuletzt Daten bekommen
  std::atomic<uint32_t> mic_alive_ms_{0};  // zuletzt echtes Rauschen oder Ton
  std::shared_ptr<ring_buffer::RingBuffer> buffer_of_(int handle);

  microphone::MicrophoneSource *mic_source_{nullptr};
  sensor::Sensor *clients_sensor_{nullptr};
  uint8_t max_clients_{2};
  uint32_t buffer_ms_{500};

  Listener listeners_[MAX_LISTENERS];
  std::mutex listeners_mutex_;
  std::atomic<uint8_t> listener_count_{0};
  std::atomic<uint8_t> wifi_listeners_{0};
  bool active_{true};
  int last_published_{-1};
  bool mic_started_{false};

  uint32_t sample_rate_{16000};

  std::atomic<bool> gate_enabled_{false};
  std::atomic<float> gate_threshold_db_{-40.0f};
  uint32_t gate_hold_ms_{2500};
  uint32_t gate_fed_at_{0};
  NoiseGate gate_;
  float gate_gain_{1.0f};
  std::vector<uint8_t> gated_;

  // Verdichten, einmal fuer alle, die es wollen. Nur im Mikrofon-Callback benutzt.
  void send_adpcm_(std::span<const uint8_t> data, std::shared_ptr<ring_buffer::RingBuffer> *targets);
  Adpcm adpcm_;
  std::array<int16_t, ADPCM_SAMPLES> adpcm_in_;
  size_t adpcm_have_{0};

  std::atomic<float> sound_threshold_db_{60.0f};
  float level_offset_db_{0.0f};
  SoundDetector detector_;
  std::atomic<float> level_db_{0.0f};
  std::atomic<float> shown_level_db_{0.0f};
  std::atomic<bool> sound_active_{false};
  static constexpr uint8_t LEVEL_TEST = 255;
  std::atomic<uint8_t> test_requested_{0};  // kommt aus der Hauptschleife
  TestSound test_;                          // nur im Mikrofon-Callback benutzt
  std::vector<uint8_t> test_buffer_;
  std::atomic<bool> testing_{false};        // Test samt Nachlauf
  SoundEvent events_[MAX_SOUND_EVENTS];
  uint32_t last_event_id_{0};
  std::mutex events_mutex_;
  uint32_t boot_id_{0};

  // Änderungen aus der App, angewendet in der Hauptschleife
  Trigger<float> *threshold_trigger_{nullptr};
  Trigger<bool> *gate_trigger_{nullptr};
  std::atomic<float> requested_threshold_{NAN};
  std::atomic<int8_t> requested_gate_{-1};

  // Hoogdoorlaatfilter: twee Butterworth-biquads achter elkaar (4e orde, 24 dB/octaaf)
  float high_pass_hz_{0.0f};
  struct Biquad {
    float b0{1}, b1{0}, b2{0}, a1{0}, a2{0};
    float z1{0}, z2{0};
  };
  Biquad hp_[2];
  std::vector<uint8_t> filtered_;
  Trigger<> *tune_trigger_{nullptr};
  std::atomic<bool> tune_requested_{false};

  std::atomic<bool> muted_{false};
  std::atomic<uint32_t> mute_from_{0};
  std::atomic<uint32_t> mute_tail_ms_{0};  // 0: nicht mehr stumm
  bool is_muted_(uint32_t now);

  uint32_t memory_checked_{0};
  size_t least_memory_{SIZE_MAX};
};

}  // namespace esphome::audio_stream

#endif
