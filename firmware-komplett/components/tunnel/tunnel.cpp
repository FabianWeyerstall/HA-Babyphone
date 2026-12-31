#include "tunnel.h"

#ifdef USE_ESP32

#include "esphome/components/api/api_server.h"
#include "esphome/core/application.h"
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"
#include "esphome/components/babyphone/messages.h"
#include "esphome/components/wifi/wifi_component.h"

#include <lwip/netif.h>
#include <lwip/priv/tcp_priv.h>
#include <lwip/sockets.h>

namespace esphome::tunnel {

static const char *const TAG = "tunnel";
// OUTGOING_TARGET_PREF_HASH aus api_outgoing_connection.cpp (ESPHome 2026.12), dort nicht nach außen sichtbar.
// Nach einem Update von ESPHome vergleichen.
static constexpr uint32_t OUTGOING_TARGET_HASH = 629847102UL;

void TunnelComponent::setup() {
  this->config_pref_ = global_preferences->make_preference<WgConfig>(fnv1_hash("tunnel_config_v1"), true);
  this->on_pref_ = global_preferences->make_preference<bool>(fnv1_hash("tunnel_on_v1"), true);
  this->homes_pref_ = global_preferences->make_preference<HomeNetworks>(fnv1_hash("tunnel_homes_v1"), true);
  this->target_pref_ = global_preferences->make_preference<api::SavedOutgoingTarget>(OUTGOING_TARGET_HASH, true);

  WgConfig stored{};
  if (this->config_pref_.load(&stored) && stored.private_key[0] != '\0' &&
      ip4addr_aton(stored.address, &this->address_) != 0) {
    this->config_ = stored;
    this->configured_ = true;
    this->wg_->set_address(this->config_.address);
    this->wg_->set_private_key(this->config_.private_key);
    this->wg_->set_peer_public_key(this->config_.public_key);
    this->wg_->set_peer_endpoint(this->config_.host);
    this->wg_->set_peer_port(this->config_.port);
    if (this->config_.preshared_key[0] != '\0')
      this->wg_->set_preshared_key(this->config_.preshared_key);
  }
  bool on = false;
  this->on_ = this->on_pref_.load(&on) && on && this->configured_;
  if (!this->homes_pref_.load(&this->homes_) || !this->homes_.valid())
    this->homes_ = {};
  // Bis zum ersten WLAN nichts aufbauen, was zu Hause gleich wieder weg müsste
  this->at_home_ = this->homes_.count > 0;
  this->load_home_();
  // Ohne Zugang stehen in wireguard nur Platzhalter, die nie benutzt werden dürfen
  this->running_ = this->on_ && !this->at_home_;
  if (this->running_)
    this->wg_->enable();
  else
    this->wg_->disable();
  // wireguard legt seine Schnittstelle bei jedem Verbinden neu an, deshalb immer wieder nachsehen
  this->set_interval("check", 500, [this]() { this->check_(); });
}

void TunnelComponent::loop() {
  if (this->save_on_.exchange(false)) {
    const bool on = this->on_;
    this->on_pref_.save(&on);
    global_preferences->sync();
    this->apply_();
  }
  if (this->save_homes_.exchange(false)) {
    {
      std::lock_guard<std::mutex> lock(this->mutex_);
      this->homes_pref_.save(&this->homes_);
    }
    global_preferences->sync();
    this->look_around_();
  }
  if (this->save_config_.exchange(false)) {
    {
      std::lock_guard<std::mutex> lock(this->mutex_);
      this->config_pref_.save(&this->next_);
    }
    const bool on = this->on_after_restart_;
    this->on_pref_.save(&on);
    if (!global_preferences->sync()) {
      // Die App sieht danach den alten Stand und meldet es
      ESP_LOGE(TAG, "Zugang nicht gespeichert");
      return;
    }
    ESP_LOGI(TAG, "Zugang geaendert, Neustart");
    // Erst soll die Antwort noch hinaus
    this->set_timeout("restart", 1500, []() { App.safe_reboot(); });
  }
}

void TunnelComponent::dump_config() {
  ESP_LOGCONFIG(TAG, "WireGuard: Zugang %s, %s", this->configured_ ? "gespeichert" : "fehlt", ONOFF(this->on_));
  ESP_LOGCONFIG(TAG, "  Heimnetze ohne Tunnel: %u", this->homes_.count);
}

std::string TunnelComponent::tunnel_json() {
  auto flag = [](bool x) { return x ? "true" : "false"; };
  std::string home;
  if (const uint32_t ip = this->home_) {
    char buf[IP4ADDR_STRLEN_MAX];
    const ip4_addr_t addr{ip};
    home = ip4addr_ntoa_r(&addr, buf, sizeof(buf));
  }
  std::string homes, ssid;
  {
    std::lock_guard<std::mutex> lock(this->mutex_);
    homes = this->homes_.json();
    ssid = this->ssid_;
  }
  // Host und Adresse enthalten nur Buchstaben, Ziffern, Punkt und Bindestrich
  return std::string("{\"configured\":") + flag(this->configured_) + ",\"on\":" + flag(this->on_) +
         ",\"up\":" + flag(this->up_) + ",\"address\":\"" + this->config_.address + "\",\"server\":\"" +
         this->config_.host + "\",\"home\":\"" + home + "\",\"at_home\":" +
         flag(this->at_home_) + ",\"ssid\":" + babyphone::json_quote(babyphone::is_utf8(ssid) ? ssid : "") +
         ",\"homes\":" + homes + "}";
}

bool TunnelComponent::tunnel_configure(const std::string &text) {
  WgConfig config;
  if (!wg_parse(text, config))
    return false;
  {
    std::lock_guard<std::mutex> lock(this->mutex_);
    this->next_ = config;
  }
  this->on_after_restart_ = true;
  this->save_config_ = true;
  return true;
}

bool TunnelComponent::tunnel_switch(bool on) {
  if (on && !this->configured_)
    return false;
  if (this->on_.exchange(on) != on)
    this->save_on_ = true;
  return true;
}

void TunnelComponent::tunnel_forget() {
  {
    std::lock_guard<std::mutex> lock(this->mutex_);
    this->next_ = WgConfig{};
  }
  this->on_after_restart_ = false;
  this->save_config_ = true;
}

bool TunnelComponent::tunnel_set_homes(const std::string &lines) {
  HomeNetworks homes;
  if (!homes.parse(lines))
    return false;
  {
    std::lock_guard<std::mutex> lock(this->mutex_);
    this->homes_ = homes;
  }
  this->save_homes_ = true;
  return true;
}

void TunnelComponent::set_current_home(bool home) {
  {
    std::lock_guard<std::mutex> lock(this->mutex_);
    if (this->ssid_.empty() || !(home ? this->homes_.add(this->ssid_) : this->homes_.remove(this->ssid_)))
      return;
  }
  this->save_homes_ = true;
}

/// Ohne WLAN bleibt der letzte Stand: Reißt es zu Hause kurz ab, soll der Tunnel nicht dazwischenfunken.
void TunnelComponent::look_around_() {
  std::string ssid;
  if (wifi::global_wifi_component->is_connected()) {
    char buf[wifi::SSID_BUFFER_SIZE];
    ssid = wifi::global_wifi_component->wifi_ssid_to(buf);
  }
  {
    std::lock_guard<std::mutex> lock(this->mutex_);
    this->ssid_ = ssid;
    if (this->homes_.count == 0)
      this->at_home_ = false;
    else if (!ssid.empty())
      this->at_home_ = this->homes_.contains(ssid);
  }
  this->apply_();
}

void TunnelComponent::apply_() {
  const bool run = this->on_ && !this->at_home_;
  if (run == this->running_)
    return;
  this->running_ = run;
  if (run) {
    this->wg_->enable();
  } else {
    if (this->on_)
      ESP_LOGI(TAG, "Heimnetz, der Tunnel bleibt aus");
    this->wg_->disable();
  }
}

void TunnelComponent::client_connected() {
  // api speichert das Ziel erst nach diesem Aufruf
  this->set_timeout("home", 1000, [this]() { this->load_home_(); });
}

/// Die Route muss genau zu dem Home Assistant führen, das api: outgoing_connection anruft. Deshalb gilt dessen
/// gespeichertes Ziel und keine eigene Liste.
void TunnelComponent::load_home_() {
  api::SavedOutgoingTarget target{};
  if (!this->target_pref_.load(&target) || target.family != AF_INET)
    return;
  uint32_t ip;
  memcpy(&ip, target.addr, sizeof(ip));
  this->home_ = ip;
}

/// Der ESP kennt keine Routen. Bei einer Punkt-zu-Punkt-Schnittstelle wie dem Tunnel schickt lwIP aber alles, was an
/// deren Gateway geht, dort hinein (ip4_route in ip4.c). Mit Home Assistant als Gateway nimmt genau dieser eine
/// Rechner den Tunnel. Steht der Tunnel nicht, zählt die Schnittstelle nicht, und alles geht wie sonst ins WLAN.
void TunnelComponent::check_() {
  this->look_around_();
  this->up_ = this->running_ && this->wg_->is_peer_up();
  const ip4_addr_t home{this->home_};
  if (home.addr == 0)
    return;
  LwIPLock lock;
  struct netif *netif;
  NETIF_FOREACH(netif) {
    if (netif->name[0] == 'w' && netif->name[1] == 'g' && !ip4_addr_eq(netif_ip4_gw(netif), &home))
      netif_set_gw(netif, &home);
  }
}

std::string TunnelComponent::address_in_use() {
  if (!this->up_)
    return "";
  const uint16_t api_port = api::global_api_server->get_port();
  LwIPLock lock;
  for (const struct tcp_pcb *pcb = tcp_active_pcbs; pcb != nullptr; pcb = pcb->next) {
    if (pcb->state != ESTABLISHED || !IP_IS_V4_VAL(pcb->local_ip) ||
        !ip4_addr_eq(ip_2_ip4(&pcb->local_ip), &this->address_))
      continue;
    // Home Assistant hat das Babyphone angerufen, oder umgekehrt (api: outgoing_connection)
    if (pcb->local_port == api_port || pcb->remote_port == API_OUTGOING_CONNECTION_PORT)
      return this->config_.address;
  }
  return "";
}

}  // namespace esphome::tunnel

#endif
