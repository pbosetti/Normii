#pragma once
#include <stdint.h>

namespace Motion {

void begin();
// Call at ~200 Hz. Reads the IMU, updates the filter, accumulates counts.
void update();
// Pops accumulated pointer counts (remainders stay for the next call).
void take_counts(int16_t &dx, int16_t &dy);
void clear_counts();
bool bias_learned();
float rate_dps();  // magnitude of bias-corrected gyro
// Lens zoom step from the current roll (see MotionMath::zoom_step).
int zoom_step(int last);

}  // namespace Motion
