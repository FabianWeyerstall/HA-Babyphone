#include "station.h"

#include "esphome/core/hal.h"

#include <algorithm>

namespace esphome::elternstation {

void Station::begin(StationPort *port, BabyRadio *radio, const Settings &settings, const Target &target) {
  this->port_ = port;
  this->radio_ = radio;
  this->settings_ = settings;
  this->target_ = target;
  this->port_->set_volume(settings.volume);
  if (settings.mode != Mode::PARENT)
    return;
  this->radio_->set_target(target);
  this->client_.set_target(target.name, target.key, target.address);
}

void Station::set_target(const Target &target) {
  this->target_ = target;
  this->port_->save(target);
  this->history_.clear();
  this->alarm_ = Alarm::NONE;
  this->listen(false);
  this->radio_->set_target(target);
  this->client_.set_target(target.name, target.key, target.address);
}

void Station::end_search() {
  const auto pairing = this->radio_->pairing();
  if (this->has_target() && (pairing == BabyRadio::Pairing::SEARCHING || pairing == BabyRadio::Pairing::FOUND ||
                             pairing == BabyRadio::Pairing::BUTTON))
    this->radio_->stop_pairing();
}

void Station::choose_mode(Mode mode) {
  if (mode == this->settings_.mode)
    return;
  this->settings_.mode = mode;
  this->save_();
  this->port_->restart();  // Mikrofon, Server und Bluetooth starten je nach Rolle anders
}

void Station::set_volume(uint8_t percent, bool store) {
  this->settings_.volume = std::min<uint8_t>(percent, 100);
  this->port_->set_volume(this->settings_.volume);
  if (store)
    this->save_();
}
void Station::next_react() {
  this->settings_.react = (React) (((uint8_t) this->settings_.react + 1) % 3);
  this->save_();
}
static constexpr struct {
  uint8_t volume;
  const char *name;
} TONES[] = {{0, "Aus"}, {25, "Leise"}, {60, "Mittel"}, {100, "Laut"}};

const char *Station::tone_name() const {
  for (const auto &tone : TONES) {
    if (this->settings_.volume <= tone.volume)
      return tone.name;
  }
  return TONES[3].name;
}
void Station::next_tone() {
  uint8_t next = 0;
  for (const auto &tone : TONES) {
    if (tone.volume > this->settings_.volume) {
      next = tone.volume;
      break;
    }
  }
  this->set_volume(next, true);
  this->port_->play(Tone::SAMPLE);
}
void Station::next_brightness() {
  this->settings_.brightness = (this->settings_.brightness + 1) % 3;
  this->save_();
}
void Station::next_off_after() {
  this->settings_.off_after = (this->settings_.off_after + 1) % 5;
  this->save_();
}
void Station::next_link() {
  this->settings_.link = (LinkMode) (((uint8_t) this->settings_.link + 1) % 3);
  this->save_();
}
uint32_t Station::off_after_ms() const {
  static const uint8_t MINUTES[] = {1, 5, 15, 60, 1};
  return MINUTES[this->settings_.off_after % 5] * 60000u;
}
const char *Station::off_after_name() const {
  static const char *const NAMES[] = {"1 Minute", "5 Minuten", "15 Minuten", "60 Minuten", "Immer an"};
  return NAMES[this->settings_.off_after % 5];
}

float Station::level() { return this->settings_.mode == Mode::BABY ? this->port_->baby_level() : this->client_.level(); }
float Station::threshold() {
  return this->settings_.mode == Mode::BABY ? this->port_->baby_threshold() : this->client_.threshold();
}
void Station::set_threshold(float db) {
  if (this->settings_.mode == Mode::BABY) {
    this->port_->set_baby_threshold(db);
  } else if (this->client_.link() != Link::CONNECTED) {
    return;  // sonst zeigte das Display einen Wert, den das Babyphone nicht kennt
  } else if (this->radio_->is_up()) {
    this->client_.show_threshold(db);
    this->radio_->request_threshold(db);
  } else {
    this->client_.request_threshold(db);
  }
}
bool Station::sound_now() {
  return this->settings_.mode == Mode::BABY ? this->port_->baby_sound() : this->client_.sound_now();
}
bool Station::mic_ok() {
  return this->settings_.mode == Mode::BABY ? this->port_->baby_mic_ok() : this->client_.mic_ok();
}

void Station::remember_(HistoryRow::Kind kind, uint32_t at_ms, float db) {
  this->history_.push_front({kind, at_ms, db});
  if (this->history_.size() > MAX_HISTORY)
    this->history_.pop_back();
}

std::string Station::when(uint32_t at_ms, uint32_t now) {
  const std::string clock = this->port_->clock(at_ms);
  if (!clock.empty())
    return clock;
  // Der Netzwerk-Task kann eine Spur voraus sein, dann liefe die Differenz unter
  const uint32_t minutes = at_ms - now < 60000 ? 0 : (now - at_ms) / 60000;
  if (minutes < 1)
    return "jetzt";
  return minutes < 60 ? std::to_string(minutes) + " min" : std::to_string(minutes / 60) + " h";
}

void Station::listen(bool on) {
  this->direct_ = false;
  if (on == this->listening_)
    return;
  this->listening_ = on;
  this->unheard_ = false;
  if (on) {
    this->client_.forget_audio();
    this->dismiss();
  } else {
    this->sound_known_ = this->sound_known_ || this->client_.sound_now();
    this->port_->stop_audio();
  }
}

void Station::start_range() {
  this->listen(false);
  this->range_.start(millis());
}

void Station::dismiss() {
  if (this->alarm_ == Alarm::LOST || this->alarm_ == Alarm::MIC) {
    (this->alarm_ == Alarm::LOST ? this->lost_dismissed_ : this->mic_dismissed_) = true;
    this->dismissed_at_ = millis();
  }
  if (this->alarm_ == Alarm::SOUND)
    this->sound_known_ = true;
  this->alarm_ = Alarm::NONE;
}

void Station::raise_(Alarm alarm, uint32_t now, float db) {
  if (alarm != Alarm::SOUND && this->alarm_ == Alarm::SOUND)
    this->sound_known_ = true;
  // Bis zum Abriss galt der letzte Pegel weiter. Ist es nach dem Verbinden laut, soll es sich gleich melden.
  if (alarm == Alarm::LOST)
    this->last_loud_ = now - NEW_CRY_MS;
  this->alarm_ = alarm;
  this->alarm_at_ = now;
  this->alarm_db_ = db;
  this->last_tone_ = now;
  if (alarm == Alarm::SOUND) {
    this->last_loud_ = now;
    this->sound_known_ = false;
  }
  // "Nur Licht" gilt fuer Geraeusche. Eine fehlende Verbindung soll man trotzdem hoeren, ausser bei Lautstaerke 0.
  if (alarm != Alarm::SOUND) {
    this->port_->play(Tone::WARNING);
  } else if (this->rings_()) {
    this->port_->play(Tone::SOUND);
  }
}

/// Das Babyphone gibt es an App und Home Assistant weiter
void Station::report_battery_(uint32_t now) {
  if (this->client_.link() != Link::CONNECTED) {
    this->battery_told_ = false;  // nach einem Neustart weiss es nichts mehr
    return;
  }
  babyphone::Battery battery;
  if (!this->port_->battery_report(battery))
    return;
  const uint32_t since = now - this->battery_told_at_;
  const bool plug = battery.power != this->told_battery_.power;
  if (this->battery_told_ && !plug && since < (battery.same(this->told_battery_) ? BATTERY_EVERY_MS : BATTERY_PAUSE_MS))
    return;
  battery.id = app_number();
  this->battery_told_ = true;
  this->battery_told_at_ = now;
  this->told_battery_ = battery;
  if (this->via_bluetooth()) {
    this->radio_->report_battery(battery.query());
  } else {
    this->client_.report_battery(battery.query());
  }
}

void Station::loop(uint32_t now) {
  if (this->settings_.mode != Mode::PARENT)
    return;

  // Weg waehlen, zweimal je Sekunde
  if (now - this->last_policy_ >= 500) {
    this->last_policy_ = now;
    const bool changing = this->port_->is_changing_wifi();
    this->policy_.update(now, this->settings_.link, this->port_->has_wifi(), this->radio_->is_up(),
                         this->radio_->rssi(), this->client_.is_wifi_up(),
                         changing || !this->port_->ssid().empty());
    this->radio_->set_enabled(this->policy_.ble_wanted() || this->range_.running());
    // Beim Messen soll es zugehen wie nachts: Das WLAN teilt sich die Antenne mit Bluetooth und ist dann aus
    const bool wifi = this->policy_.wifi_on() && !(this->range_.running() && this->radio_->is_up());
    this->port_->set_wifi(wifi || changing);
    this->client_.set_wifi_allowed((wifi || changing) && !this->port_->ssid().empty());
  }
  if (this->radio_->is_up()) {
    // Fuers WLAN gedacht, aber Bluetooth stand zuerst
    const float wanted = this->client_.take_wanted_threshold();
    if (wanted > 0)
      this->radio_->request_threshold(wanted);
  }
  this->report_battery_(now);
  const bool ble = this->via_bluetooth();
  this->range_.update(now, this->radio_->is_up(), this->radio_->rssi(), this->radio_->is_busy());
  this->radio_->set_listening((this->listening_ && ble) || this->range_.running());
  this->client_.set_listening(this->listening_ && !ble);
  this->client_.check_lost();

  BabyEvent e{};
  while (this->client_.pop_event(e)) {
    switch (e.kind) {
      case BabyEvent::SOUND:
        this->remember_(HistoryRow::SOUND, e.at_ms, e.db);
        if (!e.fresh)
          break;
        this->last_sound_ = now;
        if (this->is_hearing())
          break;  // man hoert es ja schon
        if (this->listening_) {
          if (!this->unheard_) {
            this->unheard_ = true;
            this->unheard_at_ = now;
          }
          this->unheard_db_ = e.db;
        } else if (this->settings_.react == React::AUDIO && this->settings_.volume > 0) {
          this->listen(true);
          this->direct_ = true;
          this->unheard_ = true;
          this->unheard_at_ = now;
          this->unheard_db_ = e.db;
        } else if (this->alarm_ == Alarm::SOUND && now - this->alarm_at_ < 2000) {
          this->alarm_db_ = e.db;  // eben schon am Pegel erkannt, nicht zweimal klingeln
        } else {
          this->raise_(Alarm::SOUND, now, e.db);
        }
        break;
      case BabyEvent::OFFLINE:
        this->absent_ = this->never_connected();
        this->remember_(this->absent_ ? HistoryRow::ABSENT : HistoryRow::OFFLINE, e.at_ms, 0);
        this->lost_dismissed_ = false;
        this->raise_(Alarm::LOST, now, 0);
        break;
      case BabyEvent::ONLINE:
        this->remember_(this->absent_ ? HistoryRow::FOUND : HistoryRow::ONLINE, e.at_ms, 0);
        this->absent_ = false;
        this->lost_dismissed_ = false;
        if (this->alarm_ == Alarm::LOST)
          this->alarm_ = Alarm::NONE;
        break;
      case BabyEvent::MIC_FAILED:
        this->remember_(HistoryRow::MIC, e.at_ms, 0);
        this->raise_(Alarm::MIC, now, 0);
        break;
    }
  }

  // Bricht der Ton mitten im Weinen ab, gilt das Geraeusch auch nicht mehr als gehoert
  if (this->listening_ && !this->unheard_ && !this->is_hearing() && this->client_.sound_now()) {
    this->unheard_ = true;
    this->unheard_at_ = now;
    this->unheard_db_ = this->client_.level();
  }
  // Mithoeren ist nur ein Wunsch. Kommt kein Ton an, muss das Geraeusch trotzdem gemeldet werden.
  if (this->unheard_ && this->is_hearing()) {
    this->unheard_ = false;
  } else if (this->unheard_ && (now - this->unheard_at_ >= UNHEARD_MS || this->settings_.volume == 0)) {
    this->listen(false);
    this->raise_(Alarm::SOUND, now, this->unheard_db_);
  }
  // Eine Geraeuschmeldung kann die Warnung verdraengt haben, dann kommt sie sofort wieder, sonst als Erinnerung
  if (this->alarm_ == Alarm::NONE && this->client_.link() == Link::LOST &&
      (!this->lost_dismissed_ || (int32_t) (now - this->dismissed_at_) >= (int32_t) REMIND_LOST_MS)) {
    const uint32_t since = this->alarm_at_;
    this->raise_(Alarm::LOST, now, 0);
    this->alarm_at_ = since;
  }

  if (this->alarm_ == Alarm::LOST && this->client_.link() == Link::CONNECTED)
    this->alarm_ = Alarm::NONE;
  // Ein Abriss kann die Mikrofonwarnung verdraengt haben. Solange es stumm ist, muss sie wiederkommen.
  if (this->client_.mic_ok()) {
    this->mic_dismissed_ = false;
  } else if (this->alarm_ == Alarm::NONE && this->client_.link() == Link::CONNECTED &&
             (!this->mic_dismissed_ || (int32_t) (now - this->dismissed_at_) >= (int32_t) REMIND_LOST_MS)) {
    this->raise_(Alarm::MIC, now, 0);
  }

  if (this->client_.sound_now())
    this->last_sound_ = now;
  if (this->direct_ && now - this->last_sound_ > DIRECT_AFTER_MS)
    this->listen(false);

  if (this->client_.sound_now() && this->client_.level() >= this->client_.threshold()) {
    // Bis 10 s nach dem letzten lauten Moment ist es fuer das Babyphone dasselbe Geraeusch, und bei Dauerton meldet es
    // sich nur jede Minute. Nach OK, nach dem Mithoeren und nach einem Abriss bliebe es hier sonst so lange still.
    if (this->sound_known_ && this->alarm_ == Alarm::NONE && !this->listening_ &&
        now - this->last_loud_ >= NEW_CRY_MS)
      this->raise_(Alarm::SOUND, now, this->client_.level());
    this->last_loud_ = now;
  }
  this->just_loud_ = this->last_loud_ != 0 && now - this->last_loud_ < BLINK_AFTER_MS;

  if (this->alarm_ == Alarm::SOUND) {
    if (this->rings_() && this->client_.sound_now() && now - this->last_tone_ > REPEAT_TONE_MS) {
      this->last_tone_ = now;
      this->port_->play(Tone::SOUND);
    }
    if (now - this->last_sound_ > CALM_CLOSE_MS)
      this->alarm_ = Alarm::NONE;
  } else if (this->alarm_ == Alarm::MIC && this->client_.mic_ok()) {
    this->alarm_ = Alarm::NONE;
  } else if (this->alarm_ != Alarm::NONE && now - this->last_tone_ > REPEAT_LOST_MS) {
    this->last_tone_ = now;
    this->port_->play(Tone::WARNING);
  }
}

Links Station::links() {
  Links links;
  auto &port = *this->port_;
  links.is_baby = this->settings_.mode == Mode::BABY;
  const uint8_t wifi = links.is_baby ? port.baby_wifi_peers() : 0, ble = links.is_baby ? port.baby_bluetooth_peers() : 0;
  links.peers = wifi + ble;
  const bool connected = !links.is_baby && this->client_.link() == Link::CONNECTED;
  if (port.has_wifi() && port.is_wifi_on())
    links.wifi = port.ssid().empty() ? LinkState::DOWN : LinkState::USED;
  if (links.wifi == LinkState::USED)
    links.wifi_bars = this->signal_.update(port.wifi_rssi());
  if (links.is_baby ? port.baby_bluetooth() : this->settings_.link != LinkMode::WIFI_ONLY)
    links.bluetooth = ble > 0 || (connected && this->via_bluetooth()) ? LinkState::USED : LinkState::READY;
  const Vpn vpn = port.vpn();
  links.tunnel = vpn == Vpn::UP ? LinkState::USED : vpn == Vpn::ON ? LinkState::READY : LinkState::OFF;
  return links;
}

}  // namespace esphome::elternstation
