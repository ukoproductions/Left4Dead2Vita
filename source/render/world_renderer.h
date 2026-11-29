// Draws a loaded .vmap: one static VBO (all vertices) + one static IBO (all indices),
// chunk-level frustum culling, one glDrawElements per material draw.
// Pass 1: opaque + alpha-tested materials (depth write on). Pass 2: translucent materials
// (alpha blend, depth write off), drawn after all opaque geometry.
#pragma once

#include <stdint.h>

#include "mat4.h"
#include "texture_cache.h"
#include "vmap_reader.h"

namespace render {

enum class ShadeMode : int {
    Textured = 0,  // base texture * directional light
    MaterialLit,   // flat material colour * directional light (task 6 look)
    Normals,       // world normal as colour
    Chunks,        // one colour per chunk (shows the culling granularity)
    Count
};

const char* shade_mode_name(ShadeMode m);

struct DrawStats {
    uint32_t chunks_total = 0, chunks_drawn = 0;
    uint32_t draws = 0, triangles = 0, texture_binds = 0;
};

class WorldRenderer {
public:
    // Compiles the shaders (runtime, via vitaGL/libshacccg). Returns false and logs on error.
    bool init();
    // Uploads geometry from a validated view. The view's buffer may be freed afterwards.
    bool load(const vmapfmt::VmapView& v);
    void unload();
    bool loaded() const { return vbo_ != 0; }

    void draw(const rmath::Mat4& view_proj, ShadeMode mode, const TextureCache& tex, DrawStats* stats);

private:
    struct ChunkInfo {
        float mn[3], mx[3];
        uint32_t first_vertex, first_draw, draw_count;
    };
    struct DrawInfo {
        uint32_t material, first_index, index_count;
    };
    struct MatInfo {
        float color[4];
        uint32_t texture;  // vmap texture index or kNone
        uint32_t flags;    // vmapfmt::MaterialFlags
    };

    void draw_pass(const rmath::Frustum& fr, ShadeMode mode, const TextureCache& tex, bool translucent, DrawStats& s);

    unsigned program_ = 0;
    int u_mvp_ = -1, u_color_ = -1, u_mode_ = -1, u_light_ = -1, u_tex_ = -1, u_alpha_test_ = -1;
    unsigned vbo_ = 0, ibo_ = 0;
    ChunkInfo* chunks_ = nullptr;
    uint32_t chunk_count_ = 0;
    DrawInfo* draws_ = nullptr;
    uint32_t draw_count_ = 0;
    MatInfo* mats_ = nullptr;
    uint32_t material_count_ = 0;
    bool any_translucent_ = false;
};

}  // namespace render
