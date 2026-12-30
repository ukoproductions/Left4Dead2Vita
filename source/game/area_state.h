// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.0: what the AI Director keeps of every nav area while a round runs: which survivors can see
// it, which have it in their active area set, whether it has been cleared, and how many wandering
// infected it still holds. A clean-room version of the state TerrorNavMesh's areas carry in
// server.dll. [Bin] unless marked:
//
// - Seen (0x1030b850, on a survivor entering another area). An area the survivor's area has any sight
//   of is "potentially visible" to it; one it sees all of ([SDK] completely visible; an OBSCURED area
//   only within nav_obscure_range 400) is "completely visible", and thereby cleared. The lists are the
//   nav file's own (vvis_format.h).
// - Active area set (0x10335840, 0x10330330), on the same occasion: the areas around its area, found
//   over the links within ZombieSpawnRange of the area's middle ([SDK] SearchSurroundingAreas, the
//   links that lead only here included). It does not go on from a STOP_SCAN area; areas beyond a
//   zombie border are passed but not taken.
// - Cleared (0x102edfd0): an area seen whole, or one where a spawn point turned out to be in a
//   survivor's sight. Its wandering infected are gone. ZombieDontClear switches it off.
// - A zombie border (info_zombie_border, 0x1048b570): infected do not spawn behind its plane while it
//   is enabled. [Data] c3m1's river has two.
// - What a survivor sees (0x1028fa60, 0x1028f5a0): a point it looks at (45 degrees round the middle of
//   its view), nearer than its fog ends, not in an OBSCURED area more than 400 away, with nothing solid
//   between its eyes and the point. Infected do appear behind a survivor's back.
//
// [Ours] a map converted without its .vvis: "potentially visible" is a line test to the area's middle
// (asked of the app, kept for a second), nothing is completely visible.
//
// Platform-independent and host-tested.
#pragma once

#include <stdint.h>

#include <vector>

#include "navmesh.h"
#include "vvis_format.h"

namespace areas {

constexpr int kMaxSlots = 8;             // the survivors the director watches at most
constexpr float kObscureRange = 400.f;   // nav_obscure_range
constexpr float kViewCos = 0.7071f;      // half of the 90 degrees that count as seen

// The map's visibility file, read a list at a time.
class Sights {
public:
    using Read = bool (*)(void* ctx, uint32_t offset, void* out, uint32_t size);
    // `nav_size`, `areas`: the .vnav's. False: it does not go with it, or is broken.
    bool open(Read read, void* ctx, uint32_t file_size, uint32_t nav_size, uint32_t areas);
    void close();
    bool ok() const { return !offsets_.empty(); }
    template <class F>
    bool each(int area, F&& f) {  // f(area, vvisfmt attributes)
        const uint32_t n = load(area);
        return vvisfmt::decode(list_.data(), n, static_cast<uint32_t>(light_.size()), f);
    }
    const uint8_t* light() const { return light_.empty() ? nullptr : light_.data(); }  // by area, 255 = 1

private:
    uint32_t load(int area);  // into list_; its bytes
    Read read_ = nullptr;
    void* ctx_ = nullptr;
    uint32_t data_ = 0;
    std::vector<uint32_t> offsets_;
    std::vector<uint8_t> light_, list_;
};

// What the director's rules ask the app about a place.
struct Host {
    void* ctx = nullptr;
    // Nothing solid between a survivor's eyes and the point.
    bool (*clear)(void* ctx, const float eye[3], const float p[3]) = nullptr;
    // One common there (false: no room, or none left to place).
    bool (*place)(void* ctx, const float p[3], int area) = nullptr;
    // Room for a hull `half` to each side and `height` high, standing there.
    bool (*fits)(void* ctx, const float p[3], float half, float height) = nullptr;
};

struct Survivor {
    bool alive = false;
    int area = -1;                       // the nav area it stands in, or stood in last
    float pos[3] = {0, 0, 0};            // its feet
    float eye[3] = {0, 0, 64};
    float look[3] = {1, 0, 0};           // which way it looks, one long
};

// The survivors, a fixed slot each.
struct Team {
    Survivor s[kMaxSlots];
    int n = 0;
    float fog_end = 0;                   // how far one sees through the fog; 0: no fog
    int biled = -1;                      // the one a Boomer covered last
    // The living survivor nearest to `p`, and how far its feet are; null: none lives.
    const Survivor* nearest(const float p[3], float* dist) const;
    // [Bin] 0x10266b50: farther than the fog reaches from every living survivor.
    bool beyond_fog(const float p[3]) const;
};

// Is the point, which is in nav area `area`, seen by a survivor? `look`: only what is in its view
// counts; otherwise it need only be in the open. `most`: only from less far away than that (0: from anywhere).
bool seen(const navm::NavMesh& nav, const Team& t, const Host& h, const float p[3], int area, bool look, float most = 0);
// [Bin] 0x1028f7b0: any of five points of a box standing at `p`, as wide as it shows to the survivor:
// its middle, and both sides at the bottom and at the top. Which way it looks does not count.
bool box_seen(const navm::NavMesh& nav, const Team& t, const Host& h, const float p[3], float width, float height, int area);

class State {
public:
    // A new round on this mesh: nothing is seen, cleared or populated.
    void reset(const navm::NavMesh* nav, Sights* sights);
    // Takes where the survivors stand. [Ours] one of them is worked out a call, unless `all`.
    void update(const Team& team, float spawn_range, bool all = false);

    bool potentially_visible(int a) const;                    // to any survivor
    uint8_t seen_by(int a) const { return static_cast<size_t>(a) < visible_.size() ? visible_[static_cast<size_t>(a)] : 0xFFu; }  // v0.66.3 a bit for each
    bool completely_visible(int a) const { return complete_[static_cast<size_t>(a)] != 0; }
    uint8_t whole_by(int a) const { return static_cast<size_t>(a) < complete_.size() ? complete_[static_cast<size_t>(a)] : 0; }  // v1.0.6 a bit for each
    bool lists() const { return sights_ != nullptr; }         // v1.0.6 the map has its sight lists
    bool active(int a) const { return active_[static_cast<size_t>(a)] != 0; }   // in somebody's set
    const std::vector<int>& active_set(int slot) const { return set_[slot]; }
    // Areas that have entered a survivor's set and were in nobody's before; the reader empties it.
    std::vector<int>& entered() { return entered_; }
    // Those of them that hold a threat (kNavThreat); the same.
    std::vector<int>& threats() { return threats_; }

    // [Bin] 0x102e36c0: may infected still come from there? The start room and saferooms never
    // count, NOT_CLEARABLE areas always do.
    bool uncleared(int a) const;
    void clear(int a, int slot = -1);                         // by one survivor, or (-1) for good
    void set_clearing(bool on) { clearing_ = on; }            // ZombieDontClear: off
    int population(int a) const { return population_[static_cast<size_t>(a)]; }
    void add_population(int a, int n);

    // The zombie borders that are on: origin and the way they face, 6 floats each.
    void set_borders(const std::vector<float>& b) { borders_ = b; }
    bool beyond_border(const float p[3]) const;
    bool beyond_border(int a) const;                          // its middle

    // The floor that came into a survivor's sight with its last step into another area, since asked.
    float take_revealed() { const float f = revealed_; revealed_ = 0; return f; }
    // The survivors (a bit each) before whom more than kVista of floor opened up with one such step, since
    // asked ([Bin] 0x10335840, music_large_area_reveal_threshold: the music tells).
    static constexpr float kVista = 500000.f;
    uint8_t take_vistas() { const uint8_t v = vistas_; vistas_ = 0; return v; }

    // [Ours] the line test for maps without a visibility file: does a survivor see the area's middle?
    void set_line_test(bool (*f)(void* ctx, int area), void* ctx) { line_ = f, line_ctx_ = ctx; }
    void age_line_tests() { line_seen_.assign(line_seen_.size(), 0); }

private:
    void enter(int slot, int area, float range);
    void leave(int slot);
    const navm::NavMesh* nav_ = nullptr;
    Sights* sights_ = nullptr;
    std::vector<uint8_t> visible_, complete_, active_, cleared_;  // a bit per survivor
    std::vector<uint8_t> was_;                                    // (scratch of enter)
    std::vector<uint16_t> population_;
    std::vector<int> set_[kMaxSlots], entered_, threats_, before_;
    int at_[kMaxSlots];
    int next_ = 0;
    bool clearing_ = true;
    float revealed_ = 0;
    uint8_t vistas_ = 0;
    std::vector<float> borders_;
    bool (*line_)(void* ctx, int area) = nullptr;
    void* line_ctx_ = nullptr;
    mutable std::vector<uint8_t> line_seen_;  // 0 not tested, 1 hidden, 2 seen
};

// [SDK] CNavArea::GetRandomPoint.
void random_point(const navm::NavMesh& nav, int a, uint32_t* rng, float p[3]);
float random01(uint32_t* rng);
inline float random_range(uint32_t* rng, float a, float b) { return a + (b - a) * random01(rng); }
int random_int(uint32_t* rng, int n);  // 0 .. n - 1

}  // namespace areas
