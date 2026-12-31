#include "esphome/core/defines.h"
#if defined(USE_PICTURE) && !defined(USE_STATION_LANDSCAPE)

#include "picture_loader.h"

#include "background.h"

#include "esphome/core/hal.h"
#include "esphome/core/log.h"

#include <src/libs/tjpgd/tjpgd.h>

#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <algorithm>
#include <cstring>
#include <memory>

namespace esphome::elternstation {

static const char *const TAG = "hintergrund";

static constexpr size_t PIXELS = BACKGROUND_SIZE * BACKGROUND_SIZE;
static constexpr size_t JPEG_WORK = 8 * 1024;

struct Free {
  void operator()(void *p) const { heap_caps_free(p); }
};
template<typename T> using Big = std::unique_ptr<T[], Free>;
template<typename T> static Big<T> big(size_t count) {
  return Big<T>(static_cast<T *>(heap_caps_malloc(count * sizeof(T), MALLOC_CAP_SPIRAM)));
}

// ---------------------------------------------------------------------
struct Source {
  const uint8_t *data;
  size_t left;
  uint8_t *rgb;
};

static size_t jpeg_in(JDEC *jd, uint8_t *out, size_t len) {
  auto *source = static_cast<Source *>(jd->device);
  len = std::min(len, source->left);
  if (out != nullptr)
    memcpy(out, source->data, len);
  source->data += len;
  source->left -= len;
  return len;
}

static int jpeg_out(JDEC *jd, void *bitmap, JRECT *rect) {
  auto *source = static_cast<Source *>(jd->device);
  const auto *in = static_cast<const uint8_t *>(bitmap);
  for (int y = rect->top; y <= rect->bottom; y++) {
    uint8_t *out = source->rgb + (y * BACKGROUND_SIZE + rect->left) * 3;
    for (int x = rect->left; x <= rect->right; x++, in += 3, out += 3)
      out[0] = in[2], out[1] = in[1], out[2] = in[0];  // kommt als BGR
  }
  if (rect->left == 0)
    vTaskDelay(1);  // der Rest des Geraets soll nicht warten
  return 1;
}

bool picture_decode(const uint8_t *jpeg, size_t len, uint8_t *rgb, uint8_t *soft, uint16_t *out) {
  Source source{jpeg, len, rgb};
  auto work = big<uint8_t>(JPEG_WORK);
  if (work == nullptr)
    return false;
  JDEC jd;
  JRESULT result = jd_prepare(&jd, jpeg_in, work.get(), JPEG_WORK, &source);
  if (result == JDR_OK && (jd.width != BACKGROUND_SIZE || jd.height != BACKGROUND_SIZE))
    result = JDR_FMT2;
  if (result == JDR_OK)
    result = jd_decomp(&jd, jpeg_out, 0);
  if (result != JDR_OK) {
    ESP_LOGW(TAG, "Bild laesst sich nicht entpacken (%d)", (int) result);
    return false;
  }
  background_render(rgb, soft, out, []() { vTaskDelay(1); });
  return true;
}

// ---------------------------------------------------------------------
static uint32_t tag_of(const std::string &name) {
  return bild::picture_checksum(reinterpret_cast<const uint8_t *>(name.data()), name.size());
}

bool PictureLoader::loop(uint32_t now, const std::string &name, bool settled) {
  if (this->store_ == nullptr || this->busy_.load())
    return false;
  const uint32_t tag = this->client_ != nullptr ? tag_of(name) : 0;
  bool changed = false;
  if (tag != this->tag_) {
    changed = this->shown_ != 0;
    this->shown_ = 0;  // gehoert zu einem anderen Babyphone
    this->tag_ = tag;
    this->failed_ = 0;
  }
  if (this->finished_) {
    this->finished_ = false;
    if (this->job_tag_ == tag) {
      if (this->job_ok_) {
        this->front_ = 1 - this->front_;
        this->shown_ = this->job_version_;
        this->failed_ = 0;
        return true;
      }
      this->wait_ = this->failed_ == this->job_version_ ? std::min(this->wait_ * 2, RETRY_MAX_MS) : RETRY_MS;
      this->failed_ = this->job_version_;
      this->failed_at_ = now;
    }
  }

  const uint32_t stored = this->store_->tag() == tag ? this->store_->version() : 0;
  uint32_t wanted = stored;
  if (this->client_ != nullptr && this->client_->picture(wanted)) {
    if (wanted == 0 && stored != 0)
      this->store_->forget();
    // Holen geht nur ueber WLAN, bis dahin bleibt das bisherige
    else if (wanted != stored && !this->client_->is_wifi_up())
      wanted = stored;
  } else {
    wanted = stored;
  }
  if (wanted == this->shown_)
    return changed;
  if (wanted == 0) {
    this->shown_ = 0;
    return true;
  }
  if (changed || !settled || (this->failed_ == wanted && now - this->failed_at_ < this->wait_))
    return changed;
  this->job_version_ = wanted;
  this->job_tag_ = tag;
  this->busy_ = true;
  if (xTaskCreate(PictureLoader::task_, "bild", 8192, this, 1, nullptr) != pdPASS) {
    this->job_ok_ = false;
    this->finished_ = true;
    this->busy_ = false;
  }
  return false;
}

void PictureLoader::task_(void *param) {
  auto *self = static_cast<PictureLoader *>(param);
  const uint32_t started = millis();
  self->job_ok_ = self->work_();
  ESP_LOGI(TAG, "Bild %08x %s nach %u ms", (unsigned) self->job_version_, self->job_ok_ ? "fertig" : "nicht geladen",
           (unsigned) (millis() - started));
  self->finished_ = true;
  self->busy_ = false;
  vTaskDelete(nullptr);
}

bool PictureLoader::load_(uint8_t *jpeg, size_t &len) {
  const uint32_t version = this->job_version_;
  if (this->store_->version() == version && this->store_->tag() == this->job_tag_) {
    len = 0;
    for (size_t i = 0; i < bild::PictureStore::MAX_PARTS; i++) {
      const size_t n = this->store_->read(version, i, jpeg + len);
      if (n == 0)
        break;
      len += n;
    }
    if (bild::picture_checksum(jpeg, len) == version)
      return true;
  }
  if (this->client_ == nullptr)
    return false;
  len = this->client_->fetch_picture(jpeg, bild::PictureStore::MAX_SIZE);
  if (len == 0 || bild::picture_checksum(jpeg, len) != version)
    return false;
  this->store_->save(jpeg, len, this->job_tag_);  // klappt das nicht, wird es nach dem naechsten Start neu geholt
  return true;
}

bool PictureLoader::work_() {
  const uint8_t back = 1 - this->front_;
  if (this->pixels_[back] == nullptr) {
    this->pixels_[back] = big<uint16_t>(PIXELS).release();  // bleibt fuer immer, das Display hat reichlich PSRAM
    if (this->pixels_[back] == nullptr)
      return false;
    auto &image = this->images_[back];
    image.header.magic = LV_IMAGE_HEADER_MAGIC;
    image.header.cf = LV_COLOR_FORMAT_RGB565;
    image.header.w = image.header.h = BACKGROUND_SIZE;
    image.header.stride = BACKGROUND_SIZE * 2;
    image.data_size = PIXELS * 2;
    image.data = reinterpret_cast<const uint8_t *>(this->pixels_[back]);
  }
  auto jpeg = big<uint8_t>(bild::PictureStore::MAX_SIZE);
  auto rgb = big<uint8_t>(PIXELS * 3), soft = big<uint8_t>(PIXELS * 3);
  size_t len = 0;
  return jpeg != nullptr && rgb != nullptr && soft != nullptr && this->load_(jpeg.get(), len) &&
         picture_decode(jpeg.get(), len, rgb.get(), soft.get(), this->pixels_[back]);
}

}  // namespace esphome::elternstation

#endif
