#include "bild.h"

#include "esphome/core/alloc_helpers.h"
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"

#include <cstdio>
#include <cstdlib>
#include <memory>

namespace esphome::bild {

static const char *const TAG = "bild";

void BildComponent::setup() {
  this->store_.begin("bild");
  this->told_ = this->store_.version();
}

void BildComponent::loop() {
  const uint32_t version = this->store_.version();
  if (version == this->told_)
    return;
  this->told_ = version;
  if (this->trigger_ != nullptr)
    this->trigger_->trigger();
}

void BildComponent::dump_config() { ESP_LOGCONFIG(TAG, "Bild: %s", this->name().c_str()); }

std::string BildComponent::name() const {
  const uint32_t version = this->store_.version();
  char text[12];
  snprintf(text, sizeof(text), version == 0 ? "kein" : "%08x", (unsigned) version);
  return text;
}

size_t BildComponent::parts() { return (this->store_.size() + PictureStore::PART - 1) / PictureStore::PART; }

bool BildComponent::receive(const std::string &checksum, int part, int parts, const std::string &base64) {
  const uint32_t version = strtoul(checksum.c_str(), nullptr, 16);
  if (version == 0 || parts < 1 || parts > (int) PictureStore::MAX_PARTS || part < 0 || part >= parts)
    return false;
  if (part == 0) {
    this->ticket_ = this->store_.start();
    this->incoming_ = version;
    this->next_ = 0;
  }
  if (version != this->incoming_ || part != this->next_)
    return false;
  this->next_++;
  if (base64.size() > PictureStore::PART / 3 * 4)
    return false;
  auto data = std::make_unique<uint8_t[]>(PictureStore::PART);
  const size_t len = base64_decode(base64, data.get(), PictureStore::PART);
  if (part == 0 && (len < 3 || data[0] != 0xFF || data[1] != 0xD8))
    return false;  // kein JPEG
  return this->store_.add(this->ticket_, data.get(), len) &&
         (part + 1 < parts || this->store_.finish(this->ticket_, version));
}

std::string BildComponent::send(int part) {
  if (part < 0)
    return "";
  auto data = std::make_unique<uint8_t[]>(PictureStore::PART);
  const size_t len = this->store_.read(this->store_.version(), part, data.get());
  return base64_encode(data.get(), len);
}

}  // namespace esphome::bild
