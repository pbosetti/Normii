# Normii

A minimal menu bar companion for the **Norwii N95s Pro** presenter (2.4 GHz dongle,
USB `3243:0122`). It replaces the official *Norwii Presenter* app and does only this:

- **Slide navigation.** The clicker's keys reach macOS as usual.
- **Laser.** Hold the pointer button to show a laser dot that follows the clicker.
- **Magnifier.** Double-tap the pointer button to show a magnifier circle. Double-tap again to hide it.
- **Menu bar status.** The icon shows the dongle and clicker connection and the battery level.

Quit *Norwii Presenter* before running Normii, because both apps use the dongle.

## Button shortcuts

Any clicker button except the pointer can type a custom shortcut. This is meant for the two side buttons:

1. In the menubar panel, under **Button shortcuts**, click **Add…**.
2. Press the button on the clicker.
3. Type the shortcut it should send, for example `⌘⇧F5` or `B`.

While the button is held, Normii holds the shortcut, and the button's own keystroke is filtered out. Mappings are stored in the app's preferences. Remove one with its **−** button.

## Build

```sh
./build.sh
open build/Build/Products/Release/Normii.app
```

`build.sh` builds the app and the `NorwiiKit` tools (`normii-probe`, `normii-log`) in Release mode.

You can also open `Normii.xcodeproj` in Xcode and run it. The UI-free core lives in
the local package [`NorwiiKit/`](NorwiiKit/) (`swift test` there runs the tests).

For **Launch at login**, copy `Normii.app` to `/Applications` first.

## Permissions

| Permission | Why |
|---|---|
| Input Monitoring | Read the clicker's keyboard and mouse interfaces |
| Accessibility | Re-post the clicker's keys, after swallowing the ⌘A/⌘L that the firmware sends when you hold the pointer button |
| Screen Recording | Magnifier only |

Without Accessibility, Normii leaves the clicker's keyboard alone. Navigation still
works, but holding the pointer button also sends ⌘A/⌘L to the front app.

The project signs with "Sign to Run Locally" (ad-hoc). macOS ties the permissions above
to the signature, so **every rebuild needs them granted again**. To avoid that, add your
Apple ID in Xcode → Settings → Accounts and set the target's *Team* to your Personal Team
(`DEVELOPMENT_TEAM`). The app is then signed with a stable Apple Development certificate.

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
