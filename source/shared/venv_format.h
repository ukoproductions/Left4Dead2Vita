// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
// v0.49: a map's environment reflections, "maps/<name>.venv", beside its .vmap.
//
// [Data] VBSP stores each env_cubemap's six faces in the map's pakfile as
// materials/maps/<map>/c<x>_<y>_<z>.vtf (L4D2: 32x32 DXT5) plus cubemapdefault.vtf, and rewrites
// every brush material that asks for "$envmap env_cubemap" as a patch material whose $envmap
// names its nearest cubemap. This file carries those faces (decoded, mip 0, RGB) and, per
// .vmap material, which cube it reflects and its envmap parameters, so the .vmap format stays
// as it was. A map without the file draws without reflections.
//
// Layout (little-endian, every offset from the start of the file):
//   VenvHeader
//   VenvCube[cube_count]
//   VenvMaterial[material_count]
//   strings (NUL-terminated mask texture names, "textures/<name>.vtex")
//   face data: per cube, six faces of size*size RGB bytes in the order +X -X +Y -Y +Z -Z
//   ([SDK] CubeMapFaceIndex_t right, left, back, front, up, down; Source world axes).

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace venvfmt {

constexpr uint32_t kVersion = 1;

struct VenvHeader {
    char     magic[4];  // "VENV"
    uint32_t version;   // kVersion
    uint32_t file_size;
    uint32_t cube_count;
    uint32_t material_count;
    uint32_t strings_offset;  // mask texture names
    uint32_t strings_size;
    uint32_t reserved;
};

struct VenvCube {
    float    origin[3];    // from the file name (cubemapdefault: 0 0 0)
    uint32_t size;         // face side in texels
    uint32_t data_offset;  // six faces, size * size * 3 bytes each
    uint32_t reserved;
};

// How the reflection is masked ([SDK] lightmappedgeneric pixel shader).
enum MaskMode : uint32_t {
    MASK_NONE = 0,             // full strength
    MASK_INV_BASE_ALPHA = 1,   // $basealphaenvmapmask: 1 - base alpha
    MASK_TEXTURE = 2,          // $envmapmask: the mask texture's colour, at the base UVs
    MASK_TEXTURE_ALPHA = 3,    // $normalmapalphaenvmapmask: the $bumpmap's alpha, at the base UVs
    MASK_UNSUPPORTED = 4,      // a mask texture that could not be read: full strength
    // v0.62.8 [SDK] WindowImposter (windowimposter_dx90.cpp, _vs20/_ps2x.fxc): not a reflection
    // but the cube map alone, sampled along the eye-to-vertex vector in world space, times the
    // modulation colour, alpha 1 times the modulation alpha, blended (src alpha, 1 - src alpha)
    // with no depth write, fogged. Tint, fresnel, contrast and saturation unused.
    MASK_IMPOSTER = 5,
};

struct VenvMaterial {
    uint32_t material;  // .vmap material index
    uint32_t cube;      // index into the cubes
    float    tint[3];   // $envmaptint (default 1 1 1)
    uint32_t mask;      // MaskMode
    float    fresnel;   // $fresnelreflection (default 1: no fresnel falloff)
    float    contrast;  // $envmapcontrast (default 0)
    float    saturation;  // $envmapsaturation (default 1)
    uint32_t mask_name;   // MASK_TEXTURE(_ALPHA): string offset (from strings_offset), else 0xFFFFFFFF
};

static_assert(sizeof(VenvHeader) == 32, "VenvHeader layout");
static_assert(sizeof(VenvCube) == 24, "VenvCube layout");
static_assert(sizeof(VenvMaterial) == 40, "VenvMaterial layout");

struct View {
    const VenvHeader* header = nullptr;
    const VenvCube* cubes = nullptr;
    const VenvMaterial* materials = nullptr;
    const uint8_t* data = nullptr;
    size_t size = 0;
    // A material's mask texture name, or null.
    const char* mask_name(const VenvMaterial& m) const {
        if (m.mask_name == 0xFFFFFFFFu || m.mask_name >= header->strings_size) return nullptr;
        return reinterpret_cast<const char*>(data + header->strings_offset + m.mask_name);
    }
    // Face f (0..5) of cube c.
    const uint8_t* face(uint32_t c, int f) const {
        const VenvCube& k = cubes[c];
        return data + k.data_offset + static_cast<size_t>(f) * k.size * k.size * 3;
    }
};

inline bool parse(const uint8_t* p, size_t n, View* v, const char** err) {
    auto fail = [&](const char* m) { if (err) *err = m; return false; };
    if (n < sizeof(VenvHeader)) return fail("too small");
    const VenvHeader* h = reinterpret_cast<const VenvHeader*>(p);
    if (memcmp(h->magic, "VENV", 4) != 0) return fail("bad magic");
    if (h->version != kVersion) return fail("unsupported version");
    if (h->file_size != n) return fail("size mismatch");
    const size_t tables = sizeof(VenvHeader) + size_t(h->cube_count) * sizeof(VenvCube) + size_t(h->material_count) * sizeof(VenvMaterial);
    if (h->cube_count > 4096 || h->material_count > 65536 || tables > n) return fail("tables outside the file");
    v->header = h;
    v->cubes = reinterpret_cast<const VenvCube*>(p + sizeof(VenvHeader));
    v->materials = reinterpret_cast<const VenvMaterial*>(p + sizeof(VenvHeader) + h->cube_count * sizeof(VenvCube));
    v->data = p;
    v->size = n;
    for (uint32_t c = 0; c < h->cube_count; ++c) {
        const VenvCube& k = v->cubes[c];
        if (k.size == 0 || k.size > 512) return fail("bad cube size");
        if (k.data_offset < tables || size_t(k.data_offset) + size_t(k.size) * k.size * 18 > n) return fail("cube outside the file");
    }
    if (h->strings_size && (h->strings_offset < tables || size_t(h->strings_offset) + h->strings_size > n ||
                            p[h->strings_offset + h->strings_size - 1] != 0))
        return fail("bad strings");
    for (uint32_t m = 0; m < h->material_count; ++m) {
        if (v->materials[m].cube >= h->cube_count) return fail("bad cube index");
        const uint32_t s = v->materials[m].mask_name;
        if (s != 0xFFFFFFFFu && s >= h->strings_size) return fail("bad mask name");
    }
    return true;
}

}  // namespace venvfmt
