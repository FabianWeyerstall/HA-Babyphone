#include "live_ble.h"

#ifdef USE_ESP32

#include "esphome/components/esp32_ble_server/ble_2902.h"

#include <esp_bt.h>
#include <esp_gap_ble_api.h>
#include <esp_gatt_common_api.h>
#include <esp_gatts_api.h>

#include "esphome/core/hal.h"

#include <algorithm>
#include <cstring>

namespace esphome::babyphone {

using esp32_ble::ESPBTUUID;
using esp32_ble_server::BLE2902;
using esp32_ble_server::BLECharacteristic;

static constexpr uint8_t MAX_WAITING = 6;
static constexpr uint32_t CONFIRM_TIMEOUT_MS = 2000;

/// Freie Plaetze in der Warteschlange des Bluetooth-Stapels fuer diese Verbindung
static uint8_t free_places(uint16_t conn) { return std::min<uint16_t>(esp_ble_get_cur_sendable_packets_num(conn), 255); }

bool LiveBle::setup(esp32_ble_server::BLEServer *ble, audio_stream::AudioStreamComponent *stream, Messages *messages,
                    const std::string &key) {
  this->ble_ = ble;
  this->stream_ = stream;
  this->messages_ = messages;
  this->server_.begin(this, this);
  this->server_.set_key(key);

  auto *service = ble->create_service(ESPBTUUID::from_raw(LIVE_SERVICE_UUID), false);
  if (service == nullptr)
    return false;
  auto *control = service->create_characteristic(
      std::string(LIVE_CONTROL_UUID), BLECharacteristic::PROPERTY_WRITE | BLECharacteristic::PROPERTY_WRITE_NR,
      ESP_GATT_PERM_WRITE);
  control->on_write([this](std::span<const uint8_t> data, uint16_t conn) {
    this->server_.on_control(conn, data.data(), data.size(), millis());
  });
  // Gesendet wird unten an jede Gegenstelle einzeln, nicht mit notify(): Das ginge an alle, auch ohne Anmeldung
  for (const char *uuid : {LIVE_EVENTS_UUID, LIVE_AUDIO_UUID}) {
    auto *c = service->create_characteristic(std::string(uuid), BLECharacteristic::PROPERTY_NOTIFY);
    c->add_descriptor(new BLE2902());  // NOLINT(cppcoreguidelines-owning-memory)
  }
  ble->enqueue_start_service(service);
  ble->on_connect([this](uint16_t conn) { this->server_.on_connect(conn); });
  ble->on_disconnect([this](uint16_t conn) {
    this->server_.on_disconnect(conn);
    std::erase_if(this->flows_, [conn](const Flow &f) { return f.conn == conn; });
  });
  return true;
}

void LiveBle::gatts_event_handler(esp_gatts_cb_event_t event, esp_gatt_if_t gatts_if,
                                  esp_ble_gatts_cb_param_t *param) {
  switch (event) {
    case ESP_GATTS_REG_EVT:
      esp_ble_gatt_set_local_mtu(247);  // passt genau in ein Funkpaket, geht erst mit laufendem Bluetooth
      break;
    case ESP_GATTS_DISCONNECT_EVT:
      this->forget_places_();
      break;
    case ESP_GATTS_CONNECT_EVT:
      this->forget_places_();
      if (param->connect.link_role == 1) {  // jemand hat sich mit uns verbunden, nicht umgekehrt
        memcpy(this->flow_(param->connect.conn_id).address, param->connect.remote_bda, sizeof(esp_bd_addr_t));
        // Ueblich sind 3 bis 9 dBm. Verbunden wechselt Bluetooth staendig den Kanal, dann sind in der EU bis 20 erlaubt.
#ifdef CONFIG_IDF_TARGET_ESP32
        esp_ble_tx_power_set(ESP_BLE_PWR_TYPE_DEFAULT, ESP_PWR_LVL_P9);  // mehr kann der klassische ESP32 nicht
#else
        esp_ble_tx_power_set_enhanced(ESP_BLE_ENHANCED_PWR_TYPE_CONN, param->connect.conn_handle, ESP_PWR_LVL_P15);
#endif
      }
      break;
    case ESP_GATTS_ADD_CHAR_EVT: {
      const auto uuid = ESPBTUUID::from_uuid(param->add_char.char_uuid);
      if (uuid == ESPBTUUID::from_raw(LIVE_EVENTS_UUID))
        this->events_handle_ = param->add_char.attr_handle;
      if (uuid == ESPBTUUID::from_raw(LIVE_AUDIO_UUID))
        this->audio_handle_ = param->add_char.attr_handle;
      break;
    }
    case ESP_GATTS_MTU_EVT:
      this->server_.on_mtu(param->mtu.conn_id, param->mtu.mtu);
      break;
    case ESP_GATTS_CONGEST_EVT:
      this->flow_(param->congest.conn_id).congested = param->congest.congested;
      break;
    case ESP_GATTS_CONF_EVT: {
      // Kommt auch fuer Benachrichtigungen ohne Bestaetigung, sobald der Stapel sie verarbeitet hat
      auto &flow = this->flow_(param->conf.conn_id);
      if (flow.waiting > 0)
        flow.waiting--;
      flow.last = millis();
      if (param->conf.status != ESP_GATT_OK && param->conf.handle == this->events_handle_)
        this->server_.resend(param->conf.conn_id);
      break;
    }
    default:
      break;
  }
}

LiveBle::Flow &LiveBle::flow_(uint16_t conn) {
  for (auto &f : this->flows_) {
    if (f.conn == conn)
      return f;
  }
  this->flows_.push_back(Flow{conn});
  return this->flows_.back();
}

void LiveBle::forget_places_() {
  // Der Stapel verteilt die Plaetze neu, sobald eine Verbindung dazukommt oder wegfaellt
  for (auto &f : this->flows_)
    f.places = 0;
}

bool LiveBle::notify_(uint16_t conn, uint16_t handle, const uint8_t *data, size_t len, uint8_t max_waiting) {
  auto &flow = this->flow_(conn);
  const uint32_t now = millis();
  if (flow.waiting > 0 && now - flow.last > CONFIRM_TIMEOUT_MS)
    flow.waiting = 0;  // eine Bestaetigung ging verloren, nicht fuer immer schweigen
  if (handle == 0 || flow.congested || flow.waiting >= max_waiting)
    return false;
  if (handle == this->audio_handle_) {
    // Bei Stau verwirft der Stapel auch die Antwort auf einen Schreibbefehl, ohne es zu melden. Die Gegenstelle wartet
    // dann 30 s darauf und trennt. Deshalb darf der Ton die Warteschlange nie weiter als bis zur Haelfte fuellen.
    // Wie viele Plaetze es gibt, haengt von der Zahl der Verbindungen ab, darum der Vergleich mit dem Hoechstwert.
    const uint8_t free = free_places(conn);
    flow.places = std::max(flow.places, free);
    if (!audio_may_send(free, flow.places))
      return false;
  }
  const bool ok = esp_ble_gatts_send_indicate(this->ble_->get_gatts_if(), conn, handle, len, const_cast<uint8_t *>(data),
                                              false) == ESP_OK;
  if (ok) {
    flow.waiting++;
    flow.last = now;
  }
  return ok;
}

bool LiveBle::send_event(uint16_t conn, const uint8_t *data, size_t len) {
  // ESP_OK heisst nur "eingereiht". Bei vollem Kanal verwirft der Stapel es spaeter still. Eine Meldung geht deshalb
  // erst los, wenn alles davor verarbeitet ist und kein Stau gemeldet wurde.
  return this->notify_(conn, this->events_handle_, data, len, 1);
}

bool LiveBle::send_audio(uint16_t conn, const uint8_t *data, size_t len) {
  return this->notify_(conn, this->audio_handle_, data, len, MAX_WAITING);
}

void LiveBle::set_fast(uint16_t conn, bool on) {
  // Nur ein Wunsch, die Gegenseite entscheidet. Die Werte halten die Regeln von Apple ein (Vielfache von 15 ms).
  // Ohne ihn fragt die Elternstation alle 10 ms nach, auch wenn nichts zu sagen ist.
  esp_ble_conn_update_params_t p{};
  memcpy(p.bda, this->flow_(conn).address, sizeof(esp_bd_addr_t));
  p.min_int = on ? 24 : 72;  // 30 oder 90 ms
  p.max_int = on ? 36 : 96;  // 45 oder 120 ms
  p.latency = 0;
  p.timeout = 800;  // 8 s
  esp_ble_gap_update_conn_params(&p);
}

void LiveBle::disconnect(uint16_t conn) { esp_ble_gatts_close(this->ble_->get_gatts_if(), conn); }

}  // namespace esphome::babyphone

#endif
