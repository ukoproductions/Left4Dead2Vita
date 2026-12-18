// The AI Director's pacing (source/game/director.h) and the nav flow it reads
// (navm::NavMesh::compute_flow, on the converted c1m1 nav when present).
#include <cmath>
#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

#include "director.h"
#include "navmesh.h"
#include "test.h"
#include "wanderers.h"
#include "vnav_reader.h"

namespace {

director::Orders step(director::Director& d, float secs, const director::Events& ev = director::Events(), int living = 0) {
    director::Orders last;
    for (int i = 0; i < static_cast<int>(secs * 10); ++i) {
        const director::Orders o = d.update(0.1f, ev, living);
        if (o.mob) last.mob = o.mob, last.mob_behind = o.mob_behind;
        d.mob_placed(o.mob);
        last.common_limit = o.common_limit;
        last.wanderers = o.wanderers;
    }
    return last;
}

}  // namespace

TEST(a_chapter_opens_relaxed_then_builds_up) {
    director::Director d;
    d.start(1, 7);
    CHECK(d.phase() == director::Phase::Relax);
    director::Orders o = step(d, 29.f);
    CHECK(d.phase() == director::Phase::Relax);  // relax lasts 30..45 s
    CHECK_EQ(o.wanderers, 20);                   // calm: wanderers allowed (z_background_limit)
    step(d, 17.f);
    CHECK(d.phase() == director::Phase::BuildUp);
}

TEST(nothing_builds_up_or_comes_while_in_the_start_area) {
    director::Director d;
    d.start(1, 7);
    director::Events in;
    in.in_start_area = true;
    const float timer = d.mob_timer();
    director::Orders o = step(d, 600.f, in);
    CHECK(d.phase() == director::Phase::Relax);
    CHECK_EQ(o.mob, 0);
    CHECK(d.mob_timer() == timer);  // the mob timer waits
    CHECK_EQ(o.wanderers, 20);      // the map is still populated
    step(d, 46.f);                  // out: the relax period runs, then the build-up
    CHECK(d.phase() == director::Phase::BuildUp);
}

TEST(relax_ends_early_after_3000_units_of_flow) {
    director::Director d;
    d.start(1, 9);
    director::Events ev;
    ev.flow = 100;
    step(d, 1.f, ev);
    ev.flow = 3200;
    step(d, 0.2f, ev);
    CHECK(d.phase() == director::Phase::BuildUp);
}

TEST(intensity_rises_with_damage_kills_and_going_down_and_decays) {
    director::Director d;
    d.start(1, 3);
    director::Events ev;
    ev.threat_near = true;
    ev.damage = 50;
    d.update(0.1f, ev, 0);
    CHECK(std::fabs(d.intensity() - 0.5f) < 1e-3f);  // 0.25 per 25 health
    ev.damage = 0;
    ev.kills = 2;
    ev.kill_dist[0] = 100;   // near: a fifth of intensity_factor
    ev.kill_dist[1] = 600;   // beyond the far range: nothing
    d.update(0.1f, ev, 0);
    CHECK(std::fabs(d.intensity() - 0.55f) < 1e-3f);
    ev.kills = 0;
    ev.incapacitated = true;
    d.update(0.1f, ev, 0);
    CHECK(d.intensity() == 1.f);
    // No decay while a threat is near, nor for 5 s after.
    director::Events calm;
    ev.incapacitated = false;
    step(d, 3.f, ev);
    CHECK(d.intensity() == 1.f);
    step(d, 4.9f, calm);
    CHECK(d.intensity() == 1.f);
    step(d, 15.1f, calm);  // then 1/30 per second
    std::printf("  after 15 s of decay: %.2f\n", d.intensity());
    CHECK(std::fabs(d.intensity() - 0.5f) < 0.02f);
}

// v0.62.4 [Bin] each survivor's own intensity; the director goes by the highest, and every
// survivor must be calm before a peak relaxes.
TEST(each_survivor_has_an_intensity_and_the_highest_counts) {
    director::Director d;
    d.start(1, 3);
    director::Events ev;
    ev.team_n = 3;
    ev.team[1].damage = 50;  // a bot (or another Vita's player) hurt: 0.5
    ev.team[1].threat_near = true;
    d.update(0.1f, ev, 0);
    CHECK(std::fabs(d.intensity() - 0.5f) < 1e-3f);
    CHECK(d.intensity_of(0) == 0.f);
    CHECK(std::fabs(d.intensity_of(1) - 0.5f) < 1e-3f);
    ev.team[1].damage = 0;
    ev.team[2].incapacitated = true;  // another goes down (a threat near it: no decay yet)
    ev.team[2].threat_near = true;
    d.update(0.1f, ev, 0);
    CHECK(d.intensity() == 1.f);
    CHECK(std::fabs(d.intensity_of(1) - 0.5f) < 1e-3f);
    // A kill counts by its distance from each survivor.
    director::Events k;
    k.team_n = 2;
    k.team[0].kills = 1;
    k.team[0].kill_dist[0] = 100;
    k.team[0].threat_near = true;
    k.team[1].kills = 1;
    k.team[1].kill_dist[0] = 1000;
    director::Director d2;
    d2.start(1, 3);
    d2.update(0.1f, k, 0);
    CHECK(std::fabs(d2.intensity_of(0) - 0.05f) < 1e-3f);
    CHECK(d2.intensity_of(1) == 0.f);
}

TEST(peak_sustains_fades_then_relaxes) {
    director::Director d;
    d.start(1, 11);
    director::Events travel;
    travel.flow = 0;
    step(d, 0.5f, travel);
    travel.flow = 4000;
    step(d, 0.2f, travel);
    CHECK(d.phase() == director::Phase::BuildUp);
    director::Events fight;
    fight.threat_near = true;
    fight.flow = 4000;
    fight.damage = 100;
    d.update(0.1f, fight, 0);  // intensity 1 at once, but a peak counts after 15 s of build-up
    fight.damage = 0;
    CHECK(d.phase() == director::Phase::BuildUp);
    step(d, 15.f, fight);
    CHECK(d.phase() == director::Phase::SustainPeak);
    step(d, 5.1f, fight);
    CHECK(d.phase() == director::Phase::PeakFade);
    director::Orders o = step(d, 2.f, fight);
    CHECK_EQ(o.wanderers, 0);  // nothing new while the peak fades
    CHECK(d.phase() == director::Phase::PeakFade);
    director::Events calm;
    calm.flow = 4000;
    step(d, 9.f, calm);  // 5 s before decay starts, then below 0.9
    CHECK(d.phase() == director::Phase::Relax);
    o = step(d, 1.f, calm);
    CHECK_EQ(o.wanderers, 0);  // still tense (above 0.3): no wanderers yet
    o = step(d, 20.f, calm);
    CHECK_EQ(o.wanderers, 20);
}

TEST(mobs_come_on_the_timer_during_build_up_mostly_from_behind) {
    int mobs = 0, behind = 0, min_size = 1000, max_size = 0;
    for (uint32_t seed = 1; seed <= 200; ++seed) {
        director::Director d;
        d.start(1, seed);
        director::Events ev;
        // Mobs wait for build-up: the timer (90..180 s on normal) runs through relax.
        bool got = false;
        for (int i = 0; i < 1900 && !got; ++i) {
            const director::Orders o = d.update(0.1f, ev, 5);
            if (o.mob) {
                CHECK(d.phase() == director::Phase::BuildUp);
                got = true;
                ++mobs;
                behind += o.mob_behind;
                if (o.mob < min_size) min_size = o.mob;
                if (o.mob > max_size) max_size = o.mob;
            }
        }
    }
    std::printf("  %d mobs in 190 s from 200 starts, %d from behind, sizes %d..%d\n", mobs, behind, min_size, max_size);
    CHECK_EQ(mobs, 200);
    CHECK(behind > 120 && behind < 180);  // z_spawn_mobs_behind_chance 75
    CHECK(min_size >= 10 && max_size <= 25);  // [Ours, Vita] mobs capped at 25
    // The app places what the common limit allows; with no MobMaxPending the rest is dropped.
    director::Director d;
    d.start(1, 5);
    director::Orders o;
    for (int i = 0; i < 3000 && !o.mob; ++i) o = d.update(0.1f, director::Events(), 20);
    CHECK(o.mob >= 10 && o.common_limit == 25);  // [Ours, Vita] z_common_limit 30 capped at 25
    d.mob_placed(o.common_limit - 20);
    CHECK_EQ(d.mob_pending(), 0);
}

namespace {
// Runs the director with the infected it asks for "placed" at once and killed after `fight`
// seconds; returns the Out bits seen and counts the horde.
struct Run {
    uint32_t out = 0;
    int placed = 0;
    int finale_pauses = 0;
    int mobs = 0, mob_count = 0;  // mob infected and mobs
    int stages = 0;               // custom stages finished
    int tanks = 0;                // v0.51: Tanks placed
};
Run run(director::Director& d, float secs, float fight, bool threat_while_horde = true) {
    Run r;
    float threat_left = 0;
    float tank_left = 0;  // v0.51: a placed Tank lives `fight` seconds
    for (int i = 0; i < static_cast<int>(secs * 10); ++i) {
        director::Events ev;
        ev.threat_near = threat_left > 0;
        ev.specials_alive[static_cast<int>(special::Class::Tank)] = tank_left > 0 ? 1 : 0;
        const director::Orders o = d.update(0.1f, ev, 0);
        threat_left -= 0.1f;
        tank_left -= 0.1f;
        if (o.boss == special::Class::Tank) {
            d.boss_placed(o.boss, true);
            ++r.tanks;
            tank_left = fight;
        }
        if (o.horde) {
            d.horde_placed(o.horde);
            r.placed += o.horde;
            if (threat_while_horde) threat_left = fight;
        }
        if (o.mob) {
            d.mob_placed(o.mob);
            r.mobs += o.mob;
            ++r.mob_count;
        }
        if (o.out & director::kCustomPanicStageFinished) ++r.stages;
        if (o.out & director::kFinalePause) ++r.finale_pauses;
        r.out |= o.out;
    }
    return r;
}
}  // namespace

TEST(scripts_are_found_by_the_names_the_maps_use) {
    CHECK(director::find_script("C1m1_reserved_wanderers") != nullptr);
    CHECK(director::find_script("director_onslaught.nut") != nullptr);
    CHECK(director::find_script("C2_coaster_onslaught") != nullptr);
    // [Data] names with no script load nothing in the game.
    CHECK(director::find_script("C1M2_reserved_wanderers") == nullptr);
    CHECK(director::find_script("c9m2_nobosses") == nullptr);
    CHECK(director::find_script("") == nullptr);
    const director::ScriptDef* f = director::finale_script("c2m5_concert", 2);
    CHECK(f != nullptr && f->stages.size() == 9);
    CHECK(director::finale_script("c5m5_bridge", 1) == director::find_script("director_gauntlet"));
    CHECK(director::finale_script("c13m4_cutthroatcreek", 1) != nullptr);
    CHECK(director::finale_script("c1m1_hotel", 2) == nullptr);
    CHECK_EQ(static_cast<int>(director::finale_script("c1m4_atrium", 4)->stages.size()), 31);
    CHECK_EQ(static_cast<int>(director::finale_script("c6m3_port", 4)->stages.size()), 51);
}

TEST(a_panic_event_is_one_mega_mob_then_finishes_once_the_fighting_stops) {
    director::Director d;
    d.start(1, 11);
    d.panic_event(false);
    CHECK(d.panic_stage() == director::PanicStage::MegaMob);
    const Run r = run(d, 60, 8.f);
    // [Bin] z_mega_mob_size 50, in batches; then combat ends and the event is over.
    CHECK_EQ(r.placed, 50);
    CHECK(r.out & director::kPanicEventFinished);
    CHECK(d.panic_stage() == director::PanicStage::None);
    std::printf("  panic: %d placed, outputs 0x%x\n", r.placed, static_cast<unsigned>(r.out));
    // No mobs or wanderers while a horde runs.
    d.panic_event(false);
    director::Events ev;
    const director::Orders o = d.update(0.1f, ev, 0);
    CHECK_EQ(o.wanderers, 0);
    CHECK_EQ(o.mob, 0);
}

TEST(an_onslaught_script_sends_mobs_on_its_short_timer_until_end_script) {
    director::Director d;
    d.start(1, 12);
    CHECK(d.begin_script("c2_fairgrounds_onslaught"));
    CHECK(std::string(d.script_name()) == "c2_fairgrounds_onslaught");
    // [Data] MobSpawnMinTime 1, MobSpawnMaxTime 2, MobMinSize 20, MobMaxSize 30, relax 1-5 s.
    Run r = run(d, 60, 6.f);
    std::printf("  onslaught: %d mobs, %d infected in 60 s\n", r.mob_count, r.mobs);
    CHECK(r.mob_count >= 20);
    CHECK(r.mobs >= 20 * 20);
    CHECK(!(r.out & director::kPanicEventFinished));
    d.end_script();
    CHECK(std::string(d.script_name()).empty());
    r = run(d, 60, 6.f);
    CHECK(r.mob_count <= 1);  // back to the cvars: one mob in 90-180 s
}

TEST(a_quiet_script_sets_the_common_limit_to_nothing) {
    director::Director d;
    d.start(1, 13);
    d.begin_script("director_quiet");
    CHECK_EQ(step(d, 10).common_limit, 0);
    d.end_script();
    CHECK_EQ(step(d, 1).common_limit, 25);  // [Ours, Vita] cap
}

// [Ours, Vita] no layer raises the living commons past 25 (c6m3_port's script asks for 30),
// lower limits stand, and a panic wave still totals z_mega_mob_size, in batches as room frees.
TEST(the_vita_cap_holds_over_every_layer) {
    director::Director d;
    d.start(1, 21);
    CHECK(d.begin_script("c6m3_port"));
    CHECK_EQ(d.common_limit(), 25);
    d.end_script();
    CHECK(d.begin_script("c1m4_atrium"));
    CHECK_EQ(d.common_limit(), 15);
    d.end_script();
    d.panic_event(true);
    int living = 0, peak = 0, total = 0;
    for (int i = 0; i < 1200 && total < 50; ++i) {
        const director::Orders o = d.update(0.1f, director::Events(), living);
        if (o.horde > 0) {
            d.horde_placed(o.horde);
            living += o.horde;
            total += o.horde;
        }
        if (living > peak) peak = living;
        if (i % 5 == 0 && living > 0) --living;  // two killed a second
    }
    std::printf("  panic wave: %d placed in all, at most %d living\n", total, peak);
    CHECK_EQ(total, 50);
    CHECK(peak <= 25);
}

TEST(begin_script_options_override_the_finale_script) {
    director::Director d;
    d.start(1, 16);
    d.set_map("c4m5_milltown_escape");
    d.finale_start(2);
    CHECK(d.finale_stage() == director::FinaleStage::CustomPanic);
    CHECK_EQ(d.common_limit(), 20);  // [Data] c4m5_milltown_escape_finale CommonLimit
    d.begin_script("c7m1_docks");
    CHECK_EQ(d.common_limit(), 25);
    d.end_script();
    CHECK_EQ(d.common_limit(), 20);
    // A name with no script ends the running one and loads nothing.
    d.begin_script("c7m1_docks");
    CHECK(!d.begin_script("no_such_script"));
    CHECK_EQ(d.common_limit(), 20);
}

TEST(a_custom_finale_runs_its_stages_in_order_then_escapes) {
    director::Director d;
    d.start(1, 17);
    d.set_map("c2m5_concert");
    d.finale_start(2);
    CHECK(d.finale_stage() == director::FinaleStage::CustomPanic);
    CHECK_EQ(d.finale_stage_number(), 1);
    Run r = run(d, 900, 6.f);
    std::printf("  c2m5: %d stages finished, %d pauses, %d horde\n", r.stages, r.finale_pauses, r.placed);
    // [Data] 9 stages: panic, panic, delay, tank, delay, panic x2, delay, tank, delay.
    CHECK_EQ(r.stages, 9);
    CHECK_EQ(r.finale_pauses, 4);
    CHECK(r.out & director::kFinaleEscapeStarted);
    CHECK(d.finale_stage() == director::FinaleStage::HordeEscape);
    CHECK(r.placed >= 4 * 50);
}

TEST(a_scripted_panic_runs_its_stages_then_finishes) {
    director::Director d;
    d.start(1, 18);
    d.scripted_panic("c3m1_minifinale");
    CHECK(d.panic_stage() == director::PanicStage::MegaMob);
    const Run r = run(d, 120, 6.f);
    CHECK_EQ(r.stages, 2);  // [Data] two waves, then 1 s
    CHECK_EQ(r.placed, 100);
    CHECK(r.out & director::kPanicEventFinished);
}

// v0.56.1 [Bin] with the game's scripts in charge: a scripted stage's script is loaded (into
// LocalScript) before OnBeginCustomFinaleStage, only the scripts' options count, and none of
// our hand-written versions runs.
static std::vector<std::string> g_calls;
TEST(game_scripts_load_a_scripted_stage_before_its_begin_call) {
    director::Director d;
    d.start(1, 20);
    d.set_map("c1m4_atrium");
    d.set_vm_scripts(true);
    g_calls.clear();
    d.on_scripted_stage = [](const char* s) { g_calls.push_back(std::string("load ") + s); };
    d.on_stage = [](int n, int t) { g_calls.push_back("begin " + std::to_string(n) + " " + std::to_string(t)); };
    static director::ScriptDef def;
    def = director::ScriptDef{};
    def.name = "vm";
    director::Stage st;
    st.type = director::StageType::Scripted;
    st.script = "c1m4_delay";
    def.stages.push_back(st);
    st.type = director::StageType::Panic;
    st.value = 1;
    st.script = "";
    def.stages.push_back(st);
    d.set_finale_override(&def);
    director::Options map, dir;
    map.set(director::kCommonLimit, 5);
    dir.set(director::kMaxSpecials, 2);
    d.set_script_options(nullptr, nullptr, &map, &dir);
    d.finale_start(4);
    CHECK(d.finale_stage() == director::FinaleStage::CustomScripted);
    CHECK(g_calls.size() == 2 && g_calls[0] == "load c1m4_delay" && g_calls[1] == "begin 1 3");
    CHECK_EQ(d.common_limit(), 5);  // the map script's, not our c1m4 version's
    CHECK(std::string(d.script_name()).empty());  // none of ours loaded
    std::vector<director::Fire> fires;
    d.take_fires(&fires);
    CHECK(fires.empty());  // the script makes its own EntFires
    // MinimumStageTime: the stage script's own (LocalScript), else 1 s.
    director::Options local;
    local.set(director::kMinimumStageTime, 15);
    d.set_script_options(nullptr, &local, &map, &dir);
    d.end_custom_stage();
    run(d, 5, 1.f);
    CHECK_EQ(d.finale_stage_number(), 1);
    run(d, 11, 1.f);
    CHECK_EQ(d.finale_stage_number(), 2);
    CHECK(d.take_finale_change());
}

TEST(a_scavenge_finale_waits_on_its_delay_timer) {
    director::Director d;
    d.start(1, 19);
    d.set_map("c1m4_atrium");
    d.finale_start(4);
    CHECK(d.finale_stage() == director::FinaleStage::CustomScripted);
    CHECK_EQ(d.common_limit(), 5);  // [Data] InitialOnslaughtOptions
    std::vector<director::Fire> fires;
    d.take_fires(&fires);
    CHECK(fires.size() == 4);  // the delay timers' bounds
    // The first stage waits for the gas cans; the map's AdvanceFinaleState moves it on.
    run(d, 30, 1.f);
    CHECK_EQ(d.finale_stage_number(), 1);
    d.advance_finale();
    CHECK(d.finale_stage() == director::FinaleStage::CustomPanic);
    CHECK_EQ(d.common_limit(), 15);
    CHECK(d.horde_left() >= 20 && d.horde_left() < 40);  // [Data] MegaMobMinSize..MaxSize
    run(d, 120, 4.f);
    CHECK_EQ(d.finale_stage_number(), 3);
    CHECK(std::string(d.script_name()) == "c1m4_delay");
    fires.clear();
    d.take_fires(&fires);
    bool timer_on = false;
    for (const director::Fire& f : fires) timer_on |= std::string(f.target) == "timer_delay_end" && std::string(f.input) == "enable";
    CHECK(timer_on);
    // The map's timer calls EndDelay(); [Data] MinimumStageTime 15 holds the stage that long.
    CHECK(d.script_call("DirectorScript.MapScript.LocalScript.EndDelay()"));
    run(d, 16, 1.f);
    CHECK(d.finale_stage_number() >= 4);
    // A delay asked to end before MinimumStageTime runs it out first.
    d.advance_finale();  // through the panic or tank to the next delay
    while (d.finale_stage() != director::FinaleStage::CustomScripted) d.advance_finale();
    const int stage = d.finale_stage_number();
    d.script_call("EndDelay()");
    run(d, 5, 1.f);
    CHECK_EQ(d.finale_stage_number(), stage);
    run(d, 11, 1.f);
    CHECK(d.finale_stage_number() > stage);
}

// v0.51.5 [Data] c1m4_atrium_finale: GasCanTouched/GasCanPoured. The 4th can touched or
// poured ends the first stage; the 8th poured (single player) readies the car.
TEST(c1m4_gas_cans_end_the_first_stage_and_ready_the_car) {
    director::Director d;
    d.start(1, 19);
    d.set_map("c1m4_atrium");
    CHECK(d.script_call("DirectorScript.MapScript.LocalScript.GasCanPoured()"));  // before the finale: an empty function
    d.finale_start(4);
    std::vector<director::Fire> fires;
    d.take_fires(&fires);
    auto fired = [&](const char* target, const char* input) {
        for (const director::Fire& f : fires)
            if (std::string(f.target) == target && std::string(f.input) == input) return true;
        return false;
    };
    for (int k = 0; k < 3; ++k) CHECK(d.script_call("DirectorScript.MapScript.LocalScript.GasCanTouched()"));
    fires.clear();
    d.take_fires(&fires);
    CHECK(!fired("@director", "EndCustomScriptedStage"));
    CHECK(d.script_call("DirectorScript.MapScript.LocalScript.GasCanPoured()"));
    fires.clear();
    d.take_fires(&fires);
    CHECK(fired("@director", "EndCustomScriptedStage"));
    CHECK(!fired("relay_car_ready", "trigger"));
    for (int k = 0; k < 6; ++k) d.script_call("GasCanPoured()");
    fires.clear();
    d.take_fires(&fires);
    CHECK(!fired("relay_car_ready", "trigger"));
    d.script_call("GasCanPoured()");  // the 8th
    fires.clear();
    d.take_fires(&fires);
    CHECK(fired("relay_car_ready", "trigger"));
}

TEST(c7m3_generators_start_and_advance_the_finale) {
    director::Director d;
    d.start(1, 20);
    d.set_map("c7m3_port");
    d.begin_script("c7m3_port");
    CHECK(d.script_call("DirectorScript.MapScript.LocalScript.GeneratorButtonPressed()"));
    std::vector<director::Fire> fires;
    d.take_fires(&fires);
    bool start = false;
    for (const director::Fire& f : fires) start |= std::string(f.input) == "ForceFinaleStart";
    CHECK(start);
    CHECK(std::string(d.script_name()).empty());
    d.finale_start(2);
    // Stages 1-2 are a panic and a tank (either order); then the delay waits on a generator.
    run(d, 200, 4.f);
    CHECK_EQ(d.finale_stage_number(), 3);
    CHECK(d.finale_stage() == director::FinaleStage::CustomDelay);
    CHECK(d.script_call("GeneratorButtonPressed()"));
    CHECK(d.finale_stage_number() >= 4);
}

TEST(a_standard_finale_runs_its_stages_then_escapes) {
    director::Director d;
    d.start(1, 14);
    d.finale_start(2);
    CHECK(d.finale_stage() == director::FinaleStage::HordeAttack1);
    Run r = run(d, 400, 6.f);
    // Two horde stages of [Bin] director_finale_panic_waves (2) waves each, the halftime and final
    // Tanks (each stage over when its Tank is dead), then the escape horde keeps coming.
    CHECK(d.finale_stage() == director::FinaleStage::HordeEscape);
    CHECK(r.out & director::kFinaleEscapeStarted);
    CHECK_EQ(r.finale_pauses, 2);
    CHECK_EQ(r.tanks, 2);
    CHECK(r.placed > 4 * 50);
    CHECK(!(r.out & director::kPanicEventFinished));
    d.escape_finished();
    r = run(d, 1, 6.f);
    CHECK(r.out & director::kFinaleWon);
    CHECK(r.out & director::kEscapeVehicleLeaving);
    CHECK(d.finale_stage() == director::FinaleStage::Won);
    CHECK_EQ(run(d, 30, 6.f).placed, 0);
}

TEST(a_gauntlet_runs_until_stopped) {
    director::Director d;
    d.start(1, 15);
    d.finale_start(1);
    CHECK(d.finale_stage() == director::FinaleStage::Gauntlet);
    Run r = run(d, 120, 4.f);
    // [Data] director_gauntlet: a mob of 5 (at the start, standing still) every 5 s.
    std::printf("  gauntlet: %d mobs, %d infected in 120 s\n", r.mob_count, r.mobs);
    CHECK(r.mob_count >= 10);
    CHECK_EQ(d.common_limit(), 7);
    CHECK(!(r.out & director::kFinaleEscapeStarted));
    d.gauntlet_stop();
    // v0.51: the final boss stage's Tank first; the escape once it is dead.
    r = run(d, 30, 4.f);
    CHECK_EQ(r.tanks, 1);
    CHECK(r.out & director::kFinaleEscapeStarted);
    CHECK(d.finale_stage() == director::FinaleStage::HordeEscape);
}

TEST(c1m1_flow_runs_from_the_start) {
    const std::string path = std::string(L4D2VITA_ROOT) + "/assets/converted/maps/c1m1_hotel.vnav";
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) { std::printf("  SKIP: no converted c1m1_hotel.vnav\n"); return; }
    std::fseek(f, 0, SEEK_END);
    const size_t n = static_cast<size_t>(std::ftell(f));
    std::fseek(f, 0, SEEK_SET);
    std::vector<uint32_t> buf((n + 3) / 4);
    CHECK(std::fread(buf.data(), 1, n, f) == n);
    std::fclose(f);
    vnavfmt::VnavView v;
    const char* err = nullptr;
    CHECK(vnavfmt::parse_vnav(buf.data(), n, &v, &err));
    navm::NavMesh nav;
    nav.init(v);
    // The rooftop start (task 13's spawn) and the hotel's far end.
    const float start[3] = {516, 5552, 2848};
    const int a = nav.find_area(start);
    CHECK(a >= 0);
    nav.compute_flow(a);
    uint32_t reached = 0;
    for (uint32_t i = 0; i < nav.area_count(); ++i) reached += nav.flow(static_cast<int>(i)) >= 0;
    std::printf("  %u of %u areas reached, farthest %.0f units\n", reached, nav.area_count(), nav.max_flow());
    CHECK(nav.flow(a) == 0.f);
    CHECK(reached > nav.area_count() / 2);
    CHECK(nav.max_flow() > 3000.f);
}

TEST(c1m1_wandering_population_fills_the_map_but_not_the_start) {
    const std::string path = std::string(L4D2VITA_ROOT) + "/assets/converted/maps/c1m1_hotel.vnav";
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) { std::printf("  SKIP: no converted c1m1_hotel.vnav\n"); return; }
    std::fseek(f, 0, SEEK_END);
    const size_t n = static_cast<size_t>(std::ftell(f));
    std::fseek(f, 0, SEEK_SET);
    std::vector<uint32_t> buf((n + 3) / 4);
    CHECK(std::fread(buf.data(), 1, n, f) == n);
    std::fclose(f);
    vnavfmt::VnavView v;
    const char* err = nullptr;
    CHECK(vnavfmt::parse_vnav(buf.data(), n, &v, &err));
    navm::NavMesh nav;
    nav.init(v);
    const float start[3] = {516, 5552, 2848};
    const int a = nav.find_area(start);
    CHECK(a >= 0);
    CHECK((nav.spawn_attr(a) & navm::kNavPlayerStart) != 0);  // the start room: the director waits here
    nav.compute_flow(a);
    wander::Population pop;
    pop.populate(nav, wander::kDensity, 12345);
    std::printf("  total wandering population = %d wanderers\n", pop.total());
    CHECK(pop.total() > 40);
    CHECK_EQ(pop.left(), pop.total());
    for (uint32_t i = 0; i < nav.area_count(); ++i)
        if (nav.spawn_attr(static_cast<int>(i)) & (navm::kNavPlayerStart | navm::kNavCheckpoint | navm::kNavEmpty))
            CHECK_EQ(pop.count(static_cast<int>(i)), 0);
    // Nearest first, within the range, and none behind the survivor's progress.
    int areas[64];
    const int k = pop.candidates(nav, start, 550.f, 1500.f, -1.f, areas, 64);
    CHECK(k > 0);
    float last = 0;
    for (int i = 0; i < k; ++i) {
        const vnavfmt::VnavArea& r = nav.area(areas[i]);
        const float x = std::fmin(std::fmax(start[0], r.x0), r.x1), y = std::fmin(std::fmax(start[1], r.y0), r.y1);
        const float dz = nav.height(areas[i], x, y) - start[2];
        const float d = std::sqrt((x - start[0]) * (x - start[0]) + (y - start[1]) * (y - start[1]) + dz * dz);
        CHECK(d >= 549.f && d <= 1501.f);
        CHECK(d >= last - 0.01f);
        last = d;
    }
    const int k2 = pop.candidates(nav, start, 0.f, 1e9f, 2000.f, areas, 64);
    for (int i = 0; i < k2; ++i) CHECK(nav.flow(areas[i]) >= 2000.f);
    // Spawned ones leave the area; one that never noticed the survivor can come back.
    const int one = areas[0], had = pop.count(one);
    pop.take(one, had);
    CHECK_EQ(pop.count(one), 0);
    pop.give_back(one);
    CHECK_EQ(pop.count(one), 1);
}

// v0.57.1 [Bin] survival: PanicEvent starts the round; a mega mob at once, the first Tank at
// half the tank interval (40 s), the special limits up after 60 s, a lull after the first
// Tank stage, no wanderers or mob timer.
TEST(survival_rounds_follow_the_games_schedule) {
    director::Director d;
    d.start(1, 7);
    d.set_survival(true);
    director::Events ev;
    ev.in_start_area = true;
    for (int i = 0; i < 100; ++i) {
        const director::Orders o = d.update(0.1f, ev, 0);
        CHECK(o.wanderers == 0 && o.mob == 0 && o.horde == 0 && o.special == special::Class::None);
    }
    CHECK(!d.survival_running());
    d.panic_event(false);
    CHECK(d.survival_running() && d.take_survival_start() && !d.take_survival_start());
    CHECK(d.panic_stage() == director::PanicStage::None);  // the horde comes on the next update
    int hordes = 0, tanks = 0, specials = 0;
    float first_tank = -1, second_tank = -1;
    int wave_after_first = 0;
    for (int i = 0; i < 1300; ++i) {  // 130 s
        const director::Orders o = d.update(0.1f, ev, 0);
        if (o.horde > 0) ++hordes;
        if (o.special != special::Class::None) {
            ++specials;
            d.special_placed(o.special, true);
        }
        if (o.boss == special::Class::Tank) {
            if (first_tank >= 0 && second_tank < 0) second_tank = d.survival_time();
            if (first_tank < 0) first_tank = d.survival_time();
            ++tanks;
            d.boss_placed(o.boss, true);
            if (tanks == 1) wave_after_first = d.survival_wave();
        }
        CHECK(o.wanderers == 0 && o.mob == 0);
        if (i == 0) CHECK(d.panic_stage() != director::PanicStage::None);
    }
    CHECK(hordes > 0);
    CHECK(first_tank > 39.8f && first_tank < 40.3f);
    // Stage 0 has one Tank and one stage per lull: wave 2 and a 15 s lull; wave 2 is even, so the
    // tank interval drops 80 -> 60 and the next Tank comes 15 + 60 s later.
    CHECK_EQ(wave_after_first, 2);
    CHECK(second_tank > 114.8f && second_tank < 115.4f);
    CHECK_EQ(tanks, 2);
    CHECK(specials > 0);
    std::printf("  survival: first Tank at %.1f s, %d Tanks, %d specials in %.0f s\n", first_tank, tanks, specials, d.survival_time());
}

TEST_MAIN()

// v0.50: special infected pacing. [Bin] the first after director_special_initial_spawn_delay
// (30..60 s out of the start area), at most MaxSpecials alive ([Data] director_base: 2 in coop),
// one of each class, a class back director_special_respawn_interval (45 s) after its death;
// DominatorLimit 2.
TEST(specials_come_by_the_game_limits) {
    director::Director d;
    d.start(1, 5);
    director::Events ev;
    ev.threat_near = true;  // keep the pacing out of relax
    ev.damage = 100;
    int alive[special::kClassCount] = {};
    float first = -1, t = 0;
    int peak = 0, peak_dom = 0, spawned = 0;
    float hunter_died_at = -1, hunter_back_at = -1;
    std::vector<float> times;
    for (int i = 0; i < 3000; ++i, t += 0.1f) {  // 300 s
        for (int k = 0; k < special::kClassCount; ++k) ev.specials_alive[k] = alive[k], ev.specials_died[k] = 0;
        // Every 20 s from 100 s one special dies (the hunter first when there is one).
        if (t >= 100.f && std::fmod(t, 20.f) < 0.05f) {
            int k = alive[static_cast<int>(special::Class::Hunter)] ? static_cast<int>(special::Class::Hunter) : 0;
            for (int c = 1; c < special::kClassCount && !k; ++c)
                if (alive[c]) k = c;
            if (k) {
                alive[k] = 0;
                ev.specials_alive[k] = 0;
                ev.specials_died[k] = 1;
                if (k == static_cast<int>(special::Class::Hunter) && hunter_died_at < 0) hunter_died_at = t;
            }
        }
        const director::Orders o = d.update(0.1f, ev, 0);
        if (o.special != special::Class::None) {
            if (first < 0) first = t;
            CHECK(alive[static_cast<int>(o.special)] == 0);  // [Bin] each class limit 1
            ++alive[static_cast<int>(o.special)];
            ++spawned;
            times.push_back(t);
            if (o.special == special::Class::Hunter && hunter_died_at >= 0 && hunter_back_at < 0) hunter_back_at = t;
            d.special_placed(o.special, true);
        }
        int n = 0, dom = 0;
        for (int k = 1; k < special::kClassCount; ++k) {
            n += alive[k];
            if (special::dominator(static_cast<special::Class>(k))) dom += alive[k];
        }
        peak = std::max(peak, n);
        peak_dom = std::max(peak_dom, dom);
    }
    std::printf("  first special at %.0f s, %d spawned, peak %d alive (%d pinning); hunter died %.0f, back %.0f\n", first, spawned, peak,
                peak_dom, hunter_died_at, hunter_back_at);
    CHECK(first >= 30.f && first <= 61.f);
    CHECK_EQ(peak, 2);
    CHECK(peak_dom <= 2);
    if (hunter_died_at >= 0 && hunter_back_at >= 0) CHECK(hunter_back_at - hunter_died_at >= 45.f);
    // v0.50.1 [Bin] slots: a death sends its slot into the 45 s countdown, so with one dying
    // every 20 s no more than the 3 slots' worth spawn in any 45 s.
    int most = 0;
    for (size_t a = 0; a < times.size(); ++a) {
        int n = 0;
        for (size_t b = a; b < times.size() && times[b] - times[a] < 45.f; ++b) ++n;
        most = std::max(most, n);
    }
    std::printf("  most specials spawned in 45 s: %d (%d in all)\n", most, spawned);
    CHECK(most <= 3);
    CHECK(spawned <= 10);
}

// v0.59.1 [Bin] each class has its own start timer (30..60 s), so the first specials come one by
// one: over many rounds the first two are on average several seconds apart (the old shared timer
// sent them 1 s apart every time). And they come while the tempo relaxes too.
TEST(first_specials_arrive_one_by_one) {
    float gap_sum = 0;
    int rounds = 0, relax_spawns = 0;
    for (uint32_t seed = 1; seed <= 300; ++seed) {
        director::Director d;
        d.start(1, seed * 13);
        director::Events ev;  // calm: the director relaxes
        int alive[special::kClassCount] = {};
        float first = -1, second = -1, t = 0;
        for (int i = 0; i < 1200 && second < 0; ++i, t += 0.1f) {
            for (int k = 0; k < special::kClassCount; ++k) ev.specials_alive[k] = alive[k], ev.specials_died[k] = 0;
            const director::Orders o = d.update(0.1f, ev, 0);
            if (o.special == special::Class::None) continue;
            if (d.phase() == director::Phase::Relax) ++relax_spawns;
            ++alive[static_cast<int>(o.special)];
            d.special_placed(o.special, true);
            if (first < 0) first = t;
            else second = t;
        }
        if (first < 0 || second < 0) continue;
        CHECK(first >= 30.f - 0.2f && first <= 60.f + 0.2f);
        gap_sum += second - first;
        ++rounds;
    }
    const float mean_gap = rounds ? gap_sum / rounds : 0;
    std::printf("  first two specials: %.1f s apart on average (%d rounds), %d spawned while relaxing\n", mean_gap, rounds, relax_spawns);
    CHECK(rounds > 250);
    CHECK(mean_gap > 3.f);
    CHECK(relax_spawns > 0);
}

// v0.59.1 [Bin] MaxSpecials' default (no script setting it) by difficulty and the chapter's place;
// the finale and scripted panics bring classes back after 10 s instead of 45.
TEST(special_defaults_follow_the_game) {
    director::Director d;
    d.start(1, 3);
    d.set_progress(0, 5);
    CHECK_EQ(d.max_specials_now(), 2);  // director_base's MaxSpecials = 2 over the default
    // The game's scripts only, director_base not loaded: the table.
    d.set_vm_scripts(true);
    const int easy[5] = {1, 1, 1, 2, 2}, expert[5] = {3, 3, 3, 3, 3}, normal5[5] = {1, 2, 2, 3, 3};
    for (int p = 0; p < 5; ++p) {
        // A 5-chapter campaign: chapter index i gives progress min(i, 4), the last 4.
        director::Director e;
        e.set_vm_scripts(true);
        e.start(0, 1);
        e.set_progress(p, 5);
        CHECK_EQ(e.max_specials_now(), easy[p == 4 ? 4 : p]);
        e.start(3, 1);
        e.set_progress(p, 5);
        CHECK_EQ(e.max_specials_now(), expert[p]);
        e.start(1, 1);
        e.set_progress(p, 5);
        CHECK_EQ(e.max_specials_now(), normal5[p]);
    }
    // A 4-chapter campaign: index + 1 in between (chapter 2 of 4 is progress 2), the last 4.
    director::Director f;
    f.set_vm_scripts(true);
    f.start(1, 1);
    f.set_progress(1, 4);
    CHECK_EQ(f.max_specials_now(), 2);
    f.set_progress(2, 4);
    CHECK_EQ(f.max_specials_now(), 3);
    f.set_progress(3, 4);
    CHECK_EQ(f.max_specials_now(), 3);
    // Outside a finale the respawn interval is 45 s.
    CHECK(fabsf(d.special_respawn_now() - 45.f) < 0.01f);
}

// v0.51 [Bin] the boss plan: a Witch on a first or finale map means no Tank; flows within the
// map kind's range; both at least versus_boss_padding_min apart.
TEST(boss_plan_follows_the_maps_ranges) {
    int tanks = 0, witches = 0, both_first = 0;
    for (uint32_t seed = 1; seed <= 400; ++seed) {
        for (int kind = 0; kind < 3; ++kind) {
            director::Director d;
            d.start(1, seed * 7 + kind);
            d.plan_bosses(kind, 10000.f);
            const float lo = kind == 0 ? 5000.f : 2500.f, hi = kind == 0 ? 7500.f : kind == 2 ? 6000.f : 9000.f;
            const float t = d.tank_flow(), w = d.witch_flow();
            if (t >= 0) {
                ++tanks;
                CHECK(t >= lo - 1.f && t <= hi + 1.f);
            }
            if (w >= 0) {
                ++witches;
                CHECK(w >= lo - 1.f && w <= hi + 1.f);
            }
            if (t >= 0 && w >= 0) {
                if (kind != 1) ++both_first;
                CHECK(fabsf(t - w) >= 1000.f - 1.f);
            }
        }
    }
    std::printf("  boss plans: %d Tanks, %d Witches in 1200 maps\n", tanks, witches);
    CHECK_EQ(both_first, 0);
    CHECK(tanks > 100 && witches > 300);
}

// v0.51: the planned boss is ordered once the survivor's flow + 2200 reaches it, after leaving the
// start area, and not again once placed.
TEST(the_planned_boss_comes_when_the_survivor_nears_it) {
    director::Director d;
    bool found = false;
    for (uint32_t seed = 1; seed < 200 && !found; ++seed) {
        d.start(1, seed);
        d.plan_bosses(1, 20000.f);
        found = d.witch_flow() >= 0 && d.tank_flow() < 0;
    }
    CHECK(found);
    const float wf = d.witch_flow();
    int ordered = 0;
    float at = -1;
    for (int i = 0; i < 2000; ++i) {
        director::Events ev;
        ev.flow = i * 10.f;
        const director::Orders o = d.update(0.1f, ev, 0);
        if (o.boss == special::Class::Witch) {
            ++ordered;
            if (at < 0) at = ev.flow;
            d.boss_placed(o.boss, true);
        }
    }
    CHECK_EQ(ordered, 1);
    CHECK(at >= wf - 2200.f - 10.f && at <= wf - 2200.f + 10.f);
}
