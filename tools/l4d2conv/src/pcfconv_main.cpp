// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// pcfconv (task 25): the game's particle systems to <out>/particles/effects.vpcf, and their
// materials' textures to <out>/textures/. Always the systems the viewer itself starts; with
// --map, also every effect_name of the map's info_particle_system entities.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "../../../source/game/cutouts.h"
#include "bsp.h"
#include "gamefs.h"
#include "kv.h"
#include "vmt.h"
#include "pcf_convert.h"
#include "vmap_writer.h"
#include "vtf.h"

namespace {

// v0.62.9 [SDK] AE_CL_CREATE_PARTICLE_EFFECT events of a model's sequences ("<effect> <how>
// <attachment>"): c1m2's tanker blast, rocket and smoke come from its models this way. Reads
// studiohdr_t's local sequences (212 bytes each) and their events (80 bytes each).
void model_effects(const std::vector<uint8_t>& b, std::vector<std::string>* out) {
    const size_t n = b.size();
    auto i32 = [&](size_t o) {
        int32_t v = 0;
        if (o + 4 <= n) std::memcpy(&v, &b[o], 4);
        return v;
    };
    auto text = [&](size_t o, size_t max) {
        std::string s;
        for (size_t k = 0; k < max && o + k < n && b[o + k]; ++k) s += static_cast<char>(b[o + k]);
        return s;
    };
    if (n < 408 || std::memcmp(b.data(), "IDST", 4) != 0) return;
    const int seqs = i32(188), first = i32(192);
    for (int s = 0; s < seqs && first > 0; ++s) {
        const size_t so = static_cast<size_t>(first) + static_cast<size_t>(s) * 212;
        const int events = i32(so + 24), eo = i32(so + 28);
        for (int e = 0; e < events && eo > 0; ++e) {
            const size_t p = so + static_cast<size_t>(eo) + static_cast<size_t>(e) * 80;
            const int name = i32(p + 76);
            if (!name || text(p + static_cast<size_t>(name), 64) != "AE_CL_CREATE_PARTICLE_EFFECT") continue;
            const std::string o = text(p + 12, 64);
            const std::string fx = o.substr(0, o.find(' '));
            if (!fx.empty()) out->push_back(fx);
        }
    }
}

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
    // v0.44: every gun's first-person muzzle flash ([Data] the weapon scripts'
    // MuzzleFlashEffect_1stPerson) and the throwables' and fire's effects ([Bin] server.dll and
    // client.dll name them): the molotov's flight, burst and ground fire, the pipe bomb's fuse,
    // light and blast, the bile jar's splash and biled infected, burning infected, and carried
    // props blowing up.
    for (const char* n : {"molotov_explosion", "molotov_groundfire", "fire_small_01", "weapon_molotov_thrown", "weapon_pipebomb",
                          "weapon_pipebomb_blinking_light", "weapon_pipebomb_fuse", "vomit_jar", "boomer_vomit_infected",
                          "burning_character", "gas_explosion_pump", "explosion_huge"})
        names.push_back(n);
    // v0.50: the special infected's effects ([Data] particles/boomer_fx, spitter_fx, smoker_fx,
    // hunter_fx, charger_fx): the vomit spray and burst, the spit in flight, its splash and the
    // acid pool, the Smoker's death cloud.
    for (const char* n : {"boomer_vomit", "boomer_explode", "spitter_projectile", "spitter_projectile_explode", "spitter_areaofdenial",
                          "smoker_smokecloud", "hunter_leap_dust", "charger_wall_impact"})
        names.push_back(n);
    // v1.0.1 [Bin] client.dll 0x1028f3d0, 0x1028f650: the Smoker's tongue, and the tongue come loose.
    for (const char* n : {"smoker_tongue", "smoker_tongue_fall", "boomer_leg_smoke", "boomer_chunk_smoke"}) names.push_back(n);
    // v0.66.0 [Bin] client.dll: the bile running down a covered survivor's view, the bile on
    // another survivor's body, and the blood under one who is down or killed.
    for (const char* n : {"boomer_vomit_screeneffect", "boomer_vomit_survivor", "blood_incapacitated", "blood_bleedout"}) names.push_back(n);
    // v0.66.0 [Data] prop_fuel_barrel's "flyingparticles": the trail of each piece thrown up.
    names.push_back("barrel_fly");
    // v0.51 [Data] particles/tank_fx: the rock's burst ([Bin] CTankRock names it). v1.0.6 what goes with it as it flies, the
    // tree trunk's, and the ground as he tears it out.
    for (const char* n : {"tank_rock_throw_impact", "tank_rock_throw_rock", "tank_rock_throw_impact_stump", "tank_rock_throw_stump",
                          "tank_rock_throw_ground_generic"})
        names.push_back(n);
    // v1.0.6 [Data] what else the infected's clips start (AE_CL_CREATE_PARTICLE_EFFECT).
    for (const char* n : {"hunter_claw", "hunter_stab", "hunter_motion_blur", "charger_motion_blur"}) names.push_back(n);
    // v0.62.8 [Bin] the laser sights (client.dll: the player's own, another survivor's) and the
    // grenade launcher's blasts (server.dll CGrenadeLauncher_Projectile).
    for (const char* n : {"weapon_laser_sight_FP", "weapon_laser_sight", "weapon_grenadelauncher", "weapon_grenadelauncher_dirt",
                          "weapon_grenadelauncher_water", "weapon_grenadelauncher_water_splash",
                          // the mounted guns
                          "weapon_muzzle_flash_50cal", "weapon_tracers_50cal", "weapon_shell_casing_50cal",
                          "weapon_muzzle_flash_minigun", "weapon_shell_casing_minigun", "minigun_overheat_smoke",
                          // v1.1.0 what every bullet draws (client.dll 0x10016190), what the special rounds do where they hit
                          // (0x102f35b0), a pipe bomb on soft ground and in water (server.dll 0x103de18d)
                          "weapon_tracers", "weapon_tracers_incendiary", "weapon_tracers_explosive", "impact_incendiary_generic",
                          "impact_explosive_ammo_world", "impact_explosive_ammo_small", "impact_explosive_ammo_large",
                          "weapon_pipebomb_dirt", "weapon_pipebomb_water", "weapon_pipebomb_water_splash",
                          // [Data] the casings that the clips of the guns in one's own hands throw out (AE_CL_CREATE_PARTICLE_BRASS)
                          "weapon_shell_casing_9mm_L4D2_fp", "weapon_shell_casing_9mm_fp", "weapon_shell_casing_desert_eagle_fp",
                          "weapon_shell_casing_rifle_L4D2_fp", "weapon_shell_casing_rifle_M60_fp", "weapon_shell_casing_rifle_fp",
                          "weapon_shell_casing_shotgun_L4D2_Orange_fp", "weapon_shell_casing_shotgun_L4D2_Red_fp"})
        names.push_back(n);
    // v1.1.0 [Bin] buckshot's blood (server.dll 0x103fee00); the blood and mud on the picture (client.dll 0x102bf810), the
    // chainsaw's as it cuts (0x102f7ff0).
    for (const char* n : {"blood_impact_infected_01_shotgun", "screen_blood_splatter", "screen_blood_splatter_melee",
                          "screen_blood_splatter_melee_blunt", "screen_mud_splatter", "blood_chainsaw_constant_fp"})
        names.push_back(n);
    gamefs::GameFS fs;
    std::string err;
    if (!fs.mount_gameinfo(game_dir, mod, &err)) {
        std::fprintf(stderr, "game filesystem: %s\n", err.c_str());
        return 2;
    }
    {
        // v0.50: every mount's files (list() replaces its output: only the last mount's were
        // seen, which left every gun but the pistol without its muzzle flash).
        std::vector<std::string> paths, one;
        for (size_t mi = 0; mi < fs.mounts().size(); ++mi) {
            fs.list(mi, &one);
            paths.insert(paths.end(), one.begin(), one.end());
        }
        for (std::string p : paths) {
            for (char& c : p) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (p.rfind("scripts/weapon_", 0) != 0 || p.find('/', 8) != std::string::npos || p.size() < 5) continue;
            std::vector<uint8_t> b;
            if (!fs.read(p, b)) continue;
            const std::string t(b.begin(), b.end());
            for (const std::string key : {"\"MuzzleFlashEffect_1stPerson\"", "\"MuzzleFlashEffect_3rdPerson\"", "\"EjectBrassEffect\""}) {  // v1.1.0 the last two
                const size_t k = t.find(key);
                if (k == std::string::npos) continue;
                const size_t q0 = t.find('"', k + key.size()), q1 = q0 == std::string::npos ? q0 : t.find('"', q0 + 1);
                if (q1 != std::string::npos && q1 > q0 + 1) names.push_back(t.substr(q0 + 1, q1 - q0 - 1));
            }
        }
    }
    // v1.1.0 every wound's own blood ([Data] scripts/damagecutout*.txt, "ParticleEffect"): until now none of them was here.
    for (int l = 0; l < cutout::kListCount; ++l) {
        std::vector<uint8_t> b;
        std::vector<cutout::Cutout> set;
        if (!fs.read(cutout::list_file(l), b) || !cutout::parse(reinterpret_cast<const char*>(b.data()), b.size(), &set)) continue;
        for (const cutout::Cutout& c : set)
            for (const std::string& p : c.particles)
                if (std::find(names.begin(), names.end(), p) == names.end()) names.push_back(p);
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
                if (e.classname.rfind("prop_dynamic", 0) == 0) {  // v0.62.9
                    std::string model;
                    for (const vmf::KeyValue& kv : e.keys)
                        if (kv.key == "model") model = kv.value;
                    static std::map<std::string, bool> seen;
                    std::vector<uint8_t> mb;
                    if (model.empty() || seen[model] || !fs.read(model, mb)) continue;
                    seen[model] = true;
                    std::vector<std::string> add;
                    model_effects(mb, &add);
                    for (const std::string& a : add) {
                        bool have = false;
                        for (const std::string& n : names) have = have || n == a;
                        if (have) continue;
                        names.push_back(a);
                        ++found;
                    }
                    continue;
                }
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
        pcfc::measure_pictures(&r.vpcf, t, ob);
        std::printf("texture   %s %dx%d (%s)\n", t.c_str(), tx.width, tx.height, vtf::format_name(tx.format));
    }
    if (!write_file(out / "particles/effects.vpcf", r.vpcf)) ++failed;
    // v0.50.1: the impact and blood decals ([Data] scripts/decals_subrect.txt): each group's
    // decals (a rectangle of a sheet texture, its scale and the scale's variation, its weight),
    // the game-material letter to group table, and the sheets' textures, as particles/decals.txt:
    //   sheet <index> <texture> <width> <height> <mode: alpha | mod2x>
    //   decal <group> <sheet> <x> <y> <w> <h> <decalscale> <variation> <weight>
    //   map <letter> <group>
    {
        std::vector<uint8_t> db;
        if (!fs.read("scripts/decals_subrect.txt", db)) {
            std::printf("decals    no scripts/decals_subrect.txt\n");
        } else {
            kv::Document d = kv::parse(std::string(db.begin(), db.end()));
            vmt::Loader vl;
            vl.fs = &fs;
            std::ostringstream o;
            std::map<std::string, int> sheet_of;  // texture -> index
            int sheets = 0, decals = 0;
            auto sheet = [&](const std::string& material, int* w, int* h) -> int {
                const vmt::Material sm = vl.load(material);
                const std::string tex = sm.basetexture();
                if (!sm.found || tex.empty()) return -1;
                auto it = sheet_of.find(tex);
                std::vector<uint8_t> vb, ob;
                vtf::Texture tx;
                if (!fs.read("materials/" + tex + ".vtf", vb) || !vtf::parse(vb, tx, &err)) return -1;
                *w = tx.width;
                *h = tx.height;
                if (it != sheet_of.end()) return it->second;
                if (!vmapw::build_vtex(tx, tex_max, ob, &err) || !write_file(out / "textures" / (tex + ".vtex"), ob)) {
                    ++failed;
                    return -1;
                }
                const int idx = sheets++;
                sheet_of[tex] = idx;
                const bool mod2x = sm.shader == "decalmodulate";
                o << "sheet " << idx << " " << tex << " " << tx.width << " " << tx.height << " " << (mod2x ? "mod2x" : "alpha") << "\n";
                std::printf("decal tex %s %dx%d (%s)\n", tex.c_str(), tx.width, tx.height, mod2x ? "modulate x2" : "alpha");
                return idx;
            };
            for (const kv::Node& g : d.root.children) {
                if (!g.is_block) continue;
                if (kv::iequals(g.key, "Models")) continue;  // decals on models: not used
                if (kv::iequals(g.key, "TranslationData")) {
                    for (const kv::Node& t : g.children)
                        if (!t.is_block && !t.key.empty() && !t.value.empty()) o << "map " << t.key[0] << " " << t.value << "\n";
                    continue;
                }
                for (const kv::Node& e : g.children) {
                    if (e.is_block) continue;
                    const std::string mname = vmt::normalize_material(e.key);
                    const vmt::Material m = vl.load(mname);
                    if (!m.found) {
                        std::printf("warning   decal %s: no material\n", mname.c_str());
                        continue;
                    }
                    auto par = [&](const char* k, const char* def) {
                        auto it = m.params.find(k);
                        return it == m.params.end() ? std::string(def) : it->second;
                    };
                    int w = 0, h = 0, x = 0, y = 0, rw = 0, rh = 0, sh = -1;
                    if (m.shader == "subrect") {
                        sh = sheet(vmt::normalize_material(par("$material", "")), &w, &h);
                        std::sscanf(par("$pos", "0 0").c_str(), "%d %d", &x, &y);
                        std::sscanf(par("$size", "0 0").c_str(), "%d %d", &rw, &rh);
                    } else {
                        sh = sheet(mname, &w, &h);
                        rw = w;
                        rh = h;
                    }
                    if (sh < 0 || rw <= 0 || rh <= 0) {
                        std::printf("warning   decal %s: no sheet texture\n", mname.c_str());
                        continue;
                    }
                    o << "decal " << g.key << " " << sh << " " << x << " " << y << " " << rw << " " << rh << " " << par("$decalscale", "1") << " "
                      << par("$decalscalevariation", "0") << " " << e.value << "\n";
                    ++decals;
                }
            }
            const std::string txt = o.str();
            if (!write_file(out / "particles/decals.txt", std::vector<uint8_t>(txt.begin(), txt.end()))) ++failed;
            std::printf("decals    %d decals on %d sheets -> particles/decals.txt\n", decals, sheets);
        }
    }
    return failed ? 4 : 0;
}
