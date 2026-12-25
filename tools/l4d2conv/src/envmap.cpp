// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "envmap.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>

#include "../../../source/shared/venv_format.h"
#include "vmf.h"
#include "vtf.h"

namespace envmap {

bool parse_color(const std::string& s, float out[3]) {
    std::string t = s;
    const bool bytes = t.find('{') != std::string::npos;
    for (char& c : t)
        if (c == '[' || c == ']' || c == '{' || c == '}') c = ' ';
    float v[3];
    int n = std::sscanf(t.c_str(), "%f %f %f", &v[0], &v[1], &v[2]);
    if (n == 1) v[1] = v[2] = v[0];  // a single number: grey
    else if (n != 3) return false;
    for (int i = 0; i < 3; ++i) out[i] = bytes ? v[i] / 255.f : v[i];
    return true;
}

bool cube_origin(const std::string& texture, float out[3]) {
    const size_t slash = texture.find_last_of('/');
    const std::string leaf = slash == std::string::npos ? texture : texture.substr(slash + 1);
    int x, y, z;
    char tail;
    if (std::sscanf(leaf.c_str(), "c%d_%d_%d%c", &x, &y, &z, &tail) != 3) return false;
    out[0] = static_cast<float>(x);
    out[1] = static_cast<float>(y);
    out[2] = static_cast<float>(z);
    return true;
}

bool material_params(const vmt::Material& m, const std::string& map_base, Params* out) {
    // v0.62.8: WindowImposter draws its $envmap (venvfmt::MASK_IMPOSTER).
    const bool imposter = m.found && m.shader == "windowimposter";
    if (!m.found || (m.shader != "lightmappedgeneric" && !imposter)) return false;
    auto get = [&](const char* k) -> const std::string* {
        auto it = m.params.find(k);
        return it == m.params.end() ? nullptr : &it->second;
    };
    const std::string* env = get("$envmap");
    if (!env || env->empty()) return false;
    Params p;
    std::string e = vmf::to_lower(*env);
    for (char& c : e)
        if (c == '\\') c = '/';
    if (e.size() > 4 && e.compare(e.size() - 4, 4, ".vtf") == 0) e.resize(e.size() - 4);
    p.texture = e == "env_cubemap" ? "maps/" + map_base + "/cubemapdefault" : e;
    if (imposter) {
        p.mask = venvfmt::MASK_IMPOSTER;
        *out = p;
        return true;
    }
    if (const std::string* t = get("$envmaptint")) parse_color(*t, p.tint);
    // [SDK] LightmappedGeneric: $basealphaenvmapmask masks by one minus the base alpha;
    // $normalmapalphaenvmapmask by the bump map's alpha; else an $envmapmask texture.
    // (In that order of precedence.)
    const std::string* bump = get("$bumpmap");
    const std::string* emask = get("$envmapmask");
    if (m.flag("$normalmapalphaenvmapmask") && bump && !bump->empty()) {
        p.mask = venvfmt::MASK_TEXTURE_ALPHA;
        p.mask_texture = vmt::normalize_texture(*bump);
    } else if (m.flag("$basealphaenvmapmask")) {
        p.mask = venvfmt::MASK_INV_BASE_ALPHA;
    } else if (emask && !emask->empty()) {
        p.mask = venvfmt::MASK_TEXTURE;
        p.mask_texture = vmt::normalize_texture(*emask);
    }
    if (const std::string* f = get("$fresnelreflection")) p.fresnel = static_cast<float>(std::atof(f->c_str()));
    if (const std::string* c = get("$envmapcontrast")) p.contrast = static_cast<float>(std::atof(c->c_str()));
    if (const std::string* s = get("$envmapsaturation")) {
        float v[3];
        if (parse_color(*s, v)) p.saturation = (v[0] + v[1] + v[2]) / 3.f;
    }
    *out = p;
    return true;
}

bool build(const gamefs::GameFS& fs, const std::vector<const vmt::Material*>& materials, const std::string& map_base,
           std::vector<uint8_t>& out, std::vector<MaskTexture>* masks, Stats* stats, std::string* error) {
    out.clear();
    if (masks) masks->clear();
    std::string strings;
    std::map<std::string, uint32_t> mask_index;  // name -> string offset, 0xFFFFFFFF = unreadable
    Stats st;
    struct Cube {
        std::string texture;
        float origin[3] = {0, 0, 0};
        uint32_t size = 0;
        std::vector<uint8_t> rgb;  // six faces
    };
    std::vector<Cube> cubes;
    std::map<std::string, int> cube_index;  // texture -> cube, -1 = failed
    std::vector<venvfmt::VenvMaterial> mats;
    for (size_t i = 0; i < materials.size(); ++i) {
        Params p;
        if (!materials[i] || !material_params(*materials[i], map_base, &p)) continue;
        auto it = cube_index.find(p.texture);
        if (it == cube_index.end()) {
            int idx = -1;
            std::vector<uint8_t> bytes;
            vtf::Texture t;
            std::string err;
            if (!fs.read("materials/" + p.texture + ".vtf", bytes)) {
                err = "not found";
            } else if (!vtf::parse(std::move(bytes), t, &err)) {
            } else if (t.faces < 6) {
                err = "not a cube map";
            } else {
                Cube c;
                c.texture = p.texture;
                cube_origin(p.texture, c.origin);
                c.size = static_cast<uint32_t>(t.width);
                bool ok = t.width == t.height;
                if (!ok) err = "faces not square";
                std::vector<uint8_t> rgba;
                for (int f = 0; f < 6 && ok; ++f) {
                    if (!vtf::decode_face(t, 0, f, rgba, &err)) { ok = false; break; }
                    for (size_t k = 0; k < rgba.size(); k += 4) c.rgb.insert(c.rgb.end(), rgba.begin() + k, rgba.begin() + k + 3);
                }
                if (ok) {
                    idx = static_cast<int>(cubes.size());
                    cubes.push_back(std::move(c));
                }
            }
            if (idx < 0) {
                ++st.cubes_failed;
                std::printf("  envmap %s: %s\n", p.texture.c_str(), err.c_str());
            }
            it = cube_index.emplace(p.texture, idx).first;
        }
        if (it->second < 0) continue;
        venvfmt::VenvMaterial vm{};
        vm.material = static_cast<uint32_t>(i);
        vm.cube = static_cast<uint32_t>(it->second);
        for (int k = 0; k < 3; ++k) vm.tint[k] = p.tint[k];
        vm.mask = p.mask;
        vm.fresnel = p.fresnel;
        vm.contrast = p.contrast;
        vm.saturation = p.saturation;
        vm.mask_name = 0xFFFFFFFFu;
        if (!p.mask_texture.empty()) {
            auto mi = mask_index.find(p.mask_texture);
            if (mi == mask_index.end()) {
                uint32_t off = 0xFFFFFFFFu;
                std::vector<uint8_t> bytes;
                vtf::Texture t;
                std::string err;
                if (fs.read("materials/" + p.mask_texture + ".vtf", bytes) && vtf::parse(std::move(bytes), t, &err)) {
                    off = static_cast<uint32_t>(strings.size());
                    strings += p.mask_texture;
                    strings += '\0';
                    if (masks) masks->push_back({p.mask_texture, std::move(t)});
                    ++st.mask_textures;
                } else {
                    std::printf("  envmap mask %s: %s\n", p.mask_texture.c_str(), err.empty() ? "not found" : err.c_str());
                }
                mi = mask_index.emplace(p.mask_texture, off).first;
            }
            vm.mask_name = mi->second;
            if (vm.mask_name == 0xFFFFFFFFu) vm.mask = venvfmt::MASK_UNSUPPORTED;
        }
        if (vm.mask == venvfmt::MASK_UNSUPPORTED) ++st.masks_unsupported;
        mats.push_back(vm);
    }
    st.materials = mats.size();
    st.cubes = cubes.size();
    if (mats.empty()) {
        if (stats) *stats = st;
        return true;
    }
    venvfmt::VenvHeader h{};
    memcpy(h.magic, "VENV", 4);
    h.version = venvfmt::kVersion;
    h.cube_count = static_cast<uint32_t>(cubes.size());
    h.material_count = static_cast<uint32_t>(mats.size());
    size_t off = sizeof h + cubes.size() * sizeof(venvfmt::VenvCube) + mats.size() * sizeof(venvfmt::VenvMaterial);
    std::vector<venvfmt::VenvCube> kc;
    for (const Cube& c : cubes) {
        venvfmt::VenvCube k{};
        memcpy(k.origin, c.origin, sizeof k.origin);
        k.size = c.size;
        k.data_offset = static_cast<uint32_t>(off);
        off += c.rgb.size();
        kc.push_back(k);
    }
    h.strings_offset = strings.empty() ? 0 : static_cast<uint32_t>(off);
    h.strings_size = static_cast<uint32_t>(strings.size());
    off += strings.size();
    h.file_size = static_cast<uint32_t>(off);
    out.resize(off);
    uint8_t* w = out.data();
    memcpy(w, &h, sizeof h);
    w += sizeof h;
    memcpy(w, kc.data(), kc.size() * sizeof(venvfmt::VenvCube));
    w += kc.size() * sizeof(venvfmt::VenvCube);
    memcpy(w, mats.data(), mats.size() * sizeof(venvfmt::VenvMaterial));
    for (size_t c = 0; c < cubes.size(); ++c) memcpy(out.data() + kc[c].data_offset, cubes[c].rgb.data(), cubes[c].rgb.size());
    if (!strings.empty()) memcpy(out.data() + h.strings_offset, strings.data(), strings.size());
    st.bytes = out.size();
    if (stats) *stats = st;
    (void)error;
    return true;
}

}  // namespace envmap
