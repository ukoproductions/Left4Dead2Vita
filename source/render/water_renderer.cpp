// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// See water_renderer.h.
#include "water_renderer.h"
#include "shader_cache.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <vitaGL.h>

#include "../platform/log.h"
#include "flashlight.h"
#include "fog_math.h"
#include "texture_cache.h"

namespace render {

namespace {

using V = vwtrfmt::Vertex;

const char* kVs =
    "void main(\n"
    "    float3 aPosition,\n    float2 aTexCoord,\n"
    "    uniform float4x4 uMVP,\n    uniform float3 uEye,\n    uniform float4 uFog[3],\n    uniform float4 uDepth,\n    uniform float4 uScroll,\n"
    "    float4 out gl_Position : POSITION,\n    float4 out vTex : TEXCOORD0,\n    float3 out vWorld : TEXCOORD1,\n"
    "    float4 out vEye : TEXCOORD2,\n    float3 out vMisc : TEXCOORD3,\n    float4 out vMore : TEXCOORD4)\n"
    "{\n"
    "    gl_Position = mul(float4(aPosition, 1.0), uMVP);\n"
    "    vTex = float4(aTexCoord + uScroll.xy, aTexCoord);\n"
    "    vWorld = aPosition;\n"
    "    vEye = float4(uEye - aPosition, gl_Position.w);\n"
    "    float f = min(saturate((length(float2(dot(gl_Position, uFog[1]), dot(gl_Position, uFog[2]))) - uFog[0].x) * uFog[0].y), uFog[0].z);\n"
    "    vMisc = float3((aPosition.xy - uDepth.xy) * uDepth.zw, f * f);\n"
    // [SDK] Water_vs20's two more normal lookups for $scroll1 and $scroll2 (uScroll.zw: the time,
    // 1 when they are used).
    "    vMore = float4(0.1 * (aTexCoord.x + aTexCoord.y) + 0.01 * uScroll.z, 0.1 * (aTexCoord.y - aTexCoord.x) + 0.01 * uScroll.z,\n"
    "                   0.45 * aTexCoord.y - 0.025 * uScroll.z, 0.45 * aTexCoord.x + 0.025 * uScroll.z);\n"
    "}\n";

// a: how far the view goes through water, 0..1 of $fogend - $fogstart: the depth map's depth, along
// the slanted view (depth / the eye's height above the water x the view depth of the surface).
#define WT_DEPTH                                                                                    \
    "    float4 mp = tex2D(uMap, vMisc.xy);\n    float dw = mp.a * uWater.x;\n"                      \
    "    float a = saturate(dw * uWater.y * vEye.w);\n"                                             \
    "    float3 k = (1.0 - a) * lerp(float3(1.0, 1.0, 1.0), uRefractTint, saturate(3.5 * a));\n"   \
    "    k = sqrt(k);\n"

const char* kFsMul =
    "float4 main(float4 vEye : TEXCOORD2, float3 vMisc : TEXCOORD3, uniform sampler2D uMap,\n"
    "            uniform float4 uWater, uniform float3 uRefractTint) : COLOR\n"
    "{\n" WT_DEPTH
    "    return float4(k, 1.0);\n"
    "}\n";

#define WT_IN                                                                                                              \
    "float4 main(float4 vTex : TEXCOORD0, float3 vWorld : TEXCOORD1, float4 vEye : TEXCOORD2, float3 vMisc : TEXCOORD3,\n" \
    "            float4 vMore : TEXCOORD4,\n"                                                                              \
    "            uniform sampler2D uMap, uniform sampler2D uNormal, uniform sampler2D uFlow, uniform sampler2D uNoise,\n"  \
    "            uniform samplerCUBE uSky, uniform float uLit,\n"                                                          \
    "            uniform float4 uWater, uniform float3 uRefractTint, uniform float3 uReflectTint, uniform float3 uWaterFog,\n" \
    "            uniform float3 uFogColor, uniform float4 uFlowA, uniform float4 uFlowB, uniform float4 uTime,\n"          \
    "            uniform float3 uW2V0, uniform float3 uW2V1, uniform float3 uRefX, uniform float3 uRefY) : COLOR\n"          \
    "{\n" WT_DEPTH

const char* kNormalFlow =
    "    float2 w = vWorld.xy * float2(1.0, -1.0);\n"
    "    float noise = tex2D(uNoise, w * uFlowB.z).g;\n"
    "    float2 flow = tex2D(uFlow, vTex.zw * uFlowA.x).rg * 2.0 - 1.0;\n"
    "    float t = uTime.x + noise;\n"
    "    float pa = t * uFlowB.x + 0.5;\n    float pb = t * uFlowB.x;\n"
    "    float fa = frac(pa);\n    float fb = frac(pb);\n"
    "    float2 go = flow * uFlowB.y;\n"
    "    float2 na = tex2D(uNormal, w * uFlowA.y + (pa - fa) * 0.311 + 0.5 + fa * go).xy;\n"
    "    float2 nb = tex2D(uNormal, w * uFlowA.y + (pb - fb) * 0.311 + fb * go).xy;\n"
    "    float2 xy = (lerp(nb, na, abs(2.0 * fb - 1.0)) * 2.0 - 1.0) * ((dot(flow, flow) + 0.1) * uFlowA.z);\n"
    "    float3 n = float3(xy, sqrt(saturate(1.0 - dot(xy, xy))));\n";
const char* kNormalStill =
    "    float3 n = tex2D(uNormal, vTex.xy).xyz;\n"
    "    n = lerp(n, (n + tex2D(uNormal, vMore.xy).xyz + tex2D(uNormal, vMore.zw).xyz) * 0.33, uTime.y) * 2.0 - 1.0;\n";

const char* kAdd =
    "    float ndv = saturate(dot(normalize(vEye.xyz), n));\n"
    "    float fr = 1.0 - ndv;\n    fr = fr * fr;\n    fr = fr * fr * saturate((a - 0.05) * 20.0);\n"
    "    float2 vn = float2(dot(uW2V0, n), dot(uW2V1, n)) * a;\n"
    "    float3 r = float3(-vEye.xy, vEye.z) / vEye.w + uRefX * vn.x + uRefY * vn.y;\n"
    "    float3 s = texCUBE(uSky, r).rgb;\n    s = s * s * uReflectTint * saturate(2.0 * a);\n"
    "    float3 l = lerp(float3(1.0, 1.0, 1.0), mp.rgb * 2.0, uLit);\n"
    "    float3 c = sqrt(fr * s + a * uWaterFog * (l * l));\n"
    "    float g = vMisc.z;\n"
    "    return float4(c * (1.0 - g) + uFogColor * (g * (1.0 - k)), 1.0);\n"
    "}\n";

void linear(const float g[3], float out[3]) {
    for (int k = 0; k < 3; ++k) out[k] = g[k] * g[k];  // the shader's gamma 2
}

}  // namespace

bool WaterRenderer::link(Prog& p, const char* fs_src, const char* what) {
    static GLuint vs = 0;
    if (!vs) vs = compile_shader(GL_CG_VERTEX_SHADER_EXT, kVs, "vertex");
    const GLuint fs = compile_shader(GL_CG_FRAGMENT_SHADER_EXT, fs_src, what);
    if (!vs || !fs) return false;
    p.id = glCreateProgram();
    glAttachShader(p.id, vs);
    glAttachShader(p.id, fs);
    glBindAttribLocation(p.id, 0, "aPosition");
    glBindAttribLocation(p.id, 1, "aTexCoord");
    glLinkProgram(p.id);
    GLint ok = 0;
    glGetProgramiv(p.id, GL_LINK_STATUS, &ok);
    if (!ok) {
        LOGI("water %s program did not link", what);
        glDeleteProgram(p.id);
        p = Prog();
        return false;
    }
    auto at = [&](const char* n) { return glGetUniformLocation(p.id, n); };
    p.mvp = at("uMVP");
    p.eye = at("uEye");
    p.fog = at("uFog");
    p.fog_color = at("uFogColor");
    p.depth = at("uDepth");
    p.scroll = at("uScroll");
    p.water = at("uWater");
    p.time = at("uTime");
    p.flow_a = at("uFlowA");
    p.flow_b = at("uFlowB");
    p.w2v0 = at("uW2V0");
    p.w2v1 = at("uW2V1");
    p.ref_x = at("uRefX");
    p.ref_y = at("uRefY");
    p.reflect = at("uReflectTint");
    p.refract = at("uRefractTint");
    p.wfog = at("uWaterFog");
    glUseProgram(p.id);
    p.lit = at("uLit");
    static const char* const kTex[5] = {"uMap", "uNormal", "uFlow", "uNoise", "uSky"};
    for (int k = 0; k < 5; ++k) {
        p.tex[k] = at(kTex[k]);
        if (p.tex[k] != -1) glUniform1i(p.tex[k], k);
    }
    return true;
}

bool WaterRenderer::init() {
    static char flow[8192], still[8192];
    snprintf(flow, sizeof flow, "%s%s%s", WT_IN, kNormalFlow, kAdd);
    snprintf(still, sizeof still, "%s%s%s", WT_IN, kNormalStill, kAdd);
    ok_ = link(mul_, kFsMul, "tint") && link(flow_, flow, "flow") && link(still_, still, "still");
    LOGI("water programs: %s", ok_ ? "ready" : "unavailable (flat colours)");
    return ok_;
}

void WaterRenderer::unload() {
    if (vbo_) glDeleteBuffers(1, &vbo_);
    vbo_ = 0;
    if (cube_) glDeleteTextures(1, &cube_);
    cube_ = 0;
    for (std::vector<unsigned>* v : {&normal_, &flow_tex_, &noise_}) {
        for (unsigned t : *v)
            if (t) release_vtex(t);
        v->clear();
    }
    for (unsigned t : depth_)
        if (t) glDeleteTextures(1, &t);
    depth_.clear();
    bodies_.clear();
    ranges_.clear();
    hidden_.clear();
}

bool WaterRenderer::load(const char* data_dir, const char* map, uint32_t materials) {
    unload();
    if (!ok_) return false;
    char path[256];
    snprintf(path, sizeof path, "%s/maps/%s.vwtr", data_dir, map);
    plat::FileData f;
    if (!plat::read_file(path, &f)) {
        LOGI("water: no maps/%s.vwtr: none, or not converted yet (mapconv --surf-only)", map);
        return false;
    }
    vwtrfmt::View wv;
    if (!vwtrfmt::parse(static_cast<const uint8_t*>(f.data), f.size, &wv)) {
        LOGI("water: maps/%s.vwtr is not readable", map);
        f.release();
        return false;
    }
    const uint32_t nb = wv.h->body_count;
    bodies_.assign(wv.bodies, wv.bodies + nb);
    // Every texture is owned here: none of them can be put away while the water uses it.
    uint32_t bytes = 0;
    auto tex = [&](uint32_t name) -> unsigned {
        const char* n = wv.str(name);
        if (!n[0]) return 0;
        bool shared = false;
        uint32_t b = 0;
        const unsigned t = acquire_vtex(data_dir, n, TexFilter::Bilinear, &b, &shared);
        if (!shared) bytes += b;
        if (!t) LOGI("water: texture %s missing", n);
        return t;
    };
    normal_.resize(nb);
    flow_tex_.resize(nb);
    noise_.resize(nb);
    depth_.assign(nb, 0);
    hidden_.assign(materials, 0);
    for (uint32_t i = 0; i < nb; ++i) {
        const vwtrfmt::Body& b = bodies_[i];
        if (b.material < hidden_.size()) hidden_[b.material] = b.flags & vwtrfmt::WATER_BENEATH ? 2 : 1;
        if (b.flags & vwtrfmt::WATER_BENEATH) continue;  // not drawn
        normal_[i] = tex(b.normal);
        flow_tex_[i] = tex(b.flow);
        noise_[i] = tex(b.noise);
        for (unsigned t : {normal_[i], flow_tex_[i], noise_[i]})
            if (t) {
                glBindTexture(GL_TEXTURE_2D, t);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
            }
        glGenTextures(1, &depth_[i]);
        glBindTexture(GL_TEXTURE_2D, depth_[i]);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, static_cast<GLsizei>(b.map_w), static_cast<GLsizei>(b.map_h), 0, GL_RGBA, GL_UNSIGNED_BYTE,
                     wv.map(b));
        bytes += b.map_w * b.map_h * 4;
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    if (const uint32_t n = wv.h->sky_size) {
        glGenTextures(1, &cube_);
        glBindTexture(GL_TEXTURE_CUBE_MAP, cube_);
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        for (int k = 0; k < 6; ++k)
            glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + static_cast<GLenum>(k), 0, GL_RGB, static_cast<GLsizei>(n), static_cast<GLsizei>(n), 0,
                         GL_RGB, GL_UNSIGNED_BYTE, wv.sky_face(k));
        glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
        bytes += n * n * 18;
    }
    ranges_.clear();
    for (uint32_t i = 0; i < wv.h->range_count; ++i) {
        const vwtrfmt::Range& r = wv.ranges[i];
        if (bodies_[r.body].flags & vwtrfmt::WATER_BENEATH) continue;
        Range o;
        o.body = r.body;
        o.first = r.first;
        o.count = r.count;
        memcpy(o.mn, r.mn, sizeof o.mn);
        memcpy(o.mx, r.mx, sizeof o.mx);
        ranges_.push_back(o);
    }
    const uint32_t nv = wv.h->vertex_count;
    if (nv) {
        glGenBuffers(1, &vbo_);
        glBindBuffer(GL_ARRAY_BUFFER, vbo_);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(nv * sizeof(V)), wv.vertices, GL_STATIC_DRAW);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
    }
    f.release();
    LOGI("water: %u surfaces, %u triangles in %u draws, %u KB", nb, nv / 3, static_cast<unsigned>(ranges_.size()),
         static_cast<unsigned>((bytes + nv * sizeof(V)) / 1024));
    return !ranges_.empty();
}

void WaterRenderer::draw(const rmath::Mat4& vp, const float eye[3], const float fog[3], const float fog_color[3], const TextureCache& tex,
                         double now) {
    draws_ = 0;
    if (ranges_.empty() || !vbo_) return;
    const rmath::Frustum fr = rmath::frustum_from(vp);
    // The view's right and up and its half angles' tangents, out of the matrix: clip x is
    // dot(right, p - eye) / tan x, clip y dot(up, p - eye) / tan y.
    float right[3], up[3], ix = 0, iy = 0;
    for (int k = 0; k < 3; ++k) ix += vp.at(0, k) * vp.at(0, k), iy += vp.at(1, k) * vp.at(1, k);
    ix = sqrtf(ix);
    iy = sqrtf(iy);
    if (ix <= 0.f || iy <= 0.f) return;
    for (int k = 0; k < 3; ++k) right[k] = vp.at(0, k) / ix, up[k] = vp.at(1, k) / iy;
    float fog_u[12];
    rmath::fog_uniforms(vp, fog, fog_u);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_FALSE);
    glEnable(GL_BLEND);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    for (int a = 0; a < 2; ++a) glEnableVertexAttribArray(static_cast<GLuint>(a));
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(V), reinterpret_cast<void*>(offsetof(V, pos)));
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(V), reinterpret_cast<void*>(offsetof(V, uv)));
    // First the tint over what is behind (dst x k), then the surface (added), which also sets the
    // depth, so what comes later is hidden behind it.
    for (int pass = 0; pass < 2; ++pass) {
        if (pass == 0) glBlendFunc(GL_ZERO, GL_SRC_COLOR);
        else glBlendFunc(GL_ONE, GL_ONE);
        glDepthMask(pass == 1 ? GL_TRUE : GL_FALSE);
        for (const Range& r : ranges_) {
            const vwtrfmt::Body& b = bodies_[r.body];
            if (rmath::aabb_outside(fr, r.mn, r.mx) || eye[2] <= b.surface_z) continue;
            const bool flows = (b.flags & vwtrfmt::WATER_FLOW) && flow_tex_[r.body] && noise_[r.body];
            const Prog& p = pass == 0 ? mul_ : flows ? flow_ : still_;
            glUseProgram(p.id);
            glUniformMatrix4fv(p.mvp, 1, GL_FALSE, vp.m);
            glUniform3f(p.eye, eye[0], eye[1], eye[2]);
            glUniform4fv(p.fog, 3, fog_u);
            glUniform4f(p.depth, b.depth_min[0], b.depth_min[1], b.depth_scale[0], b.depth_scale[1]);
            const bool more = !flows && (b.bump_scroll[0] != 0.f || b.bump_scroll[1] != 0.f);  // [Data] $scroll1 goes with TextureScroll
            const float tm = static_cast<float>(fmod(now, 1000.0));
            glUniform4f(p.scroll, static_cast<float>(fmod(now * b.bump_scroll[0], 1.0)), static_cast<float>(fmod(now * b.bump_scroll[1], 1.0)), tm, 0.f);
            const float range = b.fog_end - b.fog_start;
            glUniform4f(p.water, b.depth_max, range > 0.f ? 1.f / (range * (eye[2] - b.surface_z)) : 0.f, 0.f, 0.f);
            float tint[3];
            linear(b.refract_tint, tint);
            glUniform3f(p.refract, tint[0], tint[1], tint[2]);
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, depth_[r.body]);
            if (pass == 1) {
                float rt[3], wf[3];
                linear(b.reflect_tint, rt);
                linear(b.fog_color, wf);
                for (int k = 0; k < 3; ++k) {  // v0.66.4 as bright as the rest of the scene is shown
                    rt[k] *= g_scene * g_scene;
                    wf[k] *= g_scene * g_scene;
                }
                glUniform3f(p.reflect, rt[0], rt[1], rt[2]);
                glUniform3f(p.wfog, wf[0], wf[1], wf[2]);
                glUniform3f(p.fog_color, fog_color[0], fog_color[1], fog_color[2]);
                if (p.flow_a != -1) glUniform4f(p.flow_a, b.flow_uv_scale, b.normal_uv_scale, b.bump_strength, b.time_scale);
                const float half = 2.f * b.interval;
                if (p.flow_b != -1) glUniform4f(p.flow_b, half > 0.f ? 1.f / half : 0.f, b.scroll_dist, b.noise_scale, 0.f);
                // The phases repeat every 1000 periods (0.311 of a tile a period), so the time
                // wraps there.
                const float period = static_cast<float>(1000.0 * half / (b.time_scale > 0.f ? b.time_scale : 1.f));
                const float t = period > 0.f ? static_cast<float>(fmod(now, period)) * b.time_scale : 0.f;
                if (p.time != -1) glUniform4f(p.time, t, more ? 1.f : 0.f, 0.f, 0.f);
                glUniform3f(p.w2v0, right[0], right[1], right[2]);
                glUniform3f(p.w2v1, up[0], up[1], up[2]);
                const float kx = 2.f / ix * b.reflect_amount, ky = 2.f / iy * b.reflect_amount;
                glUniform3f(p.ref_x, right[0] * kx, right[1] * kx, right[2] * kx);
                glUniform3f(p.ref_y, up[0] * ky, up[1] * ky, -up[2] * ky);  // the mirrored camera's up
                if (p.lit != -1) glUniform1f(p.lit, b.flags & vwtrfmt::WATER_LIGHTMAP_FOG ? 1.f : 0.f);
                const unsigned tx[4] = {0, normal_[r.body], flow_tex_[r.body], noise_[r.body]};
                for (int u = 1; u < 4; ++u)
                    if (p.tex[u] != -1) {
                        glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(u));
                        glBindTexture(GL_TEXTURE_2D, tx[u] ? tx[u] : tex.white());
                    }
                glActiveTexture(GL_TEXTURE4);
                glBindTexture(GL_TEXTURE_CUBE_MAP, cube_);
            }
            glDrawArrays(GL_TRIANGLES, static_cast<GLint>(r.first), static_cast<GLsizei>(r.count));
            ++draws_;
        }
    }
    glActiveTexture(GL_TEXTURE4);
    glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
    for (int u = 3; u >= 0; --u) {
        glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(u));
        glBindTexture(GL_TEXTURE_2D, 0);
    }
    for (int a = 0; a < 2; ++a) glDisableVertexAttribArray(static_cast<GLuint>(a));
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
    glUseProgram(0);
}

}  // namespace render
