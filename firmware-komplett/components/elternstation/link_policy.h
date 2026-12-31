#pragma once
// Entscheidet, ob WLAN oder Bluetooth Meldungen und Ton bringt.
// Ueblich: WLAN ist der Hauptweg, Bluetooth steht als Reserve bereit und springt sofort ein.
// Zum Stromsparen: Reicht Bluetooth, bleibt das WLAN aus.
// Grundsatz: Erst steht der neue Weg, dann endet der alte. Lieber einmal zu lange WLAN als eine Luecke.

#include <cstdint>

namespace esphome::elternstation {

enum class LinkMode : uint8_t { AUTOMATIC, WIFI_ONLY, SAVE_POWER };

class LinkPolicy {
 public:
  static constexpr float GOOD_DBM = -78;
  static constexpr float WEAK_DBM = -87;
  static constexpr uint32_t GOOD_FOR_MS = 20 * 1000;       // so lange gut, dann WLAN aus
  static constexpr uint32_t GOOD_AGAIN_MS = 2 * 60 * 1000;  // nach einem Rueckfall vorsichtiger
  static constexpr uint32_t WEAK_FOR_MS = 3 * 1000;

  // Hier gibt es keines der gespeicherten WLANs: Staendiges Suchen nimmt Bluetooth die Antenne weg
  static constexpr uint32_t NO_WIFI_MS = 75 * 1000;
  static constexpr uint32_t PAUSE_WIFI_MS = 12 * 60 * 1000;
  static constexpr uint32_t TRY_WIFI_MS = 45 * 1000;

  /// `has_wifi`: Es ist ueberhaupt ein WLAN eingetragen. Ohne bleibt nur Bluetooth.
  /// `wifi_up`: Das Babyphone ist ueber WLAN zu erreichen. `wifi_linked`: mit irgendeinem WLAN verbunden.
  void update(uint32_t now, LinkMode mode, bool has_wifi, bool ble_up, float rssi, bool wifi_up, bool wifi_linked) {
    this->choose_(now, mode, has_wifi, ble_up, rssi, wifi_up);
    // WLAN gewollt, aber Bluetooth steht und keines ist da: nur ab und zu versuchen
    if (!this->wifi_on_ || mode == LinkMode::WIFI_ONLY || !ble_up || wifi_up || wifi_linked) {
      this->missing_ = this->pause_ = false;
    } else if (!this->missing_) {
      this->missing_ = true;
      this->phase_since_ = now;
      this->phase_ms_ = NO_WIFI_MS;
    } else if (now - this->phase_since_ >= this->phase_ms_) {
      this->phase_since_ = now;
      this->pause_ = !this->pause_;
      this->phase_ms_ = this->pause_ ? PAUSE_WIFI_MS : TRY_WIFI_MS;
    }
  }

  bool wifi_on() const { return this->wifi_on_ && !this->pause_; }
  bool ble_wanted() const { return this->ble_wanted_; }
  bool use_ble() const { return this->use_ble_; }

 protected:
  void choose_(uint32_t now, LinkMode mode, bool has_wifi, bool ble_up, float rssi, bool wifi_up) {
    this->ble_wanted_ = mode != LinkMode::WIFI_ONLY || !has_wifi;
    if (!has_wifi) {
      this->wifi_on_ = false;
      this->use_ble_ = true;
      return;
    }
    if (mode != LinkMode::SAVE_POWER) {
      this->wifi_on_ = true;
      this->use_ble_ = mode == LinkMode::AUTOMATIC && ble_up && !wifi_up;
      this->average_ = 0;
      this->good_since_ = this->weak_since_ = 0;
      return;
    }
    if (!ble_up) {
      this->average_ = 0;
      this->good_since_ = this->weak_since_ = 0;
      if (!this->wifi_on_)
        this->relapsed_ = true;
      this->wifi_on_ = true;
      this->use_ble_ = false;
      return;
    }
    if (rssi < 0)
      this->average_ = this->average_ == 0 ? rssi : this->average_ * 0.7f + rssi * 0.3f;
    const bool known = this->average_ != 0;
    this->track_(this->good_since_, known && this->average_ >= GOOD_DBM, now);
    this->track_(this->weak_since_, known && this->average_ < WEAK_DBM, now);

    if (this->wifi_on_) {
      if (this->good_since_ != 0 && now - this->good_since_ >= (this->relapsed_ ? GOOD_AGAIN_MS : GOOD_FOR_MS))
        this->wifi_on_ = false;
    } else if (this->weak_since_ != 0 && now - this->weak_since_ >= WEAK_FOR_MS) {
      this->wifi_on_ = true;
      this->relapsed_ = true;
      this->good_since_ = 0;
    }
    // Den Ton nimmt immer der bessere Weg, der schon steht
    this->use_ble_ = !this->wifi_on_ || !wifi_up || (known && this->average_ >= GOOD_DBM);
  }

  static void track_(uint32_t &since, bool active, uint32_t now) {
    if (!active) {
      since = 0;
    } else if (since == 0) {
      since = now != 0 ? now : 1;
    }
  }
  bool wifi_on_{true};
  bool ble_wanted_{true};
  bool use_ble_{false};
  bool relapsed_{false};
  bool missing_{false};      // Bluetooth steht, aber kein WLAN
  bool pause_{false};
  uint32_t phase_since_{0};
  uint32_t phase_ms_{0};
  float average_{0};
  uint32_t good_since_{0};
  uint32_t weak_since_{0};
};

}  // namespace esphome::elternstation
