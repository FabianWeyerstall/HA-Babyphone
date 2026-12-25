#pragma once
// IMA-ADPCM: aus 16 Bit werden 4 Bit, 16 kHz brauchen damit 8 statt 32 KB/s. Fuer Bluetooth und fuer schwaches WLAN.
// Ohne ESPHome, damit es sich am Rechner pruefen laesst.

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace esphome::audio_stream {

struct Adpcm {
  int32_t value{0};
  int32_t index{0};

  static int step(int32_t i) {
    static const uint16_t STEPS[89] = {
        7,     8,     9,     10,    11,    12,    13,    14,    16,    17,    19,    21,    23,    25,    28,
        31,    34,    37,    41,    45,    50,    55,    60,    66,    73,    80,    88,    97,    107,   118,
        130,   143,   157,   173,   190,   209,   230,   253,   279,   307,   337,   371,   408,   449,   494,
        544,   598,   658,   724,   796,   876,   963,   1060,  1166,  1282,  1411,  1552,  1707,  1878,  2066,
        2272,  2499,  2749,  3024,  3327,  3660,  4026,  4428,  4871,  5358,  5894,  6484,  7132,  7845,  8630,
        9493,  10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767};
    return STEPS[i];
  }
  int16_t decode(uint8_t code) {
    static const int8_t MOVE[8] = {-1, -1, -1, -1, 2, 4, 6, 8};
    const int s = step(this->index);
    int diff = s >> 3;
    if (code & 4)
      diff += s;
    if (code & 2)
      diff += s >> 1;
    if (code & 1)
      diff += s >> 2;
    this->value = std::clamp<int32_t>(this->value + (code & 8 ? -diff : diff), -32768, 32767);
    this->index = std::clamp<int32_t>(this->index + MOVE[code & 7], 0, 88);
    return (int16_t) this->value;
  }
  uint8_t encode(int16_t sample) {
    int s = step(this->index);
    int diff = sample - this->value;
    uint8_t code = diff < 0 ? 8 : 0;
    diff = diff < 0 ? -diff : diff;
    for (uint8_t bit = 4; bit; bit >>= 1, s >>= 1) {
      if (diff >= s) {
        code |= bit;
        diff -= s;
      }
    }
    this->decode(code);  // denselben Weg gehen wie die Gegenseite
    return code;
  }
};

/// Ein Block einer WAV-Datei mit IMA-ADPCM (Format 0x11, mono): Startwert (i16), Startindex (u8), 0, dann 4 Bit je
/// Abtastwert, der fruehere zuerst. Jeder Block laesst sich fuer sich entpacken.
static constexpr size_t ADPCM_BLOCK = 256;
static constexpr size_t ADPCM_SAMPLES = (ADPCM_BLOCK - 4) * 2 + 1;

inline std::array<uint8_t, ADPCM_BLOCK> adpcm_block(Adpcm &state, const int16_t *in) {
  std::array<uint8_t, ADPCM_BLOCK> out{};
  state.value = in[0];
  out[0] = (uint16_t) in[0] & 0xFF;
  out[1] = (uint16_t) in[0] >> 8;
  out[2] = state.index;
  for (size_t i = 4, at = 1; i < ADPCM_BLOCK; i++, at += 2) {
    const uint8_t low = state.encode(in[at]);
    out[i] = low | (state.encode(in[at + 1]) << 4);
  }
  return out;
}

/// Gegenstueck zu adpcm_block, `out` fasst ADPCM_SAMPLES Werte
inline void adpcm_unpack(const uint8_t *block, int16_t *out) {
  Adpcm state;
  state.value = (int16_t) (block[0] | block[1] << 8);
  state.index = std::min<int32_t>(block[2], 88);
  *out++ = (int16_t) state.value;
  for (size_t i = 4; i < ADPCM_BLOCK; i++) {
    *out++ = state.decode(block[i] & 0x0F);
    *out++ = state.decode(block[i] >> 4);
  }
}

}  // namespace esphome::audio_stream
