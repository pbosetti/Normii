// Nesso N1 BLE HID presenter for the Normii macOS app.
#include <M5Unified.h>

#include "gestures.h"
#include "hid.h"
#include "motion.h"
#include "ui.h"

enum Mode : uint8_t { kLaser = 0, kLens = 1, kMouse = 2 };

// KEY1 (BtnA) is the yellow front key, KEY2 (BtnB) the left lateral key (confirmed on hardware).
static m5::Button_Class &yellow_key() { return M5.BtnA; }
static m5::Button_Class &lateral_key() { return M5.BtnB; }

constexpr uint8_t kUsageRight = 0x4F, kUsageLeft = 0x50;
constexpr uint32_t kImuPeriodUs = 5000, kBatteryPeriodMs = 10000;
constexpr uint32_t kVendorMoveMs = 10, kVendorBeatMs = 2000;

static Mode g_mode = kLaser;
static Mode g_pointer_mode = kLaser;  // last of Laser/Lens
static bool g_pressed = false;
static uint8_t g_event = Hid::kEventNone;
static bool g_force_send = true;
static bool g_was_connected = false;
static uint8_t g_mouse_buttons = 0;  // bit0 left, bit1 right
static uint8_t g_sent_mode = 0xFF;
static bool g_sent_pressed = false;
static int g_zoom = 0, g_sent_zoom = 0;  // lens zoom step, only while held in lens mode
static uint32_t g_last_vendor = 0, g_last_battery = 0, g_last_imu_us = 0;
static int g_battery = -1;

static Gestures::ClickTimer g_clicks;
static Gestures::TouchTrack g_touch;
static float g_rem_x = 0, g_rem_y = 0;  // sub-pixel mouse remainders

static void set_mode(Mode m) {
  if (m == g_mode) return;
  if (g_mode == kMouse && g_mouse_buttons) {
    g_mouse_buttons = 0;
    Hid::send_mouse(0, 0, 0);
  }
  g_pressed = false;  // leaving pointer mode (or toggling lens) clears it
  g_clicks.reset();
  Motion::clear_counts();
  g_mode = m;
  if (m != kMouse) g_pointer_mode = m;
  Ui::set_landscape(m == kMouse);
  g_force_send = true;
}

static bool read_key(m5::Button_Class &b, uint32_t now) {
  // Only the press wakes the display: a long laser hold lets it go dark.
  if (b.wasPressed()) Ui::activity(now);
  return b.isPressed();
}

static void pump_vendor(uint32_t now) {
  if (!Hid::is_connected()) return;
  uint32_t since = now - g_last_vendor;
  bool changed = g_force_send || g_mode != g_sent_mode || g_pressed != g_sent_pressed ||
                 g_event != Hid::kEventNone;
  bool beat = since >= kVendorBeatMs;
  bool moving = g_pressed && since >= kVendorMoveMs;
  if (!changed && !beat && !moving) return;
  int16_t dx = 0, dy = 0;
  if (g_pressed) Motion::take_counts(dx, dy);
  if (!changed && !beat && !dx && !dy && g_zoom == g_sent_zoom) return;
  // A lost release or swipe would leave the Mac wrong until the next heartbeat: retry.
  // shortcut: motion counts of a failed send are dropped, fine for a few ms of jitter.
  if (!Hid::send_state(g_mode, g_pressed, g_zoom, dx, dy, g_event)) return;
  g_event = Hid::kEventNone;
  g_force_send = false;
  g_sent_mode = g_mode;
  g_sent_pressed = g_pressed;
  g_sent_zoom = g_zoom;
  g_last_vendor = now;
}

static void handle_touch(uint32_t now) {
  auto &t = M5.Touch.getDetail();
  if (t.wasPressed()) {
    Ui::activity(now);
    g_touch.begin(t.x, t.y, now);
  } else if (t.isPressed() && g_touch.active) {
    int prev_x = g_touch.x, prev_y = g_touch.y;
    bool was_moved = g_touch.moved;
    g_touch.move(t.x, t.y, now);
    Ui::activity(now);
    if (g_mode == kMouse && g_touch.moved) {
      // Skip the frame that crosses the tap dead zone so a tap never nudges the cursor.
      float dx = t.x - prev_x, dy = t.y - prev_y;
      if (!was_moved) dx = dy = 0;
      g_rem_x += dx * Gestures::drag_gain(dx);
      g_rem_y += dy * Gestures::drag_gain(dy);
      int ix = static_cast<int>(g_rem_x), iy = static_cast<int>(g_rem_y);
      g_rem_x -= ix;
      g_rem_y -= iy;
      if (ix || iy) Hid::send_mouse(g_mouse_buttons, ix, iy);
    }
  } else if (t.isPressed()) {
    Ui::activity(now);
  }
  if (!t.isPressed()) {
    if (g_touch.active) {
      Gestures::Touch g = g_touch.end();
      g_rem_x = g_rem_y = 0;
      if (g_mode == kMouse) {
        if (g == Gestures::Touch::Tap) {
          uint8_t b = Gestures::is_right_half(g_touch.x0, M5.Display.width()) ? 2 : 1;
          Hid::send_mouse(g_mouse_buttons | b, 0, 0);
          Hid::send_mouse(g_mouse_buttons, 0, 0);
        }
      } else {
        switch (g) {
          case Gestures::Touch::SwipeLeft: Hid::send_key_tap(kUsageLeft); break;
          case Gestures::Touch::SwipeRight: Hid::send_key_tap(kUsageRight); break;
          case Gestures::Touch::SwipeUp: g_event = Hid::kEventSwipeUp; break;
          case Gestures::Touch::SwipeDown: g_event = Hid::kEventSwipeDown; break;
          default: break;
        }
      }
    }
  }
}

void setup() {
  auto cfg = M5.config();
  M5.begin(cfg);
  Ui::begin();
  Motion::begin();
  Hid::begin();
  g_last_imu_us = micros();
}

void loop() {
  M5.update();
  uint32_t now = millis();

  if (micros() - g_last_imu_us >= kImuPeriodUs) {
    g_last_imu_us += kImuPeriodUs;
    Motion::update();
  }

  bool connected = Hid::is_connected();
  if (connected != g_was_connected) {
    g_was_connected = connected;
    g_force_send = true;
    Ui::activity(now);  // show the new link state
    if (!connected) {  // clear pressed and mouse buttons; vendor report goes out on reconnect
      g_pressed = false;
      g_mouse_buttons = 0;
      g_clicks.reset();
    }
  }

  bool yellow = read_key(yellow_key(), now);
  bool lateral = read_key(lateral_key(), now);
  static bool lateral_prev = false;
  if (lateral && !lateral_prev) set_mode(g_mode == kMouse ? g_pointer_mode : kMouse);
  lateral_prev = lateral;

  if (g_mode == kMouse) {
    uint8_t b = (g_mouse_buttons & ~1) | (yellow ? 1 : 0);
    if (b != g_mouse_buttons) {
      g_mouse_buttons = b;
      Hid::send_mouse(b, 0, 0);
    }
  } else {
    auto o = g_clicks.update(yellow, now);
    if (o.double_click) set_mode(g_mode == kLaser ? kLens : kLaser);
    if (o.pressed != g_pressed) {
      g_pressed = o.pressed;
      Motion::clear_counts();
    }
    if (!g_pressed) Motion::clear_counts();
  }
  // Transient: every hold starts from the Mac's zoom setting (step 0).
  g_zoom = g_mode == kLens && g_pressed ? Motion::zoom_step(g_zoom) : 0;

  handle_touch(now);
  pump_vendor(now);

  if (now - g_last_battery >= kBatteryPeriodMs || g_last_battery == 0) {
    g_last_battery = now ? now : 1;
    int lvl = M5.Power.getBatteryLevel();
    g_battery = (lvl >= 0 && lvl <= 100) ? lvl : -1;
    Hid::set_battery(g_battery < 0 ? 0xFF : g_battery);
  }

  Ui::Status s;
  s.mode = g_mode;
  s.battery = g_battery;
  s.connected = connected;
  s.bias_learned = Motion::bias_learned();
  s.rate_dps = Motion::rate_dps();
  Ui::update(s, now);

  // Sleep until the next IMU tick instead of spinning: the loop polls keys and touch over
  // I2C, so running it every 1 ms kept the CPU busy for nothing.
  uint32_t since = micros() - g_last_imu_us;
  uint32_t wait_ms = since < kImuPeriodUs ? (kImuPeriodUs - since) / 1000 : 0;
  delay(wait_ms ? wait_ms : 1);
}
