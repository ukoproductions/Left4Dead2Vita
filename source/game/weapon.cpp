// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "weapon.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "kv_text.h"

namespace weapon {

bool parse_script(const char* text, size_t size, Script* out) {
    std::vector<kvt::Node> root;
    kvt::KvLexer lx(text, text + size);
    kvt::parse_block(lx, root, 0);
    const kvt::Node* wd = nullptr;
    for (const kvt::Node& n : root)
        if (n.block && strcasecmp(n.key.c_str(), "WeaponData") == 0) wd = &n;
    if (!wd) return false;
    for (const kvt::Node& k : wd->kids) {
        if (k.block) continue;
        const char* key = k.key.c_str();
        const float f = static_cast<float>(atof(k.value.c_str()));
        if (!strcasecmp(key, "Damage")) out->damage = f;
        else if (!strcasecmp(key, "Range")) out->range = f;
        else if (!strcasecmp(key, "RangeModifier")) out->range_modifier = f;
        else if (!strcasecmp(key, "Bullets")) out->bullets = atoi(k.value.c_str());
        else if (!strcasecmp(key, "primary_ammo")) {
            static const char* const kWound[] = {"AMMO_TYPE_PISTOL_MAGNUM", "AMMO_TYPE_ASSAULTRIFLE", "AMMO_TYPE_MINIGUN", "AMMO_TYPE_M60",
                                                 "AMMO_TYPE_SHOTGUN", "AMMO_TYPE_AUTOSHOTGUN", "AMMO_TYPE_HUNTINGRIFLE", "AMMO_TYPE_SNIPERRIFLE"};
            out->wound_ammo = false;
            for (const char* w : kWound) out->wound_ammo = out->wound_ammo || !strcasecmp(k.value.c_str(), w);
            out->magnum = !strcasecmp(k.value.c_str(), kWound[0]);
            out->heavy_ammo = !strcasecmp(k.value.c_str(), "AMMO_TYPE_M60") || !strcasecmp(k.value.c_str(), "AMMO_TYPE_MINIGUN");
            out->sniper_ammo = !strcasecmp(k.value.c_str(), "AMMO_TYPE_HUNTINGRIFLE") || !strcasecmp(k.value.c_str(), "AMMO_TYPE_SNIPERRIFLE");
            out->push = !strcasecmp(k.value.c_str(), "AMMO_TYPE_SMG") ? 2000.f : !strncasecmp(k.value.c_str(), "AMMO_TYPE_SHOTGUN", 17) || !strcasecmp(k.value.c_str(), "AMMO_TYPE_AUTOSHOTGUN") ? 800.f : 2400.f;
            out->buckshot_ammo = !strcasecmp(k.value.c_str(), "AMMO_TYPE_SHOTGUN") || !strcasecmp(k.value.c_str(), "AMMO_TYPE_AUTOSHOTGUN");
        }
        else if (!strcasecmp(key, "GainRange")) out->gain_range = f;
        else if (!strcasecmp(key, "PenetrationNumLayers")) out->penetration_layers = atoi(k.value.c_str());
        else if (!strcasecmp(key, "PenetrationPower")) out->penetration_power = f;
        else if (!strcasecmp(key, "PenetrationMaxDistance")) out->penetration_max_distance = f;
        else if (!strcasecmp(key, "CharacterPenetrationMaxDistance")) out->character_penetration_max_distance = f;
        else if (!strcasecmp(key, "CycleTime")) out->cycle_time = f;
        else if (!strcasecmp(key, "MusicDynamicSpeed")) out->music_speed = f;
        else if (!strcasecmp(key, "clip_size")) out->clip_size = atoi(k.value.c_str());
        else if (!strcasecmp(key, "ReloadDuration")) out->reload_duration = f > 0 ? f : 0;
        else if (!strcasecmp(key, "DeployDuration")) out->deploy = f;
        else if (!strcasecmp(key, "VerticalPunch")) out->vertical_punch = f;
        else if (!strcasecmp(key, "PelletScatterPitch")) out->scatter_pitch = f;
        else if (!strcasecmp(key, "PelletScatterYaw")) out->scatter_yaw = f;
        else if (!strcasecmp(key, "SpreadPerShot")) out->spread_per_shot = f;
        else if (!strcasecmp(key, "MaxSpread")) out->max_spread = f;
        else if (!strcasecmp(key, "SpreadDecay")) out->spread_decay = f;
        else if (!strcasecmp(key, "MinDuckingSpread")) out->min_ducking = f;
        else if (!strcasecmp(key, "MinStandingSpread")) out->min_standing = f;
        else if (!strcasecmp(key, "MinInAirSpread")) out->min_in_air = f;
        else if (!strcasecmp(key, "MaxMovementSpread")) out->max_movement = f;
        else if (!strcasecmp(key, "MaxPlayerSpeed")) out->max_player_speed = f;
        else if (!strcasecmp(key, "WeaponType")) out->semi_auto = strcasecmp(k.value.c_str(), "pistol") == 0;
        else if (!strcasecmp(key, "viewmodel")) snprintf(out->viewmodel, sizeof out->viewmodel, "%s", k.value.c_str());
        else if (!strcasecmp(key, "MuzzleFlashEffect_1stPerson"))
            snprintf(out->muzzle_flash_fp, sizeof out->muzzle_flash_fp, "%s", k.value.c_str());
        else if (!strcasecmp(key, "MuzzleFlashEffect_3rdPerson"))
            snprintf(out->muzzle_flash_tp, sizeof out->muzzle_flash_tp, "%s", k.value.c_str());
        else if (!strcasecmp(key, "EjectBrassEffect")) snprintf(out->brass, sizeof out->brass, "%s", k.value.c_str());
    }
    return true;
}

void take_upgrade(State* s, int kind, int clip_size, int most_carried, bool m60) {
    if (kind < 1 || clip_size <= 0) return;
    const int old = s->upgrade ? s->upgrade_left : 0;
    if (old > 0) s->clip = m60 ? old : s->clip > old ? s->clip - old : 0;
    s->upgrade = kind;
    if (m60) {
        s->upgrade_left = s->clip;
        return;
    }
    if (s->reserve >= 0) {
        const int all = s->reserve + s->clip, most = most_carried + clip_size;
        s->reserve = most_carried >= 0 && all > most ? most : all;
    }
    s->clip = s->upgrade_left = clip_size;
}

const char* anim_activity(Anim a) {
    switch (a) {
        case Anim::Deploy: return "ACT_VM_DEPLOY";
        case Anim::Idle: return "ACT_VM_IDLE";
        case Anim::Fire: return "ACT_VM_PRIMARYATTACK";
        case Anim::FireLast: return "ACT_VM_DRYFIRE";  // [Data] v_pistolA: fire_last_layer's activity
        case Anim::Reload: return "ACT_VM_RELOAD";
        case Anim::ReloadEmpty: return "ACT_VM_RELOAD_EMPTY";
        case Anim::Shove: return "ACT_VM_MELEE";
        case Anim::ReloadLoop: return "ACT_VM_RELOAD_LOOP";
        case Anim::ReloadEnd: return "ACT_VM_RELOAD_END";
        case Anim::None: break;
    }
    return "";
}

bool reloading(const State& s) { return s.reload_done >= 0; }

int clip_cap(const State& s, const Script& w) { return w.clip_size * (s.dual ? 2 : 1); }

void deploy(State* s, const Script& w, Events* ev) {
    *ev = Events();
    if (s->clip < 0) s->clip = clip_cap(*s, w);  // [Ours] a gun keeps its clip when put away
    s->reload_done = -1;
    s->shell_phase = 0;
    s->shell_cancel = false;
    s->burst_left = 0;  // [Bin] putting the gun away ends a burst
    s->next_attack = s->now + w.deploy;
    s->next_shove = s->now + w.deploy;
    s->spread = 0;  // v1.0.6 [Bin] 0x103e7eb1
    ev->anim = Anim::Deploy;
}

// [Bin] server.dll's damage-at-distance routine (0x103c4800), in our words.
float damage_at(const Script& w, float distance) {
    if (distance <= 0) return w.damage;
    float f = powf(w.range_modifier, distance * 0.002f);
    if (w.gain_range > 0 && distance > w.gain_range) {
        if (distance > w.range) return 0.f;
        f *= powf(1.f - (distance - w.gain_range) / (w.range - w.gain_range), 0.8f);
    }
    return w.damage * f;
}

float wanted_spread(const Script& w, const Stance& s) {
    if (s.view < 1.f) return 0.f;  // [Bin] the angles' quotient is a whole number there
    const float still = !s.on_ground ? w.min_in_air : s.ducked && !s.down ? w.min_ducking : w.min_standing;
    const float moving = !s.on_ground ? 1.f : fminf(s.speed, 220.f) * (s.ducked ? 0.5f : 0.75f) / 220.f;
    float to = still + (w.max_movement - still) * moving;
    if (s.down && !w.magnum) to += kDownSpread;
    if (s.dragged) to += kDraggedSpread;
    return s.laser ? to * kLaserSpread : to;
}

void settle_spread(float* spread, const Script& w, const Stance& s, float dt) {
    const float to = wanted_spread(w, s);
    // The game does it once a step; the same after any other length of time.
    const float left = powf(fmaxf(1.f - w.spread_decay / kClock, 0.f), dt * kClock);
    *spread = fmaxf(0.f, fminf(to + (*spread - to) * left, 90.f));
}

void widen_by_shot(float* spread, const Script& w, const Stance& s) {
    *spread = fminf(*spread + w.spread_per_shot * s.view * (s.laser ? kLaserSpread : 1.f), w.max_spread);
}

void widen_by_shove(float* spread, const Script& w) { *spread = fminf(*spread + w.min_in_air, w.max_spread); }

void update(State* s, const Script& w, const ShoveTuning& st, const Input& in, float dt, Events* ev) {
    *ev = Events();
    s->now += dt;
    Stance stance;
    stance.speed = in.speed;
    stance.on_ground = !in.in_air;
    stance.ducked = in.ducking;
    stance.down = in.down;
    stance.dragged = in.dragged;
    stance.laser = s->laser;
    stance.view = in.view;
    settle_spread(&s->spread, w, stance, dt);

    // Reload finishing. [SDK] the next attack waits for the reload sequence; the viewmodel then
    // goes back to its idle by itself once the sequence has played to its end (v0.47: no idle
    // is forced here, which could cut the end of the reload short).
    if (reloading(*s) && s->now >= s->reload_done) {
        const int cap = clip_cap(*s, w);
        if (s->shell_phase == 0) {
            // v0.44: from the reserve ([Bin] ammo_*_max; -2 never runs out).
            int need = cap - s->clip;
            if (s->reserve >= 0 && need > s->reserve) need = s->reserve;
            s->clip += need > 0 ? need : 0;
            if (s->reserve >= 0) s->reserve -= need > 0 ? need : 0;
            s->reload_done = -1;
        } else if (s->shell_phase == 1) {  // the start is over: the first shell goes in
            s->shell_phase = 2;
            s->reload_done = s->now + w.reload_duration;
            ev->anim = Anim::ReloadLoop;
        } else if (s->shell_phase == 2) {  // a shell is in
            if (s->clip < cap && s->reserve != 0) {
                ++s->clip;
                if (s->reserve > 0) --s->reserve;
            }
            if (s->clip >= cap || s->reserve == 0 || s->shell_cancel) {
                s->shell_phase = 3;
                s->reload_done = s->now + s->reload_end_time;
                ev->anim = Anim::ReloadEnd;
            } else {
                s->reload_done += w.reload_duration;
            }
        } else {  // the end is over
            s->shell_phase = 0;
            s->shell_cancel = false;
            s->reload_done = -1;
        }
    }

    // Shove (allowed during a reload, which carries on [Ours]).
    const bool shove_press = in.shove && !s->shove_was_down;
    s->shove_was_down = in.shove;
    if (shove_press && s->now >= s->next_shove) {
        s->next_shove = s->now + st.interval;
        if (s->next_attack < s->now + st.duration) s->next_attack = s->now + st.duration;
        ev->shove = true;
        widen_by_shove(&s->spread, w);  // v1.0.6
        if (!reloading(*s)) ev->anim = Anim::Shove;
    }

    // Fire.
    const bool press = in.fire && !s->fire_was_down;
    s->fire_was_down = in.fire;
    const bool want = w.semi_auto ? press : in.fire;
    // v0.47: [SDK] fire during a shotgun's reload, with shells in it, ends the reload after the
    // shell being loaded (its end sequence, then the shot).
    if (press && s->shell_phase == 2 && s->clip > 0) s->shell_cancel = true;
    // v0.50.1 [Bin] a burst gun: a pull starts a burst (not before burst_next); its other shots
    // follow by themselves. A reload or the clip running dry ends it.
    bool go = want;
    if (w.burst > 0) {
        if (reloading(*s) || s->clip <= 0) s->burst_left = 0;
        go = s->burst_left > 0 || (in.fire && s->now >= s->burst_next);
    }
    if (go && !reloading(*s) && s->now >= s->next_attack && s->clip > 0) {
        if (w.burst > 0) {
            if (s->burst_left <= 0) {
                s->burst_left = w.burst;
                s->burst_next = s->now + kBurstInterval;
            }
            --s->burst_left;
        }
        --s->clip;
        s->next_attack = s->now + (in.down ? kDownCycle : w.cycle_time);
        ev->shots = w.bullets;
        ev->spread = s->spread;
        ev->punch = w.vertical_punch;
        ev->anim = s->clip == 0 ? Anim::FireLast : Anim::Fire;
        widen_by_shot(&s->spread, w, stance);
    }

    // Reload: on request with a part-used clip, or by itself once the clip is empty and the last
    // shot's cycle is over [Ours: the game reloads an empty gun automatically].
    const bool has_ammo = s->reserve != 0;
    const bool want_reload = (in.reload && s->clip < clip_cap(*s, w)) || (s->clip == 0 && s->now >= s->next_attack);
    if (want_reload && has_ammo && w.clip_size > 0 && !reloading(*s) && s->now >= s->next_attack) {
        const bool empty = s->clip == 0;
        if (w.reload_duration > 0) {
            s->shell_phase = 1;
            s->shell_cancel = false;
            s->reload_done = s->now + s->reload_start_time;
            ev->anim = Anim::Reload;
        } else {
            s->reload_done = s->now + (empty ? s->reload_empty_time : s->reload_time) * (in.down ? kDownReload : 1.f);
            ev->anim = empty ? Anim::ReloadEmpty : Anim::Reload;
        }
    }
}

bool check_toss(const float from[3], const float to[3], float height_ratio, float gravity, TraceFn trace, void* ctx, float vel[3]) {
    vel[0] = vel[1] = vel[2] = 0;
    if (to[2] - from[2] > 500.f) return false;  // too high
    // The midpoint, raised to the ceiling above it (at most 500), then capped by the ratio.
    float mid[3] = {(from[0] + to[0]) * 0.5f, (from[1] + to[1]) * 0.5f, (from[2] + to[2]) * 0.5f};
    const float up[3] = {mid[0], mid[1], mid[2] + 500.f};
    float end[3];
    const float f = trace ? trace(ctx, mid, up, end) : 1.f;
    if (trace) memcpy(mid, end, sizeof mid);
    else mid[2] = up[2];  // no world: open sky
    if (f < 1.f) mid[2] -= 15.f;  // under the ceiling
    const float dx = to[0] - from[0], dy = to[1] - from[1], dz = to[2] - from[2];
    const float len = sqrtf(dx * dx + dy * dy + dz * dz);
    const float high = from[2] > to[2] ? from[2] : to[2];
    if (height_ratio >= 0 && mid[2] - high > height_ratio * len) mid[2] = high + height_ratio * len;
    if (mid[2] < from[2] || mid[2] < to[2]) return false;
    const float t1 = sqrtf((mid[2] - from[2]) / (0.5f * gravity));
    const float t2 = sqrtf((mid[2] - to[2]) / (0.5f * gravity));
    if (t1 < 0.1f) return false;  // too close
    vel[0] = dx / (t1 + t2);
    vel[1] = dy / (t1 + t2);
    vel[2] = gravity * t1;
    return true;
}

}  // namespace weapon
