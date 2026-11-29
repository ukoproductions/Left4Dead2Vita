// Read-only view of a Source game install: the gameinfo.txt search paths, each mounted
// as a loose directory plus its pak01_dir.vpk (if present). First match wins, in
// gameinfo order (for L4D2: update, dlc3, dlc2, dlc1, left4dead2, hl2).
#pragma once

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

    // `path` relative to the search path root, e.g. "materials/concrete/foo.vmt".
    // `source` receives e.g. "left4dead2/pak01_dir.vpk" or "update (loose)".
    bool read(std::string_view path, std::vector<uint8_t>& out, std::string* source = nullptr) const;
    bool exists(std::string_view path) const;

    struct MountInfo {
        std::string dir;
        bool has_vpk = false;
        size_t vpk_entries = 0;
    };
    std::vector<MountInfo> mounts() const;

private:
    struct Mount {
        std::string dir;
        std::string label;
        std::unique_ptr<vpk::Archive> vpk;
    };
    std::vector<Mount> mounts_;
};

}  // namespace gamefs
