// chrconv: converts L4D2 character models from the local install to the Vita runtime formats
// (task 14): <out>/characters/<model>.vchr, <out>/characters/<library>.vanm for every
// $includemodel animation library, and the material textures under <out>/textures/.
//
//   chrconv [--game DIR] [--out DIR] [--variants N] [--tex-max N] [--body a,b,c] model.mdl...
//
// Infected-shader materials (v0.49) become one DXT5 tint base plus their palette, coloured by the
// GPU in N variants; other materials use the
// same VTF -> .vtex conversion as maps. Nothing is written into the game install.
#include <algorithm>
#include <cctype>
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
#include "bsp.h"
#include "population.h"
#include "cutouts.h"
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
    f.close();
    if (!f) {
        // Opened but not written: almost always a full drive. Say so, with the space left, and
        // take the partial file away.
        const fs::space_info si = fs::space(p.parent_path(), ec);
        char free_mb[64] = "";
        if (!ec) std::snprintf(free_mb, sizeof free_mb, " (%.0f MB free on that drive: is it full?)", si.available / 1048576.0);
        *err = "could not finish writing " + p.string() + free_mb;
        fs::remove(p, ec);
        return false;
    }
    return true;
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

// v0.45 --survivors: a survivor's animation libraries hold about 800 sequences (10 MB), most of
// them for melee weapons, carried props and special-infected grabs the bots do not play yet.
// Keeps the gun, incapacitation, revive, heal, shove, ladder and death sequences (and what their
// layers use), so three bots fit in the Vita's memory. The kept data is the game's, unchanged.
bool survivor_keeps(const studio::Sequence& s) {
    std::string a = s.activity;
    for (char& c : a) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    if (s.label == "ragdoll") return true;
    if (a.empty()) return false;
    if (a.find("ZOOMED") != std::string::npos) return false;  // the scope view: the bots do not zoom
    // v0.62.8: and the melee weapons' third-person sets ([Data] scripts/melee/*.txt "activity_*":
    // _BAT, _AXE, _FRYINGPAN, _GUITAR, _KATANA), so another player's melee is held as it is;
    // and the gas can and cola being poured or placed (ACT_TERROR_USE_GAS_CAN, _USE_COLA).
    static const char* const kGun[] = {"PISTOL", "ELITES", "SMG", "RIFLE", "SHOTGUN", "_M4", "M3S90", "XM1014", "SNIPER"};
    static const char* const kMelee[] = {"_BAT", "_AXE", "_FRYINGPAN", "_GUITAR", "_KATANA"};  // every set the scripts name
    for (const char* m : kMelee) {
        const size_t at = a.rfind(m);
        if (at != std::string::npos && at + strlen(m) == a.size() && a.rfind("ACT_MELEE_", 0) != 0) return true;
    }
    if (a == "ACT_TERROR_USE_GAS_CAN" || a == "ACT_TERROR_USE_COLA") return true;
    if (a == "ACT_IDLE_MINIGUN") return true;  // v0.62.8 at a mounted gun
    const bool gun = std::any_of(std::begin(kGun), std::end(kGun), [&](const char* k) { return a.find(k) != std::string::npos; });
    if (gun && a.find("MELEE_") == std::string::npos) return true;
    static const char* const kKeep[] = {"ACT_DIE", "ACT_IDLE_INCAP", "ACT_CLIMB_", "ACT_FALL", "ACT_TERROR_INCAP_",
                                        "ACT_TERROR_REVIVE_FROM_DEATH", "ACT_TERROR_HEAL_", "ACT_TERROR_CROUCH_HEAL_",
                                        "ACT_TERROR_USE_DEFIBRILLATOR", "ACT_TERROR_CROUCH_USE_DEFIBRILLATOR",
                                        "ACT_TERROR_DEFIBRILLATOR_SHOCK", "ACT_TERROR_SHOVED_", "ACT_TERROR_FLINCH",
                                        "ACT_TERROR_JUMP_LANDING", "ACT_TERROR_IDLE_LADDER", "ACT_TERROR_FALL",
                                        "ACT_TERROR_DIE_FROM_STAND", "ACT_TERROR_FIDGET", "ACT_TERROR_ITEM_PICKUP",
                                        "ACT_PUSH", "ACT_TERROR_USE_PILLS", "ACT_MELEE_SHOVE_",
                                        // v0.51.1: held by a special, thrown by a Tank or a Charger (the
                                        // survivor seen in third person, and the bots).
                                        "ACT_IDLE_POUNCED", "ACT_TERROR_POUNCED_TO_STAND", "ACT_TERROR_DRAGGING_FROM_TONGUE",
                                        "ACT_TERROR_CHOKING_TONGUE_GROUND", "ACT_TERROR_STANDING_CHOKE_FROM_TONGUE",
                                        "ACT_TERROR_HANGING_FROM_TONGUE", "ACT_TERROR_IDLE_FALL_FROM_TONGUE", "ACT_TERROR_JOCKEY_RIDDEN",
                                        "ACT_TERROR_CARRIED", "ACT_TERROR_CHARGER_", "ACT_TERROR_HIT_BY_", "ACT_TERROR_CHARGERHIT_",
                                        "ACT_TERROR_IDLE_FALL_FROM_", "ACT_TERROR_TANKPUNCH_LAND", "ACT_TERROR_TANKROCK_TO_STAND"};
    return std::any_of(std::begin(kKeep), std::end(kKeep), [&](const char* k) { return a.rfind(k, 0) == 0; });
}

void filter_library(studio::Library* lib) {
    const size_t n = lib->sequences.size();
    std::vector<char> keep(n, 0);
    for (size_t i = 0; i < n; ++i) keep[i] = survivor_keeps(lib->sequences[i]) ? 1 : 0;
    for (bool grew = true; grew;) {  // what kept sequences' layers play is kept too
        grew = false;
        for (size_t i = 0; i < n; ++i)
            if (keep[i])
                for (const studio::Sequence::Layer& l : lib->sequences[i].layers)
                    if (l.sequence >= 0 && static_cast<size_t>(l.sequence) < n && !keep[static_cast<size_t>(l.sequence)]) {
                        keep[static_cast<size_t>(l.sequence)] = 1;
                        grew = true;
                    }
    }
    std::vector<int> seq_map(n, -1), anim_map(lib->anims.size(), -1);
    std::vector<studio::Sequence> seqs;
    std::vector<studio::Animation> anims;
    for (size_t i = 0; i < n; ++i) {
        if (!keep[i]) continue;
        seq_map[i] = static_cast<int>(seqs.size());
        seqs.push_back(lib->sequences[i]);
    }
    for (studio::Sequence& s : seqs) {
        for (int& a : s.anims) {
            if (a < 0 || static_cast<size_t>(a) >= anim_map.size()) continue;
            if (anim_map[static_cast<size_t>(a)] < 0) {
                anim_map[static_cast<size_t>(a)] = static_cast<int>(anims.size());
                anims.push_back(std::move(lib->anims[static_cast<size_t>(a)]));
            }
            a = anim_map[static_cast<size_t>(a)];
        }
        for (studio::Sequence::Layer& l : s.layers)
            l.sequence = l.sequence >= 0 && static_cast<size_t>(l.sequence) < n ? seq_map[static_cast<size_t>(l.sequence)] : -1;
    }
    lib->sequences = std::move(seqs);
    lib->anims = std::move(anims);
}

void usage() {
    std::fprintf(stderr,
                 "usage: chrconv [--game DIR] [--out DIR] [--variants N] [--tex-max N] [--body a,b,..] [--dir NAME] model.mdl...\n"
                 "  --game DIR      Left 4 Dead 2 install (default %s)\n"
                 "  --out DIR       output root (default %s)\n"
                 "  --variants N    Infected-shader colour variants per material (default 4)\n"
                 "  --tex-max N     largest texture side (default 512)\n"
                 "  --body a,b,..   sub-model per body part (default 0 for every part)\n"
                 "  --dir NAME      output folder under the root (default characters; weapons for viewmodels)\n"
                 "  --map NAME      also every animated prop_dynamic model of the map (use with --dir props)\n"
                 "  --population    also every common infected model scripts/population.txt names\n"
                 "  --survivors     also the eight survivors' models (for the bots), keeping the gun,\n"
                 "                  incap, revive, heal, shove, ladder and death animations\n"
                 "  --weapons view  also every weapon and melee script's viewmodel and survivor arms; copies the\n"
                 "                  scripts to <out>/scripts/ with an index (scripts/weapons.txt)\n"
                 "  --weapons world also every weapon and melee script's world model, and with --map the map's\n"
                 "                  ammo pile models (use with --dir pickups)\n",
                 L4D2CONV_DEFAULT_GAME_DIR, L4D2CONV_DEFAULT_OUT_DIR);
}

}  // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
    std::setvbuf(stdout, nullptr, _IONBF, 0);  // the converter window shows each line as it comes
#endif
    std::string game = L4D2CONV_DEFAULT_GAME_DIR, out_dir = L4D2CONV_DEFAULT_OUT_DIR;
    std::string sub_dir = "characters";
    int failures_maps = 0;
    bool population = false;
    bool survivors = false;  // v0.45
    std::string weapons_mode;  // v0.44: "view" or "world"
    int variants = 4, tex_max = 512;
    std::vector<int> body;
    std::vector<std::string> models, maps;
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
        } else if (a == "--population") {
            population = true;
        } else if (a == "--survivors") {
            survivors = true;
        } else if (a == "--weapons") {
            weapons_mode = next();
            if (weapons_mode != "view" && weapons_mode != "world") {
                usage();
                return 2;
            }
        } else if (a == "--map") {
            maps.push_back(next());
        } else if (a == "-h" || a == "--help") {
            usage();
            return 0;
        } else if (!a.empty() && a[0] == '-') {
            usage();
            return 2;
        } else models.push_back(a);
    }
    if (models.empty() && maps.empty() && !population && !survivors && weapons_mode.empty()) {
        usage();
        return 2;
    }
    gamefs::GameFS gfs;
    std::string err;
    if (!gfs.mount_gameinfo(game, "left4dead2", &err)) {
        std::fprintf(stderr, "cannot mount %s: %s\n", game.c_str(), err.c_str());
        return 1;
    }
    // v0.43 --population: every common infected model scripts/population.txt names ([Data]
    // models/infected/<name>.mdl), so each map's own commons can be drawn.
    if (population) {
        std::vector<uint8_t> pb;
        population::Table pt;
        if (!gfs.read("scripts/population.txt", pb) || !pt.load(reinterpret_cast<const char*>(pb.data()), pb.size())) {
            std::fprintf(stderr, "scripts/population.txt not found or empty\n");
            ++failures_maps;
        } else {
            std::set<std::string> names;
            for (size_t i = 0; i < pt.count(); ++i)
                for (const population::Entry& e : pt.set(static_cast<int>(i)).entries) names.insert(e.model);
            int found = 0;
            for (const std::string& n : names) {
                const std::string path = "models/infected/" + n + ".mdl";
                if (!gfs.exists(path)) {
                    std::printf("population: %s has no %s; skipped\n", n.c_str(), path.c_str());
                    continue;
                }
                models.push_back(path);
                ++found;
            }
            std::printf("population: %zu sets, %d common models\n", pt.count(), found);
        }
        // v0.50.2 [Data] scripts/damagecutout*.txt: every wound model and limb gib they name.
        std::set<std::string> cut_models;
        for (int l = 0; l < cutout::kListCount; ++l) {
            std::vector<uint8_t> cb;
            std::vector<cutout::Cutout> cs;
            if (!gfs.read(cutout::list_file(l), cb) || !cutout::parse(reinterpret_cast<const char*>(cb.data()), cb.size(), &cs)) {
                std::printf("cutouts: no %s\n", cutout::list_file(l));
                continue;
            }
            for (const cutout::Cutout& c : cs) {
                cut_models.insert("models/infected/" + c.model + ".mdl");
                for (const std::string& g : c.gibs) {
                    const std::string a = "models/infected/limbs/" + g + ".mdl", b = "models/infected/" + g + ".mdl";
                    cut_models.insert(gfs.exists(a) ? a : b);
                }
            }
        }
        int cut_found = 0;
        for (std::string m : cut_models) {
            std::transform(m.begin(), m.end(), m.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
            if (!gfs.exists(m)) {
                std::printf("cutouts: no %s; skipped\n", m.c_str());
                continue;
            }
            models.push_back(m);
            ++cut_found;
        }
        std::printf("cutouts: %d wound and gib models\n", cut_found);
    }
    // v0.45 --survivors: [Data] models/survivors/survivor_<name>.mdl, the L4D2 four and the L4D1
    // four (missions' "survivor_set" picks which set a campaign uses).
    std::set<std::string> survivor_models;
    if (survivors) {
        static const char* const kNames[] = {"gambler", "producer", "coach", "mechanic", "namvet", "teenangst", "biker", "manager"};
        for (const char* n : kNames) {
            const std::string path = std::string("models/survivors/survivor_") + n + ".mdl";
            if (!gfs.exists(path)) {
                std::printf("survivors: no %s; skipped\n", path.c_str());
                continue;
            }
            models.push_back(path);
            survivor_models.insert(path);
        }
    }
    // v0.44 --weapons: [Data] every scripts/weapon_*.txt and scripts/melee/*.txt the game has.
    // "viewmodel" and the CharacterViewmodelAddon arms are the first-person models; "playermodel"
    // is the one lying in the world (and the carried props' own models: w_cola, gascan001a, ...).
    std::set<std::string> weapon_models;
    if (!weapons_mode.empty()) {
        std::set<std::string> scripts;
        for (size_t mi = 0; mi < gfs.mounts().size(); ++mi) {
            std::vector<std::string> paths;
            gfs.list(mi, &paths);
            for (std::string p : paths) {
                p = lower(p);
                const bool weapon = p.rfind("scripts/weapon_", 0) == 0 && p.find('/', 8) == std::string::npos;
                const bool melee = p.rfind("scripts/melee/", 0) == 0 && p.find('/', 14) == std::string::npos;
                if ((weapon || melee) && p.size() > 4 && p.compare(p.size() - 4, 4, ".txt") == 0) scripts.insert(p);
            }
        }
        std::string index;
        int copied = 0;
        for (const std::string& sp : scripts) {
            std::vector<uint8_t> tb;
            if (!gfs.read(sp, tb)) continue;
            const std::string text(tb.begin(), tb.end());
            // Quoted tokens in order: "key" "value" pairs, and the arms block's names.
            std::vector<std::string> tok;
            for (size_t i = 0; i < text.size(); ++i) {
                if (text[i] == '/' && i + 1 < text.size() && text[i + 1] == '/') {
                    while (i < text.size() && text[i] != '\n') ++i;
                    continue;
                }
                if (text[i] != '"') continue;
                const size_t j = text.find('"', i + 1);
                if (j == std::string::npos) break;
                tok.push_back(text.substr(i + 1, j - i - 1));
                i = j;
            }
            for (size_t i = 0; i + 1 < tok.size(); ++i) {
                const std::string key = lower(tok[i]);
                std::string val = lower(tok[i + 1]);
                for (char& c : val)
                    if (c == '\\') c = '/';
                if (val.size() < 5 || val.compare(val.size() - 4, 4, ".mdl") != 0) continue;
                const bool view = key.rfind("viewmodel", 0) == 0 || val.rfind("models/weapons/arms/", 0) == 0;
                const bool world = key.rfind("playermodel", 0) == 0 || key == "worldmodel";
                if ((weapons_mode == "view" && view) || (weapons_mode == "world" && world)) weapon_models.insert(val);
            }
            if (weapons_mode == "view") {
                std::string err2;
                if (write_file(fs::path(out_dir) / sp, tb, &err2)) {
                    ++copied;
                    index += sp.substr(8, sp.size() - 12) + "\n";  // "weapon_rifle", "melee/fireaxe"
                } else {
                    std::fprintf(stderr, "%s: %s\n", sp.c_str(), err2.c_str());
                    ++failures_maps;
                }
            }
        }
        if (weapons_mode == "view") {
            std::string err2;
            if (!write_file(fs::path(out_dir) / "scripts/weapons.txt", std::vector<uint8_t>(index.begin(), index.end()), &err2)) {
                std::fprintf(stderr, "scripts/weapons.txt: %s\n", err2.c_str());
                ++failures_maps;
            }
        }
        // v0.44: a deployed upgrade pack's box ([Bin] server.dll names the models).
        if (weapons_mode == "world")
            for (const char* m : {"models/props/terror/incendiary_ammo.mdl", "models/props/terror/exploding_ammo.mdl",
                                  "models/w_models/Weapons/w_laser_sights.mdl", "models/w_models/weapons/w_HE_grenade.mdl"}) weapon_models.insert(m);
        int found = 0;
        for (const std::string& wm : weapon_models) {
            if (!gfs.exists(wm)) {
                std::printf("weapons: no %s; skipped\n", wm.c_str());
                continue;
            }
            models.push_back(wm);
            ++found;
        }
        std::printf("weapons: %zu scripts%s, %d %s models\n", scripts.size(), copied ? " (copied)" : "", found,
                    weapons_mode == "view" ? "viewmodel and arms" : "world");
    }
    // v0.43 --map: the map's animated prop_dynamic models ([SDK] a "DefaultAnim", or named by a
    // SetAnimation / SetDefaultAnimation output), with the map's lump patches applied.
    {
        std::set<std::string> seen;
        for (const std::string& mname : maps) {
            std::vector<uint8_t> bb;
            std::string src;
            if (!gfs.read("maps/" + mname + ".bsp", bb, &src)) {
                std::fprintf(stderr, "maps/%s.bsp not found\n", mname.c_str());
                ++failures_maps;
                continue;
            }
            std::vector<bsp::LumpFile> patches;
            for (int n = 0; n < 128; ++n) {
                std::vector<uint8_t> lb;
                bsp::LumpFile lf;
                std::string lerr;
                if (gfs.read("maps/" + mname + "_l_" + std::to_string(n) + ".lmp", lb) && bsp::parse_lump_file(lb, &lf, &lerr))
                    patches.push_back(std::move(lf));
            }
            try {
                const bsp::Map bm = bsp::load_memory(bb, src, &patches);
                const std::vector<vmf::Entity> ents = bsp::parse_entities(bm.entities);
                std::set<std::string> targets;  // lower-case names given SetAnimation
                for (const vmf::Entity& e : ents)
                    for (const vmf::KeyValue& kv : e.keys) {
                        std::string v = kv.value;
                        for (char& c : v)
                            if (c == 0x1b) c = ',';
                        const size_t c1 = v.find(',');
                        if (c1 == std::string::npos) continue;
                        const size_t c2 = v.find(',', c1 + 1);
                        const std::string input = lower(v.substr(c1 + 1, c2 == std::string::npos ? std::string::npos : c2 - c1 - 1));
                        if (input == "setanimation" || input == "setdefaultanimation" || input == "setanimationnoreset")
                            targets.insert(lower(v.substr(0, c1)));
                    }
                int found = 0;
                if (weapons_mode == "world") {
                    // v0.44: the map's ammo piles ([Data] weapon_ammo_spawn's own "model").
                    for (const vmf::Entity& e : ents) {
                        if (e.classname != "weapon_ammo_spawn") continue;
                        std::string model = lower(std::string(e.get("model")));
                        for (char& c : model)
                            if (c == '\\') c = '/';
                        if (model.empty() || weapon_models.count(model) || !seen.insert(model).second || !gfs.exists(model)) continue;
                        models.push_back(model);
                        ++found;
                    }
                    std::printf("map %s: %d ammo pile models\n", mname.c_str(), found);
                    continue;
                }
                for (const vmf::Entity& e : ents) {
                    // v0.62.8 the mounted guns: posed by whoever aims them.
                    const bool mounted = e.classname == "prop_mounted_machine_gun" || e.classname.rfind("prop_minigun", 0) == 0;
                    if (!mounted && e.classname != "prop_dynamic" && e.classname != "prop_dynamic_override") continue;
                    const std::string tn = lower(std::string(e.get("targetname")));
                    bool want = mounted || !e.get("DefaultAnim").empty() || (!tn.empty() && targets.count(tn));
                    for (const std::string& t : targets)  // trailing-* wildcards
                        if (!want && !tn.empty() && !t.empty() && t.back() == '*' && tn.compare(0, t.size() - 1, t, 0, t.size() - 1) == 0) want = true;
                    if (!want) continue;
                    std::string model = lower(std::string(e.get("model")));
                    for (char& c : model)
                        if (c == '\\') c = '/';
                    if (model.empty() || !seen.insert(model).second) continue;
                    models.push_back(model);
                    ++found;
                }
                std::printf("map %s: %d animated prop models\n", mname.c_str(), found);
            } catch (const std::exception& ex) {
                std::fprintf(stderr, "%s: %s\n", src.c_str(), ex.what());
                ++failures_maps;
            }
        }
    }
    vmt::Loader loader{&gfs};
    std::set<std::string> libs_done, textures_done;
    int failures = 0;

    for (const std::string& model_path : models) {
        const auto t0 = std::chrono::steady_clock::now();
        mdl::Model m;
        // v0.50.2 [Obs] a common infected wears one of its model's heads and upper bodies,
        // different from one to the next: keep every sub-model, the game picks at spawn.
        std::vector<int> every_sub(8, -1);
        const bool common = body.empty() && model_path.find("infected/common_") != std::string::npos;
        if (!mdl::load(gfs, model_path, &m, &err, 0, common ? &every_sub : body.empty() ? nullptr : &body)) {
            std::fprintf(stderr, "%s: %s\n", model_path.c_str(), err.c_str());
            ++failures;
            continue;
        }
        // [SDK] eyes take the iris texture by projection, not by their mesh coordinates.
        if (const int ne = mdl::eyeball_uvs(&m)) std::printf("  eyes: %zu eyeballs, %d vertices given iris coordinates\n", m.eyeballs.size(), ne);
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
            if (survivor_models.count(lower(model_path))) filter_library(&lib);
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
                if (vm.shader == "eyerefract") {
                    // [SDK] EyeRefract draws $Iris (the whole eye: white and iris) on the
                    // projected coordinates (mdl::eyeball_uvs); [Ours] its cornea, reflection
                    // and ambient occlusion are not drawn.
                    auto ir = vm.params.find("$iris");
                    if (ir != vm.params.end()) cm.texture = vmt::normalize_texture(ir->second);
                }
                if (vm.alphatest()) cm.flags |= vchrfmt::VCHRM_ALPHATEST;
                if (vm.translucent()) cm.flags |= vchrfmt::VCHRM_TRANSLUCENT;
                if (cm.texture.empty()) {
                    // Not an error: the game has helper models drawn with no texture (see
                    // VCHRM_NODRAW); their meshes are left undrawn.
                    cm.flags |= vchrfmt::VCHRM_NODRAW;
                    std::printf("  material %-55s %-18s (no base texture: not drawn)\n", mat_name.empty() ? "(none)" : mat_name.c_str(), vm.shader.c_str());
                } else if (infmat::is_infected(vm)) {
                    // v0.49: one tint base per texture plus the palette; the GPU colours each
                    // variant (source/shared/infected_tint.h).
                    cm.flags |= vchrfmt::VCHRM_TINTED;
                    infmat::Palette pal;
                    infmat::Image base;
                    const std::string src_tex = cm.texture;
                    cm.texture = src_tex + "_tintbase";
                    if (!infmat::load_palette(gfs, vm, &pal, &err)) {
                        std::fprintf(stderr, "  palette for %s: %s\n", mat_name.c_str(), err.c_str());
                        ++failures;
                    } else {
                        cm.palette = pal.name;
                        if (!textures_done.count(pal.name)) {
                            textures_done.insert(pal.name);
                            std::vector<uint8_t> vt;
                            if (!vmapw::build_vtex_rgba(pal.img.w, pal.img.h, pal.img.rgba, vt) ||
                                !write_file(fs::path(out_dir) / "textures" / (pal.name + ".vtex"), vt, &err)) {
                                std::fprintf(stderr, "  palette %s: %s\n", pal.name.c_str(), err.c_str());
                                ++failures;
                            }
                        }
                    }
                    if (textures_done.count(cm.texture)) {
                        // written already (another model shares it)
                    } else if (infmat::load_texture(gfs, src_tex, tex_max, &base, &err)) {
                        textures_done.insert(cm.texture);
                        std::vector<uint8_t> vt;
                        if (!chrw::build_vtex_dxt5(infmat::mip_chain(infmat::tint_base(base)), vt, &err) ||
                            !write_file(fs::path(out_dir) / "textures" / (cm.texture + ".vtex"), vt, &err)) {
                            std::fprintf(stderr, "  texture %s: %s\n", cm.texture.c_str(), err.c_str());
                            ++failures;
                        }
                    } else {
                        std::fprintf(stderr, "  texture %s: %s\n", src_tex.c_str(), err.c_str());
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
                if (!(cm.flags & vchrfmt::VCHRM_NODRAW))
                std::printf("  material %-55s %-18s %s%s\n", mat_name.c_str(), vm.shader.c_str(), cm.texture.c_str(),
                            (cm.flags & vchrfmt::VCHRM_TINTED) ? " (tinted by the GPU)" : "");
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
    return (failures || failures_maps) ? 1 : 0;
}
