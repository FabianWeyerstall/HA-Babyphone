#pragma once
// Das Bild des Babyphones als ESPHome-Komponente, mit dem Weg fuer Home Assistant: Stuecke als Base64 in Aktionen.

#include "picture_store.h"

#include "esphome/core/automation.h"
#include "esphome/core/component.h"

#include <string>

namespace esphome::bild {

class BildComponent final : public Component {
 public:
  float get_setup_priority() const override { return setup_priority::DATA; }
  void setup() override;
  void loop() override;
  void dump_config() override;

  PictureStore &store() { return this->store_; }
  void add_change_trigger(Trigger<> *trigger) { this->trigger_ = trigger; }

  /// Kennung des Bildes, "kein" ohne Bild
  std::string name() const;
  size_t parts();
  /// Stueck `part` von `parts` (ab 0) annehmen. `checksum` ist fuer alle Stuecke eines Bildes gleich.
  bool receive(const std::string &checksum, int part, int parts, const std::string &base64);
  std::string send(int part);

 protected:
  PictureStore store_;
  Trigger<> *trigger_{nullptr};
  uint32_t told_{0};
  uint32_t ticket_{0};
  uint32_t incoming_{0};
  int next_{0};
};

}  // namespace esphome::bild
