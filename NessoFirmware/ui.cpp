#include "ui.h"

#include <M5Unified.h>

#include <cstdio>
#include <cstring>

#include "icons.h"

namespace Ui {
namespace {

// Connected: backlight off soon after the last input (the screen is not needed to present).
// Not connected: stay readable longer, to follow pairing. Either way the panel sleeps later.
constexpr uint32_t kDarkMs = 3000, kDimMs = 30000, kOffMs = 120000, kInfoPeriodMs = 200;
constexpr uint8_t kBrightFull = 128, kBrightDim = 12;
// Rotation that puts the yellow key on top (portrait, confirmed) / on the left (landscape).
constexpr int kPortraitRotation = 2, kLandscapeRotation = 3;

// Dim and Dark only lower the backlight: the panel keeps its image, so waking is instant.
// Off puts the panel to sleep (slower to wake, needs a redraw).
enum class Power : uint8_t { Awake, Dim, Dark, Off };

Power g_power = Power::Awake;
uint32_t g_last_input = 0, g_last_info = 0;
bool g_landscape = false;
bool g_dirty = true;
Status g_drawn;
char g_info_drawn[40] = "";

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
  if (!std::strcmp(buf, g_info_drawn)) return;
  std::strcpy(g_info_drawn, buf);
  auto &d = M5.Display;
  d.fillRect(0, d.height() - 16, d.width(), 16, TFT_BLACK);
  d.setTextSize(1);
  d.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
  d.setCursor(2, d.height() - 12);
  d.print(buf);
}

void draw_all(const Status &s) {
  auto &d = M5.Display;
  d.fillScreen(TFT_BLACK);
  // rgb565_t: plain RGB565 words, as make_icons.swift writes them (uint16_t means swapped).
  d.pushImage((d.width() - kIconSize) / 2, (d.height() - kIconSize) / 2, kIconSize, kIconSize,
              reinterpret_cast<const lgfx::rgb565_t *>(mode_icon(s.mode)));
  draw_battery(s.battery);
  g_info_drawn[0] = 0;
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

void activity(uint32_t now) {
  g_last_input = now;
  if (g_power == Power::Awake) return;
  if (g_power == Power::Off) {
    M5.Display.wakeup();
    g_dirty = true;
  }
  M5.Display.setBrightness(kBrightFull);
  g_power = Power::Awake;
}

void update(const Status &s, uint32_t now) {
  uint32_t idle = now - g_last_input;
  if (s.connected && idle >= kDarkMs && (g_power == Power::Awake || g_power == Power::Dim)) {
    M5.Display.setBrightness(0);
    g_power = Power::Dark;
  } else if (!s.connected && idle >= kDimMs && g_power == Power::Awake) {
    M5.Display.setBrightness(kBrightDim);
    g_power = Power::Dim;
  }
  if (g_power != Power::Awake && g_power != Power::Off && idle >= kOffMs) {
    M5.Display.sleep();
    g_power = Power::Off;
  }
  if (g_power == Power::Off) return;

  if (g_dirty || s.mode != g_drawn.mode || s.battery != g_drawn.battery) {
    draw_all(s);
    g_dirty = false;
  } else if (now - g_last_info >= kInfoPeriodMs) {
    g_last_info = now;
    draw_info(s);
  }
  g_drawn = s;
}

}  // namespace Ui
