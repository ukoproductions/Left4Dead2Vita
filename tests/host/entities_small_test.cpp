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
    CHECK_EQ(boxes.size(), size_t{7});
    CHECK(boxes.size() == 7 && boxes[1] == 480.f && boxes[4] == 520.f && boxes[5] == 30.f && boxes[6] == -1.f);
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
    CHECK(st.fx.others.size() == 1 && st.fx.others[0].hold == ent::Effects::kDuck);
    st.at(300, 0, 0);
    st.tick();
    CHECK_EQ(int(st.fx.hold), int(ent::Effects::kDuck));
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

TEST_MAIN()
