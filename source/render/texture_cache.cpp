// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "texture_cache.h"

#include <string>
#include <vector>

#include <psp2/gxm.h>
#include <stdio.h>
#include <stdlib.h>
#include <vitaGL.h>

#include "../platform/file.h"
#include "../platform/log.h"
#include "../platform/timer.h"
#include "lamp_light.h"

// vitaGL's CPU swizzlers (utils/texture_swizzler.c, linked from libvitaGL.a). Sizes are in
// 4x4 blocks; these are the same calls vitaGL makes for BC textures on its non-transfer path.
extern "C" void SwizzleTexData64Bpp(uint8_t* dst, uint8_t* src, uint32_t x, uint32_t y, uint32_t width, uint32_t height,
                                    uint32_t stride, uint32_t tile_size);
extern "C" void SwizzleTexData128Bpp(uint8_t* dst, uint8_t* src, uint32_t x, uint32_t y, uint32_t width, uint32_t height,
                                     uint32_t stride, uint32_t tile_size);

// vitaGL's own (gxm.c, not in vitaGL.h): frees everything on its purge lists now.
extern "C" void drain_garbage_collector(void);

namespace render {

const char* tex_filter_name(TexFilter f) {
    switch (f) {
        case TexFilter::Trilinear: return "TRILINEAR";
        case TexFilter::Bilinear: return "BILINEAR";
        case TexFilter::Nearest: return "NEAREST";
        default: return "?";
    }
}

namespace {

void apply_filter(unsigned t, TexFilter f) {
    glBindTexture(GL_TEXTURE_2D, t);
    GLint minf = GL_LINEAR_MIPMAP_LINEAR, magf = GL_LINEAR;
    if (f == TexFilter::Bilinear) minf = GL_LINEAR_MIPMAP_NEAREST;
    if (f == TexFilter::Nearest) { minf = GL_NEAREST_MIPMAP_NEAREST; magf = GL_NEAREST; }
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, minf);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, magf);
}

bool is_po2(uint32_t v) { return v && !(v & (v - 1)); }
uint32_t next_po2(uint32_t v) { uint32_t p = 1; while (p < v) p <<= 1; return p; }

// v0.63.4 where the last texture's memory came from (VGL_MEM_ALL: nowhere).
vglMemType g_tex_pool = VGL_MEM_ALL;

// v0.63.4 memory for a texture, from vitaGL's pools in the order vitaGL takes its own GPU data
// from them ([vitaGL source] gpu_utils.c gpu_alloc_mapped_aligned_for_gpu: VRAM, its RAM pool,
// phycont, the cdlg budget), and as it does when all are full: wait for the GPU, free what it
// is done with, try once more. Before, only VRAM and RAM were tried: on c1m2 after c1m1 both
// were full and the survivors' textures failed (drawn white) with 11 MB of phycont free.
void* alloc_texture_memory(uint32_t size) {
    static const vglMemType kOrder[] = {VGL_MEM_VRAM, VGL_MEM_RAM, VGL_MEM_PHYCONT, VGL_MEM_BUDGET};
    for (int pass = 0; pass < 2; ++pass) {
        for (vglMemType type : kOrder)
            if (void* p = vglAlloc(size, type)) {
                g_tex_pool = type;
                return p;
            }
        if (pass == 0) {
            glFinish();
            drain_garbage_collector();
        }
    }
    g_tex_pool = VGL_MEM_ALL;
    return nullptr;
}

// Fast path for power-of-two DXT textures: allocate the whole GXM mip chain once, CPU-swizzle
// every level into it and hand it to vitaGL with vglSetupTexture. This avoids vitaGL's
// per-level realloc + asynchronous sceGxmTransferCopy (which corrupted the heap on hardware,
// and needed a sceGxmTransferFinish per level: ~19.6 s for 26 textures on PS Vita 1000).
// For BC formats the swizzled mip chain is the .vtex layout: levels back to back, each
// ceil(w/4)*ceil(h/4) blocks (see vitaGL gpu_get_compressed_mipchain_size).
unsigned upload_vtex_swizzled(const vmapfmt::VtexView& v, const char* name, TexFilter filter) {
    const vmapfmt::VtexHeader& h = *v.header;
    SceGxmTextureFormat gfmt;
    bool big_blocks = false;
    switch (h.format) {
        case vmapfmt::TEX_DXT1: gfmt = SCE_GXM_TEXTURE_FORMAT_UBC1_ABGR; break;
        case vmapfmt::TEX_DXT3: gfmt = SCE_GXM_TEXTURE_FORMAT_UBC2_ABGR; big_blocks = true; break;
        case vmapfmt::TEX_DXT5: gfmt = SCE_GXM_TEXTURE_FORMAT_UBC3_ABGR; big_blocks = true; break;
        default: return 0;
    }
    uint8_t* mem = static_cast<uint8_t*>(alloc_texture_memory(h.data_size));
    if (!mem) {
        LOGI("texture %s: out of GPU memory (%u bytes)", name, h.data_size);
        return 0;
    }
    for (uint32_t l = 0; l < h.mip_count; ++l) {
        uint32_t off, sz, w, hh;
        if (!v.mip(l, &off, &sz, &w, &hh)) break;
        const uint32_t bw = (w + 3) / 4, bh = (hh + 3) / 4;
        const uint32_t tw = (next_po2(w) + 3) / 4, th = (next_po2(hh) + 3) / 4;
        const uint32_t tile = tw < th ? tw : th;
        uint8_t* src = const_cast<uint8_t*>(v.data + off);
        if (big_blocks) SwizzleTexData128Bpp(mem + off, src, 0, 0, bw, bh, bw, tile);
        else SwizzleTexData64Bpp(mem + off, src, 0, 0, bw, bh, bw, tile);
    }
    GLuint t = 0;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    // Sampler state first: vglSetupTexture keeps it, and the mip count is only applied when
    // the min filter uses mipmaps.
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    apply_filter(t, filter);
    // v0.66.4 [Obs] Vita3K is damaged by levels lower or narrower than one 4x4 block (0xc0000374, some seconds
    // after they are first drawn): there, and only there, the chain ends before them.
    uint32_t levels = h.mip_count;
    if (plat::emulated())
        while (levels > 1 && ((h.width >> (levels - 1)) < 4 || (h.height >> (levels - 1)) < 4)) --levels;
    vglSetupTexture(GL_TEXTURE_2D, mem, gfmt, SCE_GXM_TEXTURE_SWIZZLED, h.width, h.height, static_cast<GLsizei>(levels));
    const GLenum err = glGetError();
    if (err != GL_NO_ERROR) {
        LOGI("texture %s: vglSetupTexture GL error 0x%04X", name, err);
        glDeleteTextures(1, &t);
        return 0;
    }
    return t;
}

// Fast path for power-of-two RGBA8 textures (task 11: the skybox): one allocation for the
// whole mip chain in GXM linear layout, rows padded to at least 8 texels per level (the same
// layout vitaGL's own mipmap generation uses, gpu_utils.c gpu_alloc_mipmaps), then
// vglSetupTexture. Same reasons as above: no per-level realloc or transfer waits.
uint32_t& rgb_saved_bytes() {
    static uint32_t n = 0;
    return n;
}

bool is_lightmap(const char* name) { return strncmp(name, "lightmaps/", 10) == 0; }

// v0.49 (VRAM audit phase 3): an RGBA8 texture whose alpha nobody reads is kept as 3 bytes a
// texel (SCE_GXM_TEXTURE_FORMAT_U8U8U8_BGR: bytes R, G, B, as vitaGL's own GL_RGB uses it). Lossless:
// lightmaps (the world shaders read only .rgb of them) and textures whose alpha is 255 everywhere.
bool rgba8_alpha_unused(const vmapfmt::VtexView& v, const char* name) {
    const vmapfmt::VtexHeader& h = *v.header;
    // Single-level only: vglSetupTexture refused a mipmapped U8U8U8 linear texture on the Vita
    // (concrete/concrete_floor_10, GL error 0x0501, 0.49 c1m3 log). Lightmaps have one level.
    if (h.mip_count != 1) return false;
    if (is_lightmap(name)) return true;
    for (uint32_t l = 0; l < h.mip_count; ++l) {
        uint32_t off, sz, w, hh;
        if (!v.mip(l, &off, &sz, &w, &hh)) return false;
        for (uint32_t k = 0; k < w * hh; ++k)
            if (v.data[off + k * 4 + 3] != 255) return false;
    }
    return true;
}

unsigned upload_vtex_linear_rgba8(const vmapfmt::VtexView& v, const char* name, TexFilter filter) {
    const vmapfmt::VtexHeader& h = *v.header;
    const bool rgb = rgba8_alpha_unused(v, name);
    const uint32_t bpp = rgb ? 3 : 4;
    uint32_t total = 0;
    for (uint32_t l = 0; l < h.mip_count; ++l) {
        uint32_t off, sz, w, hh;
        if (!v.mip(l, &off, &sz, &w, &hh)) return 0;
        total += (w < 8 ? 8 : w) * hh * bpp;
    }
    uint8_t* mem = static_cast<uint8_t*>(alloc_texture_memory(total));
    if (!mem) {
        LOGI("texture %s: out of GPU memory (%u bytes)", name, total);
        return 0;
    }
    uint32_t dst = 0;
    for (uint32_t l = 0; l < h.mip_count; ++l) {
        uint32_t off, sz, w, hh;
        v.mip(l, &off, &sz, &w, &hh);
        const uint32_t stride = (w < 8 ? 8 : w) * bpp;
        for (uint32_t y = 0; y < hh; ++y) {
            uint8_t* row = mem + dst + y * stride;
            const uint8_t* src = v.data + off + y * w * 4;
            if (rgb) {
                for (uint32_t x = 0; x < w; ++x) {
                    row[x * 3] = src[x * 4];
                    row[x * 3 + 1] = src[x * 4 + 1];
                    row[x * 3 + 2] = src[x * 4 + 2];
                }
            } else {
                memcpy(row, src, w * 4);
            }
            if (stride > w * bpp) memset(row + w * bpp, 0, stride - w * bpp);
        }
        dst += stride * hh;
    }
    if (rgb) rgb_saved_bytes() += total / 3;  // the alpha bytes not stored
    if (g_lamp_light && rgb && is_lightmap(name))  // v0.66.4 its lamps that change are lit in place
        if (const char* n = strrchr(name, '_')) g_lamp_light->page(static_cast<uint32_t>(atoi(n + 1)), v.data, h.width, h.height, mem, (h.width < 8u ? 8u : h.width) * 3u);
    GLuint t = 0;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    apply_filter(t, filter);
    vglSetupTexture(GL_TEXTURE_2D, mem, rgb ? SCE_GXM_TEXTURE_FORMAT_U8U8U8_BGR : SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, SCE_GXM_TEXTURE_LINEAR, h.width, h.height,
                    static_cast<GLsizei>(h.mip_count));
    const GLenum err = glGetError();
    if (err != GL_NO_ERROR) {
        LOGI("texture %s: vglSetupTexture GL error 0x%04X", name, err);
        glDeleteTextures(1, &t);
        return 0;
    }
    return t;
}

// General path (non-power-of-two BC or RGBA8 textures): per-level GL uploads.
// Returns a GL texture or 0. `name` is only for logging.
unsigned upload_vtex(const vmapfmt::VtexView& v, const char* name, TexFilter filter) {
    const vmapfmt::VtexHeader& h = *v.header;
    GLenum fmt = 0;
    switch (h.format) {
        case vmapfmt::TEX_DXT1:
            fmt = (h.flags & vmapfmt::TEXF_HAS_ALPHA) ? GL_COMPRESSED_RGBA_S3TC_DXT1_EXT : GL_COMPRESSED_RGB_S3TC_DXT1_EXT;
            break;
        case vmapfmt::TEX_DXT3: fmt = GL_COMPRESSED_RGBA_S3TC_DXT3_EXT; break;
        case vmapfmt::TEX_DXT5: fmt = GL_COMPRESSED_RGBA_S3TC_DXT5_EXT; break;
        case vmapfmt::TEX_RGBA8: fmt = 0; break;
        default:
            LOGI("texture %s: unsupported format %u", name, h.format);
            return 0;
    }
    GLuint t = 0;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    uint32_t uploaded = 0;
    for (uint32_t l = 0; l < h.mip_count; ++l) {
        uint32_t off, sz, w, hh;
        if (!v.mip(l, &off, &sz, &w, &hh)) break;
        if (fmt) {
            // vitaGL copies power-of-two BC mips with sceGxmTransferCopy using w/4 x h/4 blocks,
            // so mips narrower than one block (w or h < 4) would copy nothing. Stop at 4x4.
            if (w < 4 || hh < 4) break;
            glCompressedTexImage2D(GL_TEXTURE_2D, static_cast<GLint>(l), fmt, static_cast<GLsizei>(w), static_cast<GLsizei>(hh), 0,
                                   static_cast<GLsizei>(sz), v.data + off);
        } else {
            glTexImage2D(GL_TEXTURE_2D, static_cast<GLint>(l), GL_RGBA, static_cast<GLsizei>(w), static_cast<GLsizei>(hh), 0, GL_RGBA,
                         GL_UNSIGNED_BYTE, v.data + off);
        }
        // That transfer is asynchronous, and uploading the next level makes vitaGL realloc the
        // texture's buffer (gpu_utils.c:710). Without waiting, the pending GPU copy lands in
        // freed memory and corrupts the allocator: on PS Vita 1000 this crashed inside
        // sceClibMspaceRealloc on the first texture (Vita3K transfers synchronously, so it
        // never showed there). Wait for the transfer before the next level.
        sceGxmTransferFinish();
        ++uploaded;
    }
    const GLenum err = glGetError();
    if (err != GL_NO_ERROR) {
        LOGI("texture %s: GL error 0x%04X during upload", name, err);
        glDeleteTextures(1, &t);
        return 0;
    }
    LOGI("texture %s: %ux%u %s, %u/%u mips uploaded", name, h.width, h.height,
         h.format == vmapfmt::TEX_DXT1 ? "DXT1" : h.format == vmapfmt::TEX_DXT3 ? "DXT3" : h.format == vmapfmt::TEX_DXT5 ? "DXT5" : "RGBA8",
         uploaded, h.mip_count);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    apply_filter(t, filter);
    return t;
}

}  // namespace

namespace {

bool read_vtex(const char* data_dir, const char* name, plat::FileData* f, float* read_ms) {
    char path[256];
    snprintf(path, sizeof path, "%s/textures/%s.vtex", data_dir, name);
    int code = 0;
    const uint64_t tr0 = plat::now_us();
    const bool read_ok = plat::read_file(path, f, &code);
    if (read_ms) *read_ms = (plat::now_us() - tr0) / 1000.f;
    if (!read_ok) LOGI("texture %s: read failed 0x%08X%s", name, static_cast<unsigned>(code), code == -1 ? " (out of memory)" : "");
    return read_ok;
}

unsigned upload_vtex_file(const plat::FileData& f, const char* name, TexFilter filter, uint32_t* bytes, uint32_t* width, uint32_t* height) {
    vmapfmt::VtexView tv;
    const char* err = nullptr;
    if (!vmapfmt::parse_vtex(f.data, f.size, &tv, &err)) {
        LOGI("texture %s: invalid: %s", name, err);
        return 0;
    }
    const uint64_t tu0 = plat::now_us();
    const size_t vram0 = vglMemFree(VGL_MEM_VRAM);  // v0.49: which pool the texture went to
    const bool bc = tv.header->format != vmapfmt::TEX_RGBA8;
    const bool fast = is_po2(tv.header->width) && is_po2(tv.header->height);
    g_tex_pool = VGL_MEM_ALL;
    const unsigned t = !fast ? upload_vtex(tv, name, filter) : bc ? upload_vtex_swizzled(tv, name, filter) : upload_vtex_linear_rgba8(tv, name, filter);
    // v0.63.4 the pool by name on the fast paths (vitaGL picks it on the per-level path), and
    // a failed upload says so (it read "not in VRAM" before).
    const char* where = !t ? ", FAILED" : vglMemFree(VGL_MEM_VRAM) < vram0 ? "" : !fast ? ", not in VRAM" : g_tex_pool == VGL_MEM_RAM ? ", in RAM"
                        : g_tex_pool == VGL_MEM_PHYCONT ? ", in phycont" : g_tex_pool == VGL_MEM_BUDGET ? ", in cdlg" : ", not in VRAM";
    LOGI("texture %s: %ux%u, %u mips, %s path, %u bytes, %.1f ms%s", name, tv.header->width, tv.header->height, tv.header->mip_count,
         !fast ? "per-level" : bc ? "swizzled" : "linear", static_cast<unsigned>(f.size), (plat::now_us() - tu0) / 1000.0, where);
    if (t && bytes) *bytes = tv.header->data_size;
    if (width) *width = tv.header->width;
    if (height) *height = tv.header->height;
    return t;
}

// Two 32-bit multiply-xor lanes over 4-byte words (the Vita's CPU is 32-bit: a byte-wise 64-bit
// FNV-1a cost ~2 s over c1m1's 58 MB of textures). The length is mixed in as well.
uint64_t content_hash(const uint8_t* p, size_t n) {
    uint32_t a = 2166136261u ^ static_cast<uint32_t>(n), b = 0x9E3779B9u + static_cast<uint32_t>(n);
    size_t i = 0;
    for (; i + 4 <= n; i += 4) {
        uint32_t w;
        memcpy(&w, p + i, 4);
        a = (a ^ w) * 16777619u;
        b = (b ^ w) * 0x5BD1E995u;
        b ^= b >> 15;
    }
    for (; i < n; ++i) {
        a = (a ^ p[i]) * 16777619u;
        b = (b ^ p[i]) * 0x5BD1E995u;
    }
    return (static_cast<uint64_t>(a) << 32) | b;
}

}  // namespace

unsigned load_vtex_file(const char* data_dir, const char* name, TexFilter filter, uint32_t* bytes, float* read_ms, uint32_t* width,
                        uint32_t* height) {
    plat::FileData f;
    if (!read_vtex(data_dir, name, &f, read_ms)) return 0;
    const unsigned t = upload_vtex_file(f, name, filter, bytes, width, height);
    f.release();  // vitaGL keeps its own (swizzled) copy in GPU memory
    return t;
}

void set_texture_filter(unsigned tex, TexFilter f) { apply_filter(tex, f); }

namespace {
struct SharedTex {
    std::string name;
    unsigned tex = 0;
    uint32_t refs = 0, bytes = 0, w = 0, h = 0;
    TexFilter filter = TexFilter::Bilinear;
    uint64_t hash = 0;  // v0.49: of the .vtex file's bytes
    bool clamp = false; // edge clamped (wrap mode is part of the GL texture, so part of the key)
};
uint32_t& shared_vtex_same_content() {
    static uint32_t n = 0;
    return n;
}

std::vector<SharedTex>& shared_textures() {
    static std::vector<SharedTex> v;
    return v;
}
}  // namespace

unsigned acquire_vtex(const char* data_dir, const char* name, TexFilter filter, uint32_t* bytes, bool* shared, uint32_t* width,
                      uint32_t* height, float* read_ms, bool clamp) {
    std::vector<SharedTex>& v = shared_textures();
    auto hit = [&](SharedTex& e) {
        ++e.refs;
        if (shared) *shared = true;
        if (width) *width = e.w;
        if (height) *height = e.h;
        return e.tex;
    };
    // v0.49 (VRAM audit phase 2): one GL texture per (name, filter), and per identical file
    // contents under any name. Material settings stay with their users.
    for (SharedTex& e : v)
        if (e.filter == filter && e.clamp == clamp && e.name == name) return hit(e);
    if (shared) *shared = false;
    plat::FileData f;
    if (!read_vtex(data_dir, name, &f, read_ms)) return 0;
    const uint64_t hsh = content_hash(f.data, f.size);
    const bool own = is_lightmap(name);  // v0.66.4 a page is lit in place: it is nobody else's
    for (SharedTex& e : v)
        if (!own && e.filter == filter && e.clamp == clamp && e.hash == hsh) {
            LOGI("texture %s: same contents as %s, shared", name, e.name.c_str());
            ++shared_vtex_same_content();
            f.release();
            return hit(e);
        }
    uint32_t b = 0, w = 0, h = 0;
    const unsigned t = upload_vtex_file(f, name, filter, &b, &w, &h);
    f.release();
    if (!t) return 0;
    if (clamp) {
        glBindTexture(GL_TEXTURE_2D, t);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glBindTexture(GL_TEXTURE_2D, 0);
    }
    if (bytes) *bytes = b;
    if (width) *width = w;
    if (height) *height = h;
    SharedTex e;
    e.name = name;
    e.tex = t;
    e.refs = 1;
    e.bytes = b;
    e.w = w;
    e.h = h;
    e.filter = filter;
    e.hash = hsh;
    e.clamp = clamp;
    v.push_back(std::move(e));
    return t;
}

void release_vtex(unsigned tex) {
    std::vector<SharedTex>& v = shared_textures();
    for (size_t i = 0; i < v.size(); ++i)
        if (v[i].tex == tex) {
            if (--v[i].refs == 0) {
                glDeleteTextures(1, &v[i].tex);
                v[i] = std::move(v.back());
                v.pop_back();
            }
            return;
        }
}

void shared_vtex_stats(uint32_t* count, uint32_t* bytes) {
    uint32_t b = 0;
    for (const SharedTex& e : shared_textures()) b += e.bytes;
    *count = static_cast<uint32_t>(shared_textures().size());
    *bytes = b;
}

uint32_t shared_vtex_same_content_count() { return shared_vtex_same_content(); }
uint32_t rgb_texture_saved_bytes() { return rgb_saved_bytes(); }

void TextureCache::init() {
    const uint8_t px[4] = {255, 255, 255, 255};
    glGenTextures(1, &white_);
    glBindTexture(GL_TEXTURE_2D, white_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
}

void TextureCache::load(const vmapfmt::VmapView& v, const char* data_dir, TextureLoadStats* stats) {
    unload();
    TextureLoadStats st;
    const uint64_t t0 = plat::now_us();
    count_ = v.header->textures.count;
    st.requested = count_;
    tex_ = static_cast<unsigned*>(calloc(count_ ? count_ : 1, sizeof(unsigned)));
    for (uint32_t i = 0; i < count_; ++i) {
        if (on_texture) on_texture();
        const char* name = v.str(v.textures[i].name);
        LOGI("texture %u/%u: %s", i + 1, count_, name);
        uint32_t bytes = 0;
        float rms = 0;
        bool was_shared = false;
        // v0.49: through the shared registry, so a model and the world share one upload.
        tex_[i] = acquire_vtex(data_dir, name, filter_, &bytes, &was_shared, nullptr, nullptr, &rms);
        if (was_shared) ++st.shared;
        st.read_ms += rms;
        if (rms > st.read_max_ms) st.read_max_ms = rms;
        if (tex_[i]) {
            ++st.loaded;
            st.bytes += bytes;
        } else {
            ++st.failed;
        }
    }
    st.ms = (plat::now_us() - t0) / 1000.f;
    LOGI("textures: %u/%u loaded (%u failed, %u shared), %u KB new, %.1f ms (file reads %.1f ms, slowest %.1f ms)", st.loaded, st.requested,
         st.failed, st.shared, st.bytes / 1024, st.ms, st.read_ms, st.read_max_ms);
    if (stats) *stats = st;
}

void TextureCache::unload() {
    for (uint32_t i = 0; i < count_; ++i)
        if (tex_[i]) release_vtex(tex_[i]);
    free(tex_);
    tex_ = nullptr;
    count_ = 0;
}

unsigned TextureCache::get(uint32_t i) const {
    if (i == vmapfmt::kNone || i >= count_ || !tex_[i]) return white_;
    return tex_[i];
}

void TextureCache::set_filter(TexFilter f) {
    filter_ = f;
    for (uint32_t i = 0; i < count_; ++i)
        if (tex_[i]) apply_filter(tex_[i], f);
}

}  // namespace render
