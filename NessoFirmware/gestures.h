// Pure input logic: no Arduino includes, host-testable.
#pragma once
#include <cstdint>
#include <cstdlib>

namespace Gestures {

enum class Touch : uint8_t { None, Tap, SwipeLeft, SwipeRight, SwipeUp, SwipeDown };

constexpr int kTapMaxMs = 200;
constexpr int kTapMaxPx = 8;
constexpr int kSwipeMinPx = 40;

struct TouchTrack {
  int x0 = 0, y0 = 0, x = 0, y = 0;
  uint32_t t0 = 0;
  bool active = false;
  bool moved = false;  // beyond tap limits: mouse mode starts dragging here

  void begin(int px, int py, uint32_t now) {
    x0 = x = px;
    y0 = y = py;
    t0 = now;
    active = true;
    moved = false;
  }
  void move(int px, int py, uint32_t now) {
    x = px;
    y = py;
    if (std::abs(x - x0) >= kTapMaxPx || std::abs(y - y0) >= kTapMaxPx ||
        now - t0 >= kTapMaxMs)
      moved = true;
  }
  // Classifies on release. Swipe needs a clearly dominant axis.
  Touch end() {
    active = false;
    int dx = x - x0, dy = y - y0;
    int ax = std::abs(dx), ay = std::abs(dy);
    if (!moved) return Touch::Tap;
    if (ax >= kSwipeMinPx && ax * 2 >= ay * 3)
      return dx < 0 ? Touch::SwipeLeft : Touch::SwipeRight;
    if (ay >= kSwipeMinPx && ay * 2 >= ax * 3)
      return dy < 0 ? Touch::SwipeUp : Touch::SwipeDown;
    return Touch::None;
  }
};

inline bool is_right_half(int x, int width) { return x >= width / 2; }

// Mild pointer acceleration for a per-frame touch delta in pixels.
inline float drag_gain(float delta_px) {
  float a = delta_px < 0 ? -delta_px : delta_px;
  return 1.0f + (a > 10.0f ? 10.0f : a) * 0.1f;
}

constexpr int kHoldMs = 100;
constexpr int kClickMaxMs = 250;
constexpr int kDoubleGapMs = 300;

// Yellow key in pointer mode: hold (>=100 ms) vs double-click.
struct ClickTimer {
  struct Out {
    bool pressed = false;
    bool double_click = false;
  };

  Out update(bool down, uint32_t now) {
    Out o;
    if (down && !_down) {
      _state = (_state == State::Wait && now - _t_release < kDoubleGapMs)
                   ? State::Down2
                   : State::Down1;
      _t_press = now;
    } else if (!down && _down) {
      bool short_press = now - _t_press < kClickMaxMs;
      if (_state == State::Down2) {
        o.double_click = short_press;
        _state = State::Idle;
      } else if (_state == State::Down1 && short_press) {
        _state = State::Wait;
        _t_release = now;
      } else {
        _state = State::Idle;
      }
    }
    if (_state == State::Wait && !down && now - _t_release >= kDoubleGapMs)
      _state = State::Idle;
    _down = down;
    // shortcut: a second press is not "held" until 250 ms (it may be a double-click), upgrade if that lag annoys
    int need = _state == State::Down2 ? kClickMaxMs : kHoldMs;
    o.pressed = down && (_state == State::Down1 || _state == State::Down2) &&
                now - _t_press >= static_cast<uint32_t>(need);
    return o;
  }
  void reset() { *this = ClickTimer{}; }

 private:
  enum class State : uint8_t { Idle, Down1, Wait, Down2 };
  State _state = State::Idle;
  bool _down = false;
  uint32_t _t_press = 0, _t_release = 0;
};

}  // namespace Gestures
