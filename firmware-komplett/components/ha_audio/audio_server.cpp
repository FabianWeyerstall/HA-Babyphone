#include "audio_server.h"

#ifdef USE_ESP32

#include "esphome/components/audio_stream/wav.h"
#include "esphome/core/log.h"

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <lwip/netdb.h>
#include <lwip/sockets.h>

namespace esphome::ha_audio {

static const char *const TAG = "ha_audio";

static constexpr uint32_t STACK = 4096;

struct ClientArgs {
  AudioServer *self;
  int sock;
};

static bool send_all(int sock, const void *data, size_t len) {
  const auto *p = static_cast<const uint8_t *>(data);
  while (len > 0) {
    const int n = send(sock, p, len, 0);
    if (n <= 0)
      return false;
    p += n;
    len -= n;
  }
  return true;
}

static void set_timeout(int sock, int option, int seconds) {
  struct timeval tv {};
  tv.tv_sec = seconds;
  setsockopt(sock, SOL_SOCKET, option, &tv, sizeof(tv));
}

void AudioServer::loop() {
  if (!this->enabled_.load() || this->running_.load() || !this->stream_->is_active())
    return;
  this->running_ = true;
  if (xTaskCreate(AudioServer::server_task_, "ha_audio", STACK, this, 4, nullptr) != pdPASS)
    this->running_ = false;
}

void AudioServer::server_task_(void *param) {
  auto *self = static_cast<AudioServer *>(param);
  self->run_();
  self->running_ = false;
  vTaskDelete(nullptr);
}

void AudioServer::run_() {
  const int listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (listener < 0) {
    vTaskDelay(pdMS_TO_TICKS(1000));
    return;
  }
  int on = 1;
  setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
  set_timeout(listener, SO_RCVTIMEO, 1);  // damit das Ausschalten bemerkt wird
  struct sockaddr_in addr {};
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_ANY);
  addr.sin_port = htons(this->port_);
  if (bind(listener, (struct sockaddr *) &addr, sizeof(addr)) != 0 || listen(listener, 2) != 0) {
    ESP_LOGW(TAG, "Port %u ist belegt, neuer Versuch", this->port_);
    close(listener);
    vTaskDelay(pdMS_TO_TICKS(2000));
    return;
  }
  ESP_LOGI(TAG, "Ton fuer Home Assistant auf Port %u", this->port_);
  while (this->enabled_.load()) {
    const int sock = accept(listener, nullptr, nullptr);
    if (sock < 0) {
      vTaskDelay(pdMS_TO_TICKS(50));
      continue;
    }
    if (this->connections_.load() >= MAX_CONNECTIONS || !audio_stream::AudioStreamComponent::has_memory(8 * 1024)) {
      close(sock);
      continue;
    }
    this->connections_++;
    auto *args = new ClientArgs{this, sock};
    if (xTaskCreate(AudioServer::client_task_, "ha_ton", STACK, args, 5, nullptr) != pdPASS) {
      delete args;
      close(sock);
      this->connections_--;
    }
  }
  close(listener);
}

void AudioServer::client_task_(void *param) {
  auto *args = static_cast<ClientArgs *>(param);
  AudioServer *self = args->self;
  const int sock = args->sock;
  delete args;
  self->serve_(sock);
  shutdown(sock, SHUT_RDWR);
  close(sock);
  self->connections_--;
  vTaskDelete(nullptr);
}

/// Vergleicht immer alle Zeichen, damit die Dauer nichts verraet
static bool same_key(const char *given, size_t len, const std::string &key) {
  uint8_t diff = len != key.size();
  for (size_t i = 0; i < key.size(); i++)
    diff |= (i < len ? given[i] : 0) ^ key[i];
  return diff == 0;
}

void AudioServer::serve_(int sock) {
  set_timeout(sock, SO_RCVTIMEO, 3);
  set_timeout(sock, SO_SNDTIMEO, 5);
  // Die erste Zeile genuegt, der Rest der Anfrage ist egal
  char req[512];
  size_t got = 0;
  const uint32_t started = millis();
  while (got < sizeof(req) - 1 && millis() - started < 4000) {
    const int n = recv(sock, req + got, sizeof(req) - 1 - got, 0);
    if (n <= 0)
      break;
    got += n;
    req[got] = '\0';
    if (strstr(req, "\r\n\r\n") != nullptr)
      break;
  }
  req[got] = '\0';

  static constexpr char START[] = "GET /audio.wav?key=";
  const char *key = req + sizeof(START) - 1;
  if (got < sizeof(START) || strncmp(req, START, sizeof(START) - 1) != 0 ||
      !same_key(key, strcspn(key, "& \r\n"), this->key_)) {
    vTaskDelay(pdMS_TO_TICKS(1000));  // Raten verlangsamen; bei 192 Bit ohnehin aussichtslos
    static constexpr char NO[] = "HTTP/1.0 401 Unauthorized\r\nConnection: close\r\n\r\n";
    send_all(sock, NO, sizeof(NO) - 1);
    return;
  }
  // Bei mehreren Plaetzen bleibt einer frei: App und Elternstation sollen trotz Home Assistant mithoeren koennen
  const uint8_t places = this->stream_->max_listeners();
  const bool room = places < 2 || this->stream_->listener_count() + 1 < places;
  const bool adpcm = strstr(req, "format=adpcm") != nullptr;
  const int listener = room ? this->stream_->open_listener(audio_stream::Via::WIFI, adpcm) : -1;
  if (listener < 0) {
    static constexpr char BUSY[] = "HTTP/1.0 503 Service Unavailable\r\nConnection: close\r\n\r\n";
    send_all(sock, BUSY, sizeof(BUSY) - 1);
    return;
  }
  audio_stream::send_wav(
      this->stream_, listener, adpcm,
      [sock](const void *data, size_t len) { return send_all(sock, data, len); },
      [this]() { return this->enabled_.load(); });
  this->stream_->close_listener(listener);
  // Abgerissen oder abgeschaltet: Was noch unterwegs ist, soll keinen Speicher mehr halten
  const struct linger now {1, 0};
  setsockopt(sock, SOL_SOCKET, SO_LINGER, &now, sizeof(now));
}

}  // namespace esphome::ha_audio

#endif
