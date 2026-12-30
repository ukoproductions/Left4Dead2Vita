// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "fill_test.h"

#include <psp2/power.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vitaGL.h>

#include "texture_cache.h"
#include "../platform/log.h"
#include "../platform/timer.h"

namespace render {

namespace {

// Vertex layout as the particle renderer's was until 1.0.5: position, uv of this frame, uv of the next,
// colour (rgb, alpha), frame blend. (What it draws with since: particle_renderer.cpp.)
constexpr int kFloats = 3 + 2 + 2 + 4 + 1;
constexpr int kLayers = 8;    // full-screen quads per frame: about the smoke's overdraw [Est]
constexpr int kWarmup = 2;    // rounds not counted (first use of a program patches it)
constexpr int kRounds = 15;   // rounds counted; the median is logged

// Vertex programs. All take the particle renderer's attributes and uniforms; they differ in
// what they pass on.
//
// The particle programs as they were until 0.55.5.
const char* kVsParticle =
    "void main(float3 aPosition, float2 aTexCoord, float2 aTexCoord2, float4 aColor, float aBlend,\n"
    "    uniform float4x4 uVP,\n"
    "    float4 out gl_Position : POSITION, float4 out vColor : COLOR, float2 out vTex : TEXCOORD0,\n"
    "    float2 out vTex2 : TEXCOORD1, float2 out vMisc : TEXCOORD2)\n"
    "{\n"
    "    gl_Position = mul(float4(aPosition, 1.0), uVP);\n"
    "    vMisc = float2(aBlend, 0.0);\n"
    "    vColor = aColor;\n"
    "    vTex = aTexCoord;\n"
    "    vTex2 = aTexCoord2;\n"
    "}\n";
#define FT_PARTICLE(READ)                                                                                 \
    "float4 main(float4 vColor : COLOR, float2 vTex : TEXCOORD0, float2 vTex2 : TEXCOORD1, float2 vMisc : TEXCOORD2,\n" \
    "    uniform sampler2D uTex, uniform float4 uParams) : COLOR\n"                                    \
    "{\n"                                                                                               \
    "    float4 t = tex2D(uTex, vTex);\n" READ                                                          \
    "    float4 c = t * vColor;\n"                                                                     \
    "    return float4(c.rgb * uParams.x, c.a);\n}\n"
const char* kFsParticle[2] = {FT_PARTICLE(""), FT_PARTICLE("    t = lerp(t, tex2D(uTex, vTex2), vMisc.x);\n")};
#undef FT_PARTICLE
// "no 2nd uv": as the particle program, without the next frame's coordinate.
const char* kVsNoUv2 =
    "void main(float3 aPosition, float2 aTexCoord, float2 aTexCoord2, float4 aColor, float aBlend,\n"
    "    uniform float4x4 uVP, uniform float3 uFog,\n"
    "    float4 out gl_Position : POSITION, float4 out vColor : COLOR, float2 out vTex : TEXCOORD0,\n"
    "    float2 out vMisc : TEXCOORD2)\n"
    "{\n"
    "    gl_Position = mul(float4(aPosition, 1.0), uVP);\n"
    "    vMisc = float2(aBlend, saturate((gl_Position.w - uFog.x) * uFog.y) * uFog.z);\n"
    "    vColor = aColor;\n"
    "    vTex = aTexCoord;\n"
    "}\n";
// "half inputs": as "no 2nd uv", with the colour and the fog amount passed at half precision
// (the texture coordinate stays float: a 512-texel sheet needs it).
const char* kVsHalf =
    "void main(float3 aPosition, float2 aTexCoord, float2 aTexCoord2, float4 aColor, float aBlend,\n"
    "    uniform float4x4 uVP, uniform float3 uFog,\n"
    "    float4 out gl_Position : POSITION, half4 out vColor : COLOR, float2 out vTex : TEXCOORD0,\n"
    "    half2 out vMisc : TEXCOORD2)\n"
    "{\n"
    "    gl_Position = mul(float4(aPosition, 1.0), uVP);\n"
    "    vMisc = half2(aBlend, saturate((gl_Position.w - uFog.x) * uFog.y) * uFog.z);\n"
    "    vColor = half4(aColor);\n"
    "    vTex = aTexCoord;\n"
    "}\n";

#define FT_SIG_F                                                                                          \
    "float4 main(float4 vColor : COLOR, float2 vTex : TEXCOORD0, float2 vMisc : TEXCOORD2,\n"          \
    "    uniform sampler2D uTex, uniform float4 uParams, uniform float3 uFogColor) : COLOR\n"           \
    "{\n"
#define FT_SIG_H                                                                                          \
    "half4 main(half4 vColor : COLOR, float2 vTex : TEXCOORD0, half2 vMisc : TEXCOORD2,\n"             \
    "    uniform sampler2D uTex, uniform float4 uParams, uniform float3 uFogColor) : COLOR\n"           \
    "{\n"

// Fragment programs.
// 1 read, float: the particle one-frame alpha program without its unused next-frame input
// (for the vertex programs that don't pass it).
const char* kFsOne = FT_SIG_F
    "    float4 t = tex2D(uTex, vTex);\n"
    "    float4 c = t * vColor;\n"
    "    float3 rgb = c.rgb * uParams.x;\n"
    "    return float4(lerp(rgb, uFogColor, vMisc.y), c.a);\n}\n";
// The same arithmetic at half precision; float inputs and output.
const char* kFsHalfMaths = FT_SIG_F
    "    half4 t = tex2D(uTex, vTex);\n"
    "    half4 c = t * half4(vColor);\n"
    "    half3 rgb = c.rgb * half(uParams.x);\n"
    "    return float4(lerp(rgb, half3(uFogColor), half(vMisc.y)), c.a);\n}\n";
// Half inputs, half arithmetic, half output.
const char* kFsHalfAll = FT_SIG_H
    "    half4 t = tex2D(uTex, vTex);\n"
    "    half4 c = t * vColor;\n"
    "    half3 rgb = c.rgb * half(uParams.x);\n"
    "    return half4(lerp(rgb, half3(uFogColor), vMisc.y), c.a);\n}\n";
// Fixed-point arithmetic (range about -2 to 2: an overbright factor above 2 would clip).
const char* kFsFixed = FT_SIG_H
    "    fixed4 t = tex2D(uTex, vTex);\n"
    "    fixed4 c = t * fixed4(vColor);\n"
    "    fixed3 rgb = c.rgb * fixed(uParams.x);\n"
    "    return half4(lerp(rgb, fixed3(uFogColor), fixed(vMisc.y)), c.a);\n}\n";
// 1 read, float, no fog: what the fog blend costs.
const char* kFsNoFog = FT_SIG_F
    "    float4 t = tex2D(uTex, vTex);\n"
    "    float4 c = t * vColor;\n"
    "    return float4(c.rgb * uParams.x, c.a);\n}\n";
// Texture x colour only.
const char* kFsTexCol = FT_SIG_F "    return tex2D(uTex, vTex) * vColor;\n}\n";
// Texture only.
const char* kFsTex = FT_SIG_F "    return tex2D(uTex, vTex);\n}\n";
// A constant: no texture, no inputs used. What's left is the blend and the output.
const char* kFsConst = FT_SIG_F "    return float4(0.6, 0.6, 0.6, 0.35);\n}\n";
const char* kFsConstHalf = FT_SIG_H "    return half4(0.6, 0.6, 0.6, 0.35);\n}\n";
#undef FT_SIG_F
#undef FT_SIG_H

enum { VS_PARTICLE, VS_NO_UV2, VS_HALF };

struct Variant {
    const char* name;
    int vs;
    const char* fs;  // nullptr: a particle alpha program (kFsParticle)
    bool blendframes;  // which particle program, when fs is nullptr
    int layers;
};

const Variant kVariants[] = {
    {"clear only", VS_PARTICLE, nullptr, true, 0},
    {"particle, $blendframes (2 reads)", VS_PARTICLE, nullptr, true, kLayers},
    {"particle, $blendframes, 4 layers", VS_PARTICLE, nullptr, true, kLayers / 2},
    {"particle, no $blendframes (1 read)", VS_PARTICLE, nullptr, false, kLayers},
    {"1 read, float, no 2nd uv input", VS_NO_UV2, kFsOne, false, kLayers},
    {"1 read, half maths", VS_NO_UV2, kFsHalfMaths, false, kLayers},
    {"1 read, half inputs+maths+output", VS_HALF, kFsHalfAll, false, kLayers},
    {"1 read, fixed maths, half in/out", VS_HALF, kFsFixed, false, kLayers},
    {"1 read, float, no fog", VS_NO_UV2, kFsNoFog, false, kLayers},
    {"texture x colour, float", VS_NO_UV2, kFsTexCol, false, kLayers},
    {"texture only", VS_NO_UV2, kFsTex, false, kLayers},
    {"constant colour, float out", VS_NO_UV2, kFsConst, false, kLayers},
    {"constant colour, half out", VS_NO_UV2, kFsConstHalf, false, kLayers},
};
constexpr int kVariantCount = sizeof kVariants / sizeof kVariants[0];

GLuint compile(GLenum type, const char* src, const char* what) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char msg[512] = {};
        glGetShaderInfoLog(s, sizeof msg, nullptr, msg);
        LOGI("fill test: %s did not compile: %s", what, msg);
        glDeleteShader(s);
        return 0;
    }
    return s;
}

float median(float* v, int n) {
    for (int i = 1; i < n; ++i)
        for (int j = i; j > 0 && v[j - 1] > v[j]; --j) {
            const float x = v[j];
            v[j] = v[j - 1];
            v[j - 1] = x;
        }
    return (n & 1) ? v[n / 2] : 0.5f * (v[n / 2 - 1] + v[n / 2]);
}

}  // namespace

void run_fill_test(const char* data_dir, int screen_w, int screen_h) {
    const unsigned vram0 = static_cast<unsigned>(vglMemFree(VGL_MEM_VRAM) / 1024), ram0 = static_cast<unsigned>(vglMemFree(VGL_MEM_RAM) / 1024);
    LOGI("fill test: starting (%d variants x %d rounds, %d warm-up); free VRAM %u KB, RAM %u KB", kVariantCount, kRounds, kWarmup, vram0, ram0);
    // 0.55.9: every frame is followed by a swap, with vsync off while the test runs. Without a
    // swap (0.55.4) every scene after the first allocated 8 MB: vitaGL reserves its
    // immediate-mode pool from the circular pool at each scene start, and only a swap resets the
    // frame's slice [vitaGL source, gxm.c scene_reset, vgl.c vgl_reserve_data_pool]. 0.55.4's run
    // left 444 KB of 57 MB RAM free afterwards; 0.55.8's draw test did the same to VRAM too, and
    // textures loaded after it failed. With vsync off a swap doesn't wait for a vblank (0.55.3's
    // fault), but the next frame's GPU work can still wait for its display buffer: the timing
    // must be checked again against 0.55.4's clear-only 1.12 ms before new figures are trusted.
    // The frames are shown as they're drawn (flickering between variants for a few seconds).
    vglWaitVblankStart(GL_FALSE);

    // The texture the c1m1 smoke draws with, as the particle renderer loads it.
    static const char* kTexName = "particle/smoke1/smoke1";
    uint32_t tw = 0, th = 0;
    GLuint tex = acquire_vtex(data_dir, kTexName, TexFilter::Bilinear, nullptr, nullptr, &tw, &th, nullptr, true);
    GLuint own_tex = 0;
    if (!tex) {
        // Not converted: a generated 256x256 RGBA8 texture with mipmaps instead.
        uint8_t* px = static_cast<uint8_t*>(malloc(256 * 256 * 4));
        if (!px) {
            LOGI("fill test: %s not found and no memory for a generated texture; not run", kTexName);
            return;
        }
        for (int y = 0; y < 256; ++y)
            for (int x = 0; x < 256; ++x) {
                uint8_t* p = px + (y * 256 + x) * 4;
                p[0] = static_cast<uint8_t>(x);
                p[1] = static_cast<uint8_t>(y);
                p[2] = static_cast<uint8_t>(x ^ y);
                p[3] = static_cast<uint8_t>((x + y) / 2);
            }
        glGenTextures(1, &own_tex);
        glBindTexture(GL_TEXTURE_2D, own_tex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 256, 256, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
        free(px);
        glGenerateMipmap(GL_TEXTURE_2D);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        tex = own_tex;
        tw = th = 256;
        LOGI("fill test: %s not found; using a generated 256x256 RGBA8 texture", kTexName);
    }

    // Programs.
    const char* vs_src[3] = {kVsParticle, kVsNoUv2, kVsHalf};
    GLuint vs[3] = {};
    for (int i = 0; i < 3; ++i) {
        char what[48];
        snprintf(what, sizeof what, "vertex program %d", i);
        vs[i] = compile(GL_CG_VERTEX_SHADER_EXT, vs_src[i], what);
    }
    GLuint prog[kVariantCount] = {};
    GLuint fs[kVariantCount] = {};
    for (int v = 0; v < kVariantCount; ++v) {
        const Variant& var = kVariants[v];
        if (var.layers == 0 || !vs[var.vs]) continue;
        fs[v] = compile(GL_CG_FRAGMENT_SHADER_EXT, var.fs ? var.fs : kFsParticle[var.blendframes ? 1 : 0], var.name);
        if (!fs[v]) continue;
        GLuint p = glCreateProgram();
        glAttachShader(p, vs[var.vs]);
        glAttachShader(p, fs[v]);
        glBindAttribLocation(p, 0, "aPosition");
        glBindAttribLocation(p, 1, "aTexCoord");
        glBindAttribLocation(p, 2, "aTexCoord2");
        glBindAttribLocation(p, 3, "aColor");
        glBindAttribLocation(p, 4, "aBlend");
        glLinkProgram(p);
        GLint ok = 0;
        glGetProgramiv(p, GL_LINK_STATUS, &ok);
        if (!ok) {
            LOGI("fill test: %s did not link", var.name);
            glDeleteProgram(p);
            continue;
        }
        glUseProgram(p);
        // Identity view-projection: the quads are given in clip space. Fog: a constant 0.25
        // (start 0, scale 1, amount 0.25 at w = 1), so the fog blend isn't optimised away.
        static const float kIdentity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        GLint loc;
        if ((loc = glGetUniformLocation(p, "uVP")) >= 0) glUniformMatrix4fv(loc, 1, GL_FALSE, kIdentity);
        if ((loc = glGetUniformLocation(p, "uFog")) >= 0) glUniform3f(loc, 0.f, 1.f, 0.25f);
        if ((loc = glGetUniformLocation(p, "uFogColor")) >= 0) glUniform3f(loc, 0.3f, 0.32f, 0.35f);
        if ((loc = glGetUniformLocation(p, "uTex")) >= 0) glUniform1i(loc, 0);
        if ((loc = glGetUniformLocation(p, "uParams")) >= 0) glUniform4f(loc, 1.f, 1.f, 0.f, 0.f);  // $overbrightfactor 1
        prog[v] = p;
    }
    glUseProgram(0);

    // kLayers full-screen quads, all alike: in front of the cleared depth, alpha 0.35, the
    // whole texture across the screen (magnified, as large sprites are), the "next frame"
    // coordinate mirrored so its reads land on other texels.
    static float verts[kLayers * 4 * kFloats];
    static uint16_t idx[kLayers * 6];
    for (int q = 0; q < kLayers; ++q) {
        static const float corner[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
        for (int k = 0; k < 4; ++k) {
            float* f = verts + (q * 4 + k) * kFloats;
            const float u = corner[k][0] > 0 ? 1.f : 0.f, w = corner[k][1] > 0 ? 0.f : 1.f;
            const float vtx[kFloats] = {corner[k][0], corner[k][1], 0.5f, u, w, 1.f - u, 1.f - w, 1.f, 0.95f, 0.9f, 0.35f, 0.f};
            memcpy(f, vtx, sizeof vtx);
        }
        const uint16_t b = static_cast<uint16_t>(q * 4);
        const uint16_t tri[6] = {b, static_cast<uint16_t>(b + 1), static_cast<uint16_t>(b + 2), b, static_cast<uint16_t>(b + 2),
                                 static_cast<uint16_t>(b + 3)};
        memcpy(idx + q * 6, tri, sizeof tri);
    }

    static float ms[kVariantCount][kRounds];
    for (int r = 0; r < kWarmup + kRounds; ++r) {
        for (int v = 0; v < kVariantCount; ++v) {
            const Variant& var = kVariants[v];
            if (var.layers && !prog[v]) continue;
            glFinish();  // nothing earlier still on the GPU
            glViewport(0, 0, screen_w, screen_h);
            glDisable(GL_SCISSOR_TEST);
            glClearColor(0.1f, 0.1f, 0.12f, 1.f);
            glClearDepth(1.f);
            glDepthMask(GL_TRUE);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            if (var.layers) {
                // As the particle renderer draws: depth tested, not written, alpha blended.
                glUseProgram(prog[v]);
                glActiveTexture(GL_TEXTURE0);
                glBindTexture(GL_TEXTURE_2D, tex);
                glBindBuffer(GL_ARRAY_BUFFER, 0);
                glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
                glEnable(GL_DEPTH_TEST);
                glDepthFunc(GL_LEQUAL);
                glDepthMask(GL_FALSE);
                glDisable(GL_CULL_FACE);
                glEnable(GL_BLEND);
                glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
                const GLsizei stride = kFloats * sizeof(float);
                for (int i = 0; i < 5; ++i) glEnableVertexAttribArray(static_cast<GLuint>(i));
                glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, verts);
                glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, stride, verts + 3);
                glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride, verts + 5);
                glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, stride, verts + 7);
                glVertexAttribPointer(4, 1, GL_FLOAT, GL_FALSE, stride, verts + 11);
                glDrawElements(GL_TRIANGLES, var.layers * 6, GL_UNSIGNED_SHORT, idx);
                for (int i = 0; i < 5; ++i) glDisableVertexAttribArray(static_cast<GLuint>(i));
            }
            // vitaGL hands the scene to the GPU here; its end is when the GPU is done.
            const uint64_t t0 = plat::now_us();
            glFinish();
            const float g = (plat::now_us() - t0) / 1000.f;
            if (r >= kWarmup) ms[v][r - kWarmup] = g;
            // 0.55.3 swapped here with vsync on: at about a frame a millisecond, two swaps were
            // always queued for the display, so each scene waited for a vblank to free its
            // buffer, and that wait was timed (clear only 12.9 ms). 0.55.4 didn't swap, which
            // leaked memory (above). 0.55.9 swaps with vsync off.
            vglSwapBuffers(GL_FALSE);
        }
    }

    // Back to GL's defaults for what was changed.
    glUseProgram(0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glDisable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ZERO);
    glDisable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glDepthMask(GL_TRUE);

    // Report: medians, less the clear-only frame, per pixel shaded.
    const int gpu_mhz = scePowerGetGpuClockFrequency();
    LOGI("fill test: %dx%d, %s %ux%u, alpha blended, depth tested; clocks cpu %d bus %d gpu %d xbar %d MHz; medians of %d rounds:", screen_w,
         screen_h, own_tex ? "generated texture" : kTexName, static_cast<unsigned>(tw), static_cast<unsigned>(th),
         scePowerGetArmClockFrequency(), scePowerGetBusClockFrequency(), gpu_mhz, scePowerGetGpuXbarClockFrequency(), kRounds);
    float lo[kVariantCount], hi[kVariantCount], med[kVariantCount];
    for (int v = 0; v < kVariantCount; ++v) {
        lo[v] = hi[v] = ms[v][0];
        for (int r = 1; r < kRounds; ++r) {
            lo[v] = ms[v][r] < lo[v] ? ms[v][r] : lo[v];
            hi[v] = ms[v][r] > hi[v] ? ms[v][r] : hi[v];
        }
        med[v] = median(ms[v], kRounds);
    }
    const float base = med[0];
    const float px = static_cast<float>(screen_w) * static_cast<float>(screen_h);
    const float ref = med[1] - base;  // the $blendframes particle program, per frame
    for (int v = 0; v < kVariantCount; ++v) {
        const Variant& var = kVariants[v];
        if (var.layers == 0) {
            LOGI("fill test:   %-38s %6.2f ms (%.2f-%.2f)", var.name, med[v], lo[v], hi[v]);
            continue;
        }
        if (!prog[v]) {
            LOGI("fill test:   %-38s not run (did not compile or link)", var.name);
            continue;
        }
        const float d = med[v] - base;
        const float ns = d * 1e6f / (px * static_cast<float>(var.layers));  // per pixel per layer
        const float rel = ref > 0.f ? d / ref * static_cast<float>(kLayers) / static_cast<float>(var.layers) : 0.f;
        LOGI("fill test:   %-38s %6.2f ms (%.2f-%.2f), %d layers: %.2f ms a layer, %.2f ns a pixel (%.1f GPU clocks), %.2f x the $blendframes particle program",
             var.name, med[v], lo[v], hi[v], var.layers, d / static_cast<float>(var.layers), ns, ns * static_cast<float>(gpu_mhz) / 1000.f, rel);
    }

    for (int v = 0; v < kVariantCount; ++v) {
        if (prog[v]) glDeleteProgram(prog[v]);
        if (fs[v]) glDeleteShader(fs[v]);
    }
    for (GLuint s : vs)
        if (s) glDeleteShader(s);
    if (own_tex) glDeleteTextures(1, &own_tex);
    else release_vtex(tex);
    // vitaGL frees deleted textures some swaps later (FRAME_PURGE_FREQ, 4) [vitaGL source,
    // shared.h]: a few cleared frames, then the memory must be back where it started.
    for (int i = 0; i < 6; ++i) {
        glClearColor(0.f, 0.f, 0.f, 1.f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        vglSwapBuffers(GL_FALSE);
    }
    glFinish();
    vglWaitVblankStart(GL_TRUE);  // vsync on, as main.cpp sets it at start-up
    const unsigned vram1 = static_cast<unsigned>(vglMemFree(VGL_MEM_VRAM) / 1024), ram1 = static_cast<unsigned>(vglMemFree(VGL_MEM_RAM) / 1024);
    const bool leaked = vram1 + 1024 < vram0 || ram1 + 1024 < ram0;
    LOGI("fill test: done; free VRAM %u KB, RAM %u KB (before: %u, %u)%s", vram1, ram1, vram0, ram0,
         leaked ? ". MEMORY NOT RETURNED: textures loaded after this may fail" : ", returned");
}

}  // namespace render
