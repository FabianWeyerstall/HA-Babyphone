#pragma once
// Ton als WAV ohne Ende (mono), fuer alle, die ihn per HTTP anbieten. Zwei Fassungen, beide mit gewoehnlichem WAV-Kopf:
//   16 Bit PCM   32 KB/s, versteht jeder
//   IMA-ADPCM     8 KB/s, fuer schwaches WLAN. Nur wer "format=adpcm" anfragt, bekommt sie.

#include "adpcm.h"

#include <cstdint>
#include <cstring>
#include <vector>

namespace esphome::audio_stream {

static constexpr const char *WAV_RESPONSE =
    "HTTP/1.0 200 OK\r\nContent-Type: audio/wav\r\nCache-Control: no-cache, no-store\r\nConnection: close\r\n\r\n";

inline std::vector<uint8_t> wav_header(uint32_t sample_rate, bool adpcm) {
  std::vector<uint8_t> wav;
  auto text = [&wav](const char *s) { wav.insert(wav.end(), s, s + 4); };
  auto put = [&wav](uint32_t v, size_t bytes) {
    for (size_t i = 0; i < bytes; i++)
      wav.push_back(v >> (8 * i));
  };
  text("RIFF");
  put(0xFFFFFFFF, 4);
  text("WAVE");
  text("fmt ");
  put(adpcm ? 20 : 16, 4);
  put(adpcm ? 0x11 : 1, 2);
  put(1, 2);  // mono
  put(sample_rate, 4);
  put(adpcm ? sample_rate * ADPCM_BLOCK / ADPCM_SAMPLES : sample_rate * 2, 4);
  put(adpcm ? ADPCM_BLOCK : 2, 2);
  put(adpcm ? 4 : 16, 2);
  if (adpcm) {
    put(2, 2);
    put(ADPCM_SAMPLES, 2);
  }
  text("data");
  put(0xFFFFFFFF - 36, 4);
  return wav;
}

/// Schickt den Ton, bis `send` oder `go` false liefert. `stream` ist der Kern, `listener` ein offener Platz.
template<typename Stream, typename Send, typename Go>
void send_wav(Stream *stream, int listener, bool adpcm, Send &&send, Go &&go) {
  const auto head = wav_header(stream->sample_rate(), adpcm);
  if (!send(WAV_RESPONSE, strlen(WAV_RESPONSE)) || !send(head.data(), head.size()))
    return;
  int16_t pcm[ADPCM_SAMPLES];  // 32 ms
  auto *bytes = reinterpret_cast<uint8_t *>(pcm);
  size_t have = 0;
  Adpcm state;
  while (go()) {
    // Kommt nichts, liefert das Mikrofon nichts mehr. Die Gegenseite merkt es am Stillstand.
    have += stream->wait_listener(listener, bytes + have, sizeof(pcm) - have, 200);
    if (adpcm && have == sizeof(pcm)) {
      const auto block = adpcm_block(state, pcm);
      if (!send(block.data(), block.size()))
        return;
      have = 0;
    } else if (!adpcm && have > 0) {
      if (!send(bytes, have))
        return;
      have = 0;
    }
  }
}

}  // namespace esphome::audio_stream
