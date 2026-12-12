// .vsurf (v0.50.1): what each collision plane of a map is made of, for impact decals.
// maps/<name>.vsurf beside maps/<name>.vmap: a header, then one byte per collision plane
// (VmapHeader::coll_planes order), the plane's side's game material: [Data] its VMT's
// $surfaceprop's "gamematerial" in scripts/surfaceproperties*.txt, a letter such as 'C'
// (concrete), 'M' (metal), 'W' (wood); 0 when unknown (bevels, props, clipping planes).
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace vsurffmt {

constexpr char kMagic[4] = {'V', 'S', 'R', 'F'};
constexpr uint32_t kVersion = 1;

struct Header {
    char magic[4];
    uint32_t version;
    uint32_t plane_count;
    uint32_t reserved;
};

// The plane bytes, or null if the data is not a .vsurf.
inline const uint8_t* parse(const uint8_t* data, size_t size, uint32_t* plane_count) {
    if (size < sizeof(Header)) return nullptr;
    Header h;
    std::memcpy(&h, data, sizeof h);
    if (std::memcmp(h.magic, kMagic, 4) != 0 || h.version != kVersion || size < sizeof(Header) + h.plane_count) return nullptr;
    *plane_count = h.plane_count;
    return data + sizeof(Header);
}

}  // namespace vsurffmt
