#include "baby_client.h"

#include "../audio_stream/adpcm.h"

#include "esphome/core/hal.h"
#include "esphome/core/log.h"

#ifdef USE_ESP32
#include <esp_mac.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <lwip/etharp.h>
#include <lwip/ip4.h>
#include <lwip/sockets.h>
#include <lwip/tcpip.h>
#include <netif/ethernet.h>
#else
#include <arpa/inet.h>
#include <chrono>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <thread>
#include <unistd.h>
#endif

#include <fcntl.h>
#include <sys/select.h>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace esphome::elternstation {

using babyphone::SecureSocket;

static const char *const TAG = "elternstation";

static constexpr uint32_t CONNECT_TIMEOUT_MS = 4000;
static constexpr uint32_t RECV_TIMEOUT_S = 5;  // Lebenszeichen kommen alle 500 ms
static constexpr size_t MAX_LINE = 512;
static constexpr uint32_t HEARING_MS = 2000;
static constexpr uint32_t DENIED_WAIT_MS = 11 * 60 * 1000;  // nach 10 min vergisst das Babyphone Fehlversuche, sonst sperrt es uns aus
static constexpr uint32_t THRESHOLD_SETTLE_MS = 2000;   // so lange gilt nach dem Verstellen nur die eigene Wahl
static constexpr uint32_t THRESHOLD_CONFIRM_MS = 6000;  // dann gilt wieder, was das Babyphone meldet
static constexpr size_t MAX_EVENTS = 32;
static constexpr size_t PCM_HEADER = 44;    // WAV
static constexpr size_t ADPCM_HEADER = 48;

static const char *const NOT_FOUND = "Babyphone unter seinem Namen nicht gefunden";
static const char *const NO_ANSWER = "Babyphone antwortet nicht";
static const char *const CONNECTED = "mit dem Babyphone verbunden";

/// Hardware-Adresse des Babyphones im WLAN, 0 wenn unbekannt: Ihr Ende steht im Namen ("babyphone-a1b2c3"), der Anfang
/// ist derselbe wie bei Bluetooth.
static uint64_t hardware_address(const std::string &name, uint64_t bluetooth) {
  const size_t dash = name.rfind('-');
  if (bluetooth == 0 || dash == std::string::npos || name.size() - dash != 7)
    return 0;
  char *end = nullptr;
  const uint32_t tail = strtoul(name.c_str() + dash + 1, &end, 16);
  return *end == '\0' ? (bluetooth & 0xFFFFFF000000ULL) | tail : 0;
}

/// Fragt im eigenen Netz nach der Hardware-Adresse des Babyphones und nennt ihm dabei unsere. Frisch gestartet kennt es
/// uns nicht mehr. Manche Access Points geben Rundrufe zwischen zwei ihrer Geraete nicht weiter, dann finden sich beide
/// nie. Deshalb geht die Frage zusaetzlich direkt an das Babyphone.
static void introduce(uint32_t address, uint64_t hardware) {
#ifdef USE_ESP32
  struct Args {
    ip4_addr_t ip;
    uint64_t hardware;
  };
  auto *args = new Args{{address}, hardware};
  if (tcpip_callback(
          [](void *arg) {
            const std::unique_ptr<Args> args(static_cast<Args *>(arg));
            struct netif *netif = ip4_route(&args->ip);
            if (netif == nullptr || (netif->flags & NETIF_FLAG_ETHARP) == 0 ||
                !ip4_addr_net_eq(&args->ip, netif_ip4_addr(netif), netif_ip4_netmask(netif)))
              return;
            etharp_request(netif, &args->ip);
            if (args->hardware == 0)
              return;
            struct eth_addr baby, own;
            for (int i = 0; i < 6; i++)
              baby.addr[i] = (uint8_t) (args->hardware >> (8 * (5 - i)));
            memcpy(own.addr, netif->hwaddr, sizeof(own.addr));
            struct pbuf *p = pbuf_alloc(PBUF_LINK, SIZEOF_ETHARP_HDR, PBUF_RAM);
            if (p == nullptr)
              return;
            auto *head = static_cast<struct etharp_hdr *>(p->payload);
            memset(head, 0, SIZEOF_ETHARP_HDR);
            head->hwtype = PP_HTONS(1);  // Ethernet
            head->proto = PP_HTONS(ETHTYPE_IP);
            head->hwlen = 6;
            head->protolen = sizeof(ip4_addr_t);
            head->opcode = PP_HTONS(ARP_REQUEST);
            memcpy(&head->shwaddr, own.addr, sizeof(own.addr));
            memcpy(&head->sipaddr, netif_ip4_addr(netif), sizeof(ip4_addr_t));
            memcpy(&head->dipaddr, &args->ip, sizeof(ip4_addr_t));
            ethernet_output(netif, p, &own, &baby, ETHTYPE_ARP);
            pbuf_free(p);
          },
          args) != ERR_OK)
    delete args;
#endif
}

static void pause_ms(uint32_t ms) {
#ifdef USE_ESP32
  vTaskDelay(pdMS_TO_TICKS(ms));
#else
  std::this_thread::sleep_for(std::chrono::milliseconds(ms));
#endif
}

bool json_field(const std::string &line, const char *name, std::string &out) {
  const std::string pattern = std::string("\"") + name + "\":";
  size_t at = line.find(pattern);
  if (at == std::string::npos)
    return false;
  at += pattern.size();
  if (at < line.size() && line[at] == '"') {
    const size_t end = line.find('"', at + 1);
    if (end == std::string::npos)
      return false;
    out = line.substr(at + 1, end - at - 1);
    return true;
  }
  const size_t end = line.find_first_of(",}", at);
  if (end == std::string::npos)
    return false;
  out = line.substr(at, end - at);
  return !out.empty();
}

// ---------------------------------------------------------------------
void BabyClient::begin(Resolver resolver, AudioSink sink, uint16_t port) {
  this->resolver_ = std::move(resolver);
  this->sink_ = std::move(sink);
  this->port_ = port;
  this->last_line_ms_ = millis();
#ifdef USE_ESP32
  xTaskCreate(BabyClient::events_task_, "eltern_evt", 6656, this, 5, nullptr);
  xTaskCreate(BabyClient::audio_task_, "eltern_ton", 6656, this, 6, nullptr);
#else
  std::thread(BabyClient::events_task_, this).detach();
  std::thread(BabyClient::audio_task_, this).detach();
#endif
}

void BabyClient::set_target(const std::string &name, const std::string &key, uint64_t bluetooth) {
  {
    std::lock_guard<std::mutex> lock(this->mutex_);
    this->name_ = name;
    this->key_ = key;
    this->bluetooth_ = bluetooth;
    this->address_ = 0;
    this->told_address_ = 0;
  }
  this->last_line_ms_ = millis();
  {
    std::lock_guard<std::mutex> lock(this->line_mutex_);
    this->boot_.clear();
    this->last_id_ = 0;
  }
  this->was_connected_ = false;
  this->mic_ok_ = true;
  this->baby_wifi_ = BabyWifi::OK;
  this->baby_rssi_ = 0;
  this->picture_known_ = false;
  this->chosen_threshold_ = 0;
  this->sound_now_ = false;
  this->link_ = name.empty() ? Link::OFF : Link::SEARCHING;
  this->generation_++;
}

void BabyClient::request_threshold(float db) {
  this->show_threshold(db);  // gleich anzeigen, das Babyphone bestaetigt es mit einer der naechsten Zeilen
  this->wanted_threshold_ = db;
}

void BabyClient::show_threshold(float db) {
  this->wanted_threshold_ = 0;
  this->chosen_at_ = millis();
  this->chosen_threshold_ = db;
  this->threshold_ = db;
}

/// Kurz nach dem Verstellen melden die Zeilen noch den alten Wert. Der darf die Anzeige nicht zurueckspringen lassen.
void BabyClient::note_threshold_(float db) {
  if (this->wanted_threshold_.load() != 0)
    return;
  const float chosen = this->chosen_threshold_.load();
  if (chosen != 0) {
    const uint32_t age = millis() - this->chosen_at_.load();
    if (age < THRESHOLD_SETTLE_MS || (std::fabs(db - chosen) > 0.5f && age < THRESHOLD_CONFIRM_MS))
      return;
    this->chosen_threshold_ = 0;
  }
  this->threshold_ = db;
}

void BabyClient::report_battery(const std::string &query) {
  std::lock_guard<std::mutex> lock(this->mutex_);
  this->battery_ = query;
}

void BabyClient::push_(BabyEvent::Kind kind, uint32_t at_ms, float db, bool fresh) {
  std::lock_guard<std::mutex> lock(this->mutex_);
  if (this->events_.size() >= MAX_EVENTS)
    this->events_.pop_front();
  this->events_.push_back({kind, at_ms, db, fresh});
}

bool BabyClient::pop_event(BabyEvent &out) {
  std::lock_guard<std::mutex> lock(this->mutex_);
  if (this->events_.empty())
    return false;
  out = this->events_.front();
  this->events_.pop_front();
  return true;
}

/// Wartet in kleinen Stuecken, damit ein neues Ziel sofort gilt
bool BabyClient::wait_(uint32_t ms, uint32_t generation) {
  for (uint32_t waited = 0; waited < ms; waited += 100) {
    if (this->generation_.load() != generation)
      return false;
    this->check_lost();
    pause_ms(100);
  }
  return true;
}

bool BabyClient::is_hearing() const {
  const uint32_t last = this->last_audio_ms_.load();
  return this->had_audio_.load() && (int32_t) (millis() - last) < (int32_t) HEARING_MS;
}

void BabyClient::check_lost() {
  Link link = this->link_.load();
  if (link == Link::OFF || link == Link::LOST)
    return;
  // Erst die gemerkte Zeit lesen: Der Netzwerk-Task kann sie zwischendurch vorstellen, die Differenz liefe unter
  const uint32_t last = this->last_line_ms_.load();
  if ((int32_t) (millis() - last) < (int32_t) LOST_AFTER_MS)
    return;
  if (!this->link_.compare_exchange_strong(link, Link::LOST))
    return;  // gerade kam doch noch ein Lebenszeichen
  this->sound_now_ = false;
  this->push_(BabyEvent::OFFLINE, millis(), 0, true);
}

// ---------------------------------------------------------------------
uint32_t app_number() {
  uint8_t mac[6] = {0, 0, 0xe1, 0x7e, 0x12, 0x34};
#ifdef USE_ESP32
  esp_read_mac(mac, ESP_MAC_WIFI_STA);
#endif
  return (uint32_t) mac[2] << 24 | mac[3] << 16 | mac[4] << 8 | mac[5];
}

static std::string app_id() {
  char text[16];
  snprintf(text, sizeof(text), "app=%08x", (unsigned) app_number());
  return text;
}

/// Verbindet verschluesselt, schickt die Anfrage und liest bis zum Ende der Kopfzeilen. Leer bei Fehlern.
std::unique_ptr<SecureSocket> BabyClient::open_(const char *request_line, bool fresh_lookup, bool *denied) {
  std::string name, key;
  uint32_t address;
  uint64_t bluetooth;
  {
    std::lock_guard<std::mutex> lock(this->mutex_);
    name = this->name_;
    key = this->key_;
    address = this->address_;
    bluetooth = this->bluetooth_;
  }
  if (name.empty())
    return nullptr;
  bool found = false;
  const bool look_up = address == 0 || fresh_lookup;
  if (look_up) {
    const uint32_t fresh = this->resolver_(name);
    found = fresh != 0;
    if (found) {
      address = fresh;
      std::lock_guard<std::mutex> lock(this->mutex_);
      if (this->name_ == name)
        this->address_ = address;
    }
    const uint32_t told = this->told_address_.load();
    if (!found && told != 0)
      address = told;
    // Die Namenssuche geht bei schwachem WLAN leicht verloren. Die bisherige Adresse stimmt meistens noch.
    if (address == 0) {
      this->note_(NOT_FOUND, 0);
      return nullptr;
    }
  }

  const int sock = socket(AF_INET, SOCK_STREAM, 0);
  if (sock < 0)
    return nullptr;
  struct sockaddr_in addr {};
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = address;
  addr.sin_port = htons(this->port_);

  if (look_up) {
    introduce(address, hardware_address(name, bluetooth));
    pause_ms(200);  // die Antwort soll vor dem Verbinden da sein
  }

  // Mit eigener Frist verbinden, sonst haengt ein Versuch zu einem ausgesteckten Babyphone sehr lange
  const int flags = fcntl(sock, F_GETFL, 0);
  fcntl(sock, F_SETFL, flags | O_NONBLOCK);
  const uint32_t started = millis();
  bool ok = connect(sock, (struct sockaddr *) &addr, sizeof(addr)) == 0;
  int reason = ok ? 0 : errno;
  if (reason == EINPROGRESS) {
    fd_set writable;
    FD_ZERO(&writable);
    FD_SET(sock, &writable);
    struct timeval limit {};
    limit.tv_sec = CONNECT_TIMEOUT_MS / 1000;
    if (::select(sock + 1, nullptr, &writable, nullptr, &limit) == 1) {
      socklen_t len = sizeof(reason);
      ok = getsockopt(sock, SOL_SOCKET, SO_ERROR, &reason, &len) == 0 && reason == 0;
    }
  }
  fcntl(sock, F_SETFL, flags);
  if (!ok) {
    this->note_(NO_ANSWER, address);
    ESP_LOGI(TAG, "WLAN: Versuch nach %u ms ohne Erfolg (Fehler %d, Name %s)", (unsigned) (millis() - started), reason,
             found ? "gefunden" : "nicht gesucht oder nicht gefunden");
  }

  struct timeval tv {};
  tv.tv_sec = RECV_TIMEOUT_S;
  setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
  setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

  auto link = std::make_unique<SecureSocket>(sock);
  SecureSocket::Answer answer = SecureSocket::ACCEPTED;
  if (ok && !link->connect(key, answer)) {
    ok = false;
    if (denied != nullptr)
      *denied = found && (answer == SecureSocket::DENIED || answer == SecureSocket::LOCKED);  // sonst evtl. ein anderes Geraet
    ESP_LOGW(TAG, "Verschluesselte Verbindung kommt nicht zustande (%d)", (int) answer);
  }
  ok = ok && link->send_text(std::string(request_line) + " HTTP/1.0\r\nContent-Length: 0\r\n\r\n");

  std::string head;
  while (ok && head.find("\r\n\r\n") == std::string::npos) {
    char c = 0;
    ok = head.size() < 1024 && link->receive(&c, 1) == 1;
    head += c;
  }
  if (ok && head.compare(0, 5, "HTTP/") == 0 && head.find(" 200 ") != std::string::npos) {
    this->note_(CONNECTED, address);
    return link;
  }
  if (ok)
    ESP_LOGW(TAG, "Babyphone lehnt ab: %s", head.substr(0, head.find('\r')).c_str());
  close(sock);
  return nullptr;
}

void BabyClient::note_(const char *what, uint32_t address) {
  if (this->noted_.exchange(what) != what)
    ESP_LOGI(TAG, "WLAN: %s (.%u)", what, (unsigned) (ntohl(address) & 0xFF));  // nur die letzte Stelle
}

bool BabyClient::send_threshold_() {
  const float db = this->wanted_threshold_.exchange(0);
  if (db == 0)
    return true;
  char line[48];
  snprintf(line, sizeof(line), "POST /settings?threshold=%.0f", db);
  const auto link = this->open_(line, false);
  if (link == nullptr) {
    float none = 0;
    this->wanted_threshold_.compare_exchange_strong(none, db);  // spaeter noch einmal, ausser es gibt schon Neueres
    return false;
  }
  close(link->sock());
  return true;
}

/// Nur ein Versuch: Ein Babyphone mit aelterer Firmware lehnt es jedes Mal ab
void BabyClient::send_battery_() {
  std::string query;
  {
    std::lock_guard<std::mutex> lock(this->mutex_);
    query.swap(this->battery_);
  }
  if (query.empty())
    return;
  if (const auto link = this->open_(("POST /battery?" + query).c_str(), false))
    close(link->sock());
}

// ---------------------------------------------------------------------
void BabyClient::events_task_(void *self) { static_cast<BabyClient *>(self)->run_events_(); }

void BabyClient::run_events_() {
  uint32_t failures = 0;
  uint32_t seen_generation = 0;
  while (true) {
    const uint32_t generation = this->generation_.load();
    if (generation != seen_generation) {
      seen_generation = generation;
      failures = 0;
    }
    if (this->link_.load() == Link::OFF || !this->wifi_allowed_.load()) {
      failures = 0;
      pause_ms(200);
      continue;
    }
    // Nach dem ersten Fehler neu suchen: Der Router kann dem Babyphone eine andere Adresse gegeben haben
    const bool fresh_lookup = failures > 0;
    bool denied = false;
    const auto link = this->open_(("GET /events?" + app_id()).c_str(), fresh_lookup, &denied);
    if (link == nullptr) {
      failures++;
      this->check_lost();
      this->wait_(denied && fresh_lookup ? DENIED_WAIT_MS : std::min<uint32_t>(1000 * failures, 5000), generation);
      continue;
    }

    std::string line;
    char buf[256];
    while (this->generation_.load() == generation && this->wifi_allowed_.load()) {
      const int n = link->receive(buf, sizeof(buf));
      if (n <= 0)
        break;
      failures = 0;
      for (int i = 0; i < n; i++) {
        if (buf[i] != '\n') {
          if (line.size() < MAX_LINE)
            line += buf[i];
          continue;
        }
        if (this->generation_.load() != generation)
          break;  // noch vom vorigen Babyphone
        this->handle_line_(line);
        this->wifi_up_ = this->link_.load() == Link::CONNECTED;
        line.clear();
      }
      this->send_threshold_();
      this->send_battery_();
    }
    close(link->sock());
    this->wifi_up_ = false;
    if (this->generation_.load() == generation) {
      failures++;
      Link connected = Link::CONNECTED;
      if (!this->bluetooth_up_.load())
        this->link_.compare_exchange_strong(connected, Link::SEARCHING);
      this->wait_(500, generation);
    }
  }
}

void BabyClient::set_bluetooth_up(bool up) {
  this->bluetooth_up_ = up;
  Link connected = Link::CONNECTED;
  if (!up && !this->wifi_up_.load())
    this->link_.compare_exchange_strong(connected, Link::SEARCHING);
}

void BabyClient::feed_line(const std::string &line) { this->handle_line_(line); }

void BabyClient::handle_line_(const std::string &line) {
  std::lock_guard<std::mutex> lock(this->line_mutex_);
  std::string type, value;
  if (!json_field(line, "type", type))
    return;
  this->last_line_ms_ = millis();
  this->was_connected_ = true;

  if (type == "hello") {
    // Nach einem Neustart zaehlt das Babyphone seine Meldungen wieder ab 1
    if (json_field(line, "boot", value) && value != this->boot_) {
      this->boot_ = value;
      this->mic_ok_ = true;  // sonst kaeme eine bestaetigte Warnung nach jedem Abriss neu
      this->last_id_ = 0;
    }
    if (this->link_.exchange(Link::CONNECTED) == Link::LOST)
      this->push_(BabyEvent::ONLINE, millis(), 0, true);
    return;
  }

  // Jedes Lebenszeichen beendet "nicht erreichbar", sonst bliebe ein spaeterer Ausfall ohne Meldung
  Link lost = Link::LOST;
  if (this->link_.compare_exchange_strong(lost, Link::CONNECTED))
    this->push_(BabyEvent::ONLINE, millis(), 0, true);
  Link searching = Link::SEARCHING;
  this->link_.compare_exchange_strong(searching, Link::CONNECTED);

  if (type == "sound") {
    std::string id, age, db;
    if (!json_field(line, "id", id) || !json_field(line, "age_ms", age) || !json_field(line, "db", db))
      return;
    const uint32_t number = strtoul(id.c_str(), nullptr, 10);
    if (number <= this->last_id_)
      return;  // beim Verbinden kommen auch schon bekannte Meldungen
    this->last_id_ = number;
    const uint32_t age_ms = strtoul(age.c_str(), nullptr, 10);
    this->push_(BabyEvent::SOUND, millis() - age_ms, strtof(db.c_str(), nullptr), age_ms < ALARM_MAX_AGE_MS);
    return;
  }

  if (type == "level") {
    if (json_field(line, "db", value))
      this->level_ = strtof(value.c_str(), nullptr);
    if (json_field(line, "sound", value))
      this->sound_now_ = value == "true";
    if (json_field(line, "threshold", value))
      this->note_threshold_(strtof(value.c_str(), nullptr));
    if (this->sound_now_.load() && this->level_.load() >= this->threshold_.load())
      this->loud_at_ = millis();
    struct in_addr address {};
    if (json_field(line, "ip", value) && inet_aton(value.c_str(), &address) != 0 && address.s_addr != 0)
      this->told_address_ = address.s_addr;
    this->baby_wifi_ = !json_field(line, "wifi", value) || value == "ok" ? BabyWifi::OK
                       : value == "connecting"                             ? BabyWifi::CONNECTING
                       : value == "none"                                   ? BabyWifi::NONE
                       : value == "not_found"                              ? BabyWifi::NOT_FOUND
                       : value == "password"                               ? BabyWifi::PASSWORD
                                                                          : BabyWifi::FAILED;
    this->baby_rssi_ = json_field(line, "rssi", value) ? (int8_t) std::clamp(atoi(value.c_str()), -127, 0) : 0;
    if (json_field(line, "pic", value)) {
      this->picture_ = strtoul(value.c_str(), nullptr, 16);
      this->picture_known_ = true;
    }
    if (json_field(line, "mic", value)) {
      const bool ok = value == "ok";
      if (this->mic_ok_.exchange(ok) && !ok)
        this->push_(BabyEvent::MIC_FAILED, millis(), 0, true);
    }
  }
}

size_t BabyClient::fetch_picture(uint8_t *out, size_t space) {
  const uint32_t generation = this->generation_.load();
  const auto link = this->open_("GET /picture", false);
  if (link == nullptr)
    return 0;
  size_t len = 0;
  while (len < space && this->generation_.load() == generation) {
    const int n = link->receive(out + len, space - len);
    if (n <= 0)
      break;
    len += n;
  }
  close(link->sock());
  return len;
}

// ---------------------------------------------------------------------
void BabyClient::audio_task_(void *self) { static_cast<BabyClient *>(self)->run_audio_(); }

void BabyClient::run_audio_() {
  static constexpr size_t BLOCK = audio_stream::ADPCM_BLOCK;
  uint8_t buf[BLOCK];
  int16_t pcm[audio_stream::ADPCM_SAMPLES];
  while (true) {
    if (!this->listening_.load() || !this->wifi_up_.load()) {
      pause_ms(50);
      continue;
    }
    const uint32_t generation = this->generation_.load();
    const auto link = this->open_(("GET /audio.wav?format=adpcm&" + app_id()).c_str(), false);
    if (link == nullptr) {
      pause_ms(1000);
      continue;
    }
    const auto fill = [&](size_t want) {  // genau so viele Bytes lesen
      for (size_t have = 0; have < want;) {
        const int n = this->listening_.load() && this->generation_.load() == generation
                          ? link->receive(buf + have, want - have) : 0;
        if (n <= 0)
          return false;
        have += n;
      }
      return true;
    };
    // Verdichtet sind es 8 statt 32 KB/s, das kommt auch bei schwachem WLAN durch. Aeltere Babyphones (vor 4.2.0)
    // kennen das nicht und schicken einfache Abtastwerte, der Kopf der WAV-Datei sagt, was kommt.
    bool ok = fill(PCM_HEADER);
    const bool adpcm = ok && buf[20] == 0x11;
    ok = ok && (!adpcm || fill(ADPCM_HEADER - PCM_HEADER));
    while (ok && fill(BLOCK)) {
      size_t len = BLOCK;
      if (adpcm) {
        audio_stream::adpcm_unpack(buf, pcm);
        len = sizeof(pcm);
      } else {
        memcpy(pcm, buf, BLOCK);
      }
      const auto *sound = reinterpret_cast<const uint8_t *>(pcm);
      for (size_t done = 0; done < len && this->listening_.load();) {
        const size_t taken = this->sink_(sound + done, len - done);
        done += taken;
        if (taken > 0)
          this->audio_flowing_ = true;
      }
    }
    this->audio_flowing_ = false;
    close(link->sock());
  }
}

}  // namespace esphome::elternstation
