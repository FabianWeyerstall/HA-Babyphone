#include "secure.h"

#include "monocypher.h"

#include "esphome/core/hal.h"

#ifdef ESP_PLATFORM
#include <esp_random.h>
#include <lwip/sockets.h>
#else
#include <random>
#include <sys/socket.h>
#include <sys/time.h>
#endif

#include <algorithm>
#include <cerrno>
#include <cstring>

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

namespace esphome::babyphone {

void secure_random(uint8_t *out, size_t len) {
#ifdef ESP_PLATFORM
  esp_fill_random(out, len);  // echter Zufall, solange WLAN oder Bluetooth laeuft
#else
  std::random_device source;
  for (size_t i = 0; i < len; i++)
    out[i] = (uint8_t) source();
#endif
}

bool constant_time_equal(const std::string &a, const std::string &b) {
  size_t n = std::max(a.size(), b.size());
  uint8_t diff = (uint8_t) (a.size() != b.size());
  for (size_t i = 0; i < n; i++) {
    uint8_t x = i < a.size() ? (uint8_t) a[i] : 0;
    uint8_t y = i < b.size() ? (uint8_t) b[i] : 0;
    diff |= x ^ y;
  }
  return diff == 0;
}

std::string to_hex(const uint8_t *data, size_t len) {
  static const char DIGITS[] = "0123456789abcdef";
  std::string hex;
  hex.reserve(len * 2);
  for (size_t i = 0; i < len; i++) {
    hex += DIGITS[data[i] >> 4];
    hex += DIGITS[data[i] & 15];
  }
  return hex;
}

bool from_hex(const std::string &text, Bytes &out) {
  out.clear();
  if (text.size() % 2 != 0)
    return false;
  uint8_t value = 0;
  for (size_t i = 0; i < text.size(); i++) {
    const char c = text[i];
    uint8_t digit;
    if (c >= '0' && c <= '9') {
      digit = c - '0';
    } else if (c >= 'a' && c <= 'f') {
      digit = c - 'a' + 10;
    } else {
      return false;
    }
    value = (value << 4) | digit;
    if (i & 1)
      out.push_back(value);
  }
  return true;
}

// ---------------------------------------------------------------------
//  SHA-256 und HMAC (FIPS 180-4, RFC 2104), geprueft mit den Beispielen aus RFC 4231
// ---------------------------------------------------------------------
static const uint32_t K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};

static uint32_t rotr(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

std::string sha256(const std::string &message) {
  std::string m = message;
  uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
  const uint64_t bits = (uint64_t) m.size() * 8;
  m += (char) 0x80;
  while (m.size() % 64 != 56)
    m += '\0';
  for (int i = 7; i >= 0; i--)
    m += (char) (bits >> (i * 8));
  for (size_t at = 0; at < m.size(); at += 64) {
    const auto *p = reinterpret_cast<const uint8_t *>(m.data()) + at;
    uint32_t w[64];
    for (int i = 0; i < 16; i++)
      w[i] = (uint32_t) p[i * 4] << 24 | p[i * 4 + 1] << 16 | p[i * 4 + 2] << 8 | p[i * 4 + 3];
    for (int i = 16; i < 64; i++) {
      const uint32_t a = w[i - 15], b = w[i - 2];
      w[i] = w[i - 16] + (rotr(a, 7) ^ rotr(a, 18) ^ (a >> 3)) + w[i - 7] + (rotr(b, 17) ^ rotr(b, 19) ^ (b >> 10));
    }
    uint32_t v[8];
    memcpy(v, h, sizeof(v));
    for (int i = 0; i < 64; i++) {
      const uint32_t t1 = v[7] + (rotr(v[4], 6) ^ rotr(v[4], 11) ^ rotr(v[4], 25)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) +
                          K[i] + w[i];
      const uint32_t t2 =
          (rotr(v[0], 2) ^ rotr(v[0], 13) ^ rotr(v[0], 22)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
      memmove(v + 1, v, 7 * sizeof(uint32_t));
      v[4] += t1;
      v[0] = t1 + t2;
    }
    for (int i = 0; i < 8; i++)
      h[i] += v[i];
  }
  std::string out;
  for (uint32_t x : h) {
    for (int i = 3; i >= 0; i--)
      out += (char) (x >> (i * 8));
  }
  return out;
}

std::string hmac_sha256(const std::string &key, const std::string &message) {
  std::string k = key.size() > 64 ? sha256(key) : key;
  k.resize(64, '\0');
  std::string inner = k, outer = k;
  for (char &c : inner)
    c ^= 0x36;
  for (char &c : outer)
    c ^= 0x5c;
  return sha256(outer + sha256(inner + message));
}

static void put(uint8_t out[32], const std::string &value) { memcpy(out, value.data(), 32); }
static std::string str(const uint8_t *data, size_t len) { return {reinterpret_cast<const char *>(data), len}; }

// ---------------------------------------------------------------------
//  Noise
// ---------------------------------------------------------------------
NoiseSession::NoiseSession(bool initiator, const std::string &key, const char *prologue)
    : initiator_(initiator), with_key_(!key.empty()) {
  std::string name = this->with_key_ ? "Noise_NNpsk0_25519_ChaChaPoly_SHA256" : "Noise_NN_25519_ChaChaPoly_SHA256";
  if (name.size() > 32) {
    name = sha256(name);
  } else {
    name.resize(32, '\0');
  }
  put(this->h_, name);
  put(this->ck_, name);
  this->mix_hash_(reinterpret_cast<const uint8_t *>(prologue), strlen(prologue));
  secure_random(this->secret_, sizeof(this->secret_));
  if (this->with_key_) {
    uint8_t psk[32];
    put(psk, sha256("babyphone psk 1" + key));
    this->mix_psk_(psk);
    crypto_wipe(psk, sizeof(psk));
  }
}

NoiseSession::~NoiseSession() {
  crypto_wipe(this->secret_, 32);
  crypto_wipe(this->ck_, 32);
  crypto_wipe(this->k_, 32);
  crypto_wipe(this->send_, 32);
  crypto_wipe(this->receive_, 32);
}

void NoiseSession::use_test_secret(const uint8_t secret[32]) { memcpy(this->secret_, secret, 32); }

void NoiseSession::mix_hash_(const uint8_t *data, size_t len) { put(this->h_, sha256(str(this->h_, 32) + str(data, len))); }

/// HKDF aus der Noise-Beschreibung, bis zu drei Werte
static void hkdf(const uint8_t ck[32], const uint8_t *input, size_t len, uint8_t *a, uint8_t *b, uint8_t *c) {
  const std::string temp = hmac_sha256(str(ck, 32), str(input, len));
  std::string last = hmac_sha256(temp, std::string(1, 1));
  put(a, last);
  last = hmac_sha256(temp, last + std::string(1, 2));
  put(b, last);
  if (c != nullptr)
    put(c, hmac_sha256(temp, last + std::string(1, 3)));
}

void NoiseSession::mix_key_(const uint8_t *data, size_t len) {
  uint8_t ck[32];
  hkdf(this->ck_, data, len, ck, this->k_, nullptr);
  memcpy(this->ck_, ck, 32);
  this->has_k_ = true;
  this->n_ = 0;
}

void NoiseSession::mix_psk_(const uint8_t psk[32]) {
  uint8_t ck[32], hash[32];
  hkdf(this->ck_, psk, 32, ck, hash, this->k_);
  memcpy(this->ck_, ck, 32);
  this->mix_hash_(hash, 32);
  this->has_k_ = true;
  this->n_ = 0;
}

bool NoiseSession::mix_dh_() {
  uint8_t shared[32];
  crypto_x25519(shared, this->secret_, this->remote_);
  uint8_t any = 0;
  for (uint8_t b : shared)
    any |= b;
  if (any != 0)  // sonst hat jemand einen kaputten Wert geschickt
    this->mix_key_(shared, 32);
  crypto_wipe(shared, sizeof(shared));
  return any != 0;
}

void NoiseSession::split_() {
  uint8_t first[32], second[32];
  hkdf(this->ck_, nullptr, 0, first, second, nullptr);
  memcpy(this->send_, this->initiator_ ? first : second, 32);
  memcpy(this->receive_, this->initiator_ ? second : first, 32);
  crypto_wipe(first, 32);
  crypto_wipe(second, 32);
  crypto_wipe(this->secret_, 32);
  crypto_wipe(this->ck_, 32);
  crypto_wipe(this->k_, 32);
  this->ready_ = true;
}

/// ChaCha20-Poly1305 nach RFC 8439, Nummer wie bei Noise: 4 Nullbytes, dann 64 Bit
static void nonce_of(uint64_t number, uint8_t nonce[12]) {
  memset(nonce, 0, 4);
  for (int i = 0; i < 8; i++)
    nonce[4 + i] = (uint8_t) (number >> (8 * i));
}

static void lock(const uint8_t key[32], uint64_t number, const uint8_t *ad, size_t ad_len, const uint8_t *in, size_t len,
                 uint8_t *out) {
  uint8_t nonce[12];
  nonce_of(number, nonce);
  crypto_aead_ctx ctx;
  crypto_aead_init_ietf(&ctx, key, nonce);
  crypto_aead_write(&ctx, out, out + len, ad, ad_len, in, len);
  crypto_wipe(&ctx, sizeof(ctx));
}

static bool unlock(const uint8_t key[32], uint64_t number, const uint8_t *ad, size_t ad_len, const uint8_t *in,
                   size_t len, uint8_t *out) {
  if (len < NoiseSession::TAG)
    return false;
  uint8_t nonce[12], tag[NoiseSession::TAG];
  nonce_of(number, nonce);
  memcpy(tag, in + len - NoiseSession::TAG, NoiseSession::TAG);
  crypto_aead_ctx ctx;
  crypto_aead_init_ietf(&ctx, key, nonce);
  const bool ok = crypto_aead_read(&ctx, out, tag, ad, ad_len, in, len - NoiseSession::TAG) == 0;
  crypto_wipe(&ctx, sizeof(ctx));
  return ok;
}

Bytes NoiseSession::write_handshake(const std::string &payload) {
  if (this->ready_ || this->step_ != (this->initiator_ ? 0 : 1))
    return {};
  Bytes out(32);
  crypto_x25519_public_key(out.data(), this->secret_);
  this->mix_hash_(out.data(), 32);
  if (this->with_key_)
    this->mix_key_(out.data(), 32);
  if (!this->initiator_ && !this->mix_dh_())
    return {};
  const auto *text = reinterpret_cast<const uint8_t *>(payload.data());
  if (this->has_k_) {
    out.resize(32 + payload.size() + TAG);
    lock(this->k_, this->n_++, this->h_, 32, text, payload.size(), out.data() + 32);
  } else {
    out.insert(out.end(), text, text + payload.size());
  }
  this->mix_hash_(out.data() + 32, out.size() - 32);
  if (++this->step_ == 2 || !this->initiator_)
    this->split_();
  return out;
}

bool NoiseSession::read_handshake(const uint8_t *data, size_t len, std::string *payload) {
  if (this->ready_ || this->step_ != (this->initiator_ ? 1 : 0) || len < 32)
    return false;
  this->step_ = 0xFF;  // nach einem Fehler geht es nicht weiter
  memcpy(this->remote_, data, 32);
  this->mix_hash_(data, 32);
  if (this->with_key_)
    this->mix_key_(data, 32);
  if (this->initiator_ && !this->mix_dh_())
    return false;
  const uint8_t *body = data + 32;
  const size_t body_len = len - 32;
  std::string text;
  if (this->has_k_) {
    if (body_len < TAG)
      return false;
    Bytes plain(body_len);
    if (!unlock(this->k_, this->n_++, this->h_, 32, body, body_len, plain.data()))
      return false;
    text = str(plain.data(), body_len - TAG);
  } else {
    text = str(body, body_len);
  }
  this->mix_hash_(body, body_len);
  if (payload != nullptr)
    *payload = text;
  this->step_ = 1;
  if (this->initiator_)
    this->split_();
  return true;
}

void NoiseSession::seal(uint64_t number, const uint8_t *in, size_t len, uint8_t *out) const {
  lock(this->send_, number, nullptr, 0, in, len, out);
}

bool NoiseSession::open(uint64_t number, const uint8_t *in, size_t len, uint8_t *out) const {
  return this->ready_ && unlock(this->receive_, number, nullptr, 0, in, len, out);
}

// ---------------------------------------------------------------------
//  WLAN
// ---------------------------------------------------------------------
bool SecureSocket::raw_send(int sock, const void *data, size_t len) {
  const auto *p = static_cast<const uint8_t *>(data);
  while (len > 0) {
    const int n = ::send(sock, p, len, MSG_NOSIGNAL);
    if (n <= 0)
      return false;
    p += n;
    len -= n;
  }
  return true;
}

bool SecureSocket::read_exact_(uint8_t *out, size_t len) {
  while (len > 0) {
    if (this->deadline_ != 0 && (int32_t) (millis() - this->deadline_) >= 0)
      return false;
    const int n = ::recv(this->sock_, out, len, 0);
    if (n <= 0)
      return false;
    out += n;
    len -= n;
  }
  return true;
}

bool SecureSocket::accept(const std::string &key, uint32_t deadline, Answer &answer) {
  answer = ACCEPTED;
  this->deadline_ = deadline;
  uint8_t hello[NoiseSession::HANDSHAKE];
  if (!this->read_exact_(hello, sizeof(hello)))
    return false;
  auto session = std::make_unique<NoiseSession>(false, key, NoiseSession::WIFI);
  if (key.empty() || !session->read_handshake(hello, sizeof(hello))) {
    answer = DENIED;
    return false;
  }
  Bytes reply = session->write_handshake();
  if (!session->ready())
    return false;
  reply.insert(reply.begin(), ACCEPTED);
  if (!raw_send(this->sock_, reply.data(), reply.size()))
    return false;
  this->session_ = std::move(session);
  return true;
}

void SecureSocket::refuse(Answer answer) {
  const uint8_t byte = answer;
  raw_send(this->sock_, &byte, 1);
}

bool SecureSocket::connect(const std::string &key, Answer &answer) {
  answer = ACCEPTED;
  auto session = std::make_unique<NoiseSession>(true, key, NoiseSession::WIFI);
  Bytes hello = session->write_handshake();
  hello.insert(hello.begin(), MAGIC, MAGIC + 4);
  uint8_t reply[1 + NoiseSession::HANDSHAKE];
  if (key.empty() || !raw_send(this->sock_, hello.data(), hello.size()) || !this->read_exact_(reply, 1))
    return false;
  if (reply[0] != ACCEPTED) {
    answer = reply[0] == LOCKED || reply[0] == DENIED ? (Answer) reply[0] : OTHER;
    return false;
  }
  if (!this->read_exact_(reply + 1, NoiseSession::HANDSHAKE))
    return false;
  if (!session->read_handshake(reply + 1, NoiseSession::HANDSHAKE)) {
    answer = DENIED;
    return false;
  }
  this->session_ = std::move(session);
  return true;
}

bool SecureSocket::patient_send_(const uint8_t *data, size_t len) {
  uint32_t since = millis();
  while (len > 0) {
    const int n = ::send(this->sock_, data, len, MSG_NOSIGNAL);
    if (n > 0) {
      data += n;
      len -= n;
      since = millis();
      continue;
    }
    if (n == 0 || (errno != EAGAIN && errno != EWOULDBLOCK) || millis() - since >= this->send_limit_ms_ ||
        (this->send_go_ && !this->send_go_()))
      return false;
  }
  return true;
}

bool SecureSocket::send_all(const void *data, size_t len) {
  if (this->session_ == nullptr)
    return this->patient_send_(static_cast<const uint8_t *>(data), len);
  const auto *p = static_cast<const uint8_t *>(data);
  while (len > 0) {
    const size_t n = std::min(len, MAX_CHUNK);
    const size_t box = n + NoiseSession::TAG;
    this->out_.resize(2 + box);
    this->out_[0] = box >> 8;
    this->out_[1] = box & 0xFF;
    this->session_->seal(this->sent_++, p, n, this->out_.data() + 2);
    if (!this->patient_send_(this->out_.data(), this->out_.size()))
      return false;
    p += n;
    len -= n;
  }
  return true;
}

int SecureSocket::receive(void *out, size_t len) {
  if (this->session_ == nullptr) {
    if (this->deadline_ != 0 && (int32_t) (millis() - this->deadline_) >= 0)
      return -1;
    return ::recv(this->sock_, out, len, 0);
  }
  while (this->have_ == 0) {
    uint8_t head[2];
    if (!this->read_exact_(head, 2))
      return -1;
    const size_t box = (size_t) head[0] << 8 | head[1];
    if (box < NoiseSession::TAG || box > MAX_CHUNK + NoiseSession::TAG)
      return -1;
    this->in_.resize(box);
    if (!this->read_exact_(this->in_.data(), box) ||
        !this->session_->open(this->received_++, this->in_.data(), box, this->in_.data()))
      return -1;
    this->at_ = 0;
    this->have_ = box - NoiseSession::TAG;
  }
  const size_t n = std::min(len, this->have_);
  memcpy(out, this->in_.data() + this->at_, n);
  this->at_ += n;
  this->have_ -= n;
  return n;
}

// ---------------------------------------------------------------------
//  Bluetooth
// ---------------------------------------------------------------------
/// Je Kanal ein eigener Nummernkreis, damit ein wartendes Tonpaket keine Meldung aufhaelt
static uint64_t number_of(PacketCipher::Channel channel, uint32_t number) { return (uint64_t) channel << 56 | number; }

Bytes PacketCipher::seal(const NoiseSession &session, Channel channel, const uint8_t *data, size_t len) {
  const uint32_t number = this->next_send_[channel];
  if (!session.ready() || number == UINT32_MAX)
    return {};  // nie eine Nummer zweimal benutzen
  this->next_send_[channel]++;
  Bytes out(OVERHEAD + len);
  out[0] = DATA;
  for (int i = 0; i < 4; i++)
    out[1 + i] = (uint8_t) (number >> (8 * i));
  session.seal(number_of(channel, number), data, len, out.data() + 5);
  return out;
}

bool PacketCipher::open(const NoiseSession &session, Channel channel, const uint8_t *data, size_t len, Bytes &out) {
  if (len < OVERHEAD || data[0] != DATA)
    return false;
  const uint32_t number = data[1] | (uint32_t) data[2] << 8 | (uint32_t) data[3] << 16 | (uint32_t) data[4] << 24;
  if (number < this->next_receive_[channel] || number == UINT32_MAX)
    return false;  // schon gesehen
  out.resize(len - 5);
  if (!session.open(number_of(channel, number), data + 5, len - 5, out.data()))
    return false;
  out.resize(len - OVERHEAD);
  this->next_receive_[channel] = number + 1;
  return true;
}

}  // namespace esphome::babyphone
