#pragma once
// WLAN, Bluetooth, WireGuard (Schild) und verbundene Geraete als kleine Zeichen, auf beiden Oberflaechen gleich:
// gruen = verbunden (beim WLAN: im WLAN angemeldet), grau = an, aber nichts verbunden,
// beim WLAN leuchten je nach Empfang ein bis drei Teile, rot durchgestrichen = kein WLAN, fehlt = ausgeschaltet

#include "station.h"

#include <lvgl.h>

namespace esphome::elternstation {

struct LinkIcons {
  static constexpr int SIZE = 24, GAP = 5;
  static constexpr uint32_t USED = 0x7FD6A0, FAILED = 0xFF4B4B, SHADE = 0x000000, UNLIT = 0xFFFFFF;

  static int width(const Links &links) {
    const int n = (links.wifi != LinkState::OFF) + (links.bluetooth != LinkState::OFF) + (links.tunnel != LinkState::OFF) + links.is_baby;
    return n == 0 ? 0 : n * SIZE + (n - 1) * GAP;
  }

  /// WLAN-Zeichen mit ein bis drei leuchtenden Teilen je nach Empfang. Der Punkt ist der erste.
  static void wifi(lv_obj_t *parent, int x, int y, uint8_t bars, uint32_t color) {
    wave_(parent, x + SIZE / 2, y + 20, 17, color, bars >= 3);
    wave_(parent, x + SIZE / 2, y + 20, 11, color, bars >= 2);
    dot_(parent, x + SIZE / 2 - 3, y + 16, color);
  }

  /// Zeichnet ab `x` und gibt zurueck, wo es rechts weitergeht
  static int draw(lv_obj_t *parent, int x, int y, const Links &links, uint32_t ready) {
    if (links.wifi != LinkState::OFF) {
      wifi(parent, x, y, links.wifi == LinkState::USED ? links.wifi_bars : 3, color_(links.wifi, ready));
      if (links.wifi == LinkState::DOWN) {
        static const lv_point_precise_t CROSS[] = {{2, 22}, {22, 2}};
        line_(parent, x, y, CROSS, 2, 8, SHADE);
        line_(parent, x, y, CROSS, 2, 3, FAILED);
      }
      x += SIZE + GAP;
    }
    if (links.bluetooth != LinkState::OFF) {
      static const lv_point_precise_t RUNE[] = {{5, 7}, {18, 17}, {12, 22}, {12, 2}, {18, 7}, {5, 17}};
      line_(parent, x, y, RUNE, 6, 3, color_(links.bluetooth, ready));
      x += SIZE + GAP;
    }
    if (links.tunnel != LinkState::OFF) {
      static const lv_point_precise_t SHIELD[] = {{12, 2}, {20, 5}, {20, 12}, {17, 18}, {12, 22}, {7, 18}, {4, 12}, {4, 5}, {12, 2}};
      static const lv_point_precise_t CHECK[] = {{9, 12}, {11, 14}, {15, 9}};
      const uint32_t color = color_(links.tunnel, ready);
      line_(parent, x, y, SHIELD, 9, 3, color);
      if (links.tunnel == LinkState::USED)
        line_(parent, x, y, CHECK, 3, 3, color);
      x += SIZE + GAP;
    }
    if (links.is_baby) {
      const uint32_t color = links.peers > 0 ? USED : ready;
      static const lv_point_precise_t PHONE[] = {{6, 2}, {18, 2}, {18, 22}, {6, 22}, {6, 2}};
      line_(parent, x, y, PHONE, 5, 3, color);
      static const lv_point_precise_t KEY[] = {{11, 17}, {13, 17}};
      line_(parent, x, y, KEY, 2, 3, color);
      x += SIZE + GAP;
    }
    return x;
  }

 private:
  static uint32_t color_(LinkState state, uint32_t ready) {
    return state == LinkState::USED ? USED : state == LinkState::DOWN ? FAILED : ready;
  }
  static void wave_(lv_obj_t *parent, int cx, int cy, int r, uint32_t color, bool lit) {
    auto *a = lv_arc_create(parent);
    lv_obj_remove_style_all(a);
    lv_obj_set_pos(a, cx - r, cy - r);
    lv_obj_set_size(a, 2 * r, 2 * r);
    lv_arc_set_bg_angles(a, 225, 315);
    lv_obj_set_style_arc_width(a, 3, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(a, true, LV_PART_MAIN);
    lv_obj_set_style_arc_opa(a, lit ? LV_OPA_COVER : LV_OPA_30, LV_PART_MAIN);
    lv_obj_set_style_arc_color(a, lv_color_hex(lit ? color : UNLIT), LV_PART_MAIN);
    lv_obj_set_clickable(a, false);
  }
  static void dot_(lv_obj_t *parent, int x, int y, uint32_t color) {
    auto *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, 6, 6);
    lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(o, 3, 0);
    lv_obj_set_clickable(o, false);
  }
  static void line_(lv_obj_t *parent, int x, int y, const lv_point_precise_t *points, int n, int width, uint32_t color) {
    auto *l = lv_line_create(parent);
    lv_line_set_points(l, points, n);
    lv_obj_set_pos(l, x, y);
    lv_obj_set_style_line_width(l, width, 0);
    lv_obj_set_style_line_color(l, lv_color_hex(color), 0);
    lv_obj_set_style_line_rounded(l, true, 0);
  }
};

}  // namespace esphome::elternstation
