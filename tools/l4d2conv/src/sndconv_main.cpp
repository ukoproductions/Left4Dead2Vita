// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// sndconv (task 26): the game's sound scripts and their waves to <out>/sound/sounds.vsnd. Always
// the sounds the viewer itself plays; with --map, also every sound the map's ambient_generic
// entities name (their "message": a script name or a wave path).
#include <cctype>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "bsp.h"
#include "kv.h"
#include <functional>
#include <map>
#include <set>
#include "breakmodels.h"
#include "gamefs.h"
#include "phy.h"
#include "preview.h"
#include "faces.h"
#include "sound_convert.h"
#include "vmap_format.h"
#include "vsnd_format.h"

int main(int argc, char** argv) {
#ifdef _WIN32
    std::setvbuf(stdout, nullptr, _IONBF, 0);  // the converter window shows each line as it comes
#endif
    std::string out_dir = L4D2CONV_DEFAULT_OUT_DIR, game_dir, mod = "left4dead2";
    if (const char* e = std::getenv("L4D2_GAME_DIR")) game_dir = e;
    if (game_dir.empty()) game_dir = L4D2CONV_DEFAULT_GAME_DIR;
    std::vector<std::string> names, maps;
    std::string first_bank;    // v0.62.8 the first bank, when not in OUTDIR (--second-only)
    bool talk_only = false;    // v0.63.0 just scripts/talker, scenes/lines.txt and scenes/faces.vfsc
    bool extra = false;        // v0.66.0 that and sound/extra.vsnd: what banks made before it lack
    bool second_only = false;  // v0.62.8 just sound/sounds2.vsnd, for a bank made before it
    bool steps_only = false;   // v0.65.0 just sound/footsteps.vsnd, for banks made before it
    bool calm_only = false;    // v0.66.0 just sound/atmosphere.vsnd: the quiet music between fights
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&]() { return i + 1 < argc ? std::string(argv[++i]) : std::string(); };
        if (a == "-o") out_dir = next();
        else if (a == "--game-dir") game_dir = next();
        else if (a == "--mod") mod = next();
        else if (a == "--map") maps.push_back(next());
        else if (a == "--second-only") second_only = true;
        else if (a == "--footsteps-only") steps_only = true;
        else if (a == "--talk-only") talk_only = true;
        else if (a == "--dialogue-only") talk_only = extra = true;
        else if (a == "--atmosphere-only") calm_only = true;
        else if (a == "--first") first_bank = next();
        else if (!a.empty() && a[0] == '-') {
            std::fprintf(stderr, "usage: sndconv [--game-dir DIR] [--mod NAME] [-o OUTDIR] [--map NAME]... [--talk-only] [--dialogue-only] [--footsteps-only] [--atmosphere-only] [--second-only [--first sounds.vsnd]] [sound...]\n");
            return 1;
        } else names.push_back(a);
    }
    // The game's own sounds (vsnd::kGameSounds).
    for (const char* n : vsnd::kGameSounds) names.push_back(n);
    gamefs::GameFS fs;
    std::string err;
    if (!fs.mount_gameinfo(game_dir, mod, &err)) {
        std::fprintf(stderr, "game filesystem: %s\n", err.c_str());
        return 2;
    }
    // What a bank already has, by name, lower case (none: false).
    auto in_bank = [](const std::filesystem::path& fp, std::set<std::string>* seen) {
        std::ifstream ff(fp, std::ios::binary);
        vsnd::Header fh{};
        if (!ff.read(reinterpret_cast<char*>(&fh), sizeof fh) || std::memcmp(fh.magic, vsnd::kMagic, 4) != 0 || fh.version != vsnd::kVersion) return false;
        std::vector<char> st(fh.strings.count);
        std::vector<vsnd::Script> sc(fh.scripts.count);
        ff.seekg(fh.strings.offset);
        ff.read(st.data(), static_cast<std::streamsize>(st.size()));
        ff.seekg(fh.scripts.offset);
        ff.read(reinterpret_cast<char*>(sc.data()), static_cast<std::streamsize>(sc.size() * sizeof(vsnd::Script)));
        for (const vsnd::Script& x : sc)
            if (ff && x.name < st.size()) {
                std::string n(st.data() + x.name, strnlen(st.data() + x.name, st.size() - x.name));
                seen->insert(n.substr(0, n.find('@')));
            }
        return true;
    };
    // v0.66.0 [Data] the music between fights, one piece for the calm and one for the unease of each
    // campaign: a bank of its own, which the game does without when it is not there.
    auto is_calm = [](std::string k) {
        for (char& c : k) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return k.rfind("event.dangeratmosphere", 0) == 0 || k.rfind("event.safeatmosphere", 0) == 0;
    };
    // v0.66.0 sound/music.txt: how the pieces of music follow each other (source/game/music.h).
    std::vector<std::string> pieces;
    auto write_music = [&]() -> bool {
        std::string text;
        if (!sndc::music_table(fs, &text, &pieces, &err)) {
            std::fprintf(stderr, "sndconv: music: %s\n", err.c_str());
            return false;
        }
        const std::filesystem::path p = std::filesystem::path(out_dir) / "sound/music.txt";
        std::filesystem::create_directories(p.parent_path());
        std::ofstream f(p, std::ios::binary);
        f << text;
        f.close();
        if (!f) {
            std::fprintf(stderr, "error     could not write sound/music.txt. Is the drive full?\n");
            return false;
        }
        std::printf("music     %zu pieces -> sound/music.txt\n", pieces.size());
        return true;
    };
    // v0.62.8 the second bank, sound/sounds2.vsnd: every sound of the game's own script files
    // (the Special Infected, Witch and Tank, the music, players, doors, the world and the HUD),
    // which the game names in its code. The game reads both; what is in the first wins.
    auto write_second = [&]() -> bool {
        static const char* const kFiles[] = {
            "scripts/game_sounds_infected_common.txt", "scripts/game_sounds_infected_special.txt", "scripts/game_sounds_terror.txt",
            "scripts/game_sounds_terror_dlc1.txt", "scripts/game_sounds_player.txt", "scripts/game_sounds_music.txt",
            "scripts/game_sounds_music_dlc1.txt", "scripts/game_sounds_music_dlc2.txt", "scripts/game_sounds_music_dlc3.txt",
            "scripts/game_sounds_music_waterfront.txt", "scripts/game_sounds_music_lighthouse.txt", "scripts/game_sounds_doors.txt",
            "scripts/game_sounds.txt", "scripts/game_sounds_world.txt", "scripts/game_sounds_world_dlc1.txt",
            "scripts/game_sounds_world_dlc3.txt", "scripts/game_sounds_world_patch.txt"};
        std::vector<std::string> all;
        std::set<std::string> seen;
        // What the first bank has is left out; so are the campaigns' quiet tracks between fights
        // (about 1 GB: sound/atmosphere.vsnd, write_calm).
        const std::filesystem::path fp = first_bank.empty() ? std::filesystem::path(out_dir) / "sound/sounds.vsnd" : std::filesystem::path(first_bank);
        if (!in_bank(fp, &seen)) std::printf("warning   %s not found: sounds2.vsnd repeats what it has\n", fp.string().c_str());
        for (const char* fn : kFiles) {
            std::vector<uint8_t> b;
            if (!fs.read(fn, b)) continue;
            try {
                const kv::Document d = kv::parse(std::string(b.begin(), b.end()));
                for (const kv::Node& n : d.root.children) {
                    std::string k(n.key);
                    for (char& c : k) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    if (n.is_block && !k.empty() && !is_calm(k) && seen.insert(k).second) all.emplace_back(n.key);
                }
            } catch (const std::exception& e) {
                std::printf("warning   %s: %s\n", fn, e.what());
            }
        }
        sndc::Result r;
        if (!sndc::convert(fs, all, &r, &err)) {
            std::fprintf(stderr, "sndconv: %s\n", err.c_str());
            return false;
        }
        for (const std::string& w : r.warnings) std::printf("warning   %s\n", w.c_str());
        const std::filesystem::path p = std::filesystem::path(out_dir) / "sound/sounds2.vsnd";
        std::filesystem::create_directories(p.parent_path());
        std::ofstream f(p, std::ios::binary);
        r.write(f);
        f.close();
        if (!f) {
            std::error_code ec;
            std::filesystem::remove(p, ec);
            std::fprintf(stderr, "error     could not finish writing sound/sounds2.vsnd. Is the drive full?\n");
            return false;
        }
        std::printf("sounds 2  %d scripts, %d waves, %.1f MB of samples -> sound/sounds2.vsnd\n", r.scripts, r.waves, r.sample_bytes / 1048576.0);
        return true;
    };
    // v0.65.0 the third bank, sound/footsteps.vsnd: [Data] every script named
    // "...RunLeft/RunRight/WalkLeft/WalkRight" in the manifest's files: each class's steps on each
    // surface ("Survivor.Concrete.RunLeft") and the surfaces' own.
    auto write_steps = [&]() -> bool {
        std::vector<std::string> files, all;
        std::vector<uint8_t> mb;
        if (fs.read("scripts/game_sounds_manifest.txt", mb)) {
            try {
                const kv::Document d = kv::parse(std::string(mb.begin(), mb.end()));
                for (const kv::Node& top : d.root.children)
                    for (const kv::Node& f : top.children)
                        if (!f.is_block && (kv::iequals(f.key, "precache_file") || kv::iequals(f.key, "preload_file"))) files.emplace_back(f.value);
            } catch (const std::exception& e) {
                std::printf("warning   scripts/game_sounds_manifest.txt: %s\n", e.what());
            }
        }
        // [Data] and the cry of a survivor falling to their death, in each one's own voice.
        all.push_back("Player.Fall");
        std::set<std::string> seen;
        for (const std::string& fn : files) {
            std::vector<uint8_t> b;
            if (!fs.read(fn, b)) continue;
            try {
                const kv::Document d = kv::parse(std::string(b.begin(), b.end()));
                for (const kv::Node& n : d.root.children) {
                    std::string k(n.key);
                    for (char& c : k) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    if (!n.is_block || k.size() < 8) continue;
                    static const char* const kEnds[] = {"runleft", "runright", "walkleft", "walkright"};
                    bool step = false;
                    for (const char* e : kEnds) step |= k.size() >= std::strlen(e) && k.compare(k.size() - std::strlen(e), std::string::npos, e) == 0;
                    if (step && seen.insert(k).second) all.emplace_back(n.key);
                }
            } catch (const std::exception& e) {
                std::printf("warning   %s: %s\n", fn.c_str(), e.what());
            }
        }
        sndc::Result r;
        if (!sndc::convert(fs, all, &r, &err)) {
            std::fprintf(stderr, "sndconv: footsteps: %s\n", err.c_str());
            return false;
        }
        for (const std::string& w : r.warnings) std::printf("warning   %s\n", w.c_str());
        const std::filesystem::path p = std::filesystem::path(out_dir) / "sound/footsteps.vsnd";
        std::filesystem::create_directories(p.parent_path());
        std::ofstream f(p, std::ios::binary);
        r.write(f);
        f.close();
        if (!f) {
            std::error_code ec;
            std::filesystem::remove(p, ec);
            std::fprintf(stderr, "error     could not finish writing sound/footsteps.vsnd. Is the drive full?\n");
            return false;
        }
        std::printf("footsteps %d scripts, %d waves, %.1f MB of samples -> sound/footsteps.vsnd\n", r.scripts, r.waves, r.sample_bytes / 1048576.0);
        return true;
    };
    // v0.66.0 sound/atmosphere.vsnd: the quiet music (is_calm).
    auto write_calm = [&]() -> bool {
        std::vector<std::string> all;
        if (pieces.empty() && !write_music()) return false;
        for (const std::string& n : pieces)
            if (is_calm(n)) all.push_back(n);
        sndc::Result r;
        std::printf("waves     reading the quiet music of %zu pieces (about 1 GB)\n", all.size());
        if (!sndc::convert(fs, all, &r, &err)) {
            std::fprintf(stderr, "sndconv: %s\n", err.c_str());
            return false;
        }
        for (const std::string& w : r.warnings) std::printf("warning   %s\n", w.c_str());
        const std::filesystem::path p = std::filesystem::path(out_dir) / "sound/atmosphere.vsnd";
        std::ofstream f(p, std::ios::binary);
        r.write(f);
        f.close();
        if (!f) {
            std::error_code ec;
            std::filesystem::remove(p, ec);
            std::fprintf(stderr, "error     could not finish writing sound/atmosphere.vsnd (%.0f MB). Is the drive full?\n", r.sample_bytes / 1048576.0);
            return false;
        }
        std::printf("quiet     %d scripts, %d waves, %.1f MB of samples -> sound/atmosphere.vsnd\n", r.scripts, r.waves, r.sample_bytes / 1048576.0);
        return true;
    };
    // v0.66.0 sound/extra.vsnd: those of `wanted` that neither of the first two banks has (the maps'
    // scenes and the radio voices in banks made before it).
    auto write_extra = [&](const std::vector<std::string>& wanted) -> bool {
        std::set<std::string> have;
        const std::filesystem::path dir = std::filesystem::path(out_dir) / "sound";
        if (!in_bank(first_bank.empty() ? dir / "sounds.vsnd" : std::filesystem::path(first_bank), &have))
            std::printf("warning   sound/sounds.vsnd not found: sound/extra.vsnd repeats what it has\n");
        in_bank(dir / "sounds2.vsnd", &have);
        std::vector<std::string> all;
        for (const std::string& n : wanted) {
            std::string k(n);
            for (char& c : k) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (have.insert(k).second) all.push_back(n);
        }
        const std::filesystem::path p = dir / "extra.vsnd";
        std::error_code ec;
        if (all.empty()) {
            std::filesystem::remove(p, ec);
            return true;
        }
        sndc::Result r;
        if (!sndc::convert(fs, all, &r, &err)) {
            std::fprintf(stderr, "sndconv: %s\n", err.c_str());
            return false;
        }
        for (const std::string& w : r.warnings) std::printf("warning   %s\n", w.c_str());
        std::filesystem::create_directories(dir);
        std::ofstream f(p, std::ios::binary);
        r.write(f);
        f.close();
        if (!f) {
            std::filesystem::remove(p, ec);
            std::fprintf(stderr, "error     could not finish writing sound/extra.vsnd. Is the drive full?\n");
            return false;
        }
        std::printf("sounds 3  %d scripts, %d waves, %.1f MB of samples -> sound/extra.vsnd\n", r.scripts, r.waves, r.sample_bytes / 1048576.0);
        return true;
    };
    if (steps_only) return write_steps() ? 0 : 4;
    if (second_only) return write_second() ? 0 : 4;
    if (calm_only) return write_calm() ? 0 : 4;
    if (!write_music()) return 4;
    // v0.66.0 the scenes a map plays itself ([Data] logic_choreographed_scene "SceneFile"): the rescue
    // pilot's voice, the introductions, what the survivors say to each other at a place.
    std::vector<std::string> map_scenes;
    auto map_scenes_of = [&](const std::vector<vmf::Entity>& es) {
        for (const vmf::Entity& e : es)
            if (e.classname == "logic_choreographed_scene")
                for (const vmf::KeyValue& kv : e.keys)
                    if (kv::iequals(kv.key, "SceneFile") && !kv.value.empty()) map_scenes.push_back(kv.value);
    };
    if (talk_only)
        for (const std::string& m : maps) {  // from the converted map: its entities as the game has them
            std::ifstream f(std::filesystem::path(out_dir) / "maps" / (m + ".vmap"), std::ios::binary);
            vmapfmt::VmapHeader h{};
            if (!f.read(reinterpret_cast<char*>(&h), sizeof h) || std::memcmp(h.magic, vmapfmt::kVmapMagic, 4) != 0 || h.version != vmapfmt::kVmapVersion) {
                std::printf("warning   maps/%s.vmap is not there (convert the map first): its scenes are left out\n", m.c_str());
                continue;
            }
            std::string text(h.entities.count, '\0');
            f.seekg(h.entities.offset);
            if (f.read(text.data(), static_cast<std::streamsize>(text.size()))) map_scenes_of(bsp::parse_entities(text.c_str()));
        }
    // v0.44: every weapon sound ([Data] scripts/game_sounds_weapons.txt: the guns' shots and the
    // reload events in their viewmodels, melee, throwables, fire, explosions, the chainsaw).
    {
        std::vector<uint8_t> wb;
        if (fs.read("scripts/game_sounds_weapons.txt", wb)) {
            try {
                const kv::Document d = kv::parse(std::string(wb.begin(), wb.end()));
                size_t before = names.size();
                for (const kv::Node& n : d.root.children)
                    if (n.is_block && !n.key.empty()) names.emplace_back(n.key);
                std::printf("weapons   %zu sounds from scripts/game_sounds_weapons.txt\n", names.size() - before);
            } catch (const std::exception& e) {
                std::printf("warning   scripts/game_sounds_weapons.txt: %s\n", e.what());
            }
        }
    }
    // [Data] soundscapes: every definition in the manifest's files, by name (any case).
    std::vector<kv::Document> ss_docs;
    std::map<std::string, const kv::Node*> ss_defs;
    auto lower = [](std::string v) {
        for (char& c : v) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return v;
    };
    {
        std::vector<uint8_t> mb;
        if (fs.read("scripts/soundscapes_manifest.txt", mb)) {
            try {
                ss_docs.push_back(kv::parse(std::string(mb.begin(), mb.end())));
                std::vector<std::string> files;
                for (const kv::Node& top : ss_docs.back().root.children)
                    for (const kv::Node& f : top.children)
                        if (kv::iequals(f.key, "file")) files.emplace_back(f.value);
                ss_docs.reserve(files.size() + 1);
                for (const std::string& fn : files) {
                    std::vector<uint8_t> fb;
                    if (!fs.read(fn, fb)) continue;
                    try {
                        ss_docs.push_back(kv::parse(std::string(fb.begin(), fb.end())));
                    } catch (const std::exception& e) {
                        std::printf("warning   %s: %s\n", fn.c_str(), e.what());
                    }
                }
                for (const kv::Document& d : ss_docs)
                    for (const kv::Node& n : d.root.children)
                        if (n.is_block) ss_defs.emplace(lower(std::string(n.key)), &n);  // first wins [Ours]
            } catch (const std::exception& e) {
                std::printf("warning   soundscapes manifest: %s\n", e.what());
            }
        }
    }
    std::set<std::string> ss_used;
    // A soundscape, the soundscapes it plays, and every sound they name.
    std::function<void(const std::string&)> use_soundscape = [&](const std::string& name) {
        const std::string k = lower(name);
        if (ss_used.count(k)) return;
        auto it = ss_defs.find(k);
        if (it == ss_defs.end()) {
            std::printf("warning   soundscape %s not found\n", name.c_str());
            return;
        }
        ss_used.insert(k);
        for (const kv::Node& r : it->second->children) {
            if (kv::iequals(r.key, "playsoundscape")) {
                const std::string_view n = r.get("name");
                if (!n.empty()) use_soundscape(std::string(n));
                continue;
            }
            std::function<void(const kv::Node&)> waves = [&](const kv::Node& b) {
                for (const kv::Node& c : b.children) {
                    if (kv::iequals(c.key, "wave") && !c.value.empty()) names.emplace_back(c.value);
                    else if (c.is_block) waves(c);
                }
            };
            if (r.is_block) waves(r);
        }
    };
    // Breakable props: models already looked at, and the break sounds added.
    std::set<std::string> break_checked, break_sounds;
    breakmodels::Surfaces surfaces;
    bool surfaces_loaded = false;
    for (const std::string& m : maps) {
        if (talk_only) break;
        std::vector<uint8_t> bb;
        std::string src;
        if (!fs.read("maps/" + m + ".bsp", bb, &src)) {
            std::fprintf(stderr, "sndconv: maps/%s.bsp not found\n", m.c_str());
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
            const std::vector<vmf::Entity> es = bsp::parse_entities(bm.entities);
            map_scenes_of(es);
            for (const vmf::Entity& e : es) {
                // [Data] worldspawn "musicpostfix" names the campaign's music ("mall": c1);
                // [Bin] client.dll builds the names from "Event.MissionStart" and the like.
                if (e.classname == "worldspawn")
                    for (const vmf::KeyValue& kv : e.keys)
                        if (kv.key == "musicpostfix" && !kv.value.empty())
                            for (const char* base : {"Event.MissionStart_", "Event.LeavingSafety_", "Event.StartAtmosphere_",
                                                     "Event.CheckPointIntro_"})
                                names.push_back(base + kv.value);
                for (const vmf::KeyValue& kv : e.keys) {
                    // [SDK] movers' sounds (func_movelinear / func_elevator startsound and
                    // stopsound, func_door noise1 and noise2); buttons' Buttons.snd<N>.
                    if ((kv.key == "startsound" || kv.key == "stopsound" || kv.key == "noise1" || kv.key == "noise2") && !kv.value.empty() &&
                        kv.value != "0")
                        names.push_back(kv.value);
                    if (e.classname == "func_button" && (kv.key == "sounds" || kv.key == "locked_sound") && std::atoi(kv.value.c_str()) > 0)
                        names.push_back("Buttons.snd" + std::to_string(std::atoi(kv.value.c_str())));
                    if (e.classname.rfind("env_soundscape", 0) == 0 && kv.key == "soundscape" && !kv.value.empty()) use_soundscape(kv.value);
                }
                // v11 glass shatter: a breakable prop's pieces play its surface's "break" sound
                // ([Data] the .phy's surfaceprop, scripts/surfaceproperties*.txt).
                if (e.classname.rfind("prop_physics", 0) == 0 || e.classname.rfind("prop_dynamic", 0) == 0) {
                    std::string model(e.get("model"));
                    for (char& c : model) c = static_cast<char>(c == '\\' ? '/' : std::tolower(static_cast<unsigned char>(c)));
                    if (model.size() > 4 && !break_checked.count(model)) {
                        break_checked.insert(model);
                        phy::Collision pc;
                        std::string perr;
                        if (phy::load(fs, model, &pc, &perr) && !breakmodels::pieces(pc).empty()) {
                            if (!surfaces_loaded) {
                                surfaces.load(fs);
                                surfaces_loaded = true;
                            }
                            const std::string bs = surfaces.get(breakmodels::surfaceprop(pc)).break_sound;
                            if (!bs.empty() && break_sounds.insert(bs).second) names.push_back(bs);
                        }
                    }
                }
                if (e.classname != "ambient_generic") continue;
                for (const vmf::KeyValue& kv : e.keys)
                    if (kv.key == "message" && !kv.value.empty()) {
                        names.push_back(kv.value);
                        ++found;
                    }
            }
            std::printf("map       %s: %d ambient_generic sounds\n", m.c_str(), found);
        } catch (const std::exception& e) {
            std::fprintf(stderr, "sndconv: %s: %s\n", src.c_str(), e.what());
            return 2;
        }
    }
    // v0.43: the response system's data ([Data] scripts/talker/*.txt, as they are) and the scene
    // table its responses play: per scene file named there, its length and the sound scripts
    // of its speak events ([SDK] scenes/scenes.image: header, string offsets, entries by CRC32
    // of the lower-case name with backslashes, each with a summary of msecs, last speech msecs,
    // sound count and sound string indices). Every sound a scene plays is converted.
    {
        std::set<std::string> done;
        std::vector<std::string> scene_names;
        std::function<void(const std::string&)> take = [&](const std::string& path) {
            std::string key = lower(path);
            if (done.count(key)) return;
            done.insert(key);
            std::vector<uint8_t> tb;
            if (!fs.read(path, tb)) {
                std::printf("warning   %s not found\n", path.c_str());
                return;
            }
            const std::string text(tb.begin(), tb.end());
            const std::filesystem::path tp = std::filesystem::path(out_dir) / key;
            std::filesystem::create_directories(tp.parent_path());
            std::ofstream tf(tp, std::ios::binary);
            tf << text;
            // #include "talker/x.txt" (relative to scripts/), and every scene "x.vcd".
            size_t at = 0;
            while ((at = text.find("#include", at)) != std::string::npos) {
                const size_t ls = text.rfind('\n', at);
                const size_t cm = text.find("//", ls == std::string::npos ? 0 : ls);
                const bool commented = cm != std::string::npos && cm < at;
                const size_t q0 = text.find('"', at), q1 = q0 == std::string::npos ? q0 : text.find('"', q0 + 1);
                at += 8;
                if (commented || q1 == std::string::npos) continue;
                take("scripts/" + text.substr(q0 + 1, q1 - q0 - 1));
            }
            for (size_t p = 0; (p = text.find("scene", p)) != std::string::npos; p += 5) {
                if (p > 0 && std::isalnum(static_cast<unsigned char>(text[p - 1]))) continue;
                size_t q = p + 5;
                while (q < text.size() && (text[q] == ' ' || text[q] == '\t')) ++q;
                if (q >= text.size() || text[q] != '"') continue;
                const size_t e = text.find('"', q + 1);
                if (e == std::string::npos) continue;
                const std::string n = text.substr(q + 1, e - q - 1);
                if (n.size() > 4 && lower(n.substr(n.size() - 4)) == ".vcd") scene_names.push_back(n);
            }
        };
        take("scripts/talker/response_rules.txt");
        take("scripts/talker/terror_player.txt");
        std::set<std::string> of_maps;
        for (const std::string& n : map_scenes) {
            std::string k = lower(n);
            for (char& c : k) c = c == '\\' ? '/' : c;
            if (of_maps.insert(k).second) scene_names.push_back(n);
        }
        if (!maps.empty()) std::printf("scenes    %zu that the maps play themselves\n", of_maps.size());
        // v0.63.0: the lines' table and the faces' file (faces.h); scenes.txt is for older builds.
        std::vector<uint8_t> face_bytes;
        std::vector<std::string> voice, fw;
        std::string table;
        faces::SceneStats fs_st;
        if (faces::build_scenes(fs, scene_names, of_maps, &face_bytes, &table, &voice, &fs_st, &fw, &err)) {
            for (const std::string& w : fw) std::printf("warning   %s\n", w.c_str());
            if (talk_only) names = voice;
            else names.insert(names.end(), voice.begin(), voice.end());
            const std::filesystem::path sd = std::filesystem::path(out_dir) / "scenes";
            std::filesystem::create_directories(sd);
            std::ofstream(sd / "lines.txt", std::ios::binary) << table;
            std::ofstream ff(sd / "faces.vfsc", std::ios::binary);
            ff.write(reinterpret_cast<const char*>(face_bytes.data()), static_cast<std::streamsize>(face_bytes.size()));
            if (!ff) {
                std::fprintf(stderr, "error     could not write scenes/faces.vfsc\n");
                return 4;
            }
        } else {
            std::printf("warning   no spoken lines: %s\n", err.c_str());
        }
        std::printf("talker    %zu files, %zu scenes (%zu not in the scene image), %zu voice sounds -> scripts/talker, scenes/lines.txt\n",
                    done.size(), fs_st.scenes, fs_st.missing, voice.size());
        std::printf("faces     %zu events, %zu of %zu spoken lines with mouth shapes, %.1f MB -> scenes/faces.vfsc\n", fs_st.events,
                    fs_st.with_phonemes, fs_st.spoken, static_cast<double>(fs_st.bytes) / 1048576.0);
    }
    if (talk_only) {
        // ... and the music the banks lack (the jukeboxes' songs).
        for (const std::string& n : pieces)
            if (!is_calm(n)) names.push_back(n);
        return !extra || write_extra(names) ? 0 : 4;
    }
    sndc::Result r;
    std::printf("waves     reading %zu sounds (with every voice line this is over 2 GB and takes several minutes)\n", names.size());
    r.progress = [](int waves, size_t bytes) { std::printf("waves     %d read, %.0f MB\n", waves, bytes / 1048576.0); };
    if (!sndc::convert(fs, names, &r, &err)) {
        std::fprintf(stderr, "sndconv: %s\n", err.c_str());
        return 3;
    }
    for (const std::string& w : r.warnings) std::printf("warning   %s\n", w.c_str());
    // The soundscapes used, as KeyValues text for the runtime (sound/soundscapes.txt).
    {
        std::function<void(std::string&, const kv::Node&, int)> write = [&](std::string& o, const kv::Node& n, int depth) {
            o.append(static_cast<size_t>(depth), '\t');
            o += '"';
            o += n.key;
            o += '"';
            if (n.is_block) {
                o += "\n";
                o.append(static_cast<size_t>(depth), '\t');
                o += "{\n";
                for (const kv::Node& c : n.children) write(o, c, depth + 1);
                o.append(static_cast<size_t>(depth), '\t');
                o += "}\n";
            } else {
                o += " \"";
                o += n.value;
                o += "\"\n";
            }
        };
        std::string text = "// sndconv: the soundscapes the converted maps use ([Data] scripts/soundscapes_*.txt)\n";
        for (const std::string& k : ss_used) write(text, *ss_defs[k], 0);
        const std::filesystem::path sp = std::filesystem::path(out_dir) / "sound/soundscapes.txt";
        std::filesystem::create_directories(sp.parent_path());
        std::ofstream sf(sp, std::ios::binary);
        sf << text;
        std::printf("soundscapes %zu -> sound/soundscapes.txt\n", ss_used.size());
    }
    // [Data] the mix groups' volumes, byte for byte (sound/soundmixers.txt; soundmix.h).
    {
        std::vector<uint8_t> mb;
        if (fs.read("scripts/soundmixers.txt", mb)) {
            const std::filesystem::path mp = std::filesystem::path(out_dir) / "sound/soundmixers.txt";
            std::filesystem::create_directories(mp.parent_path());
            std::ofstream mf(mp, std::ios::binary);
            mf.write(reinterpret_cast<const char*>(mb.data()), static_cast<std::streamsize>(mb.size()));
            std::printf("mixers    scripts/soundmixers.txt -> sound/soundmixers.txt (%zu bytes)\n", mb.size());
        } else {
            std::printf("warning   scripts/soundmixers.txt not found: every sound at its script volume\n");
        }
    }
    const std::filesystem::path p = std::filesystem::path(out_dir) / "sound/sounds.vsnd";
    std::filesystem::create_directories(p.parent_path());
    std::ofstream f(p, std::ios::binary);
    r.write(f);
    f.close();
    if (!f) {
        // Almost always a full drive: say so, and remove the partial bank (it is unusable and
        // would keep the space the other steps need).
        std::error_code ec;
        const std::filesystem::space_info si = std::filesystem::space(p.parent_path(), ec);
        std::fprintf(stderr, "error     could not finish writing sound/sounds.vsnd (%.1f MB). ", r.sample_bytes / 1048576.0);
        if (!ec) std::fprintf(stderr, "%.0f MB free on that drive: free up space and run this step again.\n", si.available / 1048576.0);
        else std::fprintf(stderr, "Is the drive full?\n");
        std::filesystem::remove(p, ec);
        return 4;
    }
    std::printf("sounds    %d scripts, %d waves, %.1f MB of samples -> sound/sounds.vsnd\n", r.scripts, r.waves, r.sample_bytes / 1048576.0);
    if (!write_second()) return 4;
    return write_steps() ? 0 : 4;
}
