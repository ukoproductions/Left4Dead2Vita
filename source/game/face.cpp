// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "face.h"

#include <math.h>
#include <string.h>

namespace face {

using namespace vfacefmt;

namespace {
float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
// [SDK] Catmull_Rom_Spline, one coordinate.
float spline(float a, float b, float c, float d, float t) {
    return 0.5f * ((2.f * b) + (c - a) * t + (2.f * a - 5.f * b + 4.f * c - d) * t * t + (3.f * b - a - 3.f * c + d) * t * t * t);
}
template <class T>
bool sect(const uint8_t* b, size_t n, const Section& s, const T** out) {
    if (s.count && (s.offset & 3)) return false;
    if (static_cast<uint64_t>(s.offset) + static_cast<uint64_t>(s.count) * sizeof(T) > n) return false;
    *out = reinterpret_cast<const T*>(b + s.offset);
    return true;
}
struct Cursor {
    const uint8_t* b;
    size_t n, i = 0;
    bool ok = true;
    template <class T>
    T get() {
        T v{};
        if (i + sizeof(T) > n) {
            ok = false;
            return v;
        }
        memcpy(&v, b + i, sizeof(T));
        i += sizeof(T);
        return v;
    }
    std::string str() {
        const size_t k = get<uint8_t>();
        if (i + k > n) {
            ok = false;
            return std::string();
        }
        std::string s(reinterpret_cast<const char*>(b + i), k);
        i += k;
        return s;
    }
};
}  // namespace

// ---- the files ----------------------------------------------------------------------------------

uint32_t SceneFile::tables_size(const uint8_t* b, size_t n) {
    if (n < sizeof(SceneHeader)) return 0;
    SceneHeader h;
    memcpy(&h, b, sizeof h);
    return memcmp(h.magic, kSceneMagic, 4) == 0 && h.version == kVersion && h.tables_size >= sizeof h && h.tables_size <= h.file_size ? h.tables_size : 0;
}

bool SceneFile::open(const uint8_t* b, size_t n) {
    h_ = nullptr;
    if (!tables_size(b, n) || tables_size(b, n) > n) return false;
    const SceneHeader* h = reinterpret_cast<const SceneHeader*>(b);
    if (!sect(b, n, h->strings, &strings_) || !sect(b, n, h->controllers, &names_) || !sect(b, n, h->settings, &settings_) ||
        !sect(b, n, h->weights, &weights_) || !sect(b, n, h->visemes, &visemes_) || !sect(b, n, h->scenes, &scenes_) || !sect(b, n, h->sounds, &sounds_))
        return false;
    if (!h->strings.count || strings_[h->strings.count - 1]) return false;
    for (uint32_t k = 0; k < h->controllers.count; ++k)
        if (names_[k] >= h->strings.count) return false;
    for (uint32_t k = 0; k < h->settings.count; ++k)
        if (static_cast<uint64_t>(settings_[k].first) + settings_[k].count > h->weights.count) return false;
    for (uint32_t k = 0; k < h->weights.count; ++k)
        if (weights_[k].controller >= h->controllers.count) return false;
    for (uint32_t k = 0; k < h->visemes.count; ++k)
        for (int c = 0; c < 3; ++c)
            if (visemes_[k].setting[c] >= static_cast<int32_t>(h->settings.count)) return false;
    for (uint32_t k = 0; k < h->sounds.count; ++k)
        if (sounds_[k].scene >= h->scenes.count) return false;
    h_ = h;
    return true;
}

bool SceneFile::scene(const std::string& name, uint32_t* offset, uint32_t* size) const {
    if (!h_) return false;
    const uint32_t crc = crc32(name.data(), name.size());
    uint32_t lo = 0, hi = h_->scenes.count;
    while (lo < hi) {
        const uint32_t m = (lo + hi) / 2;
        if (scenes_[m].crc < crc) lo = m + 1;
        else hi = m;
    }
    if (lo >= h_->scenes.count || scenes_[lo].crc != crc) return false;
    *offset = scenes_[lo].offset;
    *size = scenes_[lo].size;
    return true;
}

bool SceneFile::spoken(const std::string& sound, uint32_t* offset, uint32_t* size) const {
    if (!h_) return false;
    const uint32_t crc = crc32(sound.data(), sound.size());
    uint32_t lo = 0, hi = h_->sounds.count;
    while (lo < hi) {
        const uint32_t m = (lo + hi) / 2;
        if (sounds_[m].crc < crc) lo = m + 1;
        else hi = m;
    }
    if (lo >= h_->sounds.count || sounds_[lo].crc != crc) return false;
    *offset = scenes_[sounds_[lo].scene].offset;
    *size = scenes_[sounds_[lo].scene].size;
    return true;
}

bool SceneFile::parse(const uint8_t* blob, size_t n, Scene* out) const {
    *out = Scene();
    if (!h_) return false;
    Cursor c{blob, n};
    for (int k = c.get<uint8_t>(); k > 0 && c.ok; --k) out->actors.push_back(c.str());
    auto ramp_in = [&](std::vector<Sample>* r) {
        for (int k = c.get<uint8_t>(); k > 0 && c.ok; --k) {
            Sample s;
            s.time = c.get<float>();
            s.value = c.get<float>();
            r->push_back(s);
        }
    };
    for (int k = c.get<uint16_t>(); k > 0 && c.ok; --k) {
        Event e;
        e.kind = static_cast<EventKind>(c.get<uint8_t>());
        e.actor = c.get<uint8_t>();
        e.start = c.get<float>();
        e.end = c.get<float>();
        if (e.kind == EV_EXPRESSION) {
            e.setting = c.get<uint32_t>();
            if (e.setting >= h_->settings.count) c.ok = false;
            ramp_in(&e.ramp);
        } else if (e.kind == EV_GESTURE) {
            e.name = c.str();
            ramp_in(&e.ramp);
            for (int q = c.get<uint8_t>(); q > 0 && c.ok; --q) {
                Event::Tag t;
                t.playback = c.get<float>();
                t.original = c.get<float>();
                c.get<uint8_t>();
                e.tags.push_back(t);
            }
        } else if (e.kind == EV_SPEAK) {
            e.name = c.str();
            e.length = c.get<float>();
            for (int q = c.get<uint16_t>(); q > 0 && c.ok; --q) {
                Sample s;
                s.time = c.get<float>();
                s.value = c.get<float>();
                e.emphasis.push_back(s);
            }
            for (int q = c.get<uint16_t>(); q > 0 && c.ok; --q) {
                Event::Phoneme p;
                p.viseme = c.get<uint16_t>();
                p.start = c.get<float>();
                p.end = c.get<float>();
                if (p.viseme >= h_->visemes.count) c.ok = false;
                e.phonemes.push_back(p);
            }
        } else {
            c.ok = false;
        }
        if (c.ok) out->events.push_back(std::move(e));
    }
    if (!c.ok) *out = Scene();
    return c.ok;
}

bool Model::open(const uint8_t* b, size_t n, uint32_t vertices) {
    h = nullptr;
    if (n < sizeof(FaceHeader)) return false;
    const FaceHeader* f = reinterpret_cast<const FaceHeader*>(b);
    if (memcmp(f->magic, kFaceMagic, 4) != 0 || f->version != kVersion || f->file_size > n || f->vertex_count != vertices || f->desc_count > 4096) return false;
    if (!sect(b, n, f->strings, &strings) || !sect(b, n, f->controllers, &ctl) || !sect(b, n, f->rules, &rules) || !sect(b, n, f->ops, &ops) ||
        !sect(b, n, f->lids, &lids) || !sect(b, n, f->flexes, &flexes) || !sect(b, n, f->deltas, &deltas))
        return false;
    if (!f->strings.count || strings[f->strings.count - 1]) return false;
    const int nd = static_cast<int>(f->desc_count);
    for (uint32_t k = 0; k < f->controllers.count; ++k)
        if (ctl[k].name >= f->strings.count) return false;
    for (uint32_t k = 0; k < f->rules.count; ++k)
        if (rules[k].desc >= nd || static_cast<uint64_t>(rules[k].op_first) + rules[k].op_count > f->ops.count) return false;
    for (uint32_t k = 0; k < f->ops.count; ++k) {
        if ((ops[k].op == OP_FETCH1 || ops[k].op == OP_2WAY_0 || ops[k].op == OP_2WAY_1) && static_cast<uint32_t>(ops[k].index) >= f->controllers.count) return false;
        if (ops[k].op == OP_FETCH2 && static_cast<uint32_t>(ops[k].index) >= f->desc_count) return false;
    }
    for (uint32_t k = 0; k < f->lids.count; ++k)
        for (const int d : {lids[k].from[0], lids[k].from[1], lids[k].from[2], lids[k].to})
            if (d < 0 || d >= nd) return false;
    for (uint32_t k = 0; k < f->flexes.count; ++k)
        if (flexes[k].desc < 0 || flexes[k].desc >= nd || flexes[k].pair >= nd || static_cast<uint64_t>(flexes[k].first) + flexes[k].count > f->deltas.count) return false;
    for (uint32_t k = 0; k < f->deltas.count; ++k)
        if (deltas[k].vertex >= vertices) return false;
    h = f;
    return true;
}

int Model::controller(const char* name) const {
    for (uint32_t k = 0; h && k < h->controllers.count; ++k)
        if (strcmp(strings + ctl[k].name, name) == 0) return static_cast<int>(k);
    return -1;
}

// [SDK] CStudioHdr::RunFlexRules.
void Model::run(const float* src, float* dest) const {
    memset(dest, 0, h->desc_count * sizeof(float));
    for (uint32_t r = 0; r < h->rules.count; ++r) {
        float st[32] = {};  // [SDK] STUDIO_FLEX_STACK
        int k = 0;
        const FaceOp* o = ops + rules[r].op_first;
        for (int j = 0; j < rules[r].op_count; ++j, ++o) {
            const bool two = (o->op >= OP_ADD && o->op <= OP_DIV) || o->op == OP_MAX || o->op == OP_MIN;
            if (two) {
                if (k < 2) continue;
                float& a = st[k - 2];
                const float b = st[k - 1];
                switch (o->op) {
                    case OP_ADD: a += b; break;
                    case OP_SUB: a -= b; break;
                    case OP_MUL: a *= b; break;
                    case OP_DIV: a = b > 0.0001f ? a / b : 0.f; break;
                    case OP_MAX: a = a > b ? a : b; break;
                    default: a = a < b ? a : b; break;
                }
                --k;
            } else if (o->op == OP_NEG) {
                if (k > 0) st[k - 1] = -st[k - 1];
            } else if (k < 32) {
                switch (o->op) {
                    case OP_CONST: st[k++] = o->value; break;
                    case OP_FETCH1: st[k++] = src[o->index]; break;
                    case OP_FETCH2: st[k++] = dest[o->index]; break;
                    case OP_2WAY_0: st[k++] = -clampf(src[o->index], -1.f, 0.f); break;
                    case OP_2WAY_1: st[k++] = clampf(src[o->index], 0.f, 1.f); break;
                    default: break;
                }
            }
        }
        dest[rules[r].desc] = st[0];
    }
    for (uint32_t e = 0; e < h->lids.count; ++e) {
        const FaceLid& l = lids[e];
        dest[l.to] = dest[l.from[0]] * l.target[0] + dest[l.from[1]] * l.target[1] + dest[l.from[2]] * l.target[2];
    }
}

// ---- curves -------------------------------------------------------------------------------------

float ramp(const std::vector<Sample>& r, float t, float length) {
    const int n = static_cast<int>(r.size());
    if (n < 1) return 1.f;
    const Sample first{0, 0}, last{length, 0};
    auto at = [&](int k) -> const Sample& { return k < 0 ? first : k >= n ? last : r[static_cast<size_t>(k)]; };
    int i = -1;
    while (i < n - 1 && t > at(i + 1).time) ++i;
    const Sample &a = at(i - 1), &b = at(i), &c = at(i + 1), &d = at(i + 2);
    const float dt = c.time - b.time;
    return clampf(spline(a.value, b.value, c.value, d.value, dt > 0 ? clampf((t - b.time) / dt, 0.f, 1.f) : 0.f), 0.f, 1.f);
}

float emphasis(const std::vector<Sample>& e, float t, float length) {
    const int n = static_cast<int>(e.size());
    if (n < 1) return 0.5f;
    const Sample first{0, 0.5f}, last{length, 0.5f};
    auto at = [&](int k) -> const Sample& { return k < 0 ? first : k >= n ? last : e[static_cast<size_t>(k)]; };
    int i = -1;
    while (i < n - 1 && t > at(i + 1).time) ++i;
    const Sample &a = at(i - 1), &b = at(i), &c = at(i + 1), &d = at(i + 2);
    const float dt = clampf(c.time - b.time, 0.01f, 1.f);
    return clampf(spline(a.value, b.value, c.value, d.value, clampf((t - b.time) / dt, 0.f, 1.f)), 0.f, 1.f);
}

float gesture_cycle(const std::vector<Event::Tag>& tags, float t) {
    const int n = static_cast<int>(tags.size());
    if (n < 1) return t;
    if (t <= 0) return 0.f;
    const Event::Tag first{0, 0}, last{1, 1};
    auto at = [&](int k) -> const Event::Tag& { return k < 0 ? first : k >= n ? last : tags[static_cast<size_t>(k)]; };
    int i = -1;
    while (i < n - 1 && t > at(i + 1).playback) ++i;
    Event::Tag a = at(i - 1), d = at(i + 2);
    const Event::Tag &b = at(i), &c = at(i + 1);
    const float dt = c.playback - b.playback;
    // [SDK] Catmull_Rom_Spline_NormalizeX: the outer points as far away as the two between.
    auto even = [&](Event::Tag& o, const Event::Tag& from) {
        const float gap = fabsf(from.playback - o.playback);
        if (gap > 0) o.original = from.original + (o.original - from.original) * (dt / gap);
    };
    even(a, b);
    even(d, c);
    return spline(a.original, b.original, c.original, d.original, dt > 0 ? clampf((t - b.playback) / dt, 0.f, 1.f) : 0.f);
}

float target_ramp(float w, const float t[4]) {
    if (w <= t[0] || w >= t[3]) return 0.f;
    if (w < t[1]) return (w - t[0]) / (t[1] - t[0]);
    if (w > t[2]) return (t[3] - w) / (t[3] - t[2]);
    return 1.f;
}

// ---- the face -----------------------------------------------------------------------------------

void Face::attach(const SceneFile* scenes, const Model* model) {
    scenes_ = scenes;
    model_ = model;
    stop();
    to_model_.clear();
    moved_ = false;
    if (!model || !model->ok()) return;
    for (uint32_t k = 0; scenes && k < scenes->controllers(); ++k) to_model_.push_back(static_cast<int16_t>(model->controller(scenes->controller(k))));
    blink_ctl_ = model->controller("blink");
    ctl_.assign(model->h->controllers.count, 0.f);
    now_.assign(model->h->desc_count, 0.f);
    for (uint32_t k = 0; k < model->h->controllers.count; ++k) ctl_[k] = clampf(0.f, model->ctl[k].min, model->ctl[k].max);
    model->run(ctl_.data(), now_.data());
    ran_ = ctl_;
    slow_ = now_;
    blink_in_ = random(1.5f, 4.f);
}

float Face::random(float lo, float hi) {
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return lo + (hi - lo) * static_cast<float>(rng >> 8) / 16777216.f;
}

void Face::play(Scene s, int actor, float at) {
    scene_ = std::move(s);
    actor_ = actor;
    time_ = at;
    length_ = 0;
    for (const Event& e : scene_.events) {
        const float end = e.kind == EV_SPEAK ? e.start + e.length : e.end;
        if (end > length_) length_ = end;
    }
}

// [SDK] AddFlexSetting.
void Face::add_expression(const FaceSetting& s, float scale) {
    const FaceWeight* w = scenes_->weights(s);
    for (uint32_t k = 0; k < s.count; ++k) {
        const int c = to_model_[w[k].controller];
        if (c < 0) continue;
        const float f = clampf(scale * w[k].influence, 0.f, 1.f);
        ctl_[static_cast<size_t>(c)] = ctl_[static_cast<size_t>(c)] * (1.f - f) + w[k].weight * f;
    }
}

void Face::add_viseme(const FaceSetting& s, float scale) {
    const FaceWeight* w = scenes_->weights(s);
    for (uint32_t k = 0; k < s.count; ++k) {
        const int c = to_model_[w[k].controller];
        if (c >= 0) ctl_[static_cast<size_t>(c)] += scale * w[k].weight;
    }
}

// [SDK] ProcessVisemes, AddVisemesForSentence, ComputeBlendedSetting.
void Face::speak(const Event& e) {
    const float t = time_ - e.start;
    if (t < 0 || t >= e.length + 2.f) return;
    const float strength = emphasis(e.emphasis, t, e.length);
    float dt = 0.08f;  // [SDK] phonemefilter
    for (size_t k = 0; k < e.phonemes.size(); ++k) {
        const Event::Phoneme& p = e.phonemes[k];
        if (t > p.start && t < p.end && k + 1 < e.phonemes.size()) {  // into the next one
            const Event::Phoneme& q = e.phonemes[k + 1];
            const float reach = (q.start == p.end ? q.end : q.start) - t, own = p.end - p.start;
            const float want = reach < own ? reach : own;
            if (want > dt) dt = want;
        }
        float t1 = (p.start - t) / dt, t2 = (p.end - t) / dt;
        if (!(t1 < 1.f && t2 > 0.f)) continue;
        if (t2 > 1.f) t2 = 1.f;
        if (t1 < 0.f) t1 = 0.f;
        const float scale = t2 - t1;
        const FaceViseme& v = scenes_->viseme(p.viseme);
        if (v.setting[0] < 0) continue;
        float amount[3] = {2.f * strength, 0, 0};
        if (strength > 0.6f) {
            if (v.setting[1] >= 0) {
                const float f = (1.f - strength) / 0.4f;
                amount[0] = f * 2.f * 0.6f;
                amount[1] = 1.f - f;
            } else amount[0] = 2.f * 0.6f;
        } else if (strength < 0.4f) {
            if (v.setting[2] >= 0) {
                const float f = (0.4f - strength) / 0.4f;
                amount[0] = (1.f - f) * 2.f * 0.4f;
                amount[2] = f;
            } else amount[0] = 2.f * 0.4f;
        }
        for (int c = 0; c < 3; ++c)
            if (amount[c] != 0 && v.setting[c] >= 0) add_viseme(scenes_->setting(static_cast<uint32_t>(v.setting[c])), amount[c] * scale);
    }
}

void Face::update(float dt) {
    if (!model_ || !model_->ok()) return;
    for (size_t k = 0; k < ctl_.size(); ++k) ctl_[k] = clampf(0.f, model_->ctl[k].min, model_->ctl[k].max);
    if (!scene_.empty() && ok()) {
        time_ += dt;
        for (const Event& e : scene_.events)
            if (e.actor == actor_ && e.kind == EV_EXPRESSION && time_ >= e.start && time_ <= e.end)
                add_expression(scenes_->setting(e.setting), ramp(e.ramp, time_ - e.start, e.end - e.start));
    }
    // [Bin] client.dll 0x10259339: a blink every 1.5 to 4 s; [SDK] blink_duration 0.2.
    if ((blink_in_ -= dt) <= 0) {
        blink_in_ = random(1.5f, 4.f);
        blink_t_ = 0.2f;
    }
    if (blink_t_ > 0) {
        float b = cosf(blink_t_ * 3.14159265f * 0.5f / 0.2f);
        blink_t_ -= dt;
        if (b > 0.f && b < 1.f && blink_ctl_ >= 0) {
            b = sqrtf(b) * 2.f;
            if (b > 1.f) b = 2.f - b;
            float& c = ctl_[static_cast<size_t>(blink_ctl_)];
            c = clampf(c + clampf(b, 0.f, 1.f), 0.f, 1.f);
        }
    }
    if (!scene_.empty() && ok()) {
        for (const Event& e : scene_.events)
            if (e.actor == actor_ && e.kind == EV_SPEAK) speak(e);
        if (time_ > length_) scene_ = Scene();
    }
    // v1.1.0 the rules read nothing else: with the same controllers (a face at rest) they give the same weights again.
    if (ran_.size() != ctl_.size() || memcmp(ran_.data(), ctl_.data(), ctl_.size() * sizeof(float)) != 0) {
        model_->run(ctl_.data(), now_.data());
        ran_ = ctl_;
    }
    // [SDK] the delayed weights: ExponentialDecay(0.8, 0.033, dt).
    const float d = dt > 0 ? expf(logf(0.8f) / 0.033f * dt) : 1.f;
    moved_ = false;
    for (size_t k = 0; k < now_.size(); ++k) {
        slow_[k] = slow_[k] * d + now_[k] * (1.f - d);
        if (fabsf(slow_[k]) < 1e-4f) slow_[k] = 0.f;
    }
    for (uint32_t k = 0; k < model_->h->flexes.count && !moved_; ++k) {
        const FaceFlex& f = model_->flexes[k];
        for (const int desc : {f.desc, f.pair}) {
            if (desc < 0) continue;
            if (target_ramp(now_[static_cast<size_t>(desc)], f.target) > 0.001f || target_ramp(slow_[static_cast<size_t>(desc)], f.target) > 0.001f) moved_ = true;
        }
    }
}

const std::string* Face::gesture(float* cycle, float* weight) const {
    for (size_t k = scene_.events.size(); k-- > 0;) {
        const Event& e = scene_.events[k];
        if (e.kind != EV_GESTURE || e.actor != actor_ || time_ < e.start || time_ >= e.end || e.end <= e.start) continue;
        *cycle = clampf(gesture_cycle(e.tags, (time_ - e.start) / (e.end - e.start)), 0.f, 1.f);
        *weight = ramp(e.ramp, time_ - e.start, e.end - e.start);
        return &e.name;
    }
    return nullptr;
}

// [SDK] mstudiovertanim_t: "speed" (how far the vertex goes, of the farthest) mixes the weight
// now with the delayed one, "side" the two sides' weights.
void Face::apply(uint8_t* v, size_t stride, size_t pos_at, size_t normal_at, const int16_t* to) const {
    if (!model_ || !model_->ok()) return;
    for (uint32_t k = 0; k < model_->h->flexes.count; ++k) {
        const FaceFlex& f = model_->flexes[k];
        const size_t a = static_cast<size_t>(f.desc), b = static_cast<size_t>(f.pair >= 0 ? f.pair : f.desc);
        const float n0 = target_ramp(now_[a], f.target), n1 = target_ramp(now_[b], f.target);
        const float s0 = target_ramp(slow_[a], f.target), s1 = target_ramp(slow_[b], f.target);
        if (n0 < 0.001f && n1 < 0.001f && s0 < 0.001f && s1 < 0.001f) continue;
        // w = speed * (now) + (1 - speed) * (delayed), each between its two sides.
        const float i255 = 1.f / 255.f;
        const float c0 = s0, c1 = (s1 - s0) * i255, c2 = (n0 - s0) * i255, c3 = ((n1 - n0) - (s1 - s0)) * i255 * i255;
        const FaceDelta* d = model_->deltas + f.first;
        for (uint32_t j = 0; j < f.count; ++j, ++d) {
            const int at = to[d->vertex];
            if (at < 0) continue;
            const float side = d->side, speed = d->speed;
            const float w = c0 + c1 * side + c2 * speed + c3 * speed * side;
            const float wp = w * f.pos_scale, wn = w * f.normal_scale;
            float* p = reinterpret_cast<float*>(v + static_cast<size_t>(at) * stride + pos_at);
            float* n = reinterpret_cast<float*>(v + static_cast<size_t>(at) * stride + normal_at);
            p[0] += wp * d->pos[0];
            p[1] += wp * d->pos[1];
            p[2] += wp * d->pos[2];
            n[0] += wn * d->normal[0];
            n[1] += wn * d->normal[1];
            n[2] += wn * d->normal[2];
        }
    }
}

}  // namespace face
