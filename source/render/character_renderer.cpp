#include "character_renderer.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vitaGL.h>

#include "../platform/log.h"
#include "../platform/timer.h"

namespace render {

namespace {

// Shaders are CG: they must be created as GL_CG_*_SHADER_EXT (plain GL_VERTEX_SHADER makes
// vitaGL treat the source as GLSL, defer compilation to glLinkProgram and fail the link; first
// hardware run of 0.14.0).
// Skinning vertex program. aBones holds bone indices as unnormalised bytes, aWeights the
// weights as normalised bytes (sum 1). The three weighted 3x4 rows are blended first, then
// applied once to the position and normal. Lighting matches the world's fake-lit programs
// (0.45 ambient + 0.55 half-Lambert on the same light direction); fog as the world's fog set:
// the amount rides in vColor.a and the fragment adds uFogColor * amount.
#define CR_STR2(x) #x
#define CR_STR(x) CR_STR2(x)
const char* kVs =
    "void main(\n"
    "    float3 aPosition,\n    float3 aNormal,\n    float2 aTexCoord,\n    float4 aBones,\n    float4 aWeights,\n"
    "    uniform float4x4 uVP,\n    uniform float4 uBones[" CR_STR(240) "],\n    uniform float3 uLight,\n    uniform float3 uFog,\n"
    "    float4 out gl_Position : POSITION,\n    float4 out vColor : COLOR,\n    float2 out vTex : TEXCOORD0)\n"
    "{\n"
    "    int i0 = int(aBones.x) * 3, i1 = int(aBones.y) * 3, i2 = int(aBones.z) * 3;\n"
    "    float4 r0 = uBones[i0] * aWeights.x + uBones[i1] * aWeights.y + uBones[i2] * aWeights.z;\n"
    "    float4 r1 = uBones[i0 + 1] * aWeights.x + uBones[i1 + 1] * aWeights.y + uBones[i2 + 1] * aWeights.z;\n"
    "    float4 r2 = uBones[i0 + 2] * aWeights.x + uBones[i1 + 2] * aWeights.y + uBones[i2 + 2] * aWeights.z;\n"
    "    float4 p = float4(aPosition, 1.0);\n"
    "    float3 wp = float3(dot(r0, p), dot(r1, p), dot(r2, p));\n"
    "    float3 n = normalize(float3(dot(r0.xyz, aNormal), dot(r1.xyz, aNormal), dot(r2.xyz, aNormal)));\n"
    "    float lit = 0.45 + 0.55 * (0.5 + 0.5 * dot(n, uLight));\n"
    "    gl_Position = mul(float4(wp, 1.0), uVP);\n"
    "    float f = saturate((gl_Position.w - uFog.x) * uFog.y) * uFog.z;\n"
    "    vColor = float4(lit * (1.0 - f), lit * (1.0 - f), lit * (1.0 - f), f);\n"
    "    vTex = aTexCoord;\n"
    "}\n";
static_assert(kMaxSkinBones * 3 == 240, "keep the shader array size in sync");

const char* kFs =
    "float4 main(float4 vColor : COLOR, float2 vTex : TEXCOORD0, uniform sampler2D uTex, uniform float3 uFogColor) : COLOR\n"
    "{\n    float4 t = tex2D(uTex, vTex);\n    return float4(t.rgb * vColor.rgb + uFogColor * vColor.a, 1.0);\n}\n";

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

}  // namespace

bool CharacterModel::load(const char* data_dir, const char* model_name, TexFilter filter) {
    unload();
    snprintf(name, sizeof name, "%s", model_name);
    char path[192];
    snprintf(path, sizeof path, "%s/characters/%s.vchr", data_dir, model_name);
    const uint64_t t0 = plat::now_us();
    int code = 0;
    if (!plat::read_file(path, &file, &code)) {
        LOGI("character %s: read failed 0x%08X", model_name, static_cast<unsigned>(code));
        return false;
    }
    const char* err = nullptr;
    if (!vchrfmt::parse_vchr(file.data, file.size, &view, &err)) {
        LOGI("character %s: invalid: %s", model_name, err);
        file.release();
        return false;
    }
    const vchrfmt::VchrHeader& h = *view.header;
    if (h.bones.count > kMaxSkinBones) {
        LOGI("character %s: %u bones, the skinning program takes %u", model_name, h.bones.count, kMaxSkinBones);
        file.release();
        return false;
    }
    glGenBuffers(1, &vbo);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, h.vertices.count * sizeof(vchrfmt::VchrVertex), view.vertices, GL_STATIC_DRAW);
    glGenBuffers(1, &ibo);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, h.indices.count * sizeof(uint16_t), view.indices, GL_STATIC_DRAW);
    const uint32_t nt = h.materials.count * h.variant_count;
    tex = static_cast<unsigned*>(calloc(nt ? nt : 1, sizeof(unsigned)));
    for (uint32_t m = 0; m < h.materials.count; ++m) {
        const vchrfmt::VchrMaterial& mat = view.materials[m];
        for (uint32_t v = 0; v < h.variant_count; ++v) {
            char tn[192];
            if (mat.flags & vchrfmt::VCHRM_VARIANTS) snprintf(tn, sizeof tn, "%s_v%u", view.str(mat.texture), v);
            else snprintf(tn, sizeof tn, "%s", view.str(mat.texture));
            // Non-variant materials share one texture across variants.
            if (!(mat.flags & vchrfmt::VCHRM_VARIANTS) && v > 0) {
                tex[m * h.variant_count + v] = tex[m * h.variant_count];
                continue;
            }
            uint32_t bytes = 0;
            const unsigned t = load_vtex_file(data_dir, tn, filter, &bytes);
            tex[m * h.variant_count + v] = t;
            if (t) {
                ++tex_loaded;
                tex_bytes += bytes;
            } else {
                ++tex_failed;
            }
        }
    }
    ok = true;
    LOGI("character %s: %u bones, %u verts, %u tris, %u meshes, %u materials x %u variants, %u textures (%u failed, %u KB), %.1f ms",
         model_name, h.bones.count, h.vertices.count, h.indices.count / 3, h.meshes.count, h.materials.count, h.variant_count,
         tex_loaded, tex_failed, tex_bytes / 1024, (plat::now_us() - t0) / 1000.0);
    return true;
}

void CharacterModel::unload() {
    if (tex && view.header) {
        const uint32_t nt = view.header->materials.count * view.header->variant_count;
        for (uint32_t i = 0; i < nt; ++i) {
            // Shared (non-variant) entries repeat the same name; delete each texture once.
            bool dup = false;
            for (uint32_t j = 0; j < i; ++j) dup = dup || tex[j] == tex[i];
            if (tex[i] && !dup) glDeleteTextures(1, &tex[i]);
        }
    }
    free(tex);
    tex = nullptr;
    if (vbo) glDeleteBuffers(1, &vbo);
    if (ibo) glDeleteBuffers(1, &ibo);
    vbo = ibo = 0;
    file.release();
    view = vchrfmt::VchrView();
    tex_bytes = tex_loaded = tex_failed = 0;
    ok = false;
}

bool AnimLibrary::load(const char* data_dir, const char* lib_name) {
    unload();
    snprintf(name, sizeof name, "%s", lib_name);
    char path[192];
    snprintf(path, sizeof path, "%s/characters/%s.vanm", data_dir, lib_name);
    const uint64_t t0 = plat::now_us();
    int code = 0;
    if (!plat::read_file(path, &file, &code)) {
        LOGI("animation library %s: read failed 0x%08X", lib_name, static_cast<unsigned>(code));
        return false;
    }
    const char* err = nullptr;
    if (!vchrfmt::parse_vanm(file.data, file.size, &view, &err)) {
        LOGI("animation library %s: invalid: %s", lib_name, err);
        file.release();
        return false;
    }
    ok = true;
    LOGI("animation library %s: %u bones, %u animations, %u sequences, %u KB, %.1f ms", lib_name, view.header->bones.count,
         view.header->anims.count, view.header->sequences.count, static_cast<unsigned>(file.size / 1024),
         (plat::now_us() - t0) / 1000.0);
    return true;
}

void AnimLibrary::unload() {
    file.release();
    view = vchrfmt::VanmView();
    ok = false;
}

int AnimLibrary::find_sequence(const char* label) const {
    if (!ok) return -1;
    for (uint32_t i = 0; i < view.header->sequences.count; ++i)
        if (strcmp(view.str(view.sequences[i].label), label) == 0) return static_cast<int>(i);
    return -1;
}

bool CharacterRenderer::init() {
    const uint64_t t0 = plat::now_us();
    GLuint vs = compile(GL_CG_VERTEX_SHADER_EXT, kVs, "character vertex");
    GLuint fs = compile(GL_CG_FRAGMENT_SHADER_EXT, kFs, "character fragment");
    if (!vs || !fs) return false;
    prog_ = glCreateProgram();
    glAttachShader(prog_, vs);
    glAttachShader(prog_, fs);
    glBindAttribLocation(prog_, 0, "aPosition");
    glBindAttribLocation(prog_, 1, "aNormal");
    glBindAttribLocation(prog_, 2, "aTexCoord");
    glBindAttribLocation(prog_, 3, "aBones");
    glBindAttribLocation(prog_, 4, "aWeights");
    glLinkProgram(prog_);
    GLint ok = 0;
    glGetProgramiv(prog_, GL_LINK_STATUS, &ok);
    if (!ok) {
        LOGI("character program link failed");
        glDeleteProgram(prog_);
        prog_ = 0;
        return false;
    }
    u_vp_ = glGetUniformLocation(prog_, "uVP");
    u_bones_ = glGetUniformLocation(prog_, "uBones");
    u_light_ = glGetUniformLocation(prog_, "uLight");
    u_fog_ = glGetUniformLocation(prog_, "uFog");
    u_fog_color_ = glGetUniformLocation(prog_, "uFogColor");
    u_tex_ = glGetUniformLocation(prog_, "uTex");
    const uint8_t px[4] = {255, 255, 255, 255};
    glGenTextures(1, &white_);
    glBindTexture(GL_TEXTURE_2D, white_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    LOGI("character program ready in %.0f ms (uVP %d, uBones %d, uLight %d, uFog %d, uFogColor %d, uTex %d)",
         (plat::now_us() - t0) / 1000.0, u_vp_, u_bones_, u_light_, u_fog_, u_fog_color_, u_tex_);
    return u_bones_ != -1;
}

void CharacterRenderer::begin(const rmath::Mat4& vp, const float fog[3], const float fog_color[3]) {
    glUseProgram(prog_);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);
    glUniformMatrix4fv(u_vp_, 1, GL_FALSE, vp.m);
    const rmath::Vec3 light = rmath::normalize({0.35f, 0.55f, 0.75f});  // as WorldRenderer
    glUniform3f(u_light_, light.x, light.y, light.z);
    glUniform3f(u_fog_, fog[0], fog[1], fog[2]);
    glUniform3f(u_fog_color_, fog_color[0], fog_color[1], fog_color[2]);
    glUniform1i(u_tex_, 0);
    glActiveTexture(GL_TEXTURE0);
    for (int i = 0; i < 5; ++i) glEnableVertexAttribArray(static_cast<GLuint>(i));
}

void CharacterRenderer::draw(const CharacterModel& m, const float* skin, uint32_t variant, CharacterDrawStats* stats) {
    if (!m.ok || !prog_) return;
    const vchrfmt::VchrHeader& h = *m.view.header;
    if (variant >= h.variant_count) variant = 0;
    glUniform4fv(u_bones_, static_cast<GLsizei>(h.bones.count * 3), skin);
    glBindBuffer(GL_ARRAY_BUFFER, m.vbo);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m.ibo);
    const GLsizei stride = sizeof(vchrfmt::VchrVertex);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(vchrfmt::VchrVertex, pos)));
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(vchrfmt::VchrVertex, normal)));
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(vchrfmt::VchrVertex, uv)));
    glVertexAttribPointer(3, 4, GL_UNSIGNED_BYTE, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(vchrfmt::VchrVertex, bone)));
    glVertexAttribPointer(4, 4, GL_UNSIGNED_BYTE, GL_TRUE, stride, reinterpret_cast<void*>(offsetof(vchrfmt::VchrVertex, weight)));
    for (uint32_t i = 0; i < h.meshes.count; ++i) {
        const vchrfmt::VchrMesh& me = m.view.meshes[i];
        const unsigned t = m.tex[me.material * h.variant_count + variant];
        glBindTexture(GL_TEXTURE_2D, t ? t : white_);
        glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(me.index_count), GL_UNSIGNED_SHORT,
                       reinterpret_cast<void*>(static_cast<uintptr_t>(me.index_start) * sizeof(uint16_t)));
        if (stats) {
            ++stats->draws;
            stats->triangles += me.index_count / 3;
        }
    }
    if (stats) {
        ++stats->characters;
        stats->bones += h.bones.count;
    }
}

void CharacterRenderer::end() {
    for (int i = 0; i < 5; ++i) glDisableVertexAttribArray(static_cast<GLuint>(i));
    glDisable(GL_CULL_FACE);
    // Leave no buffer or program bound: the overlay draws fixed-function from client memory,
    // and with a buffer still bound its pointers read as offsets into it (nothing drawn).
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glUseProgram(0);
}

}  // namespace render
