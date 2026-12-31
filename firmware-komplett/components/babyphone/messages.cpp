#include "messages.h"

#include "esphome/core/hal.h"

#include <cstdio>

namespace esphome::babyphone {

bool is_utf8(const std::string &s) {
  for (size_t i = 0; i < s.size();) {
    const uint8_t c = s[i];
    const size_t n = c < 0x80 ? 1 : c >= 0xC2 && c < 0xE0 ? 2 : c >= 0xE0 && c < 0xF0 ? 3 : c >= 0xF0 && c < 0xF5 ? 4 : 0;
    if (n == 0 || i + n > s.size())
      return false;
    for (size_t k = 1; k < n; k++) {
      if (((uint8_t) s[i + k] & 0xC0) != 0x80)
        return false;
    }
    const uint8_t next = n > 1 ? s[i + 1] : 0;
    // zu lang geschrieben, Ersatzzeichen, jenseits von Unicode
    if ((c == 0xE0 && next < 0xA0) || (c == 0xED && next > 0x9F) || (c == 0xF0 && next < 0x90) || (c == 0xF4 && next > 0x8F))
      return false;
    i += n;
  }
  return true;
}

std::string json_quote(const std::string &s) {
  std::string out = "\"";
  for (char c : s) {
    if (c == '"' || c == '\\') {
      out += '\\';
      out += c;
    } else if ((unsigned char) c < 0x20) {
      char buf[8];
      snprintf(buf, sizeof(buf), "\\u%04x", c);
      out += buf;
    } else {
      out += c;
    }
  }
  return out + "\"";
}

std::string Messages::hello_line() {
  char line[160];
  snprintf(line, sizeof(line),
           "{\"type\":\"hello\",\"boot\":\"%08x\",\"version\":\"%s\",\"sample_rate\":%u,\"uptime_ms\":%u,\"name\":",
           (unsigned) this->stream_->boot_id(), PROTOCOL_VERSION, (unsigned) this->stream_->sample_rate(),
           (unsigned) millis());
  return std::string(line) + json_quote(this->name_) + "}\n";
}

std::string Messages::level_line() {
  char line[256];
  const auto *s = this->stream_;
  const int8_t ble = this->bluetooth_state_.load();
  const uint32_t address = this->address_.load();
  char ip[28] = "";
  if (address != 0) {
    const auto *b = reinterpret_cast<const uint8_t *>(&address);
    snprintf(ip, sizeof(ip), ",\"ip\":\"%u.%u.%u.%u\"", b[0], b[1], b[2], b[3]);
  }
  const char *state = this->wifi_state_.load();
  char wifi[28] = "";
  if (state != nullptr)
    snprintf(wifi, sizeof(wifi), ",\"wifi\":\"%s\"", state);
  const int8_t dbm = this->wifi_rssi_.load();
  char rssi[16] = "";
  if (dbm < 0)
    snprintf(rssi, sizeof(rssi), ",\"rssi\":%d", dbm);
  char picture[24] = "";
  if (this->picture_version_) {
    const uint32_t version = this->picture_version_();
    snprintf(picture, sizeof(picture), version == 0 ? ",\"pic\":\"\"" : ",\"pic\":\"%08x\"", (unsigned) version);
  }
  snprintf(line, sizeof(line),
           "{\"type\":\"level\",\"db\":%.1f,\"sound\":%s,\"threshold\":%.1f,\"gate\":%s,\"listeners\":%u,\"mic\":\"%s\"%s%s%s%s%s}\n",
           s->get_shown_level_db(), s->is_sound_active() ? "true" : "false", s->get_sound_threshold(),
           s->is_gate_enabled() ? "true" : "false", (unsigned) s->listener_count(), s->mic_state(),
           ble < 0    ? ""
           : ble == 0 ? ",\"ble\":false"
                      : ",\"ble\":true",
           ip, wifi, rssi, picture);
  return line;
}

std::string Messages::battery_line(uint32_t &seen) { return this->batteries_.line(seen, millis()); }

std::string Messages::sound_lines(uint32_t &last_id) {
  std::string out;
  for (const auto &e : this->stream_->sounds_since(last_id)) {
    char line[96];
    snprintf(line, sizeof(line), "{\"type\":\"sound\",\"id\":%u,\"age_ms\":%u,\"db\":%.1f}\n", (unsigned) e.id,
             (unsigned) (millis() - e.at_ms), e.db);
    out += line;
  }
  return out;
}

}  // namespace esphome::babyphone
