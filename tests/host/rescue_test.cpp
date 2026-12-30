// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.0.6 the rescue closets (game/rescue.h): who waits where and when, and who frees them.
#include <math.h>

#include <algorithm>

#include "nav_maker.h"
#include "rescue.h"
#include "test.h"

using rescue::Door;
using rescue::Event;
using rescue::kNobody;

namespace {

// A hall of 60 areas along x, 200 each way; closets are rooms of one area beside it.
struct Level {
    NavMaker n;
    std::vector<int> hall;
    struct Leaf {
        float x;
        Door state;
    };
    std::vector<Leaf> doors;
    struct Room {
        float x;
        bool door;
        uint32_t attr;
        int area;
    };
    std::vector<Room> rooms;
    std::vector<rescue::Mate> team;
    rescue::Closets closets;
    rescue::Scene s;
    std::vector<Event> ev;   // what happened since the last look at it
    float seen_from = -1e9f, seen_to = -1e9f;  // places with x between them are in somebody's sight
    float clear_from = 1e9f;                   // from there on nothing is in the way
    double now = 0;

    explicit Level(int length = 60) {
        for (int i = 0; i < length; ++i) {
            const float x = static_cast<float>(i) * 200.f;
            hall.push_back(n.area(x, 0, x + 200.f, 200.f));
            if (i) n.link(hall[static_cast<size_t>(i) - 1], hall.back());
        }
    }
    void room(int at, bool door, uint32_t attr = 0) {
        const float x = static_cast<float>(at) * 200.f;
        const int a = n.area(x, -200.f, x + 200.f, 0, 0, attr);
        n.link(a, hall[static_cast<size_t>(at)]);
        rooms.push_back({x + 100.f, door, attr, a});
    }
    void begin() {
        CHECK(n.build());
        n.mesh.compute_flow(hall.front(), hall.back());
        for (const Room& r : rooms) {
            if (r.door) doors.push_back({r.x, Door::Shut});
        }
        auto door_in = [this](const float lo[3], const float hi[3]) {
            for (size_t d = 0; d < doors.size(); ++d)
                if (doors[d].x + 28.f >= lo[0] && doors[d].x - 28.f <= hi[0] && 4.f >= lo[1] && -4.f <= hi[1]) return static_cast<int>(d);
            return -1;
        };
        auto state = [this](int d) { return doors[static_cast<size_t>(d)].state; };
        for (size_t k = 0; k < rooms.size(); ++k) {
            const float at[3] = {rooms[k].x, -100.f, 1.f};
            closets.add(static_cast<int>(k) + 500, at, 90.f, &n.mesh, door_in, state);
        }
        s.nav = &n.mesh;
        s.left_start = true;
        s.door = state;
        s.clear = [this](const float from[3], const float to[3]) { return from[0] >= clear_from && to[0] >= clear_from; };
        s.watched = [this](const float at[3], int) { return at[0] >= seen_from && at[0] <= seen_to; };
    }
    rescue::Mate& mate(bool human, float x) {
        team.emplace_back();
        rescue::Mate& m = team.back();
        m.here = m.alive = m.able = true;
        m.human = human;
        move(static_cast<int>(team.size()) - 1, x);
        return m;
    }
    void move(int k, float x, float y = 100.f) {
        rescue::Mate& m = team[static_cast<size_t>(k)];
        m.pos[0] = m.middle[0] = x;
        m.pos[1] = m.middle[1] = y;
        m.middle[2] = 36.f;
        const float at[3] = {x, y, 10.f};
        m.area = n.mesh.find_area(at);
    }
    void die(int k, float since = 0) {
        rescue::Mate& m = team[static_cast<size_t>(k)];
        m.alive = m.able = false;
        m.dead_for = since;
    }
    void run(float seconds, float dt = 1.f / 32) {
        for (float t = 0; t < seconds - 1e-4f; t += dt) step(dt);
    }
    void step(float dt = 1.f / 32) {
        now += static_cast<double>(dt);
        for (rescue::Mate& m : team)
            if (!m.alive) m.dead_for += dt;
        s.team = team.data();
        s.count = static_cast<int>(team.size());
        const size_t had = ev.size();
        closets.update(dt, s, &ev);
        for (size_t k = had; k < ev.size(); ++k) obey(ev[k]);
    }
    void obey(const Event& e) {  // as the game does
        if (e.type == Event::ShutDoor) doors[static_cast<size_t>(e.door)].state = Door::Shut;
        if (e.type == Event::Free) {
            rescue::Mate& m = team[static_cast<size_t>(e.who)];
            m.alive = m.able = true;
            m.dead_for = 0;
        }
    }
    void open(int door, int by) {
        doors[static_cast<size_t>(door)].state = Door::Open;
        const size_t had = ev.size();
        closets.opened(door, by, &ev);
        for (size_t k = had; k < ev.size(); ++k) obey(ev[k]);
    }
    int number(Event::Type t) const {
        return static_cast<int>(std::count_if(ev.begin(), ev.end(), [&](const Event& e) { return e.type == t; }));
    }
    const Event* first(Event::Type t) const {
        for (const Event& e : ev)
            if (e.type == t) return &e;
        return nullptr;
    }
    std::vector<Event> take() {
        std::vector<Event> r;
        r.swap(ev);
        return r;
    }
};

}  // namespace

TEST(a_closet_is_the_areas_up_to_its_door) {
    Level l;
    l.room(5, true);
    l.room(20, false);
    l.begin();
    const std::vector<rescue::Spot>& p = l.closets.spots();
    CHECK(p.size() == 2 && p[0].entity == 500 && p[0].areas.size() == 1 && p[0].areas[0] == l.rooms[0].area && p[0].doors.size() == 1);
    CHECK(l.n.mesh.spawn_attr(l.rooms[0].area) & navm::kNavRescueCloset);
    CHECK(!(l.n.mesh.spawn_attr(l.hall[5]) & navm::kNavRescueCloset));
    // Without a door it goes on into the hall, 350 from the room's middle.
    CHECK(p[1].doors.empty() && p[1].areas.size() == 4);
    CHECK(l.n.mesh.spawn_attr(l.hall[20]) & navm::kNavRescueCloset);
    CHECK(!(l.n.mesh.spawn_attr(l.hall[23]) & navm::kNavRescueCloset));
}

TEST(a_door_that_stands_open_as_the_round_begins_is_no_rescue_door) {
    Level l;
    l.room(5, true);
    l.doors.push_back({1100.f, Door::Open});
    l.rooms[0].door = false;  // (begin() would put a shut one there)
    l.begin();
    CHECK(l.closets.spots()[0].doors.empty() && l.closets.spots()[0].areas.size() == 1);
}

TEST(one_dead_for_a_minute_waits_in_the_nearest_closet) {
    Level l;
    l.room(12, true);
    l.room(6, true);
    l.room(9, true);
    l.begin();
    l.mate(true, 300.f);
    l.mate(false, 500.f);
    l.run(5);
    CHECK(l.ev.empty());
    l.die(1);
    l.run(59);
    CHECK(l.ev.empty() && l.closets.waiting(1) < 0);
    while (!l.number(Event::Waits) && l.now < 80) l.step();
    CHECK(l.number(Event::Waits) == 1 && l.team[1].dead_for >= 60.f && l.team[1].dead_for < 63.f);
    const Event e = *l.first(Event::Waits);
    CHECK(e.who == 1 && e.spot == 1 && l.closets.waiting(1) == 1 && l.closets.waiting(0) < 0);
    // It calls after a second, and every six.
    const double t = l.now;
    l.take();
    while (!l.number(Event::Calls) && l.now < t + 20) l.step();
    CHECK(l.now - t < 1.1 && l.first(Event::Calls)->who == 1 && l.first(Event::Calls)->spot == 1);
    l.take();
    l.run(5.9f);
    CHECK(!l.number(Event::Calls));
    l.run(0.2f);
    CHECK(l.number(Event::Calls) == 1);
}

TEST(a_player_comes_before_a_bot_and_then_the_one_dead_longest) {
    Level l;
    for (int k = 4; k <= 10; ++k) l.room(k, true);
    l.begin();
    l.mate(true, 300.f);
    l.mate(false, 300.f);
    l.mate(false, 300.f);
    l.mate(true, 300.f);
    l.die(1, 80);
    l.die(2, 200);
    l.die(3, 65);
    l.run(0.5f);  // the first look, and 0.1 s after each the next
    CHECK(l.ev.size() == 3 && l.ev[0].who == 3 && l.ev[1].who == 2 && l.ev[2].who == 1);
    CHECK(l.ev[0].spot == 0 && l.ev[1].spot == 1 && l.ev[2].spot == 2);
}

TEST(whoever_opens_the_door_frees_them) {
    Level l;
    l.room(5, true);
    l.begin();
    l.mate(true, 300.f);
    l.mate(false, 300.f);
    l.die(1, 60);
    l.run(3);
    CHECK(l.closets.waiting(1) == 0);
    l.take();
    l.open(0, 0);
    CHECK(l.ev.size() == 1 && l.ev[0].type == Event::Free && l.ev[0].who == 1 && l.ev[0].by == 0 && l.ev[0].door == 0 && l.ev[0].spot == 0);
    CHECK(l.closets.waiting(1) < 0 && l.closets.spots()[0].used == 1);
    // A closet serves once, outside a finale.
    l.take();
    l.die(1, 60);
    l.run(10);
    CHECK(l.ev.empty());
}

TEST(a_closet_opened_empty_is_used_up) {
    Level l;
    l.room(5, true);
    l.room(8, true);
    l.begin();
    l.mate(true, 300.f);
    l.mate(false, 300.f);
    l.open(0, 0);
    CHECK(l.ev.empty() && l.closets.spots()[0].used == 1);
    l.die(1, 60);
    l.run(3);
    CHECK(l.closets.waiting(1) == 1);
}

TEST(a_survivor_who_sees_them_near_by_frees_them_too) {
    Level l;
    l.room(8, false);
    l.begin();
    l.mate(true, 300.f);
    l.mate(false, 760.f);
    l.mate(false, 300.f);
    l.die(2, 60);
    while (l.closets.waiting(2) < 0 && l.now < 1) l.step();
    CHECK(l.closets.waiting(2) == 0 && l.now < 0.2);  // a frame for each survivor's ways
    l.take();
    l.clear_from = 0;
    l.run(1.4f);
    CHECK(!l.number(Event::Free));
    l.run(0.2f);  // 1.5 s; the bot is 961 away, the player further than 1000
    CHECK(l.number(Event::Free) == 1 && l.first(Event::Free)->by == 1 && l.first(Event::Free)->door == -1);

    Level far;
    far.room(8, false);
    far.begin();
    far.mate(true, 300.f);
    far.mate(false, 700.f);
    far.mate(false, 300.f);
    far.die(2, 60);
    far.clear_from = 0;
    far.team[1].able = false;  // down: it frees nobody
    far.run(6);
    CHECK(far.closets.waiting(2) == 0);
    far.move(0, 760.f);
    far.run(0.6f);
    CHECK(far.closets.waiting(2) < 0 && far.first(Event::Free)->by == 0);
}

TEST(what_is_in_sight_or_has_somebody_in_it_is_passed_over) {
    Level l;
    l.room(5, false);
    l.room(8, false);
    l.room(3, true);
    l.begin();
    l.mate(true, 100.f);
    l.mate(false, 100.f);
    l.die(1, 60);
    l.seen_from = 0, l.seen_to = 1200.f;
    // The shut one may be in sight, and a shut one comes before any other.
    l.run(1);
    CHECK(l.closets.waiting(1) == 2);

    Level o;
    o.room(5, false);
    o.room(8, false);
    o.begin();
    o.mate(true, 100.f);
    o.mate(false, 100.f);
    o.die(1, 60);
    o.seen_from = 0, o.seen_to = 1200.f;
    o.run(1);
    CHECK(o.closets.waiting(1) == 1);

    Level in;
    in.room(5, false);
    in.room(8, false);
    in.begin();
    in.mate(true, 1100.f);  // in the hall's area before it, which is the closet's
    in.mate(false, 100.f);
    in.die(1, 60);
    in.run(1);
    CHECK(in.closets.waiting(1) == 1);
}

TEST(a_door_left_open_is_shut_first) {
    Level l;
    l.room(5, true);
    l.begin();
    l.mate(true, 300.f);
    l.mate(false, 300.f);
    l.doors[0].state = Door::Open;  // an infected's hand, say: nobody waited, and no survivor opened it
    l.die(1, 60);
    l.step();
    CHECK(l.ev.size() == 1 && l.ev[0].type == Event::ShutDoor && l.ev[0].door == 0 && l.closets.waiting(1) < 0);
    l.run(2.4f);
    CHECK(l.closets.waiting(1) < 0);
    l.run(0.3f);
    CHECK(l.closets.waiting(1) == 0);
    // One that is gone is no door any more.
    Level g;
    g.room(5, true);
    g.begin();
    g.mate(true, 300.f);
    g.mate(false, 300.f);
    g.doors[0].state = Door::Gone;
    g.die(1, 60);
    g.run(1);
    CHECK(g.closets.waiting(1) == 0 && !g.number(Event::ShutDoor));
}

TEST(left_behind_they_wait_somewhere_else) {
    Level l;
    l.room(5, true);
    l.room(25, true);
    l.begin();
    l.mate(true, 300.f);
    l.mate(false, 300.f);
    l.die(1, 60);
    l.run(1);
    CHECK(l.closets.waiting(1) == 0);
    l.take();
    l.move(0, 1100.f + 2300.f);  // more than a new one may be away, but not lost yet
    l.run(6);
    CHECK(l.closets.waiting(1) == 0);
    l.move(0, 1100.f + 2700.f);
    l.run(6);
    CHECK(l.number(Event::Abandoned) == 1 && l.first(Event::Abandoned)->who == 1 && l.first(Event::Abandoned)->spot == 0);
    CHECK(l.closets.waiting(1) == 1 && l.closets.spots()[0].used == 0);
    // Too far from everybody there is none.
    Level f;
    f.room(15, true);
    f.begin();
    f.mate(true, 300.f);
    f.mate(false, 300.f);
    f.die(1, 60);
    f.run(6);
    CHECK(f.ev.empty());
}

TEST(an_event_brings_them_back_at_once) {
    Level l;
    l.room(5, true);
    l.begin();
    l.mate(true, 300.f);
    l.mate(false, 300.f);
    l.die(1, 60);
    l.run(1);
    l.take();
    l.s.event = true;
    l.run(2.6f);
    CHECK(l.number(Event::Free) == 1 && l.first(Event::Free)->by == kNobody && l.first(Event::Free)->who == 1 && l.team[1].alive);
    // While it goes on nobody new waits anywhere.
    l.room(6, true);
    l.take();
    l.die(1, 60);
    l.run(6);
    CHECK(l.ev.empty());
}

TEST(nothing_before_they_left_the_start_or_where_the_mode_has_none) {
    Level l;
    l.room(5, true);
    l.begin();
    l.mate(true, 300.f);
    l.mate(false, 300.f);
    l.die(1, 90);
    l.s.left_start = false;
    l.run(6);
    CHECK(l.ev.empty());
    l.s.left_start = true;
    l.s.allowed = false;
    l.run(6);
    CHECK(l.ev.empty());
    l.s.allowed = true;
    l.run(3);
    CHECK(l.closets.waiting(1) == 0);
}

TEST(in_a_finale_any_place_and_any_time) {
    Level l;
    for (size_t k = 0; k < l.hall.size(); ++k) l.n.m.areas[static_cast<size_t>(l.hall[k])].l4d2_flags = navm::kNavFinale;
    l.room(15, true, navm::kNavFinale);
    l.room(3, true);  // near, but no finale's
    l.begin();
    l.mate(true, 300.f);
    l.mate(false, 300.f);
    l.mate(false, 300.f);
    l.mate(true, 300.f);
    CHECK(l.closets.spots()[0].finale && !l.closets.spots()[1].finale);
    l.die(2);
    l.die(1);
    l.die(3, 500);
    l.run(1);
    // The first of the team, 2800 away.
    CHECK(l.closets.waiting(1) == 0 && l.closets.waiting(3) < 0);
    l.open(0, 0);
    l.doors[0].state = Door::Shut;
    l.run(3);
    CHECK(l.closets.waiting(2) == 0 && l.closets.spots()[0].used == 1);  // again
}

TEST(before_an_arenas_event_its_own_places_after_a_minute) {
    auto level = [](bool done, float dead) {
        Level l;
        for (size_t k = 0; k < l.hall.size(); ++k) l.n.m.areas[static_cast<size_t>(l.hall[k])].l4d2_flags = navm::kNavBattlefield;
        l.room(15, true, navm::kNavBattlefield);
        l.begin();
        l.mate(true, 300.f);
        l.mate(false, 300.f);
        l.s.arena_done = done;
        l.die(1, dead);
        l.run(1);
        const bool waits = l.closets.waiting(1) == 0;
        l.s.arena = true;  // the panic goes on: whoever waits goes on waiting
        l.run(3);
        CHECK(waits == (l.closets.waiting(1) == 0));
        return waits;
    };
    CHECK(level(false, 60));
    CHECK(!level(false, 30));
    CHECK(!level(true, 60));  // 2800 away: too far for an ordinary one
}

TEST(whoever_lives_again_does_not_wait) {
    Level l;
    l.room(5, true);
    l.begin();
    l.mate(true, 300.f);
    l.mate(false, 300.f);
    l.die(1, 60);
    l.run(1);
    CHECK(l.closets.waiting(1) == 0);
    l.take();
    l.team[1].alive = l.team[1].able = true;  // a defibrillator
    l.step();
    CHECK(l.closets.waiting(1) < 0 && l.ev.empty() && l.closets.spots()[0].used == 0);
}

TEST(the_ways_to_many_are_the_ways_to_each) {
    // A field of 20 x 20 areas with holes and steps.
    NavMaker n;
    uint32_t r = 12345;
    auto rnd = [&](uint32_t m) {
        r ^= r << 13, r ^= r >> 17, r ^= r << 5;
        return r % m;
    };
    std::vector<int> at(400, -1);
    for (int y = 0; y < 20; ++y)
        for (int x = 0; x < 20; ++x) {
            if (rnd(5) == 0) continue;
            const float fx = static_cast<float>(x) * 100.f, fy = static_cast<float>(y) * 100.f;
            at[static_cast<size_t>(y * 20 + x)] = n.area(fx, fy, fx + 100.f, fy + 100.f, static_cast<float>(rnd(4)) * 14.f);
        }
    for (int y = 0; y < 20; ++y)
        for (int x = 0; x < 20; ++x) {
            const int a = at[static_cast<size_t>(y * 20 + x)];
            if (a < 0) continue;
            if (x < 19 && at[static_cast<size_t>(y * 20 + x + 1)] >= 0) n.link(a, at[static_cast<size_t>(y * 20 + x + 1)], rnd(4) != 0);
            if (y < 19 && at[static_cast<size_t>(y * 20 + x + 20)] >= 0) n.link(a, at[static_cast<size_t>(y * 20 + x + 20)], rnd(4) != 0);
        }
    CHECK(n.build());
    const int count = static_cast<int>(n.mesh.area_count());
    rescue::Cost cost;
    cost.nav = &n.mesh;
    int found = 0, none = 0;
    for (int k = 0; k < 40; ++k) {
        const int start = static_cast<int>(rnd(static_cast<uint32_t>(count)));
        std::vector<int> goals;
        for (int g = 0; g < 12; ++g) goals.push_back(g == 5 ? -1 : static_cast<int>(rnd(static_cast<uint32_t>(count))));
        std::vector<navm::NavMesh::Way> w;
        n.mesh.ways_from(start, cost, navm::NavMesh::kSurvivors, 1e9f, goals, &w);
        CHECK(w.size() == goals.size());
        for (size_t g = 0; g < goals.size(); ++g) {
            if (goals[g] < 0) {
                CHECK(w[g].length < 0);
                continue;
            }
            std::vector<navm::NavMesh::Way> one;
            n.mesh.ways_from(start, cost, navm::NavMesh::kSurvivors, 1e9f, {goals[g]}, &one);
            CHECK(fabsf(one[0].length - w[g].length) < 0.01f && one[0].before == w[g].before);
            if (goals[g] == start) CHECK(w[g].length == 0 && w[g].before < 0);
            (w[g].length >= 0 ? found : none)++;
            // A limit cuts off what is longer.
            if (w[g].length > 50.f) {
                n.mesh.ways_from(start, cost, navm::NavMesh::kSurvivors, w[g].length - 1.f, {goals[g]}, &one);
                CHECK(one[0].length < 0 || one[0].length <= w[g].length - 1.f);
            }
        }
    }
    CHECK(found > 200 && none > 5);
}

TEST_MAIN()
