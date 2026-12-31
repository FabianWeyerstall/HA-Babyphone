#pragma once

#ifdef USE_ESP32

#include "live_server.h"
#include "messages.h"

#include "esphome/core/hal.h"

#include "esphome/components/audio_stream/audio_stream.h"
#include "esphome/components/esp32_ble_server/ble_server.h"

namespace esphome::babyphone {

/// Verbindet LiveServer mit dem Bluetooth-Treiber und dem Mikrofon. Alles laeuft in der Hauptschleife.
class LiveBle final : public LiveRadio, public LiveSource {
 public:
  bool setup(esp32_ble_server::BLEServer *ble, audio_stream::AudioStreamComponent *stream, Messages *messages,
             const std::string &key);
  void loop(uint32_t now) { this->server_.loop(now); }
  void gatts_event_handler(esp_gatts_cb_event_t event, esp_gatt_if_t gatts_if, esp_ble_gatts_cb_param_t *param);
  LiveServer &server() { return this->server_; }

  // LiveRadio
  bool send_event(uint16_t conn, const uint8_t *data, size_t len) override;
  bool send_audio(uint16_t conn, const uint8_t *data, size_t len) override;
  void disconnect(uint16_t conn) override;
  void set_fast(uint16_t conn, bool on) override;

  // LiveSource
  std::string hello_line() override { return this->messages_->hello_line(); }
  std::string level_line() override { return this->messages_->level_line(); }
  std::string sound_lines(uint32_t &last_id) override { return this->messages_->sound_lines(last_id); }
  std::string battery_line(uint32_t &seen) override { return this->messages_->battery_line(seen); }
  void report_battery(const std::string &query) override {
    Battery battery;
    if (Battery::parse(query.c_str(), battery))
      this->messages_->batteries().report(battery, millis());
  }
  int open_audio() override { return this->stream_->open_listener(audio_stream::Via::BLUETOOTH); }
  void close_audio(int handle) override { this->stream_->close_listener(handle); }
  bool read_audio(int handle, uint8_t *out, size_t len) override {
    return this->stream_->read_listener(handle, out, len);
  }
  void request_threshold(float db) override { this->stream_->request_threshold(db); }
  void request_gate(bool on) override { this->stream_->request_gate(on); }
  void request_tune() override { this->stream_->request_tune(); }

 protected:
  bool notify_(uint16_t conn, uint16_t handle, const uint8_t *data, size_t len, uint8_t max_waiting);

  LiveServer server_;
  esp32_ble_server::BLEServer *ble_{nullptr};
  audio_stream::AudioStreamComponent *stream_{nullptr};
  Messages *messages_{nullptr};
  uint16_t events_handle_{0};
  uint16_t audio_handle_{0};
  /// Was der Funkstapel je Gegenstelle noch nicht bestaetigt hat
  struct Flow {
    uint16_t conn;
    uint8_t waiting{0};
    bool congested{false};
    uint32_t last{0};
    uint8_t places{0};  // so viele waren hoechstens frei
    esp_bd_addr_t address{};
  };
  Flow &flow_(uint16_t conn);
  void forget_places_();
  std::vector<Flow> flows_;
};

}  // namespace esphome::babyphone

#endif
