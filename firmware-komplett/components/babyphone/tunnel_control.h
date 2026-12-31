#pragma once

#include <string>

namespace esphome::babyphone {

/// Einstellungen des WireGuard-Tunnels für die App (Komponente tunnel). Aufrufe kommen aus den HTTP-Tasks.
class TunnelControl {
 public:
  virtual ~TunnelControl() = default;
  /// Stand ohne Schlüssel
  virtual std::string tunnel_json() = 0;
  /// Inhalt der Konfigurationsdatei oder des QR-Codes. Speichert, schaltet ein und startet neu. false: unvollständig
  virtual bool tunnel_configure(const std::string &text) = 0;
  /// false: noch kein Zugang gespeichert
  virtual bool tunnel_switch(bool on) = 0;
  /// Löscht den Zugang und startet neu
  virtual void tunnel_forget() = 0;
  /// Heimnetze: In diesen WLANs bleibt der Tunnel aus, auch wenn er eingeschaltet ist. Je Zeile ein Name, leer: keine.
  /// false: zu viele oder ein Name ist zu lang
  virtual bool tunnel_set_homes(const std::string &lines) = 0;
  // Für den Schalter am Display
  virtual bool tunnel_configured() const = 0;
  virtual bool tunnel_on() const = 0;
  virtual bool tunnel_up() const = 0;
  /// Gerade in einem Heimnetz
  virtual bool tunnel_at_home() const = 0;
};

}  // namespace esphome::babyphone
