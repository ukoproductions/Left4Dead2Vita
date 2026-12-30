// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Read-only view of a Source game install: the gameinfo.txt search paths, each mounted
// as a loose directory plus its pak01_dir.vpk (if present), and the add-ons in front of them.
// First match wins, in gameinfo order (for L4D2: update, dlc3, dlc2, dlc1, left4dead2, hl2).
// See docs/SPEC_filesystem.md for the rules and their sources.
#pragma once

#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "vpk.h"

namespace gamefs {

class GameFS {
public:
    // `game_root` is the folder that contains the mod folder (e.g. ".../Left 4 Dead 2"),
    // `mod` the folder with gameinfo.txt ("left4dead2"). Missing search folders are skipped.
    bool mount_gameinfo(const std::string& game_root, const std::string& mod, std::string* error);
    // Adds one search path (loose dir + <dir>/pak01_dir.vpk if it exists). Returns false on a
    // corrupt VPK.
    bool add_search_path(const std::string& dir, std::string* error);
    // Mounts a map's embedded pakfile (an uncompressed zip, BSP lump 40) in front of every
    // other search path, as the engine does. Returns false (with *error) if it is not a valid
    // stored zip. Entries using compression are skipped (none in retail L4D2 maps).
    bool add_pakfile(std::vector<uint8_t> zip, const std::string& label, std::string* error);

    // Mounts the enabled add-ons of `<game_root>/<mod>/addons` in front of every search path:
    // addons/*.vpk, addons/workshop/*.vpk and folders addons/<name>/ with an addoninfo.txt,
    // enabled and ordered by <mod>/addonlist.txt (spec section 2). Returns the number mounted
    // in *count. False only on a corrupt VPK (with *error); a missing addons folder is fine.
    bool mount_addons(const std::string& game_root, const std::string& mod, int* count, std::string* error);

    // `path` relative to the search path root, e.g. "materials/concrete/foo.vmt".
    // `source` receives e.g. "left4dead2/pak01_dir.vpk" or "update (loose)".
    bool read(std::string_view path, std::vector<uint8_t>& out, std::string* source = nullptr) const;
    bool exists(std::string_view path) const;

    struct MountInfo {
        std::string dir;
        bool has_vpk = false;
        size_t vpk_entries = 0;
        bool addon = false;
        std::string label;   // "update", "left4dead2", "workshop/3260067578", "mymod"
        std::string out;     // converter output folder: "game/update", "addons/workshop/3260067578"
        std::string title;   // add-on: addoninfo.txt addontitle
        bool enabled = true; // add-on: addonlist.txt
    };
    std::vector<MountInfo> mounts() const;  // highest priority first

    // Every file path one mount provides (normalized), VPK entries and loose files. A base
    // search path skips its addons/, downloads/ and bin/ folders (spec section 3).
    // `in_vpk` (optional) is set per path: true if it came from the VPK, false if loose.
    void list(size_t mount, std::vector<std::string>* paths, std::vector<bool>* in_vpk = nullptr) const;
    // The paths in one mount's VPK only (none if it has no VPK).
    void list_vpk(size_t mount, std::vector<std::string>* paths) const;
    // Every maps/*.bsp the search paths hold (loose or in VPKs), by name, sorted and once each.
    std::vector<std::string> map_names() const;
    // Reads `path` from one mount only; `from_vpk` chooses the VPK copy or the loose one.
    bool read_from(size_t mount, std::string_view path, bool from_vpk, std::vector<uint8_t>& out) const;

private:
    struct Mount {
        std::string dir;     // loose root ("" for a VPK-only add-on)
        std::string label;
        std::unique_ptr<vpk::Archive> vpk;
        bool addon = false;
        std::string out, title;
        bool enabled = true;
    };
    std::vector<Mount> mounts_;
    struct Pak {
        std::string label;
        std::vector<uint8_t> data;
        std::map<std::string, std::pair<size_t, size_t>> files;  // normalized path -> (offset, size)
    };
    std::vector<Pak> paks_;  // searched before mounts_, newest first
    // What the loose folders looked into so far hold: each is listed once (asking the drive for
    // every file by name took minutes over a whole campaign). The game's files do not change
    // while a converter runs.
    struct Loose;
    static std::shared_ptr<Loose> make_loose();
    std::shared_ptr<Loose> loose_ = make_loose();
};

}  // namespace gamefs
