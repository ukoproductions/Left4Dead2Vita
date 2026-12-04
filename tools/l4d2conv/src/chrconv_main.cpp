// chrconv: converts L4D2 character models from the local install to the Vita runtime formats
// (task 14): <out>/characters/<model>.vchr, <out>/characters/<library>.vanm for every
// $includemodel animation library, and the material textures under <out>/textures/.
//
//   chrconv [--game DIR] [--out DIR] [--variants N] [--tex-max N] [--body a,b,c] model.mdl...
//
// Infected-shader materials are baked into N palette variants (DXT1); other materials use the
// same VTF -> .vtex conversion as maps. Nothing is written into the game install.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "chr_writer.h"
#include "gamefs.h"
#include "infected_material.h"
#include "mdl.h"
#include "phy.h"
#include "studio.h"
#include "vchr_format.h"
#include "vmap_writer.h"
#include "vmt.h"
#include "vtf.h"

namespace fs = std::filesystem;

namespace {

bool write_file(const fs::path& p, const std::vector<uint8_t>& d, std::string* err) {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    std::ofstream f(p, std::ios::binary);
    if (!f) {
        *err = "cannot write " + p.string();
        return false;
    }
    f.write(reinterpret_cast<const char*>(d.data()), static_cast<std::streamsize>(d.size()));
    return static_cast<bool>(f);
}

std::string stem(const std::string& path) {
    std::string s = fs::path(path).filename().string();
    const size_t dot = s.rfind('.');
    return dot == std::string::npos ? s : s.substr(0, dot);
}

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

double ms_since(std::chrono::steady_clock::time_point t) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
}

void usage() {
    std::fprintf(stderr,
                 "usage: chrconv [--game DIR] [--out DIR] [--variants N] [--tex-max N] [--body a,b,..] [--dir NAME] model.mdl...\n"
                 "  --game DIR      Left 4 Dead 2 install (default %s)\n"
                 "  --out DIR       output root (default %s)\n"
                 "  --variants N    Infected-shader colour variants per material (default 4)\n"
                 "  --tex-max N     largest texture side (default 512)\n"
                 "  --body a,b,..   sub-model per body part (default 0 for every part)\n"
                 "  --dir NAME      output folder under the root (default characters; weapons for viewmodels)\n",
                 L4D2CONV_DEFAULT_GAME_DIR, L4D2CONV_DEFAULT_OUT_DIR);
}

}  // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
    std::setvbuf(stdout, nullptr, _IONBF, 0);  // the converter window shows each line as it comes
#endif
    std::string game = L4D2CONV_DEFAULT_GAME_DIR, out_dir = L4D2CONV_DEFAULT_OUT_DIR;
    std::string sub_dir = "characters";
    int variants = 4, tex_max = 512;
    std::vector<int> body;
    std::vector<std::string> models;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
        if (a == "--game") game = next();
        else if (a == "--out") out_dir = next();
        else if (a == "--variants") variants = std::max(1, std::atoi(next().c_str()));
        else if (a == "--dir") sub_dir = next();
        else if (a == "--tex-max") tex_max = std::max(4, std::atoi(next().c_str()));
        else if (a == "--body") {
            std::string s = next();
            for (size_t p = 0; p <= s.size();) {
                const size_t q = s.find(',', p);
                body.push_back(std::atoi(s.substr(p, q == std::string::npos ? std::string::npos : q - p).c_str()));
                if (q == std::string::npos) break;
                p = q + 1;
            }
        } else if (a == "-h" || a == "--help") {
            usage();
            return 0;
        } else if (!a.empty() && a[0] == '-') {
            usage();
            return 2;
        } else models.push_back(a);
    }
    if (models.empty()) {
        usage();
        return 2;
    }
    gamefs::GameFS gfs;
    std::string err;
    if (!gfs.mount_gameinfo(game, "left4dead2", &err)) {
        std::fprintf(stderr, "cannot mount %s: %s\n", game.c_str(), err.c_str());
        return 1;
    }
    vmt::Loader loader{&gfs};
    std::set<std::string> libs_done, textures_done;
    int failures = 0;

    for (const std::string& model_path : models) {
        const auto t0 = std::chrono::steady_clock::now();
        mdl::Model m;
        if (!mdl::load(gfs, model_path, &m, &err, 0, body.empty() ? nullptr : &body)) {
            std::fprintf(stderr, "%s: %s\n", model_path.c_str(), err.c_str());
            ++failures;
            continue;
        }
        studio::Library meta;  // the body's own metadata: includes, attachments
        if (!studio::load(gfs, model_path, &meta, &err, false)) {
            std::fprintf(stderr, "%s: %s\n", model_path.c_str(), err.c_str());
            ++failures;
            continue;
        }
        chrw::CharacterInput in;
        in.name = lower(model_path);
        in.model = &m;
        in.attachments = meta.attachments;
        in.hitboxes = meta.hitboxes;
        in.variant_count = static_cast<uint32_t>(variants);

        // Animation libraries: the model's includes, plus the model itself when it has its own.
        std::vector<std::string> lib_paths = meta.includes;
        if (!meta.sequences.empty()) lib_paths.insert(lib_paths.begin(), lower(model_path));
        for (const std::string& lp : lib_paths) {
            const std::string name = stem(lp);
            in.anim_libs.push_back(name);
            if (libs_done.count(name)) continue;
            libs_done.insert(name);
            const auto tl = std::chrono::steady_clock::now();
            studio::Library lib;
            if (!studio::load(gfs, lp, &lib, &err)) {
                std::fprintf(stderr, "  %s: %s\n", lp.c_str(), err.c_str());
                ++failures;
                continue;
            }
            std::vector<uint8_t> bytes;
            chrw::VanmStats st;
            if (!chrw::build_vanm(lib, bytes, &err, &st) || !write_file(fs::path(out_dir) / sub_dir / (name + ".vanm"), bytes, &err)) {
                std::fprintf(stderr, "  %s: %s\n", lp.c_str(), err.c_str());
                ++failures;
                continue;
            }
            std::printf("  library %-28s %3zu bones %4zu anims %6zu frames %4zu seqs %5zu events, animated rot %zu/%zu pos %zu/%zu, %.1f MB, %.0f ms\n",
                        name.c_str(), lib.bones.size(), st.anims, st.frames, st.sequences, st.events, st.animated_rot, st.channels,
                        st.animated_pos, st.channels, st.file_size / 1048576.0, ms_since(tl));
        }

        // Materials: skin family 0, one entry per distinct texture reference.
        infmat::Palette palette;
        bool have_palette = false;
        std::map<int, int> ref_to_mat;
        for (const mdl::Mesh& me : m.meshes) {
            int idx;
            auto it = ref_to_mat.find(me.material);
            if (it != ref_to_mat.end()) {
                idx = it->second;
            } else {
                idx = static_cast<int>(in.materials.size());
                ref_to_mat[me.material] = idx;
                const std::string mat_name = mdl::resolve_material(gfs, m, m.texture_for(0, me.material));
                const vmt::Material vm = loader.load(mat_name);
                chrw::CharacterInput::Material cm;
                cm.name = mat_name;
                cm.texture = vm.basetexture();
                if (vm.alphatest()) cm.flags |= vchrfmt::VCHRM_ALPHATEST;
                if (vm.translucent()) cm.flags |= vchrfmt::VCHRM_TRANSLUCENT;
                if (cm.texture.empty()) {
                    std::fprintf(stderr, "  material %s: no base texture\n", mat_name.c_str());
                    ++failures;
                } else if (infmat::is_infected(vm)) {
                    cm.flags |= vchrfmt::VCHRM_VARIANTS;
                    if (!have_palette && !(have_palette = infmat::load_palette(gfs, vm, &palette, &err)))
                        std::fprintf(stderr, "  palette for %s: %s\n", mat_name.c_str(), err.c_str());
                    infmat::Image base;
                    if (have_palette && infmat::load_texture(gfs, cm.texture, tex_max, &base, &err)) {
                        const auto vars = infmat::variants(palette, variants);
                        for (int k = 0; k < variants; ++k) {
                            const std::string tn = cm.texture + "_v" + std::to_string(k);
                            if (textures_done.count(tn)) continue;
                            textures_done.insert(tn);
                            std::vector<uint8_t> vt;
                            const auto chain = infmat::mip_chain(infmat::bake(base, palette, vars[static_cast<size_t>(k)].skin, vars[static_cast<size_t>(k)].cloth));
                            if (!chrw::build_vtex_dxt1(chain, vt, &err) || !write_file(fs::path(out_dir) / "textures" / (tn + ".vtex"), vt, &err)) {
                                std::fprintf(stderr, "  texture %s: %s\n", tn.c_str(), err.c_str());
                                ++failures;
                            }
                        }
                    } else {
                        std::fprintf(stderr, "  texture %s: %s\n", cm.texture.c_str(), err.c_str());
                        ++failures;
                    }
                } else if (!textures_done.count(cm.texture)) {
                    textures_done.insert(cm.texture);
                    std::vector<uint8_t> bytes, vt;
                    vtf::Texture t;
                    if (!gfs.read("materials/" + cm.texture + ".vtf", bytes) || !vtf::parse(std::move(bytes), t, &err) ||
                        !vmapw::build_vtex(t, tex_max, vt, &err) || !write_file(fs::path(out_dir) / "textures" / (cm.texture + ".vtex"), vt, &err)) {
                        std::fprintf(stderr, "  texture %s: %s\n", cm.texture.c_str(), err.c_str());
                        ++failures;
                    }
                }
                std::printf("  material %-55s %-18s %s%s\n", mat_name.c_str(), vm.shader.c_str(), cm.texture.c_str(),
                            (cm.flags & vchrfmt::VCHRM_VARIANTS) ? " (palette variants)" : "");
                in.materials.push_back(cm);
            }
            in.mesh_material.push_back(idx);
        }

        // Task 19b: the ragdoll. [Data] the model's own .phy, else its first included model's
        // (the common infected have none of their own; anim_common.phy is theirs).
        {
            std::vector<std::string> phy_from = {model_path};
            phy_from.insert(phy_from.end(), meta.includes.begin(), meta.includes.end());
            for (const std::string& pp : phy_from) {
                phy::Collision pc;
                std::string perr;
                if (!phy::load(gfs, pp, &pc, &perr)) continue;
                chrw::PhyInput pin;
                pin.text = pc.text;
                pin.solid_points.resize(static_cast<size_t>(pc.solid_count));
                for (const phy::Hull& hl : pc.hulls)
                    for (const phy::Vec3& q : hl.points) pin.solid_points[static_cast<size_t>(hl.solid)].push_back({q.x, q.y, q.z});
                if (pc.solid_count < 2) break;  // a single solid is not a ragdoll
                if (!chrw::build_ragdoll(pin, m, in.ragdoll, &perr)) {
                    std::fprintf(stderr, "  ragdoll from %s: %s\n", pp.c_str(), perr.c_str());
                    ++failures;
                } else {
                    std::printf("  ragdoll  %s: %zu bodies\n", pp.c_str(), in.ragdoll.size());
                }
                break;
            }
        }

        std::vector<uint8_t> bytes;
        chrw::VchrStats st;
        const fs::path out = fs::path(out_dir) / sub_dir / (stem(model_path) + ".vchr");
        if (!chrw::build_vchr(in, bytes, &err, &st) || !write_file(out, bytes, &err)) {
            std::fprintf(stderr, "%s: %s\n", model_path.c_str(), err.c_str());
            ++failures;
            continue;
        }
        std::string parts;
        for (const mdl::Model::BodyPart& bp : m.body_parts) parts += (parts.empty() ? "" : ", ") + bp.name + "(" + std::to_string(bp.submodels.size()) + ")";
        std::printf("%s -> %s: %zu bones, %zu verts, %zu tris, %zu meshes, %zu materials x %d variants, body parts %s, %.1f KB, %.0f ms\n",
                    model_path.c_str(), out.string().c_str(), st.bones, st.vertices, st.triangles, st.meshes, in.materials.size(), variants,
                    parts.c_str(), st.file_size / 1024.0, ms_since(t0));
    }
    return failures ? 1 : 0;
}
