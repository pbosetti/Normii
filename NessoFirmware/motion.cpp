#include "motion.h"

#include <M5Unified.h>
#include <esp_attr.h>

#include "motion_math.h"

namespace Motion {
namespace {

using namespace MotionMath;

constexpr float kCountsPerDeg = 20;
// BMI270 power registers (M5Unified has no BMI270 sleep). Up to 37 ms after power-up the
// gyro registers hold stale data: wait a little longer.
constexpr uint8_t kPwrConf = 0x7C, kPwrCtrl = 0x7D, kPwrCtrlOn = 0x0E;  // temp, accel, gyro
constexpr uint32_t kStartUs = 45000;

// In RTC memory: the learned gyro bias survives deep sleep, so a wake needs no relearning.
RTC_DATA_ATTR Filter g_filter;
CountAccum g_counts;
uint32_t g_last_us = 0, g_on_us = 0;
float g_rate = 0;
bool g_active = true;  // M5.begin() leaves the IMU running
bool g_flipped = false;

}  // namespace

void begin() { set_active(false); }

void set_active(bool on) {
  if (on == g_active) return;
  g_active = on;
  g_on_us = micros();
  g_rate = 0;
  auto *imu = M5.Imu.getImuInstancePtr(0);
  if (!imu) return;
  // Suspend is all sensors off plus advanced power save; leave power save first.
  imu->writeRegister8(on ? kPwrConf : kPwrCtrl, 0x00);
  delay(1);  // the BMI270 needs 450 us between writes in power save
  imu->writeRegister8(on ? kPwrCtrl : kPwrConf, on ? kPwrCtrlOn : 0x01);
}

bool active() { return g_active; }

void update() {
  if (!g_active || micros() - g_on_us < kStartUs || !M5.Imu.update()) return;
  uint32_t now = micros();
  float dt = (now - g_last_us) * 1e-6f;
  g_last_us = now;
  auto d = M5.Imu.getImuData();
  Vec3 gyro{d.gyro.x, d.gyro.y, d.gyro.z}, accel{d.accel.x, d.accel.y, d.accel.z};
  if (dt <= 0 || dt > 0.1f) {
    // First sample since power-up: the device may have turned meanwhile, so take "up"
    // straight from gravity rather than letting the filter pull it over a second.
    float a = norm(accel);
    if (a > 0.5f && a < 1.5f) g_filter.up = accel * (1.0f / a);
    g_filter.still_time = 0;
    return;
  }
  Vec3 w = filter_update(g_filter, gyro, accel, dt);
  g_rate = norm(w);
  Rates r = project(w, g_filter.up, point_axis(g_flipped), kYawSign, kPitchSign);
  g_counts.add(r.yaw * dt * kCountsPerDeg, r.pitch * dt * kCountsPerDeg);
}

void take_counts(int16_t &dx, int16_t &dy) { g_counts.take(dx, dy); }
void clear_counts() { g_counts.clear(); }
bool bias_learned() { return g_filter.bias_learned; }
float rate_dps() { return g_rate; }
int zoom_step(int last) {
  return MotionMath::zoom_step(g_filter.up, last, point_axis(g_flipped));
}
void set_flipped(bool flipped) { g_flipped = flipped; }

}  // namespace Motion
