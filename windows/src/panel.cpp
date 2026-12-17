#include "panel.h"

#include "app.h"
#include "resource.h"
#include "text.h"

#include <commctrl.h>
#include <dwmapi.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <utility>

namespace Normii {

namespace {

enum : UINT_PTR { timer_pointer = 1 };
enum : UINT { WM_PANEL_FONTS = WM_APP + 50, WM_PANEL_LEARNED };

constexpr int swatch_count = 5;
constexpr int gap = 8; // px between the panel and the tray icon

// Trackbar positions are integers: value = position * step.
struct Slider {
  int id, value_id, min, max;
  double step;
};
constexpr Slider size_slider{IDC_LASER_SIZE, IDC_LASER_SIZE_VAL, 8, 40, 1};
constexpr Slider zoom_slider{IDC_LENS_ZOOM, IDC_LENS_ZOOM_VAL, 25, 100, 0.05};
constexpr Slider diameter_slider{IDC_LENS_DIAMETER, IDC_LENS_DIAMETER_VAL, 15,
                                 60, 10};
/// Standby choices in minutes, in IDC_STANDBY order; 0 means never.
constexpr int standby_minutes[] = {0, 5, 10, 20, 45};

constexpr Slider speed_slider{IDC_SPEED, IDC_SPEED_VAL, 3, 30, 0.1};

std::wstring format_value(int id, double v) {
  switch (id) {
  case IDC_LASER_SIZE:
  case IDC_LENS_DIAMETER:
    return std::format(L"{:.0f} pt", v);
  case IDC_LENS_ZOOM:
    return std::format(L"{:g}×", std::round(v * 100) / 100);
  default:
    return std::format(L"{:.1f}×", v);
  }
}

COLORREF to_colorref(Rgb c) {
  return RGB(std::lround(c.r * 255), std::lround(c.g * 255),
             std::lround(c.b * 255));
}

const wchar_t *mode_name(NessoMode mode) {
  switch (mode) {
  case NessoMode::laser:
    return L"Laser";
  case NessoMode::lens:
    return L"Magnifier";
  case NessoMode::mouse:
    return L"Mouse";
  }
  return L"";
}

} // namespace

Panel::~Panel() {
  if (_bold)
    DeleteObject(_bold);
  if (_italic)
    DeleteObject(_italic);
}

bool Panel::create(HINSTANCE instance, HWND owner) {
  _hwnd = CreateDialogParamW(instance, MAKEINTRESOURCEW(IDD_PANEL), owner,
                             dialog_proc, reinterpret_cast<LPARAM>(this));
  return _hwnd != nullptr;
}

INT_PTR CALLBACK Panel::dialog_proc(HWND hwnd, UINT msg, WPARAM wparam,
                                    LPARAM lparam) {
  if (msg == WM_INITDIALOG) {
    SetWindowLongPtrW(hwnd, DWLP_USER, lparam);
    reinterpret_cast<Panel *>(lparam)->_hwnd = hwnd;
  }
  auto *panel = reinterpret_cast<Panel *>(GetWindowLongPtrW(hwnd, DWLP_USER));
  return panel ? panel->handle(msg, wparam, lparam) : FALSE;
}

void Panel::init_controls() {
  DWM_WINDOW_CORNER_PREFERENCE corners = DWMWCP_ROUND;
  DwmSetWindowAttribute(_hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &corners,
                        sizeof(corners));
  for (const Slider &s :
       {size_slider, zoom_slider, diameter_slider, speed_slider}) {
    HWND bar = GetDlgItem(_hwnd, s.id);
    SendMessageW(bar, TBM_SETRANGE, FALSE, MAKELPARAM(s.min, s.max));
    SendMessageW(bar, TBM_SETPAGESIZE, 0, 5);
  }
  SendDlgItemMessageW(_hwnd, IDC_BATTERY, PBM_SETRANGE32, 0, 100);
  for (int minutes : standby_minutes) {
    std::wstring label =
        minutes ? std::format(L"After {} min", minutes) : L"Never";
    SendDlgItemMessageW(_hwnd, IDC_STANDBY, CB_ADDSTRING, 0,
                        reinterpret_cast<LPARAM>(label.c_str()));
  }
  _learner = std::make_unique<ShortcutLearner>(_hwnd, WM_PANEL_LEARNED);
  set_text(IDC_VERSION, to_wide(App::version).c_str());
  update_fonts();
}

void Panel::update_fonts() {
  auto font = reinterpret_cast<HFONT>(SendMessageW(_hwnd, WM_GETFONT, 0, 0));
  LOGFONTW lf{};
  if (!font || !GetObjectW(font, sizeof(lf), &lf))
    return;
  lf.lfWeight = FW_SEMIBOLD;
  HFONT bold = CreateFontIndirectW(&lf);
  for (int id : {IDC_TITLE, IDC_LASER_HEADER, IDC_LENS_HEADER,
                 IDC_SHORTCUTS_HEADER})
    SendDlgItemMessageW(_hwnd, id, WM_SETFONT, reinterpret_cast<WPARAM>(bold),
                        TRUE);
  if (_bold)
    DeleteObject(_bold);
  _bold = bold;
  lf.lfWeight = FW_NORMAL;
  lf.lfItalic = TRUE;
  HFONT italic = CreateFontIndirectW(&lf);
  SendDlgItemMessageW(_hwnd, IDC_VERSION, WM_SETFONT,
                      reinterpret_cast<WPARAM>(italic), TRUE);
  if (_italic)
    DeleteObject(_italic);
  _italic = italic;
}

// MARK: - Showing

void Panel::show(const RECT &anchor) {
  refresh_settings();
  refresh_status();
  // Twice: moving to a monitor with another DPI rescales the dialog.
  for (int pass = 0; pass < 2; ++pass) {
    RECT window;
    GetWindowRect(_hwnd, &window);
    SIZE size{window.right - window.left, window.bottom - window.top};
    POINT pt{(anchor.left + anchor.right) / 2, anchor.top - gap};
    RECT exclude = anchor;
    InflateRect(&exclude, 0, gap);
    RECT out{};
    if (!CalculatePopupWindowPosition(
            &pt, &size,
            TPM_CENTERALIGN | TPM_BOTTOMALIGN | TPM_VERTICAL | TPM_WORKAREA,
            &exclude, &out))
      out = {pt.x - size.cx / 2, pt.y - size.cy, 0, 0};
    SetWindowPos(_hwnd, HWND_TOPMOST, out.left, out.top, 0, 0,
                 SWP_NOSIZE | SWP_NOACTIVATE);
    RECT after;
    GetWindowRect(_hwnd, &after);
    if (after.right - after.left == size.cx &&
        after.bottom - after.top == size.cy)
      break;
  }
  ShowWindow(_hwnd, SW_SHOW);
  SetForegroundWindow(_hwnd);
  SetTimer(_hwnd, timer_pointer, 100, nullptr);
}

void Panel::hide() {
  if (!visible())
    return;
  stop_learning();
  KillTimer(_hwnd, timer_pointer);
  ShowWindow(_hwnd, SW_HIDE);
  _hidden_at = GetTickCount64();
}

void Panel::toggle(const RECT &anchor) {
  if (visible())
    hide();
  // Clicking the icon first deactivates (and hides) the panel: keep it closed.
  else if (GetTickCount64() - _hidden_at > 300)
    show(anchor);
}

// MARK: - Refreshing

void Panel::set_text(int id, const wchar_t *text) {
  wchar_t current[512] = {};
  GetDlgItemTextW(_hwnd, id, current, static_cast<int>(std::size(current)));
  if (wcscmp(current, text) != 0)
    SetDlgItemTextW(_hwnd, id, text);
}

void Panel::fill_devices() {
  const Settings &settings = _app.settings();
  const auto &devices = _app.input().devices();
  std::wstring chosen = to_wide(settings.nesso_id);
  std::vector<std::wstring> ids{L""};
  std::vector<std::wstring> labels{devices.empty() ? L"None connected"
                                                   : L"First connected"};
  ULONGLONG now = GetTickCount64();
  bool chosen_listed = chosen.empty();
  for (const auto &d : devices) {
    bool live = d.last_report != 0 && now - d.last_report < 5000;
    ids.push_back(d.id);
    labels.push_back(live ? d.name : d.name + L" (off)");
    chosen_listed = chosen_listed || d.id == chosen;
  }
  // Keep a remembered Nesso selectable while it is gone.
  if (!chosen_listed) {
    ids.push_back(chosen);
    labels.push_back(L"Remembered (off)");
  }

  HWND combo = GetDlgItem(_hwnd, IDC_DEVICE);
  bool same = ids == _device_ids &&
              SendMessageW(combo, CB_GETCOUNT, 0, 0) ==
                  static_cast<LRESULT>(labels.size());
  for (size_t i = 0; same && i < labels.size(); ++i) {
    wchar_t text[256] = {};
    if (SendMessageW(combo, CB_GETLBTEXTLEN, i, 0) < 255)
      SendMessageW(combo, CB_GETLBTEXT, i, reinterpret_cast<LPARAM>(text));
    same = labels[i] == text;
  }
  _filling = true;
  if (!same) {
    SendMessageW(combo, CB_RESETCONTENT, 0, 0);
    for (const auto &label : labels)
      SendMessageW(combo, CB_ADDSTRING, 0,
                   reinterpret_cast<LPARAM>(label.c_str()));
    _device_ids = ids;
  }
  for (size_t i = 0; i < ids.size(); ++i)
    if (ids[i] == chosen && SendMessageW(combo, CB_GETCURSEL, 0, 0) != LRESULT(i))
      SendMessageW(combo, CB_SETCURSEL, i, 0);
  _filling = false;
}

void Panel::fill_screens() {
  const Settings &settings = _app.settings();
  std::vector<std::string> ids{""};
  std::vector<std::wstring> labels{L"All screens"};
  bool listed = settings.pointer_screen.empty();
  for (const auto &screen : _app.screens()) {
    ids.push_back(screen.id);
    labels.push_back(screen.label);
    listed = listed || screen.id == settings.pointer_screen;
  }
  if (!listed) {
    ids.push_back(settings.pointer_screen);
    labels.push_back(to_wide(settings.pointer_screen) + L" (off)");
  }
  HWND combo = GetDlgItem(_hwnd, IDC_SCREEN);
  _filling = true;
  SendMessageW(combo, CB_RESETCONTENT, 0, 0);
  for (size_t i = 0; i < labels.size(); ++i) {
    SendMessageW(combo, CB_ADDSTRING, 0,
                 reinterpret_cast<LPARAM>(labels[i].c_str()));
    if (ids[i] == settings.pointer_screen)
      SendMessageW(combo, CB_SETCURSEL, i, 0);
  }
  _screen_ids = ids;
  _filling = false;
}

void Panel::refresh_status() {
  if (!_hwnd)
    return;
  fill_devices();
  bool connected = _app.connected();
  bool any_listed = !_app.input().devices().empty();
  const auto &firmware_version = _app.firmware_version();
  std::wstring fw = firmware_version
                        ? std::format(L"{}.{}.{}", (*firmware_version)[0],
                                      (*firmware_version)[1],
                                      (*firmware_version)[2])
                        : L"";
  set_text(IDC_NESSO_STATUS,
           connected    ? (fw.empty() ? std::wstring(L"● Connected")
                                      : L"● Connected, firmware " + fw)
                                  .c_str()
           : any_listed ? L"● Off or out of range"
                        : L"● Pair it in Bluetooth & devices");
  InvalidateRect(GetDlgItem(_hwnd, IDC_NESSO_STATUS), nullptr, TRUE);
  set_text(IDC_MODE, connected ? mode_name(_app.mode()) : L"—");

  auto battery = connected ? _app.battery() : std::nullopt;
  HWND bar = GetDlgItem(_hwnd, IDC_BATTERY);
  SendMessageW(bar, PBM_SETSTATE,
               battery && *battery <= 15 ? PBST_ERROR : PBST_NORMAL, 0);
  SendMessageW(bar, PBM_SETPOS, battery.value_or(0), 0);
  set_text(IDC_BATTERY_TEXT,
           battery ? std::format(L"{}%", *battery).c_str() : L"—");

  Point p = _app.position();
  set_text(IDC_POINTER, std::format(L"{}, {}", std::lround(p.x),
                                    std::lround(p.y))
                            .c_str());

  FirmwareInstaller &firmware = _app.firmware();
  bool available = firmware.is_available();
  EnableWindow(GetDlgItem(_hwnd, IDC_FW_INSTALL),
               available && !firmware.is_running());
  set_text(IDC_FW_INSTALL, firmware.is_running() ? L"Installing…" : L"Install…");
  // Major and minor must match the app's; a patch difference is fine.
  std::wstring app_version = to_wide(App::version);
  std::wstring mismatch =
      !connected || firmware.is_running() || !firmware.status().empty() ? L""
      : !firmware_version
          ? L"⚠ The Nesso's firmware is older than this Normii (" + app_version +
                L"): click Install… to update it."
      : !NessoReport::compatible(*firmware_version, App::version)
          ? L"⚠ The Nesso runs firmware " + fw + L", but this Normii is " +
                app_version + L": click Install… for the matching firmware."
          : L"";
  set_text(IDC_FW_STATUS,
           !available         ? L"Not bundled: build with arduino-cli and espflash "
                                L"on PATH."
           : !mismatch.empty() ? mismatch.c_str()
                               : firmware.status().c_str());
}

void Panel::refresh_settings() {
  if (!_hwnd)
    return;
  const Settings &s = _app.settings();
  auto set_slider = [&](const Slider &slider, double value) {
    SendDlgItemMessageW(_hwnd, slider.id, TBM_SETPOS, TRUE,
                        std::lround(value / slider.step));
    set_text(slider.value_id, format_value(slider.id, value).c_str());
  };
  set_slider(size_slider, s.laser_size);
  set_slider(zoom_slider, s.magnifier_zoom);
  set_slider(diameter_slider, s.magnifier_diameter);
  set_slider(speed_slider, s.sensitivity);
  for (int i = 0; i < swatch_count; ++i)
    InvalidateRect(GetDlgItem(_hwnd, IDC_SWATCH0 + i), nullptr, FALSE);
  fill_screens();
  auto standby = std::ranges::find(standby_minutes, s.nesso_standby);
  SendDlgItemMessageW(_hwnd, IDC_STANDBY, CB_SETCURSEL,
                      standby == std::end(standby_minutes)
                          ? WPARAM(-1)
                          : WPARAM(standby - std::begin(standby_minutes)),
                      0);
  CheckDlgButton(_hwnd, IDC_FLIP, s.nesso_flip ? BST_CHECKED : BST_UNCHECKED);
  show_shortcuts();
  CheckDlgButton(_hwnd, IDC_SHOW_PERCENT,
                 s.show_battery_percent ? BST_CHECKED : BST_UNCHECKED);
  CheckDlgButton(_hwnd, IDC_AUTOSTART,
                 _app.launch_at_login() ? BST_CHECKED : BST_UNCHECKED);
}

void Panel::show_shortcuts() {
  const Settings &s = _app.settings();
  struct Row {
    int set, label, clear;
    const std::optional<KeyCombo> &combo;
  };
  for (const Row &row : {Row{IDC_UP_SET, IDC_UP_LABEL, IDC_UP_CLEAR, s.swipe_up},
                         Row{IDC_DOWN_SET, IDC_DOWN_LABEL, IDC_DOWN_CLEAR,
                             s.swipe_down}}) {
    bool learning = _learning == row.set;
    set_text(row.set, learning ? L"Cancel" : L"Set…");
    set_text(row.label, learning   ? L"Type a shortcut…"
                        : row.combo ? to_wide(row.combo->label).c_str()
                                    : L"None");
    EnableWindow(GetDlgItem(_hwnd, row.clear),
                 !learning && row.combo.has_value());
  }
}

// MARK: - Shortcut learning

void Panel::start_learning(int set_id) {
  stop_learning();
  if (_learner->start())
    _learning = set_id;
  show_shortcuts();
}

void Panel::stop_learning() {
  if (!_learning)
    return;
  _learner->cancel();
  _learning = 0;
  show_shortcuts();
}

void Panel::learned() {
  if (!_learning)
    return;
  int row = std::exchange(_learning, 0);
  if (auto combo = _learner->take())
    _app.update_settings([&](Settings &s) {
      (row == IDC_UP_SET ? s.swipe_up : s.swipe_down) = *combo;
    });
  show_shortcuts();
}

// MARK: - Input

void Panel::scrolled(HWND trackbar) {
  int id = GetDlgCtrlID(trackbar);
  for (const Slider &slider :
       {size_slider, zoom_slider, diameter_slider, speed_slider}) {
    if (slider.id != id)
      continue;
    auto pos = static_cast<int>(SendMessageW(trackbar, TBM_GETPOS, 0, 0));
    double value = pos * slider.step;
    set_text(slider.value_id, format_value(id, value).c_str());
    _app.update_settings([&](Settings &s) {
      switch (id) {
      case IDC_LASER_SIZE:
        s.laser_size = value;
        break;
      case IDC_LENS_ZOOM:
        s.magnifier_zoom = value;
        break;
      case IDC_LENS_DIAMETER:
        s.magnifier_diameter = value;
        break;
      case IDC_SPEED:
        s.sensitivity = value;
        break;
      }
    });
  }
}

void Panel::command(int id, int code) {
  if (id >= IDC_SWATCH0 && id < IDC_SWATCH0 + swatch_count) {
    if (code == BN_CLICKED) {
      _app.update_settings([&](Settings &s) {
        s.laser_color = static_cast<LaserColor>(id - IDC_SWATCH0);
      });
      for (int i = 0; i < swatch_count; ++i)
        InvalidateRect(GetDlgItem(_hwnd, IDC_SWATCH0 + i), nullptr, FALSE);
    }
    return;
  }
  switch (id) {
  case IDC_DEVICE:
    if (code == CBN_SELCHANGE && !_filling) {
      auto index = SendDlgItemMessageW(_hwnd, IDC_DEVICE, CB_GETCURSEL, 0, 0);
      if (index >= 0 && size_t(index) < _device_ids.size())
        _app.select_nesso(_device_ids[size_t(index)]);
      refresh_status();
    }
    break;
  case IDC_SCREEN:
    if (code == CBN_SELCHANGE && !_filling) {
      auto index = SendDlgItemMessageW(_hwnd, IDC_SCREEN, CB_GETCURSEL, 0, 0);
      if (index >= 0 && size_t(index) < _screen_ids.size())
        _app.update_settings(
            [&](Settings &s) { s.pointer_screen = _screen_ids[size_t(index)]; });
    }
    break;
  case IDC_STANDBY:
    if (code == CBN_SELCHANGE) {
      auto index = SendDlgItemMessageW(_hwnd, IDC_STANDBY, CB_GETCURSEL, 0, 0);
      if (index >= 0 && size_t(index) < std::size(standby_minutes))
        _app.set_nesso_standby(standby_minutes[index]);
    }
    break;
  case IDC_FLIP:
    _app.set_nesso_flip(IsDlgButtonChecked(_hwnd, IDC_FLIP) == BST_CHECKED);
    break;
  case IDC_LASER_TRY:
    _app.preview(PointerEffect::laser);
    break;
  case IDC_LENS_TRY:
    _app.preview(PointerEffect::magnifier);
    break;
  case IDC_FW_INSTALL:
    _app.firmware().install();
    refresh_status();
    break;
  case IDC_UP_SET:
  case IDC_DOWN_SET:
    if (_learning == id)
      stop_learning();
    else
      start_learning(id);
    break;
  case IDC_UP_CLEAR:
  case IDC_DOWN_CLEAR:
    _app.update_settings([&](Settings &s) {
      (id == IDC_UP_CLEAR ? s.swipe_up : s.swipe_down).reset();
    });
    refresh_settings();
    break;
  case IDC_SHOW_PERCENT:
    _app.update_settings([&](Settings &s) {
      s.show_battery_percent =
          IsDlgButtonChecked(_hwnd, IDC_SHOW_PERCENT) == BST_CHECKED;
    });
    break;
  case IDC_AUTOSTART:
    _app.set_launch_at_login(IsDlgButtonChecked(_hwnd, IDC_AUTOSTART) ==
                             BST_CHECKED);
    refresh_settings();
    break;
  case IDC_QUIT:
    _app.quit();
    break;
  case IDCANCEL: // Esc
    hide();
    break;
  }
}

void Panel::draw_swatch(const DRAWITEMSTRUCT &item) {
  int index = static_cast<int>(item.CtlID) - IDC_SWATCH0;
  auto color = static_cast<LaserColor>(index);
  const RECT &r = item.rcItem;
  HDC dc = item.hDC;
  FillRect(dc, &r, GetSysColorBrush(COLOR_WINDOW));

  int size = std::min(r.right - r.left, r.bottom - r.top);
  int ring = std::max(2, size / 8);
  RECT dot{r.left, r.top, r.left + size, r.top + size};
  bool selected = _app.settings().laser_color == color;
  if (selected) {
    HPEN pen = CreatePen(PS_SOLID, std::max(1, ring / 2), RGB(40, 40, 40));
    HGDIOBJ old_pen = SelectObject(dc, pen);
    HGDIOBJ old_brush = SelectObject(dc, GetStockObject(NULL_BRUSH));
    Ellipse(dc, dot.left, dot.top, dot.right, dot.bottom);
    SelectObject(dc, old_brush);
    SelectObject(dc, old_pen);
    DeleteObject(pen);
  }
  InflateRect(&dot, -ring, -ring);
  HBRUSH brush = CreateSolidBrush(to_colorref(rgb(color)));
  HGDIOBJ old_brush = SelectObject(dc, brush);
  HGDIOBJ old_pen = SelectObject(dc, GetStockObject(NULL_PEN));
  Ellipse(dc, dot.left, dot.top, dot.right + 1, dot.bottom + 1);
  SelectObject(dc, old_pen);
  SelectObject(dc, old_brush);
  DeleteObject(brush);
  if (item.itemState & ODS_FOCUS && !(item.itemState & ODS_NOFOCUSRECT))
    DrawFocusRect(dc, &r);
}

INT_PTR Panel::handle(UINT msg, WPARAM wparam, LPARAM lparam) {
  switch (msg) {
  case WM_INITDIALOG:
    init_controls();
    refresh_settings();
    refresh_status();
    return FALSE; // no default focus: the panel shows without a focus ring
  case WM_ACTIVATE:
    if (LOWORD(wparam) == WA_INACTIVE)
      hide();
    return FALSE;
  case WM_COMMAND:
    command(LOWORD(wparam), HIWORD(wparam));
    return TRUE;
  case WM_PANEL_LEARNED:
    learned();
    return TRUE;
  case WM_HSCROLL:
    if (lparam)
      scrolled(reinterpret_cast<HWND>(lparam));
    return TRUE;
  case WM_DRAWITEM:
    draw_swatch(*reinterpret_cast<const DRAWITEMSTRUCT *>(lparam));
    return TRUE;
  case WM_TIMER:
    if (wparam == timer_pointer) {
      Point p = _app.position();
      set_text(IDC_POINTER, std::format(L"{}, {}", std::lround(p.x),
                                        std::lround(p.y))
                                .c_str());
    }
    return TRUE;
  case WM_CTLCOLORDLG:
    return reinterpret_cast<INT_PTR>(GetSysColorBrush(COLOR_WINDOW));
  case WM_CTLCOLORSTATIC:
  case WM_CTLCOLORBTN: {
    auto dc = reinterpret_cast<HDC>(wparam);
    int id = GetDlgCtrlID(reinterpret_cast<HWND>(lparam));
    SetBkColor(dc, GetSysColor(COLOR_WINDOW));
    SetBkMode(dc, TRANSPARENT);
    if (id == IDC_NESSO_STATUS)
      SetTextColor(dc, _app.connected() ? RGB(16, 124, 16) : RGB(120, 120, 120));
    else if (id == IDC_MODE || id == IDC_POINTER || id == IDC_FW_STATUS ||
             id == IDC_HINT || id == IDC_BATTERY_TEXT ||
             id == IDC_LASER_SIZE_VAL || id == IDC_LENS_ZOOM_VAL ||
             id == IDC_LENS_DIAMETER_VAL || id == IDC_SPEED_VAL ||
             id == IDC_UP_LABEL || id == IDC_DOWN_LABEL)
      SetTextColor(dc, RGB(96, 96, 96));
    else
      SetTextColor(dc, GetSysColor(COLOR_WINDOWTEXT));
    return reinterpret_cast<INT_PTR>(GetSysColorBrush(COLOR_WINDOW));
  }
  case WM_DPICHANGED:
    // The dialog manager rescales controls and resets their fonts.
    PostMessageW(_hwnd, WM_PANEL_FONTS, 0, 0);
    return FALSE;
  case WM_PANEL_FONTS:
    update_fonts();
    return TRUE;
  }
  return FALSE;
}

} // namespace Normii
