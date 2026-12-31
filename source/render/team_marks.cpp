// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// See team_marks.h.
#include "team_marks.h"

#include <math.h>
#include <string.h>
#include <vitaGL.h>

#include "../platform/log.h"
#include "flashlight.h"
#include "fog_math.h"
#include "shader_cache.h"
#include "texture_cache.h"

namespace render {

namespace {

const char* kVs =
    "void main(float3 aPosition, float2 aTexCoord, float4 aColor, uniform float4x4 uVP, uniform float4 uFog[3],\n"
    "    float4 out gl_Position : POSITION, float4 out vColor : COLOR, float2 out vTex : TEXCOORD0,\n"
    "    float out vFog : TEXCOORD1)\n"
    "{\n"
    "    gl_Position = mul(float4(aPosition, 1.0), uVP);\n"
    "    vFog = min(saturate((length(float2(dot(gl_Position, uFog[1]), dot(gl_Position, uFog[2]))) - uFog[0].x) * uFog[0].y), uFog[0].z);\n"
    "    vColor = aColor;\n"
    "    vTex = aTexCoord;\n"
    "}\n";
const char* kFs =
    "float4 main(float4 vColor : COLOR, float2 vTex : TEXCOORD0, float vFog : TEXCOORD1,\n"
    "    uniform sampler2D uTex, uniform float3 uFogColor, uniform float uCut) : COLOR\n"
    "{\n"
    "    float4 c = tex2D(uTex, vTex) * vColor;\n"
    "    clip(c.a - uCut);\n"
    "    return float4(lerp(c.rgb, uFogColor, vFog * vFog), c.a);\n"
    "}\n";
const char* const kTextures[vteamfmt::kMarkKinds] = {"tools/climb", "tools/climb_alpha", "tools/wrongway"};
constexpr int kFloats = 3 + 2 + 4;

}  // namespace

bool TeamMarks::init() {
    const GLuint vs = compile_shader(GL_CG_VERTEX_SHADER_EXT, kVs, "climbing mark vertex"), fs = compile_shader(GL_CG_FRAGMENT_SHADER_EXT, kFs, "climbing mark fragment");
    if (!vs || !fs) return false;
    prog_ = glCreateProgram();
    glAttachShader(prog_, vs);
    glAttachShader(prog_, fs);
    glBindAttribLocation(prog_, 0, "aPosition");
    glBindAttribLocation(prog_, 1, "aTexCoord");
    glBindAttribLocation(prog_, 2, "aColor");
    glLinkProgram(prog_);
    GLint ok = 0;
    glGetProgramiv(prog_, GL_LINK_STATUS, &ok);
    if (!ok) {
        LOGI("climbing mark program link failed");
        prog_ = 0;
        return false;
    }
    vp_ = glGetUniformLocation(prog_, "uVP");
    fog_ = glGetUniformLocation(prog_, "uFog");
    fog_color_ = glGetUniformLocation(prog_, "uFogColor");
    tex_u_ = glGetUniformLocation(prog_, "uTex");
    cut_ = glGetUniformLocation(prog_, "uCut");
    return true;
}

void TeamMarks::load(const char* data_dir, const vteamfmt::View& v) {
    marks_.clear();
    corners_.assign(v.corners, v.corners + v.corner_count);
    for (uint32_t i = 0; i < v.mark_count; ++i) {
        const vteamfmt::Mark& m = v.marks[i];
        Mark o;
        o.entity = m.entity, o.kind = static_cast<int>(m.kind), o.first = m.first_corner, o.corners = m.corner_count;
        for (uint32_t c = 0; c < o.corners; ++c)
            for (int k = 0; k < 3; ++k) o.mid[k] += corners_[o.first + c].pos[k] / static_cast<float>(o.corners);
        for (uint32_t c = 0; c < o.corners; ++c) {
            const float* p = corners_[o.first + c].pos;
            o.radius = fmaxf(o.radius, sqrtf((p[0] - o.mid[0]) * (p[0] - o.mid[0]) + (p[1] - o.mid[1]) * (p[1] - o.mid[1]) + (p[2] - o.mid[2]) * (p[2] - o.mid[2])));
        }
        if (prog_ && !tex_[o.kind]) tex_[o.kind] = acquire_vtex(data_dir, kTextures[o.kind], TexFilter::Trilinear);
        marks_.push_back(o);
    }
}

void TeamMarks::draw(const DecalView& v, const float eye[3], double now, const float* (*entity)(void*, int), void* ctx) {
    if (!prog_ || marks_.empty()) return;
    const rmath::Frustum view = rmath::frustum_from(v.view_proj);
    const float up = static_cast<float>(now - floor(now));  // [SDK] TextureScroll: rate 1, angle 90
    bool begun = false;
    for (int kind = 0; kind < vteamfmt::kMarkKinds; ++kind) {
        if (!tex_[kind]) continue;
        verts_.clear();
        idx_.clear();
        for (const Mark& m : marks_) {
            if (m.kind != kind) continue;
            const float* xf = entity(ctx, m.entity);
            if (!xf) continue;
            auto to_world = [&](const float p[3], float o[3]) {
                for (int r = 0; r < 3; ++r) o[r] = xf[r * 4] * p[0] + xf[r * 4 + 1] * p[1] + xf[r * 4 + 2] * p[2] + xf[r * 4 + 3];
            };
            float mid[3];
            to_world(m.mid, mid);
            bool in = true;
            for (const rmath::Plane& p : view.p) in = in && p.a * mid[0] + p.b * mid[1] + p.c * mid[2] + p.d >= -(m.radius + 1.f);
            if (!in || verts_.size() / kFloats + m.corners > 0xFFF0u) continue;
            const float d[3] = {eye[0] - mid[0], eye[1] - mid[1], eye[2] - mid[2]};
            const float a = kind == vteamfmt::kWrongWay ? 1.f - 0.004f * sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) : 1.f;
            if (a <= 0.f) continue;
            const uint16_t b0 = static_cast<uint16_t>(verts_.size() / kFloats);
            for (uint32_t c = 0; c < m.corners; ++c) {
                const vteamfmt::Corner& k = corners_[m.first + c];
                float w[3];
                to_world(k.pos, w);
                const float s = kind == vteamfmt::kClimb ? g_scene * a : g_scene;
                const float o[kFloats] = {w[0], w[1], w[2], k.uv[0], k.uv[1] + (kind == vteamfmt::kWrongWay ? 0.f : up), s, s, s, a};
                verts_.insert(verts_.end(), o, o + kFloats);
            }
            for (uint32_t c = 1; c + 1 < m.corners; ++c)
                for (const uint32_t x : {0u, c, c + 1}) idx_.push_back(static_cast<uint16_t>(b0 + x));
        }
        if (idx_.empty()) continue;
        if (idx_.size() & 1) idx_.insert(idx_.end(), 3, idx_.back());  // (decals.cpp: vitaGL's pool aligns nothing)
        if (!begun) {
            begun = true;
            glActiveTexture(GL_TEXTURE0);
            glBindBuffer(GL_ARRAY_BUFFER, 0);
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
            glEnable(GL_DEPTH_TEST);
            glDepthMask(GL_FALSE);
            glEnable(GL_CULL_FACE);
            glEnable(GL_BLEND);
            glEnable(GL_POLYGON_OFFSET_FILL);
            glPolygonOffset(-1.f, -2.f);
            for (int i = 0; i < 3; ++i) glEnableVertexAttribArray(static_cast<GLuint>(i));
            glUseProgram(prog_);
            glUniformMatrix4fv(vp_, 1, GL_FALSE, v.view_proj.m);
            float fog_u[12];
            rmath::fog_uniforms(v.view_proj, v.fog, fog_u);
            glUniform4fv(fog_, 3, fog_u);
            glUniform1i(tex_u_, 0);
        }
        // [SDK] what adds its light fogs towards black.
        const bool adds = kind == vteamfmt::kClimb;
        glUniform3f(fog_color_, adds ? 0.f : v.fog_color[0], adds ? 0.f : v.fog_color[1], adds ? 0.f : v.fog_color[2]);
        glUniform1f(cut_, kind == vteamfmt::kClimbAlpha ? 0.4f : 0.f);
        glBindTexture(GL_TEXTURE_2D, tex_[kind]);
        if (adds) glBlendFunc(GL_ONE, GL_ONE);
        else if (kind == vteamfmt::kClimbAlpha) glBlendFunc(GL_ONE, GL_ZERO);
        else glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        const GLsizei stride = kFloats * sizeof(float);
        const float* base = verts_.data();
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, base);
        glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, stride, base + 3);
        glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, stride, base + 5);
        glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(idx_.size()), GL_UNSIGNED_SHORT, idx_.data());
    }
    if (!begun) return;
    for (int i = 0; i < 3; ++i) glDisableVertexAttribArray(static_cast<GLuint>(i));
    glDisable(GL_POLYGON_OFFSET_FILL);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
}

}  // namespace render
