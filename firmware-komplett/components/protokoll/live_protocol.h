#pragma once
// Gemeinsame Sprache der dauerhaften Bluetooth-Verbindung. Benutzt vom Babyphone (live_server), von der Elternstation
// (live_client) und genauso in der iPhone-App (LiveLink.swift). Ohne ESPHome, damit es sich am Rechner pruefen laesst.
//
// Alles ist verschluesselt (secure.h, PacketCipher). Zuerst die Begruessung:
//   App schreibt         0x11 und die erste Noise-Nachricht
//   Babyphone antwortet  0x11 und die zweite, oder 0x00 und einen Grund: "off", "denied", "mtu"
//   App schreibt         "start", schon verschluesselt. Erst danach gilt sie als angemeldet.
// Steuern (schreiben):   1 Byte Kennung (Bit 0 = Anfang, Bit 1 = Ende), dann Text
//   "listen\n1"          Ton an, "listen\n0" Ton aus
//   "quiet\n1"           nur noch Meldungen und alle 20 s ein Lebenszeichen, damit ein gesperrtes iPhone schlafen kann
//   "threshold\n60"  "gate\n1"  "tune"
//   "battery\n..."       Akku der Elternstation (babyphone/batteries.h)
// Ereignisse (Benachrichtigung): dieselben JSON-Zeilen wie GET /events, in Stuecken, jede Zeile endet mit \n
// Ton (Benachrichtigung): Nummer (u16), Startwert (i16), Startindex (u8), dann IMA-ADPCM, 4 Bit je Abtastwert.
//   Jedes Paket laesst sich fuer sich entpacken. Geht eines verloren, fehlt nur dieses Stueck.

#include "secure.h"

#include "../audio_stream/adpcm.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace esphome::babyphone {


static constexpr const char *LIVE_SERVICE_UUID = "7c3e0010-5b1a-4f0e-9a55-ba61f0e00001";
static constexpr const char *LIVE_CONTROL_UUID = "7c3e0011-5b1a-4f0e-9a55-ba61f0e00001";
static constexpr const char *LIVE_EVENTS_UUID = "7c3e0012-5b1a-4f0e-9a55-ba61f0e00001";
static constexpr const char *LIVE_AUDIO_UUID = "7c3e0013-5b1a-4f0e-9a55-ba61f0e00001";

using audio_stream::Adpcm;

static constexpr size_t AUDIO_HEADER = 5;

/// `samples` muss gerade sein
inline void pack_audio(uint16_t number, Adpcm &state, const int16_t *in, size_t samples, std::vector<uint8_t> &out) {
  out.clear();
  out.push_back(number & 0xFF);
  out.push_back(number >> 8);
  out.push_back((uint16_t) state.value & 0xFF);
  out.push_back((uint16_t) state.value >> 8);
  out.push_back(state.index);
  for (size_t i = 0; i + 1 < samples; i += 2) {
    const uint8_t low = state.encode(in[i]);
    out.push_back(low | (state.encode(in[i + 1]) << 4));
  }
}

inline bool unpack_audio(const uint8_t *data, size_t len, uint16_t &number, std::vector<int16_t> &out) {
  if (len <= AUDIO_HEADER || data[4] > 88)
    return false;
  number = data[0] | (data[1] << 8);
  Adpcm state;
  state.value = (int16_t) (data[2] | (data[3] << 8));
  state.index = data[4];
  out.clear();
  for (size_t i = AUDIO_HEADER; i < len; i++) {
    out.push_back(state.decode(data[i] & 0x0F));
    out.push_back(state.decode(data[i] >> 4));
  }
  return true;
}

// ---------------------------------------------------------------------
//  Befehle in Stuecken
// ---------------------------------------------------------------------
class TextAssembler {
 public:
  explicit TextAssembler(size_t limit = 512) : limit_(limit) {}
  /// true, wenn der Text vollstaendig ist
  bool add(const uint8_t *data, size_t len, std::string &out) {
    if (len == 0)
      return false;
    if (data[0] & 0x01) {
      this->text_.clear();
      this->open_ = true;
    }
    if (!this->open_ || this->text_.size() + len - 1 > this->limit_) {
      this->clear();
      return false;
    }
    this->text_.append(reinterpret_cast<const char *>(data) + 1, len - 1);
    if (!(data[0] & 0x02))
      return false;
    out = std::move(this->text_);
    this->clear();
    return true;
  }
  void clear() {
    this->text_.clear();
    this->open_ = false;
  }

 protected:
  size_t limit_;
  std::string text_;
  bool open_{false};
};

inline std::vector<std::vector<uint8_t>> split_text(const std::string &text, size_t size) {
  std::vector<std::vector<uint8_t>> parts;
  size_t at = 0;
  do {
    const size_t n = std::min(size - 1, text.size() - at);
    std::vector<uint8_t> part(1 + n);
    part[0] = (at == 0 ? 1 : 0) | (at + n == text.size() ? 2 : 0);
    memcpy(part.data() + 1, text.data() + at, n);
    parts.push_back(std::move(part));
    at += n;
  } while (at < text.size());
  return parts;
}

}  // namespace esphome::babyphone
