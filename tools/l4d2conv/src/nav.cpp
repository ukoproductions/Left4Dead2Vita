#include "nav.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <unordered_map>

#include "vnav_format.h"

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
        r.skip(8 + 16);  // earliest occupy times, light intensity
        a.l4d2_flags = r.get<uint32_t>();
        r.get<uint16_t>();
        const uint32_t vis = r.get<uint32_t>();
        if (vis > 200000) return fail("nav: bad visible area count");
        r.skip(size_t(vis) * 5);
        r.get<uint32_t>();  // inherit visibility from
        if (!(a.x0 <= a.x1 && a.y0 <= a.y1)) return fail("nav: bad area rectangle");
        out->areas.push_back(std::move(a));
    }
    out->ladders = r.get<uint32_t>();
    if (out->ladders > 10000) return fail("nav: bad ladder count");
    r.skip(size_t(out->ladders) * 60);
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

bool build_vnav(const Mesh& m, const std::optional<vmf::Bounds>& box, float margin, std::vector<uint8_t>& out, VnavStats* st,
                std::string* err) {
    VnavStats s;
    s.areas_in = m.areas.size();
    std::vector<int> keep(m.areas.size(), -1);
    std::unordered_map<uint32_t, size_t> by_id;
    std::vector<size_t> kept;
    for (size_t i = 0; i < m.areas.size(); ++i) {
        const Area& a = m.areas[i];
        by_id[a.id] = i;
        if (box) {
            const float zlo = std::min({a.z_nw, a.z_ne, a.z_se, a.z_sw}), zhi = std::max({a.z_nw, a.z_ne, a.z_se, a.z_sw});
            if (a.x1 < box->lo.x - margin || a.x0 > box->hi.x + margin || a.y1 < box->lo.y - margin || a.y0 > box->hi.y + margin ||
                zhi < box->lo.z - margin || zlo > box->hi.z + margin)
                continue;
        }
        keep[i] = static_cast<int>(kept.size());
        kept.push_back(i);
    }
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
    h.file_size = end;
    out.assign(h.file_size, 0);
    std::memcpy(out.data(), &h, sizeof h);
    std::memcpy(out.data() + sizeof h, areas.data(), areas.size() * sizeof(vnavfmt::VnavArea));
    if (!conns.empty()) std::memcpy(out.data() + conn_off, conns.data(), conns.size() * sizeof(vnavfmt::VnavConnection));
    std::memcpy(out.data() + ap_off, aplace.data(), aplace.size() * 2);
    std::memcpy(out.data() + pn_off, names.data(), names.size());
    if (st) *st = s;
    return true;
}

}  // namespace nav
