#pragma once
// Ton als WAV ohne Ende (16 bit mono), fuer alle, die ihn per HTTP anbieten

#include <array>
#include <cstdint>
#include <cstring>

namespace esphome::audio_stream {

static constexpr const char *WAV_RESPONSE =
    "HTTP/1.0 200 OK\r\nContent-Type: audio/wav\r\nCache-Control: no-cache, no-store\r\nConnection: close\r\n\r\n";

inline std::array<uint8_t, 44> wav_header(uint32_t sample_rate) {
  std::array<uint8_t, 44> wav{};
  auto put = [&wav](size_t at, uint32_t v, size_t bytes) {
    for (size_t i = 0; i < bytes; i++)
      wav[at + i] = v >> (8 * i);
  };
  memcpy(wav.data(), "RIFF", 4);
  put(4, 0xFFFFFFFF, 4);
  memcpy(wav.data() + 8, "WAVEfmt ", 8);
  put(16, 16, 4);
  put(20, 1, 2);  // PCM
  put(22, 1, 2);  // mono
  put(24, sample_rate, 4);
  put(28, sample_rate * 2, 4);
  put(32, 2, 2);
  put(34, 16, 2);
  memcpy(wav.data() + 36, "data", 4);
  put(40, 0xFFFFFFFF - 36, 4);
  return wav;
}

}  // namespace esphome::audio_stream
