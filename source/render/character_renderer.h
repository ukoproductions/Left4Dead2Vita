// Skinned characters (task 14b): .vchr models on static GPU buffers, .vanm animation
// libraries in RAM, and a GPU skinning program (3 bone weights per vertex, bone palette as
// uniform rows). Poses are built on the CPU by source/anim/pose.h as world-space skinning
// matrices, so the vertex program only needs the view-projection matrix.
#pragma once

#include "model_light.h"
#include <stdint.h>

#include "../platform/file.h"
#include "mat4.h"
#include "texture_cache.h"
#include "vchr_reader.h"

namespace render {

// Largest skeleton the skinning program accepts (uniform rows = 3 per bone). The witch has
// 67 bones, the spitter 69.
constexpr uint32_t kMaxSkinBones = 128;  // v0.43: the rescue helicopter has 81 (anim::kMaxBones)

struct CharacterModel {
    char name[64] = {};
    plat::FileData file;
    vchrfmt::VchrView view;
    unsigned vbo = 0, ibo = 0;
    unsigned* tex = nullptr;  // materials * variants (0 = missing, drawn white)
    uint8_t* owned = nullptr;  // v0.49: 1 where tex[] holds a reference from acquire_vtex
    // v0.49 VCHRM_TINTED materials: the palette per material (0 none) and the shader
    // constants per material and variant (4 floats each, tintfmt::shader_tint).
    unsigned* pal = nullptr;
    float* tint = nullptr;
    uint32_t tex_bytes = 0, tex_loaded = 0, tex_failed = 0, tex_shared = 0;
    bool ok = false;
    // Loads "<data_dir>/<dir>/<name>.vchr" and its textures.
    bool load(const char* data_dir, const char* name, TexFilter filter, const char* dir = "characters");
    void unload();
};

struct AnimLibrary {
    char name[64] = {};
    plat::FileData file;  // the file; split: the file without its animation data
    vchrfmt::VanmView view;
    bool ok = false;
    // v0.55: a library of 128 KB or more loads without its animation data, and each animation
    // is read from the file (kept open) the first time it is sampled, on whichever thread
    // samples it (as the engine reads animation blocks from a model's .ani when an animation
    // needs them [SDK: studiohdr_t animblocks; the model cache's GetAnimBlock]). Read once, it
    // stays until the library unloads. Smaller libraries load whole.
    int fd = -1;
    uint32_t blob_at = 0;                // the blob's file offset (animation data offsets are in it)
    const uint8_t** anim_data = nullptr;  // per animation, once read
    uint8_t* failed = nullptr;           // per animation: its read failed (not retried)
    uint32_t read_bytes = 0;             // animation data read so far
    // Loads "<data_dir>/<dir>/<name>.vanm".
    bool load(const char* data_dir, const char* name, const char* dir = "characters");
    void unload();
    // Sequence index by label (-1 if absent).
    int find_sequence(const char* label) const;

  private:
    bool load_split(const char* path);
    const uint8_t* fetch(uint32_t anim);
    static const uint8_t* fetch_thunk(void* ctx, uint32_t anim) { return static_cast<AnimLibrary*>(ctx)->fetch(anim); }
};

// v0.54.7 (diagnostics): of every animation library loaded now, how many animations have been
// sampled since it loaded and how many bytes of animation data those take, against the whole
// file. One total line; with per_library, a line per library too.
void anim_usage_report(bool per_library);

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
    // v0.50.2: `body` is the sub-model of each body part, 4 bits per part (part 0 lowest); a
    // mesh of another sub-model of its part is not drawn.
    void draw(const CharacterModel& m, const float* skin, uint32_t variant, CharacterDrawStats* stats, uint32_t body = 0);
    void end();
    // v0.50: light the next draws as the map lights a model at p (render::g_model_light; the
    // fixed light without one). begin() resets to the fixed light.
    void light_at(const float p[3]);
    // v0.50.2: wounds. The next draws cut away the parts of the mesh (in its bind pose) inside
    // these ellipsoids (cutout::rows, 12 floats each, n <= 2); n = 0 stops cutting.
    void set_cuts(const float* rows, int n);
    bool can_cut() const { return cutp_.id != 0; }
    // v0.50: glow outlines (the game's item glow): a ring a few pixels wide round each model
    // drawn between outline_begin() and outline_end() (after begin(), with no draw() between),
    // added onto the frame in `rgb` (0..1, the fade already applied), over walls. Uses stencil
    // bit 2.
    void outline_begin();
    void outline(const CharacterModel& m, const float* skin, const float rgb[3], CharacterDrawStats* stats);
    void outline_end();

private:
    rmath::Mat4 vp_{};
    float fog_[3] = {};
    struct Program {
        unsigned id = 0;
        int vp = -1, bones = -1, cube = -1, fog = -1, fog_color = -1, tex = -1;
        int pal = -1, tint = -1;  // v0.49: the tint program only
        int cut = -1;             // v0.50.2: the cutting programs only
    };
    bool link(Program& p, const char* fs, const char* what, bool cut = false);
    Program prog_;
    Program tint_;  // v0.49: Infected-shader materials coloured from their palette (optional)
    Program outline_;  // v0.50: glow outlines (vp, bones; tint = uColor, pal = uExpand)
    Program cutp_, cutt_;  // v0.50.2: prog_ and tint_ cutting wounds (optional)
    float cuts_[24] = {};
    // v0.51.2 the flashlight's pass (render/flashlight.h).
    void flash_pass(const CharacterModel& m, const float* skin, uint32_t variant, uint32_t body, CharacterDrawStats* stats);
    bool flash_ = false;
    rmath::Frustum flash_frustum_{};
    bool cutting_ = false;
    const Program* cur_ = nullptr;
    unsigned white_ = 0;
    float cube_[6][3] = {};
};

}  // namespace render
