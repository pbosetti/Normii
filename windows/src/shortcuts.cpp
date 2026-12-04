#include "shortcuts.h"

#include "text.h"

#include <iterator>
#include <string>
#include <utility>
#include <vector>

namespace Normii {

namespace {

ShortcutLearner *g_learner = nullptr; // the one with the hook installed

struct Modifier {
  uint8_t bit;
  WORD vk; // sent
  const wchar_t *name;
};
constexpr Modifier modifiers[] = {
    {KeyCombo::ctrl, VK_LCONTROL, L"Ctrl"},
    {KeyCombo::alt, VK_LMENU, L"Alt"},
    {KeyCombo::shift, VK_LSHIFT, L"Shift"},
    {KeyCombo::win, VK_LWIN, L"Win"},
};

bool is_modifier(DWORD vk) {
  switch (vk) {
  case VK_SHIFT:
  case VK_LSHIFT:
  case VK_RSHIFT:
  case VK_CONTROL:
  case VK_LCONTROL:
  case VK_RCONTROL:
  case VK_MENU:
  case VK_LMENU:
  case VK_RMENU:
  case VK_LWIN:
  case VK_RWIN:
    return true;
  default:
    return false;
  }
}

bool held(int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; }

uint8_t current_mods() {
  uint8_t mods = 0;
  if (held(VK_CONTROL))
    mods |= KeyCombo::ctrl;
  if (held(VK_MENU))
    mods |= KeyCombo::alt;
  if (held(VK_SHIFT))
    mods |= KeyCombo::shift;
  if (held(VK_LWIN) || held(VK_RWIN))
    mods |= KeyCombo::win;
  return mods;
}

std::wstring key_name(WORD vk, WORD scan, bool extended) {
  if (!scan)
    scan = static_cast<WORD>(MapVirtualKeyW(vk, MAPVK_VK_TO_VSC));
  wchar_t name[64] = {};
  LONG lparam = (LONG(scan) << 16) | (extended ? (1 << 24) : 0);
  if (GetKeyNameTextW(lparam, name, int(std::size(name))) > 0)
    return name;
  wchar_t fallback[16];
  swprintf_s(fallback, L"Key 0x%02X", vk);
  return fallback;
}

INPUT key_input(WORD vk, WORD scan, bool extended, bool down) {
  INPUT in{};
  in.type = INPUT_KEYBOARD;
  in.ki.wVk = vk;
  in.ki.wScan = scan;
  in.ki.dwFlags = (extended ? KEYEVENTF_EXTENDEDKEY : 0) |
                  (down ? 0 : KEYEVENTF_KEYUP);
  return in;
}

INPUT modifier_input(const Modifier &m, bool down) {
  return key_input(m.vk, WORD(MapVirtualKeyW(m.vk, MAPVK_VK_TO_VSC)),
                   m.vk == VK_LWIN, down);
}

} // namespace

void send_combo(const KeyCombo &combo, bool down) {
  std::vector<INPUT> inputs;
  if (down) {
    for (const Modifier &m : modifiers)
      if (combo.mods & m.bit)
        inputs.push_back(modifier_input(m, true));
    inputs.push_back(key_input(combo.vk, combo.scan, combo.extended, true));
  } else {
    inputs.push_back(key_input(combo.vk, combo.scan, combo.extended, false));
    for (auto it = std::rbegin(modifiers); it != std::rend(modifiers); ++it)
      if (combo.mods & it->bit)
        inputs.push_back(modifier_input(*it, false));
  }
  SendInput(UINT(inputs.size()), inputs.data(), sizeof(INPUT));
}

bool ShortcutLearner::start() {
  cancel();
  if (g_learner)
    g_learner->cancel();
  _done = false;
  _result.reset();
  _hook = SetWindowsHookExW(WH_KEYBOARD_LL, hook_proc,
                            GetModuleHandleW(nullptr), 0);
  if (_hook)
    g_learner = this;
  return _hook != nullptr;
}

void ShortcutLearner::cancel() {
  if (_hook)
    UnhookWindowsHookEx(_hook);
  _hook = nullptr;
  if (g_learner == this)
    g_learner = nullptr;
}

std::optional<KeyCombo> ShortcutLearner::take() {
  cancel();
  return std::exchange(_result, std::nullopt);
}

LRESULT CALLBACK ShortcutLearner::hook_proc(int code, WPARAM wparam,
                                            LPARAM lparam) {
  if (code == HC_ACTION && g_learner &&
      g_learner->key(UINT(wparam),
                     *reinterpret_cast<const KBDLLHOOKSTRUCT *>(lparam)))
    return 1; // swallowed
  return CallNextHookEx(nullptr, code, wparam, lparam);
}

bool ShortcutLearner::key(UINT msg, const KBDLLHOOKSTRUCT &info) {
  if (_done || (msg != WM_KEYDOWN && msg != WM_SYSKEYDOWN) ||
      (info.flags & LLKHF_INJECTED) || is_modifier(info.vkCode))
    return false;
  uint8_t mods = current_mods();
  if (info.vkCode == VK_ESCAPE && mods == 0) {
    _result.reset();
  } else {
    KeyCombo combo;
    combo.vk = WORD(info.vkCode);
    combo.scan = WORD(info.scanCode);
    combo.extended = (info.flags & LLKHF_EXTENDED) != 0;
    combo.mods = mods;
    std::wstring label;
    for (const Modifier &m : modifiers)
      if (mods & m.bit)
        label += std::wstring(m.name) + L"+";
    label += key_name(combo.vk, combo.scan, combo.extended);
    combo.label = to_utf8(label);
    _result = combo;
  }
  _done = true;
  // Win released after a swallowed key would open Start: type an unassigned
  // key first so Windows sees Win as used.
  if (mods & KeyCombo::win) {
    INPUT mask[2] = {key_input(0xE8, 0, false, true),
                     key_input(0xE8, 0, false, false)};
    SendInput(2, mask, sizeof(INPUT));
  }
  PostMessageW(_notify, _message, 0, 0);
  return true;
}

} // namespace Normii
