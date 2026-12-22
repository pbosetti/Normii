# Normii

A minimal menu bar companion for the **Norwii N95s Pro** presenter (2.4 GHz dongle,
USB `3243:0122`). It replaces the official *Norwii Presenter* app and does only this:

- **Slide navigation.** The clicker's keys reach macOS as usual.
- **Laser.** Hold the pointer button to show a laser dot that follows the clicker.
- **Magnifier.** Double-tap the pointer button to show a magnifier circle. Double-tap again to hide it.
- **Menu bar status.** The icon shows the dongle and clicker connection and the battery level.

Normii also supports an Arduino Nesso N1 (ESP32-C6) as a second controller. See [Arduino Nesso N1](#arduino-nesso-n1). A [Windows version](#windows) works with the Nesso only.

Quit *Norwii Presenter* before running Normii, because both apps use the dongle.

## Button shortcuts

Any clicker button except the pointer can type a custom shortcut. This is meant for the two side buttons:

1. In the menubar panel, under **Button shortcuts**, click **Add…**.
2. Press the button on the clicker.
3. Type the shortcut it should send, for example `⌘⇧F5` or `B`.

While the button is held, Normii holds the shortcut, and the button's own keystroke is filtered out. Mappings are stored in the app's preferences. Remove one with its **−** button.

## Arduino Nesso N1

**Controls.**

- **Pointer mode** (portrait, yellow key on top):
  - hold the yellow key for the laser;
  - double-click it to switch between laser and magnifier;
  - swipe left/right on the screen for ←/→. These work even without Normii;
  - swipe up/down are two buttons you can map under [Button shortcuts](#button-shortcuts).
- **Mouse mode.** The left side key toggles it. The mode is landscape, with the yellow key on the left:
  - drag on the screen to move the cursor;
  - tap the left or right half for a left or right click;
  - the yellow key is the left button, so hold it while dragging to drag.
- **Standby.** On battery, the Nesso goes into deep sleep after a period without a key press or touch; press either key to wake it. While connected, the period is the **Standby** setting in the Normii panel (never, 5, 10, 20 or 45 minutes; 5 by default). The Nesso remembers it across sleeps. When not connected, it sleeps after 3 minutes. On USB power it never sleeps.
- **Flip screen.** The Normii panel's **Flip screen** toggle turns the Nesso's display 180° so that you point with the USB end instead of the yellow key's end. Pointing, roll-to-zoom and the swipes follow; mouse mode keeps its usual orientation. The Nesso remembers it across sleeps.
- The Nesso screen shows the mode (as an icon), the battery, the connection, the stand-by time that applies on battery and the connected computer's name. At start-up, and on each wake from deep sleep, it shows a splash screen with a QR code linking to this repository and the controls, one every 2 seconds, until the first key press or touch (which still acts) or for 60 seconds.
- To change the icons, replace `laser.png`, `magnifier.png` and `mouse.png` in `NessoFirmware/` and run `swift make_icons.swift` there. The splash comes from [`docs/Nesso N1 no help.vectorcraft`](docs/Nesso%20N1%20no%20help.vectorcraft): its top-level `h.*` groups are the help frames, in layer order, and the rest is the background. `python3 make_splash.py` exports them with `vectorcraft-cli` as `splash.png` and `help_1.png`, `help_2.png`, …, at 1 pixel per point; then `swift make_icons.swift` converts them too.

**Install the firmware.** Connect the Nesso with USB-C. In the Normii panel, switch the top toggle to **Nesso**, then use **Firmware → Install**. If it cannot connect to the Nesso, unplug the cable, plug it back in and try again. Releases carry the low-power firmware. A local `./build.sh` bundles a firmware only if `espflash` is installed (`cargo install espflash`, or a release binary from https://github.com/esp-rs/espflash), and builds it with the first of these it finds:

- **PlatformIO**, for the low-power firmware: `pip install platformio`, on Python 3.10 to 3.14. It builds [`NessoLowPower/`](NessoLowPower/): the same sketch on an Arduino core rebuilt with light sleep and Bluetooth sleep, which draws about 7 mA while connected and idle (see [`LOW_POWER_PLAN.md`](NessoFirmware/LOW_POWER_PLAN.md)). The first build downloads about 1.5 GB (9 GB on disk) and recompiles the core's ESP-IDF libraries, which takes a few minutes; later builds take well under a minute.
- **arduino-cli**, for the stock-core firmware: the esp32 core (`arduino-cli core install esp32:esp32`) and the libraries (`arduino-cli lib install M5Unified M5GFX NimBLE-Arduino`). It works the same, but draws about 44 mA while connected, so a charge lasts a few hours.

**Pair.** In System Settings → Bluetooth, connect to `Nesso-XXXX`. Then pick it in the Normii panel's device menu. macOS caches the device's HID layout. If a firmware update changes it, forget the device in Bluetooth settings and pair again.

**Pointing.** The Nesso's IMU has no compass, so pointing is relative, like the Norwii: the laser starts where the cursor is. Leave the Nesso still on a table for a second to recalibrate the gyro. The Speed slider applies to both controllers.

## Windows

A tray app for Windows 11 and Windows 10 version 2004 or later (x64) that works with the **Nesso N1 only**. It has the Mac app's Nesso features: laser, magnifier with roll-to-zoom, mouse mode, swipe shortcuts and the firmware installer. The [controls](#arduino-nesso-n1) are the same.

**Install.**

1. Download `Normii-vX.Y.Z-windows.zip` from the [releases](../../releases).
2. Unzip it anywhere, keeping the three files together: `Normii.exe`, `espflash.exe` and `nesso.bin`.
3. Run `Normii.exe`. The app is not signed, so SmartScreen warns on the first launch: click **More info**, then **Run anyway**.

There is no installer. To uninstall, quit Normii, turn off **Launch at login** first if you used it, and delete the folder. Settings are kept in `%APPDATA%\Normii\settings.json`.

**Pair.** In Settings → Bluetooth & devices → Add device → Bluetooth, pick `Nesso-XXXX`. The Nesso connects to one computer at a time, so disconnect it from the Mac first, or turn the Mac's Bluetooth off.

**The tray icon.** Windows 11 may hide a new icon under the **^** in the taskbar. Drag it onto the taskbar to keep it visible. The icon shows a dimmed link when no Nesso is connected, and the battery level when one is, as a glyph or as a percentage (*Show battery percentage*). The tooltip shows the device, mode and battery.

- Left click opens the panel: device, status, standby, flip screen, laser, magnifier, speed and screen settings, swipe shortcuts, firmware, *Launch at login* and *Quit*.
- Right click opens a menu with **Open** and **Quit**.

**Swipe shortcuts.** Under **Button shortcuts**, click **Set…** next to *Swipe up* or *Swipe down*, then press the key or combination it should send, with Ctrl, Alt, Shift or Win if you like. Any key can be recorded, Esc included. Click **Cancel** to stop without recording, and **Clear** to remove a shortcut.

**Install the firmware.** Connect the Nesso with USB-C and click **Install…** under *Firmware*. If it cannot connect to the Nesso, unplug the cable, plug it back in and try again. A full install also erases the Nesso's pairing. When it is done, remove the Nesso in Bluetooth & devices and pair it again.

**Limits.**

- The magnifier does not appear in screen sharing (Teams, Zoom…) or recordings: the audience sees the screen unmagnified. The laser does appear.
- The magnifier does not support rotated (portrait) monitors.
- Shortcuts cannot reach apps running as administrator. The laser and magnifier still draw over them.

**Build from source** (Visual Studio 2022 or later with the C++ workload, CMake and Ninja), in a Developer PowerShell:

```powershell
cd windows
cmake -B build -G Ninja
cmake --build build
ctest --test-dir build
build\Normii.exe
```

`nesso-probe.exe`, built alongside, prints every report the Nesso sends. To bundle the firmware, have `arduino-cli` (with the libraries above) and `espflash` on PATH when configuring (this builds the stock-core firmware; release zips carry the low-power one), or pass `-DESPFLASH=<path>\espflash.exe`. `nesso.bin` and `espflash.exe` then land next to `Normii.exe`.

## Build

```sh
./build.sh
open build/Products/Release/Normii.app
```

`build.sh` builds the app and the `NorwiiKit` tools (`normii-probe`, `normii-log`) in Release mode.

You can also open `Normii.xcodeproj` in Xcode and run it. The UI-free core lives in
the local package [`NorwiiKit/`](NorwiiKit/) (`swift test` there runs the tests).

For **Launch at login**, copy `Normii.app` to `/Applications` first.

### Releases

Pushing a tag like `v1.2.3` makes GitHub Actions build the app with the low-power Nesso firmware
(the Firmware workflow, which also runs on every push that changes the firmware),
package it as `Normii-v1.2.3.dmg` and attach it to a GitHub release. The same release gets
`Normii-v1.2.3-windows.zip`, built on a Windows runner with the same firmware image. The
tag sets the app version. CI signs with the same Apple Development certificate as local builds, so macOS
keeps Normii's permissions across releases. It is not notarized: the first launch of a
downloaded copy needs **Open Anyway** in System Settings → Privacy & Security.

**Versions.** The version is the latest `vX.Y.Z` git tag (0.0.1 without one), read by
[`version.py`](version.py): `build.sh` stamps it into the app, the PlatformIO and arduino-cli
builds into the firmware, and the Windows CMake build into `Normii.exe`. The panel shows the
app's version next to its name, and the Nesso shows its own, small, above the text rows.
When the connected Nesso's major or minor version differs from the app's, or its firmware is
too old to report one, the panel warns and offers **Install…**; a patch difference is fine.
The Nesso reports its version in a feature report, so a firmware without it needs the Nesso
paired again after the update (an install from the panel erases the pairing anyway).

CI reads the certificate from two repository secrets. To set them (again after renewing
the certificate, which expires yearly):

1. Check that the login keychain holds no identity besides **Apple Development: …**,
   because the export below takes all of them: `security find-identity`.
2. Export it with a random password, upload both, and delete the file. macOS asks you to
   allow the private-key export.

   ```sh
   pw=$(openssl rand -hex 24)
   security export -k ~/Library/Keychains/login.keychain-db -t identities -f pkcs12 \
     -P "$pw" -o cert.p12
   base64 -i cert.p12 | gh secret set SIGNING_CERT_P12
   printf %s "$pw" | gh secret set SIGNING_CERT_PASSWORD
   rm cert.p12
   ```

## Permissions

| Permission | Why |
|---|---|
| Input Monitoring | Read the clicker's keyboard and mouse interfaces |
| Accessibility | Re-post the clicker's keys, after swallowing the ⌘A/⌘L that the firmware sends when you hold the pointer button |
| Screen Recording | Magnifier only |

Without Accessibility, Normii leaves the clicker's keyboard alone. Navigation still
works, but holding the pointer button also sends ⌘A/⌘L to the front app.

The project signs with an Apple Development certificate (`DEVELOPMENT_TEAM` in the
project). macOS ties the permissions above to the signature, and this one stays the same
across rebuilds, so you grant them once. To build on another account, set the target's
*Team* to your own (add your Apple ID in Xcode → Settings → Accounts first). With ad-hoc
signing ("Sign to Run Locally") **every rebuild needs the permissions granted again**.

## How it works

See [docs/PROTOCOL.md](docs/PROTOCOL.md). The firmware streams gyro motion on the HID
mouse interface. A hold is announced by ⌘L on the keyboard interface; a double-tap
toggles a stream with no announcement. Normii takes the mouse interface exclusively, so
the system cursor doesn't move, and draws the effect itself.

To diagnose the dongle, run `swift run normii-probe` inside `NorwiiKit/`. It dumps every
report; `--script` guides you through a capture and `--replay FILE` runs a capture
through the classifier.

## Motion logger

`normii-log` prints the clicker's motion as CSV while the pointer button is held:

```sh
cd NorwiiKit && swift run normii-log > motion.csv
```

By default it prints one row per motion report (about 125 Hz). `-r`/`--rate HZ` sums the reports
over fixed periods instead; keep it at or below 60 Hz, because the timer is not in step with the
clicker and faster rates give rows with zero or double motion.

Each press starts with the header `t,dx,dy,x,y,wheel,pan`:

- `t` is the time in seconds since the press.
- `dx`/`dy` are the motion counts in the report (or sample period).
- `x`/`y` are the counts accumulated since the press.

A release prints an empty line. With `-t`/`--tidy`, each sample is written as one `time,variable,value` row per variable instead. The clicker fuses its sensors on board, so only relative motion is available at 125 Hz, with no raw gyro or accelerometer data. Quit Normii first, because it holds the mouse interface exclusively.

## License

Normii is released under the [MIT License](LICENSE). The downloads also contain third-party
software under its own licenses: see [THIRD_PARTY_LICENSES](THIRD_PARTY_LICENSES). Update that file
when you change the version of a bundled component.
