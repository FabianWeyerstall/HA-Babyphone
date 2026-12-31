#pragma once
// Babyphone-Seite der dauerhaften Bluetooth-Verbindung (Sprache: protokoll/live_protocol.h).
// Kennt weder Bluetooth-Treiber noch Mikrofon: Beides kommt ueber LiveRadio und LiveSource herein.
// Alle Aufrufe kommen aus der Hauptschleife.

#include "../protokoll/live_protocol.h"

#include <memory>

namespace esphome::babyphone {

/// Was das Babyphone zu erzaehlen hat
class LiveSource {
 public:
  virtual ~LiveSource() = default;
  virtual std::string hello_line() = 0;
  virtual std::string level_line() = 0;
  /// Alle Meldungen nach `last_id` als Zeilen, `last_id` rueckt weiter
  virtual std::string sound_lines(uint32_t &last_id) = 0;
  /// Akkus der Elternstationen, leer ohne Aenderung seit `seen`
  virtual std::string battery_line(uint32_t &seen) = 0;
  virtual void report_battery(const std::string &query) = 0;
  /// Platz fuer einen Zuhoerer belegen. -1, wenn alle belegt sind.
  virtual int open_audio() = 0;
  virtual void close_audio(int handle) = 0;
  /// Liest genau `len` Bytes oder nichts
  virtual bool read_audio(int handle, uint8_t *out, size_t len) = 0;
  virtual void request_threshold(float db) = 0;
  virtual void request_gate(bool on) = 0;
  virtual void request_tune() = 0;
};

/// Benachrichtigungen an genau eine Gegenstelle. false: gerade kein Platz, spaeter noch einmal.
class LiveRadio {
 public:
  virtual ~LiveRadio() = default;
  virtual bool send_event(uint16_t conn, const uint8_t *data, size_t len) = 0;
  virtual bool send_audio(uint16_t conn, const uint8_t *data, size_t len) = 0;
  virtual void disconnect(uint16_t conn) = 0;
  /// Schneller Takt nur fuer Ton. Sonst nimmt Bluetooth dem WLAN unnoetig die gemeinsame Antenne weg.
  virtual void set_fast(uint16_t conn, bool on) {}
};

/// Darf noch ein Tonpaket in die Warteschlange? `places`: so viele Plaetze waren hoechstens frei
constexpr bool audio_may_send(uint8_t free, uint8_t places) { return free > 0 && free * 2 >= places; }

class LiveServer {
 public:
  static constexpr uint32_t LEVEL_MS = 500;
  static constexpr uint32_t QUIET_LEVEL_MS = 20 * 1000;  // muss unter dem Totmannschalter der App bleiben (75 s)
  static constexpr uint8_t MAX_FAILS = 5;  // je Verbindung, danach wird getrennt
  static constexpr size_t MAX_BACKLOG = 2048;

  void begin(LiveSource *source, LiveRadio *radio) {
    this->source_ = source;
    this->radio_ = radio;
  }
  void set_key(const std::string &key) { this->key_ = key; }
  /// Aus: bestehende Verbindungen enden, neue werden mit "off" abgewiesen
  void set_enabled(bool on);
  bool is_enabled() const { return this->enabled_; }

  void on_connect(uint16_t conn);
  void on_disconnect(uint16_t conn);
  void on_mtu(uint16_t conn, uint16_t mtu);
  /// Eine Benachrichtigung ging im Funkstapel verloren: Meldungen noch einmal schicken, Bekanntes sortiert die Gegenseite aus
  void resend(uint16_t conn);
  bool is_authed(uint16_t conn);
  void on_control(uint16_t conn, const uint8_t *data, size_t len, uint32_t now);
  void loop(uint32_t now);

  /// Angemeldete Gegenstellen
  uint8_t sessions() const;
  bool has_audio() const;

 protected:
  struct Session {
    uint16_t conn;
    size_t payload{20};  // Platz in einer Benachrichtigung
    bool authed{false};
    uint8_t fails{0};
    std::unique_ptr<NoiseSession> noise;
    PacketCipher cipher;
    std::vector<uint8_t> greeting;  // Antwort auf die Begruessung, unverschluesselt
    bool quiet{false};
    std::string mic;                // zuletzt gemeldeter Zustand des Mikrofons
    TextAssembler text{256};
    std::string out;     // noch nicht gesendete Zeilen
    uint32_t last_id{0};
    uint32_t seen_batteries{0};
    uint32_t last_level{0};
    uint32_t last_beat{0};
    int audio{-1};
    uint16_t number{0};
    Adpcm coder;
    std::vector<uint8_t> packet;  // wartet auf freien Platz im Funk
  };
  Session *find_(uint16_t conn);
  void greet_(Session &s, const uint8_t *data, size_t len);
  void welcome_(Session &s, uint32_t now);
  void command_(Session &s, const std::string &text, uint32_t now);
  void close_audio_(Session &s);
  void pump_(Session &s);

  LiveSource *source_{nullptr};
  LiveRadio *radio_{nullptr};
  std::string key_;
  bool enabled_{false};
  std::vector<Session> sessions_;
};

}  // namespace esphome::babyphone
