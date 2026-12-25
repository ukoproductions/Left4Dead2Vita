// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nav.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <unordered_map>

#include "vnav_format.h"
#include "vvis_format.h"

namespace nav {
namespace {

struct Reader {
    const std::vector<uint8_t>& b;
    size_t o = 0;
    bool ok = true;
    bool need(size_t n) {
        if (!ok || o + n > b.size()) ok = false;
        return ok;
    }
    template <class T> T get() {
        T v{};
        if (need(sizeof(T))) std::memcpy(&v, b.data() + o, sizeof(T));
        o += sizeof(T);
        return v;
    }
    void skip(size_t n) {
        if (need(n)) o += n;
    }
};

}  // namespace

bool parse(const std::vector<uint8_t>& bytes, Mesh* out, std::string* err) {
    *out = Mesh();
    Reader r{bytes};
    auto fail = [&](const std::string& m) {
        if (err) *err = m;
        return false;
    };
    if (r.get<uint32_t>() != 0xFEEDFACEu) return fail("nav: bad magic");
    out->version = r.get<uint32_t>();
    out->sub_version = r.get<uint32_t>();
    // 16 (campaigns) and 15 (tutorials) share this layout in the install.
    if (out->version != 16 && out->version != 15)
        return fail("nav: unsupported version " + std::to_string(out->version) + " (expected 15 or 16)");
    r.get<uint32_t>();  // BSP size
    r.get<uint8_t>();   // analysed
    const uint16_t places = r.get<uint16_t>();
    for (uint16_t i = 0; i < places && r.ok; ++i) {
        const uint16_t len = r.get<uint16_t>();
        if (!r.need(len)) break;
        out->places.emplace_back(reinterpret_cast<const char*>(bytes.data() + r.o), strnlen(reinterpret_cast<const char*>(bytes.data() + r.o), len));
        r.skip(len);
    }
    r.get<uint8_t>();  // has unnamed areas
    // L4D2: a NUL-terminated name, then 2 bytes.
    while (r.ok && r.need(1) && bytes[r.o] != 0) out->region_name += static_cast<char>(bytes[r.o++]);
    r.skip(1);
    r.get<uint16_t>();
    const uint32_t n = r.get<uint32_t>();
    if (!r.ok || n > 200000) return fail("nav: bad area count");
    out->areas.reserve(n);
    for (uint32_t i = 0; i < n && r.ok; ++i) {
        Area a;
        a.id = r.get<uint32_t>();
        a.attributes = r.get<uint32_t>();
        a.x0 = r.get<float>();
        a.y0 = r.get<float>();
        a.z_nw = r.get<float>();
        a.x1 = r.get<float>();
        a.y1 = r.get<float>();
        a.z_se = r.get<float>();
        a.z_ne = r.get<float>();
        a.z_sw = r.get<float>();
        for (int d = 0; d < 4; ++d) {
            const uint32_t c = r.get<uint32_t>();
            if (c > 4096) return fail("nav: bad connection count");
            for (uint32_t k = 0; k < c; ++k) a.conn[d].push_back(r.get<uint32_t>());
        }
        const uint8_t hiding = r.get<uint8_t>();
        r.skip(size_t(hiding) * 17);  // id, position, flags
        const uint32_t enc = r.get<uint32_t>();
        if (enc > 100000) return fail("nav: bad encounter path count");
        for (uint32_t k = 0; k < enc && r.ok; ++k) {
            r.skip(10);  // from id, from dir, to id, to dir
            const uint8_t spots = r.get<uint8_t>();
            r.skip(size_t(spots) * 5);
        }
        a.place = r.get<uint16_t>();
        for (int d = 0; d < 2; ++d) {
            const uint32_t c = r.get<uint32_t>();
            if (c > 4096) return fail("nav: bad ladder connection count");
            r.skip(size_t(c) * 4);
        }
        r.skip(8);  // earliest occupy times
        for (int k = 0; k < 4; ++k) a.light += r.get<float>() * 0.25f;  // v0.66.0 each corner's
        a.l4d2_flags = r.get<uint32_t>();
        r.get<uint16_t>();
        const uint32_t vis = r.get<uint32_t>();
        if (vis > 200000) return fail("nav: bad visible area count");
        if (!r.need(size_t(vis) * 5)) break;
        a.sees.reserve(vis);
        for (uint32_t k = 0; k < vis; ++k) {  // v0.66.0
            const uint32_t to = r.get<uint32_t>();  // an index into the file's areas; in version 15 an id
            const uint8_t what = r.get<uint8_t>();
            if ((to >= n && out->version != 15) || to >= 1u << 30 || what > 3) return fail("nav: bad visible area");
            a.sees.push_back(to << 2 | what);
        }
        a.inherits = r.get<uint32_t>();
        if (!(a.x0 <= a.x1 && a.y0 <= a.y1)) return fail("nav: bad area rectangle");
        out->areas.push_back(std::move(a));
    }
    if (out->version == 15) {  // the tutorials' ids, as the indices of version 16
        std::unordered_map<uint32_t, uint32_t> at;
        for (uint32_t i = 0; i < out->areas.size(); ++i) at[out->areas[i].id] = i;
        for (Area& a : out->areas) {
            size_t kept = 0;
            for (const uint32_t v : a.sees) {
                const auto it = at.find(v >> 2);
                if (it != at.end()) a.sees[kept++] = it->second << 2 | (v & 3u);
            }
            a.sees.resize(kept);
        }
    }
    out->ladders = r.get<uint32_t>();
    if (out->ladders > 10000) return fail("nav: bad ladder count");
    for (uint32_t i = 0; i < out->ladders && r.ok; ++i) {
        Mesh::Ladder l;
        l.id = r.get<uint32_t>();
        l.width = r.get<float>();
        for (float& f : l.top) f = r.get<float>();
        for (float& f : l.bottom) f = r.get<float>();
        l.length = r.get<float>();
        l.dir = r.get<uint32_t>();
        for (uint32_t& a : l.top_area) a = r.get<uint32_t>();
        l.bottom_area = r.get<uint32_t>();
        if (l.dir > 3) return fail("nav: bad ladder direction");
        out->ladder_list.push_back(l);
    }
    if (!r.ok) return fail("nav: truncated");
    if (bytes.size() - r.o != 4) return fail("nav: " + std::to_string(bytes.size() - r.o) + " unexpected trailing bytes");
    return true;
}

bool load(const std::string& path, Mesh* out, std::string* err) {
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        if (err) *err = "cannot open " + path;
        return false;
    }
    std::vector<uint8_t> b((std::istreambuf_iterator<char>(f)), {});
    return parse(b, out, err);
}

namespace {

// The areas of the region: `keep` their new indices (-1: left out), `kept` which they are.
void keep_areas(const Mesh& m, const std::optional<vmf::Bounds>& box, float margin, std::vector<int>* keep, std::vector<size_t>* kept) {
    keep->assign(m.areas.size(), -1);
    kept->clear();
    for (size_t i = 0; i < m.areas.size(); ++i) {
        const Area& a = m.areas[i];
        if (box) {
            const float zlo = std::min({a.z_nw, a.z_ne, a.z_se, a.z_sw}), zhi = std::max({a.z_nw, a.z_ne, a.z_se, a.z_sw});
            if (a.x1 < box->lo.x - margin || a.x0 > box->hi.x + margin || a.y1 < box->lo.y - margin || a.y0 > box->hi.y + margin ||
                zhi < box->lo.z - margin || zlo > box->hi.z + margin)
                continue;
        }
        (*keep)[i] = static_cast<int>(kept->size());
        kept->push_back(i);
    }
}

}  // namespace

bool build_vvis(const Mesh& m, const std::optional<vmf::Bounds>& box, float margin, uint32_t nav_size, std::vector<uint8_t>& out,
                VvisStats* st, std::string* err) {
    std::vector<int> keep;
    std::vector<size_t> kept;
    keep_areas(m, box, margin, &keep, &kept);
    if (kept.empty()) {
        if (err) *err = "nav: no area inside the region";
        return false;
    }
    std::unordered_map<uint32_t, size_t> by_id;
    for (size_t i = 0; i < m.areas.size(); ++i) by_id[m.areas[i].id] = i;
    VvisStats s;
    std::vector<uint32_t> offsets(1, 0);
    std::vector<uint8_t> data, light;
    std::vector<uint8_t> seen(m.areas.size(), 0);  // what the area at hand sees, + 4: its own list says so
    for (size_t i : kept) {
        const Area& a = m.areas[i];
        std::fill(seen.begin(), seen.end(), uint8_t(0));
        if (a.inherits) {
            const auto it = by_id.find(a.inherits);
            if (it != by_id.end())
                for (uint32_t e : m.areas[it->second].sees) seen[e >> 2] = static_cast<uint8_t>(e & 3);
        }
        for (uint32_t e : a.sees) seen[e >> 2] = static_cast<uint8_t>(e & 3);
        const size_t from = data.size();
        int last = -1;
        for (size_t k : kept) {
            if (!seen[k] || k == i) continue;
            uint32_t v = static_cast<uint32_t>(keep[k] - last) << 2 | seen[k];
            last = keep[k];
            for (; v >= 0x80; v >>= 7) data.push_back(static_cast<uint8_t>(v | 0x80));
            data.push_back(static_cast<uint8_t>(v));
            ++s.entries;
        }
        s.longest = std::max(s.longest, data.size() - from);
        offsets.push_back(static_cast<uint32_t>(data.size()));
        light.push_back(static_cast<uint8_t>(std::min(std::max(a.light, 0.f), 1.f) * 255.f));
    }
    vvisfmt::Header h{};
    std::memcpy(h.magic, vvisfmt::kMagic, 4);
    h.version = vvisfmt::kVersion;
    h.nav_size = nav_size;
    h.areas = static_cast<uint32_t>(kept.size());
    h.offsets = sizeof h;
    h.light = h.offsets + static_cast<uint32_t>(offsets.size() * 4);
    h.data = h.light + h.areas;
    h.longest = static_cast<uint32_t>(s.longest);
    h.file_size = h.data + static_cast<uint32_t>(data.size());
    out.assign(h.file_size, 0);
    std::memcpy(out.data(), &h, sizeof h);
    std::memcpy(out.data() + h.offsets, offsets.data(), offsets.size() * 4);
    std::memcpy(out.data() + h.light, light.data(), light.size());
    if (!data.empty()) std::memcpy(out.data() + h.data, data.data(), data.size());
    if (st) *st = s;
    return true;
}

bool build_vnav(const Mesh& m, const std::optional<vmf::Bounds>& box, float margin, std::vector<uint8_t>& out, VnavStats* st,
                std::string* err) {
    VnavStats s;
    s.areas_in = m.areas.size();
    std::vector<int> keep;
    std::unordered_map<uint32_t, size_t> by_id;
    std::vector<size_t> kept;
    keep_areas(m, box, margin, &keep, &kept);
    for (size_t i = 0; i < m.areas.size(); ++i) by_id[m.areas[i].id] = i;
    std::vector<vnavfmt::VnavArea> areas;
    std::vector<vnavfmt::VnavConnection> conns;
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    for (size_t i : kept) {
        const Area& a = m.areas[i];
        vnavfmt::VnavArea v{};
        v.x0 = a.x0;
        v.y0 = a.y0;
        v.x1 = a.x1;
        v.y1 = a.y1;
        v.z_nw = a.z_nw;
        v.z_ne = a.z_ne;
        v.z_se = a.z_se;
        v.z_sw = a.z_sw;
        v.nav_id = a.id;
        v.attributes = a.attributes;
        v.l4d2_flags = a.l4d2_flags;
        v.conn_first = static_cast<uint32_t>(conns.size());
        for (int d = 0; d < 4; ++d)
            for (uint32_t id : a.conn[d]) {
                const auto it = by_id.find(id);
                if (it == by_id.end() || keep[it->second] < 0) {
                    ++s.connections_dropped;
                    continue;
                }
                conns.push_back({static_cast<uint32_t>(keep[it->second]), static_cast<uint32_t>(d)});
            }
        v.conn_count = static_cast<uint32_t>(conns.size()) - v.conn_first;
        const float zs[4] = {a.z_nw, a.z_ne, a.z_se, a.z_sw};
        lo[0] = std::min(lo[0], a.x0);
        lo[1] = std::min(lo[1], a.y0);
        hi[0] = std::max(hi[0], a.x1);
        hi[1] = std::max(hi[1], a.y1);
        for (float z : zs) {
            lo[2] = std::min(lo[2], z);
            hi[2] = std::max(hi[2], z);
        }
        areas.push_back(v);
    }
    s.areas_kept = areas.size();
    s.connections_kept = conns.size();
    if (areas.empty()) {
        if (err) *err = "nav: no area inside the region";
        return false;
    }
    vnavfmt::VnavHeader h{};
    std::memcpy(h.magic, vnavfmt::kVnavMagic, 4);
    h.version = vnavfmt::kVnavVersion;
    h.source_version = m.version << 16 | m.sub_version;
    std::memcpy(h.bounds_min, lo, sizeof lo);
    std::memcpy(h.bounds_max, hi, sizeof hi);
    h.areas = {static_cast<uint32_t>(sizeof h), static_cast<uint32_t>(areas.size())};
    const uint32_t conn_off = static_cast<uint32_t>(sizeof h + areas.size() * sizeof(vnavfmt::VnavArea));
    h.connections = {conns.empty() ? 0u : conn_off, static_cast<uint32_t>(conns.size())};
    uint32_t end = conn_off + static_cast<uint32_t>(conns.size() * sizeof(vnavfmt::VnavConnection));
    // v0.43: places (population sets are chosen by them).
    std::vector<uint16_t> aplace;
    for (size_t i : kept) aplace.push_back(m.areas[i].place <= m.places.size() ? m.areas[i].place : 0);
    std::string names = m.region_name + std::string(1, '\0');
    for (const std::string& pn : m.places) names += pn + std::string(1, '\0');
    const uint32_t ap_off = end;
    end += static_cast<uint32_t>(aplace.size() * 2);
    end = (end + 3u) & ~3u;
    const uint32_t pn_off = end;
    end += static_cast<uint32_t>(names.size());
    end = (end + 3u) & ~3u;
    h.area_places = {ap_off, static_cast<uint32_t>(aplace.size())};
    h.place_names = {pn_off, static_cast<uint32_t>(names.size())};
    std::vector<vnavfmt::VnavLadder> lad;  // v0.62.9
    auto index_of = [&](uint32_t id) {
        const auto it = by_id.find(id);
        return it == by_id.end() ? -1 : keep[it->second];
    };
    for (const Mesh::Ladder& l : m.ladder_list) {
        vnavfmt::VnavLadder v{};
        v.width = l.width;
        std::memcpy(v.top, l.top, sizeof v.top);
        std::memcpy(v.bottom, l.bottom, sizeof v.bottom);
        v.dir = l.dir;
        for (int k = 0; k < 4; ++k) v.top_area[k] = index_of(l.top_area[k]);
        v.bottom_area = index_of(l.bottom_area);
        lad.push_back(v);
    }
    const uint32_t lad_off = end;
    end += static_cast<uint32_t>(8 + lad.size() * sizeof(vnavfmt::VnavLadder));
    h.file_size = end;
    out.assign(h.file_size, 0);
    std::memcpy(out.data(), &h, sizeof h);
    std::memcpy(out.data() + sizeof h, areas.data(), areas.size() * sizeof(vnavfmt::VnavArea));
    if (!conns.empty()) std::memcpy(out.data() + conn_off, conns.data(), conns.size() * sizeof(vnavfmt::VnavConnection));
    std::memcpy(out.data() + ap_off, aplace.data(), aplace.size() * 2);
    std::memcpy(out.data() + pn_off, names.data(), names.size());
    const uint32_t tag[2] = {vnavfmt::kVnavLadders, static_cast<uint32_t>(lad.size())};
    std::memcpy(out.data() + lad_off, tag, 8);
    if (!lad.empty()) std::memcpy(out.data() + lad_off + 8, lad.data(), lad.size() * sizeof(vnavfmt::VnavLadder));
    if (st) *st = s;
    return true;
}

}  // namespace nav
