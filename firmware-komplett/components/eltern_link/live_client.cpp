#include "live_client.h"

#include "baby_client.h"

namespace esphome::elternstation {

using babyphone::NoiseSession;
using babyphone::PacketCipher;

static constexpr size_t MAX_LINE = 512;
static constexpr uint32_t ASK_AGAIN_MS = 3000;

void LiveClient::start(const std::string &key, size_t payload) {
  this->stop();
  this->payload_ = std::clamp<size_t>(payload, 20, 244);
  this->state_ = State::GREETING;
  this->reason_.clear();
  if (this->payload_ < PacketCipher::MIN_PAYLOAD) {
    this->state_ = State::REFUSED;
    this->reason_ = "mtu";
    return;
  }
  this->noise_ = std::make_unique<NoiseSession>(true, key, NoiseSession::BLUETOOTH);
  auto hello = this->noise_->write_handshake();
  hello.insert(hello.begin(), PacketCipher::HANDSHAKE);
  this->send_(hello);
}

void LiveClient::stop() {
  this->state_ = State::DOWN;
  this->buffer_.clear();
  this->have_number_ = false;
  this->noise_.reset();
  this->cipher_.reset();
}

void LiveClient::write_(const std::string &text) {
  if (this->noise_ == nullptr)
    return;
  for (const auto &part : babyphone::split_text(text, this->payload_ - PacketCipher::OVERHEAD)) {
    const auto box = this->cipher_.seal(*this->noise_, PacketCipher::CONTROL, part.data(), part.size());
    if (!box.empty())
      this->send_(box);
  }
}

void LiveClient::on_events(const uint8_t *data, size_t len) {
  if (len == 0 || this->noise_ == nullptr || this->state_ == State::DOWN)
    return;
  if (data[0] == PacketCipher::DATA) {
    babyphone::Bytes plain;
    if (this->cipher_.open(*this->noise_, PacketCipher::EVENTS, data, len, plain))
      this->feed_(plain.data(), plain.size());
    return;
  }
  // Unverschluesselt gilt nur die Antwort auf die Begruessung
  if (this->state_ != State::GREETING || this->noise_->ready())
    return;
  if (data[0] == PacketCipher::REASON) {
    this->state_ = State::REFUSED;
    this->reason_.assign(reinterpret_cast<const char *>(data) + 1, len - 1);
  } else if (data[0] == PacketCipher::HANDSHAKE) {
    if (this->noise_->read_handshake(data + 1, len - 1)) {
      this->write_("start");
    } else {
      this->state_ = State::REFUSED;
      this->reason_ = "denied";
    }
  }
}

void LiveClient::feed_(const uint8_t *data, size_t len) {
  for (size_t i = 0; i < len; i++) {
    if (data[i] == '\n') {
      const std::string line = std::move(this->buffer_);
      this->buffer_.clear();
      this->handle_(line);
    } else if (this->buffer_.size() < MAX_LINE) {
      this->buffer_ += (char) data[i];
    }
  }
}

void LiveClient::handle_(const std::string &line) {
  std::string type;
  if (this->state_ == State::DOWN || !json_field(line, "type", type))
    return;
  if (type == "hello") {
    this->state_ = State::UP;
    if (this->listening_)
      this->write_("listen\n1");
  }
  if (type == "busy")
    this->busy_ = true;
  if (this->state_ == State::UP)
    this->line_(line);
}

void LiveClient::set_listening(bool on) {
  if (on == this->listening_)
    return;
  this->listening_ = on;
  this->busy_ = false;
  this->have_number_ = false;
  if (this->state_ == State::UP)
    this->write_(on ? "listen\n1" : "listen\n0");
}

void LiveClient::tick(uint32_t now) {
  if (this->got_audio_ || !this->listening_ || this->state_ != State::UP) {
    this->got_audio_ = false;
    this->asked_at_ = now;
  } else if (now - this->asked_at_ >= ASK_AGAIN_MS) {
    this->asked_at_ = now;
    this->write_("listen\n1");
  }
}

void LiveClient::request_threshold(float db) {
  if (this->state_ == State::UP)
    this->write_("threshold\n" + std::to_string((int) db));
}

void LiveClient::report_battery(const std::string &query) {
  if (this->state_ == State::UP)
    this->write_("battery\n" + query);
}

void LiveClient::request_quiet(bool on) {
  if (this->state_ == State::UP)
    this->write_(on ? "quiet\n1" : "quiet\n0");
}

void LiveClient::on_audio(const uint8_t *data, size_t len) {
  uint16_t number;
  babyphone::Bytes plain;
  if (!this->listening_ || this->state_ != State::UP ||
      !this->cipher_.open(*this->noise_, PacketCipher::AUDIO, data, len, plain) ||
      !babyphone::unpack_audio(plain.data(), plain.size(), number, this->pcm_))
    return;
  this->got_audio_ = true;
  this->busy_ = false;
  if (this->have_number_)
    this->lost_ += (uint16_t) (number - this->next_number_);
  this->have_number_ = true;
  this->next_number_ = number + 1;
  this->audio_(this->pcm_.data(), this->pcm_.size());
}

}  // namespace esphome::elternstation
