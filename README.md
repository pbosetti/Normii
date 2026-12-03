# Normii

A minimal menu bar companion for the **Norwii N95s Pro** presenter (2.4 GHz dongle,
USB `3243:0122`). It replaces the official *Norwii Presenter* app and does only this:

- **Slide navigation.** The clicker's keys reach macOS as usual.
- **Laser.** Hold the pointer button to show a laser dot that follows the clicker.
- **Magnifier.** Double-tap the pointer button to show a magnifier circle. Double-tap again to hide it.
- **Menu bar status.** The icon shows the dongle and clicker connection and the battery level.

Normii also supports an Arduino Nesso N1 (ESP32-C6) as a second controller. See [Arduino Nesso N1](#arduino-nesso-n1).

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
- The Nesso screen shows the mode (as an icon) and battery. To change the icons, replace `laser.png`, `magnifier.png` and `mouse.png` in `NessoFirmware/` and run `swift make_icons.swift` there.

**Install the firmware.** Connect the Nesso with USB-C. In the Normii panel, switch the top toggle to **Nesso**, then use **Firmware → Install**. The app bundles the firmware only if `arduino-cli` and `espflash` were available when you ran `./build.sh`. To build it, install:

- the esp32 core: `arduino-cli core install esp32:esp32`;
- the libraries M5Unified, M5GFX and NimBLE-Arduino: `arduino-cli lib install M5Unified M5GFX NimBLE-Arduino`;
- espflash: `cargo install espflash`, or a release binary from https://github.com/esp-rs/espflash.

**Pair.** In System Settings → Bluetooth, connect to `Nesso-XXXX`. Then pick it in the Normii panel's device menu. macOS caches the device's HID layout. If a firmware update changes it, forget the device in Bluetooth settings and pair again.

**Pointing.** The Nesso's IMU has no compass, so pointing is relative, like the Norwii: the laser starts where the cursor is. Leave the Nesso still on a table for a second to recalibrate the gyro. The Speed slider applies to both controllers.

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

Pushing a tag like `v1.2.3` makes GitHub Actions build the app with the Nesso firmware,
package it as `Normii-v1.2.3.dmg` and attach it to a GitHub release. The tag sets the app
version. CI signs with the same Apple Development certificate as local builds, so macOS
keeps Normii's permissions across releases. It is not notarized: the first launch of a
downloaded copy needs **Open Anyway** in System Settings → Privacy & Security.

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
