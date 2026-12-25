// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.0 source/game/use_search.h: what USE acts on and what is outlined, by the game's rules
// (docs/SPEC_use.md). The eye is 62 above the origin and looks along +x.
#include <cmath>
#include <cstring>
#include <vector>

#include "box_map.h"
#include "collision.h"
#include "test.h"
#include "use_search.h"

namespace {

struct Room {
    BoxMap map;
    coll::World world;
    std::vector<use::Thing> things;
    std::vector<use::Box> bodies;
    use::Query q;
    use::Found act, look;

    Room() {
        map.box(-2048, -2048, -64, 2048, 2048, 0);
        q.eye[2] = 62.f;
    }
    // A thing whose middle is at (x, y, z) with these half sizes. Returns its number.
    int put(float x, float y, float z, float half = 4.f, int priority = 1) {
        use::Thing t;
        for (int k = 0; k < 3; ++k) t.lo[k] = -half, t.hi[k] = half;
        t.at[3] = x, t.at[7] = y, t.at[11] = z;
        t.id = static_cast<int>(things.size());
        t.priority = priority;
        things.push_back(t);
        return t.id;
    }
    // A door: a brush model of the map, 4 thick, across the view at x.
    int door(float x, int priority) {
        const float lo[3] = {x, -64, 0}, hi[3] = {x + 4, 64, 128};
        const int m = static_cast<int>(map.models.size());
        map.entity("\"classname\" \"func_door\"\n", lo, hi);
        use::Thing t;
        std::memcpy(t.lo, lo, 12);
        std::memcpy(t.hi, hi, 12);
        t.id = static_cast<int>(things.size());
        t.model = m;
        t.priority = priority;
        things.push_back(t);
        return t.id;
    }
    int mate(float x, float y, bool down) {
        use::Thing t;
        t.kind = use::Kind::Mate;
        t.lo[0] = t.lo[1] = -16, t.hi[0] = t.hi[1] = 16, t.hi[2] = 71;
        t.at[3] = x, t.at[7] = y;
        t.id = static_cast<int>(things.size());
        t.priority = down ? use::kOver : 0;
        t.glows = false;
        things.push_back(t);
        return t.id;
    }
    void aim(float x, float y, float z) {
        const float d[3] = {x - q.eye[0], y - q.eye[1], z - q.eye[2]}, l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        for (int k = 0; k < 3; ++k) q.fwd[k] = d[k] / l;
    }
    void run() {
        world.init(map.view());
        again();
    }
    void again() { use::Search(things, bodies, &world).both(q, &act, &look); }
};

}  // namespace

TEST(the_one_nearest_to_the_view_line) {
    Room r;
    const int left = r.put(60, 20, 62), right = r.put(60, -12, 62);
    r.run();
    CHECK_EQ(r.act.thing, right);
    CHECK_EQ(r.look.thing, right);
    CHECK(r.act.near && r.look.near);
    r.aim(60, 20, 62);  // the line meets the other
    r.again();
    CHECK_EQ(r.act.thing, left);
    r.aim(0, 100, 62);  // past both, more than 35 degrees off
    r.again();
    CHECK_EQ(r.act.thing, -1);
}

TEST(within_reach_first) {
    Room r;
    const int far = r.put(300, 0, 62), near = r.put(70, 30, 62);
    r.run();
    CHECK_EQ(r.look.thing, near);  // though the line meets the other
    CHECK_EQ(r.act.thing, near);
    r.things[static_cast<size_t>(near)].at[7] = 120;  // out of the cone
    r.again();
    CHECK_EQ(r.look.thing, far);
    CHECK(!r.look.near);
    CHECK_EQ(r.act.thing, -1);
    r.things[static_cast<size_t>(far)].at[3] = 510;  // its box begins at 506
    r.again();
    CHECK_EQ(r.look.thing, -1);
}

// The distance is from over the feet, at the eye's height, to the box.
TEST(how_far_reach_goes) {
    Room r;
    const int t = r.put(99.5f, 0, 62);  // its near face at 95.5
    r.run();
    CHECK_EQ(r.act.thing, t);
    r.things[0].at[3] = 100.5f;
    r.again();
    CHECK_EQ(r.act.thing, -1);
    CHECK_EQ(r.look.thing, t);
    CHECK(!r.look.near);
    r.q.feet[0] = 5;  // the eye may lean out from over the feet
    r.again();
    CHECK_EQ(r.act.thing, t);
}

TEST(what_goes_before_the_rest) {
    Room r;
    const int gun = r.put(60, 0, 62), can = r.put(60, 25, 62, 4, use::kOver);
    r.run();
    CHECK_EQ(r.act.thing, can);  // though the line meets the gun
    r.things[static_cast<size_t>(can)].priority = 1;
    r.again();
    CHECK_EQ(r.act.thing, gun);
    r.things[static_cast<size_t>(gun)].priority = 0;  // a physics prop nobody made usable, a shut saferoom door
    r.again();
    CHECK_EQ(r.act.thing, can);
}

TEST(walls_hide_and_usable_things_do_not) {
    Room r;
    const int gun = r.put(80, 0, 62);
    r.map.box(40, -64, 0, 44, 64, 128);
    r.run();
    CHECK_EQ(r.act.thing, -1);
    Room d;
    const int door = d.door(40, 0), behind = d.put(80, 10, 62);
    d.run();
    CHECK_EQ(d.act.thing, behind);  // lines look past usable things ...
    d.things[static_cast<size_t>(door)].priority = use::kOver;  // ... but not past these
    d.again();
    CHECK_EQ(d.act.thing, door);
    d.things[static_cast<size_t>(door)].priority = 1;  // an ordinary door: the line meets it
    d.again();
    CHECK_EQ(d.act.thing, door);
    CHECK_EQ(gun, 0);
    // Half hidden: the nearest point is behind the post, the middle is free.
    Room h;
    const int crate = h.put(80, 30, 62, 20);
    h.map.box(40, 0, 0, 42, 7, 128);
    h.aim(80, 0, 62);
    h.run();
    CHECK_EQ(h.act.thing, crate);
}

// [Bin] a brush door is usable, but the game's client does not know: it is not outlined and hides things.
TEST(what_only_the_server_knows) {
    Room r;
    const int door = r.door(40, 1), behind = r.put(80, 10, 62);
    r.things[static_cast<size_t>(door)].known = false;
    r.run();
    CHECK_EQ(r.act.thing, door);
    CHECK_EQ(r.look.thing, -1);
    CHECK_EQ(behind, 1);
}

TEST(somebody_in_between) {
    Room r;
    const int gun = r.put(80, 0, 62);
    r.bodies.push_back({{30, -16, 0}, {62, 16, 71}});  // an infected
    r.run();
    CHECK_EQ(r.act.thing, -1);
    r.bodies.clear();
    const int mate = r.mate(46, 0, false);  // a survivor who stands hides nothing
    r.again();
    CHECK_EQ(r.act.thing, gun);
    r.things[static_cast<size_t>(mate)].priority = use::kOver;  // who is down goes before any gun
    r.again();
    CHECK_EQ(r.act.thing, mate);
    r.things[static_cast<size_t>(mate)].at[7] = 22;  // and beside the line, too
    r.again();
    CHECK_EQ(r.act.thing, mate);
}

// [Bin] with a gas can in hand only what is straight ahead counts.
TEST(the_narrow_cone) {
    Room r;
    const int t = r.put(60, 20, 62);  // 15 degrees off
    r.run();
    CHECK_EQ(r.act.thing, t);
    r.q.least = use::kCarrying;
    r.again();
    CHECK_EQ(r.act.thing, -1);
    r.aim(60, 15, 62);
    r.again();
    CHECK_EQ(r.act.thing, t);
}

// What lies turned is met as it lies.
TEST(turned_boxes) {
    Room r;
    const int t = r.put(70, 0, 62);
    use::Thing& plank = r.things[0];
    plank.lo[0] = -30, plank.hi[0] = 30;
    const float c = std::cos(0.7853982f);
    plank.at[0] = c, plank.at[1] = -c, plank.at[4] = c, plank.at[5] = c;  // its length runs from (49, -21) to (91, 21)
    r.aim(52, -18, 62);
    r.run();
    CHECK_EQ(r.act.thing, t);
    CHECK_NEAR(use::upright(plank).hi[1], 24.04f, 0.1f);
}

// [Bin] a wider box ("trigger bounds") has its point looked for nearer to the eye, which costs it a little.
TEST(wider_boxes) {
    Room r;
    const int shelf = r.put(60, 19, 62), other = r.put(60, -22, 62);
    use::Thing& s = r.things[static_cast<size_t>(shelf)];
    s.lo[0] = -30, s.hi[0] = 30, s.lo[1] = -5, s.hi[1] = 5;  // beside the view, from 30 to 90
    r.run();
    CHECK_EQ(r.act.thing, shelf);  // seen at (48, 14), 16 degrees off; the other 18
    s.wider = 24;
    r.again();
    CHECK_EQ(r.act.thing, other);  // now at (30, 14), 25 degrees off
}

// What the lines look past is there again afterwards.
TEST(the_world_is_left_as_it_was) {
    Room r;
    r.door(40, 0);
    r.put(80, 10, 62);
    r.run();
    const float zero[3] = {0, 0, 0}, to[3] = {200, 0, 62};
    coll::Trace tr;
    r.world.trace(r.q.eye, to, zero, zero, use::kSight, &tr);
    CHECK_NEAR(tr.end[0], 40.f, 0.1f);
}

TEST_MAIN()
