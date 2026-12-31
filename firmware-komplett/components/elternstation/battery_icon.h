#pragma once
// Die Batterie auf beiden Oberflaechen: Balken, am Ladegeraet gruen mit Blitz, rot durchgestrichen bei ausgefallenem Akku

#include <lvgl.h>

#include <algorithm>

namespace esphome::elternstation {

struct BatteryIcon {
  static constexpr int W = 47, H = 20;  // der Strich ragt 6 darueber und darunter hinaus
  static constexpr uint32_t CHARGING = 0x7FD6A0, FAILED = 0xFF4B4B, BOLT = 0xF4F1E6, GAP = 0x000000;

  static void draw(lv_obj_t *parent, int x, int y, int percent, bool usb, bool missing, uint32_t color) {
    static constexpr int BODY = W - 3;
    if (missing) {
      color = FAILED;
    } else if (usb) {
      color = CHARGING;
    }
    auto *shell = box_(parent, x, y, BODY, H, GAP, 6);
    lv_obj_set_style_border_width(shell, 2, 0);
    lv_obj_set_style_border_color(shell, lv_color_hex(color), 0);
    box_(parent, x + BODY + 1, y + 6, 3, 8, color, 1);
    if (missing) {
      static const lv_point_precise_t CROSS[] = {{0, 32}, {48, 0}};
      line_(parent, x - 1, y - 6, CROSS, 2, 10, GAP);
      line_(parent, x - 1, y - 6, CROSS, 2, 4, FAILED);
      return;
    }
    const int room = BODY - 8;
    box_(parent, x + 4, y + 4, percent < 0 ? room : std::max(3, room * percent / 100), H - 8, color, 3);
    if (usb) {
      static const lv_point_precise_t FLASH[] = {{9, 0}, {2, 11}, {12, 11}, {5, 22}};
      line_(parent, x + BODY / 2 - 7, y - 1, FLASH, 4, 8, GAP);
      line_(parent, x + BODY / 2 - 7, y - 1, FLASH, 4, 3, BOLT);
    }
  }

 private:
  static lv_obj_t *box_(lv_obj_t *parent, int x, int y, int w, int h, uint32_t color, int radius) {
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
  static void line_(lv_obj_t *parent, int x, int y, const lv_point_precise_t *points, int n, int width, uint32_t color) {
    auto *l = lv_line_create(parent);
    lv_line_set_points(l, points, n);
    lv_obj_set_pos(l, x, y);
    lv_obj_set_style_line_width(l, width, 0);
    lv_obj_set_style_line_color(l, lv_color_hex(color), 0);
    lv_obj_set_style_line_rounded(l, n == 2, 0);
  }
};

}  // namespace esphome::elternstation
