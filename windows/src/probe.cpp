// nesso-probe.exe: prints every Nesso vendor report and how it is decoded.
#include "nesso.h"
#include "nesso_input.h"

#include <cstdio>
#include <format>

using namespace Normii;

namespace {

NessoInput input;
NessoTracker tracker;

const char *mode_name(NessoMode m) {
  switch (m) {
  case NessoMode::laser:
    return "laser";
  case NessoMode::lens:
    return "lens";
  case NessoMode::mouse:
    return "mouse";
  }
  return "?";
}

std::string describe(const PointerUpdate &u) {
  switch (u.kind) {
  case PointerUpdate::Kind::mode:
    return u.effect == PointerEffect::magnifier ? "mode(magnifier)"
                                                : "mode(laser)";
  case PointerUpdate::Kind::press:
    return "press";
  case PointerUpdate::Kind::release:
    return "release";
  case PointerUpdate::Kind::move:
    return std::format("move({},{})", u.dx, u.dy);
  case PointerUpdate::Kind::zoom:
    return std::format("zoom({:.3f})", u.zoom);
  }
  return "?";
}

std::string utf8(const std::wstring &w) {
  int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()),
                              nullptr, 0, nullptr, nullptr);
  std::string s(n, ' ');
  WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()),
                      s.data(), n, nullptr, nullptr);
  return s;
}

void list_devices() {
  std::printf("%zu Nesso collection(s):\n", input.devices().size());
  for (const auto &d : input.devices())
    std::printf("  %s\n    %s\n", utf8(d.name).c_str(),
                utf8(d.id).c_str());
  std::fflush(stdout);
}

LRESULT CALLBACK window_proc(HWND hwnd, UINT msg, WPARAM wparam,
                             LPARAM lparam) {
  if (input.on_message(msg, wparam, lparam) && msg != WM_INPUT)
    return 0;
  return DefWindowProcW(hwnd, msg, wparam, lparam);
}

} // namespace

int main() {
  WNDCLASSW wc{};
  wc.lpfnWndProc = window_proc;
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.lpszClassName = L"NessoProbe";
  RegisterClassW(&wc);
  HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"", 0, 0, 0, 0, 0,
                              HWND_MESSAGE, nullptr, wc.hInstance, nullptr);

  input.on_devices_changed = list_devices;
  input.on_report = [](const NessoInput::Device &device,
                       std::span<const uint8_t> bytes) {
    std::string hex;
    for (uint8_t b : bytes)
      hex += std::format("{:02X} ", b);
    std::string line = std::format("{:>10} {:<12} {}", GetTickCount64(),
                                   utf8(device.name),
                                   hex);
    if (auto r = NessoReport::parse(bytes)) {
      line += std::format(
          "| {} {} zoom={} d=({},{}) bat={} swipe={}", mode_name(r->mode),
          r->pressed ? "DOWN" : "up", r->zoom, r->dx, r->dy,
          r->battery ? std::to_string(*r->battery) : "?", r->swipe);
      auto out = tracker.report(*r);
      for (const auto &u : out.pointer)
        line += " " + describe(u);
      for (const auto &s : out.buttons)
        line += std::format(" swipe{}{}", s.direction > 0 ? "Up" : "Down",
                            s.is_down ? "↓" : "↑");
    } else {
      line += "| not a Nesso state report";
    }
    std::printf("%s\n", line.c_str());
    std::fflush(stdout);
  };
  if (!input.start(hwnd)) {
    std::printf("RegisterRawInputDevices failed: %lu\n", GetLastError());
    return 1;
  }
  SetConsoleOutputCP(CP_UTF8);
  std::printf("Listening for Nesso vendor reports (usage page 0xFF4E). "
              "Ctrl+C to quit.\n");
  list_devices();

  MSG msg;
  while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
  return 0;
}
