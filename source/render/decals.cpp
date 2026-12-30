// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "decals.h"
#include "shader_cache.h"

#include "flashlight.h"
#include "fog_math.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <vitaGL.h>

#include "model_light.h"
#include "texture_cache.h"
#include "vsurf_format.h"
#include "../platform/log.h"

namespace render {

namespace {

// CG (see particle_renderer.cpp): position, uv, colour; the fog amount in vFog.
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
// [SDK] LightmappedGeneric decal: the texture times the light, alpha blended, fogged towards the
// fog colour. DecalModulate: drawn with (DST_COLOR, SRC_COLOR), so the surface becomes surface
// x texture x 2; fog fades it to the neutral 0.5.
const char* kFs[2] = {
    "float4 main(float4 vColor : COLOR, float2 vTex : TEXCOORD0, float vFog : TEXCOORD1,\n"
    "    uniform sampler2D uTex, uniform float3 uFogColor) : COLOR\n"
    "{\n"
    "    float4 c = tex2D(uTex, vTex) * vColor;\n"
    "    return float4(lerp(c.rgb, uFogColor, vFog * vFog), c.a);\n"
    "}\n",
    "float4 main(float4 vColor : COLOR, float2 vTex : TEXCOORD0, float vFog : TEXCOORD1,\n"
    "    uniform sampler2D uTex, uniform float3 uFogColor) : COLOR\n"
    "{\n"
    "    float4 t = tex2D(uTex, vTex);\n"
    "    return float4(lerp(t.rgb, float3(0.5, 0.5, 0.5), vFog * vFog), 1.0);\n"
    "}\n",
};

float frand(uint32_t* r) {
    *r = *r * 1664525u + 1013904223u;
    return static_cast<float>(*r >> 8) / 16777216.f;
}

}  // namespace

bool Decals::init() {
    static const char* names[2] = {"alpha", "mod2x"};
    for (int m = 0; m < 2; ++m) {
        char what[48];
        snprintf(what, sizeof what, "decal %s vertex", names[m]);
        GLuint vs = compile_shader(GL_CG_VERTEX_SHADER_EXT, kVs, what);
        snprintf(what, sizeof what, "decal %s fragment", names[m]);
        GLuint fs = compile_shader(GL_CG_FRAGMENT_SHADER_EXT, kFs[m], what);
        if (!vs || !fs) return false;
        Prog& p = progs_[m];
        p.id = glCreateProgram();
        glAttachShader(p.id, vs);
        glAttachShader(p.id, fs);
        glBindAttribLocation(p.id, 0, "aPosition");
        glBindAttribLocation(p.id, 1, "aTexCoord");
        glBindAttribLocation(p.id, 2, "aColor");
        glLinkProgram(p.id);
        GLint ok = 0;
        glGetProgramiv(p.id, GL_LINK_STATUS, &ok);
        if (!ok) {
            LOGI("decal %s program link failed", names[m]);
            return false;
        }
        p.vp = glGetUniformLocation(p.id, "uVP");
        p.fog = glGetUniformLocation(p.id, "uFog");
        p.fog_color = glGetUniformLocation(p.id, "uFogColor");
        p.tex = glGetUniformLocation(p.id, "uTex");
    }
    ready_ = true;
    LOGI("decal programs ready");
    return true;
}

bool Decals::load(const char* data_dir) {
    for (int& g : by_letter_) g = -1;
    groups_.clear();
    sheets_.clear();
    char path[256];
    snprintf(path, sizeof path, "%s/particles/decals.txt", data_dir);
    plat::FileData f;
    if (!plat::read_file(path, &f)) {
        LOGI("decals: no %s (reconvert the particles)", path);
        return false;
    }
    std::string text(reinterpret_cast<const char*>(f.data), f.size);
    f.release();
    size_t at = 0;
    int entries = 0;
    while (at < text.size()) {
        size_t e = text.find('\n', at);
        if (e == std::string::npos) e = text.size();
        const std::string line = text.substr(at, e - at);
        at = e + 1;
        char kind[8] = {}, a[128] = {}, b[128] = {};
        if (sscanf(line.c_str(), "%7s", kind) != 1) continue;
        if (!strcmp(kind, "sheet")) {
            int idx = 0, w = 0, h = 0;
            if (sscanf(line.c_str(), "sheet %d %127s %d %d %127s", &idx, a, &w, &h, b) != 5 || idx != static_cast<int>(sheets_.size())) continue;
            Sheet s;
            s.w = w > 0 ? w : 1;
            s.h = h > 0 ? h : 1;
            s.mod2x = !strcmp(b, "mod2x");
            s.tex = acquire_vtex(data_dir, a, TexFilter::Bilinear, nullptr, nullptr, nullptr, nullptr, nullptr, true);
            if (!s.tex) LOGI("decals: sheet %s MISSING", a);
            sheets_.push_back(s);
        } else if (!strcmp(kind, "decal")) {
            int sh = 0, x = 0, y = 0, w = 0, h = 0;
            float scale = 1, var = 0, weight = 1;
            if (sscanf(line.c_str(), "decal %127s %d %d %d %d %d %f %f %f", a, &sh, &x, &y, &w, &h, &scale, &var, &weight) != 9) continue;
            if (sh < 0 || sh >= static_cast<int>(sheets_.size())) continue;
            int g = group(a);
            if (g < 0) {
                groups_.push_back(Group());
                groups_.back().name = a;
                g = static_cast<int>(groups_.size()) - 1;
            }
            const Sheet& s = sheets_[static_cast<size_t>(sh)];
            Entry en;
            en.sheet = sh;
            en.u0 = static_cast<float>(x) / s.w;
            en.v0 = static_cast<float>(y) / s.h;
            en.u1 = static_cast<float>(x + w) / s.w;
            en.v1 = static_cast<float>(y + h) / s.h;
            en.size_w = w * scale;
            en.size_h = h * scale;
            en.variation = var;
            en.weight = weight > 0 ? weight : 1;
            groups_[static_cast<size_t>(g)].entries.push_back(en);
            groups_[static_cast<size_t>(g)].total += en.weight;
            ++entries;
        } else if (!strcmp(kind, "map")) {
            if (sscanf(line.c_str(), "map %127s %127s", a, b) == 2) {
                const int g = group(b);
                by_letter_[static_cast<uint8_t>(a[0])] = g;  // later lines win ([Data] "V" twice)
            }
        }
    }
    // A "map" line may come before its group: resolve the table again now every group exists.
    at = 0;
    while (at < text.size()) {
        size_t e = text.find('\n', at);
        if (e == std::string::npos) e = text.size();
        char a[128] = {}, b[128] = {};
        if (sscanf(text.c_str() + at, "map %127s %127s", a, b) == 2) by_letter_[static_cast<uint8_t>(a[0])] = group(b);
        at = e + 1;
    }
    LOGI("decals: %d decals in %u groups on %u sheets", entries, static_cast<unsigned>(groups_.size()), static_cast<unsigned>(sheets_.size()));
    return !groups_.empty();
}

void Decals::load_map(const char* data_dir, const char* map, uint32_t planes) {
    clear();
    surf_file_.release();
    surf_ = vsurffmt::View();
    char path[256];
    snprintf(path, sizeof path, "%s/maps/%s.vsurf", data_dir, map);
    if (!plat::read_file(path, &surf_file_)) {
        LOGI("decals: no maps/%s.vsurf: bullet holes take the concrete ones", map);
        return;
    }
    if (!vsurffmt::parse(static_cast<const uint8_t*>(surf_file_.data), surf_file_.size, &surf_) || surf_.plane_count != planes) {
        LOGI("decals: maps/%s.vsurf has %u planes, the map %u: not used", map, surf_.plane_count, planes);
        surf_ = vsurffmt::View();
        surf_file_.release();
        return;
    }
    if (surf_.version < 2)
        LOGI("decals: surface materials for %u planes (version 1: no footsteps until mapconv --surf-only runs again)", surf_.plane_count);
    else
        LOGI("decals: %u surfaces for %u planes", surf_.surface_count ? surf_.surface_count - 1 : 0, surf_.plane_count);
}

uint8_t Decals::material(int plane) const {
    return surf_.material(plane);
}

int Decals::group_for(uint8_t gm) const { return by_letter_[gm]; }

int Decals::group(const char* name) const {
    for (size_t i = 0; i < groups_.size(); ++i)
        if (strcasecmp(groups_[i].name.c_str(), name) == 0) return static_cast<int>(i);
    return -1;
}

void Decals::add(int g, const float p[3], const float n[3], float roll, uint32_t* rng, const float (*clip)[4], int clip_count) {
    if (g < 0 || g >= static_cast<int>(groups_.size()) || groups_[static_cast<size_t>(g)].entries.empty()) return;
    const Group& gr = groups_[static_cast<size_t>(g)];
    // [Data] the group's weights pick one.
    float pick = frand(rng) * gr.total;
    const Entry* en = &gr.entries.back();
    for (const Entry& e : gr.entries) {
        if (pick < e.weight) {
            en = &e;
            break;
        }
        pick -= e.weight;
    }
    if (!sheets_[static_cast<size_t>(en->sheet)].tex) return;
    // [Data] $decalScaleVariation: the size varies by up to that fraction either way ([Ours] the form).
    const float k = 1.f + en->variation * (frand(rng) * 2.f - 1.f);
    const float hw = en->size_w * k * 0.5f, hh = en->size_h * k * 0.5f;
    // The surface's axes: any tangent, turned by `roll`.
    float t[3] = {0, 0, 1};
    if (fabsf(n[2]) > 0.9f) t[0] = 1, t[2] = 0;
    float s[3] = {n[1] * t[2] - n[2] * t[1], n[2] * t[0] - n[0] * t[2], n[0] * t[1] - n[1] * t[0]};
    float sl = sqrtf(s[0] * s[0] + s[1] * s[1] + s[2] * s[2]);
    for (float& c : s) c /= sl;
    float u[3] = {s[1] * n[2] - s[2] * n[1], s[2] * n[0] - s[0] * n[2], s[0] * n[1] - s[1] * n[0]};
    const float r = roll * 3.14159265f / 180.f, cr = cosf(r), sr = sinf(r);
    float a[3], b[3];
    for (int i = 0; i < 3; ++i) {
        a[i] = s[i] * cr + u[i] * sr;
        b[i] = u[i] * cr - s[i] * sr;
    }
    // The square, as (x, y, z, u, v) corners, then cut by each side of the brush.
    float poly[kMaxCorners][5], tmp[kMaxCorners][5];
    int nv = 4;
    static const float kc[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
    for (int c = 0; c < 4; ++c) {
        for (int i = 0; i < 3; ++i) poly[c][i] = p[i] + n[i] * 0.25f + a[i] * hw * kc[c][0] + b[i] * hh * kc[c][1];
        poly[c][3] = kc[c][0] < 0 ? en->u0 : en->u1;
        poly[c][4] = kc[c][1] < 0 ? en->v1 : en->v0;
    }
    for (int q = 0; q < clip_count && nv >= 3; ++q) {
        const float* pl = clip[q];
        // The hit plane (and any facing the same way) only holds the decal up.
        if (pl[0] * n[0] + pl[1] * n[1] + pl[2] * n[2] > 0.99f) continue;
        int m = 0;
        for (int c = 0; c < nv; ++c) {
            const float* A = poly[c];
            const float* B = poly[(c + 1) % nv];
            const float da = A[0] * pl[0] + A[1] * pl[1] + A[2] * pl[2] - pl[3];
            const float db = B[0] * pl[0] + B[1] * pl[1] + B[2] * pl[2] - pl[3];
            if (da <= 0.f && m < kMaxCorners) memcpy(tmp[m++], A, sizeof tmp[0]);
            if ((da <= 0.f) != (db <= 0.f) && m < kMaxCorners) {
                const float f = da / (da - db);
                for (int i = 0; i < 5; ++i) tmp[m][i] = A[i] + (B[i] - A[i]) * f;
                ++m;
            }
        }
        nv = m;
        memcpy(poly, tmp, sizeof(float) * 5 * static_cast<size_t>(m));
    }
    if (nv < 3) return;
    Decal& d = decals_[next_];
    next_ = (next_ + 1) % kMax;
    if (count_ < kMax) ++count_;
    d.sheet = en->sheet;
    d.corners = nv;
    for (int c = 0; c < nv; ++c) {
        memcpy(d.pos[c], poly[c], sizeof d.pos[c]);
        d.uv[c][0] = poly[c][3];
        d.uv[c][1] = poly[c][4];
    }
    for (int i = 0; i < 3; ++i) {
        d.mid[i] = 0;
        for (int c = 0; c < nv; ++c) d.mid[i] += d.pos[c][i] / static_cast<float>(nv);
    }
    d.radius = 0;
    for (int c = 0; c < nv; ++c) {
        const float x = d.pos[c][0] - d.mid[0], y = d.pos[c][1] - d.mid[1], z = d.pos[c][2] - d.mid[2];
        d.radius = fmaxf(d.radius, sqrtf(x * x + y * y + z * z));
    }
    // The light facing out of the surface (alpha decals; mod2x ones take the surface's own).
    float cube[6][3];
    const float lp[3] = {p[0] + n[0] * 4.f, p[1] + n[1] * 4.f, p[2] + n[2] * 4.f};
    if (g_model_light && g_model_light->ok()) g_model_light->cube_at(lp, cube);
    else ModelLight::fallback(cube);
    for (int c = 0; c < 3; ++c) {
        const float x = n[0] >= 0 ? cube[0][c] : cube[1][c], y = n[1] >= 0 ? cube[2][c] : cube[3][c], z = n[2] >= 0 ? cube[4][c] : cube[5][c];
        const float v = n[0] * n[0] * x + n[1] * n[1] * y + n[2] * n[2] * z;
        d.rgb[c] = v > 1.f ? 1.f : v;
    }
}

void Decals::draw(const DecalView& v) {
    if (!ready_ || count_ == 0) return;
    constexpr int kFloats = 3 + 2 + 4;
    // v1.0.6 Only those in the picture, and their corners written straight to where they go: with some hundred of them
    // on the walls, building them all, each corner number by number, took 1.3 ms of a frame on the Vita.
    const rmath::Frustum view = rmath::frustum_from(v.view_proj);
    seen_.clear();
    for (int i = 0; i < count_; ++i) {
        const Decal& d = decals_[i];
        bool in = true;
        for (const rmath::Plane& p : view.p) in = in && p.a * d.mid[0] + p.b * d.mid[1] + p.c * d.mid[2] + p.d >= -(d.radius + 1.f);
        if (in) seen_.push_back(static_cast<uint16_t>(i));
    }
    if (seen_.empty()) return;
    glActiveTexture(GL_TEXTURE0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(-1.f, -2.f);
    for (int i = 0; i < 3; ++i) glEnableVertexAttribArray(static_cast<GLuint>(i));
    for (size_t sh = 0; sh < sheets_.size(); ++sh) {
        const Sheet& s = sheets_[sh];
        if (!s.tex) continue;
        size_t corners = 0, tris = 0;
        for (const uint16_t i : seen_)
            if (decals_[i].sheet == static_cast<int>(sh)) corners += static_cast<size_t>(decals_[i].corners), tris += static_cast<size_t>(decals_[i].corners) - 2;
        if (!tris) continue;
        verts_.resize(corners * kFloats);
        idx_.resize(tris * 3);
        float* o = verts_.data();
        uint16_t* x = idx_.data();
        uint32_t b0 = 0;
        for (const uint16_t i : seen_) {
            const Decal& d = decals_[i];
            if (d.sheet != static_cast<int>(sh)) continue;
            const float r = d.rgb[0] * g_scene, g = d.rgb[1] * g_scene, b = d.rgb[2] * g_scene;  // v0.66.0 (the mod2x sheets do not read it)
            for (int c = 0; c < d.corners; ++c, o += kFloats) {
                o[0] = d.pos[c][0], o[1] = d.pos[c][1], o[2] = d.pos[c][2];
                o[3] = d.uv[c][0], o[4] = d.uv[c][1];
                o[5] = r, o[6] = g, o[7] = b, o[8] = 1.f;
            }
            for (uint32_t c = 1; c + 1 < static_cast<uint32_t>(d.corners); ++c, x += 3) {
                x[0] = static_cast<uint16_t>(b0);
                x[1] = static_cast<uint16_t>(b0 + c);
                x[2] = static_cast<uint16_t>(b0 + c + 1);
            }
            b0 += static_cast<uint32_t>(d.corners);
        }
        // v1.0.1 An odd number of triangles is an odd number of 16-bit indices: vitaGL copies them into the
        // frame's pool as they are ([vitaGL source] vgl_reserve_data_pool aligns nothing), and all the frame
        // draws from its own arrays after them (particles, the HUD) then began two bytes off a multiple of
        // four. [Obs, Vita3K] Its floats were not read right there: the HUD turned into coloured areas over
        // half the picture. One empty triangle more keeps the number even.
        if (idx_.size() & 1) idx_.insert(idx_.end(), 3, idx_.back());
        const Prog& p = progs_[s.mod2x ? 1 : 0];
        glUseProgram(p.id);
        glUniformMatrix4fv(p.vp, 1, GL_FALSE, v.view_proj.m);
        float fog_u[12];
        rmath::fog_uniforms(v.view_proj, v.fog, fog_u);
        glUniform4fv(p.fog, 3, fog_u);
        glUniform3f(p.fog_color, v.fog_color[0], v.fog_color[1], v.fog_color[2]);
        glUniform1i(p.tex, 0);
        glBindTexture(GL_TEXTURE_2D, s.tex);
        if (s.mod2x) glBlendFunc(GL_DST_COLOR, GL_SRC_COLOR);
        else glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        const GLsizei stride = kFloats * sizeof(float);
        const float* base = verts_.data();
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, base);
        glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, stride, base + 3);
        glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, stride, base + 5);
        glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(idx_.size()), GL_UNSIGNED_SHORT, idx_.data());
    }
    for (int i = 0; i < 3; ++i) glDisableVertexAttribArray(static_cast<GLuint>(i));
    glDisable(GL_POLYGON_OFFSET_FILL);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
}

}  // namespace render
