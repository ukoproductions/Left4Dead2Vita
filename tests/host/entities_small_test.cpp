// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.0 The entity system's smaller classes (source/game/entities_small.cpp, map_scene.h): buttons,
// buttons to hold, box-shaped volumes, what hangs on an animated prop, scenes, the journal, and the
// triggers and hazards only a few chapters use. On maps made of boxes, then on the real ones if converted
// (build/conv_066).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "bot_path.h"
#include "box_map.h"
#include "collision.h"
#include "entities.h"
#include "test.h"
#include "vmap_reader.h"

namespace {

constexpr char E = 0x1b;  // compiled lumps separate output fields with ESC
constexpr float kDt = 1.f / 60.f;

std::string kv(std::initializer_list<const char*> pairs) {
    std::string s;
    int n = 0;
    for (const char* p : pairs) s += std::string("\"") + p + (n++ & 1 ? "\"\n" : "\" ");
    return s;
}
std::string out(const char* name, const char* target, const char* input, const char* param = "", float delay = 0, int times = -1) {
    char b[256];
    snprintf(b, sizeof b, "\"%s\" \"%s%c%s%c%s%c%g%c%d\"\n", name, target, E, input, E, param, E, delay, E, times);
    return b;
}
// An output that leaves a word: info_director's FireConceptToAny is what the log below reads.
std::string say(const char* name, const char* word) { return out(name, "director", "FireConceptToAny", word); }

// A map, its world and its entities, a survivor in it, and what the words said when.
struct Stage {
    BoxMap map;
    std::vector<uint8_t> file;  // or a converted map
    vmapfmt::VmapView v;
    coll::World world;
    ent::System s;
    ent::PlayerView pv;
    ent::Effects fx;
    std::vector<ent::Body> others;
    std::string heard;  // "word word"
    std::vector<float> when;
    std::vector<int> who;

    Stage() {
        map.box(-2048, -2048, -64, 2048, 2048, 0);
        map.entity(kv({"classname", "info_director", "targetname", "director"}));
        pv.present = pv.alive = true;
        at(-1000, -1000, 0);
        look(1, 0, 0);
    }
    void at(float x, float y, float z) {
        const float d[3] = {x - pv.feet[0], y - pv.feet[1], z - pv.feet[2]};
        for (int a = 0; a < 3; ++a) pv.feet[a] += d[a];
        std::memcpy(pv.eye, pv.feet, 12);
        pv.eye[2] += 62.f;
    }
    void look(float x, float y, float z) {
        const float l = std::sqrt(x * x + y * y + z * z);
        pv.fwd[0] = x / l, pv.fwd[1] = y / l, pv.fwd[2] = z / l;
    }
    bool start(const char* name = "boxes") {
        v = map.view();
        world.init(v);
        return s.init(v, &world, name);
    }
    bool open(const char* name) {
        const std::string p = std::string(L4D2VITA_ROOT) + "/build/conv_066/maps/" + name + ".vmap";
        std::error_code ec;
        const auto n = std::filesystem::file_size(p, ec);
        if (ec) {
            std::printf("  (skipped: %s is not converted)\n", name);
            return false;
        }
        file.resize(static_cast<size_t>(n));
        std::ifstream f(p, std::ios::binary);
        f.read(reinterpret_cast<char*>(file.data()), static_cast<std::streamsize>(n));
        const char* err = "";
        if (!f || !vmapfmt::parse_vmap(file.data(), file.size(), &v, &err)) {
            std::printf("  %s: %s\n", name, err);
            CHECK(false);
            return false;
        }
        world.init(v);
        CHECK(s.init(v, &world, name));
        return true;
    }
    void tick(float seconds = 0) {
        const int n = seconds <= 0 ? 1 : static_cast<int>(std::lround(seconds / kDt));
        for (int i = 0; i < n; ++i) {
            fx = ent::Effects();
            pv.others = others.empty() ? nullptr : others.data();
            pv.other_count = static_cast<int>(others.size());
            s.update(kDt, pv, &fx);
            pv.use = false;
            for (const ent::DirectorCommand& c : s.director_commands()) {
                if (c.kind != ent::DirectorCommand::FireConcept) continue;
                heard += (heard.empty() ? "" : " ") + c.param;
                when.push_back(s.now());
                who.push_back(c.activator);
            }
            s.director_commands().clear();
        }
    }
    void use() {
        pv.use = true;
        tick();
    }
    std::string take() {
        std::string r;
        r.swap(heard);
        when.clear();
        who.clear();
        return r;
    }
};
bool is(const std::string& got, const char* want) {
    if (got == want) return true;
    std::printf("  heard \"%s\", not \"%s\"\n", got.c_str(), want);
    return false;
}

const float kLo[3] = {0, -10, 40}, kHi[3] = {20, 10, 60};  // a button 20 on a side in front of whoever stands at -40

}  // namespace

// [SDK] CBaseButton: in by its size less 2 less the lip, a wait, and out again by itself.
TEST(a_button_goes_in_waits_and_comes_back) {
    Stage st;
    const int b = st.map.entity(kv({"classname", "func_button", "targetname", "b", "origin", "10 0 50", "movedir", "0 0 0", "speed", "20", "lip", "0", "wait", "2",
                                    "spawnflags", "1024", "sounds", "3"}) +
                                    say("OnPressed", "pressed") + say("OnIn", "in") + say("OnOut", "out"),
                                kLo, kHi);
    CHECK(st.start());
    st.tick(0.2f);
    st.at(-40, 0, 0);
    st.look(1, 0, -0.1f);
    st.use();
    st.tick();
    CHECK(is(st.take(), "pressed"));
    CHECK_EQ(st.s.sound_commands().size(), size_t{1});
    CHECK(!st.s.sound_commands().empty() && st.s.sound_commands()[0].name == "Buttons.snd3");
    st.s.sound_commands().clear();
    st.use();  // it moves: nobody presses it
    // A lip of 0 is none given: 4. 20 - 2 - 4 = 14 units at 20 a second.
    st.tick(0.6f);
    CHECK(is(st.take(), ""));
    st.tick(0.2f);
    CHECK(is(st.take(), "in"));
    CHECK_NEAR(st.s.offset(b)[0], 14.f, 0.01f);
    st.use();  // in: only a toggle button hears that
    st.tick(1.6f);
    CHECK(is(st.take(), ""));
    CHECK_NEAR(st.s.offset(b)[0], 14.f, 0.01f);
    st.tick(1.2f);
    CHECK(is(st.take(), "out"));
    CHECK_NEAR(st.s.offset(b)[0], 0.f, 0.01f);
    CHECK(st.s.sound_commands().empty());  // out by itself without a sound
    st.use();
    st.tick();
    CHECK(is(st.take(), "pressed"));
}

TEST(buttons_that_toggle_stay_or_are_locked) {
    Stage st;
    const float lo2[3] = {0, 290, 40}, hi2[3] = {20, 310, 60}, lo3[3] = {0, 590, 40}, hi3[3] = {20, 610, 60};
    st.map.entity(kv({"classname", "func_button", "targetname", "toggle", "movedir", "0 0 0", "wait", "3", "spawnflags", "1057", "sounds", "1"}) + say("OnPressed", "pressed") +
                      say("OnIn", "in") + say("OnOut", "out"),
                  kLo, kHi);
    const int stays = st.map.entity(kv({"classname", "func_button", "targetname", "stays", "wait", "-1", "speed", "100", "spawnflags", "1024"}) + say("OnPressed", "pressed") + say("OnIn", "in") +
                                        say("OnOut", "out"),
                                    lo2, hi2);
    const int locked = st.map.entity(kv({"classname", "func_button", "targetname", "locked", "wait", "3", "speed", "100", "spawnflags", "3073", "locked_sound", "7"}) +
                                         say("OnPressed", "pressed") + say("OnUseLocked", "locked") + say("OnIn", "in"),
                                     lo3, hi3);
    CHECK(st.start());
    st.tick(0.2f);
    // It does not move: in at once, and out at the next press.
    st.at(-40, 0, 0);
    st.look(1, 0, -0.1f);
    st.use();
    st.tick();
    CHECK(is(st.take(), "pressed in"));
    st.tick(4.f);
    CHECK(is(st.take(), ""));  // a toggle button waits for nothing
    st.use();
    st.tick();
    CHECK(is(st.take(), "pressed out"));
    st.s.sound_commands().clear();
    st.s.post("toggle", "PressIn", "", 0);
    st.s.post("toggle", "PressIn", "", 0.1f);
    st.tick(0.3f);
    CHECK(is(st.take(), "pressed in"));
    CHECK_EQ(st.s.sound_commands().size(), size_t{1});
    st.s.post("toggle", "PressOut", "", 0);
    st.tick(0.1f);
    CHECK(is(st.take(), "pressed out"));
    CHECK_EQ(st.s.sound_commands().size(), size_t{2});  // out by somebody's hand: with its sound
    // Wait -1: in for good, until an input lets it out; it does not tell of that.
    st.at(-40, 300, 0);
    st.use();
    st.tick(1.f);
    CHECK(is(st.take(), "pressed in"));
    st.s.post("stays", "PressOut", "", 0);
    st.tick(1.f);
    CHECK(is(st.take(), "pressed"));
    CHECK_NEAR(st.s.offset(stays)[0], 0.f, 0.01f);
    // Locked: a sound and a word, at most every half second.
    st.s.sound_commands().clear();
    st.at(-40, 600, 0);
    for (int i = 0; i < 12; ++i) {
        st.use();
        st.tick(0.1f - kDt);
    }
    CHECK(is(st.take(), "locked locked locked"));
    CHECK_EQ(st.s.sound_commands().size(), size_t{3});
    CHECK(st.s.sound_commands()[0].name == "Buttons.snd7");
    st.s.post("locked", "Unlock", "", 0);
    st.tick(0.1f);
    CHECK(!st.s.locked(locked));
    st.use();
    st.tick();
    CHECK(is(st.take(), "pressed in"));
}

// [Bin] locked while it goes in it is never "in": it stays there, deaf.
TEST(a_button_locked_on_its_way_in_is_stuck) {
    Stage st;
    const int b = st.map.entity(kv({"classname", "func_button", "targetname", "b", "speed", "10", "wait", "1", "spawnflags", "1024"}) + say("OnPressed", "pressed") + say("OnIn", "in") +
                                    say("OnOut", "out") + say("OnUseLocked", "locked"),
                                kLo, kHi);
    CHECK(st.start());
    st.tick(0.2f);
    st.at(-40, 0, 0);
    st.look(1, 0, -0.1f);
    st.use();
    st.s.post("b", "Lock", "", 0.5f);
    st.s.post("b", "Unlock", "", 3.f);
    st.tick(5.f);
    st.use();
    st.tick(2.f);
    CHECK(is(st.take(), "pressed"));
    CHECK_NEAR(st.s.offset(b)[0], 14.f, 0.01f);
}

TEST(shooting_a_button) {
    Stage st;
    const float lo2[3] = {0, 290, 40}, hi2[3] = {20, 310, 60};
    const int shot = st.map.entity(kv({"classname", "func_button", "targetname", "shot", "wait", "-1", "spawnflags", "513", "health", "500"}) + say("OnDamaged", "hit") + say("OnPressed", "pressed"),
                                   kLo, kHi);
    const int plain = st.map.entity(kv({"classname", "func_button", "targetname", "plain", "wait", "1", "spawnflags", "1025"}) + say("OnDamaged", "hit") + say("OnPressed", "pressed"), lo2, hi2);
    CHECK(st.start());
    st.tick(0.2f);
    CHECK(!st.s.damage(shot, 10, ent::System::kDmgBullet));
    st.tick(0.1f);
    CHECK(is(st.take(), "hit pressed"));
    st.s.damage(shot, 1000, ent::System::kDmgBullet);  // in for good: it hears the hit only, and never breaks
    st.tick(0.1f);
    CHECK(is(st.take(), "hit"));
    CHECK(st.s.alive(shot));
    st.s.damage(plain, 10, ent::System::kDmgBullet);
    st.tick(0.1f);
    CHECK(is(st.take(), "hit"));
}

// [Bin] CButtonTimed: USE held for "use_time" seconds.
TEST(a_button_to_hold) {
    Stage st;
    const int b = st.map.entity(kv({"classname", "func_button_timed", "targetname", "gen", "use_time", "5", "use_string", "#hold it", "auto_disable", "1", "spawnflags", "2048", "locked_sound",
                                    "12", "glow", "light"}) +
                                    say("OnPressed", "pressed") + say("OnUnPressed", "unpressed") + say("OnTimeUp", "timeup") + say("OnUseLocked", "locked"),
                                kLo, kHi);
    const int light = st.map.entity(kv({"classname", "prop_dynamic", "targetname", "light", "origin", "10 0 60"}));
    CHECK(st.start());
    st.tick(0.2f);
    st.at(-40, 0, 0);
    st.look(1, 0, -0.1f);
    CHECK(!st.s.glowing(light));
    st.tick();
    CHECK(st.s.glowing(light));  // [Bin] looked at: locked or not
    st.use();
    st.tick();
    CHECK(is(st.take(), "locked"));
    CHECK_EQ(st.s.held_button(ent::kPlayerEntity), -1);
    st.s.post("gen", "Unlock", "", 0);
    st.tick(0.1f);
    // Let go half way.
    st.pv.use_held = true;
    st.use();
    st.tick(2.5f);
    float done = 0;
    CHECK_EQ(st.s.held_button(ent::kPlayerEntity, &done), b);
    CHECK_NEAR(done, 0.5f, 0.02f);
    std::string title, line;
    st.s.button_texts(b, &title, &line);
    CHECK(title == "#hold it" && line.empty());
    CHECK(is(st.take(), "pressed"));
    st.pv.use_held = false;
    st.tick(0.1f);
    CHECK(is(st.take(), "unpressed"));
    CHECK_EQ(st.s.held_button(ent::kPlayerEntity), -1);
    // Another holds it, by a word of their own; nobody can help; walking off the spot changes nothing.
    st.others.resize(1);
    ent::Body& mate = st.others[0];
    mate.id = ent::mate_entity(0);
    mate.feet[0] = -400;
    mate.holding = true;
    const float there[3] = {-40, 10, 0};
    CHECK(st.s.use_entity(b, there, mate.id));
    st.tick(1.f);
    CHECK_EQ(st.s.held_button(mate.id), b);
    st.pv.use_held = true;
    st.use();
    CHECK_EQ(st.s.held_button(ent::kPlayerEntity), -1);
    st.pv.use_held = false;
    st.tick(4.2f);
    CHECK(is(st.take(), "pressed timeup unpressed"));
    CHECK_EQ(st.s.held_button(mate.id), -1);
    // Done: it switches itself off, and its light goes out.
    st.pv.use_held = true;
    st.use();
    st.tick(0.2f);
    CHECK(is(st.take(), ""));
    CHECK(!st.s.glowing(light));
    st.s.post("gen", "Enable", "", 0);
    st.tick(0.1f);
    st.use();
    st.tick(1.f);
    CHECK_EQ(st.s.held_button(ent::kPlayerEntity), b);
    st.pv.incapacitated = true;  // down: that ends it
    st.tick(0.1f);
    CHECK(is(st.take(), "pressed unpressed"));
}

// The update's patches: "extent" and "angles" instead of brushes.
TEST(boxes_for_brushes) {
    Stage st;
    // 200 long, 20 wide, turned by 45 degrees about the vertical, 100 high.
    const int once = st.map.entity(kv({"classname", "script_trigger_once", "targetname", "box", "origin", "0 0 50", "angles", "0 45 0", "extent", "100 10 50", "spawnflags", "1"}) +
                                   say("OnTrigger", "in"));
    const int button = st.map.entity(kv({"classname", "script_func_button", "origin", "500 0 50", "extent", "4 4 4", "wait", "0", "spawnflags", "1057"}) + say("OnPressed", "note"));
    st.map.entity(kv({"classname", "script_nav_blocker", "targetname", "nb", "origin", "0 500 0", "extent", "10 20 30", "StartDisabled", "0"}));
    CHECK(st.start());
    std::vector<float> boxes;
    CHECK(st.s.take_nav_blockers(&boxes));
    CHECK(boxes.empty());  // v0.67.0 [Bin] every one starts open, whatever "StartDisabled" says
    st.s.post("nb", "BlockNav", "", 0);
    st.tick(0.1f);
    CHECK(st.s.take_nav_blockers(&boxes));
    CHECK_EQ(boxes.size(), size_t{8});
    CHECK(boxes.size() == 8 && boxes[1] == 480.f && boxes[4] == 520.f && boxes[5] == 30.f && boxes[6] == -1.f && boxes[7] == 0.f);
    st.at(60, -60, 0);  // a corner of its upright bounds, outside of it
    st.tick(0.3f);
    CHECK(is(st.take(), ""));
    st.at(60, 60, 0);  // on its long axis, 85 from its middle
    st.tick(0.1f);
    CHECK(is(st.take(), "in"));
    CHECK(!st.s.alive(once));
    st.at(450, 0, 0);
    st.look(50, 0, -12);
    CHECK_EQ(st.s.find_use_target(st.pv), button);
    st.use();
    st.tick();
    st.use();
    st.tick();
    CHECK(is(st.take(), "note note"));
    st.s.post("nb", "Kill", "", 0);
    st.tick(0.1f);
    CHECK(st.s.take_nav_blockers(&boxes));  // gone: the bots' map hears of it
    CHECK(boxes.empty());
}

// [SDK] CTriggerHurt: at once, then every half second; nobody gets through unhurt; "damagemodel" 1 ([Data]
// nine of them: No Mercy's gas station, the bridge of Cold Stream) doubles up to its cap.
TEST(what_hurts) {
    Stage st;
    const float lo[3] = {200, -50, 0}, hi[3] = {300, 50, 100}, lo2[3] = {200, 200, 0}, hi2[3] = {300, 300, 100};
    st.map.entity(kv({"classname", "trigger_hurt", "damage", "10", "damagecap", "20", "damagetype", "8", "spawnflags", "1"}) + say("OnHurtPlayer", "ow"), lo, hi, true);
    st.map.entity(kv({"classname", "trigger_hurt", "damage", "2", "damagecap", "10", "damagemodel", "1", "spawnflags", "1"}), lo2, hi2, true);
    CHECK(st.start());
    float sum = 0;
    auto run = [&](float seconds) {
        sum = 0;
        for (float t = 0; t < seconds - 0.001f; t += kDt) {
            st.tick();
            sum += st.fx.damage;
        }
        return sum;
    };
    st.at(250, 0, 0);
    CHECK_NEAR(run(0.1f), 5.f, 0.001f);
    CHECK_NEAR(run(1.f), 10.f, 0.001f);
    CHECK(is(st.take(), "ow ow ow"));
    CHECK_EQ(st.fx.others.size(), size_t{0});
    // A teammate runs in between two of its times and out again before the next.
    ent::Body mate;
    mate.id = ent::mate_entity(0);
    mate.team = 2;
    mate.player = true;
    float hurt = 0;
    auto step = [&]() {
        st.others.assign(1, mate);
        st.tick();
        for (const ent::Effects::Other& o : st.fx.others) hurt += o.damage;
    };
    st.others.assign(1, mate);
    do st.tick(); while (st.fx.damage == 0.f);
    step();
    mate.feet[0] = 210;
    step();
    step();
    CHECK_NEAR(hurt, 0.f, 0.001f);
    mate.feet[0] = 0;
    step();
    CHECK_NEAR(hurt, 5.f, 0.001f);
    step();
    CHECK_NEAR(hurt, 5.f, 0.001f);
    st.others.clear();
    st.at(250, 250, 0);
    CHECK_NEAR(run(0.05f), 1.f, 0.001f);
    CHECK_NEAR(run(2.2f), 2.f + 4.f + 5.f + 5.f, 0.001f);
}

// [SDK] SetParentAttachment puts it onto the point, ...MaintainOffset keeps its place; both ride along.
TEST(what_rides_an_animated_prop) {
    Stage st;
    const float lo[3] = {300, 300, 0}, hi[3] = {340, 340, 40}, lo2[3] = {100, 100, 0}, hi2[3] = {120, 120, 40};
    const int boat = st.map.entity(kv({"classname", "prop_dynamic", "targetname", "boat", "origin", "100 0 0", "DefaultAnim", "sail"}));
    const int hurt = st.map.entity(kv({"classname", "trigger_hurt", "targetname", "hurt", "origin", "320 320 20", "damage", "10", "spawnflags", "1"}), lo, hi, true);
    const int deck = st.map.entity(kv({"classname", "func_brush", "targetname", "deck", "origin", "110 110 20"}), lo2, hi2);
    const int lamp = st.map.entity(kv({"classname", "prop_dynamic", "targetname", "lamp", "origin", "100 0 90"}));
    CHECK(st.start());
    // The boat's "mast", 50 up, sails along y at 10 units a second and turns 9 degrees a second.
    float t = 0;
    st.s.attachment = [&](int prop, const char* name, float pos[3], float axis[3][3]) {
        if (prop != boat || std::strcmp(name, "mast")) return false;
        const float a = 9.f * t / 57.29578f;
        pos[0] = 100, pos[1] = 10.f * t, pos[2] = 50;
        const float m[3][3] = {{std::cos(a), std::sin(a), 0}, {-std::sin(a), std::cos(a), 0}, {0, 0, 1}};
        std::memcpy(axis, m, sizeof m);
        return true;
    };
    st.s.post("hurt", "SetParent", "boat", 0);
    st.s.post("hurt", "SetParentAttachment", "mast", 0.05f);
    st.s.post("deck", "SetParent", "boat", 0);
    st.s.post("deck", "SetParentAttachmentMaintainOffset", "mast", 0.05f);
    st.s.post("lamp", "SetParent", "boat", 0);
    st.s.post("lamp", "SetParentAttachment", "no such point", 0.05f);
    st.tick(0.2f);
    CHECK(st.s.hangs(hurt) && st.s.hangs(deck));
    float p[3], ax[3][3];
    st.s.placement(hurt, p, ax);
    CHECK_NEAR(p[0], 100.f, 0.01f);
    CHECK_NEAR(p[2], 50.f, 0.01f);
    st.s.placement(deck, p, ax);
    CHECK_NEAR(p[0], 110.f, 0.01f);
    CHECK_NEAR(p[1], 110.f, 0.01f);
    st.s.placement(lamp, p, ax);
    CHECK_NEAR(p[2], 90.f, 0.01f);  // a point the prop has not: nothing happens
    for (int i = 0; i < 600; ++i) {
        t += kDt;
        st.tick();
    }
    st.s.placement(hurt, p, ax);
    CHECK_NEAR(p[1], 100.f, 0.05f);
    CHECK_NEAR(ax[0][1], 1.f, 0.01f);  // turned by 90 degrees
    st.s.placement(deck, p, ax);  // it stood (10, 110) from the point
    CHECK_NEAR(p[0], -10.f, 0.1f);
    CHECK_NEAR(p[1], 110.f, 0.1f);
    // What touches the trigger does so where it is now, and nobody rides a prop's attachment.
    st.at(100, 100, 40);
    st.tick(1.f);
    CHECK(st.fx.damage > 0 || st.fx.damage_type == 0);
    float lo3[3], hi3[3];
    st.world.model_bounds(static_cast<uint32_t>(st.s.model_of(hurt)), lo3, hi3);
    CHECK_NEAR((lo3[1] + hi3[1]) * 0.5f, 100.f, 0.5f);
    // Let go: it stays where it is. The boat goes, and with it what still hangs on it.
    st.s.post("deck", "ClearParent", "", 0);
    st.tick(0.1f);
    st.s.placement(deck, p, ax);
    const float was[3] = {p[0], p[1], p[2]};
    t += 3.f;
    st.s.post("boat", "Kill", "", 0);
    st.tick(0.2f);
    st.s.placement(deck, p, ax);
    CHECK_NEAR(p[0], was[0], 0.001f);
    CHECK(st.s.alive(deck));
    CHECK(!st.s.alive(hurt));
    CHECK(!st.s.alive(lamp));
}

// [Bin] Hard Rain: what the first chapter writes down is done in the fourth.
TEST(the_journal_outlives_the_chapter) {
    Stage a, b;
    a.map.entity(kv({"classname", "info_target", "targetname", "way_1"}));
    const int one = b.map.entity(kv({"classname", "info_target", "targetname", "way_1"})), two = b.map.entity(kv({"classname", "info_target", "targetname", "way_2"}));
    CHECK(a.start());
    a.s.post("director", "CreateNewJournal", "Houses", 0);
    a.s.post("director", "WriteToJournal", "way_1:kill", 0.1f);
    a.tick(0.3f);
    CHECK(a.s.alive(a.s.find("way_1")));  // written down only
    b.v = b.map.view();
    b.world.init(b.v);
    CHECK(a.s.init(b.v, &b.world, "later"));  // the same system goes on to the next chapter
    a.s.post("director", "ExecuteJournal", "Nothing", 0);
    a.tick(0.2f);
    CHECK(a.s.alive(one));
    a.s.post("director", "ExecuteJournal", "Houses", 0);
    a.tick(0.2f);
    CHECK(!a.s.alive(one));
    CHECK(a.s.alive(two));
}

TEST(scenes_of_a_map) {
    Stage st;
    st.map.entity(kv({"classname", "logic_choreographed_scene", "targetname", "chat", "SceneFile", "scenes/chat.vcd"}) + say("OnStart", "start") + say("OnCompletion", "done") +
                  say("OnCanceled", "canceled") + say("OnTrigger1", "one") + say("OnTrigger2", "two") + say("OnTrigger3", "three"));
    st.map.entity(kv({"classname", "logic_choreographed_scene", "targetname", "none", "SceneFile", "scenes/none.vcd"}) + say("OnStart", "start") + say("OnCompletion", "done"));
    const int orator = st.map.entity(kv({"classname", "func_orator", "targetname", "orator"}));
    CHECK(st.start());
    bool bill = false;
    st.s.scene_info = [&](const std::string& file, mapscene::Info* i) {
        if (file == "scenes/none.vcd") {
            i->missing = true;
            return true;
        }
        i->seconds = 2.f;
        i->cast = {"NamVet"};
        i->events = {{0.5f, 0, "orator", "Line01"}, {1.f, 1, "orator", ""}, {1.f, 2, "somebody", ""}, {1.5f, 0, "NamVet", "Line02"}, {2.f, 3, "", ""}};
        return true;
    };
    st.s.survivor = [&](const char* name, bool* alive) {
        *alive = bill;
        return std::strcmp(name, "NamVet") ? -1 : ent::mate_entity(1);
    };
    // One with a part in it is dead: it does not start. One the game has no file for: nothing at all.
    st.s.post("chat", "Start", "", 0);
    st.s.post("none", "Start", "", 0);
    st.tick(3.f);
    CHECK(is(st.take(), ""));
    CHECK(st.s.scene_commands().empty());
    bill = true;
    st.s.post("chat", "Start", "", 0);
    st.s.post("chat", "Start", "", 1.f);  // it plays: no second one
    st.tick(0.1f);
    const float began = st.when.empty() ? 0.f : st.when[0];
    st.tick(3.f);
    CHECK_EQ(st.when.size(), size_t{4});
    if (st.when.size() == 4) {
        CHECK_NEAR(st.when[1] - began, 1.f, 0.05f);
        CHECK_NEAR(st.when[2] - began, 2.f, 0.05f);
        CHECK_EQ(st.who[1], orator);
    }
    CHECK(is(st.take(), "start one three done"));  // "two" is an event of somebody who is not there
    const auto& c = st.s.scene_commands();
    CHECK_EQ(c.size(), size_t{3});
    if (c.size() == 3) {
        CHECK(c[0].kind == ent::SceneCommand::Start && c[0].name == "scenes/chat.vcd");
        CHECK(c[1].kind == ent::SceneCommand::Say && c[1].actor == orator && c[1].name == "Line01");
        CHECK(c[2].kind == ent::SceneCommand::Say && c[2].actor == ent::mate_entity(1) && c[2].name == "Line02");
    }
    st.s.scene_commands().clear();
    st.s.post("chat", "Start", "", 0);
    st.s.post("chat", "Pause", "", 0.6f);
    st.s.post("chat", "Resume", "", 3.f);
    st.s.post("chat", "Cancel", "", 3.6f);
    st.tick(5.f);
    CHECK(is(st.take(), "start one canceled"));
    CHECK_EQ(st.s.scene_commands().size(), size_t{5});  // start, line, pause, resume, stop
}

// v0.66.0 ambient_music: a jukebox's or a concert's piece, handed to the music by name.
TEST(the_maps_own_songs) {
    Stage t;
    t.map.entity(kv({"classname", "ambient_music", "targetname", "song", "message", "Jukebox.Song", "origin", "100 200 30"}));
    t.map.entity(kv({"classname", "logic_auto"}) + out("OnMapSpawn", "song", "PlaySound", "", 0.5f) + out("OnMapSpawn", "song", "StopSound", "", 2.f));
    CHECK(t.start());
    std::vector<ent::SoundCommand> got;
    std::vector<float> at;
    for (int k = 0; k < 180; ++k) {
        t.tick();
        for (const ent::SoundCommand& c : t.s.sound_commands()) got.push_back(c), at.push_back(static_cast<float>(k) * kDt);
        t.s.sound_commands().clear();
    }
    CHECK_EQ(got.size(), size_t(2));
    if (got.size() != 2) return;
    CHECK(got[0].music && got[0].kind == ent::SoundCommand::Play && got[0].name == "Jukebox.Song");
    CHECK(got[0].pos[0] == 100 && got[0].pos[1] == 200 && got[0].pos[2] == 30);
    CHECK(got[1].music && got[1].kind == ent::SoundCommand::Stop && got[1].name == "Jukebox.Song");
    CHECK_NEAR(at[0], 0.7f, 0.05f);  // [SDK] logic_auto thinks 0.2 s after the spawn
    CHECK_NEAR(at[1], 2.2f, 0.05f);
}

TEST(looking_at_something_sets_it_off) {
    Stage st;
    const float lo[3] = {-100, -100, 0}, hi[3] = {100, 100, 100};
    st.map.entity(kv({"classname", "trigger_look", "targetname", "look", "target", "thing", "LookTime", "0.5", "FieldOfView", "0.8", "spawnflags", "129"}) + say("OnTrigger", "seen"), lo, hi, true);
    st.map.entity(kv({"classname", "info_target", "targetname", "thing", "origin", "500 0 62"}));
    CHECK(st.start());
    st.look(1, 0, 0);
    st.tick(1.f);  // looking, but not from inside
    st.at(0, 0, 0);
    st.tick(0.4f);
    st.look(0, 1, 0);  // away: from the start again
    st.tick(0.2f);
    st.look(1, 0.5f, 0);  // 26 degrees off: within
    st.tick(0.4f);
    CHECK(is(st.take(), ""));
    st.tick(0.2f);
    CHECK(is(st.take(), "seen"));
    st.tick(2.f);
    CHECK(is(st.take(), ""));  // once
}

TEST(the_way_onto_the_escape) {
    Stage st;
    const float lo[3] = {-100, -100, 0}, hi[3] = {100, 100, 100};
    st.map.entity(kv({"classname", "trigger_escape", "targetname", "bridge", "spawnflags", "1"}) + say("OnEscapePossible", "yes") + say("OnEscapeImpossible", "no"), lo, hi, true);
    st.map.entity(kv({"classname", "trigger_finale", "targetname", "finale", "type", "2"}));
    CHECK(st.start());
    st.others.resize(1);
    st.others[0].id = ent::mate_entity(0);
    st.others[0].feet[0] = -1000;
    st.at(0, 0, 0);
    st.tick(3.f);
    CHECK(is(st.take(), ""));  // no escape yet
    st.s.post("finale", "FinaleEscapeVehicleReadyForSurvivors", "", 0);
    st.tick(2.f);
    CHECK(is(st.take(), "yes"));
    st.at(-1000, 0, 0);  // all out
    st.tick(1.2f);
    CHECK(is(st.take(), "no"));
    st.others[0].feet[0] = 0;  // the bot goes in, the player still stands
    st.tick(1.2f);
    CHECK(is(st.take(), "yes"));
    st.pv.incapacitated = true;  // nobody a player steers is up or inside
    st.tick(1.2f);
    CHECK(is(st.take(), "no"));
}

TEST(what_the_map_does_to_the_world) {
    Stage st;
    const float lo[3] = {-100, -100, 0}, hi[3] = {100, 100, 100};
    st.map.entity(kv({"classname", "func_extinguisher", "targetname", "ext", "StartDisabled", "1", "spawnflags", "5"}), lo, hi, true);
    st.map.entity(kv({"classname", "point_hurt", "targetname", "ph", "origin", "5 6 7", "Damage", "500", "DamageRadius", "159", "DamageDelay", "1", "DamageType", "64", "spawnflags", "0"}));
    const int bang = st.map.entity(kv({"classname", "env_explosion", "targetname", "bang", "origin", "300 0 20", "iMagnitude", "100", "spawnflags", "16382", "ignoredClass", "4"}));
    const int many = st.map.entity(kv({"classname", "env_explosion", "targetname", "bang2", "origin", "300 0 200", "iMagnitude", "100", "iRadiusOverride", "77", "spawnflags", "3"}));
    st.map.entity(kv({"classname", "env_rock_launcher", "targetname", "rock", "origin", "0 0 500", "RockTargetName", "goal", "RockDamageOverride", "101", "angles", "0 90 0"}));
    st.map.entity(kv({"classname", "info_target", "targetname", "goal", "origin", "900 0 0"}));
    const int maker = st.map.entity(kv({"classname", "commentary_zombie_spawner", "targetname", "maker", "origin", "1 2 3", "angles", "0 135 0"}) + say("OnSpawnedZombieDeath", "dead"));
    CHECK(st.start());
    st.tick(1.5f);
    CHECK(st.s.world_commands().empty());
    st.s.post("ext", "Enable", "", 0);
    st.tick(2.5f);
    auto& w = st.s.world_commands();
    CHECK_EQ(w.size(), size_t{3});  // at once, then each second
    CHECK(!w.empty() && w[0].kind == ent::WorldCommand::PutOut && w[0].flags == 5u && w[0].lo[0] == -100.f && w[0].hi[2] == 100.f);
    st.s.post("ext", "Disable", "", 0);
    st.tick(0.1f);
    w.clear();
    st.s.post("ph", "Hurt", "", 0);
    st.tick(0.1f);
    CHECK_EQ(w.size(), size_t{1});
    CHECK(w.size() == 1 && w[0].kind == ent::WorldCommand::Hurt && w[0].amount == 500.f && w[0].radius == 159.f && w[0].type == 64u && w[0].at[2] == 7.f);
    w.clear();
    st.s.post("ph", "TurnOn", "", 0);
    st.tick(2.5f);  // after 0.1 s, then every "DamageDelay"
    CHECK_EQ(w.size(), size_t{3});
    st.s.post("ph", "TurnOff", "", 0);
    st.tick(0.1f);
    w.clear();
    st.s.post("bang", "Explode", "", 0);
    st.s.post("bang2", "Explode", "", 0);
    st.tick(0.1f);
    CHECK_EQ(w.size(), size_t{2});
    if (w.size() == 2) {
        CHECK(w[0].amount == 100.f && w[0].radius == 250.f && w[0].spares == 4 && w[0].type == (ent::System::kDmgBlast | ent::System::kDmgBlastSurface));
        CHECK_NEAR(w[0].spot[2], 24.f, 0.1f);  // the ground under it
        CHECK(w[1].amount == 0.f && w[1].radius == 77.f && w[1].spot[2] == 200.f);
    }
    CHECK(st.s.alive(many) && st.s.alive(bang));  // both have spawnflag 2: again and again
    w.clear();
    st.s.post("rock", "LaunchRock", "", 0);
    st.s.post("rock", "SetTarget", "nothing", 0.1f);
    st.s.post("rock", "LaunchRock", "", 0.2f);
    st.tick(0.4f);
    CHECK_EQ(w.size(), size_t{2});
    if (w.size() == 2) {
        CHECK(w[0].kind == ent::WorldCommand::Rock && w[0].flags == 1u && w[0].spot[0] == 900.f && w[0].amount == 101.f);
        CHECK(w[1].flags == 0u);
        CHECK_NEAR(w[1].spot[1], 1.f, 1e-4f);
    }
    w.clear();
    st.s.post("maker", "SpawnZombie", "tank,boss", 0);
    st.tick(0.1f);
    CHECK_EQ(w.size(), size_t{1});
    CHECK(w.size() == 1 && w[0].what == "tank" && w[0].yaw == 135.f && w[0].entity == maker);
    st.take();
    st.s.zombie_died(maker);
    st.tick(0.1f);
    CHECK(is(st.take(), "dead"));
}

// v0.67.0 [Data] No Mercy 4's fix hangs a box under the floor of the lift, all down the shaft. It goes along: once the
// lift is down its cage is free, and what is below its floor is not. A turned box is met where it is.
TEST(a_box_the_scripts_make_goes_along) {
    Stage st;
    const float lo[3] = {400, -100, 1000}, hi[3] = {600, 100, 1008};
    const int lift = st.map.entity(kv({"classname", "func_elevator", "targetname", "lift", "origin", "500 0 1000", "speed", "400", "acceleration", "4000", "top", "500 0 1000", "bottom",
                      "500 0 200"}), lo, hi);
    CHECK(st.start());
    st.at(-900, 0, 0);
    st.tick(0.2f);
    const int e = st.s.spawn("env_physics_blocker", kv({"targetname", "under", "BlockType", "1", "initialstate", "1", "boxmins", "-100 -100 -2000", "boxmaxs", "100 100 0", "origin",
                                                        "500 0 1000", "angles", "0 0 0"}).c_str());
    CHECK(e > 0 && st.s.blockers() == 1);
    st.s.post("under", "SetParent", "lift", 0);
    st.tick(0.2f);
    const float zero[3] = {0, 0, 0};
    coll::Trace t;
    auto free_at = [&](float z, uint32_t mask) {  // along x, through the shaft
        const float a[3] = {300, 0, z}, b[3] = {500, 0, z};
        st.world.trace(a, b, zero, zero, mask, &t);
        return t.fraction == 1.f;
    };
    CHECK(!free_at(600, vmapfmt::MASK_PLAYERSOLID) && !free_at(300, vmapfmt::MASK_PLAYERSOLID));
    CHECK(free_at(600, vmapfmt::MASK_NPCSOLID));  // the survivors alone
    st.s.post("lift", "MoveToFloor", "bottom", 0);
    float top = 1000;
    bool level = true;
    for (int i = 0; i < 200; ++i) {
        st.tick();
        const float o = 1000 + st.s.offset(lift)[2];
        level = level && free_at(o + 0.5f, vmapfmt::CONTENTS_PLAYERCLIP) && !free_at(o - 0.5f, vmapfmt::CONTENTS_PLAYERCLIP);
        top = o;
    }
    CHECK_NEAR(top, 200.f, 0.01f);
    CHECK(level);  // in step with the lift's own floor all the way
    CHECK(free_at(600, vmapfmt::MASK_PLAYERSOLID) && free_at(300, vmapfmt::MASK_PLAYERSOLID) && !free_at(150, vmapfmt::MASK_PLAYERSOLID));
    st.s.post("under", "Disable", "", 0);
    st.tick(0.1f);
    CHECK(free_at(150, vmapfmt::MASK_PLAYERSOLID));
    st.s.post("under", "Enable", "", 0);
    st.tick(0.1f);
    CHECK(!free_at(150, vmapfmt::MASK_PLAYERSOLID));
    st.s.post("under", "Kill", "", 0);
    st.tick(0.1f);
    CHECK(free_at(150, vmapfmt::MASK_PLAYERSOLID));
    // Turned by 45 degrees: its corner is on the x axis, and beside that there is room within the bounds round it.
    st.s.spawn("env_physics_blocker", kv({"targetname", "turned", "BlockType", "0", "initialstate", "1", "boxmins", "-10 -10 0", "boxmaxs", "10 10 50", "origin", "-500 0 0",
                                          "angles", "0 45 0"}).c_str());
    st.tick(0.1f);
    auto met = [&](float y) {
        const float a[3] = {-600, y, 10}, b[3] = {-400, y, 10};
        st.world.trace(a, b, zero, zero, vmapfmt::MASK_PLAYERSOLID, &t);
        return t.fraction < 1.f ? t.end[0] : 0.f;
    };
    CHECK_NEAR(met(0), -500 - 14.14f, 0.1f);
    CHECK_NEAR(met(7.07f), -500 - 7.07f, 0.1f);
    CHECK(met(14.5f) == 0.f);
    const float a[3] = {-600, 13, 10}, b[3] = {-400, 13, 10}, mn[3] = {-2, -2, 0}, mx[3] = {2, 2, 4};
    st.world.trace(a, b, mn, mx, vmapfmt::MASK_PLAYERSOLID, &t);
    CHECK(t.fraction < 1.f && t.end[0] > -500 - 8.f);
}

TEST(ducking_walking_and_what_stops_the_infected) {
    Stage st;
    const float lo[3] = {-100, -100, 0}, hi[3] = {100, 100, 100}, lo2[3] = {200, -100, 0}, hi2[3] = {400, 100, 100}, lo3[3] = {500, -50, 0}, hi3[3] = {600, 50, 20};
    st.map.entity(kv({"classname", "trigger_playermovement", "targetname", "walk", "spawnflags", "4097"}), lo, hi, true);
    st.map.entity(kv({"classname", "trigger_auto_crouch", "targetname", "duck"}), lo2, hi2, true);
    st.map.entity(kv({"classname", "env_player_blocker", "targetname", "fence", "origin", "-500 0 0", "mins", "-10 -100 0", "maxs", "10 100 100", "initialstate", "1", "BlockType", "3"}));
    const int plat = st.map.entity(kv({"classname", "func_platrot", "targetname", "ramp", "origin", "550 0 10", "speed", "100", "height", "16", "rotation", "0"}), lo3, hi3);
    CHECK(st.start());
    st.others.resize(1);
    st.others[0].id = ent::infected_entity(2);
    st.others[0].team = 3;
    st.others[0].feet[0] = 300;
    st.at(0, 0, 0);
    st.tick(0.2f);
    CHECK_EQ(int(st.fx.hold), int(ent::Effects::kWalk));
    CHECK(st.fx.others.size() == 1 && st.fx.others[0].hold == ent::Effects::kAutoDuck);
    st.at(300, 0, 0);
    st.tick();
    CHECK_EQ(int(st.fx.hold), int(ent::Effects::kAutoDuck));
    // The special infected alone.
    const float a[3] = {-600, 0, 10}, b[3] = {-400, 0, 10}, zero[3] = {0, 0, 0};
    coll::Trace t;
    st.world.trace(a, b, zero, zero, vmapfmt::MASK_PLAYERSOLID, &t);
    CHECK(t.fraction == 1.f);
    st.world.trace(a, b, zero, zero, vmapfmt::MASK_NPCSOLID, &t);
    CHECK(t.fraction == 1.f);
    st.world.trace(a, b, zero, zero, vmapfmt::MASK_NPCSOLID | vmapfmt::CONTENTS_TEAM2, &t);
    CHECK_NEAR(t.fraction, 0.45f, 0.01f);
    st.s.post("fence", "Disable", "", 0);
    st.tick(0.2f);
    st.world.trace(a, b, zero, zero, vmapfmt::MASK_NPCSOLID | vmapfmt::CONTENTS_TEAM2, &t);
    CHECK(t.fraction == 1.f);
    // [SDK] a plat with a name starts at the top, where the map has it.
    st.s.post("ramp", "GoDown", "", 0);
    st.tick(0.3f);
    CHECK_NEAR(st.s.offset(plat)[2], -16.f, 0.01f);
    st.s.post("ramp", "GoUp", "", 0);
    st.tick(0.3f);
    CHECK_NEAR(st.s.offset(plat)[2], 0.f, 0.01f);
}

// ---- the maps -------------------------------------------------------------------------

// c1m1's camera flight: the scene (2 s, OnTrigger1 at its end) has the survivors talk.
TEST(c1m1_intro_scene_makes_them_talk) {
    Stage st;
    if (!st.open("c1m1_hotel")) return;
    st.pv.present = false;
    st.s.scene_info = [](const std::string& file, mapscene::Info* i) {
        if (file != "scenes/c1m1_intro_survivors_01.vcd") return false;
        i->seconds = 2.f;
        i->events = {{2.f, 1, "orator", ""}};
        i->cast = {"orator"};
        return true;
    };
    st.tick(0.5f);
    st.take();
    st.s.post("lcs_intro", "Start", "", 0);
    st.tick(1.9f);
    CHECK(is(st.take(), ""));
    st.tick(0.3f);
    CHECK(is(st.take(), "introC1M1"));
}

// c7m1: USE held five seconds on the train car's door. c13m1: the bunker's door only moves meanwhile.
TEST(doors_that_open_while_a_button_is_held) {
    {
        Stage st;
        if (!st.open("c7m1_docks")) return;
        st.pv.present = false;
        st.tick(0.5f);
        const int b = st.s.find("tankdoorin_button"), door = st.s.find("tankdoorin");
        CHECK(b >= 0 && door >= 0 && st.s.locked(b));
        st.s.post("tankdoorin_button", "Unlock", "", 0);
        st.tick(0.1f);
        st.others.resize(1);
        st.others[0].id = ent::mate_entity(2);
        st.others[0].holding = true;
        const float feet[3] = {7000, 600, 200};
        CHECK(st.s.use_entity(b, feet, st.others[0].id));
        st.tick(4.9f);
        CHECK_NEAR(std::fabs(st.s.offset(door)[0]) + std::fabs(st.s.offset(door)[1]), 0.f, 0.01f);
        CHECK(st.s.alive(b));
        st.tick(1.5f);
        const float* o = st.s.offset(door);
        CHECK_NEAR(std::sqrt(o[0] * o[0] + o[1] * o[1]), 100.f, 0.1f);
        CHECK(!st.s.alive(b));
    }
    {
        Stage st;
        if (!st.open("c13m1_alpinecreek")) return;
        st.pv.present = false;
        st.tick(0.5f);
        const int b = st.s.find("bunker_button"), door = st.s.find("bunker_slide_door"), train = st.s.find("move_door");
        CHECK(b >= 0 && door >= 0 && train >= 0);
        const float x0 = st.s.moved_by(train)[1];
        st.others.resize(1);
        st.others[0].id = ent::mate_entity(0);
        st.others[0].holding = true;
        const float feet[3] = {1050, 180, 650};
        CHECK(st.s.use_entity(b, feet, st.others[0].id));
        st.tick(3.f);
        const float x1 = st.s.moved_by(train)[1];
        std::printf("  the bunker's door after 3 s of holding: %.1f units\n", x1 - x0);
        CHECK(std::fabs(x1 - x0) > 40.f);
        CHECK_NEAR(st.s.moved_by(b)[1], st.s.moved_by(door)[1], 0.01f);  // the button rides on it
        st.others[0].holding = false;  // let go: it stops there
        st.tick(0.2f);
        const float x2 = st.s.moved_by(train)[1];
        st.tick(2.f);
        CHECK_NEAR(st.s.moved_by(train)[1], x2, 0.01f);
        CHECK_EQ(st.s.held_button(st.others[0].id), -1);
        st.others[0].holding = true;  // and goes on from there
        CHECK(st.s.use_entity(b, feet, st.others[0].id));
        st.tick(10.f);
        const float x3 = st.s.moved_by(train)[1];
        std::printf("  open after 13 s: %.1f units\n", x3 - x0);
        CHECK(std::fabs(x3 - x0) > 200.f);
    }
}

// v1.1.0 c7m1's flight over the docks comes with the map, in the first half of a match of Scavenge and never again: the survivors
// are held while it lasts (8 s and one), well inside the 45 seconds one has to get ready.
TEST(scavenge_shows_the_place_once) {
    for (const bool begins : {true, false}) {
        Stage st;
        if (!st.open("c7m1_docks")) return;
        st.pv.present = false;
        st.s.set_mode_outputs(ent::System::ModeOutputs::Scavenge);
        st.s.set_match_begins(begins);
        float held = -1, freed = -1, at = 0;
        for (; at < 20.f; at += kDt) {
            st.fx = ent::Effects();
            st.s.update(kDt, st.pv, &st.fx);
            for (const ent::DirectorCommand& c : st.s.director_commands()) {
                if (c.kind == ent::DirectorCommand::ForceSurvivorPositions && held < 0) held = at;
                if (c.kind == ent::DirectorCommand::ReleaseSurvivorPositions && held >= 0 && freed < 0) freed = at;
            }
            st.s.director_commands().clear();
        }
        std::printf("  %s: held at %.1f s, free at %.1f s\n", begins ? "a match begins" : "later halves", held, freed);
        if (begins) CHECK(held >= 0 && held < 1.f && freed > 8.f && freed < 11.f);
        else CHECK(held < 0);
    }
}

// c7m3: three generators, each held for five seconds, tell the map's script, which starts the finale with
// the first; then the button on the bridge, the generator started again by one of them, and the end.
TEST(the_sacrifice) {
    Stage st;
    if (!st.open("c7m3_port")) return;
    st.pv.present = false;
    st.s.set_mode_outputs(ent::System::ModeOutputs::Coop);
    st.tick(1.f);
    for (const char* n : {"finale_start_button", "finale_start_button1", "finale_start_button2"}) st.s.post(n, "Unlock", "", 0);
    st.tick(0.1f);
    st.others.resize(1);
    st.others[0].id = ent::mate_entity(0);
    st.others[0].holding = true;
    std::vector<ent::DirectorCommand> asked;
    auto run = [&](float seconds) {
        for (float t = 0; t < seconds; t += kDt) {
            st.fx = ent::Effects();
            st.pv.others = st.others.data();
            st.pv.other_count = static_cast<int>(st.others.size());
            st.s.update(kDt, st.pv, &st.fx);
            for (const ent::DirectorCommand& c : st.s.director_commands()) asked.push_back(c);
            st.s.director_commands().clear();
        }
    };
    auto count = [&](ent::DirectorCommand::Kind k) {
        int n = 0;
        for (const ent::DirectorCommand& c : asked) n += c.kind == k;
        return n;
    };
    const float feet[3] = {-431, -620, 0};
    int told = 0;
    for (const char* n : {"finale_start_button1", "finale_start_button2", "finale_start_button"}) {
        const int b = st.s.find(n);
        CHECK(b >= 0 && !st.s.locked(b));
        CHECK(st.s.use_entity(b, feet, st.others[0].id));
        run(5.3f);
        CHECK(!st.s.alive(b));
        run(4.f);
        CHECK_EQ(count(ent::DirectorCommand::RunScript), ++told);  // GeneratorButtonPressed() of c7m3_port.nut
    }
    CHECK_EQ(count(ent::DirectorCommand::FinaleStart), 0);
    st.s.post("generator_start_model", "Enable", "", 0);  // as the script does
    st.s.post("generator_start_model", "ForceFinaleStart", "", 0.1f);
    run(1.f);
    CHECK_EQ(count(ent::DirectorCommand::FinaleStart), 1);
    for (const ent::DirectorCommand& c : asked)
        if (c.kind == ent::DirectorCommand::FinaleStart) CHECK(c.param == "sacrifice" && c.value == 2);
    // The director's finale is through: the bridge can go up.
    st.s.fire_finale("FinaleEscapeStarted");
    run(12.f);
    const int up = st.s.find("bridge_start_button");
    CHECK(up >= 0 && st.s.locked(up));
    st.s.post("bridge_start_button", "Unlock", "", 0);  // everybody is up there (bridge_button_unlocker)
    run(0.1f);
    asked.clear();
    CHECK(st.s.use_entity(up, feet, st.others[0].id));
    run(12.f);
    const int again = st.s.find("generator_button");
    CHECK(again >= 0 && st.s.alive(again));
    CHECK(st.s.use_entity(again, feet, st.others[0].id));
    run(1.5f);
    std::printf("  runs %d, succeeded %d, failed %d; rocks and the like: %u\n", count(ent::DirectorCommand::SacrificeRun), count(ent::DirectorCommand::SacrificeSucceeded),
                count(ent::DirectorCommand::SacrificeFailed), static_cast<unsigned>(st.s.world_commands().size()));
    run(12.f);
    CHECK_EQ(count(ent::DirectorCommand::SacrificeSucceeded), 1);
    CHECK_EQ(count(ent::DirectorCommand::SacrificeFailed), 1);  // nobody of the test's team is on the bridge
    CHECK_EQ(count(ent::DirectorCommand::EscapeFinished), 1);
    int rocks = 0;
    for (const ent::WorldCommand& c : st.s.world_commands()) rocks += c.kind == ent::WorldCommand::Rock;
    CHECK_EQ(rocks, 6);
}

// c11m5's box at the terminal's end (the update's patch): the plane comes in.
TEST(c11m5_box_brings_the_plane) {
    Stage st;
    if (!st.open("c11m5_runway")) return;
    st.pv.present = false;
    st.tick(0.5f);
    st.s.anim_commands().clear();
    st.others.resize(1);
    ent::Body& b = st.others[0];
    b.id = ent::infected_entity(1);
    b.team = 3;
    b.player = true;
    b.cls = 3;
    b.feet[0] = -6308, b.feet[1] = 11957, b.feet[2] = 130;
    st.tick(0.2f);
    CHECK(st.s.anim_commands().empty());  // its filter: survivors
    b.id = ent::mate_entity(0);
    b.team = 2;
    b.cls = 0;
    st.tick(0.2f);
    bool comes = false;
    for (const ent::AnimCommand& c : st.s.anim_commands()) comes = comes || c.param == "approach";
    CHECK(comes);
}

// v0.66.4 [Bin] CLight: a lamp with a name has a style of its own; a letter each tenth of a second.
TEST(a_named_lamp_is_switched) {
    Stage st;
    st.map.entity(kv({"classname", "light", "targetname", "plain", "style", "32"}));
    st.map.entity(kv({"classname", "light_spot", "targetname", "dark", "style", "33", "spawnflags", "1"}));
    st.map.entity(kv({"classname", "light", "targetname", "flicker", "style", "34", "pattern", "az"}));
    st.map.entity(kv({"classname", "light", "targetname", "standard", "style", "35", "defaultstyle", "4"}));
    st.map.entity(kv({"classname", "light", "style", "5"}));  // no name: what the game flickers by itself
    CHECK(st.start());
    const float* v = st.s.light_styles();
    CHECK_NEAR(v[0], 1.f, 1e-6f);
    st.tick();
    CHECK_NEAR(v[32], 1.f, 1e-6f);
    CHECK_NEAR(v[33], 0.f, 1e-6f);
    CHECK_NEAR(v[5], 9.f / 12.f, 1e-6f);  // 'j'
    CHECK_NEAR(v[40], 1.f, 1e-6f);        // nobody's
    // 'a' for a tenth, 'z' for the next, and again.
    for (int i = 0; i < 4; ++i) {
        CHECK_NEAR(v[34], std::fmod(st.s.now() * 10.f, 2.f) < 1.f ? 0.f : 25.f / 12.f, 1e-6f);
        CHECK_NEAR(v[35], std::fmod(st.s.now() * 10.f, 2.f) < 1.f ? 1.f : 0.f, 1e-6f);
        st.tick(0.1f);
    }
    st.s.post("dark", "TurnOn", "", 0);
    st.s.post("plain", "Toggle", "", 0);
    st.s.post("flicker", "TurnOff", "", 0);
    st.tick(0.05f);
    CHECK_NEAR(v[33], 1.f, 1e-6f);
    CHECK_NEAR(v[32], 0.f, 1e-6f);
    CHECK_NEAR(v[34], 0.f, 1e-6f);
    st.tick(0.1f);
    CHECK_NEAR(v[34], 0.f, 1e-6f);  // off: its pattern waits
    st.s.post("plain", "Toggle", "", 0);
    st.s.post("dark", "SetPattern", "g", 0);
    st.tick(0.05f);
    CHECK_NEAR(v[32], 1.f, 1e-6f);
    CHECK_NEAR(v[33], 0.5f, 1e-6f);
    st.s.post("dark", "TurnOff", "", 0);
    st.s.post("dark", "TurnOn", "", 0.1f);
    st.tick(0.2f);
    CHECK_NEAR(v[33], 0.5f, 1e-6f);  // the pattern it was given
}

// [Bin] CLight::FadeToPattern: from its pattern's first letter to the new one's, a letter each tenth.
TEST(a_lamp_fades_to_another_pattern) {
    Stage st;
    st.map.entity(kv({"classname", "light", "targetname", "l", "style", "32", "pattern", "m"}));
    CHECK(st.start());
    st.tick(0.3f);
    st.s.post("l", "FadeToPattern", "g", 0);
    std::vector<float> seen;
    for (int i = 0; i < 60; ++i) {
        st.tick();
        const float v = st.s.light_styles()[32];
        if (seen.empty() || seen.back() != v) seen.push_back(v);
    }
    CHECK_EQ(seen.size(), size_t{7});  // m l k j i h g
    for (size_t i = 0; i < seen.size(); ++i) CHECK_NEAR(seen[i], static_cast<float>(12 - i) / 12.f, 1e-6f);
}

// A lamp in a point_template: its style is what its light says from when it comes into the world.
TEST(a_lamp_out_of_a_template) {
    Stage st;
    st.map.entity(kv({"classname", "point_template", "targetname", "t", "Template01", "l"}));
    st.map.entity(kv({"classname", "light", "targetname", "l", "style", "32", "spawnflags", "1"}));
    CHECK(st.start());
    st.tick();
    CHECK_NEAR(st.s.light_styles()[32], 1.f, 1e-6f);  // [SDK] nobody has set the style yet: as compiled
    st.s.post("t", "ForceSpawn", "", 0);
    st.tick();
    CHECK_NEAR(st.s.light_styles()[32], 0.f, 1e-6f);
}

// [Bin] CSprite::Spawn, CBeamSpotlight::Spawn, CPointSpotlight::Spawn and their inputs.
TEST(glows_and_spotlights) {
    Stage st;
    st.map.entity(kv({"classname", "env_sprite", "model", "sprites/glow.vmt", "rendermode", "9", "renderfx", "14", "rendercolor", "255 13 19", "renderamt", "150", "scale", ".5",
                      "GlowProxySize", "100", "HDRColorScale", "0.7", "origin", "10 20 30"}));
    st.map.entity(kv({"classname", "env_sprite", "targetname", "hidden", "model", "sprites/glow.vmt", "rendermode", "9", "scale", "99", "spawnflags", "0"}));
    st.map.entity(kv({"classname", "env_sprite", "targetname", "shown", "model", "sprites/glow.vmt", "rendermode", "9", "spawnflags", "1"}));
    st.map.entity(kv({"classname", "beam_spotlight", "targetname", "turns", "spotlightlength", "256", "spotlightwidth", "320", "spawnflags", "6", "maxspeed", "90", "rendercolor", "1 2 3"}));
    st.map.entity(kv({"classname", "beam_spotlight", "spotlightlength", "0", "spotlightwidth", "0", "spawnflags", "105"}));
    st.map.entity(kv({"classname", "point_spotlight", "targetname", "stands", "spawnflags", "3", "HaloScale", "16", "spotlightlength", "64", "spotlightwidth", "8"}));
    CHECK(st.start());
    st.tick();
    const std::vector<ent::Glow>& g = st.s.glows();
    CHECK_EQ(g.size(), size_t{6});
    if (g.size() != 6) return;
    CHECK(g[0].on && !g[0].beam && g[0].mode == 9 && g[0].fx == 14 && g[0].alpha == 150 && g[0].brightness == 150);
    CHECK(g[0].rgb[0] == 255 && g[0].rgb[1] == 13 && g[0].rgb[2] == 19);
    CHECK_NEAR(g[0].scale, 0.5f, 1e-6f);
    CHECK_NEAR(g[0].proxy, 64.f, 1e-6f);
    CHECK_NEAR(g[0].hdr, 0.7f, 1e-6f);
    CHECK(!g[1].on && g[2].on);
    CHECK_NEAR(g[1].scale, 64.f, 1e-6f);
    CHECK(g[3].beam && !g[3].on && g[3].turning && !g[3].backwards && g[3].axis == 1 && g[3].fog);
    CHECK_NEAR(g[3].width, 102.3f, 1e-4f);
    CHECK_NEAR(g[3].top_spin, 90.f, 1e-6f);
    CHECK_NEAR(g[3].halo, 60.f, 1e-6f);
    CHECK(g[4].on && !g[4].turning && g[4].backwards && g[4].axis == 0 && !g[4].fog);  // 1 + 8 + 32 + 64
    CHECK_NEAR(g[4].length, 500.f, 1e-6f);
    CHECK_NEAR(g[4].width, 10.f, 1e-6f);
    CHECK(g[5].on && !g[5].turning);
    CHECK_NEAR(g[5].halo, 16.f, 1e-6f);
    CHECK_NEAR(g[5].top_spin, 0.f, 1e-6f);
    // A light that is on from the start has been switched on once: that is when a beam takes its colour.
    CHECK(g[4].lit == 1u && g[5].lit == 1u && g[3].lit == 0u);
    st.s.post("hidden", "ShowSprite", "", 0);
    st.s.post("hidden", "Color", "10 20 30", 0);
    st.s.post("hidden", "Alpha", "77", 0);
    st.s.post("shown", "ToggleSprite", "", 0);
    st.s.post("turns", "LightOn", "", 0);
    st.s.post("turns", "Reverse", "", 0);
    st.s.post("stands", "LightOff", "", 0);
    st.tick();
    CHECK(g[1].on && g[1].rgb[0] == 10 && g[1].rgb[1] == 20 && g[1].rgb[2] == 30 && g[1].alpha == 77 && g[1].brightness == 255);
    CHECK(!g[2].on && g[3].on && g[3].backwards && !g[5].on);
    CHECK_EQ(g[3].lit, 1u);
    st.s.post("turns", "Stop", "", 0);
    st.s.post("turns", "LightOn", "", 0);
    st.s.post("shown", "Kill", "", 0);
    st.tick();
    CHECK(!g[3].turning);
    CHECK_EQ(g[3].lit, 1u);  // it was on
    CHECK(!st.s.alive(g[2].entity));
    CHECK_NEAR(st.s.tone_rule().hi, 8.f, 1e-6f);
}

// v1.0.1 A lamp keeps its place as the map has it: what it gives for each frame is what the entity system works out from the
// map's text, standing, riding a lift and turned with something.
TEST(a_glow_knows_its_place_without_asking_the_map) {
    Stage st;
    const float lo[3] = {440, -60, 980}, hi[3] = {560, 60, 1000};
    st.map.entity(kv({"classname", "func_elevator", "targetname", "lift", "origin", "500 0 1000", "speed", "100", "acceleration", "1000", "top", "500 0 1000", "bottom",
                      "500 0 600"}),
                  lo, hi);
    st.map.entity(kv({"classname", "env_sprite", "model", "sprites/glow.vmt", "angles", "12 -34 56", "origin", "-10 20 1030", "spawnflags", "1"}));
    st.map.entity(kv({"classname", "env_sprite", "model", "sprites/glow.vmt", "angles", "10 20 30", "origin", "510 20 1030", "parentname", "lift", "spawnflags", "1"}));
    st.map.entity(kv({"classname", "beam_spotlight", "angles", "-15 140 7", "origin", "490 -20 1030", "parentname", "lift", "spawnflags", "3", "maxspeed", "90"}));
    CHECK(st.start());
    st.tick();
    const std::vector<ent::Glow>& g = st.s.glows();
    CHECK_EQ(g.size(), size_t{3});
    if (g.size() != 3) return;
    float first[3] = {0, 0, 0};
    const auto same = [&](const char* when) {
        for (const ent::Glow& l : g) {
            float at[3], axis[3][3], at2[3], axis2[3][3], dir[3];
            st.s.placement(l.entity, at, axis);
            st.s.glow_at(l, at2);
            st.s.glow_axes(l, axis2);
            st.s.glow_points(l, 0, dir);
            float off = 0;
            for (int a = 0; a < 3; ++a) {
                off = std::max(off, std::fabs(at[a] - at2[a]));
                off = std::max(off, std::fabs(axis[0][a] - dir[a]));
                for (int b = 0; b < 3; ++b) off = std::max(off, std::fabs(axis[a][b] - axis2[a][b]));
            }
            if (off > 1e-4f) std::printf("  %s: glow %d is %g off\n", when, l.entity, off);
            CHECK(off <= 1e-4f);
        }
    };
    same("standing");
    st.s.glow_at(g[1], first);
    // Turned by 30 degrees about its second angle: as the map would have it with "-15 170 7".
    float dir[3];
    st.s.glow_points(g[2], 30.f, dir);
    const float d2r = 3.14159265f / 180.f, want[3] = {cosf(-15 * d2r) * cosf(170 * d2r), cosf(-15 * d2r) * sinf(170 * d2r), -sinf(-15 * d2r)};
    CHECK_EQ(g[2].axis, 1);
    for (int a = 0; a < 3; ++a) CHECK_NEAR(dir[a], want[a], 1e-4f);
    st.s.post("lift", "MoveToFloor", "bottom", 0);
    st.tick(8.f);
    same("after the ride");
    float at[3];
    st.s.glow_at(g[1], at);
    CHECK_NEAR(at[2] - first[2], -400.f, 1.f);
    const float turned[12] = {0, -1, 0, 440.f + 60.f, 1, 0, 0, 60.f - 440.f, 0, 0, 1, 0};
    for (const ent::Glow& l : g) st.s.set_follower(l.entity, turned);
    st.tick();
    same("turned");
}

TEST(the_map_limits_the_exposure) {
    Stage st;
    st.map.entity(kv({"classname", "env_tonemap_controller", "targetname", "tone"}));
    CHECK(st.start());
    st.s.post("tone", "SetAutoExposureMin", ".5", 0);
    st.s.post("tone", "SetAutoExposureMax", "11", 0);
    st.tick();
    CHECK_NEAR(st.s.tone_rule().lo, 0.5f, 1e-6f);
    CHECK_NEAR(st.s.tone_rule().hi, 11.f, 1e-6f);
    CHECK_NEAR(st.s.tone_rule().bright, 1.f, 1e-6f);  // [Bin] until the map says otherwise
    CHECK_NEAR(st.s.tone_rule().target, 45.f, 1e-6f);
    CHECK_NEAR(st.s.tone_rule().rate, 1.f, 1e-6f);
    st.s.post("tone", "SetTonemapPercentBrightPixels", "5", 0);
    st.s.post("tone", "SetTonemapRate", ".25", 0);
    st.tick();
    CHECK_NEAR(st.s.tone_rule().bright, 5.f, 1e-6f);
    CHECK_NEAR(st.s.tone_rule().rate, 0.25f, 1e-6f);
}

// v0.66.4 [Data] c9m2's cars: a logic_case draws the paint of each when the map starts.
TEST(cars_are_painted_by_lot) {
    Stage st;
    if (!st.open("c9m2_lots")) return;
    const int car = st.s.find("car_sedan7-car_physics");
    CHECK(car >= 0);
    CHECK_EQ(st.s.paint(car), 0u);  // white where it is placed
    st.tick(0.5f);
    const uint32_t now = st.s.paint(car);
    static const uint32_t kLot[8][3] = {{52, 46, 46}, {253, 241, 203}, {162, 189, 196}, {114, 80, 52}, {197, 176, 129}, {156, 81, 62}, {226, 188, 87}, {99, 135, 157}};
    int hit = 0;
    for (const uint32_t* c : kLot) hit += now == (ent::PropState::kPainted | c[0] | c[1] << 8 | c[2] << 16);
    CHECK_EQ(hit, 1);
    const ent::PropState* ps = st.s.prop_states();
    auto all = [&](uint32_t want) {
        int n = 0;
        for (uint32_t i = 0; i < st.v.header->prop_instances.count; ++i)
            if (st.v.prop_instances[i].entity == static_cast<uint32_t>(car)) {
                ++n;
                CHECK_EQ(ps[i].paint, want);
            }
        return n;
    };
    CHECK(all(now) > 0);
    st.s.post("car_sedan7-car_physics", "Color", "0 0 0", 0);  // black is a colour too
    st.tick(0.1f);
    CHECK(all(ent::PropState::kPainted) > 0);
}

// v0.66.4 [Data] c3m3's drawbridge stands raised when the map starts ("spawnpos" 1), and the lever lets it down.
// The lever itself hangs on the bridge and turns with it.
// v0.66.4 c11m2's police car comes to rest a little higher and turned. Its glass and its light bar, which the map puts
// at the same place and angles, go with it.
TEST(what_is_attached_rests_with_its_parent) {
    Stage st;
    if (!st.open("c11m2_offices")) return;
    const int car = st.s.find("car_police1");
    CHECK(car >= 0);
    // The model's place in the world: where the instance is, moved by its state.
    const auto place = [&st](size_t i, float out[12]) {
        const float *a = st.s.prop_states()[i].xf.m, *b = st.v.prop_instances[i].xform;
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 4; ++c) out[r * 4 + c] = a[r * 4] * b[c] + a[r * 4 + 1] * b[4 + c] + a[r * 4 + 2] * b[8 + c] + (c == 3 ? a[r * 4 + 3] : 0.f);
    };
    float want[12] = {}, got[12];
    int seen = 0, bodies = 0;
    for (size_t i = 0; i < st.v.header->prop_instances.count; ++i)
        if (static_cast<int>(st.v.prop_instances[i].entity) == car) place(i, want), ++bodies;
    CHECK_EQ(bodies, 1);
    for (size_t i = 0; i < st.v.header->prop_instances.count; ++i) {
        const int e = static_cast<int>(st.v.prop_instances[i].entity);
        if (e != car + 1) continue;  // (its glass)
        place(i, got);
        for (int k = 0; k < 12; ++k) CHECK_NEAR(got[k], want[k], k % 4 == 3 ? .05f : 1e-3f);
        // Not where the map has it.
        const float dx = got[3] - 7887.55f, dy = got[7] - 5215.36f, dz = got[11] - 9.845f;
        CHECK(dx * dx + dy * dy + dz * dz > 1.f);
        ++seen;
    }
    CHECK_EQ(seen, 1);
}

TEST(c3m3_bridge_comes_down) {
    Stage st;
    if (!st.open("c3m3_shantytown")) return;
    st.pv.present = false;
    const int bridge = st.s.find("bridge_minifinale"), lever = st.s.find("handle_minifinale_button");
    CHECK(bridge >= 0 && lever >= 0);
    uint32_t m = 0;
    while (m < st.v.header->brush_models.count && st.v.brush_models[m].entity != static_cast<uint32_t>(bridge)) ++m;
    CHECK(m < st.v.header->brush_models.count);
    // how far it is turned about y: the first column's angle in x and z
    const auto turned = [&] {
        const float* t = st.s.model_states()[m].xf.m;
        return std::atan2(t[8], t[0]) * 57.29578f;
    };
    st.tick(0.5f);
    CHECK_NEAR(std::fabs(turned()), 75.f, 0.1f);
    float up[3], down[3];
    st.s.position(lever, up);
    st.s.post("bridge_minifinale", "Close", "", 0);
    st.tick(5.f);
    CHECK(std::fabs(turned()) > 45.f && std::fabs(turned()) < 55.f);  // 5 degrees a second
    st.tick(12.f);
    CHECK_NEAR(turned(), 0.f, 0.1f);
    st.s.position(lever, down);
    CHECK(std::fabs(up[0] - down[0]) + std::fabs(up[2] - down[2]) > 0.5f);
}

// c10m5's boat: what lies, stands and pushes on it goes along with it.
TEST(c10m5_boat_carries_its_things) {
    Stage st;
    if (!st.open("c10m5_houseboat")) return;
    st.pv.present = false;
    st.tick(0.5f);
    float t = 0;
    int boat = -1;
    st.s.attachment = [&](int prop, const char* name, float pos[3], float axis[3][3]) {
        if (prop != boat || strcasecmp(name, "attachment_root")) return false;
        const float at[3] = {2496.f + 60.f * t, -6080.f + 100.f * t, -55.f}, m[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
        std::memcpy(pos, at, sizeof at);
        std::memcpy(axis, m, sizeof m);
        return true;
    };
    for (uint32_t e = 0; e < st.s.count(); ++e) {
        char n[64];
        if (!std::strcmp(st.s.targetname(static_cast<int>(e), n, sizeof n), "model_boat")) boat = static_cast<int>(e);
    }
    CHECK(boat >= 0);
    st.s.post("relay_init_boat", "Trigger", "", 0);
    st.tick(1.f);
    const int push = st.s.find("trigger_push_boat"), kill = st.s.find("trigger_boat_kill_infected"), spot = st.s.find("survivor"), speaker = st.s.find("target_boat_speaker");
    CHECK(push >= 0 && kill >= 0 && spot >= 0 && speaker >= 0);
    CHECK(st.s.hangs(push) && st.s.hangs(kill) && st.s.hangs(spot) && st.s.hangs(speaker));
    float before[4][3], after[4][3];
    const int which[4] = {push, kill, spot, speaker};
    for (int i = 0; i < 4; ++i) st.s.position(which[i], before[i]);
    t = 2.f;
    st.tick(0.1f);
    for (int i = 0; i < 4; ++i) {
        st.s.position(which[i], after[i]);
        CHECK_NEAR(after[i][0] - before[i][0], 120.f, 0.1f);
        CHECK_NEAR(after[i][1] - before[i][1], 200.f, 0.1f);
        CHECK_NEAR(after[i][2] - before[i][2], 0.f, 0.1f);
    }
}

// v0.67.0 [Bin] 0x101969d0: the collision of a prop that hangs on a bone goes where the bone is, and along with the prop;
// without such a bone it has none.
TEST(collision_that_hangs_on_a_bone) {
    Stage st;
    const float lo[3] = {440, -60, 980}, hi[3] = {560, 60, 1000};
    st.map.entity(kv({"classname", "func_elevator", "targetname", "lift", "origin", "500 0 1000", "speed", "100", "acceleration", "1000", "top", "500 0 1000", "bottom",
                      "500 0 600"}),
                  lo, hi);
    const float glo[3] = {440, 60, 1010}, ghi[3] = {560, 64, 1100};  // a gate at the edge of its floor
    const int gate = st.map.entity(kv({"classname", "prop_dynamic", "targetname", "gate", "origin", "500 60 1000", "parentname", "lift", "solid", "6"}), glo, ghi);
    CHECK(st.start());
    st.tick();
    const int m = st.s.model_of(gate);
    CHECK(m >= 0);
    auto hit = [&](float x, float y, float z, int across = 1) {  // from 40 before it to 40 behind
        float p[3] = {x, y, z}, q[3] = {x, y, z};
        const float zero[3] = {0, 0, 0};
        p[across] -= 40.f, q[across] += 40.f;
        coll::Trace t;
        st.world.trace(p, q, zero, zero, vmapfmt::MASK_PLAYERSOLID, &t);
        return t.fraction < 1.f && t.model == m;
    };
    CHECK(hit(500, 60, 1050));
    const float up[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 91};
    st.s.set_follower(gate, up);  // it rises
    st.tick();
    CHECK(!hit(500, 60, 1050) && hit(500, 60, 1150));
    st.s.post("lift", "MoveToFloor", "bottom", 0);
    st.tick(8.f);
    CHECK(hit(500, 60, 750) && !hit(500, 60, 650) && !hit(500, 60, 1150));
    const float turned[12] = {0, -1, 0, 440.f + 60.f, 1, 0, 0, 60.f - 440.f, 0, 0, 1, 0};  // round its hinge at (440 60)
    st.s.set_follower(gate, turned);
    st.tick();
    CHECK(!hit(500, 60, 650) && hit(438, 90, 650, 0) && hit(438, 170, 650, 0) && !hit(438, 190, 650, 0));
    st.s.set_follower(gate, nullptr);
    st.tick();
    CHECK(!hit(500, 60, 650) && !hit(438, 120, 650, 0));
}

// v0.67.0 [Bin] 0x100e5310, 0x100e5f70, 0x100e5750: "top" and "bottom" are the lift's own keys, any other name is a floor of
// its own; its origin goes there, 0.75 s after it is told, and 0.75 s after it stands it says so.
TEST(a_lift_goes_to_its_floors) {
    Stage st;
    const float lo[3] = {-60, -60, -20}, hi[3] = {60, 60, 180};  // a car with walls: its floor lies below its origin, its roof far above
    const int e = st.map.entity(kv({"classname", "func_elevator", "targetname", "lift", "origin", "500 0 1000", "speed", "100", "acceleration", "50", "top", "500 0 1000",
                                    "bottom", "500 0 200"}) +
                                    say("OnReachedTop", "top") + say("OnReachedBottom", "bottom") + say("OnReachedFloor", "wrong"),
                                lo, hi);
    st.map.entity(kv({"classname", "info_elevator_floor", "targetname", "middle", "origin", "500 0 600"}) + say("OnReachedFloor", "middle"));
    CHECK(st.start());
    auto z = [&] {
        float p[3];
        st.s.own_origin(e, p);
        return p[2];
    };
    st.s.post("lift", "MoveToFloor", "bottom", 0);
    st.tick(0.7f);
    CHECK_NEAR(z(), 1000.f, 0.01f);
    // Two seconds to its full speed: 100 units; then 100 a second; it brakes for the last 100, and is there as soon as it
    // would have been without braking.
    st.tick(0.05f + 2.f);
    CHECK_NEAR(z(), 900.f, 3.f);
    st.tick(3.f);
    CHECK_NEAR(z(), 600.f, 3.f);
    st.tick(3.5f);
    CHECK_NEAR(z(), 256.f, 3.f);
    CHECK(is(st.take(), ""));
    st.tick(0.6f);
    CHECK_NEAR(z(), 200.f, 0.001f);
    CHECK(is(st.take(), ""));  // there, and not a word yet
    st.tick(0.8f);
    CHECK(is(st.take(), "bottom"));
    st.s.post("lift", "MoveToFloor", "middle", 0);
    st.tick(8.f);
    CHECK_NEAR(z(), 600.f, 0.001f);
    CHECK(is(st.take(), "middle"));
    st.s.post("lift", "MoveToFloor", "nowhere", 0);
    st.tick(2.f);
    CHECK_NEAR(z(), 600.f, 0.001f);
    st.s.post("lift", "MoveToFloor", "top", 0);
    st.tick(8.f);
    CHECK_NEAR(z(), 1000.f, 0.001f);
    CHECK(is(st.take(), "top"));
}

// v0.67.0 [Bin] 0x10112150: none twice before all have been picked, nor the last of a round first in the next.
TEST(a_shuffle_picks_each_once) {
    Stage st;
    std::string c = kv({"classname", "logic_case", "targetname", "c"});
    for (const char* w : {"OnCase01", "OnCase02", "OnCase05", "OnCase09"}) c += say(w, w + 6);
    st.map.entity(c);
    CHECK(st.start());
    std::string last;
    for (int round = 0; round < 40; ++round) {
        std::vector<std::string> got;
        for (int i = 0; i < 4; ++i) {
            st.s.post("c", "PickRandomShuffle", "", 0);
            st.tick(0.05f);
            got.push_back(st.take());
        }
        CHECK(got[0] != last);
        last = got[3];
        std::sort(got.begin(), got.end());
        CHECK(got == (std::vector<std::string>{"01", "02", "05", "09"}));
    }
}

// v1.1.0 [Bin] 0x10118860, 0x10118940: the second half has the first half's picks, in the same order.
TEST(versus_random_picks_the_same_in_the_second_half) {
    ent::System::VersusPicks picks;
    std::vector<std::string> first, second;
    for (int half = 0; half < 2; ++half) {
        Stage st;
        std::string c = kv({"classname", "logic_versus_random", "targetname", "c"});
        for (const char* w : {"OnRandom01", "OnRandom02", "OnRandom03", "OnRandom07"}) c += say(w, w + 8);
        st.map.entity(c);
        CHECK(st.start());
        picks.half(half == 1);
        st.s.set_versus_picks(&picks);
        for (int i = 0; i < 24; ++i) {
            st.s.post("c", "PickRandom", "", 0);
            st.tick(0.05f);
            (half ? second : first).push_back(st.take());
        }
    }
    CHECK(first == second);
    std::sort(first.begin(), first.end());
    first.erase(std::unique(first.begin(), first.end()), first.end());
    CHECK(first.size() >= 2 && !first[0].empty());
}

// v1.1.0 [Bin] 0x103335cc: only a trigger_hurt_ghost kills who has not come to life yet.
TEST(ghosts_die_in_their_own_trigger_alone) {
    Stage st;
    const float lo[3] = {-60, -60, -20}, hi[3] = {60, 60, 180}, mn[3] = {-16, -16, 0}, mx[3] = {16, 16, 71};
    const float lo2[3] = {440, -60, -20}, hi2[3] = {560, 60, 180};
    st.map.entity(kv({"classname", "trigger_hurt", "origin", "0 0 0", "damage", "100"}), lo, hi, true);
    st.map.entity(kv({"classname", "trigger_hurt_ghost", "targetname", "g", "origin", "500 0 0", "damage", "100"}), lo2, hi2, true);
    CHECK(st.start());
    st.tick(0.05f);
    const float in_plain[3] = {0, 0, 0}, in_ghosts[3] = {500, 0, 0};
    CHECK(!st.s.hurts_ghost(in_plain, mn, mx));
    CHECK(st.s.hurts_ghost(in_ghosts, mn, mx));
    st.s.post("g", "Disable", "", 0);
    st.tick(0.05f);
    CHECK(!st.s.hurts_ghost(in_ghosts, mn, mx));
}

// v1.1.0 the walls of a .vteam: only a mask that names them meets one, and not once its entity is gone; and a line
// through the box of a func_block_charge.
TEST(walls_for_the_infected_alone) {
    Stage st;
    CHECK(st.start());
    std::vector<vmapfmt::Plane> planes;
    const float lo[3] = {300, -50, 0}, hi[3] = {320, 50, 200};
    BoxMap::make(planes, lo, hi, 0);
    vteamfmt::Header h{};
    std::memcpy(h.magic, vteamfmt::kMagic, 4);
    h.version = vteamfmt::kVersion;
    h.plane_count = 6, h.brush_count = 1, h.box_count = 1, h.mark_count = 1, h.corner_count = 3;
    const vteamfmt::Mark mark{5, vteamfmt::kClimb, 0, 3};
    const vteamfmt::Corner corner[3] = {{{0, 0, 0}, {0, 0}}, {{0, 32, 0}, {1, 0}}, {{0, 32, 64}, {1, 1}}};
    vteamfmt::Brush b{{300, -50, 0}, {320, 50, 200}, 0, 6, 5};
    const vteamfmt::Box box{{600, -50, 0}, {620, 50, 200}};
    std::vector<uint8_t> file(sizeof h + 6 * sizeof planes[0] + sizeof b + sizeof box + sizeof mark + sizeof corner);
    const size_t at_mark = file.size() - sizeof corner - sizeof mark;
    std::memcpy(&file[0], &h, sizeof h);
    std::memcpy(&file[sizeof h], planes.data(), 6 * sizeof planes[0]);
    std::memcpy(&file[sizeof h + 6 * sizeof planes[0]], &b, sizeof b);
    std::memcpy(&file[at_mark - sizeof box], &box, sizeof box);
    std::memcpy(&file[at_mark], &mark, sizeof mark);
    std::memcpy(&file[at_mark + sizeof mark], corner, sizeof corner);
    vteamfmt::View v;
    CHECK(vteamfmt::parse(file.data(), file.size(), &v));
    st.world.set_team_walls(v);
    CHECK_EQ(st.world.team_walls(), 1u);
    CHECK(v.mark_count == 1 && v.marks[0].entity == 5 && v.corners[2].pos[2] == 64.f);
    const float from[3] = {200, 0, 100}, to[3] = {700, 0, 100}, mn[3] = {-16, -16, -30}, mx[3] = {16, 16, 30};
    coll::Trace t;
    st.world.trace(from, to, mn, mx, vmapfmt::MASK_PLAYERSOLID, &t);
    CHECK(t.fraction == 1.f);
    st.world.trace(from, to, mn, mx, vmapfmt::MASK_PLAYERSOLID | vmapfmt::CONTENTS_TEAM1, &t);
    CHECK_NEAR(t.end[0], 284.f, 0.1f);
    CHECK(t.normal[0] == -1.f);
    st.world.check_team_walls([](void*, int e) { return e != 5; }, nullptr);
    st.world.trace(from, to, mn, mx, vmapfmt::MASK_PLAYERSOLID | vmapfmt::CONTENTS_TEAM1, &t);
    CHECK(t.fraction == 1.f);
    const float past[3] = {700, 90, 100}, short_of[3] = {590, 0, 100}, over[3] = {700, 0, 900};
    CHECK(st.world.charge_blocked(from, to) && st.world.charge_blocked(to, from));
    CHECK(!st.world.charge_blocked(from, past) && !st.world.charge_blocked(from, short_of) && !st.world.charge_blocked(from, over));
    // Files that are cut, or say more than they hold.
    for (size_t n = 0; n < file.size(); ++n) CHECK(!vteamfmt::parse(file.data(), n, &v));
    for (uint32_t bad : {7u, 0xFFFFFFFFu}) {
        std::vector<uint8_t> f = file;
        std::memcpy(&f[sizeof h + 6 * sizeof planes[0] + offsetof(vteamfmt::Brush, plane_count)], &bad, 4);
        CHECK(!vteamfmt::parse(f.data(), f.size(), &v));
        std::memcpy(&f[offsetof(vteamfmt::Header, brush_count)], &bad, 4);
        CHECK(!vteamfmt::parse(f.data(), f.size(), &v));
        for (const size_t of : {offsetof(vteamfmt::Mark, kind), offsetof(vteamfmt::Mark, first_corner), offsetof(vteamfmt::Mark, corner_count)}) {
            f = file;
            std::memcpy(&f[at_mark + of], &bad, 4);
            CHECK(!vteamfmt::parse(f.data(), f.size(), &v));
        }
    }
}

// v0.67.0 [Bin] 0x102e8c20: a volume that marks the nav mesh does so as it comes into the world; what a point_template keeps is
// not there yet, whoever asks for its class.
TEST(marks_that_a_template_keeps) {
    Stage st;
    const float lo[3] = {-60, -60, -20}, hi[3] = {60, 60, 180};
    st.map.entity(kv({"classname", "func_nav_attribute_region", "targetname", "always", "origin", "500 0 0", "spawnflags", "2048"}), lo, hi);
    const int kept = st.map.entity(kv({"classname", "func_nav_attribute_region", "targetname", "survival_marks", "origin", "900 0 0", "spawnflags", "32"}), lo, hi);
    st.map.entity(kv({"classname", "point_template", "targetname", "survival", "Template01", "survival_marks", "Template02", "spot"}));
    const int spot = st.map.entity(kv({"classname", "info_survivor_rescue", "targetname", "spot", "origin", "0 0 0"}));
    CHECK(st.start());
    std::vector<ent::System::NavRegion> r;
    st.s.take_nav_regions(&r);
    CHECK_EQ(r.size(), size_t{1});
    CHECK(!st.s.alive(kept) && !st.s.alive(spot));
    CHECK_EQ(st.s.find_class("info_survivor_rescue"), -1);
    st.s.post("survival", "ForceSpawn", "", 0);
    st.tick(0.1f);
    r.clear();
    st.s.take_nav_regions(&r);
    CHECK_EQ(r.size(), size_t{1});
    CHECK(st.s.alive(kept) && st.s.find_class("info_survivor_rescue") == spot);
}

// v0.67.0 the counter of the gas cans: the map turns it on and sets how many it takes, every can poured counts, and a
// guest is told.
TEST(the_gas_cans_are_counted) {
    Stage st;
    st.map.entity(kv({"classname", "game_scavenge_progress_display", "targetname", "progress_display", "max", "1"}));
    const int director = st.map.entity(kv({"classname", "info_director", "targetname", "director"}));
    CHECK(st.start());
    st.s.set_record(true);
    CHECK(!st.s.scavenge().on);
    st.s.post("progress_display", "TurnOn", "", 0);
    st.tick();
    CHECK(st.s.scavenge().on && st.s.scavenge().goal == 1);
    st.s.post("progress_display", "SetTotalItems", "13", 0);
    st.tick();
    st.s.fire_output(director, "OnTeamScored");
    st.s.fire_output(director, "OnTeamScored");
    CHECK(st.s.scavenge().score == 2 && st.s.scavenge().goal == 13 && st.s.scavenge().to_win() == 11);
    std::string last;
    int e = -1;
    for (const auto& r : st.s.recorded())
        if (r.input == "_scavenge") last = r.param, e = r.entity;
    CHECK(last == "1 2 13" && e == director);
    CHECK(st.s.apply_net(director, "_scavenge", "1 7 13") && st.s.scavenge().score == 7);
    CHECK(!st.s.apply_net(director, "_scavenge", "1 -4 13") && !st.s.apply_net(director, "_scavenge", "x") && st.s.scavenge().score == 7);
    st.s.post("progress_display", "TurnOff", "", 0);
    st.tick();
    CHECK(!st.s.scavenge().on);
}

// v1.0.6 the map's triggers notice what a survivor let go: those that ask for things (spawnflags 8 or 64), and
// only what their filter lets through (c1m2: a cola on the shop's roof brings a new one; c14m2: a can in the sea).
TEST(triggers_notice_what_was_let_go) {
    Stage st;
    const float a0[3] = {100, -50, 0}, a1[3] = {200, 50, 60}, b0[3] = {-200, -50, 0}, b1[3] = {-100, 50, 60}, c0[3] = {-50, 100, 0}, c1[3] = {50, 200, 60};
    st.map.entity(kv({"classname", "filter_activator_model", "targetname", "cola_filter", "model", "models/w_models/weapons/w_cola.mdl", "negated",
                      "Allow entities that match criteria"}));
    st.map.entity(kv({"classname", "trigger_multiple", "spawnflags", "8", "wait", "1", "filtername", "cola_filter"}) + say("OnTrigger", "roof"), a0, a1, true);
    st.map.entity(kv({"classname", "trigger_hurt", "spawnflags", "8", "damage", "10000", "damagecap", "10000", "damagetype", "0"}), b0, b1, true);
    st.map.entity(kv({"classname", "trigger_multiple", "spawnflags", "1", "wait", "1"}) + say("OnTrigger", "walk"), c0, c1, true);
    CHECK(st.start());
    ent::Loose l[2];
    l[0].id = ent::loose_entity(3), l[1].id = ent::loose_entity(4);
    l[0].model = "models/props_junk/gascan001a.mdl", l[1].model = "models/w_models/weapons/w_cola.mdl";
    st.pv.loose = l;
    st.pv.loose_count = 2;
    int hurt = 0, hurt_id = 0;
    float damage = 0;
    auto run = [&](float seconds) {
        for (float t = 0; t < seconds - 0.001f; t += kDt) {
            st.tick();
            for (const ent::Effects::Hit& h : st.fx.loose_hurt) ++hurt, hurt_id = h.id, damage = h.damage;
        }
    };
    run(0.3f);
    CHECK(is(st.take(), ""));
    l[0].at[0] = 150;  // a can on the roof: not what its filter asks for
    run(0.3f);
    CHECK(is(st.take(), ""));
    l[1].at[0] = 150;  // the cola
    run(0.3f);
    CHECK(is(st.take(), "roof"));
    l[1].at[0] = 0, l[1].at[1] = 150;  // where only players count
    run(1.2f);
    CHECK(is(st.take(), ""));
    CHECK_EQ(hurt, 0);
    l[0].at[0] = -150;  // the can in the sea
    run(0.1f);
    std::printf("  hurt %d times: item %d, %.0f\n", hurt, ent::kLooseEntity - hurt_id, damage);
    CHECK(hurt >= 1 && hurt_id == l[0].id && damage >= 20.f);
}

// v1.0.6 (mutation.h) the rescue that waits for the gnome, or leaves with the first one in it.
TEST(a_rescue_by_the_rules_of_a_mutation) {
    const float b0[3] = {100, -50, 0}, b1[3] = {200, 50, 60}, c0[3] = {-200, -50, 0}, c1[3] = {-100, 50, 60}, area[3] = {150, 0, -40};
    for (int rule = 0; rule < 3; ++rule) {  // the usual one, the gnome's, the first one's
        Stage st;
        st.map.entity(kv({"classname", "trigger_multiple", "spawnflags", "1", "wait", "1", "entireteam", "2"}) + say("OnEntireTeamStartTouch", "elsewhere"), c0, c1, true);
        st.map.entity(kv({"classname", "trigger_multiple", "spawnflags", "1", "wait", "1", "entireteam", "2"}) + say("OnEntireTeamStartTouch", "away"), b0, b1, true);
        CHECK(st.start());
        st.s.set_rescue(rule == 1, rule == 2, area);
        ent::Body mate;
        mate.id = ent::mate_entity(0);
        mate.feet[0] = -500;
        st.others = {mate};
        st.at(-500, 300, 0);
        st.tick(0.3f);
        st.others[0].feet[0] = 150;  // one is in
        st.tick(0.3f);
        CHECK(is(st.take(), rule == 2 ? "away" : ""));
        st.at(150, 20, 0);  // both are
        st.tick(0.3f);
        CHECK(is(st.take(), rule == 0 ? "away" : rule == 1 ? "" : "away"));  // (the output was not made for once only)
        st.pv.weapon = "weapon_gnome";  // they take it in the hands, standing there
        st.tick(0.3f);
        CHECK(is(st.take(), rule == 1 ? "away" : ""));
        st.pv.weapon = "weapon_pistol", st.others[0].gnome = true;  // the other one has it now
        st.tick(0.3f);
        CHECK(is(st.take(), ""));
        st.at(-150, 0, 0), st.others[0].feet[0] = -150;  // another trigger goes by nobody's rule
        st.tick(0.3f);
        CHECK(is(st.take(), "elsewhere"));
    }
}

// v1.1.0 [SDK] CBaseDoor::Use: a bot that runs into a closed door uses it, and that does nothing to a door which only the map
// opens (a lift's). It pulled c8m4's shaft open.
TEST(bots_open_only_what_opens_by_hand) {
    Stage t;
    const float lo[3] = {-2, -28, 0}, hi[3] = {2, 28, 100}, from[3] = {-60, 0, 0};
    const char* const names[6] = {"lift", "hand slide", "gate", "hand turn", "barrier", "room"};
    t.map.entity(kv({"classname", "func_door", "targetname", names[0], "origin", "0 0 50", "movedir", "0 90 0", "speed", "50", "wait", "4", "spawnflags", "131104"}), lo, hi);
    t.map.entity(kv({"classname", "func_door", "targetname", names[1], "origin", "0 100 50", "movedir", "0 90 0", "speed", "50", "wait", "-1", "spawnflags", "288"}), lo, hi);
    t.map.entity(kv({"classname", "func_door_rotating", "targetname", names[2], "origin", "0 200 50", "distance", "90", "speed", "200"}), lo, hi);
    t.map.entity(kv({"classname", "func_door_rotating", "targetname", names[3], "origin", "0 300 50", "distance", "90", "speed", "200", "spawnflags", "256"}), lo, hi);
    t.map.entity(kv({"classname", "prop_door_rotating", "targetname", names[4], "origin", "0 400 50", "distance", "90", "speed", "200", "spawnflags", "32768"}), lo, hi);
    t.map.entity(kv({"classname", "prop_door_rotating", "targetname", names[5], "origin", "0 500 50", "distance", "90", "speed", "200"}), lo, hi);
    CHECK(t.start());
    t.tick();
    for (int k = 0; k < 6; ++k) {
        const int d = t.s.find(names[k]);
        CHECK(d >= 0);
        if (d < 0) continue;
        float before[3], after[3];
        t.s.position(d, before);
        if (k >= 2 && k % 2 == 0) CHECK(!t.s.bot_open_door(t.s.model_of(d), from));  // the way before it is looked at too
        t.s.bot_use_door(t.s.model_of(d), from);
        t.tick(3);
        t.s.position(d, after);
        const bool moved = std::fabs(after[1] - before[1]) > 10.f || std::fabs(t.s.door_angle(d)) > 10.f;
        if (moved != (k % 2 == 1)) std::printf("    %s: %s\n", names[k], moved ? "it opened" : "it stayed shut");
        CHECK(moved == (k % 2 == 1));
    }
}

// v1.0.6 who may break what (obstacle.h, Only): a wall for the infected, one for a Tank, by their keys and by their names.
// v1.0.6 [Bin] a rescue closet's door: whole until somebody opens it, and a door like any other from then on.
TEST(a_rescue_door_waits_for_a_hand) {
    using Leaf = ent::System::Leaf;
    Stage t;
    const float leaf_lo[3] = {-2, -28, 0}, leaf_hi[3] = {2, 28, 100};
    t.map.entity(kv({"classname", "prop_door_rotating", "targetname", "closet", "origin", "0 -28 50", "distance", "90", "speed", "200", "health", "100"}),
                 leaf_lo, leaf_hi);
    t.map.entity(kv({"classname", "info_survivor_rescue", "origin", "100 0 1", "angles", "0 270 0"}));
    CHECK(t.start());
    t.tick();
    const int d = t.s.find("closet");
    CHECK(d >= 0 && t.s.leaf(d) == Leaf::Shut && t.s.leaf(-1) == Leaf::Gone);
    std::vector<ent::System::RescueSpot> spots;
    t.s.rescue_spots(&spots);
    CHECK(spots.size() == 1 && spots[0].pos[0] == 100.f && spots[0].yaw == 270.f);
    const float lo[3] = {0, -100, 0}, hi[3] = {200, 100, 71}, far_lo[3] = {10, -100, 0};
    CHECK(t.s.prop_door(lo, hi) == d && t.s.prop_door(far_lo, hi) == -1);

    // An ordinary one breaks; this one does not.
    t.s.set_rescue_door(d);
    CHECK(!t.s.damage(d, 500.f, ent::System::kDmgClub) && !t.s.damage(d, 500.f, ent::System::kDmgBlast) && t.s.leaf(d) == Leaf::Shut);
    CHECK(t.s.rescue_opened().empty());
    const float from[3] = {-60, 0, 0};
    CHECK(t.s.bot_open_door(t.s.model_of(d), from, ent::mate_entity(1)));
    CHECK(t.s.rescue_opened().size() == 1 && t.s.rescue_opened()[0].door == d && t.s.rescue_opened()[0].who == ent::mate_entity(1));
    CHECK(t.s.leaf(d) == Leaf::Open);
    t.s.rescue_opened().clear();
    t.tick(2);
    CHECK(t.s.leaf(d) == Leaf::Open && std::fabs(t.s.door_angle(d)) > 80.f);
    t.s.shut_door(d);
    t.tick(2);
    CHECK(t.s.leaf(d) == Leaf::Shut);
    // Shut again it is no rescue door any more.
    CHECK(t.s.use_entity(d, from, ent::kPlayerEntity) && t.s.rescue_opened().empty());
    t.tick(2);
    t.s.shut_door(d);
    t.tick(2);

    // The player's own hand; and a finale makes them ordinary.
    t.s.set_rescue_door(d);
    CHECK(t.s.use_entity(d, from, ent::kPlayerEntity));
    CHECK(t.s.rescue_opened().size() == 1 && t.s.rescue_opened()[0].who == ent::kPlayerEntity);
    t.tick(2);
    t.s.shut_door(d);
    t.tick(2);
    t.s.set_rescue_door(d);
    t.s.end_rescue_doors();
}

TEST(only_the_infected_break_their_walls) {
    using ent::System;
    struct Wall { const char* name; const char* type; const char* health; obst::Only only; };
    const Wall walls[] = {{"plain", "0", "1", obst::Only::Anyone}, {"infected", "1", "1", obst::Only::Infected}, {"tanks", "2", "1", obst::Only::Tank},
                          {"zombie_breakwall01", "0", "1", obst::Only::Infected}, {"tank", "0", "1", obst::Only::Tank}, {"thick", "1", "50", obst::Only::Infected}};
    constexpr int kN = sizeof walls / sizeof walls[0];
    // Each on a map of its own: 0 a shot, a machete, fire and a grenade; 1 a survivor running into it; 2 a common's blow;
    // 3 a common running through; 4 a special's claw; 5 a special running through; 6 a Tank's claw; 7 a Tank's rock;
    // 8 a joined player's damage; 9 the map's own Break.
    static const char* const kHow[] = {"survivor", "runs into", "common", "bursts", "claw", "dash", "tank", "rock", "joined", "Break"};
    bool went[kN][10];
    for (int w = 0; w < kN; ++w)
        for (int how = 0; how < 10; ++how) {
            Stage st;
            const float lo[3] = {-50, 100, 0}, hi[3] = {50, 110, 100};
            st.map.entity(kv({"classname", "func_breakable", "targetname", walls[w].name, "breakabletype", walls[w].type, "health", walls[w].health}), lo, hi);
            CHECK(st.start());
            int model = -1, e = -1;
            for (int m = 0; m < 8 && e < 0; ++m)
                if ((e = st.s.model_entity(m)) >= 0) model = m;
            CHECK(e >= 0);
            const float at[3] = {0, 90, 40};
            const char* sound = "";
            obst::Obstacle o;
            CHECK_EQ(st.s.obstacle(model, obst::By::Survivor, &o), walls[w].only == obst::Only::Anyone);
            CHECK_EQ(st.s.obstacle(model, obst::By::Infected, &o), walls[w].only != obst::Only::Tank);
            CHECK(st.s.obstacle(model, obst::By::Tank, &o) && o.kind == obst::Kind::Smashable);
            bpath::Thing t;
            st.s.way_thing(model, &t);
            CHECK_EQ(t.breaks, walls[w].only == obst::Only::Anyone);  // a bot does not try
            CHECK_EQ(t.guarded, walls[w].only != obst::Only::Anyone);
            CHECK_EQ(t.thin, walls[w].only != obst::Only::Tank && walls[w].health[1] == 0);
            const int blows = 20;  // (z_breakable_damage 4 against 50)
            for (int k = 0; k < blows; ++k) switch (how) {
                case 0:
                    st.s.damage(e, 100, System::kDmgBullet, at);
                    st.s.damage(e, 100, System::kDmgMelee);
                    st.s.damage(e, 100, System::kDmgBurn);
                    st.s.damage(e, 100, System::kDmgBlast | System::kDmgBlastSurface);
                    break;
                case 1: st.s.run_into(model, 220, 220, nullptr); break;
                case 2: st.s.blow(model, obst::Striker::Common, at, &sound); break;
                case 3: st.s.blow(model, obst::Striker::Burst, at, &sound); break;
                case 4: st.s.blow(model, obst::Striker::Claw, at, &sound); break;
                case 5: st.s.blow(model, obst::Striker::Dash, at, &sound); break;
                case 6: st.s.blow(model, obst::Striker::Tank, at, &sound); break;
                case 7: st.s.damage_by_tank(e, 999.9f, System::kDmgClub, at); break;
                case 8: st.s.damage(e, 100, System::kDmgAny); break;
                case 9: if (!k) st.s.post(walls[w].name, "Break", "", 0); break;
            }
            st.tick(0.1f);
            went[w][how] = !st.s.obstacle(model, obst::By::Tank, &o);
            // Nothing is left over from whoever struck last.
            if (!went[w][how] && walls[w].only != obst::Only::Anyone) CHECK(!st.s.damage(e, 1000, System::kDmgBullet, at));
        }
    for (int w = 0; w < kN; ++w) {
        std::printf("  %-20s", walls[w].name);
        for (int how = 0; how < 10; ++how) std::printf(" %s:%s", kHow[how], went[w][how] ? "yes" : "no");
        std::printf("\n");
        const bool any = walls[w].only == obst::Only::Anyone, inf = walls[w].only != obst::Only::Tank, thin = walls[w].health[1] == 0;
        CHECK(went[w][0] == any && went[w][1] == any && went[w][8] == any);
        CHECK(went[w][2] == inf && went[w][4] == inf && went[w][3] == (inf && thin) && went[w][5] == (inf && thin));
        CHECK(went[w][6] && went[w][7] && went[w][9]);
    }
}

TEST_MAIN()
