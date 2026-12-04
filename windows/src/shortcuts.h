// Keyboard shortcuts for the swipe buttons: learning one with a low-level
// keyboard hook, and typing one with SendInput.
#pragma once

#include "settings.h"

#include <windows.h>

#include <optional>

namespace Normii {

/// Presses (`down`) or releases a shortcut: modifiers then key, and the
/// reverse on release.
void send_combo(const KeyCombo &combo, bool down);

/// Waits for the next non-modifier key-down anywhere, with the Ctrl/Alt/
/// Shift/Win state at that moment, and swallows it; any key counts, Esc too
/// (cancel with `cancel()`). When done, posts `message` to `notify`; the
/// result is then in `take()`.
class ShortcutLearner {
public:
  ShortcutLearner(HWND notify, UINT message)
      : _notify(notify), _message(message) {}
  ~ShortcutLearner() { cancel(); }
  ShortcutLearner(const ShortcutLearner &) = delete;
  ShortcutLearner &operator=(const ShortcutLearner &) = delete;

  bool start();
  void cancel();
  bool active() const { return _hook != nullptr; }
  /// The learned shortcut (nullopt if none); stops the hook.
  std::optional<KeyCombo> take();

private:
  static LRESULT CALLBACK hook_proc(int code, WPARAM wparam, LPARAM lparam);
  bool key(UINT msg, const KBDLLHOOKSTRUCT &info);

  HWND _notify;
  UINT _message;
  HHOOK _hook = nullptr;
  bool _done = false;
  std::optional<KeyCombo> _result;
  DWORD _swallow_up = 0; // vk whose key-up to swallow
};

} // namespace Normii
