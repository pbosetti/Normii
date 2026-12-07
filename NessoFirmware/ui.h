#pragma once
#include <stdint.h>

namespace Ui {

struct Status {
  uint8_t mode = 0;      // 0 laser, 1 lens, 2 mouse
  int battery = -1;      // 0..100, <0 unknown
  bool connected = false;
  bool bias_learned = false;
  float rate_dps = 0;
  int current_ma = 0;    // battery current over 1 s, <0 discharging, 0 unknown
};

void begin();
void set_landscape(bool landscape);
// Redraws what changed; also handles the backlight and sleep timeouts.
void update(const Status &s, uint32_t now);
// Call on a key press, touch or connection change: the next update() wakes the display for a
// few seconds. The input still acts (a presenter's first press must work).
void activity(uint32_t now);
// Time since the last activity().
uint32_t idle_ms(uint32_t now);

}  // namespace Ui
