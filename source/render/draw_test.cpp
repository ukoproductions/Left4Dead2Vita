// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "draw_test.h"

#include <psp2/power.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vitaGL.h>

#include "../platform/log.h"
#include "../platform/timer.h"
#include "../shared/vmap_format.h"

namespace render {

namespace {

constexpr int kDraws = 512;  // draws a round: about the world's 270-520 a frame [Vita log 0.54.2]
constexpr int kWarmup = 2;   // rounds not counted (first use of a program patches it)
constexpr int kRounds = 15;  // rounds counted; the median is logged

// The lit world program's vertex side (world_renderer.cpp kVsLit, without fog): position,
// texture and lightmap coordinates in; the view-projection and colour are vertex uniforms.
const char* kVsLit =
    "void main(float3 aPosition, float2 aTexCoord, float2 aLightmap, uniform float4x4 uMVP, uniform float4 uColor,\n"
    "    float4 out gl_Position : POSITION, float4 out vColor : COLOR, float2 out vTex : TEXCOORD0,\n"
    "    float2 out vLm : TEXCOORD1)\n"
    "{\n"
    "    gl_Position = mul(float4(aPosition, 1.0), uMVP);\n"
    "    vColor = uColor;\n"
    "    vTex = aTexCoord;\n"
    "    vLm = aLightmap;\n"
    "}\n";
// One texture, and a fragment uniform (for the fragment-uniform variant).
const char* kFs1 =
    "float4 main(float4 vColor : COLOR, float2 vTex : TEXCOORD0, uniform sampler2D uTex, uniform float4 uTint) : COLOR\n"
    "{\n    return tex2D(uTex, vTex) * vColor * uTint;\n}\n";
// The same with other arithmetic: a second program with the same layout, to alternate with.
const char* kFs1b =
    "float4 main(float4 vColor : COLOR, float2 vTex : TEXCOORD0, uniform sampler2D uTex, uniform float4 uTint) : COLOR\n"
    "{\n    return tex2D(uTex, vTex) * vColor * uTint + float4(0.01, 0.01, 0.01, 0.0);\n}\n";
// Two textures: the lit world program (base on unit 0, lightmap on unit 2).
const char* kFs2 =
    "float4 main(float4 vColor : COLOR, float2 vTex : TEXCOORD0, float2 vLm : TEXCOORD1,\n"
    "            uniform sampler2D uTex, uniform sampler2D uLightmap) : COLOR\n"
    "{\n    float4 t = tex2D(uTex, vTex);\n    float3 l = tex2D(uLightmap, vLm).rgb * 2.0;\n"
    "    return float4(t.rgb * vColor.rgb * l, t.a);\n}\n";
// Four textures: as the lit world program with an env map (base 0, lightmap 2, cube 3, mask 4),
// and its two fragment uniforms.
const char* kFs4 =
    "float4 main(float4 vColor : COLOR, float2 vTex : TEXCOORD0, float2 vLm : TEXCOORD1,\n"
    "            uniform sampler2D uTex, uniform sampler2D uLightmap, uniform samplerCUBE uEnv, uniform sampler2D uEnvMask,\n"
    "            uniform float4 uEnvTint, uniform float4 uEnvParams) : COLOR\n"
    "{\n    float4 t = tex2D(uTex, vTex);\n    float3 l = tex2D(uLightmap, vLm).rgb * 2.0;\n"
    "    float3 e = texCUBE(uEnv, float3(vTex, uEnvParams.x)).rgb * tex2D(uEnvMask, vTex).rgb * uEnvTint.rgb;\n"
    "    return float4(t.rgb * vColor.rgb * l + e, t.a);\n}\n";

enum ProgId { P1, P1B, P2, P4, kProgCount };
const char* const kFsSrc[kProgCount] = {kFs1, kFs1b, kFs2, kFs4};
const char* const kProgName[kProgCount] = {"1 texture", "1 texture (b)", "2 textures", "4 textures"};

// What changes before every draw.
enum Change {
    NOTHING,
    FRAG_UNIFORM,   // glUniform4fv on a fragment uniform
    VERT_UNIFORM,   // glUniform4fv on a vertex uniform (the colour)
    MVP,            // glUniformMatrix4fv (the view-projection)
    TEXTURE,        // glBindTexture on unit 0, two textures in turn
    PROGRAM,        // glUseProgram, two programs in turn (same layout, 1 texture each)
    PROGRAM_2_4,    // glUseProgram between the 2- and 4-texture programs (as lit / lit env)
    ATTRIBS,        // glBindBuffer and the three glVertexAttribPointer again, same values
    VBO,            // as ATTRIBS with two vertex buffers in turn (as world chunks)
    BLEND,          // glBlendFunc, two functions in turn (blending on)
};

struct Variant {
    const char* name;
    int prog;
    Change change;
};
const Variant kVariants[] = {
    {"1 texture, nothing changes", P1, NOTHING},
    {"2 textures, nothing changes", P2, NOTHING},
    {"4 textures, nothing changes", P4, NOTHING},
    {"1 texture + fragment uniform", P1, FRAG_UNIFORM},
    {"1 texture + vertex uniform (colour)", P1, VERT_UNIFORM},
    {"1 texture + view-projection matrix", P1, MVP},
    {"1 texture + texture bind", P1, TEXTURE},
    {"1 texture + program switch", P1, PROGRAM},
    {"2/4 textures + program switch", P2, PROGRAM_2_4},
    {"1 texture + attribute pointers", P1, ATTRIBS},
    {"1 texture + vertex buffer switch", P1, VBO},
    {"1 texture + blend function", P1, BLEND},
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
        LOGI("draw test: %s did not compile: %s", what, msg);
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

unsigned free_kb(vglMemType t) { return static_cast<unsigned>(vglMemFree(t) / 1024); }

GLuint make_tex(int size, uint8_t seed) {
    uint8_t* px = static_cast<uint8_t*>(malloc(static_cast<size_t>(size) * size * 4));
    if (!px) return 0;
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x) {
            uint8_t* p = px + (y * size + x) * 4;
            p[0] = static_cast<uint8_t>(x * 4 + seed);
            p[1] = static_cast<uint8_t>(y * 4);
            p[2] = static_cast<uint8_t>((x ^ y) + seed);
            p[3] = 255;
        }
    GLuint t = 0;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, size, size, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    free(px);
    return t;
}

GLuint make_cube() {
    uint8_t px[8 * 8 * 4];
    for (int i = 0; i < 8 * 8 * 4; ++i) px[i] = static_cast<uint8_t>(i * 7);
    GLuint t = 0;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_CUBE_MAP, t);
    for (int f = 0; f < 6; ++f)
        glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + f, 0, GL_RGBA, 8, 8, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
    return t;
}

void set_pointers(GLuint vbo) {
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    const GLsizei st = sizeof(vmapfmt::Vertex);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, st, reinterpret_cast<void*>(offsetof(vmapfmt::Vertex, pos)));
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, st, reinterpret_cast<void*>(offsetof(vmapfmt::Vertex, uv)));
    glVertexAttribPointer(3, 2, GL_UNSIGNED_SHORT, GL_TRUE, st, reinterpret_cast<void*>(offsetof(vmapfmt::Vertex, lm)));
}

}  // namespace

void run_draw_test(int screen_w, int screen_h) {
    const unsigned vram0 = free_kb(VGL_MEM_VRAM), ram0 = free_kb(VGL_MEM_RAM);
    LOGI("draw test: starting (%d variants x %d rounds of %d draws, %d warm-up); free VRAM %u KB, RAM %u KB", kVariantCount, kRounds, kDraws,
         kWarmup, vram0, ram0);
    // 0.55.9: every scene is followed by a swap, with vsync off while the test runs. vitaGL
    // reserves its immediate-mode pool (8 MB here) from the circular pool at every scene start,
    // and the circular pool's slice for the frame (10.9 MB) is reset only by a swap [vitaGL
    // source, gxm.c scene_reset, vgl.c vgl_reserve_data_pool]. 0.55.8 ran 204 scenes without a
    // swap: from the second on, each reservation was a new 8 MB allocation, freed only some
    // swaps later. They took all free RAM and VRAM, and the menu, HUD and particle textures
    // loaded at start-up after the test failed for the session.
    vglWaitVblankStart(GL_FALSE);

    // Programs, as the world renderer links them (attributes 0, 1, 3).
    GLuint vs = compile(GL_CG_VERTEX_SHADER_EXT, kVsLit, "vertex program");
    GLuint fs[kProgCount] = {}, prog[kProgCount] = {};
    GLint loc_mvp[kProgCount], loc_color[kProgCount], loc_tint[kProgCount];
    static const float kIdentity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    for (int i = 0; vs && i < kProgCount; ++i) {
        fs[i] = compile(GL_CG_FRAGMENT_SHADER_EXT, kFsSrc[i], kProgName[i]);
        if (!fs[i]) continue;
        GLuint p = glCreateProgram();
        glAttachShader(p, vs);
        glAttachShader(p, fs[i]);
        glBindAttribLocation(p, 0, "aPosition");
        glBindAttribLocation(p, 1, "aTexCoord");
        glBindAttribLocation(p, 3, "aLightmap");
        glLinkProgram(p);
        GLint ok = 0;
        glGetProgramiv(p, GL_LINK_STATUS, &ok);
        if (!ok) {
            LOGI("draw test: %s program did not link", kProgName[i]);
            glDeleteProgram(p);
            continue;
        }
        glUseProgram(p);
        loc_mvp[i] = glGetUniformLocation(p, "uMVP");
        loc_color[i] = glGetUniformLocation(p, "uColor");
        loc_tint[i] = glGetUniformLocation(p, "uTint");
        glUniformMatrix4fv(loc_mvp[i], 1, GL_FALSE, kIdentity);
        glUniform4f(loc_color[i], 1.f, 1.f, 1.f, 1.f);
        if (loc_tint[i] >= 0) glUniform4f(loc_tint[i], 1.f, 1.f, 1.f, 1.f);
        GLint loc;
        if ((loc = glGetUniformLocation(p, "uTex")) >= 0) glUniform1i(loc, 0);
        if ((loc = glGetUniformLocation(p, "uLightmap")) >= 0) glUniform1i(loc, 2);
        if ((loc = glGetUniformLocation(p, "uEnv")) >= 0) glUniform1i(loc, 3);
        if ((loc = glGetUniformLocation(p, "uEnvMask")) >= 0) glUniform1i(loc, 4);
        if ((loc = glGetUniformLocation(p, "uEnvTint")) >= 0) glUniform4f(loc, 0.2f, 0.2f, 0.2f, 1.f);
        if ((loc = glGetUniformLocation(p, "uEnvParams")) >= 0) glUniform4f(loc, 0.5f, 0.f, 0.f, 0.f);
        prog[i] = p;
    }
    glUseProgram(0);

    // Textures: two bases (to alternate), a lightmap, a cube map, a mask. Generated.
    GLuint tex_a = make_tex(64, 0), tex_b = make_tex(64, 90), tex_lm = make_tex(32, 40), tex_mask = make_tex(32, 200);
    GLuint tex_cube = make_cube();

    // Geometry: kDraws small triangles spread over the screen in clip space, one draw each, in
    // the map's vertex layout. Two vertex buffers with the same data (for the buffer switch).
    static vmapfmt::Vertex verts[kDraws * 3];
    static uint16_t idx[kDraws * 3];
    for (int i = 0; i < kDraws; ++i) {
        const float x = -0.95f + static_cast<float>(i % 32) * 0.06f, y = -0.9f + static_cast<float>(i / 32) * 0.11f;
        static const float off[3][2] = {{0, 0}, {0.03f, 0}, {0, 0.05f}};
        for (int k = 0; k < 3; ++k) {
            vmapfmt::Vertex& v = verts[i * 3 + k];
            memset(&v, 0, sizeof v);
            v.pos[0] = x + off[k][0];
            v.pos[1] = y + off[k][1];
            v.pos[2] = 0.5f;
            v.uv[0] = off[k][0] * 20.f;
            v.uv[1] = off[k][1] * 20.f;
            v.lm[0] = static_cast<uint16_t>(k * 20000);
            v.lm[1] = static_cast<uint16_t>(i * 100);
            idx[i * 3 + k] = static_cast<uint16_t>(i * 3 + k);
        }
    }
    GLuint vbo[2] = {}, ibo = 0;
    glGenBuffers(2, vbo);
    for (GLuint b : vbo) {
        glBindBuffer(GL_ARRAY_BUFFER, b);
        glBufferData(GL_ARRAY_BUFFER, sizeof verts, verts, GL_STATIC_DRAW);
    }
    glGenBuffers(1, &ibo);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof idx, idx, GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);

    bool ok_all = vs && tex_a && tex_b && tex_lm && tex_mask && tex_cube && vbo[0] && vbo[1] && ibo;
    for (int i = 0; i < kProgCount; ++i) ok_all = ok_all && prog[i];
    if (!ok_all) LOGI("draw test: set-up incomplete (a program, texture or buffer missing); variants that need it are skipped");

    static const float kColor[2][4] = {{1.f, 1.f, 1.f, 1.f}, {0.99f, 1.f, 1.f, 1.f}};
    static const float kMvp2[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0.001f, 0, 0, 1};
    const float* const kMvp[2] = {kIdentity, kMvp2};

    static float cpu_us[kVariantCount][kRounds];
    bool ran[kVariantCount] = {};
    for (int r = 0; r < kWarmup + kRounds; ++r) {
        for (int v = 0; v < kVariantCount; ++v) {
            const Variant& var = kVariants[v];
            const int p0 = var.prog;
            const int p1 = var.change == PROGRAM ? P1B : var.change == PROGRAM_2_4 ? P4 : p0;
            if (!prog[p0] || !prog[p1] || !vbo[0] || !vbo[1] || !ibo) continue;
            glFinish();  // nothing earlier still on the GPU
            glViewport(0, 0, screen_w, screen_h);
            glDisable(GL_SCISSOR_TEST);
            glClearColor(0.1f, 0.1f, 0.12f, 1.f);
            glClearDepth(1.f);
            glDepthMask(GL_TRUE);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            // As the world's opaque pass draws: depth tested and written, no blending.
            glEnable(GL_DEPTH_TEST);
            glDepthFunc(GL_LEQUAL);
            glDisable(GL_CULL_FACE);
            if (var.change == BLEND) {
                glEnable(GL_BLEND);
                glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            } else {
                glDisable(GL_BLEND);
            }
            glActiveTexture(GL_TEXTURE2);
            glBindTexture(GL_TEXTURE_2D, tex_lm);
            glActiveTexture(GL_TEXTURE3);
            glBindTexture(GL_TEXTURE_CUBE_MAP, tex_cube);
            glActiveTexture(GL_TEXTURE4);
            glBindTexture(GL_TEXTURE_2D, tex_mask);
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, tex_a);
            glUseProgram(prog[p0]);
            glEnableVertexAttribArray(0);
            glEnableVertexAttribArray(1);
            glEnableVertexAttribArray(3);
            set_pointers(vbo[0]);
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo);
            // One untimed draw first: the scene has begun and the program's uniforms are up.
            glDrawElements(GL_TRIANGLES, 3, GL_UNSIGNED_SHORT, nullptr);

            const uint64_t t0 = plat::now_us();
            for (int i = 0; i < kDraws; ++i) {
                const int k = i & 1;
                switch (var.change) {
                    case NOTHING: break;
                    case FRAG_UNIFORM: glUniform4fv(loc_tint[p0], 1, kColor[k]); break;
                    case VERT_UNIFORM: glUniform4fv(loc_color[p0], 1, kColor[k]); break;
                    case MVP: glUniformMatrix4fv(loc_mvp[p0], 1, GL_FALSE, kMvp[k]); break;
                    case TEXTURE: glBindTexture(GL_TEXTURE_2D, k ? tex_b : tex_a); break;
                    case PROGRAM:
                    case PROGRAM_2_4: glUseProgram(prog[k ? p1 : p0]); break;
                    case ATTRIBS: set_pointers(vbo[0]); break;
                    case VBO: set_pointers(vbo[k]); break;
                    case BLEND:
                        if (k) glBlendFunc(GL_ONE, GL_ONE);
                        else glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
                        break;
                }
                glDrawElements(GL_TRIANGLES, 3, GL_UNSIGNED_SHORT, reinterpret_cast<void*>(static_cast<uintptr_t>(i) * 3 * sizeof(uint16_t)));
            }
            const uint64_t t1 = plat::now_us();
            // The scene goes to the GPU here (untimed), then the swap that frees the frame's
            // circular pool for the next scene. The scene starts with the clear and is primed
            // before the clock starts, so any wait for a free display buffer isn't timed.
            glFinish();
            vglSwapBuffers(GL_FALSE);
            if (r >= kWarmup) {
                cpu_us[v][r - kWarmup] = static_cast<float>(t1 - t0) / static_cast<float>(kDraws);
                ran[v] = true;
            }
        }
    }

    // Back to GL's defaults for what was changed.
    glDisableVertexAttribArray(0);
    glDisableVertexAttribArray(1);
    glDisableVertexAttribArray(3);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    glUseProgram(0);
    for (int u = 4; u >= 0; --u) {
        glActiveTexture(GL_TEXTURE0 + u);
        glBindTexture(GL_TEXTURE_2D, 0);
        glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
    }
    glDisable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ZERO);
    glDisable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);

    LOGI("draw test: %d draws a round, one triangle each, vertex and index buffers; clocks cpu %d bus %d gpu %d xbar %d MHz; medians of %d rounds:",
         kDraws, scePowerGetArmClockFrequency(), scePowerGetBusClockFrequency(), scePowerGetGpuClockFrequency(),
         scePowerGetGpuXbarClockFrequency(), kRounds);
    float base = 0.f;
    for (int v = 0; v < kVariantCount; ++v) {
        if (!ran[v]) {
            LOGI("draw test:   %-38s not run (set-up failed)", kVariants[v].name);
            continue;
        }
        float lo = cpu_us[v][0], hi = cpu_us[v][0];
        for (int r = 1; r < kRounds; ++r) {
            lo = cpu_us[v][r] < lo ? cpu_us[v][r] : lo;
            hi = cpu_us[v][r] > hi ? cpu_us[v][r] : hi;
        }
        const float med = median(cpu_us[v], kRounds);
        if (v == 0) base = med;
        LOGI("draw test:   %-38s cpu %5.2f us a draw (%.2f-%.2f), %+5.2f over the first", kVariants[v].name, med, lo, hi, med - base);
    }

    for (int i = 0; i < kProgCount; ++i) {
        if (prog[i]) glDeleteProgram(prog[i]);
        if (fs[i]) glDeleteShader(fs[i]);
    }
    if (vs) glDeleteShader(vs);
    const GLuint texs[] = {tex_a, tex_b, tex_lm, tex_mask, tex_cube};
    for (GLuint t : texs)
        if (t) glDeleteTextures(1, &t);
    glDeleteBuffers(2, vbo);
    glDeleteBuffers(1, &ibo);
    // vitaGL frees deleted buffers and textures some swaps later (FRAME_PURGE_FREQ, 4) [vitaGL
    // source, shared.h]: a few cleared frames, then the memory must be back where it started.
    for (int i = 0; i < 6; ++i) {
        glClearColor(0.f, 0.f, 0.f, 1.f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        vglSwapBuffers(GL_FALSE);
    }
    glFinish();
    vglWaitVblankStart(GL_TRUE);  // vsync on, as main.cpp sets it at start-up
    const unsigned vram1 = free_kb(VGL_MEM_VRAM), ram1 = free_kb(VGL_MEM_RAM);
    const bool leaked = vram1 + 1024 < vram0 || ram1 + 1024 < ram0;
    LOGI("draw test: done; free VRAM %u KB, RAM %u KB (before: %u, %u)%s", vram1, ram1, vram0, ram0,
         leaked ? ". MEMORY NOT RETURNED: textures loaded after this may fail" : ", returned");
}

}  // namespace render
