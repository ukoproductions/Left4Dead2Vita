#include "particle_renderer.h"
#include "shader_cache.h"

#include "flashlight.h"
#include "fog_math.h"
#include "pixel_vis.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <vitaGL.h>

#include <algorithm>

#include "texture_cache.h"
#include "../platform/log.h"
#include "../platform/timer.h"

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
    "    uniform float4x4 uVP, uniform float4 uFog[3],\n"
    "    float4 out gl_Position : POSITION, float4 out vColor : COLOR, float2 out vTex : TEXCOORD0,\n"
    "    float2 out vTex2 : TEXCOORD1, float2 out vMisc : TEXCOORD2)\n"
    "{\n"
    "    gl_Position = mul(float4(aPosition, 1.0), uVP);\n"
    "    vMisc = float2(aBlend, min(saturate((length(float2(dot(gl_Position, uFog[1]), dot(gl_Position, uFog[2]))) - uFog[0].x) * uFog[0].y), uFog[0].z));\n"
    "    vColor = aColor;\n"
    "    vTex = aTexCoord;\n"
    "    vTex2 = aTexCoord2;\n"
    "}\n";
// 0.55.6, kept in 0.55.7: the same, with the colour and the fog amount passed on at half
// precision. The texture coordinates stay float (a 512-texel sheet needs them). The fill test
// measured inputs, not arithmetic, as the cost: half-precision colour and fog inputs, with half
// arithmetic and output, take an alpha particle pixel from 1.40 to 1.12 ms a full-screen layer
// (−20%); half arithmetic alone saves nothing. Not bit-exact: in the same frozen frame at the
// c1m1 spawn, 3.2% of pixels (all in the smoke) differ by 1 step of 255, none by more; GPU
// 22.26 -> 18.83 ms there (docs/AUDIT_perf_baseline.md 1i, 1j). The user judged the images.
const char* kVsHalf =
    "void main(float3 aPosition, float2 aTexCoord, float2 aTexCoord2, float4 aColor, float aBlend,\n"
    "    uniform float4x4 uVP, uniform float4 uFog[3],\n"
    "    float4 out gl_Position : POSITION, half4 out vColor : COLOR, float2 out vTex : TEXCOORD0,\n"
    "    float2 out vTex2 : TEXCOORD1, half2 out vMisc : TEXCOORD2)\n"
    "{\n"
    "    gl_Position = mul(float4(aPosition, 1.0), uVP);\n"
    "    vMisc = half2(aBlend, min(saturate((length(float2(dot(gl_Position, uFog[1]), dot(gl_Position, uFog[2]))) - uFog[0].x) * uFog[0].y), uFog[0].z));\n"
    "    vColor = half4(aColor);\n"
    "    vTex = aTexCoord;\n"
    "    vTex2 = aTexCoord2;\n"
    "}\n";

// uParams: x $overbrightfactor, y $addself. [SDK] spritecard: texture x vertex colour, the
// colour scaled by the overbright factor. Alpha blended sprites fog towards the fog colour,
// additive ones fade out in fog. $addself draws premultiplied (ONE, ONE_MINUS_SRC_ALPHA) with
// the colour scaled by $addself [Ours: the exact $addself shader terms are not known to us].
//
// 0.55.5: two sets. A material with $blendframes reads this frame and the next and blends them.
// One without reads its frame once: its blend is always 0 (particles::frame_uv), and
// lerp(t, t2, 0) is t, so the second read changed nothing [Ours: exact rewrite]. The second read
// and the blend are 24% of an alpha particle pixel (fill test, docs/AUDIT_perf_baseline.md 1i).
#define PR_FS_SIG                                                                                         \
    "float4 main(float4 vColor : COLOR, float2 vTex : TEXCOORD0, float2 vTex2 : TEXCOORD1, float2 vMisc : TEXCOORD2,\n" \
    "    uniform sampler2D uTex, uniform float4 uParams, uniform float3 uFogColor) : COLOR\n"           \
    "{\n"
#define PR_FS_TAIL                                                                                        \
    "    float4 c = t * vColor;\n"                                                                      \
    "    float3 rgb = c.rgb * uParams.x;\n"
#define PR_FS_ONE PR_FS_SIG "    float4 t = tex2D(uTex, vTex);\n" PR_FS_TAIL
#define PR_FS_TWO                                                                                         \
    PR_FS_SIG                                                                                           \
    "    float4 t = tex2D(uTex, vTex);\n"                                                               \
    "    float4 t2 = tex2D(uTex, vTex2);\n"                                                             \
    "    t = lerp(t, t2, vMisc.x);\n" PR_FS_TAIL
#define PR_FS_ALPHA "    return float4(lerp(rgb, uFogColor, vMisc.y * vMisc.y), c.a);\n}\n"
#define PR_FS_ADD "    return float4(rgb * (1.0 - vMisc.y * vMisc.y), c.a);\n}\n"
#define PR_FS_ADDSELF "    return float4(rgb * (c.a * uParams.y * (1.0 - vMisc.y * vMisc.y)), c.a);\n}\n"
const char* kFs[2][3] = {
    {PR_FS_ONE PR_FS_ALPHA, PR_FS_ONE PR_FS_ADD, PR_FS_ONE PR_FS_ADDSELF},  // one frame
    {PR_FS_TWO PR_FS_ALPHA, PR_FS_TWO PR_FS_ADD, PR_FS_TWO PR_FS_ADDSELF},  // $blendframes
};
// 0.55.6, kept in 0.55.7: the same terms at half precision, inputs from kVsHalf.
#define PR_FH_SIG                                                                                         \
    "half4 main(half4 vColor : COLOR, float2 vTex : TEXCOORD0, float2 vTex2 : TEXCOORD1, half2 vMisc : TEXCOORD2,\n" \
    "    uniform sampler2D uTex, uniform float4 uParams, uniform float3 uFogColor) : COLOR\n"           \
    "{\n"
#define PR_FH_TAIL                                                                                        \
    "    half4 c = t * vColor;\n"                                                                       \
    "    half3 rgb = c.rgb * half(uParams.x);\n"
#define PR_FH_ONE PR_FH_SIG "    half4 t = tex2D(uTex, vTex);\n" PR_FH_TAIL
#define PR_FH_TWO                                                                                         \
    PR_FH_SIG                                                                                           \
    "    half4 t = tex2D(uTex, vTex);\n"                                                                \
    "    half4 t2 = tex2D(uTex, vTex2);\n"                                                              \
    "    t = lerp(t, t2, vMisc.x);\n" PR_FH_TAIL
#define PR_FH_ALPHA "    return half4(lerp(rgb, half3(uFogColor), vMisc.y * vMisc.y), c.a);\n}\n"
#define PR_FH_ADD "    return half4(rgb * (half(1.0) - vMisc.y * vMisc.y), c.a);\n}\n"
#define PR_FH_ADDSELF "    return half4(rgb * (c.a * half(uParams.y) * (half(1.0) - vMisc.y * vMisc.y)), c.a);\n}\n"
const char* kFsHalf[2][3] = {
    {PR_FH_ONE PR_FH_ALPHA, PR_FH_ONE PR_FH_ADD, PR_FH_ONE PR_FH_ADDSELF},
    {PR_FH_TWO PR_FH_ALPHA, PR_FH_TWO PR_FH_ADD, PR_FH_TWO PR_FH_ADDSELF},
};
#undef PR_FH_SIG
#undef PR_FH_TAIL
#undef PR_FH_ONE
#undef PR_FH_TWO
#undef PR_FH_ALPHA
#undef PR_FH_ADD
#undef PR_FH_ADDSELF
#undef PR_FS_SIG
#undef PR_FS_TAIL
#undef PR_FS_ONE
#undef PR_FS_TWO
#undef PR_FS_ALPHA
#undef PR_FS_ADD
#undef PR_FS_ADDSELF

inline float dot3(const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

}  // namespace

const char* particle_vs_source() { return kVs; }
const char* particle_fs_source(int blend, bool blendframes) { return kFs[blendframes ? 1 : 0][blend >= 0 && blend < 3 ? blend : 0]; }

bool ParticleRenderer::init() {
    const uint64_t t0 = plat::now_us();
    // 0.55.7: the half-precision set draws. The float set is built only if the half set fails,
    // or for the before/after capture (prepare_capture), so start-up compiles six programs, not
    // twelve (0.55.6: 1,872 ms for both sets).
    half_ok_ = build_set(1);
    if (!half_ok_) {
        float_ok_ = build_set(0);
        if (!float_ok_) return false;
    }
    ready_ = true;
    LOGI("particle programs ready in %.0f ms (one texture read for materials without $blendframes; %s)", (plat::now_us() - t0) / 1000.0,
         half_ok_ ? "half-precision inputs" : "half-precision programs UNAVAILABLE: float inputs");
    return true;
}

bool ParticleRenderer::prepare_capture() {
    if (!half_ok_) return false;
    if (!float_ok_) {
        const uint64_t t0 = plat::now_us();
        float_ok_ = build_set(0);
        LOGI("particle float programs for the capture: %s in %.0f ms", float_ok_ ? "ready" : "FAILED", (plat::now_us() - t0) / 1000.0);
    }
    return float_ok_;
}

bool ParticleRenderer::build_set(int h) {
    static const char* names[3] = {"alpha", "additive", "addself"};
    static const char* frames[2] = {"one-frame", "blended-frame"};
    static const char* prec[2] = {"float", "half"};
    // 0.55.5: one vertex program for all of a set (0.55.2 compiled it six times: 1.82 s against
    // 0.97 s for three). vitaGL counts a shader's programs, so one shader can serve several.
    char what[80];
    snprintf(what, sizeof what, "particle %s vertex", prec[h]);
    const GLuint vs = compile_shader(GL_CG_VERTEX_SHADER_EXT, h ? kVsHalf : kVs, what);
    if (!vs) return false;
    for (int k = 0; k < 6; ++k) {
        const int b = k / 3, m = k % 3;
        snprintf(what, sizeof what, "particle %s %s %s fragment", prec[h], frames[b], names[m]);
        GLuint fs = compile_shader(GL_CG_FRAGMENT_SHADER_EXT, h ? kFsHalf[b][m] : kFs[b][m], what);
        if (!fs) return false;
        Prog& p = progs_[h][b][m];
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
            LOGI("particle %s %s %s program link failed", prec[h], frames[b], names[m]);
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
        // Sheet frames reach the texture's edges: no wrapping into the opposite side (a
        // clamped texture is its own entry in the shared registry).
        tex_[i] = acquire_vtex(data_dir, name, TexFilter::Bilinear, nullptr, nullptr, nullptr, nullptr, nullptr, true);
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

    const int hp = half_ok_ && (half_inputs_ || !float_ok_) ? 1 : 0;  // the program set in use
    float fog_u[12];
    rmath::fog_uniforms(pv.view_proj, pv.fog, fog_u);  // v0.65.0 the game's fog (fog_math.h)
    for (auto& row : progs_[hp])
        for (Prog& p : row) {
            glUseProgram(p.id);
            glUniformMatrix4fv(p.vp, 1, GL_FALSE, pv.view_proj.m);
            glUniform4fv(p.fog, 3, fog_u);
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
        // 0.55.11: [Bin] the renderer's visibility inputs (particles::vis_scales): its pixel
        // input reads the point's pixel visibility (render/pixel_vis) each frame it is drawn.
        particles::VisScales vis;
        const bool vis_on = particles::vis_enabled(v, *r);
        if (vis_on) {
            float pixels = 1.f;
            if (particles::vis_uses_pixels(*r) && pixel_vis_)
                pixels = pixel_vis_->fraction(in.uid, particles::vis_point(*r, in), r->p[vpcf::kVisFirst + vpcf::VIS_PROXY_RADIUS]);
            vis = particles::vis_scales(*r, in, pv.eye, pixels);
            if (!(vis.alpha > 0.f)) continue;  // every particle's alpha would be 0: none drawn ([Ours] exact)
        }
        // [Bin] render_screen_velocity_rotate: the roll is the direction of the particle's motion
        // in view space (atan2 of its up and right parts) plus the forward angle.
        const vpcf::Op* rot_op = particles::screen_rotate_op(v, d);
        const float rot_cos = rot_op ? cosf(rot_op->p[1] * 0.017453292f) : 1.f;
        const float rot_sin = rot_op ? sinf(rot_op->p[1] * 0.017453292f) : 0.f;
        const bool trail = r->type == vpcf::RENDER_TRAIL;
        const bool rope = r->type == vpcf::RENDER_ROPE;  // v0.62.8

        // Back to front when the system sorts.
        order_.resize(in.p.size());
        for (size_t i = 0; i < in.p.size(); ++i) order_[i] = static_cast<uint32_t>(i);
        if (!rope && (d.flags & vpcf::SYS_SORT) && m.blend == vpcf::BLEND_ALPHA && in.p.size() > 1) {
            std::sort(order_.begin(), order_.end(), [&](uint32_t a, uint32_t b) {
                const float da = dot3(in.p[a].pos, pv.fwd), db = dot3(in.p[b].pos, pv.fwd);
                return da > db;
            });
        }

        // Four corners per particle written in place, drawn as indexed quads (a third less
        // vertex data than separate triangles; same image). [Ours]
        verts_.resize(in.p.size() * 4 * kFloats);
        float* out = verts_.data();
        // v0.62.8 render_rope: a strip through the particles in the order they were made, as wide
        // as their radius each side, turned to face the camera. [Ours] straight between them (the
        // game's curve through points on a line is that line), and the texture read across its
        // middle: at the laser sights' texel_size it repeats every eighth of a unit along the
        // beam, which the game's mip levels average.
        if (rope) {
            std::sort(order_.begin(), order_.end(), [&](uint32_t a, uint32_t b) { return in.p[a].id < in.p[b].id; });
            float prev[2][3] = {}, pc[4] = {};
            bool have = false;
            for (size_t i = 0; i < order_.size(); ++i) {
                const particles::Particle& p = in.p[order_[i]];
                const particles::Particle& a = in.p[order_[i ? i - 1 : 0]];
                const particles::Particle& b = in.p[order_[i + 1 < order_.size() ? i + 1 : i]];
                const float rel[3] = {p.pos[0] - pv.eye[0], p.pos[1] - pv.eye[1], p.pos[2] - pv.eye[2]};
                const float dir[3] = {b.pos[0] - a.pos[0], b.pos[1] - a.pos[1], b.pos[2] - a.pos[2]};
                float side[3] = {dir[1] * rel[2] - dir[2] * rel[1], dir[2] * rel[0] - dir[0] * rel[2], dir[0] * rel[1] - dir[1] * rel[0]};
                const float sl = sqrtf(dot3(side, side));
                if (sl < 1e-6f || dot3(rel, pv.fwd) <= 0.1f) {
                    have = false;
                    continue;
                }
                float edge[2][3];
                for (int k = 0; k < 3; ++k) {
                    edge[0][k] = p.pos[k] - side[k] * (p.radius / sl);
                    edge[1][k] = p.pos[k] + side[k] * (p.radius / sl);
                }
                const float al = fminf(1.f, fmaxf(0.f, p.alpha * p.alpha2));
                const float cc[4] = {p.color[0], p.color[1], p.color[2], al};
                if (have) {
                    const float* vtx[4] = {prev[0], prev[1], edge[1], edge[0]};
                    const float us[4] = {0.f, 1.f, 1.f, 0.f};
                    for (int c4 = 0; c4 < 4; ++c4) {
                        memcpy(out, vtx[c4], 12);
                        out[3] = out[5] = us[c4];
                        out[4] = out[6] = 0.5f;
                        memcpy(out + 7, c4 < 2 ? pc : cc, 16);
                        out[11] = 0.f;
                        out += kFloats;
                    }
                }
                memcpy(prev, edge, sizeof prev);
                memcpy(pc, cc, sizeof pc);
                have = true;
            }
            if (stats) stats->particles += static_cast<uint32_t>(order_.size());
            order_.clear();
        }
        for (uint32_t idx : order_) {
            const particles::Particle& p = in.p[idx];
            const float rel[3] = {p.pos[0] - pv.eye[0], p.pos[1] - pv.eye[1], p.pos[2] - pv.eye[2]};
            const float depth = dot3(rel, pv.fwd);
            if (depth <= 0.1f) continue;
            float radius = p.radius, alpha = p.alpha * p.alpha2;
            if (vis_on) {
                // [Bin] 0x103cf6d0's list fill: alpha x the alpha scale held to 0..1, radius x the
                // radius scale, before the material's size rules below (in the game's shader).
                alpha *= vis.alpha;
                alpha = alpha < 0.f ? 0.f : (alpha > 1.f ? 1.f : alpha);
                radius *= vis.radius;
            }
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
        const Prog& pg = progs_[hp][m.blendframes ? 1 : 0][m.blend <= vpcf::BLEND_ADDSELF ? m.blend : 0];
        glUseProgram(pg.id);
        // v0.66.0 [SDK] spritecard takes the scene's tonemap scale.
        glUniform4f(pg.params, m.overbright * g_scene, m.addself, 0.f, 0.f);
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
