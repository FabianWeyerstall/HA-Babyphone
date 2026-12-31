#include "esphome/core/defines.h"
#ifndef USE_STATION_LANDSCAPE

#include "battery_icon.h"
#include "link_icons.h"
#include "ui.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

LV_FONT_DECLARE(font_text_24)
LV_FONT_DECLARE(font_text_28)
LV_FONT_DECLARE(font_bold_32)
LV_FONT_DECLARE(font_bold_42)
LV_FONT_DECLARE(font_bold_54)
LV_FONT_DECLARE(font_big_96)
LV_FONT_DECLARE(font_big_136)
LV_FONT_DECLARE(font_icons_34)
LV_FONT_DECLARE(font_icons_76)

namespace esphome::elternstation {

static constexpr int SIZE = 466;
static constexpr int MID = SIZE / 2;
static constexpr int STATUS_TOP = 40;

static constexpr uint32_t BLACK = 0x000000, SURFACE = 0x1D2036, TEXT = 0xF4F1E6, DIM = 0xA9ACCB, MOON = 0xFFE195,
                          INDIGO = 0x3F479F, INK = 0x17130A, ORANGE = 0xFF9A3C, RED = 0xBC2A36, WHITE = 0xFFFFFF,
                          BABY_RING = 0x5A62B8, BABY_MOON = 0x6F78D8, BABY_TEXT = 0xC3C8F5, BABY_DIM = 0x8E93C4,
                          BABY_TRACK = 0x14162A, GREEN = 0x7FD6A0, PINK = 0xF0616D;

static const char *const I_SPEAKER = "\xEF\x80\xA8", *const I_CLOSE = "\xEF\x80\x8D", *const I_MINUS = "\xEF\x81\xA8",
                         *const I_PLUS = "+", *const I_PHONE = "\xEF\x8F\x8E", *const I_WIFI = "\xEF\x87\xAB",
                         *const I_NO_MIC = "\xEF\x84\xB1";

enum Action : int {
  A_BABY = 1, A_PARENT, A_LISTEN, A_CLOSE, A_STOP, A_QUIETER, A_LOUDER,
  A_MODE, A_REACT, A_LINK, A_BRIGHT, A_OFF, A_PAIR, A_CONFIRM, A_BLE, A_VPN,
  A_SENS = 1000  // dazu die Schwelle in dB
};

static constexpr float BACKLIGHT[3] = {0.35f, 0.7f, 1.0f};
static constexpr float BACKLIGHT_OFF = 0.06f;
static constexpr uint32_t QUICK_MS = 1100;
static constexpr uint32_t REFRESH_MS = 250;

static float scale(float db) { return std::clamp((db - 20) / 80.0f, 0.0f, 1.0f); }

static std::string kurz(const char *name) {
  // "babyphone-a1b2c3" -> "a1b2c3"
  const std::string s = name;
  const size_t at = s.rfind('-');
  return at == std::string::npos ? s : s.substr(at + 1);
}

// ---------------------------------------------------------------------
//  Bausteine
// ---------------------------------------------------------------------
lv_obj_t *Ui::box_(lv_obj_t *parent, int x, int y, int w, int h, uint32_t color, int radius) {
  auto *o = lv_obj_create(parent);
  lv_obj_remove_style_all(o);
  lv_obj_set_pos(o, x, y);
  lv_obj_set_size(o, w, h);
  lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
  lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(o, radius, 0);
  lv_obj_set_scrollable(o, false);
  lv_obj_set_clickable(o, false);
  return o;
}

lv_obj_t *Ui::text_in_(lv_obj_t *parent, const lv_font_t *font, uint32_t color, const char *text) {
  auto *l = lv_label_create(parent);
  lv_obj_set_style_text_font(l, font, 0);
  lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
  lv_label_set_text(l, text);
  return l;
}

/// Zentrierte Zeile. `top` und `size` wie im Entwurf (Zeilenhoehe 1,2), `line`: Zeilenabstand bei mehreren Zeilen
lv_obj_t *Ui::label_(int top, int size, const lv_font_t *font, uint32_t color, const char *text, int line) {
  auto *l = this->text_in_(this->content_, font, color, text);
  const int height = lv_font_get_line_height(font);
  const int box = line > 0 ? line : size * 12 / 10;
  lv_obj_set_width(l, SIZE);
  lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_style_text_line_space(l, box - height, 0);
  lv_obj_set_pos(l, 0, top + (box - height) / 2);
  return l;
}

lv_obj_t *Ui::button_(int x, int y, int w, int h, uint32_t color, int action) {
  auto *b = this->box_(this->content_, x, y, w, h, color, h / 2);
  lv_obj_set_clickable(b, true);
  lv_obj_set_event_bubble(b, true);
  lv_obj_set_style_opa(b, LV_OPA_80, LV_STATE_PRESSED);
  lv_obj_set_user_data(b, (void *) (intptr_t) action);
  lv_obj_add_event_cb(b, Ui::on_click_, LV_EVENT_CLICKED, this);
  return b;
}

lv_obj_t *Ui::pill_(int x, int y, int w, int h, uint32_t bg, uint32_t fg, const char *icon, const char *text,
                    int action) {
  auto *b = this->button_(x < 0 ? (SIZE - w) / 2 : x, y, w, h, bg, action);
  lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(b, 12, 0);
  if (icon != nullptr)
    this->text_in_(b, &font_icons_34, fg, icon);
  if (text != nullptr)
    this->text_in_(b, &font_bold_32, fg, text);
  return b;
}

lv_obj_t *Ui::row_(int y, const char *name, const std::string &value, int action) {
  auto *b = this->button_(58, y, 350, 84, SURFACE, action);
  lv_obj_set_style_radius(b, 30, 0);
  auto *n = this->text_in_(b, &font_text_24, DIM, name);
  lv_obj_set_pos(n, 28, 9);
  auto *v = this->text_in_(b, &font_bold_32, TEXT, value.c_str());
  lv_obj_set_pos(v, 28, 34);
  return b;
}

/// Nur bei einer echten Aenderung neu zeichnen, das spart Strom
static void set_text(lv_obj_t *label, const std::string &text) {
  if (label != nullptr && text != lv_label_get_text(label))
    lv_label_set_text(label, text.c_str());
}
static void set_color(lv_obj_t *label, uint32_t color) {
  if (label != nullptr && !lv_color_eq(lv_obj_get_style_text_color(label, LV_PART_MAIN), lv_color_hex(color)))
    lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
}

lv_obj_t *Ui::arc_(int radius, int width, uint32_t track) {
  const int size = 2 * radius + width;
  auto *a = lv_arc_create(this->content_);
  lv_obj_remove_style_all(a);
  lv_obj_set_size(a, size, size);
  lv_obj_set_pos(a, MID - size / 2, MID - size / 2);
  lv_obj_set_clickable(a, false);
  lv_arc_set_bg_angles(a, 135, 45);
  lv_arc_set_range(a, 0, 1000);
  for (auto part : {LV_PART_MAIN, LV_PART_INDICATOR}) {
    lv_obj_set_style_arc_width(a, width, part);
    lv_obj_set_style_arc_rounded(a, true, part);
    lv_obj_set_style_arc_opa(a, LV_OPA_COVER, part);
  }
  lv_obj_set_style_arc_color(a, lv_color_hex(track), LV_PART_MAIN);
  return a;
}

void Ui::moon_(int x, int y, int size, uint32_t color, uint32_t behind, lv_obj_t *parent) {
  auto *o = this->box_(parent ? parent : this->content_, x, y, size, size, color, LV_RADIUS_CIRCLE);
  lv_obj_set_style_clip_corner(o, true, 0);
  // Der Schatten ist ein zweiter Kreis in der Farbe des Hintergrunds
  this->box_(o, size * 38 / 100, -size * 14 / 100, size * 82 / 100, size * 82 / 100, behind, LV_RADIUS_CIRCLE);
}

/// Hintergrundbild unter alles andere legen
void Ui::picture_() {
#if LV_USE_IMAGE
  auto *image = lv_image_create(this->content_);
  lv_image_set_src(image, this->background_);
  lv_obj_set_pos(image, 0, 0);
#endif
}

void Ui::ring_(int width, uint32_t track, uint32_t tick) {
  this->arc_level_ = this->arc_(221, width, track);
  this->tick_ = this->arc_(218, 20, track);
  lv_obj_set_style_arc_opa(this->tick_, LV_OPA_TRANSP, LV_PART_MAIN);
  lv_obj_set_style_arc_rounded(this->tick_, false, LV_PART_INDICATOR);
  lv_obj_set_style_arc_color(this->tick_, lv_color_hex(tick), LV_PART_INDICATOR);
}

void Ui::status_(uint32_t color) {
  this->status_color_ = color;
  // Prozent und Zeichen nebeneinander, zusammen mittig
  this->status_row_ = this->box_(this->content_, MID - 140, STATUS_TOP, 280, 32, BLACK, 0);
  lv_obj_set_style_bg_opa(this->status_row_, LV_OPA_TRANSP, 0);
  lv_obj_set_flex_flow(this->status_row_, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(this->status_row_, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(this->status_row_, 14, 0);
  this->l_status_ = this->text_in_(this->status_row_, &font_text_24, color, "");
  this->links_ = this->box_(this->status_row_, 0, 0, 0, LinkIcons::SIZE, BLACK, 0);
  lv_obj_set_style_bg_opa(this->links_, LV_OPA_TRANSP, 0);
  this->links_shown_.reset();
  this->battery_ = this->box_(this->content_, MID - 35, 24, 70, 34, BLACK, 0);
  lv_obj_set_style_bg_opa(this->battery_, LV_OPA_TRANSP, 0);
  this->battery_shown_ = -1;
}

/// Oben die Batterie, darunter Prozent und die Zeichen fuer WLAN und Bluetooth. Ohne Akku ruecken sie nach oben.
void Ui::refresh_status_() {
  auto &s = *this->station_;
  const int percent = s.port().battery();
  const bool usb = s.port().charging(), missing = s.port().battery_missing(), any = percent >= 0 || usb;
  const Links links = s.links();
  if (this->links_shown_ != links) {
    this->links_shown_ = links;
    lv_obj_clean(this->links_);
    lv_obj_set_width(this->links_, LinkIcons::width(links));
    LinkIcons::draw(this->links_, 0, 0, links, this->status_color_);
  }
  const bool low = percent >= 0 && percent <= Station::BATTERY_LOW && !usb;
  const uint32_t color = low ? ORANGE : this->status_color_;
  set_text(this->l_status_, percent < 0 ? "" : std::to_string(percent) + " %");
  lv_obj_set_flag(this->l_status_, LV_OBJ_FLAG_HIDDEN, percent < 0);
  set_color(this->l_status_, color);
  const int shown = (percent + 1) * 8 + any * 4 + usb * 2 + missing;
  if (shown == this->battery_shown_)
    return;
  this->battery_shown_ = shown;
  lv_obj_set_y(this->status_row_, STATUS_TOP + (any ? 16 : 0));
  lv_obj_clean(this->battery_);
  if (any)
    BatteryIcon::draw(this->battery_, (70 - BatteryIcon::W) / 2, 7, percent, usb, missing, color);
}

void Ui::dots_() {
  const int n = this->pages_();
  int x = MID - (n * 20 + 6) / 2;
  for (int i = 0; i < n; i++) {
    const bool on = i == this->page_;
    this->box_(this->content_, x, 423, on ? 26 : 10, 10, on ? TEXT : 0x4A4F78, 5);
    x += on ? 36 : 20;
  }
}

// ---------------------------------------------------------------------
//  Welcher Bildschirm?
// ---------------------------------------------------------------------
void Ui::begin(Station *station, lv_obj_t *screen, std::function<void(float)> brightness) {
  this->station_ = station;
  this->brightness_ = std::move(brightness);
  this->root_ = this->box_(screen, 0, 0, SIZE, SIZE, BLACK, 0);
  lv_obj_set_clickable(this->root_, true);
  for (auto code : {LV_EVENT_PRESSED, LV_EVENT_PRESSING, LV_EVENT_RELEASED, LV_EVENT_PRESS_LOST})
    lv_obj_add_event_cb(this->root_, Ui::on_event_, code, this);
}

View Ui::page_view_() const {
  static const View BABY[] = {View::BABY, View::SENSITIVITY, View::DEVICE, View::DISPLAY, View::AWAY};
  static const View PARENT[] = {View::HOME,    View::VOLUME, View::SENSITIVITY,
                                View::HISTORY, View::DEVICE, View::DISPLAY, View::AWAY};
  const int page = std::min<int>(this->page_, this->pages_() - 1);
  return this->baby_() ? BABY[page] : PARENT[page];
}

View Ui::wanted_(uint32_t now) {
  auto &s = *this->station_;
  const Mode mode = s.settings().mode;
  if (mode == Mode::PARENT) {
    const Alarm alarm = s.alarm();
    if (alarm != Alarm::NONE) {
      // Eine Meldung weckt das Display und gewinnt gegen alles andere
      this->asleep_ = false;
      this->last_touch_ = now;
      this->quick_volume_ = false;
      return alarm == Alarm::SOUND ? View::ALARM : View::LOST;
    }
  }
  if (this->asleep_)
    return View::ASLEEP;
  if (this->choosing_ || mode == Mode::NONE)
    return View::CHOOSE;
  if (mode == Mode::BABY)
    return s.port().baby_claimed() ? this->page_view_() : View::SETUP;
  const auto pairing = s.radio().pairing();
  if (!s.has_target() || (pairing != BabyRadio::Pairing::IDLE && pairing != BabyRadio::Pairing::DONE))
    return View::PAIR;
  if (this->quick_volume_)
    return View::VOLUME;
  return s.is_listening() ? View::LISTEN : this->page_view_();
}

void Ui::show_brightness_() {
  float level = BACKLIGHT[this->station_->settings().brightness % 3];
  if (this->view_ == View::ASLEEP)
    level = BACKLIGHT_OFF;
  if (this->view_ == View::ALARM || this->view_ == View::LOST)
    level = 1.0f;
  this->brightness_(level);
}

void Ui::wake() {
  this->last_touch_ = this->now_;
  this->asleep_ = false;
}

void Ui::open_page(uint8_t page) {
  this->page_ = page;
  this->dirty_ = true;
}

void Ui::loop(uint32_t now) {
  this->now_ = now;
  if (this->last_touch_ == 0)
    this->last_touch_ = std::max<uint32_t>(now, 1);
  if (this->quick_volume_ && !this->pressed_ && now - this->quick_until_ < 0x80000000u) {
    this->quick_volume_ = false;
    this->station_->set_volume(this->station_->settings().volume, true);
  }
  if (!this->asleep_ && !this->pressed_ && now - this->last_touch_ > this->station_->off_after_ms()) {
    this->asleep_ = !this->station_->always_on();
    this->station_->end_search();
    this->last_touch_ = now;
    this->page_ = 0;
    this->choosing_ = false;
  }

  if (this->covered_ && !this->pressed_) {
    while (lv_obj_get_child_count(this->root_) > 1)
      lv_obj_delete(lv_obj_get_child(this->root_, 0));
    this->covered_ = false;
  }

  const View view = this->wanted_(now);
  if (view != this->view_ || this->dirty_) {
    // Waehrend der Finger zieht, darf ihm nichts unter der Hand weggebaut werden
    if (this->pressed_ && this->drag_kind_ == Drag::PAGE && view == this->view_)
      return;
    this->view_ = view;
    this->dirty_ = false;
    this->build_();
    this->show_brightness_();
    this->refresh_(now);
  } else if (now - this->last_refresh_ >= REFRESH_MS) {
    this->refresh_(now);
  }
}

// ---------------------------------------------------------------------
//  Aufbau
// ---------------------------------------------------------------------
void Ui::build_() {
  auto &s = *this->station_;
  if (this->content_ != nullptr)
    lv_anim_delete(this->content_, nullptr);
  // Liegt der Finger noch auf, bleibt das Alte verdeckt liegen: Ein geloeschter Knopf wuerde die Geste abbrechen
  if (this->pressed_) {
    this->covered_ = true;
  } else {
    lv_obj_clean(this->root_);
    this->covered_ = false;
  }
  this->arc_level_ = this->tick_ = this->l_title_ = this->l_db_ = this->l_sub_ = this->l_status_ = this->battery_ = this->status_row_ = this->links_ = nullptr;
  std::fill(std::begin(this->bars_), std::end(this->bars_), nullptr);
  this->signature_.clear();

  this->content_ = this->box_(this->root_, 0, 0, SIZE, SIZE, BLACK, 0);
  lv_obj_set_event_bubble(this->content_, true);
  const Settings &set = s.settings();

  const bool picture = this->background_ != nullptr;
  switch (this->view_) {
    case View::CHOOSE: {
      auto *a = this->button_(0, 0, SIZE, 230, INDIGO, A_BABY);
      auto *b = this->button_(0, 236, SIZE, 230, MOON, A_PARENT);
      lv_obj_set_style_radius(a, 0, 0);
      lv_obj_set_style_radius(b, 0, 0);
      this->moon_(196, 46, 74, MOON, INDIGO);
      auto *icon = this->text_in_(this->content_, &font_icons_76, INK, I_SPEAKER);
      lv_obj_align(icon, LV_ALIGN_TOP_MID, 0, 344);
      this->label_(126, 42, &font_bold_42, WHITE, "Babyphone");
      this->label_(176, 24, &font_text_24, WHITE, set.mode == Mode::BABY ? "läuft gerade" : "steht beim Kind");
      this->label_(258, 42, &font_bold_42, INK, "Elternstation");
      this->label_(308, 24, &font_text_24, INK, set.mode == Mode::PARENT ? "läuft gerade" : "steht bei dir");
      break;
    }
    case View::SETUP: {
      auto *icon = this->text_in_(this->content_, &font_icons_76, MOON, I_PHONE);
      lv_obj_align(icon, LV_ALIGN_TOP_MID, 0, 60);
      this->label_(158, 42, &font_bold_42, TEXT, "Öffne die\nBabyphone-App", 46);
      this->label_(262, 28, &font_text_24, DIM, "Fragt sie danach, drücke\nhier die Taste BOOT.", 31);
      this->label_(334, 24, &font_text_24, MOON, s.port().own_name().c_str());
      this->pill_(-1, 372, 150, 58, SURFACE, TEXT, nullptr, "Zurück", A_MODE);
      break;
    }
    case View::PAIR: {
      using P = BabyRadio::Pairing;
      const P p = s.radio().pairing();
      this->moon_(196, 46, 74, MOON, BLACK);
      if (p == P::FOUND) {
        this->label_(140, 42, &font_bold_42, TEXT, "Gefunden");
        this->label_(196, 28, &font_text_28, DIM, ("Babyphone " + kurz(s.radio().found_name().c_str())).c_str());
        this->pill_(-1, 256, 230, 80, MOON, INK, nullptr, "Verbinden", A_CONFIRM);
        this->pill_(-1, 352, 216, 62, SURFACE, TEXT, nullptr, "Abbrechen", A_CLOSE);
      } else if (p == P::DENIED || p == P::FAILED) {
        this->label_(136, 42, &font_bold_42, TEXT, p == P::DENIED ? "Bitte neu\neinstecken" : "Das hat nicht\ngeklappt", 46);
        this->label_(240, 24, &font_text_24, DIM,
                     p == P::DENIED ? "Babyphone neu einstecken,\ndann dort kurz OK drücken."
                                    : "Näher zusammenhalten und am\nBabyphone kurz OK drücken.", 31);
        this->pill_(-1, 324, 250, 76, MOON, INK, nullptr, "Noch einmal", A_PAIR);
      } else {
        this->label_(136, 42, &font_bold_42, TEXT, p == P::CONNECTING ? "Verbinde"
                                                          : p == P::BUTTON   ? "Drücke OK\nam Babyphone"
                                                                             : "Stecke das\nBabyphone ein", 46);
        this->label_(240, 24, &font_text_24, DIM,
                     p == P::CONNECTING ? "Am Babyphone kurz\nOK drücken."
                     : p == P::BUTTON   ? "Einmal kurz, dann geht es\nvon selbst weiter."
                                        : "neben diesem Display und\ndrücke dort kurz OK.", 31);
        this->pill_(-1, 336, 180, 62, SURFACE, TEXT, nullptr, "Zurück", s.has_target() ? A_CLOSE : A_MODE);
      }
      break;
    }
    case View::HOME:
      if (picture)
        this->picture_();
      this->ring_(14, SURFACE, TEXT);
      this->status_(picture ? TEXT : DIM);
      if (!picture)
        this->moon_(190, 100, 86, MOON, BLACK);
      this->l_title_ = this->label_(204, 54, &font_bold_54, TEXT, "");
      this->l_db_ = this->label_(272, 28, &font_text_28, picture ? TEXT : DIM, "");
      this->pill_(-1, 326, 226, 72, MOON, INK, I_SPEAKER, "Mithören", A_LISTEN);
      break;
    case View::BABY:
      if (picture)
        this->picture_();
      this->ring_(10, BABY_TRACK, 0x8E97F2);
      this->status_(picture ? TEXT : BABY_DIM);
      if (!picture)
        this->moon_(178, 100, 110, BABY_MOON, BLACK);
      this->l_title_ = this->label_(222, 54, &font_bold_54, picture ? TEXT : BABY_TEXT, "");
      this->l_sub_ = this->label_(292, 28, &font_text_28, picture ? TEXT : BABY_DIM, "");
      this->l_db_ = this->label_(344, 24, &font_text_24, picture ? TEXT : BABY_DIM, "");
      break;
    case View::VOLUME: {
      const int v = set.volume;
      auto *a = this->arc_(209, 26, SURFACE);
      this->arc_level_ = a;
      lv_obj_set_style_arc_color(a, lv_color_hex(MOON), LV_PART_INDICATOR);
      lv_obj_set_style_bg_color(a, lv_color_hex(WHITE), LV_PART_KNOB);
      lv_obj_set_style_bg_opa(a, LV_OPA_COVER, LV_PART_KNOB);
      lv_obj_set_style_radius(a, LV_RADIUS_CIRCLE, LV_PART_KNOB);
      lv_obj_set_style_pad_all(a, 8, LV_PART_KNOB);
      lv_arc_set_value(a, v * 10);
      auto *icon = this->text_in_(this->content_, &font_icons_34, MOON, I_SPEAKER);
      lv_obj_align(icon, LV_ALIGN_TOP_MID, 0, 78);
      this->l_title_ = this->label_(114, 96, &font_big_96, TEXT, "");
      this->l_sub_ = this->label_(232, 28, &font_text_28, DIM, "");
      this->pill_(131, 292, 88, 88, SURFACE, TEXT, I_MINUS, nullptr, A_QUIETER);
      this->pill_(247, 292, 88, 88, SURFACE, TEXT, I_PLUS, nullptr, A_LOUDER);
      break;
    }
    case View::SENSITIVITY: {
      this->label_(50, 32, &font_bold_32, TEXT, "Empfindlichkeit");
      static const struct { int db; const char *hint; } STEPS[] = {
          {50, "Meldet schon leises Brabbeln"}, {60, "Meldet Quengeln und Weinen"}, {70, "Meldet nur lautes Weinen"},
          {80, "Meldet nur sehr lautes Schreien"}, {90, "Achtung: meldet fast nie"}, {100, "Achtung: meldet fast nie"}};
      const float now = s.threshold();
      std::string hint = "Eingestellt: ab " + std::to_string((int) std::lround(now)) + " dB";
      for (int i = 0; i < 6; i++) {
        const auto &step = STEPS[i];
        const bool on = std::fabs(now - step.db) < 0.5f;
        if (on)
          hint = step.hint;
        auto *b = this->button_(58 + i % 2 * 180, 104 + i / 2 * 84, 170, 76, on ? MOON : SURFACE, A_SENS + step.db);
        lv_obj_center(this->text_in_(b, &font_bold_32, on ? INK : TEXT, (std::to_string(step.db) + " dB").c_str()));
      }
      if (!this->baby_() && s.link() != Link::CONNECTED)
        hint = "Ändern geht nur mit Verbindung";
      this->label_(362, 24, &font_text_24, DIM, hint.c_str());
      break;
    }
    case View::HISTORY: {
      this->label_(50, 32, &font_bold_32, TEXT, "Verlauf");
      int y = 104;
      size_t n = 0;
      for (const auto &row : s.history()) {
        if (++n > 4)
          break;
        static const uint32_t COLORS[] = {ORANGE, GREEN, PINK, PINK, PINK, GREEN};
        static const char *const NAMES[] = {"Geräusch", "Verbunden", "Getrennt", "Mikrofon aus", "Nicht gefunden", "Verbunden"};
        auto *t = this->text_in_(this->content_, &font_text_28, DIM, s.when(row.at_ms, this->now_).c_str());
        lv_obj_set_pos(t, 62, y + 14);
        this->box_(this->content_, 158, y + 26, 14, 14, COLORS[row.kind], 7);
        std::string text = NAMES[row.kind];
        if (row.kind == HistoryRow::SOUND)
          text += ", " + std::to_string((int) std::lround(row.db)) + " dB";
        auto *l = this->text_in_(this->content_, &font_text_28, TEXT, text.c_str());
        lv_obj_set_pos(l, 188, y + 14);
        this->box_(this->content_, 62, y + 64, 342, 2, SURFACE, 0);
        y += 66;
      }
      if (n == 0)
        this->label_(210, 28, &font_text_28, DIM, "Noch keine Meldungen");
      break;
    }
    case View::DEVICE: {
      static const char *const REACT[] = {"Signalton", "Ton direkt hören", "Nur Licht"};
      static const char *const LINK[] = {"Automatisch", "Nur WLAN", "Strom sparen"};
      this->label_(46, 32, &font_bold_32, TEXT, "Gerät");
      if (this->baby_()) {
        this->row_(96, "Modus wechseln", "Babyphone", A_MODE);
        this->row_(188, "Bluetooth-Verbindung", s.port().baby_bluetooth() ? "An" : "Aus", A_BLE);
        const std::string ssid = s.port().ssid();
        this->label_(296, 24, &font_text_24, DIM, ssid.empty() ? "Kein WLAN" : ("WLAN " + ssid).c_str());
        this->label_(330, 24, &font_text_24, DIM, s.port().own_name().c_str());
      } else {
        this->row_(90, "Bei Geräusch", REACT[(int) set.react], A_REACT);
        this->row_(180, "Verbindung", LINK[(int) set.link % 3], A_LINK);
        this->pill_(58, 276, 171, 68, SURFACE, TEXT, nullptr, "Modus", A_MODE);
        this->pill_(237, 276, 171, 68, SURFACE, TEXT, nullptr, "Koppeln", A_PAIR);
        this->l_sub_ = this->label_(364, 24, &font_text_24, DIM, "");
      }
      break;
    }
    case View::DISPLAY: {
      static const char *const BRIGHT[] = {"Dunkel", "Mittel", "Hell"};
      this->label_(50, 32, &font_bold_32, TEXT, "Display");
      this->row_(122, "Helligkeit", BRIGHT[set.brightness % 3], A_BRIGHT);
      this->row_(218, s.always_on() ? "Display" : "Display aus nach", s.off_after_name(), A_OFF);
      this->label_(322, 24, &font_text_24, DIM, s.always_on() ? "Braucht mehr Strom\nvom Akku." : "Tippen schaltet es\nwieder ein.", 31);
      break;
    }
    case View::AWAY: {
      const Vpn vpn = s.port().vpn();
      this->label_(50, 32, &font_bold_32, TEXT, "Von unterwegs");
      if (vpn == Vpn::EMPTY) {
        this->label_(140, 28, &font_text_28, TEXT, "WireGuard ist noch\nnicht eingerichtet.", 36);
        this->label_(232, 24, &font_text_24, DIM,
                     this->baby_() ? "Trag den Zugang in der\nBabyphone-App oder in\nHome Assistant ein."
                                   : "Trag den Zugang in\nHome Assistant ein.", 31);
        break;
      }
      this->row_(122, "WireGuard", vpn == Vpn::OFF ? "Aus" : "An", A_VPN);
      this->label_(232, 24, &font_text_24, DIM,
                   vpn == Vpn::OFF  ? "Schalte es unterwegs ein,\nsonst findet Home Assistant\ndieses Gerät nicht."
                   : vpn == Vpn::UP ? "Mit zu Hause verbunden."
                   : vpn == Vpn::HOME ? "Pausiert, du bist\nim Heimnetz."
                                    : "Tunnel nicht verbunden.\nZu Hause ist das normal.", 31);
      break;
    }
    case View::ALARM:
      lv_obj_set_style_bg_color(this->content_, lv_color_hex(ORANGE), 0);
      this->label_(76, 54, &font_bold_54, INK, "Geräusch");
      {
        auto *row = this->box_(this->content_, 63, 140, 340, 160, ORANGE, 0);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(row, 10, 0);
        this->l_db_ = this->text_in_(row, &font_big_136, INK, "");
        auto *unit = this->text_in_(row, &font_bold_42, INK, "dB");
        lv_obj_set_style_pad_bottom(unit, 18, 0);
      }
      this->pill_(75, 302, 224, 80, INK, MOON, I_SPEAKER, "Mithören", A_LISTEN);
      {
        auto *x = this->pill_(311, 302, 80, 80, ORANGE, INK, I_CLOSE, nullptr, A_CLOSE);
        lv_obj_set_style_border_width(x, 4, 0);
        lv_obj_set_style_border_color(x, lv_color_hex(INK), 0);
      }
      {
        const std::string clock = s.clock(s.alarm_at());
        this->label_(396, 24, &font_text_24, INK, clock.empty() ? "" : (clock + " Uhr").c_str());
      }
      break;
    case View::LISTEN: {
      this->ring_(14, SURFACE, TEXT);
      auto *row = this->box_(this->content_, 83, 112, 300, 110, BLACK, 0);
      lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
      lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
      lv_obj_set_style_pad_column(row, 13, 0);
      for (auto &bar : this->bars_)
        bar = this->box_(row, 0, 0, 13, 14, MOON, 6);
      this->status_(DIM);
      this->l_title_ = this->label_(230, 42, &font_bold_42, TEXT, "");
      this->l_sub_ = this->label_(284, 24, &font_text_24, DIM, "");
      this->pill_(-1, 326, 200, 72, SURFACE, TEXT, nullptr, "Beenden", A_STOP);
      break;
    }
    case View::LOST: {
      lv_obj_set_style_bg_color(this->content_, lv_color_hex(RED), 0);
      const bool mic = s.alarm() == Alarm::MIC;
      auto *icon = this->text_in_(this->content_, &font_icons_76, WHITE, mic ? I_NO_MIC : I_WIFI);
      lv_obj_align(icon, LV_ALIGN_TOP_MID, 0, 56);
      if (!mic) {
        static const lv_point_precise_t LINE[] = {{0, 0}, {84, 84}};
        for (int pass = 0; pass < 2; pass++) {
          auto *l = lv_line_create(this->content_);
          lv_line_set_points(l, LINE, 2);
          lv_obj_set_pos(l, 191, 56);
          lv_obj_set_style_line_width(l, pass == 0 ? 20 : 8, 0);
          lv_obj_set_style_line_color(l, lv_color_hex(pass == 0 ? RED : WHITE), 0);
          lv_obj_set_style_line_rounded(l, true, 0);
        }
      }
      this->label_(156, 42, &font_bold_42, WHITE, mic ? "Mikrofon\nausgefallen" : s.never_connected() ? "Kein\nBabyphone" : "Keine\nVerbindung", 46);
      this->l_sub_ = this->label_(262, 28, &font_text_28, WHITE, "");
      this->pill_(-1, 322, 220, 76, WHITE, 0xA3202B, nullptr, "Verstanden", A_CLOSE);
      break;
    }
    case View::ASLEEP:
      this->box_(this->content_, MID - 5, 416, 10, 10, BABY_RING, 5);
      break;
  }
  if (this->view_ == this->page_view_() && !this->quick_volume_ && this->view_ != View::ASLEEP)
    this->dots_();

  if (this->slide_from_ != 0) {
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, this->content_);
    lv_anim_set_values(&a, this->slide_from_, 0);
    lv_anim_set_duration(&a, 220);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&a, [](void *o, int32_t x) { lv_obj_set_x((lv_obj_t *) o, x); });
    lv_obj_set_x(this->content_, this->slide_from_);
    lv_anim_start(&a);
    this->slide_from_ = 0;
  }
}

void Ui::refresh_(uint32_t now) {
  this->last_refresh_ = now;
  auto &s = *this->station_;
  const Settings &set = s.settings();
  if (this->view_ == View::ASLEEP)
    return;

  const bool known = this->baby_() || s.link() == Link::CONNECTED;
  const float level = known ? s.level() : 0;  // ein alter Pegel saehe aus wie ein ruhiges Zimmer
  const bool loud = known && (s.sound_now() || level >= s.threshold());
  const std::string db = std::to_string((int) std::lround(level));

  if (this->tick_ != nullptr) {
    const int value = std::lround(scale(level) * 1000);
    if (std::abs(value - lv_arc_get_value(this->arc_level_)) >= 8)
      lv_arc_set_value(this->arc_level_, value);
    const uint32_t color = loud ? ORANGE : this->view_ == View::BABY ? BABY_RING : MOON;
    if (!lv_color_eq(lv_obj_get_style_arc_color(this->arc_level_, LV_PART_INDICATOR), lv_color_hex(color)))
      lv_obj_set_style_arc_color(this->arc_level_, lv_color_hex(color), LV_PART_INDICATOR);
    const int at = 135 + std::lround(scale(s.threshold()) * 270);
    if ((int) lv_arc_get_angle_start(this->tick_) != (at - 1) % 360)
      lv_arc_set_angles(this->tick_, (at - 1) % 360, (at + 1) % 360);
  }

  if (this->l_status_ != nullptr)
    this->refresh_status_();

  switch (this->view_) {
    case View::HOME: {
      const Link link = s.link();
      const bool on = link == Link::CONNECTED;
      set_text(this->l_title_, !on ? "Suche ..." : !s.mic_ok() ? "Kein Mikrofon" : loud ? "Geräusch" : "Alles ruhig");
      set_text(this->l_db_, on ? db + (s.baby_wifi_trouble() != nullptr ? " dB  ·  Babyphone ohne WLAN" : " dB") : link == Link::LOST ? s.never_connected() ? "Kein Babyphone in der Nähe" : "Babyphone nicht erreichbar" : "Babyphone");
      break;
    }
    case View::BABY: {
      const int n = s.port().baby_listeners(), peers = s.links().peers;
      set_text(this->l_title_, !s.mic_ok() ? "Kein Mikrofon" : s.sound_now() ? "Gemeldet" : "Hört zu");
      set_text(this->l_sub_, n == 0 ? (peers == 0 ? "Keine App verbunden" : peers == 1 ? "1 Gerät verbunden" : std::to_string(peers) + " Geräte verbunden") : n == 1 ? "1 Gerät hört mit" : std::to_string(n) + " Geräte hören mit");
      set_text(this->l_db_, db + " dB");
      break;
    }
    case View::VOLUME:
      set_text(this->l_title_, set.volume == 0 ? "Aus" : std::to_string(set.volume) + " %");
      set_text(this->l_sub_, set.volume == 0 ? "Bei Geräusch nur Licht" : "Lautstärke");
      set_color(this->l_sub_, set.volume == 0 ? ORANGE : DIM);
      if (lv_arc_get_value(this->arc_level_) != set.volume * 10)
        lv_arc_set_value(this->arc_level_, set.volume * 10);
      break;
    case View::ALARM:
      set_text(this->l_db_, std::to_string((int) std::lround(s.sound_now() ? level : s.alarm_db())));
      break;
    case View::LISTEN: {
      const bool on = s.link() == Link::CONNECTED;
      set_text(this->l_title_, !on ? "Suche ..." : set.volume > 0 && !s.is_hearing() ? "Warte auf Ton" : "Du hörst mit");
      set_text(this->l_sub_, set.volume == 0 ? "Lautstärke Aus" : "Lautstärke " + std::to_string(set.volume) + " %");
      static const uint8_t SHAPE[] = {40, 66, 92, 58, 106, 74, 96, 52, 36};
      for (int i = 0; i < 9; i++) {
        const int wobble = 70 + (int) ((now / REFRESH_MS * (37 + i * 11) + i * 29) % 31);
        const int h = on && s.is_hearing() ? std::max(12, (int) (SHAPE[i] * std::min(1.0f, 0.15f + scale(level) * 1.3f) * wobble / 100)) : 12;
        lv_obj_set_height(this->bars_[i], h);
      }
      break;
    }
    case View::LOST: {
      const uint32_t minutes = (now - s.alarm_at()) / 60000;
      set_text(this->l_sub_, s.alarm() == Alarm::MIC ? "Babyphone neu einstecken"
                             : s.never_connected()   ? "in der Nähe. Ist es an?"
                             : minutes < 1           ? "gerade abgerissen"
                             : minutes == 1          ? "seit 1 Minute"
                                                     : "seit " + std::to_string(minutes) + " Minuten");
      break;
    }
    case View::DEVICE:
      if (this->l_sub_ != nullptr)
        set_text(this->l_sub_, s.link() != Link::CONNECTED ? "Gerade nicht verbunden"
                               : s.baby_wifi_trouble() != nullptr ? "WLAN: " + std::string(s.baby_wifi_trouble())
                               : s.via_bluetooth()         ? "Gerade über Bluetooth"
                                                           : "Gerade über WLAN");
      break;
    default:
      break;
  }

  // Was den Aufbau aendert, nicht nur einen Text
  std::string signature;
  if (this->view_ == View::PAIR)
    signature = std::to_string((int) s.radio().pairing()) + s.radio().found_name();
  if (this->view_ == View::HISTORY && !s.history().empty())
    signature = std::to_string(s.history().front().at_ms) + s.when(s.history().front().at_ms, now);
  if (this->view_ == View::SENSITIVITY)
    signature = std::to_string((int) std::lround(s.threshold()));
  if (this->view_ == View::DEVICE && this->baby_())
    signature = s.port().ssid() + (s.port().baby_bluetooth() ? "1" : "0");
  if (this->view_ == View::AWAY)
    signature = std::to_string((int) s.port().vpn());
  if (this->view_ == View::LOST)
    signature = std::to_string((int) s.alarm());
  if (!this->signature_.empty() && signature != this->signature_)
    this->dirty_ = true;
  this->signature_ = signature.empty() ? " " : signature;
}

// ---------------------------------------------------------------------
//  Finger
// ---------------------------------------------------------------------
void Ui::on_event_(lv_event_t *e) {
  auto *self = static_cast<Ui *>(lv_event_get_user_data(e));
  switch (lv_event_get_code(e)) {
    case LV_EVENT_PRESSED:
      self->press_();
      break;
    case LV_EVENT_PRESSING:
      self->drag_();
      break;
    default:
      self->release_();
      break;
  }
}

void Ui::on_click_(lv_event_t *e) {
  auto *self = static_cast<Ui *>(lv_event_get_user_data(e));
  auto *button = static_cast<lv_obj_t *>(lv_event_get_current_target(e));
  // Der erste Tipp weckt nur. Und wer gewischt hat, wollte nicht druecken.
  if (!self->waking_ && !self->moved_)
    self->click_((int) (intptr_t) lv_obj_get_user_data(button));
}

bool Ui::can_volume_() const {
  if (this->baby_())
    return false;
  return this->view_ == View::LISTEN || this->view_ == View::HOME || this->view_ == View::VOLUME;
}

void Ui::press_() {
  lv_indev_get_point(lv_indev_active(), &this->start_);
  this->last_touch_ = this->now_;
  this->pressed_ = true;
  this->moved_ = false;
  this->drag_kind_ = Drag::NONE;
  this->volume_at_start_ = this->station_->settings().volume;
  this->waking_ = this->asleep_;
  this->asleep_ = false;
}

void Ui::drag_() {
  if (!this->pressed_ || this->waking_)
    return;
  lv_point_t p;
  lv_indev_get_point(lv_indev_active(), &p);
  this->last_touch_ = this->now_;
  const int mx = p.x - this->start_.x, my = p.y - this->start_.y;
  if (this->drag_kind_ == Drag::NONE) {
    if (mx * mx + my * my < 12 * 12)
      return;
    this->moved_ = true;
    const int sx = this->start_.x - MID, sy = this->start_.y - MID;
    const bool rim = sx * sx + sy * sy > 170 * 170;
    const bool around = std::abs(mx * sy - my * sx) > std::abs(mx * sx + my * sy);
    if (this->view_ == View::VOLUME && !this->quick_volume_ && rim && around) {
      this->drag_kind_ = Drag::RING;
    } else if (std::abs(mx) > std::abs(my)) {
      this->drag_kind_ = this->view_ == this->page_view_() ? Drag::PAGE : Drag::IGNORE;
    } else {
      this->drag_kind_ = this->can_volume_() ? Drag::VERTICAL : Drag::IGNORE;
    }
  }
  auto set_volume = [this](float v) {
    this->station_->set_volume((int) std::lround(std::clamp(v, 0.0f, 100.0f) / 5) * 5, false);
    this->refresh_(this->now_);
  };
  switch (this->drag_kind_) {
    case Drag::PAGE:
      lv_obj_set_x(this->content_, mx * 8 / 10);
      break;
    case Drag::VERTICAL:
      if (this->view_ != View::VOLUME)
        this->quick_volume_ = true;
      set_volume(this->volume_at_start_ - my / 2.4f);
      break;
    case Drag::RING: {
      float a = std::fmod(std::atan2((float) (p.y - MID), (float) (p.x - MID)) * 57.29578f - 135 + 720, 360.0f);
      if (a > 270)
        a = a > 315 ? 0 : 270;
      set_volume(a / 2.7f);
      break;
    }
    default:
      break;
  }
}

void Ui::release_() {
  if (!this->pressed_)
    return;
  this->pressed_ = false;
  this->last_touch_ = this->now_;
  if (this->drag_kind_ == Drag::PAGE) {
    const int dx = lv_obj_get_x(this->content_);
    this->go_(std::abs(dx) > 45 ? (dx < 0 ? 1 : -1) : 0);
  } else if (this->drag_kind_ == Drag::VERTICAL && this->quick_volume_) {
    this->quick_until_ = this->now_ + QUICK_MS;
  } else if (this->drag_kind_ == Drag::VERTICAL || this->drag_kind_ == Drag::RING) {
    this->station_->set_volume(this->station_->settings().volume, true);
  }
}

void Ui::go_(int step) {
  const int page = std::clamp<int>(this->page_ + step, 0, this->pages_() - 1);
  this->slide_from_ = page == this->page_ ? lv_obj_get_x(this->content_) : step * 260;
  this->page_ = page;
  this->dirty_ = true;
}

void Ui::click_(int action) {
  auto &s = *this->station_;
  if (action > A_SENS)
    s.set_threshold(action - A_SENS);
  switch (action) {
    case A_BABY:
    case A_PARENT:
      this->choosing_ = false;
      this->page_ = 0;
      s.choose_mode(action == A_BABY ? Mode::BABY : Mode::PARENT);
      break;
    case A_LISTEN:
      s.listen(true);
      break;
    case A_STOP:
      s.listen(false);
      this->page_ = 0;
      break;
    case A_CLOSE:
      if (this->view_ == View::PAIR) {
        s.radio().stop_pairing();
      } else {
        s.dismiss();
        this->page_ = 0;
      }
      break;
    case A_QUIETER:
    case A_LOUDER:
      s.set_volume(std::clamp((int) s.settings().volume + (action == A_LOUDER ? 5 : -5), 0, 100), true);
      this->refresh_(this->now_);
      return;
    case A_MODE:
      this->choosing_ = true;
      break;
    case A_REACT:
      s.next_react();
      break;
    case A_LINK:
      s.next_link();
      break;
    case A_BLE:
      s.port().set_baby_bluetooth(!s.port().baby_bluetooth());
      break;
    case A_VPN:
      s.port().set_vpn(s.port().vpn() == Vpn::OFF);
      break;
    case A_BRIGHT:
      s.next_brightness();
      break;
    case A_OFF:
      s.next_off_after();
      break;
    case A_PAIR:
      s.radio().start_pairing();
      break;
    case A_CONFIRM:
      s.radio().confirm_pairing();
      break;
    default:
      return;
  }
  this->dirty_ = true;
}

}  // namespace esphome::elternstation

#endif
