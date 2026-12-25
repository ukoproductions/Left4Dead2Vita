// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "spawnpick.h"

#include "geom.h"
#include "kv.h"

#include <cctype>
#include <cstdlib>
#include <cmath>
#include <cstdlib>
#include <map>
#include <vector>

namespace spawnpick {
namespace {

vmf::Vec3 centre(const nav::Area& a) {
    return {(a.x0 + a.x1) * 0.5, (a.y0 + a.y1) * 0.5, (a.z_nw + a.z_ne + a.z_se + a.z_sw) * 0.25};
}
double size(const nav::Area& a) { return (a.x1 - a.x0) * (a.y1 - a.y0); }
double dist2(const vmf::Vec3& a, const vmf::Vec3& b) {
    const double dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
    return dx * dx + dy * dy + dz * dz;
}
bool angles_yaw(const vmf::Entity& e, double* yaw) {
    std::vector<double> ang;
    if (vmf::parse_numbers(e.get("angles"), ang) && ang.size() == 3) {
        *yaw = ang[1];
        return true;
    }
    return false;
}

// The area of `set` nearest the set's area-weighted centroid, and a yaw facing out of the set
// (towards the connected areas outside it). [Ours]
Pick middle_of(const nav::Mesh& m, const std::vector<size_t>& set, const std::string& source) {
    Pick p;
    if (set.empty()) return p;
    vmf::Vec3 c{0, 0, 0};
    double total = 0;
    for (size_t i : set) {
        const double w = std::max(1.0, size(m.areas[i]));
        const vmf::Vec3 ac = centre(m.areas[i]);
        c = c + ac * w;
        total += w;
    }
    c = c * (1.0 / total);
    size_t best = set[0];
    for (size_t i : set)
        if (dist2(centre(m.areas[i]), c) < dist2(centre(m.areas[best]), c)) best = i;
    p.ok = true;
    p.feet = centre(m.areas[best]);
    p.source = source;
    // Facing the way out: the mean direction to the outside areas connected to the set.
    std::map<uint32_t, size_t> by_id;
    for (size_t i = 0; i < m.areas.size(); ++i) by_id[m.areas[i].id] = i;
    std::vector<bool> in(m.areas.size(), false);
    for (size_t i : set) in[i] = true;
    double dx = 0, dy = 0;
    for (size_t i : set)
        for (const auto& dir : m.areas[i].conn)
            for (uint32_t id : dir) {
                auto it = by_id.find(id);
                if (it == by_id.end() || in[it->second]) continue;
                const vmf::Vec3 o = centre(m.areas[it->second]);
                dx += o.x - p.feet.x;
                dy += o.y - p.feet.y;
            }
    if (dx != 0 || dy != 0) p.yaw = std::atan2(dy, dx) * 180.0 / 3.14159265358979323846;
    return p;
}

// Connected groups of the areas with `flag`.
std::vector<std::vector<size_t>> groups(const nav::Mesh& m, uint32_t flag) {
    std::map<uint32_t, size_t> by_id;
    for (size_t i = 0; i < m.areas.size(); ++i) by_id[m.areas[i].id] = i;
    std::vector<int> group(m.areas.size(), -1);
    std::vector<std::vector<size_t>> out;
    for (size_t s = 0; s < m.areas.size(); ++s) {
        if (!(m.areas[s].l4d2_flags & flag) || group[s] >= 0) continue;
        out.emplace_back();
        std::vector<size_t> stack{s};
        group[s] = static_cast<int>(out.size() - 1);
        while (!stack.empty()) {
            const size_t i = stack.back();
            stack.pop_back();
            out.back().push_back(i);
            for (const auto& dir : m.areas[i].conn)
                for (uint32_t id : dir) {
                    auto it = by_id.find(id);
                    if (it == by_id.end()) continue;
                    const size_t j = it->second;
                    if (group[j] >= 0 || !(m.areas[j].l4d2_flags & flag)) continue;
                    group[j] = group[s];
                    stack.push_back(j);
                }
        }
    }
    return out;
}

bool ieq(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    for (size_t k = 0; k < a.size(); ++k)
        if (std::tolower(static_cast<unsigned char>(a[k])) != std::tolower(static_cast<unsigned char>(b[k]))) return false;
    return true;
}

}  // namespace

std::vector<std::string> changelevel_landmarks(const vmf::Map& map, const std::string& map_name) {
    std::vector<std::string> out;
    for (const vmf::Entity& e : map.entities) {
        if (e.classname != "info_changelevel" && e.classname != "trigger_changelevel") continue;
        // v0.66.0 [Bin] CChangeLevel::Spawn (server.dll 0x10256e40): these remove themselves.
        const std::string to(e.get("map"));
        if (to.empty() || e.get("landmark").empty() || ieq(to, map_name) || (std::atoi(std::string(e.get("spawnflags")).c_str()) & 2)) continue;
        out.emplace_back(e.get("landmark"));
    }
    return out;
}

std::string previous_map(const gamefs::GameFS& fs, const std::string& map_name) {
    for (int c = 1; c <= 64; ++c) {
        std::vector<uint8_t> b;
        if (!fs.read("missions/campaign" + std::to_string(c) + ".txt", b)) continue;
        kv::Document d;
        try {
            d = kv::parse(std::string(b.begin(), b.end()));
        } catch (...) {
            continue;
        }
        const kv::Node* mission = d.root.children.empty() ? nullptr : &d.root.children[0];
        const kv::Node* modes = mission ? mission->find("modes") : nullptr;
        const kv::Node* coop = modes ? modes->find("coop") : nullptr;
        if (!coop) continue;
        std::map<int, std::string> order;
        for (const kv::Node& n : coop->children)
            if (n.is_block) order[std::atoi(std::string(n.key).c_str())] = std::string(n.get("Map"));
        std::string prev;
        for (const auto& [k, m] : order) {
            if (ieq(m, map_name)) return prev;
            prev = m;
        }
    }
    return {};
}

Pick pick_start(const vmf::Map& map, const std::string& map_name, const std::vector<std::string>& arrival, const nav::Mesh* nav) {
    if (nav && !nav->areas.empty()) {
        // 1. A first map: its PLAYER_START areas, at an intro survivor position on them if any.
        std::vector<size_t> start;
        for (size_t i = 0; i < nav->areas.size(); ++i)
            if (nav->areas[i].l4d2_flags & kPlayerStart) start.push_back(i);
        if (!start.empty()) {
            for (const vmf::Entity& e : map.entities) {
                if (e.classname != "info_survivor_position" || !e.origin) continue;
                const vmf::Vec3 o = *e.origin;
                for (size_t i : start) {
                    const nav::Area& a = nav->areas[i];
                    if (o.x >= a.x0 - 32 && o.x <= a.x1 + 32 && o.y >= a.y0 - 32 && o.y <= a.y1 + 32 && std::fabs(o.z - centre(a).z) < 96) {
                        Pick p;
                        p.ok = true;
                        p.feet = o;
                        angles_yaw(e, &p.yaw);
                        p.source = "info_survivor_position on the nav PLAYER_START areas";
                        return p;
                    }
                }
            }
            return middle_of(*nav, start, "nav PLAYER_START areas");
        }
        // 2. A later map: the safe room at the landmark its own info_changelevel does not name.
        const std::vector<std::string> own = changelevel_landmarks(map, map_name);
        const vmf::Vec3* landmark = nullptr;
        const vmf::Vec3* other = nullptr;
        for (const vmf::Entity& e : map.entities) {
            if (e.classname != "info_landmark" || !e.origin) continue;
            const std::string n(e.get("targetname"));
            bool is_arrival = false, is_own = false;
            for (const std::string& a : arrival) is_arrival = is_arrival || ieq(a, n);
            for (const std::string& x : own) is_own = is_own || ieq(x, n);
            if (is_arrival && !landmark) landmark = &*e.origin;
            else if (!is_own && !other) other = &*e.origin;
        }
        if (!landmark) landmark = other;
        const std::vector<std::vector<size_t>> rooms = groups(*nav, kCheckpoint);
        if (landmark && !rooms.empty()) {
            size_t best = 0;
            double bd = 1e300;
            for (size_t g = 0; g < rooms.size(); ++g)
                for (size_t i : rooms[g]) {
                    const double d = dist2(centre(nav->areas[i]), *landmark);
                    if (d < bd) { bd = d; best = g; }
                }
            if (bd < 1024.0 * 1024.0) return middle_of(*nav, rooms[best], "nav CHECKPOINT areas at the arrival landmark");
        }
    }
    // 3. The entities alone (as before): a survivor position, then a player start.
    for (const char* cls : {"info_survivor_position", "info_player_start"})
        for (const vmf::Entity& e : map.entities) {
            if (e.classname != cls || !e.origin) continue;
            Pick p;
            p.ok = true;
            p.feet = *e.origin;
            angles_yaw(e, &p.yaw);
            p.source = cls;
            return p;
        }
    return Pick{};
}

}  // namespace spawnpick
