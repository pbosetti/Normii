// User settings and their JSON persistence (port of Normii/Settings.swift,
// Nesso-only). Uses nlohmann/json in the .cpp only.
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace Normii {

enum class LaserColor { red, green, blue, yellow, magenta };

/// "red", "green", "blue", "yellow", "magenta".
std::string_view to_string(LaserColor c);
std::optional<LaserColor> laser_color_from_string(std::string_view s);

struct Rgb {
  double r = 0, g = 0, b = 0; // 0..1
  bool operator==(const Rgb &) const = default;
};
/// red (1, 0.12, 0.1), green (0.2, 1, 0.25), blue (0.2, 0.55, 1),
/// yellow (1, 0.9, 0.1), magenta (1, 0.2, 0.85).
Rgb rgb(LaserColor c);

/// A keyboard shortcut to type for a swipe.
struct KeyCombo {
  enum Mods : uint8_t { ctrl = 1, alt = 2, shift = 4, win = 8 };
  uint16_t vk = 0;
  uint16_t scan = 0;
  bool extended = false;
  uint8_t mods = 0; // Mods bits
  std::string label; // UTF-8, e.g. "Ctrl+Shift+F5"
  bool operator==(const KeyCombo &) const = default;
};

struct Settings {
  LaserColor laser_color = LaserColor::red;
  double laser_size = 16;          // pt, 8..40
  double magnifier_zoom = 2;       // 1.25..5
  double magnifier_diameter = 300; // pt, 150..600
  double sensitivity = 1;          // 0.3..3
  bool show_battery_percent = true;
  bool launch_at_login = false; // mirrors the registry; informational
  std::string pointer_screen;   // MONITORINFOEX.szDevice (UTF-8); "" = all
  std::string nesso_id;         // device path (UTF-8); "" = first connected
  int nesso_standby = 5;        // minutes before the Nesso sleeps; 0 = never
  bool nesso_flip = false;      // Nesso screen turned 180°: the USB end points
  std::optional<KeyCombo> swipe_up;
  std::optional<KeyCombo> swipe_down;
  bool operator==(const Settings &) const = default;
};

/// JSON keys: laserColor, laserSize, magnifierZoom, magnifierDiameter,
/// sensitivity, showBatteryPercent, launchAtLogin, pointerScreen, nessoID,
/// nessoStandby (0..255), nessoFlip, swipeUp, swipeDown (object {vk, scan, extended, mods, label} or absent/null).
std::string settings_to_json(const Settings &s);
/// Never throws. Invalid JSON gives defaults; each missing or mistyped key
/// keeps its default; numbers are clamped to the ranges above.
Settings settings_from_json(std::string_view json);

/// Missing or unreadable file: defaults.
Settings load_settings(const std::filesystem::path &file);
/// Creates parent directories, writes `file` + ".tmp", then renames it over
/// `file`. Returns false on any failure. Never throws.
bool save_settings(const std::filesystem::path &file, const Settings &s);

} // namespace Normii
