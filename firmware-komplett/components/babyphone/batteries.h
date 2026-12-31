#pragma once
// Akkustaende, die das Babyphone weitererzaehlt: die seiner Elternstationen und, wenn es selbst ein Display ist, den
// eigenen. Eine Elternstation meldet sich bei jeder Aenderung und alle 10 Minuten (station.cpp), ueber
//   WLAN       POST /battery?app=1a2b3c4d&kind=1&percent=18&power=0
//   Bluetooth  "battery\napp=1a2b3c4d&kind=1&percent=18&power=0"
// App und Home Assistant bekommen immer die ganze Liste. Ohne ESPHome, damit es sich am Rechner pruefen laesst.

#include <cstdint>
#include <cstdio>
#include <mutex>
#include <string>
#include <vector>

namespace esphome::babyphone {

struct Battery {
  static constexpr uint32_t OWN = 0;  // statt der Kennung: das Babyphone selbst
  enum Kind : uint8_t { ROUND, LANDSCAPE };
  enum Power : uint8_t { BATTERY, CHARGING, MISSING };

  uint32_t id{OWN};
  uint8_t kind{ROUND};
  int8_t percent{-1};  // -1: laesst sich gerade nicht messen
  uint8_t power{BATTERY};
  uint32_t at{0};

  bool same(const Battery &o) const { return kind == o.kind && percent == o.percent && power == o.power; }
  std::string query() const {
    char text[64];
    snprintf(text, sizeof(text), "app=%08x&kind=%u&percent=%d&power=%u", (unsigned) this->id, this->kind, this->percent,
             this->power);
    return text;
  }
  static bool parse(const char *text, Battery &out) {
    unsigned id, kind, power;
    int percent;
    if (sscanf(text, "app=%8x&kind=%1u&percent=%4d&power=%1u", &id, &kind, &percent, &power) != 4 || id == OWN ||
        kind > LANDSCAPE || power > MISSING || percent < -1 || percent > 100)
      return false;
    out = {id, (uint8_t) kind, (int8_t) percent, (uint8_t) power, 0};
    return true;
  }
};

class Batteries {
 public:
  static constexpr uint32_t FORGET_MS = 30 * 60 * 1000;
  static constexpr size_t MAX = 4;

  void report(Battery battery, uint32_t now) {
    std::lock_guard<std::mutex> lock(this->mutex_);
    battery.at = now;
    for (auto &b : this->list_) {
      if (b.id != battery.id)
        continue;
      if (!b.same(battery))
        this->version_++;
      b = battery;
      return;
    }
    if (this->list_.size() >= MAX)
      this->drop_oldest_(now);
    this->list_.push_back(battery);
    this->version_++;
  }
  /// Die Liste als Zeile, wenn sie sich seit `seen` geaendert hat, sonst leer. `seen` rueckt weiter, 0 am Anfang.
  std::string line(uint32_t &seen, uint32_t now) {
    std::lock_guard<std::mutex> lock(this->mutex_);
    this->forget_(now);
    if (seen == this->version_)
      return "";
    seen = this->version_;
    return "{\"type\":\"battery\",\"list\":" + this->json_() + "}\n";
  }
  std::string json(uint32_t now) {
    std::lock_guard<std::mutex> lock(this->mutex_);
    this->forget_(now);
    return this->json_();
  }

 protected:
  void forget_(uint32_t now) {
    for (size_t i = 0; i < this->list_.size();) {
      // Ein anderer Task kann eben erst gemeldet haben, dann liegt `at` eine Spur vor `now`
      if ((int32_t) (now - this->list_[i].at) < (int32_t) FORGET_MS) {
        i++;
        continue;
      }
      this->list_.erase(this->list_.begin() + i);
      this->version_++;
    }
  }
  void drop_oldest_(uint32_t now) {
    size_t oldest = 0;
    for (size_t i = 1; i < this->list_.size(); i++) {
      if ((int32_t) (now - this->list_[i].at) > (int32_t) (now - this->list_[oldest].at))
        oldest = i;
    }
    this->list_.erase(this->list_.begin() + oldest);
  }
  std::string json_() const {
    static const char *const POWER[] = {"battery", "charging", "missing"};
    std::string out = "[";
    for (const auto &b : this->list_) {
      char id[12] = "own";
      if (b.id != Battery::OWN)
        snprintf(id, sizeof(id), "%08x", (unsigned) b.id);
      char text[96];
      // Kurze Namen: Die Liste muss auch in einen Zustand von Home Assistant passen, der hat 255 Zeichen
      snprintf(text, sizeof(text), "%s{\"id\":\"%s\",\"kind\":\"%s\",\"pct\":%d,\"pw\":\"%s\"}", out.size() > 1 ? "," : "", id,
               b.kind == Battery::LANDSCAPE ? "quer" : "rund", b.percent, POWER[b.power]);
      out += text;
    }
    return out + "]";
  }

  std::mutex mutex_;
  std::vector<Battery> list_;
  uint32_t version_{0};
};

}  // namespace esphome::babyphone
