#include "app.h"

#include "panel.h"
#include "resource.h"
#include "shortcuts.h"
#include "text.h"
#include "tray.h"

#include <shellapi.h>
#include <shellscalingapi.h>
#include <shlobj.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <format>

namespace Normii {

namespace {

enum : UINT_PTR { timer_liveness = 1, timer_preview = 2 };

/// A device counts as connected while it reported within this time; the
/// firmware sends a heartbeat every 2 s.
constexpr ULONGLONG live_timeout_ms = 5000;

constexpr wchar_t run_key[] =
    L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t run_value[] = L"Normii";

std::wstring exe_command() {
  wchar_t path[MAX_PATH * 2] = {};
  GetModuleFileNameW(nullptr, path, static_cast<DWORD>(std::size(path)));
  return L"\"" + std::wstring(path) + L"\"";
}

std::optional<std::wstring> read_run_value() {
  wchar_t buffer[MAX_PATH * 2 + 8] = {};
  DWORD size = sizeof(buffer);
  if (RegGetValueW(HKEY_CURRENT_USER, run_key, run_value, RRF_RT_REG_SZ,
                   nullptr, buffer, &size) != ERROR_SUCCESS)
    return std::nullopt;
  return std::wstring(buffer);
}

void write_run_value(const std::wstring &command) {
  RegSetKeyValueW(HKEY_CURRENT_USER, run_key, run_value, REG_SZ,
                  command.c_str(),
                  static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t)));
}

std::filesystem::path settings_file() {
  PWSTR folder = nullptr;
  std::filesystem::path path;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr,
                                     &folder)))
    path = folder;
  CoTaskMemFree(folder);
  return path / L"Normii" / L"settings.json";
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

bool is_live(const NessoInput::Device &device, ULONGLONG now) {
  return device.last_report != 0 && now - device.last_report < live_timeout_ms;
}

} // namespace

App::App(HINSTANCE instance) : _instance(instance) {}

App::~App() = default;

bool App::start() {
  _settings_path = settings_file();
  _settings = load_settings(_settings_path);

  WNDCLASSEXW wc{};
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = window_proc;
  wc.hInstance = _instance;
  wc.lpszClassName = owner_class;
  if (!RegisterClassExW(&wc))
    return false;
  // A hidden top-level window: message-only windows miss TaskbarCreated.
  _owner = CreateWindowExW(WS_EX_TOOLWINDOW, owner_class, L"Normii", WS_POPUP,
                           0, 0, 0, 0, nullptr, nullptr, _instance, this);
  if (!_owner)
    return false;
  _taskbar_created = RegisterWindowMessageW(L"TaskbarCreated");
  ChangeWindowMessageFilterEx(_owner, _taskbar_created, MSGFLT_ALLOW, nullptr);
  ChangeWindowMessageFilterEx(_owner, WM_APP_OPEN, MSGFLT_ALLOW, nullptr);

  _firmware = std::make_unique<FirmwareInstaller>(_owner, WM_APP_FIRMWARE);
  _overlay = std::make_unique<Overlay>();
  _overlay->create(_instance);
  refresh_screens();

  _input.on_report = [this](const NessoInput::Device &device,
                            std::span<const uint8_t> bytes) {
    on_report(device, bytes);
  };
  _input.on_devices_changed = [this] {
    update_active();
    if (_panel)
      _panel->refresh_status();
  };
  _input.start(_owner);

  _tray = std::make_unique<Tray>();
  _panel = std::make_unique<Panel>(*this);
  if (!_panel->create(_instance, _owner))
    return false;
  _tray->add(_owner, WM_APP_TRAY);

  sync_autostart_path();
  SetTimer(_owner, timer_liveness, 1000, nullptr);
  status_changed();
  return true;
}

HWND App::panel_window() const { return _panel ? _panel->hwnd() : nullptr; }

// MARK: - Settings

void App::update_settings(const std::function<void(Settings &)> &change) {
  change(_settings);
  save_settings(_settings_path, _settings);
  // Lets a slider moved during a preview take effect at once.
  if (_shown)
    _overlay->move(_position, scale_at(_position), _settings);
  status_changed();
}

void App::select_nesso(const std::wstring &id) {
  update_settings([&](Settings &s) { s.nesso_id = to_utf8(id); });
  update_active();
}

void App::set_nesso_standby(int minutes) {
  update_settings([&](Settings &s) { s.nesso_standby = minutes; });
  send_nesso_settings();
}

void App::set_nesso_flip(bool flip) {
  update_settings([&](Settings &s) { s.nesso_flip = flip; });
  send_nesso_settings();
}

bool App::launch_at_login() const { return read_run_value().has_value(); }

void App::set_launch_at_login(bool enabled) {
  if (enabled)
    write_run_value(exe_command());
  else
    RegDeleteKeyValueW(HKEY_CURRENT_USER, run_key, run_value);
  update_settings([&](Settings &s) { s.launch_at_login = launch_at_login(); });
}

/// A portable exe may move: keep the Run entry pointing at this one.
void App::sync_autostart_path() {
  auto value = read_run_value();
  if (value && *value != exe_command())
    write_run_value(exe_command());
}

// MARK: - Panel

/// The tray icon's rect; else `fallback` (the click point), else the corner
/// of the primary work area (icons in the overflow have no rect).
RECT App::panel_anchor(std::optional<POINT> fallback) const {
  RECT anchor;
  if (_tray->rect(anchor))
    return anchor;
  if (fallback)
    return {fallback->x, fallback->y, fallback->x + 1, fallback->y + 1};
  RECT work{};
  SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
  return {work.right - 1, work.bottom, work.right, work.bottom + 1};
}

void App::show_panel() { _panel->show(panel_anchor(std::nullopt)); }

void App::toggle_panel(std::optional<POINT> click) {
  _panel->toggle(panel_anchor(click));
}

void App::quit() {
  hide();
  release_shortcuts();
  _tray->remove();
  DestroyWindow(_owner);
}

// MARK: - Device

std::wstring App::device_name() const {
  const auto *device = _input.find(_active_id);
  return device ? device->name : L"";
}

void App::on_report(const NessoInput::Device &device,
                    std::span<const uint8_t> bytes) {
  auto report = NessoReport::parse(bytes);
  if (!report)
    return;
  if (device.id != _active_id) {
    // This device just reported, so it may now be the one to follow.
    update_active();
    if (device.id != _active_id)
      return;
  }
  NessoMode mode_before = _tracker.mode();
  auto output = _tracker.report(*report);
  bool changed = _tracker.mode() != mode_before;
  if (!_firmware_version && _version_tries < 2) { // the link is up now
    read_firmware_version();
    changed = changed || _firmware_version.has_value();
  }
  if (report->battery && report->battery != _battery) {
    _battery = report->battery;
    changed = true;
  }
  for (const auto &update : output.pointer)
    handle_pointer(update);
  for (const auto &swipe : output.buttons)
    handle_swipe(swipe);
  if (changed)
    status_changed();
}

/// Follows the chosen Nesso, or the first one that is reporting.
void App::update_active() {
  ULONGLONG now = GetTickCount64();
  std::wstring wanted = to_wide(_settings.nesso_id);
  std::wstring next;
  if (!wanted.empty()) {
    const auto *device = _input.find(wanted);
    if (device && is_live(*device, now))
      next = wanted;
  } else {
    const auto *current = _active_id.empty() ? nullptr : _input.find(_active_id);
    if (current && is_live(*current, now)) {
      next = _active_id;
    } else {
      for (const auto &device : _input.devices()) {
        if (is_live(device, now)) {
          next = device.id;
          break;
        }
      }
    }
  }
  if (next == _active_id)
    return;
  for (const auto &update : _tracker.reset())
    handle_pointer(update);
  release_shortcuts();
  _active_id = next;
  _battery.reset();
  _firmware_version.reset();
  _version_tries = 0;
  read_firmware_version();
  send_nesso_settings();
  status_changed();
}

void App::read_firmware_version() {
  if (_active_id.empty())
    return;
  ++_version_tries;
  auto bytes = NessoInput::get_feature(_active_id, NessoReport::report_id);
  _firmware_version = NessoReport::version(bytes);
}

/// Sent on every connection too: the Nesso may have been set by another
/// computer.
void App::send_nesso_settings() {
  if (_active_id.empty())
    return;
  auto report =
      NessoReport::settings(_settings.nesso_standby, _settings.nesso_flip);
  if (!NessoInput::send(_active_id, report))
    OutputDebugStringW(L"Normii: Nesso settings not sent\n");
}

void App::status_changed(bool force) {
  if (!_tray)
    return;
  Tray::State state;
  state.connected = connected();
  state.battery = _battery;
  state.show_percent = _settings.show_battery_percent;
  if (state.connected) {
    state.tooltip = L"Normii – " + device_name() + L" – " + mode_name(mode());
    if (_battery)
      state.tooltip += std::format(L" – {}%", *_battery);
  } else {
    state.tooltip = L"Normii – Nesso not connected";
  }
  _tray->update(state, force);
  if (_panel && _panel->visible())
    _panel->refresh_status();
}

// MARK: - Pointer

void App::handle_pointer(const PointerUpdate &update) {
  switch (update.kind) {
  case PointerUpdate::Kind::mode:
    break;
  case PointerUpdate::Kind::press:
    show(_tracker.effect());
    break;
  case PointerUpdate::Kind::move: {
    if (!_shown)
      return;
    _position = clamp_to_screens(step(_position, update.dx, update.dy,
                                      _settings.sensitivity,
                                      scale_at(_position)));
    _overlay->move(_position, scale_at(_position), _settings);
    break;
  }
  case PointerUpdate::Kind::release:
    hide();
    break;
  case PointerUpdate::Kind::zoom:
    if (_shown == PointerEffect::magnifier)
      _overlay->set_zoom_scale(update.zoom, _settings);
    break;
  }
}

void App::handle_swipe(const SwipeEvent &swipe) {
  auto &held = swipe.direction > 0 ? _held_up : _held_down;
  if (held) { // a lost release: let go first
    send_combo(*held, false);
    held.reset();
  }
  if (swipe.is_down) {
    held = swipe.direction > 0 ? _settings.swipe_up : _settings.swipe_down;
    if (held)
      send_combo(*held, true);
  }
}

void App::release_shortcuts() {
  for (auto *held : {&_held_up, &_held_down})
    if (*held) {
      send_combo(**held, false);
      held->reset();
    }
}

void App::show(PointerEffect effect) {
  KillTimer(_owner, timer_preview);
  _shown = effect;
  POINT cursor{};
  GetCursorPos(&cursor);
  _position = clamp_to_screens({double(cursor.x), double(cursor.y)});
  _overlay->show(effect, _position, scale_at(_position), _settings);
}

void App::hide() {
  if (!_shown)
    return;
  _shown.reset();
  _overlay->hide();
  // Leave the cursor where the pointer was, so the next press continues there.
  SetCursorPos(static_cast<int>(std::lround(_position.x)),
               static_cast<int>(std::lround(_position.y)));
}

void App::preview(PointerEffect effect) {
  show(effect);
  SetTimer(_owner, timer_preview, 3000, nullptr);
}

Point App::clamp_to_screens(Point p) const {
  std::vector<Rect> rects;
  for (const auto &screen : _screens)
    if (screen.id == _settings.pointer_screen)
      rects.push_back(screen.rect);
  // A chosen screen that is unplugged falls back to all screens.
  if (rects.empty())
    for (const auto &screen : _screens)
      rects.push_back(screen.rect);
  return clamp(p, rects);
}

double App::scale_at(Point p) const {
  POINT pt{static_cast<LONG>(std::lround(p.x)),
           static_cast<LONG>(std::lround(p.y))};
  UINT dpi_x = 96, dpi_y = 96;
  GetDpiForMonitor(MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST),
                   MDT_EFFECTIVE_DPI, &dpi_x, &dpi_y);
  return dpi_x / 96.0;
}

void App::refresh_screens() {
  std::vector<Screen> screens;
  EnumDisplayMonitors(
      nullptr, nullptr,
      [](HMONITOR monitor, HDC, LPRECT, LPARAM data) -> BOOL {
        MONITORINFOEXW info{};
        info.cbSize = sizeof(info);
        if (!GetMonitorInfoW(monitor, &info))
          return TRUE;
        const RECT &r = info.rcMonitor;
        std::wstring device = info.szDevice;
        auto digits = device.find_last_not_of(L"0123456789");
        std::wstring number = device.substr(digits + 1);
        Screen screen;
        screen.id = to_utf8(device);
        screen.label = std::format(L"Display {} ({}×{})",
                                   number.empty() ? L"?" : number,
                                   r.right - r.left, r.bottom - r.top);
        screen.rect = {double(r.left), double(r.top), double(r.right),
                       double(r.bottom)};
        reinterpret_cast<std::vector<Screen> *>(data)->push_back(screen);
        return TRUE;
      },
      reinterpret_cast<LPARAM>(&screens));
  std::sort(screens.begin(), screens.end(),
            [](const Screen &a, const Screen &b) {
              return a.label.size() != b.label.size()
                         ? a.label.size() < b.label.size()
                         : a.label < b.label;
            });
  _screens = std::move(screens);
}

// MARK: - Window procedure

LRESULT CALLBACK App::window_proc(HWND hwnd, UINT msg, WPARAM wparam,
                                  LPARAM lparam) {
  if (msg == WM_NCCREATE) {
    auto *create = reinterpret_cast<CREATESTRUCTW *>(lparam);
    SetWindowLongPtrW(hwnd, GWLP_USERDATA,
                      reinterpret_cast<LONG_PTR>(create->lpCreateParams));
    static_cast<App *>(create->lpCreateParams)->_owner = hwnd;
  }
  auto *app = reinterpret_cast<App *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  if (!app)
    return DefWindowProcW(hwnd, msg, wparam, lparam);
  return app->handle(msg, wparam, lparam);
}

LRESULT App::handle(UINT msg, WPARAM wparam, LPARAM lparam) {
  if (msg == _taskbar_created && msg != 0) {
    _tray->readd();
    return 0;
  }
  switch (msg) {
  case WM_INPUT:
    _input.on_message(msg, wparam, lparam);
    break; // DefWindowProc cleans up the raw input buffer
  case WM_INPUT_DEVICE_CHANGE:
    _input.on_message(msg, wparam, lparam);
    return 0;
  case WM_APP_TRAY:
    switch (LOWORD(lparam)) {
    case NIN_SELECT:
    case NIN_KEYSELECT:
      toggle_panel(POINT{GET_X_LPARAM(wparam), GET_Y_LPARAM(wparam)});
      break;
    case WM_CONTEXTMENU: {
      POINT pt{GET_X_LPARAM(wparam), GET_Y_LPARAM(wparam)};
      switch (_tray->show_menu(pt)) {
      case IDM_OPEN:
        show_panel();
        break;
      case IDM_QUIT:
        quit();
        break;
      }
      break;
    }
    }
    return 0;
  case WM_APP_OPEN:
    show_panel();
    return 0;
  case WM_APP_FIRMWARE:
    if (_firmware->on_notify() && _panel)
      _panel->refresh_status();
    return 0;
  case WM_TIMER:
    if (wparam == timer_liveness) {
      update_active();
    } else if (wparam == timer_preview) {
      KillTimer(_owner, timer_preview);
      hide();
    }
    return 0;
  case WM_DISPLAYCHANGE:
    refresh_screens();
    if (_panel)
      _panel->refresh_settings();
    break;
  case WM_SETTINGCHANGE:
    // Taskbar theme (ImmersiveColorSet) and the like.
    status_changed(true);
    break;
  case WM_DESTROY:
    PostQuitMessage(0);
    return 0;
  }
  return DefWindowProcW(_owner, msg, wparam, lparam);
}

} // namespace Normii
