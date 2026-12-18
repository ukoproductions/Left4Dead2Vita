// Map scripting (task 24, source/game/entities.*): entity I/O on hand-written entity lumps,
// and c1m1_hotel's real elevator sequence (button, relays, director query, case, template,
// elevator, bottom doors) on the converted map when the game is installed.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#include "bsp.h"
#include "bspmesh.h"
#include "collision.h"
#include "gamefs.h"
#include "entities.h"
#include "instructor.h"
#include "mesh.h"
#include "movement.h"
#include "test.h"
#include "vmap_reader.h"
#include "vmap_writer.h"

#ifndef L4D2_GAME_DIR
#error "L4D2_GAME_DIR must be defined"
#endif

namespace {

// A view holding only an entity lump (no brush models, no props).
struct LumpOnly {
    vmapfmt::VmapHeader h{};
    vmapfmt::VmapView v;
    std::string text;
    explicit LumpOnly(const std::string& t) : text(t) {
        v.header = &h;
        v.entities = text.c_str();
        v.entities_size = static_cast<uint32_t>(text.size() + 1);
    }
};

constexpr char E = 0x1b;  // compiled lumps separate output fields with ESC

std::string out(const char* name, const char* target, const char* input, const char* param, float delay, int times = -1) {
    char b[256];
    snprintf(b, sizeof b, "\"%s\" \"%s%c%s%c%s%c%g%c%d\"\n", name, target, E, input, E, param, E, delay, E, times);
    return b;
}

void tick(ent::System& s, float seconds, float dt = 1.f / 60.f) {
    ent::PlayerView pv;
    ent::Effects fx;
    for (float t = 0; t < seconds; t += dt) s.update(dt, pv, &fx);
}

}  // namespace

TEST(logic_auto_relay_delays_and_counter_case) {
    std::string t = "{\n\"classname\" \"worldspawn\"\n}\n";
    t += "{\n\"classname\" \"logic_auto\"\n\"spawnflags\" \"1\"\n" + out("OnMapSpawn", "relay_a", "Trigger", "", 0) + "}\n";
    t += "{\n\"classname\" \"logic_relay\"\n\"targetname\" \"relay_a\"\n" + out("OnTrigger", "count", "Add", "2", 1.0f) +
         out("OnTrigger", "count", "Add", "1", 0.5f) + "}\n";
    t += "{\n\"classname\" \"math_counter\"\n\"targetname\" \"count\"\n\"min\" \"0\"\n\"max\" \"3\"\n" +
         out("OnHitMax", "flag_*", "Kill", "", 0) + out("OutValue", "case_a", "InValue", "", 0) + "}\n";
    t += "{\n\"classname\" \"logic_case\"\n\"targetname\" \"case_a\"\n\"Case01\" \"1\"\n" + out("OnCase01", "flag_one", "Kill", "", 0) + "}\n";
    t += "{\n\"classname\" \"info_target\"\n\"targetname\" \"flag_one\"\n}\n";
    t += "{\n\"classname\" \"info_target\"\n\"targetname\" \"flag_max\"\n}\n";
    LumpOnly l(t);
    ent::System s;
    CHECK(s.init(l.v, nullptr));
    const int one = s.find("flag_one"), max = s.find("flag_max");
    CHECK(one >= 0 && max >= 0);
    tick(s, 0.5f);  // logic_auto fires at 0.2 s; Add 1 arrives at 0.7 s
    CHECK(s.alive(one));
    tick(s, 0.3f);  // 0.8 s: counter = 1 -> OutValue "1" -> case 1 -> flag_one killed
    CHECK(!s.alive(one));
    CHECK(s.alive(max));
    tick(s, 0.5f);  // 1.3 s: Add 2 -> 3 = max -> OnHitMax kills flag_* (wildcard)
    CHECK(!s.alive(max));
    CHECK_EQ(s.stats().inputs_ignored, 0u);
}

// v0.61.0 / v0.62.0 multiplayer: a host records what it delivers (and the entities its
// scripts make); a client following runs none of its own outputs, and the host's records
// bring it to the same state. A follower's damage and outputs wait for the host.
TEST(host_records_and_follower_applies) {
    std::string t = "{\n\"classname\" \"worldspawn\"\n}\n";
    t += "{\n\"classname\" \"logic_auto\"\n\"spawnflags\" \"1\"\n" + out("OnMapSpawn", "relay_a", "Trigger", "", 0) + "}\n";
    t += "{\n\"classname\" \"logic_relay\"\n\"targetname\" \"relay_a\"\n" + out("OnTrigger", "flag_one", "Kill", "", 0.5f) + "}\n";
    t += "{\n\"classname\" \"info_target\"\n\"targetname\" \"flag_one\"\n}\n";
    LumpOnly lh(t), lc(t);
    ent::System host, client;
    CHECK(host.init(lh.v, nullptr));
    CHECK(client.init(lc.v, nullptr));
    host.set_record(true);
    client.set_follower(true);
    const int one = host.find("flag_one");
    CHECK(one >= 0 && client.find("flag_one") == one);
    tick(host, 1.0f);
    tick(client, 1.0f);
    CHECK(!host.alive(one));
    CHECK(client.alive(one));  // the client's own logic_auto did nothing
    CHECK(!host.recorded().empty());
    for (const ent::System::NetRecord& r : host.recorded()) CHECK(client.apply_net(r.entity, r.input.c_str(), r.param.c_str()));
    host.recorded().clear();
    CHECK(!client.alive(one));
    // A run-time spawn is recorded with its index; the client makes the same at the same index.
    const int e = host.spawn("info_target", "\"targetname\" \"made\"\n");
    bool spawned = false;
    for (const ent::System::NetRecord& r : host.recorded()) spawned |= r.entity == e && r.input == "_spawn";
    CHECK(spawned);
    std::vector<std::pair<std::string, std::string>> keys;
    host.keys_of(e, &keys);
    std::string kv;
    for (const auto& k : keys)
        if (k.first != "classname") kv += "\"" + k.first + "\" \"" + k.second + "\"\n";
    CHECK_EQ(client.spawn("info_target", kv.c_str()), e);
    CHECK_EQ(client.find("made"), e);
    // A follower's outputs go to the host, not to its own entities.
    client.fire_output(client.find("relay_a"), "OnUseStarted");
    CHECK_EQ(static_cast<int>(client.follower_outputs().size()), 1);
    // Unknown entities and inputs from the host are refused.
    CHECK(!client.apply_net(100000, "Kill", ""));
    CHECK(!client.apply_net(one, "", ""));
}

// Task 25: info_particle_system ([SDK] CParticleSystem): start_active starts with the map,
// Start starts once, Stop and DestroyImmediately end it; cpointN names give control points.
TEST(info_particle_system_starts_stops_and_names_control_points) {
    std::string t = "{\n\"classname\" \"worldspawn\"\n}\n";
    t += "{\n\"classname\" \"info_particle_system\"\n\"targetname\" \"fire\"\n\"effect_name\" \"inferno_grow\"\n"
         "\"origin\" \"10 20 30\"\n\"angles\" \"0 90 0\"\n\"start_active\" \"0\"\n\"cpoint1\" \"pt1\"\n\"cpoint3\" \"pt3\"\n}\n";
    t += "{\n\"classname\" \"info_particle_system\"\n\"targetname\" \"strobe\"\n\"effect_name\" \"emergency_light_strobe\"\n"
         "\"origin\" \"0 0 0\"\n\"start_active\" \"1\"\n}\n";
    t += "{\n\"classname\" \"info_particle_target\"\n\"targetname\" \"pt1\"\n\"origin\" \"100 0 0\"\n}\n";
    t += "{\n\"classname\" \"info_particle_target\"\n\"targetname\" \"pt3\"\n\"origin\" \"300 0 0\"\n}\n";
    LumpOnly l(t);
    ent::System s;
    CHECK(s.init(l.v, nullptr));
    tick(s, 0.1f);
    auto& c = s.particle_commands();
    CHECK_EQ(c.size(), 1u);  // the start_active strobe
    if (c.size() == 1) {
        CHECK(c[0].kind == ent::ParticleCommand::Start);
        CHECK(c[0].effect == "emergency_light_strobe");
        CHECK_EQ(c[0].cp_count, 1);
    }
    c.clear();
    s.post("fire", "Start", "", 0);
    s.post("fire", "Start", "", 0.05f);  // already active: nothing
    tick(s, 0.1f);
    CHECK_EQ(c.size(), 1u);
    if (c.size() == 1) {
        CHECK(c[0].effect == "inferno_grow");
        CHECK_EQ(c[0].cp_count, 4);  // cpoint3 is the highest named
        CHECK_NEAR(c[0].cp[0][2], 30.f, 1e-3f);
        CHECK_NEAR(c[0].cp[1][0], 100.f, 1e-3f);
        CHECK_NEAR(c[0].cp[2][0], 10.f, 1e-3f);  // the gap takes control point 0
        CHECK_NEAR(c[0].cp[3][0], 300.f, 1e-3f);
        CHECK_NEAR(c[0].angles[1], 90.f, 1e-3f);
    }
    c.clear();
    s.post("fire", "Stop", "", 0);
    s.post("strobe", "DestroyImmediately", "", 0);
    s.post("strobe", "Stop", "", 0.05f);  // no longer active: nothing
    tick(s, 0.1f);
    CHECK_EQ(c.size(), 2u);
    int stops = 0, destroys = 0;
    for (const auto& k : c) {
        stops += k.kind == ent::ParticleCommand::Stop;
        destroys += k.kind == ent::ParticleCommand::Destroy;
    }
    CHECK_EQ(stops, 1);
    CHECK_EQ(destroys, 1);
    CHECK_EQ(s.stats().inputs_ignored, 0u);
}

// Task 26: ambient_generic ([SDK] CAmbientGeneric): a looped sound plays from the start unless
// "start silent"; PlaySound / StopSound / Volume / FadeOut; SourceEntityName places it; the
// worldspawn's musicpostfix is readable.
TEST(ambient_generic_plays_stops_and_places_its_sound) {
    std::string t = "{\n\"classname\" \"worldspawn\"\n\"musicpostfix\" \"Mall\"\n}\n";
    t += "{\n\"classname\" \"ambient_generic\"\n\"targetname\" \"loop\"\n\"message\" \"c1m1.Fireloop02\"\n"
         "\"origin\" \"1 2 3\"\n\"health\" \"10\"\n\"radius\" \"1250\"\n\"spawnflags\" \"0\"\n}\n";
    t += "{\n\"classname\" \"ambient_generic\"\n\"targetname\" \"ding\"\n\"message\" \"ambient/tones/elev1.wav\"\n"
         "\"origin\" \"0 0 0\"\n\"health\" \"5\"\n\"radius\" \"0\"\n\"pitch\" \"-90\"\n\"spawnflags\" \"49\"\n"
         "\"SourceEntityName\" \"spk\"\n}\n";
    t += "{\n\"classname\" \"info_target\"\n\"targetname\" \"spk\"\n\"origin\" \"500 0 0\"\n}\n";
    LumpOnly l(t);
    ent::System s;
    CHECK(s.init(l.v, nullptr));
    CHECK(s.value(0, "musicpostfix") == "Mall");
    tick(s, 0.1f);
    auto& c = s.sound_commands();
    CHECK_EQ(c.size(), 1u);  // the loop; "ding" starts silent
    if (c.size() == 1) {
        CHECK(c[0].kind == ent::SoundCommand::Play);
        CHECK(c[0].name == "c1m1.Fireloop02");
        CHECK(!c[0].everywhere);
        CHECK_NEAR(c[0].volume, 1.f, 1e-3f);
        CHECK_NEAR(c[0].soundlevel, 40.f + 20.f * std::log10(1250.f / 36.f), 1e-2f);
    }
    c.clear();
    s.post("ding", "PlaySound", "", 0);
    s.post("loop", "Volume", "5", 0);
    tick(s, 0.1f);
    CHECK_EQ(c.size(), 2u);
    for (const auto& k : c) {
        if (k.kind == ent::SoundCommand::Play) {
            CHECK(k.everywhere);
            CHECK_NEAR(k.pos[0], 500.f, 1e-3f);  // from the source entity
            CHECK_NEAR(k.volume, 0.5f, 1e-3f);
            CHECK_NEAR(k.pitch, 100.f, 1e-3f);  // out of range
        } else {
            CHECK(k.kind == ent::SoundCommand::Volume);
            CHECK_NEAR(k.volume, 0.5f, 1e-3f);
        }
    }
    c.clear();
    s.post("loop", "FadeOut", "2", 0);
    s.post("loop", "StopSound", "", 0.05f);  // already stopped: nothing
    tick(s, 0.1f);
    CHECK_EQ(c.size(), 1u);
    if (c.size() == 1) {
        CHECK(c[0].kind == ent::SoundCommand::Stop);
        CHECK_NEAR(c[0].fade, 2.f, 1e-3f);
    }
    CHECK_EQ(s.stats().inputs_ignored, 0u);
}

TEST(templates_spawn_on_force_spawn_and_relay_refire_waits) {
    std::string t = "{\n\"classname\" \"worldspawn\"\n}\n";
    t += "{\n\"classname\" \"point_template\"\n\"targetname\" \"tpl\"\n\"Template01\" \"spawned_later\"\n\"spawnflags\" \"2\"\n}\n";
    t += "{\n\"classname\" \"info_target\"\n\"targetname\" \"spawned_later\"\n}\n";
    t += "{\n\"classname\" \"logic_relay\"\n\"targetname\" \"r\"\n" + out("OnTrigger", "c", "Add", "1", 0) + out("OnTrigger", "c", "Add", "0", 2.0f) + "}\n";
    t += "{\n\"classname\" \"math_counter\"\n\"targetname\" \"c\"\n" + out("OutValue", "k", "InValue", "", 0) + "}\n";
    t += "{\n\"classname\" \"logic_case\"\n\"targetname\" \"k\"\n\"Case01\" \"1\"\n\"Case02\" \"2\"\n" + out("OnCase02", "two", "Kill", "", 0) + "}\n";
    t += "{\n\"classname\" \"info_target\"\n\"targetname\" \"two\"\n}\n";
    LumpOnly l(t);
    ent::System s;
    CHECK(s.init(l.v, nullptr));
    CHECK_EQ(s.find("spawned_later"), -1);  // waits for the template
    s.post("tpl", "ForceSpawn", "", 0);
    tick(s, 0.1f);
    CHECK(s.find("spawned_later") >= 0);
    // Without "allow fast retrigger" a relay ignores Trigger until its last output (2 s) is due.
    s.post("r", "Trigger", "", 0);
    s.post("r", "Trigger", "", 0.5f);
    tick(s, 1.0f);
    const int two = s.find("two");
    CHECK(two >= 0 && s.alive(two));  // counter is 1, not 2
    s.post("r", "Trigger", "", 1.5f);  // at 2.6 s: allowed again
    tick(s, 2.0f);
    CHECK(!s.alive(two));
}

// v0.51.3 [Data] c6m1's bride: info_gamemode OnCoop -> info_zombie_spawn SpawnZombie (population
// witch_bride); a button's StartleZombie; the spawner's own OnStartled output.
TEST(info_gamemode_spawns_the_zombie_and_startle_reaches_it) {
    std::string t = "{\n\"classname\" \"worldspawn\"\n}\n";
    t += "{\n\"classname\" \"info_gamemode\"\n" + out("OnCoop", "bridewitch", "SpawnZombie", "", 0) +
         out("OnVersus", "versus_only", "Kill", "", 0) + "}\n";
    t += "{\n\"classname\" \"info_zombie_spawn\"\n\"targetname\" \"bridewitch\"\n\"population\" \"witch_bride\"\n"
         "\"origin\" \"-1341 -371 657\"\n" + out("Onstartled", "after", "Kill", "", 0) + "}\n";
    for (const char* n : {"versus_only", "after"}) t += std::string("{\n\"classname\" \"info_target\"\n\"targetname\" \"") + n + "\"\n}\n";
    LumpOnly l(t);
    ent::System s;
    CHECK(s.init(l.v, nullptr));
    tick(s, 0.1f);
    std::vector<ent::DirectorCommand>& c = s.director_commands();
    CHECK(c.size() == 1 && c[0].kind == ent::DirectorCommand::SpawnZombie && c[0].param == "witch_bride");
    const int sp = c.empty() ? -1 : c[0].value;
    CHECK(sp == s.find("bridewitch") && s.find("versus_only") >= 0);
    c.clear();
    s.post("bridewitch", "StartleZombie", "", 0);
    tick(s, 0.1f);
    CHECK(c.size() == 1 && c[0].kind == ent::DirectorCommand::StartleZombie && c[0].value == sp);
    s.fire_output(sp, "OnStartled");  // what main does once the crowd reports her startled
    tick(s, 0.1f);
    CHECK(s.find("after") < 0);
}

TEST(info_director_and_trigger_finale_talk_to_the_director) {
    std::string t = "{\n\"classname\" \"worldspawn\"\n}\n";
    t += "{\n\"classname\" \"info_director\"\n\"targetname\" \"director\"\n" + out("OnGameplayStart", "started", "Kill", "", 0) +
         out("OnPanicEventFinished", "after_panic", "Kill", "", 0) + "}\n";
    t += "{\n\"classname\" \"logic_relay\"\n\"targetname\" \"relay\"\n" + out("OnTrigger", "director", "BeginScript", "c2m3_coaster_onslaught", 0) +
         out("OnTrigger", "director", "PanicEvent", "", 0.5f) + out("OnTrigger", "director", "RunScriptCode", "Foo()", 0) + "}\n";
    t += "{\n\"classname\" \"trigger_finale\"\n\"targetname\" \"radio\"\n\"type\" \"2\"\n" + out("FinaleStart", "on_start", "Kill", "", 0) +
         out("FinaleEscapeStarted", "on_escape", "Kill", "", 0) + "}\n";
    for (const char* n : {"started", "after_panic", "on_start", "on_escape"})
        t += std::string("{\n\"classname\" \"info_target\"\n\"targetname\" \"") + n + "\"\n}\n";
    LumpOnly l(t);
    ent::System s;
    CHECK(s.init(l.v, nullptr));
    tick(s, 0.1f);
    CHECK(s.find("started") < 0);  // OnGameplayStart fires with the map
    s.post("relay", "Trigger", "", 0);
    tick(s, 1.f);
    std::vector<ent::DirectorCommand>& c = s.director_commands();
    CHECK_EQ(c.size(), size_t(3));
    CHECK(c[0].kind == ent::DirectorCommand::BeginScript && c[0].param == "c2m3_coaster_onslaught");
    CHECK(c[1].kind == ent::DirectorCommand::RunScript && c[1].param == "Foo()");
    CHECK(c[2].kind == ent::DirectorCommand::Panic);
    c.clear();
    // The director reports back.
    s.fire_director("OnPanicEventFinished");
    tick(s, 0.1f);
    CHECK(s.find("after_panic") < 0);
    s.fire_finale("FinaleEscapeStarted");  // no finale started yet: nothing
    tick(s, 0.1f);
    CHECK(s.find("on_escape") >= 0);
    s.post("radio", "ForceFinaleStart", "", 0);
    tick(s, 0.1f);
    CHECK(s.find("on_start") < 0);
    CHECK_EQ(c.size(), size_t(1));
    CHECK(c[0].kind == ent::DirectorCommand::FinaleStart && c[0].value == 2);
    s.fire_finale("FinaleEscapeStarted");
    tick(s, 0.1f);
    CHECK(s.find("on_escape") < 0);
}

TEST(add_output_fire_user_and_classname_targets) {
    std::string t = "{\n\"classname\" \"worldspawn\"\n}\n";
    t += "{\n\"classname\" \"logic_relay\"\n\"targetname\" \"r\"\n}\n";
    t += "{\n\"classname\" \"info_target\"\n\"targetname\" \"victim\"\n}\n";
    t += "{\n\"classname\" \"info_landmark\"\n}\n";
    LumpOnly l(t);
    ent::System s;
    CHECK(s.init(l.v, nullptr));
    s.post("r", "AddOutput", "OnUser1 victim:Kill::0.25:-1", 0);
    s.post("r", "FireUser1", "", 0.1f);
    tick(s, 0.2f);
    CHECK(s.find("victim") >= 0);
    tick(s, 0.3f);
    CHECK_EQ(s.find("victim"), -1);
    // A target that names no entity is tried as a classname (the landmark has no name).
    const uint32_t before = s.stats().no_target;
    s.post("info_landmark", "Kill", "", 0);
    tick(s, 0.1f);
    CHECK_EQ(s.stats().no_target, before);
}

// v0.62.8 [SDK] logicentities.cpp: c1m3's route is picked by a logic_compare.
TEST(compare_branch_listener_and_remap) {
    std::string t = "{\n\"classname\" \"worldspawn\"\n}\n";
    t += "{\n\"classname\" \"logic_compare\"\n\"targetname\" \"cmp\"\n\"InitialValue\" \"6\"\n\"CompareValue\" \"6\"\n" +
         out("OnLessThan", "less", "Kill", "", 0) + out("OnGreaterThan", "more", "Kill", "", 0) + out("OnEqualTo", "same", "Kill", "", 0) + "}\n";
    for (const char* n : {"less", "more", "same", "alltrue", "mixed", "wastrue", "remapped"})
        t += std::string("{\n\"classname\" \"info_target\"\n\"targetname\" \"") + n + "\"\n}\n";
    t += "{\n\"classname\" \"logic_branch\"\n\"targetname\" \"b1\"\n\"InitialValue\" \"0\"\n" + out("OnTrue", "wastrue", "Kill", "", 0) + "}\n";
    t += "{\n\"classname\" \"logic_branch\"\n\"targetname\" \"b2\"\n\"InitialValue\" \"0\"\n}\n";
    t += "{\n\"classname\" \"logic_branch_listener\"\n\"Branch01\" \"b1\"\n\"Branch02\" \"b2\"\n" + out("OnAllTrue", "alltrue", "Kill", "", 0) +
         out("OnMixed", "mixed", "Kill", "", 0) + "}\n";
    t += "{\n\"classname\" \"math_counter\"\n\"targetname\" \"count\"\n\"max\" \"0\"\n}\n";
    t += "{\n\"classname\" \"math_remap\"\n\"targetname\" \"remap\"\n\"in1\" \"0\"\n\"in2\" \"50\"\n\"out1\" \"1\"\n\"out2\" \"0\"\n\"spawnflags\" \"1\"\n" +
         out("OutValue", "cmp", "SetValueCompare", "", 0) + "}\n";
    LumpOnly l(t);
    ent::System s;
    CHECK(s.init(l.v, nullptr));
    auto gone = [&](const char* n) { return s.find(n) < 0; };
    s.post("cmp", "SetCompareValue", "9", 0);
    tick(s, 0.1f);
    CHECK(!gone("less"));  // it only compares when told to
    s.post("cmp", "Compare", "", 0);
    tick(s, 0.1f);
    CHECK(gone("less") && !gone("more") && !gone("same"));
    s.post("b1", "SetValue", "1", 0);
    tick(s, 0.1f);
    CHECK(gone("mixed") && !gone("alltrue") && !gone("wastrue"));  // no Test: no OnTrue
    s.post("b2", "ToggleTest", "", 0);
    tick(s, 0.1f);
    CHECK(gone("alltrue"));
    s.post("b1", "Test", "", 0);
    tick(s, 0.1f);
    CHECK(gone("wastrue"));
    s.post("cmp", "SetCompareValue", "0.5", 0);
    s.post("remap", "InValue", "60", 0);  // out of range: nothing
    tick(s, 0.1f);
    CHECK(!gone("same"));
    s.post("remap", "InValue", "25", 0);  // half way: 0.5
    tick(s, 0.1f);
    CHECK(gone("same") && !gone("more"));
}

// v0.62.8 a car alarm: gunfire near it chirps, a hit sets it off once, for 15 seconds.
TEST(car_alarm_chirps_then_sounds_once) {
    std::string t = "{\n\"classname\" \"worldspawn\"\n}\n";
    for (const char* n : {"chirped", "started", "ended"}) t += std::string("{\n\"classname\" \"info_target\"\n\"targetname\" \"") + n + "\"\n}\n";
    t += "{\n\"classname\" \"prop_car_alarm\"\n\"targetname\" \"car\"\n\"origin\" \"0 0 0\"\n" + out("OnCarAlarmChirpStart", "chirped", "Kill", "", 0) +
         out("OnCarAlarmStart", "started", "Kill", "", 0) + out("OnCarAlarmEnd", "ended", "Kill", "", 0) + "}\n";
    t += "{\n\"classname\" \"prop_car_glass\"\n\"targetname\" \"glass\"\n\"parentname\" \"car\"\n\"origin\" \"0 0 0\"\n}\n";
    LumpOnly l(t);
    ent::System s;
    CHECK(s.init(l.v, nullptr));
    tick(s, 0.1f);
    auto gone = [&](const char* n) { return s.find(n) < 0; };
    const float far_off[3] = {400, 0, 0}, close_by[3] = {300, 0, 0};
    s.note_gunfire(far_off);
    tick(s, 0.5f);
    CHECK(!gone("chirped"));
    s.note_gunfire(close_by);
    tick(s, 0.5f);
    CHECK(gone("chirped") && !gone("started"));
    s.damage(s.find("glass"), 5.f, ent::System::kDmgBullet);
    tick(s, 0.1f);
    CHECK(gone("started") && !gone("ended"));
    int panics = 0;
    for (const ent::DirectorCommand& c : s.director_commands()) panics += c.kind == ent::DirectorCommand::Panic;
    CHECK_EQ(panics, 1);
    tick(s, 14.f);
    CHECK(!gone("ended"));
    tick(s, 1.5f);
    CHECK(gone("ended"));
}

// v0.62.8 a real door from a map converted with its damaged models (skipped without it).
TEST(door_takes_its_damaged_models_then_breaks) {
    const std::string path = std::string(L4D2VITA_ROOT) + "/build/conv_0628/maps/c5m2_park.vmap";
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) { std::printf("  SKIP: no build/conv_0628/maps/c5m2_park.vmap\n"); return; }
    std::fseek(f, 0, SEEK_END);
    const size_t n = static_cast<size_t>(std::ftell(f));
    std::fseek(f, 0, SEEK_SET);
    std::vector<uint32_t> buf((n + 3) / 4);
    CHECK(std::fread(buf.data(), 1, n, f) == n);
    std::fclose(f);
    vmapfmt::VmapView v;
    const char* perr = nullptr;
    CHECK(vmapfmt::parse_vmap(buf.data(), n, &v, &perr));
    coll::World world;
    world.init(v);
    ent::System s;
    CHECK(s.init(v, &world));
    tick(s, 0.1f);
    int door = -1, whole = -1, stages = 0;
    for (uint32_t i = 0; i < v.header->prop_instances.count; ++i)
        if (vmapfmt::prop_stage(v.prop_instances[i].flags) && (door < 0 || door == static_cast<int>(v.prop_instances[i].entity))) {
            door = static_cast<int>(v.prop_instances[i].entity);
            ++stages;
        }
    CHECK(door >= 0);
    if (door < 0) return;
    for (uint32_t m = 0; m < v.header->brush_models.count; ++m)
        if (static_cast<int>(v.brush_models[m].entity) == door && !((v.brush_models[m].flags >> vmapfmt::BM_STAGE_SHIFT) & 0xF)) whole = static_cast<int>(m);
    CHECK(whole >= 0);
    float mn[3], mx[3];
    world.model_bounds(static_cast<uint32_t>(whole), mn, mx);
    const int thin = (mx[0] - mn[0]) < (mx[1] - mn[1]) ? 0 : 1;
    auto holes = [&]() {  // of a grid of rays through the door, those that pass
        int open = 0;
        const float zero[3] = {0, 0, 0};
        for (int i = 1; i < 16; ++i)
            for (int k = 1; k < 32; ++k) {
                float a[3], b[3];
                a[1 - thin] = b[1 - thin] = mn[1 - thin] + (mx[1 - thin] - mn[1 - thin]) * i / 16.f;
                a[2] = b[2] = mn[2] + (mx[2] - mn[2]) * k / 32.f;
                a[thin] = mn[thin] - 4.f;
                b[thin] = mx[thin] + 4.f;
                coll::Trace tr;
                world.trace(a, b, zero, zero, vmapfmt::MASK_SHOT, &tr);
                open += tr.fraction == 1.f;
            }
        return open;
    };
    int shown = 0, seen_holes = holes();
    std::printf("  door %d: %d damaged models, %d of 465 rays pass whole\n", door, stages, seen_holes);
    CHECK_EQ(s.door_stage(door), 0);
    CHECK_EQ(seen_holes, 0);
    s.apply_net(door, "_damage", "0.5");
    CHECK_EQ(s.door_stage(door), 0);
    for (int blow = 1; blow < 40 && s.alive(door); ++blow) {
        s.damage_door(whole, 60.f);  // a common's pounding
        if (!s.alive(door)) { std::printf("  broken after %d blows\n", blow); CHECK_EQ(blow, 17); break; }
        if (s.door_stage(door) != shown) {
            shown = s.door_stage(door);
            const int h = holes();
            std::printf("  blow %d: damaged model %d, %d rays pass, %u pieces\n", blow, shown, h, s.pieces_shown());
            CHECK(h >= seen_holes);
            seen_holes = h;
            int vis = 0;
            for (uint32_t i = 0; i < v.header->prop_instances.count; ++i)
                vis += static_cast<int>(v.prop_instances[i].entity) == door && s.prop_states()[i].visible &&
                       (vmapfmt::prop_stage(v.prop_instances[i].flags) || !(v.prop_instances[i].flags & vmapfmt::PROP_BREAK_PIECE));
            CHECK_EQ(vis, 1);
        }
    }
    CHECK_EQ(shown, stages);
    CHECK(seen_holes > 0);
    CHECK(!s.alive(door));
    CHECK_EQ(holes(), 465);
}

TEST(damage_filters_and_the_least_damage) {
    std::string t = "{\n\"classname\" \"worldspawn\"\n}\n";
    t += "{\n\"classname\" \"func_breakable\"\n\"targetname\" \"glass\"\n\"health\" \"5\"\n\"damagefilter\" \"nobody\"\n}\n";
    t += "{\n\"classname\" \"func_breakable\"\n\"targetname\" \"rail\"\n\"health\" \"50\"\n\"minhealthdmg\" \"20\"\n}\n";
    t += "{\n\"classname\" \"filter_activator_name\"\n\"targetname\" \"nobody\"\n\"filtername\" \"nobody\"\n\"Negated\" \"Allow entities that match criteria\"\n}\n";
    t += "{\n\"classname\" \"filter_damage_type\"\n\"targetname\" \"bullet\"\n\"damagetype\" \"2\"\n}\n";
    t += "{\n\"classname\" \"filter_melee_damage\"\n\"targetname\" \"melee\"\n}\n";
    t += "{\n\"classname\" \"filter_multi\"\n\"targetname\" \"either\"\n\"filtertype\" \"1\"\n\"Filter01\" \"bullet\"\n\"Filter02\" \"melee\"\n}\n";
    LumpOnly l(t);
    ent::System s;
    CHECK(s.init(l.v, nullptr));
    tick(s, 0.1f);
    const int glass = s.find("glass"), rail = s.find("rail");
    CHECK(!s.damage(glass, 100.f, ent::System::kDmgBullet));
    s.post("glass", "SetDamageFilter", "either", 0);
    tick(s, 0.1f);
    CHECK(!s.damage(glass, 100.f, ent::System::kDmgClub));  // a shove
    CHECK(s.damage(glass, 100.f, ent::System::kDmgMelee));
    for (int i = 0; i < 5; ++i) CHECK(!s.damage(rail, 19.f, ent::System::kDmgBullet));
    CHECK(!s.damage(rail, 36.f, ent::System::kDmgBullet));
    CHECK(s.damage(rail, 36.f, ent::System::kDmgBullet));
}

// ---- c1m1_hotel's elevator, on the converted map ----------------------------------------
namespace {
bool have_game() { return std::filesystem::exists(std::string(L4D2_GAME_DIR) + "/left4dead2/maps/c1m1_hotel.bsp"); }

struct Built {
    std::vector<uint32_t> buf;
    vmapfmt::VmapView view;
    coll::World world;
    vmapw::Stats st;
};

bool build_c1m1(const vmf::Bounds& box, Built& b) {
    // As mapconv: through the game's file system, with the map's lump files applied ([SDK]
    // maps/<name>_l_<n>.lmp; c1m1's carries the elevator's bottom-button outputs).
    gamefs::GameFS fs;
    std::string err;
    if (!fs.mount_gameinfo(L4D2_GAME_DIR, "left4dead2", &err)) return false;
    std::vector<uint8_t> raw;
    if (!fs.read("maps/c1m1_hotel.bsp", raw)) return false;
    std::vector<bsp::LumpFile> patches;
    for (int n = 0; n < 128; ++n) {
        std::vector<uint8_t> lb;
        if (!fs.read("maps/c1m1_hotel_l_" + std::to_string(n) + ".lmp", lb)) continue;
        bsp::LumpFile lf;
        if (bsp::parse_lump_file(lb, &lf, &err)) patches.push_back(std::move(lf));
    }
    bsp::Map bm = bsp::load_memory(raw, "c1m1_hotel", &patches);
    vmf::Map map = bsp::entity_map(bm);
    mesh::Mesh me;
    bspmesh::Options bo;
    bo.bbox = box;
    bspmesh::Stats bs;
    bspmesh::add_faces(bm, bo, me, bs);
    mesh::compute_uvs(me, {});
    vmapw::Input in;
    in.mesh = &me;
    in.map = &map;
    in.bsp = &bm;
    in.bbox = box;
    std::vector<uint8_t> bytes;
    if (!vmapw::build_vmap(in, {}, bytes, &b.st, nullptr)) return false;
    b.buf.assign((bytes.size() + 3) / 4, 0);
    std::memcpy(b.buf.data(), bytes.data(), bytes.size());
    const char* perr = nullptr;
    if (!vmapfmt::parse_vmap(b.buf.data(), bytes.size(), &b.view, &perr)) {
        std::printf("  parse: %s\n", perr);
        return false;
    }
    b.world.init(b.view);
    return true;
}

// The game's lessons and captions as copied by tools/convert_test_maps.sh (gamefile).
bool load_instructor(instr::Instructor& ins) {
    auto slurp = [](const std::string& p, std::vector<uint8_t>& out) {
        FILE* f = std::fopen(p.c_str(), "rb");
        if (!f) return false;
        std::fseek(f, 0, SEEK_END);
        out.resize(static_cast<size_t>(std::ftell(f)));
        std::fseek(f, 0, SEEK_SET);
        const bool ok = std::fread(out.data(), 1, out.size(), f) == out.size();
        std::fclose(f);
        return ok;
    };
    std::vector<uint8_t> les, cap;
    const std::string root = std::string(L4D2VITA_ROOT) + "/assets/converted/";
    if (!slurp(root + "scripts/instructor_lessons.txt", les) || !slurp(root + "resource/left4dead2_english.txt", cap)) return false;
    return ins.load(reinterpret_cast<const char*>(les.data()), les.size(), cap.data(), cap.size());
}

bool has_hint(const instr::Instructor& ins, const char* text) {
    for (const instr::Hint& h : ins.hints())
        if (h.caption.find(text) != std::string::npos) return true;
    return false;
}

int model_of(const ent::System& s, const vmapfmt::VmapView& v, const char* name) {
    const int e = s.find(name);
    for (uint32_t m = 0; m < v.header->brush_models.count; ++m)
        if (static_cast<int>(v.brush_models[m].entity) == e) return static_cast<int>(m);
    return -1;
}
}  // namespace

TEST(c1m1_elevator_runs_its_script_and_carries_the_player_down) {
    if (!have_game()) { std::printf("  SKIP: no game install\n"); return; }
    vmf::Bounds box;
    box.lo = {1800, 5400, 1000};
    box.hi = {2600, 6200, 3100};
    Built b;
    CHECK(build_c1m1(box, b));
    std::printf("  %zu brush models (%zu chunks, %zu brushes, %zu triggers), lump %zu bytes\n", b.st.brush_models, b.st.model_chunks,
                b.st.model_brushes, b.st.triggers, b.st.entity_bytes);
    ent::System s;
    s.log = [](const char* line) { std::printf("  %s\n", line); };
    CHECK(s.init(b.view, &b.world));
    s.trace_io = std::getenv("ENT_TRACE") != nullptr;
    instr::Instructor ins;
    const bool have_ins = load_instructor(ins);
    if (have_ins) ins.start(s);
    else std::printf("  (no converted instructor files: hints not checked)\n");
    bool saw_pry = false, saw_fight = false;
    const int car = s.find("elevator_1"), button = s.find("elevator_button");
    CHECK(car >= 0 && button >= 0);
    CHECK_EQ(s.find("elevator_door_button1"), -1);  // in a template until the top button is pressed
    CHECK(s.locked(button));
    const int car_m = model_of(s, b.view, "elevator_1"), button_m = model_of(s, b.view, "elevator_button");
    CHECK(car_m >= 0 && button_m >= 0);
    float cmn[3], cmx[3], bmn[3], bmx[3];
    b.world.model_bounds(static_cast<uint32_t>(car_m), cmn, cmx);
    b.world.model_bounds(static_cast<uint32_t>(button_m), bmn, bmx);
    std::printf("  car (%.0f %.0f %.0f)-(%.0f %.0f %.0f), button (%.0f %.0f %.0f)-(%.0f %.0f %.0f)\n", cmn[0], cmn[1], cmn[2], cmx[0], cmx[1],
                cmx[2], bmn[0], bmn[1], bmn[2], bmx[0], bmx[1], bmx[2]);

    // The player stands in the car.
    move::Params mp;
    mp.mask = vmapfmt::MASK_PLAYERSOLID & ~vmapfmt::CONTENTS_PLAYERCLIP;
    move::State ms;
    const float feet[3] = {(cmn[0] + cmx[0]) * 0.5f, (cmn[1] + cmx[1]) * 0.5f, cmx[2] + 2.f};
    move::spawn(ms, feet, b.world, mp);
    std::printf("  spawned at (%.0f %.0f %.0f), on ground %d (model %d), stuck %d\n", ms.pos[0], ms.pos[1], ms.pos[2], ms.on_ground,
                ms.ground_model, ms.stuck);
    CHECK(ms.on_ground);
    CHECK_EQ(ms.ground_model, car_m);

    float t = 0;
    const float dt = 1.f / 60.f;
    bool pressed = false;
    float z_min = ms.pos[2];
    auto step = [&](bool use) {
        ent::PlayerView pv;
        pv.present = true;
        std::memcpy(pv.feet, ms.pos, sizeof pv.feet);
        std::memcpy(pv.mins, mp.hull_mins, sizeof pv.mins);
        std::memcpy(pv.maxs, mp.hull_maxs, sizeof pv.maxs);
        pv.eye[0] = ms.pos[0];
        pv.eye[1] = ms.pos[1];
        pv.eye[2] = ms.pos[2] + mp.eye_height;
        // Look at the button's centre.
        float d[3], len = 0;
        for (int a = 0; a < 3; ++a) {
            float mn[3], mx[3];
            b.world.model_bounds(static_cast<uint32_t>(button_m), mn, mx);
            d[a] = (mn[a] + mx[a]) * 0.5f - pv.eye[a];
        }
        len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        for (int a = 0; a < 3; ++a) pv.fwd[a] = d[a] / len;
        pv.use = use;
        pv.ground_model = ms.on_ground ? ms.ground_model : -1;
        ent::Effects fx;
        s.update(dt, pv, &fx);
        if (have_ins) {
            for (const ent::GameEvent& ev : s.events()) ins.event(ev, s);
            instr::View iv;
            iv.present = true;
            std::memcpy(iv.eye, pv.eye, sizeof iv.eye);
            std::memcpy(iv.fwd, pv.fwd, sizeof iv.fwd);
            std::memcpy(iv.feet, pv.feet, sizeof iv.feet);
            iv.use_target = fx.use_target;
            ins.update(dt, iv, s);
            saw_pry = saw_pry || has_hint(ins, "Pry open the doors");
            saw_fight = saw_fight || has_hint(ins, "Be ready to fight");
        }
        s.events().clear();
        for (int a = 0; a < 3; ++a) ms.pos[a] += fx.carry[a];
        move::Input mi;
        move::update(ms, mi, dt, b.world, mp);
        t += dt;
        if (ms.pos[2] < z_min) z_min = ms.pos[2];
        return fx.used;
    };
    for (int i = 0; i < 60 * 6; ++i) step(false);  // the top doors open at 5 s
    CHECK(!s.locked(button));                      // the "entire team" is in the car
    const int panel = s.find("elevator_panel");
    CHECK(panel >= 0 && s.glowing(panel));         // its trigger's OnStartTouch: StartGlowing
    const int door = s.find("elevator_1_door1");
    std::printf("  t %.1f: top door offset %.1f %.1f %.1f\n", t, s.offset(door)[0], s.offset(door)[1], s.offset(door)[2]);
    // Step up to the panel (inside the car, about 50 units from the button) and use it.
    const float near[3] = {bmn[0] - 25.f, bmx[1] + 35.f, ms.pos[2]};
    move::spawn(ms, near, b.world, mp);
    const int used = step(true);
    pressed = used == button;
    std::printf("  use -> entity %d (button %d)\n", used, button);
    CHECK(pressed);
    CHECK(!s.alive(button));  // the button kills itself
    CHECK(!s.glowing(panel));
    for (int i = 0; i < 60 * 3; ++i) step(false);
    CHECK(s.find("elevator_door_button1") >= 0);  // spawned by the template
    const float car_z0 = s.offset(car)[2];
    for (int i = 0; i < 60 * 40; ++i) step(false);
    const float car_z = s.offset(car)[2];
    std::printf("  t %.1f: car offset z %.1f (was %.1f), player feet z %.1f (lowest %.1f), on ground %d model %d\n", t, car_z, car_z0, ms.pos[2],
                z_min, ms.on_ground, ms.ground_model);
    // stop1's marker is at z 1184 and the car floor started at 2464: down 1280.
    CHECK(std::fabs(car_z - (1184.f - 2464.f)) < 1.f);
    CHECK(std::fabs(ms.pos[2] - 1184.f) < 4.f);
    CHECK(ms.on_ground);
    // OnReachedBottom -> relay: unlocks the bottom button after 4 s and presses it after 60 s,
    // which opens the bottom doors to 0.9 and disables elevator_clip. At 4 s the doors glow and
    // the instructor explains them ("Pry open the doors...", alternating with "Be ready to
    // fight the horde").
    for (int i = 0; i < 60 * 10; ++i) step(false);
    const int shadow = s.find("elevator_1_doors_shadow");
    CHECK(shadow >= 0 && s.glowing(shadow));
    if (have_ins) {
        std::printf("  instructor: %zu lessons, %zu captions; pry hint %d, fight hint %d\n", ins.lesson_count(), ins.caption_count(),
                    int(saw_pry), int(saw_fight));
        CHECK(saw_pry);
        CHECK(saw_fight);
    }
    for (int i = 0; i < 60 * 60; ++i) step(false);
    CHECK(!s.glowing(shadow));
    if (have_ins) CHECK(!has_hint(ins, "Pry open the doors"));  // its target was killed
    CHECK_EQ(s.find("elevator_door_button1"), -1);  // pressed: it kills itself
    // The bottom doors (*37, *38, not parented) open to 0.9 of 54 units.
    float bottom_open = 0;
    for (uint32_t m = 0; m < b.view.header->brush_models.count; ++m)
        if (b.view.brush_models[m].bsp_model == 37) bottom_open = std::fabs(s.model_states()[m].xf.m[3]);
    std::printf("  t %.1f: bottom door moved %.1f; %u inputs delivered, %u not acted on, %u without target\n", t, bottom_open,
                s.stats().events_fired, s.stats().inputs_ignored, s.stats().no_target);
    CHECK(std::fabs(bottom_open - 0.9f * 54.f) < 0.5f);
    // And the player walks out of the doorway (the car's -y side) into the lobby.
    const float centre[3] = {(cmn[0] + cmx[0]) * 0.5f, (cmn[1] + cmx[1]) * 0.5f, ms.pos[2] + 1.f};
    move::spawn(ms, centre, b.world, mp);
    for (int i = 0; i < 60; ++i) {  // one second (the test region ends at y 5400)
        move::Input mi;
        mi.forward = 1;
        mi.yaw_deg = -90;
        move::update(ms, mi, 1.f / 60.f, b.world, mp);
    }
    std::printf("  walked out to (%.0f %.0f %.0f)\n", ms.pos[0], ms.pos[1], ms.pos[2]);
    CHECK(ms.pos[1] < cmn[1] - 40.f);
    CHECK(std::fabs(ms.pos[2] - 1184.f) < 20.f);  // on the lobby floor
    s.log_ignored();
}

// Task 24b: a real c1m1 prop_door_rotating, from the converted whole map (skipped without it).
// Looking at it shows the game's "Open/close door" hint; use turns it away from the player
// and its collision hull turns with it; use again closes it ([SDK] spawnflags 8192).
TEST(c1m1_door_turns_on_use_with_its_hull_and_hint) {
    const std::string path = std::string(L4D2VITA_ROOT) + "/assets/converted/maps/c1m1_hotel.vmap";
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) { std::printf("  SKIP: no converted c1m1_hotel.vmap\n"); return; }
    std::fseek(f, 0, SEEK_END);
    const size_t n = static_cast<size_t>(std::ftell(f));
    std::fseek(f, 0, SEEK_SET);
    std::vector<uint32_t> buf((n + 3) / 4);
    CHECK(std::fread(buf.data(), 1, n, f) == n);
    std::fclose(f);
    vmapfmt::VmapView v;
    const char* perr = nullptr;
    CHECK(vmapfmt::parse_vmap(buf.data(), n, &v, &perr));
    coll::World world;
    world.init(v);
    ent::System s;
    s.log = [](const char* line) { std::printf("  %s\n", line); };
    CHECK(s.init(v, &world));
    instr::Instructor ins;
    const bool have_ins = load_instructor(ins);
    if (have_ins) ins.start(s);
    ins.log = [](const char* line) { std::printf("  %s\n", line); };
    ins.verbose = std::getenv("INSTR_VERBOSE") != nullptr;
    // A closed, unlocked door with a hull, standing on a floor.
    int door = -1, door_m = -1, doors = 0, with_hull = 0;
    for (uint32_t m = 0; m < v.header->brush_models.count; ++m) {
        const int e = static_cast<int>(v.brush_models[m].entity);
        if (!s.is_class(e, "prop_door_rotating") || ((v.brush_models[m].flags >> vmapfmt::BM_STAGE_SHIFT) & 0xF)) continue;
        ++with_hull;
        if (door < 0 && !s.locked(e) && s.door_angle(e) == 0) { door = e; door_m = static_cast<int>(m); }
    }
    for (uint32_t e = 0; e < s.count(); ++e) doors += s.is_class(static_cast<int>(e), "prop_door_rotating");
    std::printf("  %d prop_door_rotating, %d with a hull model; testing entity %d (model %d)\n", doors, with_hull, door, door_m);
    CHECK(door >= 0);
    if (door < 0) return;
    float mn[3], mx[3];
    world.model_bounds(static_cast<uint32_t>(door_m), mn, mx);
    const float c[3] = {(mn[0] + mx[0]) * 0.5f, (mn[1] + mx[1]) * 0.5f, (mn[2] + mx[2]) * 0.5f};
    const int thin = (mx[0] - mn[0]) < (mx[1] - mn[1]) ? 0 : 1;  // the door's normal axis
    std::printf("  door bounds (%.0f %.0f %.0f)-(%.0f %.0f %.0f)\n", mn[0], mn[1], mn[2], mx[0], mx[1], mx[2]);
    // Stand 50 units in front of it, eyes level with its middle, looking at it.
    ent::PlayerView pv;
    pv.present = true;
    for (int a = 0; a < 3; ++a) pv.eye[a] = c[a];
    pv.eye[thin] += 50.f;
    for (int a = 0; a < 3; ++a) pv.feet[a] = pv.eye[a];
    pv.feet[2] = mn[2];
    pv.fwd[0] = pv.fwd[1] = pv.fwd[2] = 0;
    pv.fwd[thin] = -1.f;
    // A trace through the doorway at waist height, before and after.
    auto blocked = [&]() {
        const float zero[3] = {0, 0, 0};
        float a[3] = {c[0], c[1], mn[2] + 40.f}, b[3] = {c[0], c[1], mn[2] + 40.f};
        a[thin] += 30.f;
        b[thin] -= 30.f;
        coll::Trace t;
        world.trace(a, b, zero, zero, vmapfmt::MASK_PLAYERSOLID, &t);
        return t.fraction < 1.f && t.model == door_m;
    };
    CHECK(blocked());
    const float dt = 1.f / 60.f;
    auto tick = [&](bool use) {
        pv.use = use;
        ent::Effects fx;
        s.update(dt, pv, &fx);
        if (have_ins) {
            for (const ent::GameEvent& ev : s.events()) ins.event(ev, s);
            instr::View iv;
            iv.present = true;
            std::memcpy(iv.eye, pv.eye, sizeof iv.eye);
            std::memcpy(iv.fwd, pv.fwd, sizeof iv.fwd);
            iv.use_target = fx.use_target;
            ins.update(dt, iv, s);
        }
        s.events().clear();
        return fx;
    };
    ent::Effects fx;
    for (int i = 0; i < 60; ++i) fx = tick(false);
    CHECK_EQ(fx.use_target, door);
    if (have_ins) {
        std::printf("  hints while looking: %zu%s%s\n", ins.hints().size(), ins.hints().empty() ? "" : ", first: ",
                    ins.hints().empty() ? "" : ins.hints()[0].caption.c_str());
        CHECK(has_hint(ins, "Open/close door"));
    }
    fx = tick(true);
    CHECK_EQ(fx.used, door);
    for (int i = 0; i < 60 * 2; ++i) tick(false);
    const float ang = s.door_angle(door);
    float mn2[3], mx2[3];
    world.model_bounds(static_cast<uint32_t>(door_m), mn2, mx2);
    std::printf("  opened to %.0f degrees; bounds now (%.0f %.0f %.0f)-(%.0f %.0f %.0f)\n", ang, mn2[0], mn2[1], mn2[2], mx2[0], mx2[1], mx2[2]);
    CHECK(std::fabs(std::fabs(ang) - 90.f) < 0.5f);
    CHECK(!blocked());
    // It swung away from the player: its middle is now on the far side of the doorway.
    const float mid = (mn2[thin] + mx2[thin]) * 0.5f;
    CHECK(mid < c[thin] - 10.f);
    if (have_ins) CHECK(!has_hint(ins, "Open/close door"));  // closed by player_use
    // Use closes it again (spawnflags 8192); look at where its hull is now.
    float mid3[3];
    for (int a = 0; a < 3; ++a) mid3[a] = (mn2[a] + mx2[a]) * 0.5f - pv.eye[a];
    const float l = std::sqrt(mid3[0] * mid3[0] + mid3[1] * mid3[1] + mid3[2] * mid3[2]);
    for (int a = 0; a < 3; ++a) pv.fwd[a] = mid3[a] / l;
    fx = tick(true);
    CHECK_EQ(fx.used, door);
    for (int i = 0; i < 60 * 2; ++i) tick(false);
    std::printf("  used again: angle %.0f\n", s.door_angle(door));
    CHECK(s.door_angle(door) == 0.f);
    CHECK(blocked());

    // Open it again, step into its swing (the doorway's far side) and close it: the prop door
    // is held by the player ([SDK] StartBlocked) and never closes into them; once they step
    // back out it closes.
    for (int a = 0; a < 3; ++a) pv.fwd[a] = 0;
    pv.fwd[thin] = -1.f;
    fx = tick(true);
    for (int i = 0; i < 60 * 2; ++i) tick(false);
    const float open_ang = s.door_angle(door);
    CHECK(std::fabs(std::fabs(open_ang) - 90.f) < 0.5f);
    const float stand[3] = {pv.feet[0], pv.feet[1], pv.feet[2]};
    pv.feet[thin] = c[thin] - 22.f;
    float held = open_ang;
    bool overlapped = false;
    for (int a = 0; a < 3; ++a) pv.fwd[a] = mid3[a] / l;  // look at the open door again and use it
    fx = tick(true);
    CHECK_EQ(fx.used, door);
    for (int i = 0; i < 60 * 2; ++i) {
        tick(false);
        overlapped = overlapped || world.box_in_model(static_cast<uint32_t>(door_m), pv.feet, pv.mins, pv.maxs);
        held = s.door_angle(door);
    }
    std::printf("  closed onto the player: held at %.1f degrees, overlapped %d\n", held, overlapped ? 1 : 0);
    CHECK(!overlapped);
    CHECK(std::fabs(held) > 1.f);
    for (int a = 0; a < 3; ++a) pv.feet[a] = stand[a];
    for (int i = 0; i < 60 * 2; ++i) tick(false);
    std::printf("  stepped back: angle %.1f\n", s.door_angle(door));
    CHECK(s.door_angle(door) == 0.f);
}

TEST_MAIN()

// Task 19: c1m1's hotel windows (prop_physics hotel_window_glass, [Data] prop_data base
// Glass.CSWindow2: health 1) break when shot, and the bullet's path is then clear.
TEST(c1m1_window_glass_breaks_when_shot) {
    const std::string path = std::string(L4D2VITA_ROOT) + "/assets/converted/maps/c1m1_hotel.vmap";
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) { std::printf("  SKIP: no converted c1m1_hotel.vmap\n"); return; }
    std::fseek(f, 0, SEEK_END);
    const size_t n = static_cast<size_t>(std::ftell(f));
    std::fseek(f, 0, SEEK_SET);
    std::vector<uint32_t> buf((n + 3) / 4);
    CHECK(std::fread(buf.data(), 1, n, f) == n);
    std::fclose(f);
    vmapfmt::VmapView v;
    const char* perr = nullptr;
    CHECK(vmapfmt::parse_vmap(buf.data(), n, &v, &perr));
    coll::World world;
    world.init(v);
    ent::System s;
    s.log = [](const char* line) { std::printf("  %s\n", line); };
    CHECK(s.init(v, &world));
    int with_health = 0, pick = -1;
    for (uint32_t i = 0; i < v.header->prop_instances.count; ++i) {
        const vmapfmt::PropInstance& pi = v.prop_instances[i];
        if (!vmapfmt::prop_health(pi.flags) || pi.entity == vmapfmt::kNone) continue;
        ++with_health;
        if (pick < 0 && vmapfmt::prop_health(pi.flags) == 1) pick = static_cast<int>(i);
    }
    std::printf("  %d entity props with health; testing instance %d\n", with_health, pick);
    CHECK(with_health >= 60);  // 71 hotel window panes, among others
    CHECK(pick >= 0);
    if (pick < 0) return;
    // Every pane: does a bullet reach it before the world? (from both sides, through the centre)
    {
        int reach = 0, blocked = 0;
        for (uint32_t i = 0; i < v.header->prop_instances.count; ++i) {
            const vmapfmt::PropInstance& q = v.prop_instances[i];
            if (vmapfmt::prop_health(q.flags) != 1 || q.entity == vmapfmt::kNone) continue;
            float cc[3], ee[3];
            int th = 0;
            for (int a = 0; a < 3; ++a) {
                cc[a] = (q.bounds_min[a] + q.bounds_max[a]) * 0.5f;
                ee[a] = q.bounds_max[a] - q.bounds_min[a];
                if (ee[a] < ee[th]) th = a;
            }
            for (int side = -1; side <= 1; side += 2) {
                float p0[3] = {cc[0], cc[1], cc[2]}, p1[3] = {cc[0], cc[1], cc[2]};
                p0[th] += side * 60.f;
                p1[th] -= side * 60.f;
                coll::Trace tr;
                const float z[3] = {0, 0, 0};
                world.trace(p0, p1, z, z, vmapfmt::MASK_SHOT, &tr);
                float bf = 2;
                const int be = s.trace_breakable(p0, p1, &bf);
                // The pane's own collision hull (an entity model) counts as the pane.
                const int hull_ent = tr.fraction < 1.f && tr.model >= 0 ? s.model_entity(tr.model) : -1;
                if ((be >= 0 && bf <= tr.fraction) || (hull_ent >= 0 && hull_ent == static_cast<int>(q.entity))) ++reach;
                else {
                    ++blocked;
                    if (blocked <= 4) std::printf("  pane %u side %d: world %.3f (contents 0x%x model %d) vs pane %d at %.3f\n", i, side, tr.fraction, tr.contents, tr.model, be, bf);
                }
            }
        }
        std::printf("  bullets through pane centres: %d reach the glass first, %d stopped by the world\n", reach, blocked);
    }
    const vmapfmt::PropInstance& pi = v.prop_instances[pick];
    float c[3], ext[3];
    int thin = 0;
    for (int a = 0; a < 3; ++a) {
        c[a] = (pi.bounds_min[a] + pi.bounds_max[a]) * 0.5f;
        ext[a] = pi.bounds_max[a] - pi.bounds_min[a];
        if (ext[a] < ext[thin]) thin = a;
    }
    float a0[3] = {c[0], c[1], c[2]}, b0[3] = {c[0], c[1], c[2]};
    a0[thin] -= 40.f;
    b0[thin] += 40.f;
    float frac = 2.f;
    const int e = s.trace_breakable(a0, b0, &frac);
    std::printf("  pane %.0fx%.0fx%.0f: trace hits entity %d at %.2f\n", ext[0], ext[1], ext[2], e, frac);
    CHECK(e == static_cast<int>(pi.entity));
    CHECK(frac > 0.3f && frac < 0.7f);
    CHECK(s.alive(e));
    CHECK(s.damage(e, 36.f));  // one pistol bullet
    CHECK(!s.alive(e));
    CHECK(!s.damage(e, 36.f));  // already broken
    CHECK(s.trace_breakable(a0, b0, &frac) != e);
    // Two more glass panes: one walked into, one shoved.
    int walk_pane = -1, shove_pane = -1;
    for (uint32_t i = 0; i < v.header->prop_instances.count && shove_pane < 0; ++i) {
        const vmapfmt::PropInstance& q = v.prop_instances[i];
        if (static_cast<int>(i) == pick || !(q.flags & vmapfmt::PROP_DAMAGE_GLASS) || q.entity == vmapfmt::kNone) continue;
        if (!s.alive(static_cast<int>(q.entity))) continue;
        if (walk_pane < 0) walk_pane = static_cast<int>(i);
        else if (v.prop_instances[walk_pane].entity != q.entity) shove_pane = static_cast<int>(i);
    }
    CHECK(walk_pane >= 0 && shove_pane >= 0);
    if (walk_pane < 0 || shove_pane < 0) return;
    auto centre = [&](int i, float* cc, int* th) {
        const vmapfmt::PropInstance& q = v.prop_instances[i];
        *th = 0;
        float ee[3];
        for (int a = 0; a < 3; ++a) {
            cc[a] = (q.bounds_min[a] + q.bounds_max[a]) * 0.5f;
            ee[a] = q.bounds_max[a] - q.bounds_min[a];
            if (ee[a] < ee[*th]) *th = a;
        }
    };
    {
        // The player's hull (32 x 32 x 72) pressed against the pane, walking (220 u/s) into it.
        float cc[3];
        int th;
        centre(walk_pane, cc, &th);
        const int we = static_cast<int>(v.prop_instances[walk_pane].entity);
        float mn[3], mx[3], vel[3] = {0, 0, 0};
        for (int a = 0; a < 3; ++a) mn[a] = cc[a] - 16.f, mx[a] = cc[a] + 16.f;
        mn[2] = cc[2] - 36.f, mx[2] = cc[2] + 36.f;
        mn[th] = cc[th] - 33.f, mx[th] = cc[th] + 1.f;  // reaching 1 unit past the pane's middle
        vel[th] = 5.f;  // creeping: 25 < the table's 64 minimum
        CHECK(s.impact_glass(mn, mx, vel) == 0);
        CHECK(s.alive(we));
        vel[th] = -220.f;  // moving away: no impact
        CHECK(s.impact_glass(mn, mx, vel) == 0);
        vel[th] = 220.f;
        const int n = s.impact_glass(mn, mx, vel);
        std::printf("  walked into pane %d (entity %d): %d broke\n", walk_pane, we, n);
        CHECK(n >= 1);
        CHECK(!s.alive(we));
    }
    {
        // A shove (z_gun_range 75) from 40 units in front of the pane, facing it.
        float cc[3], eye[3], fwd[3] = {0, 0, 0};
        int th;
        centre(shove_pane, cc, &th);
        const int se = static_cast<int>(v.prop_instances[shove_pane].entity);
        memcpy(eye, cc, sizeof eye);
        eye[th] -= 40.f;
        fwd[th] = 1.f;
        const float back[3] = {-fwd[0], -fwd[1], -fwd[2]};
        CHECK(s.damage_breakables_near(eye, back, 75.f, 0.7071f, 10.f, ent::System::kDmgClub) == 0);  // facing away
        CHECK(s.alive(se));
        const int n = s.damage_breakables_near(eye, fwd, 75.f, 0.7071f, 10.f, ent::System::kDmgClub);
        std::printf("  shoved pane %d (entity %d): %d broke\n", shove_pane, se, n);
        CHECK(n >= 1);
        CHECK(!s.alive(se));
    }
    // v11 glass shatter: the first pane's pieces ([Data] its .phy "break" blocks) appear where
    // it was, burst out, fall to the floor and rest there, then fade after their fadetime
    // (10 s); the frame piece (motiondisabled, fadetime 0) stays where it is.
    {
        std::vector<int> pieces, frames;
        for (uint32_t b = 0; b < v.header->prop_breaks.count; ++b) {
            const vmapfmt::PropBreak& br = v.prop_breaks[b];
            if (br.parent != static_cast<uint32_t>(pick)) continue;
            (br.flags & vmapfmt::BREAK_MOTION_DISABLED ? frames : pieces).push_back(static_cast<int>(br.piece));
            CHECK(v.prop_instances[br.piece].flags & vmapfmt::PROP_BREAK_PIECE);
            CHECK(std::string(br.break_sound) == "Glass.Break");  // [Data] surfaceprop glass "break"
        }
        std::printf("  pane %d breaks into %zu pieces and %zu fixed (%u prop breaks in the map)\n", pick, pieces.size(), frames.size(),
                    v.header->prop_breaks.count);
        CHECK(pieces.size() >= 4);
        CHECK(frames.size() == 1);
        auto world_centre = [&](int i, float out[3]) {
            const vmapfmt::PropInstance& q = v.prop_instances[i];
            float cc[3];
            for (int a = 0; a < 3; ++a) cc[a] = (q.bounds_min[a] + q.bounds_max[a]) * 0.5f;
            s.prop_states()[i].xf.apply(cc, out);
        };
        // Broken above: shown now (the first update moves them).
        ent::PlayerView pv;
        const float dt = 1.f / 60.f;
        ent::Effects fx;
        bool sound = false;
        for (const ent::SoundCommand& sc : s.sound_commands()) sound = sound || sc.name == "Glass.Break";
        CHECK(sound);
        for (int i : pieces) CHECK(s.prop_states()[i].visible);
        // The floor under the pane.
        coll::Trace fl;
        {
            const float z[3] = {0, 0, 0};
            float a[3] = {c[0], c[1], pi.bounds_min[2] + 1.f}, b[3] = {c[0], c[1], pi.bounds_min[2] - 400.f};
            world.trace(a, b, z, z, vmapfmt::MASK_SOLID, &fl);
        }
        for (int t = 0; t < 60 * 5; ++t) s.update(dt, pv, &fx);
        // Each lies on something: the world is right under it (some fall out of the window, so
        // not always onto the floor below it).
        int fell = 0, through = 0;
        float lowest = 1e9f;
        for (int i : pieces) {
            float w[3];
            world_centre(i, w);
            lowest = std::fmin(lowest, w[2]);
            fell += w[2] < c[2] - 10.f;
            coll::Trace dn;
            const float z[3] = {0, 0, 0};
            const float b[3] = {w[0], w[1], w[2] - 40.f};
            world.trace(w, b, z, z, vmapfmt::MASK_SOLID, &dn);
            through += dn.start_solid || dn.fraction >= 1.f;
            if (dn.start_solid || dn.fraction >= 1.f) std::printf("  piece %d at %.1f %.1f %.1f: down trace start_solid %d frac %.2f\n", i, w[0], w[1], w[2], dn.start_solid ? 1 : 0, dn.fraction);
        }
        std::printf("  after 5 s: %d of %zu pieces fell, %d not lying on anything (floor z %.0f; lowest piece %.1f; pane centre %.0f); %u shown\n", fell,
                    pieces.size(), through, fl.end[2], lowest, c[2], s.pieces_shown());
        CHECK(fell >= static_cast<int>(pieces.size()) / 2);
        CHECK(through == 0);
        for (int i : frames) CHECK(s.prop_states()[i].xf.identity() || std::fabs(s.prop_states()[i].xf.m[3]) < 0.01f);
        for (int t = 0; t < 60 * 5 + 30; ++t) s.update(dt, pv, &fx);  // 10.5 s: fading
        float a_mid = 1;
        for (int i : pieces) a_mid = std::fmin(a_mid, s.prop_states()[i].alpha);
        for (int t = 0; t < 60 * 2 + 30; ++t) s.update(dt, pv, &fx);  // 13 s: gone
        int left = 0;
        for (int i : pieces) left += s.prop_states()[i].visible;
        std::printf("  at 10.5 s alpha %.2f; at 13 s %d pieces shown; frame shown %d\n", a_mid, left, frames.empty() ? -1 : s.prop_states()[frames[0]].visible ? 1 : 0);
        CHECK(a_mid < 1.f && a_mid > 0.f);
        CHECK(left == 0);
        CHECK(!frames.empty() && s.prop_states()[frames[0]].visible);
    }
}

// c1m1's end saferoom: inside the info_changelevel with its checkpoint door open, the chapter
// goes on; once the door is shut, it ends and names c1m2_streets ([Data] its "map").
TEST(c1m1_saferoom_door_shut_ends_the_chapter) {
    const std::string path = std::string(L4D2VITA_ROOT) + "/assets/converted/maps/c1m1_hotel.vmap";
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) { std::printf("  SKIP: no converted c1m1_hotel.vmap\n"); return; }
    std::fseek(f, 0, SEEK_END);
    const size_t n = static_cast<size_t>(std::ftell(f));
    std::fseek(f, 0, SEEK_SET);
    std::vector<uint32_t> buf((n + 3) / 4);
    CHECK(std::fread(buf.data(), 1, n, f) == n);
    std::fclose(f);
    vmapfmt::VmapView v;
    const char* perr = nullptr;
    CHECK(vmapfmt::parse_vmap(buf.data(), n, &v, &perr));
    coll::World world;
    world.init(v);
    ent::System s;
    s.log = [](const char* line) { std::printf("  %s\n", line); };
    CHECK(s.init(v, &world));
    int cm = -1;
    for (uint32_t m = 0; m < v.header->brush_models.count; ++m)
        if (s.is_class(static_cast<int>(v.brush_models[m].entity), "info_changelevel")) cm = static_cast<int>(m);
    CHECK(cm >= 0);
    const int door = s.find("checkpoint_entrance");
    CHECK(door >= 0);
    if (cm < 0 || door < 0) return;
    float mn[3], mx[3];
    world.model_bounds(static_cast<uint32_t>(cm), mn, mx);
    ent::PlayerView pv;
    pv.present = true;
    pv.feet[0] = (mn[0] + mx[0]) * 0.5f;
    pv.feet[1] = (mn[1] + mx[1]) * 0.5f;
    pv.feet[2] = mn[2] + 1.f;
    std::printf("  changelevel model %d (%.0f %.0f %.0f)-(%.0f %.0f %.0f); door angle %.0f\n", cm, mn[0], mn[1], mn[2], mx[0], mx[1],
                mx[2], s.door_angle(door));
    auto run = [&](float secs) {
        for (int i = 0; i < static_cast<int>(secs * 60); ++i) {
            ent::Effects fx;
            s.update(1.f / 60.f, pv, &fx);
        }
    };
    // The first tick at the map's start (a changelevel holding the player then is the start
    // saferoom's), then into the end saferoom.
    {
        ent::PlayerView start = pv;
        start.feet[0] = v.header->spawn_origin[0];
        start.feet[1] = v.header->spawn_origin[1];
        start.feet[2] = v.header->spawn_origin[2] - 64.f;
        ent::Effects fx;
        s.update(1.f / 60.f, start, &fx);
    }
    run(1.f);
    CHECK(s.door_angle(door) != 0.f);  // spawnpos 2: starts open
    CHECK(s.take_level_change().empty());
    s.post("checkpoint_entrance", "Close", "", 0);
    run(4.f);
    std::printf("  after Close: door angle %.1f\n", s.door_angle(door));
    const std::string next = s.take_level_change();
    std::printf("  next map \"%s\"\n", next.c_str());
    CHECK(next == "c1m2_streets");
    CHECK(s.take_level_change().empty());  // once
}

// c1m2 has an info_changelevel in its start saferoom too, naming c1m2_streets itself ([Data]).
// Starting inside it never ends the chapter (it reloaded the map over and over); the end
// saferoom's still leads to c1m3_mall.
TEST(c1m2_start_saferoom_changelevel_does_not_fire) {
    const std::string path = std::string(L4D2VITA_ROOT) + "/assets/converted/maps/c1m2_streets.vmap";
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) { std::printf("  SKIP: no converted c1m2_streets.vmap\n"); return; }
    std::fseek(f, 0, SEEK_END);
    const size_t n = static_cast<size_t>(std::ftell(f));
    std::fseek(f, 0, SEEK_SET);
    std::vector<uint32_t> buf((n + 3) / 4);
    CHECK(std::fread(buf.data(), 1, n, f) == n);
    std::fclose(f);
    vmapfmt::VmapView v;
    const char* perr = nullptr;
    CHECK(vmapfmt::parse_vmap(buf.data(), n, &v, &perr));
    coll::World world;
    world.init(v);
    ent::System s;
    CHECK(s.init(v, &world));
    s.log = [](const char* line) { if (std::strstr(line, "changelevel")) std::printf("  %s\n", line); };
    ent::PlayerView pv;
    pv.present = true;
    pv.feet[0] = v.header->spawn_origin[0];
    pv.feet[1] = v.header->spawn_origin[1];
    pv.feet[2] = v.header->spawn_origin[2] - 64.f;
    auto run = [&](float secs) {
        for (int i = 0; i < static_cast<int>(secs * 60); ++i) {
            ent::Effects fx;
            s.update(1.f / 60.f, pv, &fx);
        }
    };
    // Shut every checkpoint door, as a survivor closing the start saferoom would.
    for (uint32_t e = 0; e < s.count(); ++e) {
        if (!s.is_class(static_cast<int>(e), "prop_door_rotating_checkpoint")) continue;
        char tn[128];
        s.targetname(static_cast<int>(e), tn, sizeof tn);
        if (tn[0]) s.post(tn, "Close", "", 0);
    }
    run(4.f);
    const std::string first = s.take_level_change();
    std::printf("  from the start: \"%s\"\n", first.c_str());
    CHECK(first.empty());
    // The end saferoom.
    int end_m = -1;
    for (uint32_t m = 0; m < v.header->brush_models.count; ++m) {
        const int e = static_cast<int>(v.brush_models[m].entity);
        if (s.is_class(e, "info_changelevel") && s.value(e, "map") == "c1m3_mall") end_m = static_cast<int>(m);
    }
    CHECK(end_m >= 0);
    if (end_m < 0) return;
    float mn[3], mx[3];
    world.model_bounds(static_cast<uint32_t>(end_m), mn, mx);
    pv.feet[0] = (mn[0] + mx[0]) * 0.5f;
    pv.feet[1] = (mn[1] + mx[1]) * 0.5f;
    pv.feet[2] = mn[2] + 1.f;
    for (uint32_t e = 0; e < s.count(); ++e) {
        if (!s.is_class(static_cast<int>(e), "prop_door_rotating_checkpoint")) continue;
        char tn[128];
        s.targetname(static_cast<int>(e), tn, sizeof tn);
        if (tn[0]) s.post(tn, "Close", "", 0);
    }
    run(4.f);
    const std::string next = s.take_level_change();
    std::printf("  from the end saferoom: \"%s\"\n", next.c_str());
    CHECK(next == "c1m3_mall");
}

// v0.43 (hardware report): after the store doors open, a survivor walks into the store; and
// the gun shop's intercom opens the gun shop door.
TEST(c1m2_store_doorway_is_open_and_intercom_opens_the_gunshop) {
    const std::string path = std::string(L4D2VITA_ROOT) + "/assets/converted/maps/c1m2_streets.vmap";
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) { std::printf("  SKIP: no converted c1m2_streets.vmap\n"); return; }
    std::fseek(f, 0, SEEK_END);
    const size_t n = static_cast<size_t>(std::ftell(f));
    std::fseek(f, 0, SEEK_SET);
    std::vector<uint32_t> buf((n + 3) / 4);
    CHECK(std::fread(buf.data(), 1, n, f) == n);
    std::fclose(f);
    vmapfmt::VmapView v;
    const char* perr = nullptr;
    CHECK(vmapfmt::parse_vmap(buf.data(), n, &v, &perr));
    coll::World world;
    world.init(v);
    ent::System s;
    s.log = [](const char* line) { std::printf("  %s\n", line); };
    CHECK(s.init(v, &world));
    s.trace_io = std::getenv("ENT_TRACE") != nullptr;
    ent::PlayerView pv;
    auto run = [&](float secs) {
        for (int i = 0; i < static_cast<int>(secs * 60); ++i) {
            ent::Effects fx;
            s.update(1.f / 60.f, pv, &fx);
        }
    };
    run(0.5f);
    auto blocker = [&](const float a[3], const float b[3], uint32_t mask) {
        const float mn[3] = {-16, -16, 0}, mx[3] = {16, 16, 71};
        coll::Trace tr;
        world.trace(a, b, mn, mx, mask, &tr);
        char cls[64] = "world";
        int ent_i = -1;
        if (tr.model >= 0) {
            ent_i = static_cast<int>(v.brush_models[tr.model].entity);
            s.classname(ent_i, cls, sizeof cls);
        }
        char tn[64] = "";
        if (ent_i >= 0) s.targetname(ent_i, tn, sizeof tn);
        if (tr.brush >= 0) {
            const vmapfmt::CollisionBrush& cb = v.coll_brushes[tr.brush];
            std::printf("    brush %d of %u: (%.0f %.0f %.0f)-(%.0f %.0f %.0f) planes %u\n", tr.brush, v.header->coll_brushes.count, cb.bounds_min[0],
                        cb.bounds_min[1], cb.bounds_min[2], cb.bounds_max[0], cb.bounds_max[1], cb.bounds_max[2], cb.plane_count);
        }
        std::printf("    hull (%.0f %.0f %.0f)->(%.0f %.0f %.0f): fraction %.2f start_solid %d contents 0x%x model %d %s '%s' at (%.0f %.0f %.0f)\n", a[0],
                    a[1], a[2], b[0], b[1], b[2], tr.fraction, tr.start_solid, tr.contents, tr.model, cls, tn, tr.end[0], tr.end[1], tr.end[2]);
        return tr.fraction;
    };
    // The store doors at x -6648, y -2550..-2442; outside is +x.
    const float out_p[3] = {-6560, -2496, 394}, in_p[3] = {-6760, -2496, 394};
    std::printf("  closed:\n");
    blocker(out_p, in_p, vmapfmt::MASK_PLAYERSOLID);
    s.post("store_doors", "Open", "", 0);
    run(3.f);
    std::printf("  store doors open (%.0f, %.0f degrees):\n", s.door_angle(s.find("store_doors")), 0.f);
    const float fr = blocker(out_p, in_p, vmapfmt::MASK_PLAYERSOLID);
    blocker(out_p, in_p, vmapfmt::MASK_PLAYERSOLID & ~vmapfmt::CONTENTS_PLAYERCLIP);
    CHECK(fr > 0.99f);
    // The intercom.
    const int door = s.find("gunshop_door_01");
    CHECK(door >= 0);
    CHECK(s.locked(door));
    s.post("gunshop_door_button", "Press", "", 0);
    run(47.f);  // [Data] the lump patch's fallback: relay_gunshop_door after 45 s
    std::printf("  gunshop door: locked %d angle %.1f\n", s.locked(door), s.door_angle(door));
    CHECK(!s.locked(door));
    CHECK(std::fabs(s.door_angle(door)) > 45.f);
}
