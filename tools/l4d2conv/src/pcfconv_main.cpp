// pcfconv (task 25): the game's particle systems to <out>/particles/effects.vpcf, and their
// materials' textures to <out>/textures/. Always the systems the viewer itself starts; with
// --map, also every effect_name of the map's info_particle_system entities.
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "bsp.h"
#include "gamefs.h"
#include "pcf_convert.h"
#include "vmap_writer.h"
#include "vtf.h"

namespace {

bool write_file(const std::filesystem::path& p, const std::vector<uint8_t>& b) {
    std::filesystem::create_directories(p.parent_path());
    std::ofstream f(p, std::ios::binary);
    f.write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
    return static_cast<bool>(f);
}

}  // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
    std::setvbuf(stdout, nullptr, _IONBF, 0);  // the converter window shows each line as it comes
#endif
    std::string out_dir = L4D2CONV_DEFAULT_OUT_DIR, game_dir, mod = "left4dead2";
    if (const char* e = std::getenv("L4D2_GAME_DIR")) game_dir = e;
    if (game_dir.empty()) game_dir = L4D2CONV_DEFAULT_GAME_DIR;
    int tex_max = 512;
    std::vector<std::string> names, maps;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&]() { return i + 1 < argc ? std::string(argv[++i]) : std::string(); };
        if (a == "-o") out_dir = next();
        else if (a == "--game-dir") game_dir = next();
        else if (a == "--mod") mod = next();
        else if (a == "--tex-max") tex_max = std::atoi(next().c_str());
        else if (a == "--map") maps.push_back(next());
        else if (!a.empty() && a[0] == '-') {
            std::fprintf(stderr, "usage: pcfconv [--game-dir DIR] [--mod NAME] [-o OUTDIR] [--tex-max N] [--map NAME]... [system...]\n");
            return 1;
        } else names.push_back(a);
    }
    // The pistol's first-person muzzle flash ([Data] weapon_pistol.txt MuzzleFlashEffect_1stPerson)
    // and the common infected's blood: [Bin] server.dll dispatches blood_impact_infected_01 where
    // a bullet hits (blood_impact_infected_01_shotgun for buckshot) and blood_impact_headshot_01
    // on some killing headshots.
    for (const char* n : {"weapon_muzzle_flash_pistol_FP", "blood_impact_infected_01", "blood_impact_headshot_01"}) names.push_back(n);
    gamefs::GameFS fs;
    std::string err;
    if (!fs.mount_gameinfo(game_dir, mod, &err)) {
        std::fprintf(stderr, "game filesystem: %s\n", err.c_str());
        return 2;
    }
    // The maps' info_particle_system effects (the entity lump with the map's lump files, as
    // mapconv reads it).
    for (const std::string& m : maps) {
        std::vector<uint8_t> bb;
        std::string src;
        if (!fs.read("maps/" + m + ".bsp", bb, &src)) {
            std::fprintf(stderr, "pcfconv: maps/%s.bsp not found\n", m.c_str());
            return 2;
        }
        std::vector<bsp::LumpFile> patches;
        for (int n = 0; n < 128; ++n) {
            std::vector<uint8_t> lb;
            bsp::LumpFile lf;
            std::string lerr;
            if (fs.read("maps/" + m + "_l_" + std::to_string(n) + ".lmp", lb) && bsp::parse_lump_file(lb, &lf, &lerr)) patches.push_back(std::move(lf));
        }
        try {
            const bsp::Map bm = bsp::load_memory(bb, src, &patches);
            int found = 0;
            for (const vmf::Entity& e : bsp::parse_entities(bm.entities)) {
                if (e.classname != "info_particle_system") continue;
                for (const vmf::KeyValue& kv : e.keys)
                    if (kv.key == "effect_name" && !kv.value.empty()) {
                        bool have = false;
                        for (const std::string& n : names) have = have || n == kv.value;
                        if (!have) names.push_back(kv.value);
                        ++found;
                    }
            }
            std::printf("map       %s: %d info_particle_system effects\n", m.c_str(), found);
        } catch (const std::exception& e) {
            std::fprintf(stderr, "pcfconv: %s: %s\n", src.c_str(), e.what());
            return 2;
        }
    }
    pcfc::Result r;
    if (!pcfc::convert(fs, names, &r, &err)) {
        std::fprintf(stderr, "pcfconv: %s\n", err.c_str());
        return 3;
    }
    for (const std::string& w : r.warnings) std::printf("warning   %s\n", w.c_str());
    const std::filesystem::path out(out_dir);
    int failed = 0;
    if (!write_file(out / "particles/effects.vpcf", r.vpcf)) ++failed;
    std::printf("particles %d systems, %d operators, %d materials, %d sheet sequences -> particles/effects.vpcf (%zu bytes)\n", r.systems,
                r.ops, r.materials, r.sequences, r.vpcf.size());
    for (const std::string& t : r.textures) {
        std::vector<uint8_t> vb, ob;
        vtf::Texture tx;
        if (!fs.read("materials/" + t + ".vtf", vb) || !vtf::parse(vb, tx, &err) || !vmapw::build_vtex(tx, tex_max, ob, &err) ||
            !write_file(out / "textures" / (t + ".vtex"), ob)) {
            std::fprintf(stderr, "texture %s: %s\n", t.c_str(), err.c_str());
            ++failed;
            continue;
        }
        std::printf("texture   %s %dx%d (%s)\n", t.c_str(), tx.width, tx.height, vtf::format_name(tx.format));
    }
    return failed ? 4 : 0;
}
