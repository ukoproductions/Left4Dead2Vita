// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.4: the light of the lamps that change (maps/<name>.vlamp, source/shared/vlamp_format.h).
//
// [SDK] as the engine's R_BuildLightMap: every light style has its own lightmap, and what a surface shows is
// their sum at the styles' strengths now. The pages on the GPU are the sums, made in place wherever a style
// has changed: what is in sight first, and the rest when it comes into sight. The props' baked colours the
// same way. For what moves, the lamps themselves: light_at.
#pragma once

#include <stdint.h>

#include <vector>

#include "../platform/file.h"
#include "../platform/jobs.h"
#include "collision.h"
#include "lamp_math.h"
#include "light_style.h"
#include "vlamp_format.h"
#include "vmap_reader.h"

namespace render {

class LampLight {
public:
    void init(plat::Jobs* jobs) { jobs_ = jobs; }
    // Before the map's textures and props are uploaded: they tell where they are (page, prop). False (logged):
    // no file, another map's, or no memory; the map then has only the light that never changes.
    bool load(const char* data_dir, const char* map, const vmapfmt::VmapView& v);
    void unload();  // before those textures go
    const vlampfmt::View& file() const { return view_; }
    bool ok() const { return view_.header != nullptr; }

    // Lightmap page `n` goes up: its texels (R G B A), and where the GPU reads them (R G B, rows of `stride`).
    void page(uint32_t n, const uint8_t* rgba, uint32_t w, uint32_t h, uint8_t* gpu, uint32_t stride);
    // A prop's colours (R G B A by vertex), if a lamp reaches it.
    bool reaches_prop(uint32_t instance) const { return instance < prop_of_.size() && prop_of_[instance] >= 0; }
    void prop(uint32_t instance, const uint8_t* rgba, uint8_t* gpu);

    // The styles' strengths now (lightstyle::kStyles of them), each frame before the world is drawn.
    void set(const float* strength);
    // What is in sight this frame: chunks and prop instances. What of it is out of date is made anew. The first
    // time everything is.
    void seen(const uint32_t* chunks, uint32_t chunk_count, const uint32_t* props, uint32_t prop_count, const uint32_t* more, uint32_t more_count);

    // What the lamps add to a model's light cube at `p` ([Bin] engine.dll's light cache: the lamp's falloff and
    // cone, and nothing of the world more than 8 units before it). Any thread (not while set() runs).
    void light_at(const float p[3], const coll::World& world, float cube[6][3]);

    struct Stats {
        uint32_t patches = 0, props = 0, colors = 0, frames = 0;
        float ms = 0, ms_max = 0;
    };
    Stats take_stats() {
        const Stats s = stats_;
        stats_ = Stats();
        return s;
    }

private:
    struct Place {  // of a patch
        uint32_t base = 0;       // into base_, bytes
        uint8_t* gpu = nullptr;  // its page's
        uint32_t stride = 0;
    };
    struct PropPlace {
        uint32_t base = 0;  // into prop_base_, vertices
        uint8_t* gpu = nullptr;
    };
    bool stale(const uint8_t* styles, int n, const uint8_t* made) const {
        for (int i = 0; i < n; ++i)
            if (level_[styles[i]] != made[i]) return true;
        return false;
    }
    int tables(const uint8_t* styles, int n, const uint8_t* first, uint32_t bytes, const uint8_t** light, const uint32_t** table) const;
    void make_patch(uint32_t i);
    void make_prop(uint32_t i);
    static void work(void* self, int index, int worker);
    void queue(uint32_t item, uint32_t colors);

    plat::Jobs* jobs_ = nullptr;
    plat::FileData file_;
    vlampfmt::View view_;
    std::vector<uint8_t> base_, prop_base_;  // what never changes: R G B; R G B A
    std::vector<Place> places_;
    std::vector<PropPlace> prop_places_;
    std::vector<uint8_t> made_, prop_made_;    // vlampfmt::kMaxStyles a patch: the levels it was made with
    std::vector<uint8_t> stale_, prop_stale_;  // 1: out of date; 2: in this frame's work
    std::vector<uint32_t> chunk_first_, chunk_patches_;  // chunk -> patches
    std::vector<int32_t> prop_of_;                       // instance -> prop patch, -1
    uint8_t level_[lightstyle::kStyles] = {};            // each style's letter from 'a'
    std::vector<uint32_t> table_;                        // 256 for each style: lampmath::scaled
    uint32_t stale_count_ = 0;
    bool first_ = true;
    std::vector<uint32_t> work_;  // patches, and props from kPropItem on
    uint32_t work_colors_ = 0;
    static constexpr uint32_t kPropItem = 0x80000000u;
    // Whether a lamp sees a place: the world stands still, so by lamp and cell, remembered. v1.0.6 One word each, 31
    // bits of the key and the answer, read and written whole: the workers ask too, and if two of them work out the
    // same one they write the same.
    std::vector<uint32_t> sight_;
    Stats stats_;
};

// The map's changing lamps (null: none), for the texture cache, the world and the models' light.
extern LampLight* g_lamp_light;

}  // namespace render
