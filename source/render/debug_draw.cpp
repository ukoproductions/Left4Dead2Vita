#include "debug_draw.h"

#include <stdarg.h>
#include <stdio.h>
#include <vitaGL.h>

#include "font3x5.h"

namespace render {

namespace {

// All overlay geometry for a frame is accumulated here and drawn with ONE glDrawArrays in
// debug_end(). (The first version issued glBegin/glVertex per font pixel: ~24k immediate-
// mode vertices per frame, which ran at ~15 fps in Vita3K.)
struct V {
    float x, y;
    uint8_t c[4];
};
constexpr int kMaxVerts = 6 * 12000;  // 12k quads as triangle pairs
V g_verts[kMaxVerts];
int g_count = 0;
int g_dropped = 0;

void quad(float x, float y, float w, float h, uint32_t c) {
    if (g_count + 6 > kMaxVerts) { ++g_dropped; return; }
    const uint8_t col[4] = {static_cast<uint8_t>(c >> 24), static_cast<uint8_t>(c >> 16), static_cast<uint8_t>(c >> 8),
                            static_cast<uint8_t>(c)};
    const float xs[6] = {x, x + w, x + w, x, x + w, x};
    const float ys[6] = {y, y, y + h, y, y + h, y + h};
    for (int i = 0; i < 6; ++i) {
        V& v = g_verts[g_count++];
        v.x = xs[i];
        v.y = ys[i];
        v.c[0] = col[0]; v.c[1] = col[1]; v.c[2] = col[2]; v.c[3] = col[3];
    }
}

}  // namespace

void debug_begin(int screen_w, int screen_h) {
    g_count = 0;
    g_dropped = 0;
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_TEXTURE_2D);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0, screen_w, screen_h, 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
}

void debug_rect(float x, float y, float w, float h, uint32_t c) { quad(x, y, w, h, c); }

float debug_text(float x, float y, float s, uint32_t c, const char* text) {
    const float x0 = x;
    float end_x = x;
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
            const font3x5::Glyph& g = font3x5::glyph(*p);
            for (int gy = 0; gy < font3x5::kHeight; ++gy) {
                // Merge horizontal runs of set pixels into one quad.
                int gx = 0;
                while (gx < font3x5::kWidth) {
                    if (!font3x5::pixel(g, gx, gy)) { ++gx; continue; }
                    int run = 1;
                    while (gx + run < font3x5::kWidth && font3x5::pixel(g, gx + run, gy)) ++run;
                    quad(px + gx * s + off, py + gy * s + off, run * s, s, col);
                    gx += run;
                }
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
        glEnableClientState(GL_VERTEX_ARRAY);
        glEnableClientState(GL_COLOR_ARRAY);
        glVertexPointer(2, GL_FLOAT, sizeof(V), &g_verts[0].x);
        glColorPointer(4, GL_UNSIGNED_BYTE, sizeof(V), &g_verts[0].c[0]);
        glDrawArrays(GL_TRIANGLES, 0, g_count);
        glDisableClientState(GL_COLOR_ARRAY);
        glDisableClientState(GL_VERTEX_ARRAY);
    }
    glDisable(GL_BLEND);
}

int debug_vertex_count() { return g_count; }

}  // namespace render
