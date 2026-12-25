// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.0 what the survivor you watch does to the picture: down, pinned, choked, covered in bile,
// on the last life, on fire, healed. Clean-room from client.dll 0x10272880 (which one, and how
// long it takes to come up), 0x10271710 and 0x1026fbc0 (the change from one to the next); the
// values are the game's scripts/postprocess.txt ([Data]). render/post_effect draws it.
//
// [Bin] The first of these that holds:
//   1. a Hunter on them or a Charger pounding them: `pounced`; down as well: towards
//      `pounced_incap` (black) as the last 150 of the 300 health drain;
//   2. hanging from a Smoker's tongue: `choked`; down as well: towards `choked_incap` over the
//      last 75;
//   3. being brought back with a defibrillator: `defibrillator`;
//   4. down (not hanging from an edge or a tongue): from `incap_1` to `incap_2` to `incap_3`
//      (black) with the health, easing off as they are being helped up;
//   5. in a Boomer's bile: `it`, easing off with the time left;
//   6. on adrenaline: `adrenaline`;
//   7. two seconds from taking pills: `pills_1`, then `pills_2`; three from being healed: `healed`
//      (added to the usual picture's values, kept in -0.3 .. 3);
//   8. on the last life: `3rd_strike`, with its colours (materials/correction/thirdstrike.raw);
//   9. the director's intensity at its height: `high_stress`;
//  10. on fire: `on_fire`;
//  11. nothing: the map's own postprocess_controller, or `default`.
// [Ours] For 11 the picture is left as it is (all zero): the maps' usual contrast, corner shading
// and film grain, and their colours, are not drawn (KNOWN_ISSUES).
#pragma once

#include <math.h>

namespace screenfx {

struct Values {
    float contrast = 0, edge = 0;    // local contrast in the middle and at the edges
    float start = 0.8f, end = 1.1f;  // where the edge begins and is full (1: the middle of a side)
    float blur = 0;                  // the edges towards a blurred grey
    float fade = 0;                  // to black
};

enum Id : int { Default, Pills1, Pills2, Healed, It, Pounced, PouncedIncap, Choked, ChokedIncap, ThirdStrike, Incap1, Incap2, Incap3, HighStress, OnFire, Adrenaline, Defibrillator, kCount };

// [Data] scripts/postprocess.txt ([Ours] `default` at zero, see above; the file: 0.5 0 0.8 1.1 0 0).
constexpr Values kTable[kCount] = {
    {0.f, 0.f, 0.8f, 1.1f, 0.f, 0.f},      // default
    {2.5f, 0.f, 0.8f, 1.1f, 0.f, 0.f},     // pills_1 (relative)
    {-0.4f, 0.f, 0.8f, 1.1f, 0.f, 0.f},    // pills_2 (relative)
    {-0.4f, 0.f, 0.8f, 1.1f, 0.f, 0.f},    // healed (relative)
    {-0.7f, -0.7f, 0.8f, 1.1f, 0.f, 0.f},  // it
    {1.f, 0.f, 0.7f, 1.f, 1.f, 0.f},       // pounced
    {1.f, 0.f, 0.7f, 1.f, 1.f, 1.f},       // pounced_incap
    {1.f, 0.f, 0.7f, 1.f, 1.f, 0.f},       // choked
    {1.f, 0.f, 0.7f, 1.f, 1.f, 1.f},       // choked_incap
    {1.f, -1.f, 0.6f, 1.f, 0.f, 0.f},      // 3rd_strike
    {1.f, -1.f, 0.6f, 1.f, 0.f, 0.f},      // incap_1
    {0.f, -1.f, 0.2f, 0.6f, 0.f, 0.f},     // incap_2
    {0.f, -1.f, 0.2f, 0.6f, 0.f, 1.f},     // incap_3
    {0.6f, 0.3f, 0.8f, 1.1f, 0.f, 0.f},    // high_stress (relative)
    {1.25f, -0.65f, 0.4f, 0.85f, 0.f, 0.f},  // on_fire
    {1.8f, -1.f, 0.6f, 0.95f, 0.f, 0.f},     // adrenaline
    {-0.8f, -0.8f, 0.26f, 0.95f, 1.f, -3.f}, // defibrillator
};

constexpr float kIncapHealth = 300.f;       // survivor_incap_health
constexpr float kPillsTime = 2.f, kHealedTime = 3.f;
constexpr float kBileReduction = 0.08f;     // cl_glow_it_timer_ratio_reduction
constexpr float kFrame = 1.f / 60.f;        // the game's per-frame steps are [Ours] read at 60 a second

inline Values mix(const Values& a, const Values& b, float k) {
    Values o;
    o.contrast = a.contrast + (b.contrast - a.contrast) * k;
    o.edge = a.edge + (b.edge - a.edge) * k;
    o.start = a.start + (b.start - a.start) * k;
    o.end = a.end + (b.end - a.end) * k;
    o.blur = a.blur + (b.blur - a.blur) * k;
    o.fade = a.fade + (b.fade - a.fade) * k;
    return o;
}
inline float unit(float v) { return v < 0.f ? 0.f : v > 1.f ? 1.f : v; }

struct Input {
    bool alive = true;
    bool down = false;           // incapacitated (hanging from an edge counts as down too)
    bool ledge = false;          // hanging from an edge
    float health = 100;          // of the 300 while down
    bool pinned = false;         // under a Hunter or a pounding Charger
    bool choked = false;         // hanging from a tongue
    bool shocked = false;        // a defibrillator is being used on them
    bool helped = false;         // someone is helping them up
    float help_done = 0;         // 0..1 of it
    float bile = 0;              // of the time in bile left, 0..1
    bool adrenaline = false;
    bool last_life = false;
    float intensity = 0;         // the director's, 0..1
    bool on_fire = false;
};

class ScreenEffect {
  public:
    void pills() { pills_ = kPillsTime; }     // "pills_used"
    void healed() { healed_ = kHealedTime; }  // "heal_success"
    void reset() { *this = ScreenEffect(); }

    // Once a frame.
    const Values& update(const Input& in, float dt) {
        // [Bin] while down the health shown moves a twentieth of the way each frame, and jumps up.
        if (!in.alive || !in.down || in.health > health_) health_ = in.health;
        else health_ += (in.health - health_) * (1.f - powf(0.95f, dt / kFrame));
        const float share = health_ / kIncapHealth;
        const bool down = in.alive && in.down;
        const Values& base = kTable[Default];
        if (in.pinned) {
            set(Pounced, 0.5f, down ? mix(kTable[Pounced], kTable[PouncedIncap], unit(1.f - share * 2.f)) : kTable[Pounced]);
        } else if (in.choked) {
            if (down) set(Pounced, 0.5f, mix(kTable[Choked], kTable[ChokedIncap], unit(1.f - share * 4.f)));
            else set(Choked, 0.75f, kTable[Choked]);
        } else if (in.shocked) {
            set(Defibrillator, 0.75f, kTable[Defibrillator]);
        } else if (down && !in.ledge) {
            Values v = share > 0.25f ? mix(kTable[Incap1], kTable[Incap2], 1.f - unit((share - 0.25f) * (4.f / 3.f)))
                                     : mix(kTable[Incap2], kTable[Incap3], 1.f - unit(share * 4.f));
            if (in.helped) v = mix(v, base, unit(in.help_done));
            set(Incap1, 0.5f, v);
        } else if (in.bile > 0.f) {
            set(It, 0.25f, mix(base, kTable[It], in.bile >= 0.5f ? unit(in.bile) : unit(in.bile - kBileReduction)));
        } else if (in.adrenaline) {
            set(Adrenaline, 0.75f, kTable[Adrenaline]);
        } else if (pills_ > 0.f) {
            const bool first = pills_ / kPillsTime > 0.8f;
            set(first ? Pills1 : Pills2, first ? 0.2f : 1.f, over(base, kTable[first ? Pills1 : Pills2], 3.f));
        } else if (healed_ > 0.f) {
            set(Healed, 0.5f, over(base, kTable[Healed], 3.f));
        } else if (in.last_life && in.alive) {
            set(ThirdStrike, 0.3f, kTable[ThirdStrike]);
        } else if (in.intensity >= 1.f && in.alive) {
            set(HighStress, 2.f, over(base, kTable[HighStress], 1.5f));
        } else if (in.on_fire && in.alive) {
            set(OnFire, 0.75f, kTable[OnFire]);
        } else {
            set(Default, 0.75f, base);
        }
        out_ = mix(target_, from_, length_ > 0.f ? unit(left_ / length_) : 0.f);
        left_ -= dt;
        pills_ -= dt;
        healed_ -= dt;
        // [Bin] 0x102712d0: a tenth more or less of the last life's colours each frame.
        colours_ = unit(colours_ + (in.alive && in.last_life ? 0.1f : -0.1f) * dt / kFrame);
        return out_;
    }
    const Values& values() const { return out_; }
    float last_life_colours() const { return colours_; }
    int id() const { return id_; }
    // The picture is as drawn: nothing to do.
    bool plain() const {
        return out_.contrast == 0.f && out_.edge == 0.f && out_.blur == 0.f && out_.fade == 0.f && colours_ == 0.f;
    }

  private:
    static Values over(const Values& base, const Values& rel, float most) {
        Values v = rel;
        v.contrast = fminf(most, fmaxf(-0.3f, base.contrast + rel.contrast));
        v.edge = fminf(most, fmaxf(-0.3f, base.edge + rel.edge));
        return v;
    }
    void set(int id, float seconds, const Values& v) {
        if (id != id_) {
            id_ = id;
            from_ = out_;
            left_ = length_ = seconds;
        }
        target_ = v;
    }
    int id_ = Default;
    Values from_ = kTable[Default], target_ = kTable[Default], out_ = kTable[Default];
    float left_ = 0, length_ = 0, health_ = 0, pills_ = 0, healed_ = 0, colours_ = 0;
};

}  // namespace screenfx
