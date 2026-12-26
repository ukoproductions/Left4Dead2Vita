// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "particle_renderer.h"
#include "shader_cache.h"

#include "flashlight.h"
#include "fog_math.h"
#include "pixel_vis.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <vitaGL.h>

#include <algorithm>

#include "texture_cache.h"
#include "../platform/log.h"
#include "../platform/timer.h"

namespace render {

namespace {

// Vertex: position, uv of this frame, uv of the next, colour (rgb, alpha), frame blend.
constexpr int kFloats = 3 + 2 + 2 + 4 + 1;
constexpr size_t kMaxQuads = 16384;  // 65,536 corners: the 16-bit index limit

// CG, created as GL_CG_*_SHADER_EXT (see character_renderer.cpp), in the same plain style as
// the world's programs: float2 texture coordinates and one program per blend mode (0.31.0's
// single program, with a float4 varying split into two coordinates and a branch on the blend
// mode, failed to compile on the Vita with no message). The fog amount rides in vMisc.y.
const char* kVs =
    "void main(float3 aPosition, float2 aTexCoord, float2 aTexCoord2, float4 aColor, float aBlend,\n"
    "    uniform float4x4 uVP, uniform float4 uFog[3],\n"
    "    float4 out gl_Position : POSITION, float4 out vColor : COLOR, float2 out vTex : TEXCOORD0,\n"
    "    float2 out vTex2 : TEXCOORD1, float2 out vMisc : TEXCOORD2)\n"
    "{\n"
    "    gl_Position = mul(float4(aPosition, 1.0), uVP);\n"
    "    vMisc = float2(aBlend, min(saturate((length(float2(dot(gl_Position, uFog[1]), dot(gl_Position, uFog[2]))) - uFog[0].x) * uFog[0].y), uFog[0].z));\n"
    "    vColor = aColor;\n"
    "    vTex = aTexCoord;\n"
    "    vTex2 = aTexCoord2;\n"
    "}\n";
// 0.55.6, kept in 0.55.7: the same, with the colour and the fog amount passed on at half
// precision. The texture coordinates stay float (a 512-texel sheet needs them). The fill test
// measured inputs, not arithmetic, as the cost: half-precision colour and fog inputs, with half
// arithmetic and output, take an alpha particle pixel from 1.40 to 1.12 ms a full-screen layer
// (−20%); half arithmetic alone saves nothing. Not bit-exact: in the same frozen frame at the
// c1m1 spawn, 3.2% of pixels (all in the smoke) differ by 1 step of 255, none by more; GPU
// 22.26 -> 18.83 ms there (docs/AUDIT_perf_baseline.md 1i, 1j). The user judged the images.
const char* kVsHalf =
    "void main(float3 aPosition, float2 aTexCoord, float2 aTexCoord2, float4 aColor, float aBlend,\n"
    "    uniform float4x4 uVP, uniform float4 uFog[3],\n"
    "    float4 out gl_Position : POSITION, half4 out vColor : COLOR, float2 out vTex : TEXCOORD0,\n"
    "    float2 out vTex2 : TEXCOORD1, half2 out vMisc : TEXCOORD2)\n"
    "{\n"
    "    gl_Position = mul(float4(aPosition, 1.0), uVP);\n"
    "    vMisc = half2(aBlend, min(saturate((length(float2(dot(gl_Position, uFog[1]), dot(gl_Position, uFog[2]))) - uFog[0].x) * uFog[0].y), uFog[0].z));\n"
    "    vColor = half4(aColor);\n"
    "    vTex = aTexCoord;\n"
    "    vTex2 = aTexCoord2;\n"
    "}\n";

// v0.66.2 [Bin] spritecard_ps20b (static 0, 384), spritecard_vs20 and stdshader_dx9.dll (0x10034fe0): in linear
// light, texture x vertex colour x $overbrightfactor; $addself: x alpha x (1 + $addself) too, drawn premultiplied
// (ONE, ONE_MINUS_SRC_ALPHA). A product stays one in display space with the factor to the 1/2.2: uParams.x.
// The blending is the game's in linear light too, ours on the display's values: what is faint and bright (the
// edge of a flame) comes out too dark. [Ours] uParams.y and z lift its alpha: a (y - z a), fitted to the exact
// result over dark pictures (light_of). Alpha blended sprites fog towards the fog colour, others fade out in fog.
//
// 0.55.5: two sets. A material with $blendframes reads this frame and the next and blends them.
// One without reads its frame once: its blend is always 0 (particles::frame_uv), and
// lerp(t, t2, 0) is t, so the second read changed nothing [Ours: exact rewrite]. The second read
// and the blend are 24% of an alpha particle pixel (fill test, docs/AUDIT_perf_baseline.md 1i).
#define PR_FS_SIG                                                                                         \
    "float4 main(float4 vColor : COLOR, float2 vTex : TEXCOORD0, float2 vTex2 : TEXCOORD1, float2 vMisc : TEXCOORD2,\n" \
    "    uniform sampler2D uTex, uniform float4 uParams, uniform float3 uFogColor) : COLOR\n"           \
    "{\n"
#define PR_FS_TAIL                                                                                        \
    "    float4 c = t * vColor;\n"                                                                      \
    "    float3 rgb = c.rgb * uParams.x;\n"
#define PR_FS_ONE PR_FS_SIG "    float4 t = tex2D(uTex, vTex);\n" PR_FS_TAIL
#define PR_FS_TWO                                                                                         \
    PR_FS_SIG                                                                                           \
    "    float4 t = tex2D(uTex, vTex);\n"                                                               \
    "    float4 t2 = tex2D(uTex, vTex2);\n"                                                             \
    "    t = lerp(t, t2, vMisc.x);\n" PR_FS_TAIL
#define PR_FS_ALPHA "    return float4(lerp(rgb, uFogColor, vMisc.y * vMisc.y), c.a);\n}\n"
#define PR_FS_ADD "    return float4(rgb * (1.0 - vMisc.y * vMisc.y), c.a * (uParams.y - uParams.z * c.a));\n}\n"
#define PR_FS_ADDSELF "    return float4(rgb * (c.a * (uParams.y - uParams.z * c.a) * (1.0 - vMisc.y * vMisc.y)), c.a);\n}\n"
const char* kFs[2][3] = {
    {PR_FS_ONE PR_FS_ALPHA, PR_FS_ONE PR_FS_ADD, PR_FS_ONE PR_FS_ADDSELF},  // one frame
    {PR_FS_TWO PR_FS_ALPHA, PR_FS_TWO PR_FS_ADD, PR_FS_TWO PR_FS_ADDSELF},  // $blendframes
};
// 0.55.6, kept in 0.55.7: the same terms at half precision, inputs from kVsHalf.
#define PR_FH_SIG                                                                                         \
    "half4 main(half4 vColor : COLOR, float2 vTex : TEXCOORD0, float2 vTex2 : TEXCOORD1, half2 vMisc : TEXCOORD2,\n" \
    "    uniform sampler2D uTex, uniform float4 uParams, uniform float3 uFogColor) : COLOR\n"           \
    "{\n"
#define PR_FH_TAIL                                                                                        \
    "    half4 c = t * vColor;\n"                                                                       \
    "    half3 rgb = c.rgb * half(uParams.x);\n"
#define PR_FH_ONE PR_FH_SIG "    half4 t = tex2D(uTex, vTex);\n" PR_FH_TAIL
#define PR_FH_TWO                                                                                         \
    PR_FH_SIG                                                                                           \
    "    half4 t = tex2D(uTex, vTex);\n"                                                                \
    "    half4 t2 = tex2D(uTex, vTex2);\n"                                                              \
    "    t = lerp(t, t2, vMisc.x);\n" PR_FH_TAIL
#define PR_FH_ALPHA "    return half4(lerp(rgb, half3(uFogColor), vMisc.y * vMisc.y), c.a);\n}\n"
#define PR_FH_ADD "    return half4(rgb * (half(1.0) - vMisc.y * vMisc.y), c.a * (half(uParams.y) - half(uParams.z) * c.a));\n}\n"
#define PR_FH_ADDSELF "    return half4(rgb * (c.a * (half(uParams.y) - half(uParams.z) * c.a) * (half(1.0) - vMisc.y * vMisc.y)), c.a);\n}\n"
const char* kFsHalf[2][3] = {
    {PR_FH_ONE PR_FH_ALPHA, PR_FH_ONE PR_FH_ADD, PR_FH_ONE PR_FH_ADDSELF},
    {PR_FH_TWO PR_FH_ALPHA, PR_FH_TWO PR_FH_ADD, PR_FH_TWO PR_FH_ADDSELF},
};
#undef PR_FH_SIG
#undef PR_FH_TAIL
#undef PR_FH_ONE
#undef PR_FH_TWO
#undef PR_FH_ALPHA
#undef PR_FH_ADD
#undef PR_FH_ADDSELF
#undef PR_FS_SIG
#undef PR_FS_TAIL
#undef PR_FS_ONE
#undef PR_FS_TWO
#undef PR_FS_ALPHA
#undef PR_FS_ADD
#undef PR_FS_ADDSELF

// v0.66.2 [Bin] spritecard_ps20b with $distancealpha: the texture where its alpha is a half or more,
// nothing elsewhere; the outline between its four edges, rising and falling smoothly; worked out in
// linear light. The outline's colour comes in the next frame's place (these don't blend frames).
// uParams: $overbrightfactor (as shown), $outlinealpha, $outline. uEdge: $outlinestart0,
// 1 / (start1 - start0), 1 / (end1 - end0), $outlineend1.
#define PR_CUT                                                                                            \
    "half4 main(half4 vColor : COLOR, float2 vTex : TEXCOORD0, float2 vTex2 : TEXCOORD1, half2 vMisc : TEXCOORD2,\n" \
    "    uniform sampler2D uTex, uniform float4 uParams, uniform float4 uEdge, uniform float3 uFogColor) : COLOR\n"  \
    "{\n"                                                                                                \
    "    float4 t = tex2D(uTex, vTex);\n"                                                               \
    "    float inside = step(0.5, t.a);\n"                                                              \
    "    float3 c = pow(max(t.rgb * vColor.rgb, float3(0.0001, 0.0001, 0.0001)), float3(2.2, 2.2, 2.2)) * inside;\n" \
    "    float a = t.a * inside;\n"                                                                      \
    "    float u = saturate((t.a - uEdge.x) * uEdge.y);\n"                                              \
    "    float v = saturate((uEdge.w - t.a) * uEdge.z);\n"                                              \
    "    float f = min(u * u * (3.0 - 2.0 * u), v * v * (3.0 - 2.0 * v)) * uParams.z;\n"                \
    "    float3 o = pow(max(float3(vTex2.x, vTex2.y, vMisc.x), float3(0.0001, 0.0001, 0.0001)), float3(2.2, 2.2, 2.2));\n" \
    "    c = c + (o - c) * f;\n"                                                                        \
    "    a = a + (uParams.y - a) * f;\n"                                                                \
    "    float3 rgb = pow(max(c, float3(0.000001, 0.000001, 0.000001)), float3(0.4545455, 0.4545455, 0.4545455)) * uParams.x;\n" \
    "    float fog = vMisc.y * vMisc.y;\n"
const char* kFsCut[2] = {
    PR_CUT "    return half4(half3(lerp(rgb, uFogColor, fog)), half(a * vColor.a));\n}\n",
    PR_CUT "    return half4(half3(rgb * (1.0 - fog)), half(a * vColor.a));\n}\n",
};
#undef PR_CUT

// v0.66.2 [Bin] spritecard_ps20b static 1152 ($mod2x: DST_COLOR, SRC_COLOR): twice what is behind it times this,
// in linear light: one half leaves it as it is. Display values: the root of twice that, halved.
const char* kFsMod2x =
    "half4 main(half4 vColor : COLOR, float2 vTex : TEXCOORD0, float2 vTex2 : TEXCOORD1, half2 vMisc : TEXCOORD2,\n"
    "    uniform sampler2D uTex, uniform float4 uParams) : COLOR\n"
    "{\n"
    "    float4 c = tex2D(uTex, vTex) * vColor;\n"
    "    float3 rgb = pow(max(c.rgb, float3(0.0001, 0.0001, 0.0001)), float3(2.2, 2.2, 2.2)) * uParams.x;\n"
    "    float a = c.a * (1.0 - vMisc.y * vMisc.y);\n"
    "    rgb = 1.0 + (rgb * 2.0 - 1.0) * a;\n"
    "    rgb = pow(max(rgb, float3(0.0001, 0.0001, 0.0001)), float3(0.4545455, 0.4545455, 0.4545455)) * 0.5;\n"
    "    return half4(half3(rgb), half(c.a));\n"
    "}\n";

// uParams of a sprite's program: see above.
void light_of(const vpcf::Material& m, float out[4]) {
    const float k = m.overbright * (m.blend == vpcf::BLEND_ADDSELF ? 1.f + m.addself : 1.f), l2 = log2f(fmaxf(k, 1.f));
    float lift = 1.f;
    if (m.blend == vpcf::BLEND_ADDSELF) lift = 1.13f + 0.2f * l2;
    else if (m.blend == vpcf::BLEND_ADDITIVE) lift = fmaxf(1.f, 0.55f + 0.35f * l2);
    out[0] = powf(fmaxf(k, 0.f), 1.f / 2.2f);
    out[1] = lift;
    out[2] = lift - 1.f;
    out[3] = 0;
}

// v0.66.2 the goo: [Bin] refract_ps20b, the combination with $spitternoisetexture. The picture
// behind, pushed by the normal map x its alpha x $refractamount x the particle's alpha; times the
// particle's colour in linear light; its green lifted, the more the darker it is, by a noise laid
// over the world (200 units a tile). No fog ($nofog). uParams: the push across and up; the share of
// the picture's texture that is the screen.
const char* kVsGoo =
    "void main(float3 aPosition, float2 aTexCoord, float4 aColor,\n"
    "    uniform float4x4 uVP, uniform float4 uParams,\n"
    "    float4 out gl_Position : POSITION, half4 out vColor : COLOR, float2 out vTex : TEXCOORD0,\n"
    "    float3 out vAt : TEXCOORD1, float2 out vNoise : TEXCOORD2)\n"
    "{\n"
    "    float4 p = mul(float4(aPosition, 1.0), uVP);\n"
    "    gl_Position = p;\n"
    "    vAt = float3((p.x + p.w) * 0.5, (p.y + p.w) * 0.5 * uParams.z, p.w);\n"
    "    vNoise = aPosition.xy * 0.005;\n"
    "    vColor = half4(aColor);\n"
    "    vTex = aTexCoord;\n"
    "}\n";
const char* kFsGoo =
    "half4 main(half4 vColor : COLOR, float2 vTex : TEXCOORD0, float3 vAt : TEXCOORD1, float2 vNoise : TEXCOORD2,\n"
    "    uniform sampler2D uTex, uniform sampler2D uScene, uniform sampler2D uNoise, uniform float4 uParams) : COLOR\n"
    "{\n"
    "    float4 n = tex2D(uTex, vTex);\n"
    "    float2 at = vAt.xy / vAt.z + (n.xy * 2.0 - 1.0) * uParams.xy * (n.a * vColor.a);\n"
    "    float3 s = tex2D(uScene, at).rgb;\n"
    "    float3 c = pow(max(s, float3(0.0001, 0.0001, 0.0001)), float3(2.2, 2.2, 2.2)) * vColor.rgb;\n"
    "    float avg = (c.r + c.g + c.b) * 0.333333;\n"
    "    float k = tex2D(uNoise, vNoise).r * 3.0;\n"
    "    c.g = c.g * max(1.0, k * (4.0 - 3.0 * saturate(avg * 50.0))) + k * (0.0125 - 0.0125 * saturate(avg * 5.0));\n"
    "    float3 rgb = pow(max(c, float3(0.000001, 0.000001, 0.000001)), float3(0.4545455, 0.4545455, 0.4545455));\n"
    "    return half4(half3(rgb), half(n.a * vColor.a));\n"
    "}\n";

inline float dot3(const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

}  // namespace

const char* particle_vs_source() { return kVs; }
const char* particle_fs_source(int blend, bool blendframes) { return kFs[blendframes ? 1 : 0][blend >= 0 && blend < 3 ? blend : 0]; }

bool ParticleRenderer::init() {
    const uint64_t t0 = plat::now_us();
    // 0.55.7: the half-precision set draws. The float set is built only if the half set fails,
    // or for the before/after capture (prepare_capture), so start-up compiles six programs, not
    // twelve (0.55.6: 1,872 ms for both sets).
    half_ok_ = build_set(1);
    if (!half_ok_) {
        float_ok_ = build_set(0);
        if (!float_ok_) return false;
    }
    // v0.66.2 If one of these fails its sprites are drawn as the others are, the goo not at all.
    if (half_ok_) {
        const GLuint vs = compile_shader(GL_CG_VERTEX_SHADER_EXT, kVsHalf, "particle half vertex"),
                     vg = compile_shader(GL_CG_VERTEX_SHADER_EXT, kVsGoo, "goo vertex");
        build(cut_[0], vs, kFsCut[0], "cut sprite");
        build(cut_[1], vs, kFsCut[1], "cut additive sprite");
        build(mod_, vs, kFsMod2x, "brightening sprite");
        build(goo_, vg, kFsGoo, "goo");
    }
    ready_ = true;
    LOGI("particle programs ready in %.0f ms (one texture read for materials without $blendframes; %s)", (plat::now_us() - t0) / 1000.0,
         half_ok_ ? "half-precision inputs" : "half-precision programs UNAVAILABLE: float inputs");
    return true;
}

bool ParticleRenderer::prepare_capture() {
    if (!half_ok_) return false;
    if (!float_ok_) {
        const uint64_t t0 = plat::now_us();
        float_ok_ = build_set(0);
        LOGI("particle float programs for the capture: %s in %.0f ms", float_ok_ ? "ready" : "FAILED", (plat::now_us() - t0) / 1000.0);
    }
    return float_ok_;
}

bool ParticleRenderer::build(Prog& p, unsigned vs, const char* source, const char* what) {
    const GLuint fs = vs ? compile_shader(GL_CG_FRAGMENT_SHADER_EXT, source, what) : 0;
    if (!fs) return false;
    p.id = glCreateProgram();
    glAttachShader(p.id, vs);
    glAttachShader(p.id, fs);
    static const char* names[5] = {"aPosition", "aTexCoord", "aTexCoord2", "aColor", "aBlend"};
    for (GLuint i = 0; i < 5; ++i) glBindAttribLocation(p.id, i, names[i]);
    glLinkProgram(p.id);
    GLint ok = 0;
    glGetProgramiv(p.id, GL_LINK_STATUS, &ok);
    if (!ok) {
        LOGI("particle %s program link failed", what);
        glDeleteProgram(p.id);
        p.id = 0;
        return false;
    }
    p.vp = glGetUniformLocation(p.id, "uVP");
    p.fog = glGetUniformLocation(p.id, "uFog");
    p.fog_color = glGetUniformLocation(p.id, "uFogColor");
    p.tex = glGetUniformLocation(p.id, "uTex");
    p.params = glGetUniformLocation(p.id, "uParams");
    p.edge = glGetUniformLocation(p.id, "uEdge");
    p.scene = glGetUniformLocation(p.id, "uScene");
    p.noise = glGetUniformLocation(p.id, "uNoise");
    return true;
}

bool ParticleRenderer::build_set(int h) {
    static const char* names[3] = {"alpha", "additive", "addself"};
    static const char* frames[2] = {"one-frame", "blended-frame"};
    static const char* prec[2] = {"float", "half"};
    // 0.55.5: one vertex program for all of a set (0.55.2 compiled it six times: 1.82 s against
    // 0.97 s for three). vitaGL counts a shader's programs, so one shader can serve several.
    char what[80];
    snprintf(what, sizeof what, "particle %s vertex", prec[h]);
    const GLuint vs = compile_shader(GL_CG_VERTEX_SHADER_EXT, h ? kVsHalf : kVs, what);
    if (!vs) return false;
    for (int k = 0; k < 6; ++k) {
        const int b = k / 3, m = k % 3;
        snprintf(what, sizeof what, "particle %s %s %s fragment", prec[h], frames[b], names[m]);
        if (!build(progs_[h][b][m], vs, h ? kFsHalf[b][m] : kFs[b][m], what)) return false;
    }
    return true;
}

void ParticleRenderer::load(const char* data_dir, const vpcf::View& v) {
    tex_.assign(v.header ? v.header->materials.count : 0, 0u);
    for (size_t i = 0; i < tex_.size(); ++i) {
        const char* name = v.str(v.materials[i].texture);
        // Materials sharing a texture share one copy.
        size_t same = i;
        for (size_t j = 0; j < i; ++j)
            if (v.materials[j].texture == v.materials[i].texture) {
                same = j;
                break;
            }
        if (same != i) {
            tex_[i] = tex_[same];
            continue;
        }
        // Sheet frames reach the texture's edges: no wrapping into the opposite side (a
        // clamped texture is its own entry in the shared registry).
        // v1.0.1 A rope's goes on along it.
        const bool ends = !(v.looks && v.looks[i].look == vpcf::LOOK_CABLE);
        tex_[i] = acquire_vtex(data_dir, name, TexFilter::Bilinear, nullptr, nullptr, nullptr, nullptr, nullptr, ends);
        LOGI("particles: material %s -> %s %s", v.str(v.materials[i].name), name, tex_[i] ? "loaded" : "MISSING");
    }
    noise_.assign(tex_.size(), 0u);  // v0.66.2
    for (size_t i = 0; v.looks && i < noise_.size(); ++i)
        if (v.looks[i].look == vpcf::LOOK_REFRACT) {
            noise_[i] = acquire_vtex(data_dir, v.str(v.looks[i].noise), TexFilter::Bilinear);
            LOGI("particles: material %s bends the picture behind it, noise %s %s", v.str(v.materials[i].name), v.str(v.looks[i].noise),
                 noise_[i] ? "loaded" : "MISSING");
        }
    glBindTexture(GL_TEXTURE_2D, 0);
}

bool ParticleRenderer::bends_light(const particles::System& s, bool seen) const {
    const vpcf::View& v = s.view();
    if (!ready_ || !goo_.id || !v.looks) return false;
    for (const particles::Instance& in : s.instances()) {
        const vpcf::System& d = v.systems[in.def];
        if (d.material == vpcf::kNone || v.looks[d.material].look != vpcf::LOOK_REFRACT) continue;
        if (!seen || (in.visible && !in.dormant && !in.p.empty())) return true;
    }
    return false;
}

void ParticleRenderer::draw(const particles::System& s, const ParticleView& pv, bool view_model, ParticleDrawStats* stats) {
    if (!ready_) return;
    const vpcf::View& v = s.view();
    bool any = false;
    for (const particles::Instance& in : s.instances()) {
        const vpcf::System& d = v.systems[in.def];
        if (!in.p.empty() && d.material != vpcf::kNone && in.view_model == view_model &&
            d.material < tex_.size() && tex_[d.material])
            any = true;
    }
    if (!any) return;

    const int hp = half_ok_ && (half_inputs_ || !float_ok_) ? 1 : 0;  // the program set in use
    float fog_u[12];
    rmath::fog_uniforms(pv.view_proj, pv.fog, fog_u);  // v0.65.0 the game's fog (fog_math.h)
    auto set_up = [&](const Prog& p) {
        glUseProgram(p.id);
        glUniformMatrix4fv(p.vp, 1, GL_FALSE, pv.view_proj.m);
        if (p.fog != -1) glUniform4fv(p.fog, 3, fog_u);
        if (p.fog_color != -1) glUniform3f(p.fog_color, pv.fog_color[0], pv.fog_color[1], pv.fog_color[2]);
        glUniform1i(p.tex, 0);
    };
    for (auto& row : progs_[hp])
        for (Prog& p : row) set_up(p);
    bool special[4] = {false, false, false, false};  // v0.66.2 the cut, goo and mod2x programs, set up when first used
    glActiveTexture(GL_TEXTURE0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    for (int i = 0; i < 5; ++i) glEnableVertexAttribArray(static_cast<GLuint>(i));

    for (const particles::Instance& in : s.instances()) {
        const vpcf::System& d = v.systems[in.def];
        if (in.p.empty() || in.dormant || !in.visible || d.material == vpcf::kNone || in.view_model != view_model) continue;
        if (d.material >= tex_.size() || !tex_[d.material]) continue;
        const vpcf::Material& m = v.materials[d.material];
        const vpcf::MaterialLook* look = v.looks ? &v.looks[d.material] : nullptr;
        const bool goo = look && look->look == vpcf::LOOK_REFRACT;
        const bool cut = look && look->look == vpcf::LOOK_CUT && m.blend <= vpcf::BLEND_ADDITIVE && cut_[m.blend].id;
        if (goo && (!pv.scene || !goo_.id || !noise_[d.material])) continue;
        // [SDK] a system without a renderer draws nothing; v0.66.2 one with several is drawn by each.
        for (const vpcf::Op* r = particles::draw_op(v, d); r; r = particles::draw_op(v, d, r)) {
        // 0.55.11: [Bin] the renderer's visibility inputs (particles::vis_scales): its pixel
        // input reads the point's pixel visibility (render/pixel_vis) each frame it is drawn.
        particles::VisScales vis;
        const bool vis_on = particles::vis_enabled(v, *r);
        if (vis_on) {
            float pixels = 1.f;
            if (particles::vis_uses_pixels(*r) && pixel_vis_)
                pixels = pixel_vis_->fraction(in.uid, particles::vis_point(*r, in), r->p[vpcf::kVisFirst + vpcf::VIS_PROXY_RADIUS]);
            vis = particles::vis_scales(*r, in, pv.eye, pixels);
            if (!(vis.alpha > 0.f)) continue;  // every particle's alpha would be 0: none drawn ([Ours] exact)
        }
        // [Bin] render_screen_velocity_rotate: the roll is the direction of the particle's motion
        // in view space (atan2 of its up and right parts) plus the forward angle.
        const vpcf::Op* rot_op = particles::screen_rotate_op(v, d);
        const float rot_cos = rot_op ? cosf(rot_op->p[1] * 0.017453292f) : 1.f;
        const float rot_sin = rot_op ? sinf(rot_op->p[1] * 0.017453292f) : 0.f;
        // v0.66.2 [Bin] the sprite's own axes: the camera's; for one lying flat (2) the control
        // point's, or the world's without one. (3, along its normal: one system in the game, drawn
        // as 0. [Ours])
        const int orient = r->type == vpcf::RENDER_SPRITES ? static_cast<int>(r->p[2]) : 0;
        float flat[2][3] = {{-1, 0, 0}, {0, 1, 0}};
        if (orient == 2) {
            const particles::ControlPoint world;
            const int want = v.v6() ? static_cast<int>(r->p[vpcf::kOrientCp]) : -1;
            const particles::ControlPoint& cp = want < 0 ? world : in.cp[static_cast<size_t>(want < in.cp_count ? want : in.cp_count - 1)];
            for (int k = 0; k < 3; ++k) {
                flat[0][k] = goo ? cp.axis[1][k] : -cp.axis[0][k];
                flat[1][k] = goo ? cp.axis[0][k] : cp.axis[1][k];
            }
        }
        const bool trail = r->type == vpcf::RENDER_TRAIL;
        const bool rope = r->type == vpcf::RENDER_ROPE;  // v0.62.8

        // Back to front when the system sorts.
        order_.resize(in.p.size());
        for (size_t i = 0; i < in.p.size(); ++i) order_[i] = static_cast<uint32_t>(i);
        if (!rope && (d.flags & vpcf::SYS_SORT) && m.blend == vpcf::BLEND_ALPHA && in.p.size() > 1) {
            std::sort(order_.begin(), order_.end(), [&](uint32_t a, uint32_t b) {
                const float da = dot3(in.p[a].pos, pv.fwd), db = dot3(in.p[b].pos, pv.fwd);
                return da > db;
            });
        }

        // Four corners per particle written in place, drawn as indexed quads (a third less
        // vertex data than separate triangles; same image). [Ours]
        verts_.resize(in.p.size() * 4 * kFloats);
        float* out = verts_.data();
        // v0.62.8 render_rope: a strip through the particles in the order they were made, as wide
        // as their radius each side, turned to face the camera. [Ours] straight between them (the
        // game's curve through points on a line is that line), and the texture read across its
        // middle: at the laser sights' texel_size it repeats every eighth of a unit along the
        // beam, which the game's mip levels average.
        // v1.0.1 The Smoker's tongue is a rope whose texture is seen along it: a Catmull-Rom curve through
        // the particles in "subdivision_count" pieces between two, and the way along it so far divided by
        // (the texture's height x "texel_size") for the texture ([Bin] client.dll 0x103c8490, 0x103c1c82).
        // Its shader ([Bin] cable_ps20b): texture x colour (taken as light, not as a shown colour) x the
        // normal map's height squared: over the part of the rope's width the tongue covers that is 1 in
        // the middle and 0.94 at its sides, here a straight line between them.
        if (rope) {
            std::sort(order_.begin(), order_.end(), [&](uint32_t a, uint32_t b) { return in.p[a].id < in.p[b].id; });
            const bool cable = look && look->look == vpcf::LOOK_CABLE && look->tall;
            const int cuts = cable ? static_cast<int>(fminf(8.f, fmaxf(1.f, r->p[0]))) : 1;
            const float per = cable ? 1.f / (static_cast<float>(look->tall) * (r->p[1] > 0.f ? r->p[1] : 1.f)) : 0.f;
            float along = cable ? in.time * r->p[2] * per : 0.5f;
            if (cable) {
                along -= floorf(along);
                verts_.resize(in.p.size() * static_cast<size_t>(cuts) * 2 * 4 * kFloats);
                out = verts_.data();
            }
            struct Row {
                float edge[2][3], mid[3], color[4], v;
            } prev{}, now{};
            bool have = false;
            const int n = static_cast<int>(order_.size());
            auto at = [&](int i) -> const particles::Particle& { return in.p[order_[static_cast<size_t>(i < 0 ? 0 : i >= n ? n - 1 : i)]]; };
            float last[3] = {0, 0, 0};
            for (int i = 0; i < n; ++i) {
                const particles::Particle &p = at(i), &q = at(i + 1);
                for (int c = 0; c < (i + 1 < n ? cuts : 1); ++c) {
                    const float t = static_cast<float>(c) / static_cast<float>(cuts);
                    float pos[3], dir[3];
                    if (!cable) {
                        for (int k = 0; k < 3; ++k) pos[k] = p.pos[k], dir[k] = q.pos[k] - at(i - 1).pos[k];
                    } else {
                        const float *a0 = at(i - 1).pos, *a1 = p.pos, *a2 = q.pos, *a3 = at(i + 2).pos;
                        for (int k = 0; k < 3; ++k) {
                            const float c1 = a2[k] - a0[k], c2 = 2.f * a0[k] - 5.f * a1[k] + 4.f * a2[k] - a3[k], c3 = 3.f * (a1[k] - a2[k]) + a3[k] - a0[k];
                            pos[k] = a1[k] + 0.5f * t * (c1 + t * (c2 + t * c3));
                            dir[k] = c1 + t * (2.f * c2 + t * 3.f * c3);
                        }
                        if (i || c) {
                            const float d[3] = {pos[0] - last[0], pos[1] - last[1], pos[2] - last[2]};
                            along += sqrtf(dot3(d, d)) * per;
                        }
                        memcpy(last, pos, sizeof last);
                    }
                    const float rel[3] = {pos[0] - pv.eye[0], pos[1] - pv.eye[1], pos[2] - pv.eye[2]};
                    const float side[3] = {dir[1] * rel[2] - dir[2] * rel[1], dir[2] * rel[0] - dir[0] * rel[2], dir[0] * rel[1] - dir[1] * rel[0]};
                    const float sl = sqrtf(dot3(side, side));
                    if (sl < 1e-6f || dot3(rel, pv.fwd) <= 0.1f) {
                        have = false;
                        continue;
                    }
                    const float wide = (p.radius + (q.radius - p.radius) * t) / sl;
                    for (int k = 0; k < 3; ++k) {
                        now.edge[0][k] = pos[k] - side[k] * wide;
                        now.edge[1][k] = pos[k] + side[k] * wide;
                        now.mid[k] = pos[k];
                        const float col = p.color[k] + (q.color[k] - p.color[k]) * t;
                        now.color[k] = cable ? powf(fmaxf(col, 0.f), 1.f / 2.2f) : col;
                    }
                    const float ap = p.alpha * p.alpha2, aq = q.alpha * q.alpha2;
                    now.color[3] = fminf(1.f, fmaxf(0.f, ap + (aq - ap) * t));
                    now.v = along;
                    auto put = [&](const float* x, const Row& w, float u, float f) {
                        memcpy(out, x, 12);
                        out[3] = out[5] = u;
                        out[4] = out[6] = w.v;
                        for (int k = 0; k < 3; ++k) out[7 + k] = w.color[k] * f;
                        out[10] = w.color[3];
                        out[11] = 0.f;
                        out += kFloats;
                    };
                    if (have && !cable) {
                        put(prev.edge[0], prev, 0.f, 1.f), put(prev.edge[1], prev, 1.f, 1.f), put(now.edge[1], now, 1.f, 1.f), put(now.edge[0], now, 0.f, 1.f);
                    } else if (have) {
                        constexpr float kSide = 0.87f;  // at the rope's edge, so that the tongue's own side has 0.94
                        put(prev.edge[0], prev, 0.f, kSide), put(prev.mid, prev, 0.5f, 1.f), put(now.mid, now, 0.5f, 1.f), put(now.edge[0], now, 0.f, kSide);
                        put(prev.mid, prev, 0.5f, 1.f), put(prev.edge[1], prev, 1.f, kSide), put(now.edge[1], now, 1.f, kSide), put(now.mid, now, 0.5f, 1.f);
                    }
                    prev = now;
                    have = true;
                }
            }
            if (stats) stats->particles += static_cast<uint32_t>(order_.size());
            order_.clear();
        }
        for (uint32_t idx : order_) {
            const particles::Particle& p = in.p[idx];
            const float rel[3] = {p.pos[0] - pv.eye[0], p.pos[1] - pv.eye[1], p.pos[2] - pv.eye[2]};
            const float depth = dot3(rel, pv.fwd);
            if (depth <= 0.1f) continue;
            float radius = p.radius, alpha = p.alpha * p.alpha2;
            if (vis_on) {
                // [Bin] 0x103cf6d0's list fill: alpha x the alpha scale held to 0..1, radius x the
                // radius scale, before the material's size rules below (in the game's shader).
                alpha *= vis.alpha;
                alpha = alpha < 0.f ? 0.f : (alpha > 1.f ? 1.f : alpha);
                radius *= vis.radius;
            }
            // [SDK] spritecard: sizes are shares of the distance to the eye. The radius is at
            // least $minsize of it; past $startfadesize the sprite fades out, gone at
            // $endfadesize; then it is held to $maxsize. v0.66.2 [Bin] spritecard_vs20: one lying
            // flat keeps its own size; an upright one fades from its radius to half of it before the
            // eye; both fades darken the colour too. The goo's shader has none of this.
            const float l = sqrtf(dot3(rel, rel));
            float dim = 1.f;
            if (goo) {
                if (orient == 2 && l < radius * 0.5f) continue;
            } else {
                const float own = radius;
                radius = fmaxf(radius, m.minsize * l);
                if (radius > m.startfadesize * l) {
                    if (radius > m.endfadesize * l) continue;
                    dim = 1.f - (radius - m.startfadesize * l) / ((m.endfadesize - m.startfadesize) * l);
                }
                radius = orient == 2 ? own : fminf(radius, m.maxsize * l);
                if (orient == 1 && l < radius) {
                    const float t = l / (radius * 0.5f) - 1.f;
                    if (t <= 0.f) continue;
                    dim *= t * t * (3.f - 2.f * t);
                }
            }
            alpha *= dim;
            if (alpha <= 0.f || radius <= 0.f) continue;
            const float shade = dim < 1.f ? powf(dim, 1.f / 2.2f) : 1.f;
            float uv[4], uv2[4];
            const float blend = particles::frame_uv(v, m, r, p, uv, uv2);
            float c[3][3];  // corner offsets: a = first edge, b = second edge, o = base point
            float corner[4][3];
            if (trail) {
                // [SDK] render_sprite_trail: from the particle back along its velocity, the
                // length its trail time covers (within the min and max), growing in over the fade
                // in time; as wide as the radius, turned to face the camera.
                const float sp = sqrtf(dot3(p.vel, p.vel));
                if (sp < 1e-4f) continue;
                const float dir[3] = {p.vel[0] / sp, p.vel[1] / sp, p.vel[2] / sp};
                float len = sp * p.trail;
                len = fmaxf(r->p[2], fminf(r->p[3], len));
                if (r->p[1] > 0.f) len *= fminf(1.f, p.age / r->p[1]);
                float side[3] = {dir[1] * rel[2] - dir[2] * rel[1], dir[2] * rel[0] - dir[0] * rel[2], dir[0] * rel[1] - dir[1] * rel[0]};
                const float sl = sqrtf(dot3(side, side));
                if (sl < 1e-6f) continue;
                for (int k = 0; k < 3; ++k) side[k] *= radius / sl;
                for (int k = 0; k < 3; ++k) {
                    const float tail = p.pos[k] - dir[k] * len;
                    corner[0][k] = p.pos[k] - side[k];
                    corner[1][k] = p.pos[k] + side[k];
                    corner[2][k] = tail + side[k];
                    corner[3][k] = tail - side[k];
                }
            } else {
                // Camera-facing (or standing, or lying), turned by the particle's roll.
                const float *right = pv.right, *up = pv.up;
                float own_right[3];
                static const float kUp[3] = {0, 0, 1};
                if (orient == 1) {
                    const float n = sqrtf(rel[0] * rel[0] + rel[1] * rel[1]);
                    if (n < 1e-6f) continue;
                    own_right[0] = rel[1] / n;
                    own_right[1] = -rel[0] / n;
                    own_right[2] = 0.f;
                    right = own_right;
                    up = kUp;
                } else if (orient == 2) {
                    right = flat[0];
                    up = flat[1];
                }
                float cs, sn;
                if (rot_op) {
                    // atan2(vy, vx) + the forward angle, as its cosine and sine directly:
                    // the same values without the trigonometry ([Ours] exact rewrite).
                    const float vx = dot3(p.vel, pv.right), vy = dot3(p.vel, pv.up);
                    const float len = sqrtf(vx * vx + vy * vy);
                    const float cx = len > 0.f ? vx / len : 1.f, sy = len > 0.f ? vy / len : 0.f;
                    cs = (cx * rot_cos - sy * rot_sin) * radius;
                    sn = (sy * rot_cos + cx * rot_sin) * radius;
                } else if (p.rot != 0.f) {
                    cs = cosf(p.rot) * radius;
                    sn = (goo && orient == 2 ? -sinf(p.rot) : sinf(p.rot)) * radius;
                } else {
                    cs = radius;
                    sn = 0.f;
                }
                // [SDK] $cropfactor scales the sprite's x and y before it is turned. v0.66.2 seen from
                // behind (Rotation Yaw Flip Random) left and right change places. [Bin] spritecard_vs20;
                // not for one lying flat, nor the goo.
                const float crx = m.crop[0], cry = m.crop[1], side = p.flip && !goo && orient != 2 ? -1.f : 1.f;
                for (int k = 0; k < 3; ++k) {
                    c[0][k] = (cs * side * right[k] + sn * up[k]) * crx;   // the sprite's x
                    c[1][k] = (-sn * side * right[k] + cs * up[k]) * cry;  // the sprite's y
                }
                for (int k = 0; k < 3; ++k) {
                    corner[0][k] = p.pos[k] - c[0][k] + c[1][k];
                    corner[1][k] = p.pos[k] + c[0][k] + c[1][k];
                    corner[2][k] = p.pos[k] + c[0][k] - c[1][k];
                    corner[3][k] = p.pos[k] - c[0][k] - c[1][k];
                }
            }
            // [SDK] $cropfactor: the frame's centred share, the same share as the sprite.
            const float cu = trail ? 1.f : m.crop[0], cv = trail ? 1.f : m.crop[1];
            const float u0 = 0.5f - 0.5f * cu, v0 = 0.5f - 0.5f * cv;
            const float us[4] = {u0, u0 + cu, u0 + cu, u0}, vs[4] = {v0, v0, v0 + cv, v0 + cv};
            const float a1 = fminf(1.f, alpha);
            // v0.66.2 a cut sprite's outline goes where the next frame would.
            float edge_rgb[3] = {0, 0, 0};
            if (cut)
                for (int k = 0; k < 3; ++k) edge_rgb[k] = look->outline_color[k] * (look->outline_own ? p.glow[k] : 1.f) * shade;
            for (int i = 0; i < 4; ++i) {
                out[0] = corner[i][0];
                out[1] = corner[i][1];
                out[2] = corner[i][2];
                out[3] = uv[0] + (uv[2] - uv[0]) * us[i];
                out[4] = uv[1] + (uv[3] - uv[1]) * vs[i];
                out[5] = cut ? edge_rgb[0] : uv2[0] + (uv2[2] - uv2[0]) * us[i];
                out[6] = cut ? edge_rgb[1] : uv2[1] + (uv2[3] - uv2[1]) * vs[i];
                out[7] = p.color[0] * shade;
                out[8] = p.color[1] * shade;
                out[9] = p.color[2] * shade;
                out[10] = a1;
                out[11] = cut ? edge_rgb[2] : blend;
                out += kFloats;
            }
            if (stats) ++stats->particles;
        }
        const size_t quads = static_cast<size_t>(out - verts_.data()) / (4 * kFloats);
        if (quads == 0) continue;
        if (quad_idx_.size() < quads * 6 && quad_idx_.size() < kMaxQuads * 6) {
            const size_t want = quads < kMaxQuads ? quads : kMaxQuads;
            quad_idx_.resize(want * 6);
            for (size_t q = 0; q < want; ++q) {
                const uint16_t b = static_cast<uint16_t>(q * 4);
                uint16_t* ix = &quad_idx_[q * 6];
                ix[0] = b; ix[1] = static_cast<uint16_t>(b + 1); ix[2] = static_cast<uint16_t>(b + 2);
                ix[3] = b; ix[4] = static_cast<uint16_t>(b + 2); ix[5] = static_cast<uint16_t>(b + 3);
            }
        }
        switch (m.blend) {
            case vpcf::BLEND_ADDITIVE: glBlendFunc(GL_SRC_ALPHA, GL_ONE); break;
            case vpcf::BLEND_ADDSELF: glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA); break;
            case vpcf::BLEND_MOD2X:
                if (mod_.id) {
                    glBlendFunc(GL_DST_COLOR, GL_SRC_COLOR);
                    break;
                }
                // fall through
            default: glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA); break;
        }
        const bool mod = m.blend == vpcf::BLEND_MOD2X && mod_.id;
        const Prog& pg = goo ? goo_ : cut ? cut_[m.blend & 1] : mod ? mod_ : progs_[hp][m.blendframes ? 1 : 0][m.blend <= vpcf::BLEND_ADDSELF ? m.blend : 0];
        if (const int k = goo ? 2 : cut ? static_cast<int>(m.blend) : mod ? 3 : -1; k >= 0 && !special[k]) {
            special[k] = true;
            set_up(pg);
        }
        glUseProgram(pg.id);
        if (goo) {
            glUniform4f(pg.params, look->refract, -look->refract * pv.scene_top, pv.scene_top, 0.f);
            glUniform1i(pg.scene, 1);
            glUniform1i(pg.noise, 2);
            glActiveTexture(GL_TEXTURE2);
            glBindTexture(GL_TEXTURE_2D, noise_[d.material]);
            glActiveTexture(GL_TEXTURE1);
            glBindTexture(GL_TEXTURE_2D, pv.scene);
            glActiveTexture(GL_TEXTURE0);
        } else if (cut) {
            const float* e = look->outline_at;
            auto over = [](float x) { return x > 1e-6f ? 1.f / x : 1e6f; };
            glUniform4f(pg.params, powf(m.overbright, 1.f / 2.2f) * g_scene, look->outline_color[3], look->outline ? 1.f : 0.f, 0.f);
            glUniform4f(pg.edge, e[0], over(e[1] - e[0]), over(e[3] - e[2]), e[3]);
        } else if (mod) {
            glUniform4f(pg.params, m.overbright, 0.f, 0.f, 0.f);
        } else {
            // v0.66.0 [SDK] spritecard takes the scene's tonemap scale.
            float light[4];
            light_of(m, light);
            glUniform4f(pg.params, light[0] * g_scene, light[1], light[2], 0.f);
        }
        glBindTexture(GL_TEXTURE_2D, tex_[d.material]);
        const GLsizei stride = kFloats * sizeof(float);
        // 16-bit indices reach kMaxQuads quads; more go in further draws, in order.
        for (size_t first = 0; first < quads; first += kMaxQuads) {
            const size_t n = quads - first < kMaxQuads ? quads - first : kMaxQuads;
            const float* base = verts_.data() + first * 4 * kFloats;
            glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, base);
            glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, stride, base + 3);
            glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride, base + 5);
            glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, stride, base + 7);
            glVertexAttribPointer(4, 1, GL_FLOAT, GL_FALSE, stride, base + 11);
            glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(n * 6), GL_UNSIGNED_SHORT, quad_idx_.data());
            if (stats) ++stats->draws;
        }
        }  // each renderer
    }

    if (special[2])
        for (int t = 2; t >= 0; --t) {
            glActiveTexture(static_cast<GLenum>(GL_TEXTURE0 + t));
            glBindTexture(GL_TEXTURE_2D, 0);
        }
    for (int i = 0; i < 5; ++i) glDisableVertexAttribArray(static_cast<GLuint>(i));
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glBindTexture(GL_TEXTURE_2D, 0);
    glUseProgram(0);
}

}  // namespace render
