// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.62.8 The mounted guns: prop_mounted_machine_gun (the 50-calibre) and prop_minigun /
// prop_minigun_l4d1 (the minigun).
//
// [Bin] server.dll CPropMountedGun and CPropMinigun. A survivor who uses one aims it with their
// view inside its arc ([Data] its MaxYaw, MinPitch, MaxPitch), and lets go by using it again, or,
// from half a second after taking it, by moving or shoving. Firing heats it; at full heat it stops
// until it is cold again.
//   50-calibre: a shot when an eighth of a second is over, looked at every twentieth (about 7.5 a second); 50 damage,
//   from the eye along the gun, up to 1 degree off; hot after 15 s, cold after 60.
//   Minigun: spins up for a second first, then thinks five times a second, five bullets each time. v1.1.0 A bullet has no line:
//   whoever is within 7 degrees of it, in sight, is hit one time in four, for 32 (0x103d7da0). If nobody was hit the last of the
//   five flies: up to 3.5 degrees off, 320 to what it meets. Hot after 20 s, cold after 3; it slows down over nearly 4.
//   What one sees of it is the client's own (client.dll 0x103014b0): `Show`; and hears, one sound that goes on: `hum`.
#pragma once

#include <math.h>
#include <stdint.h>
#include <strings.h>

namespace mgun {

struct Rules {
    float rate;                // shots a second
    float damage, spread;      // per shot; degrees
    float heat_time, cool_time;
    float spin_up, spin_down, spin_fire;  // speed gained and lost a second, speed needed (0: none)
};
constexpr Rules k50Cal{7.5f, 50.f, 1.f, 15.f, 60.f, 0.f, 0.f, 0.f};
constexpr Rules kMinigun{5.f, 32.f, 3.5f, 20.f, 3.f, 15.f, 4.f, 15.f};  // its shots are thinks
constexpr int kBullets = 5;             // a think of the minigun
constexpr float kConeCos = 0.99254615f; // z_minigun_spread 7
constexpr int kLuck = 25;               // RandomInt(0, 100) at most this: hit
constexpr float kReach = 10000.f, kStray = 320.f;
constexpr float kAimSpread = 3.5f;      // what the crosshair shows, at either gun (client.dll 0x102fa5c0)
constexpr float kRange = 16384.f;
constexpr float kHoldTime = 0.5f;   // mounted_gun_mount_cooldown_time
constexpr float kUseRange = 96.f;   // player_use_radius

struct Gun {
    int entity = -1;
    bool minigun = false;
    float pos[3] = {0, 0, 0};
    float yaw0 = 0, pitch0 = 0;      // where it points at rest
    float roll0 = 0;
    float max_yaw = 90, min_pitch = -30, max_pitch = 60;
    float aim_yaw = 0, aim_pitch = 0;  // now, from there
    float want_yaw = 0, want_pitch = 0;  // v1.1.0 where its user looks
    float heat = 0, spin = 0, next_shot = 0;
    bool hot = false, firing = false;
    const Rules& rules() const { return minigun ? kMinigun : k50Cal; }
};

struct Step {
    int shots = 0;                          // the 50-calibre's; the minigun's thinks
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
    g.want_yaw = fminf(g.max_yaw, fmaxf(-g.max_yaw, wrap(*yaw - g.yaw0)));
    g.want_pitch = fminf(g.max_pitch, fmaxf(g.min_pitch, wrap(*pitch - g.pitch0)));
    *yaw = g.yaw0 + g.want_yaw;
    *pitch = g.pitch0 + g.want_pitch;
}

// v1.1.0 [Bin] 0x103dcc30: it turns there at 1000 degrees a second, and back to where it rests at 50 once nobody has it.
inline void turn(Gun& g, bool manned, float dt) {
    if (!manned) g.want_yaw = g.want_pitch = 0;
    const float most = (manned ? 1000.f : 50.f) * dt;
    g.aim_yaw += fminf(most, fmaxf(-most, g.want_yaw - g.aim_yaw));
    g.aim_pitch += fminf(most, fmaxf(-most, g.want_pitch - g.aim_pitch));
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

// v1.1.0 Whether a bullet of the minigun's may hit somebody who stands from `a` (feet) to `b` (eye): the place on that line
// nearest to the bullet's way is inside the cone and in reach. `at`: that place.
inline bool in_cone(const float from[3], const float dir[3], const float a[3], const float b[3], float at[3]) {
    float u[3], w[3], uu = 0, ud = 0, uw = 0, dw = 0;
    for (int k = 0; k < 3; ++k) {
        u[k] = b[k] - a[k], w[k] = a[k] - from[k];
        uu += u[k] * u[k], ud += u[k] * dir[k], uw += u[k] * w[k], dw += dir[k] * w[k];
    }
    const float den = uu - ud * ud;
    float t = den > 1e-4f ? (ud * dw - uw) / den : 0.f;
    t = fminf(1.f, fmaxf(0.f, t));
    float d2 = 0, along = 0;
    for (int k = 0; k < 3; ++k) {
        at[k] = a[k] + u[k] * t;
        d2 += (at[k] - from[k]) * (at[k] - from[k]);
        along += (at[k] - from[k]) * dir[k];
    }
    return along > 0 && d2 <= kReach * kReach && along * along >= kConeCos * kConeCos * d2;
}

// v1.1.0 What shows of a minigun that shoots: a line 3072 long about thirty times a second, somewhere in the spread; of
// those a mark on what it meets every 0.09 s at most, a tracer every 0.11, a hole every 0.5.
struct Show {
    float line = 0, puff = 0, tracer = 0, hole = 0;  // seconds until the next may be
    enum : uint8_t { kLine = 1, kPuff = 2, kTracer = 4, kHole = 8 };
    uint8_t step(bool on, float dt) {
        puff = fmaxf(0.f, puff - dt), tracer = fmaxf(0.f, tracer - dt), hole = fmaxf(0.f, hole - dt);
        if (!on) {
            line = 0;
            return 0;
        }
        if ((line -= dt) > 0) return 0;
        line = fmaxf(0.f, line + 0.033f);
        uint8_t what = kLine;
        if (puff <= 0) what |= kPuff, puff = 0.09f;
        if (tracer <= 0) what |= kTracer, tracer = 0.11f;
        if (hole <= 0) what |= kHole, hole = 0.5f;
        return what;
    }
};
constexpr float kShowReach = 3072.f;

// v1.1.0 [Bin] client.dll 0x10301140: the one sound a minigun makes, by what it does; another ends the one before it.
enum class Hum : uint8_t { None, SpinUp, Fire, SpinDown };
inline Hum hum(const Gun& g) {
    if (!g.minigun) return Hum::None;
    if (g.firing) return g.spin >= g.rules().spin_fire ? Hum::Fire : Hum::SpinUp;
    return g.spin > 0 ? Hum::SpinDown : Hum::None;
}
inline const char* sound_of(Hum h) {
    return h == Hum::SpinUp ? "Minigun.SpinUp" : h == Hum::Fire ? "Minigun.Fire" : h == Hum::SpinDown ? "Minigun.SpinDown" : "";
}

// Off an aim by a random part of `spread`, any way round. `r`, `a`: 0 to 1. Degrees.
inline void stray(float spread, float r, float a, float* pitch, float* yaw) {
    *pitch += sinf(a * 6.2831853f) * r * spread;
    *yaw += cosf(a * 6.2831853f) * r * spread;
}

// v0.66.0 [Bin] server.dll 0x103da950: nobody has it, and the survivor stands behind it: the way from
// them to it is within 45 degrees of where it points at rest. (Which gun: use_search.h.)
inline bool may_take(const Gun& g, const float feet[3]) {
    const float yaw = atan2f(g.pos[1] - feet[1], g.pos[0] - feet[0]) * 180.f / 3.14159265f;
    return fabsf(wrap(yaw - g.yaw0)) <= 45.f;
}

// v1.1.0 [Bin] While somebody has it their feet are at one spot behind it, however it turns (0x103d9440, 0x103dca10:
// z_minigun_stand_distance 36, sb_minigun_distance 30 by who they are, 0x10351210), and their eye is right above it: 54 units,
// looking down more, up to 62 (0x102ca280).
inline float reach_of(const char* who) {
    if (!who) return 1.f;
    return !strcasecmp(who, "Producer") || !strcasecmp(who, "TeenGirl") ? 0.888f : !strcasecmp(who, "Coach") ? 1.05f : !strcasecmp(who, "Mechanic") ? 0.955f : 1.f;
}
inline void stand(const Gun& g, const char* who, float feet[3]) {
    const float d = g.minigun ? 36.f : 30.f * reach_of(who), y = g.yaw0 * 3.14159265f / 180.f;
    feet[0] = g.pos[0] - cosf(y) * d, feet[1] = g.pos[1] - sinf(y) * d, feet[2] = g.pos[2];
}
inline void eye(const Gun& g, float pitch, float out[3]) {
    pitch = wrap(pitch);
    const float h = pitch > 0 ? 54.f + 8.f * pitch / 90.f : 54.f, k = 3.14159265f / 180.f;
    const float sp = sinf(g.pitch0 * k), cp = cosf(g.pitch0 * k), sy = sinf(g.yaw0 * k), cy = cosf(g.yaw0 * k), sr = sinf(g.roll0 * k), cr = cosf(g.roll0 * k);
    out[0] = g.pos[0] + h * (cr * sp * cy + sr * sy), out[1] = g.pos[1] + h * (cr * sp * sy - sr * cy), out[2] = g.pos[2] + h * cr * cp;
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
