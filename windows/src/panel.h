// The flyout: a modeless dialog (IDD_PANEL) shown next to the tray icon.
#pragma once

#include <windows.h>

#include <string>
#include <vector>

namespace Normii {

class App;

class Panel {
public:
  explicit Panel(App &app) : _app(app) {}
  ~Panel();
  Panel(const Panel &) = delete;
  Panel &operator=(const Panel &) = delete;

  bool create(HINSTANCE instance, HWND owner);
  HWND hwnd() const { return _hwnd; }
  bool visible() const { return _hwnd && IsWindowVisible(_hwnd); }

  /// Shows the panel next to `anchor` (the tray icon rect, or a point rect).
  void show(const RECT &anchor);
  void hide();
  /// Toggles; a click on the icon that just closed the panel keeps it closed.
  void toggle(const RECT &anchor);

  /// Device list, status rows and firmware line.
  void refresh_status();
  /// Settings controls and screen list.
  void refresh_settings();

private:
  static INT_PTR CALLBACK dialog_proc(HWND, UINT, WPARAM, LPARAM);
  INT_PTR handle(UINT msg, WPARAM wparam, LPARAM lparam);
  void init_controls();
  void update_fonts();
  void command(int id, int code);
  void scrolled(HWND trackbar);
  void draw_swatch(const DRAWITEMSTRUCT &item);
  void fill_devices();
  void fill_screens();
  void set_text(int id, const wchar_t *text);

  App &_app;
  HWND _hwnd = nullptr;
  HFONT _bold = nullptr;
  ULONGLONG _hidden_at = 0;
  bool _filling = false; // suppress CBN_SELCHANGE while filling combos
  std::vector<std::wstring> _device_ids; // per IDC_DEVICE item
  std::vector<std::string> _screen_ids;  // per IDC_SCREEN item
};

} // namespace Normii
