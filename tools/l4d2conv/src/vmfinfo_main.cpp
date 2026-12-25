// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// vmfinfo: parse a VMF and print geometry / entity / material statistics.
//
//   vmfinfo <file.vmf> [--bbox x0,y0,z0,x1,y1,z1] [--materials] [--classes N] [--warnings]
//
// Exit codes: 0 ok, 1 usage error, 2 parse/read error.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

#include "vmf.h"
#include "vmf_stats.h"

namespace {

void usage() {
    std::fprintf(stderr,
                 "usage: vmfinfo <file.vmf> [options]\n"
                 "  --bbox x0,y0,z0,x1,y1,z1  also report the brushes/props inside this box\n"
                 "  --materials               list materials with side counts (region materials if --bbox)\n"
                 "  --classes N               show the N most common entity classes (default 15)\n"
                 "  --warnings                print all loader warnings\n");
}

bool parse_bbox(const std::string& s, vmf::Bounds& b) {
    std::string t = s;
    std::replace(t.begin(), t.end(), ',', ' ');
    std::vector<double> v;
    if (!vmf::parse_numbers(t, v) || v.size() != 6) return false;
    b.lo = {std::min(v[0], v[3]), std::min(v[1], v[4]), std::min(v[2], v[5])};
    b.hi = {std::max(v[0], v[3]), std::max(v[1], v[4]), std::max(v[2], v[5])};
    return true;
}

template <class Map>
std::vector<std::pair<std::string, size_t>> sorted_by_count(const Map& m) {
    std::vector<std::pair<std::string, size_t>> v(m.begin(), m.end());
    std::stable_sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
    return v;
}

}  // namespace

int main(int argc, char** argv) {
    std::string path;
    vmf::Bounds box;
    bool have_box = false, list_materials = false, show_warnings = false;
    size_t top_classes = 15;

    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--bbox" && i + 1 < argc) {
            if (!parse_bbox(argv[++i], box)) { std::fprintf(stderr, "bad --bbox value\n"); return 1; }
            have_box = true;
        } else if (a == "--materials") list_materials = true;
        else if (a == "--warnings") show_warnings = true;
        else if (a == "--classes" && i + 1 < argc) top_classes = std::strtoul(argv[++i], nullptr, 10);
        else if (a == "-h" || a == "--help") { usage(); return 0; }
        else if (!a.empty() && a[0] == '-') { std::fprintf(stderr, "unknown option %s\n", a.c_str()); usage(); return 1; }
        else if (path.empty()) path = a;
        else { usage(); return 1; }
    }
    if (path.empty()) { usage(); return 1; }

    using clock = std::chrono::steady_clock;
    const auto t0 = clock::now();
    kv::Document doc;
    vmf::Map map;
    try {
        doc = kv::parse_file(path);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s: %s\n", path.c_str(), e.what());
        return 2;
    }
    const auto t1 = clock::now();
    map = vmf::load(doc);
    const auto t2 = clock::now();
    const vmf::MapStats st = vmf::compute_stats(map);

    auto ms = [](auto a, auto b) { return std::chrono::duration<double, std::milli>(b - a).count(); };
    std::printf("file            %s\n", path.c_str());
    std::printf("parse           %.1f ms (%zu KeyValues nodes), load %.1f ms\n", ms(t0, t1), doc.node_count, ms(t1, t2));
    std::printf("comment         %s\n", std::string(map.world_get("comment")).c_str());
    std::printf("skyname         %s\n", std::string(map.world_get("skyname")).c_str());
    std::printf("world solids    %zu\n", st.world_solids);
    std::printf("world sides     %zu\n", st.world_sides);
    std::printf("displacements   %zu  (power:count", st.world_displacements);
    for (const auto& [p, n] : st.world_disp_powers) std::printf(" %d:%zu", p, n);
    std::printf(")\n");
    std::printf("entity solids   %zu\n", st.entity_solids);
    std::printf("entities        %zu\n", st.entities);
    std::printf("unique models   %zu\n", st.models.size());
    size_t non_tool = 0;
    for (const auto& [m, n] : st.materials) if (!vmf::is_tool_material(m)) ++non_tool;
    std::printf("materials       %zu unique (%zu non-tool); tool sides %zu of %zu\n",
                st.materials.size(), non_tool, st.tool_sides, st.total_sides);
    if (st.world_bounds.valid())
        std::printf("world bounds    (%g %g %g) .. (%g %g %g)\n", st.world_bounds.lo.x, st.world_bounds.lo.y,
                    st.world_bounds.lo.z, st.world_bounds.hi.x, st.world_bounds.hi.y, st.world_bounds.hi.z);
    std::printf("warnings        %zu\n", map.warnings.size());

    std::printf("top classes    ");
    size_t shown = 0;
    for (const auto& [c, n] : sorted_by_count(st.classes)) {
        if (shown++ >= top_classes) break;
        std::printf(" %s:%zu", c.c_str(), n);
    }
    std::printf("\n");

    const std::map<std::string, size_t>* mats = &st.materials;
    vmf::RegionStats rs;
    if (have_box) {
        rs = vmf::compute_region(map, box);
        mats = &rs.materials;
        std::printf("\nregion          (%g %g %g) .. (%g %g %g)\n", box.lo.x, box.lo.y, box.lo.z, box.hi.x, box.hi.y, box.hi.z);
        std::printf("  solids        %zu  (", rs.solids);
        bool first = true;
        for (const auto& [o, n] : rs.solids_by_owner) { std::printf("%s%s:%zu", first ? "" : " ", o.c_str(), n); first = false; }
        std::printf(")\n");
        std::printf("  visible sides %zu\n", rs.visible_sides);
        std::printf("  disp sides    %zu\n", rs.displacement_sides);
        std::printf("  materials     %zu\n", rs.materials.size());
        std::printf("  props         %zu (%zu models)\n", rs.props, rs.prop_models.size());
        std::printf("  overlays      %zu\n", rs.overlays);
    }

    if (list_materials) {
        std::printf("\n%s materials:\n", have_box ? "region" : "all");
        for (const auto& [m, n] : sorted_by_count(*mats)) std::printf("  %6zu  %s\n", n, m.c_str());
    }
    if (show_warnings && !map.warnings.empty()) {
        std::printf("\nwarnings:\n");
        for (const auto& w : map.warnings) std::printf("  %s\n", w.c_str());
    }
    return 0;
}
