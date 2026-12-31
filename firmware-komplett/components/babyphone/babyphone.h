#pragma once

#ifdef USE_ESP32

#include "improv.h"
#include "live_ble.h"
#include "messages.h"
#include "pairing_window.h"
#include "wifi_report.h"
#include "wlan_server.h"

#include "esphome/components/audio_stream/audio_stream.h"
#include "esphome/components/esp32_ble/ble.h"
#include "esphome/components/esp32_ble_server/ble_server.h"
#include "esphome/components/wifi/wifi_component.h"
#include "esphome/core/component.h"
#include "esphome/core/preferences.h"

#include <atomic>
#include <esp_event.h>
#include <esp_gap_ble_api.h>

#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace esphome::babyphone {

static constexpr size_t MAX_NETWORKS = 6;

struct StoredNetwork {
  char ssid[33];
  char password[65];
} __attribute__((packed));

struct StoredNetworks {
  uint8_t count;
  StoredNetwork items[MAX_NETWORKS];
} __attribute__((packed));

struct StoredIdentity {
  char key[49];     // 24 Zufallsbytes als Hex
  uint8_t claimed;  // 1, sobald ein iPhone gekoppelt wurde
} __attribute__((packed));

class BabyphoneComponent final : public Component,
                                 public WifiStore,
                                 public ImprovHost,
                                 public wifi::WiFiScanResultsListener {
 public:
  void setup() override;
  void loop() override;
  void dump_config() override;
  // Vor dem WLAN: ESPHome prueft nur einmal beim Start, ob WLANs eingetragen sind. Kommt unsere Liste
  // danach, verbindet sich das Babyphone nach dem Einstecken nie. Bluetooth muss schon laufen.
  static constexpr float SETUP_PRIORITY = setup_priority::WIFI + 1.0f;
  static_assert(SETUP_PRIORITY > setup_priority::WIFI && SETUP_PRIORITY < setup_priority::AFTER_BLUETOOTH);
  float get_setup_priority() const override { return SETUP_PRIORITY; }

  void set_stream(audio_stream::AudioStreamComponent *stream) { this->stream_ = stream; }
  /// true: Koppeln nur nach echtem Einstecken, nicht nach automatischen Neustarts
  void set_strict_pairing(bool strict) { this->strict_pairing_ = strict; }
  /// true: nach dem Einstecken als iBeacon melden, damit iOS die Mitteilung zeigt (packages/iphone.yaml)
  void set_iphone_beacon(bool on) { this->iphone_beacon_ = on; }
  /// WLAN aus Home Assistant ueber Bluetooth eintragen, nach einem Druck auf die Taste
  /// (packages/home-assistant-einrichtung.yaml)
  void enable_improv() { this->improv_on_ = true; }
  void improv_button() { this->improv_button_ = true; }
  /// Koppeln nur nach einem Druck auf die Taste. Eine Elternstation braucht ihn nicht.
  void enable_pairing_button() { this->pairing_button_ = true; }
  void pairing_button();
  /// Jemand wartet gerade darauf, dass die Taste gedrueckt wird
  bool is_pairing_time() { return this->pairing_window_open_() || this->is_pairing_wanted(); }
  bool is_pairing_wanted() { return this->pairing_gate_.is_wanted(millis()); }
#ifdef USE_PICTURE
  void set_picture(bild::PictureStore *picture) {
    this->wlan_.set_picture(picture);
    this->messages_.set_picture_version([picture]() { return picture->version(); });
  }
#endif
  /// Akkus der Elternstationen und der eigene
  Batteries &batteries() { return this->messages_.batteries(); }
  WlanServer &wlan_server() { return this->wlan_; }
  void set_ble_server(esp32_ble_server::BLEServer *server) { this->server_ = server; }

  /// Dauerhafte Bluetooth-Verbindung: Wert, solange in der App nichts anderes eingestellt wurde
  void set_live_default(bool on) { this->live_default_ = on; }
  void set_live(bool on);
  bool is_live() const { return this->live_on_; }
  /// Rundes Display als Elternstation: koppelbar fuer die WLAN-Einrichtung, aber kein Babyphone. Vor setup() aufrufen.
  void set_parent_station(bool on) {
    this->has_roles_ = true;
    this->parent_station_ = on;
  }
  /// Ein WLAN wird gerade ausprobiert oder wurde eben eingetragen: Dann darf das WLAN nicht ausgeschaltet werden.
  bool is_changing_wifi() const {
    return !this->trial_ssid_.empty() || (this->networks_changed_ != 0 && millis() - this->networks_changed_ < 5000);
  }
  /// Nach dem Einschalten des WLANs: ESPHome kennt dann evtl. nur das per USB eingetragene
  void apply_networks() { this->apply_networks_(); }
  bool has_networks() const { return this->networks_.count > 0; }
  bool is_claimed() const { return this->identity_.claimed != 0; }
  /// So viele sind gerade per Bluetooth angemeldet
  uint8_t live_sessions() { return this->live_.server().sessions(); }

  void gatts_event_handler(esp_gatts_cb_event_t event, esp_gatt_if_t gatts_if, esp_ble_gatts_cb_param_t *param);
  void gap_event_handler(esp_gap_ble_cb_event_t event, esp_ble_gap_cb_param_t *param);

  // WifiStore: Aufrufe kommen aus den HTTP-Tasks
  std::string networks_json() override;
  bool add_network(const std::string &ssid, const std::string &password) override;
  bool remove_network(const std::string &ssid) override;
  void scan_networks() override { this->scan_wanted_ = true; }
  // Dasselbe fuer YAML, nur aus der Hauptschleife
  /// Gespeicherte Namen mit Komma dazwischen, nie die Passwoerter
  std::string networks_text() const;
  /// false: unbekannt oder gerade damit verbunden
  bool forget_network(const std::string &ssid);

  // ImprovHost
  bool improv_try(const std::string &ssid, const std::string &password) override;
  std::string improv_current_ssid() override { return this->current_ssid_(); }
  void improv_state(uint8_t state) override;
  void improv_error(uint8_t error) override;
  void improv_result(const std::vector<uint8_t> &data) override;

  void on_wifi_scan_results(const wifi::wifi_scan_vector_t<wifi::WiFiScanResult> &results) override;

 protected:
  /// Die ersten 10 Minuten nach dem Einstecken
  bool pairing_window_open_();
  PairingGate::State pairing_state_();
  bool strict_pairing_{false};
  PairingWindow pairing_window_;
  bool pairing_button_{false};
  PairingGate pairing_gate_;
  PairingGate::State pairing_told_{PairingGate::State::CLOSED};
  bool boot_applied_{false};
  void load_identity_();
  void new_identity_(ESPPreferenceObject &pref);
  // WLAN
  int find_(const std::string &ssid) const;
  void store_front_(const std::string &ssid, const std::string &password);
  void erase_(const std::string &ssid);
  void save_networks_();
  void apply_networks_();
  void start_trial_(const std::string &ssid, const std::string &password);
  void check_trial_(uint32_t now);
  std::string current_ssid_();
  std::string current_ip_();
  void publish_networks_();
  void run_scan_(uint32_t now, bool connected);
  static void on_wifi_lost_(void *self, esp_event_base_t base, int32_t id, void *data);
  // Bluetooth
  void setup_ble_();
  bool improv_wanted_(uint32_t now) const;
  void run_improv_(uint32_t now, bool connected);
  void setup_improv_();
  void on_command_(std::span<const uint8_t> data, uint16_t conn);
  void handle_command_(const std::string &text, uint16_t conn);
  void handle_secret_(const std::string &text);
  void set_status_(const std::string &state, const std::string &ssid = "", const std::string &box = "");
  void update_advertising_(uint32_t now);
  /// Was gerade beworben wird. In ein Paket passt nur eins davon.
  enum class Advert : uint8_t { SETUP, BEACON, IMPROV };
  void advertise_(Advert advert, uint16_t interval);

  audio_stream::AudioStreamComponent *stream_{nullptr};
  esp32_ble_server::BLEServer *server_{nullptr};
  esp32_ble_server::BLEService *service_{nullptr};
  esp32_ble_server::BLECharacteristic *status_{nullptr};
  esp32_ble_server::BLECharacteristic *scan_list_{nullptr};

  bool improv_on_{false};
  bool improv_button_{false};
  Improv improv_;
  uint16_t improv_conn_{0xFFFF};  // richtet gerade ueber Improv ein
  esp32_ble_server::BLEService *improv_service_{nullptr};  // gibt es nur, solange es gebraucht wird
  esp32_ble_server::BLECharacteristic *improv_state_chr_{nullptr};
  esp32_ble_server::BLECharacteristic *improv_error_chr_{nullptr};
  esp32_ble_server::BLECharacteristic *improv_result_chr_{nullptr};

  ESPPreferenceObject networks_pref_;
  ESPPreferenceObject identity_pref_;
  StoredNetworks networks_{};
  StoredIdentity identity_{};

  bool was_connected_{false};
  uint32_t last_address_{0};  // zuletzt die eigene Adresse aufgefrischt
  uint32_t disconnected_since_{0};
  uint32_t last_apply_{0};
  uint32_t networks_changed_{0};
  uint32_t last_scan_{0};
  uint32_t last_learn_{0};

  std::string trial_ssid_;
  std::string trial_password_;
  uint32_t trial_started_{0};

  std::string command_;
  uint16_t setup_conn_{0xFFFF};  // richtet gerade ein
  /// Wer hereingekommen ist. Selbst aufgebaute Verbindungen (Elternstation zum Babyphone) zaehlen nicht mit.
  struct Visitor {
    uint16_t conn;
    uint32_t since;
  };
  std::vector<Visitor> visitors_;
  void check_visitors_(uint32_t now);
  std::unique_ptr<NoiseSession> setup_noise_;  // gilt nur fuer setup_conn_
  uint64_t setup_received_{0};
  uint32_t alone_since_{0};      // seit wann niemand per Bluetooth verbunden ist
  bool hang_restart_{false};     // dieser Start kam vom haengenden WLAN, nicht vom Menschen
  bool adv_failed_{false};
  uint32_t box_shown_at_{0};     // 0: Der Status enthaelt keine Antwort
  std::string scan_text_;
  std::atomic<bool> scan_wanted_{false};  // aus der App, waehrend das Babyphone verbunden ist
  uint32_t scan_asked_{0};                // 0: gerade kein Wunsch
  uint32_t scan_count_{0};

  Messages messages_;
  WifiReport wifi_report_;
  static constexpr uint32_t RSSI_EVERY_MS = 2000;
  float rssi_{0};  // geglaettet, 0: unbekannt
  uint32_t rssi_at_{0};
  WlanServer wlan_;
  bool iphone_beacon_{false};
  LiveBle live_;
  ESPPreferenceObject live_pref_;
  bool live_default_{false};
  bool live_on_{false};
  bool parent_station_{false};
  bool has_roles_{false};  // Display, das Babyphone oder Elternstation sein kann

  bool advertising_{false};
  Advert advert_{Advert::SETUP};
  uint16_t adv_interval_{0};
  uint32_t left_at_{0};  // wann zuletzt jemand die Bluetooth-Verbindung verloren hat
  uint8_t adv_clients_{0};
  uint32_t last_phase_{0};
  esp_ble_adv_params_t adv_params_{};

  // Austausch mit den HTTP-Tasks
  struct Change {
    bool add;
    std::string ssid;
    std::string password;
  };
  std::mutex mutex_;
  std::vector<Change> changes_;
  std::string joined_ssid_, joined_password_;  // das WLAN, mit dem er gerade verbunden ist
  std::string json_{"{\"current\":\"\",\"networks\":[]}"};
};

}  // namespace esphome::babyphone

#endif
