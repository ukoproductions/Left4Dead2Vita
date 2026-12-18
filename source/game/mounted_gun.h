// v0.62.8 The mounted guns: prop_mounted_machine_gun (the 50-calibre) and prop_minigun /
// prop_minigun_l4d1 (the minigun).
//
// [Bin] server.dll CPropMountedGun and CPropMinigun. A survivor who uses one aims it with their
// view inside its arc ([Data] its MaxYaw, MinPitch, MaxPitch), and lets go by using it again, or,
// from half a second after taking it, by moving or shoving. Firing heats it; at full heat it stops
// until it is cold again.
//   50-calibre: 8 shots a second, 50 damage, 1 degree of spread; hot after 15 s, cold after 60.
//   Minigun: spins up for a second first, then 25 shots a second, 32 damage, 7 degrees; hot after
//   20 s, cold after 3; it slows down over nearly 4.
#pragma once

#include <math.h>

namespace mgun {

struct Rules {
    float rate;                // shots a second
    float damage, spread;      // per shot; degrees
    float heat_time, cool_time;
    float spin_up, spin_down, spin_fire;  // speed gained and lost a second, speed needed (0: none)
};
constexpr Rules k50Cal{8.f, 50.f, 1.f, 15.f, 60.f, 0.f, 0.f, 0.f};
constexpr Rules kMinigun{25.f, 32.f, 7.f, 20.f, 3.f, 15.f, 4.f, 15.f};
constexpr float kRange = 16384.f;
constexpr float kHoldTime = 0.5f;   // mounted_gun_mount_cooldown_time
constexpr float kUseRange = 96.f;   // player_use_radius

struct Gun {
    int entity = -1;
    bool minigun = false;
    float pos[3] = {0, 0, 0};
    float yaw0 = 0, pitch0 = 0;      // where it points at rest
    float max_yaw = 90, min_pitch = -30, max_pitch = 60;
    float aim_yaw = 0, aim_pitch = 0;  // now, from there
    float heat = 0, spin = 0, next_shot = 0;
    bool hot = false, firing = false;
    const Rules& rules() const { return minigun ? kMinigun : k50Cal; }
};

struct Step {
    int shots = 0;
    bool started = false, stopped = false;  // OnFireStart / OnFireStop
    bool overheated = false;                // just now
};

inline float wrap(float a) {
    a = fmodf(a + 180.f, 360.f);
    return a < 0 ? a + 180.f : a - 180.f;
}

// [Bin] Spawn's clamps: MaxYaw 0..90, MaxPitch 0..60, MinPitch -30..0 (a 0 takes -MaxPitch).
inline void limits(Gun& g, float max_yaw, float min_pitch, float max_pitch) {
    if (min_pitch == 0) min_pitch = -max_pitch;
    g.max_yaw = fminf(90.f, fmaxf(0.f, max_yaw));
    g.max_pitch = fminf(60.f, fmaxf(0.f, max_pitch));
    g.min_pitch = fmaxf(-30.f, fminf(0.f, min_pitch));
}

// Points the gun along a view; *yaw and *pitch come back inside its arc.
inline void aim(Gun& g, float* yaw, float* pitch) {
    g.aim_yaw = fminf(g.max_yaw, fmaxf(-g.max_yaw, wrap(*yaw - g.yaw0)));
    g.aim_pitch = fminf(g.max_pitch, fmaxf(g.min_pitch, wrap(*pitch - g.pitch0)));
    *yaw = g.yaw0 + g.aim_yaw;
    *pitch = g.pitch0 + g.aim_pitch;
}

// One step; `trigger` is whether its user holds the trigger (false with no user).
inline Step update(Gun& g, bool trigger, float dt) {
    const Rules& r = g.rules();
    Step s;
    const bool was = g.firing;
    g.firing = trigger && !g.hot;
    if (r.spin_fire > 0) {
        g.spin += g.firing ? r.spin_up * dt : -r.spin_down * dt;
        g.spin = fminf(r.spin_fire, fmaxf(0.f, g.spin));
    }
    const bool ready = g.firing && g.spin >= r.spin_fire;
    // The minigun warms only while it shoots, the 50-calibre while its trigger is held.
    g.heat += (r.spin_fire > 0 ? ready : g.firing) ? dt / r.heat_time : -dt / r.cool_time;
    g.heat = fminf(1.f, fmaxf(0.f, g.heat));
    if (g.heat >= 1.f && !g.hot) {
        g.hot = s.overheated = true;
        g.firing = false;
    } else if (g.heat <= 0.f) {
        g.hot = false;
    }
    if (g.next_shot > 0) g.next_shot -= dt;
    if (ready && g.firing) {
        while (g.next_shot <= 0) {
            ++s.shots;
            g.next_shot += 1.f / r.rate;
        }
    } else if (g.next_shot < 0) {
        g.next_shot = 0;
    }
    s.started = g.firing && !was;
    s.stopped = was && !g.firing;
    return s;
}

// The gun a survivor with their eye there and looking that way would take, or -1. [Est] from behind
// it, looking at it within about 45 degrees (the game's own check is not read in full).
inline int find(const Gun* guns, int count, const float eye[3], const float fwd[3]) {
    int best = -1;
    float best_d = kUseRange;
    for (int i = 0; i < count; ++i) {
        const float d[3] = {guns[i].pos[0] - eye[0], guns[i].pos[1] - eye[1], guns[i].pos[2] + 40.f - eye[2]};
        const float len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        if (len > best_d || len < 1e-3f) continue;
        if ((d[0] * fwd[0] + d[1] * fwd[1] + d[2] * fwd[2]) / len < 0.7f) continue;
        const float y = guns[i].yaw0 * 3.14159265f / 180.f;
        if (d[0] * cosf(y) + d[1] * sinf(y) < 0.f) continue;  // in front of it
        best = i;
        best_d = len;
    }
    return best;
}

// The gun the body at `feet` holds (it stands by it): the nearest, or -1.
inline int nearest(const Gun* guns, int count, const float feet[3]) {
    int best = -1;
    float best_d = kUseRange * kUseRange;
    for (int i = 0; i < count; ++i) {
        const float dx = guns[i].pos[0] - feet[0], dy = guns[i].pos[1] - feet[1], dz = guns[i].pos[2] - feet[2];
        const float d = dx * dx + dy * dy + dz * dz;
        if (d < best_d) {
            best_d = d;
            best = i;
        }
    }
    return best;
}

}  // namespace mgun
