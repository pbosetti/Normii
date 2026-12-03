# Windows port: plan

Read [CONTEXT.md](CONTEXT.md) first.

To start a session on the Windows machine, prompt:

> Read docs/windows/CONTEXT.md and docs/windows/PLAN.md, then implement the plan milestone by milestone, stopping for my hardware check where the plan says so.

## Goal

A Windows version of Normii that:

- works with the **Nesso N1 only**;
- lives in the **notification area (tray)**;
- matches the macOS app's Nesso features;
- uses a **native Win32 flyout** for its panel;
- ships as a **portable zip** on the existing tag-triggered GitHub release;
- is tested on a physical Windows PC.

The firmware stays as it is.

## Feature parity

| macOS | Windows |
|---|---|
| Menu-bar icon: link glyph, battery glyph, % | A tray icon rendered at runtime. It shows a dimmed link glyph when off, and either a battery glyph or the % digits when on, following "Show battery percentage". The tooltip reads `Normii – Nesso-C1E6 – Laser – 80%`. |
| Device picker (First connected / devices / Remembered (off)) | The same, as a combo box |
| Status rows: Nesso, Mode (Laser/Magnifier/Mouse), Battery, Pointer x,y | The same, as static text and a progress bar (red at 15% or below) |
| Firmware **Install…** and its status line | The same, using `espflash.exe` and `nesso.bin` next to `Normii.exe`. The button is disabled with "Not bundled…" when either file is missing. |
| Laser: 5 colours, Size 8–40 pt, Try | The same, with owner-drawn swatches and a trackbar |
| Magnifier: Zoom 1.25–5×, Diameter 150–600 pt, Try | The same |
| Speed 0.3–3×, Screen (All screens / each) | The same |
| Button shortcuts for swipe up and down | Two fixed rows, **Swipe up** and **Swipe down**, each with *Set…* / *Cancel* and *Clear*. The Nesso has only these two mappable buttons. |
| Launch at login, Quit Normii | Launch at login uses the HKCU `Software\Microsoft\Windows\CurrentVersion\Run` value `Normii`. The path is rewritten at startup if the exe has moved. Quit is in the flyout and the right-click menu. |
| Roll-to-zoom, cursor warp on release, 3 s preview | The same |
| Permission warnings, Norwii rows, controller picker | Not applicable |

## Layout

```
windows/
  CMakeLists.txt      core + core_test everywhere; Normii.exe, nesso-probe.exe, firmware target if(WIN32)
  core/               portable C++20, no Windows headers (also builds and tests on macOS)
    nesso.h/.cpp      NessoReport::parse, NessoTracker      ← NessoMonitor.swift
    pointer.h/.cpp    step(): gain and y-down move; clamp(): to monitor rects  ← AppModel.swift
    settings.h/.cpp   Settings + JSON load/save (nlohmann/json, FetchContent)
  tests/core_test.cpp assert-based: ports NessoTests, plus clamp and the settings round-trip
  src/                Win32
    main.cpp          wWinMain, single-instance mutex, hidden owner window, message loop
    app.h/.cpp        App (≈ AppModel): tracker, position, show/hide/move, preview, mappings, autostart
    nesso_input.*     Raw Input for the vendor collection, device list, heartbeat timeout
    overlay.*         laser window; lens (Magnification API) + ring/shadow window
    tray.*            Shell_NotifyIcon, icon rendering, context menu, TaskbarCreated
    panel.*           flyout dialog: controls, positioning, show/hide
    shortcuts.*       KeyCombo, SendInput, WH_KEYBOARD_LL learning
    firmware.*        COM port lookup (SetupAPI), espflash.exe via CreateProcess and a pipe
    probe.cpp         nesso-probe.exe: console, prints every vendor report (shares nesso_input)
  normii.rc, resource.h, normii.manifest   dialog template, PerMonitorV2, common controls v6
```

### CMake

- `CMAKE_EXPORT_COMPILE_COMMANDS ON` and a static CRT (`CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"`), so the zip needs no VC++ redistributable.
- Compile flags: `/W4 /utf-8`.
- Link libraries: user32, gdi32, shell32, comctl32, magnification, hid, setupapi, dwmapi, shcore, advapi32.
- `NORMII_VERSION` (default `0.0.0`) goes into a VERSIONINFO resource.
- Add `windows/build/` to `.gitignore`.

**Firmware target**, mirroring `build.sh`:

- When `find_program` finds both `arduino-cli` and `espflash`, an `add_custom_command` runs:

  ```
  arduino-cli compile --fqbn esp32:esp32:arduino_nesso_n1 --export-binaries --output-dir <build>/nesso <repo>/NessoFirmware
  ```

  It then copies `NessoFirmware.ino.merged.bin` as `nesso.bin`, and the found `espflash.exe`, next to `Normii.exe`.
- The command `DEPENDS` on the sketch files: a `CONFIGURE_DEPENDS` glob of `*.ino`, `*.cpp` and `*.h`.
- An `add_custom_target(firmware ALL ...)` drives it.
- If either tool is missing, print `message(STATUS "Nesso firmware not bundled: …")` and build the app anyway.

## Mechanisms

All work happens on the UI thread, through window messages and timers. The one exception is the espflash output reader thread, which posts lines back to the UI thread.

- **Input (Raw Input, with no dependency):**
  - Register with `RegisterRawInputDevices({0xFF4E, 0x01, RIDEV_INPUTSINK|RIDEV_DEVNOTIFY, hwnd})`.
  - `WM_INPUT` delivers `RAWHID.bRawData`. Each report starts with the report ID and goes to `NessoReport::parse`.
  - Re-enumerate with `GetRawInputDeviceList` at startup and on every `WM_INPUT_DEVICE_CHANGE`.
  - The device ID is the device path. The name comes from `HidD_GetProductString`.
  - The device counts as connected while it sent a report within the last 5 s. A paired BLE device can stay listed while it is off. On timeout, call `tracker.reset()`.
  - **Fallback:** if Raw Input does not deliver this collection, read it with hidapi (FetchContent) on a thread instead.
- **Pointer** (same as `AppModel.handle`):
  - On press, start from `GetCursorPos`, clamped.
  - On each move, `gain = sensitivity * (1 + hypot(dx,dy)/12) * scale`, then `x += dx*gain` and `y += dy*gain`. This is y-down, where macOS uses `y -= dy*gain`.
  - Clamp to the chosen monitor. With "All screens", clamp to the nearest monitor.
  - On release, `SetCursorPos`.
  - The process is per-monitor V2, so all coordinates are physical pixels and `scale = GetDpiForMonitor/96` at the pointer. Sizes in pt are multiplied by `scale` too.
  - Screen IDs are `MONITORINFOEX.szDevice`. The labels are `Display N (W×H)`.
- **Laser:**
  - A `WS_POPUP` window with `WS_EX_LAYERED|TRANSPARENT|TOPMOST|TOOLWINDOW|NOACTIVATE`.
  - Its premultiplied ARGB bitmap is rebuilt only when the colour, size or scale changes. The gradient is the one in `OverlayController`: white at 0, colour at 0.22, colour at 45% at 0.42, transparent at 1. The size is `laserSize*2.5`.
  - It moves with `SetWindowPos(SWP_NOSIZE|SWP_NOACTIVATE)`. Re-assert `HWND_TOPMOST` on every show, so it stays above a full-screen slideshow.
- **Lens:**
  - Call `MagInitialize` at startup.
  - The host is a layered topmost click-through window with a `WC_MAGNIFIER` child, clipped to a circle with `SetWindowRgn(CreateEllipticRgn)`.
  - While the lens is shown, a 16 ms timer does, in order:
    1. `MagSetWindowTransform`: scale = zoom setting × roll scale.
    2. `MagSetWindowSource`: a square of side `diameter/zoom` centred on the pointer.
    3. Move the host window.
    4. `InvalidateRect`.
  - A second layered window above the host draws the 3 px white ring (90% opacity) and the soft shadow (black, 45%, 12 px blur, 4 px down). The ring also hides the aliased region edge.
  - `MagSetWindowFilterList(MW_FILTERMODE_EXCLUDE, {ring, laser})` keeps Normii's own windows out of the image.
- **Tray:**
  - `NOTIFYICON_VERSION_4`.
  - Left click (`NIN_SELECT`) toggles the flyout. Right click (`WM_CONTEXTMENU`) opens a menu with Open and Quit.
  - The icon is drawn on a 32-bit DIB at `SM_CXSMICON` for the current DPI. It uses Segoe Fluent Icons, or Segoe MDL2 Assets as a fallback, for the glyphs and digits. Draw white on black, take alpha from luminance, then tint black or white according to `SystemUsesLightTheme`.
  - Re-render on `WM_SETTINGCHANGE`, and re-add the icon on the `TaskbarCreated` message.
- **Flyout:**
  - A modeless dialog built from the `.rc` template. PerMonitorV2 rescales dialogs automatically.
  - `DWMWA_WINDOW_CORNER_PREFERENCE = DWMWCP_ROUND`.
  - Position it with `Shell_NotifyIconGetRect` and `CalculatePopupWindowPosition(TPM_WORKAREA)`.
  - On `WA_INACTIVE`, hide it and cancel learning.
  - It refreshes its status rows when the App reports a change. Light theme only.
- **Shortcuts:**
  - *Set…* installs `WH_KEYBOARD_LL`. The first non-modifier key-down becomes the shortcut, together with the Ctrl/Alt/Shift/Win state at that moment, and is swallowed.
  - Store `{vk, scan, extended, mods, label}`. The label comes from `GetKeyNameTextW`.
  - A swipe event presses the modifiers, then the key, with `SendInput`. The release sends them in reverse order. Set `KEYEVENTF_EXTENDEDKEY` when the key is extended.
- **Firmware:**
  - Use `SetupDiGetClassDevs(GUID_DEVINTERFACE_COMPORT)` and keep the devices whose hardware ID contains `VID_303A`. The port name is in their device registry key.
  - Exactly one must be present. Otherwise show the macOS messages ("Connect the Nesso with USB-C." / "Several …").
  - Run `espflash.exe write-bin --non-interactive --skip-update-check --port COMx 0x0 nesso.bin` with `CREATE_NO_WINDOW` and stdout/stderr on a pipe. Show the last line with ANSI codes stripped.
  - Use the success and failure texts from `FirmwareInstaller.swift`, with "Bluetooth & devices" in place of "Bluetooth settings".
- **Settings:**
  - Stored in `%APPDATA%\Normii\settings.json`.
  - Defaults are those in `Settings.swift`: red, 16 pt, 2×, 300 pt, speed 1.0, show % on, all screens, first Nesso.
  - Save on every change by writing a temp file and then renaming it over the old one.
- **Single instance:** a named mutex. A second launch asks the first instance to open its flyout, then exits.

## Milestones (each ends with a check)

1. **Core and tests.** `cmake -Bbuild -G Ninja && cmake --build build && ctest --test-dir build` passes.
2. **nesso-probe.exe.** Pair the Nesso, then run the probe. Hold the key, swipe, change mode and roll in lens mode: the reports should print and be decoded. **Hardware check by the owner.** This is the one risky assumption. If it fails, switch `nesso_input` to hidapi before going on.
3. **Tray, flyout and status.** The icon, the tooltip, the device picker, the status rows and the settings controls are persisted. **Owner check.**
4. **Overlay.** Laser and lens, roll zoom, warp on release, multi-monitor and the Screen picker, DPI, a full-screen slideshow, and Try. **Owner check.**
5. **Shortcuts, launch at login, firmware install.** **Owner check**, including install, then remove and re-pair.
6. **Release CI and README.**
   - `release.yml`:
     - The `dmg` job uploads the DMG and `Normii/Firmware/nesso.bin` as artifacts, and no longer publishes.
     - A new `windows` job (`windows-latest`, needs `dmg`):
       1. Use `ilammy/msvc-dev-cmd`.
       2. Configure with `-DNORMII_VERSION=${tag#v}`. The firmware target is skipped because there are no tools on the runner.
       3. Build and run ctest.
       4. Download the `nesso.bin` artifact and `espflash-x86_64-pc-windows-msvc.zip` (v4.7.0, via `gh release download --repo esp-rs/espflash`).
       5. Zip `Normii.exe`, `espflash.exe` and `nesso.bin` as `Normii-vX.Y.Z-windows.zip`.
     - A new `publish` job (needs both) runs the existing `gh release create` with both files.
   - README: add a Windows section covering download and unzip, SmartScreen "Run anyway", pairing, the tray, firmware, building from source and limits.

Delegation:
- milestone 1 and the `firmware.*` module go to **Sonnet** subagents, given the exact header or interface;
- the `release.yml` change goes to **Sonnet**;
- the README section goes to **Haiku**;
- Raw Input, overlay, tray, flyout, shortcuts and App wiring stay in the main session.

## Risks and limits

- **Raw Input and BLE vendor collections.** Raw Input might not deliver vendor collections from BLE HID devices. Milestone 2 checks this first; the fallback is hidapi.
- **One host at a time.** The Nesso connects to one host at a time. While testing on the PC, disconnect it on the Mac or turn the Mac's Bluetooth off.
- **Elevated apps.** `SendInput` can't reach elevated apps (UIPI). The overlay still draws over them.
- **SmartScreen.** The zip is unsigned, so SmartScreen warns on first launch.

Skipped:
- an exe icon;
- an installer;
- code signing;
- a dark-mode flyout;
- an ARM64 build, since x64 runs emulated;
- a push-triggered Windows CI, since development happens on Windows and the release job builds it.
