#pragma once
// Wann sich neue iPhones und Elternstationen koppeln lassen. Ohne ESP-Abhaengigkeiten, damit es sich am Mac pruefen laesst.

#include <cstdint>

namespace esphome::babyphone {

enum class StartReason : uint8_t { POWER_ON, BROWNOUT, OTHER };

/// Liegt in RTC_NOINIT: ueberlebt Neustarts, aber kein Abstecken
struct PairingMemory {
  uint32_t magic;
  uint32_t elapsed_ms;
};

class PairingWindow {
 public:
  static constexpr uint32_t MAGIC = 0xBA61F0E0;
  static constexpr uint32_t LENGTH_MS = 10 * 60 * 1000;

  void begin(PairingMemory *memory, StartReason reason) {
    this->memory_ = memory;
    const bool kept = memory->magic == MAGIC && memory->elapsed_ms <= LENGTH_MS;
    // Bricht die Spannung beim Einstecken kurz ein, meldet der Chip BROWNOUT statt POWER_ON. Ist der Speicher
    // dabei verloren gegangen, war der Strom wirklich weg. Sonst laeuft das begonnene Fenster nur weiter.
    this->plugged_in_ = reason == StartReason::POWER_ON || (reason == StartReason::BROWNOUT && !kept);
    if (this->plugged_in_) {
      memory->elapsed_ms = 0;
    } else if (!kept) {
      memory->elapsed_ms = LENGTH_MS;
    }
    memory->magic = MAGIC;
    this->base_ms_ = memory->elapsed_ms;
  }

  /// Regelmaessig mit der Zeit seit dem Start aufrufen
  void update(uint64_t uptime_ms) {
    const uint64_t total = this->base_ms_ + uptime_ms;
    this->memory_->elapsed_ms = total < LENGTH_MS ? (uint32_t) total : LENGTH_MS;
  }

  /// Kam dieser Start vom Einstecken und nicht von einem Neustart?
  bool is_plugged_in() const { return this->plugged_in_; }

  bool is_open() const { return this->memory_->elapsed_ms < LENGTH_MS; }

 protected:
  PairingMemory *memory_{nullptr};
  uint32_t base_ms_{0};
  bool plugged_in_{false};
};

/// Gekoppelt wird erst nach einem Druck auf die Taste am Babyphone. Das Einstecken allein bemerkt auch ein Fremder in
/// Funkreichweite, die Taste erreicht nur, wer davorsteht.
class PairingGate {
 public:
  enum class State : uint8_t { OPEN, BUTTON, CLOSED };
  static constexpr uint32_t PRESS_MS = 2 * 60 * 1000;  // so lange gilt ein Druck, und so lange wartet, wer koppeln will

  /// Ohne Taste genuegt das Zeitfenster
  void set_button_needed(bool needed) { this->needed_ = needed; }

  /// allowed: noch nie gekoppelt oder kurz nach dem Einstecken
  void press(uint32_t now, bool allowed, bool window_open) {
    this->for_pairing_ = window_open || this->is_wanted(now);
    this->pressed_ = this->pressed_ || allowed;
    if (allowed)
      this->pressed_at_ = now;
  }

  /// Jemand wollte koppeln, die Taste fehlte aber noch
  void ask(uint32_t now) {
    this->asked_ = true;
    this->asked_at_ = now;
  }

  /// Ein Druck gilt fuer ein Geraet
  void use() { this->pressed_ = this->asked_ = false; }

  /// Regelmaessig aufrufen, sonst laeuft ein Druck nicht ab
  State state(uint32_t now, bool allowed) {
    if (this->pressed_ && now - this->pressed_at_ >= PRESS_MS)
      this->pressed_ = false;
    this->is_wanted(now);
    if (this->pressed_)
      return State::OPEN;  // auch wenn das Zeitfenster inzwischen zu Ende ist
    if (!allowed)
      return State::CLOSED;
    return this->needed_ ? State::BUTTON : State::OPEN;
  }

  bool is_wanted(uint32_t now) {
    if (this->asked_ && now - this->asked_at_ >= PRESS_MS)
      this->asked_ = false;
    return this->asked_;
  }

  bool is_pressed() const { return this->pressed_; }
  /// Der letzte Druck galt dem Koppeln. Dann kein Testgeraeusch, es kaeme als falscher Alarm an.
  bool was_for_pairing() const { return this->for_pairing_; }

 protected:
  bool needed_{false};
  bool pressed_{false};
  bool asked_{false};
  bool for_pairing_{false};
  uint32_t pressed_at_{0};
  uint32_t asked_at_{0};
};

}  // namespace esphome::babyphone
