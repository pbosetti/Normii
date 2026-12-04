#include "firmware.h"

#include <initguid.h> // before ntddser.h: defines GUID_DEVINTERFACE_COMPORT here

#include <devguid.h>
#include <ntddser.h>
#include <setupapi.h>

#include <algorithm>
#include <cwctype>
#include <mutex>

namespace Normii {

namespace {

constexpr wchar_t kStarting[] = L"Starting…";
constexpr wchar_t kInstalled[] =
    L"Installed. Pair the Nesso in Bluetooth & devices (remove it there first "
    L"if it was paired).";

std::wstring exe_dir() {
  std::wstring path(MAX_PATH, L'\0');
  for (;;) {
    DWORD n = GetModuleFileNameW(nullptr, path.data(),
                                 static_cast<DWORD>(path.size()));
    if (n == 0)
      return L"";
    if (n < path.size()) {
      path.resize(n);
      break;
    }
    path.resize(path.size() * 2);
  }
  auto slash = path.find_last_of(L"\\/");
  return slash == std::wstring::npos ? L"" : path.substr(0, slash);
}

bool file_exists(const std::wstring &path) {
  DWORD attr = GetFileAttributesW(path.c_str());
  return attr != INVALID_FILE_ATTRIBUTES &&
         !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

std::wstring format_error(DWORD code) {
  wchar_t *buf = nullptr;
  DWORD n = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER |
                               FORMAT_MESSAGE_FROM_SYSTEM |
                               FORMAT_MESSAGE_IGNORE_INSERTS,
                           nullptr, code, 0,
                           reinterpret_cast<LPWSTR>(&buf), 0, nullptr);
  std::wstring text;
  if (n && buf)
    text.assign(buf, n);
  if (buf)
    LocalFree(buf);
  while (!text.empty() && iswspace(text.back()))
    text.pop_back();
  if (text.empty())
    text = L"error " + std::to_wstring(code);
  return text;
}

bool contains_nocase(const std::wstring &haystack, const std::wstring &needle) {
  auto it = std::search(haystack.begin(), haystack.end(), needle.begin(),
                        needle.end(), [](wchar_t a, wchar_t b) {
                          return towupper(a) == towupper(b);
                        });
  return it != haystack.end();
}

/// Names ("COM5") of present COM ports whose hardware ID contains VID_303A.
std::vector<std::wstring> find_nesso_ports() {
  std::vector<std::wstring> ports;
  HDEVINFO set = SetupDiGetClassDevsW(&GUID_DEVINTERFACE_COMPORT, nullptr,
                                      nullptr,
                                      DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
  if (set == INVALID_HANDLE_VALUE)
    return ports;

  SP_DEVINFO_DATA info;
  info.cbSize = sizeof(info);
  for (DWORD i = 0; SetupDiEnumDeviceInfo(set, i, &info); ++i) {
    DWORD needed = 0;
    SetupDiGetDeviceRegistryPropertyW(set, &info, SPDRP_HARDWAREID, nullptr,
                                      nullptr, 0, &needed);
    if (needed == 0)
      continue;
    std::vector<wchar_t> ids(needed / sizeof(wchar_t) + 2, L'\0');
    DWORD type = 0;
    if (!SetupDiGetDeviceRegistryPropertyW(
            set, &info, SPDRP_HARDWAREID, &type,
            reinterpret_cast<PBYTE>(ids.data()),
            static_cast<DWORD>((ids.size() - 2) * sizeof(wchar_t)), nullptr))
      continue;
    bool match = false; // REG_MULTI_SZ: walk the strings
    for (const wchar_t *p = ids.data(); *p; p += wcslen(p) + 1) {
      if (contains_nocase(p, L"VID_303A")) {
        match = true;
        break;
      }
    }
    if (!match)
      continue;

    HKEY key = SetupDiOpenDevRegKey(set, &info, DICS_FLAG_GLOBAL, 0,
                                    DIREG_DEV, KEY_QUERY_VALUE);
    if (key == INVALID_HANDLE_VALUE)
      continue;
    wchar_t name[256] = {};
    DWORD size = sizeof(name) - sizeof(wchar_t);
    DWORD value_type = 0;
    if (RegQueryValueExW(key, L"PortName", nullptr, &value_type,
                         reinterpret_cast<LPBYTE>(name), &size) ==
            ERROR_SUCCESS &&
        value_type == REG_SZ && name[0])
      ports.emplace_back(name);
    RegCloseKey(key);
  }
  SetupDiDestroyDeviceInfoList(set);
  return ports;
}

std::wstring trim(const std::wstring &s) {
  size_t b = 0, e = s.size();
  while (b < e && iswspace(s[b]))
    ++b;
  while (e > b && iswspace(s[e - 1]))
    --e;
  return s.substr(b, e - b);
}

std::wstring utf8_to_wide(const std::string &bytes) {
  if (bytes.empty())
    return L"";
  int n = MultiByteToWideChar(CP_UTF8, 0, bytes.data(),
                              static_cast<int>(bytes.size()), nullptr, 0);
  if (n <= 0)
    return L"";
  std::wstring out(static_cast<size_t>(n), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, bytes.data(), static_cast<int>(bytes.size()),
                      out.data(), n);
  return out;
}

/// Removes ESC '[' [0-9;?]* letter sequences.
std::wstring strip_ansi(const std::wstring &s) {
  std::wstring out;
  out.reserve(s.size());
  for (size_t i = 0; i < s.size();) {
    if (s[i] == L'\x1b' && i + 1 < s.size() && s[i + 1] == L'[') {
      size_t j = i + 2;
      while (j < s.size() &&
             ((s[j] >= L'0' && s[j] <= L'9') || s[j] == L';' || s[j] == L'?'))
        ++j;
      if (j < s.size() && ((s[j] >= L'A' && s[j] <= L'Z') ||
                           (s[j] >= L'a' && s[j] <= L'z'))) {
        i = j + 1;
        continue;
      }
    }
    out.push_back(s[i++]);
  }
  return out;
}

/// Last non-empty trimmed line of `text` (split on \r and \n); empty if none.
std::wstring last_line_of(const std::string &bytes) {
  std::wstring text = strip_ansi(utf8_to_wide(bytes));
  std::wstring last;
  size_t start = 0;
  while (start <= text.size()) {
    size_t end = text.find_first_of(L"\r\n", start);
    if (end == std::wstring::npos)
      end = text.size();
    std::wstring line = trim(text.substr(start, end - start));
    if (!line.empty())
      last = line;
    start = end + 1;
  }
  return last;
}

} // namespace

struct FirmwareInstaller::Shared {
  std::mutex mutex;
  bool dead = false; // set by the destructor; the worker stops posting
  HWND notify = nullptr;
  UINT message = 0;
  // Pending updates, consumed by on_notify().
  bool has_line = false;
  std::wstring line;
  bool finished = false;
  bool ok = false;

  void post() { // caller holds the mutex
    if (!dead)
      PostMessageW(notify, message, 0, 0);
  }
  void push_line(const std::wstring &text) {
    std::lock_guard lock(mutex);
    has_line = true;
    line = text;
    post();
  }
  void push_finished(bool success) {
    std::lock_guard lock(mutex);
    finished = true;
    ok = success;
    post();
  }
};

void FirmwareInstaller::worker_main(std::shared_ptr<Shared> shared,
                                    void *read_end_raw, void *process_raw) {
  HANDLE read_end = read_end_raw;
  HANDLE process = process_raw;
  std::string pending; // bytes since the last line break
  char buf[4096];
  DWORD got = 0;
  while (ReadFile(read_end, buf, sizeof(buf), &got, nullptr) && got > 0) {
    pending.append(buf, got);
    size_t cut = pending.find_last_of("\r\n");
    if (cut == std::string::npos)
      continue;
    std::wstring line = last_line_of(pending.substr(0, cut + 1));
    pending.erase(0, cut + 1);
    if (!line.empty())
      shared->push_line(line);
  }
  if (!pending.empty()) {
    std::wstring line = last_line_of(pending);
    if (!line.empty())
      shared->push_line(line);
  }
  CloseHandle(read_end);
  WaitForSingleObject(process, INFINITE);
  DWORD code = 1;
  if (!GetExitCodeProcess(process, &code))
    code = 1;
  CloseHandle(process);
  shared->push_finished(code == 0);
}

FirmwareInstaller::FirmwareInstaller(HWND notify, UINT message)
    : _notify(notify), _message(message), _shared(std::make_shared<Shared>()) {
  _shared->notify = notify;
  _shared->message = message;
}

FirmwareInstaller::~FirmwareInstaller() {
  {
    std::lock_guard lock(_shared->mutex);
    _shared->dead = true;
  }
  if (_worker.joinable())
    _worker.detach();
}

bool FirmwareInstaller::is_available() const {
  std::wstring dir = exe_dir();
  if (dir.empty())
    return false;
  return file_exists(dir + L"\\espflash.exe") &&
         file_exists(dir + L"\\nesso.bin");
}

void FirmwareInstaller::install() {
  if (_running || !is_available())
    return;
  if (_worker.joinable())
    _worker.join(); // previous worker has already posted "finished"

  std::vector<std::wstring> ports = find_nesso_ports();
  if (ports.size() != 1) {
    _status = ports.empty()
                  ? L"Connect the Nesso with USB-C."
                  : L"Several USB serial devices: unplug all but the Nesso.";
    return;
  }

  std::wstring dir = exe_dir();
  std::wstring tool = dir + L"\\espflash.exe";
  std::wstring image = dir + L"\\nesso.bin";
  std::wstring cmd = L"\"" + tool +
                     L"\" write-bin --non-interactive --skip-update-check "
                     L"--port " +
                     ports[0] + L" 0x0 \"" + image + L"\"";

  SECURITY_ATTRIBUTES sa{};
  sa.nLength = sizeof(sa);
  sa.bInheritHandle = TRUE;

  HANDLE read_end = nullptr, write_end = nullptr;
  if (!CreatePipe(&read_end, &write_end, &sa, 0)) {
    _status = L"Could not run espflash: " + format_error(GetLastError());
    return;
  }
  SetHandleInformation(read_end, HANDLE_FLAG_INHERIT, 0);

  HANDLE nul = CreateFileW(L"NUL", GENERIC_READ,
                           FILE_SHARE_READ | FILE_SHARE_WRITE, &sa,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);

  STARTUPINFOW si{};
  si.cb = sizeof(si);
  si.dwFlags = STARTF_USESTDHANDLES;
  si.hStdInput = nul;
  si.hStdOutput = write_end;
  si.hStdError = write_end;

  PROCESS_INFORMATION pi{};
  BOOL created = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE,
                                CREATE_NO_WINDOW, nullptr, dir.c_str(), &si,
                                &pi);
  DWORD err = created ? 0 : GetLastError();
  CloseHandle(write_end);
  if (nul != INVALID_HANDLE_VALUE)
    CloseHandle(nul);
  if (!created) {
    CloseHandle(read_end);
    _status = L"Could not run espflash: " + format_error(err);
    return;
  }
  CloseHandle(pi.hThread);

  _running = true;
  _status = kStarting;
  _last_line.clear();
  {
    std::lock_guard lock(_shared->mutex);
    _shared->has_line = false;
    _shared->finished = false;
  }
  _worker = std::thread(&FirmwareInstaller::worker_main, _shared, read_end,
                        pi.hProcess);
  PostMessageW(_notify, _message, 0, 0);
}

bool FirmwareInstaller::on_notify() {
  bool has_line, finished, ok;
  std::wstring line;
  {
    std::lock_guard lock(_shared->mutex);
    has_line = _shared->has_line;
    finished = _shared->finished;
    ok = _shared->ok;
    line = std::move(_shared->line);
    _shared->has_line = false;
    _shared->finished = false;
    _shared->line.clear();
  }
  bool changed = false;
  if (has_line) {
    _last_line = line;
    if (_running && _status != line) {
      _status = line;
      changed = true;
    }
  }
  if (finished) {
    _running = false;
    _status = ok ? std::wstring(kInstalled) : L"Failed: " + _last_line;
    changed = true;
  }
  return changed;
}

} // namespace Normii
