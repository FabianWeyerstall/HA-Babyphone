#include "babyphone.h"

#ifdef USE_ESP32

#include "esphome/components/esp32_ble_server/ble_2902.h"
#include "esphome/core/application.h"
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"

#include <bootloader_random.h>
#include <esp_attr.h>
#include <esp_bt.h>
#include <esp_random.h>
#include <esp_system.h>
#include <esp_wifi.h>
#include <lwip/sockets.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace esphome::babyphone {

static const char *const TAG = "babyphone";

using esp32_ble::ESPBTUUID;
using esp32_ble_server::BLE2902;
using esp32_ble_server::BLECharacteristic;

// Diese UUIDs stehen genauso in der iPhone-App (BabyphoneIDs.swift)
static const char *const SERVICE_UUID = "7c3e0001-5b1a-4f0e-9a55-ba61f0e00001";
static const char *const COMMAND_UUID = "7c3e0002-5b1a-4f0e-9a55-ba61f0e00001";
static const char *const STATUS_UUID = "7c3e0003-5b1a-4f0e-9a55-ba61f0e00001";
static const char *const SCAN_UUID = "7c3e0004-5b1a-4f0e-9a55-ba61f0e00001";
// Improv, festgelegt auf www.improv-wifi.com/ble
static const char *const IMPROV_SERVICE_UUID = "00467768-6228-2272-4663-277478268000";
static const char *const IMPROV_STATE_UUID = "00467768-6228-2272-4663-277478268001";
static const char *const IMPROV_ERROR_UUID = "00467768-6228-2272-4663-277478268002";
static const char *const IMPROV_COMMAND_UUID = "00467768-6228-2272-4663-277478268003";
static const char *const IMPROV_RESULT_UUID = "00467768-6228-2272-4663-277478268004";
static const char *const IMPROV_CAPABILITIES_UUID = "00467768-6228-2272-4663-277478268005";
// iBeacon 5C1F6B0E-3A54-4B7C-8F2D-BA61F0E0BEAC
static const uint8_t BEACON_UUID[16] = {0x5C, 0x1F, 0x6B, 0x0E, 0x3A, 0x54, 0x4B, 0x7C,
                                        0x8F, 0x2D, 0xBA, 0x61, 0xF0, 0xE0, 0xBE, 0xAC};

static constexpr uint32_t ANNOUNCE_MS = 5 * 60 * 1000;      // so lange meldet er sich nach dem Einstecken
static constexpr uint32_t OFFLINE_ANNOUNCE_MS = 20 * 1000;  // ohne WLAN meldet er sich wieder
static constexpr uint32_t IMPROV_OFFLINE_MS = 90 * 1000;    // erst dann in Home Assistant auftauchen, nicht bei jeder Funkpause
static constexpr uint32_t IMPROV_KEEP_MS = 60 * 1000;       // so lange nach dem Verbinden steht das Ergebnis noch bereit
static constexpr uint32_t PHASE_MS = 2000;                  // Wechsel iBeacon / Einrichtungsdienst / Improv
static constexpr uint32_t READVERTISE_MS = 60 * 1000;       // sicherheitshalber neu starten, falls der Funk es verschluckt hat
static constexpr uint32_t WIFI_HANG_MS = 15 * 60 * 1000;    // haengt das WLAN so lange, hilft ein Neustart
static constexpr uint32_t TRIAL_MS = 25 * 1000;
static constexpr uint32_t REAPPLY_AFTER_MS = 5 * 1000;
static constexpr uint32_t REAPPLY_EVERY_MS = 180 * 1000;
static constexpr uint32_t ADDRESS_MS = 5 * 1000;             // so oft die eigene Adresse auffrischen
static constexpr uint32_t SCAN_EVERY_MS = 20 * 1000;
static constexpr size_t MAX_COMMAND = 512;
static constexpr uint32_t BOX_SHOWN_MS = 15 * 1000;         // so lange steht die Antwort beim Koppeln bereit
static constexpr uint16_t ADV_FAST = 0xA0;                  // 100 ms
static constexpr uint16_t ADV_CALM = 0x320;                 // 500 ms, wenn nur noch auf Bluetooth-Verbindungen gewartet wird
static constexpr uint16_t ADV_RARE = 0xC80;                 // 2 s, waehrend jemand ueber WLAN mithoert
static constexpr uint32_t RETURN_MS = 30 * 1000;            // so lange nach einem Abriss leicht zu finden sein

static constexpr uint32_t SETUP_LIMIT_MS = 10 * 60 * 1000;
static constexpr uint32_t STRANGER_LIMIT_MS = 30 * 1000;

static RTC_NOINIT_ATTR PairingMemory pairing_memory;
static constexpr uint32_t HANG_MAGIC = 0xBA61DEAD;
static RTC_NOINIT_ATTR uint32_t hang_mark;  // gesetzt vor einem Neustart wegen haengendem WLAN

static std::string quote(const std::string &s) { return json_quote(s); }

// ---------------------------------------------------------------------
void BabyphoneComponent::setup() {
  const esp_reset_reason_t reason = esp_reset_reason();
  this->hang_restart_ = reason != ESP_RST_POWERON && hang_mark == HANG_MAGIC;
  hang_mark = 0;
  this->pairing_window_.begin(&pairing_memory, reason == ESP_RST_POWERON    ? StartReason::POWER_ON
                                               : reason == ESP_RST_BROWNOUT || reason == ESP_RST_PWR_GLITCH
                                                   ? StartReason::BROWNOUT
                                                   : StartReason::OTHER);
  this->load_identity_();
  this->pairing_gate_.set_button_needed(this->pairing_button_ && !this->parent_station_);
  if (this->pairing_button_)
    this->stream_->set_button_taken([this]() { return this->pairing_gate_.was_for_pairing(); });
  this->messages_.begin(this->stream_, App.get_name().c_str());

  this->networks_pref_ = global_preferences->make_preference<StoredNetworks>(fnv1_hash("babyphone_networks_v1"), true);
  if (!this->networks_pref_.load(&this->networks_) || this->networks_.count > MAX_NETWORKS)
    this->networks_ = StoredNetworks{};
  ESP_LOGI(TAG, "%u WLANs gespeichert, gekoppelt: %s, Zeitfenster zum Koppeln: %s (Startgrund %d)",
           (unsigned) this->networks_.count, YESNO(this->identity_.claimed), this->pairing_window_open_() ? "offen" : "zu",
           (int) reason);
  this->disconnected_since_ = millis();
  this->apply_networks_();
  this->publish_networks_();

  wifi::global_wifi_component->add_scan_results_listener(this);
  this->setup_ble_();

  this->live_pref_ = global_preferences->make_preference<bool>(fnv1_hash("babyphone_live_v1"), true);
  if (!this->live_pref_.load(&this->live_on_))
    this->live_on_ = this->live_default_;
  if (this->parent_station_)
    this->live_on_ = false;
  if (!this->live_.setup(this->server_, this->stream_, &this->messages_, this->identity_.key)) {
    ESP_LOGE(TAG, "Bluetooth-Verbindung nicht verfuegbar");
    this->live_on_ = false;
  }
  this->live_.server().set_enabled(this->live_on_);
  this->messages_.set_bluetooth_state(this->live_on_);
  if (this->improv_on_) {
    this->server_->on_disconnect([this](uint16_t conn) {
      this->improv_.disconnected(conn);
      if (conn == this->improv_conn_)
        this->improv_conn_ = 0xFFFF;
    });
  }
}

void BabyphoneComponent::set_live(bool on) {
  if (on == this->live_on_ || this->parent_station_)
    return;
  ESP_LOGI(TAG, "Bluetooth-Verbindung %s", on ? "an" : "aus");
  this->live_on_ = on;
  this->live_pref_.save(&on);
  global_preferences->sync();
  this->live_.server().set_enabled(on);
  this->messages_.set_bluetooth_state(on);
}

bool BabyphoneComponent::pairing_window_open_() {
  return this->strict_pairing_ ? this->pairing_window_.is_open() : !this->hang_restart_ && millis_64() <= PairingWindow::LENGTH_MS;
}

PairingGate::State BabyphoneComponent::pairing_state_() {
  return this->pairing_gate_.state(millis(), !this->identity_.claimed || this->pairing_window_open_());
}

void BabyphoneComponent::pairing_button() {
  if (this->parent_station_)
    return;
  const bool window = this->pairing_window_open_();
  this->pairing_gate_.press(millis(), !this->identity_.claimed || window, window);
  if (this->pairing_gate_.is_pressed())
    ESP_LOGI(TAG, "Taste gedrueckt: Ein neues Geraet darf koppeln");
}

void BabyphoneComponent::load_identity_() {
  // v2: Die Schluessel bis Version 3 gingen beim Koppeln offen durch die Luft, deshalb gibt es einmal einen neuen
  auto baby = global_preferences->make_preference<StoredIdentity>(fnv1_hash("babyphone_identity_v2"), true);
  this->identity_pref_ = baby;
  if (this->has_roles_) {
    // Eine Elternstation gibt ihren Schluessel ohne Tastendruck heraus. Als Babyphone braucht das Display deshalb einen
    // anderen, sonst koennte jemand von frueher mithoeren.
    auto parent = global_preferences->make_preference<StoredIdentity>(fnv1_hash("babyphone_identity_parent_v1"), true);
    StoredIdentity known{};
    if (!parent.load(&known) || strnlen(known.key, 49) != 48) {
      // Vor 4.6 gab es nur einen. Er bleibt der Rolle, die das Display gerade hat, die andere bekommt einen neuen.
      if (this->parent_station_ && baby.load(&known) && strnlen(known.key, 49) == 48) {
        parent.save(&known);
        this->new_identity_(baby);
      } else {
        this->new_identity_(parent);
      }
    }
    if (this->parent_station_)
      this->identity_pref_ = parent;
  }
  if (!this->identity_pref_.load(&this->identity_) || strnlen(this->identity_.key, 49) != 48)
    this->new_identity_(this->identity_pref_);
}

void BabyphoneComponent::new_identity_(ESPPreferenceObject &pref) {
  uint8_t raw[24];
  // Wirklich zufaellig ist der Generator nur mit laufendem Funk, und der startet erst danach
  const bool radio_off = esp_bt_controller_get_status() == ESP_BT_CONTROLLER_STATUS_IDLE;
  if (radio_off)
    bootloader_random_enable();
  esp_fill_random(raw, sizeof(raw));
  if (radio_off)
    bootloader_random_disable();
  this->identity_ = StoredIdentity{};
  for (size_t i = 0; i < sizeof(raw); i++)
    snprintf(this->identity_.key + i * 2, 3, "%02x", raw[i]);
  pref.save(&this->identity_);
  global_preferences->sync();
  ESP_LOGI(TAG, "Neuer Zugriffsschluessel erzeugt");
}

void BabyphoneComponent::dump_config() {
  ESP_LOGCONFIG(TAG,
                "Babyphone:\n"
                "  Gespeicherte WLANs: %u\n"
                "  Gekoppelt: %s\n"
                "  Bluetooth-Verbindung: %s\n"
                "  Einrichtung aus Home Assistant: %s",
                this->networks_.count, YESNO(this->identity_.claimed), ONOFF(this->live_on_),
                YESNO(this->improv_on_));
}

void BabyphoneComponent::loop() {
  const uint32_t now = millis();
  auto *wifi = wifi::global_wifi_component;
  this->pairing_window_.update(millis_64());

  // Ein per USB (Improv) gespeichertes WLAN ersetzt beim Start unsere Liste, deshalb hier noch einmal eintragen
  if (!this->boot_applied_) {
    this->boot_applied_ = true;
    this->apply_networks_();
    // Erst hier: In setup() ist das Netzwerk noch nicht bereit
    if (this->stream_->is_active() && !this->wlan_.begin(this->stream_, &this->messages_, this, this->identity_.key))
      ESP_LOGE(TAG, "Kein Speicher fuer den WLAN-Server");
    if (esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, &BabyphoneComponent::on_wifi_lost_, this) != ESP_OK)
      ESP_LOGW(TAG, "Falsche WLAN-Passwoerter werden nicht erkannt");
  }

  // Aenderungen aus der App (HTTP) uebernehmen
  std::vector<Change> changes;
  {
    std::lock_guard<std::mutex> lock(this->mutex_);
    changes.swap(this->changes_);
  }
  for (const auto &c : changes) {
    const int at = this->find_(c.ssid);
    if (c.add && c.ssid == this->current_ssid_() && (at < 0 || c.password != this->networks_.items[at].password)) {
      ESP_LOGW(TAG, "Passwort des benutzten WLANs bleibt");  // inzwischen genau damit verbunden
    } else if (c.add) {
      this->store_front_(c.ssid, c.password);
    } else {
      this->erase_(c.ssid);
    }
  }

  const bool connected = wifi->is_connected();
  if (connected != this->was_connected_) {
    this->was_connected_ = connected;
    this->disconnected_since_ = now;
    this->last_learn_ = 0;
    this->publish_networks_();
    this->last_address_ = now - ADDRESS_MS;
    // Hat er waehrend der Einrichtung ein bekanntes WLAN gefunden, erfaehrt die App es sofort
    if (this->trial_ssid_.empty())
      this->set_status_("ready");
  }

  // Der Router kann ohne Trennung eine neue Adresse vergeben
  if (now - this->last_address_ >= ADDRESS_MS) {
    this->last_address_ = now;
    const std::string ip = connected ? this->current_ip_() : "";
    this->messages_.set_address(ip.empty() ? 0 : inet_addr(ip.c_str()));
  }

  this->check_trial_(now);
  if (this->improv_on_)
    this->run_improv_(now, connected);

  this->run_scan_(now, connected);

  if (connected) {
    // Auch WLANs merken, die auf anderem Weg eingetragen wurden (z. B. in der YAML)
    if (this->trial_ssid_.empty() && now - this->last_learn_ > 5000) {
      this->last_learn_ = now;
      const auto sta = wifi->get_sta();
      const std::string ssid = sta.get_ssid().c_str();
      if (!ssid.empty() && ssid == this->current_ssid_() && this->find_(ssid) < 0)
        this->store_front_(ssid, sta.get_password().c_str());
    }
  } else if (this->trial_ssid_.empty() && !wifi->is_disabled()) {
    if (this->networks_.count > 0) {
      // Selbst entscheiden statt reboot_timeout: Ein Neustart wuerde eine laufende Bluetooth-Verbindung kappen
      if (!this->parent_station_ && this->visitors_.empty() && now - this->disconnected_since_ > WIFI_HANG_MS &&
          now - this->alone_since_ > WIFI_HANG_MS) {
        ESP_LOGW(TAG, "WLAN haengt, Neustart");
        hang_mark = HANG_MAGIC;
        App.safe_reboot();
      }
      const bool first = now - this->disconnected_since_ > REAPPLY_AFTER_MS &&
                         (int32_t) (this->last_apply_ - this->disconnected_since_) < 0;
      if (first || now - this->last_apply_ > REAPPLY_EVERY_MS)
        this->apply_networks_();
    } else if (!wifi->has_sta() && ((this->setup_conn_ != 0xFFFF && !this->live_.server().is_authed(this->setup_conn_)) || (!this->parent_station_ && this->live_sessions() == 0)) &&
               (this->last_scan_ == 0 || now - this->last_scan_ > SCAN_EVERY_MS)) {
      // Noch nie eingerichtet: WLANs fuer die Auswahl in der App suchen
      this->last_scan_ = now;
      wifi->start_scanning();
    }
  }

  const int8_t wish = this->wlan_.take_bluetooth_request();
  if (wish >= 0)
    this->set_live(wish == 1);
  this->messages_.set_wifi_state(this->wifi_report_.state(connected, now - this->disconnected_since_,
                                                          this->networks_.count > 0 || wifi->has_sta(),
                                                          !this->trial_ssid_.empty()));
  if (!connected) {
    this->rssi_ = 0;
    this->messages_.set_wifi_rssi(0);
  } else if (this->rssi_ == 0 || now - this->rssi_at_ >= RSSI_EVERY_MS) {
    this->rssi_at_ = now;
    const float dbm = wifi->wifi_rssi();
    if (dbm < 0 && dbm > -127)
      this->rssi_ = this->rssi_ == 0 ? dbm : this->rssi_ * 0.7f + dbm * 0.3f;
    this->messages_.set_wifi_rssi((int8_t) std::lround(this->rssi_));
  }
  this->live_.loop(now);
  // Wer auf die Taste wartet, erfaehrt vom Druck und vom Ende der Zeit. Eine laufende Einrichtung nicht stoeren.
  const auto pairing = this->pairing_state_();
  if (pairing != this->pairing_told_ && this->setup_noise_ == nullptr && this->trial_ssid_.empty() && this->box_shown_at_ == 0)
    this->set_status_("ready");
  this->check_visitors_(now);
  // Vorzeichenbehaftet: Sie kann in diesem Durchlauf erst nach `now` hineingekommen sein
  if (this->box_shown_at_ != 0 && (int32_t) (now - this->box_shown_at_) > (int32_t) BOX_SHOWN_MS)
    this->set_status_("ready");

  this->update_advertising_(now);
}

// ---------------------------------------------------------------------
//  WLAN-Liste (vorne steht das zuletzt eingetragene)
// ---------------------------------------------------------------------
int BabyphoneComponent::find_(const std::string &ssid) const {
  for (uint8_t i = 0; i < this->networks_.count; i++) {
    if (ssid == this->networks_.items[i].ssid)
      return i;
  }
  return -1;
}

void BabyphoneComponent::store_front_(const std::string &ssid, const std::string &password) {
  int at = this->find_(ssid);
  if (at < 0) {
    if (this->networks_.count < MAX_NETWORKS)
      this->networks_.count++;
    at = this->networks_.count - 1;  // Liste voll: das aelteste faellt heraus
  }
  for (int i = at; i > 0; i--)
    this->networks_.items[i] = this->networks_.items[i - 1];
  StoredNetwork entry{};
  strncpy(entry.ssid, ssid.c_str(), sizeof(entry.ssid) - 1);
  strncpy(entry.password, password.c_str(), sizeof(entry.password) - 1);
  this->networks_.items[0] = entry;
  this->save_networks_();
  ESP_LOGI(TAG, "WLAN gespeichert: %s", entry.ssid);
}

void BabyphoneComponent::erase_(const std::string &ssid) {
  const int at = this->find_(ssid);
  if (at < 0)
    return;
  for (int i = at; i + 1 < this->networks_.count; i++)
    this->networks_.items[i] = this->networks_.items[i + 1];
  this->networks_.items[--this->networks_.count] = StoredNetwork{};
  this->save_networks_();
}

void BabyphoneComponent::save_networks_() {
  this->networks_changed_ = std::max<uint32_t>(millis(), 1);
  this->wifi_report_.reset();
  this->networks_pref_.save(&this->networks_);
  global_preferences->sync();
  this->publish_networks_();
}

void BabyphoneComponent::apply_networks_() {
  this->last_apply_ = millis();
  if (this->networks_.count == 0)
    return;
  auto *wifi = wifi::global_wifi_component;
  for (uint8_t i = 0; i < this->networks_.count; i++) {
    wifi::WiFiAP ap{};
    ap.set_ssid(this->networks_.items[i].ssid);
    ap.set_password(this->networks_.items[i].password);
    if (i == 0) {
      wifi->set_sta(ap);
    } else {
      wifi->add_sta(ap);
    }
  }
}

void BabyphoneComponent::start_trial_(const std::string &ssid, const std::string &password) {
  this->trial_ssid_ = ssid;
  this->trial_password_ = password;
  this->trial_started_ = millis();
  this->set_status_("connecting", ssid);
  const auto connect = [this, ssid, password]() {
    if (this->trial_ssid_ != ssid)
      return;
    wifi::WiFiAP ap{};
    ap.set_ssid(ssid.c_str());
    ap.set_password(password.c_str());
    wifi::global_wifi_component->set_sta(ap);
    wifi::global_wifi_component->start_connecting(ap);
  };
  if (wifi::global_wifi_component->is_disabled()) {
    // Eine Elternstation macht ohne bekanntes WLAN Pausen. Der Funk braucht nach dem Einschalten einen Moment.
    wifi::global_wifi_component->enable();
    this->set_timeout("wlan_versuch", 1000, connect);
  } else {
    connect();
  }
}

void BabyphoneComponent::check_trial_(uint32_t now) {
  if (this->trial_ssid_.empty())
    return;
  const std::string ssid = this->trial_ssid_;
  if (wifi::global_wifi_component->is_connected() && this->current_ssid_() == ssid) {
    this->store_front_(ssid, this->trial_password_);
    this->trial_ssid_.clear();
    this->trial_password_.clear();
    this->set_status_("connected", ssid);
    this->improv_.finished(true, now);
  } else if (now - this->trial_started_ > TRIAL_MS) {
    ESP_LOGW(TAG, "WLAN %s nicht erreichbar oder Passwort falsch", ssid.c_str());
    this->trial_ssid_.clear();
    this->trial_password_.clear();
    if (this->networks_.count > 0) {
      this->apply_networks_();
    } else {
      wifi::global_wifi_component->clear_sta();
    }
    this->wifi_report_.reset();  // was abgelehnt wurde, war das neue WLAN
    this->set_status_("failed", ssid);
    this->improv_.finished(false, now);
  }
}

std::string BabyphoneComponent::current_ssid_() {
  if (!wifi::global_wifi_component->is_connected())
    return "";
  char buf[wifi::SSID_BUFFER_SIZE];
  return wifi::global_wifi_component->wifi_ssid_to(buf);
}

std::string BabyphoneComponent::current_ip_() {
  for (auto &ip : wifi::global_wifi_component->wifi_sta_ip_addresses()) {
    if (ip.is_ip4()) {
      char buf[network::IP_ADDRESS_BUFFER_SIZE];
      return ip.str_to(buf);
    }
  }
  return "";
}

/// Sucht neben der bestehenden Verbindung. start_scanning() von ESPHome wuerde sie dabei neu aufbauen. Das Ergebnis kommt
/// wie sonst ueber on_wifi_scan_results. Zwischen den Kanaelen geht der Funk zurueck, der Ton kann trotzdem kurz stocken.
void BabyphoneComponent::run_scan_(uint32_t now, bool connected) {
  if (this->scan_wanted_.exchange(false))
    this->scan_asked_ = now | 1;
  if (this->scan_asked_ == 0 || !connected)
    return;
  wifi_scan_config_t config{};
  config.show_hidden = true;
  config.scan_type = WIFI_SCAN_TYPE_ACTIVE;
  config.scan_time.active.min = 50;
  config.scan_time.active.max = 120;
  config.coex_background_scan = true;
  // Laeuft gerade schon eine Suche, klappt es kurz darauf
  if (esp_wifi_scan_start(&config, false) == ESP_OK || now - this->scan_asked_ > 5000)
    this->scan_asked_ = 0;
}

void BabyphoneComponent::on_wifi_scan_results(const wifi::wifi_scan_vector_t<wifi::WiFiScanResult> &results) {
  if (this->trial_ssid_.empty()) {
    this->wifi_report_.scanned(std::any_of(results.begin(), results.end(), [this](const auto &r) {
      return !r.get_is_hidden() && this->find_(r.get_ssid().c_str()) >= 0;
    }));
  }
  // Staerkstes Signal zuerst, jeden Namen nur einmal
  std::vector<std::pair<int, std::string>> list;
  for (const auto &r : results) {
    if (r.get_is_hidden())
      continue;
    const std::string name = r.get_ssid().c_str();
    auto it = std::find_if(list.begin(), list.end(), [&](const auto &e) { return e.second == name; });
    if (it == list.end()) {
      list.emplace_back(r.get_rssi(), name);
    } else {
      it->first = std::max<int>(it->first, r.get_rssi());
    }
  }
  std::sort(list.begin(), list.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
  std::string text;
  for (const auto &e : list) {
    if (text.size() + e.second.size() + 1 > 480)
      break;
    text += e.second;
    text += '\n';
  }
  this->scan_text_ = text;
  this->scan_count_++;
  if (this->scan_list_ != nullptr)
    this->scan_list_->set_value(text);
  this->publish_networks_();
}

void BabyphoneComponent::publish_networks_() {
  const std::string current = this->current_ssid_();
  const int joined = current.empty() ? -1 : this->find_(current);
  std::string json = "{\"current\":" + quote(current) + ",\"networks\":[";
  for (uint8_t i = 0; i < this->networks_.count; i++) {
    if (i > 0)
      json += ',';
    json += quote(this->networks_.items[i].ssid);
  }
  // Zuletzt gesehene WLANs, staerkstes zuerst: aus der eigenen Verbindungssuche oder auf Wunsch der App (scan_networks)
  json += "],\"found\":[";
  size_t at = 0;
  for (int count = 0; count < 12 && at < this->scan_text_.size();) {
    const size_t end = this->scan_text_.find('\n', at);
    const std::string name = this->scan_text_.substr(at, end - at);
    at = end + 1;
    if (!is_utf8(name))
      continue;
    if (count++ > 0)
      json += ',';
    json += quote(name);
  }
  json += "],\"scan\":" + std::to_string(this->scan_count_) + "}";
  std::lock_guard<std::mutex> lock(this->mutex_);
  this->json_ = json;
  this->joined_ssid_ = current;
  this->joined_password_ = joined < 0 ? "" : this->networks_.items[joined].password;
}

std::string BabyphoneComponent::networks_json() {
  std::lock_guard<std::mutex> lock(this->mutex_);
  return this->json_;
}

static bool valid_network(const std::string &ssid, const std::string &password) {
  return !ssid.empty() && ssid.size() <= 32 && (password.empty() || (password.size() >= 8 && password.size() <= 64));
}

bool BabyphoneComponent::add_network(const std::string &ssid, const std::string &password) {
  if (!valid_network(ssid, password))
    return false;
  std::lock_guard<std::mutex> lock(this->mutex_);
  // Mit dem gespeicherten Passwort klappt es gerade. Ein Tippfehler duerfte es nicht ersetzen.
  if (ssid == this->joined_ssid_)
    return password == this->joined_password_;
  this->changes_.push_back({true, ssid, password});
  return true;
}

// Laeuft im Ereignis-Task von ESP-IDF
void BabyphoneComponent::on_wifi_lost_(void *self, esp_event_base_t, int32_t, void *data) {
  const uint8_t reason = static_cast<wifi_event_sta_disconnected_t *>(data)->reason;
  if (reason == WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT || reason == WIFI_REASON_HANDSHAKE_TIMEOUT ||
      reason == WIFI_REASON_AUTH_FAIL || reason == WIFI_REASON_MIC_FAILURE)
    static_cast<BabyphoneComponent *>(self)->wifi_report_.refused();
}

bool BabyphoneComponent::remove_network(const std::string &ssid) {
  std::lock_guard<std::mutex> lock(this->mutex_);
  if (ssid == this->joined_ssid_)
    return false;  // gerade damit verbunden, es wuerde sofort wieder gemerkt
  this->changes_.push_back({false, ssid, ""});
  return true;
}

std::string BabyphoneComponent::networks_text() const {
  std::string text;
  for (uint8_t i = 0; i < this->networks_.count; i++)
    text += (i > 0 ? ", " : "") + std::string(this->networks_.items[i].ssid);
  return text;
}

bool BabyphoneComponent::forget_network(const std::string &ssid) {
  return this->find_(ssid) >= 0 && ssid != this->current_ssid_() && this->remove_network(ssid);
}

// ---------------------------------------------------------------------
//  Bluetooth: Einrichtungsdienst
//   Befehl schreiben: 1 Byte Kennung (Bit 0 = Anfang, Bit 1 = Ende), dann Text
//     "pair\n<Noise-Nachricht>"   -> koppeln. Die Antwort enthaelt den Schluessel.
//     "open\n<Noise-Nachricht>"   -> mit schon bekanntem Schluessel
//     "do\n<verschluesselt>"      -> danach, fortlaufend nummeriert ab 0:
//         "wifi\n<SSID>\n<Passwort>"
//         "live\n1"               -> dauerhafte Bluetooth-Verbindung erlauben (0: abschalten)
//   "pair" im Status: open = koppeln geht, button = erst die Taste druecken, closed = erst neu einstecken
//   Status lesen/abonnieren: JSON, die Antwort auf die Noise-Nachricht steht in "box". Alles Verschluesselte als Hex.
// ---------------------------------------------------------------------
void BabyphoneComponent::setup_ble_() {
  this->service_ = this->server_->create_service(ESPBTUUID::from_raw(SERVICE_UUID), false);
  if (this->service_ == nullptr) {
    this->mark_failed();
    return;
  }
  auto *command =
      this->service_->create_characteristic(std::string(COMMAND_UUID), BLECharacteristic::PROPERTY_WRITE,
                                            ESP_GATT_PERM_WRITE);
  // Nur schreibbar, sonst gaebe ESPHome den Wert wieder heraus
  command->on_write([this, command](std::span<const uint8_t> data, uint16_t conn) {
    this->on_command_(data, conn);
    command->set_value(std::vector<uint8_t>{});
  });
  this->status_ = this->service_->create_characteristic(
      std::string(STATUS_UUID), BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_NOTIFY);
  this->status_->add_descriptor(new BLE2902());  // NOLINT(cppcoreguidelines-owning-memory)
  this->scan_list_ =
      this->service_->create_characteristic(std::string(SCAN_UUID), BLECharacteristic::PROPERTY_READ);
  this->server_->enqueue_start_service(this->service_);

  this->server_->on_disconnect([this](uint16_t conn) {
    if (conn != this->setup_conn_)
      return;  // eine Bluetooth-Verbindung zum Mithoeren stoert die Einrichtung nicht
    this->setup_conn_ = 0xFFFF;
    this->setup_noise_.reset();
    this->command_.clear();
    this->set_status_("ready");
  });
  this->set_status_("ready");
}

void BabyphoneComponent::set_status_(const std::string &state, const std::string &ssid, const std::string &box) {
  if (this->status_ == nullptr)
    return;
  this->box_shown_at_ = !box.empty() ? std::max<uint32_t>(millis(), 1) : 0;
  this->pairing_told_ = this->pairing_state_();
  const char *pair = this->pairing_told_ == PairingGate::State::OPEN     ? "open"
                     : this->pairing_told_ == PairingGate::State::BUTTON ? "button"
                                                                         : "closed";
  std::string json = "{\"state\":\"" + state + "\",\"pair\":\"" + pair + "\",\"name\":" + quote(App.get_name().c_str()) +
                     ",\"claimed\":" + (this->identity_.claimed ? "true" : "false") +
                     ",\"wifi\":" + quote(this->current_ssid_()) + ",\"ip\":\"" + this->current_ip_() + "\"";
  if (!ssid.empty())
    json += ",\"ssid\":" + quote(ssid);
  if (!box.empty())
    json += ",\"box\":\"" + box + "\"";
  if (this->parent_station_)
    json += ",\"role\":\"parent\"";
  json += "}";
  this->status_->set_value(json);
  // Die Nachricht wird gekuerzt uebertragen; die App liest danach den ganzen Wert
  this->status_->notify();
}

void BabyphoneComponent::on_command_(std::span<const uint8_t> data, uint16_t conn) {
  if (data.empty())
    return;
  if (conn != this->setup_conn_) {
    // Eine laufende Einrichtung nicht stoeren, auch nicht den gemeinsamen Status. Wer koppeln will, fragt spaeter noch
    // einmal. Eine Elternstation bleibt nach dem Koppeln auf derselben Verbindung, dann ist sie damit fertig.
    if (this->setup_conn_ != 0xFFFF && this->setup_noise_ != nullptr && !this->live_.server().is_authed(this->setup_conn_))
      return;
    this->setup_conn_ = conn;
    this->setup_noise_.reset();
    this->command_.clear();
  }
  if (data[0] & 0x01)
    this->command_.clear();
  if (this->command_.size() + data.size() > MAX_COMMAND) {
    this->command_.clear();
    return;
  }
  this->command_.append(reinterpret_cast<const char *>(data.data()) + 1, data.size() - 1);
  if (data[0] & 0x02) {
    const std::string text = std::move(this->command_);
    this->command_.clear();
    this->handle_command_(text, conn);
  }
}

void BabyphoneComponent::check_visitors_(uint32_t now) {
  if (!this->visitors_.empty())
    this->alone_since_ = now;
  // Wer sich nicht ausweist, darf keinen der wenigen Plaetze belegen. Beim Einrichten tippt jemand sein Passwort ein.
  for (auto &v : this->visitors_) {
    if (this->live_.server().is_authed(v.conn)) {
      v.since = now;
    } else if (now - v.since > (v.conn == this->setup_conn_ || v.conn == this->improv_conn_ ? SETUP_LIMIT_MS : STRANGER_LIMIT_MS)) {
      v.since = now;
      this->live_.disconnect(v.conn);
    }
  }
}

void BabyphoneComponent::gatts_event_handler(esp_gatts_cb_event_t event, esp_gatt_if_t gatts_if,
                                             esp_ble_gatts_cb_param_t *param) {
  if (event == ESP_GATTS_CONNECT_EVT && param->connect.link_role == 1) {
    this->visitors_.push_back({param->connect.conn_id, millis()});
  } else if (event == ESP_GATTS_DISCONNECT_EVT) {
    const uint16_t conn = param->disconnect.conn_id;
    std::erase_if(this->visitors_, [conn](const Visitor &v) { return v.conn == conn; });
  }
  this->live_.gatts_event_handler(event, gatts_if, param);
}

void BabyphoneComponent::handle_command_(const std::string &text, uint16_t conn) {
  const size_t nl = text.find('\n');
  const std::string name = text.substr(0, nl);
  Bytes data;
  if (nl == std::string::npos || !from_hex(text.substr(nl + 1), data)) {
    this->set_status_(name == "pair" ? "outdated" : "invalid");  // die alte App koppelt ohne Verschluesselung
    return;
  }

  if (name == "pair" || name == "open") {
    const bool pairing = name == "pair";
    this->setup_noise_.reset();
    this->setup_received_ = 0;
    if (pairing && this->pairing_state_() != PairingGate::State::OPEN) {
      this->pairing_gate_.ask(millis());
      this->set_status_("denied");
      return;
    }
    auto noise = std::make_unique<NoiseSession>(false, pairing ? "" : std::string(this->identity_.key),
                                                pairing ? NoiseSession::PAIRING : NoiseSession::SETUP);
    if (!noise->read_handshake(data.data(), data.size())) {
      this->set_status_("denied");
      return;
    }
    const auto reply = noise->write_handshake(pairing ? std::string(this->identity_.key) : "");
    if (!noise->ready()) {
      this->set_status_("denied");
      return;
    }
    this->setup_noise_ = std::move(noise);
    if (pairing)
      this->wlan_.forget_failures();  // Versuche mit dem alten Schluessel sollen den neuen nicht aussperren
    if (pairing)
      this->pairing_gate_.use();
    if (pairing && !this->identity_.claimed) {
      this->identity_.claimed = 1;
      this->identity_pref_.save(&this->identity_);
      global_preferences->sync();
    }
    this->set_status_(pairing ? "paired" : "open", "", to_hex(reply.data(), reply.size()));
    return;
  }

  if (name != "do" || this->setup_noise_ == nullptr ||
      !this->setup_noise_->open(this->setup_received_, data.data(), data.size(), data.data())) {
    this->set_status_("denied");
    return;
  }
  this->setup_received_++;
  this->handle_secret_(std::string(data.begin(), data.end() - NoiseSession::TAG));
}

/// Befehle von jemandem, der den Schluessel kennt
void BabyphoneComponent::handle_secret_(const std::string &text) {
  const size_t a = text.find('\n');
  const std::string name = text.substr(0, a);
  const std::string rest = a == std::string::npos ? "" : text.substr(a + 1);
  if (name == "live") {
    this->set_live(rest == "1");
    this->set_status_("live");
    return;
  }
  const size_t b = rest.find('\n');
  if (name != "wifi" || b == std::string::npos) {
    this->set_status_("invalid");
    return;
  }
  const std::string ssid = rest.substr(0, b);
  const std::string password = rest.substr(b + 1);
  if (!valid_network(ssid, password)) {
    this->set_status_("invalid");
    return;
  }
  if (wifi::global_wifi_component->is_connected() && ssid == this->current_ssid_()) {
    // Schon drin: Ein Tippfehler darf das richtige Passwort nicht ersetzen
    this->set_status_("connected", ssid);
  } else if (wifi::global_wifi_component->is_connected()) {
    // Bestehende Verbindung nicht abreissen, das neue WLAN gilt ab dem naechsten Ort
    this->store_front_(ssid, password);
    this->set_status_("saved", ssid);
  } else {
    this->start_trial_(ssid, password);
  }
}

// ---------------------------------------------------------------------
//  Bluetooth: WLAN aus Home Assistant eintragen (Ablauf in improv.h)
// ---------------------------------------------------------------------
bool BabyphoneComponent::improv_wanted_(uint32_t now) const {
  if (this->was_connected_)
    return false;
  return this->networks_.count == 0 ||
         (!this->parent_station_ && now - this->disconnected_since_ > IMPROV_OFFLINE_MS);
}

void BabyphoneComponent::run_improv_(uint32_t now, bool connected) {
  // Der Dienst belegt Speicher, der beim Mithoeren ueber WLAN knapp ist. Deshalb gibt es ihn nur ohne WLAN.
  if (this->improv_service_ == nullptr) {
    if (this->improv_wanted_(now) && this->server_->is_running())
      this->setup_improv_();
  } else if (connected && this->improv_conn_ == 0xFFFF && this->improv_service_->is_running() &&
             now - this->disconnected_since_ > IMPROV_KEEP_MS) {
    this->improv_state_chr_ = this->improv_error_chr_ = this->improv_result_chr_ = nullptr;
    this->server_->remove_service(this->improv_service_->get_uuid(), this->improv_service_->get_inst_id());
    this->improv_service_ = nullptr;
  }
  if (this->improv_service_ != nullptr) {
    if (this->improv_button_)
      this->improv_.button(now);
    this->improv_.update(now, connected);
  }
  this->improv_button_ = false;
}

void BabyphoneComponent::setup_improv_() {
  auto *service = this->server_->create_service(ESPBTUUID::from_raw(IMPROV_SERVICE_UUID), false);
  if (service == nullptr) {
    ESP_LOGE(TAG, "Einrichtung aus Home Assistant nicht verfuegbar");
    this->improv_on_ = false;
    return;
  }
  const uint32_t tell = BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_NOTIFY;
  this->improv_state_chr_ = service->create_characteristic(std::string(IMPROV_STATE_UUID), tell);
  this->improv_state_chr_->add_descriptor(new BLE2902());  // NOLINT(cppcoreguidelines-owning-memory)
  this->improv_error_chr_ = service->create_characteristic(std::string(IMPROV_ERROR_UUID), tell);
  this->improv_error_chr_->add_descriptor(new BLE2902());  // NOLINT(cppcoreguidelines-owning-memory)
  this->improv_result_chr_ = service->create_characteristic(std::string(IMPROV_RESULT_UUID), tell);
  this->improv_result_chr_->add_descriptor(new BLE2902());  // NOLINT(cppcoreguidelines-owning-memory)
  auto *command = service->create_characteristic(std::string(IMPROV_COMMAND_UUID), BLECharacteristic::PROPERTY_WRITE,
                                                 ESP_GATT_PERM_WRITE);
  // Nur schreibbar und danach geleert, darin steht ein Passwort
  command->on_write([this, command](std::span<const uint8_t> data, uint16_t conn) {
    this->improv_conn_ = conn;
    this->improv_.write(data.data(), data.size(), conn, millis());
    command->set_value(std::vector<uint8_t>{});
  });
  auto *capabilities =
      service->create_characteristic(std::string(IMPROV_CAPABILITIES_UUID), BLECharacteristic::PROPERTY_READ);
  capabilities->set_value({0});
  // Damit faengt Home Assistant an. Beim Eintippen des Passworts soll niemand herausfliegen.
  capabilities->on_read([this](uint16_t conn) { this->improv_conn_ = conn; });
  this->improv_service_ = service;
  this->improv_.begin(this);
  this->server_->enqueue_start_service(service);
}

bool BabyphoneComponent::improv_try(const std::string &ssid, const std::string &password) {
  // Versucht gerade die App dasselbe, geht sie vor
  if (!this->trial_ssid_.empty() || !valid_network(ssid, password))
    return false;
  ESP_LOGI(TAG, "WLAN aus Home Assistant wird ausprobiert");
  this->start_trial_(ssid, password);
  return true;
}

void BabyphoneComponent::improv_state(uint8_t state) {
  this->improv_state_chr_->set_value({state});
  this->improv_state_chr_->notify();
}

void BabyphoneComponent::improv_error(uint8_t error) {
  this->improv_error_chr_->set_value({error});
  this->improv_error_chr_->notify();
}

void BabyphoneComponent::improv_result(const std::vector<uint8_t> &data) {
  this->improv_result_chr_->set_value(data.data(), data.size());
  this->improv_result_chr_->notify();
}

// ---------------------------------------------------------------------
//  Bluetooth: sich bemerkbar machen. Im Wechsel
//   - iBeacon: iOS zeigt damit die Mitteilung, auch wenn die App nicht laeuft. Nur nach dem Einstecken, sonst kaeme
//     "eingeschaltet" auch nach einem Update oder wenn das WLAN ausfaellt.
//   - Einrichtungsdienst: darueber findet die App das Geraet
//   - Improv: darueber findet Home Assistant das Geraet, solange ihm ein WLAN fehlt
// ---------------------------------------------------------------------
void BabyphoneComponent::update_advertising_(uint32_t now) {
  if (!this->service_->is_running() || !this->server_->is_running())
    return;
  // Eine Elternstation ohne WLAN bleibt auffindbar, damit die App eines eintragen kann
  const bool offline = this->parent_station_ ? this->networks_.count == 0 :
      !this->was_connected_ && now - this->disconnected_since_ > OFFLINE_ANNOUNCE_MS;
  const uint8_t clients = this->visitors_.size();
  // Bluetooth und WLAN teilen sich die Antenne. Beim Mithoeren ueber WLAN kaemen bei haeufigem Senden nur 7 statt
  // 32 KB/s an (gemessen am C3), der Ton haette sekundenlange Luecken. Ganz still darf er aber auch nicht sein, sonst
  // kaeme ein zweites, gesperrtes iPhone die ganze Nacht nicht herein.
  const bool busy = this->stream_->has_wifi_listeners();
  const bool improv = clients == 0 && this->improv_service_ != nullptr && this->improv_service_->is_running() &&
                      this->improv_wanted_(now);
  const bool announce =
      (millis_64() < ANNOUNCE_MS || offline || improv || this->pairing_gate_.is_pressed() || !this->trial_ssid_.empty()) && clients == 0;
  // Fuer die dauerhafte Verbindung bleibt er auffindbar, solange noch ein Platz frei ist
  const bool reachable = this->live_on_ && clients < this->server_->get_max_clients();
  // Der iBeacon ist nicht verbindbar und braucht keinen freien Platz. Eine Elternstation ist oft schneller verbunden,
  // als iOS ihn bemerkt.
  const bool beacon = this->iphone_beacon_ && !this->parent_station_ && !busy &&
                      this->pairing_window_.is_plugged_in() && millis_64() < ANNOUNCE_MS;
  if (!announce && !reachable && !beacon) {
    if (this->advertising_) {
      this->advertising_ = false;
      esp_ble_gap_stop_advertising();
    }
    return;
  }
  if (clients < this->adv_clients_)
    this->left_at_ = std::max<uint32_t>(now, 1);
  const bool expected_back = this->left_at_ != 0 && now - this->left_at_ < RETURN_MS;
  const uint16_t interval = busy ? (expected_back ? ADV_CALM : ADV_RARE) : announce ? ADV_FAST : ADV_CALM;
  const bool settled = !beacon && !improv && !this->adv_failed_ && this->advertising_ && this->advert_ == Advert::SETUP && this->adv_interval_ == interval &&
                       this->adv_clients_ == clients && now - this->last_phase_ < READVERTISE_MS;
  if (!settled && (!this->advertising_ || this->adv_clients_ != clients || this->adv_interval_ != interval || now - this->last_phase_ >= PHASE_MS)) {
    this->last_phase_ = now;
    this->adv_failed_ = false;
    if (this->advertising_)
      esp_ble_gap_stop_advertising();
    this->advertising_ = true;
    this->adv_interval_ = interval;
    this->adv_clients_ = clients;
    // Reihum: Einrichtungsdienst, iBeacon, Improv, ohne das, was gerade nicht gebraucht wird
    if (beacon && (this->advert_ == Advert::SETUP || (!announce && !reachable))) {
      this->advert_ = Advert::BEACON;
    } else if (this->advert_ != Advert::IMPROV && improv) {
      this->advert_ = Advert::IMPROV;
    } else {
      this->advert_ = Advert::SETUP;
    }
    this->advertise_(this->advert_, interval);
  }
}

void BabyphoneComponent::advertise_(Advert advert, uint16_t interval) {
  const bool beacon = advert == Advert::BEACON;
  this->adv_params_ = {};
  this->adv_params_.adv_int_min = interval;
  this->adv_params_.adv_int_max = interval;
  this->adv_params_.adv_type = beacon ? ADV_TYPE_NONCONN_IND : ADV_TYPE_IND;
  this->adv_params_.own_addr_type = BLE_ADDR_TYPE_PUBLIC;
  this->adv_params_.channel_map = ADV_CHNL_ALL;
  this->adv_params_.adv_filter_policy = ADV_FILTER_ALLOW_SCAN_ANY_CON_ANY;

  uint8_t data[31] = {0x02, 0x01, 0x06};
  size_t len = 3;
  if (beacon) {
    const uint8_t head[] = {0x1A, 0xFF, 0x4C, 0x00, 0x02, 0x15};
    memcpy(data + len, head, sizeof(head));
    len += sizeof(head);
    memcpy(data + len, BEACON_UUID, 16);
    len += 16;
    const uint8_t tail[] = {0x00, 0x01, 0x00, 0x01, 0xC5};  // Major 1, Minor 1, -59 dBm in 1 m
    memcpy(data + len, tail, sizeof(tail));
    len += sizeof(tail);
  } else {
    data[len++] = 0x11;
    data[len++] = 0x07;  // vollstaendige Liste mit 128-Bit-UUIDs
    const bool improv = advert == Advert::IMPROV;
    const auto uuid = ESPBTUUID::from_raw(improv ? IMPROV_SERVICE_UUID : SERVICE_UUID).get_uuid();
    memcpy(data + len, uuid.uuid.uuid128, 16);
    len += 16;
    if (improv) {
      // Zustand unter der Kennung 0x4677. Damit sind die 31 Bytes genau voll.
      const uint8_t info[] = {0x09, 0x16, 0x77, 0x46, this->improv_.state(), 0, 0, 0, 0, 0};
      static_assert(3 + 18 + sizeof(info) == sizeof(data));
      memcpy(data + len, info, sizeof(info));
      len += sizeof(info);
    }

    uint8_t rsp[31];
    const std::string name = App.get_name().c_str();
    const size_t n = std::min<size_t>(name.size(), 29);
    rsp[0] = n + 1;
    rsp[1] = 0x09;
    memcpy(rsp + 2, name.data(), n);
    esp_ble_gap_config_scan_rsp_data_raw(rsp, n + 2);
  }
  // Gestartet wird, sobald die Daten gesetzt sind (gap_event_handler)
  esp_ble_gap_config_adv_data_raw(data, len);
}

void BabyphoneComponent::gap_event_handler(esp_gap_ble_cb_event_t event, esp_ble_gap_cb_param_t *param) {
  if (event == ESP_GAP_BLE_ADV_DATA_RAW_SET_COMPLETE_EVT && this->advertising_)
    esp_ble_gap_start_advertising(&this->adv_params_);
  if (event == ESP_GAP_BLE_ADV_START_COMPLETE_EVT && param->adv_start_cmpl.status != ESP_BT_STATUS_SUCCESS)
    this->adv_failed_ = true;
}

}  // namespace esphome::babyphone

#endif
