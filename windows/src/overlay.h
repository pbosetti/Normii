// Click-through topmost windows that draw the laser dot and the magnifier
// lens (port of OverlayController.swift).
#pragma once

#include "capture.h"
#include "nesso.h"
#include "pointer.h"
#include "settings.h"

#include <windows.h>

#include <cstdint>
#include <optional>
#include <vector>

namespace Normii {

class Overlay {
public:
  Overlay() = default;
  ~Overlay();
  Overlay(const Overlay &) = delete;
  Overlay &operator=(const Overlay &) = delete;

  /// Creates the (hidden) windows.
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
  /// A 32-bit top-down DIB selected into a memory DC, for UpdateLayeredWindow.
  struct Surface {
    HDC dc = nullptr;
    HBITMAP bitmap = nullptr;
    HGDIOBJ old = nullptr;
    uint32_t *bits = nullptr;
    int size = 0; // square
    ~Surface();
    bool resize(int size);
  };

  static LRESULT CALLBACK window_proc(HWND, UINT, WPARAM, LPARAM);
  void update_laser(const Settings &settings);
  void update_lens(const Settings &settings);
  void rebuild_lens_masks(int diameter, int margin);

  HWND _laser = nullptr;
  HWND _lens = nullptr; // image, ring and shadow in one layered window

  std::optional<PointerEffect> _effect;
  Point _at;
  double _scale = 1;
  double _zoom_scale = 1;
  const Settings *_settings = nullptr; // for the frame timer

  // What the current bitmaps were built for.
  int _laser_size = 0;
  LaserColor _laser_color = LaserColor::red;
  int _lens_diameter = 0;
  int _ring_margin = 0;

  // Lens: per pixel of the window, ring + shadow (premultiplied) and how
  // much of the pixel lies inside the circle (0..255).
  std::vector<uint32_t> _decor;
  std::vector<uint8_t> _inside;
  Surface _surface;
  DesktopCapture _capture;
  std::vector<uint32_t> _source; // captured pixels for the current frame
};

} // namespace Normii
