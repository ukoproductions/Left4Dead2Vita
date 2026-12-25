// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Compile-only check: source/shared/*.h must build with arm-vita-eabi-g++ (no STL, no
// exceptions) and keep the same struct layout as on the host. Run by ctest when the Vita
// compiler is available (test "shared_headers_vita_compile").
#include "vmap_reader.h"

static_assert(alignof(vmapfmt::VmapHeader) == 4, "align");
static_assert(offsetof(vmapfmt::VmapHeader, vertices) == 56, "offset");
static_assert(offsetof(vmapfmt::Vertex, lm) == 20, "offset");
static_assert(offsetof(vmapfmt::Vertex, normal) == 24, "offset");
static_assert(offsetof(vmapfmt::Draw, first_index) == 8, "offset");
static_assert(offsetof(vmapfmt::VtexHeader, data_offset) == 32, "offset");

extern "C" int vmap_vertex_count(const void* p, unsigned n) {
    vmapfmt::VmapView v;
    const char* e;
    return vmapfmt::parse_vmap(p, n, &v, &e) ? static_cast<int>(v.header->vertices.count) : -1;
}
extern "C" int vtex_ok(const void* p, unsigned n) {
    vmapfmt::VtexView v;
    const char* e;
    return vmapfmt::parse_vtex(p, n, &v, &e);
}

// Character formats (task 14).
#include "vanm_sample.h"

static_assert(offsetof(vchrfmt::VchrHeader, strings) == 48, "offset");
static_assert(offsetof(vchrfmt::VchrVertex, bone) == 32, "offset");
static_assert(offsetof(vchrfmt::VanmHeader, strings) == 24, "offset");
static_assert(offsetof(vchrfmt::VanmSequence, grid) == 56, "offset");

extern "C" int vchr_bone_count(const void* p, unsigned n) {
    vchrfmt::VchrView v;
    const char* e;
    return vchrfmt::parse_vchr(p, n, &v, &e) ? static_cast<int>(v.header->bones.count) : -1;
}
extern "C" int vanm_first_frame(const void* p, unsigned n, float* rot, float* pos) {
    vchrfmt::VanmView v;
    const char* e;
    if (!vchrfmt::parse_vanm(p, n, &v, &e) || v.header->anims.count == 0) return -1;
    vchrfmt::sample_frame(v, v.anims[0], 0, rot, pos);
    return 0;
}
#include "vlgt_format.h"
static_assert(sizeof(vlgtfmt::Header) == 16 && sizeof(vlgtfmt::Leaf) == 8 && sizeof(vlgtfmt::Sample) == 42 && vlgtfmt::kSampleV1 == 24, "vlgt layout");

// v0.66.4 the lamps that change.
#include "vlamp_format.h"
static_assert(offsetof(vlampfmt::Header, sprites) == 72 && offsetof(vlampfmt::Header, paints) == 184 && offsetof(vlampfmt::Look, frame_count) == 84 && offsetof(vlampfmt::Lamp, type) == 68 && offsetof(vlampfmt::Patch, edges) == 32 &&
                  offsetof(vlampfmt::PropPatch, styles) == 25 && offsetof(vlampfmt::Sprite, orientation) == 141,
              "vlamp layout");
extern "C" int vlamp_lamp_count(const void* p, unsigned n) {
    vlampfmt::View v;
    const char* e;
    return vlampfmt::parse(p, n, &v, &e) ? static_cast<int>(v.header->lamps.count) : -1;
}
