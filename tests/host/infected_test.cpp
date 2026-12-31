// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include <stdlib.h>
// Task 14c: animation runtime (anim::Animator) on real infected data, and the viewer's
// infected behaviour (game/infected) on synthetic collision worlds. Real-data cases are
// skipped without the install.
#include <algorithm>
#include <atomic>
#include <thread>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "nav_maker.h"
#include "uncommon.h"
#include "animator.h"
#include "chr_writer.h"
#include "collision.h"
#include "infected.h"
#include "nav_maker.h"
#include "infected_voice.h"
#include "tuning.h"
#include "mdl.h"
#include "mesh.h"
#include "nav.h"
#include "navmesh.h"
#include "studio.h"
#include "test.h"
#include "phy.h"
#include "ragdoll.h"
#include "read_ahead.h"
#include "vchr_reader.h"
#include "vmap_reader.h"
#include "vmap_writer.h"
#include "vmf.h"

#include "thread_slot.h"

namespace {

bool have_game() { return std::filesystem::exists(std::string(L4D2_GAME_DIR) + "/left4dead2/pak01_dir.vpk"); }

gamefs::GameFS& gfs() {
    static gamefs::GameFS f;
    static bool mounted = [] {
        std::string err;
        return f.mount_gameinfo(L4D2_GAME_DIR, "left4dead2", &err);
    }();
    (void)mounted;
    return f;
}

// A model and its animation library through the runtime formats.
struct Character {
    std::vector<uint8_t> vb, ab;
    vchrfmt::VchrView body;
    vchrfmt::VanmView lib;
    anim::Rig rig;
    bool ok = false;
    std::vector<uint8_t> used;  // v1.0.1 the animations that were ever shown
};
std::map<std::string, Character>& characters() {
    static std::map<std::string, Character> all;
    return all;
}

Character& load_character(const char* model, const char* library) {
    Character& c = characters()[model];
    if (c.ok || !c.vb.empty()) return c;
    mdl::Model m;
    studio::Library L;
    std::string err;
    studio::Library meta;
    if (!mdl::load(gfs(), model, &m, &err) || !studio::load(gfs(), library, &L, &err) || !studio::load(gfs(), model, &meta, &err, false))
        return c;
    chrw::CharacterInput in;
    in.name = "body";
    in.model = &m;
    in.hitboxes = meta.hitboxes;
    in.materials = {{"a", "ta", 0, ""}};
    in.mesh_material.assign(m.meshes.size(), 0);
    // The ragdoll as chrconv takes it: the model's .phy, else the library's.
    for (const char* pp : {model, library}) {
        phy::Collision pc;
        if (!phy::load(gfs(), pp, &pc, &err)) continue;
        chrw::PhyInput pin;
        pin.text = pc.text;
        pin.solid_points.resize(static_cast<size_t>(pc.solid_count));
        for (const phy::Hull& hl : pc.hulls)
            for (const phy::Vec3& q : hl.points) pin.solid_points[static_cast<size_t>(hl.solid)].push_back({q.x, q.y, q.z});
        if (!chrw::build_ragdoll(pin, m, in.ragdoll, &err)) std::printf("    ragdoll from %s: %s\n", pp, err.c_str());
        break;
    }
    if (!chrw::build_vchr(in, c.vb, &err) || !chrw::build_vanm(L, c.ab, &err)) return c;
    const char* perr = nullptr;
    if (!vchrfmt::parse_vchr(c.vb.data(), c.vb.size(), &c.body, &perr) || !vchrfmt::parse_vanm(c.ab.data(), c.ab.size(), &c.lib, &perr))
        return c;
    c.used.assign(c.lib.header->anims.count, 0);
    c.lib.used = c.used.data();
    const vchrfmt::VanmView* libs[1] = {&c.lib};
    c.ok = c.rig.init(c.body, libs, 1);
    return c;
}

// v1.0.1 notes what it plays now (what_they_showed_was_asked_for_beforehand).
void shown(const infected::Agent& a) {
    for (const anim::SeqRef s : {a.anim.current(), a.anim.gesture()}) {
        if (!a.rig || !s.valid() || !a.rig->lib[s.lib]->used) continue;
        const vchrfmt::VanmView& v = *a.rig->lib[s.lib];
        const vchrfmt::VanmSequence& q = v.sequences[s.seq];
        for (uint32_t k = 0; k < q.group[0] * q.group[1]; ++k) v.used[v.grid(q)[k]] = 1;
    }
}

// v0.66.6 a common goes by the survivors (Context::team): the tests' player is the only one of them.
void tick(infected::Agent* a, float dt, const infected::Context& c, const infected::Tuning& t) {
    static const infected::Agent* whose = nullptr;
    static float ran = 0;
    shown(*a);
    if (a->cls != special::Class::None || !c.player || c.team_n) return infected::update(a, dt, c, t);
    infected::Context with = c;
    infected::Context::Body b;
    memcpy(b.feet, c.player, sizeof b.feet);
    if (c.player_vel) memcpy(b.vel, c.player_vel, sizeof b.vel);
    if (c.player_look) memcpy(b.look, c.player_look, sizeof b.look);
    b.eye = c.player_eye_height;
    b.alive = true;
    b.up = !c.player_down;
    b.held = c.player_pinned;
    b.flashlight = c.player_flashlight;
    b.fired_ago = c.player_fired_ago;
    const bool runs = b.vel[0] * b.vel[0] + b.vel[1] * b.vel[1] > 101.f * 101.f;
    if (whose != a) whose = a, ran = 0;
    b.ran_for = ran = runs ? ran + dt : 0.f;
    if (runs || b.fired_ago < 0.1f) a->mind.heard |= 1;
    with.team = &b;
    with.team_n = 1;
    infected::update(a, dt, with, t);
    a->hits_on_player = static_cast<uint8_t>(a->hits_on_player + a->mind.hits[0]);
    a->mind.hits[0] = 0;
    if (getenv("MIND")) {  // DEBUG
        static float clock = 0, next = 0;
        if ((clock += dt) >= next) {
            next = clock + 0.25f;
            const cmind::Mind& m = a->mind;
            printf("  %6.2f at %6.0f %6.0f %5.0f yaw %4.0f %-9s %-34s arousal %d sees %d way %d route %d goal %d speed %3.0f ground %d still %.1f | %6.0f %6.0f %5.0f\n", clock, a->pos[0], a->pos[1], a->pos[2], a->yaw_deg,
                   cmind::act_name(cmind::doing(m)), a->activity, m.arousal, m.sees, m.has_way, m.walker.route.size(), m.walker.goal, m.legs.ground_speed, m.legs.on_ground, m.still_since, c.player[0], c.player[1], c.player[2]);
        }
    }
}

Character& commons() { return load_character("models/infected/common_male_tshirt_cargos.mdl", "models/infected/anim_common.mdl"); }
Character& hunter() { return load_character("models/infected/hunter.mdl", "models/infected/anim_hunter.mdl"); }

float pose_diff(const anim::Pose& a, const anim::Pose& b, uint32_t nb) {  // largest bone rotation difference, degrees
    float most = 0;
    for (uint32_t i = 0; i < nb; ++i) {
        const float* p = a.rot + i * 4;
        const float* q = b.rot + i * 4;
        const float d = std::fabs(p[0] * q[0] + p[1] * q[1] + p[2] * q[2] + p[3] * q[3]);
        most = std::max(most, 2.f * std::acos(std::min(1.f, d)) * 57.29578f);
    }
    return most;
}

float pose_delta(const anim::Pose& a, const anim::Pose& b, uint32_t nb) {  // largest component difference
    float most = 0;
    for (uint32_t i = 0; i < nb; ++i) {
        const float* p = a.rot + i * 4;
        const float* q = b.rot + i * 4;
        const float sg = p[0] * q[0] + p[1] * q[1] + p[2] * q[2] + p[3] * q[3] < 0 ? -1.f : 1.f;
        for (int k = 0; k < 4; ++k) most = std::max(most, std::fabs(p[k] - sg * q[k]));
        for (int k = 0; k < 3; ++k) most = std::max(most, std::fabs(a.pos[i * 3 + k] - b.pos[i * 3 + k]));
    }
    return most;
}

struct Counter : anim::EventSink {
    std::map<std::string, int> n;
    int total = 0;
    void on_event(const char* name, int32_t id, const char*) override {
        ++total;
        ++n[*name ? std::string(name) : std::to_string(id)];
    }
};

// ---- synthetic worlds (same path as movement_test: VMF text -> .vmap -> coll::World) ----

std::string box(int id, double x0, double y0, double z0, double x1, double y1, double z1) {
    std::ostringstream o;
    auto side = [&](int sid, double ax, double ay, double az, double bx, double by, double bz, double cx, double cy, double cz) {
        o << "side { \"id\" \"" << sid << "\" \"plane\" \"(" << ax << " " << ay << " " << az << ") (" << bx << " " << by << " " << bz
          << ") (" << cx << " " << cy << " " << cz << ")\" \"material\" \"dev/dev_measuregeneric01\""
          << " \"uaxis\" \"[1 0 0 0] 0.25\" \"vaxis\" \"[0 -1 0 0] 0.25\" }\n";
    };
    o << "solid { \"id\" \"" << id << "\"\n";
    side(id * 10 + 1, x0, y1, z1, x1, y1, z1, x1, y0, z1);
    side(id * 10 + 2, x0, y0, z0, x1, y0, z0, x1, y1, z0);
    side(id * 10 + 3, x0, y1, z1, x0, y0, z1, x0, y0, z0);
    side(id * 10 + 4, x1, y1, z0, x1, y0, z0, x1, y0, z1);
    side(id * 10 + 5, x1, y1, z1, x0, y1, z1, x0, y1, z0);
    side(id * 10 + 6, x1, y0, z0, x0, y0, z0, x0, y0, z1);
    o << "}\n";
    return o.str();
}

struct TestWorld {
    std::vector<uint32_t> buf;
    vmapfmt::VmapView view;
    coll::World world;
};

bool build_world(const std::string& vmf_text, TestWorld& tw) {
    kv::Document doc = kv::parse(vmf_text);
    vmf::Map map = vmf::load(doc);
    mesh::BuildStats bs;
    mesh::Mesh me = mesh::build(map, {}, bs);
    mesh::compute_uvs(me, {});
    vmapw::Input in;
    in.mesh = &me;
    in.map = &map;
    std::vector<uint8_t> bytes;
    vmapw::Stats st;
    if (!vmapw::build_vmap(in, {}, bytes, &st, nullptr)) return false;
    tw.buf.assign((bytes.size() + 3) / 4, 0);
    std::memcpy(tw.buf.data(), bytes.data(), bytes.size());
    const char* err = nullptr;
    if (!vmapfmt::parse_vmap(tw.buf.data(), bytes.size(), &tw.view, &err)) return false;
    tw.world.init(tw.view);
    return true;
}

// A 1024x1024 floor (top z = 0) inside four 256-tall walls, a raised 64-unit block (a drop
// from its top) at x 200..400, y -400..-200.
TestWorld& pen() {
    static TestWorld tw;
    static bool built = [] {
        std::string s = "world { \"id\" \"1\" \"classname\" \"worldspawn\"\n";
        s += box(2, -512, -512, -64, 512, 512, 0);
        s += box(3, -544, -512, 0, -512, 512, 256);
        s += box(4, 512, -512, 0, 544, 512, 256);
        s += box(5, -512, -544, 0, 512, -512, 256);
        s += box(6, -512, 512, 0, 512, 544, 256);
        s += box(7, 200, -400, 0, 400, -200, 64);
        s += "}\n";
        return build_world(s, tw);
    }();
    (void)built;
    return tw;
}

}  // namespace

TEST(weighted_selection_follows_activity_weights) {
    if (!have_game()) return;
    Character& c = commons();
    CHECK(c.ok);
    if (!c.ok) return;
    CHECK_EQ(anim::count_activity(c.rig, "ACT_TERROR_IDLE_NEUTRAL"), 16);
    CHECK_EQ(anim::count_activity(c.rig, "ACT_NOT_THERE"), 0);
    uint32_t rng = 12345;
    CHECK(!anim::select_weighted(c.rig, "ACT_NOT_THERE", &rng).valid());
    // Every idle gets picked; nothing outside the activity.
    std::map<int, int> seen;
    for (int i = 0; i < 4000; ++i) {
        const anim::SeqRef s = anim::select_weighted(c.rig, "ACT_TERROR_IDLE_NEUTRAL", &rng);
        CHECK(s.valid() && std::strcmp(c.lib.str(c.lib.sequences[s.seq].activity), "ACT_TERROR_IDLE_NEUTRAL") == 0);
        ++seen[s.seq];
    }
    CHECK_EQ(int(seen.size()), 16);
    // IDLE_ALERT: seven sequences of weight 1 and violent_alert01_Common_a of weight 2 -> 2/9.
    int violent = 0;
    const int n = 9000;
    for (int i = 0; i < n; ++i) {
        const anim::SeqRef s = anim::select_weighted(c.rig, "ACT_TERROR_IDLE_ALERT", &rng);
        if (std::strcmp(c.lib.str(c.lib.sequences[s.seq].label), "violent_alert01_Common_a") == 0) ++violent;
    }
    const double share = double(violent) / n;
    std::printf("    violent_alert01_Common_a picked %.3f of the time (expected 0.222)\n", share);
    CHECK(std::fabs(share - 2.0 / 9.0) < 0.02);
}

TEST(ground_speed_comes_from_the_movement_data) {
    if (!have_game()) return;
    Character& c = commons();
    Character& h = hunter();
    CHECK(c.ok && h.ok);
    if (!c.ok || !h.ok) return;
    float params[anim::kMaxPoseParams];
    anim::default_params(c.lib, params);
    anim::set_param(c.lib, params, "move_x", 1.f);
    const float walk = anim::ground_speed(c.rig, anim::find_sequence(c.rig, "Walk_Neutral_01"), params);
    const float idle = anim::ground_speed(c.rig, anim::find_sequence(c.rig, "Idle_Neutral_01"), params);
    const float run = anim::ground_speed(c.rig, anim::find_sequence(c.rig, "Run_01"), params);
    float hp[anim::kMaxPoseParams];
    anim::default_params(h.lib, hp);
    anim::set_param(h.lib, hp, "move_x", 1.f);
    const float hwalk = anim::ground_speed(h.rig, anim::find_sequence(h.rig, "Walk_Upper_Knife"), hp);
    std::printf("    ground speed: common walk %.1f, idle %.1f, run %.1f; hunter walk %.1f units/s\n", walk, idle, run, hwalk);
    CHECK(walk > 5.f && walk < 40.f);  // the shuffle
    CHECK(idle < 1.f);
    CHECK(run > 150.f && run < 300.f);
    CHECK(hwalk > 40.f && hwalk < 150.f);
}

TEST(non_looping_sequences_finish_after_their_duration) {
    if (!have_game()) return;
    Character& c = commons();
    if (!c.ok) return;
    anim::Animator a;
    a.reset(&c.rig);
    const anim::SeqRef s = anim::find_sequence(c.rig, "Idle_Neutral_01");
    CHECK(s.valid());
    a.play(s);
    CHECK(!a.looping());
    const vchrfmt::VanmAnim& an = c.lib.anims[c.lib.grid(c.lib.sequences[s.seq])[0]];
    const float duration = float(an.frames - 1) / an.fps;
    const float dt = 1.f / 60.f;
    float t = 0;
    while (!a.finished() && t < 60.f) {
        a.advance(dt, nullptr);
        t += dt;
    }
    std::printf("    Idle_Neutral_01: %u frames at %.0f fps = %.3f s; finished after %.3f s\n", an.frames, an.fps, duration, t);
    CHECK(std::fabs(t - duration) <= dt + 1e-4f);
}

TEST(cross_fade_starts_from_the_old_pose_and_ends_on_the_new) {
    if (!have_game()) return;
    Character& c = commons();
    if (!c.ok) return;
    const uint32_t nb = c.body.header->bones.count;
    const anim::SeqRef from = anim::find_sequence(c.rig, "Idle_Alert_01a"), to = anim::find_sequence(c.rig, "Sitting01");
    CHECK(from.valid() && to.valid());
    anim::Animator a, ref;
    a.reset(&c.rig);
    ref.reset(&c.rig);
    a.play(from);
    a.advance(0.5f, nullptr);
    static anim::Pose before, after, pure;
    a.pose(&before);
    a.play(to);
    a.pose(&after);
    const float jump = pose_delta(before, after, nb);
    std::printf("    pose change at the switch: %.2g (no pop)\n", jump);
    CHECK(jump < 1e-5f);
    // Midway the pose is between the two; after the fade it is exactly the new sequence.
    const float fade = c.lib.sequences[to.seq].fade_in;
    CHECK(fade > 0.f);
    ref.play(to);
    a.advance(fade * 0.5f, nullptr);
    ref.advance(fade * 0.5f, nullptr);
    a.pose(&after);
    ref.pose(&pure);
    CHECK(pose_diff(after, pure, nb) > 1.f);
    a.advance(fade * 0.5f + 0.01f, nullptr);
    ref.advance(fade * 0.5f + 0.01f, nullptr);
    a.pose(&after);
    ref.pose(&pure);
    CHECK(a.fade() >= 1.f);
    CHECK(pose_delta(after, pure, nb) < 1e-5f);
}

// v1.1.0 What a moving prop was drawn with may be used again while it "poses as" it did: never when a bone would be elsewhere.
TEST(a_prop_that_stands_still_keeps_its_pose) {
    if (!have_game()) return;
    const char* bridge = "models/c5m3_bridge_overpass_debris/bridgedebris_set_a.mdl";
    Character* all[2] = {&load_character(bridge, bridge), &commons()};
    int kept[2] = {0, 0}, steps[2] = {0, 0};
    for (int k = 0; k < 2; ++k) {
        Character& c = *all[k];
        CHECK(c.ok);
        if (!c.ok) return;
        const uint32_t nb = c.body.header->bones.count, n = c.lib.header->sequences.count;
        const std::vector<uint8_t> used = c.used;  // a later test looks at what the infected themselves showed
        for (uint32_t s = 0; s < n; s += k ? 23 : 1) {
            anim::Animator a;
            a.reset(&c.rig);
            a.play({0, static_cast<int16_t>(s)});
            for (int t = 0; t < 30; ++t) {
                const anim::Animator was = a;
                static anim::Pose before, after;
                a.pose(&before);
                a.advance(0.031f, nullptr);
                if (t == 20) a.play({0, static_cast<int16_t>((s + 1) % n)});  // and into another one
                a.pose(&after);
                ++steps[k];
                if (!a.poses_as(was)) continue;
                ++kept[k];
                CHECK(pose_delta(before, after, nb) < 1e-5f);
            }
        }
        std::copy(used.begin(), used.end(), c.used.begin());
    }
    std::printf("    the bridge's pieces keep their pose in %d of %d steps, the commons in %d of %d\n", kept[0], steps[0], kept[1], steps[1]);
    CHECK(kept[0] > steps[0] / 4 && kept[0] < steps[0]);
}

TEST(events_fire_once_per_pass) {
    if (!have_game()) return;
    Character& c = commons();
    if (!c.ok) return;
    // A looping sequence with events: every event fires once per loop.
    anim::SeqRef loop;
    uint32_t loop_events = 0;
    for (uint32_t s = 0; s < c.lib.header->sequences.count && !loop.valid(); ++s) {
        const vchrfmt::VanmSequence& q = c.lib.sequences[s];
        if ((q.flags & vchrfmt::VANMS_LOOPING) && q.event_count >= 2 && c.lib.anims[c.lib.grid(q)[0]].frames > 10) {
            loop.lib = 0;
            loop.seq = int16_t(s);
            loop_events = q.event_count;
        }
    }
    CHECK(loop.valid());
    if (!loop.valid()) return;
    anim::Animator a;
    a.reset(&c.rig);
    a.set_param("move_x", 1.f);
    a.play(loop);
    Counter n;
    const float rate = anim::cycle_rate(c.lib, loop.seq, a.params(0));
    const int loops = 7;
    const float dt = 1.f / 60.f;
    const int steps = int(std::ceil(loops / rate / dt));
    for (int i = 0; i < steps; ++i) a.advance(dt, &n);
    const float passes = steps * dt * rate;  // >= loops, less than loops + one frame
    std::printf("    %s: %u events per loop, %d fired in %.3f loops\n", c.lib.str(c.lib.sequences[loop.seq].label), loop_events, n.total, passes);
    CHECK(n.total >= int(loop_events) * loops && n.total <= int(loop_events) * (loops + 1));
    // A one-shot fires each of its events exactly once, even when held at the end.
    anim::SeqRef once;
    for (uint32_t s = 0; s < c.lib.header->sequences.count && !once.valid(); ++s) {
        const vchrfmt::VanmSequence& q = c.lib.sequences[s];
        if (!(q.flags & vchrfmt::VANMS_LOOPING) && q.event_count >= 1 && std::strncmp(c.lib.str(q.activity), "ACT_TERROR_WALK_NEUTRAL", 23) == 0) {
            once.lib = 0;
            once.seq = int16_t(s);
        }
    }
    CHECK(once.valid());
    if (!once.valid()) return;
    Counter m;
    a.play(once);
    for (int i = 0; i < 60 * 30; ++i) a.advance(dt, &m);
    CHECK(a.finished());
    CHECK_EQ(uint32_t(m.total), c.lib.sequences[once.seq].event_count);
    std::printf("    %s: %d events, %s\n", c.lib.str(c.lib.sequences[once.seq].label), m.total, m.n.begin()->first.c_str());
}

TEST(spawn_spots_are_on_the_floor_with_room) {
    TestWorld& w = pen();
    infected::Tuning t;
    const float feet[3] = {0, 0, 0};
    float p[3];
    CHECK(infected::find_spot(w.world, feet, 90.f, 300.f, t, p));
    CHECK(std::fabs(p[0]) < 0.5f && std::fabs(p[1] - 300.f) < 0.5f && std::fabs(p[2]) < 0.1f);
    // Toward the wall 512 away, asked for 900: stops short of it, still inside.
    CHECK(infected::find_spot(w.world, feet, 0.f, 900.f, t, p));
    CHECK(p[0] < 512.f - t.hull_radius && p[0] > 400.f);
    // Toward the raised block (64 tall, above knee height): stops on the floor in front of it.
    const float before_block[3] = {300, 0, 0};
    CHECK(infected::find_spot(w.world, before_block, -90.f, 300.f, t, p));
    CHECK(std::fabs(p[2]) < 0.1f && p[1] > -200.f + t.hull_radius && p[1] < -100.f);
    // Too close to fit: no spot.
    const float at_block[3] = {300, -150, 0};
    CHECK(!infected::find_spot(w.world, at_block, -90.f, 300.f, t, p));
}

// A pen split by a wall at x -16..16 with a gap at y 300..512, and its navigation mesh: west
// half, the gap, east half (built through nav::build_vnav, as the converter does).
struct SplitPen {
    TestWorld tw;
    std::vector<uint8_t> vnav;  // 4-byte aligned copy below
    std::vector<uint32_t> buf;
    vnavfmt::VnavView view;
    navm::NavMesh nav;
    bool ok = false;
};

SplitPen& split_pen() {
    static SplitPen p;
    static bool built = [] {
        std::string s = "world { \"id\" \"1\" \"classname\" \"worldspawn\"\n";
        s += box(2, -512, -512, -64, 512, 512, 0);
        s += box(3, -544, -512, 0, -512, 512, 256);
        s += box(4, 512, -512, 0, 544, 512, 256);
        s += box(5, -512, -544, 0, 512, -512, 256);
        s += box(6, -512, 512, 0, 512, 544, 256);
        s += box(7, -16, -512, 0, 16, 300, 256);  // the wall
        s += "}\n";
        if (!build_world(s, p.tw)) return false;
        nav::Mesh m;
        m.version = 16;
        m.sub_version = 14;
        auto area = [&](uint32_t id, float x0, float y0, float x1, float y1) {
            nav::Area a;
            a.id = id;
            a.x0 = x0, a.y0 = y0, a.x1 = x1, a.y1 = y1;
            m.areas.push_back(a);
        };
        area(10, -512, -512, -16, 512);  // west
        area(11, -16, 300, 16, 512);     // gap
        area(12, 16, -512, 512, 512);    // east
        m.areas[0].conn[vnavfmt::NAV_EAST] = {11};
        m.areas[1].conn[vnavfmt::NAV_WEST] = {10};
        m.areas[1].conn[vnavfmt::NAV_EAST] = {12};
        m.areas[2].conn[vnavfmt::NAV_WEST] = {11};
        std::string err;
        if (!nav::build_vnav(m, std::nullopt, 0, p.vnav, nullptr, &err)) return false;
        p.buf.assign((p.vnav.size() + 3) / 4, 0);
        std::memcpy(p.buf.data(), p.vnav.data(), p.vnav.size());
        const char* perr = nullptr;
        if (!vnavfmt::parse_vnav(p.buf.data(), p.vnav.size(), &p.view, &perr)) return false;
        p.nav.init(p.view);
        return true;
    }();
    p.ok = built;
    return p;
}

TEST(every_installed_nav_parses) {
    if (!have_game()) return;
    int files = 0, areas = 0;
    for (const char* sub : {"/left4dead2/maps", "/update/maps"}) {
        const std::string dir = std::string(L4D2_GAME_DIR) + sub;
        if (!std::filesystem::is_directory(dir)) continue;
        for (const auto& e : std::filesystem::directory_iterator(dir)) {
            if (e.path().extension() != ".nav") continue;
            nav::Mesh m;
            std::string err;
            const bool ok = nav::load(e.path().string(), &m, &err);
            if (!ok) std::printf("    %s: %s\n", e.path().string().c_str(), err.c_str());
            CHECK(ok);
            ++files;
            areas += int(m.areas.size());
        }
    }
    std::printf("    %d .nav files, %d areas\n", files, areas);
    CHECK(files >= 33);
}

TEST(region_nav_crops_and_finds_paths) {
    if (!have_game()) return;
    // c1m1_hotel cropped to the c1m1_rooftop region of tools/convert_test_maps.sh.
    std::string path;
    for (const char* sub : {"/update/maps/c1m1_hotel.nav", "/left4dead2/maps/c1m1_hotel.nav"})
        if (path.empty() && std::filesystem::exists(std::string(L4D2_GAME_DIR) + sub)) path = std::string(L4D2_GAME_DIR) + sub;
    nav::Mesh m;
    std::string err;
    CHECK(nav::load(path, &m, &err));
    vmf::Bounds box;
    box.lo = {0, 5000, 2780};
    box.hi = {1300, 6400, 3050};
    std::vector<uint8_t> bytes;
    nav::VnavStats st;
    CHECK(nav::build_vnav(m, box, 64.f, bytes, &st, &err));
    std::vector<uint32_t> buf((bytes.size() + 3) / 4);
    std::memcpy(buf.data(), bytes.data(), bytes.size());
    vnavfmt::VnavView v;
    const char* perr = nullptr;
    CHECK(vnavfmt::parse_vnav(buf.data(), bytes.size(), &v, &perr));
    if (!v.header) return;
    navm::NavMesh nm;
    nm.init(v);
    // Each area's centre finds that area (or one overlapping it at the same height).
    for (uint32_t i = 0; i < v.area_count(); ++i) {
        const vnavfmt::VnavArea& a = v.areas[i];
        const float c[3] = {0.5f * (a.x0 + a.x1), 0.5f * (a.y0 + a.y1), nm.height(int(i), 0.5f * (a.x0 + a.x1), 0.5f * (a.y0 + a.y1))};
        const int f = nm.find_area(c);
        CHECK(f >= 0);
        if (f >= 0) CHECK(std::fabs(nm.height(f, c[0], c[1]) - c[2]) < 32.f);
    }
    // Paths between all pairs of areas reachable from area 0 end at the goal, every waypoint on
    // a kept area.
    int found = 0, pairs = 0;
    for (uint32_t i = 0; i < v.area_count(); i += 3)
        for (uint32_t j = 1; j < v.area_count(); j += 5) {
            const vnavfmt::VnavArea& a = v.areas[i];
            const vnavfmt::VnavArea& b = v.areas[j];
            const float from[3] = {0.5f * (a.x0 + a.x1), 0.5f * (a.y0 + a.y1), nm.height(int(i), 0.5f * (a.x0 + a.x1), 0.5f * (a.y0 + a.y1))};
            const float to[3] = {0.5f * (b.x0 + b.x1), 0.5f * (b.y0 + b.y1), nm.height(int(j), 0.5f * (b.x0 + b.x1), 0.5f * (b.y0 + b.y1))};
            navm::Path p;
            ++pairs;
            if (!nm.find_path(from, to, 18.f, 13.f, &p)) continue;
            ++found;
            CHECK(p.count >= 1);
            CHECK(p.pts[p.count - 1][0] == to[0] && p.pts[p.count - 1][1] == to[1]);
            for (int k = 0; k < p.count; ++k) CHECK(nm.find_area(p.pts[k], 32.f) >= 0);
        }
    std::printf("    c1m1_rooftop: %zu of %zu areas, %zu connections; %d of %d sampled pairs connected\n", st.areas_kept, st.areas_in,
                st.connections_kept, found, pairs);
    CHECK(st.areas_kept > 20 && found > pairs / 2);
}

TEST(path_goes_through_the_gap) {
    SplitPen& p = split_pen();
    CHECK(p.ok);
    if (!p.ok) return;
    const float from[3] = {-300, -300, 0}, to[3] = {300, -300, 0};
    navm::Path path;
    CHECK(p.nav.find_path(from, to, 18.f, 13.f, &path));
    CHECK_EQ(path.count, 3);  // two portals and the goal
    // The portals are on the gap's edges (x = -16 and x = 16), inside y 300..512 less the hull.
    CHECK(std::fabs(path.pts[0][0] + 16.f) < 1e-3f && path.pts[0][1] >= 313.f && path.pts[0][1] <= 499.f);
    CHECK(std::fabs(path.pts[1][0] - 16.f) < 1e-3f && path.pts[1][1] >= 313.f && path.pts[1][1] <= 499.f);
}

// v0.49 (phase 10): four threads searching paths and tracing at once, each in its own slot
// (game/thread_slot.h), get exactly the single-threaded answers.
thread_local int t_slot = 0;
int test_slot() { return t_slot; }

TEST(paths_and_traces_from_four_threads_match_one) {
    SplitPen& p = split_pen();
    CHECK(p.ok);
    if (!p.ok) return;
    const float from[3] = {-300, -300, 0}, to[3] = {300, -300, 0};
    navm::Path ref;
    CHECK(p.nav.find_path(from, to, 18.f, 13.f, &ref));
    const float a[3] = {-300, 0, 32}, b[3] = {300, 0, 32}, zero[3] = {0, 0, 0};
    coll::Trace rt;
    p.tw.world.trace(a, b, zero, zero, vmapfmt::MASK_SOLID, &rt);
    par::set_slot_fn(test_slot);
    std::atomic<int> bad{0};
    std::vector<std::thread> th;
    for (int k = 0; k < par::kWays; ++k)
        th.emplace_back([&, k] {
            t_slot = k;
            for (int r = 0; r < 3000; ++r) {
                navm::Path q;
                if (!p.nav.find_path(from, to, 18.f, 13.f, &q) || q.count != ref.count ||
                    memcmp(q.pts, ref.pts, sizeof(float) * 3 * static_cast<size_t>(q.count)) != 0)
                    ++bad;
                coll::Trace t;
                p.tw.world.trace(a, b, zero, zero, vmapfmt::MASK_SOLID, &t);
                if (t.fraction != rt.fraction) ++bad;
            }
        });
    for (std::thread& t : th) t.join();
    par::set_slot_fn(nullptr);
    CHECK_EQ(bad.load(), 0);
    CHECK(rt.fraction < 1.f);  // the wall is in the way
}

TEST(infected_notice_react_chase_around_the_wall_and_attack) {
    if (!have_game()) return;
    SplitPen& p = split_pen();
    if (!p.ok) return;
    infected::Tuning t;
    t.ambient_chance = 0;
    for (Character* c : {&commons()}) {
        if (!c->ok) continue;
        infected::Agent a;
        const float start[3] = {-300, -300, 0};
        CHECK(infected::spawn(&a, &c->rig, start, 0.f, 5, t));
        CHECK(a.state == infected::State::Idle);
        // Player across the wall, 120 units away in a straight line: noticed by proximity.
        const float player[3] = {-180, -300, 0};
        infected::Context ctx;
        ctx.world = &p.tw.world;
        ctx.nav = &p.nav;
        ctx.player = player;
        const float runs[3] = {0, 220, 0};  // [Bin] one who stands still is not noticed beyond 100 units
        ctx.player_vel = runs;
        const float dt = 1.f / 30.f;
        bool reacted = false, chased = false, attacked = false;
        float t_attack = -1;
        // Then the player moves to the far side of the wall.
        const float far_side[3] = {300, -300, 0};
        for (int i = 0; i < 30 * 30 && !attacked; ++i) {
            if (chased && ctx.player != far_side) ctx.player = far_side, ctx.player_vel = nullptr;
            tick(&a, dt, ctx, t);
            reacted = reacted || a.state == infected::State::React;
            chased = chased || a.state == infected::State::Chase;
            if (a.state == infected::State::Attack && i > 15) {  // at the player's far-side position
                attacked = true;
                t_attack = i * dt;
            }
            CHECK(a.pos[2] > -0.1f && a.pos[2] < 0.1f);
            // Never inside the wall.
            CHECK(!(a.pos[0] > -16.f - t.hull_radius + 0.5f && a.pos[0] < 16.f + t.hull_radius - 0.5f && a.pos[1] < 300.f));
        }
        std::printf("    %s: reacted %d (%s), chased %d, attack after %.1f s at (%.0f %.0f), facing %.0f\n",
                    c == &hunter() ? "hunter" : "common", reacted, c == &hunter() ? "no reaction clips" : "NEUTRAL_TO_ALERT", chased,
                    t_attack, a.pos[0], a.pos[1], a.yaw_deg);
        CHECK(c == &hunter() || reacted);
        CHECK(chased && attacked);
        CHECK(a.pos[0] > 16.f);  // went round to the east side
        // Attacking keeps facing the player.
        for (int i = 0; i < 30; ++i) tick(&a, dt, ctx, t);
        CHECK(a.state == infected::State::Attack);
        CHECK(std::fabs(std::remainder(std::atan2(far_side[1] - a.pos[1], far_side[0] - a.pos[0]) * 57.29578f - a.yaw_deg, 360.f)) < 10.f);
    }
}

// v0.66.6 a common that is `want` when it has come into being (that is drawn by lot).
bool spawn_as(infected::Agent* a, Character& c, const float at[3], float yaw, const infected::Tuning& t, bool (*want)(infected::State)) {
    for (uint32_t seed = 1; seed < 400; ++seed) {
        *a = infected::Agent();
        if (!infected::spawn(a, &c.rig, at, yaw, seed, t)) return false;
        infected::Context ctx;
        ctx.world = &pen().world;
        infected::update(a, 1.f / 30.f, ctx, t);
        if (want(a->state)) return true;
    }
    return false;
}

TEST(walking_is_not_heard_running_is_and_a_far_alert_calms_down) {
    if (!have_game()) return;
    SplitPen& p = split_pen();
    if (!p.ok || !commons().ok) return;
    infected::Tuning t;
    t.ambient_chance = 0;
    const float dt = 1.f / 30.f;
    const float start[3] = {-300, -300, 0};
    infected::Context ctx;
    ctx.world = &p.tw.world;
    ctx.nav = &p.nav;
    // 250 units to the north, outside the field of view (facing east), in the open.
    const float beside[3] = {-300, -50, 0};
    ctx.player = beside;
    const float walk[3] = {100, 0, 0}, run[3] = {220, 0, 0};
    {
        infected::Agent a;
        CHECK(infected::spawn(&a, &commons().rig, start, 0.f, 5, t));
        ctx.player_vel = walk;
        bool noticed = false;
        for (int i = 0; i < 60; ++i) {
            tick(&a, dt, ctx, t);
            noticed = noticed || !(a.state == infected::State::Idle || a.state == infected::State::Wander || a.state == infected::State::Shamble);
            if (a.state == infected::State::Wander) break;  // walked off: facing changes
        }
        CHECK(!noticed);  // walking past, unseen
        infected::Agent b;
        CHECK(infected::spawn(&b, &commons().rig, start, 0.f, 5, t));
        ctx.player_vel = run;
        for (int i = 0; i < 30 * 6 && b.state != infected::State::React; ++i) tick(&b, dt, ctx, t);  // [Bin] after two seconds of running
        CHECK(b.state == infected::State::React);  // a runner within z_hear_runner_near_range
    }
    {
        // Seen standing 240 units ahead (beyond z_acquire_near_range), then gone behind the wall:
        // at the end of the alert time it calms down instead of chasing.
        infected::Agent a;
        CHECK(infected::spawn(&a, &commons().rig, start, 0.f, 5, t));
        const float ahead[3] = {-60, -300, 0}, gone[3] = {300, -300, 0};
        ctx.player = ahead;
        ctx.player_vel = run;
        bool reacted = false, chased = false;
        for (int i = 0; i < 30 * 12; ++i) {
            tick(&a, dt, ctx, t);
            if (a.state == infected::State::React && !reacted) {
                reacted = true;
                ctx.player = gone;
                ctx.player_vel = nullptr;
            }
            chased = chased || a.state == infected::State::Chase;
        }
        std::printf("    far alert: reacted %d, chased %d, now %s\n", reacted, chased, infected::state_name(a.state));
        CHECK(reacted);
        CHECK(!chased);
    }
}

TEST(calm_infected_wander_on_the_mesh_when_alone) {
    if (!have_game()) return;
    SplitPen& p = split_pen();
    if (!p.ok) return;
    infected::Tuning t;
    t.ambient_chance = 0;
    Character& c = commons();
    if (!c.ok) return;
    infected::Agent a;
    const float start[3] = {-300, 0, 0};
    CHECK(infected::spawn(&a, &c.rig, start, 0.f, 11, t));
    infected::Context ctx;
    ctx.world = &p.tw.world;
    ctx.nav = &p.nav;
    float walked = 0;
    int wanders = 0;
    infected::State last = a.state;
    for (int i = 0; i < 30 * 180; ++i) {
        const float x = a.pos[0], y = a.pos[1];
        tick(&a, 1.f / 30.f, ctx, t);
        walked += std::hypot(a.pos[0] - x, a.pos[1] - y);
        if (a.state == infected::State::Wander && last != infected::State::Wander) ++wanders;
        last = a.state;
        CHECK(std::fabs(a.pos[0]) < 512.f && std::fabs(a.pos[1]) < 512.f);
    }
    std::printf("    3 minutes alone: %d wanders, %.0f units walked, %u footsteps\n", wanders, walked, a.footsteps);
    CHECK(wanders >= 4 && walked > 200.f && a.footsteps > 10);
}

TEST(sitting_infected_get_up_when_the_player_comes_close) {
    if (!have_game()) return;
    TestWorld& w = pen();
    Character& c = commons();
    if (!c.ok) return;
    infected::Tuning t;
    infected::Agent a;
    const float start[3] = {0, 0, 0};
    CHECK(spawn_as(&a, c, start, 0.f, t, [](infected::State s) { return s == infected::State::Sit || s == infected::State::Lie; }));
    CHECK(a.state == infected::State::Sit || a.state == infected::State::Lie);
    const infected::State was = a.state;
    infected::Context ctx;
    ctx.world = &w.world;
    const float far_away[3] = {-450, 0, 0};  // behind and beyond reach: stays down
    ctx.player = far_away;
    for (int i = 0; i < 30 * 5; ++i) tick(&a, 1.f / 30.f, ctx, t);
    CHECK(a.state == was);
    const float near[3] = {60, 60, 0};
    const float run[3] = {220, 0, 0};
    ctx.player = near;
    ctx.player_vel = run;  // [Bin] it sees nobody from down there, but hears who runs
    bool reacted = false, stood = false;
    for (int i = 0; i < 30 * 25; ++i) {
        tick(&a, 1.f / 30.f, ctx, t);
        if (a.state == infected::State::React) {
            reacted = true;
            stood = stood || std::strcmp(a.activity, was == infected::State::Sit ? "ACT_TERROR_SIT_TO_STAND_ALERT" : "ACT_TERROR_LIE_TO_STAND_ALERT") == 0;
        }
    }
    CHECK(reacted && stood);
    CHECK(a.state == infected::State::Attack || a.state == infected::State::Chase);
}

// Runs a calm common facing +X at `start` with the player at `player` moving at `vel`, until it
// reacts; returns the seconds spent in React before chasing (-1 if never noticed in `secs`).
float alert_time(const float start[3], float yaw, const float player[3], const float vel[3], float secs, uint32_t seed) {
    TestWorld& w = pen();
    infected::Tuning t;
    t.ambient_chance = 0;
    infected::Agent a;
    CHECK(infected::spawn(&a, &commons().rig, start, yaw, seed, t));
    infected::Context ctx;
    ctx.world = &w.world;
    ctx.player = player;
    ctx.player_vel = vel;
    const float dt = 1.f / 60.f;
    float in_react = 0;
    bool reacted = false;
    for (int i = 0; i < int(secs / dt); ++i) {
        tick(&a, dt, ctx, t);
        if (a.state == infected::State::React) {
            reacted = true;
            in_react += dt;
        } else if (reacted) {
            CHECK(a.state == infected::State::Chase);
            return in_react;
        }
    }
    return reacted ? in_react : -1.f;
}

TEST(hearing_and_alert_time_follow_the_game_tuning) {
    if (!have_game() || !commons().ok) return;
    const float start[3] = {-450, 0, 0}, still[3] = {0, 0, 0};
    // Behind the agent (it faces -X), standing still at 300: not seen, not heard.
    const float behind[3] = {-150, 0, 0};
    CHECK(alert_time(start, 180.f, behind, still, 5.f, 3) < 0);
    // Moving sideways at 300: heard (z_hear_runner_near_range 500).
    const float side[3] = {0, 220, 0};
    const float near_t = alert_time(start, 180.f, behind, side, 5.f, 3);
    // Moving sideways at 740: not heard; straight at the agent: heard (z_hear_runner_far_range).
    const float far[3] = {290, 0, 0}, toward[3] = {-220, 0, 0};
    CHECK(alert_time(start, 180.f, far, side, 5.f, 3) < 0);
    const float far_t = alert_time(start, 180.f, far, toward, 8.f, 3);
    std::printf("    alert time: %.2f s at 300 units, %.2f s at 740 units\n", near_t, far_t);
    // z_acquire_*: 0.5 s within 200 rising to 5 s at 2500, +-25%: 300 -> 0.70 s, 740 -> 1.56 s.
    // [Bin] it looks about every one to two seconds: up to that long passes before it knows whom it sees
    CHECK(near_t > 0.70f * 0.75f - 0.05f && near_t < 0.70f * 1.25f + 2.2f);
    CHECK(far_t > 1.56f * 0.75f - 0.05f && far_t < 1.56f * 1.25f + 2.2f);
}

TEST(commons_punch_low_at_a_downed_survivor) {
    if (!have_game()) return;
    TestWorld& w = pen();
    Character& c = commons();
    if (!c.ok) return;
    infected::Tuning t;
    t.ambient_chance = 0;
    infected::Agent a;
    const float start[3] = {-200, 0, 0}, player[3] = {-170, 0, 0};  // in punching range
    CHECK(infected::spawn(&a, &c.rig, start, 90.f, 11, t));
    infected::Context ctx;
    ctx.world = &w.world;
    ctx.player = player;
    for (int i = 0; i < 30 * 6; ++i) tick(&a, 1.f / 30.f, ctx, t);
    CHECK(a.state == infected::State::Attack);
    CHECK(std::strcmp(a.activity, "ACT_TERROR_ATTACK_CONTINUOUSLY") == 0);
    // The survivor goes down: the low punch (AttackIncap_*); back up: the standing punch.
    ctx.player_down = true;
    for (int i = 0; i < 30; ++i) tick(&a, 1.f / 30.f, ctx, t);
    CHECK(a.state == infected::State::Attack);
    CHECK(std::strcmp(a.activity, "ACT_TERROR_ATTACK_LOW_CONTINUOUSLY") == 0);
    const anim::SeqRef s1 = anim::find_sequence(c.rig, "AttackIncap_01"), s3 = anim::find_sequence(c.rig, "AttackIncap_03");
    CHECK(s1.valid() && s3.valid());
    CHECK(a.anim.current() == s1 || a.anim.current() == s3);
    ctx.player_down = false;
    for (int i = 0; i < 30; ++i) tick(&a, 1.f / 30.f, ctx, t);
    CHECK(std::strcmp(a.activity, "ACT_TERROR_ATTACK_CONTINUOUSLY") == 0);
}

// Task 19: a punching common lands its animation's AE_ATTACK_HIT events on the survivor, about
// one a second, and none once the survivor is out of reach.
TEST(punching_commons_land_claw_hits_about_once_a_second) {
    if (!have_game()) return;
    TestWorld& w = pen();
    Character& c = commons();
    if (!c.ok) return;
    infected::Tuning t;
    t.ambient_chance = 0;
    infected::Agent a;
    const float start[3] = {-200, 0, 0}, player[3] = {-170, 0, 0};
    CHECK(infected::spawn(&a, &c.rig, start, 90.f, 11, t));
    infected::rush(&a, t);  // one of a mob
    infected::Context ctx;
    ctx.world = &w.world;
    ctx.player = player;
    for (int i = 0; i < 30 * 6; ++i) tick(&a, 1.f / 30.f, ctx, t);
    CHECK(a.state == infected::State::Attack);
    a.hits_on_player = 0;
    int hits = 0;
    for (int i = 0; i < 30 * 20; ++i) {
        tick(&a, 1.f / 30.f, ctx, t);
        hits += a.hits_on_player;
        a.hits_on_player = 0;
    }
    std::printf("    %d claw hits in 20 s of punching\n", hits);
    CHECK(hits >= 12 && hits <= 30);
    // Taken out of reach (400 units away in one step): no hit lands.
    const float away[3] = {-170, 400, 0};
    ctx.player = away;
    tick(&a, 1.f / 30.f, ctx, t);
    a.hits_on_player = 0;
    for (int i = 0; i < 10; ++i) tick(&a, 1.f / 30.f, ctx, t);
    CHECK(a.hits_on_player == 0);
    CHECK(tune::common_claw_damage(tune::Difficulty::Normal, false) == 2.f);
    CHECK(tune::common_claw_damage(tune::Difficulty::Impossible, false) == 20.f);
    CHECK(tune::common_claw_damage(tune::Difficulty::Easy, true) == 10.f);
}

// v1.1.0 One of a mob is never one that stands around, not even before its first thought: the director looks at it in the same
// step, and takes away who stands around while no wanderers are allowed (survival).
TEST(one_of_a_mob_never_stands_around) {
    if (!have_game()) return;
    TestWorld& w = pen();
    Character& c = commons();
    if (!c.ok) return;
    infected::Tuning t;
    t.ambient_chance = 0;
    infected::Agent a;
    const float start[3] = {-450, 100, 0}, player[3] = {200, 100, 0};
    CHECK(infected::spawn(&a, &c.rig, start, 0.f, 11, t));
    CHECK(infected::stands_around(a));  // a wanderer
    infected::rush(&a, t);
    CHECK(infected::is_calm(a.state) && !infected::stands_around(a));
    infected::Context ctx;
    ctx.world = &w.world;
    ctx.player = player;
    for (int i = 0; i < 15 && infected::mood(a, t) != infected::Mood::Enraged; ++i) {
        CHECK(!infected::stands_around(a));
        tick(&a, 1.f / 30.f, ctx, t);
    }
    CHECK(infected::mood(a, t) == infected::Mood::Enraged && !infected::stands_around(a));
}

// v0.62.9: nobody outruns a common ([Bin] z_speed 250 against survivor_speed 210). A survivor
// runs laps of the pen; one behind them closes in and lands hits, whoever the survivor is (their
// velocity is given), without giving the chase up.
TEST(a_running_survivor_is_caught) {
    if (!have_game()) return;
    TestWorld& w = pen();
    Character& c = commons();
    if (!c.ok) return;
    infected::Tuning t;
    t.ambient_chance = 0;
    infected::Agent a;
    const float start[3] = {-450, 100, 0};
    CHECK(infected::spawn(&a, &c.rig, start, 0.f, 11, t));
    infected::rush(&a, t);
    float p[3] = {-200, 100, 0}, vel[3] = {210, 0, 0};
    infected::Context ctx;
    ctx.world = &w.world;
    ctx.player = p;
    ctx.player_vel = vel;
    // A lap: right along y 100, up to y 400, back along it, down again.
    const float way[4][2] = {{400, 100}, {400, 400}, {-400, 400}, {-400, 100}};
    int leg = 0, hits = 0;
    float caught = -1;
    for (int i = 0; i < 30 * 30; ++i) {
        const float dt = 1.f / 30.f;
        float dx = way[leg][0] - p[0], dy = way[leg][1] - p[1];
        float l = std::sqrt(dx * dx + dy * dy);
        if (l < 10.f) {
            leg = (leg + 1) % 4;
            dx = way[leg][0] - p[0], dy = way[leg][1] - p[1];
            l = std::sqrt(dx * dx + dy * dy);
        }
        vel[0] = dx / l * 210.f, vel[1] = dy / l * 210.f;
        p[0] += vel[0] * dt, p[1] += vel[1] * dt;
        tick(&a, dt, ctx, t);
        CHECK(a.state != infected::State::Lost);
        if (a.hits_on_player > 0 && caught < 0) caught = i * dt;
        hits += a.hits_on_player;
        a.hits_on_player = 0;
    }
    std::printf("    first hit on a survivor running with a 250 unit start: %.1f s, %d hits in 30 s\n", caught, hits);
    CHECK(caught > 0 && caught < 10.f);
    CHECK(hits >= 8);
}

// v0.62.9 [Bin] the damage a bullet does by where it lands.
TEST(bullet_damage_by_hit_group) {
    using C = special::Class;
    CHECK(infected::bullet_factor(C::Tank, 1, false, 0.5f) == 1.f);
    CHECK(infected::bullet_factor(C::Tank, 6, true, 0.5f) == 1.f);
    CHECK(infected::bullet_factor(C::Witch, 1, false, 0.5f) == 1.f);
    CHECK(infected::bullet_factor(C::Witch, 2, false, 0.5f) == 0.5f);
    CHECK(infected::bullet_factor(C::None, 2, false, 0.5f) == 0.5f);
    CHECK(infected::bullet_factor(C::Hunter, 1, false, 0.5f) == 4.f);
    CHECK(infected::bullet_factor(C::Hunter, 1, true, 0.5f) == 1.25f);
    CHECK(infected::bullet_factor(C::Charger, 3, false, 0.5f) == 1.25f);
    CHECK(infected::bullet_factor(C::Charger, 7, false, 0.5f) == 0.75f);
    CHECK(infected::bullet_factor(C::Smoker, 2, false, 0.5f) == 1.f);
}

// Task 18/19: bullets against the posed hitboxes; [Bin] a headshot kills a common, body shots
// take z_health (50) down; the dead play a death clip and are removed after the corpse time.
TEST(shots_find_the_head_and_body_hitboxes_and_kill) {
    if (!have_game()) return;
    TestWorld& w = pen();
    Character& c = commons();
    if (!c.ok) return;
    CHECK(c.body.header->hitboxes.count > 10);
    infected::Tuning t;
    t.ambient_chance = 0;
    infected::Agent a;
    const float start[3] = {-200, 0, 0}, far_player[3] = {3000, 3000, 0};
    CHECK(spawn_as(&a, c, start, 0.f, t, [](infected::State s) { return s == infected::State::Idle; }));
    infected::Context ctx;
    ctx.world = &w.world;
    ctx.player = far_player;
    tick(&a, 1.f / 30.f, ctx, t);
    static anim::Pose pose;
    static float skin[anim::kMaxBones * 12];
    auto pose_now = [&] {
        float m[12];
        a.model_matrix(m);
        a.anim.pose(&pose);
        anim::skin_matrices(c.body, pose, m, skin);
    };
    pose_now();
    // Rays along -X from 200 units in front of the infected, at several heights.
    int head_at = -1, body_at = -1, miss_above = 0;
    for (int z = 0; z <= 90; z += 2) {
        const float from[3] = {a.pos[0] + 200, a.pos[1], a.pos[2] + z}, d[3] = {-400, 0, 0};
        int g = -1;
        const float th = infected::ray_hitboxes(c.body, skin, from, d, 1.f, &g);
        if (th >= 0 && g == 1 && head_at < 0) head_at = z;
        if (th >= 0 && g != 1 && z > 30 && z < 55) body_at = z;
        if (z > 80 && th < 0) ++miss_above;
    }
    std::printf("    head first hit at %d units, body at %d, %d misses above 80\n", head_at, body_at, miss_above);
    CHECK(head_at >= 48 && head_at <= 72);
    CHECK(body_at > 0);
    CHECK(miss_above > 0);
    // A ray beside the infected misses.
    {
        const float from[3] = {a.pos[0] + 200, a.pos[1] + 60, a.pos[2] + 40}, d[3] = {-400, 0, 0};
        CHECK(infected::ray_hitboxes(c.body, skin, from, d, 1.f, nullptr) < 0);
    }
    // v1.1.0 a swept box meets them no later than the ray through its middle, as a ray when it has no size, and where one
    // of its own points does at the first moment (its corners' and sides' rays, against the boxes).
    for (int z = 0; z <= 84; z += 3)
        for (int turn = 0; turn < 6; ++turn) {
            const float w = static_cast<float>(turn) * 1.05f, cx = cosf(w), sx = sinf(w);
            const float from[3] = {a.pos[0] + 70.f * cx, a.pos[1] + 70.f * sx, a.pos[2] + static_cast<float>(z)}, d[3] = {-70.f * cx, -70.f * sx, 0.f};
            int g0 = -1, g1 = -1, b0 = -1, b1 = -1;
            const float ray = infected::ray_hitboxes(c.body, skin, from, d, 1.f, &g0, &b0), thin = infected::sweep_hitboxes(c.body, skin, from, d, 0.f, 1.f, &g1, &b1);
            CHECK((ray >= 0) == (thin >= 0));
            if (ray >= 0) CHECK_NEAR(ray, thin, 2e-3f);
            const float half = 4.f, wide = infected::sweep_hitboxes(c.body, skin, from, d, half, 1.f, &g1, &b1);
            if (ray >= 0) CHECK(wide >= 0 && wide <= ray + 2e-3f);
            float first = 2.f;
            for (int k = 0; k < 125; ++k) {
                const float o[3] = {from[0] + half * (static_cast<float>(k % 5) * 0.5f - 1.f), from[1] + half * (static_cast<float>(k / 5 % 5) * 0.5f - 1.f),
                                    from[2] + half * (static_cast<float>(k / 25) * 0.5f - 1.f)};
                const float t1 = infected::ray_hitboxes(c.body, skin, o, d, 1.f, nullptr);
                if (t1 >= 0) first = std::min(first, t1);
            }
            if (first <= 1.f) CHECK(wide >= 0 && wide <= first + 2e-3f);
            // ... and not much sooner than they do: a box between the points is at most a point's distance away.
            if (wide >= 0 && first <= 1.f) CHECK(first - wide < 0.1f);
        }
    // Damage: two pistol body shots at close range on Normal (36 each) kill; one headshot does.
    const float shooter[3] = {a.pos[0] + 200, a.pos[1], a.pos[2]};
    CHECK(!infected::damage(&a, 36.f * tune::non_head_damage_factor(tune::Difficulty::Normal), false, shooter, t));
    CHECK(infected::alive(&a) && a.health > 0);
    CHECK(infected::damage(&a, 36.f, false, shooter, t));
    CHECK(!infected::alive(&a));
    CHECK(tune::non_head_damage_factor(tune::Difficulty::Impossible) == 0.5f);
    infected::Agent b;
    CHECK(infected::spawn(&b, &c.rig, start, 0.f, 6, t));
    CHECK(infected::damage(&b, 1.f, true, shooter, t));
    CHECK(!infected::alive(&b) && b.state == infected::State::Dead);
    std::printf("    death clip: %s\n", b.activity);
    // The dead play their clip and stay dead (the ragdoll takes over in the crowd).
    CHECK(b.death_clip);
    CHECK(std::strcmp(b.death_tag, "AE_HIT_HEAD_FRONT") == 0);  // shot in the head from the front
    float t_dead = 0;
    while (!b.anim.finished() && t_dead < 10.f) {
        tick(&b, 1.f / 30.f, ctx, t);
        t_dead += 1.f / 30.f;
        CHECK(b.state == infected::State::Dead);
        if (b.state != infected::State::Dead) break;
    }
    std::printf("    death clip over after %.1f s\n", t_dead);
    CHECK(b.anim.finished());
    CHECK(b.hits_on_player == 0);
}

// v0.66.0 [Bin] InfectedBurn: a common that catches fire is dead at once, but runs on for 5 to 8 s; only a
// hit to the head stops it sooner.
TEST(a_common_on_fire_runs_on_and_falls) {
    if (!have_game()) return;
    TestWorld& w = pen();
    Character& c = commons();
    if (!c.ok) return;
    infected::Tuning t;
    t.ambient_chance = 0;
    const float start[3] = {-200, 0, 0}, player[3] = {200, 0, 0};
    infected::Context ctx;
    ctx.world = &w.world;
    ctx.player = player;
    infected::Agent a;
    CHECK(infected::spawn(&a, &c.rig, start, 0.f, 11, t));
    for (int i = 0; i < 30; ++i) tick(&a, 1.f / 30.f, ctx, t);
    const float from[2] = {a.pos[0], a.pos[1]};
    CHECK(infected::catch_fire(&a, t));
    CHECK(!infected::alive(&a) && a.burn_run >= 5.f && a.burn_run <= 8.f && a.death_clip);
    std::printf("    on fire: %s at %.0f units a second\n", a.activity, a.anim.ground_speed());
    const float heading = a.yaw_deg;
    float ran = 0, far = 0;
    int hits = 0;
    bool turned = false;
    float turn_for = 0;
    while (a.burn_run > 0 && ran < 10.f) {
        tick(&a, 1.f / 30.f, ctx, t);
        ran += 1.f / 30.f;
        hits += a.hits_on_player;
        if (ran < 1.f) CHECK_NEAR(a.yaw_deg, heading, 0.01f);  // straight on, out of the flames
        if (ran > 1.f && !turned) {
            turned = true;
            CHECK(!infected::catch_fire(&a, t));  // the flames again
            CHECK(a.burn_turn_for >= 0.3f && a.burn_turn_for <= 0.6f);
            a.burn_turn = 40.f;  // the most it can be
            turn_for = a.burn_turn_for;
        }
        far = std::max(far, std::hypot(a.pos[0] - from[0], a.pos[1] - from[1]));
        CHECK(!infected::damage(&a, 100.f, false, player, t, 2));  // body shots do nothing
        CHECK(a.burn_run > 0 || !a.death_clip);
    }
    std::printf("    ran %.1f s, %.0f units away, turned %.0f degrees\n", ran, far, a.yaw_deg - heading);
    CHECK(ran >= 4.9f && ran <= 8.1f);
    CHECK(far > 100.f);
    CHECK_NEAR(a.yaw_deg - heading, 40.f * turn_for, 40.f / 30.f + 0.01f);  // to a frame
    CHECK_EQ(hits, 0);
    CHECK(!a.death_clip);  // now the ragdoll has it
    infected::Agent b;
    CHECK(infected::spawn(&b, &c.rig, start, 0.f, 12, t));
    CHECK(infected::catch_fire(&b, t));
    tick(&b, 1.f / 30.f, ctx, t);
    infected::damage(&b, 10.f, true, player, t, 1);
    CHECK(b.burn_run == 0.f && b.head_shot);
}

// v0.66.0 the commons' own words (game/infected_voice.h).
TEST(what_the_commons_say) {
    uint32_t rng = 7;
    auto rnd = [&](float lo, float hi) { return lo + (hi - lo) * static_cast<float>(anim::next_random(&rng) >> 8) / 16777216.f; };
    ivoice::Voice v;
    ivoice::Now n;
    std::map<std::string, int> said;
    auto run = [&](float seconds) {
        said.clear();
        for (float s = 0; s < seconds; s += 1.f / 30.f)
            if (const char* line = ivoice::step(v, n, 1.f / 30.f, rnd)) ++said[line];
    };
    run(60);  // every 4 to 6 seconds
    CHECK(said["Zombie.Wander"] >= 10 && said["Zombie.Wander"] <= 15 && said.size() == 1);
    n.mood = infected::Mood::Resting;
    run(30);
    CHECK(said["Zombie.Sleeping"] >= 5 && said["Zombie.Sleeping"] <= 8);
    n.mood = infected::Mood::Alert;
    run(10);
    CHECK(said["Zombie.BecomeAlert"] == 1 && said["Zombie.Alert"] >= 2 && said["Zombie.Alert"] <= 5);
    n.mood = infected::Mood::Enraged;
    run(20);  // a line every 1 to 2 s was asked for, and the mouth is free after 1 to 2 s
    CHECK(said["Zombie.BecomeEnraged"] == 1 && said["Zombie.Rage"] >= 6 && said["Zombie.Rage"] <= 20 && said["Zombie.RageAtVictim"] == 0);
    n.sees = true;
    run(20);
    CHECK(said["Zombie.RageAtVictim"] >= 6 && said["Zombie.Rage"] == 0);
    n.mood = infected::Mood::Punching;
    run(5);
    CHECK(said["Zombie.BecomeEnraged"] == 0 && said["Zombie.RageAtVictim"] >= 1);
    const int alone = said["Zombie.RageAtVictim"];
    n.music = true;  // the music asks all the time: as often as the mouth is free
    run(5);
    CHECK(said["Zombie.RageAtVictim"] >= alone && said["Zombie.RageAtVictim"] <= 6);
    n.music = false;
    n.shoved = true;
    run(1);
    CHECK(said["Zombie.Shoved"] == 1 && said.size() == 1);
    n.shoved = false;
    CHECK(ivoice::shot(v) != nullptr);
    CHECK(ivoice::shot(v) == nullptr);
    n.dead = n.burning = true;
    run(10);
    CHECK(said["Zombie.IgniteScream"] >= 4 && said["Zombie.IgniteScream"] <= 11 && said.size() == 1);
    n.burning = false;
    run(3);
    CHECK(said.empty());
    ivoice::Voice o;
    n = ivoice::Now();
    ivoice::step(o, n, 0.1f, rnd);
    n.dead = n.head_shot = true;
    CHECK(std::strcmp(ivoice::step(o, n, 0.1f, rnd), "Zombie.HeadlessCough") == 0);
    CHECK(ivoice::step(o, n, 0.1f, rnd) == nullptr);
}

// [Bin] z_gun_*: a shove staggers a common away from the shover with the clip for its push
// direction; it then goes back to the chase.
TEST(shoved_commons_stagger_away_and_recover) {
    if (!have_game()) return;
    TestWorld& w = pen();
    Character& c = commons();
    if (!c.ok) return;
    infected::Tuning t;
    t.ambient_chance = 0;
    infected::Agent a;
    const float start[3] = {-200, 0, 0}, player[3] = {-170, 0, 0};
    CHECK(infected::spawn(&a, &c.rig, start, 0.f, 11, t));
    infected::rush(&a, t);  // one of a mob
    infected::Context ctx;
    ctx.world = &w.world;
    ctx.player = player;
    for (int i = 0; i < 30 * 6; ++i) tick(&a, 1.f / 30.f, ctx, t);
    CHECK(a.state == infected::State::Attack);
    const float before[3] = {a.pos[0], a.pos[1], a.pos[2]};
    infected::shove(&a, player, t);
    for (int i = 0; i < 6 && a.state != infected::State::Shoved; ++i) tick(&a, 1.f / 30.f, ctx, t);  // from its next step on
    CHECK(a.state == infected::State::Shoved);
    std::printf("    shoved (facing %.0f): %s\n", a.yaw_deg, a.activity);
    a.hits_on_player = 0;
    int shoved_frames = 0, hits = 0;
    for (int i = 0; i < 30 * 4 && a.state == infected::State::Shoved; ++i) {
        tick(&a, 1.f / 30.f, ctx, t);
        hits += a.hits_on_player;
        ++shoved_frames;
    }
    const float moved = std::sqrt((a.pos[0] - before[0]) * (a.pos[0] - before[0]) + (a.pos[1] - before[1]) * (a.pos[1] - before[1]));
    const float away = (a.pos[0] - before[0]) * (before[0] - player[0]) + (a.pos[1] - before[1]) * (before[1] - player[1]);
    std::printf("    staggered %.2f s, moved %.0f units (away: %s), then %s\n", shoved_frames / 30.f, moved, away < 0 ? "no" : "yes",
                infected::state_name(a.state));
    CHECK(a.state != infected::State::Shoved && infected::alive(&a));
    CHECK(shoved_frames > 10);
    CHECK(hits == 0);
    CHECK(moved < 1.f || away > 0);  // never towards the shover
}

// Task 14d: what posing 32 chasing commons costs per frame (host timing; the ratios between
// the parts guide the Vita work, the absolute numbers do not carry over).
TEST(posing_cost_of_32_chasing_commons) {
    if (!have_game()) return;
    TestWorld& w = pen();
    Character& c = commons();
    if (!c.ok) return;
    infected::Tuning t;
    t.ambient_chance = 0;
    constexpr int kN = 32;
    static infected::Agent agents[kN];
    const float player[3] = {-200, 0, 0};
    for (int i = 0; i < kN; ++i) {
        const float start[3] = {-300.f + 20.f * (i % 8), -150.f + 60.f * (i / 8), 0};
        agents[i] = infected::Agent();
        CHECK(infected::spawn(&agents[i], &c.rig, start, 0.f, 100 + i, t));
    }
    infected::Context ctx;
    ctx.world = &w.world;
    ctx.player = player;
    const float dt = 1.f / 30.f;
    // Moving survivor (as on the Vita, chasing a player who runs): they chase rather than punch.
    float vel[3] = {0, 200, 0}, pl[3] = {player[0], player[1], player[2]};
    ctx.player = pl;
    ctx.player_vel = vel;
    for (int f = 0; f < 150; ++f) {
        pl[1] = 200.f * std::sin(f * dt);
        for (auto& a : agents) tick(&a, dt, ctx, t);
    }
    int chasing = 0;
    for (auto& a : agents) chasing += a.state == infected::State::Chase || a.state == infected::State::Attack;
    static anim::Pose pose;
    static float skin[kN][anim::kMaxBones * 12];
    float m[12];
    double pose_s = 0, skin_s = 0;
    anim::default_scratch().counters = anim::PoseCounters();
    constexpr int kFrames = 200;
    for (int f = 0; f < kFrames; ++f) {
        for (auto& a : agents) a.anim.advance(dt, nullptr);
        for (int i = 0; i < kN; ++i) {
            const auto t0 = std::chrono::steady_clock::now();
            agents[i].anim.pose(&pose);
            const auto t1 = std::chrono::steady_clock::now();
            agents[i].model_matrix(m);
            anim::skin_matrices(c.body, pose, m, skin[i]);
            const auto t2 = std::chrono::steady_clock::now();
            pose_s += std::chrono::duration<double>(t1 - t0).count();
            skin_s += std::chrono::duration<double>(t2 - t1).count();
        }
    }
    std::printf("    %d of %d chasing or attacking; per frame for all: pose %.3f ms, skin %.3f ms (%u body bones, %u library bones)\n", chasing, kN,
                pose_s * 1000.0 / kFrames, skin_s * 1000.0 / kFrames, c.body.header->bones.count, c.lib.bone_count());
    const anim::PoseCounters& pc = anim::default_scratch().counters;
    const double per = 1.0 / (kFrames * kN);
    std::printf("    per agent per frame: %.1f sequences, %.1f frame decodes, bones: %.1f copied, %.1f slerped, %.1f additive\n",
                pc.sequences * per, pc.frames_decoded * per, pc.bone_copies * per, pc.bone_slerps * per, pc.bone_deltas * per);
    CHECK(chasing > kN / 2);

    // Task 14d: posing on several threads, each with its own scratch, gives exactly what posing
    // them one after another does (the Vita poses infected on three cores).
    static float serial[kN][anim::kMaxBones * 12], parallel[kN][anim::kMaxBones * 12];
    for (int i = 0; i < kN; ++i) {
        agents[i].anim.pose(&pose);
        agents[i].model_matrix(m);
        anim::skin_matrices(c.body, pose, m, serial[i]);
    }
    static anim::PoseScratch scratch[3];
    static anim::Pose tpose[3];
    std::atomic<int> next{0};
    auto worker = [&](int w) {
        for (int i; (i = next.fetch_add(1)) < kN;) {
            float mm[12];
            agents[i].anim.pose(&tpose[w], &scratch[w]);
            agents[i].model_matrix(mm);
            anim::skin_matrices(c.body, tpose[w], mm, parallel[i], &scratch[w]);
        }
    };
    std::thread t1(worker, 1), t2(worker, 2);
    worker(0);
    t1.join();
    t2.join();
    const size_t bytes = c.body.header->bones.count * 12 * sizeof(float);
    int same = 0;
    for (int i = 0; i < kN; ++i) same += std::memcmp(serial[i], parallel[i], bytes) == 0;
    std::printf("    three threads: %d of %d skins identical to the serial ones\n", same, kN);
    CHECK_EQ(same, kN);
}

TEST(hunter_claws_with_its_gesture_over_the_idle) {
    if (!have_game()) return;
    TestWorld& w = pen();
    Character& c = hunter();
    if (!c.ok) return;
    infected::Tuning t;
    t.ambient_chance = 0;
    infected::Agent a;
    const float start[3] = {-200, 0, 0}, player[3] = {-170, 0, 0};  // 14 units from the player's hull
    CHECK(infected::spawn(&a, &c.rig, start, 90.f, 9, t));
    infected::make_special(&a, special::Class::Hunter, t);
    infected::Context ctx;
    ctx.world = &w.world;
    ctx.player = player;
    int gestures = 0;
    for (int i = 0; i < 30 * 6; ++i) {
        tick(&a, 1.f / 30.f, ctx, t);
        if (a.state == infected::State::Attack && a.anim.gesture_active()) ++gestures;
    }
    CHECK(a.state == infected::State::Attack);
    CHECK(gestures > 30);
    CHECK(std::fabs(std::remainder(a.yaw_deg, 360.f)) < 5.f);  // facing the player (+X)
    // Over one whole claw, the root's twist about the vertical (its change of facing) against the
    // same pose without the gesture: the swing turns the hips a little and back; it never holds
    // the body sideways (the bug: the wrapper played full-body over the bind pose, about 90
    // degrees off). Quaternions are x, y, z, w.
    auto twist_deg = [](const float* q1, const float* q2) {
        const float cx = -q2[0], cy = -q2[1], cz = -q2[2], cw = q2[3];
        const float dz = q1[3] * cz + q1[2] * cw + q1[0] * cy - q1[1] * cx;
        const float dw = q1[3] * cw - q1[0] * cx - q1[1] * cy - q1[2] * cz;
        return std::fabs(std::remainder(2.f * std::atan2(dz, dw) * 57.29578f, 360.f));
    };
    anim::Animator an = a.anim;
    an.play_gesture(an.gesture());
    float most = 0, first = -1, last = 0, bones = 0;
    for (int i = 0; an.gesture_active() && i < 300; ++i) {
        anim::Pose with, without;
        an.pose(&with);
        anim::Animator bare = an;
        bare.stop_gesture();
        bare.pose(&without);
        last = twist_deg(with.rot, without.rot);
        if (first < 0) first = last;
        most = std::fmax(most, last);
        bones = std::fmax(bones, pose_diff(with, without, c.body.header->bones.count));
        an.advance(1.f / 60.f, nullptr);
    }
    std::printf("    hunter claw: root twist %.1f at the start, %.1f at most, %.1f at the end; largest bone change %.0f degrees\n",
                first, most, last, bones);
    CHECK(first < 3.f && last < 3.f && most < 35.f);
    CHECK(bones > 30.f);
}

// v0.50: the special infected against a survivor standing still in the pen. Each uses its
// ability from its own model's clips; the pinning ones hold the survivor and hurt them at the
// game's rates.
namespace {
struct SpecialRun {
    bool pinned = false, ability = false;
    infected::Pin first_pin = infected::Pin::None, last_pin = infected::Pin::None;
    float damage = 0, pin_time = 0;
    int shots = 0;
    std::vector<std::string> said, sfx;  // v0.59.1: its voice lines and other sounds, in order
    std::vector<std::string> loops;      // the loops it started
};
SpecialRun run_special(const char* name, special::Class cls, float from_x, float seconds, infected::Agent* out = nullptr) {
    SpecialRun r;
    TestWorld& w = pen();
    const std::string mdl = std::string("models/infected/") + name + ".mdl", lib = std::string("models/infected/anim_") + name + ".mdl";
    Character& c = load_character(mdl.c_str(), lib.c_str());
    if (!c.ok) return r;
    infected::Tuning t;
    t.ambient_chance = 0;
    infected::Agent a;
    const float start[3] = {from_x, 0, 0}, player[3] = {200, 0, 0};
    if (!infected::spawn(&a, &c.rig, start, 0.f, 11, t)) return r;
    infected::make_special(&a, cls, t);
    infected::Context ctx;
    ctx.world = &w.world;
    ctx.player = player;
    infected::Context::Body team[1];  // v0.66.1 whom a charge can hit
    std::memcpy(team[0].feet, player, sizeof team[0].feet);
    team[0].up = true;
    ctx.team = team;
    ctx.team_n = 1;
    for (int i = 0; i < static_cast<int>(seconds * 30); ++i) {
        tick(&a, 1.f / 30.f, ctx, t);
        if (a.state == infected::State::Ability) r.ability = true;
        if (a.pin != infected::Pin::None) {
            if (!r.pinned) r.first_pin = a.pin;
            r.pinned = true;
            r.last_pin = a.pin;
            r.pin_time += 1.f / 30.f;
        }
        r.damage += a.pin_damage;
        if (a.shots) ++r.shots;
        if (a.say) r.said.push_back(a.say);
        for (int k = 0; k < a.sfx_n; ++k) r.sfx.push_back(a.sfx[k]);
        if (a.loop && (r.loops.empty() || r.loops.back() != a.loop)) r.loops.push_back(a.loop);
        infected::consume_sounds(&a, false);  // [Ours] the test's lines end at once
    }
    if (out) *out = a;
    return r;
}
}  // namespace

TEST(hunter_pounces_and_shreds_at_the_game_rate) {
    if (!have_game()) return;
    infected::Agent a;
    const SpecialRun r = run_special("hunter", special::Class::Hunter, -250, 8, &a);
    std::printf("    hunter: pinned %d (%.1f s), damage %.0f\n", r.pinned, r.pin_time, r.damage);
    CHECK(r.pinned && r.first_pin == infected::Pin::Pounce);
    // [Bin] z_pounce_damage 5 every 0.5 s after a 1 s delay.
    CHECK(std::fabs(r.damage - 10.f * (r.pin_time - 1.f)) <= 10.f);
    // A teammate's shove knocks it off.
    infected::Tuning t;
    const float from[3] = {300, 0, 0};
    infected::shove(&a, from, t);
    CHECK(a.pin == infected::Pin::None);
}

// v1.0.6 the body does what lurk.h decides: a Hunter who waits out of sight stays where he is, crouched; hurt, he leaps into cover, and
// from there he comes for the survivor again.
TEST(a_hunter_waits_and_leaps_into_cover) {
    if (!have_game()) return;
    TestWorld& w = pen();
    Character& c = hunter();
    if (!c.ok) return;
    NavMaker k;
    // The survivor's part of the pen, the Hunter's, and a corner nobody looks into.
    const int theirs = k.area(-100, -100, 512, 100), open = k.area(-300, -100, -100, 100), corner = k.area(-512, -100, -300, 100), away = k.area(-300, 100, -100, 500);
    k.link(theirs, open), k.link(open, corner), k.link(open, away);
    k.sees(theirs, open, vvisfmt::kPotentially | vvisfmt::kCompletely);
    CHECK(k.build());
    k.mesh.compute_flow(theirs, corner);
    areas::State st;
    st.reset(&k.mesh, &k.sights);
    areas::Team seen_from;
    seen_from.n = 1;
    seen_from.s[0].alive = true;
    seen_from.s[0].area = theirs;
    st.update(seen_from, 1500.f, true);
    infected::Tuning t;
    t.ambient_chance = 0;
    infected::Agent a;
    const float start[3] = {-450, 0, 0}, player[3] = {420, 0, 0};
    CHECK(infected::spawn(&a, &c.rig, start, 0.f, 11, t));
    infected::make_special(&a, special::Class::Hunter, t);
    cmind::Around around;
    around.areas = &st;
    infected::Context ctx;
    ctx.world = &w.world;
    ctx.nav = &k.mesh;
    ctx.around = &around;
    ctx.player = player;
    infected::Context::Body team[1];
    std::memcpy(team[0].feet, player, sizeof team[0].feet);
    team[0].up = team[0].alive = true;
    team[0].area = theirs;
    team[0].flow = k.mesh.flow(theirs);
    ctx.team = team;
    ctx.team_n = 1;
    auto go = [&](float secs, auto&& until) {
        for (int i = 0; i < static_cast<int>(secs * 30); ++i) {
            const int at = k.mesh.find_area(a.pos);
            if (at >= 0) a.lurk.area = at;
            tick(&a, 1.f / 30.f, ctx, t);
            if (until()) return static_cast<float>(i) / 30.f;
        }
        return -1.f;
    };
    a.lurk.area = corner;
    go(3, [] { return false; });
    std::printf("    waiting: at (%.0f %.0f), %s, %s\n", a.pos[0], a.pos[1], a.activity, a.lurk.why);
    CHECK(a.lurk.act == lurk::Act::Still && std::fabs(a.pos[0] + 450) < 40);
    a.lurk.in_view = a.lurk.in_open = true;
    const float came = go(6, [&] { return a.phase == infected::Phase::Windup && a.phase_t > 0.5f; });  // crouched, about to pounce
    CHECK(came > 0);
    infected::damage(&a, 20.f, false, player, t, 2);
    const float left = go(2, [&] { return a.lurk.leaving; });
    CHECK(left >= 0);
    const float down = go(3, [&] { return !a.lurk.leaving; });
    std::printf("    he comes after %.1f s, leaves %.1f s after he was hurt, and lands %.1f s later at (%.0f %.0f %.0f)\n", came, left, down, a.pos[0], a.pos[1], a.pos[2]);
    CHECK(down > 0.2f);
    const int in = k.mesh.find_area(a.pos);
    CHECK(in == away || in == corner);
    CHECK(a.pin == infected::Pin::None);
    const float again = go(12, [&] { return a.pin == infected::Pin::Pounce; });
    std::printf("    and has the survivor after another %.1f s\n", again);
    CHECK(again > 0);
}

// v1.0.6 [Bin] 0x1032bc10: the fourth or fifth shove within ten seconds is one too many; how many, is drawn anew once all are
// forgotten. A Charger shrugs them off unless the mode allows it, a Tank and a Witch are not counted.
TEST(a_special_shoved_too_often) {
    if (!have_game()) return;
    TestWorld& w = pen();
    Character& c = load_character("models/infected/boomer.mdl", "models/infected/anim_boomer.mdl");
    CHECK(c.ok);
    if (!c.ok) return;
    infected::Tuning t;
    infected::Context ctx;
    ctx.world = &w.world;
    const float start[3] = {0, 0, 0}, from[3] = {40, 0, 0};
    int at4 = 0, at5 = 0;
    for (uint32_t seed = 1; seed <= 60; ++seed) {
        infected::Agent a;
        CHECK(infected::spawn(&a, &c.rig, start, 0.f, seed * 7919u, t));
        infected::make_special(&a, special::Class::Boomer, t);
        int n = 1;
        while (n < 9 && !infected::shove(&a, from, t)) {
            CHECK_EQ(infected::almost_shoved_dead(a), n + 1 >= a.shove_most);
            for (int k = 0; k < 30; ++k) infected::update(&a, 1.f / 30.f, ctx, t);
            ++n;
        }
        at4 += n == 4;
        at5 += n == 5;
    }
    CHECK_EQ(at4 + at5, 60);
    CHECK(at4 > 15 && at5 > 15);
    infected::Agent slow;  // one every four seconds: never more than three of them count
    CHECK(infected::spawn(&slow, &c.rig, start, 0.f, 5, t));
    infected::make_special(&slow, special::Class::Boomer, t);
    for (int n = 0; n < 12; ++n) {
        CHECK(!infected::shove(&slow, from, t));
        for (int k = 0; k < 120; ++k) infected::update(&slow, 1.f / 30.f, ctx, t);
        CHECK(slow.shove_n <= 3);
    }
    infected::Agent charger;
    CHECK(infected::spawn(&charger, &c.rig, start, 0.f, 9, t));
    infected::make_special(&charger, special::Class::Charger, t);
    for (int n = 0; n < 8; ++n) CHECK(!infected::shove(&charger, from, t));
    CHECK_EQ(int(charger.shove_n), 0);
    t.sp.charger_shoved = true;
    bool enough = false;
    for (int n = 0; n < 5; ++n) enough = infected::shove(&charger, from, t) || enough;
    CHECK(enough);
}

// v0.59.1 [Bin] the specials' own sounds: the spawn's Alert, the Hunter's growl while it
// crouches, HunterZombie.Pounce on the lunge, Pounce.Hit on landing on the survivor and the
// shred while it holds them; the Smoker's warning, tongue launch and hit, its tongue loop.
TEST(specials_say_their_own_lines) {
    if (!have_game()) return;
    auto has = [](const std::vector<std::string>& v, const char* s) {
        for (const std::string& x : v)
            if (x == s) return true;
        return false;
    };
    const SpecialRun h = run_special("hunter", special::Class::Hunter, -250, 8);
    std::printf("    hunter: %zu lines (first %s), %zu sounds\n", h.said.size(), h.said.empty() ? "-" : h.said[0].c_str(), h.sfx.size());
    CHECK(!h.said.empty() && h.said[0] == "HunterZombie.Alert");
    CHECK(has(h.said, "HunterZombie.Pounce"));
    CHECK(has(h.said, "HunterZombie.Pounce.shred"));
    CHECK(has(h.sfx, "HunterZombie.Pounce.Hit"));
    for (const std::string& l : h.said) CHECK(l.rfind("Zombie.", 0) != 0);  // no common lines
    const SpecialRun s = run_special("smoker", special::Class::Smoker, -500, 6);
    std::printf("    smoker: %zu lines (%s, %s), %zu sounds, %zu loops\n", s.said.size(), s.said.size() > 0 ? s.said[0].c_str() : "-", s.said.size() > 1 ? s.said[1].c_str() : "-", s.sfx.size(), s.loops.size());
    // [Bin] it aims at once: the warning (on the voice channel) replaces the spawn's Alert.
    CHECK(!s.said.empty() && s.said[0] == "SmokerZombie.Warn");
    CHECK(has(s.sfx, "SmokerZombie.TongueAttack"));
    CHECK(has(s.sfx, "SmokerZombie.TongueHit"));
    CHECK(has(s.loops, "SmokerZombie.TongueFly"));
    const SpecialRun b = run_special("boomer", special::Class::Boomer, -250, 4);
    CHECK(has(b.loops, "BoomerZombie.Gurgle"));
    CHECK(has(b.said, "BoomerZombie.Warn"));
    CHECK(has(b.said, "Vomit.Use"));
}

// v0.59.1 [Bin] pain at most every 0.7 s: PainShort for bullets, Pain for fire; the death line.
TEST(special_pain_is_throttled_and_death_is_said) {
    if (!have_game()) return;
    Character& c = load_character("models/infected/spitter.mdl", "models/infected/anim_spitter.mdl");
    if (!c.ok) return;
    infected::Tuning t;
    infected::Agent a;
    const float from[3] = {0, 0, 0};
    CHECK(infected::spawn(&a, &c.rig, from, 0.f, 5, t));
    infected::make_special(&a, special::Class::Spitter, t);
    int pains = 0;
    for (int i = 0; i < 30; ++i) {  // 1 s of 1-damage hits every frame
        infected::damage(&a, 1.f, false, from, t, 2, true);
        if (a.say) {
            ++pains;
            CHECK(std::strcmp(a.say, "SpitterZombie.PainShort") == 0);
        }
        infected::consume_sounds(&a, false);
        a.pain_in -= 1.f / 30.f;
    }
    CHECK_EQ(pains, 2);
    a.pain_in = 0;
    infected::damage(&a, 1.f, false, from, t, 2, false);
    CHECK(a.say && std::strcmp(a.say, "SpitterZombie.Pain") == 0);
    infected::consume_sounds(&a, false);
    infected::damage(&a, 1000.f, false, from, t, 2, true);
    CHECK(a.say && std::strcmp(a.say, "SpitterZombie.Death") == 0);
}

TEST(smoker_tongue_drags_then_chokes) {
    if (!have_game()) return;
    const SpecialRun r = run_special("smoker", special::Class::Smoker, -450, 8);
    std::printf("    smoker: pinned %d (%.1f s), first %d last %d, damage %.0f\n", r.pinned, r.pin_time, int(r.first_pin),
                int(r.last_pin), r.damage);
    CHECK(r.pinned && r.first_pin == infected::Pin::Tongue);
    CHECK(r.last_pin == infected::Pin::Choke);  // the survivor does not move: choked where they stand
    CHECK(r.damage > 10.f);
}

TEST(boomer_and_spitter_use_their_attacks) {
    if (!have_game()) return;
    const SpecialRun b = run_special("boomer", special::Class::Boomer, -50, 6);
    const SpecialRun s = run_special("spitter", special::Class::Spitter, -450, 6);
    std::printf("    boomer: vomit steps %d; spitter: spits %d\n", b.shots, s.shots);
    CHECK(b.shots >= 30 && b.shots <= 50);  // [Bin] 1.5 s of spray at 30 steps a second
    CHECK(s.shots == 1);                    // one spit, then z_spit_interval
}

// v0.51.1 [Bin] the Witch's voice and pose by her anger: a survivor standing 200 units off
// (in the normal threat range, not hostile) raises it 0.2 a second.
TEST(witch_growls_and_poses_by_her_anger) {
    if (!have_game()) return;
    TestWorld& w = pen();
    Character& c = load_character("models/infected/witch.mdl", "models/infected/anim_witch.mdl");
    if (!c.ok) return;
    infected::Tuning t;
    infected::Agent a;
    const float start[3] = {0, 0, 0}, player[3] = {200, 0, 0};
    CHECK(infected::spawn(&a, &c.rig, start, 0.f, 11, t));
    infected::make_special(&a, special::Class::Witch, t);
    infected::Context ctx;
    ctx.world = &w.world;
    ctx.player = player;
    float low_at = -1, medium_at = -1, high_at = -1, pose_high_at = -1, rage_at = -1;
    for (int i = 0; i < 6 * 30 && rage_at < 0; ++i) {
        tick(&a, 1.f / 30.f, ctx, t);
        const float now = (i + 1) / 30.f;
        if (a.say && std::strcmp(a.say, "WitchZombie.GrowlLow") == 0 && low_at < 0) low_at = now;
        if (a.say && std::strcmp(a.say, "WitchZombie.GrowlMedium") == 0 && medium_at < 0) medium_at = now;
        if (a.say && std::strcmp(a.say, "WitchZombie.GrowlHigh") == 0 && high_at < 0) high_at = now;
        if (a.say && std::strcmp(a.say, "WitchZombie.Rage") == 0 && rage_at < 0) rage_at = now;
        if (std::strcmp(a.activity, "ACT_TERROR_WITCH_ANGRY_HIGH") == 0 && pose_high_at < 0) pose_high_at = now;
    }
    std::printf("    witch: GrowlLow %.2f s, GrowlMedium %.2f s, high pose %.2f s, GrowlHigh %.2f s, Rage %.2f s\n", low_at, medium_at,
                pose_high_at, high_at, rage_at);
    CHECK(low_at >= 0 && low_at < 0.2f);                       // the first growl at once
    CHECK(std::fabs(medium_at - 1.5f) < 0.1f);                 // anger 0.3, at once
    CHECK(std::fabs(pose_high_at - 2.7f) < 0.2f);              // anger 0.54
    CHECK(std::fabs(high_at - 3.f) < 0.1f);                    // anger 0.6, at once
    CHECK(std::fabs(rage_at - 5.f) < 0.15f && a.startled);     // anger 1: she attacks
}

// v0.51.2 [Bin] WitchAttack -> WitchKillIncapVictim: on her downed victim, RageBeforeKillingFrenzy
// and ACT_TERROR_WITCH_KILL_DISPLAY played through, then the kill loop with Scream and
// KillingFrenzy 1 s later.
TEST(witch_kills_her_downed_victim_in_order) {
    if (!have_game()) return;
    TestWorld& w = pen();
    Character& c = load_character("models/infected/witch.mdl", "models/infected/anim_witch.mdl");
    if (!c.ok) return;
    infected::Tuning t;
    infected::Agent a;
    const float start[3] = {0, 0, 0}, player[3] = {30, 0, 0};
    CHECK(infected::spawn(&a, &c.rig, start, 0.f, 11, t));
    infected::make_special(&a, special::Class::Witch, t);
    a.startled = true;
    infected::Context ctx;
    ctx.world = &w.world;
    ctx.player = player;
    ctx.player_down = true;
    float rage_at = -1, display_at = -1, loop_at = -1, scream_at = -1, frenzy_at = -1;
    for (int i = 0; i < 10 * 30 && frenzy_at < 0; ++i) {
        tick(&a, 1.f / 30.f, ctx, t);
        const float now = (i + 1) / 30.f;
        if (a.say && std::strcmp(a.say, "WitchZombie.RageBeforeKillingFrenzy") == 0 && rage_at < 0) rage_at = now;
        if (a.say && std::strcmp(a.say, "WitchZombie.Scream") == 0 && scream_at < 0) scream_at = now;
        if (a.say && std::strcmp(a.say, "WitchZombie.KillingFrenzy") == 0 && frenzy_at < 0) frenzy_at = now;
        if (std::strcmp(a.activity, "ACT_TERROR_WITCH_KILL_DISPLAY") == 0 && display_at < 0) display_at = now;
        if (std::strcmp(a.activity, "ACT_TERROR_WITCH_KILL_LOOP") == 0 && loop_at < 0) loop_at = now;
    }
    std::printf("    witch kill: rage %.2f, display %.2f, loop %.2f, scream %.2f, frenzy %.2f s\n", rage_at, display_at, loop_at, scream_at,
                frenzy_at);
    CHECK(rage_at >= 0 && display_at >= 0 && std::fabs(rage_at - display_at) < 0.05f);
    CHECK(loop_at > display_at && std::fabs(scream_at - loop_at) < 0.05f);
    CHECK(std::fabs(frenzy_at - loop_at - 1.f) < 0.1f);
}

// v0.51.3 [Bin] WitchAttack: she keeps running at a standing victim and swings ACT_TERROR_ATTACK
// as a gesture over the run; its hit events land.
TEST(witch_swings_over_her_run) {
    if (!have_game()) return;
    TestWorld& w = pen();
    Character& c = load_character("models/infected/witch.mdl", "models/infected/anim_witch.mdl");
    if (!c.ok) return;
    infected::Tuning t;
    infected::Agent a;
    const float start[3] = {0, 0, 0}, player[3] = {150, 0, 0};
    CHECK(infected::spawn(&a, &c.rig, start, 0.f, 11, t));
    infected::make_special(&a, special::Class::Witch, t);
    a.startled = true;
    infected::Context ctx;
    ctx.world = &w.world;
    ctx.player = player;
    int hits = 0;
    bool swung = false, stopped = false;
    for (int i = 0; i < 4 * 30; ++i) {
        tick(&a, 1.f / 30.f, ctx, t);
        swung = swung || a.anim.gesture_active();
        stopped = stopped || std::strcmp(a.activity, "ACT_TERROR_RUN_INTENSE") != 0;
        hits += a.hits_on_player;
        a.hits_on_player = 0;
    }
    std::printf("    witch swing: gesture %d, left the run %d, hits %d\n", swung, stopped, hits);
    CHECK(swung && !stopped && hits > 0);
}

// v0.51.3 [Bin] WitchWander: walking about at 35 on her wander clips; a survivor staying
// within 240 for 10 s gets growls by the time left, then ACT_TERROR_WITCH_WANDER_ACQUIRE and
// WitchZombie.Scream, then her attack.
TEST(wandering_witch_walks_then_attacks_who_stays_close) {
    if (!have_game()) return;
    TestWorld& w = pen();
    Character& c = load_character("models/infected/witch.mdl", "models/infected/anim_witch.mdl");
    if (!c.ok) return;
    infected::Tuning t;
    infected::Agent a;
    const float start[3] = {0, 0, 0}, far_away[3] = {5000, 0, 0}, close[3] = {200, 0, 0};
    CHECK(infected::spawn(&a, &c.rig, start, 0.f, 11, t));
    infected::make_special(&a, special::Class::Witch, t);
    a.wander = true;
    infected::Context ctx;
    ctx.world = &w.world;
    ctx.player = far_away;
    bool walked = false, despair = false;
    float top = 0;
    for (int i = 0; i < 8 * 30; ++i) {
        const float before[3] = {a.pos[0], a.pos[1], a.pos[2]};
        tick(&a, 1.f / 30.f, ctx, t);
        if (std::strcmp(a.activity, "ACT_TERROR_WITCH_WANDER_WALK") == 0) {
            walked = true;
            const float v = std::sqrt((a.pos[0] - before[0]) * (a.pos[0] - before[0]) + (a.pos[1] - before[1]) * (a.pos[1] - before[1])) * 30.f;
            if (v > top) top = v;
        }
        despair = despair || (a.say && std::strcmp(a.say, "WanderWitchZombie.Despair") == 0);
    }
    ctx.player = close;
    float low = -1, high = -1, scream = -1, attack = -1;
    for (int i = 0; i < 16 * 30 && attack < 0; ++i) {
        tick(&a, 1.f / 30.f, ctx, t);
        const float now = (i + 1) / 30.f;
        if (a.say && std::strcmp(a.say, "WitchZombie.GrowlLow") == 0 && low < 0) low = now;
        if (a.say && std::strcmp(a.say, "WitchZombie.GrowlHigh") == 0 && high < 0) high = now;
        if (a.say && std::strcmp(a.say, "WitchZombie.Scream") == 0 && scream < 0) scream = now;
        if (a.startled && attack < 0) attack = now;
    }
    std::printf("    wander: walked %d (top %.0f/s, nav %d), despair %d; close: GrowlLow %.2f, GrowlHigh %.2f, Scream %.2f, attack %.2f s\n",
                walked, top, ctx.nav != nullptr, despair, low, high, scream, attack);
    CHECK(despair);
    CHECK(!ctx.nav || (walked && top < 36.f));
    CHECK(low > 0 && low < 2.2f && high > 7.4f && high < 9.6f);
    CHECK(std::fabs(scream - 10.f) < 0.1f && attack > scream);
}

// v0.51.3 [Bin] mission lost: the Tank plays ACT_TERROR_HULK_VICTORY where it stands, a second
// Tank ACT_TERROR_HULK_VICTORY_B.
TEST(tanks_celebrate_a_lost_mission) {
    if (!have_game()) return;
    TestWorld& w = pen();
    Character& c = load_character("models/infected/hulk.mdl", "models/infected/anim_hulk.mdl");
    if (!c.ok) return;
    infected::Tuning t;
    infected::Agent a, b;
    const float s0[3] = {0, 0, 0}, s1[3] = {100, 0, 0}, player[3] = {300, 0, 0};
    CHECK(infected::spawn(&a, &c.rig, s0, 0.f, 11, t) && infected::spawn(&b, &c.rig, s1, 0.f, 12, t));
    infected::make_special(&a, special::Class::Tank, t);
    infected::make_special(&b, special::Class::Tank, t);
    infected::Context ctx;
    ctx.world = &w.world;
    ctx.player = player;
    ctx.player_down = true;
    a.victory = 1;
    b.victory = 2;
    const float before[3] = {a.pos[0], a.pos[1], a.pos[2]};
    for (int i = 0; i < 60; ++i) {
        tick(&a, 1.f / 30.f, ctx, t);
        tick(&b, 1.f / 30.f, ctx, t);
    }
    std::printf("    tanks: %s / %s, moved %.1f\n", a.activity, b.activity, std::fabs(a.pos[0] - before[0]));
    CHECK(std::strcmp(a.activity, "ACT_TERROR_HULK_VICTORY") == 0 && std::strcmp(b.activity, "ACT_TERROR_HULK_VICTORY_B") == 0);
    CHECK(std::fabs(a.pos[0] - before[0]) < 1.f && a.hits_on_player == 0);
}

// v1.0.1 his punch and his landing only add to a pose ([Data] anim_hulk): played on their own, he lay flat for their first
// and last frame. Through a fight and a jump down, his back is never level: how far up it points, 1 straight up.
TEST(the_tank_never_lies_flat) {
    if (!have_game()) return;
    TestWorld& w = pen();
    Character& c = load_character("models/infected/hulk.mdl", "models/infected/anim_hulk.mdl");
    if (!c.ok) return;
    const auto bone = [&](const char* name) {
        for (uint32_t b = 0; b < c.body.header->bones.count; ++b)
            if (!strcasecmp(c.body.str(c.body.bones[b].name), name)) return static_cast<int>(b);
        return -1;
    };
    const int pelvis = bone("ValveBiped.Bip01_Pelvis"), chest = bone("ValveBiped.Bip01_Spine2");
    CHECK(pelvis >= 0 && chest >= 0);
    infected::Tuning t;
    std::vector<float> m;
    for (const bool jumps : {false, true}) {
        infected::Agent a;
        const float start[3] = {jumps ? 300.f : 0.f, jumps ? -300.f : 0.f, jumps ? 240.f : 0.f}, player[3] = {-200, jumps ? -300.f : 0.f, 0};
        CHECK(infected::spawn(&a, &c.rig, start, 180.f, 11, t));
        infected::make_special(&a, special::Class::Tank, t);
        infected::Context ctx;
        ctx.world = &w.world;
        ctx.player = player;
        float least = 1.f, when = 0, step = 0, was = 1.f;
        int punches = 0, landed = 0, falling = 0;
        for (int i = 0; i < 12 * 30; ++i) {
            const infected::Phase phase = a.phase;
            const bool ground = a.on_ground;
            tick(&a, 1.f / 30.f, ctx, t);
            punches += a.phase == infected::Phase::Punch && phase != a.phase;
            falling += !a.on_ground;
            landed += a.on_ground && !ground;
            anim::Pose p;
            a.anim.pose(&p);
            const float at[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
            float skin[128 * 12];
            anim::skin_matrices(c.body, p, at, skin);
            const float* b = anim::default_scratch().world;
            const float d[3] = {b[chest * 12 + 3] - b[pelvis * 12 + 3], b[chest * 12 + 7] - b[pelvis * 12 + 7], b[chest * 12 + 11] - b[pelvis * 12 + 11]};
            const float up = d[2] / std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            if (up < least) least = up, when = static_cast<float>(i) / 30.f;
            if (i) step = std::fmax(step, std::fabs(up - was));
            was = up;
        }
        std::printf("    tank %s: %d punches, fell %d frames, landed %d times; his back is lowest at %.2f s: %.2f up, changes by at most %.2f a frame\n",
                    jumps ? "jumping down" : "fighting", punches, falling, landed, when, least, step);
        CHECK(punches > 1 && (!jumps || landed > 0));
        CHECK(least > 0.25f && step < 0.35f);
    }
}

// v0.51.2 [Bin] the Tank's voice: Yell on first sight, then Yell every 4-6 s while alert.
TEST(tank_yells_on_sight_then_every_few_seconds) {
    if (!have_game()) return;
    TestWorld& w = pen();
    Character& c = load_character("models/infected/hulk.mdl", "models/infected/anim_hulk.mdl");
    if (!c.ok) return;
    infected::Tuning t;
    infected::Agent a;
    const float start[3] = {0, 0, 0}, player[3] = {400, 0, 0};
    CHECK(infected::spawn(&a, &c.rig, start, 0.f, 11, t));
    infected::make_special(&a, special::Class::Tank, t);
    infected::Context ctx;
    ctx.world = &w.world;
    ctx.player = player;
    float yells[8];
    int n = 0, other = 0;
    for (int i = 0; i < 16 * 30; ++i) {
        tick(&a, 1.f / 30.f, ctx, t);
        if (!a.say) continue;
        if (std::strcmp(a.say, "HulkZombie.Yell") == 0 && n < 8) yells[n++] = (i + 1) / 30.f;
        else if (std::strcmp(a.say, "HulkZombie.Yell") != 0) ++other;
    }
    std::printf("    tank: %d yells, first %.2f s, other lines %d\n", n, n ? yells[0] : -1.f, other);
    CHECK(n >= 3 && yells[0] < 0.3f);
    CHECK(other == 0);
    for (int k = 1; k < n; ++k) CHECK(yells[k] - yells[k - 1] >= (k == 1 ? 2.95f : 3.95f) && yells[k] - yells[k - 1] <= 6.05f);
}

// v1.0.6 [Data] his clips' own moments: he bends down, has the rock in his hands, and lets go of it at the end of the swing.
TEST(a_tank_lifts_the_rock_before_he_throws_it) {
    if (!have_game()) return;
    TestWorld& w = pen();
    Character& c = load_character("models/infected/hulk.mdl", "models/infected/anim_hulk.mdl");
    if (!c.ok) return;
    infected::Tuning t;
    for (uint32_t seed = 11; seed < 17; ++seed) {
        infected::Agent a;
        const float start[3] = {0, 0, 0}, player[3] = {400, 0, 0};
        CHECK(infected::spawn(&a, &c.rig, start, 0.f, seed, t));
        infected::make_special(&a, special::Class::Tank, t);
        infected::Context ctx;
        ctx.world = &w.world;
        ctx.player = player;
        float starts = -1, lifts = -1, goes = -1, again = -1;
        int thrown = 0, dust = 0;
        for (int i = 0; i < 12 * 30 && again < 0; ++i) {
            const float s = (i + 1) / 30.f;
            const bool was = a.phase == infected::Phase::Throw;
            a.pos[0] = 0;  // he stays far enough away
            tick(&a, 1.f / 30.f, ctx, t);
            const bool is = a.phase == infected::Phase::Throw;
            if (is && !was) (starts < 0 ? starts : again) = s;
            if (is && lifts < 0 && infected::holds_rock(a)) lifts = s;
            if (again < 0) dust += a.clip_fx_n;
            a.clip_fx_n = 0;
            if (!(a.shots & 16)) continue;
            ++thrown;
            goes = s;
            CHECK(!infected::holds_rock(a));
            CHECK_NEAR(a.rock_at[0], 400.f, 1.f);
            CHECK(a.rock_at[2] > 36.f);
        }
        std::printf("    seed %u: starts at %.2f s, in his hands %.2f s later, away %.2f s later, the next after %.2f s\n", seed, starts, lifts - starts, goes - starts, again - starts);
        CHECK(starts >= 0 && thrown == 1);
        CHECK(lifts - starts > 0.7f && lifts - starts < 1.2f);   // [Data] 0.31 to 0.33 of about 3 s
        CHECK(goes - starts > 1.9f && goes - starts < 2.9f);     // 0.78 to 0.88
        CHECK_EQ(dust, 2);                                       // from the ground, at both hands
        CHECK_NEAR(again - starts, 8.f, 0.2f);                   // tank_throw_min_interval
        // One who is down he does not throw at.
        ctx.player_down = true;
        infected::Agent b;
        CHECK(infected::spawn(&b, &c.rig, start, 0.f, seed, t));
        infected::make_special(&b, special::Class::Tank, t);
        for (int i = 0; i < 60; ++i) {
            b.pos[0] = 0;
            tick(&b, 1.f / 30.f, ctx, t);
            CHECK(b.phase != infected::Phase::Throw);
        }
    }
}

TEST(jockey_rides_and_charger_carries_then_pounds) {
    if (!have_game()) return;
    const SpecialRun j = run_special("jockey", special::Class::Jockey, -100, 6);
    const SpecialRun c = run_special("charger", special::Class::Charger, -250, 8);
    std::printf("    jockey: pinned %d, damage %.0f; charger: first %d last %d, damage %.0f\n", j.pinned, j.damage, int(c.first_pin),
                int(c.last_pin), c.damage);
    CHECK(j.pinned && j.first_pin == infected::Pin::Ride);
    CHECK(j.damage >= 4.f);
    CHECK(c.first_pin == infected::Pin::Carry && c.last_pin == infected::Pin::Pound);
    CHECK(c.damage >= 15.f);
}

// v1.1.0 infected that a player is: they stay where the player has them, claw who is in reach and in front, and an
// ability goes the way the player looks, moves the body by itself, and takes hold of whoever it meets.
TEST(infected_that_a_player_is) {
    if (!have_game()) return;
    TestWorld& w = pen();
    const float dt = 1.f / 30.f;
    struct Case { const char* name; special::Class cls; float from, pitch; infected::Pin pin; };
    for (const Case& k : {Case{"hunter", special::Class::Hunter, -100.f, -12.f, infected::Pin::Pounce}, Case{"jockey", special::Class::Jockey, 60.f, -8.f, infected::Pin::Ride},
                          Case{"charger", special::Class::Charger, -200.f, 0.f, infected::Pin::Carry}, Case{"smoker", special::Class::Smoker, -200.f, 0.f, infected::Pin::Tongue}}) {
        const std::string mdl = std::string("models/infected/") + k.name + ".mdl", lib = std::string("models/infected/anim_") + k.name + ".mdl";
        Character& c = load_character(mdl.c_str(), lib.c_str());
        if (!c.ok) continue;
        infected::Tuning t;
        t.ambient_chance = 0;
        infected::Agent a;
        const float start[3] = {k.from, 0, 0}, player[3] = {200, 0, 0};
        CHECK(infected::spawn(&a, &c.rig, start, 0.f, 11, t));
        infected::make_special(&a, k.cls, t);
        a.driver = 1;
        infected::Context ctx;
        ctx.world = &w.world;
        ctx.player = player;
        infected::Context::Body team[1];
        std::memcpy(team[0].feet, player, sizeof team[0].feet);
        team[0].up = team[0].alive = true;
        ctx.team = team;
        ctx.team_n = 1;
        infected::Drive d;
        std::memcpy(d.pos, start, sizeof d.pos);
        d.pitch = k.pitch;
        // Nothing pressed: it stays, however near the survivor is.
        for (int i = 0; i < 60; ++i) {
            d.low = k.cls == special::Class::Hunter && i > 10;
            infected::drive(&a, dt, d, ctx, t);
            CHECK(a.state != infected::State::Ability);
            CHECK(std::hypot(a.pos[0] - d.pos[0], a.pos[1] - d.pos[1]) < 0.01f);
        }
        CHECK(infected::ready(a, t));
        float seconds = 0, far = 0;
        bool moved = false;
        d.attack = true;
        for (int i = 0; i < 150 && a.pin == infected::Pin::None; ++i, seconds += dt) {
            infected::drive(&a, dt, d, ctx, t);
            d.attack = false;
            if (infected::drives_itself(a)) std::memcpy(d.pos, a.pos, sizeof d.pos), moved = true;
            far = std::fmax(far, a.pos[0]);
        }
        std::printf("    a player's %s: held them after %.1f s, from %.0f to %.0f (pin %d)\n", k.name, seconds, k.from, far, int(a.pin));
        CHECK(a.pin == k.pin);
        CHECK(a.victim == -1);
        CHECK(moved || k.cls == special::Class::Smoker);
    }
}

// v1.1.0 [Bin] CLunge 0x10365030, 0x10365620: a Hunter that met a wall in its flight leaps again, away from it, for half a second.
TEST(a_players_hunter_leaps_off_a_wall) {
    if (!have_game()) return;
    TestWorld& w = pen();
    Character& c = load_character("models/infected/hunter.mdl", "models/infected/anim_hunter.mdl");
    if (!c.ok) return;
    infected::Tuning t;
    for (const int look : {0, 1, 2}) {  // away from the wall; into it; away, but too late
        infected::Agent a;
        const float start[3] = {-200, 0, 0};
        CHECK(infected::spawn(&a, &c.rig, start, 0.f, 11, t));
        infected::make_special(&a, special::Class::Hunter, t);
        a.driver = 1;
        infected::Context ctx;
        ctx.world = &w.world;
        const float far_off[3] = {0, 0, 2000};
        ctx.player = far_off;
        infected::Drive d;
        std::memcpy(d.pos, start, sizeof d.pos);
        d.yaw = 180.f, d.pitch = -30.f, d.low = true;  // the pen's wall at x -512
        const float dt = 1.f / 60.f;
        for (int i = 0; i < 90; ++i) infected::drive(&a, dt, d, ctx, t);
        d.attack = true;
        infected::drive(&a, dt, d, ctx, t);
        d.attack = false;
        int met = 0;
        for (; met < 120 && a.wall_for <= 0; ++met) infected::drive(&a, dt, d, ctx, t);
        CHECK(a.wall_for > 0.f && a.phase == infected::Phase::Fly);
        const float at = a.pos[0];
        if (look != 1) d.yaw = 0.f;
        for (int i = 0; look == 2 && i < 33; ++i) infected::drive(&a, dt, d, ctx, t);
        d.attack = true;
        infected::drive(&a, dt, d, ctx, t);
        d.attack = false;
        const float vx = a.fly[0];
        for (int i = 0; i < 20; ++i) infected::drive(&a, dt, d, ctx, t);
        std::printf("    a Hunter at the wall after %d steps, x %.0f; look %d: speed %.0f, 20 steps on x %.0f\n", met, at, look, vx, a.pos[0]);
        if (look == 0) CHECK(vx > 400.f && a.pos[0] > at + 80.f);
        else CHECK(a.pos[0] < at + 20.f);
    }
}

TEST(a_players_claws_reach_who_is_in_front) {
    if (!have_game()) return;
    TestWorld& w = pen();
    Character& c = load_character("models/infected/boomer.mdl", "models/infected/anim_boomer.mdl");
    if (!c.ok) return;
    infected::Tuning t;
    t.ambient_chance = 0;
    for (const bool behind : {false, true}) {
        infected::Agent a;
        const float start[3] = {0, 0, 0}, player[3] = {45, 0, 0};
        CHECK(infected::spawn(&a, &c.rig, start, behind ? 180.f : 0.f, 11, t));
        infected::make_special(&a, special::Class::Boomer, t);
        a.driver = 1;
        infected::Context ctx;
        ctx.world = &w.world;
        ctx.player = player;
        infected::Context::Body team[1];
        std::memcpy(team[0].feet, player, sizeof team[0].feet);
        team[0].up = team[0].alive = true;
        ctx.team = team;
        ctx.team_n = 1;
        infected::Drive d;
        d.yaw = behind ? 180.f : 0.f;
        int hits = 0;
        for (int i = 0; i < 90; ++i) {
            d.attack2 = true;
            infected::drive(&a, 1.f / 30.f, d, ctx, t);
            hits += a.claw_at == -1 ? a.hits_on_player : 0;
            a.hits_on_player = 0;  // (the crowd takes them)
        }
        std::printf("    claws in 3 s, the survivor %s: %d hits\n", behind ? "behind" : "in front", hits);
        CHECK(behind ? hits == 0 : hits >= 2 && hits <= 4);
    }
}

// v0.66.1 the Charger ([Bin] docs/SPEC_infected_behaviour.md section 8): whole charges at a team whose
// bodies are moved as the app moves them (game/held.h).
namespace {
TestWorld& runway() {  // a floor 5120 long inside the same walls
    static TestWorld tw;
    static bool built = [] {
        std::string s = "world { \"id\" \"1\" \"classname\" \"worldspawn\"\n";
        s += box(2, -512, -512, -64, 4608, 512, 0);
        s += box(3, -544, -512, 0, -512, 512, 256);
        s += box(4, 4608, -512, 0, 4640, 512, 256);
        s += "}\n";
        return build_world(s, tw);
    }();
    (void)built;
    return tw;
}

struct Charge {
    using P = infected::Pin;
    infected::Tuning t;
    infected::Agent a;
    infected::Context ctx;
    infected::Context::Body team[3];
    std::vector<infected::Agent::Struck> struck;
    float now = 0, damage = 0;
    float grabbed = -1, slammed = -1, pounding = -1, began = -1, reacted = -1;  // when each began
    float away = 0;      // how far from its target it was when it made up its mind
    float rolled = 0, from_speed = 0;  // how far it still went until it charged, and its speed then
    int crashes = 0, reels = 0;
    bool ok = false;

    Charge(TestWorld& w, float x, std::vector<std::vector<float>> at) {
        Character& c = load_character("models/infected/charger.mdl", "models/infected/anim_charger.mdl");
        const float start[3] = {x, 0, 0};
        t.ambient_chance = 0;
        if (!c.ok || !infected::spawn(&a, &c.rig, start, 0.f, 11, t)) return;
        infected::make_special(&a, special::Class::Charger, t);
        for (size_t k = 0; k < at.size(); ++k) {
            team[k].feet[0] = at[k][0];
            team[k].feet[1] = at[k][1];
            team[k].up = true;
        }
        ctx.world = &w.world;
        ctx.player = team[0].feet;
        ctx.team = team;
        ctx.team_n = static_cast<int>(at.size());
        ok = true;
    }
    float apart() const {
        const float* f = team[a.victim + 1].feet;
        return std::sqrt((f[0] - a.pos[0]) * (f[0] - a.pos[0]) + (f[1] - a.pos[1]) * (f[1] - a.pos[1]) + (f[2] - a.pos[2]) * (f[2] - a.pos[2]));
    }
    void step() {
        const float dt = 1.f / 30.f;
        const P was = a.pin;
        const infected::State state = a.state;
        const infected::Phase phase = a.phase;
        now += dt;
        tick(&a, dt, ctx, t);
        if (a.state == infected::State::Ability && state != infected::State::Ability) {
            began = now;
            away = std::hypot(team[0].feet[0] - a.pos[0], team[0].feet[1] - a.pos[1]);
        }
        if (a.phase == infected::Phase::Windup || reacted == now) {
            rolled = away - std::hypot(team[0].feet[0] - a.pos[0], team[0].feet[1] - a.pos[1]);
            from_speed = std::hypot(a.fly[0], a.fly[1]);
        }
        if (a.phase == infected::Phase::Fly && phase != infected::Phase::Fly) reacted = now;
        if (a.state == infected::State::Shoved && state != infected::State::Shoved) ++reels;
        for (int k = 0; k < a.struck_n; ++k) struck.push_back(a.struck[k]);
        crashes += a.crashed;
        damage += a.pin_damage;
        infected::consume_sounds(&a, false);
        if (a.pin != was) (a.pin == P::Carry ? grabbed : a.pin == P::Slam ? slammed : pounding) = now;
        if (held::together(a.pin, a.pin_t, a.slam_carried)) held::draw_in(a.pin, a.pin_t, a.pos, dt, team[a.victim + 1].feet);
    }
};

// Every bone of a body in the world, standing at `at` and facing `yaw`.
void bones_of(const Character& c, const anim::Animator& an, const float at[3], float yaw, std::vector<float>& out) {
    anim::Pose p;
    an.pose(&p);
    const float r = yaw * 3.14159265f / 180.f;
    const float m[12] = {std::cos(r), -std::sin(r), 0, at[0], std::sin(r), std::cos(r), 0, at[1], 0, 0, 1, at[2]};
    out.resize(c.body.header->bones.count * 12);
    for (uint32_t b = 0; b < c.body.header->bones.count; ++b) {
        float l[12];
        anim::quat_to_matrix(p.rot + 4 * b, p.pos + 3 * b, l);
        const int up = c.body.bones[b].parent;
        anim::mul34(up < 0 ? m : &out[static_cast<size_t>(up) * 12], l, &out[b * 12]);
    }
}
int bone_of(const Character& c, const char* name) {
    for (uint32_t b = 0; b < c.body.header->bones.count; ++b)
        if (!strcasecmp(c.body.str(c.body.bones[b].name), name)) return static_cast<int>(b);
    return -1;
}
}  // namespace

TEST(a_charger_and_the_survivor_it_holds_are_in_one_place) {
    if (!have_game()) return;
    Charge c(runway(), -250, {{200, 6}});
    CHECK(c.ok);
    if (!c.ok) return;
    using P = infected::Pin;
    float yaw = 0, apart = 0;
    for (int i = 0; i < 30 * 12; ++i) {
        const float before = c.grabbed;
        c.step();
        if (before < 0 && c.grabbed > 0) yaw = c.a.yaw_deg;
        if ((c.a.pin == P::Carry && c.a.pin_t > 0.2f) || c.a.pin == P::Slam || c.a.pin == P::Pound) {
            apart = std::max(apart, c.apart());
            CHECK_EQ(c.a.yaw_deg, yaw);  // it never turns with someone in its grip
        }
    }
    std::printf("    made up its mind %.0f away, ran %.2f s later, grabbed at %.2f, slammed at %.2f, pounding from %.2f; %.3f apart at most; %.0f damage\n",
                c.away, c.reacted - c.began, c.grabbed, c.slammed, c.pounding, apart, c.damage);
    CHECK(c.reacted - c.began >= 0.09f && c.reacted - c.began <= 0.37f);
    std::printf("    it rolled %.0f units while it reacted, and charged from %.0f a second\n", c.rolled, c.from_speed);
    CHECK(c.rolled > 15.f && c.rolled < 65.f && c.from_speed > 30.f && c.from_speed < c.t.sp.speed[static_cast<int>(special::Class::Charger)]);
    CHECK(c.struck.size() == 2 && c.struck[0].kind == infected::Agent::Struck::Grabbed && c.struck[1].kind == infected::Agent::Struck::Slammed);
    CHECK(!c.a.wall_slam && c.a.slam_carried && !c.struck.back().drop);
    CHECK_NEAR(c.slammed - c.reacted, c.t.sp.charge_duration, 0.05f);
    CHECK_NEAR(c.pounding - c.slammed, 1.f, 0.05f);
    CHECK(apart < 0.01f);
    CHECK_EQ(std::strcmp(c.a.activity, "ACT_TERROR_CHARGER_POUND_DOWN"), 0);
    const float blows = c.damage / c.t.sp.pound_damage, secs = c.now - c.pounding;
    CHECK(blows == std::floor(blows) && std::fabs(blows - secs / 1.6f) <= 1.f);  // [Data] one in each clip of 1.6 s
    infected::release(&c.a, false, c.t);
    CHECK_NEAR(c.a.cooldown, 0.2f, 1e-4f);  // [Bin] after a pounding it may charge again at once
}

// The report this began with: "the charger model is nowhere near the survivor slamming them up and down".
TEST(the_chargers_hand_is_on_the_survivor_all_the_while) {
    if (!have_game()) return;
    Character& ch = load_character("models/infected/charger.mdl", "models/infected/anim_charger.mdl");
    Character& su = load_character("models/survivors/survivor_mechanic.mdl", "models/survivors/anim_mechanic.mdl");
    CHECK(ch.ok && su.ok);
    if (!ch.ok || !su.ok) return;
    const int hands[2] = {bone_of(ch, "bip_middle_0_R"), bone_of(ch, "bip_hand_L")};
    CHECK(hands[0] >= 0 && hands[1] >= 0);
    Charge c(runway(), -250, {{200, 6}});
    c.team[0].character = 3;
    using P = infected::Pin;
    anim::Animator an;
    an.reset(&su.rig);
    uint32_t rng = 1;
    float sum[2] = {0, 0}, most[2] = {0, 0};
    int n[2] = {0, 0};
    std::string playing;
    float run_speed = 0;
    for (int i = 0; i < 30 * 12; ++i) {
        c.step();
        if (c.a.phase == infected::Phase::Fly) run_speed = c.a.anim.ground_speed();
        const bool carry = c.a.pin == P::Carry, pound = c.a.pin == P::Pound;
        if (!carry && !pound) continue;
        const char* act = carry ? "ACT_TERROR_CARRIED" : held::pounded_clip(c.a.pound, false);
        if (playing != act) {
            playing = act;
            an.play(anim::select_weighted(su.rig, act, &rng));
        }
        an.advance(1.f / 30.f, nullptr);
        an.set_cycle(c.a.anim.cycle());
        if (c.a.pin_t < 0.5f) continue;  // both have blended into their clips
        std::vector<float> mine, its;
        bones_of(ch, c.a.anim, c.a.pos, c.a.yaw_deg, mine);
        bones_of(su, an, c.team[0].feet, c.a.yaw_deg + 180.f, its);
        float best = 1e9f;
        for (size_t b = 0; b * 12 < its.size(); ++b)
            for (int hand : hands) best = std::min(best, std::hypot(mine[hand * 12 + 3] - its[b * 12 + 3], mine[hand * 12 + 7] - its[b * 12 + 7], mine[hand * 12 + 11] - its[b * 12 + 11]));
        sum[pound] += best;
        most[pound] = std::max(most[pound], best);
        ++n[pound];
    }
    std::printf("    hand to the nearest bone: carried %.1f on average, %.1f at most; pounded %.1f, %.1f\n", sum[0] / n[0], most[0], sum[1] / n[1], most[1]);
    CHECK(n[0] > 10 && n[1] > 60);
    // [Data] the clips' own: joint to joint, the running Charger's arm sways up to 17 from the ribs.
    CHECK(sum[0] / n[0] < 12.f && most[0] < 18.f);
    std::printf("    the charge's clip runs %.0f units a second by itself\n", run_speed);
    CHECK(std::fabs(run_speed - c.t.sp.charge_max_speed) < 50.f);
    CHECK(sum[1] / n[1] < 12.f && most[1] < 16.f);
}

TEST(a_charge_throws_aside_whoever_else_is_in_its_way) {
    if (!have_game()) return;
    Charge c(runway(), -250, {{150, 0}, {500, 10}, {800, 300}});
    if (!c.ok) return;
    for (int i = 0; i < 30 * 5; ++i) c.step();
    using K = infected::Agent::Struck;
    CHECK_EQ(c.struck.size(), size_t{3});
    if (c.struck.size() != 3) return;
    CHECK(c.struck[0].kind == K::Grabbed && c.struck[0].slot == 0);
    CHECK(c.struck[1].kind == K::Flung && c.struck[1].slot == 1);
    CHECK(c.struck[2].kind == K::Slammed && c.struck[2].slot == 0);
    std::printf("    thrown aside with %.2f of the force along (%.2f %.2f)\n", c.struck[1].share, c.struck[1].dir[0], c.struck[1].dir[1]);
    CHECK(c.struck[1].share >= 0.5f && c.struck[1].share <= 1.f);
    CHECK(c.struck[1].dir[0] > 0.99f);
}

TEST(a_charger_that_meets_nobody_runs_into_the_wall_and_staggers) {
    if (!have_game()) return;
    Charge c(pen(), -300, {{150, 0}});
    if (!c.ok) return;
    for (int i = 0; i < 30 * 5 && c.reacted < 0; ++i) c.step();
    CHECK(c.reacted > 0);
    c.team[0].feet[1] = 300;  // out of its way
    float x = 0;
    for (int i = 0; i < 30 * 3; ++i) {
        c.step();
        if (c.crashes && x == 0) x = c.a.pos[0];
    }
    std::printf("    into the wall at x %.0f; %d crash, staggered %d time\n", x, c.crashes, c.reels);
    CHECK(c.struck.empty() && c.crashes == 1 && c.reels == 1);
    CHECK(x > 512.f - 45.f && x < 512.f);
    CHECK(c.a.pos[0] < x - 20.f);     // thrown back
    CHECK(c.a.cooldown > 8.f);        // [Bin] z_charge_interval 12
}

TEST(a_survivor_with_a_wall_behind_it_is_slammed_at_once) {
    if (!have_game()) return;
    Charge c(pen(), -200, {{480, 0}});
    if (!c.ok) return;
    using P = infected::Pin;
    float late = 1e9f;
    for (int i = 0; i < 30 * 8; ++i) {
        c.step();
        if (c.a.pin == P::Pound && c.a.pin_t > 1.f) late = std::min(late, c.apart());
    }
    std::printf("    slammed at %.2f, pounding from %.2f, %.3f apart a second later\n", c.slammed, c.pounding, late);
    CHECK(c.struck.size() == 1 && c.struck[0].kind == infected::Agent::Struck::Slammed && c.grabbed < 0);
    CHECK(c.a.wall_slam && !c.a.slam_carried);
    CHECK_NEAR(c.pounding - c.slammed, 0.75f, 0.05f);
    CHECK(late < 0.1f);
}

TEST(a_charger_charges_from_72_to_937_units_away) {
    if (!have_game()) return;
    Charge far(runway(), -400, {{900, 0}});
    for (int i = 0; i < 30 * 20 && far.began < 0; ++i) far.step();
    Charge near(runway(), 0, {{66, 0}});
    for (int i = 0; i < 30 * 3; ++i) near.step();
    Charge high(runway(), 0, {{400, 0}});
    high.team[0].feet[2] = 130;
    for (int i = 0; i < 30 * 1; ++i) high.step();
    std::printf("    from afar it charges at %.0f units\n", far.away);
    CHECK(far.began > 0 && far.away <= 937.5f && far.away > 900.f);
    CHECK(near.began < 0);
    CHECK(high.began < 0);
}

TEST(climb_clips_carry_their_rise_in_the_root_motion) {
    if (!have_game() || !commons().ok) return;
    const anim::Rig& rig = commons().rig;
    for (int h : {24, 72, 168}) {
        char name[48];
        std::snprintf(name, sizeof name, "ACT_TERROR_CLIMB_%d_FROM_STAND", h);
        uint32_t rng = 3;
        const anim::SeqRef s = anim::select_weighted(rig, name, &rng);
        CHECK(s.valid());
        float mid[3], end[3];
        CHECK(anim::root_motion(rig, s, 0.4f, mid, end));
        std::printf("    %s: ends at (%.0f %.0f %.0f), at 40%% (%.0f %.0f %.0f)\n", name, end[0], end[1], end[2], mid[0], mid[1], mid[2]);
        CHECK(std::fabs(end[2] - h) < 0.5f);       // on top of the ledge
        CHECK(end[0] > 30.f);                      // and onto it
        CHECK(mid[2] > 0.5f * h);                  // rising first
    }
}

TEST(infected_climb_onto_the_crate_the_player_stands_on) {
    if (!have_game()) return;
    TestWorld& w = pen();
    for (Character* c : {&commons()}) {
        if (!c->ok) continue;
        infected::Tuning t;
        t.ambient_chance = 0;
        infected::Agent a;
        const float start[3] = {300, 0, 0};
        CHECK(infected::spawn(&a, &c->rig, start, -90.f, 21, t));
        infected::rush(&a, t);  // one of a mob
        const float player[3] = {300, -300, 64};  // on the 64-unit crate (200..400, -400..-200)
        infected::Context ctx;
        ctx.world = &w.world;
        static NavMaker nav;  // the floor round the crate, and its top
        if (!nav.mesh.ok()) {
            const int floor = nav.area(-500, -200, 500, 500), west = nav.area(-500, -500, 200, -200), top = nav.area(200, -400, 400, -200, 64);
            nav.link(floor, west);
            nav.link(floor, top);
            nav.build();
        }
        ctx.nav = &nav.mesh;
        ctx.player = player;
        bool climbed = false, attacked = false;
        float when = -1;
        for (int i = 0; i < 30 * 20 && !attacked; ++i) {
            tick(&a, 1.f / 30.f, ctx, t);
            climbed = climbed || a.mind.climbs > 0;
            if (a.state == infected::State::Attack) {
                attacked = true;
                when = i / 30.f;
            }
        }
        std::printf("    %s: climbed %d, attacking after %.1f s at (%.0f %.0f %.0f)\n", c == &hunter() ? "hunter" : "common", climbed,
                    when, a.pos[0], a.pos[1], a.pos[2]);
        CHECK(climbed && attacked);
        CHECK(std::fabs(a.pos[2] - 64.f) < 1.f);
    }
}

TEST(infected_squeeze_through_a_gap_narrower_than_their_line) {
    if (!have_game() || !commons().ok) return;
    // Two 200-unit blocks (too tall to climb) leave a 36-unit gap at x = 0; the player stands
    // beyond it, off-centre, so the straight line clips the right-hand block's corner.
    static TestWorld tw;
    static bool built = [] {
        std::string s = "world { \"id\" \"1\" \"classname\" \"worldspawn\"\n";
        s += box(2, -512, -512, -64, 512, 512, 0);
        s += box(3, -300, -20, 0, -18, 20, 200);
        s += box(4, 18, -20, 0, 300, 20, 200);
        s += "}\n";
        return build_world(s, tw);
    }();
    CHECK(built);
    infected::Tuning t;
    t.ambient_chance = 0;
    infected::Agent a;
    const float start[3] = {12, -150, 0}, player[3] = {16, 150, 0};
    CHECK(infected::spawn(&a, &commons().rig, start, 90.f, 4, t));
    infected::rush(&a, t);  // one of a mob
    infected::Context ctx;
    ctx.world = &tw.world;
    static NavMaker nav;
    const int south = nav.area(-300, -300, 300, -20), gap = nav.area(-18, -20, 18, 20), north = nav.area(-300, 20, 300, 300);
    nav.link(south, gap);
    nav.link(gap, north);
    nav.build();
    ctx.nav = &nav.mesh;
    ctx.player = player;
    bool attacked = false;
    float when = -1;
    for (int i = 0; i < 30 * 12 && !attacked; ++i) {
        tick(&a, 1.f / 30.f, ctx, t);
        if (a.state == infected::State::Attack) {
            attacked = true;
            when = i / 30.f;
        }
        CHECK(!(std::fabs(a.pos[1]) < 20.f + t.hull_radius - 0.5f && std::fabs(a.pos[0]) > 18.f - t.hull_radius + 0.5f));
    }
    std::printf("    through the gap and attacking after %.1f s, at (%.0f %.0f)\n", when, a.pos[0], a.pos[1]);
    CHECK(attacked && a.pos[1] > 20.f);
}

// v0.66.6 [Bin] ChaseVictim::OnContact: a common after somebody covered in bile pushes another survivor out of its
// way and stays after the one it wanted; after anybody else, it goes for the one it ran into.
TEST(a_common_runs_others_aside_on_its_way_to_one_covered_in_bile) {
    if (!have_game() || !commons().ok) return;
    static TestWorld w;
    static bool built = [] {
        std::string m = "world { \"id\" \"1\" \"classname\" \"worldspawn\"\n";
        m += box(2, -512, -512, -64, 512, 512, 0);
        m += "}\n";
        return build_world(m, w);
    }();
    CHECK(built);
    static NavMaker nav;
    static const int floor = nav.area(-500, -500, 500, 500);
    nav.build();
    CHECK(floor >= 0);
    for (const bool biled : {true, false}) {
        infected::Tuning t;
        t.ambient_chance = 0;
        infected::Agent a;
        const float start[3] = {-300, 0, 0};
        CHECK(infected::spawn(&a, &commons().rig, start, 0.f, 4, t));
        infected::Context ctx;
        ctx.world = &w.world;
        ctx.nav = &nav.mesh;
        infected::Context::Body team[2];
        const float at[2][3] = {{250, 0, 0}, {-100, 4, 0}};
        for (int k = 0; k < 2; ++k) {
            std::memcpy(team[k].feet, at[k], sizeof at[k]);
            team[k].up = team[k].alive = true;
        }
        team[0].biled = biled;
        ctx.team = team;
        ctx.team_n = 2;
        ctx.player = team[0].feet;
        tick(&a, 1.f / 30.f, ctx, t);
        cmind::attack(&a, cmind::Prey::survivor(0), t);
        int pushed = 0;
        bool kept = true, met = false;
        float dir[3] = {0, 0, 0};
        for (int i = 0; i < 30 * 4 && !met; ++i) {
            tick(&a, 1.f / 30.f, ctx, t);
            if (a.mind.push.slot >= 0) {
                CHECK_EQ(int(a.mind.push.slot), 1);
                std::memcpy(dir, a.mind.push.dir, sizeof dir);
                a.mind.push.slot = -1;
                ++pushed;
                for (int k = 0; k < cmind::kActions; ++k)
                    if (a.mind.act[k].act == cmind::Act::Attack) kept &= a.mind.act[k].s.prey == cmind::Prey::survivor(0);
                team[1].feet[1] = 200.f;  // it goes aside
            }
            for (int k = 0; k < cmind::kActions && !biled; ++k)
                met |= a.mind.act[k].act == cmind::Act::Attack && a.mind.act[k].s.prey == cmind::Prey::survivor(1);
        }
        std::printf("    biled %d: %d pushes (%.0f %.0f %.0f), stays after its victim %d, takes the other %d; at (%.0f %.0f)\n", biled, pushed,
                    dir[0], dir[1], dir[2], kept, met, a.pos[0], a.pos[1]);
        if (biled) CHECK(pushed > 0 && kept && dir[0] > 0 && dir[2] > 0);
        else CHECK(pushed == 0 && met);
    }
}

// v0.65.0 [Bin] what stands in an infected's way (game/obstacle.h). A wall with a hole, the hole
// closed by a brush entity: a closed door, a pane of glass, a wooden gate.
namespace {
struct Gate {
    TestWorld tw;
    obst::Obstacle o;
    float health = 0;
    int common = 0, burst = 0, run = 0, claw = 0, charge = 0, pounce = 0, tank = 0;
    bool built = false;
    void hit(const infected::Agent::Blow& b) {
        using S = obst::Striker;
        for (int i = 0; i < b.count; ++i) {
            float d = 0;
            switch (b.who) {
                case S::Common: ++common, d = o.is_door() ? 75.f : 4.f; break;
                case S::Burst: ++burst, d = 100.f; break;
                case S::Dash: ++run, d = 10.f; break;
                case S::Claw: ++claw, d = o.is_door() ? 375.f : 4.f; break;
                case S::Charge: ++charge, d = o.is_door() ? 1250.f : 20.f; break;
                case S::Pounce: ++pounce, d = 500.f; break;
                case S::Tank: ++tank, d = 1500.f; break;
                default: break;
            }
            health -= d;
        }
        if (health > 0) return;
        const float at[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
        tw.world.set_model(0, at, false);
    }
};
Gate* s_gate = nullptr;

Gate& gate() {
    static Gate g;
    if (!g.built) {
        std::string s = "world { \"id\" \"1\" \"classname\" \"worldspawn\"\n";
        s += box(2, -512, -512, -64, 512, 512, 0);
        s += box(3, -512, -8, 0, -32, 8, 256);
        s += box(4, 32, -8, 0, 512, 8, 256);
        s += box(5, -32, -8, 112, 32, 8, 256);
        s += box(6, -32, -2, 0, 32, 2, 112);
        s += "}\n";
        if (build_world(s, g.tw)) {  // the last of them becomes a brush model (a map's come from its BSP)
            static vmapfmt::BrushModel bm{};
            for (uint32_t b = 0; b < g.tw.view.header->coll_brushes.count; ++b)
                if (std::fabs(g.tw.view.coll_brushes[b].bounds_max[1] - 2.f) < 0.1f) bm.first_brush = b, bm.brush_count = 1;
            static auto header = *g.tw.view.header;
            header.brush_models.count = 1;
            vmapfmt::VmapView v = g.tw.view;
            v.header = &header;
            v.brush_models = &bm;
            g.tw.world.init(v);
            g.built = bm.brush_count == 1 && g.tw.world.model_count() == 1;
        }
    }
    s_gate = &g;
    return g;
}

// Closes the hole again with `kind`; one infected chases a survivor behind it for `seconds`.
// How long it took to be through, or -1.
float chase(Gate& g, Character& c, obst::Kind kind, float health, float seconds, special::Class cls = special::Class::None, bool walkable = true) {
    g.o = obst::Obstacle();
    g.o.kind = kind;
    g.o.walkable = walkable;
    g.o.thin = kind == obst::Kind::Smashable && health <= obst::kThinHealth;
    g.health = health;
    g.common = g.burst = g.run = g.claw = g.charge = g.pounce = g.tank = 0;
    const float at[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
    g.tw.world.set_model(0, at, true);
    g.tw.world.model_bounds(0, g.o.mins, g.o.maxs);
    if (health <= 0) g.tw.world.set_model(0, at, false);  // already gone: an open hole
    infected::Tuning t;
    t.ambient_chance = 0;
    infected::Agent a;
    const float start[3] = {0, -300, 0}, player[3] = {0, 300, 0};
    if (!infected::spawn(&a, &c.rig, start, 90.f, 4, t)) return -2.f;
    a.cls = cls;
    infected::Context ctx;
    ctx.world = &g.tw.world;
    static NavMaker nav;  // both rooms, and the hole between them
    if (!nav.mesh.ok()) {
        const int south = nav.area(-500, -500, 500, -8), hole = nav.area(-32, -8, 32, 8), north = nav.area(-500, 8, 500, 500);
        nav.link(south, hole);
        nav.link(hole, north);
        nav.build();
    }
    ctx.nav = &nav.mesh;
    static bpath::World way;  // what the legs ask of what stands in the way, as the crowd gives it
    way.solid = &g.tw.world;
    way.nav = &nav.mesh;
    way.thing = [](int m) {
        bpath::Thing o;
        o.thin = o.open = m == 0 && s_gate->health > 0 && s_gate->o.thin;
        return o;
    };
    static cmind::Around around;
    around.way = &way;
    ctx.around = &around;
    ctx.player = player;
    ctx.obstacle = [](int m, obst::By, obst::Obstacle* o) {
        if (m != 0 || s_gate->health <= 0) return false;
        *o = s_gate->o;
        return true;
    };
    infected::rush(&a, t);  // it knows where the survivor is, as a mob does
    for (int i = 0; i < 30 * seconds; ++i) {
        tick(&a, 1.f / 30.f, ctx, t);
        for (int k = 0; k < a.blow_count; ++k) g.hit(a.blows[k]);
        a.blow_count = 0;
        if (a.pos[1] > 20.f) return i / 30.f;
    }
    std::printf("    stopped at (%.0f %.0f %.0f), %s\n", a.pos[0], a.pos[1], a.pos[2], infected::state_name(a.state));
    return -1.f;
}
}  // namespace

TEST(infected_break_what_is_in_their_way) {
    if (!have_game() || !commons().ok) return;
    Gate& g = gate();
    CHECK(g.built);
    if (!g.built) return;
    // [Bin] glass: a common bursts through on the run, losing no time.
    const float open = chase(g, commons(), obst::Kind::Smashable, -1.f, 20.f);
    const float glass = chase(g, commons(), obst::Kind::Smashable, 1.f, 20.f);
    std::printf("    common: hole %.1f s, glass %.1f s (%d burst)\n", open, glass, g.burst);
    CHECK(open > 0 && glass > 0 && g.burst == 1 && glass < open + 0.3f);
    // A closed door: beaten on until it breaks, 14 blows ([Bin] 60 each, [Data] club 1.25 of 1000).
    const float door = chase(g, commons(), obst::Kind::PropDoor, 1000.f, 60.f);
    std::printf("    common: door %.1f s (%d blows)\n", door, g.common);
    CHECK(door > open + 1.f && g.common >= 14);
    // Something it is not to walk on: beaten on at once; anything else only once it is stuck.
    const float gate_now = chase(g, commons(), obst::Kind::Smashable, 40.f, 60.f, special::Class::None, false);
    const int blows = g.common;
    const float gate_late = chase(g, commons(), obst::Kind::Smashable, 40.f, 60.f);
    std::printf("    common: gate %.1f s (%d blows), one to walk on %.1f s (%d)\n", gate_now, blows, gate_late, g.common);
    CHECK(gate_now > 0 && blows >= 10);
    CHECK(gate_late > gate_now + 1.f && g.common >= 10);
}

TEST(specials_claw_through_doors) {
    if (!have_game() || !hunter().ok) return;
    Gate& g = gate();
    if (!g.built) return;
    // [Bin] any special at a door looks at it and claws: 300 a blow, 1.25 of it counts, 3 blows.
    const float door = chase(g, hunter(), obst::Kind::PropDoor, 1000.f, 30.f, special::Class::Boomer);
    std::printf("    special: door %.1f s (%d claws)\n", door, g.claw);
    CHECK(door > 0 && g.claw == 3);
    const float glass = chase(g, hunter(), obst::Kind::Smashable, 1.f, 30.f, special::Class::Boomer);
    std::printf("    special: glass %.1f s (%d run into, %d claws)\n", glass, g.run, g.claw);
    CHECK(glass > 0 && g.run + g.claw >= 1);
}



// Task 19b. [Data] the clips' AE_HIT_* tags choose the death clip for where a shot lands.
TEST(death_clips_follow_the_hit_location) {
    if (!have_game()) return;
    TestWorld& w = pen();
    Character& c = commons();
    if (!c.ok) return;
    infected::Tuning t;
    t.ambient_chance = 0;
    const float start[3] = {0, 0, 0};
    const float front[3] = {200, 0, 0}, back[3] = {-200, 0, 0};
    struct Case { int group; const float* from; const char* tag; } cases[] = {
        {1, front, "AE_HIT_HEAD_FRONT"}, {1, back, "AE_HIT_HEAD_BACK"}, {2, front, "AE_HIT_CHEST"},
        {3, back, "AE_HIT_BACK_LOWER"}, {6, front, "AE_HIT_LEG_LEFT_FRONT"}};
    for (const Case& k : cases) {
        infected::Agent a;
        CHECK(infected::spawn(&a, &c.rig, start, 0.f, 11, t));  // facing +X
        CHECK(infected::damage(&a, 500.f, k.group == 1, k.from, t, k.group));
        const anim::SeqRef s = a.anim.current();
        const vchrfmt::VanmView& v = *c.rig.lib[s.lib];
        const vchrfmt::VanmSequence& q = v.sequences[s.seq];
        bool tagged = false;
        for (uint32_t e = 0; e < q.event_count; ++e) tagged |= std::strcmp(v.str(v.events[q.event_first + e].name), k.tag) == 0;
        std::printf("    group %d from %s: %s (%s)\n", k.group, k.from == front ? "front" : "back", v.str(q.label), a.death_tag);
        CHECK(tagged);
        CHECK(std::strcmp(a.death_tag, k.tag) == 0);
    }
    (void)w;
}

// Task 19b: a dead common's ragdoll ([Data] anim_common.phy) falls from the end of its death
// clip, lands on the floor, keeps its joints together and inside their limits, and sleeps.
TEST(ragdoll_falls_rests_and_sleeps_on_the_floor) {
    if (!have_game()) return;
    TestWorld& w = pen();
    Character& c = commons();
    if (!c.ok) return;
    const uint32_t nr = c.body.header->ragdoll.count;
    std::printf("    %u ragdoll bodies\n", nr);
    CHECK(nr == 16);
    if (nr == 0) return;
    // The joints' reference: v0.63.5 [SDK] the bind pose (RagdollAddConstraint); the commons'
    // "ragdoll" sequence is the same pose [Data].
    static anim::Pose pose;
    static anim::PoseScratch scratch;
    static float skin[anim::kMaxBones * 12], now[anim::kMaxBones * 12], hist[4][anim::kMaxBones * 12];
    float ref[ragdoll::kMaxBodies][4], seq_ref[ragdoll::kMaxBodies][4];
    CHECK(ragdoll::bind_reference(c.body, ref));
    {
        anim::Animator ra;
        ra.reset(&c.rig);
        const anim::SeqRef rs = anim::find_sequence(c.rig, "ragdoll");
        CHECK(rs.valid());
        ra.play(rs);
        ra.pose(&pose, &scratch);
        const float id[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
        anim::skin_matrices(c.body, pose, id, skin, &scratch);
        CHECK(ragdoll::reference(c.body, scratch.world, seq_ref));
        float apart = 0;
        for (uint32_t i = 1; i < nr; ++i) {
            const float d = std::fabs(ref[i][0] * seq_ref[i][0] + ref[i][1] * seq_ref[i][1] + ref[i][2] * seq_ref[i][2] + ref[i][3] * seq_ref[i][3]);
            apart = std::max(apart, 2.f * std::acos(std::min(d, 1.f)) * 57.29578f);
        }
        std::printf("    bind pose against the \"ragdoll\" sequence: %.2f degrees apart at most\n", apart);
        CHECK(apart < 0.5f);
    }
    // Kill one with a chest shot from the front and play its clip out, keeping the last frames'
    // bones (the ragdoll starts with their motion over [SDK] 0.1 s: three frames here).
    infected::Tuning t;
    t.ambient_chance = 0;
    infected::Agent a;
    const float start[3] = {0, 0, 0}, shooter[3] = {200, 0, 40}, far_player[3] = {3000, 3000, 0};
    CHECK(infected::spawn(&a, &c.rig, start, 0.f, 21, t));
    infected::Context ctx;
    ctx.world = &w.world;
    ctx.player = far_player;
    CHECK(infected::damage(&a, 500.f, false, shooter, t, 2));
    const float dt = 1.f / 30.f;
    const uint32_t nb = c.body.header->bones.count;
    auto world_of = [&](float* out) {
        float m[12];
        a.model_matrix(m);
        a.anim.pose(&pose, &scratch);
        anim::skin_matrices(c.body, pose, m, skin, &scratch);
        std::memcpy(out, scratch.world, nb * 12 * sizeof(float));
    };
    world_of(now);
    int nh = 0;
    std::memcpy(hist[nh++ % 4], now, sizeof now);
    for (int f = 0; f < 300 && !a.anim.finished(); ++f) {
        tick(&a, dt, ctx, t);
        world_of(now);
        std::memcpy(hist[nh++ % 4], now, sizeof now);
    }
    CHECK(a.anim.finished());
    CHECK(nh >= 4);
    const float* back = hist[(nh - 4) % 4];  // three frames before the last
    // Joints outside the limits in the clip's last frame ([Data] the clips end outside them).
    static ragdoll::Ragdoll probe;
    auto out_of_limits = [&](const ragdoll::Ragdoll& rd, const float (*rf)[4]) {
        const ragdoll::Ragdoll& probe = rd;
        int n = 0;
        for (uint32_t i = 1; i < nr; ++i) {
            const vchrfmt::VchrRagdollBody& rb = c.body.ragdoll[i];
            const ragdoll::Body& C = probe.b[i];
            const ragdoll::Body& P = probe.b[rb.parent];
            // e = ref^-1 * P^-1 * C as a rotation vector (degrees)
            auto mul = [](const float* x, const float* y, float* o) {
                o[0] = x[3] * y[0] + x[0] * y[3] + x[1] * y[2] - x[2] * y[1];
                o[1] = x[3] * y[1] - x[0] * y[2] + x[1] * y[3] + x[2] * y[0];
                o[2] = x[3] * y[2] + x[0] * y[1] - x[1] * y[0] + x[2] * y[3];
                o[3] = x[3] * y[3] - x[0] * y[0] - x[1] * y[1] - x[2] * y[2];
            };
            const float ip[4] = {-P.q[0], -P.q[1], -P.q[2], P.q[3]}, ir[4] = {-rf[i][0], -rf[i][1], -rf[i][2], rf[i][3]};
            float r1[4], e[4];
            mul(ip, C.q, r1);
            mul(ir, r1, e);
            if (e[3] < 0)
                for (float& x : e) x = -x;
            const float sn = std::sqrt(e[0] * e[0] + e[1] * e[1] + e[2] * e[2]);
            const float ang = 2.f * std::atan2(sn, e[3]) * 57.29578f;
            float vv[3];
            for (int ax = 0; ax < 3; ++ax) {
                const float v = sn > 1e-6f ? e[ax] / sn * ang : 0.f;
                vv[ax] = v;
                if (v < rb.limit_min[ax] - 5.f || v > rb.limit_max[ax] + 5.f) ++n;
            }
            if (std::getenv("RAGDOLL_DEBUG"))
                std::printf("      body %2u (%s): %6.1f %6.1f %6.1f   limits x %4.0f..%-4.0f y %4.0f..%-4.0f z %4.0f..%-4.0f\n", i,
                            c.body.str(c.body.bones[rb.bone].name), vv[0], vv[1], vv[2], rb.limit_min[0], rb.limit_max[0], rb.limit_min[1],
                            rb.limit_max[1], rb.limit_min[2], rb.limit_max[2]);
        }
        return n;
    };
    ragdoll::start(&probe, c.body, now, now, dt, ref);
    std::printf("    clip end: %d joint axes out of limits (5 degrees slack)\n", out_of_limits(probe, ref));
    // The ragdoll from there.
    static ragdoll::Ragdoll r;
    CHECK(ragdoll::start(&r, c.body, back, now, 3 * dt, ref));
    const float start_z = r.b[0].x[2];
    ragdoll::Params p;
    p.mask = vmapfmt::MASK_SOLID;
    float lowest = 1e9f, worst_gap = 0, rise = 0, fastest = 0;
    double ms = 0;
    int frames = 0;
    for (; frames < 30 * 12 && !r.asleep; ++frames) {
        float was[ragdoll::kMaxBodies][3];
        for (int i = 0; i < r.count; ++i) std::memcpy(was[i], r.b[i].x, sizeof was[i]);
        const auto t0 = std::chrono::steady_clock::now();
        ragdoll::step(&r, c.body, dt, w.world, p);
        ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        // v0.63.5 it drops: the pelvis does not rise and no body is thrown (the first frame also
        // puts the start pose right, a move without speed, so it is left out).
        rise = std::max(rise, r.b[0].x[2] - start_z);
        for (int i = 0; frames > 0 && i < r.count; ++i) {
            const float d[3] = {r.b[i].x[0] - was[i][0], r.b[i].x[1] - was[i][1], r.b[i].x[2] - was[i][2]};
            fastest = std::max(fastest, std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) / dt);
        }
        for (int i = 0; i < r.count; ++i) {
            const vchrfmt::VchrRagdollBody& rb = c.body.ragdoll[i];
            const ragdoll::Body& B = r.b[i];
            CHECK(std::isfinite(B.x[0]) && std::isfinite(B.x[2]) && std::isfinite(B.q[3]));
            if (!std::isfinite(B.x[2])) return;
            // Hull points' height (world).
            for (uint32_t k = 0; k < rb.point_count; ++k) {
                const float lp[3] = {rb.points[k][0] - B.com[0], rb.points[k][1] - B.com[1], rb.points[k][2] - B.com[2]};
                const float x = B.q[0], y = B.q[1], z = B.q[2], ww = B.q[3];
                const float rz = 2 * (x * z - ww * y) * lp[0] + 2 * (y * z + ww * x) * lp[1] + (1 - 2 * (x * x + y * y)) * lp[2];
                if (frames > 5) lowest = std::min(lowest, B.x[2] + rz);
            }
        }
        // Joint gaps: each child bone's origin against where its parent body holds it.
        ragdoll::bones(r, c.body, skin);
        for (int i = 1; i < r.count; ++i) {
            const vchrfmt::VchrRagdollBody& rb = c.body.ragdoll[i];
            const ragdoll::Body& P = r.b[rb.parent];
            const float* M = skin + rb.bone * 12;
            const float x = P.q[0], y = P.q[1], z = P.q[2], ww = P.q[3];
            const float* an = r.b[i].anchor;
            const float ax = (1 - 2 * (y * y + z * z)) * an[0] + 2 * (x * y - ww * z) * an[1] + 2 * (x * z + ww * y) * an[2] + P.x[0];
            const float ay = 2 * (x * y + ww * z) * an[0] + (1 - 2 * (x * x + z * z)) * an[1] + 2 * (y * z - ww * x) * an[2] + P.x[1];
            const float az = 2 * (x * z - ww * y) * an[0] + 2 * (y * z + ww * x) * an[1] + (1 - 2 * (x * x + y * y)) * an[2] + P.x[2];
            const float g = std::sqrt((M[3] - ax) * (M[3] - ax) + (M[7] - ay) * (M[7] - ay) + (M[11] - az) * (M[11] - az));
            worst_gap = std::max(worst_gap, g);
            if (std::getenv("RAGDOLL_DEBUG") && g > 0.5f) std::printf("      frame %d joint %d gap %.2f\n", frames, i, g);
        }
        if (std::getenv("RAGDOLL_DEBUG") && frames % 15 == 0) {
            float vm = 0, wm = 0;
            int vi = 0, wi = 0;
            for (int i = 0; i < r.count; ++i) {
                const float v = std::sqrt(r.b[i].v[0] * r.b[i].v[0] + r.b[i].v[1] * r.b[i].v[1] + r.b[i].v[2] * r.b[i].v[2]);
                const float ww = std::sqrt(r.b[i].w[0] * r.b[i].w[0] + r.b[i].w[1] * r.b[i].w[1] + r.b[i].w[2] * r.b[i].w[2]);
                if (v > vm) vm = v, vi = i;
                if (ww > wm) wm = ww, wi = i;
            }
            std::printf("      frame %d: fastest body %d %.2f u/s, spin body %d %.3f rad/s\n", frames, vi, vm, wi, wm);
        }
    }
    float root[3];
    ragdoll::root_origin(r, root);
    std::printf("    asleep after %d frames (%.1f s); pelvis at z %.1f, rose %.2f at most; fastest body %.0f u/s; lowest hull point %.2f; "
                "worst joint gap %.2f; %.3f ms a step\n",
                frames, frames * dt, root[2], rise, fastest, lowest, worst_gap, ms / std::max(frames, 1));
    CHECK(r.asleep);
    CHECK(rise < 6.f);  // measured 4.0 (0.63.4 on the maps: 10-18 on average)
    CHECK(fastest < 300.f);
    CHECK(lowest > -2.f);              // nothing sinks into the floor (top at z 0)
    CHECK(root[2] > 0.f && root[2] < 20.f);  // lying down
    CHECK(worst_gap < 1.f);
    const int off_end = out_of_limits(r, ref);
    std::printf("    at rest: %d joint axes out of limits (5 degrees slack)\n", off_end);
    CHECK(off_end == 0);
}


// v1.0.1: what a Boomer leaves behind is a pelvis of 4 kg that carries four parts of his belly and two legs, 10 to
// 19 kg each. Thrown through empty space it may only get slower: with both passes over the joints the same way round
// it was ten thousand times as fast after a second, and then nowhere at all.
TEST(ragdoll_with_a_light_middle_never_gains_speed) {
    struct Part { int parent; float mass, at[3], half[3]; };
    static const Part kParts[] = {
        {-1, 4.3f, {0, 0, 36}, {2.8f, 3.3f, 3.5f}},   {0, 15.7f, {9, 6, 40}, {7.8f, 8.2f, 7.3f}},   {1, 1.f, {15, 10, 44}, {4.5f, 4.f, 2.8f}},
        {0, 19.f, {9, -6, 40}, {8, 8.8f, 8.6f}},      {3, 1.f, {15, -10, 44}, {3.2f, 3, 2}},        {3, 1.f, {14, -12, 36}, {3.2f, 4, 1.8f}},
        {0, 15.9f, {-6, -7, 41}, {7.6f, 7.6f, 8.5f}}, {6, 1.f, {-10, -12, 45}, {2, 2.6f, 2.7f}},    {6, 1.f, {-12, -8, 38}, {1.2f, 3.2f, 3.4f}},
        {0, 15.6f, {-6, 7, 41}, {7.5f, 8.3f, 7.1f}},  {9, 1.f, {-10, 12, 45}, {2.4f, 5.4f, 4.6f}},  {9, 1.f, {-12, 8, 38}, {2, 3.3f, 3.4f}},
        {0, 10.2f, {0, -4, 34}, {7.4f, 11, 8.3f}},    {12, 4.1f, {1, -5, 18}, {7.3f, 7.7f, 6.2f}},  {1, 1.f, {14, 12, 36}, {2.9f, 3.6f, 1.8f}},
        {0, 10.2f, {0, 4, 34}, {7.4f, 11, 8.3f}},     {15, 4.1f, {1, 5, 18}, {7.3f, 7.7f, 6.2f}},   {16, 1.f, {2, 5, 3}, {6.7f, 3.4f, 2.8f}},
        {13, 1.f, {2, -5, 3}, {6.7f, 3.4f, 2.8f}}};
    constexpr int kN = static_cast<int>(sizeof kParts / sizeof kParts[0]);
    static vchrfmt::VchrHeader h = {};
    static vchrfmt::VchrBone bones[kN] = {};
    static vchrfmt::VchrRagdollBody rb[kN] = {};
    h.bones.count = h.ragdoll.count = kN;
    static float now[kN * 12], then[kN * 12];
    for (int i = 0; i < kN; ++i) {
        const Part& q = kParts[i];
        bones[i].parent = q.parent;
        for (int a = 0; a < 3; ++a) {
            bones[i].pose_to_bone[a * 5] = now[i * 12 + a * 5] = 1.f;
            bones[i].pose_to_bone[a * 4 + 3] = -q.at[a];
            now[i * 12 + a * 4 + 3] = q.at[a];
            rb[i].limit_min[a] = -20, rb[i].limit_max[a] = 20;
        }
        std::memcpy(then + i * 12, now + i * 12, 48);
        then[i * 12 + 3] -= 17.5f;  // 175 units a second over the 0.1 s before
        rb[i].bone = i, rb[i].parent = q.parent, rb[i].mass = q.mass, rb[i].damping = 0.05f, rb[i].rotdamping = i ? 0.1f : 3.f, rb[i].inertia = 10.f;
        rb[i].point_count = 8;
        for (int k = 0; k < 8; ++k)
            for (int a = 0; a < 3; ++a) rb[i].points[k][a] = ((k >> a) & 1 ? 1.f : -1.f) * q.half[a] + (a == 2 ? -q.half[2] * 0.6f : q.half[a] * 0.3f);
    }
    vchrfmt::VchrView v;
    v.header = &h, v.bones = bones, v.ragdoll = rb;
    float ref[ragdoll::kMaxBodies][4];
    CHECK(ragdoll::bind_reference(v, ref));
    static ragdoll::Ragdoll r;
    CHECK(ragdoll::start(&r, v, then, now, 0.1f, ref));
    static coll::World nothing;
    ragdoll::Params p;
    p.mask = 0, p.gravity = 0;
    float fastest = 0;
    bool number = true;
    for (int f = 0; f < 540; ++f) {
        ragdoll::step(&r, v, 1.f / 60, nothing, p);
        for (int i = 0; i < r.count; ++i) {
            const float s2 = r.b[i].v[0] * r.b[i].v[0] + r.b[i].v[1] * r.b[i].v[1] + r.b[i].v[2] * r.b[i].v[2];
            number &= s2 == s2;
            fastest = std::max(fastest, s2);
        }
    }
    std::printf("    %d bodies, thrown at 175 units a second: at most %.0f in nine seconds\n", r.count, std::sqrt(fastest));
    CHECK(number);
    CHECK(fastest < 180.f * 180.f);
    CHECK(!r.asleep && r.b[0].x[0] > 900.f);  // (175 a second less the damping of 0.05)
}

// v0.43: animated prop_dynamic models through the runtime animation path (PropAnims): c1m1's
// rescue helicopter flies its intro sequence once (non-looping, so OnAnimationDone fires),
// and c1m2's gun shop door opens.
TEST(prop_sequences_play_and_finish) {
    struct Case { const char* model; const char* seq; };
    const Case cases[] = {{"models/props_vehicles/helicopter_rescue.mdl", "c1m1_intro_chopper"},
                          {"models/props_doors/gun_store_door.mdl", "gun_store_door_open"},
                          {"models/destruction_tanker/destruction_tanker_debris_1.mdl", "debris"}};
    for (const Case& k : cases) {
        Character& c = load_character(k.model, k.model);
        CHECK(c.ok);
        if (!c.ok) continue;
        const anim::SeqRef s = anim::find_sequence(c.rig, k.seq);
        std::printf("  %s: %u bones, %s %s\n", k.model, c.body.header->bones.count, k.seq, s.valid() ? "found" : "MISSING");
        CHECK(s.valid());
        if (!s.valid()) continue;
        anim::Animator a;
        a.reset(&c.rig);
        a.play(s);
        CHECK(!a.looping());
        static anim::Pose p0, p1;
        a.advance(0.05f, nullptr);
        a.pose(&p0);
        float t = 0.05f;
        while (!a.finished() && t < 120.f) a.advance(0.1f, nullptr), t += 0.1f;
        a.pose(&p1);
        std::printf("    finished after %.1f s, largest bone change %.1f\n", t, std::max(pose_diff(p0, p1, c.body.header->bones.count), pose_delta(p0, p1, c.body.header->bones.count)));
        CHECK(a.finished());
        CHECK(std::max(pose_diff(p0, p1, c.body.header->bones.count), pose_delta(p0, p1, c.body.header->bones.count)) > 1.f);
    }
}

// v1.0.1 The last test: whatever the infected showed in all of the tests before it, reading ahead
// (anim/read_ahead.h) had asked for.
TEST(what_they_showed_was_asked_for_beforehand) {
    int n = 0, seen = 0;
    const char* const* acts = infected::activities(&n);
    for (auto& [name, c] : characters()) {
        if (!c.ok || name.find("/infected/") == std::string::npos) continue;  // (a door, a helicopter, a survivor)
        std::vector<uint8_t> want;
        anim::reach(c.lib, acts, n, &want);
        int used = 0, missing = 0;
        for (uint32_t k = 0; k < want.size(); ++k) {
            used += c.used[k];
            if (!c.used[k] || want[k] || strcmp(c.lib.str(c.lib.anims[k].name), "@ragdoll") == 0) continue;  // (a test of the bind pose shows that)
            ++missing;
            std::printf("  %s: %s was not asked for\n", name.c_str(), c.lib.str(c.lib.anims[k].name));
        }
        std::printf("  %s: %d animations shown, %d asked for\n", name.c_str(), used, static_cast<int>(std::count(want.begin(), want.end(), 1)));
        CHECK(missing == 0);
        seen += used;
    }
    CHECK(seen > 100);
}

// v1.0.6 [Bin] what the uncommon ones have on them, and how much they take (game/uncommon.h).
TEST(what_the_uncommon_ones_carry) {
    uint32_t seed = 7;
    const auto r01 = [&seed] { return static_cast<float>(anim::next_random(&seed) % 10000u) / 10000.f; };
    uncommon::Odds o;
    int jars = 0, riot = 0, police = 0, plain = 0;
    constexpr int kTries = 20000;
    for (int k = 0; k < kTries; ++k) {
        jars += uncommon::load_of("common_male_ceda", o, r01) == uncommon::kJar;
        riot += uncommon::load_of("common_male_riot", o, r01) == uncommon::kBaton;
        police += uncommon::load_of("common_police_male01", o, r01) == uncommon::kBaton;
        plain += uncommon::load_of("common_male_mud", o, r01) || uncommon::load_of("common_male_tshirt_cargos", o, r01);
    }
    std::printf("  of %d: %d jars, %d and %d batons\n", kTries, jars, riot, police);
    CHECK(jars > 1800 && jars < 2200 && riot > 2750 && riot < 3250 && police > 480 && police < 720 && plain == 0);
    // A map as full of things as the campaigns' first ones: he has everything.
    using namespace uncommon;
    CHECK_EQ(int(load_of("common_male_fallen_survivor", o, r01)), kMolotov | kPipeBomb | kPills | kKit);
    o.pipe_bombs = o.pills = 0;
    CHECK_EQ(int(load_of("common_male_fallen_survivor_l4d1", o, r01)), int(kMolotov));
    o.pills = 1.5f;  // half of them
    int pills = 0, kits = 0, both = 0;
    for (int k = 0; k < kTries; ++k) {
        const uint8_t l = load_of("common_male_fallen_survivor", o, r01);
        pills += (l & kPills) != 0, kits += (l & kKit) != 0, both += (l & kPills) && (l & kKit);
    }
    CHECK(std::abs(pills - kTries / 2) < 400 && std::abs(kits - kTries / 2) < 400 && std::abs(both - kTries / 4) < 400);  // each by itself
    o.pills = 6.48f, o.none = kKit;  // Bleed Out
    CHECK_EQ(int(load_of("common_male_fallen_survivor", o, r01)), kMolotov | kPills);

    CHECK(toughness("common_male_fallen_survivor", true) == 20.f && toughness("common_male_jimmy", true) == 1.f);
    CHECK(toughness("common_male_jimmy", false) == 20.f && toughness("common_male_riot", false) == 1.f);
    CHECK(traits_of("common_male_jimmy") & kFireproof && traits_of("common_male_jimmy") & kDeaf);
}

// v1.0.6 [Bin] 0x10405e80: which rounds are the end of a common wherever they land.
TEST(heavy_rounds_end_a_common) {
    using uncommon::round_takes;
    uncommon::Round pistol, magnum, sniper, heavy;
    magnum.magnum = sniper.sniper = heavy.heavy = true;
    CHECK(round_takes(18.f, 50.f, false, pistol, false, false) == 18.f);
    CHECK(round_takes(40.f, 50.f, false, magnum, false, false) == 50.f && round_takes(40.f, 50.f, false, magnum, false, true) == 50.f);
    CHECK(round_takes(45.f, 50.f, false, sniper, false, false) == 50.f && round_takes(45.f, 50.f, false, sniper, false, true) == 45.f);  // Realism
    CHECK(round_takes(90.f, 50.f, false, sniper, false, false) == 90.f);
    CHECK(round_takes(40.f, 1000.f, false, magnum, true, false) == 500.f && round_takes(80.f, 1000.f, true, magnum, true, false) == 80.f);
    CHECK(round_takes(25.f, 1000.f, false, heavy, true, false) >= 1000.f);
    if (!have_game() || !commons().ok) return;
    // A hit in the head: the end of any of them, but not of Jimmy Gibbs Jr., and of a fallen survivor only while he is calm.
    infected::Tuning t;
    const float start[3] = {0, 0, 0}, from[3] = {200, 0, 0};
    for (const char* who : {"common_male_mud", "common_male_jimmy", "common_male_fallen_survivor"})
        for (const bool calm : {true, false}) {
            infected::Agent a;
            CHECK(infected::spawn(&a, &commons().rig, start, 0.f, 5, t));
            a.mind.traits = uncommon::traits_of(who);
            a.health *= uncommon::toughness(who, false);
            a.mind.clip = calm ? cmind::Clip::Walk : cmind::Clip::Run;
            const bool died = infected::damage(&a, 90.f, true, from, t);
            CHECK(died == (!std::strcmp(who, "common_male_mud") || (calm && std::strstr(who, "fallen"))));
            CHECK(died || a.health == 910.f);
        }
}

// v1.0.6 [Bin] InfectedFlee: hurt, a fallen survivor runs along the map's main route, away from the survivors; who stands
// in his way is attacked, until he is hurt again; a shove never kills him.
TEST(a_fallen_survivor_runs_away) {
    if (!have_game() || !commons().ok) return;
    constexpr int kAreas = 24;
    constexpr float kLong = 500.f;
    static TestWorld w;
    static bool built = [] {
        std::string m = "world { \"id\" \"1\" \"classname\" \"worldspawn\"\n";
        m += box(2, -100, -300, -64, static_cast<int>(kAreas * kLong) + 100, 300, 0);
        m += "}\n";
        return build_world(m, w);
    }();
    CHECK(built);
    static NavMaker nav;
    if (!nav.mesh.ok()) {
        for (int k = 0; k < kAreas; ++k) nav.area(static_cast<float>(k) * kLong, -200, static_cast<float>(k + 1) * kLong, 200);
        for (int k = 1; k < kAreas; ++k) nav.link(k - 1, k);
        CHECK(nav.build());
        nav.mesh.compute_flow(0, kAreas - 1);
        nav.mesh.compute_route(nullptr);
    }
    CHECK_EQ(int(nav.mesh.route().size()), kAreas);
    infected::Tuning t;
    t.ambient_chance = 0;
    infected::Context ctx;
    ctx.world = &w.world;
    ctx.nav = &nav.mesh;
    infected::Context::Body team[1];
    ctx.team = team;
    ctx.team_n = 1;
    ctx.player = team[0].feet;
    team[0].up = team[0].alive = true;
    // Where the one survivor is (beside the way he takes), and which way he then runs: from behind, on; from ahead, or
    // near the end, back; close to the start, on.
    const struct { float him, survivor; int way; } cases[] = {{5000, 4000, 1}, {5000, 6000, -1}, {11600, 9000, -1}, {600, 1200, 1}};
    for (const auto& k : cases) {
        infected::Agent a;
        const float start[3] = {k.him, 0, 0};
        CHECK(infected::spawn(&a, &commons().rig, start, 0.f, 4, t));
        a.mind.traits = uncommon::traits_of("common_male_fallen_survivor");
        a.health = 1000.f;
        team[0].feet[0] = k.survivor, team[0].feet[1] = 190.f, team[0].feet[2] = 0;
        team[0].flow = k.survivor;
        for (int i = 0; i < 3; ++i) tick(&a, 1.f / 30.f, ctx, t);
        CHECK(!infected::damage(&a, 40.f, false, team[0].feet, t));
        for (int i = 0; i < 30 * 5; ++i) tick(&a, 1.f / 30.f, ctx, t);
        std::printf("    from %.0f with a survivor at %.0f: after 5 s at %.0f (%s)\n", k.him, k.survivor, a.pos[0], cmind::act_name(cmind::doing(a.mind)));
        CHECK((a.pos[0] - k.him) * static_cast<float>(k.way) > 500.f);
        CHECK(cmind::doing(a.mind) == cmind::Act::Flee && a.state == infected::State::Chase);
    }
    // One who gets in his way.
    infected::Agent a;
    const float start[3] = {5000, 0, 0};
    CHECK(infected::spawn(&a, &commons().rig, start, 0.f, 4, t));
    a.mind.traits = uncommon::traits_of("common_male_fallen_survivor");
    a.health = 1000.f;
    team[0].flow = team[0].feet[0] = 4000, team[0].feet[1] = 0;
    for (int i = 0; i < 3; ++i) tick(&a, 1.f / 30.f, ctx, t);
    infected::damage(&a, 40.f, false, team[0].feet, t);
    for (int i = 0; i < 30; ++i) tick(&a, 1.f / 30.f, ctx, t);
    CHECK(cmind::doing(a.mind) == cmind::Act::Flee);
    bool fights = false;
    for (int i = 0; i < 30 * 2 && !fights; ++i) {
        team[0].feet[0] = a.pos[0] + 20.f, team[0].feet[1] = a.pos[1];
        tick(&a, 1.f / 30.f, ctx, t);
        fights = cmind::prey(a.mind) == cmind::Prey::survivor(0);
    }
    CHECK(fights);
    team[0].feet[0] = a.pos[0] - 300.f;
    CHECK(!infected::damage(&a, 40.f, false, team[0].feet, t));
    tick(&a, 1.f / 10.f, ctx, t);
    tick(&a, 1.f / 10.f, ctx, t);
    CHECK(cmind::doing(a.mind) == cmind::Act::Flee);
    // Shoved over and over: he staggers and runs.
    team[0].feet[0] = a.pos[0] - 40.f;
    for (int s = 0; s < 12; ++s) {
        CHECK(cmind::shove(&a, team[0].feet, true, t) != cmind::Shove::Dies);
        for (int i = 0; i < 30; ++i) tick(&a, 1.f / 30.f, ctx, t);
    }
    for (int i = 0; i < 30 * 3; ++i) tick(&a, 1.f / 30.f, ctx, t);
    CHECK(infected::alive(&a) && cmind::doing(a.mind) == cmind::Act::Flee);
}
TEST_MAIN()
