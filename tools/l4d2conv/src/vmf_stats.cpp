// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "vmf_stats.h"

#include <algorithm>

namespace vmf {

void Bounds::add(const Vec3& p) {
    lo.x = std::min(lo.x, p.x); lo.y = std::min(lo.y, p.y); lo.z = std::min(lo.z, p.z);
    hi.x = std::max(hi.x, p.x); hi.y = std::max(hi.y, p.y); hi.z = std::max(hi.z, p.z);
}

bool is_static_brush_class(std::string_view c) {
    static const char* const kClasses[] = {"func_detail", "func_brush", "func_breakable",
                                           "func_illusionary", "func_door", "func_wall", "func_lod"};
    for (const char* k : kClasses)
        if (kv::iequals(c, k)) return true;
    return false;
}

static bool ends_with(std::string_view s, std::string_view suffix) {
    return s.size() >= suffix.size() && s.substr(s.size() - suffix.size()) == suffix;
}

MapStats compute_stats(const Map& m) {
    MapStats st;
    st.world_solids = m.world_solids.size();
    st.entities = m.entities.size();

    auto count_side = [&](const Side& sd) {
        ++st.total_sides;
        st.materials[to_lower(sd.material)]++;
        if (is_tool_material(sd.material)) ++st.tool_sides;
    };

    for (const Solid& s : m.world_solids) {
        for (const Side& sd : s.sides) {
            ++st.world_sides;
            count_side(sd);
            for (const Vec3& p : sd.plane) st.world_bounds.add(p);
            if (sd.disp) {
                ++st.world_displacements;
                st.world_disp_powers[sd.disp->power]++;
            }
        }
    }
    for (const Entity& e : m.entities) {
        st.classes[e.classname]++;
        std::string_view model = e.get("model");
        if (ends_with(model, ".mdl")) st.models.insert(std::string(model));
        st.entity_solids += e.solids.size();
        for (const Solid& s : e.solids)
            for (const Side& sd : s.sides) count_side(sd);
    }
    return st;
}

RegionStats compute_region(const Map& m, const Bounds& box) {
    RegionStats r;
    auto add_solid = [&](const Solid& s, const std::string& owner) {
        if (!box.contains(solid_centroid(s))) return;
        ++r.solids;
        r.solids_by_owner[owner]++;
        for (const Side& sd : s.sides) {
            if (!is_tool_material(sd.material)) {
                ++r.visible_sides;
                r.materials[to_lower(sd.material)]++;
            }
            if (sd.disp) ++r.displacement_sides;
        }
    };
    for (const Solid& s : m.world_solids) add_solid(s, "world");
    for (const Entity& e : m.entities) {
        if (is_static_brush_class(e.classname))
            for (const Solid& s : e.solids) add_solid(s, e.classname);

        if (!e.origin || !box.contains(*e.origin)) continue;
        if (e.classname == "prop_static" || e.classname == "prop_dynamic" || e.classname == "prop_physics") {
            ++r.props;
            r.prop_models.insert(std::string(e.get("model")));
        } else if (e.classname == "info_overlay") {
            ++r.overlays;
        }
    }
    return r;
}

}  // namespace vmf
