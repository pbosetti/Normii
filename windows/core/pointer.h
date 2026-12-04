// Pointer motion maths, port of AppModel.handle / clampToScreens.
// Coordinates are y-down physical pixels (Windows virtual screen).
#pragma once

#include <span>

namespace Normii {

struct Point {
  double x = 0, y = 0;
  bool operator==(const Point &) const = default;
};

/// Half-open rectangle [left, right) x [top, bottom).
struct Rect {
  double left = 0, top = 0, right = 0, bottom = 0;
  bool contains(Point p) const {
    return p.x >= left && p.x < right && p.y >= top && p.y < bottom;
  }
  bool operator==(const Rect &) const = default;
};

/// gain = sensitivity * (1 + hypot(dx, dy) / 12) * scale;
/// returns {p.x + dx * gain, p.y + dy * gain} (y-down).
Point step(Point p, int dx, int dy, double sensitivity, double scale);

/// Returns p unchanged when inside any rect. Otherwise clamps p into each rect
/// (x to [left, right - 1], y to [top, bottom - 1]) and returns the clamped
/// point nearest to p. Empty span: returns p.
Point clamp(Point p, std::span<const Rect> rects);

} // namespace Normii
