#pragma once
#include <stddef.h>
#include <stdint.h>

namespace Ui {

struct Status {
  uint8_t mode = 0;      // 0 laser, 1 lens, 2 mouse
  int battery = -1;      // 0..100, <0 unknown
  bool connected = false;
  bool bias_learned = false;
  float rate_dps = 0;
  int current_ma = 0;    // battery current over 1 s, <0 discharging, 0 unknown
  int standby_min = 0;   // deep sleep on battery after this long idle, 0 never
  char host[32] = "";    // connected computer's name, UTF-8, empty if unknown
};

void begin();
void set_landscape(bool landscape);
// Turns the portrait display 180 degrees (the other end of the Nesso points). Mouse mode's
// landscape is unchanged.
void set_flipped(bool flipped);
// Redraws what changed; also handles the backlight and sleep timeouts.
void update(const Status &s, uint32_t now);
// Call on a key press, touch or connection change: the next update() wakes the display for a
// few seconds. The input still acts (a presenter's first press must work).
void activity(uint32_t now);
// Call on a key press or the start of a touch: activity(), and it ends the boot splash screen.
void input(uint32_t now);
// Time since the last activity().
uint32_t idle_ms(uint32_t now);

// The display font is ASCII only: copies UTF-8 text with ’ and ‘ as ' and any other non-ASCII
// character as ?. out must hold size bytes, size > 0.
inline void to_ascii(const char *utf8, char *out, size_t size) {
  size_t n = 0;
  for (const uint8_t *p = reinterpret_cast<const uint8_t *>(utf8); *p && n + 1 < size;) {
    if (*p < 0x80) {
      out[n++] = *p < 0x20 ? '?' : char(*p);
      p++;
      continue;
    }
    out[n++] = (p[0] == 0xE2 && p[1] == 0x80 && (p[2] == 0x98 || p[2] == 0x99)) ? '\'' : '?';
    p++;
    while ((*p & 0xC0) == 0x80) p++;  // the rest of the sequence
  }
  out[n] = 0;
}

}  // namespace Ui
