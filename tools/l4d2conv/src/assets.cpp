// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "assets.h"

#include <cstdlib>

#include "infected_material.h"

namespace assets {

std::vector<mesh::TexSize> Library::uv_sizes() const {
    std::vector<mesh::TexSize> s(materials.size());
    for (size_t i = 0; i < materials.size(); ++i) {
        const int t = materials[i].texture;
        if (t >= 0 && textures[static_cast<size_t>(t)].ok) s[i] = {textures[static_cast<size_t>(t)].full_w, textures[static_cast<size_t>(t)].full_h};
    }
    return s;
}

Library resolve(const gamefs::GameFS& fs, const std::vector<std::string>& names, const Options& opt) {
    Library lib;
    std::map<std::string, int> tex_index;
    vmt::Loader loader{&fs};
    // Loads (once) the VTF for a normalized texture name; returns its index in lib.textures.
    // v0.66.4 `frame` > 0: that picture of an animated one, as "<name>_f<frame>".
    auto texture = [&](const std::string& file, int frame = 0) -> int {
        const std::string name = frame ? file + "_f" + std::to_string(frame) : file;
        auto it = tex_index.find(name);
        if (it != tex_index.end()) return it->second;
        TextureImage ti;
        ti.name = name;
        std::vector<uint8_t> bytes;
        vtf::Texture t;
        if (!fs.read("materials/" + file + ".vtf", bytes, &ti.source)) {
            ti.error = "VTF not found";
        } else if (!vtf::parse(std::move(bytes), t, &ti.error)) {
            // error already set
        } else {
            ti.frame_count = t.frames;
            ti.alpha = (t.flags & (0x1000 | 0x2000)) != 0;  // [SDK] TEXTUREFLAGS_ONEBITALPHA, _EIGHTBITALPHA
            if (frame) t = t.frame(frame);
            ti.full_w = t.width;
            ti.full_h = t.height;
            ti.format = t.format;
            ti.mip_count = t.mip_count;
            ti.ok = true;
            if (opt.keep_vtf) ti.vtf = t;
            if (opt.decode) {
                ti.mip = t.pick_mip(opt.max_dim);
                ti.w = t.mip_width(ti.mip);
                ti.h = t.mip_height(ti.mip);
                if (!vtf::decode_mip(t, ti.mip, ti.rgba, &ti.error)) {
                    ti.ok = false;
                    ti.rgba.clear();
                }
            }
        }
        const int idx = static_cast<int>(lib.textures.size());
        tex_index.emplace(name, idx);
        lib.textures.push_back(std::move(ti));
        return idx;
    };
    // Infected-shader materials [Data]: the base texture is luminance (alpha) + skin mask (blue),
    // coloured by $gradienttexture rows. Props name their rows: $skintintgradient (a skin row,
    // 0..h/2-1) and $colortintgradient (a clothing row, h/2..h-1, as the materials give them:
    // 8..15 of bp_gradient_palette's 16). v0.49: written once per base as a tint base, with the
    // palette, and coloured by the GPU (source/shared/infected_tint.h).
    auto infected_texture = [&](MaterialEntry& me) {
        const vmt::Material& m = me.vmt;
        const std::string bt = vmt::normalize_texture(m.basetexture());
        auto num = [&](const char* k, int d) {
            auto it = m.params.find(k);
            return it == m.params.end() ? d : std::atoi(it->second.c_str());
        };
        infmat::Palette pal;
        std::string err;
        if (!infmat::load_palette(fs, m, &pal, &err)) {
            TextureImage ti;
            ti.name = bt;
            ti.error = err;
            me.texture = static_cast<int>(lib.textures.size());
            lib.textures.push_back(std::move(ti));
            return;
        }
        me.tint_skin = num("$skintintgradient", 0);
        int cloth = num("$colortintgradient", pal.skin_rows());
        if (cloth >= pal.skin_rows()) cloth -= pal.skin_rows();
        me.tint_cloth = cloth;
        // The palette, once.
        auto pit = tex_index.find(pal.name);
        if (pit != tex_index.end()) {
            me.palette = pit->second;
        } else {
            TextureImage pi;
            pi.name = pal.name;
            pi.ok = true;
            pi.full_w = pi.baked_w = pi.w = pal.img.w;
            pi.full_h = pi.baked_h = pi.h = pal.img.h;
            pi.baked = pal.img.rgba;
            pi.bake_as = TextureImage::Bake::Rgba8;
            pi.source = "palette";
            me.palette = static_cast<int>(lib.textures.size());
            tex_index.emplace(pi.name, me.palette);
            lib.textures.push_back(std::move(pi));
        }
        // The tint base, once.
        const std::string tn = bt + "_tintbase";
        auto it = tex_index.find(tn);
        if (it != tex_index.end()) {
            me.texture = it->second;
            return;
        }
        TextureImage ti;
        ti.name = tn;
        infmat::Image base;
        if (!infmat::load_texture(fs, bt, 0, &base, &err)) {
            ti.error = err;
        } else {
            const infmat::Image img = infmat::tint_base(base);
            ti.ok = true;
            ti.full_w = ti.baked_w = ti.w = img.w;
            ti.full_h = ti.baked_h = ti.h = img.h;
            ti.baked = img.rgba;
            ti.bake_as = TextureImage::Bake::Dxt5;
            if (opt.decode) ti.rgba = img.rgba;
            ti.source = "tint base from " + bt;
        }
        me.texture = static_cast<int>(lib.textures.size());
        tex_index.emplace(ti.name, me.texture);
        lib.textures.push_back(std::move(ti));
    };
    for (const std::string& n : names) {
        MaterialEntry me;
        me.vmt = loader.load(n);
        if (me.vmt.found && infmat::is_infected(me.vmt) && !me.vmt.basetexture().empty()) {
            infected_texture(me);
        } else if (me.vmt.found) {
            const std::string bt = me.vmt.basetexture();
            if (!bt.empty()) me.texture = texture(bt);
            // Second layer of WorldVertexTransition (blended by displacement vertex alpha).
            const std::string bt2 = me.vmt.basetexture2();
            if (!bt2.empty() && me.vmt.shader == "worldvertextransition") me.texture2 = texture(bt2);
            // v0.66.4
            if (me.texture >= 0 && lib.textures[static_cast<size_t>(me.texture)].ok) {
                const TextureImage& t = lib.textures[static_cast<size_t>(me.texture)];
                me.picture.alpha = t.alpha;
                me.picture.frames = t.frame_count;
            }
            me.has_look = look::material_look(me.vmt, me.picture, &me.look);
            const std::string second = me.has_look ? look::second_texture(me.vmt, me.look) : std::string();
            if (!second.empty() && me.texture2 < 0) me.texture2 = texture(second);
            if (me.look.flags & vlampfmt::kFrames)
                for (int f = 1; f < me.picture.frames; ++f) me.frames.push_back(texture(bt, f));
        }
        lib.materials.push_back(std::move(me));
    }
    return lib;
}

}  // namespace assets
