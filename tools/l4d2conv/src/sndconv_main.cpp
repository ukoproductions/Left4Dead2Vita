// sndconv (task 26): the game's sound scripts and their waves to <out>/sound/sounds.vsnd. Always
// the sounds the viewer itself plays; with --map, also every sound the map's ambient_generic
// entities name (their "message": a script name or a wave path).
#include <cctype>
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
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&]() { return i + 1 < argc ? std::string(argv[++i]) : std::string(); };
        if (a == "-o") out_dir = next();
        else if (a == "--game-dir") game_dir = next();
        else if (a == "--mod") mod = next();
        else if (a == "--map") maps.push_back(next());
        else if (!a.empty() && a[0] == '-') {
            std::fprintf(stderr, "usage: sndconv [--game-dir DIR] [--mod NAME] [-o OUTDIR] [--map NAME]... [sound...]\n");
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
    sndc::Result r;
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
    f.write(reinterpret_cast<const char*>(r.vsnd.data()), static_cast<std::streamsize>(r.vsnd.size()));
    std::printf("sounds    %d scripts, %d waves, %.1f MB of samples -> sound/sounds.vsnd\n", r.scripts, r.waves, r.sample_bytes / 1048576.0);
    return f ? 0 : 4;
}
