#pragma once
// Verschluesselung zwischen Babyphone, iPhone-App und Elternstation, ueber WLAN und Bluetooth.
//
// Benutzt das Noise-Protokoll (noiseprotocol.org, Revision 34) statt etwas Selbsterdachtem:
//   Noise_NNpsk0_25519_ChaChaPoly_SHA256  wenn beide den Schluessel des Babyphones kennen. Beide Seiten weisen sich
//                                         damit aus, und ein spaeter gestohlener Schluessel oeffnet alte Mitschnitte nicht.
//   Noise_NN_25519_ChaChaPoly_SHA256      beim Koppeln, um diesen Schluessel zu uebergeben. Mithoeren bringt nichts.
//                                         Wer sich genau dann als Babyphone ausgibt, wird aber nicht erkannt.
// X25519 und ChaCha20-Poly1305 kommen aus Monocypher (monocypher.org), geprueft gegen die Python-Bibliothek
// noiseprotocol (simulator/secure_test.py). Dasselbe in Swift: ios/Babyphone/Secure.swift.

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace esphome::babyphone {

using Bytes = std::vector<uint8_t>;

void secure_random(uint8_t *out, size_t len);
bool constant_time_equal(const std::string &a, const std::string &b);
std::string to_hex(const uint8_t *data, size_t len);
/// false bei ungerader Laenge oder fremden Zeichen
bool from_hex(const std::string &text, Bytes &out);
/// 32 Byte
std::string sha256(const std::string &message);
std::string hmac_sha256(const std::string &key, const std::string &message);

class NoiseSession {
 public:
  static constexpr size_t TAG = 16;
  static constexpr size_t HANDSHAKE = 32 + TAG;  // Nachricht ohne Inhalt, mit Schluessel
  /// Trennt die Wege: Eine Nachricht vom einen gilt nie auf dem anderen
  static constexpr const char *WIFI = "babyphone/wlan/1";
  static constexpr const char *BLUETOOTH = "babyphone/ble/1";
  static constexpr const char *SETUP = "babyphone/setup/1";
  static constexpr const char *PAIRING = "babyphone/pair/1";

  /// `key` leer: koppeln (NN), sonst mit gemeinsamem Schluessel (NNpsk0)
  NoiseSession(bool initiator, const std::string &key, const char *prologue);
  ~NoiseSession();
  NoiseSession(const NoiseSession &) = delete;
  NoiseSession &operator=(const NoiseSession &) = delete;

  /// Zuerst write (wer anfaengt) oder read (die Gegenseite), dann umgekehrt. Danach ist ready().
  Bytes write_handshake(const std::string &payload = "");
  bool read_handshake(const uint8_t *data, size_t len, std::string *payload = nullptr);
  bool ready() const { return this->ready_; }

  /// Eine Nummer darf je Richtung nur ein einziges Mal benutzt werden. `out` fasst len + TAG Bytes.
  void seal(uint64_t number, const uint8_t *in, size_t len, uint8_t *out) const;
  /// `out` fasst len - TAG Bytes und darf gleich `in` sein. false: gefaelscht oder beschaedigt.
  bool open(uint64_t number, const uint8_t *in, size_t len, uint8_t *out) const;

  /// Nur fuer Pruefungen mit festen Werten
  void use_test_secret(const uint8_t secret[32]);

 protected:
  void mix_hash_(const uint8_t *data, size_t len);
  void mix_key_(const uint8_t *data, size_t len);
  void mix_psk_(const uint8_t psk[32]);
  bool mix_dh_();
  void split_();

  bool initiator_;
  bool with_key_;
  bool ready_{false};
  uint8_t step_{0};
  uint8_t secret_[32];
  uint8_t remote_[32]{};
  uint8_t ck_[32];
  uint8_t h_[32];
  uint8_t k_[32]{};
  bool has_k_{false};
  uint64_t n_{0};
  uint8_t send_[32]{};
  uint8_t receive_[32]{};
};

/// TCP-Verbindung, auf Wunsch verschluesselt. Darueber laeuft dasselbe HTTP wie ohne.
///   Anfang   "BPN1", dann die erste Noise-Nachricht (48 Byte)
///   Antwort  1 Byte: 0 = angenommen, dann die zweite Nachricht (48 Byte); 1 = falscher Schluessel; 2 = gesperrt
///   Danach   je Paket Laenge (u16, groesstes Byte zuerst) und Inhalt, fortlaufend nummeriert ab 0
class SecureSocket {
 public:
  /// OTHER: Gegenseite ist ueberlastet oder spricht diese Sprache nicht (alte Firmware)
  enum Answer : uint8_t { ACCEPTED = 0, DENIED = 1, LOCKED = 2, OTHER = 3 };
  static constexpr const char *MAGIC = "BPN1";
  static constexpr size_t MAX_CHUNK = 1024;

  explicit SecureSocket(int sock) : sock_(sock) {}
  int sock() const { return this->sock_; }
  bool is_secure() const { return this->session_ != nullptr; }

  /// Als Babyphone, nachdem MAGIC schon gelesen ist. DENIED: Gegenseite kennt den Schluessel nicht.
  /// Geantwortet wird nur bei ACCEPTED. `deadline` (millis) gilt fuer das ganze Aushandeln.
  bool accept(const std::string &key, uint32_t deadline, Answer &answer);
  void refuse(Answer answer);
  /// Als Elternstation
  bool connect(const std::string &key, Answer &answer);

  bool send_all(const void *data, size_t len);
  /// Bei einem Sendezeitlimit am Socket (SO_SNDTIMEO) so lange weiter versuchen, wie `go` es erlaubt, hoechstens
  /// `limit_ms` ohne Fortschritt. Ohne diesen Aufruf ist nach dem ersten Zeitlimit Schluss.
  void set_send_patience(uint32_t limit_ms, std::function<bool()> go = nullptr) {
    this->send_limit_ms_ = limit_ms;
    this->send_go_ = std::move(go);
  }
  bool send_text(const std::string &text) { return this->send_all(text.data(), text.size()); }
  /// Wie recv(): 0 = geschlossen, < 0 = Fehler oder Zeit abgelaufen
  int receive(void *out, size_t len);
  /// Gesamtfrist fuer alles Weitere, 0 = keine
  void set_deadline(uint32_t deadline) { this->deadline_ = deadline; }

  static bool raw_send(int sock, const void *data, size_t len);

 protected:
  bool read_exact_(uint8_t *out, size_t len);

  int sock_;
  uint32_t deadline_{0};
  bool patient_send_(const uint8_t *data, size_t len);
  uint32_t send_limit_ms_{0};
  std::function<bool()> send_go_;
  std::unique_ptr<NoiseSession> session_;
  uint64_t sent_{0}, received_{0};
  Bytes out_, in_;
  size_t at_{0}, have_{0};  // schon entschluesselt, noch nicht abgeholt
};

/// Verschluesselte Bluetooth-Pakete: Kennung (1 Byte), Nummer (u32, kleinstes Byte zuerst), Inhalt, Pruefsumme.
/// Pakete duerfen verloren gehen, aber nie doppelt oder in falscher Reihenfolge gelten.
class PacketCipher {
 public:
  enum Kind : uint8_t { REASON = 0x00, HANDSHAKE = 0x11, DATA = 0x12 };
  enum Channel : uint8_t { CONTROL = 1, EVENTS = 2, AUDIO = 3 };
  static constexpr size_t OVERHEAD = 1 + 4 + NoiseSession::TAG;
  /// Kleiner geht es nicht: Die Noise-Nachricht muss in ein Paket passen
  static constexpr size_t MIN_PAYLOAD = 1 + NoiseSession::HANDSHAKE;

  Bytes seal(const NoiseSession &session, Channel channel, const uint8_t *data, size_t len);
  bool open(const NoiseSession &session, Channel channel, const uint8_t *data, size_t len, Bytes &out);
  void reset() { *this = PacketCipher{}; }

 protected:
  uint32_t next_send_[4]{};
  uint32_t next_receive_[4]{};
};

}  // namespace esphome::babyphone
