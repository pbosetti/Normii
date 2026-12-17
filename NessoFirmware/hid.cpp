#include "hid.h"

#include <Arduino.h>
#include <NimBLEDevice.h>
#include <NimBLEHIDDevice.h>
#include <Preferences.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>

#include "version.h"

namespace Hid {
namespace {

constexpr uint8_t kReportKeyboard = 1, kReportMouse = 2, kReportVendor = 3;

// clang-format off
const uint8_t kReportMap[] = {
  // Report 1: keyboard (modifiers, reserved, 6 keys)
  0x05, 0x01, 0x09, 0x06, 0xA1, 0x01, 0x85, kReportKeyboard,
  0x05, 0x07, 0x19, 0xE0, 0x29, 0xE7, 0x15, 0x00, 0x25, 0x01,
  0x75, 0x01, 0x95, 0x08, 0x81, 0x02,
  0x95, 0x01, 0x75, 0x08, 0x81, 0x01,
  0x95, 0x06, 0x75, 0x08, 0x15, 0x00, 0x25, 0x65,
  0x05, 0x07, 0x19, 0x00, 0x29, 0x65, 0x81, 0x00,
  0xC0,
  // Report 2: mouse (3 buttons, X, Y, wheel relative int8)
  0x05, 0x01, 0x09, 0x02, 0xA1, 0x01, 0x85, kReportMouse,
  0x09, 0x01, 0xA1, 0x00,
  0x05, 0x09, 0x19, 0x01, 0x29, 0x03, 0x15, 0x00, 0x25, 0x01,
  0x95, 0x03, 0x75, 0x01, 0x81, 0x02,
  0x95, 0x01, 0x75, 0x05, 0x81, 0x03,
  0x05, 0x01, 0x09, 0x30, 0x09, 0x31, 0x09, 0x38,
  0x15, 0x81, 0x25, 0x7F, 0x75, 0x08, 0x95, 0x03, 0x81, 0x06,
  0xC0, 0xC0,
  // Report 3: vendor 0xFF4E, 8 bytes input (state), 4 bytes output (settings from the Mac),
  // 3 bytes feature (firmware version: major, minor, patch; read by the apps)
  0x06, 0x4E, 0xFF, 0x09, 0x01, 0xA1, 0x01, 0x85, kReportVendor,
  0x09, 0x01, 0x15, 0x00, 0x26, 0xFF, 0x00, 0x75, 0x08, 0x95, 0x08, 0x81, 0x02,
  0x09, 0x02, 0x95, 0x04, 0x91, 0x02,
  0x09, 0x03, 0x95, 0x03, 0xB1, 0x02,
  0xC0,
};
// clang-format on

// Name of the connected computer: its GAP Device Name, read once the link is encrypted.
// Written by the NimBLE host task, read by the loop.
std::mutex g_peer_mutex;
char g_peer_name[32] = "";

int on_peer_name(uint16_t, const ble_gatt_error *error, ble_gatt_attr *attr, void *) {
  if (error->status || !attr) return 0;  // done, or the computer has no readable name
  char name[sizeof g_peer_name];
  uint16_t len = 0;
  ble_hs_mbuf_to_flat(attr->om, name, sizeof name - 1, &len);  // a longer name is cut
  name[len] = 0;
  Serial.printf("ble: host %s\n", name);
  std::lock_guard<std::mutex> lock(g_peer_mutex);
  std::strcpy(g_peer_name, name);
  return 0;
}

class ServerCallbacks : public NimBLEServerCallbacks {
  void onConnect(NimBLEServer *, NimBLEConnInfo &info) override {
    _connected = true;
    log_params(info);
  }
  // After bonding, when the host has settled its own parameters: ask for peripheral latency,
  // so with nothing to send the radio may skip up to 30 connection events (reports still go
  // out at the next one). 15 ms interval, 4 s timeout: within Apple's accessory guidelines
  // (latency <= 30, interval * (latency + 1) <= 2 s).
  void onAuthenticationComplete(NimBLEConnInfo &info) override {
    NimBLEDevice::getServer()->updateConnParams(info.getConnHandle(), 12, 12, 30, 400);
    static const NimBLEUUID kDeviceName(uint16_t(0x2A00));
    ble_gattc_read_by_uuid(info.getConnHandle(), 1, 0xFFFF, kDeviceName.getBase(), on_peer_name,
                           nullptr);
  }
  void onConnParamsUpdate(NimBLEConnInfo &info) override { log_params(info); }
  static void log_params(NimBLEConnInfo &info) {
    Serial.printf("ble: interval %.2f ms, latency %u, timeout %u ms\n",
                  info.getConnInterval() * 1.25, info.getConnLatency(),
                  info.getConnTimeout() * 10);
  }
  void onDisconnect(NimBLEServer *, NimBLEConnInfo &, int) override {
    _connected = false;
    std::lock_guard<std::mutex> lock(g_peer_mutex);
    g_peer_name[0] = 0;
  }

 public:
  static inline std::atomic<bool> _connected{false};
};

// Settings report: [standby minutes (0 never), flags (bit 0: flip screen), reserved x2].
// Kept in NVS so they survive deep sleep and reboots; the Mac resends them on every
// connection anyway.
constexpr uint8_t kDefaultStandbyMin = 5;
std::atomic<uint8_t> g_standby_min{kDefaultStandbyMin};
std::atomic<bool> g_flipped{false};
Preferences g_prefs;

class SettingsCallbacks : public NimBLECharacteristicCallbacks {
  void onWrite(NimBLECharacteristic *c, NimBLEConnInfo &) override {
    NimBLEAttValue v = c->getValue();
    if (v.size() >= 1 && v[0] != g_standby_min) {
      g_standby_min = v[0];
      g_prefs.putUChar("standby", v[0]);
      Serial.printf("settings: standby %u min\n", v[0]);
    }
    bool flip = v.size() >= 2 && (v[1] & 1);  // an older app sends 0
    if (flip != g_flipped) {
      g_flipped = flip;
      g_prefs.putBool("flip", flip);
      Serial.printf("settings: flip %s\n", flip ? "on" : "off");
    }
  }
};

NimBLEHIDDevice *g_hid = nullptr;
NimBLECharacteristic *g_keyboard = nullptr, *g_mouse = nullptr, *g_vendor = nullptr;
uint8_t g_battery = 0xFF;
ServerCallbacks g_callbacks;
SettingsCallbacks g_settings_callbacks;

bool notify(NimBLECharacteristic *c, const uint8_t *data, size_t len) {
  if (!is_connected() || !c) return false;
  c->setValue(data, len);
  return c->notify();
}

}  // namespace

void begin() {
  g_prefs.begin("nesso");
  g_standby_min = g_prefs.getUChar("standby", kDefaultStandbyMin);
  g_flipped = g_prefs.getBool("flip", false);
  NimBLEDevice::init("Nesso");
  const uint8_t *mac = NimBLEDevice::getAddress().getVal();  // little-endian
  char name[16];
  std::snprintf(name, sizeof name, "Nesso-%02X%02X", mac[1], mac[0]);
  NimBLEDevice::setDeviceName(name);

  NimBLEDevice::setSecurityAuth(true, false, true);  // bond, no MITM, secure connections
  NimBLEDevice::setSecurityIOCap(BLE_HS_IO_NO_INPUT_OUTPUT);  // Just Works

  NimBLEServer *server = NimBLEDevice::createServer();
  server->setCallbacks(&g_callbacks);
  server->advertiseOnDisconnect(true);

  g_hid = new NimBLEHIDDevice(server);
  g_hid->setManufacturer("Normii");
  g_hid->setPnp(0x02, 0x303A, 0x4E01, 0x0100);
  g_hid->setHidInfo(0x00, 0x01);
  g_hid->setReportMap(const_cast<uint8_t *>(kReportMap), sizeof kReportMap);
  g_keyboard = g_hid->getInputReport(kReportKeyboard);
  g_mouse = g_hid->getInputReport(kReportMouse);
  g_vendor = g_hid->getInputReport(kReportVendor);
  g_hid->getOutputReport(kReportVendor)->setCallbacks(&g_settings_callbacks);
  const uint8_t version[] = {NORMII_VERSION_MAJOR, NORMII_VERSION_MINOR, NORMII_VERSION_PATCH};
  g_hid->getFeatureReport(kReportVendor)->setValue(version, sizeof version);
  g_hid->setBatteryLevel(100);

  NimBLEAdvertising *adv = NimBLEDevice::getAdvertising();
  adv->setName(name);
  adv->setAppearance(0x03C0);
  adv->addServiceUUID(g_hid->getHidService()->getUUID());
  server->start();
  adv->start();
}

bool is_connected() { return ServerCallbacks::_connected; }

uint8_t standby_minutes() { return g_standby_min; }
bool flipped() { return g_flipped; }

void peer_name(char *out, size_t size) {
  std::lock_guard<std::mutex> lock(g_peer_mutex);
  std::snprintf(out, size, "%s", g_peer_name);
}

void set_battery(uint8_t level) {
  g_battery = level;
  if (level <= 100 && g_hid) g_hid->setBatteryLevel(level, is_connected());
}

void send_key_tap(uint8_t usage) {
  uint8_t down[8] = {0, 0, usage, 0, 0, 0, 0, 0};
  uint8_t up[8] = {};
  notify(g_keyboard, down, sizeof down);
  notify(g_keyboard, up, sizeof up);
}

void send_mouse(uint8_t buttons, int dx, int dy) {
  do {  // at least one report so pure button changes go out
    int sx = std::clamp(dx, -127, 127), sy = std::clamp(dy, -127, 127);
    uint8_t r[4] = {static_cast<uint8_t>(buttons & 7), static_cast<uint8_t>(sx),
                    static_cast<uint8_t>(sy), 0};
    notify(g_mouse, r, sizeof r);
    dx -= sx;
    dy -= sy;
  } while (dx || dy);
}

bool send_state(uint8_t mode, bool pressed, int zoom, int16_t dx, int16_t dy, uint8_t event) {
  uint8_t r[8] = {mode,
                  static_cast<uint8_t>((pressed ? 1 : 0) | (zoom & 0x7F) << 1),
                  static_cast<uint8_t>(dx & 0xFF),
                  static_cast<uint8_t>((dx >> 8) & 0xFF),
                  static_cast<uint8_t>(dy & 0xFF),
                  static_cast<uint8_t>((dy >> 8) & 0xFF),
                  g_battery,
                  event};
  return notify(g_vendor, r, sizeof r);
}

}  // namespace Hid
