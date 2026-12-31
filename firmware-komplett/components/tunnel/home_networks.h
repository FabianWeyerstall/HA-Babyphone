#pragma once
// WLANs, in denen der Tunnel aus bleibt. Ohne ESPHome-Kern, damit der Simulator dieselbe Liste benutzt.

#include "esphome/components/babyphone/messages.h"

#include <cstdint>
#include <cstring>
#include <string>

namespace esphome::tunnel {

struct HomeNetworks {
  static constexpr uint8_t MAX = 6;  // so viele WLANs merkt sich das Babyphone
  char ssid[MAX][33];
  uint8_t count;

  bool valid() const { return this->count <= MAX; }

  bool contains(const std::string &name) const {
    for (uint8_t i = 0; i < this->count; i++) {
      if (name == this->ssid[i])
        return true;
    }
    return false;
  }

  bool add(const std::string &name) {
    if (this->contains(name))
      return true;
    if (name.empty() || name.size() > 32 || this->count >= MAX)
      return false;
    strcpy(this->ssid[this->count++], name.c_str());
    return true;
  }

  bool remove(const std::string &name) {
    for (uint8_t i = 0; i < this->count; i++) {
      if (name != this->ssid[i])
        continue;
      this->count--;
      memmove(this->ssid[i], this->ssid[i + 1], (this->count - i) * sizeof(this->ssid[0]));
      return true;
    }
    return false;
  }

  /// Je Zeile ein Name, leere Zeilen zählen nicht
  bool parse(const std::string &lines) {
    *this = {};
    for (size_t at = 0; at < lines.size();) {
      size_t end = lines.find('\n', at);
      if (end == std::string::npos)
        end = lines.size();
      const std::string name = lines.substr(at, end - at);
      if (!name.empty() && !this->add(name))
        return false;
      at = end + 1;
    }
    return true;
  }

  std::string json() const {
    std::string out;
    for (uint8_t i = 0; i < this->count; i++) {
      if (babyphone::is_utf8(this->ssid[i]))
        out += (out.empty() ? "" : ",") + babyphone::json_quote(this->ssid[i]);
    }
    return "[" + out + "]";
  }
} __attribute__((packed));

}  // namespace esphome::tunnel
