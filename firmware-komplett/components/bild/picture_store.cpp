#include "picture_store.h"

#include "esphome/core/log.h"

#include <nvs.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace esphome::bild {

static const char *const TAG = "bild";

uint32_t picture_checksum(const uint8_t *data, size_t len, uint32_t before) {
  uint32_t crc = ~before;
  while (len-- > 0) {
    crc ^= *data++;
    for (int bit = 0; bit < 8; bit++)
      crc = crc >> 1 ^ (crc & 1 ? 0xEDB88320u : 0);
  }
  return ~crc;
}

static void part_key(char (&key)[8], uint32_t slot, size_t part) {
  snprintf(key, sizeof(key), "%c%02u", slot == 0 ? 'a' : 'b', (unsigned) part % 100);
}

void PictureStore::begin(const char *space) {
  std::lock_guard<std::mutex> lock(this->mutex_);
  strncpy(this->space_, space, sizeof(this->space_) - 1);
  nvs_handle_t nvs;
  if (nvs_open(this->space_, NVS_READONLY, &nvs) != ESP_OK)
    return;  // noch nie benutzt
  Head head{};
  size_t len = sizeof(head);
  if (nvs_get_blob(nvs, "kopf", &head, &len) == ESP_OK && len == sizeof(head) && head.size > 0 &&
      head.size <= MAX_SIZE && head.slot < 2) {
    this->head_ = head;
    this->version_ = head.version;
  }
  nvs_close(nvs);
}

size_t PictureStore::size() {
  std::lock_guard<std::mutex> lock(this->mutex_);
  return this->head_.size;
}

uint32_t PictureStore::tag() {
  std::lock_guard<std::mutex> lock(this->mutex_);
  return this->head_.tag;
}

bool PictureStore::put_(const char *key, const void *data, size_t len) {
  nvs_handle_t nvs;
  esp_err_t err = nvs_open(this->space_, NVS_READWRITE, &nvs);
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "Speicher nicht verfuegbar (%d)", (int) err);
    return false;
  }
  err = nvs_set_blob(nvs, key, data, len);
  if (err == ESP_OK)
    err = nvs_commit(nvs);
  nvs_close(nvs);
  if (err != ESP_OK)
    ESP_LOGW(TAG, "Nicht gespeichert (%d)", (int) err);
  return err == ESP_OK;
}

void PictureStore::erase_slot_(uint32_t slot) {
  nvs_handle_t nvs;
  if (nvs_open(this->space_, NVS_READWRITE, &nvs) != ESP_OK)
    return;
  for (size_t part = 0; part < MAX_PARTS; part++) {
    char key[8];
    part_key(key, slot, part);
    nvs_erase_key(nvs, key);
  }
  nvs_commit(nvs);
  nvs_close(nvs);
}

uint32_t PictureStore::start(uint32_t tag) {
  std::lock_guard<std::mutex> lock(this->mutex_);
  this->next_ = {0, 0, tag, this->version_.load() != 0 ? 1 - this->head_.slot : 0};
  this->erase_slot_(this->next_.slot);  // Reste eines abgebrochenen Versuchs
  this->open_ = true;
  if (++this->ticket_ == 0)
    this->ticket_ = 1;
  return this->ticket_;
}

bool PictureStore::add(uint32_t ticket, const uint8_t *data, size_t len) {
  std::lock_guard<std::mutex> lock(this->mutex_);
  if (!this->open_ || ticket != this->ticket_)
    return false;
  // Nach einem kuerzeren Stueck darf keines mehr kommen
  bool ok = len > 0 && len <= PART && this->next_.size % PART == 0 && this->next_.size + len <= MAX_SIZE;
  if (ok) {
    char key[8];
    part_key(key, this->next_.slot, this->next_.size / PART);
    ok = this->put_(key, data, len);
  }
  if (!ok) {
    this->open_ = false;
    this->erase_slot_(this->next_.slot);
    return false;
  }
  this->next_.version = picture_checksum(data, len, this->next_.version);
  this->next_.size += len;
  return true;
}

bool PictureStore::finish(uint32_t ticket, uint32_t expected) {
  std::lock_guard<std::mutex> lock(this->mutex_);
  if (!this->open_ || ticket != this->ticket_)
    return false;
  this->open_ = false;
  if (this->next_.version == 0 || (expected != 0 && expected != this->next_.version) ||
      !this->put_("kopf", &this->next_, sizeof(this->next_))) {
    this->erase_slot_(this->next_.slot);
    return false;
  }
  this->head_ = this->next_;
  this->version_ = this->head_.version;
  this->erase_slot_(1 - this->head_.slot);
  ESP_LOGI(TAG, "Bild %08x gespeichert, %u Bytes", (unsigned) this->head_.version, (unsigned) this->head_.size);
  return true;
}

bool PictureStore::save(const uint8_t *data, size_t len, uint32_t tag) {
  const uint32_t ticket = this->start(tag);
  for (size_t at = 0; at < len; at += PART) {
    if (!this->add(ticket, data + at, std::min(PART, len - at)))
      return false;
  }
  return this->finish(ticket);
}

void PictureStore::forget() {
  std::lock_guard<std::mutex> lock(this->mutex_);
  this->open_ = false;
  this->version_ = 0;
  this->head_ = {};
  nvs_handle_t nvs;
  if (nvs_open(this->space_, NVS_READWRITE, &nvs) != ESP_OK)
    return;
  nvs_erase_all(nvs);
  nvs_commit(nvs);
  nvs_close(nvs);
}

size_t PictureStore::read(uint32_t version, size_t part, uint8_t *out) {
  std::lock_guard<std::mutex> lock(this->mutex_);
  if (version == 0 || version != this->head_.version || part * PART >= this->head_.size)
    return 0;
  nvs_handle_t nvs;
  if (nvs_open(this->space_, NVS_READONLY, &nvs) != ESP_OK)
    return 0;
  char key[8];
  part_key(key, this->head_.slot, part);
  size_t len = PART;
  const bool ok = nvs_get_blob(nvs, key, out, &len) == ESP_OK;
  nvs_close(nvs);
  return ok && len == std::min(PART, (size_t) this->head_.size - part * PART) ? len : 0;
}

}  // namespace esphome::bild
