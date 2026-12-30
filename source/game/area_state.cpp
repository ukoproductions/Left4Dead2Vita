// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.0 See area_state.h.
#include "area_state.h"

#include <math.h>

#include <algorithm>

namespace areas {

// ---- what the survivors see ---------------------------------------------------------------

const Survivor* Team::nearest(const float p[3], float* dist) const {
    const Survivor* best = nullptr;
    float best_d = 3.4e38f;
    for (int i = 0; i < n; ++i) {
        if (!s[i].alive) continue;
        const float dx = s[i].pos[0] - p[0], dy = s[i].pos[1] - p[1], dz = s[i].pos[2] - p[2], d = dx * dx + dy * dy + dz * dz;
        if (d < best_d) best_d = d, best = &s[i];
    }
    if (dist) *dist = sqrtf(best_d);
    return best;
}

bool Team::beyond_fog(const float p[3]) const {
    if (fog_end <= 0) return false;
    for (int i = 0; i < n; ++i) {
        if (!s[i].alive) continue;
        const float dx = s[i].pos[0] - p[0], dy = s[i].pos[1] - p[1], dz = s[i].pos[2] - p[2];
        if (dx * dx + dy * dy + dz * dz <= fog_end * fog_end) return false;
    }
    return true;
}

namespace {

bool seen_by(const Survivor& s, bool obscured, float fog_end, const Host& h, const float p[3], bool look) {
    if (!s.alive) return false;
    const float d[3] = {p[0] - s.eye[0], p[1] - s.eye[1], p[2] - s.eye[2]};
    const float dd = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
    if (look) {
        const float along = d[0] * s.look[0] + d[1] * s.look[1] + d[2] * s.look[2];
        if (along <= 0 || along * along < kViewCos * kViewCos * dd) return false;
    }
    if (fog_end > 0 && dd > fog_end * fog_end) return false;
    if (obscured && dd > kObscureRange * kObscureRange) return false;
    return h.clear(h.ctx, s.eye, p);
}

}  // namespace

bool seen(const navm::NavMesh& nav, const Team& t, const Host& h, const float p[3], int area, bool look, float most) {
    const bool obscured = area >= 0 && (nav.spawn_attr(area) & navm::kNavObscured);
    for (int i = 0; i < t.n; ++i) {
        const float d[3] = {p[0] - t.s[i].eye[0], p[1] - t.s[i].eye[1], p[2] - t.s[i].eye[2]};
        if (most > 0 && d[0] * d[0] + d[1] * d[1] + d[2] * d[2] >= most * most) continue;
        if (seen_by(t.s[i], obscured, t.fog_end, h, p, look)) return true;
    }
    return false;
}

bool box_seen(const navm::NavMesh& nav, const Team& t, const Host& h, const float p[3], float width, float height, int area) {
    const bool obscured = area >= 0 && (nav.spawn_attr(area) & navm::kNavObscured);
    for (int i = 0; i < t.n; ++i) {
        const Survivor& s = t.s[i];
        float sx = -(p[1] - s.eye[1]), sy = p[0] - s.eye[0];
        const float l = sqrtf(sx * sx + sy * sy);
        const float k = l > 1e-3f ? 0.5f * width / l : 0.f;
        sx *= k, sy *= k;
        const float at[5][3] = {{p[0], p[1], p[2] + 0.5f * height},
                                {p[0] + sx, p[1] + sy, p[2]}, {p[0] - sx, p[1] - sy, p[2]},
                                {p[0] + sx, p[1] + sy, p[2] + height}, {p[0] - sx, p[1] - sy, p[2] + height}};
        for (const float* q : at)
            if (seen_by(s, obscured, t.fog_end, h, q, false)) return true;
    }
    return false;
}

float random01(uint32_t* s) {
    uint32_t x = *s ? *s : 0x9E3779B9u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *s = x;
    return static_cast<float>(x >> 8) / 16777216.f;
}

int random_int(uint32_t* rng, int n) {
    const int k = static_cast<int>(random01(rng) * static_cast<float>(n));
    return k < n ? k : n - 1;
}

void random_point(const navm::NavMesh& nav, int a, uint32_t* rng, float p[3]) {
    const vnavfmt::VnavArea& r = nav.area(a);
    p[0] = r.x0 + (r.x1 - r.x0) * random01(rng);
    p[1] = r.y0 + (r.y1 - r.y0) * random01(rng);
    p[2] = nav.height(a, p[0], p[1]);
}

// ---- the visibility file ------------------------------------------------------------------

bool Sights::open(Read read, void* ctx, uint32_t file_size, uint32_t nav_size, uint32_t areas) {
    close();
    vvisfmt::Header h;
    if (file_size < sizeof h || !read(ctx, 0, &h, sizeof h) || !vvisfmt::header_ok(h, file_size, nav_size, areas)) return false;
    offsets_.resize(areas + 1);
    light_.resize(areas);
    bool ok = read(ctx, h.offsets, offsets_.data(), static_cast<uint32_t>(offsets_.size() * 4)) && (areas == 0 || read(ctx, h.light, light_.data(), areas));
    ok = ok && offsets_[0] == 0 && offsets_[areas] <= file_size - h.data;
    for (uint32_t i = 0; ok && i < areas; ++i) ok = offsets_[i + 1] >= offsets_[i] && offsets_[i + 1] - offsets_[i] <= h.longest;
    if (!ok) {
        close();
        return false;
    }
    list_.resize(h.longest);
    data_ = h.data;
    read_ = read;
    ctx_ = ctx;
    return true;
}

void Sights::close() {
    offsets_.clear();
    light_.clear();
    list_.clear();
    read_ = nullptr;
}

uint32_t Sights::load(int area) {
    if (area < 0 || static_cast<size_t>(area) + 1 >= offsets_.size()) return 0;
    const uint32_t at = offsets_[static_cast<size_t>(area)], n = offsets_[static_cast<size_t>(area) + 1] - at;
    return n && read_(ctx_, data_ + at, list_.data(), n) ? n : 0;
}

// ---- the areas' state ----------------------------------------------------------------------

void State::reset(const navm::NavMesh* nav, Sights* sights) {
    nav_ = nav;
    sights_ = sights && sights->ok() ? sights : nullptr;
    const size_t n = nav && nav->ok() ? nav->area_count() : 0;
    visible_.assign(n, 0);
    complete_.assign(n, 0);
    active_.assign(n, 0);
    cleared_.assign(n, 0);
    population_.assign(n, 0);
    line_seen_.assign(sights_ ? 0 : n, 0);
    for (std::vector<int>& s : set_) s.clear();
    entered_.clear();
    threats_.clear();
    std::fill(at_, at_ + kMaxSlots, -1);
    next_ = 0;
    clearing_ = true;
    revealed_ = 0;
    vistas_ = 0;
}

void State::update(const Team& team, float spawn_range, bool all) {
    if (visible_.empty()) return;
    const Survivor* s = team.s;
    const int n = std::min(team.n, kMaxSlots);
    for (int i = 0; i < kMaxSlots; ++i)
        if (at_[i] >= 0 && (i >= n || !s[i].alive)) leave(i);
    const int first = next_;
    for (int k = 0; k < kMaxSlots; ++k) {
        const int i = (first + k) % kMaxSlots;
        if (i >= n || !s[i].alive || s[i].area < 0 || s[i].area == at_[i]) continue;
        enter(i, s[i].area, spawn_range);
        next_ = (i + 1) % kMaxSlots;
        if (!all) break;
    }
}

void State::leave(int slot) {
    const uint8_t rest = static_cast<uint8_t>(~(1u << slot));
    for (size_t a = 0; a < visible_.size(); ++a) {
        visible_[a] &= rest;
        complete_[a] &= rest;
    }
    for (int a : set_[slot]) active_[static_cast<size_t>(a)] &= rest;
    set_[slot].clear();
    at_[slot] = -1;
}

void State::enter(int slot, int area, float range) {
    const uint8_t bit = static_cast<uint8_t>(1u << slot), rest = static_cast<uint8_t>(~bit);
    float here[3];
    nav_->middle(area, here);
    // What it sees from here.
    auto near = [&](int a) {
        if (!(nav_->spawn_attr(a) & navm::kNavObscured)) return true;
        float c[3];
        nav_->middle(a, c);
        const float dx = c[0] - here[0], dy = c[1] - here[1], dz = c[2] - here[2];
        return dx * dx + dy * dy + dz * dz <= kObscureRange * kObscureRange;
    };
    if (sights_) {
        was_.resize(visible_.size());
        for (size_t a = 0; a < visible_.size(); ++a) {
            was_[a] = visible_[a] & bit;
            visible_[a] &= rest;
            complete_[a] &= rest;
        }
        float fresh = 0;
        auto see = [&](uint32_t a, uint8_t what) {
            if (!what) return;
            if (!was_[a]) fresh += nav_->floor_area(static_cast<int>(a));
            visible_[a] |= bit;
            if ((what & vvisfmt::kCompletely) && near(static_cast<int>(a))) {
                complete_[a] |= bit;
                clear(static_cast<int>(a), slot);
            }
        };
        see(static_cast<uint32_t>(area), vvisfmt::kPotentially | vvisfmt::kCompletely);
        sights_->each(area, see);
        revealed_ += fresh;
        if (fresh > kVista) vistas_ |= bit;
    } else {
        complete_[static_cast<size_t>(area)] |= bit;
        clear(area, slot);
        age_line_tests();
    }
    // Its active areas.
    before_.swap(set_[slot]);
    set_[slot].clear();
    for (int a : before_) active_[static_cast<size_t>(a)] &= rest;
    std::vector<int>& set = set_[slot];
    nav_->search_around(area, here, range, true, [&](int a) {
        if (nav_->spawn_attr(a) & navm::kNavStopScan) return false;
        if (!beyond_border(a)) set.push_back(a);
        return true;
    });
    // New ones: in nobody's set, this survivor's last one included.
    std::sort(before_.begin(), before_.end());
    for (int a : set) {
        if (!active_[static_cast<size_t>(a)] && !std::binary_search(before_.begin(), before_.end(), a)) {
            entered_.push_back(a);
            if (nav_->spawn_attr(a) & navm::kNavThreat) threats_.push_back(a);
        }
        active_[static_cast<size_t>(a)] |= bit;
    }
    at_[slot] = area;
}

bool State::potentially_visible(int a) const {
    if (sights_ || !line_) return visible_[static_cast<size_t>(a)] != 0;
    uint8_t& l = line_seen_[static_cast<size_t>(a)];
    if (!l) l = line_(line_ctx_, a) ? 2 : 1;
    return l == 2;
}

bool State::uncleared(int a) const {
    const uint32_t f = nav_->spawn_attr(a);
    if (f & (navm::kNavPlayerStart | navm::kNavCheckpoint)) return false;
    return (f & navm::kNavNotClearable) || !cleared_[static_cast<size_t>(a)];
}

void State::clear(int a, int slot) {
    if (!clearing_) return;
    cleared_[static_cast<size_t>(a)] |= slot < 0 ? 0xFF : static_cast<uint8_t>(1u << slot);
    population_[static_cast<size_t>(a)] = 0;
}

void State::add_population(int a, int n) {
    const int p = population_[static_cast<size_t>(a)] + n;
    population_[static_cast<size_t>(a)] = static_cast<uint16_t>(p < 0 ? 0 : p > 0xFFFF ? 0xFFFF : p);
}

bool State::beyond_border(const float p[3]) const {
    for (size_t k = 0; k + 6 <= borders_.size(); k += 6) {
        const float* b = &borders_[k];
        if ((p[0] - b[0]) * b[3] + (p[1] - b[1]) * b[4] + (p[2] - b[2]) * b[5] < 0) return true;
    }
    return false;
}

bool State::beyond_border(int a) const {
    if (borders_.empty()) return false;
    float c[3];
    nav_->middle(a, c);
    return beyond_border(c);
}

}  // namespace areas
