#include "live_server.h"

#include <cstdlib>

namespace esphome::babyphone {

/// Wert von "mic" aus einer Pegelzeile
static std::string mic_of(const std::string &line) {
  static const std::string NAME = "\"mic\":\"";
  const size_t at = line.find(NAME);
  return at == std::string::npos ? "" : line.substr(at + NAME.size(), line.find('"', at + NAME.size()) - at - NAME.size());
}

LiveServer::Session *LiveServer::find_(uint16_t conn) {
  for (auto &s : this->sessions_) {
    if (s.conn == conn)
      return &s;
  }
  return nullptr;
}

void LiveServer::on_connect(uint16_t conn) {
  this->on_disconnect(conn);
  Session s{};
  s.conn = conn;
  this->sessions_.push_back(std::move(s));
}

void LiveServer::on_disconnect(uint16_t conn) {
  for (size_t i = 0; i < this->sessions_.size(); i++) {
    if (this->sessions_[i].conn == conn) {
      this->close_audio_(this->sessions_[i]);
      this->sessions_.erase(this->sessions_.begin() + i);
      return;
    }
  }
}

void LiveServer::on_mtu(uint16_t conn, uint16_t mtu) {
  // Mehr als 244 Byte passen nicht in ein Funkpaket, laengere wuerden nur wieder zerteilt
  if (auto *s = this->find_(conn))
    s->payload = std::clamp<size_t>(mtu - 3, 20, 244);
}

void LiveServer::set_enabled(bool on) {
  if (on == this->enabled_)
    return;
  this->enabled_ = on;
  if (on)
    return;
  for (auto &s : this->sessions_) {
    this->close_audio_(s);
    // Wer nur zum Einrichten verbunden ist, bleibt es
    if (s.authed)
      this->radio_->disconnect(s.conn);
    s.authed = false;
    s.noise.reset();
    s.out.clear();
  }
}

void LiveServer::resend(uint16_t conn) {
  auto *s = this->find_(conn);
  if (s == nullptr || !s->authed)
    return;
  // Der Umbruch beendet eine angefangene Zeile. Ohne Begruessung verwirft die Gegenseite alles Weitere, also noch einmal.
  s->out = "\n" + this->source_->hello_line();
  s->last_id = 0;
  s->seen_batteries = 0;
}

bool LiveServer::is_authed(uint16_t conn) {
  const auto *s = this->find_(conn);
  return s != nullptr && s->authed;
}

uint8_t LiveServer::sessions() const {
  uint8_t n = 0;
  for (const auto &s : this->sessions_)
    n += s.authed;
  return n;
}

bool LiveServer::has_audio() const {
  for (const auto &s : this->sessions_) {
    if (s.audio >= 0)
      return true;
  }
  return false;
}

void LiveServer::close_audio_(Session &s) {
  if (s.audio >= 0) {
    this->source_->close_audio(s.audio);
    this->radio_->set_fast(s.conn, false);
  }
  s.audio = -1;
  s.packet.clear();
}

void LiveServer::on_control(uint16_t conn, const uint8_t *data, size_t len, uint32_t now) {
  auto *s = this->find_(conn);
  if (s == nullptr || len == 0)
    return;
  if (data[0] == PacketCipher::HANDSHAKE) {
    this->greet_(*s, data + 1, len - 1);
    return;
  }
  Bytes part;
  if (s->noise == nullptr || !s->cipher.open(*s->noise, PacketCipher::CONTROL, data, len, part))
    return;
  if (!s->authed)
    this->welcome_(*s, now);
  std::string text;
  if (s->text.add(part.data(), part.size(), text))
    this->command_(*s, text, now);
}

void LiveServer::greet_(Session &s, const uint8_t *data, size_t len) {
  this->close_audio_(s);
  s.authed = false;
  s.quiet = false;
  s.noise.reset();
  s.cipher.reset();
  s.text.clear();
  s.out.clear();
  auto refuse = [&s](const char *reason) {
    s.greeting.assign(1, PacketCipher::REASON);
    s.greeting.insert(s.greeting.end(), reason, reason + strlen(reason));
  };
  if (!this->enabled_)
    return refuse("off");
  if (s.payload < PacketCipher::MIN_PAYLOAD)
    return refuse("mtu");
  auto noise = std::make_unique<NoiseSession>(false, this->key_, NoiseSession::BLUETOOTH);
  if (this->key_.empty() || !noise->read_handshake(data, len)) {
    // Keine gemeinsame Sperre: Damit koennte ein Fremder das echte iPhone aussperren. Der Schluessel hat 192 Bit.
    refuse("denied");
    if (++s.fails >= MAX_FAILS)
      this->radio_->disconnect(s.conn);
    return;
  }
  s.greeting = noise->write_handshake();
  s.greeting.insert(s.greeting.begin(), PacketCipher::HANDSHAKE);
  if (noise->ready())
    s.noise = std::move(noise);
}

/// Das erste echte Paket beweist, dass da niemand nur einen Mitschnitt abspielt
void LiveServer::welcome_(Session &s, uint32_t now) {
  s.fails = 0;
  s.authed = true;
  s.last_id = 0;
  s.seen_batteries = 0;
  s.last_level = now - LEVEL_MS;
  s.mic.clear();
  s.out = this->source_->hello_line();
  this->radio_->set_fast(s.conn, false);
}

void LiveServer::command_(Session &s, const std::string &text, uint32_t now) {
  const size_t nl = text.find('\n');
  const std::string name = text.substr(0, nl);
  const std::string value = nl == std::string::npos ? "" : text.substr(nl + 1);

  if (name == "listen") {
    if (value != "1") {
      this->close_audio_(s);
    } else if (s.audio < 0) {
      s.audio = this->source_->open_audio();
      s.coder = Adpcm{};
      if (s.audio < 0) {
        s.out += "{\"type\":\"busy\"}\n";
      } else {
        this->radio_->set_fast(s.conn, true);
      }
    }
  } else if (name == "quiet") {
    s.quiet = value == "1";
    s.last_beat = now - QUIET_LEVEL_MS;  // gleich ein Lebenszeichen
  } else if (name == "threshold") {
    const float db = strtof(value.c_str(), nullptr);
    if (db > 0)
      this->source_->request_threshold(std::clamp(db, 30.0f, 100.0f));
  } else if (name == "gate") {
    this->source_->request_gate(value == "1");
  } else if (name == "battery") {
    this->source_->report_battery(value);
  } else if (name == "tune") {
    this->source_->request_tune();
  }
}

void LiveServer::pump_(Session &s) {
  if (!s.greeting.empty()) {
    if (!this->radio_->send_event(s.conn, s.greeting.data(), s.greeting.size()))
      return;
    s.greeting.clear();
  }
  if (!s.authed || s.payload < PacketCipher::MIN_PAYLOAD)
    return;
  const size_t room = s.payload - PacketCipher::OVERHEAD;
  while (!s.out.empty()) {
    const size_t n = std::min(room, s.out.size());
    const auto box = s.cipher.seal(*s.noise, PacketCipher::EVENTS, reinterpret_cast<const uint8_t *>(s.out.data()), n);
    if (box.empty() || !this->radio_->send_event(s.conn, box.data(), box.size()))
      return;
    s.out.erase(0, n);
  }
  if (s.audio < 0)
    return;
  const size_t samples = (room - AUDIO_HEADER) * 2;
  std::vector<int16_t> pcm(samples);
  for (int i = 0; i < 16; i++) {  // die Hauptschleife nicht festhalten
    if (s.packet.empty()) {
      if (!this->source_->read_audio(s.audio, reinterpret_cast<uint8_t *>(pcm.data()), samples * 2))
        return;
      pack_audio(s.number++, s.coder, pcm.data(), samples, s.packet);
    }
    const auto box = s.cipher.seal(*s.noise, PacketCipher::AUDIO, s.packet.data(), s.packet.size());
    if (box.empty() || !this->radio_->send_audio(s.conn, box.data(), box.size()))
      return;
    s.packet.clear();
  }
}

void LiveServer::loop(uint32_t now) {
  for (auto &s : this->sessions_) {
    if (s.authed) {
      if (s.out.size() < MAX_BACKLOG)
        s.out += this->source_->sound_lines(s.last_id) + this->source_->battery_line(s.seen_batteries);
      // Pegel nur anhaengen, wenn nichts mehr wartet: Ein alter Pegel nuetzt niemandem
      if (s.out.empty() && now - s.last_level >= LEVEL_MS) {
        std::string line = this->source_->level_line();
        const std::string mic = mic_of(line);
        // Im Ruhebetrieb nur selten, aber ein totes Mikrofon sofort
        if (!s.quiet || s.audio >= 0 || mic != s.mic || now - s.last_beat >= QUIET_LEVEL_MS) {
          s.last_beat = now;
          s.mic = mic;
          s.out = std::move(line);
        }
        s.last_level = now;
      }
    }
    this->pump_(s);
  }
}

}  // namespace esphome::babyphone
