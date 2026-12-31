#include "esphome/core/defines.h"
#if defined(USE_STATION_LANDSCAPE) || !defined(USE_ESP32)

#include "battery_icon.h"
#include "link_icons.h"
#include "ui_quer.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>

LV_FONT_DECLARE(font_text_24)
LV_FONT_DECLARE(font_text_28)
LV_FONT_DECLARE(font_bold_32)
LV_FONT_DECLARE(font_big_96)
LV_FONT_DECLARE(font_icons_34)
LV_FONT_DECLARE(font_icons_76)

namespace esphome::elternstation {

static constexpr int WIDTH = 320, HEIGHT = 170;
static constexpr int LEFT = 10, TEXT_WIDTH = 208;
static constexpr int PILL_X = 224, PILL_W = 92, PILL_H = 44;  // ein Knopf neben jeder Taste
static constexpr int PILL_TOP = 12, PILL_BOTTOM = HEIGHT - 12 - PILL_H;
static constexpr int DOTS_Y = 159;

// Farben wie auf dem runden Display (ui.cpp)
static constexpr uint32_t BLACK = 0x000000, SURFACE = 0x1D2036, TEXT = 0xF4F1E6, DIM = 0xA9ACCB, MOON = 0xFFE195,
                          INDIGO = 0x3F479F, INK = 0x17130A, ORANGE = 0xFF9A3C, RED = 0xBC2A36, WHITE = 0xFFFFFF,
                          BABY_RING = 0x5A62B8, BABY_MOON = 0x6F78D8, BABY_TEXT = 0xC3C8F5, BABY_DIM = 0x8E93C4,
                          BABY_TRACK = 0x14162A, GREEN = 0x7FD6A0, PINK = 0xF0616D;

static const char *const I_SPEAKER = "\xEF\x80\xA8", *const I_WIFI = "\xEF\x87\xAB", *const I_NO_MIC = "\xEF\x84\xB1";

static constexpr float BACKLIGHT[3] = {0.25f, 0.6f, 1.0f};
static constexpr float BACKLIGHT_OFF = 0.0f;
static constexpr uint32_t REFRESH_MS = 250;
static constexpr uint32_t BLINK_MS = 500;
static constexpr uint32_t FRESH_MS = 800;  // so lange gilt ein Druck noch der Seite, die vor einer Meldung zu sehen war

using Page = UiQuer::Page;
static constexpr Page PARENT_PAGES[] = {Page::HOME,       Page::RANGE,     Page::SENSITIVITY, Page::HISTORY, Page::LINK,
                                        Page::TONE,       Page::BRIGHTNESS, Page::OFF_AFTER, Page::PAIRING,     Page::MODE,
                                        Page::WIREGUARD,  Page::POWER};
static constexpr Page BABY_PAGES[] = {Page::BABY, Page::SENSITIVITY, Page::BLUETOOTH, Page::BRIGHTNESS, Page::OFF_AFTER,
                                      Page::MODE, Page::WIREGUARD,   Page::POWER};

static std::string number(const char *format, double value) {
  char text[32];
  snprintf(text, sizeof(text), format, value);
  std::string s = text;
  std::replace(s.begin(), s.end(), '.', ',');
  return s;
}
static float scale(float db) { return std::clamp((db - 20) / 80.0f, 0.0f, 1.0f); }
static std::string db(float value) { return number("%.0f dB", value); }
static std::string percent(float part) { return number(part < 0.0995f ? "%.1f %%" : "%.0f %%", part * 100); }
static std::string duration(uint32_t ms) {
  const uint32_t s = ms / 1000;
  return s < 60 ? std::to_string(s) + " s" : std::to_string(s / 60) + " min";
}
static std::string short_name(const std::string &name) {
  const size_t at = name.rfind('-');  // "babyphone-a1b2c3" -> "a1b2c3"
  return at == std::string::npos ? name : name.substr(at + 1);
}

// ---------------------------------------------------------------------
void UiQuer::begin(Station *station, lv_obj_t *screen, std::function<void(float)> brightness) {
  this->station_ = station;
  this->brightness_ = std::move(brightness);
  this->root_ = this->box_(screen, 0, 0, WIDTH, HEIGHT, BLACK, 0);
}

// ---------------------------------------------------------------------
//  Welcher Bildschirm, und was steht darauf?
// ---------------------------------------------------------------------
/// Beim Messen darf man kurz ausser Reichweite sein. Dauert es laenger, ist der Test wohl vergessen.
static constexpr uint32_t RANGE_LOST_MS = 150 * 1000;

/// Signalton gibt es nur mit Summer, WireGuard nur mit der Firmware dafuer
std::vector<Page> UiQuer::pages_() const {
  std::vector<Page> pages(this->baby_() ? std::begin(BABY_PAGES) : std::begin(PARENT_PAGES),
                          this->baby_() ? std::end(BABY_PAGES) : std::end(PARENT_PAGES));
  std::erase_if(pages, [this](Page page) {
    return (page == Page::TONE && !this->station_->port().has_buzzer()) ||
           (page == Page::WIREGUARD && this->station_->port().vpn() == Vpn::NONE) ||
           (page == Page::POWER && !this->station_->port().can_power_off());
  });
  return pages;
}

Page UiQuer::page_at_() const {
  const auto pages = this->pages_();
  return pages[this->index_ % pages.size()];
}

Page UiQuer::wanted_() {
  if (this->off_at_ != 0)
    return Page::OFF;
  if (this->held_since_ != 0 && this->now_ - this->held_since_ >= HOLD_SHOW_MS)
    return Page::TURNING_OFF;
  auto &s = *this->station_;
  const Mode mode = s.settings().mode;
  if (mode == Mode::PARENT && s.alarm() != Alarm::NONE) {
    // Der Reichweitentest zeigt einen Abriss selbst an, da soll keine Warnung davorstehen
    // Die Geraeuschmeldung bleibt nur, solange es laut ist. Danach steht sie auf der Startseite und im Verlauf.
    if (s.alarm() == Alarm::SOUND) {
      if (s.just_loud())
        return Page::ALARM;
    } else if (s.alarm() != Alarm::LOST || !s.range().running() || this->now_ - s.alarm_at() > RANGE_LOST_MS) {
      return Page::LOST;
    }
  }
  if (this->asleep_)
    return Page::ASLEEP;
  if (this->choosing_ || mode == Mode::NONE)
    return Page::CHOOSE;
  if (mode == Mode::BABY)
    return s.port().baby_claimed() ? this->page_at_() : Page::SETUP;
  const auto pairing = s.radio().pairing();
  if (!s.has_target() || (pairing != BabyRadio::Pairing::IDLE && pairing != BabyRadio::Pairing::DONE))
    return Page::PAIR;
  return this->page_at_();
}

UiQuer::Screen UiQuer::describe_range_() {
  using V = RangeMeter::Verdict;
  const RangeMeter &r = this->station_->range();
  Screen p;
  p.title = "Reichweite";
  p.top = "Weiter";
  p.bottom = r.running() ? "Stopp" : "Start";
  if (r.elapsed_ms() == 0 && !r.running()) {
    p.big = "Testen";
    p.text = "Starten und dorthin gehen, wo du nachts bist.";
    return p;
  }
  const V verdict = r.running() ? r.now_verdict() : r.total_verdict();
  if (!r.running())
    p.title = "Ergebnis, " + duration(r.elapsed_ms());
  switch (verdict) {
    case V::GOOD: p.big = "Reicht gut", p.accent = GREEN; break;
    case V::TIGHT: p.big = "Knapp", p.accent = ORANGE; break;
    case V::BAD: p.big = r.running() && !r.connected() ? "Getrennt" : "Reicht nicht", p.accent = PINK; break;
    case V::BUSY: p.big = "Belegt"; break;
    default: p.big = r.running() ? "Misst ..." : "Zu kurz"; break;
  }
  const float dbm = r.running() ? r.rssi() : r.weakest();
  if (verdict == V::BUSY) {
    p.text = "Zu viele Geräte hören gerade zu.";
    return p;
  }
  // Im Ergebnis stehen die schlechtesten Werte
  if (r.running()) {
    p.text = "Ton fehlt " + (r.connected() && !r.is_silent() ? percent(r.missing()) : std::string("ganz")) + "\nSignal " +
             (dbm < 0 && r.connected() ? number("%.0f dBm", dbm) : std::string("fehlt"));
  } else {
    p.text = "Ton fehlte " + percent(r.worst()) + "\nSignal " + (dbm < 0 ? number("%.0f dBm", dbm) : std::string("fehlt"));
  }
  p.text += "\n" + (r.drops() == 1 ? std::string("1 Abriss") : std::to_string(r.drops()) + " Abrisse");
  if (r.running())
    p.text += ", " + duration(r.elapsed_ms());
  return p;
}

UiQuer::Screen UiQuer::describe_pairing_() {
  using P = BabyRadio::Pairing;
  auto &s = *this->station_;
  Screen p;
  p.look = Look::MOON;
  p.title = "Koppeln";
  p.top = "Zurück";
  switch (s.radio().pairing()) {
    case P::FOUND:
      p.big = "Gefunden";
      p.text = short_name(s.radio().found_name()) + "\nverbinden?";
      p.accent = MOON;
      p.top = "Nein";
      p.bottom = "Ja";
      break;
    case P::CONNECTING:
      p.big = "Verbinde";
      p.text = "Am Babyphone kurz OK drücken.";
      break;
    case P::BUTTON:
      p.big = "Drücke OK";
      p.text = "Taste am Babyphone, einmal kurz.";
      break;
    case P::DENIED:
      p.big = "Abgelehnt";
      p.text = "Neu einstecken,\nam Babyphone\nOK drücken.";
      p.bottom = "Erneut";
      break;
    case P::FAILED:
      p.big = "Klappt nicht";
      p.text = "Näher halten und\nam Babyphone\nOK drücken.";
      p.bottom = "Erneut";
      break;
    case P::IDLE:
      p.big = "Kein Gerät";
      p.text = "Noch kein Babyphone gekoppelt.";
      p.bottom = "Suchen";
      break;
    default:
      p.big = "Suche ...";
      p.text = "Babyphone hier\neinstecken und\ndort OK drücken.";
      break;
  }
  return p;
}

UiQuer::Screen UiQuer::describe_(Page page) {
  auto &s = *this->station_;
  const Settings &set = s.settings();
  Screen p;
  p.look = Look::CARD;
  p.top = "Weiter";
  p.bottom = "Ändern";
  switch (page) {
    case Page::CHOOSE:
      p.look = Look::SPLIT;
      p.top = p.bottom = "";
      break;
    case Page::SETUP:
      p.look = Look::MOON;
      p.title = "Gerät " + short_name(s.port().own_name());
      p.big = "Bereit";
      p.text = "In der App koppeln, dann hier OK drücken.";
      p.top = "Modus";
      p.bottom = "OK";
      break;
    case Page::PAIR:
      return this->describe_pairing_();
    case Page::RANGE:
      p = this->describe_range_();
      break;
    case Page::HOME: {
      const bool connected = s.link() == Link::CONNECTED;
      p.look = Look::METER;
      p.bottom = "Dunkel";
      p.calm = true;
      p.mark = s.threshold();
      p.level = 0;
      p.accent = MOON;
      if (!connected) {
        p.big = "Suche ...";
        p.value = "--";
      } else {
        const bool loud = s.just_loud();  // sound_now() bliebe noch 10 s an
        p.big = !s.mic_ok() ? "Mikro aus" : loud ? "Geräusch" : "Alles ruhig";
        if (!s.mic_ok()) {
          p.accent = PINK;
        } else if (loud) {
          p.accent = ORANGE;
        }
        p.value = db(s.level());
        p.level = s.level();
      }
      // Kommt das Babyphone nicht ins WLAN, ist das wichtiger. Den Grund nennt die Seite "Verbindung".
      if (s.baby_wifi_trouble() != nullptr)
        p.rows.push_back({PINK, "WLAN", ""});
      for (const auto &row : s.history()) {
        if (!p.rows.empty())
          break;
        if (row.kind == HistoryRow::SOUND) {
          p.rows.push_back({ORANGE, s.when(row.at_ms, this->now_), ""});
          break;
        }
      }
      // Oben steht der Empfang dieses Geraets, darunter der des Babyphones. Neben "vor 12 Min." (ohne Uhr) ist kein Platz.
      if (connected && s.baby_rssi() < 0 && s.baby_wifi_trouble() == nullptr) {
        p.baby_bars = this->baby_signal_.update(s.baby_rssi());
        if (p.rows.empty()) {
          p.text = "Baby";
        } else if (p.rows[0].left.size() > 5) {
          p.baby_bars = 0;
        }
      }
      break;
    }
    case Page::BABY: {
      const int listeners = s.port().baby_listeners();
      p.look = Look::METER;
      p.bottom = s.port().baby_pairing_wanted() ? "OK" : s.port().baby_pairing_time() ? "" : "Test";  // sonst kaeme beim Koppeln ein falscher Alarm
      p.big = !s.mic_ok() ? "Mikro aus" : s.sound_now() ? "Gemeldet" : "Hört zu";
      p.accent = !s.mic_ok() ? PINK : s.sound_now() ? ORANGE : BABY_RING;
      p.value = db(s.level());
      // Die Zahl der verbundenen Geraete steht neben dem Zeichen fuer das Handy
      const int peers = s.links().peers;
      p.text = listeners > 0 ? "hört mit" : peers == 0 ? "keine App" : peers == 1 ? "1 Gerät" : std::to_string(peers) + " Geräte";
      p.level = s.level();
      p.mark = s.threshold();
      break;
    }
    case Page::SENSITIVITY: {
      const float now = s.threshold();
      p.look = Look::STEPS;
      // Ab 90 dB kommt selbst lautes Schreien kaum noch durch
      p.title = now > 89.5f ? "Meldet fast nie!" : "Meldet ab " + db(now);
      p.accent = now > 89.5f ? PINK : DIM;
      for (int step = 50; step <= 100; step += 10)
        p.rows.push_back({std::fabs(now - step) < 0.5f ? MOON : SURFACE, db(step), ""});
      if (!this->baby_() && s.link() != Link::CONNECTED) {
        p.title = "Nicht verbunden";
        p.accent = DIM;
        p.bottom = "";
      }
      break;
    }
    case Page::HISTORY: {
      static const uint32_t COLORS[] = {ORANGE, GREEN, PINK, PINK, PINK, GREEN};
      static const char *const NAMES[] = {"Geräusch", "Wieder da", "Getrennt", "Mikro aus", "Nicht da", "Verbunden"};
      p.look = Look::LIST;
      p.title = "Verlauf";
      p.bottom = "";
      for (const auto &row : s.history()) {
        if (p.rows.size() == 4)
          break;
        p.rows.push_back({COLORS[row.kind], s.when(row.at_ms, this->now_), row.kind == HistoryRow::SOUND ? db(row.db) : NAMES[row.kind]});
      }
      if (p.rows.empty())
        p.text = "Noch keine\nMeldungen";
      break;
    }
    case Page::LINK: {
      static const char *const NAMES[] = {"Automatisch", "Nur WLAN", "Strom sparen"};
      static const char *const TEXTS[] = {"WLAN, sonst Bluetooth.", "Bluetooth ist aus.", "Bluetooth, wenn es reicht."};
      p.title = "Verbindung";
      p.big = NAMES[(int) set.link % 3];
      p.text = TEXTS[(int) set.link % 3];
      if (!this->baby_() && s.baby_wifi_trouble() != nullptr)
        p.text = std::string("Kein WLAN:\n") + s.baby_wifi_trouble();
      break;
    }
    case Page::BLUETOOTH:
      p.title = "Bluetooth";
      p.big = s.port().baby_bluetooth() ? "An" : "Aus";
      p.text = "Geht auch ohne WLAN.";
      break;
    case Page::BRIGHTNESS: {
      static const char *const NAMES[] = {"Dunkel", "Mittel", "Hell"};
      p.title = "Helligkeit";
      p.big = NAMES[set.brightness % 3];
      break;
    }
    case Page::TONE:
      p.title = "Signalton";
      p.big = s.tone_name();
      p.text = set.volume == 0 ? "Meldungen nur mit Licht." : "Piept bei jeder Meldung.";
      break;
    case Page::OFF_AFTER: {
      p.title = s.always_on() ? "Display" : "Display aus nach";
      p.big = s.off_after_name();
      p.text = s.always_on() ? "Braucht mehr Strom." : "Alarm schaltet es wieder ein.";
      break;
    }
    case Page::PAIRING:
      p.title = "Gekoppelt mit";
      p.big = short_name(s.target_name());
      p.text = "Ein anderes koppeln?";
      p.bottom = "Ja";
      break;
    case Page::MODE:
      p.title = "Dieses Gerät ist";
      p.big = this->baby_() ? "Babyphone" : "Elternstation";
      break;
    case Page::WIREGUARD: {
      const Vpn vpn = s.port().vpn();
      p.title = "WireGuard";
      p.big = vpn == Vpn::EMPTY ? "Fehlt noch" : vpn == Vpn::OFF ? "Aus" : "An";
      p.text = vpn == Vpn::EMPTY ? (this->baby_() ? "Trag es in App oder HA ein." : "Trag es in Home Assistant ein.")
               : vpn == Vpn::OFF ? "Schalte es unterwegs ein."
               : vpn == Vpn::UP  ? "Mit zu Hause verbunden."
               : vpn == Vpn::HOME ? "Pausiert im Heimnetz."
                                 : "Getrennt. Zu Hause normal.";
      if (vpn == Vpn::EMPTY)
        p.bottom = "";
      break;
    }
    case Page::ALARM:
      p.look = Look::NOISE;
      p.back = ORANGE;
      p.title = "Geräusch";
      p.value = std::to_string((int) std::lround(s.sound_now() && s.level() >= s.threshold() ? s.level() : s.alarm_db()));
      p.text = s.clock(s.alarm_at());
      if (!p.text.empty())
        p.text += " Uhr";
      p.top = "";
      p.bottom = "OK";
      break;
    case Page::LOST:
      p.look = s.alarm() == Alarm::MIC ? Look::NO_MIC : Look::NO_LINK;
      p.back = RED;
      if (s.alarm() == Alarm::MIC) {
        p.big = "Mikrofon aus";
        p.text = "Neu einstecken";
      } else if (s.never_connected()) {
        p.big = "Kein Babyphone";
        p.text = "in der Nähe";
      } else {
        const uint32_t since = (this->now_ - s.alarm_at()) / 60000;
        p.big = "Getrennt";
        p.text = since > 0 ? "seit " + std::to_string(since) + " min" : "gerade eben";
      }
      p.top = "";
      p.bottom = "OK";
      break;
    case Page::POWER:
      p.title = "Ausschalten";
      p.big = "Oben halten";
      p.text = "3 Sekunden lang.";
      p.bottom = "";
      break;
    case Page::TURNING_OFF: {
      const uint32_t held = std::min(this->now_ - this->held_since_, HOLD_OFF_MS - 1);
      p.title = "Geht aus in";
      p.big = std::to_string((HOLD_OFF_MS - held + 999) / 1000) + " s";
      p.text = "Loslassen bricht ab.";
      p.top = p.bottom = "";
      break;
    }
    case Page::OFF:
      p.title = this->baby_() ? "Babyphone aus" : "Ausgeschaltet";
      p.big = "Bis bald";
      p.text = "Wieder an: oben 2 s halten.";
      p.top = p.bottom = "";
      break;
    case Page::ASLEEP:
      p.look = Look::PLAIN;
      p.top = p.bottom = "";
      break;
  }
  if (p.back == 0 && p.look != Look::SPLIT) {
    p.usb = s.port().charging();
    p.missing = s.port().battery_missing();
    p.charge = s.port().battery();
    p.low = p.charge >= 0 && p.charge <= Station::BATTERY_LOW && !p.usb;
  }
  if (p.look == Look::METER || page == Page::SETUP)
    p.links = s.links();
  if (page == Page::SETUP)
    p.links.tunnel = LinkState::OFF;  // kein Platz neben "Bereit"
  if (this->page_dots_(page)) {
    p.dots = this->pages_().size();
    p.dot = this->index_ % p.dots;
  }
  return p;
}

bool UiQuer::page_dots_(Page page) const {
  return page != Page::CHOOSE && page != Page::SETUP && page != Page::PAIR && page != Page::ALARM && page != Page::LOST &&
         page != Page::ASLEEP && page != Page::TURNING_OFF && page != Page::OFF;
}

// ---------------------------------------------------------------------
//  Zeichnen
// ---------------------------------------------------------------------
lv_obj_t *UiQuer::box_(lv_obj_t *parent, int x, int y, int w, int h, uint32_t color, int radius) {
  auto *o = lv_obj_create(parent);
  lv_obj_remove_style_all(o);
  lv_obj_set_pos(o, x, y);
  lv_obj_set_size(o, w, h);
  lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
  lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(o, radius, 0);
  lv_obj_set_scrollable(o, false);
  return o;
}

/// Passt der Text in seinen Platz? Zeilen brechen nur um, wenn mehrere erlaubt sind.
static bool room(const std::string &text, const lv_font_t *font, int width, int lines) {
  lv_point_t size;
  lv_text_get_size(&size, text.c_str(), font, 0, 0, lines > 1 ? width : LV_COORD_MAX, LV_TEXT_FLAG_NONE);
  return size.x <= width && size.y <= lines * lv_font_get_line_height(font);
}

lv_obj_t *UiQuer::text_(lv_obj_t *parent, int x, int y, int w, const lv_font_t *font, uint32_t color, const std::string &text,
                        int lines, lv_text_align_t align) {
  auto *l = lv_label_create(parent);
  lv_obj_set_style_text_font(l, font, 0);
  lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
  lv_obj_set_style_text_align(l, align, 0);
  lv_obj_set_style_text_line_space(l, -5, 0);
  // Was zu lang ist, wird gekuerzt statt in die naechste Zeile zu laufen
  lv_label_set_long_mode(l, lines > 1 ? LV_LABEL_LONG_MODE_WRAP : LV_LABEL_LONG_MODE_DOTS);
  lv_obj_set_pos(l, x, y);
  lv_obj_set_width(l, w);
  if (lines == 1)
    lv_obj_set_height(l, lv_font_get_line_height(font));
  lv_label_set_text(l, text.c_str());
  this->fits_ &= room(text, font, w, lines);
  return l;
}

void UiQuer::moon_(int x, int y, int size, uint32_t color, uint32_t behind) {
  auto *o = this->box_(this->root_, x, y, size, size, color, LV_RADIUS_CIRCLE);
  lv_obj_set_style_clip_corner(o, true, 0);
  // Der Schatten ist ein zweiter Kreis in der Farbe des Hintergrunds
  this->box_(o, size * 38 / 100, -size * 14 / 100, size * 82 / 100, size * 82 / 100, behind, LV_RADIUS_CIRCLE);
}

lv_obj_t *UiQuer::arc_(int x, int y, int size, int width) {
  auto *a = lv_arc_create(this->root_);
  lv_obj_remove_style_all(a);
  lv_obj_set_pos(a, x, y);
  lv_obj_set_size(a, size, size);
  lv_arc_set_bg_angles(a, 135, 45);
  lv_arc_set_range(a, 0, 1000);
  for (auto part : {LV_PART_MAIN, LV_PART_INDICATOR}) {
    lv_obj_set_style_arc_width(a, width, part);
    lv_obj_set_style_arc_rounded(a, true, part);
    lv_obj_set_style_arc_opa(a, LV_OPA_COVER, part);
  }
  return a;
}

void UiQuer::pill_(int y, const std::string &text, uint32_t back, uint32_t front) {
  if (text.empty())
    return;
  auto *b = this->box_(this->root_, PILL_X, y, PILL_W, PILL_H, back, PILL_H / 2);
  this->text_(b, 2, (PILL_H - lv_font_get_line_height(&font_text_24)) / 2, PILL_W - 4, &font_text_24, front, text, 1, LV_TEXT_ALIGN_CENTER);
}

/// Zwischen den Tasten: Batterie mit Balken und Prozent. Am Ladegeraet gruen mit Blitz und ohne Zahl, denn dann laesst
/// sich der Akku nicht messen. Rot durchgestrichen: kein brauchbarer Akku.
void UiQuer::battery_(const Screen &p) {
  if (p.charge < 0 && !p.usb)
    return;
  const uint32_t color = p.usb ? BatteryIcon::CHARGING : p.low ? ORANGE : DIM;
  const int y = p.charge < 0 ? PILL_TOP + PILL_H + (PILL_BOTTOM - PILL_TOP - PILL_H - BatteryIcon::H) / 2 : 60;
  BatteryIcon::draw(this->root_, PILL_X + (PILL_W - BatteryIcon::W) / 2, y, p.charge, p.usb, p.missing, color);
  if (p.charge >= 0)
    this->text_(this->root_, PILL_X, 80, PILL_W, &font_text_24, color, std::to_string(p.charge) + " %", 1, LV_TEXT_ALIGN_CENTER);
}

void UiQuer::show_(const Screen &p) {
  // Pegel und Zahl aendern sich staendig, dafuer wird nicht alles neu gebaut
  Screen still = p;
  still.level = this->screen_.level;
  still.value = this->screen_.value;
  if (!this->drawn_ || !(still == this->screen_)) {
    this->drawn_ = true;
    this->screen_ = p;
    this->build_(p);
  } else if (p.value != this->screen_.value && this->l_value_ != nullptr) {
    lv_label_set_text(this->l_value_, p.value.c_str());
  }
  this->screen_ = p;
  if (this->ring_ != nullptr) {
    const int value = std::lround(scale(p.level) * 1000);
    if (std::abs(value - lv_arc_get_value(this->ring_)) >= 8)
      lv_arc_set_value(this->ring_, value);
  }
}

void UiQuer::build_(const Screen &p) {
  this->ring_ = this->l_value_ = nullptr;
  this->fits_ = true;
  lv_obj_clean(this->root_);
  lv_obj_set_style_bg_color(this->root_, lv_color_hex(p.back), 0);

  switch (p.look) {
    case Look::PLAIN:
    case Look::MOON:
      this->text_(this->root_, LEFT, 4, p.look == Look::MOON ? TEXT_WIDTH - 44 : TEXT_WIDTH, &font_text_24, DIM, p.title);
      this->text_(this->root_, LEFT, 34, TEXT_WIDTH, &font_bold_32, p.accent, p.big);
      this->text_(this->root_, LEFT, 76, TEXT_WIDTH, &font_text_24, TEXT, p.text, 3);
      if (p.look == Look::MOON)
        this->moon_(LEFT + TEXT_WIDTH - 38, 4, 34, MOON, BLACK);
      LinkIcons::draw(this->root_, LEFT + TEXT_WIDTH - 2 - LinkIcons::width(p.links), 45, p.links, DIM);
      break;
    case Look::CARD: {
      auto *card = this->box_(this->root_, 6, 12, 212, 78, SURFACE, 24);
      this->text_(card, 13, 8, 196, &font_text_24, DIM, p.title);
      this->text_(card, 13, 35, 196, &font_text_28, TEXT, p.big);
      this->text_(this->root_, LEFT + 9, 98, TEXT_WIDTH - 9, &font_text_24, DIM, p.text, 2);
      break;
    }
    case Look::STEPS: {
      this->text_(this->root_, LEFT + 9, 2, TEXT_WIDTH - 9, &font_text_24, p.accent, p.title);
      for (size_t i = 0; i < p.rows.size(); i++) {  // zwei Spalten
        const auto &row = p.rows[i];
        auto *b = this->box_(this->root_, 6 + (int) (i % 2) * 108, 35 + (int) (i / 2) * 40, 104, 36, row.color, 18);
        this->text_(b, 4, 3, 96, &font_text_24, row.color == MOON ? INK : TEXT, row.left, 1, LV_TEXT_ALIGN_CENTER);
      }
      break;
    }
    case Look::LIST: {
      this->text_(this->root_, LEFT, 0, TEXT_WIDTH, &font_bold_32, TEXT, p.title);
      this->text_(this->root_, LEFT, 48, TEXT_WIDTH, &font_text_24, DIM, p.text, 2);
      int y = 40;
      for (const auto &row : p.rows) {
        this->text_(this->root_, LEFT, y, 70, &font_text_24, DIM, row.left);
        this->box_(this->root_, 84, y + 11, 10, 10, row.color, 5);
        this->text_(this->root_, 102, y, 118, &font_text_24, TEXT, row.right);
        y += 28;
      }
      break;
    }
    case Look::METER: {
      const bool baby = this->baby_();
      this->ring_ = this->arc_(6, 6, 96, 10);
      lv_obj_set_style_arc_color(this->ring_, lv_color_hex(baby ? BABY_TRACK : SURFACE), LV_PART_MAIN);
      lv_obj_set_style_arc_color(this->ring_, lv_color_hex(p.accent), LV_PART_INDICATOR);
      lv_arc_set_value(this->ring_, std::lround(scale(p.level) * 1000));
      auto *tick = this->arc_(4, 4, 100, 14);
      lv_obj_set_style_arc_opa(tick, LV_OPA_TRANSP, LV_PART_MAIN);
      lv_obj_set_style_arc_rounded(tick, false, LV_PART_INDICATOR);
      lv_obj_set_style_arc_color(tick, lv_color_hex(WHITE), LV_PART_INDICATOR);
      const int at = 135 + std::lround(scale(p.mark) * 270);
      lv_arc_set_angles(tick, (at + 358) % 360, (at + 2) % 360);
      this->moon_(31, 31, 46, baby ? BABY_MOON : MOON, BLACK);
      this->l_value_ = this->text_(this->root_, 110, 6, 110, &font_bold_32, baby ? BABY_TEXT : TEXT, p.value);
      const int right = LinkIcons::draw(this->root_, 110, 47, p.links, baby ? BABY_DIM : DIM);
      if (p.links.peers > 0 && 224 - right >= 14)
        this->text_(this->root_, right, 44, 224 - right, &font_text_24, LinkIcons::USED, std::to_string(p.links.peers));
      const int shift = p.baby_bars > 0 ? LinkIcons::SIZE + LinkIcons::GAP : 0;
      if (shift > 0)
        LinkIcons::wifi(this->root_, 110, 77, p.baby_bars, LinkIcons::USED);
      this->text_(this->root_, 110 + shift, 74, 113 - shift, &font_text_24, baby ? BABY_DIM : DIM, p.text);
      if (!p.rows.empty()) {
        this->box_(this->root_, 111 + shift, 85, 10, 10, p.rows[0].color, 5);
        this->text_(this->root_, (shift > 0 ? 125 : 128) + shift, 74, shift > 0 ? 69 : 92, &font_text_24, DIM, p.rows[0].left);
      }
      this->text_(this->root_, LEFT, 112, TEXT_WIDTH + 2, &font_bold_32, p.accent == ORANGE || p.accent == PINK ? p.accent : baby ? BABY_TEXT : TEXT, p.big);
      break;
    }
    case Look::SPLIT:
      this->box_(this->root_, 0, 0, WIDTH, 83, INDIGO, 0);
      this->box_(this->root_, 0, 87, WIDTH, 83, MOON, 0);
      this->text_(this->root_, 14, 6, 230, &font_bold_32, WHITE, "Babyphone");
      this->text_(this->root_, 14, 44, 300, &font_text_24, WHITE, "beim Kind, obere Taste");
      this->moon_(266, 8, 38, MOON, INDIGO);
      this->text_(this->root_, 14, 93, 230, &font_bold_32, INK, "Elternstation");
      this->text_(this->root_, 14, 131, 300, &font_text_24, INK, "bei dir, untere Taste");
      this->text_(this->root_, 262, 95, 50, &font_icons_34, INK, I_SPEAKER);
      break;
    case Look::NOISE: {
      this->text_(this->root_, LEFT, 4, TEXT_WIDTH, &font_bold_32, INK, p.title);
      this->l_value_ = this->text_(this->root_, LEFT, 52, 0, &font_big_96, INK, "");
      this->fits_ &= room(p.value, &font_big_96, 170, 1);
      lv_obj_set_width(this->l_value_, LV_SIZE_CONTENT);
      lv_label_set_long_mode(this->l_value_, LV_LABEL_LONG_MODE_CLIP);
      lv_label_set_text(this->l_value_, p.value.c_str());
      auto *unit = this->text_(this->root_, 0, 0, 50, &font_bold_32, INK, "dB");
      lv_obj_align_to(unit, this->l_value_, LV_ALIGN_OUT_RIGHT_BOTTOM, 8, 5);
      this->text_(this->root_, LEFT, 134, TEXT_WIDTH, &font_text_24, INK, p.text);
      break;
    }
    case Look::NO_LINK:
    case Look::NO_MIC: {
      this->text_(this->root_, LEFT, 8, 110, &font_icons_76, WHITE, p.look == Look::NO_MIC ? I_NO_MIC : I_WIFI);
      if (p.look == Look::NO_LINK) {
        static const lv_point_precise_t LINE[] = {{0, 0}, {76, 68}};
        for (int pass = 0; pass < 2; pass++) {
          auto *l = lv_line_create(this->root_);
          lv_line_set_points(l, LINE, 2);
          lv_obj_set_pos(l, 18, 10);
          lv_obj_set_style_line_width(l, pass == 0 ? 20 : 8, 0);
          lv_obj_set_style_line_color(l, lv_color_hex(pass == 0 ? RED : WHITE), 0);
          lv_obj_set_style_line_rounded(l, true, 0);
        }
      }
      // Der laengere Titel geht ueber die ganze Breite und bleibt dafuer ueber dem Knopf
      const bool absent = p.look == Look::NO_LINK && this->station_->never_connected();
      this->text_(this->root_, LEFT, absent ? 78 : 92, absent ? 300 : TEXT_WIDTH + 4, &font_bold_32, WHITE, p.big);
      this->text_(this->root_, LEFT, absent ? 118 : 130, TEXT_WIDTH, &font_text_24, WHITE, p.text);
      break;
    }
  }

  this->battery_(p);
  // Oben blaettert es meist nur weiter, unten steht, was die Seite kann
  this->pill_(PILL_TOP, p.top, SURFACE, TEXT);
  if (p.back == ORANGE) {
    this->pill_(PILL_BOTTOM, p.bottom, INK, MOON);
  } else if (p.back == RED) {
    this->pill_(PILL_BOTTOM, p.bottom, WHITE, 0xA3202B);
  } else {
    this->pill_(PILL_BOTTOM, p.bottom, p.calm ? SURFACE : MOON, p.calm ? TEXT : INK);
  }
  int x = LEFT + (TEXT_WIDTH - (p.dots * 13 + 8)) / 2;
  for (int i = 0; i < p.dots; i++) {
    const int w = i == p.dot ? 16 : 7;
    this->box_(this->root_, x, DOTS_Y, w, 7, i == p.dot ? TEXT : 0x4A4F78, 3);
    x += w + 6;
  }
}

void UiQuer::backlight_(uint32_t now) {
  float level = BACKLIGHT[this->station_->settings().brightness % 3];
  if (this->shown_ == Page::ASLEEP) {
    level = BACKLIGHT_OFF;
  } else if (this->shown_ == Page::ALARM || this->shown_ == Page::LOST) {
    // Ohne Lautsprecher muss das Licht auffallen
    level = (now - this->shown_at_) / BLINK_MS % 2 == 0 ? 1.0f : 0.15f;
  }
  if (level != this->backlight_now_) {
    this->backlight_now_ = level;
    this->brightness_(level);
  }
}

void UiQuer::loop(uint32_t now) {
  this->now_ = now;
  this->hold_(now);
  if (this->gone_)
    return;
  if (this->last_press_ == 0)
    this->last_press_ = std::max<uint32_t>(now, 1);
  if (this->station_->range().running())
    this->last_press_ = now;  // beim Messen bleibt das Display an
  if (!this->asleep_ && now - this->last_press_ > this->station_->off_after_ms()) {
    this->asleep_ = !this->station_->always_on();
    this->station_->end_search();
    this->last_press_ = now;
    this->index_ = 0;
    this->choosing_ = false;
  }
  const Page page = this->wanted_();
  if (page == Page::ALARM || page == Page::LOST) {
    // Danach nicht gleich wieder dunkel werden
    this->asleep_ = false;
    this->last_press_ = now;
  }
  if (page != this->shown_) {
    this->after_alarm_ = !this->confirmed_ && (this->shown_ == Page::ALARM || this->shown_ == Page::LOST);
    this->confirmed_ = false;
    this->shown_at_ = now;
  }
  if (page != this->shown_ || this->changed_ || now - this->last_refresh_ >= REFRESH_MS) {
    this->shown_ = page;
    this->changed_ = false;
    this->last_refresh_ = now;
    this->show_(this->describe_(page));
  }
  this->backlight_(now);
}

// ---------------------------------------------------------------------
//  Tasten
// ---------------------------------------------------------------------
void UiQuer::wake() {
  this->last_press_ = std::max<uint32_t>(this->now_, 1);
  this->asleep_ = false;
  this->changed_ = true;
}

bool UiQuer::consumed_() {
  const Page page = this->wanted_();
  // Kam oder ging eine Meldung gerade erst, galt der Druck noch der Seite davor
  const bool fresh = page != this->shown_ || ((page == Page::ALARM || page == Page::LOST || this->after_alarm_) &&
                                              this->now_ - this->shown_at_ < FRESH_MS);
  this->wake();
  if (page == Page::ASLEEP || fresh)
    return true;
  if (page == Page::ALARM || page == Page::LOST) {
    this->station_->dismiss();
    this->confirmed_ = true;
    return true;
  }
  return false;
}

void UiQuer::next_() {
  this->index_ = (this->index_ + 1) % this->pages_().size();
}

void UiQuer::top_button(bool down) {
  if (this->off_at_ != 0) {
    this->held_since_ = down ? std::max<uint32_t>(this->now_, 1) : 0;
    return;
  }
  if (!this->station_->port().can_power_off()) {
    if (down)
      this->top();
    return;
  }
  if (down) {
    this->held_since_ = std::max<uint32_t>(this->now_, 1);
    return;
  }
  // Ohne Druck davor: Die Taste war schon beim Einschalten gehalten
  const bool brief = this->held_since_ != 0 && this->now_ - this->held_since_ < HOLD_SHOW_MS;
  this->held_since_ = 0;
  this->changed_ = true;
  if (brief)
    this->top();
}

/// Haelt jemand die obere Taste lange genug, geht das Geraet aus, aber erst nach dem Loslassen: Sie schaltet es ja auch
/// wieder ein.
void UiQuer::hold_(uint32_t now) {
  if (this->off_at_ != 0) {
    if (this->held_since_ == 0 && now - this->off_at_ >= GOODBYE_MS && !this->gone_) {
      this->gone_ = true;
      this->brightness_(BACKLIGHT_OFF);
      this->station_->port().power_off();
    }
    return;
  }
  if (this->held_since_ == 0 || now - this->held_since_ < HOLD_SHOW_MS)
    return;
  this->wake();
  if (now - this->held_since_ >= HOLD_OFF_MS)
    this->off_at_ = std::max<uint32_t>(now, 1);
}

void UiQuer::top() {
  if (this->consumed_())
    return;
  auto &s = *this->station_;
  switch (this->shown_) {
    case Page::CHOOSE:
      this->choosing_ = false;
      s.choose_mode(Mode::BABY);
      break;
    case Page::SETUP:
      this->choosing_ = true;
      break;
    case Page::PAIR:
      // Auch "Nein" bricht ab: Weitersuchen faende sofort wieder dasselbe Babyphone
      s.radio().stop_pairing();
      this->choosing_ = !s.has_target();
      break;
    default:
      s.stop_range();
      this->next_();
      break;
  }
}

void UiQuer::bottom() {
  if (this->off_at_ != 0 || this->held_since_ != 0)
    return;
  if (this->consumed_())
    return;
  auto &s = *this->station_;
  if (this->baby_() && s.port().baby_pairing_wanted())
    return;  // der Druck erlaubt gerade das Koppeln und soll sonst nichts tun
  switch (this->shown_) {
    case Page::CHOOSE:
      this->choosing_ = false;
      s.choose_mode(Mode::PARENT);
      if (s.settings().mode == Mode::PARENT && !s.has_target())
        s.radio().start_pairing();
      break;
    case Page::PAIR:
      if (s.radio().pairing() == BabyRadio::Pairing::FOUND) {
        s.radio().confirm_pairing();
      } else if (s.radio().pairing() != BabyRadio::Pairing::SEARCHING && s.radio().pairing() != BabyRadio::Pairing::CONNECTING &&
                 s.radio().pairing() != BabyRadio::Pairing::BUTTON) {
        s.radio().start_pairing();
      }
      break;
    case Page::HOME:
      this->asleep_ = true;
      break;
    case Page::RANGE:
      if (s.range().running()) {
        s.stop_range();
      } else {
        s.start_range();
      }
      break;
    case Page::BABY:
      if (!s.port().baby_pairing_time())
        s.port().baby_test();
      break;
    case Page::SENSITIVITY: {
      const float now = s.threshold();
      s.set_threshold(now > 99.5f ? 50 : std::max(50.0f, std::floor((now + 0.5f) / 10) * 10 + 10));
      break;
    }
    case Page::LINK:
      s.next_link();
      break;
    case Page::BLUETOOTH:
      s.port().set_baby_bluetooth(!s.port().baby_bluetooth());
      break;
    case Page::WIREGUARD:
      s.port().set_vpn(s.port().vpn() == Vpn::OFF);
      break;
    case Page::TONE:
      s.next_tone();
      break;
    case Page::BRIGHTNESS:
      s.next_brightness();
      break;
    case Page::OFF_AFTER:
      s.next_off_after();
      break;
    case Page::PAIRING:
      s.radio().start_pairing();
      break;
    case Page::MODE:
      this->choosing_ = true;
      break;
    default:
      break;
  }
}

}  // namespace esphome::elternstation

#endif
