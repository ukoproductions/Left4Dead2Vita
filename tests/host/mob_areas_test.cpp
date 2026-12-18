// v0.59.1: the mob spawn areas (game/mob_areas.h) on a made-up nav mesh: a 12 x 12 grid of
// 100-unit areas, the middle 4 x 4 an arena (FINALE | NO_MOBS, as c1m4's atrium floor), a ring
// of FINALE areas around it, the rest plain.
#include <math.h>
#include <string.h>

#include <vector>

#include "test.h"
#include "mob_areas.h"

namespace {

constexpr int kN = 12;
constexpr float kSize = 100.f;

struct Grid {
    vnavfmt::VnavHeader h{};
    std::vector<vnavfmt::VnavArea> areas;
    std::vector<vnavfmt::VnavConnection> conns;
    navm::NavMesh nav;
};

int idx(int x, int y) { return y * kN + x; }

void build(Grid* g) {
    g->areas.resize(kN * kN);
    for (int y = 0; y < kN; ++y)
        for (int x = 0; x < kN; ++x) {
            vnavfmt::VnavArea& a = g->areas[static_cast<size_t>(idx(x, y))];
            memset(&a, 0, sizeof a);
            a.x0 = x * kSize, a.y0 = y * kSize, a.x1 = a.x0 + kSize, a.y1 = a.y0 + kSize;
            const bool arena = x >= 4 && x < 8 && y >= 4 && y < 8;
            const bool ring = !arena && x >= 2 && x < 10 && y >= 2 && y < 10;
            a.l4d2_flags = arena ? (mobarea::kFinale | mobarea::kNoMobs) : ring ? mobarea::kFinale : 0;
            a.nav_id = static_cast<uint32_t>(idx(x, y));
        }
    for (int y = 0; y < kN; ++y)
        for (int x = 0; x < kN; ++x) {
            vnavfmt::VnavArea& a = g->areas[static_cast<size_t>(idx(x, y))];
            a.conn_first = static_cast<uint32_t>(g->conns.size());
            const int dx[4] = {0, 1, 0, -1}, dy[4] = {-1, 0, 1, 0};
            for (int d = 0; d < 4; ++d) {
                const int nx = x + dx[d], ny = y + dy[d];
                if (nx < 0 || ny < 0 || nx >= kN || ny >= kN) continue;
                g->conns.push_back({static_cast<uint32_t>(idx(nx, ny)), static_cast<uint32_t>(d)});
            }
            a.conn_count = static_cast<uint32_t>(g->conns.size()) - a.conn_first;
        }
    memcpy(g->h.magic, "VNAV", 4);
    g->h.bounds_max[0] = g->h.bounds_max[1] = kN * kSize;
    g->h.areas.count = static_cast<uint32_t>(g->areas.size());
    g->h.connections.count = static_cast<uint32_t>(g->conns.size());
    vnavfmt::VnavView v;
    v.header = &g->h;
    v.areas = g->areas.data();
    v.connections = g->conns.data();
    g->nav.init(v);
}

// In sight: anything within 350 units (straight line, XY) of the survivor at the arena's middle.
struct Sight {
    float eye[3] = {600, 600, 64};
    int placed = 0;
    std::vector<int> areas;
};
bool in_sight(void* c, const float p[3]) {
    const Sight& s = *static_cast<Sight*>(c);
    const float dx = p[0] - s.eye[0], dy = p[1] - s.eye[1];
    return dx * dx + dy * dy < 350.f * 350.f;
}
bool place(void* c, const float p[3], int area) {
    Sight& s = *static_cast<Sight*>(c);
    (void)p;
    ++s.placed;
    s.areas.push_back(area);
    return true;
}

}  // namespace

// [Bin] in a survival round (and a finale) the mob comes from the FINALE areas, never the
// NO_MOBS arena, never in sight; in normal play never from a FINALE area.
TEST(mobs_come_from_the_rules_areas) {
    Grid g;
    build(&g);
    const float feet[3] = {600, 600, 0};
    mobarea::Spawner sp;
    std::vector<int> cand;
    sp.collect(g.nav, mobarea::Rule::FinaleListOrNormal, feet, true, 550, 1500, &cand);
    CHECK_EQ(static_cast<int>(cand.size()), 64 - 16);  // the ring
    for (int a : cand) CHECK((g.areas[static_cast<size_t>(a)].l4d2_flags & mobarea::kNoMobs) == 0);

    Sight s;
    mobarea::Host host;
    host.ctx = &s;
    host.in_sight = in_sight;
    host.place = place;
    uint32_t rng = 7;
    const int made = sp.spawn(g.nav, mobarea::Rule::FinaleListOrNormal, feet, true, 550, 1500, 30, 0.f, &rng, host);
    CHECK_EQ(made, 30);
    for (int a : s.areas) {
        const vnavfmt::VnavArea& ar = g.areas[static_cast<size_t>(a)];
        CHECK((ar.l4d2_flags & mobarea::kFinale) != 0);
        CHECK((ar.l4d2_flags & mobarea::kNoMobs) == 0);
    }
    // [Bin] a 100 x 100 area holds 64 (0.0064 a square unit): 30 fit in the two chosen areas.
    CHECK_EQ(sp.chosen_count(), 2);

    // Normal play: no FINALE area at all.
    mobarea::Spawner sp2;
    Sight s2;
    host.ctx = &s2;
    const float far_feet[3] = {50, 50, 0};  // the plain corner
    s2.eye[0] = s2.eye[1] = 50;
    const int made2 = sp2.spawn(g.nav, mobarea::Rule::Normal, far_feet, false, 0, 1500, 20, 0.f, &rng, host);
    CHECK(made2 > 0);
    for (int a : s2.areas) CHECK((g.areas[static_cast<size_t>(a)].l4d2_flags & mobarea::kFinale) == 0);
    std::printf("  survival mob: %d placed in the ring; normal mob: %d placed outside it\n", made, made2);
}

// [Bin] an area holds floor area x 0.0064; a full area hands over to its nearest candidate.
TEST(full_areas_hand_over_to_the_nearest) {
    Grid g;
    build(&g);
    const float feet[3] = {600, 600, 0};
    mobarea::Spawner sp;
    Sight s;
    mobarea::Host host;
    host.ctx = &s;
    host.in_sight = in_sight;
    host.place = place;
    uint32_t rng = 11;
    const int made = sp.spawn(g.nav, mobarea::Rule::FinaleList, feet, true, 0, 0, 200, 0.f, &rng, host);
    // 48 ring areas, 64 each: room for all 200, over at least 4 areas.
    CHECK_EQ(made, 200);
    std::vector<int> uniq;
    for (int a : s.areas) {
        bool seen = false;
        for (int u : uniq) seen = seen || u == a;
        if (!seen) uniq.push_back(a);
    }
    CHECK(uniq.size() >= 4);
    // No area got more than its 64.
    for (int u : uniq) {
        int n = 0;
        for (int a : s.areas) n += a == u;
        CHECK(n <= 64);
    }
}

TEST_MAIN()

// v0.62.4 two survivors far apart: the areas come from around each of them, and none is within
// the safety range of either (a mob never forms in front of the one further on).
TEST(mob_areas_come_from_every_survivor_and_keep_clear_of_each) {
    Grid g;
    build(&g);
    const float team[2][3] = {{50, 50, 0}, {1150, 50, 0}};  // the two bottom corners
    mobarea::Spawner sp;
    std::vector<int> cand;
    sp.collect(g.nav, mobarea::Rule::Normal, team, 2, true, 250, 400, &cand);
    bool near_a = false, near_b = false;
    for (int a : cand) {
        const vnavfmt::VnavArea& ar = g.areas[static_cast<size_t>(a)];
        const float cx = (ar.x0 + ar.x1) * 0.5f, cy = (ar.y0 + ar.y1) * 0.5f;
        for (int s = 0; s < 2; ++s) {
            const float dx = cx - team[s][0], dy = cy - team[s][1];
            CHECK(dx * dx + dy * dy >= 250.f * 250.f);
            if (dx * dx + dy * dy <= 400.f * 400.f) (s == 0 ? near_a : near_b) = true;
        }
    }
    CHECK(near_a && near_b);
    // The one-survivor call is the same as a team of one.
    std::vector<int> one, one_team;
    sp.collect(g.nav, mobarea::Rule::Normal, team[1], true, 250, 400, &one);
    sp.collect(g.nav, mobarea::Rule::Normal, &team[1], 1, true, 250, 400, &one_team);
    CHECK(one == one_team);
    std::printf("  two survivors: %d candidate areas, around both\n", static_cast<int>(cand.size()));
}
