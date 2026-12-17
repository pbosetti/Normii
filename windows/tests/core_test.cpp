#include "nesso.h"
#include "pointer.h"
#include "settings.h"

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

using namespace Normii;

static int g_failures = 0;
static int g_checks = 0;

#define CHECK(expr)                                                            \
  do {                                                                         \
    ++g_checks;                                                                \
    if (!(expr)) {                                                             \
      ++g_failures;                                                            \
      std::printf("%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #expr);     \
    }                                                                          \
  } while (0)

using Bytes = std::vector<uint8_t>;
using Updates = std::vector<PointerUpdate>;

static std::optional<NessoReport> parse(const Bytes &b) {
  return NessoReport::parse(b);
}

static NessoReport rep(NessoMode mode, bool pressed, int zoom = 0, int dx = 0,
                       int dy = 0, std::optional<int> battery = std::nullopt,
                       int swipe = 0) {
  NessoReport r;
  r.mode = mode;
  r.pressed = pressed;
  r.zoom = zoom;
  r.dx = dx;
  r.dy = dy;
  r.battery = battery;
  r.swipe = swipe;
  return r;
}

static void report_decodes() {
  auto r = parse({0x03, 0x01, 0x01, 0xFE, 0xFF, 0x05, 0x00, 0x2A, 0x02});
  CHECK(r.has_value());
  CHECK(r == rep(NessoMode::lens, true, 0, -2, 5, 42, -1));
  auto b = parse({0x03, 0x00, 0x00, 0, 0, 0, 0, 0xFF, 0});
  CHECK(b.has_value() && !b->battery.has_value());
  CHECK(!parse({0x03, 0x07, 0x00, 0, 0, 0, 0, 0, 0}).has_value());
  CHECK(!parse({0x02, 0x00, 0x00, 0, 0, 0, 0, 0, 0}).has_value());
  CHECK(!parse({0x03, 0x00, 0x00, 0, 0, 0, 0, 0}).has_value());
  CHECK((NessoReport::settings(20) == std::array<uint8_t, 5>{3, 20, 0, 0, 0}));
  CHECK(NessoReport::settings(0)[1] == 0 && NessoReport::settings(300)[1] == 255);
  CHECK((NessoReport::settings(10, true) == std::array<uint8_t, 5>{3, 10, 1, 0, 0}));
  CHECK((NessoReport::version(std::array<uint8_t, 4>{3, 0, 6, 1}) ==
         std::array<int, 3>{0, 6, 1}));
  CHECK(!NessoReport::version(std::array<uint8_t, 3>{3, 0, 6}));
  CHECK(!NessoReport::version(std::array<uint8_t, 4>{2, 0, 6, 1}));
  CHECK(NessoReport::compatible({0, 6, 9}, "0.6.1"));
  CHECK(!NessoReport::compatible({0, 5, 1}, "0.6.1"));
  CHECK(!NessoReport::compatible({1, 6, 1}, "0.6.1"));
  CHECK(!NessoReport::compatible({0, 6, 1}, "garbage"));
  CHECK(!NessoReport::compatible({0, 0, 1}, "0"));
}

static void hold_presses_moves_releases() {
  NessoTracker t;
  CHECK(t.report(rep(NessoMode::laser, true, 0, 3)).pointer ==
        (Updates{PointerUpdate::press(), PointerUpdate::move(3, 0)}));
  CHECK(t.report(rep(NessoMode::laser, true)).pointer.empty());
  CHECK(t.report(rep(NessoMode::laser, false, 0, 0, 1)).pointer ==
        (Updates{PointerUpdate::move(0, 1), PointerUpdate::release()}));
  CHECK(t.report(rep(NessoMode::laser, false, 0, 9)).pointer.empty());
}

static void mode_changes() {
  NessoTracker t;
  (void)t.report(rep(NessoMode::laser, true));
  CHECK(t.report(rep(NessoMode::lens, false)).pointer ==
        (Updates{PointerUpdate::release(),
                 PointerUpdate::mode(PointerEffect::magnifier)}));
  CHECK(t.effect() == PointerEffect::magnifier);
  CHECK(t.report(rep(NessoMode::mouse, true, 0, 4)).pointer.empty());
  CHECK(t.report(rep(NessoMode::laser, false)).pointer ==
        (Updates{PointerUpdate::mode(PointerEffect::laser)}));
}

static void swipe() {
  NessoTracker t;
  auto buttons = t.report(rep(NessoMode::laser, false, 0, 0, 0, {}, 1)).buttons;
  CHECK(buttons == (std::vector<SwipeEvent>{{1, true}, {1, false}}));
}

static void flags_zoom() {
  auto z = [](uint8_t flags) {
    auto r = parse({0x03, 0x01, flags, 0, 0, 0, 0, 0x64, 0});
    return r ? r->zoom : -1000;
  };
  CHECK(z(0x83) == -63);
  CHECK(z(0x7F) == 63);
  CHECK(z(0x01) == 0);
}

static void zoom_in_lens() {
  NessoTracker t;
  CHECK(t.report(rep(NessoMode::laser, true, 63)).pointer ==
        (Updates{PointerUpdate::press()}));
  (void)t.report(rep(NessoMode::lens, false));
  CHECK(t.report(rep(NessoMode::lens, true, 63)).pointer ==
        (Updates{PointerUpdate::press(), PointerUpdate::zoom_to(2)}));
  CHECK(t.report(rep(NessoMode::lens, true, 63)).pointer.empty());
  CHECK(t.report(rep(NessoMode::lens, true, -63)).pointer ==
        (Updates{PointerUpdate::zoom_to(0.5)}));
  (void)t.report(rep(NessoMode::lens, false));
  CHECK(t.report(rep(NessoMode::lens, true, -63)).pointer ==
        (Updates{PointerUpdate::press(), PointerUpdate::zoom_to(0.5)}));
}

static void reset_releases() {
  NessoTracker t;
  CHECK(t.reset().empty());
  (void)t.report(rep(NessoMode::lens, true));
  CHECK(t.reset() == (Updates{PointerUpdate::release()}));
  CHECK(!t.is_pressed());
}

static bool near(double a, double b) { return std::fabs(a - b) < 1e-9; }

static void step_tests() {
  Point p = step({100, 100}, 3, 4, 2.0, 1.5);
  double gain = 2.0 * (1 + 5.0 / 12) * 1.5;
  CHECK(near(p.x, 100 + 3 * gain));
  CHECK(near(p.y, 100 + 4 * gain)); // y-down
  Point q = step({10, 10}, 0, -12, 1, 1);
  CHECK(near(q.x, 10));
  CHECK(near(q.y, 10 - 12 * 2.0));
  Point z = step({7, 8}, 0, 0, 1, 1);
  CHECK(z == (Point{7, 8}));
  Point s1 = step({0, 0}, 12, 0, 1, 1);
  Point s2 = step({0, 0}, 12, 0, 1, 2);
  CHECK(near(s2.x, 2 * s1.x));
}

static void clamp_tests() {
  const Rect a{0, 0, 100, 50};
  const Rect rs1[] = {a};
  CHECK(clamp({10, 10}, rs1) == (Point{10, 10}));
  CHECK(clamp({150, 70}, rs1) == (Point{99, 49}));
  CHECK(clamp({-5, -5}, rs1) == (Point{0, 0}));
  CHECK(clamp({100, 20}, rs1) == (Point{99, 20})); // half-open edge
  const Rect rs2[] = {{0, 0, 100, 50}, {200, 0, 300, 50}};
  CHECK(clamp({120, 20}, rs2) == (Point{99, 20}));
  CHECK(clamp({180, 20}, rs2) == (Point{200, 20}));
  CHECK(clamp({250, 20}, rs2) == (Point{250, 20}));
  CHECK(clamp({5, 6}, std::span<const Rect>{}) == (Point{5, 6}));
}

static Settings custom() {
  Settings s;
  s.laser_color = LaserColor::magenta;
  s.laser_size = 22.5;
  s.magnifier_zoom = 3.25;
  s.magnifier_diameter = 420;
  s.sensitivity = 1.75;
  s.show_battery_percent = false;
  s.launch_at_login = true;
  s.pointer_screen = "\\\\.\\DISPLAY2";
  s.nesso_id = "\\\\?\\HID#VID_303A&PID_1001#7&abc&0&0000";
  s.nesso_standby = 45;
  s.nesso_flip = true;
  s.swipe_up = KeyCombo{0x74, 0x3F, false, KeyCombo::ctrl | KeyCombo::shift,
                        "Ctrl+Shift+F5"};
  s.swipe_down = KeyCombo{0x26, 0x48, true, KeyCombo::ctrl | KeyCombo::win,
                          "Ctrl+\xC3\x84"}; // "Ctrl+Ä"
  return s;
}

static void settings_tests() {
  CHECK(settings_from_json("") == Settings{});
  CHECK(settings_from_json("not json {") == Settings{});
  CHECK(settings_from_json("[1,2]") == Settings{});
  CHECK(settings_from_json("{}") == Settings{});
  CHECK(settings_from_json("{\"laserSize\":\"big\",\"laserColor\":7}") ==
        Settings{});

  Settings s = custom();
  CHECK(settings_from_json(settings_to_json(s)) == s);
  CHECK(settings_from_json(settings_to_json(Settings{})) == Settings{});

  Settings c = settings_from_json(
      "{\"laserSize\":1000,\"magnifierZoom\":0,\"magnifierDiameter\":-4,"
      "\"sensitivity\":99,\"laserColor\":\"blue\"}");
  CHECK(c.laser_size == 40);
  CHECK(c.magnifier_zoom == 1.25);
  CHECK(c.magnifier_diameter == 150);
  CHECK(c.sensitivity == 3);
  CHECK(c.laser_color == LaserColor::blue);
  Settings lo = settings_from_json("{\"laserSize\":1,\"magnifierZoom\":50,"
                                   "\"magnifierDiameter\":9999,"
                                   "\"sensitivity\":0.01}");
  CHECK(lo.laser_size == 8 && lo.magnifier_zoom == 5 &&
        lo.magnifier_diameter == 600 && lo.sensitivity == 0.3);
  CHECK(settings_from_json("{}").nesso_standby == 5);
  CHECK(settings_from_json("{\"nessoStandby\":0}").nesso_standby == 0);
  CHECK(settings_from_json("{\"nessoStandby\":999}").nesso_standby == 255);
  CHECK(!settings_from_json("{}").nesso_flip);
  CHECK(settings_from_json("{\"nessoFlip\":true}").nesso_flip);
  CHECK(!settings_from_json("{\"nessoFlip\":1}").nesso_flip); // not a bool

  CHECK(laser_color_from_string("green") == LaserColor::green);
  CHECK(!laser_color_from_string("pink").has_value());
  CHECK(to_string(LaserColor::yellow) == "yellow");

  namespace fs = std::filesystem;
  fs::path dir = fs::temp_directory_path() / "normii_core_test_dir";
  std::error_code ec;
  fs::remove_all(dir, ec);
  fs::path file = dir / "sub" / "settings.json";
  CHECK(load_settings(file) == Settings{}); // missing
  CHECK(save_settings(file, s));
  CHECK(load_settings(file) == s);
  CHECK(!fs::exists(fs::path(file).concat(".tmp")));
  Settings s2 = s;
  s2.laser_size = 30;
  CHECK(save_settings(file, s2)); // overwrite existing
  CHECK(load_settings(file) == s2);
  CHECK(!fs::exists(fs::path(file).concat(".tmp")));
  fs::remove_all(dir, ec);
}

int main() {
  report_decodes();
  hold_presses_moves_releases();
  mode_changes();
  swipe();
  flags_zoom();
  zoom_in_lens();
  reset_releases();
  step_tests();
  clamp_tests();
  settings_tests();
  std::printf("%d checks, %d failures\n", g_checks, g_failures);
  return g_failures == 0 ? 0 : 1;
}
