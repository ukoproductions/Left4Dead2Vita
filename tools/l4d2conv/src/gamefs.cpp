// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "gamefs.h"

#include <filesystem>
#include <algorithm>
#include <cctype>
#include <fstream>
#include <mutex>
#include <set>
#include <unordered_map>
#include <unordered_set>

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
//
// v0.52: game-relative names are UTF-8 (u8 below), and are turned back into paths with
// fs::u8path. On Windows, path::string() converts to the ANSI code page and throws
// ("Illegal byte sequence") for a file whose name has a character outside it, which stopped
// mapconv on a user's c13m3 when such a file sat in a game folder.
// v0.53.1: names from the game's files (a BSP's material names, say) are bytes the game
// passes to Windows' ANSI file functions. Valid UTF-8 is kept; anything else is read as
// Latin-1 and converted, so fs::u8path cannot throw "Illegal byte sequence" (c13m3).
std::string to_utf8(const std::string& s) {
    size_t i = 0;
    bool ok = true;
    while (i < s.size() && ok) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        const int n = c < 0x80 ? 0 : (c >> 5) == 6 ? 1 : (c >> 4) == 14 ? 2 : (c >> 3) == 30 ? 3 : -1;
        if (n < 0 || i + n >= s.size() + (n ? 0 : 1)) { ok = n == 0; if (!ok) break; }
        for (int k = 1; k <= n && ok; ++k) ok = i + k < s.size() && (static_cast<unsigned char>(s[i + k]) >> 6) == 2;
        i += static_cast<size_t>(n) + 1;
    }
    if (ok) return s;
    std::string o;
    for (unsigned char c : s) {
        if (c < 0x80) o += static_cast<char>(c);
        else {
            o += static_cast<char>(0xC0 | (c >> 6));
            o += static_cast<char>(0x80 | (c & 0x3F));
        }
    }
    return o;
}

// A file in one read (a map is up to 100 MB).
bool read_whole(const fs::path& path, std::vector<uint8_t>& out) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    const std::streamoff n = f ? static_cast<std::streamoff>(f.tellg()) : -1;
    if (n < 0) return false;
    out.resize(static_cast<size_t>(n));
    f.seekg(0);
    return n == 0 || static_cast<bool>(f.read(reinterpret_cast<char*>(out.data()), n));
}

// A path as UTF-8 ('/' separators with generic), never throwing.
std::string u8(const fs::path& p, bool generic = false) {
    const auto s = generic ? p.generic_u8string() : p.u8string();
    return std::string(s.begin(), s.end());
}

}  // namespace

struct GameFS::Loose {
    std::mutex lock;
    std::unordered_map<std::string, std::unordered_set<std::string>> dirs;  // folder -> names in it, normalized

    bool may_have(const std::string& root, const std::string& rel) {
        for (char c : rel)
            if (static_cast<unsigned char>(c) >= 0x80) return true;  // the drive knows its own upper and lower case
        const size_t cut = rel.find_last_of('/');
        const std::string dir = cut == std::string::npos ? root : root + "/" + rel.substr(0, cut);
        const std::lock_guard<std::mutex> hold(lock);
        auto it = dirs.find(dir);
        if (it == dirs.end()) {
            it = dirs.emplace(dir, std::unordered_set<std::string>()).first;
            std::error_code ec;
            for (fs::directory_iterator e(fs::u8path(to_utf8(dir)), ec), end; !ec && e != end; e.increment(ec))
                it->second.insert(vpk::normalize_path(u8(e->path().filename())));
        }
        return it->second.count(cut == std::string::npos ? rel : rel.substr(cut + 1)) != 0;
    }
    bool find(const std::string& root, const std::string& rel, fs::path& out) {
        if (root.empty() || !may_have(root, rel)) return false;
        std::error_code ec;
        try {
            out = fs::u8path(to_utf8(root)) / fs::u8path(to_utf8(rel));
        } catch (const std::exception&) {
            return false;  // a name no file can have
        }
        return fs::is_regular_file(out, ec);
    }
};

std::shared_ptr<GameFS::Loose> GameFS::make_loose() { return std::make_shared<Loose>(); }

bool GameFS::add_search_path(const std::string& dir, std::string* error) {
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) return true;  // optional search paths may be absent
    Mount m;
    m.dir = dir;
    m.label = basename_of(dir);
    m.out = "game/" + m.label;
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
        if (!m.enabled) continue;
        fs::path loose;
        if (loose_->find(m.dir, p, loose)) {
            if (!read_whole(loose, out)) return false;
            if (source) *source = m.label + " (loose)";
            return true;
        }
        if (m.vpk) {
            if (const vpk::Entry* e = m.vpk->find(p)) {
                std::string err;
                if (!m.vpk->read(*e, out, &err)) return false;
                if (source) *source = m.addon ? "addon " + m.label : m.label + "/pak01_dir.vpk";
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
        if (!m.enabled) continue;
        fs::path loose;
        if (loose_->find(m.dir, p, loose)) return true;
        if (m.vpk && m.vpk->find(p)) return true;
    }
    return false;
}

std::vector<GameFS::MountInfo> GameFS::mounts() const {
    std::vector<MountInfo> r;
    for (const Mount& m : mounts_) {
        MountInfo i;
        i.dir = m.dir;
        i.has_vpk = m.vpk != nullptr;
        i.vpk_entries = m.vpk ? m.vpk->size() : 0;
        i.addon = m.addon;
        i.label = m.label;
        i.out = m.out;
        i.title = m.title;
        i.enabled = m.enabled;
        r.push_back(std::move(i));
    }
    return r;
}

namespace {

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// addoninfo.txt's title, if the text parses.
std::string addon_title(const std::vector<uint8_t>& text) {
    try {
        kv::Document d = kv::parse(std::string(text.begin(), text.end()));
        const kv::Node* info = d.root.find("AddonInfo");
        if (info) return std::string(info->get("addontitle"));
    } catch (const std::exception&) {
    }
    return {};
}

}  // namespace

bool GameFS::mount_addons(const std::string& game_root, const std::string& mod, int* count, std::string* error) {
    if (count) *count = 0;
    const std::string root = game_root + "/" + mod + "/addons";
    std::error_code ec;
    if (!fs::is_directory(root, ec)) return true;
    // Candidates, keyed as addonlist.txt names them: "x.vpk", "workshop\123.vpk", "folder".
    struct Cand {
        std::string key, path, label;
        bool vpk;
    };
    std::vector<Cand> found;
    for (const auto& e : fs::directory_iterator(root, ec)) {
        const std::string name = u8(e.path().filename());
        if (e.is_regular_file(ec) && lower(u8(e.path().extension())) == ".vpk") {
            found.push_back({lower(name), u8(e.path()), lower(u8(e.path().stem())), true});
        } else if (e.is_directory(ec) && lower(name) != "workshop" && fs::is_regular_file(e.path() / "addoninfo.txt", ec)) {
            found.push_back({lower(name), u8(e.path()), lower(name), false});
        }
    }
    if (fs::is_directory(root + "/workshop", ec))
        for (const auto& e : fs::directory_iterator(root + "/workshop", ec))
            if (e.is_regular_file(ec) && lower(u8(e.path().extension())) == ".vpk")
                found.push_back({"workshop\\" + lower(u8(e.path().filename())), u8(e.path()),
                                 "workshop/" + lower(u8(e.path().stem())), true});
    // addonlist.txt: order and enabled state ([Pending] the exact priority rule, spec 2).
    std::vector<std::pair<std::string, bool>> listed;
    try {
        kv::Document d = kv::parse_file(game_root + "/" + mod + "/addonlist.txt");
        if (const kv::Node* al = d.root.find("AddonList"))
            for (const kv::Node& c : al->children)
                if (!c.is_block) listed.push_back({lower(std::string(c.key)), c.value != "0"});
    } catch (const std::exception&) {
    }
    auto norm_key = [](std::string k) {
        for (char& c : k)
            if (c == '/') c = '\\';
        return k;
    };
    std::vector<Mount> order;
    std::vector<bool> used(found.size(), false);
    auto mount_one = [&](size_t i, bool enabled) -> bool {
        used[i] = true;
        Mount m;
        m.addon = true;
        m.label = found[i].label;
        m.out = "addons/" + found[i].label;
        m.enabled = enabled;
        if (found[i].vpk) {
            auto a = std::make_unique<vpk::Archive>();
            if (!a->open(found[i].path, error)) return false;
            m.vpk = std::move(a);
            std::vector<uint8_t> info;
            std::string err;
            if (m.vpk->read("addoninfo.txt", info, &err)) m.title = addon_title(info);
        } else {
            m.dir = found[i].path;
            std::ifstream f(fs::u8path(m.dir + "/addoninfo.txt"), std::ios::binary);
            m.title = addon_title(std::vector<uint8_t>(std::istreambuf_iterator<char>(f), {}));
        }
        order.push_back(std::move(m));
        return true;
    };
    for (const auto& [key, enabled] : listed)
        for (size_t i = 0; i < found.size(); ++i)
            if (!used[i] && norm_key(found[i].key) == norm_key(key) && !mount_one(i, enabled)) return false;
    std::vector<size_t> rest;
    for (size_t i = 0; i < found.size(); ++i)
        if (!used[i]) rest.push_back(i);
    std::sort(rest.begin(), rest.end(), [&](size_t a, size_t b) { return found[a].key < found[b].key; });
    for (size_t i : rest)
        if (!mount_one(i, true)) return false;  // not listed: enabled ([Obs])
    // In front of every base path; disabled ones are kept (listed) but never searched.
    int n = 0;
    for (const Mount& m : order) n += m.enabled ? 1 : 0;
    mounts_.insert(mounts_.begin(), std::make_move_iterator(order.begin()), std::make_move_iterator(order.end()));
    if (count) *count = n;
    return true;
}

void GameFS::list_vpk(size_t mi, std::vector<std::string>* paths) const {
    paths->clear();
    if (mi >= mounts_.size() || !mounts_[mi].vpk) return;
    mounts_[mi].vpk->for_each([&](const std::string& p, const vpk::Entry&) { paths->push_back(p); });
}

std::vector<std::string> GameFS::map_names() const {
    // Loose maps from each search path's maps/ folder (not a walk of the whole tree) and
    // the maps inside its VPK.
    std::set<std::string> names;
    auto add = [&](const std::string& p) {
        if (p.size() > 9 && p.compare(0, 5, "maps/") == 0 && p.find('/', 5) == std::string::npos && p.compare(p.size() - 4, 4, ".bsp") == 0)
            names.insert(p.substr(5, p.size() - 9));
    };
    const std::vector<MountInfo> mi = mounts();
    std::vector<std::string> paths;
    for (size_t m = 0; m < mi.size(); ++m) {
        std::error_code ec;
        if (!mi[m].dir.empty())
            for (const auto& e : std::filesystem::directory_iterator(std::filesystem::path(mi[m].dir) / "maps", ec)) {
                const auto u = e.path().filename().u8string();  // v0.53.1: never throws
                add("maps/" + vpk::normalize_path(std::string(u.begin(), u.end())));
            }
        if (!mi[m].has_vpk) continue;
        list_vpk(m, &paths);
        for (const std::string& p : paths) add(p);
    }
    return std::vector<std::string>(names.begin(), names.end());
}

void GameFS::list(size_t mi, std::vector<std::string>* paths, std::vector<bool>* in_vpk) const {
    paths->clear();
    if (in_vpk) in_vpk->clear();
    if (mi >= mounts_.size()) return;
    const Mount& m = mounts_[mi];
    if (m.vpk)
        m.vpk->for_each([&](const std::string& p, const vpk::Entry&) {
            paths->push_back(p);
            if (in_vpk) in_vpk->push_back(true);
        });
    if (m.dir.empty()) return;
    std::error_code ec;
    const fs::path root(m.dir);
    for (auto it = fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied, ec);
         it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (ec) break;
        const fs::path rel = it->path().lexically_relative(root);  // no file system calls (fs::relative resolves every part)
        const std::string r = vpk::normalize_path(u8(rel, true));
        if (it->is_directory(ec)) {
            if (!m.addon && it.depth() == 0 && (r == "addons" || r == "downloads" || r == "bin")) it.disable_recursion_pending();
            continue;
        }
        if (!it->is_regular_file(ec)) continue;
        if (!m.addon && it.depth() == 0 && r.size() > 8 && r.compare(r.size() - 4, 4, ".vpk") == 0) continue;  // the VPK set itself
        paths->push_back(r);
        if (in_vpk) in_vpk->push_back(false);
    }
}

bool GameFS::read_from(size_t mi, std::string_view path, bool from_vpk, std::vector<uint8_t>& out) const {
    if (mi >= mounts_.size()) return false;
    const Mount& m = mounts_[mi];
    const std::string p = vpk::normalize_path(path);
    if (from_vpk) {
        std::string err;
        return m.vpk && m.vpk->read(p, out, &err);
    }
    fs::path loose;
    if (!loose_->find(m.dir, p, loose)) return false;
    return read_whole(loose, out);
}

}  // namespace gamefs
