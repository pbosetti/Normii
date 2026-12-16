// Nesso N1 BLE HID presenter for the Normii macOS app.
#include <M5Unified.h>
#include <driver/gpio.h>
#include <driver/rtc_io.h>
#include <esp_pm.h>
#include <esp_sleep.h>

#include "gestures.h"
#include "hid.h"
#include "motion.h"
#include "ui.h"

enum Mode : uint8_t { kLaser = 0, kLens = 1, kMouse = 2 };

// KEY1 (BtnA) is the yellow front key, KEY2 (BtnB) the left lateral key (confirmed on hardware).
static m5::Button_Class &yellow_key() { return M5.BtnA; }
static m5::Button_Class &lateral_key() { return M5.BtnB; }

constexpr uint8_t kUsageRight = 0x4F, kUsageLeft = 0x50;
constexpr uint32_t kImuPeriodUs = 5000, kIdleLoopMs = 20, kBatteryPeriodMs = 10000;
constexpr uint32_t kVendorMoveMs = 10, kVendorBeatMs = 2000;
// Deep sleep after this long without a key press or touch: Hid::standby_minutes() while
// connected (set from the Mac), kSleepAloneMs otherwise. Only the two keys wake the
// Nesso: it boots and reconnects in a few seconds, and that press is not sent.
constexpr uint32_t kSleepAloneMs = 3 * 60000;
constexpr uint32_t kSleepRetryMs = 60000;
// Internal I2C bus.
constexpr uint8_t kAddrE0 = 0x43, kAddrE1 = 0x44, kAddrTouch = 0x38, kAddrGauge = 0x55;
// PI4IOE5V6408 registers. E0 holds the keys (P0 yellow, P1 lateral), E1 holds VIN_DETECT (P5).
constexpr uint8_t kRegInput = 0x0F, kRegIntMask = 0x11, kRegIntStatus = 0x13;
constexpr uint8_t kE0KeysIntMask = 0b11111100;  // as M5Unified sets it
// FT6336U power mode register.
constexpr uint8_t kTouchPowerReg = 0xA5, kTouchHibernate = 0x03;
// BQ27220 Current(): the last 1 s conversion. M5Unified reads AverageCurrent() (0x14), which
// lags by tens of seconds.
constexpr uint8_t kGaugeCurrentReg = 0x0C;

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
static int g_current_ma = 0;
static uint32_t g_next_sleep_try = 0;
// Held while loop() works, released only while it idles (end of loop()), so light sleep
// never splits an I2C or SPI transfer. Null on the stock core, which has no power management.
static esp_pm_lock_handle_t g_awake = nullptr;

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
  if (b.wasPressed()) Ui::input(now);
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
    Ui::input(now);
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

// A failed read counts as USB: a nap or deep sleep would drop the serial port.
static bool usb_powered() {
  uint8_t v;
  return !M5.In_I2C.readRegister(kAddrE1, kRegInput, &v, 1, 400000) || (v & (1 << 5));
}

// The touch controller's INT is on SYS_IRQ too. deep_sleep() hibernates it so a touch cannot
// wake the Nesso; a low pulse on INT wakes it. The line is open drain (the expanders pull it
// low through the touch's INT), so driving it low is harmless when the touch is awake.
static void wake_touch() {
  pinMode(SYS_IRQ, OUTPUT);
  digitalWrite(SYS_IRQ, LOW);
  delay(1);
  pinMode(SYS_IRQ, INPUT_PULLUP);
}

// The expanders' open-drain INT lines share SYS_IRQ (GPIO3, an LP pin that can wake deep
// sleep) with the touch controller. Hibernate the touch, unmask only the two keys, clear
// what is latched, and sleep unless the line is still held low (then we would wake at once).
// Returns only on failure.
static void deep_sleep() {
  auto &e0 = M5.getIOExpander(0), &e1 = M5.getIOExpander(1);
  M5.In_I2C.writeRegister8(kAddrTouch, kTouchPowerReg, kTouchHibernate, 400000);
  Motion::set_active(false);  // already off unless yellow is held; M5.begin() reloads it
  e0.writeRegister8(kRegIntMask, kE0KeysIntMask);
  e1.writeRegister8(kRegIntMask, 0xFF);
  e0.readRegister8(kRegIntStatus);
  e1.readRegister8(kRegIntStatus);
  if (digitalRead(SYS_IRQ) == LOW) {
    wake_touch();
    Serial.println("sleep: SYS_IRQ held low, staying awake");
    return;
  }
  Serial.println("sleep: until a key");
  Serial.flush();
  M5.Display.setBrightness(0);
  M5.Display.sleep();
  rtc_gpio_pullup_en(static_cast<gpio_num_t>(SYS_IRQ));
  rtc_gpio_pulldown_dis(static_cast<gpio_num_t>(SYS_IRQ));
  // Only the keys: light sleep leaves its timer wake-up armed, which would end this at once.
  esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
  esp_sleep_enable_ext1_wakeup_io(1ULL << SYS_IRQ, ESP_EXT1_WAKEUP_ANY_LOW);
  esp_deep_sleep_start();
}

void setup() {
  // 80 MHz is plenty for BLE and a 200 Hz IMU loop. On a core built with power management
  // (NessoLowPower/, see LOW_POWER_PLAN.md) the chip also light-sleeps while loop() idles,
  // and Bluetooth sleeps between connection events. The stock core refuses esp_pm_configure().
  esp_pm_config_t pm = {.max_freq_mhz = 80, .min_freq_mhz = 80, .light_sleep_enable = true};
  if (esp_pm_configure(&pm) == ESP_OK) {
    esp_pm_lock_create(ESP_PM_NO_LIGHT_SLEEP, 0, "loop", &g_awake);
    esp_pm_lock_acquire(g_awake);
  } else {
    setCpuFrequencyMhz(80);
  }
  // The IR LED and the buzzer hang off transistors on these pins: drive them off rather
  // than leave them floating (GPIO9 is a strapping pin with a pull-up).
  for (uint8_t pin : {IR_TX_PIN, BEEP_PIN}) {
    pinMode(pin, OUTPUT);
    digitalWrite(pin, LOW);
  }
  Serial.begin(115200);
  Serial.printf("pm: light sleep %s\n", g_awake ? "on" : "off (stock core)");
  auto cause = esp_sleep_get_wakeup_cause();
  // The waking key press stays latched in E0's interrupt status, holding SYS_IRQ low: clear
  // it so that wake_touch() gives the touch a clean pulse.
  M5.In_I2C.begin(I2C_NUM_0, SDA, SCL);
  for (uint8_t addr : {kAddrE0, kAddrE1}) M5.In_I2C.readRegister8(addr, kRegIntStatus, 100000);
  M5.In_I2C.release();
  wake_touch();  // so that M5.begin() finds it
  auto cfg = M5.config();
  cfg.output_power = false;  // Grove port power: nothing is plugged in there
  M5.begin(cfg);
  // LoRa (SX1262) is unused: hold it in reset, ~1 mA less awake and in deep sleep (the
  // expander keeps its outputs). M5.begin() releases it again after a wake.
  M5.getIOExpander(0).digitalWrite(7, false);
  pinMode(SYS_IRQ, INPUT_PULLUP);
  // Light sleep floats every pin (ESP-IDF's guard against an ESD reset) except these: the IR
  // LED and the buzzer stay off, and the display's SPI lines stay driven, the panel deselected.
  for (uint8_t pin : {IR_TX_PIN, BEEP_PIN, SCK, MOSI, LCD_RS, LCD_CS})
    gpio_sleep_sel_dis(static_cast<gpio_num_t>(pin));
  Ui::begin();
  Motion::begin();
  Hid::begin();
  // The press that woke us is not input: the lateral key would switch to mouse mode.
  if (cause == ESP_SLEEP_WAKEUP_EXT1) {
    for (uint32_t t0 = millis(); millis() - t0 < 5000; delay(10)) {
      M5.update();
      if (!yellow_key().isPressed() && !lateral_key().isPressed()) break;
    }
  }
  g_last_imu_us = micros();
}

void loop() {
  M5.update();
  uint32_t now = millis();

  if (micros() - g_last_imu_us >= kImuPeriodUs) {
    g_last_imu_us += kImuPeriodUs;
    Motion::update();
  }

  // The setting arrives over Bluetooth, or from NVS at boot.
  static bool flipped = false;
  if (Hid::flipped() != flipped) {
    flipped = Hid::flipped();
    Ui::set_flipped(flipped);
    Motion::set_flipped(flipped);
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
  // The IMU only serves the yellow key in a pointer mode. Its 37 ms start-up fits inside
  // the 100 ms before a press counts as a hold, so powering it on key-down costs no delay.
  Motion::set_active(g_mode != kMouse && yellow);
  // Transient: every hold starts from the Mac's zoom setting (step 0).
  g_zoom = g_mode == kLens && g_pressed ? Motion::zoom_step(g_zoom) : 0;

  handle_touch(now);
  pump_vendor(now);

  if (now - g_last_battery >= kBatteryPeriodMs || g_last_battery == 0) {
    g_last_battery = now ? now : 1;
    int lvl = M5.Power.getBatteryLevel();
    g_battery = (lvl >= 0 && lvl <= 100) ? lvl : -1;
    Hid::set_battery(g_battery < 0 ? 0xFF : g_battery);
    // Only well after the last input, so the reading excludes the backlight.
    uint8_t b[2];
    if (Ui::idle_ms(now) >= 10000 &&
        M5.In_I2C.readRegister(kAddrGauge, kGaugeCurrentReg, b, 2, 100000))
      g_current_ma = int16_t(b[0] | b[1] << 8);
  }

  // Not on USB: the serial port must stay up for flashing, and the battery is charging.
  uint32_t standby_min = Hid::standby_minutes();
  bool may_sleep = !connected || standby_min;
  uint32_t sleep_after = connected ? standby_min * 60000 : kSleepAloneMs;
  if (may_sleep && Ui::idle_ms(now) >= sleep_after && !g_pressed && !g_mouse_buttons &&
      int32_t(now - g_next_sleep_try) >= 0) {
    g_next_sleep_try = now + kSleepRetryMs;
    if (!usb_powered()) deep_sleep();
  }

  Ui::Status s;
  s.mode = g_mode;
  s.battery = g_battery;
  s.connected = connected;
  s.bias_learned = Motion::bias_learned();
  s.rate_dps = Motion::rate_dps();
  s.current_ma = g_current_ma;
  s.standby_min = may_sleep ? sleep_after / 60000 : 0;
  Hid::peer_name(s.host, sizeof s.host);
  Ui::update(s, now);

  // Sleep until the next tick instead of spinning: the loop polls keys and touch over I2C.
  // 200 Hz while the IMU runs or a finger is down, 50 Hz otherwise.
  if (Motion::active() || g_touch.active) {
    uint32_t since = micros() - g_last_imu_us;
    uint32_t wait_ms = since < kImuPeriodUs ? (kImuPeriodUs - since) / 1000 : 0;
    delay(wait_ms ? wait_ms : 1);
  } else {
    g_last_imu_us = micros();  // IMU ticks restart from here, without a catch-up burst
    // Light sleep only here, and not on USB: it would drop the serial port.
    bool nap = g_awake && !usb_powered();
    if (nap) esp_pm_lock_release(g_awake);
    delay(kIdleLoopMs);
    if (nap) esp_pm_lock_acquire(g_awake);
  }
}
