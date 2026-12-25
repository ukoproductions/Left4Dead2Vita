// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "map_bodies.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include <string>

#include "../game/map_body.h"
#include "../platform/file.h"
#include "../platform/log.h"
#include "../shared/vrag_format.h"

bool MapBodies::init() {
    ready_ = renderer_.init();
    return ready_;
}

void MapBodies::clear() {
    for (int i = 0; i < model_count_; ++i) models_[i].unload();
    model_count_ = 0;
    bodies_.clear();
    bodies_.shrink_to_fit();
}

void MapBodies::setup(ent::System& ents, const char* data_dir, const char* map, render::TexFilter filter) {
    clear();
    if (!ready_) return;
    int wanted = 0;
    for (uint32_t i = 0; i < ents.count(); ++i) wanted += ents.is_class(static_cast<int>(i), "prop_ragdoll");
    if (!wanted) return;
    char path[256];
    snprintf(path, sizeof path, "%s/maps/%s.vrag", data_dir, map);
    plat::FileData file;
    vragfmt::View v;
    if (!plat::read_file(path, &file) || !vragfmt::parse(file.data, file.size, &v)) {
        LOGI("dead bodies: the map has %d, and no %s: convert the maps again", wanted, path);
        file.release();
        return;
    }
    int missing = 0;
    for (uint32_t i = 0; i < v.header->body_count && bodies_.size() < static_cast<size_t>(kMaxBodies); ++i) {
        const vragfmt::Body& rec = v.bodies[i];
        const int e = static_cast<int>(rec.entity);
        if (rec.entity >= ents.count() || !ents.is_class(e, "prop_ragdoll")) continue;  // not this map's file
        const std::string model = ents.value(e, "model");
        const size_t slash = model.find_last_of("/\\"), dot = model.rfind('.');
        std::string stem = model.substr(slash == std::string::npos ? 0 : slash + 1, dot == std::string::npos ? std::string::npos : dot - (slash == std::string::npos ? 0 : slash + 1));
        for (char& c : stem) c = c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c;
        int mi = -1;
        for (int k = 0; k < model_count_; ++k)
            if (stem == models_[k].name) mi = k;
        if (mi < 0) {
            if (model_count_ == kMaxModels) continue;
            render::CharacterModel& m = models_[model_count_++];
            mi = model_count_ - 1;
            // A common infected's model is among the characters; the rest come with the maps' animated props.
            const bool infected = strncasecmp(model.c_str(), "models/infected/", 16) == 0 || strncasecmp(model.c_str(), "models\\infected\\", 16) == 0;
            if (!m.load(data_dir, stem.c_str(), filter, infected ? "characters" : "props")) {
                snprintf(m.name, sizeof m.name, "%s", stem.c_str());
                m.ok = false;
                LOGI("dead bodies: no %s/%s.vchr: convert the animated props again", infected ? "characters" : "props", stem.c_str());
            }
        }
        const render::CharacterModel& m = models_[mi];
        if (!m.ok || m.view.header->bones.count != rec.bone_count || rec.bone_count > render::kMaxSkinBones) {
            ++missing;
            continue;
        }
        bodies_.emplace_back();
        Body& b = bodies_.back();
        b.entity = e;
        b.model = mi;
        b.groups = mapbody::groups(m.view, atoi(ents.value(e, "body").c_str()));
        memcpy(b.mins, rec.mins, sizeof b.mins);
        memcpy(b.maxs, rec.maxs, sizeof b.maxs);
        for (int a = 0; a < 3; ++a) b.light[a] = (b.mins[a] + b.maxs[a]) * 0.5f;
        auto key = [&](const char* k, float def) {
            const std::string s = ents.value(e, k);
            return s.empty() ? def : static_cast<float>(atof(s.c_str()));
        };
        b.fade = propfade::set_fade(key("fadescale", 1.f), key("fademindist", 0.f), key("fademaxdist", 0.f));
        b.skin.resize(rec.bone_count * 12);
        for (uint32_t k = 0; k < rec.bone_count; ++k)
            anim::mul34(v.matrices + (rec.first_matrix + k) * 12, m.view.bones[k].pose_to_bone, b.skin.data() + k * 12);
    }
    file.release();
    LOGI("dead bodies: %d of the map's %d (%d models)%s", count(), wanted, model_count_, missing ? ", some without a model" : "");
}

int MapBodies::nearest(const float p[3], float at[3]) const {
    int pick = -1;
    float best = 1e18f;
    for (const Body& b : bodies_) {
        float d2 = 0;
        for (int a = 0; a < 3; ++a) d2 += (b.light[a] - p[a]) * (b.light[a] - p[a]);
        if (d2 >= best) continue;
        best = d2;
        pick = b.entity;
        memcpy(at, b.light, sizeof b.light);
    }
    return pick;
}

void MapBodies::draw(const View& v, ent::System& ents, render::CharacterDrawStats* stats) {
    if (!ready_ || bodies_.empty()) return;
    const rmath::Frustum fr = rmath::frustum_from(*v.vp);
    bool begun = false;
    for (const Body& b : bodies_) {
        if (!ents.drawn(b.entity) || rmath::aabb_outside(fr, b.mins, b.maxs)) continue;
        if (v.in_pvs && !v.in_pvs(v.ctx, b.mins, b.maxs)) continue;
        const float a = v.alpha ? v.alpha(v.ctx, b.mins, b.maxs, b.fade) : 1.f;
        if (a <= 0.f) continue;
        if (!begun) {
            renderer_.begin(*v.vp, v.fog, v.fog_color);
            begun = true;
        }
        renderer_.light_at(b.light);
        renderer_.set_opacity(a);
        renderer_.draw(models_[b.model], b.skin.data(), 0, stats, b.groups);
    }
    if (begun) {
        renderer_.set_opacity(1.f);
        renderer_.end();
    }
}
