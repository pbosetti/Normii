# Low-power firmware build

Status: **done** (2026-12-07). [`NessoLowPower/`](../NessoLowPower/) builds it, and releases ship it. While connected and idle, the Nesso now draws about **7 mA**, down from 44 mA. This file keeps the measurements and what the build involves.

## Problem

While connected and idle, the Nesso draws about **44 mA**, so the 250 mAh battery lasts about 5 to 6 hours. Most of that draw is the Bluetooth radio, which never sleeps. The stock Arduino core cannot fix this from firmware alone.

The firmware already does what it can with the stock core:
- CPU at 80 MHz.
- Backlight off and panel asleep 3 s after the last input.
- Grove power off.
- IR LED and buzzer pins driven low.
- LoRa chip held in reset.
- IMU (BMI270) suspended unless the yellow key is held in Laser or Lens mode.
- Loop at 50 Hz instead of 200 Hz while nothing is held or touched.
- Bluetooth slave latency of 22 requested from the Mac.
- Deep sleep after a period without input, on battery only. The touch is put in hibernate first, so only the two keys wake it.

## Measurements

Measured on 2026-12-04 with the probe in the appendix. Conditions:
- On battery, display off.
- Connected to macOS at a 15 ms interval with latency 22.
- Each figure is the mean of 15 one-second readings of the BQ27220 `Current()` register, after 10 s of settling.

| Stage (cumulative) | mA | Delta |
|---|---|---|
| Normal firmware loop (200 Hz I2C polling), BLE connected | -44 | |
| Idle (`delay(50)`, heartbeat every 2 s), BLE connected | -43 | 1 for polling |
| + touch (FT6336U) in hibernate | -42 | 1 |
| + LoRa (SX1262) held in reset | -41 | 1 (now in the firmware) |
| BLE disconnected, not advertising, controller still on | -41 | **0** |
| `NimBLEDevice::deinit`: controller off, 80 MHz | -19 | **22 for the controller** |
| Same, 160 MHz | -22 | |
| Same, 40 MHz | -14 | |

The probe also called `M5.Imu.sleep()` at the touch stage, but that is a no-op: M5Unified's BMI270 driver has no sleep, so the 1 mA is the touch alone. The firmware now suspends the IMU itself (`PWR_CTRL` 0x7D = 0, then `PWR_CONF` 0x7C = 1); that saving was not measured.

**Deep sleep** (2026-12-05, after the changes above): over 16 h asleep, the gauge's remaining capacity (0x10) fell by 2 mAh, from 2867 to 2865 mAh. That is about 0.1 mA, near the gauge's 1 mAh resolution. Before, the touch and the IMU kept running through deep sleep.

What the table shows:
- **The radio costs 22 mA just by being enabled.** The link itself costs nothing measurable.
- **The chip idles at about 15 mA at 80 MHz.** The CPU never sleeps, it only waits.
- **The rest of the board draws about 3 mA.**

The stock core (`esp32c6-libs` 3.3.12, built on ESP-IDF v5.5.5) has radio sleep and light sleep compiled out:

```
# CONFIG_PM_ENABLE is not set
# CONFIG_BT_LE_SLEEP_ENABLE is not set
CONFIG_BT_LE_LP_CLK_SRC_MAIN_XTAL=y
CONFIG_RTC_CLK_SRC_INT_RC=y
```

`CONFIG_FREERTOS_USE_TICKLESS_IDLE` is not in the file at all, because it depends on `CONFIG_PM_ENABLE`. None of these can be changed at runtime: `esp_pm_configure()` returns `ESP_ERR_NOT_SUPPORTED`.

**Expected result** with radio sleep and light sleep enabled: 3 to 6 mA while connected and idle, so 2 days or more.

**Measured result** (2026-12-07, low-power build). Conditions: on battery, display off, no input, connected to macOS at a 15 ms interval with latency 22. Each figure is the mean of 60 one-second `Current()` readings, taken after 20 s of settling.

| Idle loop | mA | Time in light sleep |
|---|---|---|
| As shipped: keys and touch polled every 20 ms | -7 | 93% |
| Polled once a second | -5 | 98% |

- **About 35 hours** idle while connected on a charge, against 5 to 6 before.
- **No lock held the chip awake.** It light-slept about 52 times a second, staying awake about 1.3 ms each time. Bluetooth held its lock 2% of the time.
- **The 20 ms poll costs about 2 mA.** Waking on SYS_IRQ instead (see the idle loop under Firmware changes) was not done. On battery the Nesso goes into deep sleep after the standby time anyway, so over an hour of use it would save about 2 mAh of the battery's 250.

## Measuring pitfalls

- Read `Current()` (register 0x0C, the last 1 s conversion), not `AverageCurrent()` (0x14). The average lags by tens of seconds:
  - Just after unplugging USB it once showed -13 mA while settling from the charging current, which looked like a fix but wasn't.
  - The firmware's on-screen figure used it too, and read -24 mA after a round of testing, against the 7 mA above. The screen now shows `Current()`, read only 10 s or more after the last input.
- The gauge only measures on battery, so the serial port is unavailable during a run. The probe keeps its results in `RTC_NOINIT` memory, shows them on screen, and prints them over serial once USB is back.
- To see what keeps the chip awake, add `CONFIG_PM_PROFILING=y` and `CONFIG_PM_LIGHT_SLEEP_CALLBACKS=y` to `custom_sdkconfig`. With them:
  - `esp_pm_dump_locks()` reports the time spent in each power mode and how long each lock was held;
  - the exit callback of `esp_pm_light_sleep_register_cbs()` receives the time actually slept.

## Who pays the build cost

End users do not compile anything. The macOS app (and later the Windows zip) bundles `nesso.bin`, and release CI builds it. The custom core is therefore a cost for CI and for contributors who change the firmware. To keep that cost off contributors:

- **The source stays compatible with the stock core.** The arduino-cli build (`build.sh`, the README steps, the Windows CMake `firmware` target in `docs/windows/PLAN.md`) keeps working unchanged. It just runs without light sleep: when `esp_pm_configure()` fails, the firmware logs it and carries on with today's behaviour.
- **Release CI builds the low-power variant,** and that is what ships in the app.

## Getting a core with sleep enabled

**pioarduino with `custom_sdkconfig`** (the PlatformIO fork of the ESP32 platform), in [`NessoLowPower/platformio.ini`](../NessoLowPower/platformio.ini). It builds `../NessoFirmware` unchanged. On the first build it rebuilds the core's ESP-IDF libraries with the options below ("hybrid compile"). It writes them into the shared `framework-arduinoespressif32-libs` package and stamps the generated `sdkconfig.defaults` with a hash of the options. Later builds skip that step while the hash matches.

What it took:
- **Platform 55.03.313** (Arduino core 3.3.13, ESP-IDF 5.5.6), one patch release ahead of the arduino-cli build. The 3.3.12 release (55.03.312) no longer builds: its hybrid compile installs PyPI's `pioarduino` 6.2.0.post1, which its own `>=6.2.0` requirement rejects as a pre-release.
- **The board** `arduino_nesso_n1` is in the platform. The partition table (`app3M_fat9M_16MB`, as in arduino-cli) must be given by path, because the ESP-IDF stage only looks in ESP-IDF and the project folder.
- **Python 3.10 to 3.14**: the platform rejects 3.15.
- **Shared libraries.** The rebuilt libraries go into a package shared by every PlatformIO project on the machine. pioarduino only checks the hash in the project's own `sdkconfig.defaults`, not what the package holds. So after building another project with other options (a diagnostic build, say), delete `NessoLowPower/sdkconfig.defaults` to force a rebuild.
- **Build times** (measured locally): a first build is about 3½ minutes, downloads included (about 1.5 GB, 9 GB on disk). Rebuilding the libraries alone takes about 2½ minutes. With the libraries current, a build takes under 2 minutes from an empty PlatformIO folder and about 15 s otherwise.

Fallbacks, not needed: esp32-arduino-lib-builder (needs a full ESP-IDF install), or an ESP-IDF project with Arduino as a component (the most migration work).

Options set:

```
CONFIG_PM_ENABLE=y
CONFIG_FREERTOS_USE_TICKLESS_IDLE=y
CONFIG_BT_LE_SLEEP_ENABLE=y
CONFIG_ESP_PHY_MAC_BB_PD=y
```

`ESP_PHY_MAC_BB_PD` powers down the radio's MAC and baseband between events; without it the C6 Bluetooth controller refuses to build with sleep (`#error "CONFIG_MAC_BB_PD required for BLE light sleep"`).

To write an option as off, use the quoted form `'# CONFIG_X is not set'`: ESP-IDF ignores `CONFIG_X=n`, and pioarduino strips the quotes.

What the defaults gave:
- **`PM_SLP_IRAM_OPT`, `PM_RTOS_IDLE_OPT`** (faster sleep entry and exit) and **`PM_POWER_DOWN_CPU_IN_LIGHT_SLEEP`** are on.
- **`USJ_NO_AUTO_LS_ON_CONNECTION`** is off, so the firmware itself skips light sleep while `usb_powered()`.
- **The Bluetooth sleep clock** stays `BT_LE_LP_CLK_SRC_MAIN_XTAL`: the 40 MHz crystal keeps running in light sleep. That is reliable but costs some current. The internal RC option was not tried.
- **`PM_SLP_DISABLE_GPIO`** is on: `ESP_SLEEP_GPIO_RESET_WORKAROUND` (on by default on the C6, against a reset when an ESD pulse hits an input pin) selects it with tickless idle. It floats every pin in light sleep. The firmware exempts the pins that must keep their level with `gpio_sleep_sel_dis()`: the IR LED and buzzer drivers, and the display's SPI lines.

## Firmware changes

The same source builds on both cores. On the stock core it behaves as before and prints `pm: light sleep off (stock core)` at boot.

1. **Power management at start.**
   - `esp_pm_configure({max 80, min 80, light_sleep_enable = true})`. The stock core refuses it, and the firmware falls back to `setCpuFrequencyMhz(80)`.
   - min = max: LovyanGFX (M5GFX's SPI, M5Unified's I2C) programs bus timing from the APB clock and takes no PM locks, so changing the frequency at runtime could break transfers. Try min 40 later.
2. **Idle loop.** While nothing is held or touched, the IMU is suspended and the loop polls every 20 ms (`kIdleLoopMs`). The chip light-sleeps through that delay. The 50 wakes a second cost about 2 mA (see the measured result). To save that:
   - Wait on SYS_IRQ (GPIO3, which carries the expander and touch interrupts) with a 2 s timeout for the heartbeat: `gpio_wakeup_enable(GPIO3, GPIO_INTR_LOW_LEVEL)` plus `esp_sleep_enable_gpio_wakeup()`.
   - Return to the fast loop on any key or touch.
3. **Driver safety.** An `ESP_PM_NO_LIGHT_SLEEP` lock is held all the time, except during the idle loop's delay, so light sleep never splits an I2C or SPI transfer and the LGFX code needed no audit. On USB the lock stays held: light sleep would drop the serial port. `usb_powered()` counts a failed expander read as USB, so a bad read cannot start a nap, or deep sleep, while plugged in.
4. **Pins.** The IR LED, buzzer and display SPI pins are exempted from the light-sleep isolation (see above).
5. **Deep sleep** clears every wake-up source before arming the keys. Automatic light sleep arms a timer wake-up before each nap and leaves it armed. Without the clearing, deep sleep ended a few milliseconds later: the Nesso rebooted and reconnected at each standby instead of sleeping.

## Steps

1. **Measurement:** done. The threshold was 10 mA idle while connected; the build draws 7 mA, so **go**. To check again: on battery and connected, 10 s or more after the last input, the screen's bottom figure (in mA) is the gauge's `Current()`.
2. **Firmware changes** above: done.
3. **CI:** done.
   - `.github/workflows/firmware.yml` builds `NessoLowPower/` on every push that touches the firmware, and for `release.yml`, which bundles its `firmware.factory.bin` as `nesso.bin` in the DMG and the Windows zip. It caches the rebuilt libraries and `NessoLowPower/sdkconfig.defaults`, keyed on `platformio.ini`. Toolchains are prebuilt downloads; nothing builds a compiler.
   - `build.sh` uses PlatformIO if present, otherwise arduino-cli (and says so).
4. **Docs:** done (README firmware section, `docs/windows/CONTEXT.md`).
5. **Hardware checks:**
   - Idle current while connected: 7 mA (step 1).
   - Pointer, lens, roll-to-zoom, mouse mode and swipes on battery: fine (2026-12-06).
   - Flashing and the serial console while on USB: fine after battery runs, after nine replugs, and after a key wake from deep sleep followed by 3 idle minutes on USB.
     - The link got stuck twice, on 2026-12-06 and 2026-12-07, each time at the first flash after a battery session in which the deep-sleep bug (Firmware changes, item 5) had rebooted the Nesso.
     - The Mac still listed the port, but the Nesso's USB controller took no data and no reset. The firmware and Bluetooth kept running.
     - Unplugging and replugging USB cleared it. Not seen since the deep-sleep fix.
   - To do: latency of the first press after a long idle period (light-sleep wake plus the poll).
   - Deep sleep at the standby time, and reconnect after a key wakes it: fine (2026-12-07, after the fix in Firmware changes, item 5). It reconnected 0.9 s after waking.

## Appendix: power probe

To use it:
1. Copy `NessoFirmware/` to a scratch folder named `PowerProbe/`.
2. Rename `NessoFirmware.ino` to `PowerProbe.ino`.
3. Rename its `setup`/`loop` to `app_setup`/`app_loop`:
   ```
   sed -i '' -e 's/^void setup() {/void app_setup() {/' -e 's/^void loop() {/void app_loop() {/' PowerProbe.ino
   ```
4. Append the code below to `PowerProbe.ino`.
5. Compile, then flash the app partition with `espflash write-bin … 0x10000 …`. This keeps the Bluetooth bonds.

To run it:
1. Connect the Nesso to the host.
2. Unplug USB and leave it untouched for about 3½ minutes.
3. Read the table on screen.

The probe ends with Bluetooth off, so flash the normal firmware afterwards.

```cpp
// ---- power probe (throwaway): steps through configurations on battery, reads the gauge ----
#include <NimBLEDevice.h>
#include <esp_attr.h>
#include <esp_system.h>

namespace Probe {

constexpr uint32_t kSettleMs = 10000, kSampleMs = 15000;
const char *g_names[] = {
    "app loop, BLE",       "idle, BLE",           "+ touch off",      "+ LoRa reset",
    "BLE no link, no adv", "BLE deinit, 80 MHz",  "160 MHz",          "40 MHz",
};
constexpr int kStages = sizeof g_names / sizeof g_names[0];
constexpr uint32_t kBuild = (__TIME__[0] << 24) ^ (__TIME__[1] << 16) ^ (__TIME__[3] << 8) ^
                            (__TIME__[4] << 4) ^ __TIME__[6] ^ (__TIME__[7] << 12);

// Survives a panic or watchdog reset, so a crash mid-run keeps the finished stages.
struct Saved {
  uint32_t build;
  int stage;           // stage in progress, -1 none
  int crashed_stage;   // stage a reset interrupted, -1 none
  int reset_reason;
  bool done;
  uint32_t cpu0;
  int ma[kStages], mn[kStages], mx[kStages];
};
RTC_NOINIT_ATTR Saved g;

int gauge_current() {  // BQ27220 Current(): the last 1 s conversion, <0 discharging
  uint8_t b[2];
  return M5.In_I2C.readRegister(0x55, 0x0C, b, 2, 100000) ? int16_t(b[0] | b[1] << 8) : 9999;
}

void idle_ble() {
  static uint32_t last = 0;
  if (millis() - last >= 2000) {
    last = millis();
    Hid::send_state(0, false, 0, 0, 0, 0);  // the app's heartbeat
  }
  delay(50);
}

void idle() { delay(50); }

void run(int i, void (*work)()) {
  g.stage = i;
  uint32_t t0 = millis(), next = t0 + kSettleMs;
  long sum = 0;
  int n = 0, lo = 9999, hi = -9999;
  while (millis() - t0 < kSettleMs + kSampleMs) {
    work();
    if (int32_t(millis() - next) >= 0) {
      next += 1000;
      int c = gauge_current();
      if (c == 9999) continue;
      sum += c;
      ++n;
      lo = min(lo, c);
      hi = max(hi, c);
    }
  }
  g.ma[i] = n ? sum / n : 9999;
  g.mn[i] = lo;
  g.mx[i] = hi;
  g.stage = -1;
}

void print_table(Print &p) {
  p.printf("probe: cpu at start %lu MHz\n", (unsigned long)g.cpu0);
  if (g.crashed_stage >= 0)
    p.printf("RESET in stage %d (%s), reason %d\n", g.crashed_stage, g_names[g.crashed_stage],
             g.reset_reason);
  for (int i = 0; i < kStages; ++i)
    p.printf("%-20s %4d (%d..%d)\n", g_names[i], g.ma[i], g.mn[i], g.mx[i]);
}

void show_table() {
  M5.Display.wakeup();
  delay(5);
  M5.Display.setRotation(3);
  M5.Display.fillScreen(TFT_BLACK);
  M5.Display.setTextColor(TFT_WHITE, TFT_BLACK);
  M5.Display.setTextSize(1);
  M5.Display.setCursor(0, 4);
  print_table(M5.Display);
  M5.Display.setBrightness(128);
}

void measure() {
  Ui::activity(millis());  // the display goes dark 3 s later, inside the settle time
  run(0, app_loop);
  M5.Display.setBrightness(0);
  M5.Display.sleep();
  run(1, idle_ble);
  M5.In_I2C.writeRegister8(0x38, 0xA5, 0x03, 100000);  // FT6336U hibernate (the firmware suspends the IMU)
  run(2, idle_ble);
  M5.getIOExpander(0).digitalWrite(7, false);  // SX1262 held in reset
  run(3, idle_ble);
  auto *server = NimBLEDevice::getServer();
  for (uint16_t h : server->getPeerDevices()) server->disconnect(h);
  delay(1000);  // onDisconnect restarts advertising: stop it after
  NimBLEDevice::stopAdvertising();
  run(4, idle);
  NimBLEDevice::deinit(false);
  run(5, idle);
  setCpuFrequencyMhz(160);
  run(6, idle);
  setCpuFrequencyMhz(40);
  run(7, idle);
  setCpuFrequencyMhz(80);
}

}  // namespace Probe

void setup() {
  using namespace Probe;
  if (g.build != kBuild) {  // first boot of this build
    g = {};
    g.build = kBuild;
    g.stage = g.crashed_stage = -1;
    for (int i = 0; i < kStages; ++i) g.ma[i] = g.mn[i] = g.mx[i] = 0;
  }
  if (g.stage >= 0) {
    g.crashed_stage = g.stage;
    g.reset_reason = esp_reset_reason();
    g.stage = -1;
    g.done = true;
  }
  app_setup();
  if (!g.done) g.cpu0 = getCpuFrequencyMhz();
  if (g.done) show_table();
}

void loop() {
  using namespace Probe;
  if (!g.done) {
    app_loop();  // normal firmware until it is on battery and connected
    if (!Hid::is_connected() || usb_powered()) return;
    measure();
    g.done = true;
    show_table();
  }
  print_table(Serial);
  delay(3000);
}
```
