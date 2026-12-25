// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "sky_renderer.h"
#include "shader_cache.h"

#include <stddef.h>
#include <vitaGL.h>

#include "../platform/log.h"
#include "flashlight.h"
#include "tone.h"
#include "vmap_format.h"

namespace render {

namespace {

const char* kVs = R"(
void main(
    float3 aPosition,
    float2 aTexCoord,
    uniform float4x4 uMVP,
    float4 out gl_Position : POSITION,
    float2 out vTex : TEXCOORD0)
{
    vTex = aTexCoord;
    gl_Position = mul(float4(aPosition, 1.0), uMVP);
}
)";

// v0.66.4 [Bin] stdshader Sky_HDR_DX9 0x10031a60: picture x its alpha x 8 x $color, times the exposure. What the pictures
// hold is that over a white of each side's own (vlampfmt::SkySide), as display values: uSky.rgb shows that white, and
// uSky.w is what the alpha adds where the sky is brighter.
const char* kFs = R"(
float4 main(float2 vTex : TEXCOORD0, uniform sampler2D uTex, uniform float4 uSky) : COLOR
{
    float4 t = tex2D(uTex, vTex);
    return float4(t.rgb * uSky.rgb * (1.0 + t.a * uSky.w), 1.0);
}
)";

struct V {
    float pos[3];
    float uv[2];
};

constexpr float kD = 64.f;  // cube half-size; anything between the near and far planes works

// One quad (two triangles) per face. For face f, corner (s, t) in {-1, 1}^2 maps to a
// position (Quake 2 st_to_vec) and to u = (s + 1) / 2, v = (1 - t) / 2 (top row first);
// side faces double v (texture transform "scale 1 2").
void face_vertex(int f, float s, float t, V& v) {
    float x = 0, y = 0, z = 0;
    switch (f) {
        case 0: x = kD; y = -s * kD; z = t * kD; break;   // rt, +X
        case 1: x = -kD; y = s * kD; z = t * kD; break;   // lf, -X
        case 2: x = s * kD; y = kD; z = t * kD; break;    // bk, +Y
        case 3: x = -s * kD; y = -kD; z = t * kD; break;  // ft, -Y
        case 4: x = -t * kD; y = -s * kD; z = kD; break;  // up
        default: x = t * kD; y = -s * kD; z = -kD; break; // dn
    }
    v.pos[0] = x;
    v.pos[1] = y;
    v.pos[2] = z;
    v.uv[0] = (s + 1.f) * 0.5f;
    v.uv[1] = (1.f - t) * 0.5f * (f < 4 ? 2.f : 1.f);
}

}  // namespace

bool SkyRenderer::init() {
    const GLuint vs = compile_shader(GL_CG_VERTEX_SHADER_EXT, kVs, "sky vertex"), fs = compile_shader(GL_CG_FRAGMENT_SHADER_EXT, kFs, "sky fragment");
    if (!vs || !fs) return false;
    prog_ = glCreateProgram();
    glAttachShader(prog_, vs);
    glAttachShader(prog_, fs);
    glBindAttribLocation(prog_, 0, "aPosition");
    glBindAttribLocation(prog_, 1, "aTexCoord");
    glLinkProgram(prog_);
    GLint ok = 0;
    glGetProgramiv(prog_, GL_LINK_STATUS, &ok);
    mvp_ = glGetUniformLocation(prog_, "uMVP");
    tex_ = glGetUniformLocation(prog_, "uTex");
    sky_ = glGetUniformLocation(prog_, "uSky");
    if (!ok || mvp_ == -1 || sky_ == -1) {
        LOGI("sky program link failed");
        return false;
    }
    V verts[36];
    const float corners[6][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, -1}, {1, 1}, {-1, 1}};
    for (int f = 0; f < 6; ++f)
        for (int k = 0; k < 6; ++k) face_vertex(f, corners[k][0], corners[k][1], verts[f * 6 + k]);
    glGenBuffers(1, &vbo_);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    glBufferData(GL_ARRAY_BUFFER, sizeof verts, verts, GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    LOGI("sky program ready");
    return true;
}

void SkyRenderer::set(const TextureCache& tc, uint32_t first, const vlampfmt::SkySide* sides, float exposure) {
    has_ = first != vmapfmt::kNone && prog_ != 0;
    if (!has_) return;
    for (int f = 0; f < 6; ++f) {
        for (int k = 0; k < 3; ++k) white_[f][k] = sides ? tone::shown_light(sides[f].light[k] * exposure) : 1.f;
        white_[f][3] = sides ? sides[f].more : 0.f;
        faces_[f] = tc.get(first + static_cast<uint32_t>(f));
        if (faces_[f] == tc.white()) has_ = false;  // a face failed to load: keep the clear colour
        glBindTexture(GL_TEXTURE_2D, faces_[f]);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    if (!has_) LOGI("sky: a face texture is missing; sky disabled");
}

void SkyRenderer::draw(const rmath::Mat4& vp) const {
    if (!has_) return;
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    glUseProgram(prog_);
    glUniformMatrix4fv(mvp_, 1, GL_FALSE, vp.m);
    glUniform1i(tex_, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    glEnableVertexAttribArray(0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(V), reinterpret_cast<void*>(offsetof(V, pos)));
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(V), reinterpret_cast<void*>(offsetof(V, uv)));
    for (int f = 0; f < 6; ++f) {
        glBindTexture(GL_TEXTURE_2D, faces_[f]);
        glUniform4f(sky_, white_[f][0] * g_scene, white_[f][1] * g_scene, white_[f][2] * g_scene, white_[f][3]);
        glDrawArrays(GL_TRIANGLES, f * 6, 6);
    }
    glDisableVertexAttribArray(0);
    glDisableVertexAttribArray(1);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glUseProgram(0);
    glDepthMask(GL_TRUE);
}

}  // namespace render
