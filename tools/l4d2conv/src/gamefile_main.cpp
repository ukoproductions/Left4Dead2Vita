// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// gamefile: copies files from the user's own install, byte for byte, as the game's file system
// finds them (search paths, VPKs), into OUTDIR at the same relative path. Task 24b uses it for
// the game instructor's lessons and the English text the Vita reads at start-up.
//
//   gamefile [--game-dir DIR] [--mod left4dead2] [-o OUTDIR] [--vscripts] [--map-notes] path...
//
// (default OUTDIR: <repo>/assets/converted, which is git-ignored).
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "gamefs.h"
#include "ice.h"
#include <set>

int main(int argc, char** argv) {
#ifdef _WIN32
    std::setvbuf(stdout, nullptr, _IONBF, 0);  // the converter window shows each line as it comes
#endif
    std::string out_dir = L4D2CONV_DEFAULT_OUT_DIR, game_dir, mod = "left4dead2";
    if (const char* e = std::getenv("L4D2_GAME_DIR")) game_dir = e;
    if (game_dir.empty()) game_dir = L4D2CONV_DEFAULT_GAME_DIR;
    std::vector<std::string> paths;
    bool vscripts = false;  // v0.53.1: every scripts/vscripts script, .nuc decrypted to .nut
    bool map_notes = false;  // v1.0.6: every maps/*_commentary.txt (game/map_notes.h)
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&]() { return i + 1 < argc ? std::string(argv[++i]) : std::string(); };
        if (a == "-o") out_dir = next();
        else if (a == "--game-dir") game_dir = next();
        else if (a == "--mod") mod = next();
        else if (a == "--vscripts") vscripts = true;
        else if (a == "--map-notes") map_notes = true;
        else paths.push_back(a);
    }
    if (paths.empty() && !vscripts && !map_notes) {
        std::fprintf(stderr, "usage: gamefile [--game-dir DIR] [--mod NAME] [-o OUTDIR] path...\n");
        return 1;
    }
    gamefs::GameFS gfs;
    std::string err;
    if (!gfs.mount_gameinfo(game_dir, mod, &err)) {
        std::fprintf(stderr, "game filesystem: %s\n", err.c_str());
        return 2;
    }
    int failed = 0;
    if (vscripts) {
        // The game's search order: the first mount that has a script wins (gamefs::read).
        std::set<std::string> names;
        for (size_t m = 0; m < gfs.mounts().size(); ++m) {
            std::vector<std::string> all;
            gfs.list(m, &all);
            for (const std::string& p : all)
                if (p.rfind("scripts/vscripts/", 0) == 0 && p.size() > 4 &&
                    (p.compare(p.size() - 4, 4, ".nut") == 0 || p.compare(p.size() - 4, 4, ".nuc") == 0))
                    names.insert(p);
        }
        size_t n = 0;
        std::set<std::string> written;
        for (const std::string& p : names) {
            const bool nuc = p.compare(p.size() - 4, 4, ".nuc") == 0;
            const std::string nut = p.substr(0, p.size() - 4) + ".nut";
            if (!written.insert(nut).second) continue;  // a .nut and a .nuc of one name: the first found
            std::vector<uint8_t> b;
            if (!gfs.read(p, b)) continue;
            if (nuc) ice::decrypt_thin(b, ice::kNucKey);
            const std::filesystem::path dst = std::filesystem::u8path(out_dir) / std::filesystem::u8path(nut);
            std::error_code ec;
            std::filesystem::create_directories(dst.parent_path(), ec);
            std::ofstream f(dst, std::ios::binary);
            f.write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
            if (!f) { ++failed; continue; }
            ++n;
        }
        std::printf("scripts/vscripts: %zu scripts written (.nuc decrypted)\n", n);
    }
    if (map_notes) {
        std::set<std::string> names;
        for (size_t m = 0; m < gfs.mounts().size(); ++m) {
            std::vector<std::string> all;
            gfs.list(m, &all);
            const std::string tail = "_commentary.txt";
            for (const std::string& p : all)
                if (p.rfind("maps/", 0) == 0 && p.size() > tail.size() && p.compare(p.size() - tail.size(), tail.size(), tail) == 0) names.insert(p);
        }
        paths.insert(paths.end(), names.begin(), names.end());
        std::printf("maps: %zu maps with remarks and later changes\n", names.size());
    }
    for (const std::string& p : paths) {
        std::vector<uint8_t> b;
        if (!gfs.read(p, b)) {
            std::fprintf(stderr, "not found: %s\n", p.c_str());
            ++failed;
            continue;
        }
        const std::filesystem::path dst = std::filesystem::path(out_dir) / p;
        std::filesystem::create_directories(dst.parent_path());
        std::ofstream f(dst, std::ios::binary);
        f.write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
        if (!f) {
            std::fprintf(stderr, "write failed: %s\n", dst.string().c_str());
            ++failed;
            continue;
        }
        std::printf("copied %-40s %zu bytes\n", p.c_str(), b.size());
    }
    return failed ? 3 : 0;
}
