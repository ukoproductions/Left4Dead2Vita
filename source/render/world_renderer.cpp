#include "world_renderer.h"

#include <initializer_list>
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vitaGL.h>

#include "../platform/log.h"
#include "fog_math.h"

namespace render {

namespace {

// CG shaders (vitaGL compiles them at runtime through libshacccg). Matrices are uploaded
// column-major with transpose = GL_FALSE and applied as mul(v, M), as in vitaGL's samples.
// uMode: 0 = textured, 1 = flat colour lit, 2 = normals, 3 = flat colour (chunk) lit.
// In non-textured modes the white 1x1 texture is bound, so one shader covers all modes.
//
// Two programs: "base" (one texture) for almost everything, and "blend" (two textures mixed
// by the per-vertex WorldVertexTransition factor) only for MAT_BLEND2 draws. A single shader
// with `if (uBlend > 0.5)` made every pixel fetch both textures on the Vita GPU: the c1m4
// saferoom, which has no blended material, went from 3.8 to 5.2-7.9 ms/frame (task 8 run 1).
// Task 12 (lightmaps): two program sets. "lit" programs (draws with a lightmap page) read the
// page on texture unit 2 at aLightmap and multiply by 2 (pages store half brightness); they do
// no directional lighting. "fake" programs (draws without baked lighting: terrain and props
// until lightmap stages 2-3) are the pre-lightmap shaders and never touch the lightmap
// attribute: a single shared set that read a white page for those draws cost up to 3.7 ms per
// frame on the 300k-triangle highway view (PS Vita 1000, task 12 run 1).
// Task 13a: distance fog. Every program source has /*FOG...*/ markers; init() links each one
// twice, with the markers removed (fog off: exactly the pre-fog shaders) and with them
// replaced by the fog code (expand_fog). The fog set computes the amount per vertex from the
// clip-space w (view depth; Source uses the radial distance, which differs only towards the
// screen edges), f = clamp((w - start) / (end - start), 0, 1) * max density with uFog = (start,
// 1 / (end - start), max density), scales vColor.rgb by 1 - f and puts f in vColor.a; the
// fragment adds uFogColor * f to its final colour (one multiply-add, no extra varying).
// Measured on PS Vita 1000 (task 13a runs 1-2): a single program set with the fog in every
// shader cost 1-3 ms per frame even with density 0 (rooftop 8.4 -> 10.0 ms), because every
// extra fragment instruction costs about 0.3-0.5 ms at 960x544 with overdraw; fog off must not
// pay for it. Passing uFogColor * f as an extra float3 varying cost 2.2-3.9 ms on the
// 200-300k-triangle highway views (run 3), so the amount rides in vColor.a instead.
#define WR_VS_COMMON_IN \
    "    float3 aPosition,\n    float2 aTexCoord,\n    float4 aNormal,\n" \
    "    uniform float4x4 uMVP,\n    uniform float4 uColor,\n    uniform float uMode,\n    uniform float3 uLight,\n/*FOGIN*/"
#define WR_VS_POS "    gl_Position = mul(float4(aPosition, 1.0), uMVP);\n/*FOGCODE*/"

const char* kVsFake =
    "void main(\n" WR_VS_COMMON_IN
    "    float4 out gl_Position : POSITION,\n    float4 out vColor : COLOR,\n    float2 out vTex : TEXCOORD0/*FOGOUT*/)\n"
    "{\n"
    "    float3 n = normalize(aNormal.xyz);\n"
    "    float lit = 0.45 + 0.55 * (0.5 + 0.5 * dot(n, uLight));\n"
    "    float4 c = float4(uColor.rgb * lit, uColor.a);\n"
    "    if (uMode > 1.5 && uMode < 2.5) c = float4(n * 0.5 + 0.5, 1.0);\n"
    "    vColor = c;\n    vTex = aTexCoord;\n" WR_VS_POS
    "}\n";

// Lit and vertex-colour programs read no normal: the normals view uses the fake-lit programs
// (task 12c: dropping the normal fetch and normalize from the 300k-triangle highway view).
#define WR_VS_LIT_IN "    float3 aPosition,\n    float2 aTexCoord,\n    uniform float4x4 uMVP,\n    uniform float4 uColor,\n/*FOGIN*/"
const char* kVsLit =
    "void main(\n" WR_VS_LIT_IN "    float2 aLightmap,\n"
    "    float4 out gl_Position : POSITION,\n    float4 out vColor : COLOR,\n    float2 out vTex : TEXCOORD0,\n"
    "    float2 out vLm : TEXCOORD1/*FOGOUT*/)\n"
    "{\n"
    "    vColor = uColor;\n    vTex = aTexCoord;\n    vLm = aLightmap;\n" WR_VS_POS
    "}\n";

// Task 12c: props with baked per-vertex lighting (Draw::lightmap == kVertexColor). The colour
// is the 4 bytes of Vertex::lm read as normalised RGBA on attribute 4 (stored at half
// brightness, so x2); the fragment programs are the fake-lit ones (texture x vColor).
const char* kVsVcol =
    "void main(\n" WR_VS_LIT_IN "    float4 aColor,\n"
    "    float4 out gl_Position : POSITION,\n    float4 out vColor : COLOR,\n    float2 out vTex : TEXCOORD0/*FOGOUT*/)\n"
    "{\n"
    "    vColor = float4(uColor.rgb * aColor.rgb * 2.0, uColor.a);\n    vTex = aTexCoord;\n" WR_VS_POS
    "}\n";

const char* kVsBlendFake =
    "void main(\n" WR_VS_COMMON_IN
    "    float4 out gl_Position : POSITION,\n    float4 out vColor : COLOR,\n    float2 out vTex : TEXCOORD0,\n"
    "    float out vBlend : TEXCOORD1/*FOGOUT*/)\n"
    "{\n"
    "    float3 n = normalize(aNormal.xyz);\n"
    "    float lit = 0.45 + 0.55 * (0.5 + 0.5 * dot(n, uLight));\n"
    "    vColor = float4(uColor.rgb * lit, uColor.a);\n"
    "    vTex = aTexCoord;\n    vBlend = aNormal.w;\n" WR_VS_POS
    "}\n";

const char* kVsBlendLit =
    "void main(\n" WR_VS_LIT_IN "    float4 aNormal,\n    float2 aLightmap,\n"
    "    float4 out gl_Position : POSITION,\n    float4 out vColor : COLOR,\n    float2 out vTex : TEXCOORD0,\n"
    "    float out vBlend : TEXCOORD1,\n    float2 out vLm : TEXCOORD2/*FOGOUT*/)\n"
    "{\n"
    "    vColor = uColor;\n    vTex = aTexCoord;\n    vBlend = aNormal.w;\n    vLm = aLightmap;\n" WR_VS_POS
    "}\n";

// Task 10: fragment programs come in variants with and without `discard`. On the Vita's
// PowerVR GPU a program that can discard is treated as punch-through for every draw that uses
// it, which defeats hidden-surface removal; opaque surfaces must use a program without it.
const char* kFsFake =
    "float4 main(float4 vColor : COLOR, float2 vTex : TEXCOORD0/*FOGIN*/, uniform sampler2D uTex) : COLOR\n"
    "{\n    float4 t = tex2D(uTex, vTex);\n    return float4(t.rgb * vColor.rgb/*FOGADD*/, t.a/*FOGA*/);\n}\n";
const char* kFsFakeAlpha =
    "float4 main(float4 vColor : COLOR, float2 vTex : TEXCOORD0/*FOGIN*/, uniform sampler2D uTex) : COLOR\n"
    "{\n    float4 t = tex2D(uTex, vTex);\n    if (t.a < 0.5) discard;\n    return float4(t.rgb * vColor.rgb/*FOGADD*/, t.a/*FOGA*/);\n}\n";
// Break pieces fading out ([SDK] SUB_PerformFadeOut: kRenderTransTexture): the texture's alpha
// times uFade, drawn blended in the translucent pass.
const char* kFsFakeFade =
    "float4 main(float4 vColor : COLOR, float2 vTex : TEXCOORD0/*FOGIN*/, uniform sampler2D uTex, uniform float uFade) : COLOR\n"
    "{\n    float4 t = tex2D(uTex, vTex);\n    return float4(t.rgb * vColor.rgb/*FOGADD*/, t.a * uFade/*FOGA*/);\n}\n";
const char* kFsLit =
    "float4 main(float4 vColor : COLOR, float2 vTex : TEXCOORD0, float2 vLm : TEXCOORD1/*FOGIN*/,\n"
    "            uniform sampler2D uTex, uniform sampler2D uLightmap) : COLOR\n"
    "{\n    float4 t = tex2D(uTex, vTex);\n    float4 l = tex2D(uLightmap, vLm);\n    float3 lit = l.rgb * 2.0;\n"
    "    return float4(t.rgb * vColor.rgb * lit/*FOGADD*/, t.a/*FOGA*/);\n}\n";
const char* kFsLitAlpha =
    "float4 main(float4 vColor : COLOR, float2 vTex : TEXCOORD0, float2 vLm : TEXCOORD1/*FOGIN*/,\n"
    "            uniform sampler2D uTex, uniform sampler2D uLightmap) : COLOR\n"
    "{\n    float4 t = tex2D(uTex, vTex);\n    if (t.a < 0.5) discard;\n    float4 l = tex2D(uLightmap, vLm);\n"
    "    float3 lit = l.rgb * 2.0;\n    return float4(t.rgb * vColor.rgb * lit/*FOGADD*/, t.a/*FOGA*/);\n}\n";
const char* kFsBlendFake =
    "float4 main(float4 vColor : COLOR, float2 vTex : TEXCOORD0, float vBlend : TEXCOORD1/*FOGIN*/,\n"
    "            uniform sampler2D uTex, uniform sampler2D uTex2) : COLOR\n"
    "{\n    float4 t = tex2D(uTex, vTex);\n    float4 t2 = tex2D(uTex2, vTex);\n    t = lerp(t, t2, saturate(vBlend));\n"
    "    return float4(t.rgb * vColor.rgb/*FOGADD*/, t.a/*FOGA*/);\n}\n";
const char* kFsBlendFakeAlpha =
    "float4 main(float4 vColor : COLOR, float2 vTex : TEXCOORD0, float vBlend : TEXCOORD1/*FOGIN*/,\n"
    "            uniform sampler2D uTex, uniform sampler2D uTex2) : COLOR\n"
    "{\n    float4 t = tex2D(uTex, vTex);\n    float4 t2 = tex2D(uTex2, vTex);\n    t = lerp(t, t2, saturate(vBlend));\n"
    "    if (t.a < 0.5) discard;\n    return float4(t.rgb * vColor.rgb/*FOGADD*/, t.a/*FOGA*/);\n}\n";
const char* kFsBlendLit =
    "float4 main(float4 vColor : COLOR, float2 vTex : TEXCOORD0, float vBlend : TEXCOORD1, float2 vLm : TEXCOORD2/*FOGIN*/,\n"
    "            uniform sampler2D uTex, uniform sampler2D uTex2, uniform sampler2D uLightmap) : COLOR\n"
    "{\n    float4 t = tex2D(uTex, vTex);\n    float4 t2 = tex2D(uTex2, vTex);\n    t = lerp(t, t2, saturate(vBlend));\n"
    "    float4 l = tex2D(uLightmap, vLm);\n    float3 lit = l.rgb * 2.0;\n    return float4(t.rgb * vColor.rgb * lit/*FOGADD*/, t.a/*FOGA*/);\n}\n";
const char* kFsBlendLitAlpha =
    "float4 main(float4 vColor : COLOR, float2 vTex : TEXCOORD0, float vBlend : TEXCOORD1, float2 vLm : TEXCOORD2/*FOGIN*/,\n"
    "            uniform sampler2D uTex, uniform sampler2D uTex2, uniform sampler2D uLightmap) : COLOR\n"
    "{\n    float4 t = tex2D(uTex, vTex);\n    float4 t2 = tex2D(uTex2, vTex);\n    t = lerp(t, t2, saturate(vBlend));\n"
    "    if (t.a < 0.5) discard;\n    float4 l = tex2D(uLightmap, vLm);\n    float3 lit = l.rgb * 2.0;\n"
    "    return float4(t.rgb * vColor.rgb * lit/*FOGADD*/, t.a/*FOGA*/);\n}\n";

// Marker replacements: off (fog off) and on. The fog programs are only used in the textured
// view, where uColor is white, so vColor.a (otherwise uColor.a) is free to carry the fog amount
// and the fragment alpha is the texture's alone.
struct FogText {
    const char* marker;
    const char* off;
    const char* on;
};
const FogText kFogVs[] = {
    {"/*FOGIN*/", "", "    uniform float3 uFog,\n"},
    {"/*FOGOUT*/", "", ""},
    {"/*FOGCODE*/", "",
     "    float f = saturate((gl_Position.w - uFog.x) * uFog.y) * uFog.z;\n    vColor = float4(vColor.rgb * (1.0 - f), f);\n"},
};
const FogText kFogFs[] = {
    {"/*FOGIN*/", "", ", uniform float3 uFogColor"},
    {"/*FOGADD*/", "", " + uFogColor * vColor.a"},
    {"/*FOGA*/", " * vColor.a", ""},
};

// Copy of `src` with every marker replaced (malloc'd; caller frees). `semantic` fills %s.
char* expand_fog(const char* src, const FogText* t, int n, bool fog, const char* semantic) {
    size_t cap = strlen(src) + 1;
    for (int i = 0; i < n; ++i) cap += 4 * (strlen(t[i].on) + 16);
    char* out = static_cast<char*>(malloc(cap));
    size_t o = 0;
    for (const char* p = src; *p;) {
        int hit = -1;
        for (int i = 0; i < n; ++i)
            if (strncmp(p, t[i].marker, strlen(t[i].marker)) == 0) hit = i;
        if (hit < 0) { out[o++] = *p++; continue; }
        const char* rep = fog ? t[hit].on : t[hit].off;
        o += static_cast<size_t>(snprintf(out + o, cap - o, rep, semantic));
        p += strlen(t[hit].marker);
    }
    out[o] = 0;
    return out;
}

GLuint compile(GLenum type, const char* src, const char* what) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char msg[512] = {};
        glGetShaderInfoLog(s, sizeof msg, nullptr, msg);
        LOGI("%s shader compile failed: %s", what, msg);
        glDeleteShader(s);
        return 0;
    }
    return s;
}

// Distinct colour per chunk index (golden-ratio hue walk).
void chunk_color(uint32_t i, float out[4]) {
    float h = fmodf(i * 0.61803398875f, 1.f) * 6.f;
    const float x = 1.f - fabsf(fmodf(h, 2.f) - 1.f);
    float r = 0, g = 0, b = 0;
    if (h < 1) { r = 1; g = x; } else if (h < 2) { r = x; g = 1; } else if (h < 3) { g = 1; b = x; }
    else if (h < 4) { g = x; b = 1; } else if (h < 5) { r = x; b = 1; } else { r = 1; b = x; }
    out[0] = 0.25f + 0.7f * r; out[1] = 0.25f + 0.7f * g; out[2] = 0.25f + 0.7f * b; out[3] = 1.f;
}

}  // namespace

const char* shade_mode_name(ShadeMode m) {
    switch (m) {
        case ShadeMode::Textured: return "TEXTURED";
        case ShadeMode::MaterialLit: return "MATERIAL";
        case ShadeMode::Normals: return "NORMALS";
        case ShadeMode::Chunks: return "CHUNKS";
        default: return "?";
    }
}

// Glow outline: position only, one colour.
static const char kVsGlow[] =
    "void main(float3 aPosition, uniform float4x4 uMVP, float4 out vPos : POSITION) {\n"
    "    vPos = mul(float4(aPosition, 1.0), uMVP);\n}\n";
static const char kFsGlow[] = "float4 main(uniform float4 uColor) : COLOR {\n    return uColor;\n}\n";

bool WorldRenderer::link(const char* vs_src, const char* fs_src, const char* name, Program& p) {
    char vname[48], fname[48];
    snprintf(vname, sizeof vname, "%s vertex", name);
    snprintf(fname, sizeof fname, "%s fragment", name);
    const GLuint vs = compile(GL_CG_VERTEX_SHADER_EXT, vs_src, vname);
    const GLuint fs = compile(GL_CG_FRAGMENT_SHADER_EXT, fs_src, fname);
    if (!vs || !fs) return false;
    p.id = glCreateProgram();
    glAttachShader(p.id, vs);
    glAttachShader(p.id, fs);
    glBindAttribLocation(p.id, 0, "aPosition");
    glBindAttribLocation(p.id, 1, "aTexCoord");
    glBindAttribLocation(p.id, 2, "aNormal");
    glBindAttribLocation(p.id, 3, "aLightmap");
    glBindAttribLocation(p.id, 4, "aColor");
    glLinkProgram(p.id);
    GLint ok = 0;
    glGetProgramiv(p.id, GL_LINK_STATUS, &ok);
    if (!ok) {
        LOGI("%s program link failed", name);
        return false;
    }
    p.mvp = glGetUniformLocation(p.id, "uMVP");
    p.color = glGetUniformLocation(p.id, "uColor");
    p.mode = glGetUniformLocation(p.id, "uMode");
    p.light = glGetUniformLocation(p.id, "uLight");
    p.tex = glGetUniformLocation(p.id, "uTex");
    p.tex2 = glGetUniformLocation(p.id, "uTex2");
    p.lightmap = glGetUniformLocation(p.id, "uLightmap");

    p.fog = glGetUniformLocation(p.id, "uFog");
    p.fog_color = glGetUniformLocation(p.id, "uFogColor");
    p.fade = glGetUniformLocation(p.id, "uFade");
    LOGI("%s program ready (mvp %s, tex %s, tex2 %s, lightmap %s)", name, p.mvp != -1 ? "ok" : "MISSING", p.tex != -1 ? "ok" : "MISSING",
         p.tex2 != -1 ? "ok" : "-", p.lightmap != -1 ? "ok" : "-");
    return p.mvp != -1 && p.tex != -1;
}

bool WorldRenderer::init() {
    struct Def { const char* vs; const char* fs; const char* name; int index; };
    const Def defs[] = {
        {kVsFake, kFsFake, "base", kBase},
        {kVsFake, kFsFakeAlpha, "base alphatest", kBaseAlpha},
        {kVsBlendFake, kFsBlendFake, "blend", kBlend},
        {kVsBlendFake, kFsBlendFakeAlpha, "blend alphatest", kBlendAlpha},
        {kVsLit, kFsLit, "lit base", kLitBase},
        {kVsLit, kFsLitAlpha, "lit base alphatest", kLitBaseAlpha},
        {kVsBlendLit, kFsBlendLit, "lit blend", kLitBlend},
        {kVsBlendLit, kFsBlendLitAlpha, "lit blend alphatest", kLitBlendAlpha},
        {kVsVcol, kFsFake, "vertex-lit", kVcolBase},
        {kVsVcol, kFsFakeAlpha, "vertex-lit alphatest", kVcolBaseAlpha},
        {kVsVcol, kFsFakeFade, "vertex-lit fade", kVcolFade},
    };
    auto link_set = [&](bool fog, const char* semantic) {
        for (const Def& d : defs) {
            char* vs = expand_fog(d.vs, kFogVs, 3, fog, semantic);
            char* fs = expand_fog(d.fs, kFogFs, 3, fog, semantic);
            char name[48];
            snprintf(name, sizeof name, "%s%s", d.name, fog ? " +fog" : "");
            const bool ok = link(vs, fs, name, prog_[fog ? 1 : 0][d.index]);
            free(vs);
            free(fs);
            if (!ok || (fog && (prog_[1][d.index].fog == -1 || prog_[1][d.index].fog_color == -1))) return false;
        }
        return true;
    };
    if (!link_set(false, "") || prog_[0][kLitBase].lightmap == -1) return false;
    link(kVsGlow, kFsGlow, "glow", glow_);  // no texture, so link() reports it as incomplete
    if (glow_.mvp == -1 || glow_.color == -1) glow_.id = 0;
    LOGI("glow program: %s", glow_.id ? "ready" : "unavailable (no outlines)");
    have_fog_ = link_set(true, "");
    LOGI("fog programs: %s", have_fog_ ? "ready" : "unavailable (fog off)");
    return true;
}

bool WorldRenderer::load(const vmapfmt::VmapView& v) {
    unload();
    const vmapfmt::VmapHeader& h = *v.header;
    fog_ = h.fog;
    LOGI("fog: %s, colour %.0f %.0f %.0f, %.0f-%.0f, max density %.2f, far clip %.0f", fog_.enabled ? "on" : "off", fog_.color[0] * 255,
         fog_.color[1] * 255, fog_.color[2] * 255, fog_.start, fog_.end, fog_.max_density, fog_.far_z);
    // One vertex buffer per chunk. With a single shared VBO, each chunk's attribute pointers
    // carried a byte offset of first_vertex * 24; vitaGL stores the offset of packed VBO
    // attributes in SceGxmVertexAttribute::offset, which is 16 bits, so every chunk starting
    // past 64 KB read the wrong vertices (task 11b: props pushed the buffer to megabytes and
    // the maps rendered as exploded triangles in Vita3K and on PS Vita 1000).
    vbo_ = 1;  // marks "loaded"; the buffers live in chunks_[i].vbo
    glGenBuffers(1, &ibo_);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo_);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, h.indices.count * sizeof(uint16_t), v.indices, GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);

    chunk_count_ = h.chunks.count;
    chunks_ = static_cast<ChunkInfo*>(malloc(sizeof(ChunkInfo) * (chunk_count_ ? chunk_count_ : 1)));
    visible_ = static_cast<uint32_t*>(malloc(sizeof(uint32_t) * (chunk_count_ ? chunk_count_ : 1)));
    visible_dist_ = static_cast<float*>(malloc(sizeof(float) * (chunk_count_ ? chunk_count_ : 1)));
    visible_count_ = 0;
    for (uint32_t i = 0; i < chunk_count_; ++i) {
        const vmapfmt::Chunk& c = v.chunks[i];
        memcpy(chunks_[i].mn, c.bounds_min, sizeof c.bounds_min);
        memcpy(chunks_[i].mx, c.bounds_max, sizeof c.bounds_max);
        chunks_[i].first_vertex = c.first_vertex;
        chunks_[i].first_draw = c.first_draw;
        chunks_[i].draw_count = c.draw_count;
        chunks_[i].vis = c;
        chunks_[i].model = -1;
        glGenBuffers(1, &chunks_[i].vbo);
        glBindBuffer(GL_ARRAY_BUFFER, chunks_[i].vbo);
        glBufferData(GL_ARRAY_BUFFER, c.vertex_count * sizeof(vmapfmt::Vertex), v.vertices + c.first_vertex, GL_STATIC_DRAW);
    }
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    for (uint32_t m = 0; m < h.brush_models.count; ++m) {  // task 24: chunks of brush models
        const vmapfmt::BrushModel& bm = v.brush_models[m];
        for (uint32_t c = bm.first_chunk; c < bm.first_chunk + bm.chunk_count && c < chunk_count_; ++c) chunks_[c].model = static_cast<int32_t>(m);
    }
    draw_count_ = h.draws.count;
    draws_ = static_cast<DrawInfo*>(malloc(sizeof(DrawInfo) * (draw_count_ ? draw_count_ : 1)));
    lit_draws_ = 0;
    for (uint32_t i = 0; i < draw_count_; ++i) {
        draws_[i] = {v.draws[i].material, v.draws[i].lightmap, v.draws[i].first_index, v.draws[i].index_count};
        if (v.draws[i].lightmap != vmapfmt::kNone) ++lit_draws_;  // lightmap pages and vertex colours
    }
    material_count_ = h.materials.count;
    mats_ = static_cast<MatInfo*>(malloc(sizeof(MatInfo) * (material_count_ ? material_count_ : 1)));
    any_translucent_ = false;
    uint32_t n_alpha = 0, n_trans = 0, n_blend = 0;
    for (uint32_t i = 0; i < material_count_; ++i) {
        const vmapfmt::Material& m = v.materials[i];
        for (int k = 0; k < 4; ++k) mats_[i].color[k] = m.color[k] / 255.f;
        mats_[i].texture = m.texture;
        mats_[i].texture2 = m.texture2;
        mats_[i].flags = m.flags;
        if (m.flags & vmapfmt::MAT_TRANSLUCENT) { any_translucent_ = true; ++n_trans; }
        if (m.flags & vmapfmt::MAT_ALPHATEST) ++n_alpha;
        if ((m.flags & vmapfmt::MAT_BLEND2) && m.texture2 != vmapfmt::kNone) ++n_blend;
    }
    // Visibility: one block holding the nodes, leaves, PVS bytes, chunk clusters and a row.
    vis_ = vmapfmt::VmapView();
    pvs_cluster_ = -2;
    if (v.vis_nodes) {
        vis_hdr_ = h;
        const size_t n_nodes = h.vis_nodes.count * sizeof(vmapfmt::VisNode), n_leaves = h.vis_leaves.count * sizeof(int16_t);
        const size_t n_pvs = h.pvs.count, n_cc = h.chunk_clusters.count * sizeof(uint16_t), n_row = (h.cluster_count + 7) / 8;
        auto up4 = [](size_t x) { return (x + 3) & ~size_t(3); };
        vis_mem_ = malloc(up4(n_nodes) + up4(n_leaves) + up4(n_pvs) + up4(n_cc) + up4(n_row));
        if (vis_mem_) {
            uint8_t* p = static_cast<uint8_t*>(vis_mem_);
            vis_.header = &vis_hdr_;
            memcpy(p, v.vis_nodes, n_nodes); vis_.vis_nodes = reinterpret_cast<const vmapfmt::VisNode*>(p); p += up4(n_nodes);
            memcpy(p, v.vis_leaves, n_leaves); vis_.vis_leaves = reinterpret_cast<const int16_t*>(p); p += up4(n_leaves);
            memcpy(p, v.pvs, n_pvs); vis_.pvs = p; p += up4(n_pvs);
            if (n_cc) memcpy(p, v.chunk_clusters, n_cc);
            vis_.chunk_clusters = reinterpret_cast<const uint16_t*>(p); p += up4(n_cc);
            pvs_bits_ = p;
        }
        LOGI("visibility: %u clusters, %u nodes, %u leaves, PVS %u KB, %u chunk cluster entries%s", h.cluster_count, h.vis_nodes.count,
             h.vis_leaves.count, static_cast<unsigned>(n_pvs / 1024), h.chunk_clusters.count, vis_mem_ ? "" : " (out of memory: off)");
    } else {
        LOGI("visibility: none in this map (every chunk drawn)");
    }
    // Instanced props (phase B).
    if (h.prop_instances.count && h.prop_instances.count <= 65535) {
        pmodel_count_ = h.prop_models.count;
        pmodels_ = static_cast<PropModelInfo*>(calloc(pmodel_count_, sizeof(PropModelInfo)));
        pdraw_count_ = h.prop_draws.count;
        pdraws_ = static_cast<DrawInfo*>(malloc(sizeof(DrawInfo) * (pdraw_count_ ? pdraw_count_ : 1)));
        pinst_count_ = h.prop_instances.count;
        pinst_ = static_cast<PropInstInfo*>(calloc(pinst_count_, sizeof(PropInstInfo)));
        pvis_ = static_cast<uint32_t*>(malloc(sizeof(uint32_t) * pinst_count_));
        ptrans_ = static_cast<uint32_t*>(malloc(sizeof(uint32_t) * pinst_count_));
        ptrans_dist_ = static_cast<float*>(malloc(sizeof(float) * pinst_count_));
        for (uint32_t i = 0; i < pdraw_count_; ++i)
            pdraws_[i] = {v.prop_draws[i].material, v.prop_draws[i].lightmap, v.prop_draws[i].first_index, v.prop_draws[i].index_count};
        glGenBuffers(1, &prop_ibo_);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, prop_ibo_);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, h.prop_indices.count * sizeof(uint16_t), v.prop_indices, GL_STATIC_DRAW);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
        for (uint32_t m = 0; m < pmodel_count_; ++m) {
            const vmapfmt::PropModel& pm = v.prop_models[m];
            pmodels_[m].first_draw = pm.first_draw;
            pmodels_[m].draw_count = pm.draw_count;
            glGenBuffers(1, &pmodels_[m].vbo);
            glBindBuffer(GL_ARRAY_BUFFER, pmodels_[m].vbo);
            glBufferData(GL_ARRAY_BUFFER, pm.vertex_count * sizeof(vmapfmt::PropVertex), v.prop_vertices + pm.first_vertex, GL_STATIC_DRAW);
        }
        any_prop_translucent_ = false;
        for (uint32_t i = 0; i < pinst_count_; ++i) {
            const vmapfmt::PropInstance& pi = v.prop_instances[i];
            PropInstInfo& o = pinst_[i];
            rmath::Mat4 mm = rmath::identity();
            for (int r = 0; r < 3; ++r)
                for (int c = 0; c < 4; ++c) mm.at(r, c) = pi.xform[r * 4 + c];
            memcpy(o.model, mm.m, sizeof o.model);
            memcpy(o.mn, pi.bounds_min, sizeof o.mn);
            memcpy(o.mx, pi.bounds_max, sizeof o.mx);
            o.model_index = pi.model;
            o.first_cluster = pi.first_cluster;
            o.cluster_count = pi.cluster_count;
            o.flags = pi.flags;
            if (pi.flags & vmapfmt::PROP_TRANSLUCENT) any_prop_translucent_ = true;
            glGenBuffers(1, &o.color_vbo);
            glBindBuffer(GL_ARRAY_BUFFER, o.color_vbo);
            glBufferData(GL_ARRAY_BUFFER, v.prop_models[pi.model].vertex_count * 4u, v.prop_colors + size_t(pi.first_color) * 4, GL_STATIC_DRAW);
        }
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        LOGI("props: %u models (%u verts, %u KB), %u indices (%u KB), %u instances (colours %u KB)", pmodel_count_, h.prop_vertices.count,
             static_cast<unsigned>(h.prop_vertices.count * sizeof(vmapfmt::PropVertex) / 1024), h.prop_indices.count,
             static_cast<unsigned>(h.prop_indices.count * 2 / 1024), pinst_count_, static_cast<unsigned>(h.prop_colors.count * 4 / 1024));
    } else if (h.prop_instances.count) {
        LOGI("props: %u instances is more than this renderer indexes (65535): not drawn", h.prop_instances.count);
    }
    LOGI("world loaded: %u verts (%u KB), %u indices (%u KB), %u chunks, %u draws (%u lightmapped), %u materials (%u alphatest, "
         "%u translucent, %u blended)",
         h.vertices.count, static_cast<unsigned>(h.vertices.count * sizeof(vmapfmt::Vertex) / 1024), h.indices.count,
         static_cast<unsigned>(h.indices.count * 2 / 1024), chunk_count_, draw_count_, lit_draws_, material_count_, n_alpha, n_trans, n_blend);
    return true;
}

void WorldRenderer::unload() {
    for (uint32_t i = 0; i < chunk_count_; ++i)
        if (chunks_[i].vbo) glDeleteBuffers(1, &chunks_[i].vbo);
    if (ibo_) glDeleteBuffers(1, &ibo_);
    vbo_ = ibo_ = 0;
    free(chunks_); chunks_ = nullptr; chunk_count_ = 0;
    free(vis_mem_); vis_mem_ = nullptr; pvs_bits_ = nullptr;
    for (uint32_t i = 0; i < pmodel_count_; ++i)
        if (pmodels_[i].vbo) glDeleteBuffers(1, &pmodels_[i].vbo);
    for (uint32_t i = 0; i < pinst_count_; ++i)
        if (pinst_[i].color_vbo) glDeleteBuffers(1, &pinst_[i].color_vbo);
    if (prop_ibo_) glDeleteBuffers(1, &prop_ibo_);
    prop_ibo_ = 0;
    free(pmodels_); pmodels_ = nullptr; pmodel_count_ = 0;
    free(pdraws_); pdraws_ = nullptr; pdraw_count_ = 0;
    free(pinst_); pinst_ = nullptr; pinst_count_ = 0;
    free(pvis_); pvis_ = nullptr; pvis_count_ = 0;
    free(ptrans_); ptrans_ = nullptr;
    free(ptrans_dist_); ptrans_dist_ = nullptr; ptrans_count_ = 0;
    any_prop_translucent_ = false;
    vis_ = vmapfmt::VmapView();
    pvs_cluster_ = -2;
    free(visible_); visible_ = nullptr;
    free(visible_dist_); visible_dist_ = nullptr;
    visible_count_ = 0;
    free(draws_); draws_ = nullptr; draw_count_ = 0;
    free(mats_); mats_ = nullptr; material_count_ = 0;
}

void WorldRenderer::draw_pass(Pass pass, ShadeMode mode, const TextureCache& tex, const rmath::Mat4& vp, DrawStats& s) {
    unsigned bound = 0, bound2 = 0, bound_lm = 0;
    const Program* cur = nullptr;
    const bool textured = mode == ShadeMode::Textured;
    const bool use_lightmaps = mode == ShadeMode::Textured || mode == ShadeMode::MaterialLit;
    const float white[4] = {1, 1, 1, 1};
    const bool back_to_front = pass == Pass::Translucent;
    for (uint32_t k = 0; k < visible_count_; ++k) {
        const uint32_t c = visible_[back_to_front ? visible_count_ - 1 - k : k];
        const ChunkInfo& ch = chunks_[c];
        bool pointers_set = false;
        // A moved brush model: its own uMVP (view-projection x translation).
        const ent::Xf* off = chunk_xf(c);
        rmath::Mat4 cmvp;
        if (off) cmvp = rmath::mul(vp, xf_matrix(*off));
        const int want = off ? static_cast<int>(c) : -1;
        float cc[4];
        if (mode == ShadeMode::Chunks) chunk_color(c, cc);
        for (uint32_t d = 0; d < ch.draw_count; ++d) {
            const DrawInfo& dr = draws_[ch.first_draw + d];
            const MatInfo& m = mats_[dr.material];
            const bool is_trans = (m.flags & vmapfmt::MAT_TRANSLUCENT) != 0;
            const bool is_alpha = textured && !is_trans && (m.flags & vmapfmt::MAT_ALPHATEST);
            switch (pass) {
                case Pass::Opaque: if (is_trans || is_alpha) continue; break;
                case Pass::AlphaTest: if (!is_alpha) continue; break;
                case Pass::Translucent: if (!is_trans) continue; break;
            }
            if ((tweaks_.skip & SKIP_PROPS) && dr.lightmap == vmapfmt::kVertexColor) continue;
            if (!pointers_set) {
                // Chunk-relative 16-bit indices into the chunk's own VBO.
                glBindBuffer(GL_ARRAY_BUFFER, ch.vbo);
                const uintptr_t base = 0;
                glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(vmapfmt::Vertex),
                                      reinterpret_cast<void*>(base + offsetof(vmapfmt::Vertex, pos)));
                glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(vmapfmt::Vertex),
                                      reinterpret_cast<void*>(base + offsetof(vmapfmt::Vertex, uv)));
                glVertexAttribPointer(2, 4, GL_BYTE, GL_TRUE, sizeof(vmapfmt::Vertex),
                                      reinterpret_cast<void*>(base + offsetof(vmapfmt::Vertex, normal)));
                glVertexAttribPointer(3, 2, GL_UNSIGNED_SHORT, GL_TRUE, sizeof(vmapfmt::Vertex),
                                      reinterpret_cast<void*>(base + offsetof(vmapfmt::Vertex, lm)));
                glVertexAttribPointer(4, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(vmapfmt::Vertex),
                                      reinterpret_cast<void*>(base + offsetof(vmapfmt::Vertex, lm)));
                pointers_set = true;
            }

            const bool two = textured && (m.flags & vmapfmt::MAT_BLEND2) && m.texture2 != vmapfmt::kNone;
            const bool vcol = use_lightmaps && dr.lightmap == vmapfmt::kVertexColor && !two;
            const bool lit = use_lightmaps && dr.lightmap != vmapfmt::kNone && dr.lightmap != vmapfmt::kVertexColor;
            const int pi = vcol ? (is_alpha ? kVcolBaseAlpha : kVcolBase)
                                : (two ? (is_alpha ? kBlendAlpha : kBlend) : (is_alpha ? kBaseAlpha : kBase)) + (lit ? kLitBase : 0);
            const Program& p = prog_[set_][pi];
            if (&p != cur) {
                glUseProgram(p.id);
                cur = &p;
                ++s.program_switches;
            }
            const unsigned t = textured ? tex.get(m.texture) : tex.white();
            if (t != bound) {
                glBindTexture(GL_TEXTURE_2D, t);
                bound = t;
                ++s.texture_binds;
            }
            if (two) {  // second layer on texture unit 1, only for the blend programs
                const unsigned t2 = tex.get(m.texture2);
                if (t2 != bound2) {
                    glActiveTexture(GL_TEXTURE1);
                    glBindTexture(GL_TEXTURE_2D, t2);
                    glActiveTexture(GL_TEXTURE0);
                    bound2 = t2;
                    ++s.texture_binds;
                }
            }
            if (lit) {  // baked lighting: lightmap page on unit 2
                const unsigned lm = tex.get(dr.lightmap);
                if (lm != bound_lm) {
                    glActiveTexture(GL_TEXTURE2);
                    glBindTexture(GL_TEXTURE_2D, lm);
                    glActiveTexture(GL_TEXTURE0);
                    bound_lm = lm;
                    ++s.texture_binds;
                }
            }
            if (mvp_state_[pi] != want) {
                glUniformMatrix4fv(p.mvp, 1, GL_FALSE, off ? cmvp.m : vp.m);
                mvp_state_[pi] = want;
            }
            if (mode == ShadeMode::Chunks) glUniform4fv(p.color, 1, cc);
            else if (textured) glUniform4fv(p.color, 1, white);
            else glUniform4fv(p.color, 1, m.color);
            glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(dr.index_count), GL_UNSIGNED_SHORT,
                           reinterpret_cast<void*>(static_cast<uintptr_t>(dr.first_index) * sizeof(uint16_t)));
            ++s.draws;
            s.triangles += dr.index_count / 3;
        }
    }
}

// Instanced props: the vertex-colour programs only (props have no normals or lightmap pages),
// so they are drawn in the textured and material views and left out of the normals and chunk
// views. Each instance sets its own uMVP (view-projection x model matrix).
void WorldRenderer::draw_props(Pass pass, ShadeMode mode, const TextureCache& tex, const rmath::Mat4& vp, DrawStats& s) {
    if (!pinst_count_ || (tweaks_.skip & SKIP_PROPS)) return;
    if (mode != ShadeMode::Textured && mode != ShadeMode::MaterialLit) return;
    const bool textured = mode == ShadeMode::Textured;
    const uint32_t* list = pass == Pass::Translucent ? ptrans_ : pvis_;
    const uint32_t n = pass == Pass::Translucent ? ptrans_count_ : pvis_count_;
    if (!n) return;
    const float white[4] = {1, 1, 1, 1};
    glDisableVertexAttribArray(2);
    glDisableVertexAttribArray(3);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, prop_ibo_);
    unsigned bound = 0;
    const Program* cur = nullptr;
    uint32_t bound_model = 0xFFFFFFFFu;
    for (uint32_t k = 0; k < n; ++k) {
        const PropInstInfo& in = pinst_[list[k]];
        const PropModelInfo& pm = pmodels_[in.model_index];
        // A fading piece: every draw of it, blended, in the translucent pass only.
        const float fade = pstate_ && list[k] < pstate_n_ ? pstate_[list[k]].alpha : 1.f;
        const bool fading = fade < 1.f && pass == Pass::Translucent && textured;
        bool inst_ready = false;
        rmath::Mat4 mvp;
        const Program* mvp_for = nullptr;
        for (uint32_t d = 0; d < pm.draw_count; ++d) {
            const DrawInfo& dr = pdraws_[pm.first_draw + d];
            const MatInfo& m = mats_[dr.material];
            const bool is_trans = (m.flags & vmapfmt::MAT_TRANSLUCENT) != 0;
            const bool is_alpha = textured && !is_trans && (m.flags & vmapfmt::MAT_ALPHATEST);
            if (!fading) {
                switch (pass) {
                    case Pass::Opaque: if (is_trans || is_alpha) continue; break;
                    case Pass::AlphaTest: if (!is_alpha) continue; break;
                    case Pass::Translucent: if (!is_trans) continue; break;
                }
            }
            if (!inst_ready) {
                if (in.model_index != bound_model) {
                    glBindBuffer(GL_ARRAY_BUFFER, pm.vbo);
                    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(vmapfmt::PropVertex),
                                          reinterpret_cast<void*>(offsetof(vmapfmt::PropVertex, pos)));
                    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(vmapfmt::PropVertex),
                                          reinterpret_cast<void*>(offsetof(vmapfmt::PropVertex, uv)));
                    bound_model = in.model_index;
                }
                glBindBuffer(GL_ARRAY_BUFFER, in.color_vbo);
                glVertexAttribPointer(4, 4, GL_UNSIGNED_BYTE, GL_TRUE, 4, nullptr);
                rmath::Mat4 model;
                memcpy(model.m, in.model, sizeof model.m);
                const uint32_t ii = list[k];
                if (pstate_ && ii < pstate_n_ && !pstate_[ii].xf.identity())  // task 24: moved with its entity
                    model = rmath::mul(xf_matrix(pstate_[ii].xf), model);
                mvp = rmath::mul(vp, model);
                inst_ready = true;
            }
            const Program& p = prog_[set_][fading ? kVcolFade : is_alpha ? kVcolBaseAlpha : kVcolBase];
            if (&p != cur) {
                glUseProgram(p.id);
                cur = &p;
                ++s.program_switches;
            }
            if (mvp_for != cur) {
                glUniformMatrix4fv(p.mvp, 1, GL_FALSE, mvp.m);
                mvp_for = cur;
            }
            const unsigned t = textured ? tex.get(m.texture) : tex.white();
            if (t != bound) {
                glBindTexture(GL_TEXTURE_2D, t);
                bound = t;
                ++s.texture_binds;
            }
            glUniform4fv(p.color, 1, textured ? white : m.color);
            if (fading && p.fade != -1) glUniform1f(p.fade, fade);
            glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(dr.index_count), GL_UNSIGNED_SHORT,
                           reinterpret_cast<void*>(static_cast<uintptr_t>(dr.first_index) * sizeof(uint16_t)));
            ++s.draws;
            ++s.prop_draws;
            s.triangles += dr.index_count / 3;
            s.prop_triangles += dr.index_count / 3;
        }
    }
    // Back to the world's state: its index buffer, all five attributes, and the shared uMVP.
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo_);
    glEnableVertexAttribArray(2);
    glEnableVertexAttribArray(3);
    for (int pi : {kVcolBase, kVcolBaseAlpha, kVcolFade}) {
        glUseProgram(prog_[set_][pi].id);
        glUniformMatrix4fv(prog_[set_][pi].mvp, 1, GL_FALSE, vp.m);
        mvp_state_[pi] = -1;
    }
}

void WorldRenderer::draw_glows(const rmath::Mat4& vp, DrawStats& s) {
    if (!glow_.id || !pstate_ || !pinst_count_) return;
    const uint32_t n = pinst_count_ < pstate_n_ ? pinst_count_ : pstate_n_;
    bool any = false;
    for (uint32_t i = 0; i < n && !any; ++i) any = pstate_[i].glow;
    if (!any) return;
    // [Ours] colour until the game's cl_glow_item_r/g/b defaults are read from its console; the
    // shape (an outline of the silhouette, through walls) is what the game shows. [Obs]
    const float color[4] = {0.7f, 0.7f, 1.0f, 1.0f};
    glUseProgram(glow_.id);
    glUniform4fv(glow_.color, 1, color);
    for (int a = 1; a <= 4; ++a) glDisableVertexAttribArray(a);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, prop_ibo_);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_STENCIL_TEST);
    glStencilMask(0xFF);
    // Pass 0 marks the silhouettes; pass 1 draws them shifted a few pixels in 8 directions
    // where nothing was marked, which leaves a ring round each.
    const float px = 2.f * 2.f / 960.f, py = 2.f * 2.f / 544.f;
    const float offs[9][2] = {{0, 0}, {px, 0}, {-px, 0}, {0, py}, {0, -py}, {px, py}, {-px, py}, {px, -py}, {-px, -py}};
    for (int pass = 0; pass < 2; ++pass) {
        if (pass == 0) {
            glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
            glStencilFunc(GL_ALWAYS, 1, 0xFF);
            glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
        } else {
            glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
            glStencilFunc(GL_NOTEQUAL, 1, 0xFF);
            glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
        }
        uint32_t bound_model = 0xFFFFFFFFu;
        for (uint32_t i = 0; i < n; ++i) {
            if (!pstate_[i].glow) continue;
            const PropInstInfo& in = pinst_[i];
            const PropModelInfo& pm = pmodels_[in.model_index];
            if (in.model_index != bound_model) {
                glBindBuffer(GL_ARRAY_BUFFER, pm.vbo);
                glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(vmapfmt::PropVertex),
                                      reinterpret_cast<void*>(offsetof(vmapfmt::PropVertex, pos)));
                bound_model = in.model_index;
            }
            rmath::Mat4 model;
            memcpy(model.m, in.model, sizeof model.m);
            if (!pstate_[i].xf.identity()) model = rmath::mul(xf_matrix(pstate_[i].xf), model);
            const rmath::Mat4 mvp = rmath::mul(vp, model);
            for (int o = pass == 0 ? 0 : 1; o < (pass == 0 ? 1 : 9); ++o) {
                rmath::Mat4 shift = rmath::identity();  // clip x += dx * w moves dx in NDC
                shift.m[12] = offs[o][0];
                shift.m[13] = offs[o][1];
                const rmath::Mat4 m = rmath::mul(shift, mvp);
                glUniformMatrix4fv(glow_.mvp, 1, GL_FALSE, m.m);
                for (uint32_t d = 0; d < pm.draw_count; ++d) {
                    const DrawInfo& dr = pdraws_[pm.first_draw + d];
                    glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(dr.index_count), GL_UNSIGNED_SHORT,
                                   reinterpret_cast<void*>(static_cast<uintptr_t>(dr.first_index) * sizeof(uint16_t)));
                    ++s.draws;
                }
            }
        }
    }
    glDisable(GL_STENCIL_TEST);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo_);
    for (int a = 1; a <= 4; ++a) glEnableVertexAttribArray(a);
}

void WorldRenderer::draw(const rmath::Mat4& vp, const float eye[3], ShadeMode mode, const TextureCache& tex, DrawStats* st) {
    DrawStats s;
    s.chunks_total = chunk_count_;
    if (!vbo_ || (tweaks_.skip & SKIP_WORLD)) { if (st) *st = s; return; }
    const rmath::Frustum fr = rmath::frustum_from(vp);

    // Visible chunks, optionally sorted front to back by the distance from the eye to the
    // nearest point of each chunk's box (translucent draws walk the list backwards).
    visible_count_ = 0;
    const float far = far_z(0.f);
    // PVS: the camera's cluster and its row (decompressed only when the cluster changes). No
    // cluster (outside the world or in solid): everything is potentially visible, as in the
    // engine.
    const uint8_t* pvs = nullptr;
    if (tweaks_.pvs && vis_.vis_nodes && pvs_bits_) {
        const int cl = vmapfmt::vis_cluster(vis_, eye);
        s.view_cluster = cl;
        if (cl != pvs_cluster_) pvs_cluster_ = vmapfmt::vis_pvs_row(vis_, cl, pvs_bits_) ? cl : -1;
        if (pvs_cluster_ >= 0) pvs = pvs_bits_;
    }
    for (uint32_t c = 0; c < chunk_count_; ++c) {
        const ChunkInfo& ch = chunks_[c];
        // Task 24: hidden brush models are skipped, moved ones tested where they are now.
        if (ch.model >= 0 && mstate_ && static_cast<uint32_t>(ch.model) < mstate_n_ && !mstate_[ch.model].visible) continue;
        float mn[3], mx[3];
        xf_box(chunk_xf(c), ch.mn, ch.mx, mn, mx);
        if (rmath::aabb_outside(fr, mn, mx)) continue;
        if (!vmapfmt::vis_chunk_visible(vis_, ch.vis, pvs)) { ++s.chunks_pvs_culled; continue; }
        float d2 = 0;
        for (int a = 0; a < 3; ++a) {
            const float v = eye[a] < mn[a] ? mn[a] - eye[a] : (eye[a] > mx[a] ? eye[a] - mx[a] : 0.f);
            d2 += v * v;
        }
        if (far > 0 && d2 > far * far) continue;  // wholly beyond the far clip
        visible_dist_[visible_count_] = d2;
        visible_[visible_count_++] = c;
    }
    if (tweaks_.front_to_back)
        for (uint32_t i = 1; i < visible_count_; ++i) {  // insertion sort: tens of chunks
            const uint32_t c = visible_[i];
            const float d = visible_dist_[i];
            uint32_t j = i;
            for (; j > 0 && visible_dist_[j - 1] > d; --j) {
                visible_[j] = visible_[j - 1];
                visible_dist_[j] = visible_dist_[j - 1];
            }
            visible_[j] = c;
            visible_dist_[j] = d;
        }
    s.chunks_drawn = visible_count_;

    // Visible prop instances: frustum, far clip, PVS. Sorted by model so each model's vertex
    // buffer is bound once; the translucent ones also far to near.
    s.props_total = pinst_count_;
    pvis_count_ = ptrans_count_ = 0;
    for (uint32_t i = 0; i < pinst_count_; ++i) {
        const PropInstInfo& in = pinst_[i];
        // Task 24: entity props can be hidden or moved (then their spawn clusters no longer
        // apply, so only the frustum culls them).
        const ent::Xf* off = nullptr;
        if (pstate_ && i < pstate_n_) {
            if (!pstate_[i].visible) continue;
            if (!pstate_[i].xf.identity()) off = &pstate_[i].xf;
        }
        float mn[3], mx[3];
        xf_box(off, in.mn, in.mx, mn, mx);
        if (rmath::aabb_outside(fr, mn, mx)) continue;
        float d2 = 0;
        for (int a = 0; a < 3; ++a) {
            const float v = eye[a] < mn[a] ? mn[a] - eye[a] : (eye[a] > mx[a] ? eye[a] - mx[a] : 0.f);
            d2 += v * v;
        }
        if (far > 0 && d2 > far * far) continue;
        if (!off && !vmapfmt::vis_clusters_visible(vis_, in.first_cluster, in.cluster_count, pvs)) { ++s.props_pvs_culled; continue; }
        const bool fading = pstate_ && i < pstate_n_ && pstate_[i].alpha < 1.f;
        if (!fading) pvis_[pvis_count_++] = (in.model_index << 16) | i;
        if ((in.flags & vmapfmt::PROP_TRANSLUCENT) || fading) {
            ptrans_dist_[ptrans_count_] = d2;
            ptrans_[ptrans_count_++] = i;
        }
    }
    if (pvis_count_) {
        qsort(pvis_, pvis_count_, sizeof(uint32_t), [](const void* a, const void* b) {
            const uint32_t x = *static_cast<const uint32_t*>(a), y = *static_cast<const uint32_t*>(b);
            return x < y ? -1 : x > y ? 1 : 0;
        });
        for (uint32_t k = 0; k < pvis_count_; ++k) pvis_[k] &= 0xFFFFu;
    }
    for (uint32_t i = 1; i < ptrans_count_; ++i) {  // far to near (insertion sort: few)
        const uint32_t c = ptrans_[i];
        const float d = ptrans_dist_[i];
        uint32_t j = i;
        for (; j > 0 && ptrans_dist_[j - 1] < d; --j) {
            ptrans_[j] = ptrans_[j - 1];
            ptrans_dist_[j] = ptrans_dist_[j - 1];
        }
        ptrans_[j] = c;
        ptrans_dist_[j] = d;
    }
    s.props_drawn = pvis_count_;

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_TRUE);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);
    glDisable(GL_BLEND);

    // Per-frame uniforms for both programs.
    const rmath::Vec3 light = rmath::normalize({0.35f, 0.55f, 0.75f});
    const bool fog_on = have_fog_ && fog_.enabled && tweaks_.fog && mode == ShadeMode::Textured;
    set_ = fog_on ? 1 : 0;
    float fog[3];
    rmath::fog_params(fog_on, fog_.start, fog_.end, fog_.max_density, fog);
    for (const Program& pr : prog_[set_]) {
        const Program* p = &pr;
        glUseProgram(p->id);
        glUniformMatrix4fv(p->mvp, 1, GL_FALSE, vp.m);
        if (p->light != -1) glUniform3f(p->light, light.x, light.y, light.z);
        if (p->mode != -1) glUniform1f(p->mode, static_cast<float>(mode));
        glUniform1i(p->tex, 0);
        if (p->tex2 != -1) glUniform1i(p->tex2, 1);
        if (p->lightmap != -1) glUniform1i(p->lightmap, 2);
        if (p->fog != -1) glUniform3f(p->fog, fog[0], fog[1], fog[2]);
        if (p->fog_color != -1) glUniform3f(p->fog_color, fog_.color[0], fog_.color[1], fog_.color[2]);
    }
    for (int& m : mvp_state_) m = -1;
    glActiveTexture(GL_TEXTURE0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo_);
    glEnableVertexAttribArray(0);
    glEnableVertexAttribArray(1);
    glEnableVertexAttribArray(2);
    glEnableVertexAttribArray(3);
    glEnableVertexAttribArray(4);

    // PowerVR order: opaque, then alpha-tested (punch-through), then blended.
    draw_pass(Pass::Opaque, mode, tex, vp, s);
    draw_props(Pass::Opaque, mode, tex, vp, s);
    if (!(tweaks_.skip & SKIP_ALPHATEST)) {
        draw_pass(Pass::AlphaTest, mode, tex, vp, s);
        draw_props(Pass::AlphaTest, mode, tex, vp, s);
    }
    if ((any_translucent_ || any_prop_translucent_ || ptrans_count_) && !(tweaks_.skip & SKIP_TRANSLUCENT)) {
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDepthMask(GL_FALSE);
        draw_pass(Pass::Translucent, mode, tex, vp, s);
        draw_props(Pass::Translucent, mode, tex, vp, s);
        glDepthMask(GL_TRUE);
        glDisable(GL_BLEND);
    }

    if (mode == ShadeMode::Textured || mode == ShadeMode::MaterialLit) draw_glows(vp, s);

    glDisableVertexAttribArray(0);
    glDisableVertexAttribArray(1);
    glDisableVertexAttribArray(2);
    glDisableVertexAttribArray(3);
    glDisableVertexAttribArray(4);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    glUseProgram(0);
    glDisable(GL_CULL_FACE);
    if (st) *st = s;
}

bool WorldRenderer::box_in_pvs(const float eye[3], const float mn[3], const float mx[3]) {
    if (!tweaks_.pvs || !vis_.vis_nodes || !pvs_bits_) return true;
    const int cl = vmapfmt::vis_cluster(vis_, eye);
    if (cl != pvs_cluster_) pvs_cluster_ = vmapfmt::vis_pvs_row(vis_, cl, pvs_bits_) ? cl : -1;
    if (pvs_cluster_ < 0) return true;
    return vmapfmt::vis_box_visible(vis_, mn, mx, pvs_bits_);
}

}  // namespace render
