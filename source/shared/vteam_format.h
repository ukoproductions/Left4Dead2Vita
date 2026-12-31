// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// .vteam (v1.1.0): the walls of a map that stand in the way of some only. maps/<name>.vteam beside maps/<name>.vmap,
// and only for a map that has any:
// - the brushes of its func_playerinfected_clip entities, with their planes, as the .vmap keeps those of the world
//   (vmapfmt::Plane, where the entity stands). No map of the game has a func_playerghostinfected_clip;
// - what the infected alone see: the faces textured tools/climb_versus, tools/climb_alpha and tools/wrongway
//   (render/team_marks.h), where their entity stands when the map begins;
// - the box of each func_block_charge ([Bin] a Charger that the computer plays begins no charge across one).
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

#include "vmap_format.h"

namespace vteamfmt {

constexpr char kMagic[4] = {'V', 'T', 'E', 'M'};
constexpr uint32_t kVersion = 2;
constexpr uint32_t kMaxBrushes = 4096, kMaxPlanes = 65536, kMaxBoxes = 1024, kMaxMarks = 4096, kMaxCorners = 32768;

struct Header {
    char magic[4];
    uint32_t version;
    uint32_t plane_count, brush_count, box_count, mark_count, corner_count;
};

struct Brush {
    float mn[3], mx[3];
    uint32_t first_plane, plane_count;
    int32_t entity;   // the map's entity it belongs to (it is gone when that is killed)
};
struct Box {
    float mn[3], mx[3];
};
enum : uint32_t { kClimb, kClimbAlpha, kWrongWay, kMarkKinds };
struct Mark {        // a face with its corners around it, counter-clockwise from the front
    int32_t entity;  // 0: the world's
    uint32_t kind, first_corner, corner_count;
};
struct Corner {
    float pos[3], uv[2];
};
static_assert(sizeof(Header) == 28 && sizeof(Brush) == 36 && sizeof(Box) == 24 && sizeof(Mark) == 16 && sizeof(Corner) == 20, "vteam layout");

// Header, planes, brushes, boxes, marks, corners; everything 4-byte aligned.
struct View {
    const vmapfmt::Plane* planes = nullptr;
    const Brush* brushes = nullptr;
    const Box* boxes = nullptr;
    const Mark* marks = nullptr;
    const Corner* corners = nullptr;
    uint32_t plane_count = 0, brush_count = 0, box_count = 0, mark_count = 0, corner_count = 0;
};

inline bool parse(const uint8_t* data, size_t size, View* v) {
    *v = View();
    if (!data || size < sizeof(Header)) return false;
    Header h;
    std::memcpy(&h, data, sizeof h);
    if (std::memcmp(h.magic, kMagic, 4) != 0 || h.version != kVersion) return false;
    if (h.plane_count > kMaxPlanes || h.brush_count > kMaxBrushes || h.box_count > kMaxBoxes || h.mark_count > kMaxMarks ||
        h.corner_count > kMaxCorners)
        return false;
    const size_t planes = size_t(h.plane_count) * sizeof(vmapfmt::Plane), brushes = size_t(h.brush_count) * sizeof(Brush);
    const size_t boxes = size_t(h.box_count) * sizeof(Box), marks = size_t(h.mark_count) * sizeof(Mark);
    if (size != sizeof(Header) + planes + brushes + boxes + marks + size_t(h.corner_count) * sizeof(Corner)) return false;
    View r;
    r.planes = reinterpret_cast<const vmapfmt::Plane*>(data + sizeof(Header));
    r.brushes = reinterpret_cast<const Brush*>(data + sizeof(Header) + planes);
    r.boxes = reinterpret_cast<const Box*>(data + sizeof(Header) + planes + brushes);
    r.plane_count = h.plane_count;
    r.brush_count = h.brush_count;
    r.box_count = h.box_count;
    r.marks = reinterpret_cast<const Mark*>(data + sizeof(Header) + planes + brushes + boxes);
    r.corners = reinterpret_cast<const Corner*>(data + sizeof(Header) + planes + brushes + boxes + marks);
    r.mark_count = h.mark_count;
    r.corner_count = h.corner_count;
    for (uint32_t i = 0; i < r.brush_count; ++i) {
        const Brush& b = r.brushes[i];
        if (b.plane_count < 4 || b.plane_count > 256 || b.first_plane > r.plane_count || b.plane_count > r.plane_count - b.first_plane) return false;
    }
    for (uint32_t i = 0; i < r.mark_count; ++i) {
        const Mark& m = r.marks[i];
        if (m.kind >= kMarkKinds || m.corner_count < 3 || m.corner_count > 64 || m.first_corner > r.corner_count || m.corner_count > r.corner_count - m.first_corner) return false;
    }
    *v = r;
    return true;
}

}  // namespace vteamfmt
