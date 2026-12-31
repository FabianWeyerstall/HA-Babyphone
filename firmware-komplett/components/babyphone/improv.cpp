#include "improv.h"

namespace esphome::babyphone {

static constexpr uint8_t WIFI_SETTINGS = 1;
static constexpr size_t FRAME = 3;  // Befehl, Laenge, Pruefsumme

static bool valid(const std::vector<uint8_t> &data) {
  uint8_t sum = 0;
  for (size_t i = 0; i + 1 < data.size(); i++)
    sum += data[i];
  return sum == data.back();
}

/// Ein Text mit vorangestellter Laenge. false: passt nicht in die Nachricht
static bool take_text(const std::vector<uint8_t> &data, size_t &at, std::string &text) {
  const size_t end = data.size() - 1;  // dahinter steht die Pruefsumme
  if (at >= end || data[at] > end - at - 1)
    return false;
  text.assign(data.begin() + at + 1, data.begin() + at + 1 + data[at]);
  at += 1 + data[at];
  return true;
}

void Improv::begin(ImprovHost *host) {
  this->host_ = host;
  host->improv_state(this->state_);
  host->improv_error(NONE);
}

void Improv::set_state_(State state) {
  if (state == this->state_)
    return;
  this->state_ = state;
  this->host_->improv_state(state);
}

void Improv::update(uint32_t now, bool online) {
  if (this->state_ == PROVISIONING)
    return;  // finished() entscheidet
  if (online) {
    this->set_state_(PROVISIONED);
  } else if (this->state_ == PROVISIONED || (this->state_ == AUTHORIZED && now - this->button_at_ > AUTHORIZED_MS)) {
    this->set_state_(WAIT_FOR_BUTTON);
  }
}

void Improv::button(uint32_t now) {
  if (this->state_ != WAIT_FOR_BUTTON && this->state_ != AUTHORIZED)
    return;
  this->button_at_ = now;
  this->fails_ = 0;
  this->set_state_(AUTHORIZED);
}

void Improv::disconnected(uint16_t conn) {
  if (conn != this->conn_)
    return;
  this->conn_ = 0xFFFF;
  this->buffer_.clear();
}

void Improv::write(const uint8_t *data, size_t len, uint16_t conn, uint32_t now) {
  if (conn != this->conn_ || now - this->part_at_ > PART_MS)
    this->buffer_.clear();
  this->conn_ = conn;
  this->part_at_ = now;
  this->buffer_.insert(this->buffer_.end(), data, data + len);
  if (this->buffer_.size() < 2 || this->buffer_.size() < FRAME + this->buffer_[1])
    return;  // der Rest kommt noch
  const std::vector<uint8_t> all = std::move(this->buffer_);
  this->buffer_.clear();
  if (all.size() != FRAME + all[1] || !valid(all)) {
    this->host_->improv_error(INVALID);
    return;
  }
  this->command_(all);
}

void Improv::command_(const std::vector<uint8_t> &data) {
  if (data[0] != WIFI_SETTINGS) {
    this->host_->improv_error(UNKNOWN_COMMAND);
    return;
  }
  std::string ssid, password;
  size_t at = 2;
  if (!take_text(data, at, ssid) || !take_text(data, at, password) || at != data.size() - 1) {
    this->host_->improv_error(INVALID);
    return;
  }
  if (this->state_ == PROVISIONED) {
    // Inzwischen auf anderem Weg verbunden. Mit NOT_AUTHORIZED wuerde Home Assistant endlos auf die Taste warten.
    if (ssid == this->host_->improv_current_ssid()) {
      this->host_->improv_error(NONE);
      this->host_->improv_result({WIFI_SETTINGS, 0, WIFI_SETTINGS});
    } else {
      this->host_->improv_error(CANNOT_CONNECT);
    }
    return;
  }
  if (this->state_ != AUTHORIZED) {
    this->host_->improv_error(this->state_ == PROVISIONING ? CANNOT_CONNECT : NOT_AUTHORIZED);
    return;
  }
  this->host_->improv_error(NONE);
  this->set_state_(PROVISIONING);
  if (!this->host_->improv_try(ssid, password)) {
    this->set_state_(AUTHORIZED);
    this->host_->improv_error(CANNOT_CONNECT);
  }
}

void Improv::finished(bool ok, uint32_t now) {
  if (this->state_ != PROVISIONING)
    return;
  if (ok) {
    this->set_state_(PROVISIONED);
    // Ohne Adresse: Home Assistant findet das Babyphone danach selbst im Netz und bietet es zum Einbinden an
    this->host_->improv_result({WIFI_SETTINGS, 0, WIFI_SETTINGS});
  } else {
    // Meist ein Tippfehler. Fuer den naechsten Versuch soll niemand noch einmal zur Taste laufen. Endlos geht das
    // nicht, sonst koennte ein Fremder in der Naehe die Freigabe mit falschen Passwoertern offen halten.
    if (++this->fails_ > MAX_FAILS) {
      this->set_state_(WAIT_FOR_BUTTON);
    } else {
      this->button_at_ = now;
      this->set_state_(AUTHORIZED);
    }
    this->host_->improv_error(CANNOT_CONNECT);
  }
}

}  // namespace esphome::babyphone
