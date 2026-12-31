#include "parent_ble.h"

#ifdef USE_ESP32

#include "esphome/core/hal.h"
#include "esphome/core/log.h"

#include <esp_bt.h>
#include <esp_gap_ble_api.h>
#include <esp_gatt_common_api.h>

namespace esphome::elternstation {

static const char *const TAG = "elternstation.ble";

using esp32_ble::ESPBTUUID;
using esp32_ble_tracker::ClientState;
using esp32_ble_tracker::global_esp32_ble_tracker;

static const char *const SETUP_SERVICE = "7c3e0001-5b1a-4f0e-9a55-ba61f0e00001";
static const char *const SETUP_COMMAND = "7c3e0002-5b1a-4f0e-9a55-ba61f0e00001";
static const char *const SETUP_STATUS = "7c3e0003-5b1a-4f0e-9a55-ba61f0e00001";

static constexpr int PAIR_MIN_RSSI = -70;                 // nur was wirklich daneben liegt, nicht das Geraet der Nachbarn
static constexpr uint32_t PAIR_TIMEOUT_MS = 20 * 1000;
static constexpr uint32_t ANSWER_MS = 3 * 1000;
static constexpr uint32_t BUTTON_LIMIT_MS = 10 * 60 * 1000;  // laenger laesst sich ein Babyphone nach dem Einstecken nicht koppeln
static constexpr uint32_t SEARCH_LIMIT_MS = 3 * 60 * 1000;
static constexpr uint32_t CANDIDATE_GONE_MS = 15 * 1000;
static constexpr uint32_t SILENT_MS = 6 * 1000;           // Lebenszeichen kommen alle 500 ms
static constexpr uint32_t CONNECT_TIMEOUT_MS = 20 * 1000;
static constexpr uint32_t GREETING_MS = 10 * 1000;         // so lange darf die Begruessung dauern
static constexpr uint32_t RSSI_EVERY_MS = 1000;
static constexpr uint32_t RETRY_REFUSED_MS = 60 * 1000;
static constexpr uint16_t MTU = 247;                      // passt genau in ein Funkpaket

void ParentBle::begin(BabyClient *client, std::function<void(const int16_t *, size_t)> audio,
                      std::function<void(const Target &)> paired, const std::string &own_name) {
  this->client_ = client;
  this->paired_ = std::move(paired);
  this->own_name_ = own_name;
  this->live_.begin(
      [this](const std::vector<uint8_t> &part) { this->write_(this->control_, part); },
      [this](const std::string &line) { this->client_->feed_line(line); }, std::move(audio));
}

// ---------------------------------------------------------------------
//  Wuensche von aussen
// ---------------------------------------------------------------------
void ParentBle::set_enabled(bool on) {
  if (on == this->enabled_)
    return;
  this->enabled_ = on;
  this->retry_wait_ = 0;
  if (!on && !this->is_joining_() && this->state() != ClientState::IDLE)
    this->disconnect();
}

void ParentBle::set_target(const Target &target) {
  const bool same = target.address == this->target_.address && strcmp(target.key, this->target_.key) == 0;
  this->target_ = target;
  this->retry_wait_ = 0;
  if (!same && this->state() != ClientState::IDLE && this->state() != ClientState::INIT)
    this->disconnect();
}

void ParentBle::start_pairing() {
  this->search_since_ = millis();
  this->search_();
}

void ParentBle::search_() {
  this->pairing_ = Pairing::SEARCHING;
  this->pairing_since_ = millis();
  this->candidate_ = Target{};
  this->candidate_rssi_ = -127;
  if (this->state() != ClientState::IDLE && this->state() != ClientState::INIT)
    this->disconnect();
}

void ParentBle::stop_pairing() {
  if (this->is_joining_())
    this->disconnect();
  this->pairing_ = Pairing::IDLE;
}

void ParentBle::confirm_pairing() {
  if (this->candidate_.address == 0)
    return;
  this->pairing_ = Pairing::CONNECTING;
  this->pairing_since_ = millis();
  this->button_since_ = 0;
}

void ParentBle::fail_pairing_(Pairing state) {
  this->pairing_ = state;
  if (this->state() != ClientState::IDLE)
    this->disconnect();
}

void ParentBle::retry_later_(uint32_t ms) {
  this->quiet_since_ = millis();
  this->retry_wait_ = ms;
}

// ---------------------------------------------------------------------
void ParentBle::tick(uint32_t now) {
  const bool idle = this->state() == ClientState::IDLE;
  this->live_.tick(now);
  // Das Babyphone trennt vor dem Koppeln erst fremde Geraete, der Schluessel kann also etwas spaeter kommen
  if (this->is_joining_() && (this->step_ == Step::PAIR_ASK || this->step_ == Step::PAIR_BUTTON) && !this->writing_ &&
      this->state() == ClientState::ESTABLISHED &&
      now - this->last_status_ >= (this->step_ == Step::PAIR_BUTTON ? 2000 : 500)) {  // einem iPhone den Vortritt lassen
    this->last_status_ = now;
    this->read_status_();
  }
  // Nach dem Koppeln bei "Nur WLAN" nicht verbunden bleiben, das belegt einen Platz am Babyphone
  if (!this->enabled_ && !this->is_joining_() && this->state() == ClientState::ESTABLISHED &&
      now - this->paired_at_ > 2000) {
    this->paired_at_ = now;
    this->disconnect();
  }

  if (this->pairing_ == Pairing::CONNECTING && now - this->pairing_since_ > PAIR_TIMEOUT_MS)
    this->fail_pairing_(Pairing::FAILED);
  if (this->pairing_ == Pairing::BUTTON && now - this->button_since_ > BUTTON_LIMIT_MS)
    this->fail_pairing_(Pairing::DENIED);
  if (this->pairing_ == Pairing::FOUND && now - this->candidate_seen_ > CANDIDATE_GONE_MS)
    this->search_();
  // Vergessene Suche: Solange sie laeuft, ruht die Verbindung zum schon gekoppelten Babyphone
  if ((this->pairing_ == Pairing::SEARCHING || this->pairing_ == Pairing::FOUND || this->pairing_ == Pairing::BUTTON) &&
      this->target_.address != 0 && now - this->search_since_ > SEARCH_LIMIT_MS)
    this->stop_pairing();

  // Suchen kostet Strom und Antennenzeit, also nur, wenn wirklich etwas gesucht wird
  const bool looking = this->pairing_ == Pairing::SEARCHING || this->pairing_ == Pairing::FOUND ||
                       this->is_joining_();
  const bool wanted = this->enabled_ && this->target_.address != 0 && now - this->quiet_since_ >= this->retry_wait_;
  // Steht das WLAN, genuegt es, ab und zu nach der Reserve zu sehen. Faellt es aus, wird sofort durchgehend gesucht.
  const bool turn = !this->client_->is_wifi_up() || now % 60000 < 15000;
  const bool scan = idle && (looking || (wanted && turn));
  if (scan != this->scanning_) {
    this->scanning_ = scan;
    global_esp32_ble_tracker->set_scan_continuous(scan);
    if (scan) {
      global_esp32_ble_tracker->start_scan_if_idle();
    } else {
      global_esp32_ble_tracker->stop_scan();
    }
  } else if (scan) {
    global_esp32_ble_tracker->start_scan_if_idle();
  }

  // Steht die Funkverbindung, aber es kommt nichts mehr, lieber neu verbinden
  if (this->state() == ClientState::ESTABLISHED && !this->is_joining_()) {
    const uint32_t limit = this->is_up() ? SILENT_MS : CONNECT_TIMEOUT_MS;
    // Andere Pakete halten last_event_ frisch, ohne Begruessung nuetzen sie aber nichts
    const bool no_greeting = this->live_.state() == LiveClient::State::GREETING && now - this->greeted_at_ > GREETING_MS;
    if (no_greeting || now - this->last_event_ > limit) {
      ESP_LOGW(TAG, "Keine Lebenszeichen ueber Bluetooth, verbinde neu");
      this->last_event_ = this->greeted_at_ = now;
      this->disconnect();
    }
  }
  if (this->is_up() && now - this->last_rssi_ >= RSSI_EVERY_MS) {
    this->last_rssi_ = now;
    esp_ble_gap_read_rssi(this->remote_bda_);
  }

  if (this->live_.state() == LiveClient::State::REFUSED) {
    ESP_LOGW(TAG, "Babyphone lehnt Bluetooth ab: %s", this->live_.reason().c_str());
    this->live_.stop();
    this->retry_later_(RETRY_REFUSED_MS);
    this->disconnect();
  }
  if (this->is_up() != this->was_up_) {
    this->was_up_ = this->is_up();
    ESP_LOGI(TAG, "Bluetooth-Verbindung %s", this->was_up_ ? "steht" : "beendet");
    this->client_->set_bluetooth_up(this->was_up_);
  }
}

// ---------------------------------------------------------------------
//  Finden
// ---------------------------------------------------------------------
bool ParentBle::take_(const esp32_ble_tracker::ESPBTDevice &device) {
  this->set_state(ClientState::DISCOVERED);
  this->set_address(device.address_uint64());
  this->set_remote_addr_type(device.get_address_type());
  this->last_event_ = millis();
  return true;
}

bool ParentBle::parse_device(const esp32_ble_tracker::ESPBTDevice &device) {
  if (this->state() != ClientState::IDLE || this->get_gattc_if() == ESP_GATT_IF_NONE)
    return false;
  const uint64_t address = device.address_uint64();

  if (this->is_joining_())
    return address == this->candidate_.address && this->take_(device);

  if (this->pairing_ == Pairing::SEARCHING || this->pairing_ == Pairing::FOUND) {
    const auto wanted = ESPBTUUID::from_raw(SETUP_SERVICE);
    bool match = false;
    for (const auto &uuid : device.get_service_uuids())
      match = match || uuid == wanted;
    const std::string name(device.get_name().c_str(), device.get_name().size());
    // Der Name kommt mit einem zweiten Funkpaket und kann beim ersten Mal noch fehlen
    if (!match || name.empty() || name == this->own_name_ || device.get_rssi() < PAIR_MIN_RSSI)
      return false;
    if (address == this->candidate_.address || device.get_rssi() > this->candidate_rssi_ + 6) {
      this->candidate_ = Target{};
      strncpy(this->candidate_.name, name.c_str(), sizeof(this->candidate_.name) - 1);
      this->candidate_.address = address;
      this->candidate_rssi_ = device.get_rssi();
      this->candidate_seen_ = millis();
      this->pairing_ = Pairing::FOUND;
    }
    return false;
  }

  if (!this->enabled_ || this->target_.address == 0 || address != this->target_.address ||
      millis() - this->quiet_since_ < this->retry_wait_)
    return false;
  return this->take_(device);
}

// ---------------------------------------------------------------------
//  Verbunden
// ---------------------------------------------------------------------
uint16_t ParentBle::handle_of_(const char *service, const char *characteristic) {
  auto *c = this->get_characteristic(ESPBTUUID::from_raw(service), ESPBTUUID::from_raw(characteristic));
  return c == nullptr ? 0 : c->handle;
}

void ParentBle::ready_() {
  esp_ble_gap_set_pkt_data_len(this->remote_bda_, 251);
  this->outbox_.clear();
  this->writing_ = false;
  this->last_event_ = millis();
  if (!this->is_joining_()) {
    this->go_live_();
    return;
  }
  this->command_ = this->handle_of_(SETUP_SERVICE, SETUP_COMMAND);
  this->status_ = this->handle_of_(SETUP_SERVICE, SETUP_STATUS);
  if (this->command_ == 0 || this->status_ == 0 || this->register_for_notify(this->status_) != ESP_OK) {
    this->fail_pairing_(Pairing::FAILED);
    return;
  }
  this->step_ = Step::PAIR_SUBSCRIBE;
}

void ParentBle::go_live_() {
  this->control_ = this->handle_of_(babyphone::LIVE_SERVICE_UUID, babyphone::LIVE_CONTROL_UUID);
  this->events_ = this->handle_of_(babyphone::LIVE_SERVICE_UUID, babyphone::LIVE_EVENTS_UUID);
  this->audio_ = this->handle_of_(babyphone::LIVE_SERVICE_UUID, babyphone::LIVE_AUDIO_UUID);
  if (this->control_ == 0 || this->events_ == 0 || this->audio_ == 0) {
    ESP_LOGW(TAG, "Dieses Babyphone kann noch keine Bluetooth-Verbindung (alte Firmware)");
    this->retry_later_(10 * RETRY_REFUSED_MS);
    this->disconnect();
    return;
  }
  this->step_ = Step::LIVE_EVENTS;
  this->register_for_notify(this->events_);
}

/// Eine Benachrichtigung ist bestellt. Die naechste erst danach, Bluedroid kann hier nur eines auf einmal.
void ParentBle::subscribed_() {
  switch (this->step_) {
    case Step::PAIR_SUBSCRIBE:
      this->ask_();
      break;
    case Step::LIVE_EVENTS:
      this->step_ = Step::LIVE_AUDIO;
      this->register_for_notify(this->audio_);
      break;
    case Step::LIVE_AUDIO:
      this->step_ = Step::LIVE;
      this->greeted_at_ = millis();
      this->live_.start(this->target_.key, this->mtu_ - 3);
      break;
    default:
      break;
  }
}

void ParentBle::ask_() {
  this->step_ = Step::PAIR_ASK;
  this->asked_at_ = millis();
  // Schluesselaustausch: Der Schluessel des Babyphones kommt nur noch verschluesselt durch die Luft
  this->noise_ = std::make_unique<babyphone::NoiseSession>(true, "", babyphone::NoiseSession::PAIRING);
  const auto hello = this->noise_->write_handshake();
  this->command_text_("pair\n" + babyphone::to_hex(hello.data(), hello.size()));
}

/// Am Babyphone fehlt der Druck auf die Taste, oder dort wird gerade ein anderes Geraet eingerichtet
void ParentBle::wait_for_button_() {
  this->step_ = Step::PAIR_BUTTON;
  this->pairing_ = Pairing::BUTTON;
  if (this->button_since_ == 0)
    this->button_since_ = std::max<uint32_t>(millis(), 1);
}

void ParentBle::write_(uint16_t handle, std::vector<uint8_t> data) {
  this->outbox_.push_back({handle, std::move(data)});
  if (!this->writing_)
    this->write_next_();
}

void ParentBle::command_text_(const std::string &text) {
  for (auto &part : babyphone::split_text(text, std::clamp<size_t>(this->mtu_ - 3, 20, 150)))
    this->write_(this->command_, part);
}

void ParentBle::write_next_() {
  this->writing_ = false;
  if (this->outbox_.empty() || this->state() != ClientState::ESTABLISHED)
    return;
  Write next = std::move(this->outbox_.front());
  this->outbox_.pop_front();
  this->writing_ = esp_ble_gattc_write_char(this->get_gattc_if(), this->get_conn_id(), next.handle, next.data.size(),
                                            next.data.data(), ESP_GATT_WRITE_TYPE_RSP, ESP_GATT_AUTH_REQ_NONE) == ESP_OK;
}

void ParentBle::read_status_() {
  esp_ble_gattc_read_char(this->get_gattc_if(), this->get_conn_id(), this->status_, ESP_GATT_AUTH_REQ_NONE);
}

void ParentBle::handle_status_(const std::string &json) {
  std::string state, pair, box, name, role;
  if (!this->is_joining_() || !json_field(json, "state", state))
    return;
  if (json_field(json, "role", role) && role == "parent") {
    this->fail_pairing_(Pairing::FAILED);  // selbst eine Elternstation
    return;
  }
  json_field(json, "pair", pair);  // fehlt vor Firmware 4.6
  if (this->step_ == Step::PAIR_BUTTON && pair == "open") {
    this->pairing_ = Pairing::CONNECTING;
    this->pairing_since_ = millis();
    this->ask_();
    return;
  }
  if (this->step_ == Step::PAIR_ASK && state == "denied" && pair == "button") {
    this->wait_for_button_();
    return;
  }
  if ((this->step_ == Step::PAIR_ASK && state == "denied") || (this->step_ == Step::PAIR_BUTTON && pair == "closed")) {
    this->fail_pairing_(Pairing::DENIED);
    return;
  }
  if (this->step_ == Step::PAIR_ASK && state == "paired" && json_field(json, "box", box) &&
      json_field(json, "name", name)) {
    std::string key;
    babyphone::Bytes reply;
    // Passt die Antwort nicht, war sie fuer jemand anderen
    if (this->noise_ == nullptr || this->noise_->ready() || !babyphone::from_hex(box, reply) ||
        !this->noise_->read_handshake(reply.data(), reply.size(), &key) || key.empty() ||
        key.size() >= sizeof(this->candidate_.key)) {
      if (pair.empty()) {
        this->fail_pairing_(Pairing::FAILED);
      } else {
        this->wait_for_button_();
      }
      return;
    }
    strncpy(this->candidate_.key, key.c_str(), sizeof(this->candidate_.key) - 1);
    strncpy(this->candidate_.name, name.c_str(), sizeof(this->candidate_.name) - 1);
    // Wer ein Display danebenhaelt und koppelt, will es ohne Umweg ueber die App benutzen
    this->step_ = Step::PAIR_ALLOW;
    static const std::string ALLOW = "live\n1";
    babyphone::Bytes sealed(ALLOW.size() + babyphone::NoiseSession::TAG);
    this->noise_->seal(0, reinterpret_cast<const uint8_t *>(ALLOW.data()), ALLOW.size(), sealed.data());
    this->command_text_("do\n" + babyphone::to_hex(sealed.data(), sealed.size()));
    return;
  }
  // Keine Antwort: Die Taste kam genau dazwischen, oder ein anderes Geraet war schneller. Bei "open" fragt er wieder.
  if (this->step_ == Step::PAIR_ASK && !pair.empty() && millis() - this->asked_at_ > ANSWER_MS)
    this->wait_for_button_();
}

void ParentBle::on_disconnect_complete(esp_err_t reason) {
  this->live_.stop();
  this->noise_.reset();
  this->step_ = Step::IDLE;
  this->outbox_.clear();
  this->writing_ = false;
  this->rssi_ = 0;
}

bool ParentBle::gattc_event_handler(esp_gattc_cb_event_t event, esp_gatt_if_t gattc_if,
                                    esp_ble_gattc_cb_param_t *param) {
  if (!BLEClientBase::gattc_event_handler(event, gattc_if, param))
    return false;
  switch (event) {
    case ESP_GATTC_REG_EVT:
      esp_ble_gatt_set_local_mtu(MTU);
      break;
    case ESP_GATTC_CONNECT_EVT:  // wie beim Babyphone, siehe live_ble.cpp. Beide Seiten muessen weit genug kommen.
      esp_ble_tx_power_set_enhanced(ESP_BLE_ENHANCED_PWR_TYPE_CONN, param->connect.conn_handle, ESP_PWR_LVL_P15);
      break;
    case ESP_GATTC_SEARCH_CMPL_EVT:
      this->ready_();
      break;
    case ESP_GATTC_WRITE_DESCR_EVT:
      if (param->write.status == ESP_GATT_OK)
        this->subscribed_();
      break;
    case ESP_GATTC_WRITE_CHAR_EVT:
      this->write_next_();
      if (this->writing_ || !this->is_joining_())
        break;
      if (this->step_ == Step::PAIR_ASK) {
        this->read_status_();
      } else if (this->step_ == Step::PAIR_ALLOW) {
        this->pairing_ = Pairing::DONE;
        this->paired_at_ = millis();
        ESP_LOGI(TAG, "Gekoppelt mit %s", this->candidate_.name);
        this->target_ = this->candidate_;
        this->paired_(this->candidate_);  // speichert und setzt dasselbe Ziel, trennt also nicht
        this->go_live_();
      }
      break;
    case ESP_GATTC_READ_CHAR_EVT:
      if (param->read.status == ESP_GATT_OK && param->read.handle == this->status_)
        this->handle_status_(std::string(reinterpret_cast<const char *>(param->read.value), param->read.value_len));
      break;
    case ESP_GATTC_NOTIFY_EVT:
      this->last_event_ = millis();
      if (param->notify.handle == this->events_) {
        this->live_.on_events(param->notify.value, param->notify.value_len);
      } else if (param->notify.handle == this->audio_) {
        this->live_.on_audio(param->notify.value, param->notify.value_len);
      }
      break;
    default:
      break;
  }
  return true;
}

void ParentBle::gap_event_handler(esp_gap_ble_cb_event_t event, esp_ble_gap_cb_param_t *param) {
  BLEClientBase::gap_event_handler(event, param);
  if (event == ESP_GAP_BLE_READ_RSSI_COMPLETE_EVT && param->read_rssi_cmpl.status == ESP_BT_STATUS_SUCCESS &&
      memcmp(param->read_rssi_cmpl.remote_addr, this->remote_bda_, sizeof(esp_bd_addr_t)) == 0)
    this->rssi_ = param->read_rssi_cmpl.rssi;
}

}  // namespace esphome::elternstation

#endif
