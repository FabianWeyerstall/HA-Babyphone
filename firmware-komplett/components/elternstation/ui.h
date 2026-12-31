#pragma once
// Oberflaeche fuer das runde Display (466 x 466), direkt mit LVGL gezeichnet.
// Kein ESPHome darin: simulator/display_test.sh zeichnet dieselben Bildschirme am Rechner.

#include "station.h"

#include <lvgl.h>

#include <functional>
#include <optional>

namespace esphome::elternstation {

enum class View : uint8_t { CHOOSE, SETUP, PAIR, HOME, VOLUME, SENSITIVITY, HISTORY, DEVICE, DISPLAY, AWAY, ALARM, LISTEN, LOST, BABY, ASLEEP };

class Ui {
 public:
  /// `brightness`: 0 bis 1. Beim Aus bleibt ein kleiner Punkt sichtbar, damit man sieht, dass das Geraet wacht.
  void begin(Station *station, lv_obj_t *screen, std::function<void(float)> brightness);
  void loop(uint32_t now);
  /// Tasten am Gehaeuse: wecken wie ein Tippen
  void wake();
  View view() const { return this->view_; }
  /// Hintergrund der Startseite, schon abgedunkelt (background.h). nullptr: schwarz mit Mond
  void set_background(const lv_image_dsc_t *image) {
    this->background_ = image;
    this->dirty_ = true;
  }
  /// Das zuletzt gesetzte Bild ist zu sehen, das davor braucht niemand mehr
  bool background_settled() const { return !this->dirty_ && !this->covered_; }
  /// Nur fuer Bilder und Pruefungen am Rechner
  void open_page(uint8_t page);

 protected:
  static void on_event_(lv_event_t *e);
  static void on_click_(lv_event_t *e);
  void press_();
  void drag_();
  void release_();
  void click_(int action);

  View wanted_(uint32_t now);
  void build_();
  void refresh_(uint32_t now);
  void go_(int step);
  uint8_t pages_() const { return (this->baby_() ? 4 : 6) + (this->station_->port().vpn() != Vpn::NONE); }
  View page_view_() const;
  bool baby_() const { return this->station_->settings().mode == Mode::BABY; }
  bool can_volume_() const;
  void show_brightness_();

  lv_obj_t *label_(int top, int size, const lv_font_t *font, uint32_t color, const char *text, int line = 0);
  lv_obj_t *box_(lv_obj_t *parent, int x, int y, int w, int h, uint32_t color, int radius);
  lv_obj_t *arc_(int radius, int width, uint32_t track);
  lv_obj_t *button_(int x, int y, int w, int h, uint32_t color, int action);
  lv_obj_t *pill_(int x, int y, int w, int h, uint32_t bg, uint32_t fg, const char *icon, const char *text, int action);
  lv_obj_t *text_in_(lv_obj_t *parent, const lv_font_t *font, uint32_t color, const char *text);
  lv_obj_t *row_(int y, const char *name, const std::string &value, int action);
  void moon_(int x, int y, int size, uint32_t color, uint32_t behind, lv_obj_t *parent = nullptr);
  void ring_(int width, uint32_t track, uint32_t tick);
  void status_(uint32_t color);
  void refresh_status_();
  void dots_();

  Station *station_{nullptr};
  std::function<void(float)> brightness_;
  const lv_image_dsc_t *background_{nullptr};
  void picture_();
  lv_obj_t *root_{nullptr};
  lv_obj_t *content_{nullptr};
  View view_{View::ASLEEP};
  uint8_t page_{0};
  bool dirty_{true};
  bool choosing_{false};   // Modus soll gewechselt werden
  bool asleep_{false};
  bool quick_volume_{false};
  uint32_t quick_until_{0};
  uint32_t last_touch_{0};
  uint32_t last_refresh_{0};
  uint32_t now_{0};

  // Finger
  enum class Drag : uint8_t { NONE, IGNORE, PAGE, VERTICAL, RING };
  lv_point_t start_{};
  Drag drag_kind_{Drag::NONE};
  bool pressed_{false};
  bool waking_{false};
  bool moved_{false};
  bool covered_{false};
  int volume_at_start_{0};
  int slide_from_{0};

  // Was sich ohne Neuzeichnen des ganzen Bildschirms aendert
  lv_obj_t *arc_level_{nullptr};
  lv_obj_t *tick_{nullptr};
  lv_obj_t *l_title_{nullptr};
  lv_obj_t *l_db_{nullptr};
  lv_obj_t *l_sub_{nullptr};
  lv_obj_t *l_status_{nullptr}, *status_row_{nullptr}, *links_{nullptr};
  std::optional<Links> links_shown_;
  lv_obj_t *battery_{nullptr};
  int battery_shown_{0};
  lv_obj_t *bars_[9]{};
  uint32_t status_color_{0};
  std::string signature_;
};

}  // namespace esphome::elternstation
