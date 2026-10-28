# Norwii N95s Pro dongle protocol (as observed)

These notes come from `hidutil`/`ioreg`, the arm64 disassembly of the official
*Norwii Presenter* 7.5 (`HidManager`), and captures made with `normii-probe`.
Raw captures are in [`captures/`](captures/). `script2.txt` is the cleanest one.

## USB / HID layout

The dongle is USB VID `0x3243`, PID `0x0122`, product "Norwii Wireless Presenter".
It exposes three HID interfaces with the same LocationID:

| Interface | Usage page / usage | Reports |
|---|---|---|
| Keyboard | `0x01` / `0x06` | No report ID: `[mods, k1…k6]` (7 bytes, *no* reserved byte) |
| Mouse | `0x01` / `0x02` | ID 1: `[01, buttons, X/Y 12-bit packed ×3, wheel, pan]`; ID 2: 24-bit consumer bitmap |
| Vendor | `0xFF00` / `0x01` | Input ID `0x03` (7 bytes), Output ID `0x81` (7 bytes) |

The 12-bit X/Y packing is: `dx = b2 | (b3 & 0x0F) << 8`, `dy = b3 >> 4 | b4 << 4`, both
sign-extended. Reports arrive at 125 Hz (every 8 ms).

## Vendor channel

### Dongle → host (input report 0x03)

| Bytes | Meaning |
|---|---|
| `03 41 00 01` | Clicker link heartbeat. It is spontaneous, every ~3.6 s, while the clicker is on and idle |
| `03 41 00 04` | Always follows `…01` by ~0.6 s (exact meaning unknown; treat it as a heartbeat) |
| `03 41 00 02` | Clicker went off or out of range |
| `03 41 00 08` | Clicker came back (followed by `…01`) |
| `03 21 06 xx` | **Battery level**, `xx` in percent. The original app stores it with `setTxElectricity:`. It is sent while the clicker is awake, about every 1–4 s during use |

No heartbeats arrive while the clicker streams motion. The motion reports
themselves show that it is alive.

### Host → dongle (output report 0x81)

All frames are 8 bytes: `81 4B <op> <sub> …`.

| Frame | Original selector | Effect observed |
|---|---|---|
| `81 4B 51 02 00…` | `queryBatteryLevel:` | No direct reply; harmless |
| `81 4B 51 04 00…` | `queryTransmitterStatus:` | No direct reply; harmless |
| `81 4B 52 03 mm 02 00 00` | `sendAppMouseEffect:` (`mm` ∈ 01/03/05/11) | No observable change |
| `81 4B 52 03 00 02 00 00` | `closeAppMouseEffect` | No observable change |

## Pointer button (firmware behaviour)

| Gesture (stream off) | What arrives |
|---|---|
| Single tap | Nothing |
| **Hold** | Keyboard `⌘A` (press+release), then `⌘L` (press+release), then a mouse motion stream while held (buttons = 0), then `⌘A` again on release, sometimes followed by one stray mouse report |
| **Double-tap** | A motion stream starts **without** keystrokes and keeps running (125 Hz, zeros when still) until the next double-tap |

While that toggled stream is on, a tap sends a 40 ms left-button pulse and a hold
sends the left button held (a drag).

Normii relies on this:

- A stream that starts within ~300 ms after `⌘L` is a **hold**, so it shows the laser. The trailing `⌘A` (or the stream stopping) ends it.
- A stream that starts with no `⌘L` is the **double-tap toggle**, so it shows the magnifier until the stream stops.
- `⌘A`/`⌘L` (exactly Left-GUI plus the key) are swallowed by Normii when it owns the keyboard interface. All other keys are re-posted to macOS.
