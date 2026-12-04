// Notification-area icon: runtime-rendered glyph, tooltip and context menu.
#pragma once

#include <windows.h>

#include <optional>
#include <string>

namespace Normii {

class Tray {
public:
  struct State {
    bool connected = false;
    std::optional<int> battery;
    bool show_percent = true;
    std::wstring tooltip;
    bool operator==(const State &) const = default;
  };

  /// `callback` is the message the shell sends to `owner` (VERSION_4 layout).
  bool add(HWND owner, UINT callback);
  /// Re-adds the icon after Explorer restarts (TaskbarCreated).
  void readd();
  /// Re-renders the icon only when the state changed (or `force`).
  void update(const State &state, bool force = false);
  void remove();
  /// Screen rect of the icon; false if the shell does not know it.
  bool rect(RECT &out) const;
  /// Shows Open / Quit at `pt`; returns the chosen command ID or 0.
  UINT show_menu(POINT pt) const;

  ~Tray();

private:
  HICON render() const;
  void apply(DWORD message);

  HWND _owner = nullptr;
  UINT _callback = 0;
  State _state;
  HICON _icon = nullptr;
  bool _added = false;
};

} // namespace Normii
