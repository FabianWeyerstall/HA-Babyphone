#pragma once
// Warum das Babyphone gerade kein WLAN hat, als ein Wort fuer App und Elternstation (Feld "wifi" der Pegelzeile):
//   ok          verbunden
//   connecting  unter 20 s ohne WLAN, oder ein neues wird gerade ausprobiert
//   none        kein WLAN gespeichert
//   not_found   keins der gespeicherten WLANs in Reichweite
//   password    gefunden, aber das Passwort wird abgelehnt
//   failed      gefunden, die Verbindung klappt aus einem anderen Grund nicht
// Ohne ESP-Abhaengigkeiten, damit es sich am Rechner pruefen laesst (simulator/wifi_report_test.sh).

#include <atomic>
#include <cstdint>

namespace esphome::babyphone {

class WifiReport {
 public:
  static constexpr uint32_t QUIET_MS = 20 * 1000;  // kurze Funkpausen sind keine Meldung wert
  static constexpr uint32_t FIRST_SCAN_MS = 60 * 1000;  // so lange auf die erste Suche warten
  // Bei schwachem Empfang geht auch mit richtigem Passwort einmal etwas verloren
  static constexpr uint8_t REFUSALS = 2;
  // Ein verstecktes WLAN fehlt in jeder Suche. Erst nach mehreren ohne Ablehnung dazwischen gilt es als nicht da.
  static constexpr uint8_t SCANS = 2;

  /// Das WLAN hat das Passwort abgelehnt. Darf aus einem anderen Task kommen.
  void refused() { this->refused_ = true; }

  /// Eine Suche ist fertig. known: Ein gespeichertes WLAN war dabei.
  void scanned(bool known) {
    this->scanned_ = true;
    this->known_ = known;
    if (known) {
      this->misses_ = 0;
    } else if (this->misses_ < SCANS && ++this->misses_ == SCANS) {
      this->refusals_ = 0;
    }
  }

  /// Von vorn: verbunden, andere WLANs gespeichert oder ein Versuch zu Ende
  void reset() {
    this->refused_ = false;
    this->refusals_ = this->misses_ = 0;
    this->scanned_ = this->known_ = false;
    this->fresh_ = true;
  }

  /// Regelmaessig aufrufen. offline_ms: seit wann es kein WLAN gibt
  const char *state(bool connected, uint32_t offline_ms, bool any_stored, bool trying) {
    if (connected) {
      this->reset();
      this->fresh_ = false;
      this->fresh_at_ = 0;
      return "ok";
    }
    if (this->fresh_ || offline_ms < this->fresh_at_) {
      this->fresh_ = false;
      this->fresh_at_ = offline_ms;
    }
    if (this->refused_.exchange(false) && !trying) {
      this->misses_ = 0;
      if (this->refusals_ < REFUSALS)
        this->refusals_++;
    }
    if (trying)
      return "connecting";
    if (!any_stored)
      return "none";
    if (offline_ms < QUIET_MS || (offline_ms - this->fresh_at_ < FIRST_SCAN_MS && !this->scanned_ && this->refusals_ == 0))
      return "connecting";
    if (this->refusals_ >= REFUSALS)
      return "password";
    return this->scanned_ && !this->known_ ? "not_found" : "failed";
  }

 protected:
  std::atomic<bool> refused_{false};
  uint8_t refusals_{0};
  uint8_t misses_{0};
  bool scanned_{false};
  bool known_{false};
  bool fresh_{false};
  uint32_t fresh_at_{0};  // offline_ms beim letzten reset(): Die Wartezeit auf die erste Suche zaehlt ab da
};

}  // namespace esphome::babyphone
