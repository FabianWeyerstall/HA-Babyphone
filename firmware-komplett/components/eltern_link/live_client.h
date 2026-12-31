#pragma once
// Elternstation-Seite der dauerhaften Bluetooth-Verbindung (Sprache: protokoll/live_protocol.h).
// Alle Aufrufe kommen aus der Hauptschleife.

#include "../protokoll/live_protocol.h"

#include <functional>
#include <memory>

namespace esphome::elternstation {

class LiveClient {
 public:
  enum class State : uint8_t { DOWN, GREETING, UP, REFUSED };

  using Send = std::function<void(const std::vector<uint8_t> &part)>;
  using Line = std::function<void(const std::string &line)>;
  using Audio = std::function<void(const int16_t *samples, size_t count)>;

  void begin(Send send, Line line, Audio audio) {
    this->send_ = std::move(send);
    this->line_ = std::move(line);
    this->audio_ = std::move(audio);
  }
  /// Verbunden und beide Benachrichtigungen bestellt
  void start(const std::string &key, size_t payload);
  void stop();
  void on_events(const uint8_t *data, size_t len);
  void on_audio(const uint8_t *data, size_t len);

  void set_listening(bool on);
  /// Mithoeren abgelehnt, alle Plaetze sind belegt
  bool is_busy() const { return this->busy_; }
  /// Kommt trotz Mithoeren kein Ton (z. B. alle Plaetze belegt), regelmaessig noch einmal fragen
  void tick(uint32_t now);
  void request_threshold(float db);
  void report_battery(const std::string &query);
  /// Nur noch Meldungen und seltene Lebenszeichen (so macht es das gesperrte iPhone)
  void request_quiet(bool on);

  State state() const { return this->state_; }
  /// Warum abgelehnt: "off" (im Babyphone ausgeschaltet), "denied" oder "mtu"
  const std::string &reason() const { return this->reason_; }
  uint32_t lost_packets() const { return this->lost_; }

 protected:
  void write_(const std::string &text);
  void feed_(const uint8_t *data, size_t len);
  void handle_(const std::string &line);

  Send send_;
  Line line_;
  Audio audio_;
  State state_{State::DOWN};
  std::unique_ptr<babyphone::NoiseSession> noise_;
  babyphone::PacketCipher cipher_;
  std::string reason_;
  std::string buffer_;
  size_t payload_{20};
  bool listening_{false};
  bool busy_{false};
  bool got_audio_{false};
  uint32_t asked_at_{0};
  bool have_number_{false};
  uint16_t next_number_{0};
  uint32_t lost_{0};
  std::vector<int16_t> pcm_;
};

}  // namespace esphome::elternstation
