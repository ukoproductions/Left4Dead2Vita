// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "animator.h"

#include <math.h>
#include <string.h>
#include <strings.h>
#include <stdio.h>

namespace anim {

bool Rig::init(const vchrfmt::VchrView& b, const vchrfmt::VanmView* const* libs, int count) {
    body = &b;
    lib_count = 0;
    if (!b.header || b.header->bones.count > kMaxBones) return false;
    for (int i = 0; i < count && lib_count < kMaxRigLibs; ++i) {
        const vchrfmt::VanmView* l = libs[i];
        if (!l || !l->header || l->bone_count() > kMaxBones || l->header->pose_params.count > kMaxPoseParams) continue;
        if (bind(b, *l, map[lib_count]) == 0) continue;
        lib[lib_count++] = l;
    }
    return lib_count > 0;
}

uint32_t next_random(uint32_t* s) {
    uint32_t x = *s ? *s : 0x9e3779b9u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return *s = x;
}

namespace {
// v0.65.0 the sequences with an activity. [SDK] activity names are the same in any case
// (ActivityList_IndexForName; [Data] ACT_WALK_INJURED_GasCan).
struct WithActivity {
    const char* name;
    uint32_t key;
    explicit WithActivity(const char* n) : name(n), key(vchrfmt::name_key(n)) {}
    bool operator()(const vchrfmt::VanmView& v, uint32_t s) const {
        return (!v.act_keys || v.act_keys[s] == key) && strcasecmp(v.str(v.sequences[s].activity), name) == 0;
    }
};
}  // namespace

int count_activity(const Rig& rig, const char* activity) {
    const WithActivity is(activity);
    int n = 0;
    for (int l = 0; l < rig.lib_count; ++l) {
        const vchrfmt::VanmView& v = *rig.lib[l];
        for (uint32_t s = 0; s < v.header->sequences.count; ++s)
            if (is(v, s)) ++n;
    }
    return n;
}

SeqRef select_weighted(const Rig& rig, const char* activity, uint32_t* rng) {
    const WithActivity is(activity);
    // Single pass reservoir choice, as SelectWeightedSequence: each candidate replaces the
    // pick with probability |weight| / (running total).
    SeqRef pick;
    uint32_t total = 0;
    for (int l = 0; l < rig.lib_count; ++l) {
        const vchrfmt::VanmView& v = *rig.lib[l];
        for (uint32_t s = 0; s < v.header->sequences.count; ++s) {
            const vchrfmt::VanmSequence& q = v.sequences[s];
            if (!is(v, s)) continue;
            const uint32_t w = static_cast<uint32_t>(q.activity_weight < 0 ? -q.activity_weight : q.activity_weight);
            if (w == 0) continue;
            total += w;
            if (next_random(rng) % total < w) {
                pick.lib = static_cast<int8_t>(l);
                pick.seq = static_cast<int16_t>(s);
            }
        }
    }
    return pick;
}

SeqRef select_weighted_tagged(const Rig& rig, const char* activity, const char* tag, uint32_t* rng) {
    const WithActivity is(activity);
    SeqRef pick;
    uint32_t total = 0;
    for (int l = 0; l < rig.lib_count; ++l) {
        const vchrfmt::VanmView& v = *rig.lib[l];
        for (uint32_t s = 0; s < v.header->sequences.count; ++s) {
            const vchrfmt::VanmSequence& q = v.sequences[s];
            if (!is(v, s)) continue;
            const uint32_t w = static_cast<uint32_t>(q.activity_weight < 0 ? -q.activity_weight : q.activity_weight);
            if (w == 0) continue;
            bool tagged = false;
            for (uint32_t e = 0; e < q.event_count && !tagged; ++e) tagged = strcmp(v.str(v.events[q.event_first + e].name), tag) == 0;
            if (!tagged) continue;
            total += w;
            if (next_random(rng) % total < w) {
                pick.lib = static_cast<int8_t>(l);
                pick.seq = static_cast<int16_t>(s);
            }
        }
    }
    return pick;
}

SeqRef find_sequence(const Rig& rig, const char* label) {
    for (int l = 0; l < rig.lib_count; ++l) {
        const vchrfmt::VanmView& v = *rig.lib[l];
        for (uint32_t s = 0; s < v.header->sequences.count; ++s)
            if (strcmp(v.str(v.sequences[s].label), label) == 0) {
                SeqRef r;
                r.lib = static_cast<int8_t>(l);
                r.seq = static_cast<int16_t>(s);
                return r;
            }
    }
    return SeqRef();
}

namespace {

SeqRef from_layer(const Rig& rig, const char* activity) {
    char want[96];
    snprintf(want, sizeof want, "%s_LAYER", activity);
    const WithActivity is(want);
    for (int l = 0; l < rig.lib_count; ++l) {
        const vchrfmt::VanmView& v = *rig.lib[l];
        for (uint32_t s = 0; s < v.header->sequences.count; ++s) {
            if (!is(v, s)) continue;
            const char* label = v.str(v.sequences[s].label);
            const size_t n = strlen(label);
            if (n <= 6 || strcasecmp(label + n - 6, "_layer") != 0) continue;
            char base[96];
            snprintf(base, sizeof base, "%.*s", static_cast<int>(n - 6), label);
            for (int l2 = 0; l2 < rig.lib_count; ++l2) {
                const vchrfmt::VanmView& v2 = *rig.lib[l2];
                for (uint32_t s2 = 0; s2 < v2.header->sequences.count; ++s2)
                    if (strcasecmp(v2.str(v2.sequences[s2].label), base) == 0) {
                        SeqRef r;
                        r.lib = static_cast<int8_t>(l2);
                        r.seq = static_cast<int16_t>(s2);
                        return r;
                    }
            }
        }
    }
    return SeqRef();
}

SeqRef select_named(const Rig& rig, const char* activity, const char* family, uint32_t* rng) {
    SeqRef r = select_weighted(rig, activity, rng);
    if (r.valid()) return r;
    char suffixed[96];
    if (family && family[0]) {
        snprintf(suffixed, sizeof suffixed, "%s%s", activity, family);
        r = select_weighted(rig, suffixed, rng);
        if (r.valid()) return r;
    }
    r = from_layer(rig, activity);
    if (r.valid()) return r;
    if (family && family[0]) r = from_layer(rig, suffixed);
    return r;
}

}  // namespace

SeqRef select_viewmodel(const Rig& rig, const char* activity, const char* family, uint32_t* rng) {
    SeqRef r = select_named(rig, activity, family, rng);
    if (r.valid()) return r;
    static const char* const kAlias[][2] = {
        {"ACT_VM_DEPLOY", "ACT_VM_DRAW"},
        {"ACT_VM_DRAW", "ACT_VM_DEPLOY"},
        {"ACT_VM_MELEE", "ACT_VM_SECONDARYATTACK"},
        {"ACT_VM_RELOAD_EMPTY", "ACT_VM_RELOAD"},
        {"ACT_VM_DRYFIRE", "ACT_VM_PRIMARYATTACK"},
    };
    for (const auto& a : kAlias)
        if (strcmp(activity, a[0]) == 0) return select_named(rig, a[1], family, rng);
    return r;
}

void viewmodel_family(const Rig& rig, char* out, size_t n) {
    if (n) out[0] = 0;
    uint32_t rng = 1;
    if (select_weighted(rig, "ACT_VM_IDLE", &rng).valid()) return;
    for (int l = 0; l < rig.lib_count; ++l) {
        const vchrfmt::VanmView& v = *rig.lib[l];
        for (uint32_t s = 0; s < v.header->sequences.count; ++s) {
            const char* a = v.str(v.sequences[s].activity);
            if (strncmp(a, "ACT_VM_IDLE_", 12) != 0 || strstr(a, "_LAYER")) continue;
            snprintf(out, n, "%s", a + 11);  // "_SNIPER"
            return;
        }
    }
}

float ground_speed(const Rig& rig, SeqRef s, const float* params) {
    if (!s.valid()) return 0;
    const vchrfmt::VanmView& v = *rig.lib[s.lib];
    uint16_t an[4];
    float w[4];
    grid_cells(v, s.seq, params, an, w);
    // Each animation's movement pieces store the cumulative position at their end frame; the
    // last one is the whole animation's displacement (Studio_SeqMovement over cycle 0..1).
    float d[2] = {0, 0};
    for (int i = 0; i < 4; ++i) {
        if (w[i] <= 0) continue;
        const vchrfmt::VanmAnim& a = v.anims[an[i]];
        if (a.movement_count == 0) continue;
        const vchrfmt::VanmMovement& m = v.movements[a.movement_first + a.movement_count - 1];
        d[0] += w[i] * m.position[0];
        d[1] += w[i] * m.position[1];
    }
    return sqrtf(d[0] * d[0] + d[1] * d[1]) * cycle_rate(v, s.seq, params);
}

namespace {
void motion_at(const vchrfmt::VanmView& v, const vchrfmt::VanmAnim& a, float frame, float out[3]) {
    float prev_frame = 0, prev[3] = {0, 0, 0};
    for (uint32_t i = 0; i < a.movement_count; ++i) {
        const vchrfmt::VanmMovement& m = v.movements[a.movement_first + i];
        const float end = static_cast<float>(m.end_frame);
        if (frame <= end || i + 1 == a.movement_count) {
            float f = end > prev_frame ? (frame - prev_frame) / (end - prev_frame) : 1.f;
            f = f < 0 ? 0 : f > 1 ? 1 : f;
            // Distance covered with the speed going linearly from v0 to v1, as a fraction.
            const float avg = 0.5f * (m.v0 + m.v1);
            const float s = avg > 1e-4f ? (m.v0 * f + 0.5f * (m.v1 - m.v0) * f * f) / avg : f;
            for (int k = 0; k < 3; ++k) out[k] = prev[k] + (m.position[k] - prev[k]) * s;
            return;
        }
        prev_frame = end;
        for (int k = 0; k < 3; ++k) prev[k] = m.position[k];
    }
    out[0] = out[1] = out[2] = 0;
}
}  // namespace

namespace {
// [SDK] Studio_AnimPosition: where an animation has carried the body by `cycle`, and how far it has turned it.
void carried(const vchrfmt::VanmView& v, const vchrfmt::VanmAnim& a, float cycle, float pos[3], float* yaw) {
    pos[0] = pos[1] = pos[2] = *yaw = 0;
    const float loops = cycle > 1.f || cycle < 0.f ? floorf(cycle) : 0.f;
    const float frame = (cycle - loops) * static_cast<float>(a.frames - 1);
    const vchrfmt::VanmMovement* const m = &v.movements[a.movement_first];
    float start = 0;
    for (uint32_t i = 0; i < a.movement_count; ++i) {
        const float end = static_cast<float>(m[i].end_frame);
        if (frame > end) {
            start = end;
            for (int k = 0; k < 3; ++k) pos[k] = m[i].position[k];
            *yaw = m[i].angle;
            continue;
        }
        const float f = end > start ? (frame - start) / (end - start) : 1.f;
        const float d = m[i].v0 * f + 0.5f * (m[i].v1 - m[i].v0) * f * f;
        for (int k = 0; k < 3; ++k) pos[k] += d * m[i].vector[k];
        *yaw = *yaw * (1.f - f) + m[i].angle * f;
        break;
    }
    if (loops != 0.f) {
        const vchrfmt::VanmMovement& last = m[a.movement_count - 1];
        for (int k = 0; k < 3; ++k) pos[k] += loops * last.position[k];
        *yaw += loops * last.angle;
    }
}
}  // namespace

bool movement(const Rig& rig, SeqRef s, const float* params, float from, float to, float delta[3], float* turn) {
    delta[0] = delta[1] = delta[2] = *turn = 0;
    if (!s.valid()) return false;
    const vchrfmt::VanmView& v = *rig.lib[s.lib];
    uint16_t an[4];
    float w[4];
    grid_cells(v, s.seq, params, an, w);
    bool found = false;
    for (int i = 0; i < 4; ++i) {
        if (w[i] <= 0) continue;
        const vchrfmt::VanmAnim& a = v.anims[an[i]];
        if (a.movement_count == 0 || a.frames < 2) continue;
        found = true;
        float p0[3], p1[3], y0, y1;
        carried(v, a, from, p0, &y0);
        carried(v, a, to, p1, &y1);
        const float r = -y0 * 0.017453293f, c = cosf(r), n = sinf(r), dx = p1[0] - p0[0], dy = p1[1] - p0[1];
        delta[0] += w[i] * (c * dx - n * dy);
        delta[1] += w[i] * (n * dx + c * dy);
        delta[2] += w[i] * (p1[2] - p0[2]);
        *turn += w[i] * (y1 - y0);
    }
    return found;
}

bool root_motion(const Rig& rig, SeqRef s, float cycle, float out[3], float end[3]) {
    out[0] = out[1] = out[2] = 0;
    if (end) end[0] = end[1] = end[2] = 0;
    if (!s.valid()) return false;
    const vchrfmt::VanmView& v = *rig.lib[s.lib];
    const vchrfmt::VanmAnim& a = v.anims[v.grid(v.sequences[s.seq])[0]];
    if (a.movement_count == 0 || a.frames < 2) return false;
    const float last = static_cast<float>(a.frames - 1);
    motion_at(v, a, cycle * last, out);
    if (end) motion_at(v, a, last, end);
    return true;
}

void Animator::reset(const Rig* rig) {
    rig_ = rig;
    cur_ = prev_ = gest_ = aside_ = scene_ = Slot();
    fade_t_ = fade_len_ = 0;
    rate_ = 1.f;
    for (int l = 0; l < kMaxRigLibs; ++l) {
        for (uint32_t p = 0; p < kMaxPoseParams; ++p) params_[l][p] = 0;
        if (rig && l < rig->lib_count) default_params(*rig->lib[l], params_[l]);
    }
}

void Animator::set_param(const char* name, float value) {
    if (!rig_) return;
    for (int l = 0; l < rig_->lib_count; ++l) anim::set_param(*rig_->lib[l], params_[l], name, value);
}

void Animator::play(SeqRef s) {
    if (!rig_ || !s.valid()) return;
    const float fade_in = rig_->lib[s.lib]->sequences[s.seq].fade_in;
    if (cur_.ref.valid() && fade_in > 0) {
        prev_ = cur_;  // a change during a fade drops the older sequence
        fade_t_ = 0;
        fade_len_ = fade_in;
    } else {
        prev_ = Slot();
        fade_t_ = fade_len_ = 0;
    }
    cur_.ref = s;
    cur_.cycle = 0;
}

bool Animator::slot_looping(const Slot& s) const {
    return s.ref.valid() && (rig_->lib[s.ref.lib]->sequences[s.ref.seq].flags & vchrfmt::VANMS_LOOPING);
}

bool Animator::looping() const { return slot_looping(cur_); }

bool Animator::finished() const { return cur_.ref.valid() && !looping() && cur_.cycle >= 1.f; }

void Animator::play_gesture(SeqRef s) {
    if (!rig_ || !s.valid()) return;
    gest_.ref = s;
    gest_.cycle = 0;
}

void Animator::step(Slot& s, float dt) const {
    if (!s.ref.valid()) return;
    const vchrfmt::VanmView& v = *rig_->lib[s.ref.lib];
    s.cycle += dt * anim::cycle_rate(v, s.ref.seq, params_[s.ref.lib]);
    if (v.sequences[s.ref.seq].flags & vchrfmt::VANMS_LOOPING) s.cycle -= floorf(s.cycle);
    else if (s.cycle > 1.f) s.cycle = 1.f;
}

// Fires the slot's events crossed in (old, now].
void Animator::fire(const Slot& s, float old, EventSink* sink) const {
    if (!sink || !s.ref.valid()) return;
    const vchrfmt::VanmView& v = *rig_->lib[s.ref.lib];
    const vchrfmt::VanmSequence& q = v.sequences[s.ref.seq];
    const bool loop = slot_looping(s);
    const float now = s.cycle;
    for (uint32_t i = 0; i < q.event_count; ++i) {
        const vchrfmt::VanmEvent& e = v.events[q.event_first + i];
        bool f;
        if (loop && now < old) f = e.cycle >= old || e.cycle < now;   // wrapped
        else if (!loop && now >= 1.f) f = e.cycle >= old && e.cycle <= 1.f && old < 1.f;  // reached the end
        else f = e.cycle >= old && e.cycle < now;
        if (f) sink->on_event(v.str(e.name), e.id, v.str(e.options));
    }
}

void Animator::advance(float dt, EventSink* sink) {
    if (!rig_ || !cur_.ref.valid()) return;
    if (prev_.ref.valid()) {
        step(prev_, dt * rate_);
        fade_t_ += dt;
        if (fade_t_ >= fade_len_) {
            prev_ = Slot();
            fade_t_ = fade_len_ = 0;
        }
    }
    float old = cur_.cycle;
    step(cur_, dt * rate_);
    fire(cur_, old, sink);
    if (gest_.ref.valid()) {
        old = gest_.cycle;
        step(gest_, dt);
        fire(gest_, old, sink);
        if (!slot_looping(gest_) && gest_.cycle >= 1.f) gest_ = Slot();
    }
    if (aside_.ref.valid()) {  // v0.65.0
        old = aside_.cycle;
        step(aside_, dt);
        fire(aside_, old, sink);
        if (!slot_looping(aside_) && aside_.cycle >= 1.f) aside_ = Slot();
    }
}

void Animator::pose(Pose* out, PoseScratch* scratch) const {
    if (!rig_) return;
    const vchrfmt::VchrView& body = *rig_->body;
    const uint32_t nb = body.header->bones.count;
    bind_pose(body, out);
    if (prev_.ref.valid())
        accumulate(*rig_->lib[prev_.ref.lib], prev_.ref.seq, prev_.cycle, 1.f, params_[prev_.ref.lib], rig_->map[prev_.ref.lib], nb, out, scratch);
    if (cur_.ref.valid())
        accumulate(*rig_->lib[cur_.ref.lib], cur_.ref.seq, cur_.cycle, prev_.ref.valid() ? fade() : 1.f, params_[cur_.ref.lib],
                   rig_->map[cur_.ref.lib], nb, out, scratch);
    if (aside_.ref.valid())
        accumulate(*rig_->lib[aside_.ref.lib], aside_.ref.seq, aside_.cycle, 1.f, params_[aside_.ref.lib], rig_->map[aside_.ref.lib], nb, out, scratch);
    if (gest_.ref.valid())
        accumulate(*rig_->lib[gest_.ref.lib], gest_.ref.seq, gest_.cycle, 1.f, params_[gest_.ref.lib], rig_->map[gest_.ref.lib], nb, out, scratch);
    if (scene_.ref.valid() && scene_weight_ > 0)
        accumulate(*rig_->lib[scene_.ref.lib], scene_.ref.seq, scene_.cycle, scene_weight_, params_[scene_.ref.lib], rig_->map[scene_.ref.lib], nb, out, scratch);
}

bool Animator::poses_as(const Animator& o) const {
    if (!rig_ || rig_ != o.rig_) return false;
    auto still = [&](SeqRef r) {
        const vchrfmt::VanmView& v = *rig_->lib[r.lib];
        const vchrfmt::VanmSequence& s = v.sequences[r.seq];
        if (s.layer_count) return false;
        for (uint32_t k = 0; k < s.group[0] * s.group[1]; ++k) {
            const vchrfmt::VanmAnim& a = v.anims[v.grid(s)[k]];
            if (a.frames > 1 && a.frame_stride) return false;
        }
        return true;
    };
    auto same = [&](const Slot& a, const Slot& b) {
        return a.ref == b.ref && (!a.ref.valid() || a.cycle == b.cycle || still(a.ref));
    };
    if (!same(prev_, o.prev_) || !same(cur_, o.cur_) || !same(aside_, o.aside_) || !same(gest_, o.gest_) || !same(scene_, o.scene_)) return false;
    if ((prev_.ref.valid() && fade() != o.fade()) || (scene_.ref.valid() && scene_weight_ != o.scene_weight_)) return false;
    return memcmp(params_, o.params_, sizeof params_[0] * static_cast<size_t>(rig_->lib_count)) == 0;
}

bool Animator::movement(float dt, float delta[3], float* turn) const {
    delta[0] = delta[1] = delta[2] = *turn = 0;
    if (!rig_ || !cur_.ref.valid()) return false;
    float to = cur_.cycle + dt * cycle_rate();
    if (!looping() && to > 1.f) to = 1.f;
    return anim::movement(*rig_, cur_.ref, params_[cur_.ref.lib], cur_.cycle, to, delta, turn);
}

float Animator::ground_speed() const { return rig_ && cur_.ref.valid() ? anim::ground_speed(*rig_, cur_.ref, params_[cur_.ref.lib]) : 0.f; }
float Animator::cycle_rate() const {
    return rig_ && cur_.ref.valid() ? anim::cycle_rate(*rig_->lib[cur_.ref.lib], cur_.ref.seq, params_[cur_.ref.lib]) * rate_ : 0.f;
}

}  // namespace anim
