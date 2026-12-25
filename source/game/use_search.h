// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.0 What USE acts on, and what is outlined for being looked at: one search for both ([Bin]
// client.dll 0x102832e0, the server has the same; the facts are in docs/SPEC_use.md). The callers list
// everything that is usable at all, find() picks one of them.
//
//   1. The line along the view. What it meets, if usable and near enough, starts as the best, with the
//      cosine 1.
//   2. Everything else by the point of its box nearest to that line: one within reach goes before one out
//      of reach, a higher priority before a lower one, then the smaller angle. The line to that point, or
//      to its middle, has to be free. Usable things do not hide each other, except those of kOver.
#pragma once

#include <math.h>
#include <stdint.h>
#include <string.h>

#include <vector>

#include "collision.h"

namespace use {

constexpr float kReach = 96.f;       // [Bin] player_use_radius
constexpr float kLook = 500.f;       // [Bin] how far away the outline and the hints find something
constexpr float kMargin = 32.f;      // [Bin] things this much farther away still hide nothing
constexpr float kTolerance = 0.82f;  // [Bin] z_use_tolerance, a cosine
constexpr float kCarrying = 0.98f;   // [Bin] the same with a carried thing (a gas can, the gnome) in hand
constexpr int kOver = 2;             // [Bin] above the rest: gas cans, saferoom doors that stand open, shut cabinets, whoever is down
// [Bin] 0x200608b: what the lines stop at, besides somebody's body. 0x80: brushes nobody sees through.
constexpr uint32_t kSight = vmapfmt::CONTENTS_SOLID | vmapfmt::CONTENTS_WINDOW | vmapfmt::CONTENTS_GRATE | vmapfmt::CONTENTS_MOVEABLE | 0x80u;

enum class Kind : uint8_t { Entity, Item, Gun, Mate };  // Mate: another survivor

struct Thing {
    Kind kind = Kind::Entity;
    int id = -1;                                          // the caller's number
    int priority = 1;
    float lo[3] = {0, 0, 0}, hi[3] = {0, 0, 0};           // its box in its own axes
    float at[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};  // those axes in the world (3x4, by rows)
    float wider = 0;  // [Bin] how much wider the box is that a touch counts for ("trigger bounds")
    int model = -1;   // its brush model in the collision world, on which a line may end
    int shell = -1;   // the brush model it stands in, which does not hide it (an open cabinet)
    bool known = true;  // [Bin] to the game's client too (not a brush door): only that is outlined, and hinted at
    bool glows = true;  // [Bin] outlined when looked at
};

struct Box {
    float lo[3], hi[3];
};

struct Query {
    float eye[3] = {0, 0, 0}, fwd[3] = {1, 0, 0}, feet[3] = {0, 0, 0};
    float range = kReach, reach = kReach, least = kTolerance;
    bool known = false;  // only what the game's client knows
};

struct Found {
    int thing = -1;     // index into the list, -1 nothing
    bool near = false;  // within reach
};

inline void to_world(const Thing& t, const float p[3], float o[3]) {
    for (int r = 0; r < 3; ++r) o[r] = t.at[r * 4] * p[0] + t.at[r * 4 + 1] * p[1] + t.at[r * 4 + 2] * p[2] + t.at[r * 4 + 3];
}

// The point of its box nearest to p (p itself inside it).
inline void nearest(const Thing& t, const float p[3], float o[3]) {
    const float d[3] = {p[0] - t.at[3], p[1] - t.at[7], p[2] - t.at[11]};
    float in[3];
    for (int c = 0; c < 3; ++c) {
        const float x = t.at[c] * d[0] + t.at[4 + c] * d[1] + t.at[8 + c] * d[2];
        in[c] = x < t.lo[c] ? t.lo[c] : x > t.hi[c] ? t.hi[c] : x;
    }
    to_world(t, in, o);
}

inline void middle(const Thing& t, float o[3]) {
    const float c[3] = {(t.lo[0] + t.hi[0]) * 0.5f, (t.lo[1] + t.hi[1]) * 0.5f, (t.lo[2] + t.hi[2]) * 0.5f};
    to_world(t, c, o);
}

inline float distance2(const float a[3], const float b[3]) {
    const float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return x * x + y * y + z * z;
}

// Its box along the world's axes.
inline Box upright(const Thing& t) {
    float c[3];
    middle(t, c);
    Box b;
    for (int r = 0; r < 3; ++r) {
        float e = 0;
        for (int k = 0; k < 3; ++k) e += fabsf(t.at[r * 4 + k]) * (t.hi[k] - t.lo[k]) * 0.5f;
        b.lo[r] = c[r] - e;
        b.hi[r] = c[r] + e;
    }
    return b;
}

// Where a + d * f enters the box, stopping `skin` units before the face; f = 1 when it begins inside.
inline bool enters(const Box& b, const float a[3], const float d[3], float skin, float* f) {
    float from = -1.f, to = 1.f;
    bool inside = true;
    for (int k = 0; k < 3; ++k)
        for (int side = 0; side < 2; ++side) {
            const float s = side ? 1.f : -1.f;
            const float d1 = s * (a[k] - (side ? b.hi[k] : b.lo[k])), d2 = d1 + s * d[k];  // outside this face: > 0
            if (d1 > 0 && d2 > 0) return false;
            if (d1 <= 0 && d2 <= 0) continue;
            if (d1 > 0) inside = false;
            if (d1 > d2) from = fmaxf(from, fmaxf(d1 - skin, 0.f) / (d1 - d2));
            else to = fminf(to, (d1 + skin) / (d1 - d2));
        }
    *f = inside ? 1.f : from;
    return inside || (from < to && from >= 0.f);
}

class Search {
  public:
    // `world`: its models are hidden for a moment while a line looks past them, and shown again.
    Search(const std::vector<Thing>& things, const std::vector<Box>& bodies, coll::World* world) : things_(things), bodies_(bodies), world_(world) {}

    Found find(const Query& q) {
        const float mid[3] = {q.feet[0], q.feet[1], q.eye[2]};  // [Bin] 0x10109240: over the feet, as high as the eye
        const bool all_near = !(q.reach > 0.f && q.reach < q.range);
        const float reach = all_near ? q.range : q.reach;
        const float range2 = q.range * q.range, reach2 = reach * reach, list2 = (q.range + kMargin) * (q.range + kMargin);
        far_.assign(things_.size(), 0.f);
        for (size_t i = 0; i < things_.size(); ++i) {
            float p[3];
            nearest(things_[i], mid, p);
            far_[i] = distance2(p, mid);
        }
        known_ = q.known;
        Found best;
        int priority = 0;
        float cosine = 0;
        // 1. What the view line meets.
        const int hit = met(q);
        if (hit >= 0 && far_[static_cast<size_t>(hit)] < range2) {
            best.thing = hit;
            best.near = all_near || far_[static_cast<size_t>(hit)] <= reach2;
            priority = things_[static_cast<size_t>(hit)].priority;
            cosine = 1.f;
        }
        // 2. The rest.
        list2_ = list2;
        for (size_t i = 0; i < things_.size(); ++i) {
            const Thing& t = things_[i];
            if (static_cast<int>(i) == hit || t.priority < priority || far_[i] > range2 || (q.known && !t.known)) continue;
            const bool near = all_near || far_[i] <= reach2;
            if (best.near && !near) continue;
            float p[3], c[3], ray[3];
            for (int k = 0; k < 3; ++k) ray[k] = q.fwd[k] * (near ? reach : q.range);
            middle(t, c);
            float f = 0;
            if (enters(upright(t), q.eye, ray, 1.f, &f)) {
                for (int k = 0; k < 3; ++k) p[k] = q.eye[k] + ray[k] * f;
            } else {
                // It passes by: the point of its first half nearest to the thing's middle.
                float len2 = 0, on = 0;
                for (int k = 0; k < 3; ++k) {
                    const float half = ray[k] * 0.5f;
                    len2 += half * half;
                    on += half * (c[k] - q.eye[k]);
                }
                f = len2 > 1e-5f ? fminf(1.f, fmaxf(0.f, on / len2)) : 0.f;
                for (int k = 0; k < 3; ++k) p[k] = q.eye[k] + ray[k] * 0.5f * f;
            }
            towards(q.eye, t.wider, p);
            float at[3];
            nearest(t, p, at);
            towards(q.eye, t.wider, at);
            const float d[3] = {at[0] - q.eye[0], at[1] - q.eye[1], at[2] - q.eye[2]};
            const float len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            const float cs = len > 0 ? (d[0] * q.fwd[0] + d[1] * q.fwd[1] + d[2] * q.fwd[2]) / len : 0.f;
            if (cs < q.least) continue;
            if (!(near && !best.near) && !(cs > cosine) && t.priority <= priority) continue;
            if (!sees(q.eye, at, static_cast<int>(i)) && !sees(q.eye, c, static_cast<int>(i))) continue;
            best.thing = static_cast<int>(i);
            best.near = near;
            priority = t.priority;
            cosine = cs;
        }
        return best;
    }

    // Both at once: `look` what is outlined (as far as kLook), `act` what USE acts on (within kReach).
    void both(Query q, Found* act, Found* look) {
        q.range = kLook;
        q.reach = kReach;
        q.known = true;
        *look = find(q);
        *act = Found();
        for (float d : far_)
            if (d <= kReach * kReach) {
                q.range = kReach;
                q.known = false;
                *act = find(q);
                return;
            }
    }

  private:
    // Moves p towards the eye by at most `by`, stopping a unit before it, never downwards. [Bin]
    static void towards(const float eye[3], float by, float p[3]) {
        if (by <= 0) return;
        float d[3] = {eye[0] - p[0], eye[1] - p[1], eye[2] - p[2]};
        const float len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        const float go = fminf(by, len - 1.f);
        if (go <= 0) return;
        for (int k = 0; k < 3; ++k) p[k] += (k == 2 ? fmaxf(d[k], 0.f) : d[k]) / len * go;
    }

    // The first thing on the view line, or -1. [Ours] what lies about is met by its box: the collision
    // world has no hulls of the small models.
    int met(const Query& q) const {
        const float zero[3] = {0, 0, 0}, ray[3] = {q.fwd[0] * q.range, q.fwd[1] * q.range, q.fwd[2] * q.range};
        const float end[3] = {q.eye[0] + ray[0], q.eye[1] + ray[1], q.eye[2] + ray[2]};
        coll::Trace tr;
        if (world_) world_->trace(q.eye, end, zero, zero, kSight, &tr);
        const float person = body(q.eye, ray), wall = fminf(tr.fraction, person);
        float at = 2.f;
        int hit = -1;
        for (size_t i = 0; i < things_.size(); ++i) {
            const Thing& t = things_[i];
            if (known_ && !t.known) continue;
            float f = 2.f, most = wall;
            if (t.model >= 0) {
                if (tr.fraction < 1.f && tr.model == t.model) f = tr.fraction;
            } else {
                // In its own axes: the box as it lies.
                const float d[3] = {q.eye[0] - t.at[3], q.eye[1] - t.at[7], q.eye[2] - t.at[11]};
                float a[3], v[3];
                for (int c = 0; c < 3; ++c) {
                    a[c] = t.at[c] * d[0] + t.at[4 + c] * d[1] + t.at[8 + c] * d[2];
                    v[c] = t.at[c] * ray[0] + t.at[4 + c] * ray[1] + t.at[8 + c] * ray[2];
                }
                Box b;
                memcpy(b.lo, t.lo, sizeof b.lo);
                memcpy(b.hi, t.hi, sizeof b.hi);
                if (!enters(b, a, v, 0.f, &f) || f >= 1.f) continue;
                if (t.shell >= 0 && tr.model == t.shell) most = person;
            }
            if (f > most || f >= at) continue;
            at = f;
            hit = static_cast<int>(i);
        }
        return hit;
    }

    // How far along the line somebody stands, 1 nobody.
    float body(const float a[3], const float d[3]) const {
        float best = 1.f;
        for (const Box& b : bodies_) {
            float f = 1.f;
            if (enters(b, a, d, 0.f, &f) && f < best) best = f;
        }
        return best;
    }

    bool sees(const float eye[3], const float to[3], int i) {
        const Thing& t = things_[static_cast<size_t>(i)];
        const float d[3] = {to[0] - eye[0], to[1] - eye[1], to[2] - eye[2]}, zero[3] = {0, 0, 0};
        if (body(eye, d) < 1.f) return false;
        for (size_t k = 0; k < things_.size(); ++k) {  // somebody who is down hides what is behind; who stands does not
            const Thing& m = things_[k];
            float f = 1.f;
            if (m.kind == Kind::Mate && m.priority == kOver && static_cast<int>(k) != i && enters(upright(m), eye, d, 0.f, &f) && f < 1.f) return false;
        }
        if (!world_) return true;
        bool free = false;
        for (;;) {
            coll::Trace tr;
            world_->trace(eye, to, zero, zero, kSight, &tr);
            if (tr.fraction >= 1.f || (tr.model >= 0 && tr.model == t.model)) {
                free = true;
                break;
            }
            if (tr.model < 0 || !passes(tr.model, t)) break;
            world_->set_hidden(static_cast<uint32_t>(tr.model), true);
            hidden_.push_back(tr.model);
        }
        for (int m : hidden_) world_->set_hidden(static_cast<uint32_t>(m), false);
        hidden_.clear();
        return free;
    }

    bool passes(int model, const Thing& for_) const {
        if (model == for_.shell) return true;
        for (size_t i = 0; i < things_.size(); ++i)
            if (things_[i].model == model) return things_[i].priority != kOver && far_[i] <= list2_ && (!known_ || things_[i].known);
        return false;
    }

    const std::vector<Thing>& things_;
    const std::vector<Box>& bodies_;
    coll::World* world_;
    std::vector<float> far_;
    std::vector<int> hidden_;
    float list2_ = 0;
    bool known_ = false;
};

}  // namespace use
