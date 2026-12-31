// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// See post_effect.h.
#include "post_effect.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <vitaGL.h>

#include <vector>

#include "../platform/log.h"
#include "shader_cache.h"

namespace render {

namespace {

// The grid the last pass is drawn on: the edge's smooth step is worked out at its corners.
constexpr int kCellsX = 48, kCellsY = 28;
constexpr int kRows = 136;  // the quarter-size frame's
// Rows past the frame's top edge in the quarter-size targets (4 times as many in the full copy):
// they repeat the edge and are not shown. The emulator Vita3K leaves the last row of a target
// unwritten; with these it is never read. [Ours]
constexpr int kPad = 8;
constexpr int kFlatIndices = 12, kFlatCorners = 8;  // the small passes' two quads, before the grid

const char* kVsFlat = R"(
void main(
    float4 aPosition,
    float2 out vUv : TEXCOORD0,
    float4 out gl_Position : POSITION)
{
    gl_Position = float4(aPosition.xy, 0.0, 1.0);
    vUv = aPosition.zw;
}
)";

const char* kFsFill = R"(
float4 main(uniform float4 uColor) : COLOR
{
    return uColor;
}
)";

// The brightness of the average of 4 x 4 pixels ([SDK] Downsample's four taps between pixels).
const char* kFsLuma = R"(
float4 main(float2 vUv : TEXCOORD0, uniform sampler2D uTex, uniform float4 uStep) : COLOR
{
    float3 a = tex2D(uTex, vUv + uStep.xy).rgb;
    float3 b = tex2D(uTex, vUv + uStep.zy).rgb;
    float3 c = tex2D(uTex, vUv + uStep.xw).rgb;
    float3 d = tex2D(uTex, vUv + uStep.zw).rgb;
    float l = dot(a + b + c + d, float3(0.07475, 0.14675, 0.0285));
    return float4(l, l, l, 1.0);
}
)";

// [Bin] blurfilter_ps20b, $kernel 4: 13 taps.
const char* kFsBlur = R"(
float4 main(float2 vUv : TEXCOORD0, uniform sampler2D uTex, uniform float2 uStep) : COLOR
{
    float l = tex2D(uTex, vUv).r * 0.122765;
    l += (tex2D(uTex, vUv + uStep * 1.46456).r + tex2D(uTex, vUv - uStep * 1.46456).r) * 0.218677;
    l += (tex2D(uTex, vUv + uStep * 3.41791).r + tex2D(uTex, vUv - uStep * 3.41791).r) * 0.13774;
    l += (tex2D(uTex, vUv + uStep * 5.37269).r + tex2D(uTex, vUv - uStep * 5.37269).r) * 0.059928;
    l += (tex2D(uTex, vUv + uStep * 7.32959).r + tex2D(uTex, vUv - uStep * 7.32959).r) * 0.018004;
    l += (tex2D(uTex, vUv + uStep * 9.28917).r + tex2D(uTex, vUv - uStep * 9.28917).r) * 0.003733;
    l += (tex2D(uTex, vUv + uStep * 11.2519).r + tex2D(uTex, vUv - uStep * 11.2519).r) * 0.000534;
    return float4(l, l, l, 1.0);
}
)";

// uRange: contrast, edge, start, 1 / (end - start). uK: blur, 1 - fade, the table's weight.
const char* kVs = R"(
void main(
    float4 aPosition,
    uniform float4 uRange,
    uniform float4 uK,
    float2 out vUv : TEXCOORD0,
    float3 out vK : TEXCOORD1,
    float4 out gl_Position : POSITION)
{
    gl_Position = float4(aPosition.xy, 0.0, 1.0);
    vUv = aPosition.zw;
    float t = saturate((length(aPosition.xy) - uRange.z) * uRange.w);
    t = t * t * (3.0 - 2.0 * t);
    vK = float3(lerp(uRange.x, uRange.y, t), t * uK.x, uK.y);
}
)";

#define PE_IN                                                                                        \
    "float4 main(float2 vUv : TEXCOORD0, float3 vK : TEXCOORD1, uniform sampler2D uFrame,\n"          \
    "            uniform sampler2D uSmall"
#define PE_IN_LUT ", uniform sampler2D uLut, uniform float4 uK"
#define PE_IN_BILE ", uniform sampler2D uBile, uniform float uTop"
#define PE_READ                                                                                      \
    ") : COLOR\n{\n"                                                                                 \
    "    float3 c = tex2D(uFrame, vUv).rgb;\n"                                                        \
    "    float b = tex2D(uSmall, vUv).r;\n"
#define PE_READ_BILE                                                                                 \
    ") : COLOR\n{\n"                                                                                 \
    "    float3 m = tex2D(uBile, vUv).rgb;\n"                                                         \
    "    float2 p = abs(vUv + float2(0.22, -0.22 * uTop) * (m.rg - 0.5));\n"                          \
    "    p = min(p, float2(2.0, 2.0 * uTop) - p);\n"                                                 \
    "    float3 c = tex2D(uFrame, p).rgb;\n"                                                          \
    "    float b = tex2D(uSmall, p).r;\n"                                                             \
    "    float3 tint = float3(0.675, 0.735, 0.0) - float3(0.076, 0.089, 0.0) * m.b;\n"               \
    "    c *= m.b * (tint - 1.0) + 1.0;\n"                                                           \
    "    c += m.b * (tint * b - c);\n"
#define PE_CONTRAST                                                                                  \
    "    float d = vK.x * (dot(c, float3(0.299, 0.587, 0.114)) - b);\n"                               \
    "    d = max(d, step(0.0, vK.x) - 1.0);\n"                                                        \
    "    c += d;\n"                                                                                  \
    "    c += vK.y * (b - c);\n"
// The table as 32 squares side by side: read in the two nearest and mixed.
#define PE_LUT                                                                                       \
    "    c = saturate(c);\n"                                                                          \
    "    float z = c.b * 31.0;\n    float zf = frac(z);\n"                                             \
    "    float2 q = float2((c.r * 31.0 + 0.5 + (z - zf) * 32.0) / 1024.0, (c.g * 31.0 + 0.5) / 32.0);\n" \
    "    float3 l0 = tex2D(uLut, q).rgb;\n    float3 l1 = tex2D(uLut, q + float2(0.03125, 0.0)).rgb;\n" \
    "    c += uK.z * (l0 + (l1 - l0) * zf - c);\n"
#define PE_OUT "    return float4(c * vK.z, 1.0);\n}\n"

const char* kFs[2][2] = {
    {PE_IN PE_READ PE_CONTRAST PE_OUT, PE_IN PE_IN_LUT PE_READ PE_CONTRAST PE_LUT PE_OUT},
    {PE_IN PE_IN_BILE PE_READ_BILE PE_CONTRAST PE_OUT, PE_IN PE_IN_BILE PE_IN_LUT PE_READ_BILE PE_CONTRAST PE_LUT PE_OUT},
};

// v1.0.6 In a Boomer's bile and nothing else, which is how it mostly is: the same with what does not act left out
// (no table, no blur, no fade, one contrast, not above 0), at half precision: 20 instructions a pixel instead of 33.
// uPush: the push across and up, twice the picture's width and height.
const char* kVsBile = R"(
void main(
    float4 aPosition,
    uniform float4 uPush,
    float2 out vUv : TEXCOORD0,
    float2 out vAt : TEXCOORD1,
    float4 out gl_Position : POSITION)
{
    gl_Position = float4(aPosition.xy, 0.0, 1.0);
    vUv = aPosition.zw;
    vAt = aPosition.zw - 0.5 * uPush.xy;
}
)";
const char* kFsBile = R"(
half4 main(float2 vUv : TEXCOORD0, float2 vAt : TEXCOORD1, uniform sampler2D uFrame, uniform sampler2D uSmall, uniform sampler2D uBile,
           uniform float4 uPush, uniform float4 uK) : COLOR
{
    half3 m = tex2D(uBile, vUv).rgb;
    float2 p = abs(vAt + uPush.xy * m.rg);
    p = min(p, uPush.zw - p);
    half3 c = tex2D(uFrame, p).rgb;
    half b = tex2D(uSmall, p).r;
    half3 tint = half3(0.675h, 0.735h, 0.0h) - half3(0.076h, 0.089h, 0.0h) * m.b;
    c *= m.b * (tint - 1.0h) + 1.0h;
    c += m.b * (tint * b - c);
    c += half(uK.x) * (dot(c, half3(0.299h, 0.587h, 0.114h)) - b);
    return half4(c, 1.0h);
}
)";

// v1.1.0 The colour table and nothing else.
const char* kFsTable = R"(
float4 main(float2 vUv : TEXCOORD0, uniform sampler2D uFrame, uniform sampler2D uLut) : COLOR
{
    float3 c = tex2D(uFrame, vUv).rgb;
    float z = c.b * 31.0;
    float zf = frac(z);
    float2 q = float2((c.r * 31.0 + 0.5 + (z - zf) * 32.0) / 1024.0, (c.g * 31.0 + 0.5) / 32.0);
    float3 l0 = tex2D(uLut, q).rgb;
    float3 l1 = tex2D(uLut, q + float2(0.03125, 0.0)).rgb;
    return float4(l0 + (l1 - l0) * zf, 1.0);
}
)";

constexpr size_t kTableBytes = 32 * 32 * 32 * 3;
// A table of the game's: red fastest, blue slowest, three bytes an entry.
bool read_table(const char* dir, const char* name, std::vector<uint8_t>* raw) {
    char path[256];
    snprintf(path, sizeof path, "%s/textures/effects/%s.raw", dir, name);
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    raw->resize(kTableBytes);
    const bool read = fread(raw->data(), 1, raw->size(), f) == raw->size();
    fclose(f);
    if (!read) raw->clear();
    return read;
}
void table_texture(unsigned* tex, const uint8_t* px) {
    const bool made = *tex != 0;
    if (!made) glGenTextures(1, tex);
    glBindTexture(GL_TEXTURE_2D, *tex);
    if (made) {
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 1024, 32, GL_RGBA, GL_UNSIGNED_BYTE, px);
    } else {
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1024, 32, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    glBindTexture(GL_TEXTURE_2D, 0);
}

unsigned link(unsigned vs, unsigned fs, const char* what) {
    if (!vs || !fs) return 0;
    const GLuint p = glCreateProgram();
    glAttachShader(p, vs);
    glAttachShader(p, fs);
    glBindAttribLocation(p, 0, "aPosition");
    glLinkProgram(p);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (ok) return p;
    LOGI("%s program link failed", what);
    glDeleteProgram(p);
    return 0;
}

}  // namespace

bool PostEffect::make(Target& t, int w, int h) {
    if (t.tex && t.w == w && t.h == h) return true;
    if (!t.tex) glGenTextures(1, &t.tex);
    glBindTexture(GL_TEXTURE_2D, t.tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    if (!t.fbo) glGenFramebuffers(1, &t.fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, t.fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t.tex, 0);
    const bool ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glBindTexture(GL_TEXTURE_2D, 0);
    t.w = w;
    t.h = h;
    return ok;
}

bool PostEffect::init(const char* data_dir) {
    const unsigned vs = compile_shader(GL_CG_VERTEX_SHADER_EXT, kVs, "screen effect vertex"),
                   flat = compile_shader(GL_CG_VERTEX_SHADER_EXT, kVsFlat, "small pass vertex");
    luma_ = link(flat, compile_shader(GL_CG_FRAGMENT_SHADER_EXT, kFsLuma, "brightness fragment"), "brightness");
    blur_ = link(flat, compile_shader(GL_CG_FRAGMENT_SHADER_EXT, kFsBlur, "blur fragment"), "blur");
    fill_ = link(flat, compile_shader(GL_CG_FRAGMENT_SHADER_EXT, kFsFill, "fill fragment"), "fill");
    bool ok = luma_ && blur_ && fill_;
    if (ok) {
        luma_tex_ = glGetUniformLocation(luma_, "uTex");
        luma_step_ = glGetUniformLocation(luma_, "uStep");
        blur_tex_ = glGetUniformLocation(blur_, "uTex");
        blur_step_ = glGetUniformLocation(blur_, "uStep");
        fill_color_ = glGetUniformLocation(fill_, "uColor");
    }
    for (int b = 0; b < 2 && ok; ++b)
        for (int l = 0; l < 2 && ok; ++l) {
            Prog& p = prog_[b][l];
            p.id = link(vs, compile_shader(GL_CG_FRAGMENT_SHADER_EXT, kFs[b][l], "screen effect fragment"), "screen effect");
            ok = p.id != 0;
            if (!ok) break;
            p.frame = glGetUniformLocation(p.id, "uFrame");
            p.small = glGetUniformLocation(p.id, "uSmall");
            p.lut = glGetUniformLocation(p.id, "uLut");
            p.bile = glGetUniformLocation(p.id, "uBile");
            p.range = glGetUniformLocation(p.id, "uRange");
            p.k = glGetUniformLocation(p.id, "uK");
            p.top = glGetUniformLocation(p.id, "uTop");
        }
    if (!ok) {
        LOGI("screen effects: unavailable (a program did not build)");
        return false;
    }
    if (Prog& p = bile_only_; (p.id = link(compile_shader(GL_CG_VERTEX_SHADER_EXT, kVsBile, "bile vertex"), compile_shader(GL_CG_FRAGMENT_SHADER_EXT, kFsBile, "bile fragment"), "bile")) != 0) {
        p.frame = glGetUniformLocation(p.id, "uFrame");
        p.small = glGetUniformLocation(p.id, "uSmall");
        p.bile = glGetUniformLocation(p.id, "uBile");
        p.k = glGetUniformLocation(p.id, "uK");
        p.push = glGetUniformLocation(p.id, "uPush");
    }
    if (Prog& p = table_only_; (p.id = link(flat, compile_shader(GL_CG_FRAGMENT_SHADER_EXT, kFsTable, "colour table fragment"), "colour table")) != 0) {
        p.frame = glGetUniformLocation(p.id, "uFrame");
        p.lut = glGetUniformLocation(p.id, "uLut");
    }
    // x, y and what is read there. The small passes: the frame, and the rows past its top edge,
    // which read what the last row reads. Then the grid. `top_`: how far up the frame reaches in
    // the targets.
    const float rows = static_cast<float>(kRows), all = rows + kPad;
    top_ = rows / all;
    const float edge = 2.f * top_ - 1.f, last = (rows - 0.5f) / all;
    std::vector<float> xy = {-1, -1, 0, 0,   1, -1, 1, 0,   1, edge, 1, top_, -1, edge, 0, top_,
                             -1, edge, 0, last, 1, edge, 1, last, 1, 1, 1, last, -1, 1, 0, last};
    std::vector<uint16_t> idx = {0, 1, 2, 0, 2, 3, 4, 5, 6, 4, 6, 7};
    for (int y = 0; y <= kCellsY; ++y)
        for (int x = 0; x <= kCellsX; ++x) {
            const float fx = static_cast<float>(x) / kCellsX, fy = static_cast<float>(y) / kCellsY;
            const float c[4] = {-1.f + 2.f * fx, -1.f + 2.f * fy, fx, fy * top_};
            xy.insert(xy.end(), c, c + 4);
        }
    for (int y = 0; y < kCellsY; ++y)
        for (int x = 0; x < kCellsX; ++x) {
            const uint16_t a = static_cast<uint16_t>(kFlatCorners + y * (kCellsX + 1) + x), c = static_cast<uint16_t>(a + kCellsX + 1);
            const uint16_t q[6] = {a, static_cast<uint16_t>(a + 1), static_cast<uint16_t>(c + 1), a, static_cast<uint16_t>(c + 1), c};
            idx.insert(idx.end(), q, q + 6);
        }
    indices_ = static_cast<int>(idx.size());
    glGenBuffers(1, &vbo_);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(xy.size() * sizeof(float)), xy.data(), GL_STATIC_DRAW);
    glGenBuffers(1, &ibo_);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo_);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(idx.size() * 2), idx.data(), GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);

    // The colour table: red fastest, blue slowest, three bytes an entry.
    snprintf(dir_, sizeof dir_, "%s", data_dir);
    if (std::vector<uint8_t> raw; read_table(data_dir, "thirdstrike", &raw)) {
        std::vector<uint8_t> px(1024 * 32 * 4);
        for (int b = 0; b < 32; ++b)
            for (int g = 0; g < 32; ++g)
                for (int r = 0; r < 32; ++r) {
                    uint8_t* o = &px[static_cast<size_t>((g * 1024 + b * 32 + r) * 4)];
                    memcpy(o, &raw[static_cast<size_t>((r + 32 * (g + 32 * b)) * 3)], 3);
                    o[3] = 255;
                }
        table_texture(&lut_, px.data());
    }
    ready_ = true;
    LOGI("screen effects: ready; the last life's colours %s", lut_ ? "loaded" : "missing (textures/effects/thirdstrike.raw: run the converter's menu and HUD step again)");
    return true;
}

bool PostEffect::targets(int w, int h) {
    if (failed_) return false;
    if (h == kRows * 4 && make(full_, w, h + 4 * kPad) && make(small_[0], w / 4, kRows + kPad) && make(small_[1], w / 4, kRows + kPad)) return true;
    failed_ = true;
    LOGI("screen effects: no memory for the frame's copy; not drawn");
    return false;
}

bool PostEffect::begin_bile(int w, int h, float proj[16]) {
    if (!ready_ || failed_ || h != kRows * 4 || !make(bile_, w / 4, kRows + kPad)) return false;
    glBindFramebuffer(GL_FRAMEBUFFER, bile_.fbo);
    glViewport(0, 0, bile_.w, bile_.h);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glDepthMask(GL_FALSE);
    glUseProgram(fill_);
    glUniform4f(fill_color_, 0.5f, 0.5f, 0.f, 1.f);  // [Data] dev/blurfiltery_nohdr_clear.vmt $clearcolor
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo_);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 16, nullptr);
    glDrawElements(GL_TRIANGLES, kFlatIndices, GL_UNSIGNED_SHORT, nullptr);
    glDisableVertexAttribArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    glDepthFunc(GL_ALWAYS);
    // [Bin] 0x1036d060: seen straight on, 100 units to each border of the screen.
    memset(proj, 0, 16 * sizeof(float));
    proj[0] = 0.01f;
    proj[5] = 0.01f * top_;
    proj[10] = -0.01f;
    proj[13] = top_ - 1.f;
    proj[15] = 1.f;
    return true;
}

void PostEffect::end_bile(int w, int h) {
    glDepthFunc(GL_LESS);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, w, h);
}

void PostEffect::copy(int w, int h) {
    glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, full_.fbo);
    // [vitaGL source] the place to copy to counts from a target's top edge, not its bottom: the
    // frame under the spare rows, then its first row stretched over those.
    glBlitFramebuffer(0, 0, w, h, 0, 4 * kPad, w, h + 4 * kPad, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glBlitFramebuffer(0, h - 1, w, h, 0, 0, w, 4 * kPad, GL_COLOR_BUFFER_BIT, GL_NEAREST);
}

unsigned PostEffect::scene(int w, int h, float* top) {
    if (!ready_ || !targets(w, h)) return 0;
    copy(w, h);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, w, h);
    *top = top_;
    return full_.tex;
}

void PostEffect::see_as(Sight s) {
    const float to[2] = {s == Sight::Infected ? 1.f : 0.f, s == Sight::Ghost ? 1.f : 0.f};
    if (s != Sight::Survivors && !sight_read_) {
        sight_read_ = true;
        const bool a = read_table(dir_, "infected", &sight_[0]), b = read_table(dir_, "ghost", &sight_[1]);
        LOGI("screen effects: the infected's colours %s, a ghost's %s%s", a ? "loaded" : "missing", b ? "loaded" : "missing",
             a && b ? "" : " (run the converter's menu and HUD step again)");
    }
    for (int k = 0; k < 2; ++k) {
        float& w = sight_w_[k];
        if (sight_[k].empty() || !ready_ || !table_only_.id) w = 0;
        else if (w < to[k]) w = fminf(w + 0.1f, 1.f);
        else if (w > to[k]) w = fmaxf(w - 0.1f, 0.f);
        if (w < 0.001f) w = 0;
        if (w > 0.999f) w = 1;
    }
    if (!coloured() || (mixed_w_[0] == sight_w_[0] && mixed_w_[1] == sight_w_[1])) return;
    memcpy(mixed_w_, sight_w_, sizeof mixed_w_);
    const int wa = static_cast<int>(sight_w_[0] * 256.f + 0.5f), wb = static_cast<int>(sight_w_[1] * 256.f + 0.5f), own = 256 - wa - wb;
    static const uint8_t none[kTableBytes] = {};
    const uint8_t* const ta = sight_[0].empty() ? none : sight_[0].data();
    const uint8_t* const tb = sight_[1].empty() ? none : sight_[1].data();
    std::vector<uint8_t> px(1024 * 32 * 4);
    for (int b = 0; b < 32; ++b)
        for (int g = 0; g < 32; ++g)
            for (int r = 0; r < 32; ++r) {
                uint8_t* o = &px[static_cast<size_t>((g * 1024 + b * 32 + r) * 4)];
                const size_t at = static_cast<size_t>((r + 32 * (g + 32 * b)) * 3);
                const int c[3] = {r * 255 / 31, g * 255 / 31, b * 255 / 31};
                for (int k = 0; k < 3; ++k) {
                    const int m = (c[k] * own + ta[at + static_cast<size_t>(k)] * wa + tb[at + static_cast<size_t>(k)] * wb + 128) >> 8;
                    o[k] = static_cast<uint8_t>(m < 0 ? 0 : m > 255 ? 255 : m);
                }
                o[3] = 255;
            }
    table_texture(&mix_, px.data());
}

void PostEffect::apply_colours(int w, int h) {
    if (!ready_ || !coloured() || !mix_ || !targets(w, h)) return;
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glDepthMask(GL_FALSE);
    copy(w, h);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, w, h);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo_);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 16, nullptr);
    glUseProgram(table_only_.id);
    glUniform1i(table_only_.frame, 0);
    glUniform1i(table_only_.lut, 1);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, mix_);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, full_.tex);
    glDrawElements(GL_TRIANGLES, indices_ - kFlatIndices, GL_UNSIGNED_SHORT, reinterpret_cast<const void*>(static_cast<uintptr_t>(kFlatIndices * 2)));
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glDisableVertexAttribArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    glDepthMask(GL_TRUE);
    glUseProgram(0);
}

void PostEffect::apply(const screenfx::Values& v, float colours, bool bile, int w, int h) {
    if (!ready_ || !targets(w, h)) return;
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glDepthMask(GL_FALSE);
    copy(w, h);

    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo_);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 16, nullptr);
    glActiveTexture(GL_TEXTURE0);
    // The brightness at a quarter of each side, blurred across, then down.
    const float sw = static_cast<float>(small_[0].w), sh = static_cast<float>(small_[0].h);
    glBindFramebuffer(GL_FRAMEBUFFER, small_[0].fbo);
    glViewport(0, 0, small_[0].w, small_[0].h);
    glUseProgram(luma_);
    glUniform1i(luma_tex_, 0);
    glUniform4f(luma_step_, -1.f / static_cast<float>(full_.w), -1.f / static_cast<float>(full_.h), 1.f / static_cast<float>(full_.w), 1.f / static_cast<float>(full_.h));
    glBindTexture(GL_TEXTURE_2D, full_.tex);
    glDrawElements(GL_TRIANGLES, kFlatIndices, GL_UNSIGNED_SHORT, nullptr);
    glUseProgram(blur_);
    glUniform1i(blur_tex_, 0);
    for (int pass = 0; pass < 2; ++pass) {
        glBindFramebuffer(GL_FRAMEBUFFER, small_[1 - pass].fbo);
        glViewport(0, 0, small_[0].w, small_[0].h);
        glUniform2f(blur_step_, pass == 0 ? 1.f / sw : 0.f, pass == 0 ? 0.f : 1.f / sh);
        glBindTexture(GL_TEXTURE_2D, small_[pass].tex);
        glDrawElements(GL_TRIANGLES, kFlatIndices, GL_UNSIGNED_SHORT, nullptr);
    }

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, w, h);
    const unsigned lut = coloured() && mix_ ? mix_ : lut_;  // v1.1.0 the infected's sight has its weights in its table
    if (lut == mix_ && mix_ && coloured()) colours = 1.f;
    const bool table = colours > 0.f && lut;
    const bool only = !long_ && bile && bile_.tex && bile_only_.id && !table && v.blur == 0.f && v.fade == 0.f && v.contrast == v.edge && v.contrast <= 0.f && v.contrast > -0.75f;
    const Prog& p = only ? bile_only_ : prog_[bile && bile_.tex ? 1 : 0][table ? 1 : 0];
    glUseProgram(p.id);
    glUniform1i(p.frame, 0);
    glUniform1i(p.small, 1);
    if (p.lut != -1) glUniform1i(p.lut, 2);
    if (p.bile != -1) glUniform1i(p.bile, 3);
    if (p.top != -1) glUniform1f(p.top, top_);
    if (only) {
        glUniform4f(p.push, 0.22f, -0.22f * top_, 2.f, 2.f * top_);
        glUniform4f(p.k, v.contrast, 0.f, 0.f, 0.f);
    } else {
        glUniform4f(p.range, v.contrast, v.edge, v.start, v.end > v.start ? 1.f / (v.end - v.start) : 1e6f);
        glUniform4f(p.k, v.blur, 1.f - v.fade, table ? colours : 0.f, 0.f);
    }
    if (p.bile != -1) {
        glActiveTexture(GL_TEXTURE3);
        glBindTexture(GL_TEXTURE_2D, bile_.tex);
    }
    if (p.lut != -1) {
        glActiveTexture(GL_TEXTURE2);
        glBindTexture(GL_TEXTURE_2D, lut);
    }
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, small_[0].tex);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, full_.tex);
    glDrawElements(GL_TRIANGLES, indices_ - kFlatIndices, GL_UNSIGNED_SHORT, reinterpret_cast<const void*>(static_cast<uintptr_t>(kFlatIndices * 2)));

    for (int t = 3; t >= 0; --t) {
        glActiveTexture(static_cast<GLenum>(GL_TEXTURE0 + t));
        glBindTexture(GL_TEXTURE_2D, 0);
    }
    glDisableVertexAttribArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    glDepthMask(GL_TRUE);
    glUseProgram(0);
}

}  // namespace render
