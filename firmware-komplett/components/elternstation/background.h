#pragma once
// Hintergrundbild fuer das runde Display: dunkelt jeden Bildpunkt nur so weit ab, dass Schrift und Ring darauf bei
// jedem Bild lesbar bleiben. Oben, wo sonst der Mond steht, darf das Bild fast so hell sein wie das Original.

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace esphome::elternstation {

static constexpr int BACKGROUND_SIZE = 466;

/// Hoechste erlaubte Helligkeit (relative Leuchtdichte nach WCAG) hinter Schrift. Unsere helle Schrift hat 0,88.
static constexpr float LIGHT_TEXT = 0.055f, LIGHT_WINDOW = 0.45f;

/// 1 im Fenster zwischen Statuszeile und grosser Schrift, 0 hinter Schrift und Ring, dazwischen weich
static inline float background_open(int x, int y) {
  const auto ramp = [](float v, float from, float to) {
    const float t = std::clamp((v - from) / (to - from), 0.0f, 1.0f);
    return t * t * (3 - 2 * t);
  };
  const float r = std::hypot(x - 232.5f, y - 232.5f);
  return ramp(y, 62, 118) * (1 - ramp(y, 128, 206)) * (1 - ramp(r, 150, 208));
}

static inline uint16_t background_pixel(float open, uint8_t r, uint8_t g, uint8_t b) {
  static float linear[256];
  if (linear[255] == 0) {
    for (int i = 0; i < 256; i++) {
      const float c = i / 255.0f;
      linear[i] = c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
    }
  }
  const float light = 0.2126f * linear[r] + 0.7152f * linear[g] + 0.0722f * linear[b];
  const float ratio = light / (LIGHT_TEXT * std::pow(LIGHT_WINDOW / LIGHT_TEXT, open));
  // Weich begrenzt: Dunkles bleibt, wie es ist, Helles naehert sich der Grenze und bleibt immer darunter
  const float gain = std::pow(1 + ratio * ratio, -0.5f / 2.2f);
  return (uint16_t) ((int) (r * gain) >> 3 << 11 | (int) (g * gain) >> 2 << 5 | (int) (b * gain) >> 3);
}

/// `rgb` und `soft` haben 3 Bytes je Punkt. Hinter Schrift wird das Bild auch weicher,
/// sonst stoeren unruhige Muster, obwohl der Kontrast reicht.
/// `pause` kommt nach jeweils 16 Zeilen oder Spalten.
template<typename Pause>
void background_render(const uint8_t *rgb, uint8_t *soft, uint16_t *out, Pause pause) {
  constexpr int N = BACKGROUND_SIZE, R = 5;
  // Kasten von 11 x 11, erst waagerecht nach soft, dann senkrecht beim Zusammensetzen
  for (int y = 0; y < N; y++) {
    if (y % 16 == 0)
      pause();
    for (int c = 0; c < 3; c++) {
      const uint8_t *row = rgb + (y * N) * 3 + c;
      const auto at = [row](int x) { return (int) row[std::clamp(x, 0, N - 1) * 3]; };
      int sum = 0;
      for (int x = -R; x <= R; x++)
        sum += at(x);
      for (int x = 0; x < N; x++) {
        soft[(y * N + x) * 3 + c] = sum / (2 * R + 1);
        sum += at(x + R + 1) - at(x - R);
      }
    }
  }
  for (int x = 0; x < N; x++) {
    if (x % 16 == 0)
      pause();
    int sum[3]{};
    const auto at = [soft, x](int y, int c) { return (int) soft[(std::clamp(y, 0, N - 1) * N + x) * 3 + c]; };
    for (int c = 0; c < 3; c++)
      for (int y = -R; y <= R; y++)
        sum[c] += at(y, c);
    for (int y = 0; y < N; y++) {
      const float open = background_open(x, y);
      const uint8_t *sharp = rgb + (y * N + x) * 3;
      uint8_t v[3];
      for (int c = 0; c < 3; c++) {
        v[c] = (uint8_t) (sum[c] / (2 * R + 1) * (1 - open) + sharp[c] * open);
        sum[c] += at(y + R + 1, c) - at(y - R, c);
      }
      out[y * N + x] = background_pixel(open, v[0], v[1], v[2]);
    }
  }
}

}  // namespace esphome::elternstation
