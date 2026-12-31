#pragma once

#ifdef USE_ESP32

#include "home_networks.h"
#include "wg_config.h"

#include "esphome/components/babyphone/tunnel_control.h"
#include "esphome/components/wireguard/wireguard.h"
#include "esphome/core/component.h"
#include "esphome/core/preferences.h"

#include <lwip/ip4_addr.h>

#include <atomic>
#include <mutex>
#include <string>
#include <vector>

namespace esphome::tunnel {

class TunnelComponent final : public Component, public babyphone::TunnelControl {
 public:
  void setup() override;
  void loop() override;
  void dump_config() override;
  // Vor wireguard, das seinen Zugang nur einmal beim Start liest
  float get_setup_priority() const override { return setup_priority::DATA; }

  void set_wireguard(wireguard::Wireguard *wg) { this->wg_ = wg; }

  // Aus den HTTP-Tasks oder der Hauptschleife. Gespeichert wird immer in loop().
  std::string tunnel_json() override;
  bool tunnel_configure(const std::string &text) override;
  bool tunnel_switch(bool on) override;
  void tunnel_forget() override;
  bool tunnel_set_homes(const std::string &lines) override;
  bool tunnel_configured() const override { return this->configured_; }
  bool tunnel_on() const override { return this->on_; }
  bool tunnel_up() const override { return this->up_; }
  bool tunnel_at_home() const override { return this->at_home_; }

  bool is_on() const { return this->on_.load(); }
  bool is_up() const { return this->up_.load(); }
  bool is_at_home() const { return this->at_home_.load(); }
  /// Schalter in Home Assistant: Das WLAN, in dem es gerade haengt, ist ein Heimnetz oder keins mehr
  void set_current_home(bool home);
  /// Ein Client hat sich verbunden (api: on_client_connected). Vielleicht gibt es ein neues Ziel zum Anrufen.
  void client_connected();
  /// Eigene Tunneladresse, wenn Home Assistant gerade durch den Tunnel verbunden ist, sonst leer
  std::string address_in_use();

 protected:
  void check_();
  void load_home_();
  void look_around_();
  void apply_();

  wireguard::Wireguard *wg_{nullptr};
  ESPPreferenceObject config_pref_, on_pref_, homes_pref_;
  ESPPreferenceObject target_pref_;  // gehört api: outgoing_connection, hier nur gelesen

  std::mutex mutex_;       // schützt next_, homes_ und ssid_
  WgConfig next_{};        // wartet auf loop()
  HomeNetworks homes_{};
  std::string ssid_;       // aktuelles WLAN, leer: keins
  WgConfig config_{};      // ändert sich nach dem Start nicht mehr, wireguard hält Zeiger darauf
  std::atomic<bool> save_config_{false}, save_on_{false}, save_homes_{false}, on_after_restart_{false};
  std::atomic<bool> configured_{false}, on_{false}, up_{false}, at_home_{false};
  bool running_{false};  // so ist wireguard gerade geschaltet
  std::atomic<uint32_t> home_{0};  // Home Assistant, 0: hat sich noch nie zum Anrufen angemeldet
  ip4_addr_t address_{};
};

}  // namespace esphome::tunnel

#endif
