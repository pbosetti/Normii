#include <cassert>
#include <cstdio>
#include <cstring>

#include "gestures.h"
#include "motion_math.h"
#include "ui.h"

using namespace Gestures;
using namespace MotionMath;

static Touch swipe(int x0, int y0, int x1, int y1, uint32_t ms = 150) {
  TouchTrack t;
  t.begin(x0, y0, 0);
  t.move((x0 + x1) / 2, (y0 + y1) / 2, ms / 2);
  t.move(x1, y1, ms);
  return t.end();
}

static void test_touch() {
  assert(swipe(100, 100, 40, 105) == Touch::SwipeLeft);
  assert(swipe(40, 100, 100, 95) == Touch::SwipeRight);
  assert(swipe(60, 200, 62, 120) == Touch::SwipeUp);
  assert(swipe(60, 100, 58, 190) == Touch::SwipeDown);
  assert(swipe(50, 50, 90, 90) == Touch::None);   // diagonal
  assert(swipe(50, 50, 60, 52) == Touch::None);   // moved, too short
  assert(swipe(50, 50, 54, 52, 100) == Touch::Tap);
  assert(swipe(50, 50, 52, 52, 300) == Touch::None);  // slow press is not a tap
  assert(is_right_half(120, 240) && !is_right_half(119, 240));
  assert(drag_gain(0) == 1.0f && drag_gain(-100) == 2.0f);
}

// Drives ClickTimer with (time, down) steps every ms; returns events.
struct Clicks {
  ClickTimer c;
  uint32_t t = 0;
  bool max_pressed = false;
  int doubles = 0;
  void run(bool down, uint32_t ms) {
    for (uint32_t i = 0; i < ms; i++, t++) {
      auto o = c.update(down, t);
      max_pressed |= o.pressed;
      doubles += o.double_click;
    }
  }
};

static void test_clicks() {
  {  // short press never sets pressed
    Clicks k;
    k.run(true, 99);
    k.run(false, 500);
    assert(!k.max_pressed && !k.doubles);
  }
  {  // hold sets pressed at 100 ms, release clears
    Clicks k;
    k.run(true, 99);
    assert(!k.max_pressed);
    k.run(true, 5);
    assert(k.max_pressed);
    assert(!k.c.update(false, k.t).pressed);
  }
  {  // double-click
    Clicks k;
    k.run(true, 120);
    k.run(false, 100);
    k.run(true, 120);
    k.run(false, 10);
    assert(k.doubles == 1);
  }
  {  // gap too long
    Clicks k;
    k.run(true, 120);
    k.run(false, 300);
    k.run(true, 120);
    k.run(false, 10);
    assert(k.doubles == 0);
  }
  {  // first press too long
    Clicks k;
    k.run(true, 250);
    k.run(false, 50);
    k.run(true, 100);
    k.run(false, 10);
    assert(k.doubles == 0);
  }
  {  // second press too long: no double, acts as hold
    Clicks k;
    k.run(true, 100);
    k.run(false, 50);
    k.max_pressed = false;
    k.run(true, 300);
    assert(k.max_pressed);
    k.run(false, 10);
    assert(k.doubles == 0);
  }
}

static bool near(float a, float b, float e) { return std::fabs(a - b) < e; }

static void test_motion() {
  Filter f;
  f.up = {1, 0, 0};  // wrong start, accel says up = +z
  for (int i = 0; i < 2000; i++)
    filter_update(f, {}, {0, 0, 1}, 0.005f);
  assert(near(f.up.z, 1, 0.01f));
  assert(f.bias_learned);  // 10 s of stillness

  // Bias learned from a constant offset.
  Filter g;
  for (int i = 0; i < 4000; i++)
    filter_update(g, {1, -0.5f, 0.3f}, {0, 0, 1}, 0.005f);
  assert(near(g.bias.x, 1, 0.05f) && near(g.bias.y, -0.5f, 0.05f));

  // Motion blocks bias learning.
  Filter m;
  for (int i = 0; i < 1000; i++)
    filter_update(m, {50, 0, 0}, {0, 0, 1}, 0.005f);
  assert(!m.bias_learned);

  // Gyro rotation moves "up" the right way: rotate +90 deg about x (no accel).
  Filter r;
  r.up = {0, 0, 1};
  for (int i = 0; i < 200; i++)
    filter_update(r, {90, 0, 0}, {0, 0, 0}, 0.005f);  // 1 s, accel ignored
  // up' = -w x up: +90 deg about x maps body-frame up from +z to +y.
  assert(near(r.up.y, 1, 0.02f) && near(r.up.z, 0, 0.02f));

  // Projection: device flat (up=+z), p=+y. Rotating about z = yaw, about x = pitch.
  Vec3 up{0, 0, 1}, p{0, 1, 0};
  Rates a = project({0, 0, 30}, up, p, 1, 1);
  assert(near(a.yaw, 30, 1e-3f) && near(a.pitch, 0, 1e-3f));
  Rates b = project({20, 0, 0}, up, p, 1, 1);
  assert(near(b.yaw, 0, 1e-3f) && near(b.pitch, 20, 1e-3f));
  Rates c = project({0, 0, 30}, up, p, -1, 1);
  assert(near(c.yaw, -30, 1e-3f));
  // p parallel to up: degenerate lateral axis gives zero pitch, no NaN.
  Rates d = project({1, 2, 3}, up, up, 1, 1);
  assert(d.pitch == 0);

  // The Nesso's real axes, in the measured pointing pose (flat, slightly rolled).
  Vec3 hold = normalized({0.05f, -0.18f, 0.98f});
  Rates roll = project(kPointAxis * 100, hold, kPointAxis, kYawSign, kPitchSign);
  assert(near(roll.pitch, 0, 1e-3f));  // rolling must not move the pointer vertically
  Rates tilt_down = project({0, -60, 0}, {0, 0, 1}, kPointAxis, kYawSign, kPitchSign);
  assert(near(tilt_down.pitch, 60, 1e-3f) && near(tilt_down.yaw, 0, 1e-3f));
  Rates turn_right = project({0, 0, -45}, {0, 0, 1}, kPointAxis, kYawSign, kPitchSign);
  assert(near(turn_right.yaw, 45, 1e-3f) && near(turn_right.pitch, 0, 1e-3f));

  // Lens zoom from roll (right = +): dead band, full scale at 90 deg, pitch window.
  auto rolled = [](float deg) {  // flat pose, rolled right by deg: up leans to -Y
    float r = deg * kDegToRad;
    return Vec3{0, -std::sin(r), std::cos(r)};
  };
  assert(zoom_step(rolled(0), 0) == 0 && zoom_step(rolled(4.9f), 0) == 0);
  assert(zoom_step(rolled(-4.9f), 0) == 0);
  assert(zoom_step(rolled(90), 0) == 63 && zoom_step(rolled(-90), 0) == -63);
  int half = zoom_step(rolled(47.5f), 0);  // halfway between 5 and 90 deg: 31.5 steps
  assert(half == 31 || half == 32);
  assert(zoom_step(rolled(170), 0) == 63);    // past 90 deg stays at the limit
  // Top edge 40 deg up: outside the pitch window, the last step is kept.
  float e = 40 * kDegToRad;
  assert(zoom_step({-std::sin(e), 0, std::cos(e)}, 17) == 17);
  float e2 = 25 * kDegToRad;
  assert(zoom_step({-std::sin(e2), 0, std::cos(e2)}, 17) == 0);

  // Flipped: the +X end points. The same gestures, made with that end, give the same output.
  Vec3 fp = point_axis(true);
  Rates f_tilt = project({0, 60, 0}, {0, 0, 1}, fp, kYawSign, kPitchSign);  // +X end down
  assert(near(f_tilt.pitch, 60, 1e-3f) && near(f_tilt.yaw, 0, 1e-3f));
  Rates f_turn = project({0, 0, -45}, {0, 0, 1}, fp, kYawSign, kPitchSign);
  assert(near(f_turn.yaw, 45, 1e-3f) && near(f_turn.pitch, 0, 1e-3f));
  Vec3 f_roll = {0, std::sin(60 * kDegToRad), std::cos(60 * kDegToRad)};  // rolled right
  assert(zoom_step(f_roll, 0, fp) > 0 && zoom_step(f_roll, 0) < 0);
  assert(zoom_step({std::sin(e), 0, std::cos(e)}, 17, fp) == 17);  // +X end 40 deg up

  // Remainder carry: 0.3 counts x 10 = 3, none lost.
  CountAccum acc;
  for (int i = 0; i < 10; i++) acc.add(0.3f, -0.3f);
  assert(acc.dx == 3 && acc.dy == -3);
  int16_t x, y;
  acc.take(x, y);
  assert(x == 3 && y == -3 && acc.dx == 0);
  // clamp keeps the excess
  CountAccum big;
  big.dx = 40000;
  big.take(x, y);
  assert(x == 32767 && big.dx == 7233);
}

static void test_ascii() {
  char out[32];
  Ui::to_ascii("Paolo\xE2\x80\x99s MacBook", out, sizeof out);
  assert(!std::strcmp(out, "Paolo's MacBook"));
  Ui::to_ascii("Citt\xC3\xA0 \xF0\x9F\x98\x80!", out, sizeof out);  // à, an emoji
  assert(!std::strcmp(out, "Citt? ?!"));
  Ui::to_ascii("abcdef", out, 4);  // cut to fit
  assert(!std::strcmp(out, "abc"));
  Ui::to_ascii("x\xE2", out, sizeof out);  // a cut sequence
  assert(!std::strcmp(out, "x?"));
}

int main() {
  test_ascii();
  test_touch();
  test_clicks();
  test_motion();
  std::puts("all tests passed");
}
