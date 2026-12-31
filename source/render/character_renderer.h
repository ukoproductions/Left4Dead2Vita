// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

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

#include <vector>

namespace render {

// Largest skeleton the skinning program accepts (uniform rows = 3 per bone). The witch has
// 67 bones, the spitter 69.
constexpr uint32_t kMaxSkinBones = 128;  // v0.43: the rescue helicopter has 81 (anim::kMaxBones)

// v0.63.0: the vertices of the meshes a model's flexes move (its face and eyes), drawn from a
// buffer of their own while the face is not in its bind pose. cur: the posed copy, refilled off
// the main thread (reset + face::Face::apply), uploaded each frame it is drawn.
struct FaceMesh {
    std::vector<int16_t> to;        // per model vertex: its place here, -1 none
    std::vector<uint16_t> from;     // the model vertex of each
    std::vector<vchrfmt::VchrVertex> cur, bind;  // bind: as in the bind pose (v1.0.1 the model's own are gone)
    std::vector<int32_t> first;     // per mesh: its first index in ibo, -1 drawn as ever
    unsigned vbo = 0, ibo = 0;
    bool moved = false;             // draw from here
    bool ok() const { return ibo != 0; }
};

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
    // Loads "<data_dir>/<dir>/<name>.vchr" and its textures. v1.0.1 Its vertices and indices, 97 % of the file, leave the memory
    // once the GPU has them (view.vertices and view.indices are null then); `keep_mesh`: they stay, for who measures or cuts them.
    bool load(const char* data_dir, const char* name, TexFilter filter, const char* dir = "characters", bool keep_mesh = false);
    void drop_mesh();  // later, after make_face()
    void unload();
    // v1.0.6 the body with fewer triangles for its outline from some way off (shared/vchr_shell.h). Before drop_mesh().
    unsigned shell_ibo = 0;
    uint32_t shell_count = 0;
    bool make_shell(float cell);
    // v0.63.0 the face: `flexed` (one byte per vertex) marks those a flex moves.
    FaceMesh face;
    bool make_face(const uint8_t* flexed);  // before drop_mesh()
    void reset_face();   // cur = the bind pose
    void upload_face();  // before drawing it, each frame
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
    // v1.0.1 Reads what these activities can show (anim::reach) before it is needed, off the main thread
    // (anim/read_ahead.h). Nothing happens for a library that is whole in memory.
    // `spare`: what the heap must have left besides ([Ours]).
    void want(const char* const* activities, int count, size_t spare = 16u << 20);
    void want_labels(const char* const* labels, int count, size_t spare = 16u << 20);  // v1.1.0 sequences by their own names
    void want_all();  // every animation of it; its file is closed once it has them
    // Sequence index by label (-1 if absent).
    int find_sequence(const char* label) const;

  private:
    void ask(std::vector<uint8_t>& marked, size_t spare);
    uint32_t left = 0;  // animations not in memory yet
    void close_when_whole();
    bool load_file(const char* data_dir, const char* name, const char* dir);
    bool load_split(const char* path);
    const uint8_t* fetch(uint32_t anim);
    bool take(uint32_t anim, uint8_t* data);  // v1.0.1 what the reader thread read; false: it has it, or the data is bad
    static const uint8_t* fetch_thunk(void* ctx, uint32_t anim) { return static_cast<AnimLibrary*>(ctx)->fetch(anim); }
};

// v0.54.7 (diagnostics): of every animation library loaded now, how many animations have been
// sampled since it loaded and how many bytes of animation data those take, against the whole
// file. One total line; with per_library, a line per library too.
void anim_usage_report(bool per_library);

// v1.0.1 Waits until all that AnimLibrary::want asked for is read, `ms` at most. False: some is still to be read.
bool animations_read(int ms);

struct CharacterDrawStats {
    uint32_t characters = 0, draws = 0, triangles = 0, bones = 0;
    uint32_t flash_merged = 0;  // v0.64.1 draws lit by the flashlight in their own pass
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
    // v0.66.4 `boosted`, `other`: ModelLight::cube_at.
    void light_at(const float p[3], bool boosted = false, const float* other = nullptr);
    // v1.0.6 The same in two steps: light_cube works it out on any thread (the workers do with the pose), set_light
    // has the next draws use it.
    static void light_cube(const float p[3], bool boosted, const float* other, float out[6][3]);
    void set_light(const float cube[6][3]);
    // v0.66.4 after light_at: the next draws in a prop's own colour (ent::PropState::paint; 0 none), which is the
    // same as that much less light.
    void paint(uint32_t color);
    // v0.50.2: wounds. The next draws cut away the parts of the mesh (in its bind pose) inside
    // these ellipsoids (cutout::rows, 12 floats each, n <= 2); n = 0 stops cutting.
    void set_cuts(const float* rows, int n);
    bool can_cut() const { return cutp_.id != 0; }
    // v0.66.0 the next draws at this opacity (1 = solid): a body fading out. Blended without writing depth, as the game
    // draws anything it fades (v0.67.0 with the flashlight on it as before).
    void set_opacity(float a) { opacity_ = a; }
    // v0.50: glow outlines (the game's item glow): a ring a few pixels wide round each model
    // drawn between outline_begin() and outline_end() (after begin(), with no draw() between),
    // added onto the frame in `rgb` (0..1, the fade already applied), over walls. Uses stencil
    // bit 2.
    void outline_begin();
    void outline(const CharacterModel& m, const float* skin, const float rgb[3], CharacterDrawStats* stats);
    // v1.0.6 the two halves of it, for several who glow at once: all of them marked first, no ring runs across another's
    // body ([Bin] the game's glow is one picture of all). `coarse`: with its shell, where it has one.
    void outline_mark(const CharacterModel& m, const float* skin, bool coarse, CharacterDrawStats* stats);
    void outline_ring(const CharacterModel& m, const float* skin, const float rgb[3], bool coarse, CharacterDrawStats* stats);
    void outline_end();

private:
    rmath::Mat4 vp_{};
    float fog_[3] = {};
public:
    struct Program {
        unsigned id = 0;
        int vp = -1, bones = -1, cube = -1, fog = -1, fog_color = -1, tex = -1;
        int pal = -1, tint = -1;  // v0.49: the tint program only
        int cut = -1;             // v0.50.2: the cutting programs only
        // v0.64.1 the same-pass flashlight programs only
        int flash_tex = -1, flash_pos = -1, atten = -1, flash_far = -1, cookie = -1;
        int flash_rgb = -1;       // v0.66.0 the light on a held survivor only
        int fade = -1;            // v0.66.0 its opacity
    };

private:
    // v0.64.1 the programs are linked once and shared by every CharacterRenderer (each used to
    // link its own: about 3.4 s apiece on the Vita, six of them).
    Program prog_;
    Program tint_;  // v0.49: Infected-shader materials coloured from their palette (optional)
    Program outline_;  // v0.50: glow outlines (vp, bones; tint = uColor, pal = uExpand)
    Program outline_many_;  // v1.0.6 the same for models with more bones (the survivors)
    bool outline_vp_[2] = {false, false};  // since outline_begin() they have been told the view
    const Program* outline_for(const CharacterModel& m);
    void outline_draw(const CharacterModel& m, const float* skin, bool coarse, CharacterDrawStats* stats);
    Program cutp_, cutt_;  // v0.50.2: prog_ and tint_ cutting wounds (optional)
    // v0.64.1 prog_, tint_, cutp_ and cutt_ lit by the flashlight in the same pass (fl_[i] for
    // base(i)); merge_ when each base program that exists has its own.
    Program fl_[4];
    bool merge_ = false;
    // v0.66.0 the same four lit by the light on a held or hanging survivor (flashlight.h
    // `cinematic`), when it is on in the flashlight's place.
    Program ci_[4];
    bool have_cine_ = false, flash_cine_ = false;
    Program see_;  // v0.66.6 see-through parts
    // v0.66.6 see-through parts wait for end().
    struct Late {
        const CharacterModel* m = nullptr;
        size_t skin = 0;  // in late_skin_
        uint32_t variant = 0, body = 0;
        float opacity = 1.f, depth = 0, cube[6][3] = {};
    };
    std::vector<Late> late_;
    std::vector<float> late_skin_;
    bool see_through(const CharacterModel& m, uint32_t mesh) const;
    void draw_late();
    float opacity_ = 1.f;
    void scene_cube();
    const Program* base(int i) const { return i == 0 ? &prog_ : i == 1 ? &tint_ : i == 2 ? &cutp_ : &cutt_; }
    bool in_flash(const CharacterModel& m, const float* skin) const;
    float cuts_[24] = {};
    // v0.51.2 the flashlight's pass (render/flashlight.h).
    void bind_vertices(unsigned vbo, unsigned ibo);
    void draw_mesh(const CharacterModel& m, uint32_t mesh, bool* on_face);  // v0.63.0 from the face's buffer or the model's
    void flash_pass(const CharacterModel& m, const float* skin, uint32_t variant, uint32_t body, CharacterDrawStats* stats);
    bool flash_ = false;
    bool flash_merge_ = false;  // v0.64.1 this frame the lit characters take fl_
    rmath::Frustum flash_frustum_{};
    bool cutting_ = false;
    const Program* cur_ = nullptr;
    unsigned white_ = 0;
    float cube_[6][3] = {};
};

}  // namespace render
