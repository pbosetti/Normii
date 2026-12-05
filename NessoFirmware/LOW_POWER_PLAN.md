# Low-power firmware build (plan, deferred)

Status: **deferred** (2026-12-04). Nothing here that needs the custom core is implemented yet. This file collects what was measured and what the work involves, so it can be picked up later.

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

**Expected result** with radio sleep and light sleep enabled: 3 to 6 mA while connected and idle, so 2 days or more. This is an estimate and has not been measured. That is what step 1 below is for.

## Measuring pitfalls

- Read `Current()` (register 0x0C, the last 1 s conversion), not `AverageCurrent()` (0x14). The average lags by tens of seconds: just after unplugging USB it once showed -13 mA while settling from the charging current, which looked like a fix but wasn't.
- The gauge only measures on battery, so the serial port is unavailable during a run. The probe keeps its results in `RTC_NOINIT` memory, shows them on screen, and prints them over serial once USB is back.

## Who pays the build cost

End users do not compile anything. The macOS app (and later the Windows zip) bundles `nesso.bin`, and release CI builds it. The custom core is therefore a cost for CI and for contributors who change the firmware. To keep that cost off contributors:

- **The source stays compatible with the stock core.** The arduino-cli build (`build.sh`, the README steps, the Windows CMake `firmware` target in `docs/windows/PLAN.md`) keeps working unchanged. It just runs without light sleep: when `esp_pm_configure()` fails, the firmware logs it and carries on with today's behaviour.
- **Release CI builds the low-power variant,** and that is what ships in the app.

## Getting a core with sleep enabled

Options, in the order to try them:

1. **pioarduino with `custom_sdkconfig`** (PlatformIO fork of the ESP32 platform).
   - It rebuilds the Arduino libraries with a changed sdkconfig ("hybrid compile"); the first build takes a while, later builds are cached.
   - It needs only a `platformio.ini` beside the sketch: `framework = arduino`, the Nesso board, the three libraries at the versions in the README, and the options below. CI installs it with `pip install platformio`.
   - To check:
     - a platform release that matches core 3.3.12 / IDF v5.5.5;
     - whether it has a board definition for `arduino_nesso_n1`, or a custom board JSON is needed.
2. **esp32-arduino-lib-builder** with a config fragment holding the options below.
   - Its output replaces `~/Library/Arduino15/packages/esp32/tools/esp32c6-libs/3.3.12`, so arduino-cli is used unchanged. CI caches the result, keyed on core version and fragment.
   - It needs a full ESP-IDF install to build the libraries.
3. **An ESP-IDF project with Arduino as a component** (`espressif/arduino-esp32` from the component registry, plus M5Unified, M5GFX and NimBLE-Arduino as components).
   - It uses CMake and Ninja and gives the most control.
   - It is the most migration work: a separate project layout and its own `sdkconfig.defaults`.

Options to set:

```
CONFIG_PM_ENABLE=y
CONFIG_FREERTOS_USE_TICKLESS_IDLE=y
CONFIG_BT_LE_SLEEP_ENABLE=y
```

To evaluate during step 1:
- **`CONFIG_USJ_NO_AUTO_LS_ON_CONNECTION`.** Check its default: the USB console and flashing must keep working while plugged in. The alternative is to skip light sleep while `usb_powered()`.
- **The Bluetooth sleep clock.** `BT_LE_LP_CLK_SRC_MAIN_XTAL` keeps the 40 MHz crystal running in light sleep, which is reliable but costs some current. Check the schematic for a 32 kHz crystal (probably none). Measure the internal RC option if IDF supports it on the C6.
- **`CONFIG_PM_SLP_IRAM_OPT` and `CONFIG_PM_RTOS_IDLE_OPT`,** which make sleep entry and exit faster.

## Firmware changes

1. **Power management at start.**
   - Call `esp_pm_configure({max 80, min 80, light_sleep_enable = true})`.
   - Keep min = max at first. LovyanGFX (M5GFX's SPI, M5Unified's I2C) programs bus timing from the APB clock and takes no PM locks, so changing the frequency at runtime could break transfers. Try min 40 later.
   - If the call fails, fall back to `setCpuFrequencyMhz(80)` as today.
2. **Idle loop.** Partly done on the stock core: while nothing is held or touched, the IMU is suspended and the loop polls every 20 ms (`kIdleLoopMs`) instead of 5 ms. The gyro bias is kept in RTC memory and learned only while the IMU runs. If 50 wakes a second still cost too much in light sleep:
   - Wait on SYS_IRQ (GPIO3, which carries the expander and touch interrupts) with a 2 s timeout for the heartbeat: `gpio_wakeup_enable(GPIO3, GPIO_INTR_LOW_LEVEL)` plus `esp_sleep_enable_gpio_wakeup()`.
   - Return to the fast loop on any key or touch.
3. **Driver safety.** Light sleep starts only from the idle task. A LovyanGFX transfer that busy-waits is safe; one that yields partway is not.
   - Check the LGFX I2C and SPI code for yields.
   - If they yield, hold an `ESP_PM_NO_LIGHT_SLEEP` lock around `M5.update()`, `Motion::update()` and `Ui::update()`.
4. **Deep sleep:** unchanged.

## Steps

1. **Probe.** Build the appendix probe with the sleep-enabled core and add a stage with light sleep, BLE connected and the idle loop.
   - **Go** if idle while connected is under 10 mA.
   - **Stop** otherwise, and keep this file as the record.
2. **Firmware changes** above, checked with both cores: on the stock core it must behave exactly as today.
3. **CI.**
   - `release.yml` builds the low-power `nesso.bin`, with the toolchain cached.
   - `build.sh` uses the custom toolchain if present, otherwise stock (and says so).
4. **Docs.**
   - README firmware section.
   - `docs/windows/CONTEXT.md`: the release zip gets CI's `nesso.bin`.
5. **Hardware checks.**
   - Idle current while connected.
   - Latency of the first press after a long idle period (light sleep wake plus the poll).
   - Pointer, lens, roll-to-zoom, mouse mode and swipes.
   - Reconnect after a deep-sleep wake.
   - Flashing and the serial console while on USB.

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
