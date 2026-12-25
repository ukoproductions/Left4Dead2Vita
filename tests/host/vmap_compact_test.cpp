// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.49: reading a .vmap without its GPU-only sections (source/shared/vmap_compact.h). On
// real converted maps (skipped when assets/converted/maps is absent): the compact buffer
// parses in streamed mode, every kept section holds the same bytes as the whole file, and the
// GPU offsets point at the same bytes as the full parse.
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <vector>

#include "test.h"
#include "vmap_compact.h"

namespace {

std::vector<uint8_t> read_all(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

void check_map(const std::string& path) {
    std::vector<uint8_t> full = read_all(path);
    CHECK(!full.empty());
    if (full.empty()) return;
    // 16-byte aligned copies (the parser wants 4).
    std::vector<uint32_t> fa((full.size() + 3) / 4 + 1);
    memcpy(fa.data(), full.data(), full.size());
    const uint8_t* fd = reinterpret_cast<const uint8_t*>(fa.data());
    vmapfmt::VmapView fv;
    const char* err = nullptr;
    if (!vmapfmt::parse_vmap(fd, full.size(), &fv, &err)) {  // e.g. an older version: not this test's case
        std::printf("  %s: skipped (%s)\n", std::filesystem::path(path).filename().c_str(), err ? err : "?");
        return;
    }
    vmapfmt::CompactPlan plan;
    CHECK(vmapfmt::plan_compact(*fv.header, &plan));
    std::vector<uint32_t> ca(plan.size / 4 + 2);
    uint8_t* cd = reinterpret_cast<uint8_t*>(ca.data());
    uint32_t dst = 0;
    CHECK(vmapfmt::for_each_kept(plan, fv.header->file_size, [&](uint32_t off, uint32_t n) {
        memcpy(cd + dst, fd + off, n);
        dst += n;
        return true;
    }));
    CHECK(dst == plan.size);
    memcpy(cd, &plan.header, sizeof plan.header);
    vmapfmt::VmapView cv;
    err = nullptr;
    const bool ok = vmapfmt::parse_vmap(cd, plan.size, &cv, &err, true);
    if (!ok) std::printf("  %s: %s\n", path.c_str(), err ? err : "?");
    CHECK(ok);
    if (!ok) return;
    // GPU sections: null in the compact view, offsets back into the file.
    CHECK(!cv.vertices && !cv.indices && !cv.prop_vertices && !cv.prop_indices && !cv.prop_colors);
    const vmapfmt::VmapHeader& h = *fv.header;
    if (h.vertices.count) CHECK(memcmp(fd + plan.gpu_off[0], fv.vertices, sizeof(vmapfmt::Vertex)) == 0);
    if (h.prop_colors.count) CHECK(memcmp(fd + plan.gpu_off[4], fv.prop_colors, 4) == 0);
    // Kept sections: the same bytes.
    auto same = [&](const void* a, const void* b, size_t n) { return (!a && !b) || (a && b && memcmp(a, b, n) == 0); };
    CHECK(same(fv.draws, cv.draws, h.draws.count * sizeof(vmapfmt::Draw)));
    CHECK(same(fv.chunks, cv.chunks, h.chunks.count * sizeof(vmapfmt::Chunk)));
    CHECK(same(fv.coll_planes, cv.coll_planes, h.coll_planes.count * sizeof(vmapfmt::Plane)));
    CHECK(same(fv.ladder_sides, cv.ladder_sides, h.ladder_sides.count * sizeof(uint32_t)));  // v0.66.3
    CHECK(same(fv.prop_instances, cv.prop_instances, h.prop_instances.count * sizeof(vmapfmt::PropInstance)));
    CHECK(same(fv.prop_breaks, cv.prop_breaks, h.prop_breaks.count * sizeof(vmapfmt::PropBreak)));
    CHECK(same(fv.entities, cv.entities, fv.entities_size));
    CHECK(same(fv.pvs, cv.pvs, h.pvs.count));
    CHECK(fv.strings_size == cv.strings_size && memcmp(fv.strings, cv.strings, fv.strings_size) == 0);
    std::printf("  %s: %u KB kept of %u KB\n", std::filesystem::path(path).filename().c_str(), plan.size / 1024, h.file_size / 1024);
}

}  // namespace

TEST(compact_vmap_keeps_every_cpu_section) {
    for (const char* at : {"/assets/converted/maps", "/build/conv_066/maps"}) {
        const std::string dir = std::string(L4D2VITA_ROOT) + at;
        if (!std::filesystem::exists(dir)) {
            std::printf("  (%s: no converted maps: skipped)\n", at);
            continue;
        }
        int n = 0;
        for (const auto& e : std::filesystem::directory_iterator(dir))
            if (e.path().extension() == ".vmap") {
                check_map(e.path().string());
                ++n;
            }
        CHECK(n > 0);
    }
}

// v0.66.3 every section moves up with what is kept before it, the infected-only ladder sides (v0.66.0) too:
// a header alone, its sections one after another.
TEST(every_section_of_the_header_is_moved) {
    vmapfmt::VmapHeader h{};
    memcpy(h.magic, vmapfmt::kVmapMagic, 4);
    h.version = vmapfmt::kVmapVersion;
    vmapfmt::Section* all[32];
    vmapfmt::Section* gpu[5];
    const int n = vmapfmt::all_sections(&h, all);
    vmapfmt::gpu_sections(&h, gpu);
    uint32_t at = sizeof h;
    for (int i = 0; i < n; ++i) {
        all[i]->offset = at;
        all[i]->count = 1;
        at += 64;
    }
    h.file_size = at;
    vmapfmt::CompactPlan plan;
    CHECK(vmapfmt::plan_compact(h, &plan));
    CHECK_EQ(plan.size, at - 5u * 64u);
    CHECK(plan.header.ladder_sides.offset + 4u <= plan.size);
    vmapfmt::Section* moved[32];
    vmapfmt::all_sections(&plan.header, moved);
    uint32_t expected = sizeof h;
    for (int i = 0; i < n; ++i) {
        bool streamed = false;
        for (const vmapfmt::Section* g : gpu) streamed = streamed || all[i] == g;
        CHECK_EQ(moved[i]->offset, streamed ? 0u : expected);
        if (!streamed) expected += 64;
    }
}

TEST_MAIN()
