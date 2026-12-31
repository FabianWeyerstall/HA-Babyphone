#pragma once
// Akkustand der Displays. Kein ESPHome darin.

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>

namespace esphome::elternstation {

/// Das T-Display S3 misst nicht den Akku, sondern die gemeinsame Versorgung: am Ladegeraet rund 4,7 V, sonst die
/// Akkuspannung. Ob am Ladegeraet ein Akku haengt, verraet nur, ob das Geraet ohne Ladegeraet weiterlief:
/// Geht es beim Einstecken erst an, fehlt der Akku oder ist defekt. Ausnahme: Er war kurz davor fast leer.
class Lipo {
 public:
  static constexpr float USB_ABOVE = 4.35f;
  static constexpr int EMPTY_SOON = 15;  // Prozent
  /// Wird gespeichert
  enum class Cell : uint8_t { NEVER, MISSING, OK, LOW };

  /// `power_on`: Es war vorher ganz ohne Strom, kein Neustart im Betrieb
  void begin(Cell stored, bool power_on) {
    this->cell_ = stored;
    this->power_on_ = power_on;
  }
  void update(float volt) {
    if (!(volt > 2.5f)) {  // keine brauchbare Messung
      this->percent_ = -1;
      return;
    }
    this->on_usb_ = volt > USB_ABOVE;
    if (this->on_usb_) {
      this->percent_ = -1;
      if (this->power_on_ && this->cell_ == Cell::OK)
        this->cell_ = Cell::MISSING;
      this->power_on_ = false;
      return;
    }
    this->power_on_ = false;
    const int now = percent(volt);
    // Unter Last schwankt die Spannung, die Zahl soll nicht mitspringen
    if (this->percent_ < 0 || std::abs(now - this->percent_) >= 3 || now == 0)
      this->percent_ = now;
    if (this->percent_ <= EMPTY_SOON) {
      this->cell_ = Cell::LOW;
    } else if (this->cell_ != Cell::LOW || this->percent_ >= EMPTY_SOON + 10) {
      this->cell_ = Cell::OK;
    }
  }
  /// Mit Stromchip: Er weiss selbst, ob ein Akku steckt. `percent` -1: keiner da
  void measured(int percent, bool usb) {
    this->on_usb_ = usb;
    this->percent_ = percent;
    if (percent >= 0) {
      this->absent_ = 0;
      this->cell_ = Cell::OK;
    } else if (this->cell_ != Cell::NEVER && ++this->absent_ >= 3) {  // einzelne Messungen koennen danebengehen
      this->absent_ = 3;
      this->cell_ = Cell::MISSING;
    }
  }
  int percent() const { return this->percent_; }
  bool on_usb() const { return this->on_usb_; }
  Cell cell() const { return this->cell_; }
  /// Lief noch nie auf Akku: dann gibt es auch nichts anzuzeigen
  bool known() const { return this->cell_ != Cell::NEVER; }
  bool missing() const { return this->on_usb_ && this->cell_ == Cell::MISSING; }

  /// Uebliche Entladekurve bei kleiner Last, dazwischen gerade Linien
  static int percent(float volt) {
    static constexpr float CURVE[][2] = {{3.30f, 0},  {3.50f, 5},  {3.61f, 10}, {3.69f, 15}, {3.73f, 20}, {3.77f, 30}, {3.80f, 40},
                                         {3.84f, 50}, {3.87f, 60}, {3.95f, 70}, {4.02f, 80}, {4.10f, 90}, {4.17f, 100}};
    constexpr size_t N = sizeof(CURVE) / sizeof(CURVE[0]);
    if (!(volt > CURVE[0][0]))
      return 0;
    for (size_t i = 1; i < N; i++) {
      if (volt < CURVE[i][0]) {
        const float *a = CURVE[i - 1], *b = CURVE[i];
        return (int) std::lround(a[1] + (volt - a[0]) / (b[0] - a[0]) * (b[1] - a[1]));
      }
    }
    return 100;
  }

 protected:
  int percent_{-1};
  bool on_usb_{false}, power_on_{false};
  Cell cell_{Cell::NEVER};
  uint8_t absent_{0};
};

}  // namespace esphome::elternstation
