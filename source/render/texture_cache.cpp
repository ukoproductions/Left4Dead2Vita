#include "texture_cache.h"

#include <psp2/gxm.h>
#include <stdio.h>
#include <stdlib.h>
#include <vitaGL.h>

#include "../platform/file.h"
#include "../platform/log.h"
#include "../platform/timer.h"

// vitaGL's CPU swizzlers (utils/texture_swizzler.c, linked from libvitaGL.a). Sizes are in
// 4x4 blocks; these are the same calls vitaGL makes for BC textures on its non-transfer path.
extern "C" void SwizzleTexData64Bpp(uint8_t* dst, uint8_t* src, uint32_t x, uint32_t y, uint32_t width, uint32_t height,
                                    uint32_t stride, uint32_t tile_size);
extern "C" void SwizzleTexData128Bpp(uint8_t* dst, uint8_t* src, uint32_t x, uint32_t y, uint32_t width, uint32_t height,
                                     uint32_t stride, uint32_t tile_size);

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
    uint8_t* mem = static_cast<uint8_t*>(vglAlloc(h.data_size, VGL_MEM_VRAM));
    if (!mem) mem = static_cast<uint8_t*>(vglAlloc(h.data_size, VGL_MEM_RAM));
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
    vglSetupTexture(GL_TEXTURE_2D, mem, gfmt, SCE_GXM_TEXTURE_SWIZZLED, h.width, h.height, static_cast<GLsizei>(h.mip_count));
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
unsigned upload_vtex_linear_rgba8(const vmapfmt::VtexView& v, const char* name, TexFilter filter) {
    const vmapfmt::VtexHeader& h = *v.header;
    uint32_t total = 0;
    for (uint32_t l = 0; l < h.mip_count; ++l) {
        uint32_t off, sz, w, hh;
        if (!v.mip(l, &off, &sz, &w, &hh)) return 0;
        total += (w < 8 ? 8 : w) * hh * 4;
    }
    uint8_t* mem = static_cast<uint8_t*>(vglAlloc(total, VGL_MEM_VRAM));
    if (!mem) mem = static_cast<uint8_t*>(vglAlloc(total, VGL_MEM_RAM));
    if (!mem) {
        LOGI("texture %s: out of GPU memory (%u bytes)", name, total);
        return 0;
    }
    uint32_t dst = 0;
    for (uint32_t l = 0; l < h.mip_count; ++l) {
        uint32_t off, sz, w, hh;
        v.mip(l, &off, &sz, &w, &hh);
        const uint32_t stride = (w < 8 ? 8 : w) * 4;
        for (uint32_t y = 0; y < hh; ++y) {
            memcpy(mem + dst + y * stride, v.data + off + y * w * 4, w * 4);
            if (stride > w * 4) memset(mem + dst + y * stride + w * 4, 0, stride - w * 4);
        }
        dst += stride * hh;
    }
    GLuint t = 0;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    apply_filter(t, filter);
    vglSetupTexture(GL_TEXTURE_2D, mem, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, SCE_GXM_TEXTURE_LINEAR, h.width, h.height,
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

unsigned load_vtex_file(const char* data_dir, const char* name, TexFilter filter, uint32_t* bytes, float* read_ms, uint32_t* width,
                        uint32_t* height) {
    char path[256];
    snprintf(path, sizeof path, "%s/textures/%s.vtex", data_dir, name);
    plat::FileData f;
    int code = 0;
    const uint64_t tr0 = plat::now_us();
    const bool read_ok = plat::read_file(path, &f, &code);
    if (read_ms) *read_ms = (plat::now_us() - tr0) / 1000.f;
    if (!read_ok) {
        LOGI("texture %s: read failed 0x%08X%s", name, static_cast<unsigned>(code), code == -1 ? " (out of memory)" : "");
        return 0;
    }
    vmapfmt::VtexView tv;
    const char* err = nullptr;
    if (!vmapfmt::parse_vtex(f.data, f.size, &tv, &err)) {
        LOGI("texture %s: invalid: %s", name, err);
        f.release();
        return 0;
    }
    const uint64_t tu0 = plat::now_us();
    const bool bc = tv.header->format != vmapfmt::TEX_RGBA8;
    const bool fast = is_po2(tv.header->width) && is_po2(tv.header->height);
    const unsigned t = !fast ? upload_vtex(tv, name, filter) : bc ? upload_vtex_swizzled(tv, name, filter) : upload_vtex_linear_rgba8(tv, name, filter);
    LOGI("texture %s: %ux%u, %u mips, %s path, %u bytes, %.1f ms", name, tv.header->width, tv.header->height, tv.header->mip_count,
         !fast ? "per-level" : bc ? "swizzled" : "linear", static_cast<unsigned>(f.size), (plat::now_us() - tu0) / 1000.0);
    if (t && bytes) *bytes = tv.header->data_size;
    if (width) *width = tv.header->width;
    if (height) *height = tv.header->height;
    f.release();  // vitaGL keeps its own (swizzled) copy in GPU memory
    return t;
}

void set_texture_filter(unsigned tex, TexFilter f) { apply_filter(tex, f); }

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
        const char* name = v.str(v.textures[i].name);
        LOGI("texture %u/%u: %s", i + 1, count_, name);
        uint32_t bytes = 0;
        float rms = 0;
        tex_[i] = load_vtex_file(data_dir, name, filter_, &bytes, &rms);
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
    LOGI("textures: %u/%u loaded (%u failed), %u KB, %.1f ms (file reads %.1f ms, slowest %.1f ms)", st.loaded, st.requested, st.failed,
         st.bytes / 1024, st.ms, st.read_ms, st.read_max_ms);
    if (stats) *stats = st;
}

void TextureCache::unload() {
    for (uint32_t i = 0; i < count_; ++i)
        if (tex_[i]) glDeleteTextures(1, &tex_[i]);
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
