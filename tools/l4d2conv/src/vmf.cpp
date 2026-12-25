// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "vmf.h"

#include <cctype>
#include <charconv>
#include <cstdlib>
#include <string>

namespace vmf {

std::string_view Entity::get(std::string_view key) const {
    for (const KeyValue& kv : keys)
        if (kv::iequals(kv.key, key)) return kv.value;
    return {};
}

std::string_view Map::world_get(std::string_view key) const {
    for (const KeyValue& kv : world_keys)
        if (kv::iequals(kv.key, key)) return kv.value;
    return {};
}

std::string to_lower(std::string_view s) {
    std::string r(s);
    for (char& c : r) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return r;
}

bool is_tool_material(std::string_view m) {
    return m.size() >= 6 && kv::iequals(m.substr(0, 6), "tools/");
}

bool parse_numbers(std::string_view s, std::vector<double>& out) {
    out.clear();
    size_t i = 0;
    const size_t n = s.size();
    auto is_sep = [](char c) {
        return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '(' || c == ')' || c == '[' || c == ']';
    };
    while (i < n) {
        while (i < n && is_sep(s[i])) ++i;
        if (i >= n) break;
        size_t j = i;
        while (j < n && !is_sep(s[j])) ++j;
        std::string_view tok = s.substr(i, j - i);
        double v = 0;
        // from_chars does not accept a leading '+'
        if (!tok.empty() && tok.front() == '+') tok.remove_prefix(1);
        auto res = std::from_chars(tok.data(), tok.data() + tok.size(), v);
        if (res.ec != std::errc() || res.ptr != tok.data() + tok.size()) return false;
        out.push_back(v);
        i = j;
    }
    return true;
}

bool parse_vec3(std::string_view s, Vec3& out) {
    std::vector<double> v;
    if (!parse_numbers(s, v) || v.size() != 3) return false;
    out = {v[0], v[1], v[2]};
    return true;
}

bool parse_plane(std::string_view s, std::array<Vec3, 3>& out) {
    std::vector<double> v;
    if (!parse_numbers(s, v) || v.size() != 9) return false;
    for (int i = 0; i < 3; ++i) out[i] = {v[i * 3], v[i * 3 + 1], v[i * 3 + 2]};
    return true;
}

bool parse_tex_axis(std::string_view s, TexAxis& out) {
    std::vector<double> v;
    if (!parse_numbers(s, v) || v.size() != 5) return false;
    out.axis = {v[0], v[1], v[2]};
    out.offset = v[3];
    out.scale = v[4];
    return true;
}

Vec3 solid_centroid(const Solid& s) {
    Vec3 c;
    size_t n = 0;
    for (const Side& sd : s.sides)
        for (const Vec3& p : sd.plane) {
            c.x += p.x; c.y += p.y; c.z += p.z;
            ++n;
        }
    if (n) { c.x /= n; c.y /= n; c.z /= n; }
    return c;
}

namespace {

struct Loader {
    Map& map;
    static constexpr size_t kMaxWarnings = 200;
    size_t suppressed = 0;

    void warn(uint32_t line, const std::string& msg) {
        if (map.warnings.size() < kMaxWarnings)
            map.warnings.push_back("line " + std::to_string(line) + ": " + msg);
        else
            ++suppressed;
    }

    int64_t to_int(const kv::Node& n) {
        int64_t v = 0;
        auto s = n.value;
        auto r = std::from_chars(s.data(), s.data() + s.size(), v);
        if (r.ec != std::errc()) warn(n.line, "bad integer for \"" + std::string(n.key) + "\": " + std::string(s));
        return v;
    }

    double to_double(const kv::Node& n) {
        std::vector<double> v;
        if (!parse_numbers(n.value, v) || v.size() != 1) {
            warn(n.line, "bad number for \"" + std::string(n.key) + "\": " + std::string(n.value));
            return 0;
        }
        return v[0];
    }

    // rows block: "row0" ".." per grid row; `per_vertex` numbers per vertex.
    template <class Store>
    void load_rows(const kv::Node& block, int grid, int per_vertex, Store store) {
        std::vector<double> v;
        for (const kv::Node& r : block.children) {
            if (r.is_block || r.key.size() < 4 || !kv::iequals(r.key.substr(0, 3), "row")) continue;
            int row = std::atoi(std::string(r.key.substr(3)).c_str());
            if (row < 0 || row >= grid) { warn(r.line, "displacement row out of range: " + std::string(r.key)); continue; }
            if (!parse_numbers(r.value, v) || v.size() != static_cast<size_t>(grid * per_vertex)) {
                warn(r.line, std::string(block.key) + " " + std::string(r.key) + ": expected " +
                                 std::to_string(grid * per_vertex) + " numbers, got " + std::to_string(v.size()));
                continue;
            }
            for (int col = 0; col < grid; ++col) store(row * grid + col, &v[col * per_vertex]);
        }
    }

    DispInfo load_disp(const kv::Node& n) {
        DispInfo d;
        for (const kv::Node& c : n.children) {
            if (c.is_block) continue;
            if (kv::iequals(c.key, "power")) d.power = static_cast<int>(to_int(c));
            else if (kv::iequals(c.key, "startposition")) {
                if (!parse_vec3(c.value, d.start_position)) warn(c.line, "bad dispinfo startposition");
            } else if (kv::iequals(c.key, "flags")) d.flags = static_cast<int>(to_int(c));
            else if (kv::iequals(c.key, "elevation")) d.elevation = to_double(c);
            else if (kv::iequals(c.key, "subdiv")) d.subdiv = to_int(c) != 0;
        }
        if (d.power < 1 || d.power > 4) {
            warn(n.line, "unsupported displacement power " + std::to_string(d.power));
            d.power = d.power < 1 ? 1 : 4;
        }
        const int g = d.grid_size();
        d.normals.assign(static_cast<size_t>(g * g), Vec3{});
        d.distances.assign(static_cast<size_t>(g * g), 0.f);
        d.alphas.assign(static_cast<size_t>(g * g), 0.f);
        if (const kv::Node* b = n.find("normals"))
            load_rows(*b, g, 3, [&](int i, const double* p) { d.normals[i] = {p[0], p[1], p[2]}; });
        if (const kv::Node* b = n.find("distances"))
            load_rows(*b, g, 1, [&](int i, const double* p) { d.distances[i] = static_cast<float>(p[0]); });
        if (const kv::Node* b = n.find("alphas"))
            load_rows(*b, g, 1, [&](int i, const double* p) { d.alphas[i] = static_cast<float>(p[0]); });
        return d;
    }

    Side load_side(const kv::Node& n) {
        Side s;
        bool have_plane = false;
        for (const kv::Node& c : n.children) {
            if (c.is_block) {
                if (kv::iequals(c.key, "dispinfo")) s.disp = load_disp(c);
                continue;
            }
            if (kv::iequals(c.key, "id")) s.id = to_int(c);
            else if (kv::iequals(c.key, "plane")) {
                have_plane = parse_plane(c.value, s.plane);
                if (!have_plane) warn(c.line, "bad plane: " + std::string(c.value));
            } else if (kv::iequals(c.key, "material")) s.material = std::string(c.value);
            else if (kv::iequals(c.key, "uaxis")) {
                if (!parse_tex_axis(c.value, s.uaxis)) warn(c.line, "bad uaxis: " + std::string(c.value));
            } else if (kv::iequals(c.key, "vaxis")) {
                if (!parse_tex_axis(c.value, s.vaxis)) warn(c.line, "bad vaxis: " + std::string(c.value));
            } else if (kv::iequals(c.key, "lightmapscale")) s.lightmap_scale = to_double(c);
            else if (kv::iequals(c.key, "smoothing_groups")) s.smoothing_groups = static_cast<int>(to_int(c));
        }
        if (!have_plane) warn(n.line, "side " + std::to_string(s.id) + " has no valid plane");
        return s;
    }

    Solid load_solid(const kv::Node& n) {
        Solid s;
        for (const kv::Node& c : n.children) {
            if (c.is_block && kv::iequals(c.key, "side")) s.sides.push_back(load_side(c));
            else if (!c.is_block && kv::iequals(c.key, "id")) s.id = to_int(c);
        }
        if (s.sides.size() < 4) warn(n.line, "solid " + std::to_string(s.id) + " has fewer than 4 sides");
        return s;
    }

    // Collects solids from a block, descending into Hammer "hidden { solid {..} }" wrappers.
    void collect_solids(const kv::Node& n, std::vector<Solid>& out) {
        for (const kv::Node& c : n.children) {
            if (!c.is_block) continue;
            if (kv::iequals(c.key, "solid")) out.push_back(load_solid(c));
            else if (kv::iequals(c.key, "hidden")) collect_solids(c, out);
        }
    }

    Entity load_entity(const kv::Node& n) {
        Entity e;
        for (const kv::Node& c : n.children) {
            if (c.is_block) continue;
            e.keys.push_back({std::string(c.key), std::string(c.value)});
            if (kv::iequals(c.key, "id")) e.id = to_int(c);
            else if (kv::iequals(c.key, "classname")) e.classname = std::string(c.value);
            else if (kv::iequals(c.key, "origin")) {
                Vec3 o;
                if (parse_vec3(c.value, o)) e.origin = o;
                else warn(c.line, "bad origin: " + std::string(c.value));
            }
        }
        collect_solids(n, e.solids);
        return e;
    }

    void load_top(const kv::Node& root) {
        for (const kv::Node& top : root.children) {
            if (!top.is_block) continue;
            if (kv::iequals(top.key, "world")) {
                for (const kv::Node& c : top.children)
                    if (!c.is_block) map.world_keys.push_back({std::string(c.key), std::string(c.value)});
                collect_solids(top, map.world_solids);
            } else if (kv::iequals(top.key, "entity")) {
                map.entities.push_back(load_entity(top));
            } else if (kv::iequals(top.key, "hidden")) {
                for (const kv::Node& c : top.children)
                    if (c.is_block && kv::iequals(c.key, "entity")) map.entities.push_back(load_entity(c));
            }
            // versioninfo, visgroups, viewsettings, cameras, cordon(s): not needed
        }
        if (suppressed) map.warnings.push_back(std::to_string(suppressed) + " further warnings suppressed");
    }
};

}  // namespace

Map load(const kv::Document& doc) {
    Map m;
    Loader l{m};
    l.load_top(doc.root);
    return m;
}

Map load_file(const std::string& path) {
    kv::Document doc = kv::parse_file(path);
    return load(doc);
}

}  // namespace vmf
