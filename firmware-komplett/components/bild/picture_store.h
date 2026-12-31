#pragma once
// Ein Bild (JPEG, 466 x 466) dauerhaft im Flash. Es gehoert zum Babyphone: als Hintergrund auf dem runden Display und als
// Profilbild in Home Assistant.
//
// Es liegt in Stuecken im selben Bereich wie die Einstellungen (NVS), dort sind auch bei 4 MB Flash 448 KB frei
// vorgesehen. Ein neues Bild kommt neben das alte, und erst wenn es ganz da ist, gilt es. So bleibt bei Abbruch oder
// Stromausfall das alte. Aufrufe duerfen aus mehreren Tasks kommen.

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>

namespace esphome::bild {

/// Pruefsumme wie in zlib, dient zugleich als Kennung des Bildes. 0 heisst: kein Bild
uint32_t picture_checksum(const uint8_t *data, size_t len, uint32_t before = 0);

class PictureStore {
 public:
  static constexpr size_t PART = 3072;
  static constexpr size_t MAX_PARTS = 32;
  static constexpr size_t MAX_SIZE = PART * MAX_PARTS;

  /// `space`: Name des Bereichs, hoechstens 15 Zeichen
  void begin(const char *space);

  uint32_t version() const { return this->version_.load(); }
  size_t size();
  /// Freie Notiz zum Bild, bei der Elternstation das Babyphone, von dem es stammt
  uint32_t tag();

  /// Neues Bild beginnen. Ein noch laufendes ist damit verworfen. Ergibt die Nummer fuer add() und finish().
  uint32_t start(uint32_t tag = 0);
  /// Der Reihe nach, jedes Stueck PART Bytes lang, nur das letzte darf kuerzer sein
  bool add(uint32_t ticket, const uint8_t *data, size_t len);
  /// Ab jetzt gilt das neue Bild. `expected`: Pruefsumme, wenn der Absender eine genannt hat
  bool finish(uint32_t ticket, uint32_t expected = 0);
  bool save(const uint8_t *data, size_t len, uint32_t tag);
  void forget();
  /// Stueck Nummer `part` nach `out` (PART Bytes). Ergibt die Laenge, 0 wenn `version` nicht mehr gilt oder zu Ende ist
  size_t read(uint32_t version, size_t part, uint8_t *out);

 protected:
  struct Head {
    uint32_t version;
    uint32_t size;
    uint32_t tag;
    uint32_t slot;
  };
  bool put_(const char *key, const void *data, size_t len);
  void erase_slot_(uint32_t slot);

  char space_[16]{};
  std::mutex mutex_;
  Head head_{};
  std::atomic<uint32_t> version_{0};

  uint32_t ticket_{0};
  bool open_{false};
  Head next_{};
};

}  // namespace esphome::bild
