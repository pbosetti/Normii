# Windows port: status

Progress against [PLAN.md](PLAN.md). Updated 2026-12-04.

## Done

| Milestone | State |
|---|---|
| 1. Core and tests | Done. `ctest` passes (63 checks). |
| 2. nesso-probe.exe | Done. **Owner-checked:** Raw Input delivers the vendor collection over BLE, so no hidapi fallback is needed. |
| 3. Tray, flyout and status | Done. **Owner-checked:** icon, tooltip, flyout, status rows, device picker, persisted settings, pointer warp on release; mouse mode works. |
| 4. Overlay | Built, **awaiting owner check**. Verified only through window geometry: the laser is 40×40 and centred, the lens 300×300 with a 348×348 ring window, and both hide after the 3 s Try preview. The display was in standby, so nothing has been seen on screen. |

| 5. Shortcuts, launch at login, firmware install | Built, **awaiting owner check**. `src/shortcuts.*`: *Set…* installs a `WH_KEYBOARD_LL` hook that takes the next non-modifier key with the Ctrl/Alt/Shift/Win state and swallows it (any key, Esc included); *Set…* reads *Cancel* while learning; hiding the flyout cancels. A swipe presses the shortcut on down and releases it on up (`SendInput`); held shortcuts are released on device change and quit. The CMake `firmware` target is written; it needs `espflash` on PATH or `-DESPFLASH=<path>`. |

Also done ahead of schedule:
- `firmware.*` is implemented. Not exercised: the espflash run, the pipe and the finished path, because no Nesso was on USB.
- The *Install…* button, launch at login (the HKCU Run value, rewritten when the exe moves) and the swipe *Clear* buttons are wired.

## Next steps

1. **Owner check of milestone 4**, using the checklist below. Fix what fails. The likely trouble spots are in the lens:
   - Magnifier edge artefacts, or the lens showing itself recursively. If the `MagSetWindowFilterList` exclusion does not work, try removing the host from the list or switching to `MagSetWindowFilterList` on the ring only.
   - Lag between the lens image and the pointer.
   - Behaviour at screen edges, where the source rect leaves the desktop and the edge shows black.
   - Mixed-DPI monitors.

   Checklist:
   - The laser follows the pointer smoothly, and the cursor lands where the key was released.
   - Colour and size changes apply, including live during *Try*.
   - The lens content tracks the pointer, the ring and shadow look right, and there is no recursion.
   - Rolling while held zooms from 0.5× to 2×, and the zoom resets on the next hold.
   - *Screen* and *Speed* work, including multi-monitor clamping and mixed DPI.
   - A full-screen slideshow stays under the overlay, and swipes still change slides.
2. **Owner check of milestone 5:** shortcuts are **owner-checked** (including Esc as a shortcut). Still to check: launch at login, and firmware install (bundled and ready, deferred by the owner). Installing needs `espflash` 4.7.0 (`espflash-x86_64-pc-windows-msvc.zip` from esp-rs/espflash releases) on PATH or passed as `-DESPFLASH=`, then a reconfigure so `nesso.bin` and `espflash.exe` land next to `Normii.exe`. After installing, remove the Nesso in Bluetooth & devices and pair it again.
3. **Milestone 6:**
   - `release.yml` is done but not yet run on GitHub:
     - `dmg` now uploads the DMG and `nesso.bin` as artifacts;
     - `windows` builds and tests on `windows-latest` with `-DNORMII_VERSION`, then zips `Normii/{Normii.exe, espflash.exe 4.7.0, nesso.bin}` as `Normii-vX.Y.Z-windows.zip`;
     - `publish` creates the release with both files.
     The `windows` job's steps were run locally.
     The actions are checkout v7, upload-artifact v7 and download-artifact v8. MSVC comes from `Enter-VsDevShell` rather than `ilammy/msvc-dev-cmd`, which is unmaintained since January 2024 and still on Node 20.
   - Still to do: the README Windows section.

## Notes

- **Lens: Desktop Duplication, not the Magnification API.**
  - The magnifier took about 35 ms per render on this PC, and any zoom change made it flash.
  - The lens is now one layered window. `src/capture.*` copies just the source square from a DXGI Desktop Duplication frame, which takes about 0.1 ms. The overlay scales it bilinearly and adds the circle mask, ring and shadow on the CPU, about 1 ms per frame.
  - It is rendered only on a 10 ms timer, never per report, so nothing queues up.
  - The duplication is released 30 s after the lens hides.
  - **Limit:** the lens window has `WDA_EXCLUDEFROMCAPTURE` so it doesn't capture itself. As a result it doesn't appear in screen sharing or recordings, while the laser does.
  - Rotated monitors are not handled: the duplicated frame is in the panel's native orientation.

- **Toolchain on this PC:** VS 2022 Build Tools (MSVC 14.44), not VS 2026. `cl`, CMake and Ninja are on PATH in a normal shell. `arduino-cli` is installed. espflash 4.7.0 is in `windows/build/tools` (gitignored), and CMake is configured with `-DESPFLASH=` pointing at it, so the build bundles `nesso.bin` and `espflash.exe` next to `Normii.exe`. Wiping `build/` means redoing both.
- **Tray overflow:** Windows 11 puts new tray icons in the overflow, where `Shell_NotifyIconGetRect` fails. The flyout then anchors at the click point, or at the corner of the work area when a second launch opens it.
- **Module map:**
  - `src/app.*`: wiring, device selection and the 5 s liveness check, pointer maths, autostart.
  - `src/nesso_input.*`: Raw Input.
  - `src/tray.*`: icon rendering and the menu.
  - `src/panel.*`: the flyout.
  - `src/overlay.*`: the laser, the lens, and the ring.
  - `src/firmware.*`: espflash.
  - `src/shortcuts.*`: learning and playback of the swipe shortcuts.
