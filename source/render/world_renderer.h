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
    uint32_t draws = 0, triangles = 0, texture_binds = 0, program_switches = 0;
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
        uint32_t texture;   // vmap texture index or kNone
        uint32_t texture2;  // WorldVertexTransition second layer or kNone
        uint32_t flags;    // vmapfmt::MaterialFlags
    };

    struct Program {
        unsigned id = 0;
        int mvp = -1, color = -1, mode = -1, light = -1, tex = -1, tex2 = -1, alpha_test = -1;
    };

    bool link(const char* vs, const char* fs, const char* name, Program& p);
    void draw_pass(const rmath::Frustum& fr, ShadeMode mode, const TextureCache& tex, bool translucent, DrawStats& s);

    Program base_, blend_;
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
