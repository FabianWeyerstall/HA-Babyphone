#include "wlan_server.h"

#ifdef USE_ESP32

#include "esphome/components/audio_stream/wav.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"

#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <lwip/netdb.h>
#include <lwip/sockets.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>

namespace esphome::babyphone {

static const char *const TAG = "babyphone.wlan";

static constexpr uint32_t SERVER_STACK = 4096;
static constexpr uint32_t CLIENT_STACK = 6656;  // das Aushandeln der Verschluesselung braucht rund 2 KB
static constexpr char BUSY[] =
    "HTTP/1.0 503 Service Unavailable\r\nContent-Type: text/plain\r\nConnection: close\r\n\r\nAlle Plaetze belegt\n";

/// Nur gegen den Absturz: Stapel der Verbindung und etwas Luft. Der Alarmweg soll auch bei knappem Speicher zustande
/// kommen. Mehr verlangt erst open_listener() fuer den Ton.
static constexpr size_t MEMORY_TO_ANSWER = 14 * 1024;

struct ClientTaskArgs {
  WlanServer *self;
  int sock;
  uint8_t rank;  // die wievielte offene Verbindung
};

bool WlanServer::begin(audio_stream::AudioStreamComponent *stream, Messages *messages, WifiStore *wifi,
                       const std::string &key) {
  this->stream_ = stream;
  this->messages_ = messages;
  this->wifi_ = wifi;
  this->key_ = key;
  return xTaskCreate(WlanServer::server_task_, "wlan_srv", SERVER_STACK, this, 5, nullptr) == pdPASS;
}

void WlanServer::server_task_(void *param) {
  auto *self = (WlanServer *) param;

  int listen_sock = -1;
  while (true) {
    if (listen_sock < 0) {
      listen_sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
      if (listen_sock < 0) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        continue;
      }
      int opt = 1;
      setsockopt(listen_sock, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
      struct sockaddr_in addr {};
      addr.sin_family = AF_INET;
      addr.sin_addr.s_addr = htonl(INADDR_ANY);
      addr.sin_port = htons(self->port_);
      if (bind(listen_sock, (struct sockaddr *) &addr, sizeof(addr)) != 0 || listen(listen_sock, 2) != 0) {
        ESP_LOGW(TAG, "Port %u ist belegt, neuer Versuch", self->port_);
        close(listen_sock);
        listen_sock = -1;
        vTaskDelay(pdMS_TO_TICKS(2000));
        continue;
      }
      ESP_LOGI(TAG, "Bereit auf Port %u", self->port_);
    }

    struct sockaddr_in client_addr {};
    socklen_t addr_len = sizeof(client_addr);
    int sock = accept(listen_sock, (struct sockaddr *) &client_addr, &addr_len);
    if (sock < 0) {
      vTaskDelay(pdMS_TO_TICKS(100));
      continue;
    }

    // Nur die letzte Stelle: Sie genuegt, um die Geraete im eigenen Netz auseinanderzuhalten
    const unsigned from = ntohl(client_addr.sin_addr.s_addr) & 0xFF;
    if (self->connections_.load() >= MAX_CONNECTIONS + SPARE_CONNECTIONS ||
        heap_caps_get_free_size(MALLOC_CAP_INTERNAL) < MEMORY_TO_ANSWER) {
      ESP_LOGW(TAG, "Verbindung von .%u abgewiesen: %u offen, %u Bytes frei", from, (unsigned) self->connections_.load(),
               (unsigned) heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
      SecureSocket::raw_send(sock, BUSY, sizeof(BUSY) - 1);
      close(sock);
      continue;
    }
    const uint8_t rank = ++self->connections_;
    ESP_LOGI(TAG, "Verbindung von .%u, %u offen", from, rank);
    auto *args = new ClientTaskArgs{self, sock, rank};
    if (xTaskCreate(WlanServer::client_task_, "wlan_cli", CLIENT_STACK, args, 5, nullptr) != pdPASS) {
      ESP_LOGW(TAG, "Verbindung von .%u abgewiesen: kein Speicher", from);
      delete args;
      close(sock);
      self->connections_--;
    }
  }
}

void WlanServer::client_task_(void *param) {
  auto *args = (ClientTaskArgs *) param;
  WlanServer *self = args->self;
  const int sock = args->sock;
  const uint8_t rank = args->rank;
  delete args;
  self->handle_client_(sock, rank);
  self->connections_--;
  vTaskDelete(nullptr);
}

// ---------------------------------------------------------------------
//  Anfragen lesen
// ---------------------------------------------------------------------
static constexpr size_t WIREGUARD_BODY_MAX = 2048;

static void send_json(SecureSocket &link, const char *status, const std::string &body) {
  std::string msg = std::string("HTTP/1.0 ") + status + "\r\nContent-Type: application/json\r\nContent-Length: " +
                    std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
  link.send_all(msg.data(), msg.size());
}

/// Zahl aus der Anfragezeile lesen ("...?name=-12.5&..."), NAN wenn sie fehlt
static float query_number(const char *req, const char *name) {
  const char *end = strstr(req, "\r\n");
  const size_t n = strlen(name);
  for (const char *p = req; *p && p != end; p++) {
    if ((*p == '?' || *p == '&') && strncmp(p + 1, name, n) == 0 && p[1 + n] == '=')
      return strtof(p + 2 + n, nullptr);
  }
  return NAN;
}

/// Kennung des Geraets aus der Anfragezeile ("...app=1a2b3c4d"), 0 ohne
static uint32_t query_app(const char *req) {
  const char *end = strstr(req, "\r\n");
  const char *p = strstr(req, "app=");
  if (p == nullptr || p == req || (p[-1] != '?' && p[-1] != '&') || (end != nullptr && p > end))
    return 0;
  return strtoul(p + 4, nullptr, 16);
}

static bool ci_starts_with(const char *s, const char *prefix) {
  for (; *prefix; s++, prefix++) {
    if (*s == '\0' || tolower((unsigned char) *s) != tolower((unsigned char) *prefix))
      return false;
  }
  return true;
}

/// Laenge des Inhalts aus den Kopfzeilen, 0 ohne Angabe
static size_t content_length(const char *req) {
  const char *end = strstr(req, "\r\n\r\n");
  size_t length = 0;
  for (const char *line = strstr(req, "\r\n"); line != nullptr && line < end; line = strstr(line + 2, "\r\n")) {
    if (ci_starts_with(line + 2, "Content-Length:"))
      length = strtoul(line + 17, nullptr, 10);
  }
  return length;
}

// ---------------------------------------------------------------------
//  Zugang: Wer den Schluessel des Babyphones nicht kennt, kommt schon beim Aushandeln nicht weiter. Der Schluessel
//  selbst geht nie ueber das Netz. Jeder Fehlversuch: 1 s warten; 5 innerhalb von 10 min von derselben Adresse:
//  gesperrt fuer 1 min, danach 2, 4, 8 ... bis 60 min
// ---------------------------------------------------------------------
uint32_t WlanServer::lockout_remaining_s_(uint32_t ip) {
  std::lock_guard<std::mutex> lock(this->fail_mutex_);
  uint32_t now = millis();
  for (auto &e : this->fail_table_) {
    // Beginn und Dauer: Ein Endzeitpunkt 0 laege nach 25 Tagen Laufzeit in der Zukunft
    if (e.ip == ip && e.lock_ms > 0 && now - e.last_fail_ms < e.lock_ms)
      return (e.lock_ms - (now - e.last_fail_ms)) / 1000 + 1;
  }
  return 0;
}

void WlanServer::register_failure_(uint32_t ip) {
  std::lock_guard<std::mutex> lock(this->fail_mutex_);
  uint32_t now = millis();
  FailEntry *e = nullptr;
  FailEntry *oldest = &this->fail_table_[0];
  for (auto &x : this->fail_table_) {
    if (x.ip == ip) {
      e = &x;
      break;
    }
    if (x.last_fail_ms < oldest->last_fail_ms)
      oldest = &x;
  }
  if (e == nullptr) {
    e = oldest;
    *e = FailEntry{};
    e->ip = ip;
  }
  // Gleichzeitige Versuche, die noch vor der Sperre begonnen haben, duerfen sie nicht aufheben
  if (e->lock_ms > 0 && now - e->last_fail_ms < e->lock_ms)
    return;
  e->lock_ms = 0;
  if (now - e->last_fail_ms > 10u * 60u * 1000u)
    e->fails = 0;
  e->last_fail_ms = now;
  e->fails++;
  if (e->fails >= 5) {
    uint32_t minutes = std::min<uint32_t>(60, 1u << std::min<uint8_t>(e->lock_level, 6));
    e->lock_ms = minutes * 60u * 1000u;
    if (e->lock_level < 10)
      e->lock_level++;
    e->fails = 0;
    ESP_LOGW(TAG, "%u.%u.%u.%u fuer %u min gesperrt (zu viele falsche Schluessel)", (unsigned) (ip & 0xFF),
             (unsigned) (ip >> 8 & 0xFF), (unsigned) (ip >> 16 & 0xFF), (unsigned) (ip >> 24), (unsigned) minutes);
  }
}

void WlanServer::forget_failures() {
  std::lock_guard<std::mutex> lock(this->fail_mutex_);
  for (auto &e : this->fail_table_)
    e = FailEntry{};
}

void WlanServer::register_success_(uint32_t ip) {
  std::lock_guard<std::mutex> lock(this->fail_mutex_);
  for (auto &e : this->fail_table_) {
    if (e.ip == ip) {
      e.fails = 0;
      e.lock_level = 0;
      e.lock_ms = 0;
    }
  }
}

static uint32_t peer_of(int sock) {
  struct sockaddr_in peer {};
  socklen_t len = sizeof(peer);
  return getpeername(sock, (struct sockaddr *) &peer, &len) == 0 ? peer.sin_addr.s_addr : 0;
}

bool WlanServer::open_secure_(SecureSocket &link, uint32_t deadline) {
  const uint32_t ip = peer_of(link.sock());
  const unsigned from = ntohl(ip) & 0xFF;
  if (this->lockout_remaining_s_(ip) > 0) {
    ESP_LOGI(TAG, "Anmeldung von .%u: noch gesperrt", from);
    link.refuse(SecureSocket::LOCKED);
    return false;
  }
  SecureSocket::Answer answer;
  if (link.accept(this->key_, deadline, answer)) {
    ESP_LOGI(TAG, "Anmeldung von .%u angenommen", from);
    // Eine mitgeschnittene erste Nachricht kaeme bis hierher, aber nicht weiter: Ab jetzt zaehlt jedes Paket nur mit
    // den gerade ausgehandelten Schluesseln. Fehlversuche verfallen deshalb erst mit der ersten echten Anfrage.
    return true;
  }
  ESP_LOGI(TAG, "Anmeldung von .%u: %s", from,
           answer == SecureSocket::DENIED ? "falscher Schluessel" : "abgebrochen oder veraltet");
  if (answer == SecureSocket::DENIED) {
    this->register_failure_(ip);
    vTaskDelay(pdMS_TO_TICKS(1000));  // Raten verlangsamen
    link.refuse(SecureSocket::DENIED);
  }
  return false;
}

void WlanServer::handle_client_(int sock, uint8_t rank) {
  struct timeval tv {};
  tv.tv_sec = 3;
  setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
  tv = {};
  tv.tv_usec = 250 * 1000;  // kurz, damit eine abgeloeste Verbindung es bald merkt
  setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
  // Kein TCP_NODELAY: ESP-IDF belegt fuer jedes gesendete Paket 1,5 KB, auch wenn nur 200 Bytes darin sind. Einzeln
  // verschickt waeren das bei stockendem Funk bis zu 24 KB je Verbindung. So sammelt TCP Kleines und fuellt Pakete auf.

  // Gesamtfrist, sonst belegt jemand mit einem Byte alle 2 s dauerhaft einen Platz
  const uint32_t deadline = millis() + 4000;
  SecureSocket link(sock);
  link.set_deadline(deadline);
  link.set_send_patience(5000);  // so lange nichts loszuwerden heisst: Verbindung tot

  char req[512];
  size_t got = 0;
  // Die ersten 4 Byte zeigen, ob verschluesselt wird
  auto fill = [&](size_t want, const char *until) {
    while (got < want) {
      const int r = link.receive(req + got, want - got);
      if (r <= 0)
        break;
      got += r;
      req[got] = '\0';
      if (until != nullptr && strstr(req, until) != nullptr)
        break;
    }
    req[got] = '\0';
  };
  fill(4, nullptr);
  bool allowed = false;
  if (strcmp(req, SecureSocket::MAGIC) == 0) {
    got = 0;
    if (this->open_secure_(link, deadline)) {
      fill(sizeof(req) - 1, "\r\n\r\n");
      allowed = got > 0;
      if (allowed)
        this->register_success_(peer_of(sock));
    }
  } else if (got == 4) {
    link.send_text("HTTP/1.0 403 Forbidden\r\nConnection: close\r\n\r\nNur verschluesselt, mit der Babyphone-App\n");
  }
  link.set_deadline(0);

  auto is = [&req](const char *start) { return strncmp(req, start, strlen(start)) == 0; };
  const uint32_t app = query_app(req);
  const bool returning = (is("GET /events") && this->has_turn_(this->event_places_, app)) ||
                         (is("GET /audio.wav") && this->has_turn_(this->audio_places_, app));
  if (!allowed) {
    // schon beantwortet
  } else if (rank > MAX_CONNECTIONS && !returning) {
    link.send_all(BUSY, sizeof(BUSY) - 1);
  } else if (is("GET /events")) {
    this->handle_events_(link, app);
  } else if (is("GET /audio.wav")) {
    this->handle_audio_(link, strstr(req, "format=adpcm") != nullptr, app);
  } else if (is("GET /status")) {
    this->handle_status_(link);
  } else if (is("POST /settings")) {
    this->handle_settings_(link, req);
  } else if (is("POST /battery?")) {
    Battery battery;
    const bool ok = Battery::parse(req + strlen("POST /battery?"), battery);
    if (ok)
      this->messages_->batteries().report(battery, millis());
    send_json(link, ok ? "200 OK" : "400 Bad Request", ok ? "{\"ok\":true}\n" : "{\"ok\":false}\n");
  } else if (is("GET /tune") || is("POST /tune")) {
    this->stream_->request_tune();
    send_json(link, "200 OK", "{\"ok\":true}\n");
  } else if (is("GET /wifi") || is("POST /wifi") || is("GET /wireguard") || is("POST /wireguard")) {
    // Rest des Inhalts nachlesen: SSID und Passwort, je eine Zeile, oder eine WireGuard-Konfiguration
    const bool wireguard = strstr(req, " /wireguard") == strchr(req, ' ');
    const char *hdr_end = strstr(req, "\r\n\r\n");
    std::string body = hdr_end != nullptr ? std::string(hdr_end + 4) : "";
    const size_t want = std::min<size_t>(content_length(req), wireguard ? WIREGUARD_BODY_MAX + 1 : 256);
    char buf[128];
    while (body.size() < want) {
      const int r = link.receive(buf, std::min(sizeof(buf), want - body.size()));
      if (r <= 0)
        break;
      body.append(buf, r);
    }
    if (wireguard && (body.size() < want || body.size() > WIREGUARD_BODY_MAX))
      send_json(link, "413 Content Too Large", "{\"ok\":false}\n");  // halb gelesen wäre der Zugang falsch
    else if (wireguard)
      this->handle_wireguard_(link, req, body);
    else
      this->handle_wifi_(link, req, body);
#ifdef USE_PICTURE
  } else if (is("GET /picture") || is("POST /picture")) {
    const char *hdr_end = strstr(req, "\r\n\r\n");
    const size_t off = hdr_end != nullptr ? (size_t) (hdr_end - req) + 4 : got;
    this->handle_picture_(link, req, req + off, got - off);
#endif
  } else if (is("POST /talk")) {
    const char *hdr_end = strstr(req, "\r\n\r\n");
    const size_t off = hdr_end != nullptr ? (size_t) (hdr_end - req) + 4 : got;
    this->handle_talk_(link, req + off, got - off);
  } else {
    send_json(link, "404 Not Found", "{\"ok\":false}\n");
  }

  shutdown(sock, SHUT_RDWR);
  close(sock);
}

WlanServer::Turn WlanServer::take_turn_(Place *places, uint32_t app) {
  if (app == 0)
    return {};
  std::lock_guard<std::mutex> lock(this->places_mutex_);
  Place *place = nullptr;
  for (uint8_t i = 0; i < MAX_CONNECTIONS; i++) {
    if (places[i].app == app) {
      place = &places[i];
      break;
    }
    if (places[i].app == 0)
      place = &places[i];
  }
  if (place == nullptr)
    return {};
  place->app = app;
  place->turn = ++this->next_turn_;
  return {place, this->next_turn_};
}

bool WlanServer::has_turn_(const Place *places, uint32_t app) {
  std::lock_guard<std::mutex> lock(this->places_mutex_);
  return app != 0 && std::any_of(places, places + MAX_CONNECTIONS, [app](const Place &p) { return p.app == app; });
}

uint8_t WlanServer::event_clients() {
  std::lock_guard<std::mutex> lock(this->places_mutex_);
  return std::count_if(this->event_places_, this->event_places_ + MAX_CONNECTIONS, [](const Place &p) { return p.app != 0; });
}

void WlanServer::end_turn_(const Turn &turn) {
  std::lock_guard<std::mutex> lock(this->places_mutex_);
  if (turn.place != nullptr && turn.valid())
    turn.place->app = 0;
}

/// Hier endet eine Dauerverbindung nur, weil sie abgerissen oder abgeloest ist. Was noch unterwegs ist, holt niemand
/// mehr ab. Ohne das hielte es seinen Speicher, bis alle Wiederholungen durch sind, und die App verbindet sich laengst neu.
static void drop(const SecureSocket &link) {
  const struct linger now {1, 0};
  setsockopt(link.sock(), SOL_SOCKET, SO_LINGER, &now, sizeof(now));
}

void WlanServer::handle_events_(SecureSocket &link, uint32_t app) {
  static const char head[] =
      "HTTP/1.0 200 OK\r\nContent-Type: application/x-ndjson\r\nCache-Control: no-store\r\n"
      "Connection: close\r\n\r\n";
  std::string text = head + this->messages_->hello_line();
  uint32_t sent_id = 0, seen_batteries = 0;
  const Turn turn = this->take_turn_(this->event_places_, app);
  link.set_send_patience(5000, [&turn]() { return turn.valid(); });
  for (uint32_t ticks = 0; turn.valid() && link.send_all(text.data(), text.size()); ticks++) {
    if (ticks > 0)
      vTaskDelay(pdMS_TO_TICKS(100));
    text = this->messages_->sound_lines(sent_id) + this->messages_->battery_line(seen_batteries);
    if (ticks % 5 == 0)
      text += this->messages_->level_line();
  }
  this->end_turn_(turn);
  link.set_send_patience(5000);
  drop(link);
}

void WlanServer::handle_audio_(SecureSocket &link, bool adpcm, uint32_t app) {
  const Turn turn = this->take_turn_(this->audio_places_, app);
  link.set_send_patience(5000, [&turn]() { return turn.valid(); });
  int listener = this->stream_->open_listener(audio_stream::Via::WIFI, adpcm);
  // Der abgeloeste Zuhoerer braucht einen Moment, bis sein Platz frei ist
  for (int i = 0; listener < 0 && app != 0 && turn.valid() && i < 20; i++) {
    vTaskDelay(pdMS_TO_TICKS(100));
    listener = this->stream_->open_listener(audio_stream::Via::WIFI, adpcm);
  }
  if (listener < 0) {
    this->end_turn_(turn);
    link.send_all(BUSY, sizeof(BUSY) - 1);
    return;
  }
  audio_stream::send_wav(
      this->stream_, listener, adpcm, [&link](const void *data, size_t len) { return link.send_all(data, len); },
      [&turn]() { return turn.valid(); });
  this->stream_->close_listener(listener);
  this->end_turn_(turn);
  link.set_send_patience(5000);
  drop(link);
}

void WlanServer::handle_status_(SecureSocket &link) {
  const auto *s = this->stream_;
  char body[320];
  snprintf(body, sizeof(body),
           "{\"version\":\"%s\",\"sample_rate\":%u,\"bits\":16,\"channels\":1,\"clients\":%u,\"max_clients\":%u,"
           "\"talk\":%s,\"tune\":true,\"gate_enabled\":%s,\"gate_threshold\":%.1f,\"sound_threshold\":%.1f}\n",
           PROTOCOL_VERSION, (unsigned) s->sample_rate(), (unsigned) s->listener_count(), (unsigned) s->max_listeners(),
           this->has_talk_() ? "true" : "false", s->is_gate_enabled() ? "true" : "false", s->get_gate_threshold(),
           s->get_sound_threshold());
  send_json(link, "200 OK", body);
}

// POST /settings?threshold=60&gate=1&ble=1
void WlanServer::handle_settings_(SecureSocket &link, const char *req) {
  const float threshold = query_number(req, "threshold");
  const float gate = query_number(req, "gate");
  const float ble = query_number(req, "ble");
  if (std::isnan(threshold) && std::isnan(gate) && std::isnan(ble)) {
    send_json(link, "400 Bad Request", "{\"ok\":false}\n");
    return;
  }
  if (!std::isnan(threshold))
    this->stream_->request_threshold(std::min(100.0f, std::max(30.0f, threshold)));
  if (!std::isnan(gate))
    this->stream_->request_gate(gate != 0.0f);
  if (!std::isnan(ble))
    this->requested_bluetooth_ = ble != 0.0f ? 1 : 0;
  send_json(link, "200 OK", "{\"ok\":true}\n");
}

// GET /wifi            Liste (ohne Passwörter)
// POST /wifi           Inhalt: SSID und Passwort, je eine Zeile
// POST /wifi/delete    Inhalt: SSID
void WlanServer::handle_wifi_(SecureSocket &link, const char *req, const std::string &body) {
  if (this->wifi_ == nullptr) {
    send_json(link, "404 Not Found", "{\"ok\":false}\n");
    return;
  }
  bool ok = true;
  if (strncmp(req, "POST /wifi/delete", 17) == 0) {
    ok = this->wifi_->remove_network(body.substr(0, body.find('\n')));
  } else if (strncmp(req, "POST /wifi/scan", 15) == 0) {
    this->wifi_->scan_networks();
  } else if (strncmp(req, "POST ", 5) == 0) {
    const size_t nl = body.find('\n');
    std::string password = nl == std::string::npos ? "" : body.substr(nl + 1);
    password = password.substr(0, password.find('\n'));
    ok = this->wifi_->add_network(body.substr(0, nl), password);
  } else {
    send_json(link, "200 OK", this->wifi_->networks_json() + "\n");
    return;
  }
  send_json(link, ok ? "200 OK" : "400 Bad Request", ok ? "{\"ok\":true}\n" : "{\"ok\":false}\n");
}

void WlanServer::handle_wireguard_(SecureSocket &link, const char *req, const std::string &body) {
  if (this->tunnel_ == nullptr) {
    send_json(link, "404 Not Found", "{\"ok\":false}\n");
    return;
  }
  auto is = [&req](const char *start) { return strncmp(req, start, strlen(start)) == 0; };
  bool ok = true;
  if (is("GET ")) {
    send_json(link, "200 OK", this->tunnel_->tunnel_json() + "\n");
    return;
  }
  if (is("POST /wireguard/on")) {
    ok = this->tunnel_->tunnel_switch(true);
  } else if (is("POST /wireguard/off")) {
    this->tunnel_->tunnel_switch(false);
  } else if (is("POST /wireguard/delete")) {
    this->tunnel_->tunnel_forget();
  } else if (is("POST /wireguard/home")) {
    ok = this->tunnel_->tunnel_set_homes(body);
  } else {
    ok = this->tunnel_->tunnel_configure(body);
  }
  send_json(link, ok ? "200 OK" : "400 Bad Request", ok ? "{\"ok\":true}\n" : "{\"ok\":false}\n");
}

#ifdef USE_PICTURE
void WlanServer::handle_picture_(SecureSocket &link, const char *req, const char *leftover, size_t leftover_len) {
  using bild::PictureStore;
  if (this->picture_ == nullptr) {
    send_json(link, "404 Not Found", "{\"ok\":false}\n");
    return;
  }
  if (strncmp(req, "POST /picture/delete", 20) == 0) {
    this->picture_->forget();
    send_json(link, "200 OK", "{\"ok\":true}\n");
    return;
  }
  auto part = std::unique_ptr<uint8_t[]>(new (std::nothrow) uint8_t[PictureStore::PART]);
  if (part == nullptr) {
    link.send_all(BUSY, sizeof(BUSY) - 1);
    return;
  }
  if (strncmp(req, "GET ", 4) == 0) {
    // Immer nur ein Stueck im Speicher. Kommt inzwischen ein neues Bild, bricht es ab, und die Pruefsumme passt nicht.
    const uint32_t version = this->picture_->version();
    const size_t size = version != 0 ? this->picture_->size() : 0;
    link.send_text("HTTP/1.0 200 OK\r\nContent-Type: image/jpeg\r\nContent-Length: " + std::to_string(size) +
                   "\r\nConnection: close\r\n\r\n");
    size_t sent = 0;
    for (size_t i = 0; sent < size; i++) {
      const size_t n = this->picture_->read(version, i, part.get());
      if (n == 0 || !link.send_all(part.get(), n))
        break;
      sent += n;
    }
    return;
  }
  const size_t size = content_length(req);
  if (size == 0 || size > PictureStore::MAX_SIZE) {
    send_json(link, "413 Content Too Large", "{\"ok\":false}\n");
    return;
  }
  size_t have = std::min(leftover_len, size);  // passt immer, die Anfrage ist kuerzer als ein Stueck
  memcpy(part.get(), leftover, have);
  uint32_t ticket = 0;
  bool ok = true;
  for (size_t done = 0; ok && done < size;) {
    const size_t want = std::min(PictureStore::PART, size - done);
    while (have < want) {
      const int r = link.receive(part.get() + have, want - have);
      if (r <= 0)
        break;
      have += r;
    }
    ok = have == want;
    if (ok && done == 0) {
      ok = size > 3 && part[0] == 0xFF && part[1] == 0xD8;  // JPEG
      if (ok)
        ticket = this->picture_->start();
    }
    ok = ok && this->picture_->add(ticket, part.get(), want);
    done += want;
    have = 0;
  }
  ok = ok && this->picture_->finish(ticket);
  send_json(link, ok ? "200 OK" : "400 Bad Request", ok ? "{\"ok\":true}\n" : "{\"ok\":false}\n");
}
#endif

// ---------------------------------------------------------------------
//  Hineinsprechen: "POST /talk", danach roher Ton (16 bit mono, 16 kHz), solange die Taste gedrueckt ist
// ---------------------------------------------------------------------
#ifndef USE_SPEAKER
void WlanServer::handle_talk_(SecureSocket &link, const char *, size_t) {
  send_json(link, "404 Not Found", "{\"ok\":false}\n");
}
#else
void WlanServer::handle_talk_(SecureSocket &link, const char *leftover, size_t leftover_len) {
  if (this->talk_speaker_ == nullptr) {
    send_json(link, "404 Not Found", "{\"ok\":false}\n");
    return;
  }
  if (this->talking_.exchange(true)) {
    send_json(link, "409 Conflict", "{\"ok\":false}\n");
    return;
  }
  static const char ok[] = "HTTP/1.0 200 OK\r\nConnection: close\r\n\r\n";
  link.send_all(ok, sizeof(ok) - 1);
  this->stream_->set_muted(true);
  ESP_LOGI(TAG, "Hineinsprechen beginnt");

  this->talk_speaker_->set_audio_stream_info(audio::AudioStreamInfo(16, 1, 16000));
  this->talk_speaker_->start();

  uint8_t buf[1024];
  size_t carry = 0;
  if (leftover_len > 0) {
    carry = std::min(leftover_len, sizeof(buf));
    memcpy(buf, leftover, carry);
  }
  const float vol = this->talk_volume_;

  while (true) {
    size_t n = carry;
    if (n < sizeof(buf)) {
      int r = link.receive(buf + n, sizeof(buf) - n);
      if (r <= 0)
        break;  // knop losgelaten (verbinding dicht) of 3 s niets
      n += r;
    }
    size_t even = n & ~((size_t) 1);
    int16_t *samples = reinterpret_cast<int16_t *>(buf);
    for (size_t i = 0; i < even / 2; i++)
      samples[i] = (int16_t) (samples[i] * vol);

    size_t written = 0;
    int stalls = 0;
    while (written < even && stalls < 20) {
      size_t k = this->talk_speaker_->play(buf + written, even - written, pdMS_TO_TICKS(50));
      written += k;
      stalls = (k == 0) ? stalls + 1 : 0;
    }
    if (n & 1) {
      buf[0] = buf[n - 1];
      carry = 1;
    } else {
      carry = 0;
    }
  }

  this->talk_speaker_->finish();
  this->stream_->set_muted(false, 700);  // der Lautsprecher spielt noch kurz nach
  this->talking_ = false;
  ESP_LOGI(TAG, "Hineinsprechen beendet");
}
#endif  // USE_SPEAKER

}  // namespace esphome::babyphone

#endif
