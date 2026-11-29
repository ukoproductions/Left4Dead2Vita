#include "world_renderer.h"

#include <math.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <vitaGL.h>

#include "../platform/log.h"

namespace render {

namespace {

// CG shaders (vitaGL compiles them at runtime through libshacccg). Matrices are uploaded
// column-major with transpose = GL_FALSE and applied as mul(v, M), as in vitaGL's samples.
// uMode: 0 = textured, 1 = flat colour lit, 2 = normals, 3 = flat colour (chunk) lit.
// In non-textured modes the white 1x1 texture is bound, so one shader covers all modes.
const char* kVertexShader = R"(
void main(
    float3 aPosition,
    float2 aTexCoord,
    float3 aNormal,
    uniform float4x4 uMVP,
    uniform float4 uColor,
    uniform float uMode,
    uniform float3 uLight,
    float4 out gl_Position : POSITION,
    float4 out vColor : COLOR,
    float2 out vTex : TEXCOORD0)
{
    float3 n = normalize(aNormal);
    float lit = 0.45 + 0.55 * (0.5 + 0.5 * dot(n, uLight));
    float4 c = float4(uColor.rgb * lit, uColor.a);
    if (uMode > 1.5 && uMode < 2.5) c = float4(n * 0.5 + 0.5, 1.0);
    vColor = c;
    vTex = aTexCoord;
    gl_Position = mul(float4(aPosition, 1.0), uMVP);
}
)";

const char* kFragmentShader = R"(
float4 main(
    float4 vColor : COLOR,
    float2 vTex : TEXCOORD0,
    uniform sampler2D uTex,
    uniform float uAlphaTest) : COLOR
{
    float4 t = tex2D(uTex, vTex);
    if (uAlphaTest > 0.5 && t.a < 0.5) discard;
    return float4(t.rgb * vColor.rgb, t.a * vColor.a);
}
)";

GLuint compile(GLenum type, const char* src, const char* what) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char msg[512] = {};
        glGetShaderInfoLog(s, sizeof msg, nullptr, msg);
        LOGI("%s shader compile failed: %s", what, msg);
        glDeleteShader(s);
        return 0;
    }
    return s;
}

// Distinct colour per chunk index (golden-ratio hue walk).
void chunk_color(uint32_t i, float out[4]) {
    float h = fmodf(i * 0.61803398875f, 1.f) * 6.f;
    const float x = 1.f - fabsf(fmodf(h, 2.f) - 1.f);
    float r = 0, g = 0, b = 0;
    if (h < 1) { r = 1; g = x; } else if (h < 2) { r = x; g = 1; } else if (h < 3) { g = 1; b = x; }
    else if (h < 4) { g = x; b = 1; } else if (h < 5) { r = x; b = 1; } else { r = 1; b = x; }
    out[0] = 0.25f + 0.7f * r; out[1] = 0.25f + 0.7f * g; out[2] = 0.25f + 0.7f * b; out[3] = 1.f;
}

}  // namespace

const char* shade_mode_name(ShadeMode m) {
    switch (m) {
        case ShadeMode::Textured: return "TEXTURED";
        case ShadeMode::MaterialLit: return "MATERIAL";
        case ShadeMode::Normals: return "NORMALS";
        case ShadeMode::Chunks: return "CHUNKS";
        default: return "?";
    }
}

bool WorldRenderer::init() {
    const GLuint vs = compile(GL_CG_VERTEX_SHADER_EXT, kVertexShader, "vertex");
    const GLuint fs = compile(GL_CG_FRAGMENT_SHADER_EXT, kFragmentShader, "fragment");
    if (!vs || !fs) return false;
    program_ = glCreateProgram();
    glAttachShader(program_, vs);
    glAttachShader(program_, fs);
    glBindAttribLocation(program_, 0, "aPosition");
    glBindAttribLocation(program_, 1, "aTexCoord");
    glBindAttribLocation(program_, 2, "aNormal");
    glLinkProgram(program_);
    GLint ok = 0;
    glGetProgramiv(program_, GL_LINK_STATUS, &ok);
    if (!ok) {
        LOGI("world program link failed");
        return false;
    }
    u_mvp_ = glGetUniformLocation(program_, "uMVP");
    u_color_ = glGetUniformLocation(program_, "uColor");
    u_mode_ = glGetUniformLocation(program_, "uMode");
    u_light_ = glGetUniformLocation(program_, "uLight");
    u_tex_ = glGetUniformLocation(program_, "uTex");
    u_alpha_test_ = glGetUniformLocation(program_, "uAlphaTest");
    LOGI("world shaders ready (mvp %s, tex %s, alphatest %s)", u_mvp_ != -1 ? "ok" : "MISSING", u_tex_ != -1 ? "ok" : "MISSING",
         u_alpha_test_ != -1 ? "ok" : "MISSING");
    return u_mvp_ != -1;
}

bool WorldRenderer::load(const vmapfmt::VmapView& v) {
    unload();
    const vmapfmt::VmapHeader& h = *v.header;
    glGenBuffers(1, &vbo_);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    glBufferData(GL_ARRAY_BUFFER, h.vertices.count * sizeof(vmapfmt::Vertex), v.vertices, GL_STATIC_DRAW);
    glGenBuffers(1, &ibo_);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo_);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, h.indices.count * sizeof(uint16_t), v.indices, GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);

    chunk_count_ = h.chunks.count;
    chunks_ = static_cast<ChunkInfo*>(malloc(sizeof(ChunkInfo) * (chunk_count_ ? chunk_count_ : 1)));
    for (uint32_t i = 0; i < chunk_count_; ++i) {
        const vmapfmt::Chunk& c = v.chunks[i];
        memcpy(chunks_[i].mn, c.bounds_min, sizeof c.bounds_min);
        memcpy(chunks_[i].mx, c.bounds_max, sizeof c.bounds_max);
        chunks_[i].first_vertex = c.first_vertex;
        chunks_[i].first_draw = c.first_draw;
        chunks_[i].draw_count = c.draw_count;
    }
    draw_count_ = h.draws.count;
    draws_ = static_cast<DrawInfo*>(malloc(sizeof(DrawInfo) * (draw_count_ ? draw_count_ : 1)));
    for (uint32_t i = 0; i < draw_count_; ++i) draws_[i] = {v.draws[i].material, v.draws[i].first_index, v.draws[i].index_count};
    material_count_ = h.materials.count;
    mats_ = static_cast<MatInfo*>(malloc(sizeof(MatInfo) * (material_count_ ? material_count_ : 1)));
    any_translucent_ = false;
    uint32_t n_alpha = 0, n_trans = 0;
    for (uint32_t i = 0; i < material_count_; ++i) {
        const vmapfmt::Material& m = v.materials[i];
        for (int k = 0; k < 4; ++k) mats_[i].color[k] = m.color[k] / 255.f;
        mats_[i].texture = m.texture;
        mats_[i].flags = m.flags;
        if (m.flags & vmapfmt::MAT_TRANSLUCENT) { any_translucent_ = true; ++n_trans; }
        if (m.flags & vmapfmt::MAT_ALPHATEST) ++n_alpha;
    }
    LOGI("world loaded: %u verts (%u KB), %u indices (%u KB), %u chunks, %u draws, %u materials (%u alphatest, %u translucent)",
         h.vertices.count, static_cast<unsigned>(h.vertices.count * sizeof(vmapfmt::Vertex) / 1024), h.indices.count,
         static_cast<unsigned>(h.indices.count * 2 / 1024), chunk_count_, draw_count_, material_count_, n_alpha, n_trans);
    return true;
}

void WorldRenderer::unload() {
    if (vbo_) glDeleteBuffers(1, &vbo_);
    if (ibo_) glDeleteBuffers(1, &ibo_);
    vbo_ = ibo_ = 0;
    free(chunks_); chunks_ = nullptr; chunk_count_ = 0;
    free(draws_); draws_ = nullptr; draw_count_ = 0;
    free(mats_); mats_ = nullptr; material_count_ = 0;
}

void WorldRenderer::draw_pass(const rmath::Frustum& fr, ShadeMode mode, const TextureCache& tex, bool translucent,
                              DrawStats& s) {
    unsigned bound = 0;
    float alpha_test = -1.f;
    const bool textured = mode == ShadeMode::Textured;
    const float white[4] = {1, 1, 1, 1};
    for (uint32_t c = 0; c < chunk_count_; ++c) {
        const ChunkInfo& ch = chunks_[c];
        if (rmath::aabb_outside(fr, ch.mn, ch.mx)) continue;
        bool chunk_counted = false;
        bool pointers_set = false;
        float cc[4];
        if (mode == ShadeMode::Chunks) chunk_color(c, cc);
        for (uint32_t d = 0; d < ch.draw_count; ++d) {
            const DrawInfo& dr = draws_[ch.first_draw + d];
            const MatInfo& m = mats_[dr.material];
            const bool is_trans = (m.flags & vmapfmt::MAT_TRANSLUCENT) != 0;
            if (is_trans != translucent) continue;
            if (!pointers_set) {
                // Chunk-relative 16-bit indices: point the attributes at the chunk's first vertex.
                const uintptr_t base = ch.first_vertex * sizeof(vmapfmt::Vertex);
                glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(vmapfmt::Vertex),
                                      reinterpret_cast<void*>(base + offsetof(vmapfmt::Vertex, pos)));
                glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(vmapfmt::Vertex),
                                      reinterpret_cast<void*>(base + offsetof(vmapfmt::Vertex, uv)));
                glVertexAttribPointer(2, 3, GL_BYTE, GL_TRUE, sizeof(vmapfmt::Vertex),
                                      reinterpret_cast<void*>(base + offsetof(vmapfmt::Vertex, normal)));
                pointers_set = true;
            }
            if (!chunk_counted && !translucent) { ++s.chunks_drawn; chunk_counted = true; }
            const unsigned t = textured ? tex.get(m.texture) : tex.white();
            if (t != bound) {
                glBindTexture(GL_TEXTURE_2D, t);
                bound = t;
                ++s.texture_binds;
            }
            const float at = (textured && (m.flags & vmapfmt::MAT_ALPHATEST)) ? 1.f : 0.f;
            if (at != alpha_test) {
                glUniform1f(u_alpha_test_, at);
                alpha_test = at;
            }
            if (mode == ShadeMode::Chunks) glUniform4fv(u_color_, 1, cc);
            else if (textured) glUniform4fv(u_color_, 1, white);
            else glUniform4fv(u_color_, 1, m.color);
            glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(dr.index_count), GL_UNSIGNED_SHORT,
                           reinterpret_cast<void*>(static_cast<uintptr_t>(dr.first_index) * sizeof(uint16_t)));
            ++s.draws;
            s.triangles += dr.index_count / 3;
        }
    }
}

void WorldRenderer::draw(const rmath::Mat4& vp, ShadeMode mode, const TextureCache& tex, DrawStats* st) {
    DrawStats s;
    s.chunks_total = chunk_count_;
    if (!vbo_) { if (st) *st = s; return; }
    const rmath::Frustum fr = rmath::frustum_from(vp);

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_TRUE);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);
    glDisable(GL_BLEND);

    glUseProgram(program_);
    glUniformMatrix4fv(u_mvp_, 1, GL_FALSE, vp.m);
    const rmath::Vec3 light = rmath::normalize({0.35f, 0.55f, 0.75f});
    glUniform3f(u_light_, light.x, light.y, light.z);
    glUniform1f(u_mode_, static_cast<float>(mode));
    glUniform1i(u_tex_, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo_);
    glEnableVertexAttribArray(0);
    glEnableVertexAttribArray(1);
    glEnableVertexAttribArray(2);

    draw_pass(fr, mode, tex, false, s);
    if (any_translucent_) {
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDepthMask(GL_FALSE);
        draw_pass(fr, mode, tex, true, s);
        glDepthMask(GL_TRUE);
        glDisable(GL_BLEND);
    }

    glDisableVertexAttribArray(0);
    glDisableVertexAttribArray(1);
    glDisableVertexAttribArray(2);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    glUseProgram(0);
    glDisable(GL_CULL_FACE);
    if (st) *st = s;
}

}  // namespace render
