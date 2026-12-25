// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// l4d2vita-convert: one command over the user's own install. Mounts the game as it does
// (gameinfo.txt search paths, add-ons per addonlist.txt), then writes the folder to copy to
// ux0:data/ on the Vita, keeping the game's tree (docs/SPEC_filesystem.md section 3):
//
//   <out>/l4d2vita/gameinfo.txt, addonlist.txt     byte for byte
//   <out>/l4d2vita/game/<search path>/...           one folder per Game search path
//   <out>/l4d2vita/addons/<add-on>/...              one folder per add-on
//   <out>/l4d2vita/convert_manifest.txt             every file and what was done with it
//
// Task 16a copies text and script files; heavy binaries are listed as pending for the task
// that converts them.
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

#include "gamefs.h"
#include "ice.h"

namespace fs = std::filesystem;

namespace {

enum class Action { Copy, Pending, Excluded, Unhandled, Decrypt };  // Decrypt: v0.52 .nuc -> .nut

struct Rule {
    Action action;
    const char* note;  // for pending: the task that converts it; for excluded: why
};

std::string ext_of(const std::string& p) {
    const size_t slash = p.find_last_of('/'), dot = p.find_last_of('.');
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) return "";
    return p.substr(dot + 1);
}

// Spec section 3.
Rule rule_for(const std::string& ext) {
    static const std::map<std::string, Rule> rules = {
        {"txt", {Action::Copy, ""}},    {"res", {Action::Copy, ""}},      {"nut", {Action::Copy, ""}},
        {"cfg", {Action::Copy, ""}},    {"vdf", {Action::Copy, ""}},      {"lst", {Action::Copy, ""}},
        {"vmt", {Action::Copy, ""}},    {"vcd", {Action::Copy, ""}},      {"image", {Action::Copy, ""}},
        {"manifest", {Action::Copy, ""}}, {"rad", {Action::Copy, ""}},    {"dict", {Action::Copy, ""}},
        {"ttf", {Action::Copy, ""}},    {"vfont", {Action::Copy, ""}},    {"vfe", {Action::Copy, ""}},
        {"raw", {Action::Copy, ""}},    {"dat", {Action::Copy, ""}},      {"tbl", {Action::Copy, ""}},
        {"ekv", {Action::Copy, ""}},    {"scr", {Action::Copy, ""}},      {"rc", {Action::Copy, ""}},
        {"vbf", {Action::Copy, ""}},
        {"bik", {Action::Pending, "video"}},
        {"bsp", {Action::Pending, "16b-2 maps"}},  {"lmp", {Action::Pending, "16b-2 maps"}},
        {"nav", {Action::Pending, "16b-2 maps"}},  {"ain", {Action::Pending, "16b-2 maps"}},
        {"mdl", {Action::Pending, "models"}},    {"vvd", {Action::Pending, "models"}},
        {"vtx", {Action::Pending, "models"}},    {"phy", {Action::Pending, "models"}},
        {"ani", {Action::Pending, "models"}},    {"vtf", {Action::Pending, "textures"}},
        {"wav", {Action::Pending, "sound"}},     {"mp3", {Action::Pending, "sound"}},
        {"pcf", {Action::Pending, "particles"}},
        {"nuc", {Action::Decrypt, "decrypted to .nut for the script VM (ice.h)"}},
        {"dll", {Action::Excluded, "program code"}}, {"exe", {Action::Excluded, "program code"}},
        {"vcs", {Action::Excluded, "compiled Direct3D shaders"}},
        {"so", {Action::Excluded, "program code"}},  {"dylib", {Action::Excluded, "program code"}},
        {"bak", {Action::Excluded, "backup"}},       {"tmp", {Action::Excluded, "temporary"}},
        {"log", {Action::Excluded, "log"}},          {"mdmp", {Action::Excluded, "crash dump"}},
    };
    auto it = rules.find(ext);
    return it == rules.end() ? Rule{Action::Unhandled, ""} : it->second;
}

const char* action_name(Action a) {
    switch (a) {
        case Action::Copy: return "copy";
        case Action::Pending: return "pending";
        case Action::Excluded: return "excluded";
        case Action::Unhandled: return "unhandled";
        case Action::Decrypt: return "decrypt";
    }
    return "?";
}

bool write_file(const fs::path& p, const std::vector<uint8_t>& data) {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    std::ofstream f(p, std::ios::binary);
    f.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    return static_cast<bool>(f);
}

bool copy_verbatim(const fs::path& from, const fs::path& to) {
    std::ifstream f(from, std::ios::binary);
    if (!f) return false;
    return write_file(to, std::vector<uint8_t>(std::istreambuf_iterator<char>(f), {}));
}

void usage() {
    std::fprintf(stderr,
                 "usage: l4d2vita-convert --game <Left 4 Dead 2 folder> --out <folder> [--no-addons] [--list]\n"
                 "  Writes <out>/l4d2vita/: copy that folder to ux0:data/ on the Vita.\n"
                 "  --no-addons  base game only\n"
                 "  --list       write only the manifest (nothing else is copied)\n");
}

}  // namespace

int main(int argc, char** argv) {
    std::string game, out;
    bool addons = true, list_only = false;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--game") && i + 1 < argc) game = argv[++i];
        else if (!std::strcmp(argv[i], "--out") && i + 1 < argc) out = argv[++i];
        else if (!std::strcmp(argv[i], "--no-addons")) addons = false;
        else if (!std::strcmp(argv[i], "--list")) list_only = true;
        else {
            usage();
            return 2;
        }
    }
    if (game.empty() || out.empty()) {
        usage();
        return 2;
    }
    const std::string mod = "left4dead2";
    gamefs::GameFS gfs;
    std::string err;
    int addon_count = 0;
    if (!gfs.mount_gameinfo(game, mod, &err) || (addons && !gfs.mount_addons(game, mod, &addon_count, &err))) {
        std::fprintf(stderr, "error: %s\n", err.c_str());
        return 1;
    }
    const fs::path root = fs::path(out) / "l4d2vita";
    std::error_code ec;
    fs::create_directories(root, ec);
    if (!list_only) {
        for (const char* f : {"gameinfo.txt", "addonlist.txt"}) {
            const fs::path src = fs::path(game) / mod / f;
            if (fs::is_regular_file(src, ec) && !copy_verbatim(src, root / f)) {
                std::fprintf(stderr, "error: cannot write %s\n", (root / f).string().c_str());
                return 1;
            }
        }
    }
    std::ofstream man(root / "convert_manifest.txt");
    man << "# l4d2vita-convert manifest (docs/SPEC_filesystem.md)\n";
    man << "# mounts, highest priority first:\n";
    const auto mounts = gfs.mounts();
    for (size_t i = 0; i < mounts.size(); ++i)
        man << "#   " << i << "\t" << (mounts[i].addon ? (mounts[i].enabled ? "addon" : "addon (disabled)") : "search path") << "\t"
            << mounts[i].label << "\t-> " << mounts[i].out << (mounts[i].title.empty() ? "" : "\t\"" + mounts[i].title + "\"") << "\n";
    man << "# action\tmount\tpath\tbytes\tnote\n";

    std::map<std::string, std::map<Action, size_t>> by_ext;
    std::map<Action, size_t> totals;
    uint64_t copied_bytes = 0;
    size_t conflicts = 0, failures = 0;
    std::vector<std::string> paths;
    std::vector<bool> in_vpk;
    for (size_t mi = 0; mi < mounts.size(); ++mi) {
        gfs.list(mi, &paths, &in_vpk);
        // [Pending] VPK vs loose order inside one path (spec 1): loose first; report both.
        std::map<std::string, int> seen;  // path -> bit 1 vpk, bit 2 loose
        for (size_t k = 0; k < paths.size(); ++k) seen[paths[k]] |= in_vpk[k] ? 1 : 2;
        for (const auto& [path, where] : seen) {
            const bool from_vpk = where == 1;
            const std::string ext = ext_of(path);
            const Rule r = rule_for(ext);
            ++by_ext[ext][r.action];
            ++totals[r.action];
            std::string note = r.note;
            if (where == 3) {
                ++conflicts;
                note += std::string(note.empty() ? "" : "; ") + "in both VPK and loose: loose used (pending confirmation)";
            }
            size_t bytes = 0;
            if (r.action == Action::Decrypt && !list_only) {
                // v0.52: the user's own .nuc scripts, decrypted to the plain .nut the game runs.
                std::vector<uint8_t> data;
                const std::string nut = path.substr(0, path.size() - 3) + "nut";
                if (!gfs.read_from(mi, path, from_vpk, data)) {
                    ++failures;
                    note += "; FAILED to read";
                } else {
                    ice::decrypt_thin(data, ice::kNucKey);
                    if (!write_file(root / mounts[mi].out / fs::u8path(nut), data)) {
                        ++failures;
                        note += "; FAILED to write";
                    } else {
                        bytes = data.size();
                        copied_bytes += bytes;
                    }
                }
            }
            if (r.action == Action::Copy && !list_only) {
                std::vector<uint8_t> data;
                if (!gfs.read_from(mi, path, from_vpk, data) || !write_file(root / mounts[mi].out / path, data)) {
                    ++failures;
                    note += std::string(note.empty() ? "" : "; ") + "FAILED to copy";
                } else {
                    bytes = data.size();
                    copied_bytes += bytes;
                }
            }
            man << action_name(r.action) << "\t" << mounts[mi].label << "\t" << path << "\t" << bytes << "\t" << note << "\n";
        }
    }
    std::printf("mounts: %zu (%d add-ons enabled)\n", mounts.size(), addon_count);
    for (Action a : {Action::Copy, Action::Decrypt, Action::Pending, Action::Excluded, Action::Unhandled})
        std::printf("%-9s %8zu files\n", action_name(a), totals[a]);
    std::printf("copied %.1f MB%s; %zu VPK/loose conflicts; %zu failures\n", copied_bytes / 1e6, list_only ? " (list only)" : "",
                conflicts, failures);
    std::printf("unhandled types:");
    for (const auto& [ext, m] : by_ext)
        if (m.count(Action::Unhandled)) std::printf(" .%s(%zu)", ext.c_str(), m.at(Action::Unhandled));
    std::printf("\nmanifest: %s\n", (root / "convert_manifest.txt").string().c_str());
    return failures ? 1 : 0;
}
