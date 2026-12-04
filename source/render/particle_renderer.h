// Task 25: draws particles::System. SpriteCard materials ([SDK] spritecard shader, the .vmt
// values from pcfconv): camera-facing sprites turned by the particle's roll, or trails along
// the velocity (render_sprite_trail); the sheet frame for the particle's age, blended with the
// next one when the material has $blendframes; texture x colour x $overbrightfactor; alpha
// blended, additive, or $addself; sprites limited to $maxsize of the screen and faded between
// $startfadesize and $endfadesize. Depth tested, not written. Fog as the world's.
#pragma once

#include <stdint.h>

#include <vector>

#include "mat4.h"
#include "../game/particles.h"

namespace render {

struct ParticleView {
    rmath::Mat4 view_proj;
    float eye[3], fwd[3], right[3], up[3];
    float tan_half_vfov;          // of the projection drawn with
    float fog[3] = {0, 0, 0};     // as WorldRenderer (rmath::fog_params)
    float fog_color[3] = {0, 0, 0};
};

struct ParticleDrawStats {
    uint32_t particles = 0, draws = 0;
};

class ParticleRenderer {
public:
    bool init();  // compiles the program; false (logged) on error
    // Loads each material's texture (<data_dir>/textures/<texture>.vtex).
    void load(const char* data_dir, const vpcf::View& v);
    // Draws the systems with SYS_VIEW_MODEL set to `view_model`.
    void draw(const particles::System& s, const ParticleView& pv, bool view_model, ParticleDrawStats* stats);

private:
    struct Prog {
        unsigned id = 0;
        int vp = -1, fog = -1, fog_color = -1, tex = -1, params = -1;
    };
    Prog progs_[3];               // by vpcf::Blend: alpha, additive, addself
    bool ready_ = false;
    std::vector<unsigned> tex_;   // per material (0: missing)
    std::vector<float> verts_;          // four corners per particle
    std::vector<uint16_t> quad_idx_;    // 0 1 2 0 2 3 per quad (built once, grows)
    std::vector<uint32_t> order_;
};

}  // namespace render
