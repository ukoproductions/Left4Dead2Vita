// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "lamp_glows.h"

#include <math.h>
#include <string.h>
#include <vitaGL.h>

#include <algorithm>

#include "glow_look.h"
#include "../platform/log.h"
#include "../platform/timer.h"
#include "../render/fog_math.h"
#include "../render/pixel_vis.h"
#include "../render/shader_cache.h"
#include "../render/texture_cache.h"

namespace {

const char* kVs =
    "void main(float3 aPosition, float2 aTexCoord, float3 aLight, uniform float4x4 uVP,\n"
    "    float4 out gl_Position : POSITION, float2 out vTex : TEXCOORD0, half3 out vLight : TEXCOORD1)\n"
    "{\n"
    "    gl_Position = mul(float4(aPosition, 1.0), uVP);\n"
    "    vTex = aTexCoord;\n"
    "    vLight = half3(aLight);\n"
    "}\n";
const char* kFs =
    "half4 main(float2 vTex : TEXCOORD0, half3 vLight : TEXCOORD1, uniform sampler2D uTex) : COLOR\n"
    "{\n"
    "    half4 t = tex2D(uTex, vTex);\n"
    "    return half4(saturate(t.rgb * vLight), half(1.0));\n"
    "}\n";

// Which queries are whose: the particles' keys count up from 1.
constexpr uint32_t kSpriteKey = 0x80000000u, kHaloKey = 0x81000000u;
constexpr float kPi = 3.14159265f;

float dot(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
float normalize(float v[3]) {
    const float l = sqrtf(dot(v, v));
    if (l > 0)
        for (int k = 0; k < 3; ++k) v[k] /= l;
    return l;
}

}  // namespace

bool LampGlows::init() {
    const GLuint vs = render::compile_shader(GL_CG_VERTEX_SHADER_EXT, kVs, "lamp glow vertex"), fs = render::compile_shader(GL_CG_FRAGMENT_SHADER_EXT, kFs, "lamp glow fragment");
    if (!vs || !fs) return false;
    program_ = glCreateProgram();
    glAttachShader(program_, vs);
    glAttachShader(program_, fs);
    glBindAttribLocation(program_, 0, "aPosition");
    glBindAttribLocation(program_, 1, "aTexCoord");
    glBindAttribLocation(program_, 2, "aLight");
    glLinkProgram(program_);
    GLint ok = 0;
    glGetProgramiv(program_, GL_LINK_STATUS, &ok);
    if (!ok) {
        LOGI("lamp glow program link failed");
        glDeleteProgram(program_);
        program_ = 0;
        return false;
    }
    u_vp_ = glGetUniformLocation(program_, "uVP");
    glUseProgram(program_);
    glUniform1i(glGetUniformLocation(program_, "uTex"), 0);
    glUseProgram(0);
    return true;
}

void LampGlows::unload() {
    for (unsigned t : textures_)
        if (t) render::release_vtex(t);
    textures_.clear();
    looks_.clear();
    mine_.clear();
    quads_.clear();
}

void LampGlows::load(const char* data_dir, const vlampfmt::View& file, const ent::System& ents) {
    unload();
    if (!program_ || !file.header || !file.header->sprites.count) {
        if (!ents.glows().empty()) LOGI("lamp glows: %u in the map, not drawn: %s", static_cast<unsigned>(ents.glows().size()), program_ ? "converted without them" : "no program");
        return;
    }
    looks_.assign(file.sprites, file.sprites + file.header->sprites.count);
    for (const vlampfmt::Sprite& s : looks_) textures_.push_back(render::acquire_vtex(data_dir, s.texture, render::TexFilter::Bilinear, nullptr, nullptr, nullptr, nullptr, nullptr, true));
    glBindTexture(GL_TEXTURE_2D, 0);
    const auto find = [&](const char* model, const vlampfmt::Sprite** look, unsigned* tex) {
        char name[48];
        if (!vlampfmt::sprite_name(model, name, sizeof name)) return;
        for (size_t i = 0; i < looks_.size(); ++i)
            if (strcmp(looks_[i].name, name) == 0) {
                *look = &looks_[i];
                *tex = textures_[i];
            }
    };
    mine_.resize(ents.glows().size());
    unsigned missing = 0, beams = 0;
    for (size_t i = 0; i < mine_.size(); ++i) {
        const ent::Glow& g = ents.glows()[i];
        Mine& m = mine_[i];
        m.fade = propfade::set_fade(g.fade_scale, g.fade_min, g.fade_max);
        if (g.beam) {
            // [Bin] server.dll 0x10082c10, 0x1018dd70.
            find(g.fog ? "sprites/glow_test02.vmt" : "sprites/glow_test02_nofog.vmt", &m.look, &m.tex);
            find(g.fog ? "sprites/light_glow03.vmt" : "sprites/light_glow03_nofog.vmt", &m.halo, &m.halo_tex);
            m.rays.resize(g.top_spin != 0 ? 64 : 1);
            ++beams;
        } else {
            find(g.model.c_str(), &m.look, &m.tex);
            // [Bin] CSprite::Spawn: a yaw without a roll is one.
            float a[3];
            ents.angles(g.entity, a);
            m.roll = a[2] != 0 ? a[2] : a[1];
            if (m.look) m.half = 0.5f * fmaxf(m.look->up - m.look->down, m.look->right - m.look->left);
        }
        if (!m.look || !m.tex) ++missing;
    }
    LOGI("lamp glows: %u sprites, %u spotlights, %u materials%s", static_cast<unsigned>(mine_.size()) - beams, beams, static_cast<unsigned>(looks_.size()),
         missing ? "; some have no picture" : "");
}

void LampGlows::sprite(const View& v, const ent::System& ents, const ent::Glow& g, Mine& m, uint32_t key, render::PixelVis& vis) {
    float at[3], axis[3][3], to[3];
    ents.placement(g.entity, at, axis);
    const float half = m.half * g.scale;
    const float mn[3] = {at[0] - half, at[1] - half, at[2] - half}, mx[3] = {at[0] + half, at[1] + half, at[2] + half};
    if (rmath::aabb_outside(frustum_, mn, mx)) return;  // [Bin] 0x1019d040: its bounds; glows of the sky's own room are never in sight
    if (v.in_pvs && !v.in_pvs(v.ctx, mn, mx)) return;
    for (int k = 0; k < 3; ++k) to[k] = v.eye[k] - at[k];
    const float distance = normalize(to);
    const float left = v.opacity ? v.opacity(v.ctx, mn, mx, m.fade) : 1.f;
    const int instance = static_cast<int>(static_cast<float>(glowlook::render_alpha(g.mode, g.alpha)) * left);
    if (instance <= 0) return;
    // [Ours] what is under half a pixel is not asked for.
    if (distance > 1.f && 2.f * half * v.pixels / distance < 0.5f && g.mode != glowlook::kGlow) return;
    const float seen = glowlook::glows(g.mode) ? vis.fraction(key, at, g.proxy) : 1.f;
    glowlook::Sprite s;
    if (!glowlook::sprite(g.mode, g.fx, g.rgb, g.brightness, instance, g.scale, distance, seen, &s)) return;
    // [SDK] GetSpriteAxes.
    const float *right = v.right, *up = v.up;
    float r[3], u[3];
    int way = m.look->orientation;
    if (way == 2 && m.roll != 0) way = 4;
    if (way == 0 || way == 1) {
        const float* f = way == 0 ? v.fwd : to;
        const float sign = way == 0 ? 1.f : -1.f;  // `to` points at the eye
        if (fabsf(f[2]) > 0.999848f) return;
        r[0] = sign * f[1], r[1] = -sign * f[0], r[2] = 0;
        normalize(r);
        u[0] = u[1] = 0, u[2] = 1;
        right = r, up = u;
    } else if (way == 3) {
        for (int k = 0; k < 3; ++k) r[k] = -axis[1][k], u[k] = axis[2][k];
        right = r, up = u;
    } else if (way == 4) {
        const float a = m.roll * kPi / 180.f, sr = sinf(a), cr = cosf(a);
        for (int k = 0; k < 3; ++k) r[k] = v.right[k] * cr + v.up[k] * sr, u[k] = -v.right[k] * sr + v.up[k] * cr;
        right = r, up = u;
    }
    const float d2[2] = {at[0] - v.eye[0], at[1] - v.eye[1]};
    float light = g.hdr * v.exposure * s.alpha;
    if (!(m.look->flags & vlampfmt::kNoFog)) light *= 1.f - rmath::fog_amount(v.fog, sqrtf(d2[0] * d2[0] + d2[1] * d2[1]));
    float own[3] = {1, 1, 1};
    if (!glowlook::glows(g.mode)) {  // [Bin] stdshader 0x10032dc0: a glow's material has no say in it
        float a = m.look->alpha;
        if (m.look->flags & vlampfmt::kProximity) {
            const float span = m.look->far_dist - m.look->near_dist, t = span != 0 ? (distance - m.look->near_dist) / span : 1.f;
            a = t < 0 ? 0 : t > m.look->most ? m.look->most : t;
        }
        light *= a;
        memcpy(own, m.look->color, sizeof own);
    }
    const float k = glowlook::shown(light) * v.scene;
    if (k <= 0.f) return;
    Quad q;
    q.tex = m.tex;
    q.depth = !glowlook::glows(g.mode);
    const float us[4] = {0, 0, 1, 1}, vs[4] = {1, 0, 0, 1};
    for (int i = 0; i < 4; ++i) {
        const float a = (vs[i] > 0 ? m.look->down : m.look->up) * s.scale, b = (us[i] > 0 ? m.look->right : m.look->left) * s.scale;
        Vertex& o = q.v[i];
        for (int c = 0; c < 3; ++c) {
            o.pos[c] = at[c] + up[c] * a + right[c] * b;
            o.light[c] = s.rgb[c] * own[c] * k;
        }
        o.uv[0] = us[i], o.uv[1] = vs[i];
    }
    quads_.push_back(q);
    ++stats_.sprites;
}

// [Bin] C_BeamSpotLight: its thinking 0x1006d1c0, where its light ends 0x1006c790, the beam 0x1006cea0.
void LampGlows::spotlight(const View& v, const ent::System& ents, const ent::Glow& g, Mine& m, uint32_t key, const coll::World& world, render::PixelVis& vis, float dt) {
    if (g.turning && g.top_spin != 0) {
        m.turn = fmodf(m.turn + (g.backwards ? -g.top_spin : g.top_spin) * dt, 360.f);
        if (m.turn < 0) m.turn += 360.f;
    }
    float at[3], dir[3];
    ents.spotlight_place(g.entity, g.axis, m.turn, at, dir);
    if (m.lit != g.lit) {
        m.lit = g.lit;
        memcpy(m.rgb, g.rgb, sizeof m.rgb);
    }
    // Two lengths on, or what is in the way; remembered for each of 64 directions while it stays where it is.
    const float reach = 2.f * g.length;
    const float ends[3] = {at[0] + dir[0] * g.length, at[1] + dir[1] * g.length, at[2] + dir[2] * g.length};
    float mn[3], mx[3];
    for (int k = 0; k < 3; ++k) {
        mn[k] = fminf(at[k], ends[k]) - fmaxf(g.width, g.halo);
        mx[k] = fmaxf(at[k], ends[k]) + fmaxf(g.width, g.halo);
    }
    if (rmath::aabb_outside(frustum_, mn, mx) || (v.in_pvs && !v.in_pvs(v.ctx, mn, mx))) return;
    Ray& ray = m.rays[static_cast<size_t>(m.turn * 64.f / 360.f) % m.rays.size()];
    float moved = 0;
    for (int k = 0; k < 3; ++k) moved = fmaxf(moved, fabsf(ray.from[k] - at[k]));
    if (ray.length < 0 || moved > 1.f) {
        const float to[3] = {at[0] + dir[0] * reach, at[1] + dir[1] * reach, at[2] + dir[2] * reach}, zero[3] = {0, 0, 0};
        coll::Trace t;
        world.trace(at, to, zero, zero, 0x400b, &t);
        memcpy(ray.from, at, sizeof ray.from);
        ray.length = t.fraction * reach;
    }
    m.length = m.length <= 0 ? ray.length : 0.6f * m.length + 0.4f * ray.length;
    if (m.length < 1.f) return;
    const float eye[3] = {v.eye[0] - at[0], v.eye[1] - at[1], v.eye[2] - at[2]};
    float to_eye[3] = {eye[0], eye[1], eye[2]};
    normalize(to_eye);
    const float along = dot(eye, dir);
    float off[3];
    for (int k = 0; k < 3; ++k) off[k] = eye[k] - dir[k] * along;
    const float to_line = sqrtf(dot(off, off));
    float own = 1.f;
    if (m.look->flags & vlampfmt::kLampBeam) own = 1.f - fabsf(to_eye[2]);  // [Bin] 0x1013a230: seen from above or below it goes
    const auto light = [&](const float p[3], const vlampfmt::Sprite& look) {
        const float x = p[0] - v.eye[0], y = p[1] - v.eye[1];
        return g.hdr * v.exposure * (look.flags & vlampfmt::kNoFog ? 1.f : 1.f - rmath::fog_amount(v.fog, sqrtf(x * x + y * y)));
    };
    const float dim = glowlook::beam_dim(to_line, g.width) * glowlook::kBeamBrightness;
    if (dim > 0 && own > 0) {
        // [Bin] 0x10026480: two ends, the width to each side; what is left of it goes evenly to nothing.
        float side[3] = {dir[1] * eye[2] - dir[2] * eye[1], dir[2] * eye[0] - dir[0] * eye[2], dir[0] * eye[1] - dir[1] * eye[0]};
        if (normalize(side) > 0) {
            Quad q;
            q.tex = m.tex;
            q.depth = true;
            const float shine = glowlook::shown(light(at, *m.look) * own * m.look->alpha) * dim * v.scene;
            for (int i = 0; i < 4; ++i) {
                const bool far_end = i == 1 || i == 2, right = i >= 2;
                Vertex& o = q.v[i];
                for (int c = 0; c < 3; ++c) {
                    o.pos[c] = at[c] + (far_end ? dir[c] * m.length : 0.f) + side[c] * (right ? -g.width : g.width);
                    o.light[c] = far_end ? 0.f : static_cast<float>(m.rgb[c]) / 255.f * m.look->color[c] * shine;
                }
                o.uv[0] = right ? 1.f : 0.f;
                o.uv[1] = far_end ? 1.f : 0.f;
            }
            quads_.push_back(q);
        }
    }
    const float halo = glowlook::halo_light(dot(to_eye, dir));
    if (halo > 0 && m.halo && m.halo_tex) {
        const float seen = vis.fraction(key, at, glowlook::kHaloProxy);
        const float shine = halo * seen * glowlook::shown(light(at, *m.halo)) * v.scene, size = g.halo * glowlook::halo_growth(to_line, g.width);
        if (shine > 0) {
            Quad q;
            q.tex = m.halo_tex;
            q.depth = false;
            const float us[4] = {0, 0, 1, 1}, vs[4] = {1, 0, 0, 1};
            for (int i = 0; i < 4; ++i) {
                Vertex& o = q.v[i];
                for (int c = 0; c < 3; ++c) {
                    o.pos[c] = at[c] + v.up[c] * (vs[i] > 0 ? -size : size) + v.right[c] * (us[i] > 0 ? size : -size);
                    o.light[c] = static_cast<float>(m.rgb[c]) / 255.f * shine;
                }
                o.uv[0] = us[i], o.uv[1] = vs[i];
            }
            quads_.push_back(q);
        }
    }
    ++stats_.beams;
}

void LampGlows::draw(const View& v, const ent::System& ents, const coll::World& world, render::PixelVis& vis, float dt) {
    if (!program_ || mine_.empty() || mine_.size() != ents.glows().size()) return;
    const uint64_t t0 = plat::now_us();
    quads_.clear();
    frustum_ = rmath::frustum_from(v.vp);
    for (size_t i = 0; i < mine_.size(); ++i) {
        const ent::Glow& g = ents.glows()[i];
        Mine& m = mine_[i];
        if (!g.on || !m.look || !m.tex || !ents.alive(g.entity)) {
            m.length = 0;  // it starts anew
            continue;
        }
        if (g.beam) spotlight(v, ents, g, m, kHaloKey | static_cast<uint32_t>(i), world, vis, dt);
        else sprite(v, ents, g, m, kSpriteKey | static_cast<uint32_t>(i), vis);
    }
    if (!quads_.empty()) {
        // They only add light: their order is free, so by picture.
        std::stable_sort(quads_.begin(), quads_.end(), [](const Quad& a, const Quad& b) { return a.depth != b.depth ? a.depth : a.tex < b.tex; });
        verts_.clear();
        for (const Quad& q : quads_) verts_.insert(verts_.end(), q.v, q.v + 4);
        for (size_t n = index_.size() / 6; n < quads_.size() && n < 16384; ++n)
            for (const int k : {0, 1, 2, 0, 2, 3}) index_.push_back(static_cast<uint16_t>(n * 4 + static_cast<size_t>(k)));
        glUseProgram(program_);
        glUniformMatrix4fv(u_vp_, 1, GL_FALSE, v.vp.m);
        glActiveTexture(GL_TEXTURE0);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
        glDepthMask(GL_FALSE);
        glDisable(GL_CULL_FACE);
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_COLOR);
        for (GLuint i = 0; i < 3; ++i) glEnableVertexAttribArray(i);
        for (size_t a = 0; a < quads_.size();) {
            size_t b = a + 1;
            while (b < quads_.size() && quads_[b].tex == quads_[a].tex && quads_[b].depth == quads_[a].depth) ++b;
            if (quads_[a].depth) glEnable(GL_DEPTH_TEST);
            else glDisable(GL_DEPTH_TEST);
            glBindTexture(GL_TEXTURE_2D, quads_[a].tex);
            const Vertex* p = &verts_[a * 4];
            glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), p->pos);
            glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), p->uv);
            glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), p->light);
            glDrawElements(GL_TRIANGLES, static_cast<GLsizei>((b - a) * 6), GL_UNSIGNED_SHORT, index_.data());
            ++stats_.draws;
            a = b;
        }
        for (GLuint i = 0; i < 3; ++i) glDisableVertexAttribArray(i);
        glEnable(GL_DEPTH_TEST);
        glDepthMask(GL_TRUE);
        glDisable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glBindTexture(GL_TEXTURE_2D, 0);
        glUseProgram(0);
    }
    const float ms = (plat::now_us() - t0) / 1000.f;
    stats_.ms += ms;
    if (ms > stats_.ms_max) stats_.ms_max = ms;
    ++stats_.frames;
}
