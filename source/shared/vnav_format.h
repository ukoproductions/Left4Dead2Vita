// .vnav: the map's navigation mesh (Valve .nav areas and connections) cropped to the region a
// .vmap covers (task 14e). Little-endian, 4-byte aligned, all offsets absolute.
// Built by vmfconv from left4dead2/maps/<map>.nav; read by vnav_reader.h on the host and Vita.
#pragma once

#include <stdint.h>

#include "vmap_format.h"  // vmapfmt::Section

namespace vnavfmt {

using vmapfmt::Section;

constexpr char     kVnavMagic[4] = {'V', 'N', 'A', 'V'};
constexpr uint32_t kVnavVersion  = 1;

struct VnavHeader {
    char     magic[4];         // "VNAV"
    uint32_t version;          // kVnavVersion
    uint32_t file_size;
    uint32_t source_version;   // .nav version (16) << 16 | sub-version (14)
    float    bounds_min[3];    // of the kept areas
    float    bounds_max[3];
    Section  areas;            // VnavArea
    Section  connections;      // VnavConnection, grouped per area
    // v0.43 (zero in older files): per area its place (uint16, parallel to areas; 0 = none, k =
    // name k), and the names as '\0'-terminated strings, count = bytes: name 0 is the .nav's
    // region name (L4D2 header string, e.g. "c1streets"), names 1.. its place table.
    Section  area_places;
    Section  place_names;
};

// Directions as in the .nav file (Source NavDirType).
enum VnavDir : uint8_t { NAV_NORTH = 0, NAV_EAST = 1, NAV_SOUTH = 2, NAV_WEST = 3 };

// An area: an axis-aligned rectangle in XY (x0 < x1, y0 < y1; north = -Y in Source's nav) with
// a height at each corner.
struct VnavArea {
    float    x0, y0, x1, y1;
    float    z_nw, z_ne, z_se, z_sw;  // (x0,y0) (x1,y0) (x1,y1) (x0,y1)
    uint32_t nav_id;           // id in the source .nav
    uint32_t attributes;       // .nav attribute flags (raw)
    uint32_t l4d2_flags;       // the 4 extra L4D2 bytes per area (raw, not interpreted)
    uint32_t conn_first;       // into connections
    uint32_t conn_count;
};

struct VnavConnection {
    uint32_t area;             // index into areas
    uint32_t dir;              // VnavDir from the owning area
};

static_assert(sizeof(VnavHeader) == 72, "layout");
static_assert(sizeof(VnavArea) == 52, "layout");
static_assert(sizeof(VnavConnection) == 8, "layout");

}  // namespace vnavfmt
