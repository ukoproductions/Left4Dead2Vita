// Skinned characters (task 14b): .vchr models on static GPU buffers, .vanm animation
// libraries in RAM, and a GPU skinning program (3 bone weights per vertex, bone palette as
// uniform rows). Poses are built on the CPU by source/anim/pose.h as world-space skinning
// matrices, so the vertex program only needs the view-projection matrix.
#pragma once

#include <stdint.h>

#include "../platform/file.h"
#include "mat4.h"
#include "texture_cache.h"
#include "vchr_reader.h"

namespace render {

// Largest skeleton the skinning program accepts (uniform rows = 3 per bone). The witch has
// 67 bones, the spitter 69.
constexpr uint32_t kMaxSkinBones = 80;

struct CharacterModel {
    char name[64] = {};
    plat::FileData file;
    vchrfmt::VchrView view;
    unsigned vbo = 0, ibo = 0;
    unsigned* tex = nullptr;  // materials * variants (0 = missing, drawn white)
    uint32_t tex_bytes = 0, tex_loaded = 0, tex_failed = 0;
    bool ok = false;
    // Loads "<data_dir>/<dir>/<name>.vchr" and its textures.
    bool load(const char* data_dir, const char* name, TexFilter filter, const char* dir = "characters");
    void unload();
};

struct AnimLibrary {
    char name[64] = {};
    plat::FileData file;
    vchrfmt::VanmView view;
    bool ok = false;
    // Loads "<data_dir>/<dir>/<name>.vanm".
    bool load(const char* data_dir, const char* name, const char* dir = "characters");
    void unload();
    // Sequence index by label (-1 if absent).
    int find_sequence(const char* label) const;
};

struct CharacterDrawStats {
    uint32_t characters = 0, draws = 0, triangles = 0, bones = 0;
};

class CharacterRenderer {
public:
    bool init();  // compiles the skinning program; false (logged) on error
    bool ready() const { return prog_.id != 0; }
    // Per frame, before draw(): camera and fog (fog[3] from rmath::fog_params, z = 0 off).
    void begin(const rmath::Mat4& view_proj, const float fog[3], const float fog_color[3]);
    // One character: `skin` = 12 floats per bone (anim::skin_matrices), `variant` < variant_count.
    void draw(const CharacterModel& m, const float* skin, uint32_t variant, CharacterDrawStats* stats);
    void end();

private:
    struct Program {
        unsigned id = 0;
        int vp = -1, bones = -1, light = -1, fog = -1, fog_color = -1, tex = -1;
    };
    bool link(Program& p);
    Program prog_;
    const Program* cur_ = nullptr;
    unsigned white_ = 0;
};

}  // namespace render
