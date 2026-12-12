#include "survivor_bot.h"

#include <math.h>

namespace sbot {

namespace {
float wrap(float a) {
    while (a > 180.f) a -= 360.f;
    while (a < -180.f) a += 360.f;
    return a;
}
}  // namespace

float saccade(float cur, float want, float speed, float dt) {
    const float d = wrap(want - cur);
    const float step = speed * dt;
    if (d > step) return wrap(cur + step);
    if (d < -step) return wrap(cur - step);
    return wrap(want);
}

bool want_follow(float dist, bool moving, const Tuning& t) {
    return moving ? dist > t.separation_range : dist > t.neighbor_range;
}

bool common_dangerous_if_seen(float dist, bool calm, int crowd, const Tuning& t) {
    if (!calm) return true;
    if (dist < t.threat_medium) return true;
    if (dist >= t.threat_far) return false;
    return crowd >= kThreatCrowd;
}

void move_params(const float vel[3], float body_yaw_deg, float seq_ground_speed, float* move_x, float* move_y) {
    const float speed = sqrtf(vel[0] * vel[0] + vel[1] * vel[1]);
    if (speed < 1.f) {
        *move_x = *move_y = 0;
        return;
    }
    const float dir = atan2f(vel[1], vel[0]) * 57.2957795f;
    const float rel = wrap(dir - body_yaw_deg) * 0.0174532925f;
    const float scale = seq_ground_speed > 1.f ? speed / seq_ground_speed : 1.f;
    *move_x = cosf(rel) * scale;
    *move_y = sinf(rel) * scale;
}

}  // namespace sbot
