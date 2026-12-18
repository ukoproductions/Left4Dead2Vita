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
#include "sound_convert.h"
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
    bool second_only = false;  // v0.62.8 just sound/sounds2.vsnd, for a bank made before it
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&]() { return i + 1 < argc ? std::string(argv[++i]) : std::string(); };
        if (a == "-o") out_dir = next();
        else if (a == "--game-dir") game_dir = next();
        else if (a == "--mod") mod = next();
        else if (a == "--map") maps.push_back(next());
        else if (a == "--second-only") second_only = true;
        else if (a == "--first") first_bank = next();
        else if (!a.empty() && a[0] == '-') {
            std::fprintf(stderr, "usage: sndconv [--game-dir DIR] [--mod NAME] [-o OUTDIR] [--map NAME]... [--second-only [--first sounds.vsnd]] [sound...]\n");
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
        // What the first bank has is left out; so is the music the game does not play yet (the
        // campaigns' ambient tracks, about 1 GB) and the jukebox songs (a map's own are found
        // through the map).
        const std::filesystem::path fp = first_bank.empty() ? std::filesystem::path(out_dir) / "sound/sounds.vsnd" : std::filesystem::path(first_bank);
        std::ifstream ff(fp, std::ios::binary);
        vsnd::Header fh{};
        if (ff.read(reinterpret_cast<char*>(&fh), sizeof fh) && std::memcmp(fh.magic, vsnd::kMagic, 4) == 0 && fh.version == vsnd::kVersion) {
            std::vector<char> st(fh.strings.count);
            std::vector<vsnd::Script> sc(fh.scripts.count);
            ff.seekg(fh.strings.offset);
            ff.read(st.data(), static_cast<std::streamsize>(st.size()));
            ff.seekg(fh.scripts.offset);
            ff.read(reinterpret_cast<char*>(sc.data()), static_cast<std::streamsize>(sc.size() * sizeof(vsnd::Script)));
            for (const vsnd::Script& x : sc)
                if (ff && x.name < st.size()) {
                    std::string n(st.data() + x.name, strnlen(st.data() + x.name, st.size() - x.name));
                    seen.insert(n.substr(0, n.find('@')));
                }
        } else {
            std::printf("warning   %s not found: sounds2.vsnd repeats what it has\n", fp.string().c_str());
        }
        auto skip = [](const std::string& k) {
            return k.rfind("event.dangeratmosphere", 0) == 0 || k.rfind("event.safeatmosphere", 0) == 0 || k.rfind("jukebox.", 0) == 0;
        };
        for (const char* fn : kFiles) {
            std::vector<uint8_t> b;
            if (!fs.read(fn, b)) continue;
            try {
                const kv::Document d = kv::parse(std::string(b.begin(), b.end()));
                for (const kv::Node& n : d.root.children) {
                    std::string k(n.key);
                    for (char& c : k) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    if (n.is_block && !k.empty() && !skip(k) && seen.insert(k).second) all.emplace_back(n.key);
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
    if (second_only) return write_second() ? 0 : 4;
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
            for (const vmf::Entity& e : bsp::parse_entities(bm.entities)) {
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
        std::vector<uint8_t> img;
        size_t found = 0, missing = 0, sounds_added = 0;
        if (fs.read("scenes/scenes.image", img) && img.size() > 20 && std::memcmp(img.data(), "VSIF", 4) == 0) {
            auto rd = [&](size_t o) -> uint32_t {
                if (o + 4 > img.size()) return 0;
                uint32_t v;
                std::memcpy(&v, img.data() + o, 4);
                return v;
            };
            const uint32_t version = rd(4), nscenes = rd(8), nstrings = rd(12), entries = rd(16);
            const size_t esize = version >= 2 ? 16 : 12;
            auto str = [&](uint32_t i) -> std::string {
                if (i >= nstrings) return std::string();
                const uint32_t o = rd(20 + 4 * i);
                if (o >= img.size()) return std::string();
                const char* c = reinterpret_cast<const char*>(img.data() + o);
                return std::string(c, strnlen(c, img.size() - o));
            };
            std::map<uint32_t, size_t> by_crc;
            for (uint32_t k = 0; k < nscenes; ++k) by_crc[rd(entries + k * esize)] = entries + k * esize;
            std::string table = "// sndconv: per scene, its length (ms) and sound scripts ([SDK] scenes/scenes.image)\n";
            std::set<std::string> written, sound_set;
            for (const std::string& sn : scene_names) {
                std::string key = lower(sn);
                for (char& c : key)
                    if (c == '/') c = '\\';
                if (written.count(key)) continue;
                written.insert(key);
                const uint32_t crc = preview::crc32(reinterpret_cast<const uint8_t*>(key.data()), key.size());
                const auto it = by_crc.find(crc);
                if (it == by_crc.end()) { ++missing; continue; }
                ++found;
                const uint32_t sum = rd(it->second + (esize == 16 ? 12 : 8));
                const uint32_t ms = rd(sum);
                const uint32_t ns = version >= 3 ? rd(sum + 8) : rd(sum + 4);
                const size_t first = version >= 3 ? sum + 12 : sum + 8;
                std::string line = "\"" + sn + "\" " + std::to_string(ms);
                for (uint32_t k = 0; k < ns && k < 64; ++k) {
                    const std::string snd = str(rd(first + 4 * k));
                    if (snd.empty()) continue;
                    line += " " + snd;
                    if (sound_set.insert(lower(snd)).second) {
                        names.push_back(snd);
                        ++sounds_added;
                    }
                }
                table += line + "\n";
            }
            const std::filesystem::path sp = std::filesystem::path(out_dir) / "scenes/scenes.txt";
            std::filesystem::create_directories(sp.parent_path());
            std::ofstream sf(sp, std::ios::binary);
            sf << table;
        } else {
            std::printf("warning   scenes/scenes.image not found: no spoken lines\n");
        }
        std::printf("talker    %zu files, %zu scenes (%zu not in the scene image), %zu voice sounds -> scripts/talker, scenes/scenes.txt\n",
                    done.size(), found, missing, sounds_added);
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
    return write_second() ? 0 : 4;
}
