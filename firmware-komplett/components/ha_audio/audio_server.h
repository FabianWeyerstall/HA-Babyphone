#pragma once
// GET /audio.wav?key=... und sonst nichts, mit &format=adpcm auf ein Viertel verdichtet. Ohne ESPHome-Abhaengigkeiten ausser Log, laeuft auch im Simulator.

#include "esphome/components/audio_stream/audio_stream.h"

#include <atomic>
#include <string>

namespace esphome::ha_audio {

class AudioServer {
 public:
  static constexpr uint8_t MAX_CONNECTIONS = 2;

  void set_stream(audio_stream::AudioStreamComponent *stream) { this->stream_ = stream; }
  void begin(uint16_t port, const std::string &key) {
    this->port_ = port;
    this->key_ = key;
  }
  const std::string &key() const { return this->key_; }
  /// Aus: Der Port ist zu, laufende Verbindungen enden
  void set_enabled(bool on) { this->enabled_ = on; }
  bool is_enabled() const { return this->enabled_.load(); }
  /// Aus der Hauptschleife: startet den Server, sobald er gebraucht wird
  void loop();

 protected:
  static void server_task_(void *param);
  static void client_task_(void *param);
  void run_();
  void serve_(int sock);

  audio_stream::AudioStreamComponent *stream_{nullptr};
  uint16_t port_{8081};
  std::string key_;
  std::atomic<bool> enabled_{false};
  std::atomic<bool> running_{false};
  std::atomic<uint8_t> connections_{0};
};

}  // namespace esphome::ha_audio
