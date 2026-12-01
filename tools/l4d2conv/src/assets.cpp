#include "assets.h"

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
    auto texture = [&](const std::string& name) -> int {
        auto it = tex_index.find(name);
        if (it != tex_index.end()) return it->second;
        TextureImage ti;
        ti.name = name;
        std::vector<uint8_t> bytes;
        vtf::Texture t;
        if (!fs.read("materials/" + name + ".vtf", bytes, &ti.source)) {
            ti.error = "VTF not found";
        } else if (!vtf::parse(std::move(bytes), t, &ti.error)) {
            // error already set
        } else {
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
    for (const std::string& n : names) {
        MaterialEntry me;
        me.vmt = loader.load(n);
        if (me.vmt.found) {
            const std::string bt = me.vmt.basetexture();
            if (!bt.empty()) me.texture = texture(bt);
            // Second layer of WorldVertexTransition (blended by displacement vertex alpha).
            const std::string bt2 = me.vmt.basetexture2();
            if (!bt2.empty() && me.vmt.shader == "worldvertextransition") me.texture2 = texture(bt2);
        }
        lib.materials.push_back(std::move(me));
    }
    return lib;
}

}  // namespace assets
