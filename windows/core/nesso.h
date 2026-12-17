// Nesso N1 vendor report parsing and press/move/zoom/release tracking.
// Port of NorwiiKit/Sources/NorwiiKit/NessoMonitor.swift (NessoReport,
// NessoTracker). Portable C++20: no platform headers.
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace Normii {

enum class NessoMode : uint8_t { laser = 0, lens = 1, mouse = 2 };

enum class PointerEffect { laser, magnifier };

/// One pointer event produced by the tracker.
struct PointerUpdate {
  enum class Kind { mode, press, move, release, zoom };
  Kind kind = Kind::press;
  PointerEffect effect = PointerEffect::laser; // Kind::mode only
  int dx = 0, dy = 0;                          // Kind::move only
  double zoom = 1;                             // Kind::zoom only: 2^(step/63)

  static PointerUpdate mode(PointerEffect e) { return {Kind::mode, e}; }
  static PointerUpdate press() { return {Kind::press}; }
  static PointerUpdate release() { return {Kind::release}; }
  static PointerUpdate move(int dx, int dy) {
    return {Kind::move, PointerEffect::laser, dx, dy};
  }
  static PointerUpdate zoom_to(double z) {
    return {Kind::zoom, PointerEffect::laser, 0, 0, z};
  }
  bool operator==(const PointerUpdate &) const = default;
};

/// Vendor input report 3: [03, mode, flags, dx i16 LE, dy i16 LE, battery,
/// event]. flags bit 0 = pressed, bits 1-7 = signed zoom step (int8 >> 1).
struct NessoReport {
  static constexpr uint8_t report_id = 0x03;
  static constexpr uint16_t usage_page = 0xFF4E;
  static constexpr uint16_t usage = 0x01;

  NessoMode mode = NessoMode::laser;
  bool pressed = false;
  int zoom = 0; // -63..63
  int dx = 0, dy = 0;
  std::optional<int> battery; // nullopt when byte > 100
  int swipe = 0;              // +1 (event 1) up, -1 (event 2) down, 0 none

  /// nullopt when fewer than 9 bytes, wrong report ID or unknown mode.
  static std::optional<NessoReport> parse(std::span<const uint8_t> bytes);
  /// The settings output report (same ID): [03, standby minutes (0 never),
  /// flags (bit 0: flip screen), 0, 0]. Minutes are clamped to 0..255.
  static std::array<uint8_t, 5> settings(int standby_minutes, bool flip = false);
  /// The firmware version, from the feature report (same ID): [03, major,
  /// minor, patch]. nullopt unless exactly that.
  static std::optional<std::array<int, 3>> version(std::span<const uint8_t> bytes);
  /// Whether a firmware suits an app of version `app` ("X.Y.Z"): same major
  /// and minor. A patch difference is fine.
  static bool compatible(const std::array<int, 3> &firmware, std::string_view app);
  bool operator==(const NessoReport &) const = default;
};

/// A swipe button edge: direction +1 up / -1 down.
struct SwipeEvent {
  int direction = 0;
  bool is_down = false;
  bool operator==(const SwipeEvent &) const = default;
};

struct TrackerOutput {
  std::vector<PointerUpdate> pointer;
  std::vector<SwipeEvent> buttons;
};

class NessoTracker {
public:
  /// Semantics exactly as NessoTracker.report in Swift:
  /// - mode change: end press (release), then emit mode(effect) unless mouse;
  /// - pressed ignored in mouse mode;
  /// - zoom emitted only while pressed in lens mode and when it changes;
  /// - move emitted while pressed when dx or dy != 0 (before release);
  /// - a swipe yields {dir, true}, {dir, false}.
  TrackerOutput report(const NessoReport &r);
  /// Ends a press (release) if pressed, e.g. on disconnect.
  std::vector<PointerUpdate> reset();

  NessoMode mode() const { return _mode; }
  bool is_pressed() const { return _pressed; }
  PointerEffect effect() const {
    return _mode == NessoMode::lens ? PointerEffect::magnifier
                                    : PointerEffect::laser;
  }

private:
  std::vector<PointerUpdate> end_press();

  NessoMode _mode = NessoMode::laser;
  bool _pressed = false;
  int _zoom = 0;
};

} // namespace Normii
