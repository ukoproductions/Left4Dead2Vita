#include "sky_renderer.h"
#include "shader_cache.h"

#include <stddef.h>
#include <vitaGL.h>

#include "../platform/log.h"
#include "flashlight.h"
#include "vmap_format.h"

namespace render {

namespace {

const char* kVs = R"(
void main(
    float3 aPosition,
    float2 aTexCoord,
    uniform float4x4 uMVP,
    float4 out gl_Position : POSITION,
    float2 out vTex : TEXCOORD0)
{
    vTex = aTexCoord;
    gl_Position = mul(float4(aPosition, 1.0), uMVP);
}
)";

const char* kFs = R"(
float4 main(float2 vTex : TEXCOORD0, uniform sampler2D uTex) : COLOR
{
    return tex2D(uTex, vTex);
}
)";

// v0.66.0 the sky while the scene is dimmed (flashlight.h g_scene; [SDK] sky_ps2x.fxc takes the
// tonemap scale): its own program, so that the usual one stays a plain texture read.
const char* kFsDim = R"(
float4 main(float2 vTex : TEXCOORD0, uniform sampler2D uTex, uniform float uScene) : COLOR
{
    float4 t = tex2D(uTex, vTex);
    return float4(t.rgb * uScene, t.a);
}
)";

struct V {
    float pos[3];
    float uv[2];
};

constexpr float kD = 64.f;  // cube half-size; anything between the near and far planes works

// One quad (two triangles) per face. For face f, corner (s, t) in {-1, 1}^2 maps to a
// position (Quake 2 st_to_vec) and to u = (s + 1) / 2, v = (1 - t) / 2 (top row first);
// side faces double v (texture transform "scale 1 2").
void face_vertex(int f, float s, float t, V& v) {
    float x = 0, y = 0, z = 0;
    switch (f) {
        case 0: x = kD; y = -s * kD; z = t * kD; break;   // rt, +X
        case 1: x = -kD; y = s * kD; z = t * kD; break;   // lf, -X
        case 2: x = s * kD; y = kD; z = t * kD; break;    // bk, +Y
        case 3: x = -s * kD; y = -kD; z = t * kD; break;  // ft, -Y
        case 4: x = -t * kD; y = -s * kD; z = kD; break;  // up
        default: x = t * kD; y = -s * kD; z = -kD; break; // dn
    }
    v.pos[0] = x;
    v.pos[1] = y;
    v.pos[2] = z;
    v.uv[0] = (s + 1.f) * 0.5f;
    v.uv[1] = (1.f - t) * 0.5f * (f < 4 ? 2.f : 1.f);
}

}  // namespace

bool SkyRenderer::init() {
    const GLuint vs = compile_shader(GL_CG_VERTEX_SHADER_EXT, kVs, "sky vertex"), fs = compile_shader(GL_CG_FRAGMENT_SHADER_EXT, kFs, "sky fragment");
    if (!vs || !fs) return false;
    prog_ = glCreateProgram();
    glAttachShader(prog_, vs);
    glAttachShader(prog_, fs);
    glBindAttribLocation(prog_, 0, "aPosition");
    glBindAttribLocation(prog_, 1, "aTexCoord");
    glLinkProgram(prog_);
    GLint ok = 0;
    glGetProgramiv(prog_, GL_LINK_STATUS, &ok);
    mvp_ = glGetUniformLocation(prog_, "uMVP");
    tex_ = glGetUniformLocation(prog_, "uTex");
    if (!ok || mvp_ == -1) {
        LOGI("sky program link failed");
        return false;
    }
    if (const GLuint fd = compile_shader(GL_CG_FRAGMENT_SHADER_EXT, kFsDim, "dimmed sky fragment")) {
        dim_ = glCreateProgram();
        glAttachShader(dim_, vs);
        glAttachShader(dim_, fd);
        glBindAttribLocation(dim_, 0, "aPosition");
        glBindAttribLocation(dim_, 1, "aTexCoord");
        glLinkProgram(dim_);
        glGetProgramiv(dim_, GL_LINK_STATUS, &ok);
        dim_mvp_ = glGetUniformLocation(dim_, "uMVP");
        dim_tex_ = glGetUniformLocation(dim_, "uTex");
        dim_scene_ = glGetUniformLocation(dim_, "uScene");
        if (!ok || dim_mvp_ == -1 || dim_scene_ == -1) {
            LOGI("dimmed sky program link failed");
            glDeleteProgram(dim_);
            dim_ = 0;
        }
    }
    V verts[36];
    const float corners[6][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, -1}, {1, 1}, {-1, 1}};
    for (int f = 0; f < 6; ++f)
        for (int k = 0; k < 6; ++k) face_vertex(f, corners[k][0], corners[k][1], verts[f * 6 + k]);
    glGenBuffers(1, &vbo_);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    glBufferData(GL_ARRAY_BUFFER, sizeof verts, verts, GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    LOGI("sky program ready");
    return true;
}

void SkyRenderer::set(const TextureCache& tc, uint32_t first) {
    has_ = first != vmapfmt::kNone && prog_ != 0;
    if (!has_) return;
    for (int f = 0; f < 6; ++f) {
        faces_[f] = tc.get(first + static_cast<uint32_t>(f));
        if (faces_[f] == tc.white()) has_ = false;  // a face failed to load: keep the clear colour
        glBindTexture(GL_TEXTURE_2D, faces_[f]);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    if (!has_) LOGI("sky: a face texture is missing; sky disabled");
}

void SkyRenderer::draw(const rmath::Mat4& vp) const {
    if (!has_) return;
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    const bool dim = g_scene < 1.f && dim_;
    glUseProgram(dim ? dim_ : prog_);
    glUniformMatrix4fv(dim ? dim_mvp_ : mvp_, 1, GL_FALSE, vp.m);
    glUniform1i(dim ? dim_tex_ : tex_, 0);
    if (dim) glUniform1f(dim_scene_, g_scene);
    glActiveTexture(GL_TEXTURE0);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    glEnableVertexAttribArray(0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(V), reinterpret_cast<void*>(offsetof(V, pos)));
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(V), reinterpret_cast<void*>(offsetof(V, uv)));
    for (int f = 0; f < 6; ++f) {
        glBindTexture(GL_TEXTURE_2D, faces_[f]);
        glDrawArrays(GL_TRIANGLES, f * 6, 6);
    }
    glDisableVertexAttribArray(0);
    glDisableVertexAttribArray(1);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glUseProgram(0);
    glDepthMask(GL_TRUE);
}

}  // namespace render
