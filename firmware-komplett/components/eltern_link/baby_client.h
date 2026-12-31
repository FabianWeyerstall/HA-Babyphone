#pragma once
// Verbindung der Elternstation zum Babyphone. Spricht dasselbe Protokoll wie die iPhone-App (siehe babyphone/wlan_server.h):
//   GET /events     Pegel, Meldungen und Lebenszeichen, je Zeile ein JSON-Objekt
//   GET /audio.wav  Ton zum Mithoeren
//   POST /settings  Alarmschwelle
// Alles laeuft verschluesselt (protokoll/secure.h).
// Ohne ESPHome-Abhaengigkeiten ausser millis() und Log, damit es sich am Rechner gegen den Simulator pruefen laesst.

#include "../protokoll/secure.h"

#include "esphome/core/hal.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>

namespace esphome::elternstation {

enum class Link : uint8_t { OFF, SEARCHING, CONNECTED, LOST };

/// Was das Babyphone ueber sein WLAN sagt (components/babyphone/wifi_report.h). Ohne Angabe OK: aeltere Firmware.
enum class BabyWifi : uint8_t { OK, CONNECTING, NONE, NOT_FOUND, PASSWORD, FAILED };

struct BabyEvent {
  enum Kind : uint8_t { SOUND, OFFLINE, ONLINE, MIC_FAILED } kind;
  uint32_t at_ms;  // millis(), kann vor dem Start der Elternstation liegen (dann uebergelaufen)
  float db;
  bool fresh;      // false: nur fuer den Verlauf, kein Alarm
};

class BabyClient {
 public:
  /// Name ("babyphone-a1b2c3") -> IPv4-Adresse in Netzwerk-Reihenfolge, 0 wenn nicht gefunden
  using Resolver = std::function<uint32_t(const std::string &name)>;
  /// Nimmt Ton an (16 bit mono, 16 kHz) und liefert die uebernommenen Bytes. Darf kurz blockieren.
  using AudioSink = std::function<size_t(const uint8_t *data, size_t len)>;

  static constexpr uint32_t LOST_AFTER_MS = 20 * 1000;
  static constexpr uint32_t ALARM_MAX_AGE_MS = 2 * 60 * 1000;

  void begin(Resolver resolver, AudioSink sink, uint16_t port = 8080);
  /// Neues oder kein Babyphone (name leer). Gilt auch fuer laufende Verbindungen.
  /// `bluetooth`: Bluetooth-Adresse, 0 wenn unbekannt. Daraus folgt die Hardware-Adresse im WLAN.
  void set_target(const std::string &name, const std::string &key, uint64_t bluetooth = 0);

  /// Adresse, die das Babyphone selbst genannt hat (Netzwerk-Reihenfolge), 0 wenn noch keine. Gilt, wenn die Namenssuche
  /// nichts findet: Sie endet am eigenen Netz, das Babyphone kann aber in einem anderen haengen.
  uint32_t told_address() const { return this->told_address_.load(); }
  void set_told_address(uint32_t address) { this->told_address_ = address; }

  /// false: nicht ueber WLAN verbinden (Bluetooth reicht oder das WLAN steht noch nicht). Vor dem ersten true darf
  /// kein Socket geoeffnet werden: Beim Start gibt es das Netzwerk noch nicht, das endet im Absturz.
  void set_wifi_allowed(bool on) { this->wifi_allowed_ = on; }
  /// Kommen die Meldungen gerade ueber WLAN?
  bool is_wifi_up() const { return this->wifi_up_.load(); }
  /// Zeilen, die ueber Bluetooth hereinkommen. Doppelte Meldungen beider Wege zaehlen nur einmal.
  void feed_line(const std::string &line);
  void set_bluetooth_up(bool up);
  /// Regelmaessig aufrufen: bemerkt eine abgerissene Verbindung auch ohne WLAN
  void check_lost();

  void set_listening(bool on) { this->listening_ = on; }
  bool is_listening() const { return this->listening_.load(); }
  /// Kommt gerade wirklich Ton an?
  bool is_audio_flowing() const { return this->audio_flowing_.load(); }
  /// Ton vom Babyphone ging wirklich an den Lautsprecher. Angekommen allein genuegt nicht, er kann noch Vorrat sein.
  /// `silent`: nur Nullen. In Ruhe ist das die Rauschunterdrueckung, sie schliesst 2,5 s nach dem letzten lauten Moment.
  /// Bis dahin muesste etwas zu hoeren sein.
  void note_audio(bool silent = false) {
    if (silent && this->sound_now_.load() && millis() - this->loud_at_.load() < 2500)
      return;
    this->last_audio_ms_ = millis(), this->had_audio_ = true;
  }
  void forget_audio() { this->had_audio_ = false; }
  /// War in den letzten Sekunden wirklich etwas zu hoeren? "Mithoeren" allein beweist das nicht.
  bool is_hearing() const;
  void request_threshold(float db);
  /// Akku dieses Geraets ueber WLAN melden, Text aus babyphone/batteries.h. Klappt es nicht, kommt bald der naechste.
  void report_battery(const std::string &query);
  /// Hat das Babyphone schon gesagt, welches Bild es hat? `version` ist dann die Kennung, 0 ohne Bild.
  bool picture(uint32_t &version) const {
    version = this->picture_.load();
    return this->picture_known_.load();
  }
  /// Holt das Bild ueber WLAN. Wartet, also nur aus einem eigenen Task. Ob es ganz ist, zeigt erst die Pruefsumme.
  size_t fetch_picture(uint8_t *out, size_t space);
  /// Nur anzeigen; geschickt wird es ueber Bluetooth
  void show_threshold(float db);
  /// Noch nicht verschickter Wunsch, 0 wenn keiner offen ist. Wer ihn nimmt, muss ihn schicken.
  float take_wanted_threshold() { return this->wanted_threshold_.exchange(0); }

  Link link() const { return this->link_.load(); }
  float level() const { return this->level_.load(); }
  float threshold() const { return this->threshold_.load(); }
  bool sound_now() const { return this->sound_now_.load(); }
  BabyWifi baby_wifi() const { return this->baby_wifi_.load(); }
  /// Empfang des Babyphones in seinem WLAN in dBm, 0 unbekannt (aeltere Firmware oder ohne WLAN)
  int8_t baby_rssi() const { return this->baby_rssi_.load(); }
  bool mic_ok() const { return this->mic_ok_.load(); }
  /// Seit dem Start oder Koppeln schon einmal verbunden? Sonst ist es bei LOST nicht abgerissen, sondern nie da gewesen.
  bool was_connected() const { return this->was_connected_.load(); }
  /// Seit wann das Babyphone nicht zu erreichen ist (millis())
  uint32_t lost_since() const { return this->last_line_ms_.load(); }

  bool pop_event(BabyEvent &out);

 protected:
  static void events_task_(void *self);
  static void audio_task_(void *self);
  void run_events_();
  void run_audio_();
  void handle_line_(const std::string &line);
  void push_(BabyEvent::Kind kind, uint32_t at_ms, float db, bool fresh);
  std::unique_ptr<babyphone::SecureSocket> open_(const char *request_line, bool fresh_lookup, bool *denied = nullptr);
  bool send_threshold_();
  void note_threshold_(float db);
  void send_battery_();
  /// Ins Protokoll, warum es ueber WLAN nicht klappt. Nur bei Aenderungen, sonst stuende es alle paar Sekunden da.
  void note_(const char *what, uint32_t address);
  bool wait_(uint32_t ms, uint32_t generation);

  Resolver resolver_;
  AudioSink sink_;
  uint16_t port_{8080};

  std::mutex mutex_;
  std::string name_;
  std::string key_;
  uint32_t address_{0};
  uint64_t bluetooth_{0};
  std::deque<BabyEvent> events_;
  std::string battery_;  // noch zu melden, sonst leer
  std::atomic<uint32_t> generation_{0};  // zaehlt bei jedem neuen Ziel hoch

  std::atomic<uint32_t> told_address_{0};
  std::atomic<const char *> noted_{nullptr};
  std::atomic<Link> link_{Link::OFF};
  std::atomic<bool> wifi_allowed_{false};
  std::atomic<bool> wifi_up_{false};
  std::atomic<bool> bluetooth_up_{false};
  std::atomic<float> level_{0};
  std::atomic<float> threshold_{60};
  std::atomic<float> wanted_threshold_{0};  // 0: nichts zu tun
  std::atomic<float> chosen_threshold_{0};  // hier gewaehlt, vom Babyphone noch nicht bestaetigt; 0: keine
  std::atomic<uint32_t> chosen_at_{0};
  std::atomic<bool> sound_now_{false};
  std::atomic<bool> was_connected_{false};
  std::atomic<bool> mic_ok_{true};
  std::atomic<BabyWifi> baby_wifi_{BabyWifi::OK};
  std::atomic<int8_t> baby_rssi_{0};
  std::atomic<uint32_t> picture_{0};
  std::atomic<bool> picture_known_{false};
  std::atomic<bool> listening_{false};
  std::atomic<bool> audio_flowing_{false};
  std::atomic<uint32_t> last_line_ms_{0};
  std::atomic<uint32_t> last_audio_ms_{0};
  std::atomic<bool> had_audio_{false};
  std::atomic<uint32_t> loud_at_{0};  // Pegel zuletzt ueber der Schwelle

  std::mutex line_mutex_;  // WLAN-Task und Bluetooth (Hauptschleife)
  std::string boot_;
  uint32_t last_id_{0};
};

/// Feste Kennung dieses Geraets: Nach einem Funkabriss gibt das Babyphone damit den alten Platz sofort frei
uint32_t app_number();

/// Liest einen Wert aus einer flachen JSON-Zeile. Anfuehrungszeichen von Texten werden entfernt.
bool json_field(const std::string &line, const char *name, std::string &out);

}  // namespace esphome::elternstation
