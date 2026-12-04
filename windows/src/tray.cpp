#include "tray.h"

#include "resource.h"

#include <shellapi.h>

#include <algorithm>
#include <string>
#include <vector>

namespace Normii {

namespace {

constexpr UINT icon_id = 1;

constexpr wchar_t glyph_link = 0xE71B;
// Battery0 … Battery9 are E850…E859, Battery10 is E83F.
wchar_t battery_glyph(int level) {
  if (level < 13)
    return 0xE850;
  if (level < 38)
    return 0xE853;
  if (level < 63)
    return 0xE855;
  if (level < 88)
    return 0xE858;
  return 0xE83F;
}

bool light_taskbar() {
  DWORD value = 0, size = sizeof(value);
  if (RegGetValueW(HKEY_CURRENT_USER,
                   L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\"
                   L"Personalize",
                   L"SystemUsesLightTheme", RRF_RT_REG_DWORD, nullptr, &value,
                   &size) != ERROR_SUCCESS)
    return false;
  return value != 0;
}

HFONT create_font(const wchar_t *face, int height, int weight) {
  return CreateFontW(-height, 0, 0, 0, weight, FALSE, FALSE, FALSE,
                     DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                     ANTIALIASED_QUALITY, DEFAULT_PITCH, face);
}

/// Segoe Fluent Icons (Windows 11), else Segoe MDL2 Assets (Windows 10).
HFONT create_icon_font(HDC dc, int height) {
  HFONT font = create_font(L"Segoe Fluent Icons", height, FW_NORMAL);
  HGDIOBJ old = SelectObject(dc, font);
  wchar_t face[LF_FACESIZE] = {};
  GetTextFaceW(dc, LF_FACESIZE, face);
  SelectObject(dc, old);
  if (wcscmp(face, L"Segoe Fluent Icons") == 0)
    return font;
  DeleteObject(font);
  return create_font(L"Segoe MDL2 Assets", height, FW_NORMAL);
}

} // namespace

Tray::~Tray() {
  remove();
  if (_icon)
    DestroyIcon(_icon);
}

bool Tray::add(HWND owner, UINT callback) {
  _owner = owner;
  _callback = callback;
  _icon = render();
  apply(NIM_ADD);
  return _added;
}

void Tray::readd() {
  _added = false;
  update(_state, true);
  apply(NIM_ADD);
}

void Tray::update(const State &state, bool force) {
  if (!force && state == _state)
    return;
  bool icon_changed = force || state.connected != _state.connected ||
                      state.battery != _state.battery ||
                      state.show_percent != _state.show_percent;
  _state = state;
  if (icon_changed) {
    HICON old = _icon;
    _icon = render();
    apply(NIM_MODIFY);
    if (old)
      DestroyIcon(old);
  } else {
    apply(NIM_MODIFY);
  }
}

void Tray::remove() {
  if (!_added)
    return;
  NOTIFYICONDATAW nid{};
  nid.cbSize = sizeof(nid);
  nid.hWnd = _owner;
  nid.uID = icon_id;
  Shell_NotifyIconW(NIM_DELETE, &nid);
  _added = false;
}

void Tray::apply(DWORD message) {
  if (message == NIM_MODIFY && !_added)
    return;
  NOTIFYICONDATAW nid{};
  nid.cbSize = sizeof(nid);
  nid.hWnd = _owner;
  nid.uID = icon_id;
  nid.uFlags = NIF_ICON | NIF_TIP | NIF_MESSAGE | NIF_SHOWTIP;
  nid.uCallbackMessage = _callback;
  nid.hIcon = _icon;
  std::wstring tip = _state.tooltip.empty() ? L"Normii" : _state.tooltip;
  wcsncpy_s(nid.szTip, tip.c_str(), _TRUNCATE);
  if (!Shell_NotifyIconW(message, &nid))
    return;
  if (message == NIM_ADD) {
    _added = true;
    nid.uVersion = NOTIFYICON_VERSION_4;
    Shell_NotifyIconW(NIM_SETVERSION, &nid);
  }
}

bool Tray::rect(RECT &out) const {
  NOTIFYICONIDENTIFIER id{};
  id.cbSize = sizeof(id);
  id.hWnd = _owner;
  id.uID = icon_id;
  return SUCCEEDED(Shell_NotifyIconGetRect(&id, &out));
}

UINT Tray::show_menu(POINT pt) const {
  HMENU menu = CreatePopupMenu();
  AppendMenuW(menu, MF_STRING, IDM_OPEN, L"Open Normii");
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(menu, MF_STRING, IDM_QUIT, L"Quit Normii");
  SetMenuDefaultItem(menu, IDM_OPEN, FALSE);
  SetForegroundWindow(_owner);
  UINT flags = TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY |
               (GetSystemMetrics(SM_MENUDROPALIGNMENT) ? TPM_RIGHTALIGN
                                                       : TPM_LEFTALIGN) |
               TPM_BOTTOMALIGN;
  UINT command = static_cast<UINT>(
      TrackPopupMenuEx(menu, flags, pt.x, pt.y, _owner, nullptr));
  PostMessageW(_owner, WM_NULL, 0, 0);
  DestroyMenu(menu);
  return command;
}

HICON Tray::render() const {
  UINT dpi = _owner ? GetDpiForWindow(_owner) : 96;
  int size = GetSystemMetricsForDpi(SM_CXSMICON, dpi);

  BITMAPINFO bmi{};
  bmi.bmiHeader.biSize = sizeof(bmi.bmiHeader);
  bmi.bmiHeader.biWidth = size;
  bmi.bmiHeader.biHeight = -size; // top-down
  bmi.bmiHeader.biPlanes = 1;
  bmi.bmiHeader.biBitCount = 32;
  bmi.bmiHeader.biCompression = BI_RGB;
  void *bits = nullptr;
  HDC screen = GetDC(nullptr);
  HDC dc = CreateCompatibleDC(screen);
  HBITMAP color = CreateDIBSection(screen, &bmi, DIB_RGB_COLORS, &bits,
                                   nullptr, 0);
  ReleaseDC(nullptr, screen);
  HGDIOBJ old_bitmap = SelectObject(dc, color);

  RECT box{0, 0, size, size};
  FillRect(dc, &box, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
  SetBkMode(dc, TRANSPARENT);
  SetTextColor(dc, RGB(255, 255, 255));

  double opacity = 1;
  std::wstring text;
  HFONT font = nullptr;
  if (_state.connected && _state.battery && _state.show_percent) {
    // Digits: the largest semibold size whose width fits the icon.
    text = std::to_wstring(*_state.battery);
    for (int height = size; height >= 6; --height) {
      if (font)
        DeleteObject(font);
      font = create_font(L"Segoe UI", height, FW_SEMIBOLD);
      SelectObject(dc, font);
      SIZE extent{};
      GetTextExtentPoint32W(dc, text.c_str(), static_cast<int>(text.size()),
                            &extent);
      if (extent.cx <= size + 1)
        break;
    }
  } else {
    font = create_icon_font(dc, size);
    if (_state.connected && _state.battery)
      text = std::wstring(1, battery_glyph(*_state.battery));
    else
      text = std::wstring(1, glyph_link);
    if (!_state.connected)
      opacity = 0.45;
  }
  HGDIOBJ old_font = SelectObject(dc, font);
  DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &box,
            DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
  GdiFlush();

  // White-on-black coverage becomes alpha; tint for the taskbar theme.
  uint8_t tint = light_taskbar() ? 0 : 255;
  auto *pixels = static_cast<uint32_t *>(bits);
  for (int i = 0; i < size * size; ++i) {
    uint32_t p = pixels[i];
    uint32_t coverage =
        std::max({p & 0xFF, (p >> 8) & 0xFF, (p >> 16) & 0xFF});
    auto alpha = static_cast<uint32_t>(coverage * opacity + 0.5);
    pixels[i] = (alpha << 24) | (uint32_t{tint} << 16) |
                (uint32_t{tint} << 8) | tint;
  }

  SelectObject(dc, old_font);
  DeleteObject(font);
  SelectObject(dc, old_bitmap);
  DeleteDC(dc);

  std::vector<uint8_t> mask_bits(static_cast<size_t>((size + 15) / 16 * 2) *
                                     size,
                                 0);
  HBITMAP mask = CreateBitmap(size, size, 1, 1, mask_bits.data());
  ICONINFO info{};
  info.fIcon = TRUE;
  info.hbmMask = mask;
  info.hbmColor = color;
  HICON icon = CreateIconIndirect(&info);
  DeleteObject(mask);
  DeleteObject(color);
  return icon;
}

} // namespace Normii
