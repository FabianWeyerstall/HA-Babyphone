#pragma once

#include "esphome/core/defines.h"
#ifdef USE_STATION_PMIC

#include "esphome/components/i2c/i2c.h"

#include <algorithm>

namespace esphome::elternstation {

/// Stromchip AXP2101: 0x00 Bit 3 Akku vorhanden und Bit 5 Ladegeraet dran, 0xA4 Ladestand in Prozent
class Pmic : public i2c::I2CDevice {
 public:
  /// `percent`: -1 ohne Akku
  bool read(int &percent, bool &usb) {
    uint8_t state = 0, level = 0;
    if (!this->read_byte(0x00, &state) || !this->read_byte(0xA4, &level))
      return false;
    percent = (state & 0x08) != 0 ? std::min<int>(level, 100) : -1;
    usb = (state & 0x20) != 0;
    return true;
  }
};

}  // namespace esphome::elternstation

#endif
