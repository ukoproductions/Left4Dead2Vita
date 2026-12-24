// Draws a map's 2D skybox: a cube centred on the eye, drawn before the world with depth test
// and depth writes off, so the world covers it. Face order and orientation follow Source
// (Quake 2): rt +X, lf -X, bk +Y, ft -Y, up, dn. Side textures cover the upper half of each
// side ($basetexturetransform "scale 1 2"); clamping repeats their bottom row below that.
#pragma once

#include <stdint.h>

#include "mat4.h"
#include "texture_cache.h"

namespace render {

class SkyRenderer {
public:
    bool init();  // compiles the sky program
    // Uses textures first .. first+5 of the cache (vmap header sky_texture), or none for kNone.
    void set(const TextureCache& tc, uint32_t first);
    void clear() { has_ = false; }
    bool has_sky() const { return has_; }
    // view_proj must be built from a view matrix WITHOUT translation (camera at the origin).
    void draw(const rmath::Mat4& view_proj_rot) const;

private:
    unsigned prog_ = 0;
    int mvp_ = -1, tex_ = -1;
    unsigned dim_ = 0;  // v0.66.0 while the scene is dimmed (flashlight.h g_scene)
    int dim_mvp_ = -1, dim_tex_ = -1, dim_scene_ = -1;
    unsigned vbo_ = 0;
    unsigned faces_[6] = {};
    bool has_ = false;
};

}  // namespace render
