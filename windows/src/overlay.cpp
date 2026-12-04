#include "overlay.h"

#include <magnification.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace Normii {

namespace {

constexpr wchar_t overlay_class[] = L"Normii.Overlay";
constexpr UINT_PTR timer_lens = 1;
constexpr UINT lens_interval_ms = 16;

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

} // namespace

Overlay::~Overlay() {
  for (HWND hwnd : {_ring, _host, _laser})
    if (hwnd)
      DestroyWindow(hwnd);
  if (_mag_ready)
    MagUninitialize();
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
  _host = make();
  _ring = make();
  if (!_laser || !_host || !_ring)
    return false;
  // The host shows its magnifier child as is; the region clips it round.
  SetLayeredWindowAttributes(_host, 0, 255, LWA_ALPHA);

  _mag_ready = MagInitialize() != FALSE;
  if (_mag_ready) {
    _magnifier = CreateWindowExW(0, WC_MAGNIFIERW, L"", WS_CHILD | WS_VISIBLE,
                                 0, 0, 1, 1, _host, nullptr, instance, nullptr);
    if (_magnifier) {
      // Keep Normii's own windows out of the magnified image.
      std::array<HWND, 3> excluded{_host, _ring, _laser};
      MagSetWindowFilterList(_magnifier, MW_FILTERMODE_EXCLUDE,
                             static_cast<int>(excluded.size()),
                             excluded.data());
    }
  }
  return true;
}

LRESULT CALLBACK Overlay::window_proc(HWND hwnd, UINT msg, WPARAM wparam,
                                      LPARAM lparam) {
  switch (msg) {
  case WM_NCHITTEST:
    return HTTRANSPARENT;
  case WM_DPICHANGED:
    return 0; // sizes follow the pointer's monitor, set explicitly
  case WM_TIMER:
    if (wparam == timer_lens) {
      auto *overlay =
          reinterpret_cast<Overlay *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
      if (overlay && overlay->_settings &&
          overlay->_effect == PointerEffect::magnifier)
        overlay->update_lens(*overlay->_settings);
      return 0;
    }
    break;
  }
  return DefWindowProcW(hwnd, msg, wparam, lparam);
}

// MARK: - Showing

void Overlay::show(PointerEffect effect, Point at, double scale,
                   const Settings &settings) {
  hide();
  if (effect == PointerEffect::magnifier && !_magnifier)
    effect = PointerEffect::laser; // no Magnification API: fall back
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
    update_lens(settings);
    SetWindowPos(_host, HWND_TOPMOST, 0, 0, 0, 0, show_flags);
    SetWindowPos(_ring, HWND_TOPMOST, 0, 0, 0, 0, show_flags);
    SetTimer(_host, timer_lens, lens_interval_ms, nullptr);
  }
}

void Overlay::move(Point at, double scale, const Settings &settings) {
  if (!_effect)
    return;
  _at = at;
  _scale = scale;
  if (_effect == PointerEffect::laser)
    update_laser(settings);
  else
    update_lens(settings);
}

void Overlay::set_zoom_scale(double zoom_scale, const Settings &settings) {
  _zoom_scale = zoom_scale;
  if (_effect == PointerEffect::magnifier)
    update_lens(settings);
}

void Overlay::hide() {
  if (_host)
    KillTimer(_host, timer_lens);
  for (HWND hwnd : {_laser, _ring, _host})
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
  if (!_magnifier)
    return;
  int diameter = std::max(
      16, static_cast<int>(std::lround(settings.magnifier_diameter * _scale)));
  int margin = static_cast<int>(std::lround(24 * _scale));
  if (diameter != _lens_diameter || margin != _ring_margin) {
    _lens_diameter = diameter;
    _ring_margin = margin;
    SetWindowPos(_host, nullptr, 0, 0, diameter, diameter,
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    SetWindowPos(_magnifier, nullptr, 0, 0, diameter, diameter,
                 SWP_NOZORDER | SWP_NOACTIVATE);
    SetWindowRgn(_host, CreateEllipticRgn(0, 0, diameter + 1, diameter + 1),
                 TRUE);
    rebuild_ring(diameter);
  }

  float zoom = static_cast<float>(
      std::clamp(settings.magnifier_zoom * _zoom_scale, 0.5, 20.0));
  MAGTRANSFORM transform{};
  transform.v[0][0] = zoom;
  transform.v[1][1] = zoom;
  transform.v[2][2] = 1;
  MagSetWindowTransform(_magnifier, &transform);

  double side = diameter / zoom;
  RECT source{static_cast<LONG>(std::lround(_at.x - side / 2)),
              static_cast<LONG>(std::lround(_at.y - side / 2)), 0, 0};
  source.right = source.left + static_cast<LONG>(std::lround(side));
  source.bottom = source.top + static_cast<LONG>(std::lround(side));
  MagSetWindowSource(_magnifier, source);

  POINT host = top_left(_at, diameter);
  SetWindowPos(_host, nullptr, host.x, host.y, 0, 0, move_flags);
  SetWindowPos(_ring, nullptr, host.x - _ring_margin, host.y - _ring_margin, 0,
               0, move_flags);
  InvalidateRect(_magnifier, nullptr, TRUE);
}

/// The ring (3 pt, white at 90%) and the soft shadow (black at 45%, 12 pt
/// blur, 4 pt down) around a lens of `diameter` px; clear inside the lens.
void Overlay::rebuild_ring(int diameter) {
  int margin = _ring_margin;
  int size = diameter + 2 * margin;
  double center = size / 2.0;
  double radius = diameter / 2.0;
  double ring_width = 3 * _scale;
  double sigma = 6 * _scale;
  double shadow_dy = 4 * _scale;
  std::vector<uint32_t> pixels(static_cast<size_t>(size) * size);
  for (int y = 0; y < size; ++y) {
    for (int x = 0; x < size; ++x) {
      double px = x + 0.5, py = y + 0.5;
      double r = std::hypot(px - center, py - center);
      double ring = std::clamp(radius - r + 0.5, 0.0, 1.0) *
                    std::clamp(r - (radius - ring_width) + 0.5, 0.0, 1.0) * 0.9;
      double outside = std::clamp(r - radius + 0.5, 0.0, 1.0);
      double rs = std::hypot(px - center, py - center - shadow_dy);
      double shadow =
          0.45 * 0.5 * std::erfc((rs - radius) / (sigma * std::sqrt(2.0))) *
          outside;
      double alpha = ring + shadow * (1 - ring);
      auto a = static_cast<uint32_t>(std::lround(alpha * 255));
      auto w = static_cast<uint32_t>(std::lround(ring * 255)); // premultiplied
      pixels[static_cast<size_t>(y) * size + x] =
          (a << 24) | (w << 16) | (w << 8) | w;
    }
  }
  RECT current;
  GetWindowRect(_ring, &current);
  push_bitmap(_ring, size, size, pixels, {current.left, current.top});
}

} // namespace Normii
