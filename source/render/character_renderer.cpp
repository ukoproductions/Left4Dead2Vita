#include "character_renderer.h"

#include <initializer_list>
#include <string>

#include "flashlight.h"
#include "infected_tint.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vitaGL.h>
#include <malloc.h>
#include <mutex>
#include <psp2/io/fcntl.h>

#include "../platform/log.h"
#include "../platform/timer.h"

namespace render {

namespace {

// Shaders are CG: they must be created as GL_CG_*_SHADER_EXT (plain GL_VERTEX_SHADER makes
// vitaGL treat the source as GLSL, defer compilation to glLinkProgram and fail the link; first
// hardware run of 0.14.0).
// Skinning vertex program. aBones holds bone indices as unnormalised bytes, aWeights the
// weights as normalised bytes (sum 1). The three weighted 3x4 rows are blended first, then
// applied once to the position and normal. v0.50: lit by a light cube ([SDK] the ambient cube:
// the six colours weighted by the squared normal), the map's own light at the model
// (render::ModelLight) or the old fixed light without one; fog as the world's fog set:
// the amount rides in vColor.a and the fragment adds uFogColor * amount.
#define CR_STR2(x) #x
#define CR_STR(x) CR_STR2(x)
const char* kVsHead =
    "void main(\n"
    "    float3 aPosition,\n    float3 aNormal,\n    float2 aTexCoord,\n    float4 aBones,\n    float4 aWeights,\n"
    "    uniform float4x4 uVP,\n    uniform float4 uBones[" CR_STR(384) "],\n    uniform float3 uCube[6],\n    uniform float3 uFog,\n"
    "    float4 out gl_Position : POSITION,\n    float4 out vColor : COLOR,\n    float2 out vTex : TEXCOORD0)\n"
    "{\n"
    "    int i0 = int(aBones.x) * 3, i1 = int(aBones.y) * 3, i2 = int(aBones.z) * 3;\n"
    "    float4 r0 = uBones[i0] * aWeights.x + uBones[i1] * aWeights.y + uBones[i2] * aWeights.z;\n"
    "    float4 r1 = uBones[i0 + 1] * aWeights.x + uBones[i1 + 1] * aWeights.y + uBones[i2 + 1] * aWeights.z;\n"
    "    float4 r2 = uBones[i0 + 2] * aWeights.x + uBones[i1 + 2] * aWeights.y + uBones[i2 + 2] * aWeights.z;\n";
const char* kVsTail =  // appended to kVsHead
    "    float4 p = float4(aPosition, 1.0);\n"
    "    float3 wp = float3(dot(r0, p), dot(r1, p), dot(r2, p));\n"
    "    float3 n = normalize(float3(dot(r0.xyz, aNormal), dot(r1.xyz, aNormal), dot(r2.xyz, aNormal)));\n"
    "    float3 n2 = n * n;\n"
    "    float3 up = step(float3(0.0, 0.0, 0.0), n);\n"
    "    float3 lit = n2.x * lerp(uCube[1], uCube[0], up.x) + n2.y * lerp(uCube[3], uCube[2], up.y) +\n"
    "                 n2.z * lerp(uCube[5], uCube[4], up.z);\n"
    "    gl_Position = mul(float4(wp, 1.0), uVP);\n"
    "    float f = saturate((gl_Position.w - uFog.x) * uFog.y) * uFog.z;\n"
    "    vColor = float4(lit * (1.0 - f), f);\n"
    "    vTex = aTexCoord;\n"
    "}\n";
static_assert(kMaxSkinBones * 3 == 384, "keep the shader array size in sync");

const char* kFs =
    "float4 main(float4 vColor : COLOR, float2 vTex : TEXCOORD0, uniform sampler2D uTex, uniform float3 uFogColor) : COLOR\n"
    "{\n    float4 t = tex2D(uTex, vTex);\n    return float4(t.rgb * vColor.rgb + uFogColor * vColor.a, 1.0);\n}\n";

// v0.49: Infected-shader materials (source/shared/infected_tint.h): the tint base's alpha is
// the luminance, its colour the skin mask; uPal (unit 1) the palette, uTint = (skin row v, cloth
// row v, u scale, u offset).
const char* kFsTint =
    "float4 main(float4 vColor : COLOR, float2 vTex : TEXCOORD0, uniform sampler2D uTex, uniform sampler2D uPal,\n"
    "            uniform float4 uTint, uniform float3 uFogColor) : COLOR\n"
    "{\n    float4 b = tex2D(uTex, vTex);\n    float u = b.a * uTint.z + uTint.w;\n"
    "    float3 s = tex2D(uPal, float2(u, uTint.x)).rgb;\n    float3 c = tex2D(uPal, float2(u, uTint.y)).rgb;\n"
    "    return float4(lerp(c, s, b.g) * vColor.rgb + uFogColor * vColor.a, 1.0);\n}\n";

// v0.50.2: the same with the wound cut: the bind-pose position rides in vRef; a fragment
// inside either ellipsoid (uCut rows, cutout::rows) is discarded. [Ours] no ragged edge texture
// ($WOUNDCUTOUTTEXTURE).
#define CR_CUT_HEAD(extra)                                                                                     \
    "float4 main(float4 vColor : COLOR, float2 vTex : TEXCOORD0, float3 vRef : TEXCOORD1, uniform sampler2D uTex,\n" \
    extra "            uniform float4 uCut[6], uniform float3 uFogColor) : COLOR\n"                               \
    "{\n"                                                                                                      \
    "    float3 a = float3(dot(uCut[0].xyz, vRef) + uCut[0].w, dot(uCut[1].xyz, vRef) + uCut[1].w, dot(uCut[2].xyz, vRef) + uCut[2].w);\n" \
    "    float3 b = float3(dot(uCut[3].xyz, vRef) + uCut[3].w, dot(uCut[4].xyz, vRef) + uCut[4].w, dot(uCut[5].xyz, vRef) + uCut[5].w);\n" \
    "    clip(min(dot(a, a), dot(b, b)) - 1.0);\n"
const char* kFsCut =
    CR_CUT_HEAD("")
    "    float4 t = tex2D(uTex, vTex);\n    return float4(t.rgb * vColor.rgb + uFogColor * vColor.a, 1.0);\n}\n";
const char* kFsTintCut =
    CR_CUT_HEAD("            uniform sampler2D uPal, uniform float4 uTint,\n")
    "    float4 bt = tex2D(uTex, vTex);\n    float u = bt.a * uTint.z + uTint.w;\n"
    "    float3 s = tex2D(uPal, float2(u, uTint.x)).rgb;\n    float3 c = tex2D(uPal, float2(u, uTint.y)).rgb;\n"
    "    return float4(lerp(c, s, bt.g) * vColor.rgb + uFogColor * vColor.a, 1.0);\n}\n";
#undef CR_CUT_HEAD

// v0.50: the glow outline: skinned with at most kOutlineBones bones (a small uniform block:
// vitaGL copies a program's whole uniform block into frame memory for every draw, and the full
// 128-bone block drawn 9 times per mesh for a rack of guns ran it out, c1m2's gun store), the
// silhouette pushed out along the screen-space normal by uExpand (NDC units), one colour.
constexpr uint32_t kOutlineBones = 64;
const char* kVsOutline =
    "void main(\n"
    "    float3 aPosition,\n    float3 aNormal,\n    float4 aBones,\n    float4 aWeights,\n"
    "    uniform float4x4 uVP,\n    uniform float4 uBones[192],\n    uniform float2 uExpand,\n"
    "    float4 out gl_Position : POSITION)\n"
    "{\n"
    "    int i0 = int(aBones.x) * 3, i1 = int(aBones.y) * 3, i2 = int(aBones.z) * 3;\n"
    "    float4 r0 = uBones[i0] * aWeights.x + uBones[i1] * aWeights.y + uBones[i2] * aWeights.z;\n"
    "    float4 r1 = uBones[i0 + 1] * aWeights.x + uBones[i1 + 1] * aWeights.y + uBones[i2 + 1] * aWeights.z;\n"
    "    float4 r2 = uBones[i0 + 2] * aWeights.x + uBones[i1 + 2] * aWeights.y + uBones[i2 + 2] * aWeights.z;\n"
    "    float4 p = float4(aPosition, 1.0);\n"
    "    float3 wp = float3(dot(r0, p), dot(r1, p), dot(r2, p));\n"
    "    float3 n = float3(dot(r0.xyz, aNormal), dot(r1.xyz, aNormal), dot(r2.xyz, aNormal));\n"
    "    float4 c = mul(float4(wp, 1.0), uVP);\n"
    "    float4 cn = mul(float4(wp + n, 1.0), uVP);\n"
    "    float2 d = cn.xy / max(cn.w, 0.01) - c.xy / max(c.w, 0.01);\n"
    "    d = d / max(length(d), 0.000001);\n"
    "    c.xy += d * uExpand * c.w;\n"
    "    gl_Position = c;\n"
    "}\n";
static_assert(kOutlineBones * 3 == 192, "keep the outline shader array size in sync");
const char* kFsOutline = "float4 main(uniform float4 uColor) : COLOR\n{\n    return uColor;\n}\n";

// v0.51.2 the flashlight's pass over a character (render/flashlight.h, [SDK] DoFlashlight, the
// same terms as the world's pass), added with GL_ONE, GL_ONE after the model's own draw. One
// program for every material: uTint.z = 0 is untinted, an unused cut ellipsoid cuts nothing.
const char* kVsFlashChar =
    "void main(\n"
    "    float3 aPosition,\n    float3 aNormal,\n    float2 aTexCoord,\n    float4 aBones,\n    float4 aWeights,\n"
    "    uniform float4x4 uVP,\n    uniform float4 uBones[" CR_STR(384) "],\n    uniform float3 uFog,\n"
    "    float4 out gl_Position : POSITION,\n    float2 out vTex : TEXCOORD0,\n    float4 out vWorld : TEXCOORD1,\n"
    "    float3 out vNormal : TEXCOORD2,\n    float3 out vRef : TEXCOORD3)\n"
    "{\n"
    "    int i0 = int(aBones.x) * 3, i1 = int(aBones.y) * 3, i2 = int(aBones.z) * 3;\n"
    "    float4 r0 = uBones[i0] * aWeights.x + uBones[i1] * aWeights.y + uBones[i2] * aWeights.z;\n"
    "    float4 r1 = uBones[i0 + 1] * aWeights.x + uBones[i1 + 1] * aWeights.y + uBones[i2 + 1] * aWeights.z;\n"
    "    float4 r2 = uBones[i0 + 2] * aWeights.x + uBones[i1 + 2] * aWeights.y + uBones[i2 + 2] * aWeights.z;\n"
    "    float4 p = float4(aPosition, 1.0);\n"
    "    float3 wp = float3(dot(r0, p), dot(r1, p), dot(r2, p));\n"
    "    vNormal = float3(dot(r0.xyz, aNormal), dot(r1.xyz, aNormal), dot(r2.xyz, aNormal));\n"
    "    gl_Position = mul(float4(wp, 1.0), uVP);\n"
    "    vWorld = float4(wp, saturate((gl_Position.w - uFog.x) * uFog.y) * uFog.z);\n"
    "    vTex = aTexCoord;\n"
    "    vRef = aPosition;\n"
    "}\n";
const char* kFsFlashChar =
    "float4 main(float2 vTex : TEXCOORD0, float4 vWorld : TEXCOORD1, float3 vNormal : TEXCOORD2, float3 vRef : TEXCOORD3,\n"
    "            uniform sampler2D uTex, uniform sampler2D uPal, uniform sampler2D uCookie, uniform float4 uTint,\n"
    "            uniform float4 uCut[6], uniform float4x4 uFlashVP, uniform float4 uFlashPos, uniform float4 uAtten) : COLOR\n"
    "{\n"
    "    float3 a = float3(dot(uCut[0].xyz, vRef) + uCut[0].w, dot(uCut[1].xyz, vRef) + uCut[1].w, dot(uCut[2].xyz, vRef) + uCut[2].w);\n"
    "    float3 b = float3(dot(uCut[3].xyz, vRef) + uCut[3].w, dot(uCut[4].xyz, vRef) + uCut[4].w, dot(uCut[5].xyz, vRef) + uCut[5].w);\n"
    "    clip(min(dot(a, a), dot(b, b)) - 1.0);\n"
    "    float4 bt = tex2D(uTex, vTex);\n"
    "    float u = bt.a * uTint.z + uTint.w;\n"
    "    float3 tinted = lerp(tex2D(uPal, float2(u, uTint.y)).rgb, tex2D(uPal, float2(u, uTint.x)).rgb, bt.g);\n"
    "    float3 albedo = uTint.z != 0.0 ? tinted : bt.rgb;\n"
    "    float4 lp = mul(float4(vWorld.xyz, 1.0), uFlashVP);\n"
    "    float3 c = tex2D(uCookie, float2(0.5, -0.5) * (lp.xy / max(lp.w, 0.001)) + 0.5).rgb * step(0.0, lp.w);\n"
    "    float3 l = uFlashPos.xyz - vWorld.xyz;\n"
    "    float d = length(l);\n"
    "    l = l / d;\n"
    "    float nl = saturate(dot(normalize(vNormal), l));\n"
    "    float at = saturate(uAtten.x + uAtten.y / d + uAtten.z / (d * d)) * saturate((uFlashPos.w - d) / (0.4 * uFlashPos.w));\n"
    "    return float4(albedo * c * (nl * at * uAtten.w * (1.0 - vWorld.w)), 1.0);\n"
    "}\n";

// The flashlight program, shared by every CharacterRenderer (compiled once: a link costs seconds).
struct FlashCharProgram {
    unsigned id = 0;
    int vp = -1, bones = -1, fog = -1, tex = -1, pal = -1, cookie = -1, tint = -1, cut = -1, flash_vp = -1, flash_pos = -1, atten = -1;
    bool tried = false;
};
FlashCharProgram g_fc;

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

bool CharacterModel::load(const char* data_dir, const char* model_name, TexFilter filter, const char* dir) {
    unload();
    snprintf(name, sizeof name, "%s", model_name);
    char path[192];
    snprintf(path, sizeof path, "%s/%s/%s.vchr", data_dir, dir, model_name);
    const uint64_t t0 = plat::now_us();
    int code = 0;
    if (!plat::read_file(path, &file, &code)) {
        LOGI("character %s: read failed 0x%08X%s", model_name, static_cast<unsigned>(code), code == -1 ? " (out of memory)" : "");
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
    owned = static_cast<uint8_t*>(calloc(nt ? nt : 1, 1));
    pal = static_cast<unsigned*>(calloc(h.materials.count ? h.materials.count : 1, sizeof(unsigned)));
    tint = static_cast<float*>(calloc(nt ? nt * 4 : 4, sizeof(float)));
    for (uint32_t m = 0; m < h.materials.count; ++m) {
        const vchrfmt::VchrMaterial& mat = view.materials[m];
        if (!(mat.flags & vchrfmt::VCHRM_TINTED) || (mat.flags & vchrfmt::VCHRM_NODRAW)) continue;
        uint32_t pw = 0, ph = 0;
        pal[m] = acquire_vtex(data_dir, view.str(mat.reserved), filter, nullptr, nullptr, &pw, &ph);
        for (uint32_t v = 0; v < h.variant_count; ++v) {
            int skin = 0, cloth = 0;
            tintfmt::variant_rows(static_cast<int>(v), static_cast<int>(ph / 2), static_cast<int>(ph / 2), &skin, &cloth);
            tintfmt::shader_tint(skin, cloth, static_cast<int>(pw), static_cast<int>(ph), tint + (m * h.variant_count + v) * 4);
        }
    }
    for (uint32_t m = 0; m < h.materials.count; ++m) {
        const vchrfmt::VchrMaterial& mat = view.materials[m];
        if (mat.flags & vchrfmt::VCHRM_NODRAW) continue;  // no texture to load
        for (uint32_t v = 0; v < h.variant_count; ++v) {
            char tn[192];
            if (mat.flags & vchrfmt::VCHRM_VARIANTS) snprintf(tn, sizeof tn, "%s_v%u", view.str(mat.texture), v);
            else snprintf(tn, sizeof tn, "%s", view.str(mat.texture));
            // Non-variant materials share one texture across variants.
            if (!(mat.flags & vchrfmt::VCHRM_VARIANTS) && v > 0) {
                tex[m * h.variant_count + v] = tex[m * h.variant_count];
                continue;
            }
            // v0.43.3: the tint variants are extra copies of the same texture. When GPU memory
            // runs low (big maps such as No Mercy), a variant shares variant 0 instead of
            // failing, and a failed load also falls back to one that loaded, so an infected is
            // never drawn with the plain white texture while any of its textures exist. [Ours]
            // the reserve kept free for the rest of the map (particles, props, other models).
            constexpr size_t kReserve = 6u * 1024u * 1024u;
            if (v > 0 && tex[m * h.variant_count] &&
                vglMemFree(VGL_MEM_VRAM) + vglMemFree(VGL_MEM_RAM) < kReserve + 512u * 1024u) {
                tex[m * h.variant_count + v] = tex[m * h.variant_count];
                ++tex_shared;
                continue;
            }
            uint32_t bytes = 0;
            bool was_shared = false;
            unsigned t = acquire_vtex(data_dir, tn, filter, &bytes, &was_shared);
            if (t) {
                owned[m * h.variant_count + v] = 1;
                if (was_shared) {
                    ++tex_shared;
                } else {
                    ++tex_loaded;
                    tex_bytes += bytes;
                }
            } else {
                ++tex_failed;
                for (uint32_t k = 0; k < v && !t; ++k) t = tex[m * h.variant_count + k];
            }
            tex[m * h.variant_count + v] = t;
        }
    }
    ok = true;
    LOGI("character %s: %u bones, %u verts, %u tris, %u meshes, %u materials x %u variants, %u textures (%u failed, %u shared, "
         "%u KB new), free VRAM %u KB, RAM %u KB, %.1f ms",
         model_name, h.bones.count, h.vertices.count, h.indices.count / 3, h.meshes.count, h.materials.count, h.variant_count,
         tex_loaded, tex_failed, tex_shared, tex_bytes / 1024, static_cast<unsigned>(vglMemFree(VGL_MEM_VRAM) / 1024),
         static_cast<unsigned>(vglMemFree(VGL_MEM_RAM) / 1024), (plat::now_us() - t0) / 1000.0);
    return true;
}

void CharacterModel::unload() {
    if (tex && view.header) {
        const uint32_t nt = view.header->materials.count * view.header->variant_count;
        // v0.49: one release per reference taken (copies made for shared variants took none).
        for (uint32_t i = 0; i < nt; ++i)
            if (tex[i] && owned && owned[i]) release_vtex(tex[i]);
    }
    free(tex);
    tex = nullptr;
    free(owned);
    owned = nullptr;
    if (pal && view.header)
        for (uint32_t m = 0; m < view.header->materials.count; ++m)
            if (pal[m]) release_vtex(pal[m]);
    free(pal);
    pal = nullptr;
    free(tint);
    tint = nullptr;
    if (vbo) glDeleteBuffers(1, &vbo);
    if (ibo) glDeleteBuffers(1, &ibo);
    vbo = ibo = 0;
    file.release();
    view = vchrfmt::VchrView();
    tex_bytes = tex_loaded = tex_failed = tex_shared = 0;
    ok = false;
}

namespace {
// v0.54.7: the libraries loaded now (their objects live in fixed arrays, never move).
constexpr int kMaxLoadedLibs = 256;
AnimLibrary* g_loaded_libs[kMaxLoadedLibs];
int g_loaded_lib_count = 0;

// v0.55: the on-demand reads (any thread; one at a time) and their cost this window.
constexpr uint32_t kSplitFrom = 128u * 1024u;  // [Ours] smaller libraries load whole
std::mutex g_fetch_mu;
struct FetchStats {
    uint32_t reads = 0, bytes = 0, failed = 0;
    double ms = 0, slowest_ms = 0;
    char slowest[64] = {};
};
FetchStats g_fetch;

bool pread_all(SceUID fd, void* dst, uint32_t bytes, uint64_t at) {
    uint8_t* p = static_cast<uint8_t*>(dst);
    while (bytes) {
        const int r = sceIoPread(fd, p, bytes, static_cast<SceOff>(at));
        if (r <= 0) return false;
        p += r;
        at += static_cast<uint32_t>(r);
        bytes -= static_cast<uint32_t>(r);
    }
    return true;
}
}  // namespace

bool AnimLibrary::load_split(const char* path) {
    const SceUID f = sceIoOpen(path, SCE_O_RDONLY, 0);
    if (f < 0) return false;
    const SceOff end = sceIoLseek(f, 0, SCE_SEEK_END);
    vchrfmt::VanmHeader h;
    if (end < static_cast<SceOff>(kSplitFrom) || end > 0x7FFFFFFF || !pread_all(f, &h, sizeof h, 0) ||
        memcmp(h.magic, vchrfmt::kVanmMagic, 4) != 0 || h.version != vchrfmt::kVanmVersion || h.file_size != static_cast<uint32_t>(end) ||
        h.blob.offset < sizeof h || h.blob.offset > h.file_size) {
        sceIoClose(f);
        return false;  // small, or not as expected: the whole-file path loads it (and says why not)
    }
    // Everything before the blob (header, bones, animations, sequences ...) says where the
    // animation data lies.
    uint8_t* head = static_cast<uint8_t*>(malloc(h.blob.offset));
    vchrfmt::VanmSplit sp;
    if (!head || !pread_all(f, head, h.blob.offset, 0) || !vchrfmt::vanm_split(head, h.blob.offset, &sp)) {
        free(head);
        sceIoClose(f);
        return false;
    }
    // The file without it: [0, hole_at) then [hole_at + hole_len, end).
    const uint32_t kept = h.file_size - sp.hole_len;
    uint8_t* buf = static_cast<uint8_t*>(memalign(16, kept + 1));
    bool ok = buf != nullptr;
    if (ok) {
        memcpy(buf, head, h.blob.offset);
        ok = pread_all(f, buf + h.blob.offset, sp.hole_at - h.blob.offset, h.blob.offset) &&
             pread_all(f, buf + sp.hole_at, kept - sp.hole_at, uint64_t(sp.hole_at) + sp.hole_len);
    }
    free(head);
    const char* err = nullptr;
    if (ok && !vchrfmt::parse_vanm(buf, kept, &view, &err, &sp)) {
        LOGI("animation library %s: not split (%s); loading it whole", name, err);
        ok = false;
    }
    if (ok) {
        anim_data = static_cast<const uint8_t**>(calloc(view.header->anims.count, sizeof *anim_data));
        failed = static_cast<uint8_t*>(calloc(view.header->anims.count, 1));
        ok = anim_data && failed;
    }
    if (!ok) {
        free(buf);
        free(anim_data);
        free(failed);
        anim_data = nullptr;
        failed = nullptr;
        view = vchrfmt::VanmView();
        sceIoClose(f);
        return false;
    }
    buf[kept] = 0;
    file.data = buf;
    file.size = kept;
    fd = f;
    blob_at = h.blob.offset;
    view.anim_data = anim_data;
    view.fetch = &AnimLibrary::fetch_thunk;
    view.fetch_ctx = this;
    return true;
}

// Any thread (the posing workers too): reads animation `k`'s data, checks it, publishes it.
const uint8_t* AnimLibrary::fetch(uint32_t k) {
    std::lock_guard<std::mutex> lock(g_fetch_mu);
    if (const uint8_t* p = __atomic_load_n(&anim_data[k], __ATOMIC_ACQUIRE)) return p;  // another thread read it
    if (failed[k]) return nullptr;
    const uint64_t t0 = plat::now_us();
    const vchrfmt::VanmAnim& a = view.anims[k];
    const uint32_t n = a.frame_data + a.frames * a.frame_stride - a.channel_flags;
    uint8_t* p = static_cast<uint8_t*>(malloc(n));
    bool ok = p && fd >= 0 && pread_all(fd, p, n, uint64_t(blob_at) + a.channel_flags);
    if (ok) {
        // The checks a whole file gets at load: the stride from the channel flags.
        uint32_t cb = 0, stride = 0;
        vchrfmt::vanm_anim_sizes(p, view.bone_count(), &cb, &stride);
        ok = stride == a.frame_stride && uint64_t(a.constants) + cb <= a.frame_data;
    }
    const double ms = (plat::now_us() - t0) / 1000.0;
    if (!ok) {
        free(p);
        failed[k] = 1;
        ++g_fetch.failed;
        LOGI("animation library %s: animation %u (%s) could not be read; it plays the bind pose", name, k, view.str(a.name));
        return nullptr;
    }
    __atomic_store_n(&anim_data[k], p, __ATOMIC_RELEASE);
    read_bytes += n;
    ++g_fetch.reads;
    g_fetch.bytes += n;
    g_fetch.ms += ms;
    if (ms > g_fetch.slowest_ms) {
        g_fetch.slowest_ms = ms;
        snprintf(g_fetch.slowest, sizeof g_fetch.slowest, "%s", view.str(a.name));
    }
    return p;
}

bool AnimLibrary::load(const char* data_dir, const char* lib_name, const char* dir) {
    unload();
    snprintf(name, sizeof name, "%s", lib_name);
    char path[192];
    snprintf(path, sizeof path, "%s/%s/%s.vanm", data_dir, dir, lib_name);
    const uint64_t t0 = plat::now_us();
    if (load_split(path)) {  // v0.55
        ok = true;
        view.used = static_cast<uint8_t*>(calloc(view.header->anims.count ? view.header->anims.count : 1, 1));
        if (g_loaded_lib_count < kMaxLoadedLibs) g_loaded_libs[g_loaded_lib_count++] = this;
        LOGI("animation library %s: %u bones, %u animations, %u sequences, %u KB (%u KB kept; animations read when first used), %.1f ms",
             lib_name, view.header->bones.count, view.header->anims.count, view.header->sequences.count,
             static_cast<unsigned>(view.header->file_size / 1024), static_cast<unsigned>(file.size / 1024), (plat::now_us() - t0) / 1000.0);
        return true;
    }
    int code = 0;
    if (!plat::read_file(path, &file, &code)) {
        LOGI("animation library %s: read failed 0x%08X%s", lib_name, static_cast<unsigned>(code), code == -1 ? " (out of memory)" : "");
        return false;
    }
    const char* err = nullptr;
    if (!vchrfmt::parse_vanm(file.data, file.size, &view, &err)) {
        LOGI("animation library %s: invalid: %s", lib_name, err);
        file.release();
        return false;
    }
    ok = true;
    view.used = static_cast<uint8_t*>(calloc(view.header->anims.count ? view.header->anims.count : 1, 1));  // v0.54.7
    if (g_loaded_lib_count < kMaxLoadedLibs) g_loaded_libs[g_loaded_lib_count++] = this;
    LOGI("animation library %s: %u bones, %u animations, %u sequences, %u KB, %.1f ms", lib_name, view.header->bones.count,
         view.header->anims.count, view.header->sequences.count, static_cast<unsigned>(file.size / 1024),
         (plat::now_us() - t0) / 1000.0);
    return true;
}

void AnimLibrary::unload() {
    for (int i = 0; i < g_loaded_lib_count; ++i)
        if (g_loaded_libs[i] == this) {
            g_loaded_libs[i] = g_loaded_libs[--g_loaded_lib_count];
            break;
        }
    free(view.used);
    view.used = nullptr;
    if (anim_data) {  // v0.55
        for (uint32_t k = 0; view.header && k < view.header->anims.count; ++k) free(const_cast<uint8_t*>(anim_data[k]));
        free(anim_data);
        anim_data = nullptr;
    }
    free(failed);
    failed = nullptr;
    if (fd >= 0) sceIoClose(fd);
    fd = -1;
    blob_at = read_bytes = 0;
    file.release();
    view = vchrfmt::VanmView();
    ok = false;
}

void anim_usage_report(bool per_library) {
    uint64_t file_b = 0, anim_b = 0, used_b = 0, kept_b = 0;
    uint32_t anims = 0, used = 0, split = 0;
    for (int i = 0; i < g_loaded_lib_count; ++i) {
        const AnimLibrary& l = *g_loaded_libs[i];
        const vchrfmt::VanmView& v = l.view;
        if (!v.header || !v.used) continue;
        uint64_t lb = 0, lu = 0;
        uint32_t ln = 0;
        for (uint32_t k = 0; k < v.header->anims.count; ++k) {
            const vchrfmt::VanmAnim& a = v.anims[k];
            // [vchr_format.h] an animation's data: channel flags, constants, then the frames.
            const uint64_t b = static_cast<uint64_t>(a.frame_data) + static_cast<uint64_t>(a.frames) * a.frame_stride - a.channel_flags;
            lb += b;
            if (v.used[k]) {
                lu += b;
                ++ln;
            }
        }
        file_b += v.header->file_size;
        kept_b += l.file.size + l.read_bytes;
        if (l.anim_data) ++split;
        anim_b += lb;
        used_b += lu;
        anims += v.header->anims.count;
        used += ln;
        if (per_library)
            LOGI("animations used in %s: %u of %u (%u of %u KB of animation data; file %u KB, in memory %u KB)", l.name, ln,
                 v.header->anims.count, static_cast<unsigned>(lu / 1024), static_cast<unsigned>(lb / 1024),
                 static_cast<unsigned>(v.header->file_size / 1024), static_cast<unsigned>((l.file.size + l.read_bytes) / 1024));
    }
    LOGI("animations used: %u of %u in %d libraries (%u split), %u of %u KB of animation data; in memory %u KB of %u KB of files",
         used, anims, g_loaded_lib_count, split, static_cast<unsigned>(used_b / 1024), static_cast<unsigned>(anim_b / 1024),
         static_cast<unsigned>(kept_b / 1024), static_cast<unsigned>(file_b / 1024));
    FetchStats w;
    {
        std::lock_guard<std::mutex> lock(g_fetch_mu);
        w = g_fetch;
        g_fetch = FetchStats();
    }
    if (w.reads || w.failed)
        LOGI("animations read when first used: %u (%u KB) in %.1f ms, slowest %.2f ms (%s), %u failed", w.reads, w.bytes / 1024, w.ms,
             w.slowest_ms, w.slowest, w.failed);
}

int AnimLibrary::find_sequence(const char* label) const {
    if (!ok) return -1;
    for (uint32_t i = 0; i < view.header->sequences.count; ++i)
        if (strcmp(view.str(view.sequences[i].label), label) == 0) return static_cast<int>(i);
    return -1;
}

bool CharacterRenderer::link(Program& p, const char* fs_src, const char* what, bool cut) {
    static char src[4096];
    snprintf(src, sizeof src, "%s%s", kVsHead, kVsTail);
    if (cut) {
        // The bind-pose position out as vRef (TEXCOORD1).
        std::string v(src);
        const std::string o = "float2 out vTex : TEXCOORD0)";
        const size_t at = v.find(o);
        if (at == std::string::npos) return false;
        v.replace(at, o.size(), "float2 out vTex : TEXCOORD0,\n    float3 out vRef : TEXCOORD1)");
        v.insert(v.rfind("}"), "    vRef = aPosition;\n");
        snprintf(src, sizeof src, "%s", v.c_str());
    }
    GLuint vs = compile(GL_CG_VERTEX_SHADER_EXT, src, "character vertex");
    GLuint fs = compile(GL_CG_FRAGMENT_SHADER_EXT, fs_src, what);
    if (!vs || !fs) return false;
    p.id = glCreateProgram();
    glAttachShader(p.id, vs);
    glAttachShader(p.id, fs);
    glBindAttribLocation(p.id, 0, "aPosition");
    glBindAttribLocation(p.id, 1, "aNormal");
    glBindAttribLocation(p.id, 2, "aTexCoord");
    glBindAttribLocation(p.id, 3, "aBones");
    glBindAttribLocation(p.id, 4, "aWeights");
    glLinkProgram(p.id);
    GLint ok = 0;
    glGetProgramiv(p.id, GL_LINK_STATUS, &ok);
    if (!ok) {
        LOGI("%s program link failed", what);
        glDeleteProgram(p.id);
        p.id = 0;
        return false;
    }
    p.vp = glGetUniformLocation(p.id, "uVP");
    p.bones = glGetUniformLocation(p.id, "uBones");
    p.cube = glGetUniformLocation(p.id, "uCube");
    p.fog = glGetUniformLocation(p.id, "uFog");
    p.fog_color = glGetUniformLocation(p.id, "uFogColor");
    p.tex = glGetUniformLocation(p.id, "uTex");
    p.pal = glGetUniformLocation(p.id, "uPal");
    p.tint = glGetUniformLocation(p.id, "uTint");
    p.cut = glGetUniformLocation(p.id, "uCut");
    return p.bones != -1 && (!cut || p.cut != -1);
}

bool CharacterRenderer::init() {
    const uint64_t t0 = plat::now_us();
    if (!link(prog_, kFs, "character fragment")) return false;
    if (!g_fc.tried) {  // v0.51.2 the flashlight pass (optional: without it characters are not lit by it)
        g_fc.tried = true;
        GLuint vs = compile(GL_CG_VERTEX_SHADER_EXT, kVsFlashChar, "character flashlight vertex");
        GLuint fs = compile(GL_CG_FRAGMENT_SHADER_EXT, kFsFlashChar, "character flashlight fragment");
        if (vs && fs) {
            g_fc.id = glCreateProgram();
            glAttachShader(g_fc.id, vs);
            glAttachShader(g_fc.id, fs);
            glBindAttribLocation(g_fc.id, 0, "aPosition");
            glBindAttribLocation(g_fc.id, 1, "aNormal");
            glBindAttribLocation(g_fc.id, 2, "aTexCoord");
            glBindAttribLocation(g_fc.id, 3, "aBones");
            glBindAttribLocation(g_fc.id, 4, "aWeights");
            glLinkProgram(g_fc.id);
            GLint ok = 0;
            glGetProgramiv(g_fc.id, GL_LINK_STATUS, &ok);
            if (!ok) {
                glDeleteProgram(g_fc.id);
                g_fc.id = 0;
            } else {
                g_fc.vp = glGetUniformLocation(g_fc.id, "uVP");
                g_fc.bones = glGetUniformLocation(g_fc.id, "uBones");
                g_fc.fog = glGetUniformLocation(g_fc.id, "uFog");
                g_fc.tex = glGetUniformLocation(g_fc.id, "uTex");
                g_fc.pal = glGetUniformLocation(g_fc.id, "uPal");
                g_fc.cookie = glGetUniformLocation(g_fc.id, "uCookie");
                g_fc.tint = glGetUniformLocation(g_fc.id, "uTint");
                g_fc.cut = glGetUniformLocation(g_fc.id, "uCut");
                g_fc.flash_vp = glGetUniformLocation(g_fc.id, "uFlashVP");
                g_fc.flash_pos = glGetUniformLocation(g_fc.id, "uFlashPos");
                g_fc.atten = glGetUniformLocation(g_fc.id, "uAtten");
            }
        }
        LOGI("character flashlight program: %s", g_fc.id ? "ready" : "unavailable");
    }
    // v0.49: optional; without it a tinted infected draws its grey tint base.
    if (!link(tint_, kFsTint, "character tint fragment") || tint_.pal == -1 || tint_.tint == -1) {
        LOGI("character tint program unavailable");
        tint_ = Program();
    }
    // v0.50.2: the wound programs (optional: without them wounds do not cut).
    if (!link(cutp_, kFsCut, "character cut fragment", true)) {
        LOGI("character cut program unavailable: wounds are not cut");
        cutp_ = Program();
    } else if (tint_.id && (!link(cutt_, kFsTintCut, "character tint cut fragment", true) || cutt_.pal == -1 || cutt_.tint == -1)) {
        LOGI("character tint cut program unavailable");
        cutt_ = Program();
    }
    // v0.50: the glow outline program (optional: without it nothing glows).
    {
        GLuint vs = compile(GL_CG_VERTEX_SHADER_EXT, kVsOutline, "outline vertex");
        GLuint fs = compile(GL_CG_FRAGMENT_SHADER_EXT, kFsOutline, "outline fragment");
        if (vs && fs) {
            outline_.id = glCreateProgram();
            glAttachShader(outline_.id, vs);
            glAttachShader(outline_.id, fs);
            glBindAttribLocation(outline_.id, 0, "aPosition");
            glBindAttribLocation(outline_.id, 1, "aNormal");
            glBindAttribLocation(outline_.id, 3, "aBones");
            glBindAttribLocation(outline_.id, 4, "aWeights");
            glLinkProgram(outline_.id);
            GLint ok = 0;
            glGetProgramiv(outline_.id, GL_LINK_STATUS, &ok);
            if (!ok) {
                LOGI("outline program link failed");
                glDeleteProgram(outline_.id);
                outline_.id = 0;
            } else {
                outline_.vp = glGetUniformLocation(outline_.id, "uVP");
                outline_.bones = glGetUniformLocation(outline_.id, "uBones");
                outline_.tint = glGetUniformLocation(outline_.id, "uColor");
                outline_.pal = glGetUniformLocation(outline_.id, "uExpand");
            }
        }
    }
    const uint8_t px[4] = {255, 255, 255, 255};
    glGenTextures(1, &white_);
    glBindTexture(GL_TEXTURE_2D, white_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    LOGI("character program ready in %.0f ms", (plat::now_us() - t0) / 1000.0);
    return true;
}

const Flashlight* g_flashlight = nullptr;

void CharacterRenderer::begin(const rmath::Mat4& vp, const float fog[3], const float fog_color[3]) {
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);
    for (const Program* pp : {&cutt_, &cutp_, &tint_, &prog_}) {  // prog_ last: it stays bound
        const Program& p = *pp;
        if (!p.id) continue;
        glUseProgram(p.id);
        glUniformMatrix4fv(p.vp, 1, GL_FALSE, vp.m);
        glUniform3f(p.fog, fog[0], fog[1], fog[2]);
        glUniform3f(p.fog_color, fog_color[0], fog_color[1], fog_color[2]);
        glUniform1i(p.tex, 0);
        if (p.pal != -1) glUniform1i(p.pal, 1);
    }
    cur_ = &prog_;
    cutting_ = false;
    vp_ = vp;
    memcpy(fog_, fog, sizeof fog_);
    ModelLight::fallback(cube_);
    // v0.51.2 the flashlight this frame.
    flash_ = g_fc.id && g_flashlight && g_flashlight->lit();
    if (flash_) {
        const Flashlight& fl = *g_flashlight;
        flash_frustum_ = rmath::frustum_from(fl.vp);
        const float pos4[4] = {fl.pos[0], fl.pos[1], fl.pos[2], fl.far_z};
        glUseProgram(g_fc.id);
        glUniformMatrix4fv(g_fc.vp, 1, GL_FALSE, vp.m);
        glUniform3f(g_fc.fog, fog[0], fog[1], fog[2]);
        glUniform1i(g_fc.tex, 0);
        glUniform1i(g_fc.pal, 1);
        glUniform1i(g_fc.cookie, 2);
        glUniformMatrix4fv(g_fc.flash_vp, 1, GL_FALSE, fl.vp.m);
        glUniform4fv(g_fc.flash_pos, 1, pos4);
        glUniform4f(g_fc.atten, Flashlight::kConstant, Flashlight::kLinear, Flashlight::kQuadratic, Flashlight::kScale);
        glActiveTexture(GL_TEXTURE2);
        glBindTexture(GL_TEXTURE_2D, fl.cookie);
        glUseProgram(prog_.id);
    }
    glActiveTexture(GL_TEXTURE0);
    for (int i = 0; i < 5; ++i) glEnableVertexAttribArray(static_cast<GLuint>(i));
}

// v0.51.2 the flashlight's pass over the model just drawn, when its box can be in the light.
// [Ours] the test: the bind-pose box carried by bone 0 and grown by half its diagonal (a posed
// limb can reach beyond the bind pose); only skips models certainly outside.
void CharacterRenderer::flash_pass(const CharacterModel& m, const float* skin, uint32_t variant, uint32_t body,
                                   CharacterDrawStats* stats) {
    const vchrfmt::VchrHeader& h = *m.view.header;
    {
        const float* b0 = skin;  // bone 0's 3x4 rows
        float mn[3] = {1e30f, 1e30f, 1e30f}, mx[3] = {-1e30f, -1e30f, -1e30f};
        float diag = 0;
        for (int k = 0; k < 3; ++k) diag += (h.bounds_max[k] - h.bounds_min[k]) * (h.bounds_max[k] - h.bounds_min[k]);
        const float grow = 0.5f * sqrtf(diag);
        for (int c = 0; c < 8; ++c) {
            const float p[3] = {(c & 1) ? h.bounds_max[0] : h.bounds_min[0], (c & 2) ? h.bounds_max[1] : h.bounds_min[1],
                                (c & 4) ? h.bounds_max[2] : h.bounds_min[2]};
            for (int r = 0; r < 3; ++r) {
                const float w = b0[r * 4] * p[0] + b0[r * 4 + 1] * p[1] + b0[r * 4 + 2] * p[2] + b0[r * 4 + 3];
                if (w - grow < mn[r]) mn[r] = w - grow;
                if (w + grow > mx[r]) mx[r] = w + grow;
            }
        }
        if (rmath::aabb_outside(flash_frustum_, mn, mx)) return;
    }
    glUseProgram(g_fc.id);
    glUniform4fv(g_fc.bones, static_cast<GLsizei>(h.bones.count * 3), skin);
    static const float kNoCut[24] = {0, 0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0};
    glUniform4fv(g_fc.cut, 6, cutting_ ? cuts_ : kNoCut);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    glDepthMask(GL_FALSE);  // the frame's depth test is GL_LEQUAL (the world sets it): equal depth passes
    static const float kNoTint[4] = {0, 0, 0, 0};
    for (uint32_t i = 0; i < h.meshes.count; ++i) {
        const vchrfmt::VchrMesh& me = m.view.meshes[i];
        if (me.material < h.materials.count && (m.view.materials[me.material].flags & vchrfmt::VCHRM_NODRAW)) continue;
        const int part = vchrfmt::mesh_body_part(me);
        if (part >= 0 && (part >= 8 || static_cast<int>((body >> (part * 4)) & 15u) != vchrfmt::mesh_submodel(me))) continue;
        const unsigned t = m.tex[me.material * h.variant_count + variant];
        const bool tinted = m.pal && me.material < h.materials.count && m.pal[me.material] && t;
        glUniform4fv(g_fc.tint, 1, tinted ? m.tint + (me.material * h.variant_count + variant) * 4 : kNoTint);
        if (tinted) {
            glActiveTexture(GL_TEXTURE1);
            glBindTexture(GL_TEXTURE_2D, m.pal[me.material]);
            glActiveTexture(GL_TEXTURE0);
        }
        glBindTexture(GL_TEXTURE_2D, t ? t : white_);
        glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(me.index_count), GL_UNSIGNED_SHORT,
                       reinterpret_cast<void*>(static_cast<uintptr_t>(me.index_start) * sizeof(uint16_t)));
        if (stats) ++stats->draws;
    }
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    glUseProgram(cur_->id);
}

void CharacterRenderer::draw(const CharacterModel& m, const float* skin, uint32_t variant, CharacterDrawStats* stats, uint32_t body) {
    if (!m.ok || !cur_) return;
    const vchrfmt::VchrHeader& h = *m.view.header;
    if (variant >= h.variant_count) variant = 0;
    glBindBuffer(GL_ARRAY_BUFFER, m.vbo);
    glUniform4fv(cur_->bones, static_cast<GLsizei>(h.bones.count * 3), skin);
    glUniform3fv(cur_->cube, 6, &cube_[0][0]);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m.ibo);
    const GLsizei stride = sizeof(vchrfmt::VchrVertex);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(vchrfmt::VchrVertex, pos)));
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(vchrfmt::VchrVertex, normal)));
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(vchrfmt::VchrVertex, uv)));
    glVertexAttribPointer(3, 4, GL_UNSIGNED_BYTE, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(vchrfmt::VchrVertex, bone)));
    glVertexAttribPointer(4, 4, GL_UNSIGNED_BYTE, GL_TRUE, stride, reinterpret_cast<void*>(offsetof(vchrfmt::VchrVertex, weight)));
    for (uint32_t i = 0; i < h.meshes.count; ++i) {
        const vchrfmt::VchrMesh& me = m.view.meshes[i];
        if (me.material < h.materials.count && (m.view.materials[me.material].flags & vchrfmt::VCHRM_NODRAW)) continue;
        const int part = vchrfmt::mesh_body_part(me);
        if (part >= 0 && (part >= 8 || static_cast<int>((body >> (part * 4)) & 15u) != vchrfmt::mesh_submodel(me))) continue;
        const unsigned t = m.tex[me.material * h.variant_count + variant];
        // v0.49: a tinted material uses the tint program with its palette on unit 1.
        const bool tinted = tint_.id && m.pal && me.material < h.materials.count && m.pal[me.material] && t;
        const Program* want = tinted ? &tint_ : &prog_;
        if (cutting_) want = tinted ? (cutt_.id ? &cutt_ : &tint_) : &cutp_;
        if (want != cur_) {
            glUseProgram(want->id);
            cur_ = want;
            glUniform4fv(cur_->bones, static_cast<GLsizei>(h.bones.count * 3), skin);
            glUniform3fv(cur_->cube, 6, &cube_[0][0]);
        }
        if (want->cut != -1) glUniform4fv(want->cut, 6, cuts_);
        if (tinted) {
            glUniform4fv(want->tint, 1, m.tint + (me.material * h.variant_count + variant) * 4);
            glActiveTexture(GL_TEXTURE1);
            glBindTexture(GL_TEXTURE_2D, m.pal[me.material]);
            glActiveTexture(GL_TEXTURE0);
        }
        glBindTexture(GL_TEXTURE_2D, t ? t : white_);
        glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(me.index_count), GL_UNSIGNED_SHORT,
                       reinterpret_cast<void*>(static_cast<uintptr_t>(me.index_start) * sizeof(uint16_t)));
        if (stats) {
            ++stats->draws;
            stats->triangles += me.index_count / 3;
        }
    }
    if (flash_) flash_pass(m, skin, variant, body, stats);
    if (stats) {
        ++stats->characters;
        stats->bones += h.bones.count;
    }
}

void CharacterRenderer::set_cuts(const float* rows, int n) {
    cutting_ = n > 0 && cutp_.id != 0;
    if (!cutting_) return;
    // An unused ellipsoid: every point maps to (2, 0, 0), outside.
    for (int e = 0; e < 2; ++e)
        for (int r = 0; r < 3; ++r)
            for (int k = 0; k < 4; ++k)
                cuts_[e * 12 + r * 4 + k] = e < n ? rows[e * 12 + r * 4 + k] : (r == 0 && k == 3 ? 2.f : 0.f);
}

void CharacterRenderer::light_at(const float p[3]) {
    if (g_model_light) g_model_light->cube_at(p, cube_);
    else ModelLight::fallback(cube_);
}

void CharacterRenderer::outline_begin() {
    if (!cur_ || !outline_.id) return;
    glUseProgram(outline_.id);
    cur_ = &outline_;
    glUniformMatrix4fv(outline_.vp, 1, GL_FALSE, vp_.m);
    glDisableVertexAttribArray(2);
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);
    glEnable(GL_STENCIL_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
}

void CharacterRenderer::outline(const CharacterModel& m, const float* skin, const float rgb[3], CharacterDrawStats* stats) {
    if (!m.ok || cur_ != &outline_) return;
    const vchrfmt::VchrHeader& h = *m.view.header;
    if (h.bones.count > kOutlineBones) return;  // [Ours] no glow for a model with more bones (none of the pickups)
    glBindBuffer(GL_ARRAY_BUFFER, m.vbo);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m.ibo);
    glUniform4fv(outline_.bones, static_cast<GLsizei>(h.bones.count * 3), skin);
    glUniform4f(outline_.tint, rgb[0], rgb[1], rgb[2], 1.f);
    const GLsizei stride = sizeof(vchrfmt::VchrVertex);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(vchrfmt::VchrVertex, pos)));
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(vchrfmt::VchrVertex, normal)));
    glVertexAttribPointer(3, 4, GL_UNSIGNED_BYTE, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(vchrfmt::VchrVertex, bone)));
    glVertexAttribPointer(4, 4, GL_UNSIGNED_BYTE, GL_TRUE, stride, reinterpret_cast<void*>(offsetof(vchrfmt::VchrVertex, weight)));
    // Pass 0 marks the silhouette in stencil bit 2; pass 1 draws it pushed out 2 pixels where
    // nothing is marked: a ring round it (as the map props' glow, WorldRenderer::draw_glows).
    glStencilMask(0x02);
    for (int pass = 0; pass < 2; ++pass) {
        if (pass == 0) {
            glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
            glStencilFunc(GL_ALWAYS, 0x02, 0x02);
            glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
            glUniform2f(outline_.pal, 0.f, 0.f);
        } else {
            glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
            glStencilFunc(GL_NOTEQUAL, 0x02, 0x02);
            glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
            glUniform2f(outline_.pal, 2.f * 2.f / 960.f, 2.f * 2.f / 544.f);
        }
        for (uint32_t i = 0; i < h.meshes.count; ++i) {
            const vchrfmt::VchrMesh& me = m.view.meshes[i];
            if (me.material < h.materials.count && (m.view.materials[me.material].flags & vchrfmt::VCHRM_NODRAW)) continue;
            if (vchrfmt::mesh_body_part(me) >= 0 && vchrfmt::mesh_submodel(me) != 0) continue;
            glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(me.index_count), GL_UNSIGNED_SHORT,
                           reinterpret_cast<void*>(static_cast<uintptr_t>(me.index_start) * sizeof(uint16_t)));
            if (stats) ++stats->draws;
        }
    }
}

void CharacterRenderer::outline_end() {
    if (cur_ != &outline_) return;
    glStencilMask(0xFF);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_BLEND);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glEnable(GL_CULL_FACE);
    glEnableVertexAttribArray(2);
    glUseProgram(prog_.id);
    cur_ = &prog_;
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
    cur_ = nullptr;
}

}  // namespace render
