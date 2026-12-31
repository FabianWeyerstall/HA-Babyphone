#pragma once

#include "esphome/core/defines.h"
#ifdef USE_STATION_SPEAKER

#include "esphome/components/ring_buffer/ring_buffer.h"
#include "esphome/components/speaker/speaker.h"

#include <atomic>
#include <functional>
#include <memory>

namespace esphome::elternstation {

/// Lautsprecher: sammelt Ton von WLAN, Bluetooth und Signaltoenen und gibt ihn gleichmaessig weiter
class Playback {
 public:
  /// `heard(nur_stille)`: Ton vom Babyphone (kein Signalton) ging gerade an den Lautsprecher, aus dem eigenen Task
  bool begin(speaker::Speaker *speaker, std::function<void(bool)> amplifier, std::function<void(bool)> heard);
  /// Ton vom Babyphone, 16 Bit mono, 16 kHz. Wird verstaerkt. Wartet hoechstens `wait_ms` auf Platz.
  size_t feed(const uint8_t *data, size_t len, uint32_t wait_ms);
  /// Signalton. `notes`: Paare aus Hertz und Millisekunden, 0 Hz ist eine Pause
  void beep(const uint16_t (*notes)[2], size_t count);
  void clear() { this->clear_ = true; }
  /// Verstaerker schalten, aus der Hauptschleife
  void loop();

 protected:
  static void task_(void *self);
  void run_();

  speaker::Speaker *speaker_{nullptr};
  std::function<void(bool)> amplifier_;
  std::function<void(bool)> heard_;
  std::unique_ptr<ring_buffer::RingBuffer> buffer_;
  std::atomic<bool> clear_{false};
  std::atomic<bool> sounding_{false};
  std::atomic<bool> tone_{false};
  bool amplifier_on_{false};
};

}  // namespace esphome::elternstation

#endif
