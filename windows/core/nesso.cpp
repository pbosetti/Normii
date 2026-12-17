#include "nesso.h"

#include <algorithm>
#include <charconv>
#include <cmath>

namespace Normii {

std::array<uint8_t, 5> NessoReport::settings(int standby_minutes, bool flip) {
  return {report_id, static_cast<uint8_t>(std::clamp(standby_minutes, 0, 255)),
          static_cast<uint8_t>(flip ? 1 : 0), 0, 0};
}

std::optional<std::array<int, 3>>
NessoReport::version(std::span<const uint8_t> bytes) {
  if (bytes.size() != 4 || bytes[0] != report_id)
    return std::nullopt;
  return std::array<int, 3>{bytes[1], bytes[2], bytes[3]};
}

bool NessoReport::compatible(const std::array<int, 3> &firmware,
                             std::string_view app) {
  int major = -1, minor = -1;
  auto end = app.data() + app.size();
  auto r = std::from_chars(app.data(), end, major);
  if (r.ec != std::errc{} || r.ptr == end || *r.ptr != '.')
    return false;
  std::from_chars(r.ptr + 1, end, minor);
  return firmware[0] == major && firmware[1] == minor;
}

std::optional<NessoReport> NessoReport::parse(std::span<const uint8_t> bytes) {
  if (bytes.size() < 9 || bytes[0] != report_id || bytes[1] > 2)
    return std::nullopt;
  NessoReport r;
  r.mode = static_cast<NessoMode>(bytes[1]);
  r.pressed = (bytes[2] & 0x01) != 0;
  r.zoom = static_cast<int>(static_cast<int8_t>(bytes[2])) >> 1;
  r.dx = static_cast<int16_t>(static_cast<uint16_t>(bytes[3] | bytes[4] << 8));
  r.dy = static_cast<int16_t>(static_cast<uint16_t>(bytes[5] | bytes[6] << 8));
  if (bytes[7] <= 100)
    r.battery = bytes[7];
  r.swipe = bytes[8] == 1 ? 1 : bytes[8] == 2 ? -1 : 0;
  return r;
}

TrackerOutput NessoTracker::report(const NessoReport &r) {
  TrackerOutput out;
  auto &pointer = out.pointer;
  auto append = [&pointer](std::vector<PointerUpdate> v) {
    pointer.insert(pointer.end(), v.begin(), v.end());
  };
  if (r.mode != _mode) {
    append(end_press());
    _mode = r.mode;
    if (_mode != NessoMode::mouse)
      pointer.push_back(PointerUpdate::mode(effect()));
  }
  // Mouse mode drives the real cursor through the HID mouse report instead.
  bool pressed = r.pressed && _mode != NessoMode::mouse;
  if (pressed && !_pressed) {
    _pressed = true;
    pointer.push_back(PointerUpdate::press());
  }
  if (_pressed && _mode == NessoMode::lens && r.zoom != _zoom) {
    _zoom = r.zoom;
    pointer.push_back(PointerUpdate::zoom_to(std::pow(2.0, _zoom / 63.0)));
  }
  if (_pressed && (r.dx != 0 || r.dy != 0))
    pointer.push_back(PointerUpdate::move(r.dx, r.dy));
  if (!pressed)
    append(end_press());
  if (r.swipe != 0) {
    out.buttons.push_back({r.swipe, true});
    out.buttons.push_back({r.swipe, false});
  }
  return out;
}

std::vector<PointerUpdate> NessoTracker::reset() { return end_press(); }

std::vector<PointerUpdate> NessoTracker::end_press() {
  if (!_pressed)
    return {};
  _pressed = false;
  _zoom = 0;
  return {PointerUpdate::release()};
}

} // namespace Normii
