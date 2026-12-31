#include "elternstation.h"

#ifdef USE_ESP32

#include "esphome/components/wifi/wifi_component.h"
#include "esphome/core/application.h"
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"

#include <driver/gpio.h>
#include <driver/rtc_io.h>
#include <esp_sleep.h>
#include <esp_system.h>

#include <mdns.h>

namespace esphome::elternstation {

static const char *const TAG = "elternstation";

static constexpr uint32_t BATTERY_EVERY_MS = 2000;  // so bald soll man das Einstecken sehen
/// Letzte Adresse des Babyphones im WLAN. Mit Namen, damit sie nach dem Koppeln eines anderen nicht mehr gilt.
struct KnownAddress {
  char name[sizeof(Target::name)]{};
  uint32_t address{0};
} __attribute__((packed));

static constexpr uint32_t RESTART_DELAY_MS = 400;  // Einstellungen erst sicher ablegen, Bildschirm noch zeichnen

/// "babyphone-a1b2c3" -> IPv4. Laeuft im Netzwerk-Task und darf warten.
static uint32_t find_address(const std::string &name) {
  esp_ip4_addr_t address{};
  return mdns_query_a(name.c_str(), 2000, &address) == ESP_OK ? address.addr : 0;
}

#ifdef USE_STATION_LANDSCAPE
static constexpr uint32_t WAKE_HOLD_MS = 1000;  // kuerzer gedrueckt, etwa in der Tasche: bleibt aus
static constexpr uint32_t SHUTDOWN_MS = 1000;

/// Tiefschlaf: Nur die Taste (oder RST) schaltet wieder ein, danach startet das Geraet neu
[[noreturn]] static void sleep(int button_pin, int power_pin) {
  const auto button = (gpio_num_t) button_pin;
  if (power_pin >= 0) {
    // Display und Licht stromlos, der Pin haelt das im Schlaf
    const auto power = (gpio_num_t) power_pin;
    gpio_hold_dis(power);
    gpio_reset_pin(power);
    gpio_set_direction(power, GPIO_MODE_OUTPUT);
    gpio_set_level(power, 0);
    gpio_hold_en(power);
  }
  esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
  rtc_gpio_pulldown_dis(button);
  rtc_gpio_pullup_en(button);
  esp_sleep_enable_ext0_wakeup(button, 0);
  esp_deep_sleep_start();
}

void ElternstationComponent::power_off() {
  ESP_LOGI(TAG, "Wird ausgeschaltet");
  App.safe_shutdown(SHUTDOWN_MS);
  if (this->power_off_trigger_ != nullptr)
    this->power_off_trigger_->trigger();
  sleep(this->power_button_, this->power_pin_);
}

void ElternstationComponent::check_wake(int button_pin, int power_pin) {
  if (esp_reset_reason() != ESP_RST_DEEPSLEEP)
    return;
  const auto button = (gpio_num_t) button_pin;
  rtc_gpio_deinit(button);
  gpio_set_direction(button, GPIO_MODE_INPUT);
  gpio_set_pull_mode(button, GPIO_PULLUP_ONLY);
  delay(10);
  int open = 0;
  for (uint32_t waited = 0; waited < WAKE_HOLD_MS; waited += 10) {
    open = gpio_get_level(button) != 0 ? open + 1 : 0;
    if (open >= 3)
      sleep(button_pin, power_pin);
    arch_feed_wdt();
    delay(10);
  }
  if (power_pin >= 0)
    gpio_hold_dis((gpio_num_t) power_pin);
}
#endif

void ElternstationComponent::setup() {
#ifdef USE_STATION_LANDSCAPE
  this->ignore_top_ = this->power_button_ >= 0 && esp_reset_reason() == ESP_RST_DEEPSLEEP;
#endif
  this->settings_pref_ = global_preferences->make_preference<Settings>(fnv1_hash("elternstation_settings_v1"), true);
  this->target_pref_ = global_preferences->make_preference<Target>(fnv1_hash("elternstation_target_v1"), true);
  Settings settings;
  Target target;
  if (!this->settings_pref_.load(&settings) || (uint8_t) settings.mode > 2 || (uint8_t) settings.react > 2)
    settings = Settings{};
  if (!this->target_pref_.load(&target))
    target = Target{};
  target.name[sizeof(target.name) - 1] = target.key[sizeof(target.key) - 1] = '\0';

  this->address_pref_ = global_preferences->make_preference<KnownAddress>(fnv1_hash("elternstation_address_v1"), true);

  const bool baby = settings.mode == Mode::BABY;
  this->stream_->set_active(baby);
  this->baby_->set_parent_station(!baby);

  this->radio_->begin(
      &this->station_.client(),
      [this](const int16_t *samples, size_t n) {
        this->station_.note_bluetooth_audio(n);
        if (!this->station_.is_listening())
          return;  // kommt nur fuer den Reichweitentest
#ifdef USE_STATION_SPEAKER
        const auto *p = reinterpret_cast<const uint8_t *>(samples);
        for (size_t left = n * 2; left > 0;) {
          const size_t taken = this->playback_.feed(p, left, 0);
          if (taken == 0)
            break;  // Vorrat voll: lieber etwas auslassen als verzoegert hoeren
          p += taken;
          left -= taken;
        }
#endif
      },
      [this](const Target &target) { this->station_.set_target(target); }, App.get_name().c_str());
  this->station_.begin(this, this->radio_, settings, target);
#ifdef USE_STATION_PICTURE
  if (settings.mode == Mode::PARENT) {
    this->baby_picture_.begin("bild_kind");
    this->pictures_.begin(&this->station_.client(), &this->baby_picture_);
  } else if (baby && this->own_picture_ != nullptr) {
    this->pictures_.begin(this->own_picture_);
  }
#endif
  if (settings.mode != Mode::PARENT)
    return;
  KnownAddress known;
  if (this->address_pref_.load(&known) && strncmp(known.name, target.name, sizeof(known.name)) == 0) {
    this->saved_address_ = known.address;
    this->station_.client().set_told_address(known.address);
  }
#ifdef USE_STATION_SPEAKER
  if (!this->playback_.begin(this->speaker_, [this](bool on) {
        if (this->amplifier_trigger_ != nullptr)
          this->amplifier_trigger_->trigger(on);
      }, [this](bool silent) { this->station_.client().note_audio(silent); })) {
    ESP_LOGE(TAG, "Kein Speicher fuer den Ton");
    this->mark_failed();
    return;
  }
  this->station_.client().begin(
      find_address, [this](const uint8_t *data, size_t len) { return this->playback_.feed(data, len, 20); });
#else
  this->station_.client().begin(find_address, [](const uint8_t *data, size_t len) { return len; });
#endif
  if (!this->station_.has_target())
    this->radio_->start_pairing();
}

void ElternstationComponent::dump_config() {
  static const char *const MODES[] = {"noch nicht gewaehlt", "Babyphone", "Elternstation"};
  ESP_LOGCONFIG(TAG,
                "Display:\n"
                "  Rolle: %s\n"
                "  Babyphone gekoppelt: %s",
                MODES[(int) this->station_.settings().mode], YESNO(this->station_.has_target()));
}

void ElternstationComponent::loop() {
  const uint32_t now = millis();
  if (!this->ui_ready_) {
    // LVGL startet nach dieser Komponente
    this->ui_ready_ = true;
    this->ui_.begin(&this->station_, lv_screen_active(), [this](float level) {
      if (this->brightness_trigger_ != nullptr)
        this->brightness_trigger_->trigger(level);
    });
  }
  if (now - this->last_battery_ > BATTERY_EVERY_MS) {
    this->last_battery_ = now;
    this->read_battery_();
  }
  if (this->station_.settings().mode == Mode::PARENT) {
    this->radio_->tick(now);
    this->keep_address_();
#ifdef USE_STATION_SPEAKER
    this->playback_.loop();
#endif
  }
  this->station_.loop(now);
#ifdef USE_STATION_PICTURE
  if (this->pictures_.loop(now, this->station_.target_name(), this->ui_.background_settled()))
    this->ui_.set_background(this->pictures_.image());
#endif
#ifdef USE_STATION_LANDSCAPE
  if (this->ignore_top_ && gpio_get_level((gpio_num_t) this->power_button_) != 0)
    this->ignore_top_ = false;
#endif
  this->ui_.loop(now);
  if (this->restart_at_ != 0 && (int32_t) (now - this->restart_at_) >= 0)
    App.safe_reboot();
}

void ElternstationComponent::keep_address_() {
  // Nur bei Aenderungen schreiben, der Flash haelt nicht beliebig viele aus
  const uint32_t address = this->station_.client().told_address();
  if (address == 0 || address == this->saved_address_)
    return;
  this->saved_address_ = address;
  KnownAddress known;
  strncpy(known.name, this->station_.target_name().c_str(), sizeof(known.name) - 1);
  known.address = address;
  this->address_pref_.save(&known);
}

void ElternstationComponent::update_battery_(const std::function<void()> &measure) {
  if (!this->lipo_ready_) {
    this->lipo_ready_ = true;
    this->lipo_pref_ = global_preferences->make_preference<Lipo::Cell>(fnv1_hash("elternstation_akku_v1"), true);
    Lipo::Cell stored = Lipo::Cell::NEVER;
    this->lipo_pref_.load(&stored);
    this->lipo_.begin(stored, esp_reset_reason() == ESP_RST_POWERON);
  }
  const Lipo::Cell before = this->lipo_.cell();
  measure();
  if (const Lipo::Cell now = this->lipo_.cell(); now != before) {
    this->lipo_pref_.save(&now);
    // Gleich schreiben: Fehlt der Akku, ist der Strom beim Ausstecken sofort weg
    global_preferences->sync();
  }
  this->battery_ = this->lipo_.percent();
  this->charging_ = this->lipo_.on_usb() && this->lipo_.known();
  // Als Babyphone selbst weitergeben. Die Elternstation meldet ihn ihrem Babyphone (station.cpp).
  babyphone::Battery own;
  if (this->station_.settings().mode == Mode::BABY && this->battery_report(own))
    this->baby_->batteries().report(own, millis());
}

void ElternstationComponent::set_battery_voltage(float volt) {
  this->update_battery_([this, volt]() { this->lipo_.update(volt); });
}

void ElternstationComponent::read_battery_() {
#ifdef USE_STATION_PMIC
  int percent = -1;
  bool usb = false;
  if (this->pmic_->read(percent, usb))
    this->update_battery_([&]() { this->lipo_.measured(percent, usb); });
#endif
}

// ---------------------------------------------------------------------
void ElternstationComponent::save(const Settings &settings) {
  this->settings_pref_.save(&settings);
  global_preferences->sync();
}

void ElternstationComponent::save(const Target &target) {
  this->saved_address_ = 0;  // gehoert zum bisherigen Babyphone, auch wenn das neue dieselbe Adresse hat
  this->target_pref_.save(&target);
  global_preferences->sync();
}

void ElternstationComponent::restart() {
  this->restart_at_ = millis() + RESTART_DELAY_MS;
  if (this->restart_at_ == 0)
    this->restart_at_ = 1;
}

Vpn ElternstationComponent::vpn() {
  const auto *tunnel = this->baby_->wlan_server().tunnel();
  return tunnel == nullptr              ? Vpn::NONE
         : !tunnel->tunnel_configured() ? Vpn::EMPTY
         : !tunnel->tunnel_on()         ? Vpn::OFF
         : tunnel->tunnel_up()          ? Vpn::UP
         : tunnel->tunnel_at_home()     ? Vpn::HOME
                                        : Vpn::ON;
}

void ElternstationComponent::set_vpn(bool on) {
  if (auto *tunnel = this->baby_->wlan_server().tunnel())
    tunnel->tunnel_switch(on);
}

bool ElternstationComponent::is_wifi_on() { return !wifi::global_wifi_component->is_disabled(); }

void ElternstationComponent::set_wifi(bool on) {
  auto *wifi = wifi::global_wifi_component;
  if (on && wifi->is_disabled()) {
    ESP_LOGI(TAG, "WLAN an");
    wifi->enable();
    if (!this->baby_->is_changing_wifi())
      this->baby_->apply_networks();
  } else if (!on && !wifi->is_disabled() && this->has_wifi()) {
    // Ohne eingetragenes WLAN bleibt es an, sonst koennte die App keines suchen und eintragen
    ESP_LOGI(TAG, "Bluetooth reicht, WLAN aus");
    wifi->disable();
  }
}

std::string ElternstationComponent::ssid() {
  if (!wifi::global_wifi_component->is_connected())
    return "";
  char buf[wifi::SSID_BUFFER_SIZE];
  return wifi::global_wifi_component->wifi_ssid_to(buf);
}

/// Alle 2 s gemessen und geglaettet
float ElternstationComponent::wifi_rssi() {
  if (!wifi::global_wifi_component->is_connected())
    return this->wifi_rssi_ = 0;
  const uint32_t now = millis();
  if (this->wifi_rssi_ == 0 || now - this->wifi_rssi_at_ >= 2000) {
    const float dbm = wifi::global_wifi_component->wifi_rssi();
    this->wifi_rssi_at_ = now;
    if (dbm < 0 && dbm > -127)
      this->wifi_rssi_ = this->wifi_rssi_ == 0 ? dbm : this->wifi_rssi_ * 0.7f + dbm * 0.3f;
  }
  return this->wifi_rssi_;
}

std::string ElternstationComponent::clock(uint32_t at_ms) {
  const ESPTime now = this->time_->now();
  if (!now.is_valid())
    return "";
  const ESPTime then = ESPTime::from_epoch_local(now.timestamp - (time_t) ((millis() - at_ms) / 1000));
  char text[8];
  snprintf(text, sizeof(text), "%02u:%02u", then.hour, then.minute);
  return text;
}

#ifdef USE_STATION_SPEAKER
void ElternstationComponent::set_volume(uint8_t percent) { this->speaker_->set_volume(percent / 100.0f); }

void ElternstationComponent::stop_audio() { this->playback_.clear(); }

void ElternstationComponent::play(Tone tone) {
  if (this->station_.settings().volume == 0)
    return;
  static const uint16_t SOUND[][2] = {{880, 160}, {0, 60}, {1175, 160}, {0, 60}, {1175, 220}};
  static const uint16_t WARNING[][2] = {{784, 220}, {0, 60}, {523, 320}};
  if (tone == Tone::WARNING) {
    this->playback_.beep(WARNING, 3);
  } else {
    this->playback_.beep(SOUND, 5);
  }
}
#else
void ElternstationComponent::set_volume(uint8_t percent) {}
void ElternstationComponent::stop_audio() {}
void ElternstationComponent::play(Tone tone) {
  const uint8_t volume = this->station_.settings().volume;
  if (this->tone_trigger_ != nullptr && volume > 0)
    this->tone_trigger_->trigger(tone == Tone::WARNING, volume / 100.0f);
}
#endif

std::string ElternstationComponent::own_name() { return App.get_name().c_str(); }

}  // namespace esphome::elternstation

#endif
