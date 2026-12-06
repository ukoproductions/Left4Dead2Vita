#include "particle_renderer.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <vitaGL.h>

#include <algorithm>

#include "texture_cache.h"
#include "../platform/log.h"

namespace render {

namespace {

// Vertex: position, uv of this frame, uv of the next, colour (rgb, alpha), frame blend.
constexpr int kFloats = 3 + 2 + 2 + 4 + 1;
constexpr size_t kMaxQuads = 16384;  // 65,536 corners: the 16-bit index limit

// CG, created as GL_CG_*_SHADER_EXT (see character_renderer.cpp), in the same plain style as
// the world's programs: float2 texture coordinates and one program per blend mode (0.31.0's
// single program, with a float4 varying split into two coordinates and a branch on the blend
// mode, failed to compile on the Vita with no message). The fog amount rides in vMisc.y.
const char* kVs =
    "void main(float3 aPosition, float2 aTexCoord, float2 aTexCoord2, float4 aColor, float aBlend,\n"
    "    uniform float4x4 uVP, uniform float3 uFog,\n"
    "    float4 out gl_Position : POSITION, float4 out vColor : COLOR, float2 out vTex : TEXCOORD0,\n"
    "    float2 out vTex2 : TEXCOORD1, float2 out vMisc : TEXCOORD2)\n"
    "{\n"
    "    gl_Position = mul(float4(aPosition, 1.0), uVP);\n"
    "    vMisc = float2(aBlend, saturate((gl_Position.w - uFog.x) * uFog.y) * uFog.z);\n"
    "    vColor = aColor;\n"
    "    vTex = aTexCoord;\n"
    "    vTex2 = aTexCoord2;\n"
    "}\n";

// uParams: x $overbrightfactor, y $addself. [SDK] spritecard: texture x vertex colour, the
// colour scaled by the overbright factor. Alpha blended sprites fog towards the fog colour,
// additive ones fade out in fog. $addself draws premultiplied (ONE, ONE_MINUS_SRC_ALPHA) with
// the colour scaled by $addself [Ours: the exact $addself shader terms are not known to us].
#define PR_FS_HEAD                                                                                        \
    "float4 main(float4 vColor : COLOR, float2 vTex : TEXCOORD0, float2 vTex2 : TEXCOORD1, float2 vMisc : TEXCOORD2,\n" \
    "    uniform sampler2D uTex, uniform float4 uParams, uniform float3 uFogColor) : COLOR\n"           \
    "{\n"                                                                                               \
    "    float4 t = tex2D(uTex, vTex);\n"                                                               \
    "    float4 t2 = tex2D(uTex, vTex2);\n"                                                             \
    "    t = lerp(t, t2, vMisc.x);\n"                                                                   \
    "    float4 c = t * vColor;\n"                                                                      \
    "    float3 rgb = c.rgb * uParams.x;\n"
const char* kFs[3] = {
    PR_FS_HEAD "    return float4(lerp(rgb, uFogColor, vMisc.y), c.a);\n}\n",                 // alpha
    PR_FS_HEAD "    return float4(rgb * (1.0 - vMisc.y), c.a);\n}\n",                         // additive
    PR_FS_HEAD "    return float4(rgb * (c.a * uParams.y * (1.0 - vMisc.y)), c.a);\n}\n",     // addself
};
#undef PR_FS_HEAD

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

inline float dot3(const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

}  // namespace

bool ParticleRenderer::init() {
    static const char* names[3] = {"alpha", "additive", "addself"};
    for (int m = 0; m < 3; ++m) {
        char what[48];
        snprintf(what, sizeof what, "particle %s vertex", names[m]);
        GLuint vs = compile(GL_CG_VERTEX_SHADER_EXT, kVs, what);
        snprintf(what, sizeof what, "particle %s fragment", names[m]);
        GLuint fs = compile(GL_CG_FRAGMENT_SHADER_EXT, kFs[m], what);
        if (!vs || !fs) return false;
        Prog& p = progs_[m];
        p.id = glCreateProgram();
        glAttachShader(p.id, vs);
        glAttachShader(p.id, fs);
        glBindAttribLocation(p.id, 0, "aPosition");
        glBindAttribLocation(p.id, 1, "aTexCoord");
        glBindAttribLocation(p.id, 2, "aTexCoord2");
        glBindAttribLocation(p.id, 3, "aColor");
        glBindAttribLocation(p.id, 4, "aBlend");
        glLinkProgram(p.id);
        GLint ok = 0;
        glGetProgramiv(p.id, GL_LINK_STATUS, &ok);
        if (!ok) {
            LOGI("particle %s program link failed", names[m]);
            glDeleteProgram(p.id);
            p.id = 0;
            return false;
        }
        p.vp = glGetUniformLocation(p.id, "uVP");
        p.fog = glGetUniformLocation(p.id, "uFog");
        p.fog_color = glGetUniformLocation(p.id, "uFogColor");
        p.tex = glGetUniformLocation(p.id, "uTex");
        p.params = glGetUniformLocation(p.id, "uParams");
    }
    ready_ = true;
    LOGI("particle programs ready");
    return true;
}

void ParticleRenderer::load(const char* data_dir, const vpcf::View& v) {
    tex_.assign(v.header ? v.header->materials.count : 0, 0u);
    for (size_t i = 0; i < tex_.size(); ++i) {
        const char* name = v.str(v.materials[i].texture);
        // Materials sharing a texture share one copy.
        size_t same = i;
        for (size_t j = 0; j < i; ++j)
            if (v.materials[j].texture == v.materials[i].texture) {
                same = j;
                break;
            }
        if (same != i) {
            tex_[i] = tex_[same];
            continue;
        }
        tex_[i] = load_vtex_file(data_dir, name, TexFilter::Bilinear);
        if (tex_[i]) {
            // Sheet frames reach the texture's edges: no wrapping into the opposite side.
            glBindTexture(GL_TEXTURE_2D, tex_[i]);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        }
        LOGI("particles: material %s -> %s %s", v.str(v.materials[i].name), name, tex_[i] ? "loaded" : "MISSING");
    }
    glBindTexture(GL_TEXTURE_2D, 0);
}

void ParticleRenderer::draw(const particles::System& s, const ParticleView& pv, bool view_model, ParticleDrawStats* stats) {
    if (!ready_) return;
    const vpcf::View& v = s.view();
    bool any = false;
    for (const particles::Instance& in : s.instances()) {
        const vpcf::System& d = v.systems[in.def];
        if (!in.p.empty() && d.material != vpcf::kNone && in.view_model == view_model &&
            d.material < tex_.size() && tex_[d.material])
            any = true;
    }
    if (!any) return;

    for (Prog& p : progs_) {
        glUseProgram(p.id);
        glUniformMatrix4fv(p.vp, 1, GL_FALSE, pv.view_proj.m);
        glUniform3f(p.fog, pv.fog[0], pv.fog[1], pv.fog[2]);
        glUniform3f(p.fog_color, pv.fog_color[0], pv.fog_color[1], pv.fog_color[2]);
        glUniform1i(p.tex, 0);
    }
    glActiveTexture(GL_TEXTURE0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    for (int i = 0; i < 5; ++i) glEnableVertexAttribArray(static_cast<GLuint>(i));

    for (const particles::Instance& in : s.instances()) {
        const vpcf::System& d = v.systems[in.def];
        if (in.p.empty() || in.dormant || !in.visible || d.material == vpcf::kNone || in.view_model != view_model) continue;
        if (d.material >= tex_.size() || !tex_[d.material]) continue;
        const vpcf::Material& m = v.materials[d.material];
        const vpcf::Op* r = particles::draw_op(v, d);
        if (!r) continue;  // [SDK] a system without a renderer draws nothing
        // [Bin] render_screen_velocity_rotate: the roll is the direction of the particle's motion
        // in view space (atan2 of its up and right parts) plus the forward angle.
        const vpcf::Op* rot_op = particles::screen_rotate_op(v, d);
        const float rot_cos = rot_op ? cosf(rot_op->p[1] * 0.017453292f) : 1.f;
        const float rot_sin = rot_op ? sinf(rot_op->p[1] * 0.017453292f) : 0.f;
        const bool trail = r->type == vpcf::RENDER_TRAIL;

        // Back to front when the system sorts.
        order_.resize(in.p.size());
        for (size_t i = 0; i < in.p.size(); ++i) order_[i] = static_cast<uint32_t>(i);
        if ((d.flags & vpcf::SYS_SORT) && m.blend == vpcf::BLEND_ALPHA && in.p.size() > 1) {
            std::sort(order_.begin(), order_.end(), [&](uint32_t a, uint32_t b) {
                const float da = dot3(in.p[a].pos, pv.fwd), db = dot3(in.p[b].pos, pv.fwd);
                return da > db;
            });
        }

        // Four corners per particle written in place, drawn as indexed quads (a third less
        // vertex data than separate triangles; same image). [Ours]
        verts_.resize(in.p.size() * 4 * kFloats);
        float* out = verts_.data();
        for (uint32_t idx : order_) {
            const particles::Particle& p = in.p[idx];
            const float rel[3] = {p.pos[0] - pv.eye[0], p.pos[1] - pv.eye[1], p.pos[2] - pv.eye[2]};
            const float depth = dot3(rel, pv.fwd);
            if (depth <= 0.1f) continue;
            float radius = p.radius, alpha = p.alpha;
            // [SDK] spritecard: sizes are shares of the distance to the eye. The radius is at
            // least $minsize of it; past $startfadesize the sprite fades out, gone at
            // $endfadesize; then it is held to $maxsize.
            const float l = sqrtf(dot3(rel, rel));
            radius = fmaxf(radius, m.minsize * l);
            if (radius > m.startfadesize * l) {
                if (radius > m.endfadesize * l) continue;
                alpha *= 1.f - (radius - m.startfadesize * l) / ((m.endfadesize - m.startfadesize) * l);
            }
            radius = fminf(radius, m.maxsize * l);
            if (alpha <= 0.f || radius <= 0.f) continue;
            float uv[4], uv2[4];
            const float blend = particles::frame_uv(v, m, r, p, uv, uv2);
            float c[3][3];  // corner offsets: a = first edge, b = second edge, o = base point
            float corner[4][3];
            if (trail) {
                // [SDK] render_sprite_trail: from the particle back along its velocity, the
                // length its trail time covers (within the min and max), growing in over the fade
                // in time; as wide as the radius, turned to face the camera.
                const float sp = sqrtf(dot3(p.vel, p.vel));
                if (sp < 1e-4f) continue;
                const float dir[3] = {p.vel[0] / sp, p.vel[1] / sp, p.vel[2] / sp};
                float len = sp * p.trail;
                len = fmaxf(r->p[2], fminf(r->p[3], len));
                if (r->p[1] > 0.f) len *= fminf(1.f, p.age / r->p[1]);
                float side[3] = {dir[1] * rel[2] - dir[2] * rel[1], dir[2] * rel[0] - dir[0] * rel[2], dir[0] * rel[1] - dir[1] * rel[0]};
                const float sl = sqrtf(dot3(side, side));
                if (sl < 1e-6f) continue;
                for (int k = 0; k < 3; ++k) side[k] *= radius / sl;
                for (int k = 0; k < 3; ++k) {
                    const float tail = p.pos[k] - dir[k] * len;
                    corner[0][k] = p.pos[k] - side[k];
                    corner[1][k] = p.pos[k] + side[k];
                    corner[2][k] = tail + side[k];
                    corner[3][k] = tail - side[k];
                }
            } else {
                // Camera-facing, turned by the particle's roll.
                float cs, sn;
                if (rot_op) {
                    // atan2(vy, vx) + the forward angle, as its cosine and sine directly:
                    // the same values without the trigonometry ([Ours] exact rewrite).
                    const float vx = dot3(p.vel, pv.right), vy = dot3(p.vel, pv.up);
                    const float len = sqrtf(vx * vx + vy * vy);
                    const float cx = len > 0.f ? vx / len : 1.f, sy = len > 0.f ? vy / len : 0.f;
                    cs = (cx * rot_cos - sy * rot_sin) * radius;
                    sn = (sy * rot_cos + cx * rot_sin) * radius;
                } else if (p.rot != 0.f) {
                    cs = cosf(p.rot) * radius;
                    sn = sinf(p.rot) * radius;
                } else {
                    cs = radius;
                    sn = 0.f;
                }
                // [SDK] $cropfactor scales the sprite's x and y before it is turned.
                const float crx = m.crop[0], cry = m.crop[1];
                for (int k = 0; k < 3; ++k) {
                    c[0][k] = (cs * pv.right[k] + sn * pv.up[k]) * crx;   // the sprite's x
                    c[1][k] = (-sn * pv.right[k] + cs * pv.up[k]) * cry;  // the sprite's y
                }
                for (int k = 0; k < 3; ++k) {
                    corner[0][k] = p.pos[k] - c[0][k] + c[1][k];
                    corner[1][k] = p.pos[k] + c[0][k] + c[1][k];
                    corner[2][k] = p.pos[k] + c[0][k] - c[1][k];
                    corner[3][k] = p.pos[k] - c[0][k] - c[1][k];
                }
            }
            // [SDK] $cropfactor: the frame's centred share, the same share as the sprite.
            const float cu = trail ? 1.f : m.crop[0], cv = trail ? 1.f : m.crop[1];
            const float u0 = 0.5f - 0.5f * cu, v0 = 0.5f - 0.5f * cv;
            const float us[4] = {u0, u0 + cu, u0 + cu, u0}, vs[4] = {v0, v0, v0 + cv, v0 + cv};
            const float a1 = fminf(1.f, alpha);
            for (int i = 0; i < 4; ++i) {
                out[0] = corner[i][0];
                out[1] = corner[i][1];
                out[2] = corner[i][2];
                out[3] = uv[0] + (uv[2] - uv[0]) * us[i];
                out[4] = uv[1] + (uv[3] - uv[1]) * vs[i];
                out[5] = uv2[0] + (uv2[2] - uv2[0]) * us[i];
                out[6] = uv2[1] + (uv2[3] - uv2[1]) * vs[i];
                out[7] = p.color[0];
                out[8] = p.color[1];
                out[9] = p.color[2];
                out[10] = a1;
                out[11] = blend;
                out += kFloats;
            }
            if (stats) ++stats->particles;
        }
        const size_t quads = static_cast<size_t>(out - verts_.data()) / (4 * kFloats);
        if (quads == 0) continue;
        if (quad_idx_.size() < quads * 6 && quad_idx_.size() < kMaxQuads * 6) {
            const size_t want = quads < kMaxQuads ? quads : kMaxQuads;
            quad_idx_.resize(want * 6);
            for (size_t q = 0; q < want; ++q) {
                const uint16_t b = static_cast<uint16_t>(q * 4);
                uint16_t* ix = &quad_idx_[q * 6];
                ix[0] = b; ix[1] = static_cast<uint16_t>(b + 1); ix[2] = static_cast<uint16_t>(b + 2);
                ix[3] = b; ix[4] = static_cast<uint16_t>(b + 2); ix[5] = static_cast<uint16_t>(b + 3);
            }
        }
        switch (m.blend) {
            case vpcf::BLEND_ADDITIVE: glBlendFunc(GL_SRC_ALPHA, GL_ONE); break;
            case vpcf::BLEND_ADDSELF: glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA); break;
            default: glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA); break;
        }
        const Prog& pg = progs_[m.blend <= vpcf::BLEND_ADDSELF ? m.blend : 0];
        glUseProgram(pg.id);
        glUniform4f(pg.params, m.overbright, m.addself, 0.f, 0.f);
        glBindTexture(GL_TEXTURE_2D, tex_[d.material]);
        const GLsizei stride = kFloats * sizeof(float);
        // 16-bit indices reach kMaxQuads quads; more go in further draws, in order.
        for (size_t first = 0; first < quads; first += kMaxQuads) {
            const size_t n = quads - first < kMaxQuads ? quads - first : kMaxQuads;
            const float* base = verts_.data() + first * 4 * kFloats;
            glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, base);
            glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, stride, base + 3);
            glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride, base + 5);
            glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, stride, base + 7);
            glVertexAttribPointer(4, 1, GL_FLOAT, GL_FALSE, stride, base + 11);
            glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(n * 6), GL_UNSIGNED_SHORT, quad_idx_.data());
            if (stats) ++stats->draws;
        }
    }

    for (int i = 0; i < 5; ++i) glDisableVertexAttribArray(static_cast<GLuint>(i));
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glBindTexture(GL_TEXTURE_2D, 0);
    glUseProgram(0);
}

}  // namespace render
