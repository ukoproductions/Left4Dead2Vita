// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "prop_anims.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include <string>
#include <vector>

namespace {

// [SDK] mathlib AngleMatrix: pitch, yaw, roll (degrees) to a 3x4 row-major matrix with the
// translation in the last column.
void angle_matrix(const float ang[3], const float org[3], float m[12]) {
    const float d = 3.14159265f / 180.f;
    const float sp = sinf(ang[0] * d), cp = cosf(ang[0] * d);
    const float sy = sinf(ang[1] * d), cy = cosf(ang[1] * d);
    const float sr = sinf(ang[2] * d), cr = cosf(ang[2] * d);
    m[0] = cp * cy; m[1] = sr * sp * cy - cr * sy; m[2] = cr * sp * cy + sr * sy; m[3] = org[0];
    m[4] = cp * sy; m[5] = sr * sp * sy + cr * cy; m[6] = cr * sp * sy - sr * cy; m[7] = org[1];
    m[8] = -sp;     m[9] = sr * cp;                m[10] = cr * cp;               m[11] = org[2];
}

void stem_of(const std::string& model, char* out, size_t n) {
    // "models/props_vehicles/helicopter_rescue.mdl" -> "helicopter_rescue"
    size_t s = model.find_last_of("/\\");
    s = s == std::string::npos ? 0 : s + 1;
    size_t e = model.rfind('.');
    if (e == std::string::npos || e < s) e = model.size();
    std::string r = model.substr(s, e - s);
    for (char& c : r) c = static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
    snprintf(out, n, "%s", r.c_str());
}

// v0.62.9 a prop's sequence events, as PropAnims::Event.
struct PropSink : anim::EventSink {
    std::vector<PropAnims::Event>* out;
    int entity;
    PropSink(std::vector<PropAnims::Event>* o, int e) : out(o), entity(e) {}
    void on_event(const char* name, int32_t id, const char* options) override {
        PropAnims::Event ev;
        ev.entity = entity;
        char fx[64] = "", how[64] = "", at[64] = "";
        if (strcmp(name, "AE_CL_CREATE_PARTICLE_EFFECT") == 0) {
            if (sscanf(options ? options : "", "%63s %63s %63s", fx, how, at) < 1) return;
            ev.follow = strncasecmp(how, "follow_", 7) == 0;
            ev.name = fx;
            ev.attachment = at;
        } else if (id == 5004 || strcmp(name, "AE_CL_PLAYSOUND") == 0 || strcmp(name, "AE_SV_PLAYSOUND") == 0) {
            if (!options || !options[0]) return;
            ev.sound = true;
            ev.name = options;
        } else {
            return;
        }
        if (out->size() < 64) out->push_back(ev);
    }
};

}  // namespace

bool PropAnims::init() {
    ready_ = renderer_.init();
    return ready_;
}

void PropAnims::clear() {
    posed_ = -1;
    for (int i = 0; i < model_count_; ++i) models_[i].body.unload();
    for (int i = 0; i < lib_count_; ++i) libs_[i].unload();
    model_count_ = lib_count_ = prop_count_ = 0;
    events_.clear();
}

int PropAnims::lib_index(const char* name, const char* data_dir) {
    for (int i = 0; i < lib_count_; ++i)
        if (strcmp(libs_[i].name, name) == 0) return libs_[i].ok ? i : -1;
    if (lib_count_ == kMaxLibs) return -1;
    render::AnimLibrary& l = libs_[lib_count_++];
    l.load(data_dir, name, "props");
    snprintf(l.name, sizeof l.name, "%s", name);
    return l.ok ? lib_count_ - 1 : -1;
}

int PropAnims::model_index(const char* stem, const char* data_dir, render::TexFilter filter, void (*log)(const char*, ...)) {
    for (int i = 0; i < model_count_; ++i)
        if (strcmp(models_[i].body.name, stem) == 0) return models_[i].ok ? i : -1;
    if (model_count_ == kMaxModels) return -1;
    Model& m = models_[model_count_++];
    m.ok = false;
    if (!m.body.load(data_dir, stem, filter, "props")) {
        snprintf(m.body.name, sizeof m.body.name, "%s", stem);
        if (log) log("animated prop %s: no props/%s.vchr (reconvert the maps): drawn still", stem, stem);
        return -1;
    }
    const vchrfmt::VanmView* libs[anim::kMaxRigLibs];
    int nl = 0;
    for (uint32_t k = 0; k < m.body.view.header->anim_libs.count && nl < anim::kMaxRigLibs; ++k) {
        const int li = lib_index(m.body.view.str(m.body.view.anim_libs[k]), data_dir);
        if (li >= 0) libs[nl++] = &libs_[li].view;
    }
    if (m.body.view.header->bones.count > render::kMaxSkinBones || !m.rig.init(m.body.view, libs, nl)) {
        if (log) log("animated prop %s: no usable animation library or too many bones (%u)", stem, m.body.view.header->bones.count);
        return -1;
    }
    m.ok = true;
    const vchrfmt::VchrHeader& h = *m.body.view.header;
    m.reach.assign(h.bones.count, 0.f);
    for (uint32_t b = 0; b < h.bones.count; ++b) {
        const float* t = m.body.view.bones[b].pose_to_bone;  // model to bone: the distance is the same there
        for (int c = 0; c < 8; ++c) {
            const float p[3] = {c & 1 ? h.bounds_max[0] : h.bounds_min[0], c & 2 ? h.bounds_max[1] : h.bounds_min[1], c & 4 ? h.bounds_max[2] : h.bounds_min[2]};
            float d2 = 0;
            for (int r = 0; r < 3; ++r) {
                const float v = t[r * 4] * p[0] + t[r * 4 + 1] * p[1] + t[r * 4 + 2] * p[2] + t[r * 4 + 3];
                d2 += v * v;
            }
            m.reach[b] = fmaxf(m.reach[b], sqrtf(d2));
        }
    }
    return model_count_ - 1;
}

void PropAnims::setup(ent::System& ents, const char* data_dir, render::TexFilter filter, void (*log)(const char*, ...)) {
    clear();
    if (!ready_) return;
    auto place = [&](int e, Prop& p) {
        float org[3] = {0, 0, 0}, ang[3] = {0, 0, 0};
        sscanf(ents.value(e, "origin").c_str(), "%f %f %f", &org[0], &org[1], &org[2]);
        sscanf(ents.value(e, "angles").c_str(), "%f %f %f", &ang[0], &ang[1], &ang[2]);
        angle_matrix(ang, org, p.place);
    };
    auto hang = [&](Prop& p, const char* stem) {
        const follow::Model* f = follow::find(stem);
        if (!f || ents.model_of(p.entity) < 0) return;
        const vchrfmt::VchrView& v = models_[p.model].body.view;
        for (uint32_t b = 0; f->bone && b < v.header->bones.count; ++b)
            if (strcasecmp(v.str(v.bones[b].name), f->bone) == 0) p.bone = static_cast<int>(b);
        if (p.bone >= 0) follow(ents, p);
        else ents.set_follower(p.entity, nullptr);
    };
    for (int e : ents.animated_props()) {
        if (prop_count_ == kMaxProps) break;
        char stem[64];
        stem_of(ents.value(e, "model"), stem, sizeof stem);
        if (!stem[0]) continue;
        const int mi = model_index(stem, data_dir, filter, log);
        if (mi < 0) continue;
        Prop& p = props_[prop_count_++];
        p = Prop();
        p.entity = e;
        p.model = mi;
        p.anim.reset(&models_[mi].rig);
        place(e, p);
        p.def = default_clip(ents, e, models_[mi].rig);
        p.anim.play(p.def);
        hang(p, stem);
        // [SDK] "lightingorigin": the point a prop whose own origin is in a wall is lit from
        // (c1m2's gun shop slot was black without it).
        p.paint = ents.paint(e);
        const std::string lo = ents.value(e, "lightingorigin");
        const int le = lo.empty() ? -1 : ents.find(lo.c_str());
        if (le >= 0) {
            p.lit_at = true;
            ents.position(le, p.light);
        }
        ents.set_anim_drawn(e, true);
    }
    // v0.67.0 the ones that stand still: once.
    for (int e = 0; e < static_cast<int>(ents.count()); ++e) {
        if (ents.model_of(e) < 0 || !ents.is_class(e, "prop_dynamic")) continue;
        char stem[64];
        stem_of(ents.value(e, "model"), stem, sizeof stem);
        const follow::Model* f = follow::find(stem);
        if (!f) continue;
        bool ours = false;
        for (int i = 0; i < prop_count_; ++i) ours = ours || props_[i].entity == e;
        const int mi = ours ? -1 : model_index(stem, data_dir, filter, log);
        if (mi < 0) continue;
        Prop p;
        p.entity = e;
        p.model = mi;
        p.anim.reset(&models_[mi].rig);
        place(e, p);
        p.anim.play(default_clip(ents, e, models_[mi].rig));
        hang(p, stem);
    }
    // v1.1.0 What the map can have them play is read now, not when it does (a user's log: 2.2 MB in one step as the bridge of
    // c5m3 was hit, 0.28 s). [Ours] It is needed for certain, so it may take more of the heap than what is only likely.
    std::vector<std::string> named{"idle"};
    for (const char* in : {"SetAnimation", "SetAnimationNoReset", "SetDefaultAnimation"}) ents.asked_of(in, &named);
    for (int i = 0; i < prop_count_; ++i) named.push_back(ents.value(props_[i].entity, "DefaultAnim"));
    std::vector<const char*> labels;
    for (const std::string& n : named)
        if (!n.empty()) labels.push_back(n.c_str());
    for (int i = 0; i < lib_count_; ++i) libs_[i].want_labels(labels.data(), static_cast<int>(labels.size()), 8u << 20);
    if (log && prop_count_) log("animated props: %d (%d models)", prop_count_, model_count_);
}

anim::SeqRef PropAnims::default_clip(ent::System& ents, int e, const anim::Rig& rig) const {
    anim::SeqRef s;
    const std::string da = ents.value(e, "DefaultAnim");
    if (!da.empty()) s = anim::find_sequence(rig, da.c_str());
    if (!s.valid()) s = anim::find_sequence(rig, "idle");
    return s.valid() ? s : anim::SeqRef{0, 0};  // [SDK] sequence 0 when nothing else
}

// v0.67.0 The map has its collision as if the bone lay in the prop's origin: P x p for the prop's place P. Now it is P x B x p.
void PropAnims::follow(ent::System& ents, Prop& p) {
    posed_ = -1;
    p.anim.pose(&pose_, &scratch_);
    anim::skin_matrices(models_[p.model].body.view, pose_, p.place, skin_, &scratch_);
    float back[12], to[12];
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) back[r * 4 + c] = p.place[c * 4 + r];
        back[r * 4 + 3] = -(p.place[r] * p.place[3] + p.place[4 + r] * p.place[7] + p.place[8 + r] * p.place[11]);
    }
    anim::mul34(scratch_.world + p.bone * 12, back, to);
    if (memcmp(to, p.hung, sizeof to) == 0) return;
    memcpy(p.hung, to, sizeof to);
    ents.set_follower(p.entity, to);
}

void PropAnims::update(float dt, ent::System& ents) {
    posed_ = -1;
    std::vector<ent::AnimCommand>& cmds = ents.anim_commands();
    for (const ent::AnimCommand& c : cmds) {
        for (int i = 0; i < prop_count_; ++i) {
            Prop& p = props_[i];
            if (p.entity != c.entity) continue;
            const anim::Rig& rig = models_[p.model].rig;
            if (c.kind == ent::AnimCommand::Rate) {
                p.anim.set_rate(static_cast<float>(atof(c.param.c_str())));
                continue;
            }
            const anim::SeqRef s = anim::find_sequence(rig, c.param.c_str());
            if (!s.valid()) continue;
            if (c.kind == ent::AnimCommand::SetDefault) {
                p.def = s;
                if (!p.playing_set) p.anim.play(s);
            } else {
                p.anim.play(s);
                p.playing_set = true;
            }
        }
    }
    cmds.clear();
    for (int i = 0; i < prop_count_; ++i) {
        Prop& p = props_[i];
        if (!ents.alive(p.entity)) continue;
        PropSink sink(&events_, p.entity);
        p.anim.advance(dt, ents.drawn(p.entity) ? &sink : nullptr);  // [SDK] client events: only of what is drawn
        if (p.playing_set && p.anim.finished()) {
            p.playing_set = false;
            ents.animation_done(p.entity);
            // [SDK] back to the default animation when the map gave one; else the last frame holds.
            if (!ents.value(p.entity, "DefaultAnim").empty() && p.def.valid()) p.anim.play(p.def);
        }
        if (p.bone >= 0 && (p.follow_in -= dt) <= 0 && !(p.rests && p.anim.finished())) {
            p.follow_in = follow::kEvery;
            p.rests = p.anim.finished();
            follow(ents, p);
        }
    }
}

void PropAnims::draw(const rmath::Mat4& vp, const float fog[3], const float fog_color[3], ent::System& ents, render::CharacterDrawStats* stats,
                     bool (*in_pvs)(void* ctx, const float mn[3], const float mx[3]), void* ctx) {
    if (!ready_ || prop_count_ == 0) return;
    posed_ = -1;
    const rmath::Frustum fr = rmath::frustum_from(vp);
    bool begun = false;
    for (int i = 0; i < prop_count_; ++i) {
        Prop& p = props_[i];
        if (!ents.drawn(p.entity)) continue;
        const Model& m = models_[p.model];
        // v0.47: [Ours] models/ghostanim*.mdl are camera rigs for the intros (what the intro
        // cameras ride), not scenery: not drawn.
        if (strncasecmp(m.body.name, "ghostanim", 9) == 0) continue;
        float world[12];
        anim::mul34(ents.transform(p.entity).m, p.place, world);
        if (p.skin.empty() || memcmp(world, p.shown_at, sizeof world) != 0 || !p.anim.poses_as(p.shown)) {
            p.skin.resize(m.reach.size() * 12);
            p.anim.pose(&pose_, &scratch_);
            anim::skin_matrices(m.body.view, pose_, world, p.skin.data(), &scratch_);
            // v0.66.0 no vertex is farther from its bones than `reach`: a box round them holds the mesh.
            for (int a = 0; a < 3; ++a) p.mn[a] = 1e30f, p.mx[a] = -1e30f;
            for (size_t b = 0; b < m.reach.size(); ++b)
                for (int a = 0; a < 3; ++a) {
                    const float o = scratch_.world[b * 12 + static_cast<size_t>(a) * 4 + 3];
                    p.mn[a] = fminf(p.mn[a], o - m.reach[b]);
                    p.mx[a] = fmaxf(p.mx[a], o + m.reach[b]);
                }
            p.shown = p.anim;
            memcpy(p.shown_at, world, sizeof world);
        }
        if (rmath::aabb_outside(fr, p.mn, p.mx) || (in_pvs && !in_pvs(ctx, p.mn, p.mx))) continue;
        if (!begun) {
            renderer_.begin(vp, fog, fog_color);
            begun = true;
        }
        const float at[3] = {world[3], world[7], world[11]};  // v0.50: lit at its origin
        renderer_.light_at(p.lit_at ? p.light : at);
        renderer_.paint(p.paint);
        renderer_.draw(m.body, p.skin.data(), 0, stats);
    }
    if (begun) renderer_.end();
}

void PropAnims::set_aim(int e, float yaw, float pitch) {
    posed_ = -1;
    for (int i = 0; i < prop_count_; ++i)
        if (props_[i].entity == e) {
            props_[i].anim.set_param("MiniGun_Horizontal", yaw);
            props_[i].anim.set_param("MiniGun_Vertical", pitch);
        }
}

bool PropAnims::origin(int e, ent::System& ents, float pos[3], float axis[3][3]) const {
    for (int i = 0; i < prop_count_; ++i) {
        if (props_[i].entity != e) continue;
        float w[12];
        anim::mul34(ents.transform(e).m, props_[i].place, w);
        for (int r = 0; r < 3; ++r) {
            pos[r] = w[r * 4 + 3];
            for (int c = 0; c < 3; ++c) axis[c][r] = w[r * 4 + c];
        }
        return true;
    }
    return false;
}

bool PropAnims::middle(int e, ent::System& ents, float pos[3]) {
    for (int i = 0; i < prop_count_; ++i) {
        Prop& p = props_[i];
        if (p.entity != e) continue;
        const vchrfmt::VchrView& v = models_[p.model].body.view;
        float world[12];
        anim::mul34(ents.transform(p.entity).m, p.place, world);
        p.anim.pose(&pose_, &scratch_);
        anim::skin_matrices(v, pose_, world, skin_, &scratch_);
        posed_ = i;
        memcpy(posed_at_, world, sizeof world);
        const uint32_t n = v.header->bones.count;
        for (int a = 0; a < 3; ++a) pos[a] = 0;
        for (uint32_t b = 0; b < n; ++b)
            for (int a = 0; a < 3; ++a) pos[a] += scratch_.world[b * 12 + a * 4 + 3] / static_cast<float>(n);
        return n > 0;
    }
    return false;
}

bool PropAnims::attachment(int e, const char* name, ent::System& ents, float pos[3], float axis[3][3]) {
    for (int i = 0; i < prop_count_; ++i) {
        Prop& p = props_[i];
        if (p.entity != e) continue;
        const Model& m = models_[p.model];
        const vchrfmt::VchrView& v = m.body.view;
        for (uint32_t k = 0; k < v.header->attachments.count; ++k) {
            const vchrfmt::VchrAttachment& a = v.attachments[k];
            if (strcasecmp(v.str(a.name), name) != 0) continue;
            float world[12];
            anim::mul34(ents.transform(p.entity).m, p.place, world);
            if (posed_ != i || memcmp(posed_at_, world, sizeof world) != 0) {
                p.anim.pose(&pose_, &scratch_);
                anim::skin_matrices(v, pose_, world, skin_, &scratch_);
                posed_ = i;
                memcpy(posed_at_, world, sizeof world);
            }
            float mtx[12];
            if (a.bone >= 0) anim::mul34(scratch_.world + a.bone * 12, a.local, mtx);
            else anim::mul34(world, a.local, mtx);
            for (int r = 0; r < 3; ++r) {
                pos[r] = mtx[r * 4 + 3];
                for (int c = 0; c < 3; ++c) axis[c][r] = mtx[r * 4 + c];
            }
            return true;
        }
        return false;
    }
    return false;
}
