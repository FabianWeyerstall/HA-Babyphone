#pragma once

// WLAN-Einrichtung aus Home Assistant ueber Bluetooth, ganz ohne App: Improv (www.improv-wifi.com/ble).
// Hier steht nur der Ablauf, ohne ESPHome, damit er am Rechner pruefbar ist (simulator/improv_test.sh).
//
// ESPHome bringt improv_ble mit. Es wuerde aber um die Bluetooth-Werbung streiten und beim Eintragen alle
// gespeicherten WLANs durch das neue ersetzen. Deshalb spricht das Babyphone die Sprache selbst.
//
// Improv ist nicht verschluesselt. Darum gilt ein WLAN nur, wenn kurz vorher jemand die Taste gedrueckt hat.

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace esphome::babyphone {

class ImprovHost {
 public:
  virtual ~ImprovHost() = default;
  /// Neues WLAN ausprobieren. Der Ausgang kommt spaeter ueber Improv::finished(). false: geht gerade nicht
  virtual bool improv_try(const std::string &ssid, const std::string &password) = 0;
  virtual std::string improv_current_ssid() = 0;
  virtual void improv_state(uint8_t state) = 0;
  virtual void improv_error(uint8_t error) = 0;
  virtual void improv_result(const std::vector<uint8_t> &data) = 0;
};

class Improv {
 public:
  enum State : uint8_t { WAIT_FOR_BUTTON = 1, AUTHORIZED = 2, PROVISIONING = 3, PROVISIONED = 4 };
  enum Error : uint8_t { NONE = 0, INVALID = 1, UNKNOWN_COMMAND = 2, CANNOT_CONNECT = 3, NOT_AUTHORIZED = 4 };

  static constexpr uint32_t AUTHORIZED_MS = 60 * 1000;  // so lange gilt ein Druck auf die Taste
  static constexpr uint8_t MAX_FAILS = 3;               // so oft verlaengert ein Fehlversuch, danach ist wieder die Taste noetig
  static constexpr uint32_t PART_MS = 5 * 1000;         // so lange darf der Rest eines Befehls ausbleiben

  void begin(ImprovHost *host);
  /// In jedem Durchlauf. online: mit einem WLAN verbunden
  void update(uint32_t now, bool online);
  void button(uint32_t now);
  void write(const uint8_t *data, size_t len, uint16_t conn, uint32_t now);
  /// Der Versuch aus improv_try() ist vorbei
  void finished(bool ok, uint32_t now);
  void disconnected(uint16_t conn);
  State state() const { return this->state_; }

 protected:
  void set_state_(State state);
  void command_(const std::vector<uint8_t> &data);

  ImprovHost *host_{nullptr};
  State state_{WAIT_FOR_BUTTON};
  std::vector<uint8_t> buffer_;
  uint16_t conn_{0xFFFF};  // von wem der angefangene Befehl stammt
  uint32_t part_at_{0};
  uint32_t button_at_{0};
  uint8_t fails_{0};       // Fehlversuche seit dem letzten Druck
};

}  // namespace esphome::babyphone
