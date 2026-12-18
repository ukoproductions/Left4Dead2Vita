#include "wanderers.h"

#include <math.h>

#include <algorithm>

namespace wander {

namespace {
uint32_t xorshift(uint32_t* s) {
    uint32_t x = *s;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return *s = x;
}
}  // namespace

void Population::populate(const navm::NavMesh& nav, float density, uint32_t seed) {
    count_.assign(nav.ok() ? nav.area_count() : 0u, 0);
    total_ = 0;
    uint32_t rng = seed ? seed : 0x9E3779B9u;
    for (size_t i = 0; i < count_.size(); ++i) {
        const int ai = static_cast<int>(i);
        if (nav.spawn_attr(ai) & (navm::kNavEmpty | navm::kNavPlayerStart | navm::kNavCheckpoint)) continue;
        if (nav.flow(ai) < 0) continue;  // not reachable from the start
        const vnavfmt::VnavArea& a = nav.area(ai);
        const float size = (a.x1 - a.x0) * (a.y1 - a.y0);
        if (size <= 0) continue;
        const float want = size / kCellArea * density;
        int n = static_cast<int>(want);
        const float frac = want - static_cast<float>(n);
        if (static_cast<float>(xorshift(&rng) >> 8) / 16777216.f < frac) ++n;
        if (n > 255) n = 255;
        count_[i] = static_cast<uint8_t>(n);
        total_ += n;
    }
}

int Population::left() const {
    int n = 0;
    for (uint8_t c : count_) n += c;
    return n;
}

int Population::candidates(const navm::NavMesh& nav, const float (*feet)[3], int team, float min_dist, float max_dist,
                           float cleared_flow, int* out, int max) const {
    struct C {
        float d2;
        int area;
    };
    std::vector<C> found;
    const float lo2 = min_dist * min_dist, hi2 = max_dist * max_dist;
    for (size_t i = 0; i < count_.size(); ++i) {
        if (!count_[i]) continue;
        const int ai = static_cast<int>(i);
        const float f = nav.flow(ai);
        if (f < 0 || (cleared_flow >= 0 && f < cleared_flow)) continue;
        const vnavfmt::VnavArea& a = nav.area(ai);
        // The nearest point of the area's rectangle to each survivor, at its height there.
        float d2 = 1e30f;
        for (int s = 0; s < team; ++s) {
            const float x = std::min(std::max(feet[s][0], a.x0), a.x1), y = std::min(std::max(feet[s][1], a.y0), a.y1);
            const float dx = x - feet[s][0], dy = y - feet[s][1], dz = nav.height(ai, x, y) - feet[s][2];
            d2 = std::min(d2, dx * dx + dy * dy + dz * dz);
        }
        if (d2 < lo2 || d2 > hi2) continue;
        found.push_back({d2, ai});
    }
    std::sort(found.begin(), found.end(), [](const C& p, const C& q) { return p.d2 < q.d2 || (p.d2 == q.d2 && p.area < q.area); });
    int n = 0;
    for (const C& c : found) {
        if (n >= max) break;
        out[n++] = c.area;
    }
    return n;
}

void Population::take(int area, int n) {
    if (area < 0 || static_cast<size_t>(area) >= count_.size() || n <= 0) return;
    uint8_t& c = count_[static_cast<size_t>(area)];
    c = n >= c ? 0 : static_cast<uint8_t>(c - n);
}

void Population::give_back(int area) {
    if (area < 0 || static_cast<size_t>(area) >= count_.size()) return;
    uint8_t& c = count_[static_cast<size_t>(area)];
    if (c < 255) ++c;
}

}  // namespace wander
