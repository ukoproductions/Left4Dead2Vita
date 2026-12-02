#include "gamefs.h"

#include <filesystem>
#include <fstream>

#include "kv.h"

namespace fs = std::filesystem;

namespace gamefs {

namespace {

std::string basename_of(const std::string& p) {
    const size_t s = p.find_last_of('/');
    return s == std::string::npos ? p : p.substr(s + 1);
}

// Direct lookup only. Paths are normalized to lower case; Windows drives mounted in WSL
// (DrvFs, /mnt/<drive>) are case-insensitive, so this finds mixed-case loose files there.
// A case-sensitive Linux copy of the game would need its loose files lower-cased.
bool find_loose(const std::string& root, const std::string& rel, std::string& out) {
    std::error_code ec;
    fs::path direct = fs::path(root) / rel;
    if (!fs::is_regular_file(direct, ec)) return false;
    out = direct.string();
    return true;
}

}  // namespace

bool GameFS::add_search_path(const std::string& dir, std::string* error) {
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) return true;  // optional search paths may be absent
    Mount m;
    m.dir = dir;
    m.label = basename_of(dir);
    const std::string vpk_path = dir + "/pak01_dir.vpk";
    if (fs::is_regular_file(vpk_path, ec)) {
        auto a = std::make_unique<vpk::Archive>();
        if (!a->open(vpk_path, error)) return false;
        m.vpk = std::move(a);
    }
    mounts_.push_back(std::move(m));
    return true;
}

bool GameFS::mount_gameinfo(const std::string& game_root, const std::string& mod, std::string* error) {
    const std::string gi = game_root + "/" + mod + "/gameinfo.txt";
    kv::Document doc;
    try {
        doc = kv::parse_file(gi);
    } catch (const std::exception& e) {
        if (error) *error = std::string("gameinfo: ") + e.what();
        return false;
    }
    const kv::Node* info = doc.root.find("GameInfo");
    const kv::Node* fsn = info ? info->find("FileSystem") : nullptr;
    const kv::Node* sp = fsn ? fsn->find("SearchPaths") : nullptr;
    if (!sp) { if (error) *error = "gameinfo has no FileSystem/SearchPaths: " + gi; return false; }
    for (const kv::Node& c : sp->children) {
        if (c.is_block) continue;
        // Keys look like "Game", "Game+Mod", "GameBin", "Platform"; we want content search paths.
        std::string key = vpk::normalize_path(c.key);
        bool is_game = false;
        size_t s = 0;
        while (s <= key.size()) {
            size_t plus = key.find('+', s);
            if (key.substr(s, plus == std::string::npos ? std::string::npos : plus - s) == "game") is_game = true;
            if (plus == std::string::npos) break;
            s = plus + 1;
        }
        if (!is_game) continue;
        std::string v(c.value);
        const std::string tok = "|gameinfo_path|";
        std::string dir;
        if (v.rfind(tok, 0) == 0) {
            std::string rest = v.substr(tok.size());
            dir = game_root + "/" + mod + (rest == "." || rest.empty() ? "" : "/" + rest);
        } else {
            dir = game_root + "/" + v;
        }
        if (!add_search_path(dir, error)) return false;
    }
    if (mounts_.empty()) { if (error) *error = "no search paths found under " + game_root; return false; }
    return true;
}

bool GameFS::add_pakfile(std::vector<uint8_t> zip, const std::string& label, std::string* error) {
    auto fail = [&](const char* why) {
        if (error) *error = why;
        return false;
    };
    auto u16 = [&](size_t o) { return static_cast<size_t>(zip[o] | (zip[o + 1] << 8)); };
    auto u32 = [&](size_t o) {
        return static_cast<size_t>(zip[o] | (zip[o + 1] << 8) | (zip[o + 2] << 16) | (static_cast<uint32_t>(zip[o + 3]) << 24));
    };
    if (zip.size() < 22) return fail("pakfile too small");
    // End of central directory: last occurrence of PK\5\6 (comment up to 64 KB).
    size_t eocd = std::string::npos;
    for (size_t i = zip.size() - 22 + 1; i-- > 0 && zip.size() - i <= 22 + 65535;)
        if (zip[i] == 'P' && zip[i + 1] == 'K' && zip[i + 2] == 5 && zip[i + 3] == 6) { eocd = i; break; }
    if (eocd == std::string::npos) return fail("pakfile: no end of central directory");
    const size_t count = u16(eocd + 10), cd = u32(eocd + 16);
    Pak pak;
    pak.label = label;
    size_t p = cd;
    for (size_t n = 0; n < count; ++n) {
        if (p + 46 > zip.size() || u32(p) != 0x02014b50) return fail("pakfile: bad central directory entry");
        const size_t method = u16(p + 10), csize = u32(p + 20), usize = u32(p + 24), nlen = u16(p + 28), xlen = u16(p + 30),
                     clen = u16(p + 32), lofs = u32(p + 42);
        if (p + 46 + nlen > zip.size()) return fail("pakfile: name out of range");
        std::string name(reinterpret_cast<const char*>(&zip[p + 46]), nlen);
        p += 46 + nlen + xlen + clen;
        if (method != 0 || csize != usize) continue;  // compressed: not supported, skip
        if (lofs + 30 > zip.size() || u32(lofs) != 0x04034b50) return fail("pakfile: bad local header");
        const size_t data = lofs + 30 + u16(lofs + 26) + u16(lofs + 28);
        if (data + usize > zip.size()) return fail("pakfile: data out of range");
        pak.files[vpk::normalize_path(name)] = {data, usize};
    }
    pak.data = std::move(zip);
    paks_.insert(paks_.begin(), std::move(pak));
    return true;
}

bool GameFS::read(std::string_view path, std::vector<uint8_t>& out, std::string* source) const {
    const std::string p = vpk::normalize_path(path);
    for (const Pak& k : paks_) {
        auto it = k.files.find(p);
        if (it == k.files.end()) continue;
        out.assign(k.data.begin() + static_cast<std::ptrdiff_t>(it->second.first),
                   k.data.begin() + static_cast<std::ptrdiff_t>(it->second.first + it->second.second));
        if (source) *source = k.label;
        return true;
    }
    for (const Mount& m : mounts_) {
        std::string loose;
        if (find_loose(m.dir, p, loose)) {
            std::ifstream f(loose, std::ios::binary);
            out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
            if (source) *source = m.label + " (loose)";
            return true;
        }
        if (m.vpk) {
            if (const vpk::Entry* e = m.vpk->find(p)) {
                std::string err;
                if (!m.vpk->read(*e, out, &err)) return false;
                if (source) *source = m.label + "/pak01_dir.vpk";
                return true;
            }
        }
    }
    return false;
}

bool GameFS::exists(std::string_view path) const {
    const std::string p = vpk::normalize_path(path);
    for (const Pak& k : paks_)
        if (k.files.count(p)) return true;
    for (const Mount& m : mounts_) {
        std::string loose;
        if (find_loose(m.dir, p, loose)) return true;
        if (m.vpk && m.vpk->find(p)) return true;
    }
    return false;
}

std::vector<GameFS::MountInfo> GameFS::mounts() const {
    std::vector<MountInfo> r;
    for (const Mount& m : mounts_) r.push_back({m.dir, m.vpk != nullptr, m.vpk ? m.vpk->size() : 0});
    return r;
}

}  // namespace gamefs
