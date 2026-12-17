// The application: owns the hidden owner window, the Nesso input, the tray,
// the flyout and the settings (≈ AppModel.swift).
#pragma once

#include "firmware.h"
#include "nesso.h"
#include "nesso_input.h"
#include "overlay.h"
#include "pointer.h"
#include "settings.h"

#include <windows.h>

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace Normii {

class Panel;
class Tray;

inline constexpr wchar_t owner_class[] = L"Normii.Owner";

enum : UINT {
  WM_APP_TRAY = WM_APP + 1,
  WM_APP_FIRMWARE,
  WM_APP_OPEN, // sent by a second instance
};

struct Screen {
  std::string id;     // MONITORINFOEX.szDevice, UTF-8
  std::wstring label; // "Display 2 (2560×1440)"
  Rect rect;          // physical pixels
};

class App {
public:
  explicit App(HINSTANCE instance);
  ~App();
  App(const App &) = delete;
  App &operator=(const App &) = delete;

  bool start();
  /// For IsDialogMessage in the message loop.
  HWND panel_window() const;

  // Settings
  const Settings &settings() const { return _settings; }
  /// Applies `change`, saves, and refreshes whatever depends on settings.
  void update_settings(const std::function<void(Settings &)> &change);
  void select_nesso(const std::wstring &id);
  void set_nesso_standby(int minutes);
  /// Turns the Nesso's screen 180°, so that it points with its USB end.
  void set_nesso_flip(bool flip);

  // Device state
  const NessoInput &input() const { return _input; }
  bool connected() const { return !_active_id.empty(); }
  std::wstring device_name() const;
  NessoMode mode() const { return _tracker.mode(); }
  std::optional<int> battery() const { return _battery; }
  /// The active Nesso's firmware version; nullopt while unknown, and for
  /// firmware older than the version report.
  const std::optional<std::array<int, 3>> &firmware_version() const {
    return _firmware_version;
  }
  /// This build's version, "X.Y.Z" (the latest vX.Y.Z git tag).
  static constexpr const char *version = NORMII_VERSION_STR;
  Point position() const { return _position; }
  const std::vector<Screen> &screens() const { return _screens; }

  FirmwareInstaller &firmware() { return *_firmware; }

  bool launch_at_login() const;
  void set_launch_at_login(bool enabled);

  void toggle_panel(std::optional<POINT> click = std::nullopt);
  void show_panel();
  void quit();

  /// Shows an effect at the cursor for 3 s (the panel's Try buttons).
  void preview(PointerEffect effect);

private:
  static LRESULT CALLBACK window_proc(HWND, UINT, WPARAM, LPARAM);
  LRESULT handle(UINT msg, WPARAM wparam, LPARAM lparam);

  void on_report(const NessoInput::Device &device,
                 std::span<const uint8_t> bytes);
  void update_active();
  void send_nesso_settings();
  void read_firmware_version();
  void handle_pointer(const PointerUpdate &update);
  void handle_swipe(const SwipeEvent &swipe);
  void release_shortcuts();
  void show(PointerEffect effect);
  void hide();
  Point clamp_to_screens(Point p) const;
  double scale_at(Point p) const;
  void refresh_screens();
  void status_changed(bool force = false);
  RECT panel_anchor(std::optional<POINT> fallback) const;
  void sync_autostart_path();

  HINSTANCE _instance;
  HWND _owner = nullptr;
  UINT _taskbar_created = 0;
  std::filesystem::path _settings_path;
  Settings _settings;
  NessoInput _input;
  NessoTracker _tracker;
  std::wstring _active_id;
  std::optional<int> _battery;
  std::optional<std::array<int, 3>> _firmware_version;
  int _version_tries = 0;
  Point _position;
  std::optional<PointerEffect> _shown;
  std::vector<Screen> _screens;
  std::optional<KeyCombo> _held_up, _held_down; // pressed by a swipe
  std::unique_ptr<Tray> _tray;
  std::unique_ptr<Panel> _panel;
  std::unique_ptr<FirmwareInstaller> _firmware;
  std::unique_ptr<Overlay> _overlay;
};

} // namespace Normii
