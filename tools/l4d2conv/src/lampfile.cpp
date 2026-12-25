// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "lampfile.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>

#include "vmt.h"
#include "vtf.h"

namespace lampfile {

Sprites sprites(const vmf::Map& map, const gamefs::GameFS& fs) {
    std::set<std::string> names;
    Sprites o;
    char n[sizeof(vlampfmt::Sprite::name)];
    for (const vmf::Entity& e : map.entities) {
        if (e.classname == "env_sprite" || e.classname == "env_sprite_oriented") {
            const std::string model(e.get("model"));
            if (vlampfmt::sprite_name(model.c_str(), n, sizeof n)) names.insert(n);
            else if (!model.empty()) o.warnings.push_back("sprite name too long: " + model);
        } else if (e.classname == "beam_spotlight" || e.classname == "point_spotlight") {
            // [Bin] server 0x10082c10 (spawnflag 64: no fog) and 0x1018dd70: the beam and its halo.
            const bool nofog = e.classname == "beam_spotlight" && (std::atoi(std::string(e.get("spawnflags")).c_str()) & 64);
            names.insert(nofog ? "sprites/glow_test02_nofog" : "sprites/glow_test02");
            names.insert(nofog ? "sprites/light_glow03_nofog" : "sprites/light_glow03");
        }
    }
    vmt::Loader loader;
    loader.fs = &fs;
    std::set<std::string> textures;
    for (const std::string& name : names) {
        const vmt::Material m = loader.load(name);
        if (!m.found) {
            o.warnings.push_back("sprite material " + name + " missing");
            continue;
        }
        if (m.shader != "sprite") o.warnings.push_back("sprite material " + name + " uses the shader " + m.shader);
        const std::string tex = m.basetexture();
        std::vector<uint8_t> tb;
        vtf::Texture t;
        std::string err;
        if (tex.empty() || tex.size() >= sizeof(vlampfmt::Sprite::texture) || !fs.read("materials/" + tex + ".vtf", tb) || !vtf::parse(std::move(tb), t, &err)) {
            o.warnings.push_back("sprite " + name + ": texture '" + tex + "' " + (err.empty() ? "missing" : err));
            continue;
        }
        vlampfmt::Sprite s{};
        std::snprintf(s.name, sizeof s.name, "%s", name.c_str());
        std::snprintf(s.texture, sizeof s.texture, "%s", tex.c_str());
        // [SDK] CEngineSprite::Init: the quad around $spriteorigin, in the texture's own size.
        float at[2] = {.5f, .5f};
        m.vector("$spriteorigin", at, 2);
        const float w = static_cast<float>(t.width), h = static_cast<float>(t.height);
        s.up = h * at[1];
        s.down = s.up - h;
        s.left = -w * at[0];
        s.right = s.left + w;
        s.color[0] = s.color[1] = s.color[2] = 1.f;
        m.vector("$color", s.color, 3);
        s.alpha = m.number("$alpha", 1.f);
        if (m.flag("$nofog")) s.flags |= vlampfmt::kNoFog;
        if (m.flag("$ignorez")) s.flags |= vlampfmt::kIgnoreZ;
        if (m.flag("$additive")) s.flags |= vlampfmt::kAdditive;
        for (const vmt::Material::Proxy& p : m.proxies) {
            const auto key = [&](const char* k) {
                const auto it = p.keys.find(k);
                return it == p.keys.end() ? std::string() : it->second;
            };
            if (p.name == "lampbeam") s.flags |= vlampfmt::kLampBeam;
            // [Data] spotlight01_proxyfade: ($alpha = the player's distance) - $near, / ($far - $near),
            // clamped to 0..max.
            if (p.name == "playerproximity" && vmf::to_lower(key("resultvar")) == "$alpha") {
                s.flags |= vlampfmt::kProximity;
                s.near_dist = m.number("$near", 0.f);
                s.far_dist = m.number("$far", 1.f);
                s.most = 1.f;
            }
            if (p.name == "clamp" && (s.flags & vlampfmt::kProximity)) s.most = static_cast<float>(std::atof(key("max").c_str()));
        }
        // [SDK] spritemodel: SPR_VP_PARALLEL_UPRIGHT 0, _FACING_UPRIGHT 1, _VP_PARALLEL 2, _ORIENTED 3,
        // _VP_PARALLEL_ORIENTED 4; the shader's own default is parallel upright.
        const auto way = m.params.find("$spriteorientation");
        const std::string w2 = way != m.params.end() ? vmf::to_lower(way->second) : std::string();
        s.orientation = w2 == "facing_upright" ? 1 : w2 == "vp_parallel" ? 2 : w2 == "oriented" ? 3 : w2 == "vp_parallel_oriented" ? 4 : 0;
        o.list.push_back(s);
        if (textures.insert(tex).second) o.textures.push_back(tex);
    }
    return o;
}

std::vector<uint8_t> build(const vmapw::Stats::LampLight& light, const Sprites& sprites, const vlampfmt::SkySide* sky, const bsp::Map& bm, double exposure,
                           uint32_t vmap_size, int page_size) {
    std::vector<vlampfmt::Lamp> lamps;
    for (const bsp::Map::WorldLight& w : bm.worldlights) {
        if (w.style <= 0 || w.style > 254 || w.type < 0 || w.type > 4) continue;
        vlampfmt::Lamp l{};
        const vmf::Vec3* v[3] = {&w.origin, &w.normal, &w.intensity};
        float* to[3] = {l.pos, l.normal, l.rgb};
        for (int k = 0; k < 3; ++k) {
            to[k][0] = static_cast<float>(v[k]->x);
            to[k][1] = static_cast<float>(v[k]->y);
            to[k][2] = static_cast<float>(v[k]->z);
        }
        l.constant = w.constant;
        l.linear = w.linear;
        l.quadratic = w.quadratic;
        l.radius = w.radius;
        l.stopdot = w.stopdot;
        l.stopdot2 = w.stopdot2;
        l.exponent = w.exponent;
        l.cluster = w.cluster;
        l.type = static_cast<uint8_t>(w.type);
        l.style = static_cast<uint8_t>(w.style);
        lamps.push_back(l);
    }
    if (lamps.empty() && light.patches.empty() && light.props.empty() && sprites.list.empty() && !sky && light.looks.empty() && light.paints.empty()) return {};
    std::vector<uint8_t> b(sizeof(vlampfmt::Header));
    vlampfmt::Header h{};
    const auto put = [&](const void* data, size_t count, size_t each) {
        vlampfmt::Section s{0, static_cast<uint32_t>(count)};
        if (!count) return s;
        b.resize((b.size() + 3) / 4 * 4);
        s.offset = static_cast<uint32_t>(b.size());
        b.resize(b.size() + count * each);
        std::memcpy(&b[s.offset], data, count * each);
        return s;
    };
    h.lamps = put(lamps.data(), lamps.size(), sizeof(vlampfmt::Lamp));
    h.patches = put(light.patches.data(), light.patches.size(), sizeof(vlampfmt::Patch));
    h.chunk_refs = put(light.chunk_refs.data(), light.chunk_refs.size(), 4);
    h.props = put(light.props.data(), light.props.size(), sizeof(vlampfmt::PropPatch));
    h.runs = put(light.runs.data(), light.runs.size(), sizeof(vlampfmt::Run));
    h.sprites = put(sprites.list.data(), sprites.list.size(), sizeof(vlampfmt::Sprite));
    h.light = put(light.light.data(), light.light.size(), 3);
    h.looks = put(light.looks.data(), light.looks.size(), sizeof(vlampfmt::Look));
    h.paints = put(light.paints.data(), light.paints.size(), sizeof(vlampfmt::Paint));
    if (sky) std::copy(sky, sky + 6, h.sky);
    std::memcpy(h.magic, vlampfmt::kMagic, 4);
    h.version = vlampfmt::kVersion;
    h.file_size = static_cast<uint32_t>(b.size());
    h.vmap_size = vmap_size;
    h.exposure = static_cast<float>(exposure);
    h.page_size = static_cast<uint32_t>(page_size);
    std::memcpy(b.data(), &h, sizeof h);
    return b;
}

}  // namespace lampfile
