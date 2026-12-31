#pragma once
// Hintergrundbild fuers runde Display: holt das Bild des Babyphones ueber WLAN, behaelt eine Kopie im Flash und macht
// daraus einmal ein fertiges Bild im PSRAM. Das dauert ein paar Sekunden und laeuft in einem eigenen Task mit niedriger
// Prioritaet, damit Alarm und Ton nicht warten.

#include "../bild/picture_store.h"
#include "../eltern_link/baby_client.h"

#include <lvgl.h>

#include <atomic>
#include <string>

namespace esphome::elternstation {

/// JPEG (466 x 466) entpacken und lesbar machen. `rgb` und `soft` je 3 Bytes je Punkt. false: kein passendes Bild
bool picture_decode(const uint8_t *jpeg, size_t len, uint8_t *rgb, uint8_t *soft, uint16_t *out);

class PictureLoader {
 public:
  static constexpr uint32_t RETRY_MS = 30 * 1000;
  static constexpr uint32_t RETRY_MAX_MS = 30 * 60 * 1000;

  /// Als Babyphone: das eigene Bild
  void begin(bild::PictureStore *own) { this->store_ = own; }
  /// Als Elternstation: das Bild des Babyphones, `cache` ist die Kopie davon
  void begin(BabyClient *client, bild::PictureStore *cache) { this->client_ = client, this->store_ = cache; }

  /// Regelmaessig aus der Hauptschleife. `name`: das Babyphone. `settled`: Die Oberflaeche zeigt das letzte image()
  /// schon an und braucht das davor nicht mehr. true: image() hat sich geaendert
  bool loop(uint32_t now, const std::string &name, bool settled);
  /// nullptr: kein Bild
  const lv_image_dsc_t *image() const { return this->shown_ != 0 ? &this->images_[this->front_] : nullptr; }

 protected:
  static void task_(void *self);
  bool work_();
  bool load_(uint8_t *jpeg, size_t &len);

  BabyClient *client_{nullptr};
  bild::PictureStore *store_{nullptr};

  lv_image_dsc_t images_[2]{};
  uint16_t *pixels_[2]{};
  uint8_t front_{0};
  uint32_t shown_{0};
  uint32_t tag_{0};

  // Auftrag fuer den Task. Er gehoert ihm, solange busy_ gesetzt ist.
  std::atomic<bool> busy_{false};
  bool finished_{false};
  bool job_ok_{false};
  uint32_t job_version_{0};
  uint32_t job_tag_{0};
  uint32_t failed_{0};
  uint32_t failed_at_{0};
  uint32_t wait_{0};
};

}  // namespace esphome::elternstation
