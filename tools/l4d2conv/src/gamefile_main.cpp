// gamefile: copies files from the user's own install, byte for byte, as the game's file system
// finds them (search paths, VPKs), into OUTDIR at the same relative path. Task 24b uses it for
// the game instructor's lessons and the English text the Vita reads at start-up.
//
//   gamefile [--game-dir DIR] [--mod left4dead2] [-o OUTDIR] path...
//
// (default OUTDIR: <repo>/assets/converted, which is git-ignored).
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "gamefs.h"

int main(int argc, char** argv) {
#ifdef _WIN32
    std::setvbuf(stdout, nullptr, _IONBF, 0);  // the converter window shows each line as it comes
#endif
    std::string out_dir = L4D2CONV_DEFAULT_OUT_DIR, game_dir, mod = "left4dead2";
    if (const char* e = std::getenv("L4D2_GAME_DIR")) game_dir = e;
    if (game_dir.empty()) game_dir = L4D2CONV_DEFAULT_GAME_DIR;
    std::vector<std::string> paths;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&]() { return i + 1 < argc ? std::string(argv[++i]) : std::string(); };
        if (a == "-o") out_dir = next();
        else if (a == "--game-dir") game_dir = next();
        else if (a == "--mod") mod = next();
        else paths.push_back(a);
    }
    if (paths.empty()) {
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
