// Raw Input for the Nesso vendor collection (usage page 0xFF4E, usage 1).
#pragma once

#include <windows.h>

#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <vector>

namespace Normii {

class NessoInput {
public:
  struct Device {
    HANDLE handle = nullptr;
    std::wstring id;   // device interface path
    std::wstring name; // HID product string, e.g. "Nesso-C1E6"
    ULONGLONG last_report = 0; // GetTickCount64 of the last report, 0 = none
  };

  /// Reports arrive for `device`; `bytes` starts with the report ID.
  std::function<void(const Device &device, std::span<const uint8_t> bytes)>
      on_report;
  /// The device list changed (arrival or removal).
  std::function<void()> on_devices_changed;

  /// Registers for the collection with `hwnd` as target (RIDEV_INPUTSINK, so
  /// reports arrive in the background) and enumerates the devices.
  bool start(HWND hwnd);
  /// Handles WM_INPUT and WM_INPUT_DEVICE_CHANGE. Returns true if consumed
  /// (the caller must still call DefWindowProc for WM_INPUT).
  bool on_message(UINT msg, WPARAM wparam, LPARAM lparam);

  /// Writes an output report (report ID first) to the device at `id`.
  /// Blocks until the Nesso acknowledges it; returns false on failure.
  static bool send(const std::wstring &id, std::span<const uint8_t> report);
  /// Reads feature report `report_id` from the device at `id`, report ID first;
  /// empty on failure.
  static std::vector<uint8_t> get_feature(const std::wstring &id, uint8_t report_id);

  const std::vector<Device> &devices() const { return _devices; }
  const Device *find(const std::wstring &id) const;

private:
  void enumerate();
  Device *find(HANDLE handle);

  std::vector<Device> _devices;
};

} // namespace Normii
