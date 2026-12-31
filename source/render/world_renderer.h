// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Draws a loaded .vmap: one static VBO per chunk + one static IBO (all indices),
// chunk-level frustum culling, one glDrawElements per material draw.
// Passes: opaque, then alpha-tested (separate discard programs), then translucent materials
// (alpha blend, depth write off), drawn after all opaque geometry.
#pragma once

#include <functional>
#include "../shared/venv_format.h"

#include <vector>

#include "../platform/file.h"
#include "../platform/jobs.h"

#include <math.h>

#include <stdint.h>

#include "entities.h"
#include "mat4.h"
#include "prop_cull.h"
#include "prop_fade.h"
#include "texture_cache.h"
#include "vlamp_format.h"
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
    uint32_t chunks_pvs_culled = 0;  // in the frustum but outside the PVS (task 16b-2)
    int view_cluster = -1;           // the camera's cluster, -1 = none (everything visible)
    // Instanced props (task 16b-2 phase B)
    uint32_t props_total = 0, props_drawn = 0, props_pvs_culled = 0;
    uint32_t props_fading = 0, props_faded_out = 0;  // 0.55.12: by the distance/screen fade
    uint32_t prop_draws = 0, prop_triangles = 0;  // also counted in draws / triangles
    uint32_t draws = 0, triangles = 0, texture_binds = 0, program_switches = 0;
    uint32_t flash_merged = 0;  // v0.64.0 draws lit by the flashlight in their own pass (also in draws)
};

// Renderer options, switchable at runtime so the on-device benchmark can A/B them.
struct RenderTweaks {
    // Sort visible chunks by distance from the eye. Measured on PS Vita 1000 (task 10): no
    // effect on opaque geometry (the GPU removes hidden surfaces itself), so off by default.
    bool front_to_back = false;
    // Task 13a: the map's distance fog, and its far clip (chunks beyond far_z are skipped;
    // the caller also uses far_z() for the projection).
    bool fog = true;
    bool far_clip = true;
    // Task 14d GPU breakdown: draws to leave out (SKIP_* bits). Diagnostic only; 0 in play.
    uint32_t skip = 0;
    // Task 16b-2: skip chunks outside the camera cluster's PVS, as the engine does. [SDK]
    bool pvs = true;
    // v0.64.0 the flashlight drawn as its own added pass over everything it lights (the
    // engine's way, and this renderer's before 0.64.0) instead of in the surfaces' own pass.
    // The same picture; for the before/after capture and the GPU breakdown. false in play.
    bool flash_two_pass = false;
};
enum : uint32_t {
    SKIP_WORLD = 1u << 0,        // the whole map
    SKIP_PROPS = 1u << 1,        // vertex-lit draws (static props)
    SKIP_ALPHATEST = 1u << 2,    // the alpha-tested pass
    SKIP_TRANSLUCENT = 1u << 3,  // the blended pass
};

class WorldRenderer {
public:
    // Compiles the shaders (runtime, via vitaGL/libshacccg). Returns false and logs on error.
    bool init();
    // Uploads geometry from a validated view. The view's buffer may be freed afterwards.
    // v0.49: with `src` and `gpu_off` (from main.cpp read_vmap_compact) the GPU-only sections
    // the view leaves null are streamed from the file; their indices are checked on the way.
    // False on a read error or a bad index (nothing kept).
    bool load(const vmapfmt::VmapView& v, plat::FileWindow* src = nullptr, const uint32_t* gpu_off = nullptr);
    void unload();
    // v0.49: cube map reflections for the loaded map (call after load(); none without it).
    // Returns the cube maps' GPU bytes.
    uint32_t load_envmaps(const venvfmt::View& v, const char* data_dir);
    // v0.66.4 the map's time, before each draw: what slides, pulses and changes pictures (vlampfmt::Look).
    void set_time(double seconds);
    // v0.66.4 the light the map's lightmaps were brightened by (0: not known, converted before 0.66.4), and the colour
    // its fog has at that exposure and this frame's g_scene, for everything drawn in it (render/tone.h fog).
    float exposure() const { return exposure_; }
    void shown_fog(float out[3]) const;
    bool loaded() const { return vbo_ != 0; }

    void draw(const rmath::Mat4& view_proj, const float eye[3], ShadeMode mode, const TextureCache& tex, DrawStats* stats);

    RenderTweaks& tweaks() { return tweaks_; }
    // v0.64.0 the same-pass flashlight programs linked (else the flashlight is the added pass).
    // v0.65.0 materials something else draws (the water: 1) or nobody (2), by .vmap material.
    void set_left_out(const std::vector<uint8_t>& mats) { left_out_ = mats; }
    // Called once the opaque surfaces are drawn, before the blended ones (the water): it may
    // change any GL state but the depth buffer's contents behind it.
    std::function<void(const rmath::Mat4& vp, const float eye[3], const float fog[3])> before_blended;
    bool flash_same_pass() const { return have_flash_merge_; }
    bool red_light_ready() const { return have_cine_; }  // v0.66.0 its programs linked
    // Task 24: the entities' brush model and prop states (offset from spawn, shown or not),
    // read every draw; null = everything at its spawn position. They must stay valid.
    // v0.63.4 also the props' states as bits and how many glow (ent::System::prop_shown_bits,
    // prop_moved_bits, prop_glow_count; null: every state is read).
    void set_entity_states(const ent::ModelState* models, uint32_t model_count, const ent::PropState* props, uint32_t prop_count,
                           const uint32_t* shown_bits = nullptr, const uint32_t* moved_bits = nullptr,
                           const uint32_t* glow_count = nullptr) {
        mstate_ = models;
        mstate_n_ = model_count;
        pstate_ = props;
        pstate_n_ = prop_count;
        pshown_ = shown_bits;
        pmoved_ = moved_bits;
        pglows_ = glow_count;
        pbits_off_ = false;
        pbits_frames_ = 0;
    }
    // 0.55.12: the view inputs of the props' fade (render/prop_fade.h), set before each draw:
    // the FOV factor (current / default FOV), the camera's up axis and the viewport height.
    void set_prop_fade_view(float fov_factor, const float up[3], float viewport_h) {
        pf_fov_sq_ = fov_factor * fov_factor;
        for (int a = 0; a < 3; ++a) pf_up_[a] = up[a];
        pf_viewport_h_ = viewport_h;
    }
    // 0.55.12: the level's prop screen fade range ([Bin] C_World passes the worldspawn's
    // minpropscreenwidth, maxpropscreenwidth to modelinfo SetLevelScreenFadeRange; 0 when absent).
    void set_level_screen_fade(float min_px, float max_px) {
        level_fade_min_ = min_px;
        level_fade_max_ = max_px >= min_px ? max_px : min_px;  // [Bin] engine 0x101b04b0
    }
    // v0.66.0 what those fades leave of a model drawn elsewhere (a dead body), 0..1, in this frame's view.
    float prop_opacity(const rmath::Mat4& vp, const float eye[3], const float mn[3], const float mx[3], const propfade::Range& r) const {
        float d2 = 0;
        for (int a = 0; a < 3; ++a) {
            const float v = eye[a] < mn[a] ? mn[a] - eye[a] : (eye[a] > mx[a] ? eye[a] - mx[a] : 0.f);
            d2 += v * v;
        }
        const float zf = propfade::zfar(fog_.far_z);
        float fade = propfade::distance(d2, pf_fov_sq_, r, zf * zf);
        if (fade > 0.f && level_fade_min_ > 0.f && r.scale > 0.f)
            fade = propfade::screen(fade, propfade::sphere_pixels(vp, pf_up_, pf_viewport_h_, mn, mx), r.scale, level_fade_min_, level_fade_max_);
        return static_cast<float>(propfade::alpha(255.f, fade)) / 255.f;
    }
    // Whether the box [mn, mx] is in the PVS of the cluster holding `eye` (true when visibility
    // is off, missing, or the eye is outside the world). For culling characters as the world.
    bool box_in_pvs(const float eye[3], const float mn[3], const float mx[3]);
    // Far clip distance in use (the map's farz when far_clip is on), or `fallback`.
    float far_z(float fallback) const { return tweaks_.far_clip && fog_.far_z > 0 ? fog_.far_z : fallback; }
    const vmapfmt::Fog& fog() const { return fog_; }
    const vmapfmt::Fog& map_fog() const { return map_fog_; }  // v1.0.6 as the map has it, and what stands for it
    void set_jobs(plat::Jobs* j) { jobs_ = j; }  // v1.1.0
    void set_fog(const vmapfmt::Fog& f) { fog_ = f; }

    // 0.55.10: where draw()'s CPU time goes, by part, summed since the last take_parts. Kept
    // apart for frames that start with the GPU busy (most) and with it idle (the perf report's
    // GPU samples drain it first), to show whether draw submission waits for the GPU. The world
    // section was measured as about 2.75 ms a frame plus 4 us a draw (docs/AUDIT_perf_baseline.md
    // 1k); this says which parts the fixed cost is in. [Ours] diagnostic.
    enum Part { kPartChunks, kPartPropCull, kPartPropSort, kPartSetup, kPartOpaque, kPartAlphaTest, kPartFlashlight, kPartTranslucent,
                kPartGlows, kPartEnd, kPartCount };
    static const char* part_name(int k);
    struct PartTimes {
        uint32_t frames = 0;
        double ms[kPartCount] = {};      // summed over the frames
        float max_ms[kPartCount] = {};   // the worst frame
        uint32_t draws[kPartCount] = {}; // summed over the frames
        uint32_t props_visited = 0;      // prop instances the cull loop looked at, summed
        uint32_t flash_merged = 0;       // v0.64.0 draws lit by the flashlight in their own pass, summed
    };
    void set_gpu_idle_next(bool idle) { gpu_idle_next_ = idle; }  // the next draw() starts with the GPU drained
    void take_parts(PartTimes* busy, PartTimes* idle);            // and starts new sums

private:
    PartTimes parts_[2];  // [0] GPU busy at the start of the frame, [1] idle
    bool gpu_idle_next_ = false;
    struct ChunkInfo {
        float mn[3], mx[3];
        uint32_t first_vertex, first_draw, draw_count;
        vmapfmt::Chunk vis;  // first_cluster / cluster_count used (visibility)
        int32_t model;       // brush model (task 24), -1 = static world
        unsigned vbo;  // this chunk's vertices (see load() for why not one shared VBO)
    };
    struct DrawInfo {
        uint32_t material, lightmap, first_index, index_count;
    };
    // v0.66.4 what draws a material besides picture x light.
    enum class Kind : uint8_t { Plain, Unlit, UnlitTwo, SelfLit, Painted, Sliding };
    enum FogUse : uint8_t { kFogMap, kFogNone, kFogBlack, kFogGrey };
    enum Blend : uint8_t { kOver, kAdding, kDoubling };  // v0.66.6 the last: MAT_MOD2X
    struct MatInfo {
        float color[4];
        uint32_t texture;   // vmap texture index or kNone
        uint32_t texture2;  // WorldVertexTransition second layer or kNone
        uint32_t flags;    // vmapfmt::MaterialFlags
        float tint[4];     // v0.49: MAT_TINTED: tintfmt::shader_tint constants
        int32_t env;       // v0.49: index into envs_, or -1 (no reflection)
        // v0.66.4 its own keys (vlampfmt::Look), as they are now.
        uint32_t look;     // LookFlag
        uint32_t picture;  // the texture shown now (texture, or a later picture of an animated one)
        Kind kind;
        uint8_t fog;       // FogUse
        float cut;         // cut out below this alpha
        float raw[3];      // $color x $color2
        float tone[3];     // the factor that is on display values (unlit: x the exposure)
        float glow[4];     // the light of its own, linear, x the exposure; w 1: its mask is texture2's colour
        float uv[4];       // scale, offset
        bool look_coloured() const { return raw[0] != 1.f || raw[1] != 1.f || raw[2] != 1.f; }
    };
    // v0.49: a reflecting material's cube map and envmap parameters (maps/<name>.venv).
    struct EnvInfo {
        unsigned cube;
        unsigned mask_tex;  // mask texture (shared registry), 0 = none (white is bound)
        float tint[4];    // $envmaptint; w: 1 = the mask is the mask texture's alpha (bump map)
        float params[4];  // mask weight (1: 1 - base alpha), $envmapcontrast, $envmapsaturation, $fresnelreflection
        bool imposter = false;  // v0.62.8 venvfmt::MASK_IMPOSTER: drawn by the WindowImposter program
    };

    struct Program {
        unsigned id = 0;
        int mvp = -1, color = -1, mode = -1, light = -1, tex = -1, tex2 = -1, lightmap = -1;
        int fog = -1, fog_color = -1;
        int fade = -1;  // uFade (vertex-lit fade program only)
        int tint = -1;  // v0.49: uTint (vertex-lit tint program only)
        int env = -1, env_tint = -1, env_params = -1, eye = -1, env_mask = -1;  // v0.49: reflection programs only
        int model = -1, flash_vp = -1, flash_pos = -1, atten = -1, cookie = -1;    // v0.51.1: flashlight programs only
        int flash_far = -1;  // v0.64.0 the same-pass flashlight programs: 1 / (0.4 x far)
        int flash_rgb = -1;  // v0.66.0 the light on a held survivor: its colour
        int blend2 = -1;     // v0.64.1 the added flashlight pass: uBlend2 (1 for a two-layer blend)
        int cut = -1, uv = -1, glow = -1, paint = -1, flash_tone = -1;  // v0.66.4
    };

    enum class Pass { Opaque, AlphaTest, Translucent };
    // Fake-lit programs, then the same four with lightmaps (index + kLitBase).
    enum { kBase, kBaseAlpha, kBlend, kBlendAlpha, kLitBase, kLitBaseAlpha, kLitBlend, kLitBlendAlpha, kVcolBase, kVcolBaseAlpha,
           kVcolFade,  // break pieces fading out: alpha times uFade
           kVcolTint,  // v0.49: Infected-shader props coloured from their palette
           kLitEnv, kLitEnvAlpha,  // v0.49: lightmapped with a cube map reflection
           kBaseFade, kLitFade,    // v0.62.8 brush models drawn faded by an areaportal window
           kWindow,                // v0.62.8 [SDK] WindowImposter: the cube map along the eye ray
           // v0.66.4 materials' own keys: unlit pictures (the last: two of them multiplied), a light of their own on
           // lightmapped surfaces and on props, props painted by their picture's alpha, a sliding picture on a prop.
           kUnlit, kUnlitAlpha, kUnlitFade, kUnlitTwo, kSelfLit, kSelfVcol, kPaintVcol, kMoveVcol,
           // v0.64.0 kLitBase, kLitBlend, kLitEnv and kVcolBase with the flashlight's term added
           // in the same pass (one program each, with the fog code, in both sets).
           kFlLit, kFlLitBlend, kFlLitEnv, kFlVcol, kFlPaint,
           // v0.66.0 the same for the light on a held or hanging survivor (flashlight.h
           // `cinematic`), each opaque and alpha-tested, and the tinted props.
           kCiLit, kCiLitAlpha, kCiLitBlend, kCiLitBlendAlpha, kCiLitEnv, kCiLitEnvAlpha, kCiVcol, kCiVcolAlpha, kCiTint, kCiPaint,
           kProgramCount };

    // How draw_pass draws one of a chunk's draws (v0.64.0: also asked by draw_flashlight, so
    // both agree on which draws took the flashlight in their own pass).
    struct Pick {
        int pi;  // the program without the flashlight
        bool is_trans, is_alpha, wfade, two, lit, imposter, env, fade_prog, black;
        uint32_t second;  // v0.66.4 the texture on unit 1, kNone for none
    };
    Pick pick(uint32_t c, const DrawInfo& dr, const MatInfo& m, ShadeMode mode) const;
    // The same-pass flashlight program for an opaque chunk draw this frame, or -1 (the
    // flashlight's own pass lights it, if its chunk is in the light; nothing for the other light).
    int flash_program(const Pick& k) const {
        if (k.is_trans || k.wfade || k.black) return -1;
        if (flash_cine_) {  // v0.66.0 the alpha-tested ones too: that light has no added pass
            const int c = k.pi == kLitBase ? kCiLit : k.pi == kLitBaseAlpha ? kCiLitAlpha
                        : k.pi == kLitBlend ? kCiLitBlend : k.pi == kLitBlendAlpha ? kCiLitBlendAlpha
                        : k.pi == kLitEnv ? kCiLitEnv : k.pi == kLitEnvAlpha ? kCiLitEnvAlpha
                        : k.pi == kVcolBase ? kCiVcol : k.pi == kVcolBaseAlpha ? kCiVcolAlpha
                        : k.pi == kPaintVcol ? kCiPaint : -1;
            return c >= 0 && prog_[set_][c].id ? c : -1;
        }
        if (k.is_alpha) return -1;
        const int f = k.pi == kLitBase ? kFlLit : k.pi == kLitBlend ? kFlLitBlend : k.pi == kLitEnv ? kFlLitEnv
                    : k.pi == kVcolBase ? kFlVcol : k.pi == kPaintVcol ? kFlPaint : -1;
        return f >= 0 && prog_[set_][f].id ? f : -1;
    }
    // v0.66.4 the same for a prop's draw, and the program its material's own keys ask for (-1: none).
    int prop_flash_program(int pi) const {
        const int c = flash_cine_ ? (pi == kVcolBase ? kCiVcol : pi == kVcolBaseAlpha ? kCiVcolAlpha : pi == kVcolTint ? kCiTint
                                     : pi == kPaintVcol ? kCiPaint : -1)
                                  : (pi == kVcolBase ? kFlVcol : pi == kPaintVcol ? kFlPaint : -1);
        return c >= 0 && prog_[set_][c].id ? c : -1;
    }
    struct Colours {  // of a draw: its material's and its prop's together
        float raw[3];    // as written
        float shown[3];  // the factor on display values
        bool any = false;
    };
    int prop_program(const MatInfo& m, const Colours& c, bool fading, bool is_alpha) const {
        int pi = -1;
        switch (m.kind) {
            case Kind::Plain: return -1;
            case Kind::Unlit: pi = fading ? kUnlitFade : is_alpha ? kUnlitAlpha : kUnlit; break;
            case Kind::UnlitTwo: pi = kUnlitTwo; break;
            case Kind::SelfLit: pi = is_alpha ? -1 : kSelfVcol; break;
            case Kind::Painted: pi = c.any && !is_alpha ? kPaintVcol : -1; break;
            case Kind::Sliding: pi = fading || is_alpha ? -1 : kMoveVcol; break;
        }
        return pi >= 0 && prog_[set_][pi].id ? pi : -1;
    }
    static constexpr uint32_t kPainted = ent::PropState::kPainted;  // over 0xBBGGRR: a prop has a colour of its own
    uint32_t prop_paint(uint32_t instance) const {
        const uint32_t now = pstate_ && instance < pstate_n_ ? pstate_[instance].paint : 0;  // the input Color
        return now ? now : pinst_[instance].paint;
    }
    Colours colours(const MatInfo& m, uint32_t paint) const;
    void set_colours(int pi, const Program& p, const MatInfo& m, const Colours& c);
    void set_cut(int pi, const Program& p, float cut);
    void set_fade(int pi, const Program& p, float alpha, float own);
    void set_fog(int pi, const Program& p, uint8_t want);
    void prepare(int pi, const Program& p);
    static void blend(Blend& now, Blend want);
    void plain_look(MatInfo& m, bool known);
    static bool is_mod2x(const char* name);  // v0.66.6
    static bool only_for_infected(const char* name);  // v1.0.6
    void load_looks(const vlampfmt::View& v, const vmapfmt::VmapHeader& h);
    std::vector<vlampfmt::Look> moving_;  // those set_time has work with
    float exposure_ = 0.f;

    bool link(const char* vs, const char* fs, const char* name, Program& p);
    void draw_pass(Pass pass, ShadeMode mode, const TextureCache& tex, const rmath::Mat4& vp, DrawStats& s);
    // The placement of chunk c's brush model, or null when it is at its spawn position.
    const ent::Xf* chunk_xf(uint32_t c) const {
        const int32_t m = chunks_[c].model;
        if (m < 0 || !mstate_ || static_cast<uint32_t>(m) >= mstate_n_) return nullptr;
        const ent::Xf& x = mstate_[m].xf;
        return x.identity() ? nullptr : &x;
    }
    // Column-major 4x4 of a placement, and the world box of a moved box.
    static rmath::Mat4 xf_matrix(const ent::Xf& x) {
        rmath::Mat4 t = rmath::identity();
        for (int r = 0; r < 3; ++r) {
            for (int c = 0; c < 3; ++c) t.m[c * 4 + r] = x.m[r * 4 + c];
            t.m[12 + r] = x.m[r * 4 + 3];
        }
        return t;
    }
    static void xf_box(const ent::Xf* x, const float mn[3], const float mx[3], float omn[3], float omx[3]) {
        if (!x) {
            for (int a = 0; a < 3; ++a) { omn[a] = mn[a]; omx[a] = mx[a]; }
            return;
        }
        float c[3], h[3], wc[3];
        for (int a = 0; a < 3; ++a) { c[a] = (mn[a] + mx[a]) * 0.5f; h[a] = (mx[a] - mn[a]) * 0.5f; }
        x->apply(c, wc);
        for (int r = 0; r < 3; ++r) {
            const float e = fabsf(x->m[r * 4]) * h[0] + fabsf(x->m[r * 4 + 1]) * h[1] + fabsf(x->m[r * 4 + 2]) * h[2];
            omn[r] = wc[r] - e;
            omx[r] = wc[r] + e;
        }
    }
    // Outline glow (StartGlowing) round entity props, seen through walls. [Data] c1m1 lights
    // the elevator panel and the bottom doors this way.
    void draw_glows(const rmath::Mat4& vp, DrawStats& s);
    void draw_props(Pass pass, ShadeMode mode, const TextureCache& tex, const rmath::Mat4& vp, DrawStats& s);

    Program glow_;                    // flat colour, position only
    Program flashp_[3];               // v0.51.1 the flashlight pass: [0] opaque, [1] alpha-tested, v0.66.4 [2] painted by alpha
    void draw_flashlight(const TextureCache& tex, const rmath::Mat4& vp, const float fog[3], DrawStats& s);
    // v0.64.0 this frame: the flashlight is on (flash_lit_) and the opaque passes light what they
    // can themselves (flash_merge_); which visible chunks (by visible_ index) and props (by pvis_
    // index) its frustum reaches.
    std::vector<uint8_t> left_out_;
    bool left_out(uint32_t material) const { return material < left_out_.size() && left_out_[material]; }
    bool flash_lit_ = false, flash_merge_ = false;
    bool have_flash_merge_ = false;  // any same-pass flashlight program linked
    bool have_cine_ = false;         // v0.66.0 the programs of the light on a held survivor linked
    bool flash_cine_ = false;        // this frame that light is on, in the flashlight's place
    uint8_t* vis_lit_ = nullptr;
    uint8_t* pvis_lit_ = nullptr;
    Program prog_[2][kProgramCount];  // [0] without fog, [1] with fog (task 13a)
    int set_ = 0;                     // program set used this frame
    bool have_fog_ = false;
    RenderTweaks tweaks_;
    const ent::ModelState* mstate_ = nullptr;
    uint32_t mstate_n_ = 0;
    const ent::PropState* pstate_ = nullptr;
    uint32_t pstate_n_ = 0;
    int mvp_state_[kProgramCount] = {};  // per program: which uMVP it holds (-1 = view-projection, else chunk; kStale: neither)
    static constexpr int kStale = -3;
    // v0.66.4 this frame, for the programs (prepare), and which have heard of it.
    struct FrameState {
        float light[3], mode, eye[3], fog_u[12], fog_rgb[3];
        rmath::Mat4 flash_tex;
    };
    FrameState frame_{};
    bool ready_[kProgramCount] = {};
    uint8_t fog_state_[kProgramCount] = {};  // per program: FogUse it holds
    // v0.54.2: the values each program holds for its per-draw uniforms. vitaGL re-uploads a
    // program's whole uniform buffer at the next draw after any glUniform call, even one that
    // sets the value it already holds [vitaGL source: custom_shaders.c vgl_fill_uniform_data,
    // upload_uniforms], so a call that would set an equal value is skipped. Cleared by prepare.
    struct UniformCache {
        float color[4], env_tint[4], env_params[4], tint[4], fade[2];
        float uv[4], glow[4], paint[4], flash[4], cut;  // v0.66.4 (flash: uFlashTone or uFlashColor)
        bool has_color, has_env_tint, has_env_params, has_tint, has_fade, has_uv, has_glow, has_paint, has_flash, has_cut;
    };
    UniformCache ucache_[kProgramCount] = {};
    void set_vec4(int pi, int loc, const float v[4], float (UniformCache::*val)[4], bool UniformCache::*has);
    uint32_t* visible_ = nullptr;  // visible chunk indices this frame (sorted if front_to_back)
    float* calpha_ = nullptr;      // v0.62.8 per chunk, this frame's areaportal window blend (1 = not faded)
    uint32_t fading_chunks_ = 0;
    float* visible_dist_ = nullptr;
    uint32_t visible_count_ = 0;
    unsigned vbo_ = 0, ibo_ = 0;
    std::vector<EnvInfo> envs_;     // v0.49
    std::vector<unsigned> cubes_;   // v0.49: GL cube map textures
    bool have_env_ = false;         // the reflection programs linked
    ChunkInfo* chunks_ = nullptr;
    uint32_t chunk_count_ = 0;
    DrawInfo* draws_ = nullptr;
    uint32_t draw_count_ = 0;
    MatInfo* mats_ = nullptr;
    uint32_t material_count_ = 0;
    bool any_translucent_ = false;
    vmapfmt::Fog fog_{}, map_fog_{};
    uint32_t lit_draws_ = 0;
    // Visibility (task 16b-2): copies of the map's tree, leaves, PVS and chunk clusters, and a
    // view over them for the vmap_reader queries.
    vmapfmt::VmapHeader vis_hdr_{};
    vmapfmt::VmapView vis_;
    void* vis_mem_ = nullptr;
    uint8_t* pvs_bits_ = nullptr;  // the current cluster's row
    int pvs_cluster_ = -2;         // cluster pvs_bits_ holds (-2 = none yet)

    // Instanced props (phase B): one vertex buffer per model, one index buffer for all models,
    // one colour buffer per instance (its baked lighting).
    struct PropModelInfo {
        unsigned vbo;
        uint32_t first_draw, draw_count;
    };
    struct PropInstInfo {
        float model[16];  // column-major model matrix
        float mn[3], mx[3];
        uint32_t model_index;
        unsigned color_vbo;
        bool color_shared;  // v0.49: color_vbo belongs to an earlier instance with the same colours
        uint32_t first_cluster, cluster_count, flags;
        propfade::Range fade;  // 0.55.12: its SetFade range
        uint32_t paint;        // v0.66.4 "rendercolor" 0xBBGGRR with kPainted, 0 white
    };
    PropModelInfo* pmodels_ = nullptr;
    uint32_t pmodel_count_ = 0;
    DrawInfo* pdraws_ = nullptr;
    uint32_t pdraw_count_ = 0;
    PropInstInfo* pinst_ = nullptr;
    uint32_t pinst_count_ = 0;
    unsigned prop_ibo_ = 0;
    uint32_t prop_stride_ = sizeof(vmapfmt::PropVertex);  // v0.51.2: the file's prop vertex size (v11: no normals)
    bool prop_normals_ = true;
    bool any_prop_translucent_ = false;
    uint32_t* pvis_ = nullptr;   // visible instances, sorted by model
    uint32_t pvis_count_ = 0;
    uint32_t* ptrans_ = nullptr; // visible instances with translucent draws, far to near
    float* ptrans_dist_ = nullptr;
    float* palpha_ = nullptr;  // 0.55.12: per instance, this frame's alpha (render alpha x fade, 0..1)
    float pf_fov_sq_ = 1.f, pf_up_[3] = {0.f, 0.f, 1.f}, pf_viewport_h_ = 544.f;
    float level_fade_min_ = 0.f, level_fade_max_ = 0.f;
    uint32_t ptrans_count_ = 0;
    // v0.63.3 (prop_cull.h): the instances' boxes four at a time, and per instance (a bit each)
    // those an entity can hide, move or fade (they always take the full test) and this frame's
    // candidates. The first frames of a map also run the full test on everything and log whether
    // the quick look ever dropped one it should not have (then it is turned off).
    BoxGroups pboxes_;
    uint32_t* pdyn_ = nullptr;
    uint32_t* pcand_ = nullptr;
    uint32_t pcull_frames_ = 0, pcull_checks_ = 0, pcull_skipped_ = 0;
    bool pcull_off_ = false;
    const uint32_t* pshown_ = nullptr;  // v0.63.4 (set_entity_states)
    const uint32_t* pmoved_ = nullptr;
    const uint32_t* pglows_ = nullptr;
    bool pbits_off_ = false;            // the bits were found wrong: every state is read
    uint32_t pbits_frames_ = 0;
    uint32_t props_looked_ = 0;         // candidates the cull loop took, this frame
    void precull_props(const rmath::Frustum& fr, const Frustum4& f4);
    // v1.1.0 the looks over chunks and props in parts, on the job workers (set_jobs).
    static constexpr uint32_t kCullParts = 6;
    struct CullView {
        const rmath::Mat4* vp = nullptr;
        const Frustum4* f4 = nullptr;
        const float* eye = nullptr;
        const uint8_t* pvs = nullptr;
        float far = 0, zfar_sq = 0;
    };
    struct CullPart {
        uint32_t from = 0, to = 0, count = 0, trans = 0, looked = 0, pvs_culled = 0, fading = 0, faded_out = 0;
    };
    void cull_chunks(const CullView& v, CullPart& p);
    void cull_props(const CullView& v, CullPart& p);
    void cull(const CullView& v, bool props, uint32_t n, uint32_t least);
    void check_cull(const CullView& v);  // (tests only) the parts' lists against one look's
    plat::Jobs* jobs_ = nullptr;
    const CullView* cull_view_ = nullptr;
    bool cull_props_ = false;
    uint32_t cull_parts_ = 0;
    CullPart cull_part_[kCullParts];
    void check_precull(const rmath::Frustum& fr);
    void check_prop_bits();
};

}  // namespace render
