#pragma once
#include <stdint.h>

namespace Motion {

void begin();
// Powers the IMU up or down (it starts down). From down to the first valid gyro sample
// takes 37 ms (measured); update() ignores the IMU until then.
void set_active(bool on);
bool active();
// Call at ~200 Hz. Reads the IMU, updates the filter, accumulates counts.
void update();
// Pops accumulated pointer counts (remainders stay for the next call).
void take_counts(int16_t &dx, int16_t &dy);
void clear_counts();
bool bias_learned();
float rate_dps();  // magnitude of bias-corrected gyro
// Lens zoom step from the current roll (see MotionMath::zoom_step).
int zoom_step(int last);
// The screen is turned 180 degrees: the other end of the Nesso points.
void set_flipped(bool flipped);

}  // namespace Motion
