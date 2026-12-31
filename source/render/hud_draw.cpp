// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "hud_draw.h"

#include <ctype.h>
#include <math.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <vitaGL.h>

#include "kv_text.h"
#include "texture_cache.h"
#include "../platform/file.h"
#include "../platform/log.h"

namespace render {

namespace {

struct V {
    float x, y;
    float u, v;
    uint8_t c[4];
};
struct Batch {
    unsigned tex;
    int first, count;
    enum Kind : uint8_t { Over, Added, Glass } kind;  // v1.0.3 Added: $additive; v1.0.6 Glass: hud_image_glass
};
constexpr int kMaxVerts = 6 * 2000;
V g_v[kMaxVerts];
int g_n = 0;
Batch g_b[256];
int g_nb = 0;
uint64_t g_cover[34];  // v0.66.4 60 x 34 squares of 16 pixels

uint32_t next_cp(const char*& p) {
    const unsigned char c = static_cast<unsigned char>(*p++);
    if (c < 0x80) return c;
    int extra = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
    uint32_t cp = c & (0x3F >> extra);
    for (; extra > 0 && (*p & 0xC0) == 0x80; --extra) cp = (cp << 6) | (static_cast<unsigned char>(*p++) & 0x3F);
    return cp;
}

}  // namespace

const vfnt::Glyph* HudFont::find(uint32_t cp) const {
    // v1.1.0 The letters stand in the order of their codes, mostly without a gap: look there first (before, every letter of the
    // HUD was searched from the font's beginning, two or three times a frame).
    const size_t guess = glyphs.empty() ? 0 : cp - glyphs[0].codepoint;
    if (guess < glyphs.size() && glyphs[guess].codepoint == cp) return &glyphs[guess];
    for (const vfnt::Glyph& g : glyphs)
        if (g.codepoint == cp) return &g;
    return nullptr;
}

float HudFont::width(const char* s) const {
    float w = 0;
    while (*s) {
        const vfnt::Glyph* g = find(next_cp(s));
        if (g) w += g->advance;
    }
    return w;
}

bool hud_load_font(const char* data_dir, const char* name, HudFont* out) {
    char path[256];
    snprintf(path, sizeof path, "%s/fonts/%s.vfnt", data_dir, name);
    plat::FileData f;
    if (!plat::read_file(path, &f)) {
        LOGI("hud: no %s (run hudconv)", path);
        return false;
    }
    bool ok = f.size >= sizeof(vfnt::Header);
    if (ok) memcpy(&out->h, f.data, sizeof out->h);
    ok = ok && out->h.magic == vfnt::kMagic && out->h.version == vfnt::kVersion &&
         f.size >= sizeof(vfnt::Header) + out->h.glyph_count * sizeof(vfnt::Glyph);
    if (ok) {
        out->glyphs.resize(out->h.glyph_count);
        memcpy(out->glyphs.data(), f.data + sizeof(vfnt::Header), out->h.glyph_count * sizeof(vfnt::Glyph));
        out->h.texture[sizeof out->h.texture - 1] = 0;
        out->tex = acquire_vtex(data_dir, out->h.texture, TexFilter::Bilinear);
        ok = out->tex != 0;
    }
    f.release();
    LOGI("hud: font %s %s (%u glyphs, %.0f px)", name, ok ? "ready" : "INVALID", out->h.glyph_count, out->h.cell);
    return ok;
}

bool HudIcons::load(const char* data_dir) {
    dir_ = data_dir;
    entries_.clear();
    char path[256];
    snprintf(path, sizeof path, "%s/scripts/mod_textures.txt", data_dir);
    plat::FileData f;
    if (!plat::read_file(path, &f)) {
        LOGI("hud: no %s (run hudconv)", path);
        return false;
    }
    std::vector<kvt::Node> root;
    kvt::KvLexer lx(reinterpret_cast<const char*>(f.data), reinterpret_cast<const char*>(f.data) + f.size);
    kvt::parse_block(lx, root, 0);
    f.release();
    for (const kvt::Node& top : root)
        for (const kvt::Node& grp : top.kids)       // "TextureData"
            for (const kvt::Node& e : grp.kids) {   // icon entries
                if (!e.block) continue;
                Entry en{e.key, "", 0, 0, 0, 0};
                for (const kvt::Node& k : e.kids) {
                    if (strcasecmp(k.key.c_str(), "file") == 0) en.file = k.value;
                    else if (strcasecmp(k.key.c_str(), "x") == 0) en.x = static_cast<float>(atof(k.value.c_str()));
                    else if (strcasecmp(k.key.c_str(), "y") == 0) en.y = static_cast<float>(atof(k.value.c_str()));
                    else if (strcasecmp(k.key.c_str(), "width") == 0) en.w = static_cast<float>(atof(k.value.c_str()));
                    else if (strcasecmp(k.key.c_str(), "height") == 0) en.h = static_cast<float>(atof(k.value.c_str()));
                }
                if (!en.file.empty()) entries_.push_back(en);
            }
    LOGI("hud: %u icons in mod_textures.txt", static_cast<unsigned>(entries_.size()));
    return !entries_.empty();
}

bool HudIcons::find(const char* name, HudIcon* out) {
    for (const Entry& e : entries_) {
        if (strcasecmp(e.name.c_str(), name) != 0) continue;
        const Sheet* sh = nullptr;
        for (const Sheet& s : sheets_)
            if (s.file == e.file) sh = &s;
        if (!sh) {
            Sheet s{e.file, 0, 0, 0};
            std::string f = e.file;
            for (char& c : f) c = c == '\\' ? '/' : static_cast<char>(tolower(static_cast<unsigned char>(c)));
            uint32_t w = 0, h = 0;
            s.tex = acquire_vtex(dir_.c_str(), f.c_str(), TexFilter::Bilinear, nullptr, nullptr, &w, &h);
            s.w = static_cast<float>(w ? w : 1);
            s.h = static_cast<float>(h ? h : 1);
            LOGI("hud: sheet %s %s (%.0fx%.0f)", f.c_str(), s.tex ? "loaded" : "MISSING", s.w, s.h);
            sheets_.push_back(s);
            sh = &sheets_.back();
        }
        if (!sh->tex) return false;
        out->tex = sh->tex;
        out->u0 = e.x / sh->w;
        out->v0 = e.y / sh->h;
        out->u1 = (e.x + e.w) / sh->w;
        out->v1 = (e.y + e.h) / sh->h;
        out->w = e.w;
        out->h = e.h;
        return true;
    }
    return false;
}

void hud_begin(int screen_w, int screen_h) {
    g_n = 0;
    g_nb = 0;
    glUseProgram(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0, screen_w, screen_h, 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
}

namespace {
// Room for one more quad of `tex`, in the last batch or a new one.
bool batch_for(unsigned tex, Batch::Kind kind) {
    if (!tex || g_n + 6 > kMaxVerts) return false;
    if (g_nb && g_b[g_nb - 1].tex == tex && g_b[g_nb - 1].kind == kind) return true;
    if (g_nb == static_cast<int>(sizeof g_b / sizeof g_b[0])) return false;
    g_b[g_nb++] = {tex, g_n, 0, kind};
    return true;
}

void put(float x, float y, float w, float h, float u0, float v0, float u1, float v1, uint32_t c, float angle) {
    const float cx = x + w * 0.5f, cy = y + h * 0.5f, cs = angle != 0.f ? cosf(angle) : 1.f, sn = angle != 0.f ? sinf(angle) : 0.f;
    const float lx[4] = {-w * 0.5f, w * 0.5f, w * 0.5f, -w * 0.5f}, ly[4] = {-h * 0.5f, -h * 0.5f, h * 0.5f, h * 0.5f};
    const float us[4] = {u0, u1, u1, u0}, vs[4] = {v0, v0, v1, v1};
    const int order[6] = {0, 1, 2, 0, 2, 3};
    for (int k = 0; k < 6; ++k) {
        const int i = order[k];
        V& v = g_v[g_n++];
        v.x = cx + lx[i] * cs - ly[i] * sn;
        v.y = cy + lx[i] * sn + ly[i] * cs;
        v.u = us[i];
        v.v = vs[i];
        v.c[0] = static_cast<uint8_t>(c >> 24);
        v.c[1] = static_cast<uint8_t>(c >> 16);
        v.c[2] = static_cast<uint8_t>(c >> 8);
        v.c[3] = static_cast<uint8_t>(c);
    }
    g_b[g_nb - 1].count += 6;
}
}  // namespace

void hud_image(unsigned tex, float x, float y, float w, float h, float u0, float v0, float u1, float v1, uint32_t c, float angle) {
    if (batch_for(tex, Batch::Over)) put(x, y, w, h, u0, v0, u1, v1, c, angle);
}

void hud_image_added(unsigned tex, float x, float y, float w, float h, float u0, float v0, float u1, float v1, uint32_t c, float angle) {
    if (batch_for(tex, Batch::Added)) put(x, y, w, h, u0, v0, u1, v1, c, angle);
}

void hud_image_glass(unsigned tex, float x, float y, float w, float h, float u0, float v0, float u1, float v1) {
    if (batch_for(tex, Batch::Glass)) put(x, y, w, h, u0, v0, u1, v1, 0xFFFFFFFFu, 0);
}

void hud_cover_around(float cx, float cy, float radius) {
    for (int y = 0; y < 34; ++y)
        for (int x = 0; x < 60; ++x) {
            const float dx = static_cast<float>(x * 16 + 8) - cx, dy = static_cast<float>(y * 16 + 8) - cy;
            if (dx * dx + dy * dy > radius * radius) g_cover[y] |= 1ull << x;
        }
}

namespace {
unsigned white_texture() {
    static unsigned white = 0;
    if (!white) {
        const uint8_t px[4 * 4] = {255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255};
        glGenTextures(1, &white);
        glBindTexture(GL_TEXTURE_2D, white);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
        glBindTexture(GL_TEXTURE_2D, 0);
    }
    return white;
}
}  // namespace

void hud_rect(float x, float y, float w, float h, uint32_t c) { hud_image(white_texture(), x, y, w, h, 0, 0, 1, 1, c); }

void hud_rect_fade(float x, float y, float w, float h, uint32_t rgb, int a0, int a1, bool horizontal) {
    const unsigned tex = white_texture();
    if (!batch_for(tex, Batch::Over)) return;
    const float xs[4] = {x, x + w, x + w, x}, ys[4] = {y, y, y + h, y + h};
    // Corners 0..3 clockwise from top left: horizontal fades start on the left (0, 3).
    const int al[4] = {a0, horizontal ? a1 : a0, a1, horizontal ? a0 : a1};
    const int order[6] = {0, 1, 2, 0, 2, 3};
    for (int k = 0; k < 6; ++k) {
        const int i = order[k];
        V& v = g_v[g_n++];
        v.x = xs[i];
        v.y = ys[i];
        v.u = 0.5f;
        v.v = 0.5f;
        v.c[0] = static_cast<uint8_t>(rgb >> 24);
        v.c[1] = static_cast<uint8_t>(rgb >> 16);
        v.c[2] = static_cast<uint8_t>(rgb >> 8);
        v.c[3] = static_cast<uint8_t>(al[i] < 0 ? 0 : al[i] > 255 ? 255 : al[i]);
    }
    g_b[g_nb - 1].count += 6;
}

void hud_line(float x0, float y0, float x1, float y1, float width, uint32_t c) {
    const float dx = x1 - x0, dy = y1 - y0, len = sqrtf(dx * dx + dy * dy);
    if (len < 0.5f) return;
    hud_image(white_texture(), (x0 + x1) * 0.5f - len * 0.5f, (y0 + y1) * 0.5f - width * 0.5f, len, width, 0, 0, 1, 1, c, atan2f(dy, dx));
}

void hud_pie(unsigned tex, float x, float y, float w, float h, float part, uint32_t c) {
    part = part < 0 ? 0 : part > 1 ? 1 : part;
    // The picture's edge as the hand passes it: straight up, then the corners at an eighth, three, five and seven, then up again.
    static const float kAt[6] = {0, 0.125f, 0.375f, 0.625f, 0.875f, 1.f};
    auto edge = [](float t, float* u, float* v) {
        const float a = t * 6.28318531f, sx = sinf(a), sy = -cosf(a), m = fmaxf(fabsf(sx), fabsf(sy));
        *u = 0.5f + 0.5f * sx / m;
        *v = 0.5f + 0.5f * sy / m;
    };
    for (int i = 0; i < 5 && part > kAt[i]; ++i) {
        if (!batch_for(tex, Batch::Over)) return;
        float u[6] = {0.5f}, v[6] = {0.5f};
        edge(kAt[i], &u[1], &v[1]);
        edge(part < kAt[i + 1] ? part : kAt[i + 1], &u[2], &v[2]);
        for (int k = 3; k < 6; ++k) u[k] = v[k] = 0.5f;  // the quad's other half is nothing (mark_cover counts in sixes)
        for (int k = 0; k < 6; ++k) {
            V& q = g_v[g_n++];
            q.x = x + u[k] * w;
            q.y = y + v[k] * h;
            q.u = u[k];
            q.v = v[k];
            q.c[0] = static_cast<uint8_t>(c >> 24);
            q.c[1] = static_cast<uint8_t>(c >> 16);
            q.c[2] = static_cast<uint8_t>(c >> 8);
            q.c[3] = static_cast<uint8_t>(c);
        }
        g_b[g_nb - 1].count += 6;
    }
}

void hud_icon(const HudIcon& ic, float x, float y, float w, float h, uint32_t c, float angle) {
    hud_image(ic.tex, x, y, w, h, ic.u0, ic.v0, ic.u1, ic.v1, c, angle);
}

float hud_text(const HudFont& f, float x, float y, uint32_t c, const char* s, bool shadow) {
    if (!f.ok()) return x;
    const float iw = 1.f / static_cast<float>(f.h.atlas_w), ih = 1.f / static_cast<float>(f.h.atlas_h);
    const float base = y + f.h.ascent;
    float end = x;
    for (int pass = shadow ? 0 : 1; pass < 2; ++pass) {
        const float off = pass == 0 ? 1.f : 0.f;
        const uint32_t col = pass == 0 ? (c & 0xFFu) : c;  // shadow: black, same alpha
        float pen = x;
        for (const char* p = s; *p;) {
            const vfnt::Glyph* g = f.find(next_cp(p));
            if (!g) continue;
            if (g->w && g->h) {
                const float gx = floorf(pen + g->left + 0.5f) + off, gy = floorf(base - g->top + 0.5f) + off;
                hud_image(f.tex, gx, gy, g->w, g->h, g->x * iw, g->y * ih, (g->x + g->w) * iw, (g->y + g->h) * ih, col);
            }
            pen += g->advance;
        }
        end = pen;
    }
    return end;
}

namespace {
// Which squares the frame's quads lie over. What can hardly be seen (a fade that is just beginning) does not count.
void mark_cover() {
    int batch = 0;
    for (int q = 0; q + 6 <= g_n; q += 6) {
        while (batch + 1 < g_nb && q >= g_b[batch + 1].first) ++batch;
        if (g_b[batch].kind == Batch::Glass) continue;  // hud_cover_around says it
        const V* v = g_v + q;
        float x0 = v[0].x, x1 = x0, y0 = v[0].y, y1 = y0;
        int alpha = 0;
        for (int k = 0; k < 6; ++k) {
            x0 = fminf(x0, v[k].x), x1 = fmaxf(x1, v[k].x);
            y0 = fminf(y0, v[k].y), y1 = fmaxf(y1, v[k].y);
            alpha = v[k].c[3] > alpha ? v[k].c[3] : alpha;
        }
        if (alpha < 8 || x1 <= 0.f || y1 <= 0.f || x0 >= 960.f || y0 >= 544.f) continue;
        const int a = x0 <= 0.f ? 0 : static_cast<int>(x0) >> 4, b = x1 >= 959.f ? 59 : static_cast<int>(x1) >> 4;
        const int c = y0 <= 0.f ? 0 : static_cast<int>(y0) >> 4, d = y1 >= 543.f ? 33 : static_cast<int>(y1) >> 4;
        const uint64_t row = (~0ull >> (63 - (b - a))) << a;
        for (int y = c; y <= d; ++y) g_cover[y] |= row;
    }
}
}  // namespace

void hud_take_cover(uint64_t rows[34]) {
    memcpy(rows, g_cover, sizeof g_cover);
    memset(g_cover, 0, sizeof g_cover);
}

void hud_end() {
    if (g_n > 0) {
        mark_cover();
        glEnable(GL_TEXTURE_2D);
        glEnableClientState(GL_VERTEX_ARRAY);
        glEnableClientState(GL_TEXTURE_COORD_ARRAY);
        glEnableClientState(GL_COLOR_ARRAY);
        glVertexPointer(2, GL_FLOAT, sizeof(V), &g_v[0].x);
        glTexCoordPointer(2, GL_FLOAT, sizeof(V), &g_v[0].u);
        glColorPointer(4, GL_UNSIGNED_BYTE, sizeof(V), &g_v[0].c[0]);
        for (int b = 0; b < g_nb; ++b) {
            glBindTexture(GL_TEXTURE_2D, g_b[b].tex);
            if (g_b[b].kind == Batch::Added) glBlendFunc(GL_SRC_ALPHA, GL_ONE);
            if (g_b[b].kind == Batch::Glass) glBlendFunc(GL_DST_COLOR, GL_SRC_COLOR);
            glDrawArrays(GL_TRIANGLES, g_b[b].first, g_b[b].count);
            if (g_b[b].kind != Batch::Over) glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        }
        glDisableClientState(GL_COLOR_ARRAY);
        glDisableClientState(GL_TEXTURE_COORD_ARRAY);
        glDisableClientState(GL_VERTEX_ARRAY);
        glBindTexture(GL_TEXTURE_2D, 0);
        glDisable(GL_TEXTURE_2D);
    }
    glDisable(GL_BLEND);
}

}  // namespace render
