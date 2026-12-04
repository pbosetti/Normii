// Click-through topmost windows that draw the laser dot and the magnifier
// lens (port of OverlayController.swift).
#pragma once

#include "nesso.h"
#include "pointer.h"
#include "settings.h"

#include <windows.h>

#include <optional>

namespace Normii {

class Overlay {
public:
  Overlay() = default;
  ~Overlay();
  Overlay(const Overlay &) = delete;
  Overlay &operator=(const Overlay &) = delete;

  /// Creates the (hidden) windows and initializes the Magnification API.
  bool create(HINSTANCE instance);

  /// Shows `effect` at `at` (physical pixels); `scale` = DPI / 96 there.
  /// Resets the zoom scale.
  void show(PointerEffect effect, Point at, double scale,
            const Settings &settings);
  void move(Point at, double scale, const Settings &settings);
  /// Transient factor on the magnifier zoom (the Nesso's roll).
  void set_zoom_scale(double zoom_scale, const Settings &settings);
  void hide();
  std::optional<PointerEffect> effect() const { return _effect; }

private:
  static LRESULT CALLBACK window_proc(HWND, UINT, WPARAM, LPARAM);
  void update_laser(const Settings &settings);
  void update_lens(const Settings &settings);
  void rebuild_ring(int diameter);

  HWND _laser = nullptr;
  HWND _host = nullptr;   // lens host, clipped to a circle
  HWND _magnifier = nullptr; // WC_MAGNIFIER child of _host
  HWND _ring = nullptr;   // ring and shadow, above the host
  bool _mag_ready = false;

  std::optional<PointerEffect> _effect;
  Point _at;
  double _scale = 1;
  double _zoom_scale = 1;
  const Settings *_settings = nullptr; // for the refresh timer

  // What the current bitmaps were built for.
  int _laser_size = 0;
  LaserColor _laser_color = LaserColor::red;
  int _lens_diameter = 0;
  int _ring_margin = 0;
};

} // namespace Normii
