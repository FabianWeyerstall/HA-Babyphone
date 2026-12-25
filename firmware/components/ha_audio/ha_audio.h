#pragma once

#ifdef USE_ESP32

#include "audio_server.h"

#include "esphome/core/component.h"

namespace esphome::ha_audio {

/// Schluessel und Adresse; der Server selbst steht in audio_server.*
class HaAudioComponent final : public Component {
 public:
  void setup() override;
  void loop() override { this->server_.loop(); }
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::AFTER_WIFI; }

  void set_stream(audio_stream::AudioStreamComponent *stream) { this->server_.set_stream(stream); }
  void set_port(uint16_t port) { this->port_ = port; }
  void set_enabled(bool on) { this->server_.set_enabled(on); }
  bool is_enabled() const { return this->server_.is_enabled(); }
  /// Adresse samt Schluessel fuer go2rtc. Leer, solange ausgeschaltet oder ohne Netz.
  std::string url();

 protected:
  AudioServer server_;
  uint16_t port_{8081};
};

}  // namespace esphome::ha_audio

#endif
