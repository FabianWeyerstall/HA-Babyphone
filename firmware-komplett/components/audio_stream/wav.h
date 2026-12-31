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

/// Schickt den Ton, bis `send` oder `go` false liefert. `listener` ist mit derselben Fassung geoeffnet (open_listener).
template<typename Stream, typename Send, typename Go>
void send_wav(Stream *stream, int listener, bool adpcm, Send &&send, Go &&go) {
  const auto head = wav_header(stream->sample_rate(), adpcm);
  if (!send(WAV_RESPONSE, strlen(WAV_RESPONSE)) || !send(head.data(), head.size()))
    return;
  // Verdichtet immer drei Bloecke (95 ms) auf einmal: weniger, dafuer groessere Funkpakete
  uint8_t chunk[1024];
  const size_t want = adpcm ? 3 * ADPCM_BLOCK : sizeof(chunk);
  size_t have = 0;
  int empty = 0;
  while (go()) {
    const size_t got = stream->wait_listener(listener, chunk + have, want - have, 200);
    // 5 s lang nichts: Das Mikrofon liefert nichts mehr. Sonst bliebe der Platz fuer immer belegt.
    empty = got == 0 ? empty + 1 : 0;
    if (empty >= 25)
      return;
    have += got;
    if (have == 0 || (adpcm && have < want))
      continue;
    // Der Ton hat 1,3 s Vorrat und darf warten. So bleibt Speicher fuer Meldungen und neue Verbindungen.
    stream->wait_for_memory(300);
    if (!send(chunk, have))
      return;
    have = 0;
  }
}

}  // namespace esphome::audio_stream
