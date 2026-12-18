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

}  // namespace

bool PropAnims::init() {
    ready_ = renderer_.init();
    return ready_;
}

void PropAnims::clear() {
    for (int i = 0; i < model_count_; ++i) models_[i].body.unload();
    for (int i = 0; i < lib_count_; ++i) libs_[i].unload();
    model_count_ = lib_count_ = prop_count_ = 0;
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
    return model_count_ - 1;
}

void PropAnims::setup(ent::System& ents, const char* data_dir, render::TexFilter filter, void (*log)(const char*, ...)) {
    clear();
    if (!ready_) return;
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
        float org[3] = {0, 0, 0}, ang[3] = {0, 0, 0};
        sscanf(ents.value(e, "origin").c_str(), "%f %f %f", &org[0], &org[1], &org[2]);
        sscanf(ents.value(e, "angles").c_str(), "%f %f %f", &ang[0], &ang[1], &ang[2]);
        angle_matrix(ang, org, p.place);
        const std::string da = ents.value(e, "DefaultAnim");
        if (!da.empty()) p.def = anim::find_sequence(models_[mi].rig, da.c_str());
        if (!p.def.valid()) p.def = anim::find_sequence(models_[mi].rig, "idle");
        if (!p.def.valid()) p.def = anim::SeqRef{0, 0};  // [SDK] sequence 0 when nothing else
        p.anim.play(p.def);
        ents.set_anim_drawn(e, true);
    }
    if (log && prop_count_) log("animated props: %d (%d models)", prop_count_, model_count_);
}

void PropAnims::update(float dt, ent::System& ents) {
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
        p.anim.advance(dt, nullptr);
        if (p.playing_set && p.anim.finished()) {
            p.playing_set = false;
            ents.animation_done(p.entity);
            // [SDK] back to the default animation when the map gave one; else the last frame holds.
            if (!ents.value(p.entity, "DefaultAnim").empty() && p.def.valid()) p.anim.play(p.def);
        }
    }
}

void PropAnims::draw(const rmath::Mat4& vp, const float fog[3], const float fog_color[3], ent::System& ents, render::CharacterDrawStats* stats) {
    if (!ready_ || prop_count_ == 0) return;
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
        p.anim.pose(&pose_);
        anim::skin_matrices(m.body.view, pose_, world, skin_);
        if (!begun) {
            renderer_.begin(vp, fog, fog_color);
            begun = true;
        }
        const float at[3] = {world[3], world[7], world[11]};  // v0.50: lit at its origin
        renderer_.light_at(at);
        renderer_.draw(m.body, skin_, 0, stats);
    }
    if (begun) renderer_.end();
}

void PropAnims::set_aim(int e, float yaw, float pitch) {
    for (int i = 0; i < prop_count_; ++i)
        if (props_[i].entity == e) {
            props_[i].anim.set_param("MiniGun_Horizontal", yaw);
            props_[i].anim.set_param("MiniGun_Vertical", pitch);
        }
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
            p.anim.pose(&pose_, &scratch_);
            anim::skin_matrices(v, pose_, world, skin_, &scratch_);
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
