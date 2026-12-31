#pragma once

#ifdef USE_ESP32

#include "baby_client.h"
#include "baby_radio.h"
#include "live_client.h"

#include "esphome/components/esp32_ble_client/ble_client_base.h"
#include "esphome/components/esp32_ble_tracker/esp32_ble_tracker.h"

#include <deque>

namespace esphome::elternstation {

/// Bluetooth der Elternstation: sucht das Babyphone, koppelt es und haelt die dauerhafte Verbindung.
/// Laeuft ganz in der Hauptschleife.
class ParentBle final : public esp32_ble_client::BLEClientBase, public BabyRadio {
 public:
  void begin(BabyClient *client, std::function<void(const int16_t *, size_t)> audio,
             std::function<void(const Target &)> paired, const std::string &own_name);
  /// BLEClientBase haelt seine eigene loop() zeitweise an, deshalb ein eigener Takt
  void tick(uint32_t now);

  bool parse_device(const esp32_ble_tracker::ESPBTDevice &device) override;
  bool gattc_event_handler(esp_gattc_cb_event_t event, esp_gatt_if_t gattc_if,
                           esp_ble_gattc_cb_param_t *param) override;
  void gap_event_handler(esp_gap_ble_cb_event_t event, esp_ble_gap_cb_param_t *param) override;

  // BabyRadio
  void set_enabled(bool on) override;
  void set_target(const Target &target) override;
  bool is_up() const override { return this->live_.state() == LiveClient::State::UP; }
  float rssi() const override { return this->rssi_; }
  bool is_busy() const override { return this->live_.is_busy(); }
  void set_listening(bool on) override { this->live_.set_listening(on); }
  void request_threshold(float db) override { this->live_.request_threshold(db); }
  void report_battery(const std::string &query) override { this->live_.report_battery(query); }
  void start_pairing() override;
  void stop_pairing() override;
  void confirm_pairing() override;
  Pairing pairing() const override { return this->pairing_; }
  std::string found_name() const override { return this->candidate_.name; }

 protected:
  void on_disconnect_complete(esp_err_t reason) override;
  void search_();
  void ready_();
  void subscribed_();
  void go_live_();
  void read_status_();
  void handle_status_(const std::string &json);
  void write_(uint16_t handle, std::vector<uint8_t> data);
  void write_next_();
  void command_text_(const std::string &text);
  uint16_t handle_of_(const char *service, const char *characteristic);
  bool take_(const esp32_ble_tracker::ESPBTDevice &device);
  void retry_later_(uint32_t ms);
  void fail_pairing_(Pairing state);
  void ask_();
  void wait_for_button_();
  /// Verbindet sich gerade zum Koppeln
  bool is_joining_() const { return this->pairing_ == Pairing::CONNECTING || this->pairing_ == Pairing::BUTTON; }

  enum class Step : uint8_t { IDLE, PAIR_SUBSCRIBE, PAIR_ASK, PAIR_BUTTON, PAIR_ALLOW, LIVE_EVENTS, LIVE_AUDIO, LIVE };
  struct Write {
    uint16_t handle;
    std::vector<uint8_t> data;
  };

  BabyClient *client_{nullptr};
  LiveClient live_;
  std::unique_ptr<babyphone::NoiseSession> noise_;  // nur beim Koppeln
  std::function<void(const Target &)> paired_;
  std::string own_name_;
  Target target_;
  Target candidate_;
  int candidate_rssi_{-127};
  uint32_t candidate_seen_{0};
  Pairing pairing_{Pairing::IDLE};
  uint32_t pairing_since_{0};
  uint32_t button_since_{0};  // 0: Beim Koppeln fehlte noch kein Druck
  uint32_t asked_at_{0};
  uint32_t search_since_{0};
  uint32_t paired_at_{0};
  Step step_{Step::IDLE};
  bool enabled_{false};
  bool was_up_{false};
  bool scanning_{false};
  uint32_t quiet_since_{0};
  uint32_t retry_wait_{0};
  uint32_t last_event_{0};
  uint32_t greeted_at_{0};
  uint32_t last_rssi_{0};
  uint32_t last_status_{0};
  float rssi_{0};
  std::deque<Write> outbox_;
  bool writing_{false};
  uint16_t command_{0}, status_{0}, control_{0}, events_{0}, audio_{0};
};

}  // namespace esphome::elternstation

#endif
