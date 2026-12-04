// Flashes the bundled Nesso firmware (nesso.bin) with the bundled espflash.exe,
// both next to Normii.exe. Port of Normii/FirmwareInstaller.swift.
#pragma once

#include <windows.h>

#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace Normii {

class FirmwareInstaller {
public:
  /// `notify` receives `message` (wParam/lParam = 0) on the UI thread whenever
  /// status() or is_running() changed.
  FirmwareInstaller(HWND notify, UINT message);
  ~FirmwareInstaller(); // waits for/terminates nothing; detaches cleanly
  FirmwareInstaller(const FirmwareInstaller &) = delete;
  FirmwareInstaller &operator=(const FirmwareInstaller &) = delete;

  /// Both espflash.exe and nesso.bin exist next to the running exe.
  bool is_available() const;
  bool is_running() const { return _running; }
  /// Latest espflash line, or what went wrong. Empty before the first install.
  const std::wstring &status() const { return _status; }

  /// No-op when unavailable or running. Finds the single COM port whose
  /// hardware ID contains VID_303A (SetupAPI, GUID_DEVINTERFACE_COMPORT, port
  /// name from the device registry key "PortName"). 0 ports: status "Connect
  /// the Nesso with USB-C."; >1: "Several USB serial devices: unplug all but
  /// the Nesso." Otherwise runs
  ///   espflash.exe write-bin --non-interactive --skip-update-check
  ///                --port COMx 0x0 <dir>\nesso.bin
  /// with CREATE_NO_WINDOW, stdin NUL, stdout+stderr on one pipe read by a
  /// worker thread; status becomes "Starting…" then each last non-empty line
  /// (split on \r and \n, ANSI CSI codes stripped, trimmed). On exit code 0:
  /// "Installed. Pair the Nesso in Bluetooth & devices (remove it there first
  /// if it was paired)." else "Failed: <last line>". CreateProcess failure:
  /// "Could not run espflash: <FormatMessage text>".
  void install();

  /// Call from the window procedure when `message` arrives: applies the
  /// pending updates posted by the worker thread. Returns true if anything
  /// changed.
  bool on_notify();

private:
  HWND _notify;
  UINT _message;
  bool _running = false;
  std::wstring _status;
  std::wstring _last_line;
  // Worker-thread hand-off; implementer may add members below this line.
  struct Shared; // defined in firmware.cpp; outlives a detached worker
  std::shared_ptr<Shared> _shared;
  std::thread _worker;
  static void worker_main(std::shared_ptr<Shared> shared, void *read_end,
                          void *process);
};

} // namespace Normii
