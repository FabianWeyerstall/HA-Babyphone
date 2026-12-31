#pragma once
// Was das Babyphone App und Elternstation erzaehlt, je Zeile ein JSON-Objekt. Gleich ueber WLAN und Bluetooth:
//   hello  einmal zu Beginn
//   sound  jede Meldung, beim Verbinden auch die letzten (mit Alter in ms)
//   battery  Akkus der Elternstationen, nur bei Aenderung (batteries.h)
//   level  Pegel und Einstellungen, zugleich Lebenszeichen

#include "esphome/components/audio_stream/audio_stream.h"

#include "batteries.h"

#include <atomic>
#include <functional>
#include <string>

namespace esphome::babyphone {

static const char *const PROTOCOL_VERSION = "4.0.0";

/// Fremde WLANs duerfen heissen, wie sie wollen. Ungueltiges UTF-8 machte die ganze Antwort unlesbar.
bool is_utf8(const std::string &s);
std::string json_quote(const std::string &s);

class Messages {
 public:
  void begin(audio_stream::AudioStreamComponent *stream, const std::string &name) {
    this->stream_ = stream;
    this->name_ = name;
  }
  /// Bluetooth-Schalter in der App: -1 gibt es nicht, 0 aus, 1 an
  void set_bluetooth_state(int8_t state) { this->bluetooth_state_ = state; }

  /// Eigene IPv4-Adresse im WLAN (Netzwerk-Reihenfolge), 0 ohne WLAN. Eine Elternstation in einem anderen Netz
  /// (Gastnetz, eigenes Netz fuer Geraete) findet das Babyphone ueber den Namen nicht.
  void set_address(uint32_t address) { this->address_ = address; }

  /// Wort aus wifi_report.h, bleibt gueltig. nullptr: nichts dazu sagen
  void set_wifi_state(const char *state) { this->wifi_state_ = state; }

  /// Empfang im WLAN in dBm, 0: ohne WLAN oder noch nicht gemessen
  void set_wifi_rssi(int8_t dbm) { this->wifi_rssi_ = dbm; }

  /// Kennung des Bildes (Komponente bild), nullptr: Diese Firmware kennt keins
  void set_picture_version(std::function<uint32_t()> version) { this->picture_version_ = std::move(version); }

  std::string hello_line();
  std::string level_line();
  /// Alle Meldungen nach `last_id`; `last_id` rueckt weiter
  std::string sound_lines(uint32_t &last_id);
  /// Leer, wenn sich seit `seen` nichts geaendert hat
  std::string battery_line(uint32_t &seen);
  Batteries &batteries() { return this->batteries_; }

 protected:
  audio_stream::AudioStreamComponent *stream_{nullptr};
  std::string name_;
  std::atomic<int8_t> bluetooth_state_{-1};
  std::atomic<uint32_t> address_{0};
  std::atomic<const char *> wifi_state_{nullptr};
  std::atomic<int8_t> wifi_rssi_{0};
  std::function<uint32_t()> picture_version_;
  Batteries batteries_;
};

}  // namespace esphome::babyphone
