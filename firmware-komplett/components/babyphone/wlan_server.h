#pragma once
// Der Weg ueber WLAN zur App und zur Elternstation: HTTP, verschluesselt mit protokoll/secure.h.
//   GET  /events            hello, sound und level (messages.h), bleibt offen
//   GET  /audio.wav         Ton zum Mithoeren (16 bit mono), mit ?format=adpcm auf ein Viertel verdichtet (wav.h)
//                           Beide mit app=<8 Hexzeichen, je Geraet fest>: loest die alte Verbindung desselben Geraets ab
//   GET  /status            Kurzer Stand als JSON
//   POST /settings          ?threshold=60&gate=1&ble=1
//   POST /battery           Akku der Elternstation (batteries.h)
//   POST /tune              Ruhe einmessen
//   GET  /wifi              Liste ohne Passwoerter; POST /wifi (SSID und Passwort, je eine Zeile), POST /wifi/delete (SSID),
//                           POST /wifi/scan: WLANs suchen, GET /wifi zaehlt danach "scan" hoch
//   GET  /wireguard         Stand des Tunnels, 404 ohne Komponente tunnel; POST /wireguard (Inhalt des QR-Codes),
//                           POST /wireguard/on, /wireguard/off und /wireguard/delete
//   GET  /picture           Bild des Babyphones (JPEG), leer ohne Bild, 404 ohne Komponente bild
//   POST /picture           Neues Bild, 466 x 466, hoechstens 96 KB; POST /picture/delete
//   POST /talk              Hineinsprechen (nur mit Lautsprecher)
// Unverschluesselt antwortet er auf nichts. Laeuft in eigenen Tasks.

#include "esphome/core/defines.h"

#include "messages.h"
#include "tunnel_control.h"

#include "../protokoll/secure.h"
#ifdef USE_PICTURE
#include "../bild/picture_store.h"
#endif

#ifdef USE_SPEAKER
#include "esphome/components/speaker/speaker.h"
#endif

#include <atomic>
#include <mutex>
#include <string>

namespace esphome::babyphone {

/// Verwaltet die gespeicherten WLANs. Aufrufe kommen aus den HTTP-Tasks.
class WifiStore {
 public:
  virtual ~WifiStore() = default;
  virtual std::string networks_json() = 0;
  virtual bool add_network(const std::string &ssid, const std::string &password) = 0;
  virtual bool remove_network(const std::string &ssid) = 0;
  /// Sucht nach WLANs in der Naehe. Ist die Suche fertig, steigt "scan" in networks_json().
  virtual void scan_networks() = 0;
};

class WlanServer {
 public:
  static constexpr uint8_t MAX_CONNECTIONS = 8;
  /// Kommt darueber noch jemand, zeigt erst die Anfrage, ob er nur seinen eigenen alten Platz abloest
  static constexpr uint8_t SPARE_CONNECTIONS = 2;

  void set_port(uint16_t port) { this->port_ = port; }
#ifdef USE_PICTURE
  void set_picture(bild::PictureStore *picture) { this->picture_ = picture; }
#endif
  void set_tunnel(TunnelControl *tunnel) { this->tunnel_ = tunnel; }
  /// nullptr: Firmware ohne WireGuard
  TunnelControl *tunnel() const { return this->tunnel_; }
#ifdef USE_SPEAKER
  void set_talk_speaker(speaker::Speaker *spk, float volume) { this->talk_speaker_ = spk, this->talk_volume_ = volume; }
#endif
  /// Erst aufrufen, wenn das Netzwerk bereit ist. false: kein Speicher
  bool begin(audio_stream::AudioStreamComponent *stream, Messages *messages, WifiStore *wifi, const std::string &key);
  /// Nach dem Koppeln: Sperren wegen des alten Schluessels gelten nicht mehr
  void forget_failures();
  /// Bluetooth-Wunsch aus der App (0/1), sonst -1
  int8_t take_bluetooth_request() { return this->requested_bluetooth_.exchange(-1); }

  /// Apps und Elternstationen, die gerade ueber WLAN verbunden sind
  uint8_t event_clients();

 protected:
  static void server_task_(void *param);
  static void client_task_(void *param);
  void handle_client_(int sock, uint8_t rank);
  /// Bricht der Funk ab, merkt das Babyphone es erst spaet. Ein Geraet, das sich neu verbindet, haette seinen alten
  /// Platz samt Speicher sonst noch belegt.
  struct Place {
    uint32_t app{0};  // 0: frei, geschuetzt von places_mutex_
    std::atomic<uint32_t> turn{0};
  };
  /// Naechster Platz fuer dieses Geraet. Der vorige Inhaber hoert auf, sobald seine Nummer veraltet ist.
  struct Turn {
    Place *place{nullptr};
    uint32_t number{0};
    bool valid() const { return this->place == nullptr || this->place->turn.load() == this->number; }
  };
  Turn take_turn_(Place *places, uint32_t app);
  void end_turn_(const Turn &turn);
  /// Hat dieses Geraet gerade noch eine (alte) Verbindung dieser Art?
  bool has_turn_(const Place *places, uint32_t app);
  void handle_events_(SecureSocket &link, uint32_t app);
  void handle_audio_(SecureSocket &link, bool adpcm, uint32_t app);
  void handle_status_(SecureSocket &link);
  void handle_settings_(SecureSocket &link, const char *req);
  void handle_wifi_(SecureSocket &link, const char *req, const std::string &body);
  void handle_wireguard_(SecureSocket &link, const char *req, const std::string &body);
#ifdef USE_PICTURE
  void handle_picture_(SecureSocket &link, const char *req, const char *leftover, size_t leftover_len);
#endif
  void handle_talk_(SecureSocket &link, const char *leftover, size_t leftover_len);
  bool open_secure_(SecureSocket &link, uint32_t deadline);
  uint32_t lockout_remaining_s_(uint32_t ip);
  void register_failure_(uint32_t ip);
  void register_success_(uint32_t ip);
  bool has_talk_() const {
#ifdef USE_SPEAKER
    return this->talk_speaker_ != nullptr;
#else
    return false;
#endif
  }

  audio_stream::AudioStreamComponent *stream_{nullptr};
  Messages *messages_{nullptr};
  WifiStore *wifi_{nullptr};
  TunnelControl *tunnel_{nullptr};
#ifdef USE_PICTURE
  bild::PictureStore *picture_{nullptr};
#endif
  std::string key_;
  uint16_t port_{8080};
  std::atomic<uint8_t> connections_{0};
  std::atomic<int8_t> requested_bluetooth_{-1};

  // Schutz gegen Raten, je Adresse
  struct FailEntry {
    uint32_t ip{0};
    uint8_t fails{0};
    uint8_t lock_level{0};
    uint32_t last_fail_ms{0};
    uint32_t lock_ms{0};  // ab last_fail_ms, 0: nicht gesperrt
  };
  FailEntry fail_table_[8];
  std::mutex fail_mutex_;

  Place event_places_[MAX_CONNECTIONS];  // je App oder Elternstation
  Place audio_places_[MAX_CONNECTIONS];
  std::mutex places_mutex_;
  uint32_t next_turn_{0};

#ifdef USE_SPEAKER
  speaker::Speaker *talk_speaker_{nullptr};
  float talk_volume_{0.5f};
#endif
  std::atomic<bool> talking_{false};
};

}  // namespace esphome::babyphone
