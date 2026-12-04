# Windows port: status

Progress against [PLAN.md](PLAN.md). Updated 2026-12-03.

## Done

| Milestone | State |
|---|---|
| 1. Core and tests | Done. `ctest` passes (63 checks). |
| 2. nesso-probe.exe | Done. **Owner-checked:** Raw Input delivers the vendor collection over BLE, so no hidapi fallback is needed. |
| 3. Tray, flyout and status | Done. **Owner-checked:** icon, tooltip, flyout, status rows, device picker, persisted settings, pointer warp on release; mouse mode works. |
| 4. Overlay | Built, **awaiting owner check**. Verified only through window geometry: the laser is 40×40 and centred, the lens 300×300 with a 348×348 ring window, and both hide after the 3 s Try preview. The display was in standby, so nothing has been seen on screen. |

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
2. **Milestone 5:**
   - `shortcuts.*`: `WH_KEYBOARD_LL` learning, `KeyCombo` with a `GetKeyNameTextW` label, and `SendInput` playback. Then:
     - enable the *Set…* buttons (disabled in `Panel::init_controls`);
     - implement `App::handle_swipe` (a stub now);
     - cancel learning when the flyout hides.
   - Owner check: shortcuts, launch at login, and firmware install. Installing needs `espflash` 4.7.0 on PATH so the firmware gets bundled. Then remove the Nesso in Bluetooth & devices and pair it again.
3. **Milestone 6:** `release.yml` (`dmg` uploads artifacts, a new `windows` job, a new `publish` job) and the README Windows section. Delegate as in the plan: Sonnet for `release.yml`, Haiku for the README.

## Notes

- **Toolchain on this PC:** VS 2022 Build Tools (MSVC 14.44), not VS 2026. `cl`, CMake and Ninja are on PATH in a normal shell. `arduino-cli` is installed, `espflash` is not, so the CMake `firmware` target is not written yet.
- **Tray overflow:** Windows 11 puts new tray icons in the overflow, where `Shell_NotifyIconGetRect` fails. The flyout then anchors at the click point, or at the corner of the work area when a second launch opens it.
- **Module map:**
  - `src/app.*`: wiring, device selection and the 5 s liveness check, pointer maths, autostart.
  - `src/nesso_input.*`: Raw Input.
  - `src/tray.*`: icon rendering and the menu.
  - `src/panel.*`: the flyout.
  - `src/overlay.*`: the laser, the lens, and the ring.
  - `src/firmware.*`: espflash.
