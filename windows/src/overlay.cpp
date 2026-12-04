#include "overlay.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

#ifndef WDA_EXCLUDEFROMCAPTURE
#define WDA_EXCLUDEFROMCAPTURE 0x00000011
#endif

namespace Normii {

namespace {

constexpr wchar_t overlay_class[] = L"Normii.Overlay";
constexpr UINT_PTR timer_lens = 1, timer_release = 2;
// USER_TIMER_MINIMUM: fires on every ~15.6 ms system tick. Rendering only here
// (never per report) keeps the input queue from backing up.
constexpr UINT lens_interval_ms = USER_TIMER_MINIMUM;
// Keep the desktop duplication this long after the lens hides, so the next
// hold starts with an image at once.
constexpr UINT release_after_ms = 30000;

constexpr DWORD overlay_ex_style = WS_EX_LAYERED | WS_EX_TRANSPARENT |
                                   WS_EX_TOPMOST | WS_EX_TOOLWINDOW |
                                   WS_EX_NOACTIVATE;
constexpr UINT move_flags =
    SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER;

struct Rgba {
  double r, g, b, a;
};

Rgba mix(Rgba x, Rgba y, double t) {
  return {x.r + (y.r - x.r) * t, x.g + (y.g - x.g) * t, x.b + (y.b - x.b) * t,
          x.a + (y.a - x.a) * t};
}

uint32_t premultiplied(double r, double g, double b, double a) {
  a = std::clamp(a, 0.0, 1.0);
  auto channel = [&](double c) {
    return static_cast<uint32_t>(std::lround(std::clamp(c, 0.0, 1.0) * a * 255));
  };
  return (static_cast<uint32_t>(std::lround(a * 255)) << 24) |
         (channel(r) << 16) | (channel(g) << 8) | channel(b);
}

/// Pushes premultiplied BGRA pixels to a layered window, resizing it.
void push_bitmap(HWND hwnd, int width, int height,
                 const std::vector<uint32_t> &pixels, POINT position) {
  BITMAPINFO bmi{};
  bmi.bmiHeader.biSize = sizeof(bmi.bmiHeader);
  bmi.bmiHeader.biWidth = width;
  bmi.bmiHeader.biHeight = -height;
  bmi.bmiHeader.biPlanes = 1;
  bmi.bmiHeader.biBitCount = 32;
  bmi.bmiHeader.biCompression = BI_RGB;
  void *bits = nullptr;
  HDC screen = GetDC(nullptr);
  HBITMAP bitmap =
      CreateDIBSection(screen, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
  if (!bitmap) {
    ReleaseDC(nullptr, screen);
    return;
  }
  std::copy(pixels.begin(), pixels.end(), static_cast<uint32_t *>(bits));
  HDC dc = CreateCompatibleDC(screen);
  HGDIOBJ old = SelectObject(dc, bitmap);
  SIZE size{width, height};
  POINT source{0, 0};
  BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
  UpdateLayeredWindow(hwnd, screen, &position, &size, dc, &source, 0, &blend,
                      ULW_ALPHA);
  SelectObject(dc, old);
  DeleteObject(bitmap);
  DeleteDC(dc);
  ReleaseDC(nullptr, screen);
}

POINT top_left(Point center, int size) {
  return {static_cast<LONG>(std::lround(center.x - size / 2.0)),
          static_cast<LONG>(std::lround(center.y - size / 2.0))};
}

/// Bilinear sample of opaque BGRA: weights in 1/256.
inline uint32_t bilinear(const uint32_t *row0, const uint32_t *row1, int x,
                         uint32_t wx, uint32_t wy) {
  uint32_t p00 = row0[x], p10 = row0[x + 1], p01 = row1[x], p11 = row1[x + 1];
  uint32_t out = 0;
  for (int shift = 0; shift < 24; shift += 8) {
    uint32_t top = ((p00 >> shift) & 255) * (256 - wx) +
                   ((p10 >> shift) & 255) * wx;
    uint32_t bottom = ((p01 >> shift) & 255) * (256 - wx) +
                      ((p11 >> shift) & 255) * wx;
    out |= ((top * (256 - wy) + bottom * wy) >> 16) << shift;
  }
  return out;
}

/// Where window pixel `i` (of `n`) samples the capture, which starts at
/// desktop coordinate `origin` and is `limit` pixels long.
struct Tap {
  int index;
  uint32_t weight; // of index + 1, in 1/256
};
Tap tap(int i, int n, double center, double zoom, LONG origin, int limit) {
  double f = center + (i + 0.5 - n / 2.0) / zoom - 0.5 - origin;
  double base = std::floor(f);
  int index = std::clamp(static_cast<int>(base), 0, std::max(0, limit - 2));
  auto weight = static_cast<uint32_t>(
      std::clamp(std::lround((f - index) * 256), 0L, 256L));
  return {index, weight};
}

} // namespace

// MARK: - Surface

Overlay::Surface::~Surface() {
  if (dc) {
    SelectObject(dc, old);
    DeleteDC(dc);
  }
  if (bitmap)
    DeleteObject(bitmap);
}

bool Overlay::Surface::resize(int new_size) {
  if (new_size == size && bits)
    return true;
  if (dc) {
    SelectObject(dc, old);
    DeleteDC(dc);
    dc = nullptr;
  }
  if (bitmap)
    DeleteObject(bitmap);
  bitmap = nullptr;
  bits = nullptr;
  size = 0;
  BITMAPINFO bmi{};
  bmi.bmiHeader.biSize = sizeof(bmi.bmiHeader);
  bmi.bmiHeader.biWidth = new_size;
  bmi.bmiHeader.biHeight = -new_size;
  bmi.bmiHeader.biPlanes = 1;
  bmi.bmiHeader.biBitCount = 32;
  bmi.bmiHeader.biCompression = BI_RGB;
  void *pixels = nullptr;
  bitmap = CreateDIBSection(nullptr, &bmi, DIB_RGB_COLORS, &pixels, nullptr, 0);
  if (!bitmap)
    return false;
  dc = CreateCompatibleDC(nullptr);
  old = SelectObject(dc, bitmap);
  bits = static_cast<uint32_t *>(pixels);
  size = new_size;
  return true;
}

// MARK: - Windows

Overlay::~Overlay() {
  for (HWND hwnd : {_lens, _laser})
    if (hwnd)
      DestroyWindow(hwnd);
}

bool Overlay::create(HINSTANCE instance) {
  WNDCLASSEXW wc{};
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = window_proc;
  wc.hInstance = instance;
  wc.lpszClassName = overlay_class;
  RegisterClassExW(&wc);
  auto make = [&] {
    HWND hwnd = CreateWindowExW(overlay_ex_style, overlay_class, L"", WS_POPUP,
                                0, 0, 1, 1, nullptr, nullptr, instance, nullptr);
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    return hwnd;
  };
  _laser = make();
  _lens = make();
  if (!_laser || !_lens)
    return false;
  // The lens reads the screen under itself: keep it out of the capture.
  // (It is then also missing from screen sharing and recordings.)
  SetWindowDisplayAffinity(_lens, WDA_EXCLUDEFROMCAPTURE);
  return true;
}

LRESULT CALLBACK Overlay::window_proc(HWND hwnd, UINT msg, WPARAM wparam,
                                      LPARAM lparam) {
  switch (msg) {
  case WM_NCHITTEST:
    return HTTRANSPARENT;
  case WM_DPICHANGED:
    return 0; // sizes follow the pointer's monitor, set explicitly
  case WM_TIMER: {
    auto *overlay =
        reinterpret_cast<Overlay *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!overlay)
      return 0;
    if (wparam == timer_lens && overlay->_settings &&
        overlay->_effect == PointerEffect::magnifier)
      overlay->update_lens(*overlay->_settings);
    if (wparam == timer_release) {
      KillTimer(hwnd, timer_release);
      overlay->_capture.reset();
    }
    return 0;
  }
  }
  return DefWindowProcW(hwnd, msg, wparam, lparam);
}

// MARK: - Showing

void Overlay::show(PointerEffect effect, Point at, double scale,
                   const Settings &settings) {
  hide();
  _effect = effect;
  _at = at;
  _scale = scale;
  _zoom_scale = 1;
  _settings = &settings;
  constexpr UINT show_flags =
      SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW;
  // Re-asserting TOPMOST on every show keeps us above a full-screen show.
  if (effect == PointerEffect::laser) {
    update_laser(settings);
    SetWindowPos(_laser, HWND_TOPMOST, 0, 0, 0, 0, show_flags);
  } else {
    KillTimer(_lens, timer_release);
    update_lens(settings);
    SetWindowPos(_lens, HWND_TOPMOST, 0, 0, 0, 0, show_flags);
    SetTimer(_lens, timer_lens, lens_interval_ms, nullptr);
  }
}

void Overlay::move(Point at, double scale, const Settings &settings) {
  if (!_effect)
    return;
  _at = at;
  _scale = scale;
  if (_effect == PointerEffect::laser)
    update_laser(settings);
  // The lens follows on its next frame.
}

void Overlay::set_zoom_scale(double zoom_scale,
                             [[maybe_unused]] const Settings &settings) {
  // The lens picks it up on its next frame.
  _zoom_scale = zoom_scale;
}

void Overlay::hide() {
  if (_effect == PointerEffect::magnifier) {
    KillTimer(_lens, timer_lens);
    SetTimer(_lens, timer_release, release_after_ms, nullptr);
  }
  for (HWND hwnd : {_laser, _lens})
    if (hwnd)
      ShowWindow(hwnd, SW_HIDE);
  _effect.reset();
}

// MARK: - Laser

void Overlay::update_laser(const Settings &settings) {
  // The core takes ~40% of the dot; the rest is glow.
  int size = std::max(
      4, static_cast<int>(std::lround(settings.laser_size * 2.5 * _scale)));
  POINT position = top_left(_at, size);
  if (size == _laser_size && settings.laser_color == _laser_color) {
    SetWindowPos(_laser, nullptr, position.x, position.y, 0, 0, move_flags);
    return;
  }
  _laser_size = size;
  _laser_color = settings.laser_color;

  Rgb c = rgb(settings.laser_color);
  // Radial stops as in OverlayController: white, colour, colour 45%, clear.
  const std::array<std::pair<double, Rgba>, 4> stops{{
      {0.0, {1, 1, 1, 1}},
      {0.22, {c.r, c.g, c.b, 1}},
      {0.42, {c.r, c.g, c.b, 0.45}},
      {1.0, {c.r, c.g, c.b, 0}},
  }};
  std::vector<uint32_t> pixels(static_cast<size_t>(size) * size);
  double radius = size / 2.0;
  for (int y = 0; y < size; ++y) {
    for (int x = 0; x < size; ++x) {
      double t = std::hypot(x + 0.5 - radius, y + 0.5 - radius) / radius;
      Rgba color{0, 0, 0, 0};
      for (size_t i = 1; i < stops.size(); ++i) {
        if (t <= stops[i].first) {
          double span = stops[i].first - stops[i - 1].first;
          color = mix(stops[i - 1].second, stops[i].second,
                      (t - stops[i - 1].first) / span);
          break;
        }
      }
      pixels[static_cast<size_t>(y) * size + x] =
          premultiplied(color.r, color.g, color.b, color.a);
    }
  }
  push_bitmap(_laser, size, size, pixels, position);
}

// MARK: - Lens

void Overlay::update_lens(const Settings &settings) {
  int diameter = std::max(
      16, static_cast<int>(std::lround(settings.magnifier_diameter * _scale)));
  int margin = static_cast<int>(std::lround(24 * _scale));
  if (diameter != _lens_diameter || margin != _ring_margin)
    rebuild_lens_masks(diameter, margin);
  const int n = diameter + 2 * margin;
  if (!_surface.resize(n))
    return;

  // The desktop area the lens shows, plus a pixel for the filter.
  double zoom = std::clamp(settings.magnifier_zoom * _zoom_scale, 0.5, 20.0);
  double half = diameter / 2.0 / zoom;
  RECT area{static_cast<LONG>(std::floor(_at.x - half)) - 1,
            static_cast<LONG>(std::floor(_at.y - half)) - 1,
            static_cast<LONG>(std::ceil(_at.x + half)) + 2,
            static_cast<LONG>(std::ceil(_at.y + half)) + 2};
  _capture.grab(area, _source); // black where nothing could be read
  const int width = area.right - area.left;
  const int height = area.bottom - area.top;

  std::vector<Tap> columns(static_cast<size_t>(n));
  for (int x = margin; x < margin + diameter; ++x)
    columns[size_t(x)] = tap(x, n, _at.x, zoom, area.left, width);

  for (int y = 0; y < n; ++y) {
    uint32_t *out = _surface.bits + static_cast<size_t>(y) * n;
    const uint32_t *decor = _decor.data() + static_cast<size_t>(y) * n;
    const uint8_t *inside = _inside.data() + static_cast<size_t>(y) * n;
    bool in_rows = y >= margin && y < margin + diameter;
    Tap row = in_rows ? tap(y, n, _at.y, zoom, area.top, height) : Tap{0, 0};
    const uint32_t *row0 = _source.data() + size_t(row.index) * width;
    const uint32_t *row1 = height > 1 ? row0 + width : row0;
    for (int x = 0; x < n; ++x) {
      uint32_t cover = inside[x];
      if (!cover) {
        out[x] = decor[x];
        continue;
      }
      const Tap &column = columns[size_t(x)];
      uint32_t color = bilinear(row0, row1, column.index, column.weight,
                                row.weight);
      // The image under the ring: weight = coverage × (1 − ring alpha).
      uint32_t decor_alpha = decor[x] >> 24;
      uint32_t weight = cover * (255 - decor_alpha) / 255;
      uint32_t pixel = (decor_alpha + weight) << 24;
      for (int shift = 0; shift < 24; shift += 8)
        pixel |= std::min<uint32_t>(255, ((decor[x] >> shift) & 255) +
                                             ((color >> shift) & 255) *
                                                 weight / 255)
                 << shift;
      out[x] = pixel;
    }
  }

  POINT position = top_left(_at, n);
  SIZE size{n, n};
  POINT origin{0, 0};
  BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
  UpdateLayeredWindow(_lens, nullptr, &position, &size, _surface.dc, &origin,
                      0, &blend, ULW_ALPHA);
}

/// The ring (3 pt, white at 90%) and the soft shadow (black at 45%, 12 pt
/// blur, 4 pt down) around a lens of `diameter` px, and the circle coverage.
void Overlay::rebuild_lens_masks(int diameter, int margin) {
  _lens_diameter = diameter;
  _ring_margin = margin;
  int size = diameter + 2 * margin;
  double center = size / 2.0;
  double radius = diameter / 2.0;
  double ring_width = 3 * _scale;
  double sigma = 6 * _scale;
  double shadow_dy = 4 * _scale;
  _decor.assign(static_cast<size_t>(size) * size, 0);
  _inside.assign(static_cast<size_t>(size) * size, 0);
  for (int y = 0; y < size; ++y) {
    for (int x = 0; x < size; ++x) {
      double px = x + 0.5, py = y + 0.5;
      double r = std::hypot(px - center, py - center);
      double inside = std::clamp(radius - r + 0.5, 0.0, 1.0);
      double ring = inside *
                    std::clamp(r - (radius - ring_width) + 0.5, 0.0, 1.0) * 0.9;
      double rs = std::hypot(px - center, py - center - shadow_dy);
      double shadow = 0.45 * 0.5 *
                      std::erfc((rs - radius) / (sigma * std::sqrt(2.0))) *
                      (1 - inside);
      double alpha = ring + shadow * (1 - ring);
      auto a = static_cast<uint32_t>(std::lround(alpha * 255));
      auto w = static_cast<uint32_t>(std::lround(ring * 255)); // premultiplied
      size_t i = static_cast<size_t>(y) * size + x;
      _decor[i] = (a << 24) | (w << 16) | (w << 8) | w;
      _inside[i] = static_cast<uint8_t>(std::lround(inside * 255));
    }
  }
}

} // namespace Normii
