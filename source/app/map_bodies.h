// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.0 the dead bodies the maps lay out (prop_ragdoll: No Mercy's officers, Crash Course's soldiers, ...),
// skinned as the converter left them at rest (shared/vrag_format.h; tools/l4d2conv/src/bodies.*).
//
// They lie still: their matrices are worked out once. Culled by the frustum and the PVS, faded by the
// game's prop rule (render/prop_fade.h). [Ours] shots do not push them; their "skin" is the model's first.
#pragma once

#include <vector>

#include "../game/entities.h"
#include "../render/character_renderer.h"
#include "../render/mat4.h"
#include "../render/prop_fade.h"

class MapBodies {
public:
    static constexpr int kMaxModels = 8, kMaxBodies = 32;

    bool init();
    // A new map. A map converted before this has no file: said once, and none are drawn.
    void setup(ent::System& ents, const char* data_dir, const char* map, render::TexFilter filter);
    void clear();
    // `alpha`: what the prop fade leaves of a box, 0..1 (WorldRenderer::prop_opacity); `in_pvs` as for the crowd.
    struct View {
        const rmath::Mat4* vp = nullptr;
        const float* fog = nullptr;
        const float* fog_color = nullptr;
        float (*alpha)(void* ctx, const float mn[3], const float mx[3], const propfade::Range& r) = nullptr;
        bool (*in_pvs)(void* ctx, const float mn[3], const float mx[3]) = nullptr;
        void* ctx = nullptr;
    };
    void draw(const View& v, ent::System& ents, render::CharacterDrawStats* stats);
    int count() const { return static_cast<int>(bodies_.size()); }
    // The middle of the one nearest to `p` (the test script looks at it), and its entity; -1 without any.
    int nearest(const float p[3], float at[3]) const;

private:
    struct Body {
        int entity = -1, model = -1;
        uint32_t groups = 0;
        float mins[3], maxs[3], light[3];
        propfade::Range fade;
        std::vector<float> skin;  // 3x4 a bone
    };
    render::CharacterRenderer renderer_;
    bool ready_ = false;
    render::CharacterModel models_[kMaxModels];
    int model_count_ = 0;
    std::vector<Body> bodies_;
};
