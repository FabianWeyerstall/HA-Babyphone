#pragma once
// Das runde Display: Einstellungen, Alarm, Verlauf und die Wahl zwischen Bluetooth und WLAN.
// Alles Geraetespezifische steckt hinter StationPort und BabyRadio, damit Logik und Oberflaeche am Rechner laufen.

#include "../babyphone/batteries.h"
#include "../eltern_link/baby_client.h"
#include "../eltern_link/baby_radio.h"
#include "../eltern_link/range_meter.h"
#include "link_policy.h"

#include <cstring>
#include <deque>
#include <string>

namespace esphome::elternstation {

enum class Mode : uint8_t { NONE, BABY, PARENT };
enum class React : uint8_t { TONE, AUDIO, LIGHT };
enum class Alarm : uint8_t { NONE, SOUND, LOST, MIC };
enum class Tone : uint8_t { SOUND, WARNING, SAMPLE };

struct Settings {
  Mode mode{Mode::NONE};
  React react{React::TONE};
  uint8_t brightness{1};  // 0 dunkel, 1 mittel, 2 hell
  uint8_t off_after{0};   // 0: 1 Minute, 1: 5, 2: 15, 3: 60 Minuten, 4: immer an
  LinkMode link{LinkMode::AUTOMATIC};
  uint8_t volume{60};     // 0 bis 100, 0 heisst nur Licht
} __attribute__((packed));

struct HistoryRow {
  enum Kind : uint8_t { SOUND, ONLINE, OFFLINE, MIC, ABSENT, FOUND } kind;  // ABSENT: nach dem Start nie erreicht
  uint32_t at_ms;
  float db;
};

/// WireGuard dieses Geraets. NONE: nicht in der Firmware, EMPTY: noch kein Zugang eingetragen
enum class Vpn : uint8_t { NONE, EMPTY, OFF, ON, UP, HOME };  // HOME: an, bleibt in diesem Heimnetz aber aus

/// OFF: ausgeschaltet oder nicht eingerichtet, DOWN: kein WLAN, READY: an, aber nichts verbunden, USED: verbunden
enum class LinkState : uint8_t { OFF, DOWN, READY, USED };
/// Empfang dieses Geraets im WLAN: 3 gut, 2 geht, 1 schwach. Nah an der Grenze bleibt es, wie es war, sonst flackert das Zeichen.
struct SignalBars {
  static constexpr float GOOD = -70, FAIR = -80, MARGIN = 2;
  uint8_t bars{3};
  uint8_t update(float dbm) {
    if (dbm >= 0)
      return this->bars = 3;  // unbekannt
    const auto rate = [](float v) -> uint8_t { return v >= GOOD ? 3 : v >= FAIR ? 2 : 1; };
    if (rate(dbm - MARGIN) > this->bars)
      this->bars = rate(dbm - MARGIN);
    else if (rate(dbm + MARGIN) < this->bars)
      this->bars = rate(dbm + MARGIN);
    return this->bars;
  }
};
struct Links {
  LinkState wifi{LinkState::OFF}, bluetooth{LinkState::OFF};
  LinkState tunnel{LinkState::OFF};  // WireGuard dieses Geraets: READY eingeschaltet, USED verbunden
  uint8_t wifi_bars{3};
  bool is_baby{false};
  uint8_t peers{0};  // nur als Babyphone: verbundene Apps und Elternstationen
  bool operator==(const Links &) const = default;
};

/// Geraet drumherum
class StationPort {
 public:
  virtual ~StationPort() = default;
  virtual void save(const Settings &settings) = 0;
  virtual void save(const Target &target) = 0;
  virtual void restart() = 0;
  virtual void set_wifi(bool on) = 0;
  virtual bool has_wifi() = 0;
  /// Zum Stromsparen kann es aus sein, obwohl eines eingetragen ist
  virtual bool is_wifi_on() { return true; }
  /// Ein WLAN wird gerade ausprobiert oder wurde eben eingetragen
  virtual bool is_changing_wifi() { return false; }
  virtual std::string ssid() = 0;
  /// Empfang im WLAN in dBm, 0 unbekannt
  virtual float wifi_rssi() { return 0; }
  virtual int battery() = 0;  // Prozent, -1 unbekannt
  /// Haengt am Netzteil. Ist battery() dabei -1, laesst sich der Akku gerade nicht messen.
  virtual bool charging() = 0;
  /// Am Ladegeraet, aber ohne brauchbaren Akku
  virtual bool battery_missing() { return false; }
  /// Akku fuer App und Home Assistant, false ohne Akku
  bool battery_report(babyphone::Battery &out) {
    out.percent = this->battery();
    out.power = this->battery_missing() ? babyphone::Battery::MISSING
                : this->charging()      ? babyphone::Battery::CHARGING
                                        : babyphone::Battery::BATTERY;
#ifdef USE_STATION_LANDSCAPE
    out.kind = babyphone::Battery::LANDSCAPE;
#endif
    return out.percent >= 0 || out.power != babyphone::Battery::BATTERY;
  }
  /// "21:46", leer solange die Uhrzeit unbekannt ist
  virtual std::string clock(uint32_t at_ms) = 0;
  virtual void set_volume(uint8_t percent) = 0;
  virtual void play(Tone tone) = 0;
  /// Summer am Display ohne Lautsprecher
  virtual bool has_buzzer() { return false; }
  virtual void stop_audio() = 0;
  virtual std::string own_name() = 0;
  /// Nur ein- und ausschalten. Den Zugang traegt man in der App oder in Home Assistant ein.
  virtual Vpn vpn() { return Vpn::NONE; }
  virtual void set_vpn(bool on) {}
  /// Ganz ausschalten geht nur, wenn das Geraet mit einer Taste wieder angeht
  virtual bool can_power_off() { return false; }
  /// Kommt nicht zurueck: Das Einschalten ist ein Neustart
  virtual void power_off() {}
  // Als Babyphone
  virtual float baby_level() = 0;
  virtual float baby_threshold() = 0;
  virtual void set_baby_threshold(float db) = 0;
  virtual bool baby_sound() = 0;
  virtual bool baby_mic_ok() = 0;
  virtual bool baby_claimed() = 0;
  virtual uint8_t baby_listeners() = 0;
  /// Verbundene Apps und Elternstationen, auch wenn sie nicht mithoeren
  virtual uint8_t baby_wifi_peers() = 0;
  virtual uint8_t baby_bluetooth_peers() = 0;
  virtual bool baby_bluetooth() = 0;
  virtual void set_baby_bluetooth(bool on) = 0;
  /// Ein Testgeraeusch, als waere es vom Mikrofon gekommen
  virtual void baby_test() = 0;
  /// Kurz nach dem Einstecken gilt die Taste BOOT dem Koppeln
  virtual bool baby_pairing_time() = 0;
  /// Jemand wartet gerade darauf, dass sie gedrueckt wird
  virtual bool baby_pairing_wanted() = 0;
};

class Station {
 public:
  static constexpr uint32_t DIRECT_AFTER_MS = 30 * 1000;  // "Ton direkt hoeren" endet so lange nach dem letzten Geraeusch
  static constexpr uint32_t REPEAT_TONE_MS = 8 * 1000;
  static constexpr uint32_t REPEAT_LOST_MS = 60 * 1000;
  static constexpr uint32_t CALM_CLOSE_MS = 60 * 1000;    // danach schliesst sich die Meldung, sie steht im Verlauf
  static constexpr uint32_t BLINK_AFTER_MS = 3 * 1000;    // so lange blinkt sie nach dem letzten lauten Moment weiter
  static constexpr uint32_t UNHEARD_MS = 5 * 1000;        // so lange darf der Ton beim Mithoeren auf sich warten lassen
  static constexpr uint32_t NEW_CRY_MS = 5 * 1000;        // nach OK: so lange ruhig, dann ist wieder Lautes neu
  static constexpr uint32_t REMIND_LOST_MS = 15 * 60 * 1000;  // nach "Verstanden", wenn die Stoerung bleibt
  static constexpr uint32_t BATTERY_EVERY_MS = 10 * 60 * 1000;  // Akku auch ohne Aenderung melden
  static constexpr uint32_t BATTERY_PAUSE_MS = 60 * 1000;       // Prozente hoechstens so oft
  static constexpr int BATTERY_LOW = 20;  // ab hier orange, und das iPhone meldet sich
  static constexpr size_t MAX_HISTORY = 30;

  void begin(StationPort *port, BabyRadio *radio, const Settings &settings, const Target &target);
  /// Nach begin(); getrennt, weil am Rechner auch ohne Netz gezeichnet wird
  BabyClient &client() { return this->client_; }
  void loop(uint32_t now);

  const Settings &settings() const { return this->settings_; }
  void choose_mode(Mode mode);
  void set_volume(uint8_t percent, bool store);
  void next_react();
  /// Signalton des Summers: aus, leise, mittel, laut
  void next_tone();
  const char *tone_name() const;
  void next_brightness();
  void next_off_after();
  void next_link();
  bool always_on() const { return this->settings_.off_after == 4; }
  /// Zeit ohne Bedienung, nach der das Display ausgeht. Bei "Immer an" geht es dann nur zur Startseite zurueck.
  uint32_t off_after_ms() const;
  const char *off_after_name() const;

  // Elternstation
  bool has_target() const { return this->target_.name[0] != '\0'; }
  std::string target_name() const { return this->target_.name; }
  void set_target(const Target &target);
  /// Niemand bedient mehr: eine offene Suche nach einem weiteren Babyphone beenden
  void end_search();
  BabyRadio &radio() { return *this->radio_; }
  StationPort &port() { return *this->port_; }
  Link link() const { return this->client_.link(); }
  /// Das Babyphone kommt nicht in sein WLAN und meldet sich nur noch ueber Bluetooth: der Grund, sonst nullptr.
  /// Ohne eingetragenes WLAN ist das so gewollt.
  const char *baby_wifi_trouble() const {
    if (!this->via_bluetooth() || this->client_.link() != Link::CONNECTED)
      return nullptr;
    switch (this->client_.baby_wifi()) {
      case BabyWifi::NOT_FOUND:
        return "nicht gefunden";
      case BabyWifi::PASSWORD:
        return "Passwort falsch";
      case BabyWifi::FAILED:
        return "klappt nicht";
      default:
        return nullptr;
    }
  }
  /// Fuer die kleinen Zeichen: worueber es gerade verbunden ist
  Links links();
  bool via_bluetooth() const { return this->radio_->is_up() && this->policy_.use_ble(); }
  /// Empfang des Babyphones in dBm, 0 unbekannt
  int8_t baby_rssi() const { return this->client_.baby_rssi(); }
  Alarm alarm() const { return this->alarm_; }
  uint32_t alarm_at() const { return this->alarm_at_; }
  float alarm_db() const { return this->alarm_db_; }
  /// Es ist laut oder war es bis eben. sound_now() bleibt dagegen noch 10 s nach dem letzten lauten Moment an.
  bool just_loud() const { return this->just_loud_; }
  void dismiss();
  bool is_listening() const { return this->listening_; }
  /// Mithoeren an, Ton kommt an und ist nicht stumm gestellt
  bool is_hearing() const { return this->listening_ && this->settings_.volume > 0 && this->client_.is_hearing(); }
  void listen(bool on);
  /// Nach dem Start oder Koppeln noch nie verbunden: Dann ist nichts abgerissen, es ist keines da
  bool never_connected() const { return !this->client_.was_connected(); }
  const std::deque<HistoryRow> &history() const { return this->history_; }
  /// "21:46" oder "vor 3 Min."
  std::string when(uint32_t at_ms, uint32_t now);
  std::string clock(uint32_t at_ms) { return this->port_->clock(at_ms); }

  // Reichweite testen: hoert ueber Bluetooth mit und zaehlt, was ankommt, auch wenn das WLAN besser waere
  const RangeMeter &range() const { return this->range_; }
  void start_range();
  void stop_range() { this->range_.stop(); }
  /// Ton, der ueber Bluetooth angekommen ist
  void note_bluetooth_audio(size_t samples) { this->range_.add_audio(samples); }

  // Beide Rollen
  float level();
  float threshold();
  void set_threshold(float db);
  bool sound_now();
  bool mic_ok();

 protected:
  void remember_(HistoryRow::Kind kind, uint32_t at_ms, float db);
  void report_battery_(uint32_t now);
  void raise_(Alarm alarm, uint32_t now, float db);
  bool rings_() const {
    return this->settings_.react == React::TONE || (this->settings_.react == React::AUDIO && this->settings_.volume > 0);
  }
  void save_() { this->port_->save(this->settings_); }

  StationPort *port_{nullptr};
  BabyRadio *radio_{nullptr};
  BabyClient client_;
  LinkPolicy policy_;
  SignalBars signal_;
  RangeMeter range_;
  Settings settings_;
  Target target_;
  std::deque<HistoryRow> history_;
  Alarm alarm_{Alarm::NONE};
  uint32_t alarm_at_{0};
  float alarm_db_{0};
  uint32_t last_tone_{0};
  uint32_t last_sound_{0};
  uint32_t last_loud_{0};
  bool sound_known_{false};  // bestaetigt, mitgehoert oder von einem Abriss verdraengt. Das Babyphone meldet es nicht neu.
  bool just_loud_{false};
  uint32_t last_policy_{0};
  bool listening_{false};
  bool unheard_{false};      // Geraeusch gemeldet, waehrend beim Mithoeren noch kein Ton kam
  uint32_t unheard_at_{0};
  float unheard_db_{0};
  bool lost_dismissed_{false};
  bool absent_{false};
  bool mic_dismissed_{false};
  uint32_t dismissed_at_{0};
  babyphone::Battery told_battery_;
  uint32_t battery_told_at_{0};
  bool battery_told_{false};
  bool direct_{false};  // hoert von allein mit und beendet es auch von allein
};

}  // namespace esphome::elternstation
