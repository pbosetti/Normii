#include "ui.h"

#include <M5Unified.h>

#include <cstdio>
#include <cstring>

#include "icons.h"
#include "splash.h"
#include "version.h"

namespace Ui {
namespace {

// Connected: display off soon after the last input (the screen is not needed to present).
// Not connected: stay readable longer, to follow pairing.
constexpr uint32_t kDarkMs = 3000, kDimMs = 30000, kOffMs = 120000, kInfoPeriodMs = 200;
constexpr uint8_t kBrightFull = 128, kBrightDim = 12;
// The boot splash stays on, at full brightness, until the first input or this long after boot.
// Its help band cycles through the kHelp frames, one every kHelpFrameMs.
constexpr uint32_t kSplashMs = 60000, kHelpFrameMs = 2000;
// Rotation that puts the yellow key on top (portrait, confirmed) / on the left (landscape).
// Flipped adds 180 degrees in portrait only: mouse mode is held the same way either way.
// Touch coordinates follow the rotation.
constexpr int kPortraitRotation = 2, kLandscapeRotation = 3;

// Off is backlight off and panel asleep: the panel draws current even with the backlight off,
// and waking it takes one command.
enum class Power : uint8_t { Awake, Dim, Off };

// Font2: 16 px tall, twice the default font. Top row: the battery; below it the mode icon,
// and kRows text rows under it (portrait) or beside it (landscape: the display is 135 px tall).
constexpr int kTopH = 36, kRowH = 18, kRows = 4;

Power g_power = Power::Awake;
uint32_t g_last_input = 0, g_last_info = 0;
bool g_landscape = false, g_flipped = false;
bool g_dirty = true;
bool g_splash = true;
int g_help_frame = -1;  // the frame shown, -1 none
Status g_drawn;
char g_rows_drawn[kRows][80];

const uint16_t *mode_icon(uint8_t m) {
  return m == 0 ? kIcon_laser : (m == 1 ? kIcon_magnifier : kIcon_mouse);
}

struct Layout {
  int icon_x, icon_y, text_x, text_y, text_w;
};

Layout layout() {
  int w = M5.Display.width(), h = M5.Display.height();
  int text_y = h - kRows * kRowH - 2;
  if (g_landscape)
    return {5, kTopH + (h - kTopH - kIconSize) / 2, kIconSize + 10, text_y, w - kIconSize - 12};
  return {(w - kIconSize) / 2, kTopH + (text_y - kTopH - kIconSize) / 2, 2, text_y, w - 4};
}

void draw_battery(int level) {
  auto &d = M5.Display;
  int x = d.width() - 64, y = 4;  // body 56 x 28, tip 6 x 12
  d.fillRect(x - 40, y, 104, 28, TFT_BLACK);
  d.drawRect(x, y, 56, 28, TFT_WHITE);
  d.drawRect(x + 1, y + 1, 54, 26, TFT_WHITE);
  d.fillRect(x + 56, y + 8, 6, 12, TFT_WHITE);
  if (level >= 0) {
    uint16_t c = level < 20 ? TFT_RED : TFT_GREEN;
    d.fillRect(x + 4, y + 4, level * 48 / 100, 20, c);
  }
  char buf[8];
  std::snprintf(buf, sizeof buf, level >= 0 ? "%d%%" : "--", level);
  d.setTextColor(TFT_WHITE, TFT_BLACK);
  d.setTextDatum(top_right);
  d.drawString(buf, x - 4, y + 6);
}

// Redraws a row only if its text changed: left-aligned, plus optional right-aligned text.
void draw_row(int row, const char *left, const char *right = "") {
  char key[sizeof g_rows_drawn[0]];
  std::snprintf(key, sizeof key, "%s\t%s", left, right);
  if (!std::strcmp(key, g_rows_drawn[row])) return;
  std::strcpy(g_rows_drawn[row], key);
  auto &d = M5.Display;
  Layout l = layout();
  int y = l.text_y + row * kRowH;
  d.fillRect(l.text_x, y, l.text_w, kRowH, TFT_BLACK);
  d.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
  d.setTextDatum(top_left);
  d.drawString(left, l.text_x, y);
  d.setTextDatum(top_right);
  d.drawString(right, l.text_x + l.text_w, y);
}

void draw_info(const Status &s) {
  char gyro[16], buf[40];
  if (s.bias_learned) std::snprintf(gyro, sizeof gyro, "calibrated");
  else std::snprintf(gyro, sizeof gyro, "%.1f dps", s.rate_dps);
  draw_row(0, s.connected ? "connected" : "pairing...", gyro);

  if (s.standby_min) std::snprintf(buf, sizeof buf, "stand-by time: %d min", s.standby_min);
  else std::snprintf(buf, sizeof buf, "stand-by time: never");
  draw_row(1, buf);

  to_ascii(s.host, buf, sizeof buf);
  // Cut to the row's width, ending in "...".
  int w = layout().text_w;
  for (size_t n = std::strlen(buf); n > 3 && M5.Display.textWidth(buf) > w; n--)
    std::strcpy(buf + n - 4, "...");
  draw_row(2, buf);

  // The measured battery current, to judge power changes.
  if (s.current_ma) std::snprintf(buf, sizeof buf, "%d mA", s.current_ma);
  else buf[0] = 0;
  draw_row(3, buf);
}

void draw_all(const Status &s) {
  auto &d = M5.Display;
  d.fillScreen(TFT_BLACK);
  Layout l = layout();
  // rgb565_t: plain RGB565 words, as make_icons.swift writes them (uint16_t means swapped).
  d.pushImage(l.icon_x, l.icon_y, kIconSize, kIconSize,
              reinterpret_cast<const lgfx::rgb565_t *>(mode_icon(s.mode)));
  draw_battery(s.battery);
  // Small, just above the text rows.
  d.setFont(&fonts::Font0);
  d.setTextColor(TFT_DARKGREY, TFT_BLACK);
  d.setTextDatum(top_left);
  d.drawString("v" NORMII_VERSION_STRING, l.text_x, l.text_y - 12);
  d.setFont(&fonts::Font2);
  for (auto &r : g_rows_drawn) r[0] = 1;  // fillScreen erased them: no text matches
  draw_info(s);
}

void draw_help(int frame) {
  g_help_frame = frame;
  M5.Display.pushImage(0, kHelpTop, kSplashWidth, kHelpHeight,
                       reinterpret_cast<const lgfx::rgb565_t *>(kHelp[frame]));
}

void draw_splash(uint32_t now) {
  M5.Display.pushImage(0, 0, kSplashWidth, kSplashHeight,
                       reinterpret_cast<const lgfx::rgb565_t *>(kSplash));
  draw_help(now / kHelpFrameMs % kHelpFrames);
}

void apply_rotation() {
  M5.Display.setRotation(g_landscape ? kLandscapeRotation
                                     : (kPortraitRotation + (g_flipped ? 2 : 0)) % 4);
  g_dirty = true;
}

}  // namespace

void begin() {
  M5.Display.setBrightness(kBrightFull);
  M5.Display.setFont(&fonts::Font2);
  M5.Display.setRotation(kPortraitRotation);
  draw_splash(millis());
}

void set_landscape(bool landscape) {
  g_landscape = landscape;
  apply_rotation();
}

void set_flipped(bool flipped) {
  g_flipped = flipped;
  apply_rotation();
  if (g_splash) draw_splash(millis());
}

void activity(uint32_t now) { g_last_input = now; }

void input(uint32_t now) {
  activity(now);
  if (g_splash) {
    g_splash = false;
    g_dirty = true;
  }
}

uint32_t idle_ms(uint32_t now) { return now - g_last_input; }

void update(const Status &s, uint32_t now) {
  if (g_splash) {
    if (now < kSplashMs) {
      int frame = now / kHelpFrameMs % kHelpFrames;
      if (frame != g_help_frame) draw_help(frame);  // only the band: about 3 ms
      return;
    }
    g_splash = false;
    g_dirty = true;
  }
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
