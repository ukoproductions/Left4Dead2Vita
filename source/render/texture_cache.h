// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Loads the .vtex files referenced by a .vmap and uploads them as GL textures.
// DXT1/3/5 blocks go straight to glCompressedTexImage2D (vitaGL swizzles linear BC data
// itself, see utils/gpu_utils.c gpu_alloc_compressed_texture); RGBA8 uses glTexImage2D.
// Every mip level stored in the file is uploaded.
#pragma once

#include <stdint.h>

#include "vmap_reader.h"

namespace render {

enum class TexFilter : int {
    Trilinear = 0,  // LINEAR_MIPMAP_LINEAR
    Bilinear,       // LINEAR_MIPMAP_NEAREST
    Nearest,        // NEAREST_MIPMAP_NEAREST
    Count
};
const char* tex_filter_name(TexFilter f);

struct TextureLoadStats {
    uint32_t requested = 0, loaded = 0, failed = 0;
    uint32_t shared = 0;  // v0.49: already uploaded by a model or under identical contents
    uint32_t bytes = 0;  // .vtex payload uploaded
    float ms = 0;        // read + validate + upload, all textures
    float read_ms = 0;   // of which reading the files from the memory card
    float read_max_ms = 0;  // the slowest single file read
};

// Loads "<data_dir>/textures/<name>.vtex" as a GL texture (0 on failure, logged).
// *bytes (optional): GPU payload size.
// *read_ms (optional): time spent reading the file.
unsigned load_vtex_file(const char* data_dir, const char* name, TexFilter filter, uint32_t* bytes = nullptr, float* read_ms = nullptr,
                        uint32_t* width = nullptr, uint32_t* height = nullptr);
void set_texture_filter(unsigned tex, TexFilter f);
// v0.49: shared textures. One GL texture per .vtex name, however many models use it, freed when
// the last user releases it. *bytes (optional) is set only by the upload that created it.
unsigned acquire_vtex(const char* data_dir, const char* name, TexFilter filter, uint32_t* bytes = nullptr, bool* shared = nullptr,
                      uint32_t* width = nullptr, uint32_t* height = nullptr, float* read_ms = nullptr, bool clamp = false);
void release_vtex(unsigned tex);
// Live shared textures and their bytes (for the memory log).
void shared_vtex_stats(uint32_t* count, uint32_t* bytes);
// v0.49: uploads skipped because another name had byte-identical contents (since start).
uint32_t shared_vtex_same_content_count();
// v0.49: bytes not stored because RGBA8 textures without a used alpha went up as RGB (since start).
uint32_t rgb_texture_saved_bytes();

class TextureCache {
public:
    // Creates the 1x1 white fallback. Call after vitaGL init.
    void init();
    // Loads textures for v.textures[] from "<data_dir>/textures/<name>.vtex".
    // Missing/invalid files fall back to white (logged).
    void load(const vmapfmt::VmapView& v, const char* data_dir, TextureLoadStats* stats);
    void (*on_texture)() = nullptr;  // v0.62.8: called before each texture of a load (the loading screen)
    void unload();

    // GL texture for texture index `i` (kNone or out of range -> white fallback).
    unsigned get(uint32_t i) const;
    unsigned white() const { return white_; }
    void set_filter(TexFilter f);
    TexFilter filter() const { return filter_; }

private:
    unsigned* tex_ = nullptr;
    uint32_t count_ = 0;
    unsigned white_ = 0;
    TexFilter filter_ = TexFilter::Trilinear;
};

}  // namespace render
