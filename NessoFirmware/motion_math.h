// Pure IMU math: no Arduino includes, host-testable.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace MotionMath {

struct Vec3 {
  float x = 0, y = 0, z = 0;
};

inline Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 operator*(Vec3 a, float k) { return {a.x * k, a.y * k, a.z * k}; }
inline float dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 cross(Vec3 a, Vec3 b) {
  return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline float norm(Vec3 a) { return std::sqrt(dot(a, a)); }
inline Vec3 normalized(Vec3 a) {
  float n = norm(a);
  return n > 1e-6f ? a * (1.0f / n) : Vec3{};
}

constexpr float kDegToRad = 3.14159265358979f / 180.0f;
constexpr float kAccelGain = 1.0f;        // 1/s pull of "up" toward accel
constexpr float kStillGyroDps = 2.0f;     // |gyro - bias| below this = still
constexpr float kStillAccelTol = 0.05f;   // | |accel| - 1 g | below this = still
constexpr float kStillSeconds = 1.0f;
constexpr float kBiasTau = 2.0f;          // seconds, low-pass of bias learning

struct Filter {
  Vec3 up{0, 0, 1};  // unit vector opposite gravity, device frame
  Vec3 bias;         // gyro bias, deg/s
  float still_time = 0;
  bool bias_learned = false;
};

// gyro in deg/s, accel in g. Returns bias-corrected gyro (deg/s).
inline Vec3 filter_update(Filter &f, Vec3 gyro, Vec3 accel, float dt) {
  Vec3 w = gyro - f.bias;
  // A world-fixed vector seen from a body rotating at w changes as -w x v.
  Vec3 up = f.up - cross(w * kDegToRad, f.up) * dt;
  float a = norm(accel);
  if (a > 0.5f && a < 1.5f) {
    float k = kAccelGain * dt;
    up = up + (accel * (1.0f / a) - up) * k;
  }
  Vec3 n = normalized(up);
  f.up = (norm(n) > 0.5f) ? n : f.up;

  bool still = norm(w) < kStillGyroDps && std::fabs(a - 1.0f) < kStillAccelTol;
  f.still_time = still ? f.still_time + dt : 0;
  if (f.still_time >= kStillSeconds) {
    f.bias = f.bias + (gyro - f.bias) * (dt / kBiasTau);
    f.bias_learned = true;
  }
  return w;
}

struct Rates {
  float yaw = 0, pitch = 0;  // deg/s
};

// BMI270 axes on the Nesso N1, measured: the top edge (yellow key end) is -X, the
// screen normal +Z. Roll turns about X, tilt about Y. Flipped (screen turned 180 degrees
// about its normal), the other end points: +X. Yaw, pitch and roll all follow from it.
constexpr Vec3 kPointAxis{-1, 0, 0};
inline Vec3 point_axis(bool flipped) { return flipped ? kPointAxis * -1.0f : kPointAxis; }
// Gyro is right-handed: turning right is a negative rotation about "up" (+dx), and
// tilting the top edge down a negative one about p x up (+dy, the Mac's "down").
constexpr float kYawSign = -1, kPitchSign = -1;
constexpr Vec3 kScreenNormal{0, 0, 1};

// Lens zoom from roll, as a step in -63..63 (the 7 free bits of the report flags):
// the Mac multiplies its zoom by 2^(step/63), so 90 deg right is 2x, 90 deg left 0.5x.
constexpr float kZoomDeadDeg = 5, kZoomFullDeg = 90, kZoomMaxPitchDeg = 30;
constexpr int kZoomSteps = 63;

// Roll is unreliable when pointing steeply up or down: outside the pitch window the
// last step is kept, so the zoom doesn't jump.
inline int zoom_step(Vec3 up, int last, Vec3 p = kPointAxis) {
  constexpr float kRadToDeg = 1 / kDegToRad;
  float pitch = std::asin(std::clamp(dot(p, up), -1.0f, 1.0f)) * kRadToDeg;
  if (std::fabs(pitch) > kZoomMaxPitchDeg) return last;
  // Rolling right lowers the right edge, so "up" leans toward the device's left.
  Vec3 right = cross(p, kScreenNormal);
  float roll = std::atan2(-dot(up, right), dot(up, kScreenNormal)) * kRadToDeg;
  float s = std::clamp(
      (std::fabs(roll) - kZoomDeadDeg) / (kZoomFullDeg - kZoomDeadDeg), 0.0f, 1.0f);
  return static_cast<int>(std::lround(std::copysign(s, roll) * kZoomSteps));
}

// p: device axis pointing from bottom to top edge. Signs flip after hardware test.
inline Rates project(Vec3 w, Vec3 up, Vec3 p, float yaw_sign, float pitch_sign) {
  Vec3 l = normalized(cross(p, up));
  return {yaw_sign * dot(w, up), pitch_sign * dot(w, l)};
}

// Integer counts with fractional remainders carried between reports.
struct CountAccum {
  float rx = 0, ry = 0;
  int32_t dx = 0, dy = 0;
  void add(float cx, float cy) {
    rx += cx;
    ry += cy;
    int32_t ix = static_cast<int32_t>(rx), iy = static_cast<int32_t>(ry);
    rx -= ix;
    ry -= iy;
    dx += ix;
    dy += iy;
  }
  // Takes up to int16 range, keeps the rest for the next report.
  void take(int16_t &x, int16_t &y) {
    auto clamp = [](int32_t &v) {
      int32_t t = v > 32767 ? 32767 : (v < -32768 ? -32768 : v);
      v -= t;
      return static_cast<int16_t>(t);
    };
    x = clamp(dx);
    y = clamp(dy);
  }
  void clear() { *this = CountAccum{}; }
};

}  // namespace MotionMath
