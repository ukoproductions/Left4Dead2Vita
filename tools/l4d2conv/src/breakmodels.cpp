// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "breakmodels.h"

#include "vsurf_format.h"

#include <cstring>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>

#include "kv.h"

namespace breakmodels {
namespace {

std::string lower(std::string_view s) {
    std::string o(s);
    for (char& c : o) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return o;
}

// [SDK] FixupModelName: "models/" in front unless there, ".mdl" unless there; we also use
// forward slashes and lower case, as the game filesystem does.
std::string fixup_model(std::string_view v) {
    std::string m = lower(v);
    std::replace(m.begin(), m.end(), '\\', '/');
    if (m.rfind("models/", 0) != 0) m = "models/" + m;
    if (m.size() < 4 || m.compare(m.size() - 4, 4, ".mdl") != 0) m += ".mdl";
    return m;
}

bool parse_text(const std::string& text, kv::Document* d) {
    try {
        *d = kv::parse(text);
        return true;
    } catch (...) {
        return false;
    }
}

}  // namespace

std::vector<Piece> pieces(const phy::Collision& c) {
    std::vector<Piece> out;
    kv::Document d;
    if (c.text.empty() || !parse_text(c.text, &d)) return out;
    for (const kv::Node& n : d.root.children) {
        if (!n.is_block || !kv::iequals(n.key, "break")) continue;
        Piece p;
        for (const kv::Node& k : n.children) {
            if (k.is_block) continue;
            const std::string v(k.value);
            if (kv::iequals(k.key, "model")) p.model = fixup_model(v);
            else if (kv::iequals(k.key, "ragdoll")) { p.model = fixup_model(v); p.ragdoll = true; }
            else if (kv::iequals(k.key, "motiondisabled")) p.motion_disabled = true;  // [SDK] any value
            else if (kv::iequals(k.key, "health")) p.health = static_cast<float>(std::atof(v.c_str()));
            else if (kv::iequals(k.key, "fadetime")) p.fade_time = static_cast<float>(std::atof(v.c_str()));
            else if (kv::iequals(k.key, "burst")) p.burst = static_cast<float>(std::atof(v.c_str()));
            else if (kv::iequals(k.key, "offset")) std::sscanf(v.c_str(), "%lf %lf %lf", &p.offset.x, &p.offset.y, &p.offset.z);
            else if (kv::iequals(k.key, "placementbone") || kv::iequals(k.key, "placementattachment")) p.placement = v;
        }
        if (!p.model.empty()) out.push_back(std::move(p));
    }
    return out;
}

std::string surfaceprop(const phy::Collision& c) {
    kv::Document d;
    if (c.text.empty() || !parse_text(c.text, &d)) return {};
    for (const kv::Node& n : d.root.children)
        if (n.is_block && kv::iequals(n.key, "solid")) return lower(n.get("surfaceprop"));
    return {};
}

std::string solid_key(const phy::Collision& c, const char* key) {
    kv::Document d;
    if (c.text.empty() || !parse_text(c.text, &d)) return {};
    for (const kv::Node& n : d.root.children)
        if (n.is_block && kv::iequals(n.key, "solid")) return std::string(n.get(key));
    return {};
}

bool Surfaces::load(const gamefs::GameFS& fs) {
    entries_.clear();
    std::vector<uint8_t> b;
    if (!fs.read("scripts/surfaceproperties_manifest.txt", b)) return false;
    kv::Document man;
    if (!parse_text(std::string(b.begin(), b.end()), &man)) return false;
    const kv::Node* root = man.root.find("surfaceproperties_manifest");
    if (!root) return false;
    for (const kv::Node& f : root->children) {
        if (f.is_block || !kv::iequals(f.key, "file")) continue;
        std::vector<uint8_t> t;
        if (!fs.read(std::string(f.value), t)) continue;
        kv::Document d;
        if (!parse_text(std::string(t.begin(), t.end()), &d)) continue;
        for (const kv::Node& e : d.root.children) {
            if (!e.is_block) continue;
            auto& m = entries_[lower(e.key)];
            for (const kv::Node& k : e.children)
                if (!k.is_block) m[lower(k.key)] = std::string(k.value);
        }
    }
    return !entries_.empty();
}

Surface Surfaces::get(const std::string& name) const {
    // The entry, then its bases, then "default": the first that has each key.
    std::vector<const std::map<std::string, std::string>*> chain;
    std::string n = lower(name);
    for (int depth = 0; depth < 8 && !n.empty(); ++depth) {
        auto it = entries_.find(n);
        if (it == entries_.end()) break;
        chain.push_back(&it->second);
        auto b = it->second.find("base");
        n = b == it->second.end() ? std::string() : lower(b->second);
    }
    if (auto it = entries_.find("default"); it != entries_.end()) chain.push_back(&it->second);
    auto key = [&](const char* k) -> const std::string* {
        for (const auto* m : chain)
            if (auto it = m->find(k); it != m->end()) return &it->second;
        return nullptr;
    };
    Surface s;
    if (const std::string* v = key("elasticity")) s.elasticity = static_cast<float>(std::atof(v->c_str()));
    if (const std::string* v = key("friction")) s.friction = static_cast<float>(std::atof(v->c_str()));
    if (const std::string* v = key("break")) s.break_sound = *v;
    if (const std::string* v = key("gamematerial"); v && !v->empty()) s.game_material = (*v)[0];
    if (const std::string* v = key("walkleft")) s.walk_left = *v;
    if (const std::string* v = key("walkright")) s.walk_right = *v;
    if (const std::string* v = key("runleft")) s.run_left = *v;
    if (const std::string* v = key("runright")) s.run_right = *v;
    if (const std::string* v = key("impactsoft")) s.impact_soft = *v;
    if (const std::string* v = key("impacthard")) s.impact_hard = *v;
    if (const std::string* v = key("scraperough")) s.scrape = *v;
    auto number = [&](const char* k, float* to) {
        if (const std::string* v = key(k)) *to = static_cast<float>(std::atof(v->c_str()));
    };
    number("density", &s.density);
    number("audiohardnessfactor", &s.hardness);
    number("impacthardthreshold", &s.hard_threshold);
    number("audiohardminvelocity", &s.hard_speed);
    return s;
}

bool Surfaces::has(const std::string& name) const { return entries_.count(lower(name)) != 0; }

uint8_t SurfaceTable::id(const std::string& name) {
    // [SDK] an unknown $surfaceprop falls back to "default".
    std::string n = lower(name);
    if (n.empty() || !surfaces_.has(n)) n = "default";
    for (size_t k = 1; k < names_.size(); ++k)
        if (names_[k] == n) return static_cast<uint8_t>(k);
    if (names_.size() >= 256) return 0;
    names_.push_back(n);
    return static_cast<uint8_t>(names_.size() - 1);
}

std::vector<uint8_t> SurfaceTable::write(const std::vector<uint8_t>& planes) const {
    std::vector<char> str(1, '\0');
    std::map<std::string, uint32_t> at;
    auto put = [&](const std::string& t) -> uint32_t {
        if (t.empty()) return 0;
        auto it = at.find(t);
        if (it != at.end()) return it->second;
        const uint32_t o = static_cast<uint32_t>(str.size());
        str.insert(str.end(), t.begin(), t.end());
        str.push_back('\0');
        at.emplace(t, o);
        return o;
    };
    std::vector<vsurffmt::Surface> table(names_.size());
    for (size_t k = 1; k < names_.size(); ++k) {
        const Surface s = surfaces_.get(names_[k]);
        vsurffmt::Surface& t = table[k];
        t.name = put(names_[k]);
        t.walk_left = put(s.walk_left);
        t.walk_right = put(s.walk_right);
        t.run_left = put(s.run_left);
        t.run_right = put(s.run_right);
        t.material = static_cast<uint8_t>(s.game_material);
    }
    while (str.size() % 4) str.push_back('\0');
    vsurffmt::Header h{};
    std::memcpy(h.magic, vsurffmt::kMagic, 4);
    h.version = vsurffmt::kVersion;
    h.plane_count = static_cast<uint32_t>(planes.size());
    h.surface_count = static_cast<uint32_t>(table.size());
    std::vector<uint8_t> out(sizeof h);
    std::memcpy(out.data(), &h, sizeof h);
    auto add = [&](const void* p, size_t n) {
        const uint8_t* b = static_cast<const uint8_t*>(p);
        out.insert(out.end(), b, b + n);
    };
    add(table.data(), table.size() * sizeof(vsurffmt::Surface));
    const uint32_t ss = static_cast<uint32_t>(str.size());
    add(&ss, 4);
    add(str.data(), str.size());
    if (!planes.empty()) add(planes.data(), planes.size());
    return out;
}

}  // namespace breakmodels
