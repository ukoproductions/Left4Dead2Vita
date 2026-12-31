// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Task 14c: sequence playback for one character instance. Platform-independent (no GL, no
// file I/O, no allocation), host-tested in chr_test.
//
// What comes from the model data, interpreted as the engine does:
//   - activity -> sequence: weighted random choice among the sequences tagged with the
//     activity, weight |activity_weight| (SelectWeightedSequence)
//   - playback rate: the blended grid's fps / (frames - 1) (Studio_CPS), looping or clamped
//   - ground speed: the sequences' movement data, blended over the grid (Studio_SeqVelocity)
//   - animation events at their cycle, fired once when playback crosses them
//   - cross-fades: a new sequence fades in over its fade_in time over the previous pose
// What is ours: which activity to play when (see source/game/infected.h), and that a
// cross-fade keeps one previous sequence (a third change mid-fade drops the oldest).
#pragma once

#include <stdint.h>

#include "pose.h"

namespace anim {

constexpr int kMaxRigLibs = 4;

// A body bound to its animation libraries. Shared by every instance of a model.
struct Rig {
    const vchrfmt::VchrView* body = nullptr;
    const vchrfmt::VanmView* lib[kMaxRigLibs] = {};
    int16_t map[kMaxRigLibs][kMaxBones] = {};
    int lib_count = 0;
    // Binds `body` to `libs` by bone name; returns false if no library binds or a skeleton is
    // larger than kMaxBones / a library has more than kMaxPoseParams pose parameters.
    bool init(const vchrfmt::VchrView& body, const vchrfmt::VanmView* const* libs, int count);
};

struct SeqRef {
    int8_t lib = -1;
    int16_t seq = -1;
    bool valid() const { return lib >= 0 && seq >= 0; }
    bool operator==(const SeqRef& o) const { return lib == o.lib && seq == o.seq; }
};

// xorshift32; state must be non-zero.
uint32_t next_random(uint32_t* state);

// Number of sequences tagged with `activity` (exact name) across the rig's libraries.
int count_activity(const Rig& rig, const char* activity);
// Weighted random pick among them (invalid SeqRef if none).
SeqRef select_weighted(const Rig& rig, const char* activity, uint32_t* rng);
// The same among those that also carry an event named `tag` (e.g. "AE_HIT_HEAD_FRONT").
SeqRef select_weighted_tagged(const Rig& rig, const char* activity, const char* tag, uint32_t* rng);
// Sequence by label (first library that has it).
SeqRef find_sequence(const Rig& rig, const char* label);
// v0.48: a viewmodel's sequence for a generic activity. [Data] the game's viewmodels name the
// same moves differently:
// - with a family suffix: v_huntingrifle's ACT_VM_PRIMARYATTACK_SNIPER, v_painpills'
//   ACT_VM_DEPLOY_PAINPILLS;
// - as the melee weapons' ACT_VM_DRAW (deploy) and ACT_VM_SECONDARYATTACK (shove);
// - with only the layered copy tagged: v_sniper_military's "fire" sequence has no activity,
//   its "fire_layer" has ACT_VM_PRIMARYATTACK_LAYER.
// Tries, in order:
// 1. the activity as named, then with `family` appended ("" for none);
// 2. the same with its alias (DEPLOY/DRAW, MELEE/SECONDARYATTACK, RELOAD_EMPTY/RELOAD,
//    DRYFIRE/PRIMARYATTACK);
// 3. the full sequence that a tagged "<label>_layer" was made from.
SeqRef select_viewmodel(const Rig& rig, const char* activity, const char* family, uint32_t* rng);
// [Data] the family suffix of a viewmodel without a plain ACT_VM_IDLE ("_SNIPER" for
// ACT_VM_IDLE_SNIPER); empty when it has one.
void viewmodel_family(const Rig& rig, char* out, size_t n);

// v1.0.1 [SDK] STUDIO_DELTA: only what it adds to a pose; on its own it is no pose.
inline bool additive(const Rig& rig, SeqRef s) { return s.valid() && (rig.lib[s.lib]->sequences[s.seq].flags & vchrfmt::VANMS_DELTA) != 0; }

// Root motion of a single-animation sequence at `cycle` (model space, units; +X forward): the
// animation's movement pieces, each interpolated with its start and end speeds (the engine's
// Studio_AnimPosition). `end` (optional) gets the position at cycle 1. False if it has none.
bool root_motion(const Rig& rig, SeqRef s, float cycle, float out[3], float end[3] = nullptr);

// v0.66.6 [SDK] Studio_SeqMovement: how far the sequence carries the body from cycle `from` to `to` (either
// may lie past 1: a looping clip goes on), in the body's own axes as it stood at `from`, and by how many
// degrees it turns it (to the left). The grid's cells are blended. False when it moves nobody.
bool movement(const Rig& rig, SeqRef s, const float* params, float from, float to, float delta[3], float* turn);

// Ground speed (units/s) of a sequence at the given pose parameters: the grid cells' total
// planar movement over their duration, blended with the grid weights. 0 for in-place sequences.
float ground_speed(const Rig& rig, SeqRef s, const float* params);

// Receives events as they fire. `name` is the event name ("" for old numeric events, see id).
struct EventSink {
    virtual void on_event(const char* name, int32_t id, const char* options) = 0;
    virtual ~EventSink() {}
};

class Animator {
public:
    void reset(const Rig* rig);
    // Pose parameter by name on every library that has it (actual units).
    void set_param(const char* name, float value);
    const float* params(int lib) const { return params_[lib]; }

    // Starts `s` at cycle 0, cross-fading from what is playing (no fade if nothing was).
    void play(SeqRef s);
    // Advances time; fires the current sequence's events crossed in (old, new] cycle.
    void advance(float dt, EventSink* sink);
    // Current sequence is not looping and has reached its end.
    bool finished() const;
    bool looping() const;
    // The composed local pose (bind pose, previous sequence, current faded in on top).
    // `scratch`: this thread's posing memory (null: the shared default, one thread only).
    void pose(Pose* out, PoseScratch* scratch = nullptr) const;
    // v1.1.0 pose() gives what it gave when this was `o`: all it is made of is the same. A sequence in which nothing moves may
    // be anywhere in its cycle.
    bool poses_as(const Animator& o) const;

    // Gesture slot (the engine's gesture layers): a sequence composed on top of the main one at
    // full weight, with its own cycle, dropped when a non-looping one ends. Used for wrapper
    // sequences whose own bone weights are all zero and whose motion is in their layers (e.g.
    // ACT_TERROR_ATTACK: commons' Melee_Moving*, the hunter's Melee_0*).
    void play_gesture(SeqRef s);
    void stop_gesture() { gest_ = Slot(); }
    // v0.65.0 a second one under it (a fidget, a landing): [SDK] each kind of gesture has a slot of
    // its own, so a reload goes on through a landing.
    void play_aside(SeqRef s) {
        if (!rig_ || !s.valid()) return;
        aside_.ref = s;
        aside_.cycle = 0;
    }
    void stop_aside() { aside_ = Slot(); }
    bool aside_active() const { return aside_.ref.valid(); }
    float aside_cycle() const { return aside_.cycle; }
    // v0.63.0 a spoken scene's gesture, on top of all that: its cycle and weight are the scene's
    // ([SDK] CBaseFlex::ProcessGestureSceneEvent). Invalid: none. It does not fire events.
    void set_scene_gesture(SeqRef s, float cycle, float weight) {
        scene_.ref = s;
        scene_.cycle = cycle;
        scene_weight_ = weight;
    }
    // Playback-rate multiplier for the main sequence (the engine's m_flPlaybackRate), e.g. to
    // match a run cycle to a movement speed. 1 by default; reset() restores it.
    void set_rate(float r) { rate_ = r; }
    float rate() const { return rate_; }
    bool gesture_active() const { return gest_.ref.valid(); }
    SeqRef gesture() const { return gest_.ref; }

    SeqRef current() const { return cur_.ref; }
    float cycle() const { return cur_.cycle; }
    // v0.61.0 multiplayer: a sequence from the network is checked against this rig first; the
    // cycles are set as the host had them.
    bool valid_ref(SeqRef s) const {
        return rig_ && s.lib >= 0 && s.lib < rig_->lib_count && rig_->lib[s.lib] && s.seq >= 0 &&
               static_cast<uint32_t>(s.seq) < rig_->lib[s.lib]->header->sequences.count;
    }
    void set_cycle(float c) { cur_.cycle = c < 0 ? 0 : c > 1 ? 1 : c; }
    float gesture_cycle() const { return gest_.cycle; }
    void set_gesture_cycle(float c) { gest_.cycle = c < 0 ? 0 : c > 1 ? 1 : c; }
    float fade() const { return fade_len_ > 0 ? fade_t_ / fade_len_ : 1.f; }  // 0..1 (1 = done)
    float ground_speed() const;  // of the current sequence
    // v0.66.6 [SDK] CBaseAnimating::GetIntervalMovement: what the current sequence does in the next `dt` seconds.
    bool movement(float dt, float delta[3], float* turn) const;
    float cycle_rate() const;    // v0.63.5 cycles a second of the current sequence (with the rate)

private:
    struct Slot {
        SeqRef ref;
        float cycle = 0;
    };
    void step(Slot& s, float dt) const;
    void fire(const Slot& s, float old, EventSink* sink) const;
    bool slot_looping(const Slot& s) const;
    const Rig* rig_ = nullptr;
    Slot cur_, prev_, gest_, aside_, scene_;
    float scene_weight_ = 0;
    float fade_t_ = 0, fade_len_ = 0, rate_ = 1.f;
    float params_[kMaxRigLibs][kMaxPoseParams] = {};
};

}  // namespace anim
