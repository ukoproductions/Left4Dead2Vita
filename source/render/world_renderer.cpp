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
// uMode: 0 = material colour lit, 1 = normals, 2 = flat colour (chunk colour) lit.
const char* kVertexShader = R"(
void main(
    float3 aPosition,
    float3 aNormal,
    uniform float4x4 uMVP,
    uniform float4 uColor,
    uniform float uMode,
    uniform float3 uLight,
    float4 out gl_Position : POSITION,
    float4 out vColor : COLOR)
{
    float3 n = normalize(aNormal);
    float lit = 0.45 + 0.55 * (0.5 + 0.5 * dot(n, uLight));
    float4 c = float4(uColor.rgb * lit, 1.0);
    if (uMode > 0.5 && uMode < 1.5) c = float4(n * 0.5 + 0.5, 1.0);
    vColor = c;
    gl_Position = mul(float4(aPosition, 1.0), uMVP);
}
)";

const char* kFragmentShader = R"(
float4 main(float4 vColor : COLOR) : COLOR
{
    return vColor;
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
    glBindAttribLocation(program_, 1, "aNormal");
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
    LOGI("world shaders ready (uniforms mvp=%d color=%d mode=%d light=%d)", u_mvp_, u_color_, u_mode_, u_light_);
    return u_mvp_ >= 0;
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
    mat_colors_ = static_cast<float*>(malloc(sizeof(float) * 4 * (material_count_ ? material_count_ : 1)));
    for (uint32_t i = 0; i < material_count_; ++i)
        for (int k = 0; k < 4; ++k) mat_colors_[i * 4 + k] = v.materials[i].color[k] / 255.f;
    LOGI("world loaded: %u verts (%u KB), %u indices (%u KB), %u chunks, %u draws", h.vertices.count,
         static_cast<unsigned>(h.vertices.count * sizeof(vmapfmt::Vertex) / 1024), h.indices.count,
         static_cast<unsigned>(h.indices.count * 2 / 1024), chunk_count_, draw_count_);
    return true;
}

void WorldRenderer::unload() {
    if (vbo_) glDeleteBuffers(1, &vbo_);
    if (ibo_) glDeleteBuffers(1, &ibo_);
    vbo_ = ibo_ = 0;
    free(chunks_); chunks_ = nullptr; chunk_count_ = 0;
    free(draws_); draws_ = nullptr; draw_count_ = 0;
    free(mat_colors_); mat_colors_ = nullptr; material_count_ = 0;
}

void WorldRenderer::draw(const rmath::Mat4& vp, ShadeMode mode, DrawStats* st) {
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
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo_);
    glEnableVertexAttribArray(0);
    glEnableVertexAttribArray(1);

    for (uint32_t c = 0; c < chunk_count_; ++c) {
        const ChunkInfo& ch = chunks_[c];
        if (rmath::aabb_outside(fr, ch.mn, ch.mx)) continue;
        ++s.chunks_drawn;
        // Chunk-relative 16-bit indices: point the attributes at the chunk's first vertex.
        const uintptr_t base = ch.first_vertex * sizeof(vmapfmt::Vertex);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(vmapfmt::Vertex),
                              reinterpret_cast<void*>(base + offsetof(vmapfmt::Vertex, pos)));
        glVertexAttribPointer(1, 3, GL_BYTE, GL_TRUE, sizeof(vmapfmt::Vertex),
                              reinterpret_cast<void*>(base + offsetof(vmapfmt::Vertex, normal)));
        float cc[4];
        if (mode == ShadeMode::Chunks) {
            chunk_color(c, cc);
            glUniform4fv(u_color_, 1, cc);
        }
        for (uint32_t d = 0; d < ch.draw_count; ++d) {
            const DrawInfo& dr = draws_[ch.first_draw + d];
            if (mode != ShadeMode::Chunks) glUniform4fv(u_color_, 1, &mat_colors_[dr.material * 4]);
            glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(dr.index_count), GL_UNSIGNED_SHORT,
                           reinterpret_cast<void*>(static_cast<uintptr_t>(dr.first_index) * sizeof(uint16_t)));
            ++s.draws;
            s.triangles += dr.index_count / 3;
        }
    }

    glDisableVertexAttribArray(0);
    glDisableVertexAttribArray(1);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    glUseProgram(0);
    glDisable(GL_CULL_FACE);
    if (st) *st = s;
}

}  // namespace render
