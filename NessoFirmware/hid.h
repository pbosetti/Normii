#pragma once
#include <stddef.h>
#include <stdint.h>

namespace Hid {

enum Event : uint8_t { kEventNone = 0, kEventSwipeUp = 1, kEventSwipeDown = 2 };

void begin();
bool is_connected();
// Deep-sleep timeout while connected, as last set by the Mac; 0 means never.
uint8_t standby_minutes();
// Screen flipped 180 degrees (the USB end points), as last set by the Mac.
bool flipped();
// Name of the connected computer (UTF-8), empty until read, shortly after connecting.
void peer_name(char *out, size_t size);
void set_battery(uint8_t level);  // 0..100, 0xFF unknown (ignored for the BAS)
void send_key_tap(uint8_t usage);
void send_mouse(uint8_t buttons, int dx, int dy);
// mode: 0 laser, 1 lens, 2 mouse; zoom: -63..63, packed in flags bits 1-7.
// Battery byte comes from set_battery(). Returns false if the notification could not be queued.
bool send_state(uint8_t mode, bool pressed, int zoom, int16_t dx, int16_t dy, uint8_t event);

}  // namespace Hid
