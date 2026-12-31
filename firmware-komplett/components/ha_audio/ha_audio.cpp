#include "ha_audio.h"

#ifdef USE_ESP32

#include "esphome/components/network/util.h"
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"
#include "esphome/core/preferences.h"

#include <esp_random.h>

namespace esphome::ha_audio {

static const char *const TAG = "ha_audio";

struct StoredKey {
  char text[49];  // 24 Zufallsbytes als Hex
} __attribute__((packed));

void HaAudioComponent::setup() {
  StoredKey key{};
  auto pref = global_preferences->make_preference<StoredKey>(fnv1_hash("ha_audio_key_v1"), true);
  if (!pref.load(&key) || strnlen(key.text, sizeof(key.text)) != 48) {
    uint8_t raw[24];
    esp_fill_random(raw, sizeof(raw));
    for (size_t i = 0; i < sizeof(raw); i++)
      snprintf(key.text + i * 2, 3, "%02x", raw[i]);
    pref.save(&key);
    global_preferences->sync();
  }
  this->server_.begin(this->port_, key.text);
}

void HaAudioComponent::dump_config() {
  ESP_LOGCONFIG(TAG, "Ton fuer Home Assistant (unverschluesselt): %s, Port %u", ONOFF(this->is_enabled()), this->port_);
}

std::string HaAudioComponent::url() {
  if (!this->is_enabled() || !network::is_connected())
    return "";
  const std::string tail = ":" + std::to_string(this->port_) + "/audio.wav?key=" + this->server_.key();
  if (this->tunnel_address_) {
    const std::string tunnel = this->tunnel_address_();
    if (!tunnel.empty())
      return "http://" + tunnel + tail;
  }
  for (auto &ip : network::get_ip_addresses()) {
    if (!ip.is_ip4() || !ip.is_set())
      continue;
    char buf[network::IP_ADDRESS_BUFFER_SIZE];
    return std::string("http://") + ip.str_to(buf) + tail;
  }
  return "";
}

}  // namespace esphome::ha_audio

#endif
