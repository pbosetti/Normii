#include "app.h"

#include <commctrl.h>

using namespace Normii;

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
  // One instance per session: a second launch opens the first one's flyout.
  HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Local\\Normii.SingleInstance");
  if (GetLastError() == ERROR_ALREADY_EXISTS) {
    if (HWND other = FindWindowW(owner_class, nullptr)) {
      DWORD pid = 0;
      GetWindowThreadProcessId(other, &pid);
      AllowSetForegroundWindow(pid);
      PostMessageW(other, WM_APP_OPEN, 0, 0);
    }
    if (mutex)
      CloseHandle(mutex);
    return 0;
  }

  INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_BAR_CLASSES | ICC_PROGRESS_CLASS |
                                            ICC_STANDARD_CLASSES};
  InitCommonControlsEx(&icc);

  int result = 1;
  {
    App app(instance);
    if (app.start()) {
      MSG msg;
      while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        HWND panel = app.panel_window();
        if (panel && IsDialogMessageW(panel, &msg))
          continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
      }
      result = static_cast<int>(msg.wParam);
    }
  }
  if (mutex) {
    ReleaseMutex(mutex);
    CloseHandle(mutex);
  }
  return result;
}
