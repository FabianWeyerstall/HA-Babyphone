#pragma once
// Was eine Elternstation von der Bluetooth-Verbindung braucht. Getrennt vom Funk, damit sich alles andere am Rechner
// pruefen laesst.

#include <cstdint>
#include <string>

namespace esphome::elternstation {

/// Das gekoppelte Babyphone
struct Target {
  char name[40]{};
  char key[49]{};
  uint64_t address{0};  // Bluetooth
} __attribute__((packed));

/// Bluetooth zum Babyphone
class BabyRadio {
 public:
  /// BUTTON: verbunden, am Babyphone fehlt noch der Druck auf die Taste
  enum class Pairing : uint8_t { IDLE, SEARCHING, FOUND, CONNECTING, BUTTON, DENIED, FAILED, DONE };
  virtual ~BabyRadio() = default;
  virtual void set_enabled(bool on) = 0;
  virtual void set_target(const Target &target) = 0;
  virtual bool is_up() const = 0;
  virtual float rssi() const = 0;
  virtual void set_listening(bool on) = 0;
  /// Beim Babyphone hoeren schon so viele zu, wie es kann
  virtual bool is_busy() const = 0;
  virtual void request_threshold(float db) = 0;
  /// Akku dieses Geraets, Text aus babyphone/batteries.h
  virtual void report_battery(const std::string &query) = 0;
  virtual void start_pairing() = 0;
  virtual void stop_pairing() = 0;
  /// Mit dem gefundenen Babyphone koppeln
  virtual void confirm_pairing() = 0;
  virtual Pairing pairing() const = 0;
  virtual std::string found_name() const = 0;
};

}  // namespace esphome::elternstation
