// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "debug_draw.h"

#include <stdarg.h>
#include <stdio.h>
#include <vitaGL.h>

#include "font3x5.h"

namespace render {

namespace {

// All overlay geometry for a frame is accumulated here and drawn with ONE glDrawArrays in
// debug_end(). Text uses a small font texture: one quad per character (plus one for its
// shadow). Task 10: the previous version emitted one untextured quad per run of font pixels,
// ~10x the vertices, which vitaGL's fixed-function path copied and processed every frame.
// Rectangles use the atlas's solid white texel, so text and rects share the one draw.
struct V {
    float x, y;
    float u, v;
    uint8_t c[4];
};
constexpr int kMaxVerts = 6 * 4000;  // 4k quads as triangle pairs
V g_verts[kMaxVerts];
int g_count = 0;
int g_dropped = 0;

// Atlas: 16 columns x 4 rows of 4x8 texel cells (glyph in the top-left 3x5), 64x32 RGBA.
constexpr int kAtlasW = 64, kAtlasH = 32, kCols = 16, kCellW = 4, kCellH = 8;
GLuint g_atlas = 0;
int8_t g_glyph_index[128];  // ASCII -> glyph table index
constexpr float kWhiteU = (kAtlasW - 0.5f) / kAtlasW, kWhiteV = (kAtlasH - 0.5f) / kAtlasH;

void build_atlas() {
    static_assert(font3x5::kGlyphCount <= kCols * (kAtlasH / kCellH) - 1, "font atlas too small");
    static uint8_t px[kAtlasW * kAtlasH * 4];
    for (int i = 0; i < kAtlasW * kAtlasH; ++i) {
        px[i * 4 + 0] = px[i * 4 + 1] = px[i * 4 + 2] = 255;
        px[i * 4 + 3] = 0;
    }
    for (int gi = 0; gi < font3x5::kGlyphCount; ++gi) {
        const int cx = (gi % kCols) * kCellW, cy = (gi / kCols) * kCellH;
        for (int y = 0; y < font3x5::kHeight; ++y)
            for (int x = 0; x < font3x5::kWidth; ++x)
                if (font3x5::pixel(font3x5::kGlyphs[gi], x, y)) px[((cy + y) * kAtlasW + cx + x) * 4 + 3] = 255;
    }
    px[(kAtlasW * kAtlasH - 1) * 4 + 3] = 255;  // solid texel (bottom-right) for rectangles
    for (int c = 0; c < 128; ++c) {
        const font3x5::Glyph& g = font3x5::glyph(static_cast<char>(c));
        g_glyph_index[c] = static_cast<int8_t>(&g - font3x5::kGlyphs);
    }
    glGenTextures(1, &g_atlas);
    glBindTexture(GL_TEXTURE_2D, g_atlas);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, kAtlasW, kAtlasH, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    glBindTexture(GL_TEXTURE_2D, 0);
}

void quad(float x, float y, float w, float h, float u0, float v0, float u1, float v1, uint32_t c) {
    if (g_count + 6 > kMaxVerts) { ++g_dropped; return; }
    const uint8_t col[4] = {static_cast<uint8_t>(c >> 24), static_cast<uint8_t>(c >> 16), static_cast<uint8_t>(c >> 8),
                            static_cast<uint8_t>(c)};
    const float xs[6] = {x, x + w, x + w, x, x + w, x};
    const float ys[6] = {y, y, y + h, y, y + h, y + h};
    const float us[6] = {u0, u1, u1, u0, u1, u0};
    const float vs[6] = {v0, v0, v1, v0, v1, v1};
    for (int i = 0; i < 6; ++i) {
        V& v = g_verts[g_count++];
        v.x = xs[i];
        v.y = ys[i];
        v.u = us[i];
        v.v = vs[i];
        v.c[0] = col[0]; v.c[1] = col[1]; v.c[2] = col[2]; v.c[3] = col[3];
    }
}

}  // namespace

void debug_begin(int screen_w, int screen_h) {
    if (!g_atlas) build_atlas();
    g_count = 0;
    g_dropped = 0;
    // Fixed function from client arrays, whatever the renderers before left bound.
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

void debug_rect(float x, float y, float w, float h, uint32_t c) { quad(x, y, w, h, kWhiteU, kWhiteV, kWhiteU, kWhiteV, c); }

float debug_text(float x, float y, float s, uint32_t c, const char* text) {
    const float x0 = x;
    float end_x = x;
    const float gw = font3x5::kWidth * s, gh = font3x5::kHeight * s;
    const float du = static_cast<float>(font3x5::kWidth) / kAtlasW, dv = static_cast<float>(font3x5::kHeight) / kAtlasH;
    for (int pass = 0; pass < 2; ++pass) {  // shadow, then colour
        const uint32_t col = pass == 0 ? rgba(0, 0, 0, 200) : c;
        const float off = pass == 0 ? s * 0.5f : 0.f;
        float px = x0, py = y;
        for (const char* p = text; *p; ++p) {
            if (*p == '\n') {
                px = x0;
                py += font3x5::kLineHeight * s;
                continue;
            }
            const unsigned ch = static_cast<unsigned char>(*p);
            if (ch != ' ') {
                const int gi = g_glyph_index[ch < 128 ? ch : '?'];
                const float u0 = static_cast<float>((gi % kCols) * kCellW) / kAtlasW;
                const float v0 = static_cast<float>((gi / kCols) * kCellH) / kAtlasH;
                quad(px + off, py + off, gw, gh, u0, v0, u0 + du, v0 + dv, col);
            }
            px += font3x5::kAdvance * s;
        }
        end_x = px;
    }
    return end_x;
}

float debug_textf(float x, float y, float s, uint32_t c, const char* fmt, ...) {
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    return debug_text(x, y, s, c, buf);
}

void debug_end() {
    if (g_count > 0) {
        glEnable(GL_TEXTURE_2D);
        glBindTexture(GL_TEXTURE_2D, g_atlas);
        glEnableClientState(GL_VERTEX_ARRAY);
        glEnableClientState(GL_TEXTURE_COORD_ARRAY);
        glEnableClientState(GL_COLOR_ARRAY);
        glVertexPointer(2, GL_FLOAT, sizeof(V), &g_verts[0].x);
        glTexCoordPointer(2, GL_FLOAT, sizeof(V), &g_verts[0].u);
        glColorPointer(4, GL_UNSIGNED_BYTE, sizeof(V), &g_verts[0].c[0]);
        glDrawArrays(GL_TRIANGLES, 0, g_count);
        glDisableClientState(GL_COLOR_ARRAY);
        glDisableClientState(GL_TEXTURE_COORD_ARRAY);
        glDisableClientState(GL_VERTEX_ARRAY);
        glBindTexture(GL_TEXTURE_2D, 0);
        glDisable(GL_TEXTURE_2D);
    }
    glDisable(GL_BLEND);
}

int debug_vertex_count() { return g_count; }

}  // namespace render
