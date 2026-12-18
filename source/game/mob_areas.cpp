// v0.59.1 See mob_areas.h.
#include "mob_areas.h"

#include <math.h>

namespace mobarea {

namespace {

uint32_t next(uint32_t* s) {
    uint32_t x = *s ? *s : 0x9E3779B9u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return *s = x;
}
float rand01(uint32_t* s) { return static_cast<float>(next(s) >> 8) / 16777216.f; }

float floor_area(const vnavfmt::VnavArea& a) { return (a.x1 - a.x0) * (a.y1 - a.y0); }

void center(const navm::NavMesh& nav, int i, float c[3]) {
    const vnavfmt::VnavArea& a = nav.area(i);
    c[0] = (a.x0 + a.x1) * 0.5f;
    c[1] = (a.y0 + a.y1) * 0.5f;
    c[2] = nav.height(i, c[0], c[1]);
}

}  // namespace

void Spawner::reset() {
    count_ = 0;
    recent_n_ = 0;
    rechoose_at_ = -1.f;
}

bool Spawner::area_ok(const navm::NavMesh& nav, int i, Rule rule) const {
    const vnavfmt::VnavArea& a = nav.area(i);
    if (a.attributes & (kBaseCrouchJump | kBaseOther)) return false;
    const uint32_t f = a.l4d2_flags;
    if (f & (kRescue | kPlayerStart | kCheckpoint | kNoMobs)) return false;
    const bool fin = (f & kFinale) != 0;
    switch (rule) {
        case Rule::Normal: return !fin;
        case Rule::NearFinale:
        case Rule::FinaleList:
        case Rule::FinaleListOrNormal: return fin;
        case Rule::Any: return true;
    }
    return true;
}

void Spawner::collect_near(const navm::NavMesh& nav, Rule rule, const float (*feet)[3], int team, bool behind, float min_dist,
                           float max_dist, std::vector<int>* out) {
    out->clear();
    const size_t n = nav.area_count();
    if (team <= 0 || n == 0) return;
    // [Est] each survivor's areas reachable within the spawn range (path length over area centres).
    reach_.resize(static_cast<size_t>(team));
    std::vector<int> start(static_cast<size_t>(team), -1);
    std::vector<float> here(static_cast<size_t>(team), -1.f);
    for (int s = 0; s < team; ++s) {
        std::vector<int>& r = reach_[static_cast<size_t>(s)];
        r.clear();
        start[static_cast<size_t>(s)] = nav.find_area(feet[s]);
        if (start[static_cast<size_t>(s)] < 0) continue;
        here[static_cast<size_t>(s)] = nav.flow(start[static_cast<size_t>(s)]);
        dist_.assign(n, -1.f);
        queue_.clear();
        queue_.push_back(start[static_cast<size_t>(s)]);
        dist_[static_cast<size_t>(start[static_cast<size_t>(s)])] = 0;
        for (size_t q = 0; q < queue_.size(); ++q) {
            const int a = queue_[q];
            float ca[3];
            center(nav, a, ca);
            for (uint32_t k = 0; k < nav.area(a).conn_count; ++k) {
                const int b = nav.neighbour(a, k);
                if (b < 0 || static_cast<size_t>(b) >= n) continue;
                float cb[3];
                center(nav, b, cb);
                const float d = dist_[static_cast<size_t>(a)] + sqrtf((cb[0] - ca[0]) * (cb[0] - ca[0]) + (cb[1] - ca[1]) * (cb[1] - ca[1]));
                if (d > max_dist) continue;
                float& db = dist_[static_cast<size_t>(b)];
                if (db >= 0 && db <= d) continue;
                const bool first = db < 0;
                db = d;
                if (first) queue_.push_back(b);
            }
        }
        r = queue_;
    }
    // Straight-line distance from that survivor, then the side; v0.62.4 never within the safety
    // range of any survivor, and an area once only.
    taken_.assign(n, 0);
    for (int side = 0; side < 3 && out->empty(); ++side)
        for (int s = 0; s < team; ++s)
            for (int a : reach_[static_cast<size_t>(s)]) {
                if (taken_[static_cast<size_t>(a)] || !area_ok(nav, a, rule)) continue;
                bool own_area = false;
                for (int t = 0; t < team; ++t) own_area = own_area || a == start[static_cast<size_t>(t)];
                if (own_area) continue;
                float c[3];
                center(nav, a, c);
                const float dx = c[0] - feet[s][0], dy = c[1] - feet[s][1], dz = c[2] - feet[s][2];
                const float d = sqrtf(dx * dx + dy * dy + dz * dz);
                if (d > max_dist) continue;
                bool near_one = false;
                for (int t = 0; t < team && !near_one; ++t) {
                    const float ex = c[0] - feet[t][0], ey = c[1] - feet[t][1], ez = c[2] - feet[t][2];
                    near_one = ex * ex + ey * ey + ez * ez < min_dist * min_dist;
                }
                if (near_one) continue;
                const float f = nav.flow(a), h = here[static_cast<size_t>(s)];
                if (side < 2 && h >= 0 && f >= 0) {
                    const bool is_behind = f < h;
                    if (is_behind != (side == 0 ? behind : !behind)) continue;
                }
                taken_[static_cast<size_t>(a)] = 1;
                out->push_back(a);
            }
}

void Spawner::collect(const navm::NavMesh& nav, Rule rule, const float (*feet)[3], int team, bool behind, float min_dist,
                      float max_dist, std::vector<int>* out) {
    out->clear();
    if (rule == Rule::FinaleList || rule == Rule::FinaleListOrNormal) {
        for (uint32_t i = 0; i < nav.area_count(); ++i)
            if ((nav.area(static_cast<int>(i)).l4d2_flags & kFinale) && area_ok(nav, static_cast<int>(i), rule))
                out->push_back(static_cast<int>(i));
        if (!out->empty() || rule == Rule::FinaleList) return;
        // [Bin] a survival round with no usable FINALE area: the usual areas, still FINALE only.
        collect_near(nav, Rule::NearFinale, feet, team, behind, min_dist, max_dist, out);
        return;
    }
    collect_near(nav, rule, feet, team, behind, min_dist, max_dist, out);
}

bool Spawner::area_hidden(const navm::NavMesh& nav, int a, const Host& host) {
    // The candidate's index in cand_ caches the test for this spawn.
    for (size_t k = 0; k < cand_.size(); ++k)
        if (cand_[k] == a) {
            if (hidden_[k] == 0) {
                float c[3];
                center(nav, a, c);
                const float head[3] = {c[0], c[1], c[2] + kHeadHeight};
                c[2] += 1.f;  // [Ours] just above the floor, so the floor itself does not block the line
                hidden_[k] = (!host.in_sight(host.ctx, c) && !host.in_sight(host.ctx, head)) ? 1 : 2;
            }
            return hidden_[k] == 1;
        }
    return false;
}

void Spawner::choose(const navm::NavMesh& nav, const std::vector<int>& cand, uint32_t* rng, const Host& host) {
    count_ = 0;
    recent_n_ = 0;
    // Weighted by floor area, without picking an area twice; an area in sight is dropped and the
    // draw made again.
    std::vector<float> w(cand.size());
    float total = 0;
    for (size_t k = 0; k < cand.size(); ++k) total += (w[k] = floor_area(nav.area(cand[k])));
    while (count_ < kChosen && total > 0) {
        float r = rand01(rng) * total;
        size_t pick = cand.size();
        for (size_t k = 0; k < cand.size(); ++k) {
            if (w[k] <= 0) continue;
            if (r < w[k]) {
                pick = k;
                break;
            }
            r -= w[k];
        }
        if (pick == cand.size()) {  // rounding: the last one left
            for (size_t k = cand.size(); k-- > 0;)
                if (w[k] > 0) {
                    pick = k;
                    break;
                }
            if (pick == cand.size()) break;
        }
        total -= w[pick];
        w[pick] = 0;
        if (!area_hidden(nav, cand[pick], host)) continue;
        areas_[count_].area = cand[pick];
        areas_[count_].population = static_cast<int>(floor_area(nav.area(cand[pick])) * kPopulationDensity);
        ++count_;
    }
}

int Spawner::adjacent(const navm::NavMesh& nav, int full, const std::vector<int>& cand, const Host& host) {
    float cf[3];
    center(nav, full, cf);
    // The nearest candidate (centre to centre) not used lately; [Ours] in sight ones are skipped
    // (the game's candidates are already out of sight).
    for (;;) {
        int best = -1;
        float best_d = 3.4e38f;
        for (size_t k = 0; k < cand.size(); ++k) {
            const int a = cand[k];
            if (a == full || hidden_[k] == 2) continue;
            bool used = false;
            for (int r = 0; r < recent_n_ && !used; ++r) used = recent_[r] == a;
            if (used) continue;
            float c[3];
            center(nav, a, c);
            const float d = (c[0] - cf[0]) * (c[0] - cf[0]) + (c[1] - cf[1]) * (c[1] - cf[1]) + (c[2] - cf[2]) * (c[2] - cf[2]);
            if (d < best_d) {
                best_d = d;
                best = a;
            }
        }
        if (best < 0) return -1;
        if (!area_hidden(nav, best, host)) continue;  // now marked in sight; look again
        if (recent_n_ >= kRecent) {
            for (int r = 1; r < kRecent; ++r) recent_[r - 1] = recent_[r];
            --recent_n_;
        }
        recent_[recent_n_++] = best;
        return best;
    }
}

int Spawner::spawn(const navm::NavMesh& nav, Rule rule, const float (*feet)[3], int team, bool behind, float min_dist,
                   float max_dist, int n, float now, uint32_t* rng, const Host& host) {
    if (n <= 0 || !nav.ok() || !host.in_sight || !host.place) return 0;
    collect(nav, rule, feet, team, behind, min_dist, max_dist, &cand_);
    hidden_.assign(cand_.size(), 0);
    if (cand_.empty()) {
        count_ = 0;
        return 0;
    }
    // Chosen areas no longer candidates (the survivors moved, the rule changed) are dropped.
    for (int i = 0; i < count_;) {
        bool still = false;
        for (int a : cand_) still = still || a == areas_[i].area;
        if (still) {
            ++i;
            continue;
        }
        areas_[i] = areas_[--count_];
    }
    if (rule != rule_ || count_ == 0 || now >= rechoose_at_) {
        rule_ = rule;
        choose(nav, cand_, rng, host);
        rechoose_at_ = now + kRechooseMin + (kRechooseMax - kRechooseMin) * rand01(rng);
    }
    if (count_ == 0) return 0;
    int made = 0, misses = 0;
    // [Ours] the frames the game would take, at once: round the chosen areas until done, or until
    // a few points in a row were in sight or could not be used.
    for (int turn = 0; made < n && count_ > 0 && misses < 4 * n + 8; ++turn) {
        const int i = turn % count_;
        const int a = areas_[i].area;
        const vnavfmt::VnavArea& ar = nav.area(a);
        float p[3] = {ar.x0 + (ar.x1 - ar.x0) * rand01(rng), ar.y0 + (ar.y1 - ar.y0) * rand01(rng), 0};
        p[2] = nav.height(a, p[0], p[1]);
        const float low[3] = {p[0], p[1], p[2] + 1.f}, head[3] = {p[0], p[1], p[2] + kHeadHeight};
        if (host.in_sight(host.ctx, low) || host.in_sight(host.ctx, head) || !host.place(host.ctx, p, a)) {
            ++misses;
            continue;
        }
        ++made;
        if (--areas_[i].population <= 0) {
            const int next_area = adjacent(nav, a, cand_, host);
            if (next_area < 0) {
                areas_[i] = areas_[--count_];
                continue;
            }
            areas_[i].area = next_area;
            areas_[i].population = static_cast<int>(floor_area(nav.area(next_area)) * kPopulationDensity);
        }
    }
    return made;
}

}  // namespace mobarea
