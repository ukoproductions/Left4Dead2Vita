// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.45: the survivor bots' decisions (the other three survivors). Clean-room from the game's
// own tuning: every range and speed is a [Bin] sb_* / survivor_* default from server.dll, with
// its help text where the binary has one. Platform-independent; host-tested (survivor_bot_test).
#pragma once

#include <stdint.h>

namespace sbot {

struct Tuning {
    // [Bin] sb_separation_range "Desired distance between Survivors".
    float separation_range = 200.f;
    // [Bin] sb_neighbor_range "How close a friend needs to be to feel safe".
    float neighbor_range = 300.f;
    // [Bin] sb_separation_danger_min_range "A Survivor teammate this far away is straying from
    // the group"; sb_separation_danger_max_range "... needs to be gathered back into the group".
    float danger_min_range = 200.f;
    float danger_max_range = 600.f;
    // [Bin] threat ranges: sb_threat_very_close_range 150, sb_threat_close_range "Very close
    // range for threats" 150, sb_threat_medium_range "Too close for comfort, even when neutral"
    // 300, sb_threat_far_range "Close enough to be a threat if near several other threats" 600,
    // sb_threat_very_far_range "Too far to be a threat, even for boss infected" 1500.
    float threat_very_close = 150.f;
    float threat_close = 150.f;
    float threat_medium = 300.f;
    float threat_far = 600.f;
    float threat_very_far = 1500.f;
    // [Bin] aim turn rates (degrees a second): sb_combat_saccade_speed, sb_normal_saccade_speed.
    float combat_saccade_speed = 1000.f;
    float normal_saccade_speed = 350.f;
    // [Bin] sb_min_attention_notice_time: a new threat is noticed after this long.
    float notice_time = 0.5f;
    // [Bin] sb_revive_friend_distance, survivor_revive_duration.
    float revive_friend_distance = 125.f;
    float revive_duration = 5.f;
    // [Bin] defibrillator_use_duration.
    float defib_duration = 3.f;
    // [Bin] sb_path_lookahead_range: how far along its path a bot steers toward.
    float path_lookahead = 200.f;
    // [Bin] sb_max_battlestation_range_from_human / sb_battlestation_give_up_range_from_human,
    // and sb_enforce_proximity_range (a bot this far from the human is brought back).
    float max_range_from_human = 750.f;
    float enforce_proximity_range = 1500.f;
    // [Bin] sb_enforce_proximity_lookat_timeout: seconds out of the human's sight before that.
    float enforce_proximity_timeout = 10.f;
    // v0.48 [Bin] sb_allow_leading: bots may walk ahead of the humans (0, they may not).
    bool allow_leading = false;
    // v0.48 [Bin] the bots move on toward the end saferoom once a human or the bot is within
    // this much flow of it (a constant in the game's move-on test).
    float move_on_flow = 1500.f;
    // v0.48 [Bin] sb_reachability_cache_lifetime: seconds a "can I walk there" answer is kept.
    float reachability_cache_lifetime = 3.f;
    // v0.48 [Bin] sb_close_threat_range is 200; a common infected only makes a bot back off when
    // it is rushing within 36 units and five or more are in sight within 500 (then within 125).
    float common_danger_close = 36.f;
    float common_danger_range = 125.f;
    int common_danger_crowd = 5;
    // v0.48 [Bin] sb_battlestation_give_up_range_from_human, sb_battlestation_human_hold_time,
    // sb_min_orphan_time_to_cover.
    float battlestation_give_up_range = 1500.f;
    float battlestation_hold_time = 4.f;
    float min_orphan_time = 1.f;
    // v0.49 [Bin] sb_temp_health_consider_factor, sb_toughness_buffer.
    float temp_health_consider = 0.5f;
    float toughness_buffer = 15.f;
    float common_danger_crowd_range = 500.f;
};

// Turns angle `cur` toward `want` (degrees, any range) by at most `speed` x `dt`; the result is
// in -180..180.
float saccade(float cur, float want, float speed, float dt);

// Following the human: a bot standing still sets off once its leader is farther than
// neighbor_range ("how close a friend needs to be to feel safe") and stops again inside
// separation_range ("desired distance between Survivors").
bool want_follow(float dist, bool moving, const Tuning& t);

// v0.49 [Bin] whether a common infected is dangerous to one survivor (the bot itself or a
// teammate), from the survivor bots' threat test. `dist` is from the infected to that
// survivor; `calm` that it is not yet after anyone; `crowd` the other known infected within
// 250 units of it (counting stops at 3). The answer is "if the survivor can see it" (true)
// or "no" (false): the caller traces only on true.
//  - after someone: dangerous when seen, at any range;
//  - calm, within sb_threat_medium_range (300, "too close for comfort, even when neutral"):
//    dangerous when seen;
//  - calm, out to sb_threat_far_range (600, "close enough to be a threat if near several
//    other threats"): only with 3 or more other infected within 250 of it, then when seen;
//  - calm and farther: not dangerous.
bool common_dangerous_if_seen(float dist, bool calm, int crowd, const Tuning& t);
constexpr float kThreatCrowdRange = 250.f;  // [Bin]
constexpr int kThreatCrowd = 3;             // [Bin]

// v0.65.0 how a survivor's body stands under its view: [SDK] the multiplayer animation state with
// [Bin] L4D2's own numbers (CTerrorPlayerAnimState). The model faces where the feet do. At a run
// the feet go with the movement (or against it, running backwards) and the body and the head turn
// from there to the aim; standing they stay put until the aim is 90 degrees off, or has rested for
// 2 s (mp_facefronttime), and then turn after it (mp_feetmaxyawrate 100 a second, twice that
// moving).
struct Body {
    float feet = 0;                            // the model's yaw
    float body_yaw = 0, head_yaw = 0;          // pose parameters of the same names
    float body_pitch = 0, head_pitch = 0;
    float move_x = 0, move_y = 0;              // the legs' blend: 1 = the stance's full speed

    struct In {
        float eye_yaw = 0, eye_pitch = 0;
        float vel[3] = {0, 0, 0};
        float top_speed = 0;   // the most this stance goes: running, walking 85, crouched 75
        bool down = false;     // incapacitated: the feet stay where they fell
        bool square = false;   // the body faces the view (a ladder, a swing, a mounted gun)
        float now = 0, dt = 0;
    };
    void update(const In& in);
    // Standing square to `yaw` (a spawn, a special holding it).
    void face(float yaw) {
        feet = goal = yaw;
        body_yaw = head_yaw = 0;
        set = false;
    }

private:
    bool set = false;
    float goal = 0, eye_was = 0, turned_at = 0;
};

}  // namespace sbot
