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
    for (const std::string& n : names) {
        MaterialEntry me;
        me.vmt = loader.load(n);
        const std::string bt = me.vmt.basetexture();
        if (me.vmt.found && !bt.empty()) {
            auto it = tex_index.find(bt);
            if (it != tex_index.end()) {
                me.texture = it->second;
            } else {
                TextureImage ti;
                ti.name = bt;
                std::vector<uint8_t> bytes;
                vtf::Texture t;
                if (!fs.read("materials/" + bt + ".vtf", bytes, &ti.source)) {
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
                me.texture = static_cast<int>(lib.textures.size());
                tex_index.emplace(bt, me.texture);
                lib.textures.push_back(std::move(ti));
            }
        }
        lib.materials.push_back(std::move(me));
    }
    return lib;
}

}  // namespace assets
