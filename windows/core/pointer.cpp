#include "pointer.h"

#include <algorithm>
#include <cmath>

namespace Normii {

Point step(Point p, int dx, int dy, double sensitivity, double scale) {
  double speed = std::hypot(static_cast<double>(dx), static_cast<double>(dy));
  double gain = sensitivity * (1 + speed / 12) * scale;
  return {p.x + dx * gain, p.y + dy * gain};
}

Point clamp(Point p, std::span<const Rect> rects) {
  for (const Rect &r : rects)
    if (r.contains(p))
      return p;
  bool have = false;
  Point best = p;
  double best_dist = 0;
  for (const Rect &r : rects) {
    Point c{std::min(std::max(p.x, r.left), r.right - 1),
            std::min(std::max(p.y, r.top), r.bottom - 1)};
    double d = std::hypot(c.x - p.x, c.y - p.y);
    if (!have || d < best_dist) {
      have = true;
      best = c;
      best_dist = d;
    }
  }
  return best;
}

} // namespace Normii
