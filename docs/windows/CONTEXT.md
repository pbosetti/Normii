# Windows port: context

Background for whoever implements [PLAN.md](PLAN.md) on a Windows machine. This file covers what the repository does not make obvious. For details, read the referenced files.

## What exists

Normii is a macOS menu-bar app for presenting with a remote. It draws a laser dot or a magnifier lens that follows the remote's motion. It supports two remotes:

- **Norwii N95s Pro**: a 2.4 GHz dongle. It is **not** part of the Windows port.
- **Arduino Nesso N1** (ESP32-C6): runs our firmware in `NessoFirmware/` and connects as a Bluetooth LE HID device (HOGP). The Windows port supports **only** this remote.

| Path | What it is |
|---|---|
| `NessoFirmware/` | arduino-cli sketch (`hid.cpp` report map, `motion*` IMU, `ui.cpp` screen, `NessoFirmware.ino` mode state machine) |
| `NorwiiKit/Sources/NorwiiKit/NessoMonitor.swift` | `NessoReport` (parser) and `NessoTracker` (report → press/move/zoom/release/swipe). **Port these to C++.** |
| `NorwiiKit/Tests/NorwiiKitTests/NorwiiKitTests.swift` | `NessoTests` suite (line ~200). **Port these tests.** |
| `Normii/AppModel.swift` | Pointer gain, clamping to screens, show/hide, 3 s preview, cursor warp on release, shortcut learning |
| `Normii/OverlayController.swift` | Laser gradient stops; lens ring, shadow and zoom maths |
| `Normii/StatusPanel.swift` | Every panel control, with its ranges, formats and texts |
| `Normii/Settings.swift` | Setting names and defaults |
| `Normii/FirmwareInstaller.swift` | espflash arguments and status messages |
| `Normii/MenuBarIcon.swift` | Battery glyph thresholds (13/38/63/88 %) |
| `build.sh`, `.github/workflows/release.yml` | macOS build and tag-triggered release |

## Nesso firmware facts (fixed, firmware stays unchanged)

- **Name and IDs.** The device advertises as `Nesso-XXXX` (the last two MAC bytes). PnP ID is VID `0x303A`, PID `0x4E01`. Pairing is Just Works with bonding. The firmware advertises again after a disconnect. It connects to one host at a time: whichever bonded host is in range and reconnects first gets it.
- **Report map**, defined in `NessoFirmware/hid.cpp`:
  - ID 1 is the keyboard. Left and right swipes send ← and →, so they work without the app.
  - ID 2 is the mouse (int8). Mouse mode moves the real cursor, so it also works without the app.
  - ID 3 is the vendor report, on usage page **0xFF4E**, usage 0x01. The app reads only this one.
- **Vendor report 3**, 8 data bytes after the ID: `[03, mode, flags, dx i16 LE, dy i16 LE, battery, event]`.
  - `mode`: 0 laser, 1 lens, 2 mouse.
  - `flags`: bit 0 means pressed. Bits 1–7 hold a signed zoom step from −63 to 63, decoded as `(int8_t)flags >> 1`. The lens zoom is multiplied by `2^(step/63)`, which gives 0.5× to 2× from roll. The firmware sends it only while the key is held in lens mode, and sends 0 otherwise.
  - `battery`: 0–100. Values above 100 mean unknown.
  - `event`: 1 is swipe up, 2 is swipe down. These swipes do nothing unless mapped to shortcuts in the app.
  - Timing: the report is sent every 10 ms while pressed, on any change, and as a **heartbeat every 2 s**.
- **Tracker semantics** (`NessoTracker`):
  - A mode change ends a press, and emits a mode update unless the new mode is mouse.
  - `pressed` is ignored in mouse mode.
  - The zoom is emitted only while pressed in lens mode, and only when it changes. The release resets it.
  - A swipe becomes a button press immediately followed by a release.
- **Flashing.** The app flashes a merged image (bootloader, partition table, OTA data and app in one file) at `0x0`. Releases carry the low-power build's `firmware.factory.bin` from `NessoLowPower/` (PlatformIO, about 1 MB); the stock arduino-cli build makes `NessoFirmware.ino.merged.bin` (16 MB, mostly 0xFF). The command:

  ```
  espflash write-bin --non-interactive --skip-update-check --port <port> 0x0 nesso.bin
  ```

  This **wipes the Bluetooth bonds**, so the host must remove the device and pair again. On USB the ESP32-C6 appears as a USB Serial/JTAG CDC port (VID `303A`), which Windows 10 and later drive without an extra driver.
- **HID descriptor cache.** Hosts cache the HID descriptor. If the report map ever changes, remove the device in Bluetooth settings and pair again.

## Verified so far (on macOS, real hardware)

- Verified: the vendor reports reach the host, the keys and mode switching work, the IMU axes and pointing work, mouse mode works, and swipes work.
- Not yet confirmed by the user at the time of writing:
  - roll-to-zoom;
  - the mode icons on the Nesso screen;
  - landscape orientation.

  If one of these fails on Windows, check whether it also fails on macOS before blaming the Windows code.

## Toolchain on Windows

- **Required:** Visual Studio 2026 (version 18) with the *Desktop development with C++* workload. It provides MSVC, the Windows SDK, CMake and Ninja. Build from the *Developer PowerShell for VS*. You also need git, and gh for releases.
- **Optional**, so that the CMake `firmware` target builds and bundles the firmware (the stock-core build, without light sleep; release zips carry CI's low-power image instead):
  - arduino-cli, then:

    ```
    arduino-cli core install esp32:esp32@3.3.12
    arduino-cli lib install M5Unified@0.3.1 M5GFX@0.3.1 NimBLE-Arduino@2.6.0
    ```

    The esp32 core is in the default index, so no additional board URL is needed.
  - espflash 4.7.0 on PATH: `espflash-x86_64-pc-windows-msvc.zip` from the esp-rs/espflash GitHub release `v4.7.0`.

## Owner's conventions

- **Language and build.** C++20 with MSVC. CMake with Ninja, build directory `build` under the CMake project root (`cmake -Bbuild`, `cmake --build build`). Add dependencies with FetchContent. Avoid Boost.
- **Libraries.** Use nlohmann/json for JSON; for anything else, use the platform.
- **Formatting.** LLVM style with 2-space indentation.
- **Naming.**
  - Classes and namespaces: CamelCase.
  - Functions, methods and variables: snake_case.
  - Private members start with an underscore and are declared at the end of the class.
- **Navigation.** Export `compile_commands.json` so clangd works.
- **Delegation.** Hand well-scoped, self-contained subtasks to cheaper models (Sonnet or Haiku subagents). Keep the Win32 integration in the main session.
- **Commits.** Commit or push only when the owner asks.
