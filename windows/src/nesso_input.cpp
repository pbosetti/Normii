#include "nesso_input.h"

#include "nesso.h"

#include <hidsdi.h>

#include <algorithm>

namespace Normii {

namespace {

std::wstring device_path(HANDLE handle) {
  UINT size = 0;
  GetRawInputDeviceInfoW(handle, RIDI_DEVICENAME, nullptr, &size);
  if (size == 0)
    return {};
  std::wstring path(size, L'\0');
  if (GetRawInputDeviceInfoW(handle, RIDI_DEVICENAME, path.data(), &size) ==
      static_cast<UINT>(-1))
    return {};
  path.resize(wcslen(path.c_str()));
  return path;
}

bool is_nesso_collection(HANDLE handle) {
  RID_DEVICE_INFO info{};
  info.cbSize = sizeof(info);
  UINT size = sizeof(info);
  if (GetRawInputDeviceInfoW(handle, RIDI_DEVICEINFO, &info, &size) ==
      static_cast<UINT>(-1))
    return false;
  return info.dwType == RIM_TYPEHID &&
         info.hid.usUsagePage == NessoReport::usage_page &&
         info.hid.usUsage == NessoReport::usage;
}

std::wstring product_name(const std::wstring &path) {
  HANDLE file =
      CreateFileW(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                  OPEN_EXISTING, 0, nullptr);
  if (file == INVALID_HANDLE_VALUE)
    return L"Nesso";
  wchar_t buffer[127] = {};
  std::wstring name = HidD_GetProductString(file, buffer, sizeof(buffer))
                          ? std::wstring(buffer)
                          : L"Nesso";
  CloseHandle(file);
  return name.empty() ? L"Nesso" : name;
}

} // namespace

bool NessoInput::send(const std::wstring &id,
                      std::span<const uint8_t> report) {
  HANDLE file = CreateFileW(id.c_str(), GENERIC_WRITE,
                            FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                            OPEN_EXISTING, 0, nullptr);
  if (file == INVALID_HANDLE_VALUE)
    return false;
  // HidD_SetOutputReport wants exactly the collection's output report size.
  bool ok = false;
  PHIDP_PREPARSED_DATA data = nullptr;
  if (HidD_GetPreparsedData(file, &data)) {
    HIDP_CAPS caps{};
    if (HidP_GetCaps(data, &caps) == HIDP_STATUS_SUCCESS &&
        caps.OutputReportByteLength >= report.size()) {
      std::vector<uint8_t> buffer(caps.OutputReportByteLength, 0);
      std::copy(report.begin(), report.end(), buffer.begin());
      ok = HidD_SetOutputReport(file, buffer.data(),
                                static_cast<ULONG>(buffer.size())) != FALSE;
    }
    HidD_FreePreparsedData(data);
  }
  CloseHandle(file);
  return ok;
}

std::vector<uint8_t> NessoInput::get_feature(const std::wstring &id,
                                             uint8_t report_id) {
  HANDLE file = CreateFileW(id.c_str(), GENERIC_READ | GENERIC_WRITE,
                            FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                            OPEN_EXISTING, 0, nullptr);
  if (file == INVALID_HANDLE_VALUE)
    return {};
  // HidD_GetFeature wants the collection's feature report size, ID first.
  std::vector<uint8_t> buffer;
  PHIDP_PREPARSED_DATA data = nullptr;
  if (HidD_GetPreparsedData(file, &data)) {
    HIDP_CAPS caps{};
    if (HidP_GetCaps(data, &caps) == HIDP_STATUS_SUCCESS &&
        caps.FeatureReportByteLength > 0) {
      buffer.assign(caps.FeatureReportByteLength, 0);
      buffer[0] = report_id;
      if (!HidD_GetFeature(file, buffer.data(),
                           static_cast<ULONG>(buffer.size())))
        buffer.clear();
    }
    HidD_FreePreparsedData(data);
  }
  CloseHandle(file);
  return buffer;
}

bool NessoInput::start(HWND hwnd) {
  RAWINPUTDEVICE rid{};
  rid.usUsagePage = NessoReport::usage_page;
  rid.usUsage = NessoReport::usage;
  rid.dwFlags = RIDEV_INPUTSINK | RIDEV_DEVNOTIFY;
  rid.hwndTarget = hwnd;
  bool ok = RegisterRawInputDevices(&rid, 1, sizeof(rid)) != FALSE;
  enumerate();
  return ok;
}

void NessoInput::enumerate() {
  UINT count = 0;
  GetRawInputDeviceList(nullptr, &count, sizeof(RAWINPUTDEVICELIST));
  std::vector<RAWINPUTDEVICELIST> list(count);
  if (count > 0) {
    count =
        GetRawInputDeviceList(list.data(), &count, sizeof(RAWINPUTDEVICELIST));
    if (count == static_cast<UINT>(-1))
      count = 0;
    list.resize(count);
  }
  std::vector<Device> devices;
  for (const auto &entry : list) {
    if (entry.dwType != RIM_TYPEHID || !is_nesso_collection(entry.hDevice))
      continue;
    Device device;
    device.handle = entry.hDevice;
    device.id = device_path(entry.hDevice);
    if (const Device *old = find(device.id)) {
      device.name = old->name;
      device.last_report = old->last_report;
    } else {
      device.name = product_name(device.id);
    }
    devices.push_back(std::move(device));
  }
  std::sort(devices.begin(), devices.end(),
            [](const Device &a, const Device &b) { return a.id < b.id; });
  _devices = std::move(devices);
}

const NessoInput::Device *NessoInput::find(const std::wstring &id) const {
  auto it = std::find_if(_devices.begin(), _devices.end(),
                         [&](const Device &d) { return d.id == id; });
  return it == _devices.end() ? nullptr : &*it;
}

NessoInput::Device *NessoInput::find(HANDLE handle) {
  auto it = std::find_if(_devices.begin(), _devices.end(),
                         [&](const Device &d) { return d.handle == handle; });
  return it == _devices.end() ? nullptr : &*it;
}

bool NessoInput::on_message(UINT msg, WPARAM, LPARAM lparam) {
  if (msg == WM_INPUT_DEVICE_CHANGE) {
    enumerate();
    if (on_devices_changed)
      on_devices_changed();
    return true;
  }
  if (msg != WM_INPUT)
    return false;

  UINT size = 0;
  auto raw_handle = reinterpret_cast<HRAWINPUT>(lparam);
  GetRawInputData(raw_handle, RID_INPUT, nullptr, &size,
                  sizeof(RAWINPUTHEADER));
  if (size == 0)
    return true;
  std::vector<uint8_t> buffer(size);
  if (GetRawInputData(raw_handle, RID_INPUT, buffer.data(), &size,
                      sizeof(RAWINPUTHEADER)) == static_cast<UINT>(-1))
    return true;
  const auto *raw = reinterpret_cast<const RAWINPUT *>(buffer.data());
  if (raw->header.dwType != RIM_TYPEHID)
    return true;

  Device *device = find(raw->header.hDevice);
  if (!device) {
    // A report from a collection not seen yet: enumeration lagged behind.
    enumerate();
    if (on_devices_changed)
      on_devices_changed();
    device = find(raw->header.hDevice);
    if (!device)
      return true;
  }
  device->last_report = GetTickCount64();
  const RAWHID &hid = raw->data.hid;
  for (DWORD i = 0; i < hid.dwCount; ++i) {
    std::span<const uint8_t> bytes(hid.bRawData + i * hid.dwSizeHid,
                                   hid.dwSizeHid);
    if (on_report)
      on_report(*device, bytes);
  }
  return true;
}

} // namespace Normii
