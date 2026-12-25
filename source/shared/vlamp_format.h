// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.4: how a map's surfaces look beyond "picture times light": maps/<name>.vlamp beside the .vmap.
// The light of lamps that change, the glows drawn over lamps, the sky's brightness, what the materials'
// own keys do (colour, glow of their own, sliding pictures) and the props' paint.
//
// [SDK] A compiled lamp with a style (a `light` or `light_spot` with a name, or one that flickers) is
// kept apart by the light compiler: each face has a lightmap for every style that reaches it, and the
// engine adds them up with the styles' current strengths. The .vmap's lightmap pages and prop colours
// hold only what never changes (style 0); this file holds what each style adds at its normal strength
// ('m' = 1). The runtime (render/lamp_light) rebuilds the places a style reaches when it changes.
//
// Colours are as the lightmap pages': gamma 2.2, half brightness, at the map's exposure, R G B.
#pragma once

#include <stdint.h>
#include <string.h>

namespace vlampfmt {

constexpr char kMagic[4] = {'V', 'L', 'M', 'P'};
constexpr uint32_t kVersion = 2;
constexpr uint32_t kMaxStyles = 7;  // of one place (the light compiler gives a face at most 3 besides style 0)

struct Section {
    uint32_t offset, count;  // absolute file offset, elements
};

// [Bin] the sky's light is its picture's rgb x alpha x 8 x $color (stdshader Sky_HDR_DX9), linear, and like all
// light times the exposure. Here a side's texels are display values (gamma 2.2) of the light over `light`,
// so that a dark sky keeps its steps, and what is brighter than that is in their alpha.
struct SkySide {
    float light[3];  // what a texel of 1 stands for ($color in it); all 0: a black side
    float more;      // shown: texel x (1 + more x its alpha)
};

struct Header {
    char magic[4];
    uint32_t version;
    uint32_t file_size;
    uint32_t vmap_size;   // the .vmap it belongs to: its file_size
    float exposure;       // the map's fixed exposure, in all the colours; the lamps' intensities are without it
    uint32_t page_size;   // texels a side of the lightmap pages
    Section lamps;        // Lamp[]
    Section patches;      // Patch[]
    Section chunk_refs;   // uint32_t[]: the .vmap chunks that show a patch
    Section props;        // PropPatch[], by instance
    Section runs;         // Run[]
    Section light;        // uint8_t[3][]
    Section sprites;      // Sprite[]
    SkySide sky[6];       // rt lf bk ft up dn; without a sky all 0
    Section looks;        // Look[], ascending by material
    Section paints;       // Paint[], ascending by instance
};

// [SDK] dworldlight_t: a compiled lamp with a style, for what is lit as it moves (characters, pickups).
struct Lamp {
    float pos[3], normal[3], rgb[3];  // linear, at normal strength
    float constant, linear, quadratic;
    float radius, stopdot, stopdot2, exponent;
    int32_t cluster;
    uint8_t type;   // [SDK] emittype_t: 0 surface, 1 point, 2 spot, 3 sun, 4 quake
    uint8_t style;
    uint8_t pad[2];
};

// A rectangle of one face's lightmap in a page: what `style_count` styles light of it.
enum Edge : uint8_t { kLeft = 1, kRight = 2, kTop = 4, kBottom = 8 };
struct Patch {
    uint32_t page;         // lightmap page number (the N of lightmaps/<map>_N)
    uint16_t x, y, w, h;   // the rectangle in the page
    uint32_t first_light;  // w x h colours for each style, one style after the other
    uint32_t first_chunk;  // into chunk_refs
    uint32_t chunk_count;
    uint8_t style_count, styles[kMaxStyles];
    uint8_t edges;         // Edge bits: that side is the lightmap's own, and the 1-texel border beside it repeats it
    uint8_t pad[3];
};

// A prop's colours per vertex: what `style_count` styles light of it.
struct Run {
    uint16_t first, count;  // vertices
};
struct PropPatch {
    uint32_t instance;      // into the .vmap's prop_instances
    uint32_t vertex_count;  // = its model's
    uint32_t first_run, run_count;  // into runs: the vertices, in ascending order
    uint32_t lit;           // how many the runs hold
    uint32_t first_light;   // `lit` colours for each style, one style after the other
    uint8_t style_count, styles[kMaxStyles];
};

// The materials of the map's sprites and spotlights ([SDK] CEngineSprite::Init).
enum SpriteFlag : uint8_t {
    kNoFog = 1,      // $nofog
    kIgnoreZ = 2,    // $ignorez
    kAdditive = 4,   // $additive
    kLampBeam = 8,   // the lampbeam proxy: its $alpha follows the angle to the beam
    kProximity = 16  // its $alpha follows the player's distance (near, far, most)
};
struct Sprite {
    char name[48];     // sprite_name() of the entities' model
    char texture[48];  // textures/<texture>.vtex
    float up, down, left, right;  // the quad around its origin, at scale 1
    float color[3], alpha;        // $color and $alpha (not used by the glow modes 3 and 9)
    float near_dist, far_dist, most;  // kProximity: alpha = clamp((distance - near) / (far - near), 0, most)
    uint8_t flags;
    uint8_t orientation;  // [SDK] SPR_: 0 parallel upright, 1 facing upright, 2 parallel, 3 oriented, 4 parallel oriented
    uint8_t pad[2];
};

// What a material's own keys do, where that is more than the picture times the light ([SDK] the shaders'
// parameters). A material without a record needs none of it.
enum LookFlag : uint32_t {
    kPaintByAlpha = 1,     // $blendtintbybasealpha: its colour and the prop's count by the picture's alpha
    kNeverPainted = 2,     // $allowdiffusemodulation 0: the prop's own colour does not count
    kSelfLit = 4,          // $selfillum: a light of its own, by the picture's alpha
    kGlowMask = 8,         // ... by texture2's colour instead ($selfillummask)
    kPulse = 16,           // ... rising and falling (Sine proxies on $selfillumtint)
    kAdds = 32,            // $additive
    kUnfogged = 64,        // $nofog
    kTwoPictures = 128,    // UnlitTwoTexture: times texture2, which stays where it is
    kMoves = 256,          // the picture slides (TextureScroll; LinearRamp and TextureTransform)
    kFrames = 512,         // AnimatedTexture: several pictures in turn
    kLookFlags = 1023
};
struct Look {
    uint32_t material;     // into the .vmap's materials
    uint32_t flags;        // LookFlag
    float color[3];        // $color x $color2 as written: display values up to 1, light above
    float alpha_ref;       // $alphatestreference; 0: the engine's own (kAlphaRef)
    float glow[3];         // kSelfLit: $selfillumtint, linear; kPulse: at its highest
    float glow_low[3];     // kPulse: at its lowest (below 0 it is dark)
    float pulse_period;    // kPulse: seconds
    float uv_scale[2], uv_start[2], uv_rate[2];  // kMoves: uv x scale + start + rate x the map's time
    float frame_rate;      // kFrames: a second
    uint32_t first_frame, frame_count;  // kFrames: the first picture is the material's, the others are the .vmap's textures from here on
};
constexpr float kAlphaRef = 0.7f;  // [Bin] shaderapidx9 0x1002ca73: the state every shader starts from

struct Paint {
    uint32_t instance;  // into the .vmap's prop_instances
    uint8_t rgb[3];     // "rendercolor"
    uint8_t pad;
};

// [Bin] engine 0x100e4990 (a sprite's load name) and client 0x1019e1d0: "materials/" in front and the
// extension go, a name without a folder is in sprites/, lower case, forward slashes.
inline bool sprite_name(const char* model, char* out, size_t size) {
    char t[128];
    size_t n = 0;
    for (; model[n]; ++n) {
        if (n + 1 >= sizeof t) return false;
        const char c = model[n];
        t[n] = c == '\\' ? '/' : c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c;
    }
    t[n] = 0;
    if (!n) return false;
    char* slash = strrchr(t, '/');
    if (char* dot = strrchr(slash ? slash : t, '.')) *dot = 0;
    const char* from = strncmp(t, "materials/", 10) == 0 ? t + 10 : t;
    const char* in = slash ? "" : "sprites/";
    if (strlen(in) + strlen(from) + 1 > size) return false;
    strcpy(out, in);
    strcat(out, from);
    return true;
}

static_assert(sizeof(Header) == 192 && sizeof(Lamp) == 72 && sizeof(Patch) == 36 && sizeof(Run) == 4 && sizeof(PropPatch) == 32 && sizeof(Sprite) == 144 &&
              sizeof(SkySide) == 16 && sizeof(Look) == 88 && sizeof(Paint) == 8, "the file's layout");

struct View {
    const Header* header = nullptr;
    const Lamp* lamps = nullptr;
    const Patch* patches = nullptr;
    const uint32_t* chunk_refs = nullptr;
    const PropPatch* props = nullptr;
    const Run* runs = nullptr;
    const uint8_t (*light)[3] = nullptr;
    const Sprite* sprites = nullptr;
    const Look* looks = nullptr;
    const Paint* paints = nullptr;

    const Sprite* sprite(const char* name) const {
        for (uint32_t i = 0; header && i < header->sprites.count; ++i)
            if (strcmp(sprites[i].name, name) == 0) return &sprites[i];
        return nullptr;
    }
};

inline bool finite(const float* f, int n) {
    for (int i = 0; i < n; ++i)
        if (!(f[i] > -1e6f && f[i] < 1e6f)) return false;  // (a NaN fails both)
    return true;
}

inline bool parse(const void* data, size_t size, View* v, const char** err) {
    static const char* dummy;
    if (!err) err = &dummy;
    *v = View();
    if (!data || size < sizeof(Header)) { *err = "file too small"; return false; }
    if (reinterpret_cast<uintptr_t>(data) % 4) { *err = "buffer not 4-byte aligned"; return false; }
    const Header* h = static_cast<const Header*>(data);
    if (memcmp(h->magic, kMagic, 4) != 0) { *err = "bad magic"; return false; }
    if (h->version != kVersion) { *err = "unsupported version"; return false; }
    if (h->file_size != size) { *err = "size mismatch"; return false; }
    const auto inside = [&](const Section& s, size_t each) {
        return s.count == 0 || (s.offset % 4 == 0 && s.offset >= sizeof(Header) && s.offset <= size && s.count <= (size - s.offset) / each);
    };
    if (!inside(h->lamps, sizeof(Lamp)) || !inside(h->patches, sizeof(Patch)) || !inside(h->chunk_refs, 4) || !inside(h->props, sizeof(PropPatch)) ||
        !inside(h->runs, sizeof(Run)) || !inside(h->light, 3) || !inside(h->sprites, sizeof(Sprite)) || !inside(h->looks, sizeof(Look)) ||
        !inside(h->paints, sizeof(Paint))) { *err = "section out of range"; return false; }
    if (!(h->exposure > 0.f) || h->page_size < 8 || h->page_size > 4096) { *err = "bad exposure or page size"; return false; }
    const uint8_t* b = static_cast<const uint8_t*>(data);
    View o;
    o.header = h;
    o.lamps = reinterpret_cast<const Lamp*>(b + h->lamps.offset);
    o.patches = reinterpret_cast<const Patch*>(b + h->patches.offset);
    o.chunk_refs = reinterpret_cast<const uint32_t*>(b + h->chunk_refs.offset);
    o.props = reinterpret_cast<const PropPatch*>(b + h->props.offset);
    o.runs = reinterpret_cast<const Run*>(b + h->runs.offset);
    o.light = reinterpret_cast<const uint8_t(*)[3]>(b + h->light.offset);
    o.sprites = reinterpret_cast<const Sprite*>(b + h->sprites.offset);
    o.looks = reinterpret_cast<const Look*>(b + h->looks.offset);
    o.paints = reinterpret_cast<const Paint*>(b + h->paints.offset);
    for (const SkySide& s : h->sky)
        if (!finite(s.light, 3) || !finite(&s.more, 1) || s.light[0] < 0.f || s.light[1] < 0.f || s.light[2] < 0.f || s.more < 0.f) { *err = "bad sky light"; return false; }
    for (uint32_t i = 0; i < h->patches.count; ++i) {
        const Patch& p = o.patches[i];
        if (!p.w || !p.h || !p.x || !p.y || uint32_t(p.x) + p.w + 1 > h->page_size || uint32_t(p.y) + p.h + 1 > h->page_size) { *err = "patch outside its page"; return false; }
        if (!p.style_count || p.style_count > kMaxStyles) { *err = "patch without styles"; return false; }
        if (uint64_t(p.first_light) + uint64_t(p.w) * p.h * p.style_count > h->light.count) { *err = "patch light out of range"; return false; }
        if (uint64_t(p.first_chunk) + p.chunk_count > h->chunk_refs.count) { *err = "patch chunks out of range"; return false; }
    }
    for (uint32_t i = 0; i < h->props.count; ++i) {
        const PropPatch& p = o.props[i];
        if (!p.style_count || p.style_count > kMaxStyles) { *err = "prop without styles"; return false; }
        if (uint64_t(p.first_run) + p.run_count > h->runs.count) { *err = "prop runs out of range"; return false; }
        uint32_t lit = 0, next = 0;
        for (uint32_t r = 0; r < p.run_count; ++r) {
            const Run& q = o.runs[p.first_run + r];
            if (!q.count || q.first < next || uint32_t(q.first) + q.count > p.vertex_count) { *err = "bad prop run"; return false; }
            next = uint32_t(q.first) + q.count;
            lit += q.count;
        }
        if (lit != p.lit || !lit) { *err = "prop runs don't add up"; return false; }
        if (uint64_t(p.first_light) + uint64_t(p.lit) * p.style_count > h->light.count) { *err = "prop light out of range"; return false; }
    }
    for (uint32_t i = 0; i < h->sprites.count; ++i) {
        const Sprite& s = o.sprites[i];
        if (!memchr(s.name, 0, sizeof s.name) || !memchr(s.texture, 0, sizeof s.texture)) { *err = "sprite name not terminated"; return false; }
    }
    for (uint32_t i = 0; i < h->looks.count; ++i) {
        const Look& l = o.looks[i];
        if (i && l.material <= o.looks[i - 1].material) { *err = "looks out of order"; return false; }
        if (l.flags & ~uint32_t(kLookFlags)) { *err = "unknown look"; return false; }
        if (!finite(l.color, 3) || !finite(&l.alpha_ref, 1) || !finite(l.glow, 3) || !finite(l.glow_low, 3) || !finite(&l.pulse_period, 1) ||
            !finite(l.uv_scale, 2) || !finite(l.uv_start, 2) || !finite(l.uv_rate, 2) || !finite(&l.frame_rate, 1)) { *err = "bad number in a look"; return false; }
        if ((l.flags & kPulse) && !(l.pulse_period > 0.f)) { *err = "pulse without a period"; return false; }
        if ((l.flags & kFrames) && (l.frame_count < 2 || l.frame_count > 1024 || !(l.frame_rate > 0.f))) { *err = "bad frames"; return false; }
    }
    for (uint32_t i = 1; i < h->paints.count; ++i)
        if (o.paints[i].instance <= o.paints[i - 1].instance) { *err = "paints out of order"; return false; }
    *v = o;
    return true;
}

}  // namespace vlampfmt
