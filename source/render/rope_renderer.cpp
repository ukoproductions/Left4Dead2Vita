// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// See rope_renderer.h.
#include "rope_renderer.h"

#include <math.h>
#include <stddef.h>
#include <string.h>
#include <vitaGL.h>

#include <algorithm>
#include <string>

#include "../platform/log.h"
#include "flashlight.h"
#include "fog_math.h"
#include "model_light.h"
#include "shader_cache.h"
#include "texture_cache.h"

namespace render {

namespace {

const char* kVs =
    "void main(float3 aPosition, float4 aAlong, float2 aTexCoord, float4 aColor, uniform float4x4 uVP, uniform float4 uFog[3],\n"
    "    uniform float3 uEye, uniform float uMin, uniform float uScene,\n"
    "    float4 out gl_Position : POSITION, float4 out vColor : COLOR, float2 out vTex : TEXCOORD0,\n"
    "    float out vFog : TEXCOORD1)\n"
    "{\n"
    "    float3 side = cross(aPosition - uEye, aAlong.xyz);\n"
    "    side *= rsqrt(max(dot(side, side), 0.000001));\n"
    "    float w = mul(float4(aPosition, 1.0), uVP).w;\n"
    "    float broad = max(abs(aAlong.w), w * uMin) * sign(aAlong.w);\n"
    "    gl_Position = mul(float4(aPosition + side * broad, 1.0), uVP);\n"
    "    vFog = min(saturate((length(float2(dot(gl_Position, uFog[1]), dot(gl_Position, uFog[2]))) - uFog[0].x) * uFog[0].y), uFog[0].z);\n"
    "    vColor = float4(aColor.rgb * uScene, 1.0);\n"
    "    vTex = aTexCoord;\n"
    "}\n";
const char* kFs =
    "float4 main(float4 vColor : COLOR, float2 vTex : TEXCOORD0, float vFog : TEXCOORD1,\n"
    "    uniform sampler2D uTex, uniform float3 uFogColor) : COLOR\n"
    "{\n"
    "    float3 c = tex2D(uTex, vTex).rgb * vColor.rgb;\n"
    "    return float4(lerp(c, uFogColor, vFog * vFog), 1.0);\n"
    "}\n";
constexpr int kInChunk = 16;

void index(std::vector<uint16_t>* idx, uint16_t first, int points) {
    for (int i = 0; i + 1 < points; ++i) {
        const uint16_t a = static_cast<uint16_t>(first + i * 2);
        for (const int k : {0, 1, 2, 2, 1, 3}) idx->push_back(static_cast<uint16_t>(a + k));
    }
}
void pointers(const char* base, int stride) {
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, base);
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, stride, base + 12);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride, base + 28);
    glVertexAttribPointer(3, 4, GL_UNSIGNED_BYTE, GL_TRUE, stride, base + 36);
}

}  // namespace

bool RopeRenderer::init(int screen_w) {
    screen_w_ = screen_w;
    const GLuint vs = compile_shader(GL_CG_VERTEX_SHADER_EXT, kVs, "rope vertex"), fs = compile_shader(GL_CG_FRAGMENT_SHADER_EXT, kFs, "rope fragment");
    if (!vs || !fs) return false;
    prog_ = glCreateProgram();
    glAttachShader(prog_, vs);
    glAttachShader(prog_, fs);
    glBindAttribLocation(prog_, 0, "aPosition");
    glBindAttribLocation(prog_, 1, "aAlong");
    glBindAttribLocation(prog_, 2, "aTexCoord");
    glBindAttribLocation(prog_, 3, "aColor");
    glLinkProgram(prog_);
    GLint ok = 0;
    glGetProgramiv(prog_, GL_LINK_STATUS, &ok);
    if (!ok) {
        LOGI("rope program link failed");
        prog_ = 0;
        return false;
    }
    vp_ = glGetUniformLocation(prog_, "uVP");
    fog_ = glGetUniformLocation(prog_, "uFog");
    fog_color_ = glGetUniformLocation(prog_, "uFogColor");
    tex_u_ = glGetUniformLocation(prog_, "uTex");
    eye_ = glGetUniformLocation(prog_, "uEye");
    min_ = glGetUniformLocation(prog_, "uMin");
    scene_ = glGetUniformLocation(prog_, "uScene");
    return true;
}

void RopeRenderer::clear() {
    for (const Chunk& c : chunks_) {
        if (c.vbo) glDeleteBuffers(1, &c.vbo);
        if (c.ibo) glDeleteBuffers(1, &c.ibo);
    }
    for (const unsigned t : tex_)
        if (t) release_vtex(t);
    tex_.clear(), tex_h_.clear(), items_.clear(), chunks_.clear();
}

void RopeRenderer::put(const Item& it, const rope::Rope& r, Vertex* out) const {
    rope::Point p[rope::kMaxPoints];
    const int n = rope::curve(r, static_cast<float>(tex_h_[static_cast<size_t>(it.tex)]), p);
    for (int i = 0; i < n; ++i) {
        const int a = std::min(static_cast<int>(p[i].node), r.def.nodes - 1), b = std::min(a + 1, r.def.nodes - 1);
        const float f = p[i].node - static_cast<float>(a);
        for (int s = 0; s < 2; ++s) {
            Vertex& v = out[i * 2 + s];
            memcpy(v.pos, p[i].p, sizeof v.pos);
            memcpy(v.along, p[i].along, sizeof p[i].along);
            v.along[3] = (s ? 0.5f : -0.5f) * r.def.width;
            v.uv[0] = s ? 0.f : 1.f;  // [Bin] u = 1 - side
            v.uv[1] = p[i].v;
            for (int c = 0; c < 3; ++c) v.color[c] = static_cast<uint8_t>(static_cast<float>(it.light[a][c]) * (1.f - f) + static_cast<float>(it.light[b][c]) * f);
            v.color[3] = 255;
        }
    }
}

void RopeRenderer::bake(Chunk& c, const rope::Ropes& ropes) {
    verts_.clear();
    for (int k = 0; k < 3; ++k) c.mn[k] = 1e9f, c.mx[k] = -1e9f;
    for (int i = c.first; i < c.first + c.count; ++i) {
        Item& it = items_[static_cast<size_t>(i)];
        const rope::Rope& r = ropes[it.rope];
        it.first = static_cast<uint16_t>(verts_.size());
        verts_.resize(verts_.size() + it.points * 2u);
        put(it, r, &verts_[it.first]);
        it.baked = r.version;
        for (int k = 0; k < 3; ++k) c.mn[k] = fminf(c.mn[k], r.mn[k]), c.mx[k] = fmaxf(c.mx[k], r.mx[k]);
    }
    if (!c.vbo) glGenBuffers(1, &c.vbo);
    glBindBuffer(GL_ARRAY_BUFFER, c.vbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(verts_.size() * sizeof(Vertex)), verts_.data(), GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

void RopeRenderer::load(const char* data_dir, const rope::Ropes& ropes) {
    clear();
    if (!prog_) return;
    std::vector<std::string> names;
    for (int i = 0; i < ropes.count(); ++i) {
        const rope::Rope& r = ropes[i];
        if (!r.lives) continue;
        size_t t = 0;
        while (t < names.size() && names[t] != r.def.material) ++t;
        if (t == names.size()) {
            names.push_back(r.def.material);
            uint32_t w = 0, h = 0;
            tex_.push_back(acquire_vtex(data_dir, ("rope/" + r.def.material).c_str(), TexFilter::Trilinear, nullptr, nullptr, &w, &h));
            tex_h_.push_back(h ? static_cast<int>(h) : 1);
        }
        if (!tex_[t]) continue;  // (a map converted before 1.1.0)
        Item it;
        it.rope = i, it.tex = static_cast<int>(t);
        it.points = static_cast<uint16_t>((r.def.nodes - 1) * (r.def.subdiv + 1) + 1);
        for (int n = 0; n < r.def.nodes; ++n) {
            float cube[6][3];
            if (g_model_light) g_model_light->cube_at(r.seen[n], cube);
            else ModelLight::fallback(cube);
            for (int c = 0; c < 3; ++c) {
                float sum = 0;  // the average of light, not of what a screen is given for it
                for (int s = 0; s < 6; ++s) sum += powf(fmaxf(cube[s][c], 0.f), 2.2f) / 6.f;
                it.light[n][c] = static_cast<uint8_t>(fminf(255.f, powf(sum, 1.f / 2.2f) * 255.f + 0.5f));
            }
        }
        items_.push_back(it);
    }
    // Those of one texture that are near one another share a buffer.
    std::stable_sort(items_.begin(), items_.end(), [&](const Item& a, const Item& b) {
        if (a.tex != b.tex) return a.tex < b.tex;
        const rope::Rope &x = ropes[a.rope], &y = ropes[b.rope];
        const int cx = static_cast<int>(floorf(x.mn[0] / 1024.f)), dx = static_cast<int>(floorf(y.mn[0] / 1024.f));
        if (cx != dx) return cx < dx;
        return floorf(x.mn[1] / 1024.f) < floorf(y.mn[1] / 1024.f);
    });
    for (size_t i = 0; i < items_.size();) {
        Chunk c;
        c.first = static_cast<int>(i), c.tex = items_[i].tex;
        while (i < items_.size() && items_[i].tex == c.tex && c.count < kInChunk) ++i, ++c.count;
        bake(c, ropes);
        idx_.clear();
        for (int k = c.first; k < c.first + c.count; ++k) index(&idx_, items_[static_cast<size_t>(k)].first, items_[static_cast<size_t>(k)].points);
        glGenBuffers(1, &c.ibo);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, c.ibo);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(idx_.size() * sizeof(uint16_t)), idx_.data(), GL_STATIC_DRAW);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
        chunks_.push_back(c);
    }
    LOGI("ropes: %d in %d buffers, %d textures", static_cast<int>(items_.size()), static_cast<int>(chunks_.size()), static_cast<int>(tex_.size()));
}

void RopeRenderer::draw(const DecalView& v, const float eye[3], const rope::Ropes& ropes, bool (*sees)(void*, const float*, const float*), void* ctx) {
    drawn_ = 0;
    if (!prog_ || chunks_.empty()) return;
    const rmath::Frustum view = rmath::frustum_from(v.view_proj);
    bool begun = false, baked = false;
    auto begin = [&] {
        if (begun) return;
        begun = true;
        glActiveTexture(GL_TEXTURE0);
        glEnable(GL_DEPTH_TEST);
        glDepthMask(GL_TRUE);
        glDisable(GL_CULL_FACE);
        glDisable(GL_BLEND);
        for (int i = 0; i < 4; ++i) glEnableVertexAttribArray(static_cast<GLuint>(i));
        glUseProgram(prog_);
        glUniformMatrix4fv(vp_, 1, GL_FALSE, v.view_proj.m);
        float fog_u[12];
        rmath::fog_uniforms(v.view_proj, v.fog, fog_u);
        glUniform4fv(fog_, 3, fog_u);
        glUniform3f(fog_color_, v.fog_color[0], v.fog_color[1], v.fog_color[2]);
        glUniform3f(eye_, eye[0], eye[1], eye[2]);
        // [Bin] at least 2 / the picture's width of the clip space's 2: how broad a unit is there is the first row's length.
        const float across = sqrtf(v.view_proj.at(0, 0) * v.view_proj.at(0, 0) + v.view_proj.at(0, 1) * v.view_proj.at(0, 1) + v.view_proj.at(0, 2) * v.view_proj.at(0, 2));
        glUniform1f(min_, 1.f / (across * static_cast<float>(screen_w_)));
        glUniform1f(scene_, g_scene);
        glUniform1i(tex_u_, 0);
    };
    int bound = -1;
    auto texture = [&](int t) {
        if (bound != t) glBindTexture(GL_TEXTURE_2D, tex_[static_cast<size_t>(bound = t)]);
    };
    struct Live {
        int item;
    };
    static std::vector<Live> live;
    live.clear();
    for (Chunk& c : chunks_) {
        // One buffer a frame takes up what has come to rest somewhere else.
        bool stale = false, resting = true;
        for (int i = c.first; i < c.first + c.count; ++i) {
            Item& it = items_[static_cast<size_t>(i)];
            const uint32_t now = ropes[it.rope].version;
            if (it.baked != now) stale = true, resting = resting && it.last == now;
            it.last = now;
        }
        if (stale && resting && !baked) bake(c, ropes), baked = true;
        const bool out = rmath::aabb_outside(view, c.mn, c.mx) || (sees && !sees(ctx, c.mn, c.mx));
        bool set = false;
        uint32_t at = 0, from = 0, n = 0;
        auto flush = [&] {
            if (!n) return;
            begin();
            texture(c.tex);
            if (!set) {
                set = true;
                glBindBuffer(GL_ARRAY_BUFFER, c.vbo);
                glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, c.ibo);
                pointers(nullptr, sizeof(Vertex));
            }
            glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(n), GL_UNSIGNED_SHORT, reinterpret_cast<void*>(static_cast<uintptr_t>(from * 2)));
            n = 0;
        };
        for (int i = c.first; i < c.first + c.count; ++i) {
            const Item& it = items_[static_cast<size_t>(i)];
            const rope::Rope& r = ropes[it.rope];
            const uint32_t count = (it.points - 1u) * 6u;
            const bool still = it.baked == r.version;
            if (!r.lives || (still && out) || rmath::aabb_outside(view, r.mn, r.mx) || (!still && sees && !sees(ctx, r.mn, r.mx))) {
                flush();
            } else if (still) {
                if (!n) from = at;
                n += count;
                ++drawn_;
            } else {
                flush();
                live.push_back({i});
                ++drawn_;
            }
            at += count;
        }
        flush();
    }
    if (!live.empty()) {
        begin();
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
        for (size_t i = 0; i < live.size();) {  // (by texture already: the chunks are)
            const int t = items_[static_cast<size_t>(live[i].item)].tex;
            verts_.clear(), idx_.clear();
            for (; i < live.size() && items_[static_cast<size_t>(live[i].item)].tex == t && verts_.size() < 0xF000u; ++i) {
                const Item& it = items_[static_cast<size_t>(live[i].item)];
                const uint16_t first = static_cast<uint16_t>(verts_.size());
                verts_.resize(verts_.size() + it.points * 2u);
                put(it, ropes[it.rope], &verts_[first]);
                index(&idx_, first, it.points);
            }
            if (idx_.size() & 1) idx_.insert(idx_.end(), 3, idx_.back());  // (decals.cpp: vitaGL's pool aligns nothing)
            texture(t);
            pointers(reinterpret_cast<const char*>(verts_.data()), sizeof(Vertex));
            glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(idx_.size()), GL_UNSIGNED_SHORT, idx_.data());
        }
    }
    if (!begun) return;
    for (int i = 0; i < 4; ++i) glDisableVertexAttribArray(static_cast<GLuint>(i));
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    glEnable(GL_CULL_FACE);
}

}  // namespace render
