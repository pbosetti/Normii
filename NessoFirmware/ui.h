#pragma once
#include <stdint.h>

namespace Ui {

struct Status {
  uint8_t mode = 0;      // 0 laser, 1 lens, 2 mouse
  int battery = -1;      // 0..100, <0 unknown
  bool connected = false;
  bool bias_learned = false;
  float rate_dps = 0;
};

void begin();
void set_landscape(bool landscape);
// Redraws what changed; also handles dim/off timeouts.
void update(const Status &s, uint32_t now);
// Call on any input: wakes the display. The input still acts (a presenter's first press must work).
void activity(uint32_t now);

}  // namespace Ui
