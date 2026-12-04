#include "ui.h"

#include <M5Unified.h>

#include <climits>
#include <cstdio>
#include <cstring>

#include "icons.h"

namespace Ui {
namespace {

// Connected: display off soon after the last input (the screen is not needed to present).
// Not connected: stay readable longer, to follow pairing.
constexpr uint32_t kDarkMs = 3000, kDimMs = 30000, kOffMs = 120000, kInfoPeriodMs = 200;
constexpr uint8_t kBrightFull = 128, kBrightDim = 12;
// Rotation that puts the yellow key on top (portrait, confirmed) / on the left (landscape).
constexpr int kPortraitRotation = 2, kLandscapeRotation = 3;

// Off is backlight off and panel asleep: the panel draws current even with the backlight off,
// and waking it takes one command.
enum class Power : uint8_t { Awake, Dim, Off };

Power g_power = Power::Awake;
uint32_t g_last_input = 0, g_last_info = 0;
bool g_landscape = false;
bool g_dirty = true;
Status g_drawn;
char g_info_drawn[40] = "";
int g_current_drawn = 0;

const uint16_t *mode_icon(uint8_t m) {
  return m == 0 ? kIcon_laser : (m == 1 ? kIcon_magnifier : kIcon_mouse);
}

void draw_battery(int level) {
  auto &d = M5.Display;
  int w = d.width(), x = w - 44, y = 4;
  d.fillRect(x - 2, y, 46, 18, TFT_BLACK);
  d.drawRect(x, y + 2, 28, 14, TFT_WHITE);
  d.fillRect(x + 28, y + 6, 3, 6, TFT_WHITE);
  if (level >= 0) {
    uint16_t c = level < 20 ? TFT_RED : TFT_GREEN;
    d.fillRect(x + 2, y + 4, level * 24 / 100, 10, c);
  }
  d.setTextSize(1);
  d.setTextColor(TFT_WHITE, TFT_BLACK);
  d.setCursor(x - 28, y + 5);
  if (level >= 0) d.printf("%3d%%", level);
  else d.print(" --");
}

void draw_info(const Status &s) {
  char buf[40];
  char gyro[16];
  if (s.bias_learned) std::snprintf(gyro, sizeof gyro, "calibrated");
  else std::snprintf(gyro, sizeof gyro, "%.1f dps", s.rate_dps);
  std::snprintf(buf, sizeof buf, "%s | %s", s.connected ? "connected" : "pairing...", gyro);
  auto &d = M5.Display;
  d.setTextSize(1);
  d.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
  if (std::strcmp(buf, g_info_drawn)) {
    std::strcpy(g_info_drawn, buf);
    d.fillRect(0, d.height() - 16, d.width(), 16, TFT_BLACK);
    d.setCursor(2, d.height() - 12);
    d.print(buf);
  }
  // Top left: the measured battery current, to judge power changes.
  if (s.current_ma != g_current_drawn) {
    g_current_drawn = s.current_ma;
    d.fillRect(0, 4, 48, 18, TFT_BLACK);
    d.setCursor(2, 9);
    if (s.current_ma) d.printf("%dmA", s.current_ma);
  }
}

void draw_all(const Status &s) {
  auto &d = M5.Display;
  d.fillScreen(TFT_BLACK);
  // rgb565_t: plain RGB565 words, as make_icons.swift writes them (uint16_t means swapped).
  d.pushImage((d.width() - kIconSize) / 2, (d.height() - kIconSize) / 2, kIconSize, kIconSize,
              reinterpret_cast<const lgfx::rgb565_t *>(mode_icon(s.mode)));
  draw_battery(s.battery);
  g_info_drawn[0] = 0;
  g_current_drawn = INT_MIN;  // fillScreen erased it
  draw_info(s);
}

}  // namespace

void begin() {
  M5.Display.setBrightness(kBrightFull);
  M5.Display.setRotation(kPortraitRotation);
}

void set_landscape(bool landscape) {
  g_landscape = landscape;
  M5.Display.setRotation(landscape ? kLandscapeRotation : kPortraitRotation);
  g_dirty = true;
}

void activity(uint32_t now) { g_last_input = now; }

uint32_t idle_ms(uint32_t now) { return now - g_last_input; }

void update(const Status &s, uint32_t now) {
  uint32_t idle = now - g_last_input;
  Power target = s.connected ? (idle < kDarkMs ? Power::Awake : Power::Off)
                 : idle < kDimMs ? Power::Awake
                 : idle < kOffMs ? Power::Dim
                                 : Power::Off;
  if (target == Power::Off) {
    if (g_power != Power::Off) {
      M5.Display.setBrightness(0);
      M5.Display.sleep();
      g_power = Power::Off;
    }
    return;  // nobody sees it: no SPI traffic until activity()
  }
  if (g_power == Power::Off) {
    // Runs after the loop sent the input's report, so waking never delays a press.
    M5.Display.wakeup();
    delay(5);  // ST7789: 5 ms after sleep-out before the next command
    g_dirty = true;
  }

  if (g_dirty || s.mode != g_drawn.mode || s.battery != g_drawn.battery) {
    draw_all(s);
    g_dirty = false;
  } else if (now - g_last_info >= kInfoPeriodMs) {
    g_last_info = now;
    draw_info(s);
  }
  g_drawn = s;
  // After drawing, so a woken panel never shows its stale image.
  if (target != g_power) {
    M5.Display.setBrightness(target == Power::Awake ? kBrightFull : kBrightDim);
    g_power = target;
  }
}

}  // namespace Ui
