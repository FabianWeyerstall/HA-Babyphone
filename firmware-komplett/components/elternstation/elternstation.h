#pragma once
#include "esphome/core/defines.h"
// Das Display als Geraet: verbindet Station und Ui mit WLAN, Bluetooth, Lautsprecher, Akku und Uhr.

#ifdef USE_ESP32

#include "../eltern_link/parent_ble.h"
#include "playback.h"
#include "lipo.h"
#include "pmic.h"
#include "station.h"
#ifdef USE_STATION_LANDSCAPE
#include "ui_quer.h"
#else
#include "ui.h"
#ifdef USE_PICTURE
#define USE_STATION_PICTURE
#include "picture_loader.h"
#endif
#endif

#include "esphome/components/audio_stream/audio_stream.h"
#include "esphome/components/babyphone/babyphone.h"
#include "esphome/components/time/real_time_clock.h"
#include "esphome/core/automation.h"
#include "esphome/core/component.h"
#include "esphome/core/preferences.h"

namespace esphome::elternstation {

#ifdef USE_STATION_LANDSCAPE
using StationUi = UiQuer;
#else
using StationUi = Ui;
#endif

class ElternstationComponent final : public Component, public StationPort {
 public:
  // Vor babyphone und audio_stream: Die Rolle entscheidet, was dort ueberhaupt startet
  float get_setup_priority() const override { return setup_priority::DATA; }
  void setup() override;
  void loop() override;
  void dump_config() override;

  void set_stream(audio_stream::AudioStreamComponent *stream) { this->stream_ = stream; }
  void set_babyphone(babyphone::BabyphoneComponent *baby) { this->baby_ = baby; }
  void set_radio(ParentBle *radio) { this->radio_ = radio; }
#ifdef USE_STATION_SPEAKER
  void set_speaker(speaker::Speaker *speaker) { this->speaker_ = speaker; }
#endif
#ifdef USE_STATION_PMIC
  void set_pmic(Pmic *pmic) { this->pmic_ = pmic; }
#endif
#ifdef USE_STATION_PICTURE
  void set_picture(bild::PictureStore *own) { this->own_picture_ = own; }
#endif
  void set_time(time::RealTimeClock *time) { this->time_ = time; }
  void add_brightness_trigger(Trigger<float> *t) { this->brightness_trigger_ = t; }
  void add_amplifier_trigger(Trigger<bool> *t) { this->amplifier_trigger_ = t; }
  void add_tone_trigger(Trigger<bool, float> *t) { this->tone_trigger_ = t; }

  /// Taste am Gehaeuse: weckt das Display
  void wake() { this->ui_.wake(); }
#ifdef USE_STATION_LANDSCAPE
  void button_top(bool down) {
    if (!this->ignore_top_)
      this->ui_.top_button(down);
  }
  void button_bottom() { this->ui_.bottom(); }
  /// Ganz am Anfang aufrufen, vor safe_mode: Wer die Taste beim Einschalten nur kurz beruehrt, legt das Geraet gleich
  /// wieder schlafen. Das soll dort nicht als missglueckter Start zaehlen und nichts in den Flash schreiben.
  static void check_wake(int button, int power);
  /// Ausschalten: Taste, die wieder einschaltet, und Pin fuer den Strom des Displays (-1: keiner)
  void set_power_off(int button, int power) { this->power_button_ = button, this->power_pin_ = power; }
  /// Laeuft als Letztes vor dem Ausschalten, danach geht nur noch der Strom weg
  void set_power_off_trigger(Trigger<> *trigger) { this->power_off_trigger_ = trigger; }
  bool can_power_off() override { return this->power_button_ >= 0; }
  void power_off() override;
#endif
  Station &station() { return this->station_; }

  // StationPort
  void save(const Settings &settings) override;
  void save(const Target &target) override;
  void restart() override;
  void set_wifi(bool on) override;
  bool has_wifi() override { return this->baby_->has_networks(); }
  bool is_wifi_on() override;
  bool is_changing_wifi() override { return this->baby_->is_changing_wifi(); }
  std::string ssid() override;
  float wifi_rssi() override;
  /// Gemessene Versorgung in Volt, fuer Displays ohne Stromchip
  void set_battery_voltage(float volt);
  int battery() override { return this->battery_; }
  bool battery_missing() override { return this->lipo_.missing(); }
  bool charging() override { return this->charging_; }
  std::string clock(uint32_t at_ms) override;
  Vpn vpn() override;
  void set_vpn(bool on) override;
  void set_volume(uint8_t percent) override;
  void play(Tone tone) override;
  bool has_buzzer() override { return this->tone_trigger_ != nullptr; }
  void stop_audio() override;
  std::string own_name() override;
  float baby_level() override { return this->stream_->get_shown_level_db(); }
  float baby_threshold() override { return this->stream_->get_sound_threshold(); }
  void set_baby_threshold(float db) override { this->stream_->request_threshold(db); }
  bool baby_sound() override { return this->stream_->is_sound_active(); }
  bool baby_mic_ok() override { return strcmp(this->stream_->mic_state(), "ok") == 0; }
  bool baby_claimed() override { return this->baby_->is_claimed(); }
  uint8_t baby_listeners() override { return this->stream_->listener_count(); }
  uint8_t baby_wifi_peers() override { return this->baby_->wlan_server().event_clients(); }
  uint8_t baby_bluetooth_peers() override { return this->baby_->live_sessions(); }
  bool baby_bluetooth() override { return this->baby_->is_live(); }
  void set_baby_bluetooth(bool on) override { this->baby_->set_live(on); }
  void baby_test() override { this->stream_->play_test(1); }
  bool baby_pairing_time() override { return this->baby_->is_pairing_time(); }
  bool baby_pairing_wanted() override { return this->baby_->is_pairing_wanted(); }

 protected:
  float wifi_rssi_{0};
  uint32_t wifi_rssi_at_{0};
  void read_battery_();
  void update_battery_(const std::function<void()> &measure);
  Lipo lipo_;
  bool lipo_ready_{false};
  ESPPreferenceObject lipo_pref_;
  void keep_address_();

  audio_stream::AudioStreamComponent *stream_{nullptr};
  babyphone::BabyphoneComponent *baby_{nullptr};
  ParentBle *radio_{nullptr};
#ifdef USE_STATION_SPEAKER
  speaker::Speaker *speaker_{nullptr};
  Playback playback_;
#endif
#ifdef USE_STATION_PMIC
  Pmic *pmic_{nullptr};
#endif
#ifdef USE_STATION_PICTURE
  bild::PictureStore *own_picture_{nullptr};
  bild::PictureStore baby_picture_;  // Kopie vom Babyphone
  PictureLoader pictures_;
#endif
  time::RealTimeClock *time_{nullptr};
  Trigger<float> *brightness_trigger_{nullptr};
  Trigger<bool> *amplifier_trigger_{nullptr};
  Trigger<bool, float> *tone_trigger_{nullptr};

  Station station_;
  StationUi ui_;
  ESPPreferenceObject settings_pref_;
  ESPPreferenceObject target_pref_;
  ESPPreferenceObject address_pref_;
  uint32_t saved_address_{0};
  bool ui_ready_{false};
  uint32_t restart_at_{0};
#ifdef USE_STATION_LANDSCAPE
  int power_button_{-1}, power_pin_{-1};
  Trigger<> *power_off_trigger_{nullptr};
  bool ignore_top_{false};  // haelt noch vom Einschalten
#endif
  uint32_t last_battery_{0};
  int battery_{-1};
  bool charging_{false};
};

}  // namespace esphome::elternstation

#endif
