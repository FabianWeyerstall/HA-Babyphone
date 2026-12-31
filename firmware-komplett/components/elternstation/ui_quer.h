#pragma once
// Oberflaeche fuer ein breites Display mit zwei Tasten (320 x 170, z. B. LilyGO T-Display S3).
// Rechts steht neben jeder Taste, was sie gerade tut: oben meist "Weiter", unten die Einstellung der Seite.
// Kein ESPHome darin: simulator/display_test.sh zeichnet dieselben Bildschirme am Rechner.

#include "station.h"

#include <lvgl.h>

#include <functional>
#include <string>
#include <vector>

namespace esphome::elternstation {

class UiQuer {
 public:
  enum class Page : uint8_t {
    HOME, RANGE, SENSITIVITY, HISTORY, LINK, BRIGHTNESS, OFF_AFTER, PAIRING, MODE,  // Elternstation
    TONE,                                                                           // Elternstation mit Summer
    BABY, BLUETOOTH,                                                                // Babyphone
    WIREGUARD,                                                                      // beide, nur mit WireGuard
    POWER,                                                                          // beide, nur wenn es sich ausschalten laesst
    CHOOSE, SETUP, PAIR, ALARM, LOST, ASLEEP,                                       // kommen von selbst
    TURNING_OFF, OFF                                                                // obere Taste wird gehalten
  };

  /// `brightness`: 0 bis 1
  void begin(Station *station, lv_obj_t *screen, std::function<void(float)> brightness);
  void loop(uint32_t now);
  static constexpr uint32_t HOLD_SHOW_MS = 800;   // ab hier ist es kein kurzer Druck mehr
  static constexpr uint32_t HOLD_OFF_MS = 3000;   // so lange halten zum Ausschalten
  static constexpr uint32_t GOODBYE_MS = 2000;    // so lange steht der Hinweis zum Einschalten noch da

  void top();
  void bottom();
  /// Obere Taste gedrueckt oder losgelassen. Laesst sich das Geraet ausschalten, zaehlt ein kurzer Druck beim
  /// Loslassen, sonst wuerde das Halten vorher noch etwas umstellen.
  void top_button(bool down);
  void wake();
  Page page() const { return this->shown_; }
  /// Nur fuer Pruefungen am Rechner: Passt aller Text in seinen Platz?
  bool fits() const { return this->fits_; }

 protected:
  /// Aufbau des Bildes, angelehnt an das runde Display
  enum class Look : uint8_t { PLAIN, MOON, CARD, STEPS, LIST, METER, SPLIT, NOISE, NO_LINK, NO_MIC };
  struct Row {
    uint32_t color;
    std::string left, right;
    bool operator==(const Row &) const = default;
  };
  /// Alles, was auf dem Bildschirm steht
  struct Screen {
    Look look{Look::PLAIN};
    uint32_t back{0}, accent{0xF4F1E6};
    std::string title, big, text, top, bottom;
    std::vector<Row> rows;
    bool calm{false};  // unterer Knopf unauffaellig
    int dots{0}, dot{0};
    int charge{-1};  // Akku in Prozent, -1 unbekannt
    bool usb{false}, low{false}, missing{false};
    float mark{0};
    Links links;
    uint8_t baby_bars{0};  // Empfang des Babyphones, 0 zeigt nichts
    // Aendert sich ohne neuen Aufbau
    std::string value;
    float level{0};
    bool operator==(const Screen &) const = default;
  };

  SignalBars baby_signal_;
  Page wanted_();
  Screen describe_(Page page);
  Screen describe_range_();
  Screen describe_pairing_();
  void show_(const Screen &screen);
  void build_(const Screen &screen);
  bool page_dots_(Page page) const;
  std::vector<Page> pages_() const;
  Page page_at_() const;
  lv_obj_t *box_(lv_obj_t *parent, int x, int y, int w, int h, uint32_t color, int radius);
  lv_obj_t *text_(lv_obj_t *parent, int x, int y, int w, const lv_font_t *font, uint32_t color, const std::string &text,
                  int lines = 1, lv_text_align_t align = LV_TEXT_ALIGN_LEFT);
  lv_obj_t *arc_(int x, int y, int size, int width);
  void moon_(int x, int y, int size, uint32_t color, uint32_t behind);
  void battery_(const Screen &p);
  void pill_(int y, const std::string &text, uint32_t back, uint32_t front);
  void backlight_(uint32_t now);
  /// true: Die Taste hat nur geweckt oder eine Meldung geschlossen
  bool consumed_();
  void next_();
  void hold_(uint32_t now);
  bool baby_() const { return this->station_->settings().mode == Mode::BABY; }

  Station *station_{nullptr};
  std::function<void(float)> brightness_;
  float backlight_now_{-1};
  uint8_t index_{0};
  Page shown_{Page::ASLEEP};
  bool choosing_{false};
  bool asleep_{false};
  bool changed_{true};
  bool after_alarm_{false};  // direkt vor dieser Seite stand eine Meldung, die von allein ging
  bool confirmed_{false};    // Meldung mit OK geschlossen
  uint32_t now_{0};
  uint32_t last_press_{0};
  uint32_t held_since_{0};  // obere Taste, 0: nicht gedrueckt
  uint32_t off_at_{0};      // 0: an
  bool gone_{false};
  uint32_t shown_at_{0};
  uint32_t last_refresh_{0};

  Screen screen_;
  bool drawn_{false};
  lv_obj_t *root_{nullptr};
  bool fits_{true};
  lv_obj_t *ring_{nullptr};
  lv_obj_t *l_value_{nullptr};
};

}  // namespace esphome::elternstation
