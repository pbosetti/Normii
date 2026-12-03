#include "motion.h"

#include <M5Unified.h>

#include "motion_math.h"

namespace Motion {
namespace {

using namespace MotionMath;

constexpr float kCountsPerDeg = 20;

Filter g_filter;
CountAccum g_counts;
uint32_t g_last_us = 0;
float g_rate = 0;

}  // namespace

void begin() {
  g_last_us = micros();
}

void update() {
  if (!M5.Imu.update()) return;
  uint32_t now = micros();
  float dt = (now - g_last_us) * 1e-6f;
  g_last_us = now;
  if (dt <= 0 || dt > 0.1f) return;
  auto d = M5.Imu.getImuData();
  Vec3 gyro{d.gyro.x, d.gyro.y, d.gyro.z}, accel{d.accel.x, d.accel.y, d.accel.z};
  Vec3 w = filter_update(g_filter, gyro, accel, dt);
  g_rate = norm(w);
  Rates r = project(w, g_filter.up, kPointAxis, kYawSign, kPitchSign);
  g_counts.add(r.yaw * dt * kCountsPerDeg, r.pitch * dt * kCountsPerDeg);
}

void take_counts(int16_t &dx, int16_t &dy) { g_counts.take(dx, dy); }
void clear_counts() { g_counts.clear(); }
bool bias_learned() { return g_filter.bias_learned; }
float rate_dps() { return g_rate; }
int zoom_step(int last) { return MotionMath::zoom_step(g_filter.up, last); }

}  // namespace Motion
