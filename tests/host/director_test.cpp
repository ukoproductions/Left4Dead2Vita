// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// The AI Director's pacing (source/game/director.h) and the nav flow it reads
// (navm::NavMesh::compute_flow, on the converted c1m1 nav when present).
#include <algorithm>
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
    for (int i = 0; i < static_cast<int>(secs * 10 + 0.5f); ++i) {
        const director::Orders o = d.update(0.1f, ev, living);
        if (o.mob) last.mob = o.mob, last.mob_direction = o.mob_direction;
        d.mob_placed(o.mob);
        last.common_limit = o.common_limit;
        last.wanderers = o.wanderers;
    }
    return last;
}

// One event of `strength` for survivor `slot`, once.
void feel(director::Director& d, int slot, int strength, director::Events ev = director::Events()) {
    if (ev.team_n <= slot) ev.team_n = slot + 1;
    ev.team[slot].felt.event(strength);
    d.update(0.1f, ev, 0);
}

// A director whose round opens with the build-up (or, `relax`, with a rest).
void open(director::Director& d, bool relax, int difficulty = 1, uint32_t seed = 1) {
    for (;; ++seed) {
        d.start(difficulty, seed);
        if ((d.phase() == director::Phase::Relax) == relax) return;
    }
}

bool near(float a, float b, float by = 1e-3f) { return std::fabs(a - b) < by; }

}  // namespace

// [Bin] docs/SPEC_director.md section 1.
TEST(stress_events_have_the_games_weights) {
    using special::Class;
    CHECK_EQ(stress::hurt(19, 100, false), 2);
    CHECK_EQ(stress::hurt(20, 100, false), 3);
    CHECK_EQ(stress::hurt(50, 100, false), 4);
    CHECK_EQ(stress::hurt(90, 100, true), 3);
    CHECK_EQ(stress::went_down(0), 5);
    CHECK_EQ(stress::went_down(1), 4);
    CHECK_EQ(stress::death(Class::Tank, 100, 0), 4);
    CHECK_EQ(stress::death(Class::Witch, 499, 0), 3);
    CHECK_EQ(stress::death(Class::Hunter, 100, 0), 2);
    CHECK_EQ(stress::death(Class::Hunter, 200, 0), 1);
    CHECK_EQ(stress::death(Class::None, 100, 200), 2);
    CHECK_EQ(stress::death(Class::None, 100, 20), 1);
    CHECK_EQ(stress::death(Class::None, 499, 200), 1);
    CHECK_EQ(stress::death(Class::Tank, 500, 0), 0);
    stress::Felt f;
    CHECK(!f.any());
    f.event(2);
    f.event(4);
    CHECK(near(f.raise, 0.3f) && !f.full && f.hold == 5.f);
    f.event(5);
    stress::Level l;
    l.feel(f.take());
    CHECK(l.value == 1.f && !f.any());
}

TEST(a_round_opens_with_a_rest_or_the_build_up) {
    int relax = 0;
    float longest = 0;
    for (uint32_t seed = 1; seed <= 200; ++seed) {
        director::Director d;
        d.start(1, seed * 7919);
        if (d.phase() != director::Phase::Relax) {
            CHECK(d.phase() == director::Phase::BuildUp);
            continue;
        }
        ++relax;
        for (int i = 0; i < 400 && d.phase() == director::Phase::Relax; ++i) d.update(0.1f, director::Events(), 0);
        CHECK(d.phase() == director::Phase::BuildUp);
        longest = std::max(longest, d.phase_time());
    }
    std::printf("  %d of 200 rounds open with a rest\n", relax);
    CHECK(relax > 70 && relax < 130);  // [Bin] RandomFloat(-30, 30): half of them, up to 30 s
}

TEST(nothing_comes_while_in_the_start_area_but_the_rest_runs_on) {
    director::Director d;
    open(d, true);
    director::Events in;
    in.in_start_area = true;
    const director::Orders o = step(d, 600.f, in);
    CHECK(d.phase() == director::Phase::Relax);  // nothing steps the tempo
    CHECK_EQ(o.mob, 0);
    CHECK(o.wanderers);  // the map is still populated
    CHECK(!d.option(director::kLockTempo, 0));
    d.update(0.1f, director::Events(), 0);  // out: the rest was over long ago
    CHECK(d.phase() == director::Phase::BuildUp);
    // [Bin] the first mob: a quarter of the shortest interval to the longest.
    CHECK(d.mob_timer() >= 0.25f * 90.f - 0.2f && d.mob_timer() <= 180.f);
}

TEST(relax_ends_early_after_3000_units_of_flow) {
    director::Director d;
    open(d, true);
    director::Events ev;
    ev.flow = 100;
    d.update(0.05f, ev, 0);
    ev.flow = 3050;
    d.update(0.05f, ev, 0);
    CHECK(d.phase() == director::Phase::Relax);
    ev.flow = 3200;
    d.update(0.05f, ev, 0);
    CHECK(d.phase() == director::Phase::BuildUp);
}

TEST(intensity_rises_holds_five_seconds_and_falls_in_thirty) {
    director::Director d;
    open(d, false);
    feel(d, 0, 4);  // a heavy blow: intensity_factor
    CHECK(near(d.intensity(), 0.25f));
    feel(d, 0, 3);
    CHECK(near(d.intensity(), 0.375f));
    feel(d, 0, 5);
    CHECK(d.intensity() == 1.f);
    director::Events calm;
    step(d, 4.8f, calm);
    CHECK(d.intensity() == 1.f);
    step(d, 15.1f, calm);  // then 1/30 per second
    std::printf("  after 15 s of decay: %.2f\n", d.intensity());
    CHECK(near(d.intensity(), 0.5f, 0.01f));
    // Seeing a threat, or bleeding, only holds it.
    director::Events see;
    see.team_n = 1;
    see.team[0].felt.keep(stress::kThreatHold);
    const float was = d.intensity();
    step(d, 10.f, see);
    CHECK(d.intensity() == was);
}

// v0.62.4 [Bin] each survivor's own intensity; the director goes by the highest of the living.
TEST(each_survivor_has_an_intensity_and_the_highest_living_counts) {
    director::Director d;
    open(d, false);
    director::Events ev;
    ev.team_n = 3;
    ev.team[1].felt.event(4);
    d.update(0.1f, ev, 0);
    CHECK(near(d.intensity(), 0.25f));
    CHECK(d.intensity_of(0) == 0.f);
    CHECK(near(d.intensity_of(1), 0.25f));
    ev.team[1].felt = stress::Felt();
    ev.team[2].felt.event(5);
    d.update(0.1f, ev, 0);
    CHECK(d.intensity() == 1.f);
    CHECK(near(d.intensity_of(1), 0.25f));
    ev.team[2].felt = stress::Felt();
    ev.team[2].alive = false;  // it dies: only the others count
    d.update(0.1f, ev, 0);
    CHECK(near(d.intensity(), 0.25f));
}

TEST(peak_sustains_fades_then_relaxes) {
    director::Director d;
    open(d, true);
    director::Events ev;
    while (d.phase() == director::Phase::Relax) d.update(0.1f, ev, 0);
    CHECK(d.phase() == director::Phase::BuildUp);
    // Out of a rest a peak counts after 15 s of build-up, however tense they are.
    feel(d, 0, 5, ev);
    CHECK(d.phase() == director::Phase::BuildUp);
    director::Events tense;
    tense.team_n = 1;
    tense.team[0].felt.event(5);
    step(d, 15.f, tense);
    CHECK(d.phase() == director::Phase::SustainPeak);
    step(d, 5.1f, tense);
    CHECK(d.phase() == director::Phase::PeakFade);
    director::Orders o = step(d, 2.f, tense);
    CHECK(!o.wanderers);  // nothing new while the peak fades
    CHECK(d.phase() == director::Phase::PeakFade);
    // 5 s to the decay, 3 more to below 0.9: a fight with nobody hurt does not hold it up.
    director::Events fight;
    fight.in_combat = true;
    step(d, 8.3f, fight);
    CHECK(d.phase() == director::Phase::Relax);
    o = step(d, 1.f);
    CHECK(!o.wanderers);  // still tense (above 0.3): no wanderers yet
    o = step(d, 20.f);
    CHECK(o.wanderers);
    // A Tank after them keeps the peak from ending, until they have left it 3000 behind.
    open(d, false);
    feel(d, 0, 5);
    step(d, 5.2f);
    CHECK(d.phase() == director::Phase::PeakFade);
    director::Events tank;
    tank.tanks_awake = 1;
    tank.flow = 100;
    step(d, 60.f, tank);
    CHECK(d.phase() == director::Phase::PeakFade);
}

TEST(mobs_come_on_the_timer_during_build_up_mostly_from_behind) {
    int mobs = 0, behind = 0, min_size = 1000, max_size = 0;
    float latest = 0;
    for (uint32_t seed = 1; seed <= 400; ++seed) {
        director::Director d;
        d.start(1, seed);
        director::Events ev;
        ev.in_checkpoint = seed % 2 == 0;  // half the time someone stays in the saferoom: it does not grow
        for (int i = 0; i < 2400; ++i) {
            const director::Orders o = d.update(0.1f, ev, 5);
            if (!o.mob) continue;
            CHECK(d.phase() == director::Phase::BuildUp);
            ++mobs;
            latest = std::max(latest, i * 0.1f);
            CHECK(o.mob_direction == director::kSpawnBehind || o.mob_direction == director::kSpawnAnywhere);
            behind += o.mob_direction == director::kSpawnBehind;
            if (ev.in_checkpoint) CHECK_EQ(o.mob, 10);
            min_size = std::min(min_size, o.mob);
            max_size = std::max(max_size, o.mob);
            break;
        }
    }
    std::printf("  %d mobs from 400 starts, the last after %.0f s, %d from behind, sizes %d..%d\n", mobs, latest, behind, min_size, max_size);
    CHECK_EQ(mobs, 400);
    CHECK(latest <= 181.f);                   // [Bin] RandomFloat(0.25 x 90, 180) from leaving
    CHECK(behind > 260 && behind < 340);      // z_spawn_mobs_behind_chance 75
    CHECK(min_size == 10 && max_size == 30);  // 10 + 0.00125 t^2, 30 at most
}

// [Bin] what CommonLimit has no room for waits; the mob's timer starts afresh.
TEST(a_mob_waits_for_room) {
    director::Director d;
    open(d, false);
    d.update(0.1f, director::Events(), 20);
    d.reset_mob_timer();
    director::Orders o = d.update(0.1f, director::Events(), 20);
    CHECK(o.mob == 10 && o.common_limit == 25);  // [Ours, Vita] z_common_limit 30 capped at 25
    CHECK(o.mob_afresh);
    d.mob_placed(5);
    CHECK_EQ(d.mob_pending(), 5);
    o = d.update(0.1f, director::Events(), 25);
    CHECK(o.mob == 5 && !o.mob_afresh);
    CHECK(d.mob_timer() > 89.f);
}

// [Bin] a chapter takes over the last one's timer, never less than 30 s of it.
TEST(the_mob_timer_goes_on_in_the_next_chapter) {
    director::Director d;
    for (float left : {4.f, 77.f}) {
        d.start(1, 3);
        d.carry_mob_timer(left);
        d.update(0.1f, director::Events(), 0);
        CHECK(near(d.mob_timer(), std::max(left, 30.f), 0.11f));
    }
}

// [Bin] a Tank after them puts mobs off, unless they left it behind; so does an arena in which
// every survivor stands while its event has not begun.
TEST(a_tank_or_an_arena_puts_mobs_off) {
    director::Director d;
    director::Events ev;
    open(d, false);
    ev.flow = 1000;
    ev.tanks_awake = 1;
    d.update(0.1f, ev, 0);
    d.reset_mob_timer();
    CHECK_EQ(d.update(0.1f, ev, 0).mob, 0);
    CHECK(d.mob_timer() > 89.f);
    ev.flow = 2501;
    d.update(0.1f, ev, 0);
    d.reset_mob_timer();
    CHECK(d.update(0.1f, ev, 0).mob > 0);
    open(d, false);
    ev = director::Events();
    ev.one_in_arena = ev.all_in_arena = true;
    d.update(0.1f, ev, 0);
    d.reset_mob_timer();
    CHECK_EQ(d.update(0.1f, ev, 0).mob, 0);
    ev.all_in_arena = false;
    CHECK(d.update(0.1f, ev, 0).mob > 0);
}

// [Bin] bile: the infected that heard come, a mob makes up the numbers.
TEST(bile_calls_what_is_missing) {
    director::Director d;
    open(d, false);
    d.update(0.1f, director::Events(), 0);
    d.vomit_mob(12);
    director::Orders o = d.update(0.1f, director::Events(), 0);
    CHECK_EQ(o.mob, 18);
    CHECK_EQ(o.mob_direction, director::kSpawnNearItVictim);
    d.vomit_mob(20);  // another: not on top of those still to come
    CHECK_EQ(d.mob_pending(), 18);
    d.mob_placed(18);
    d.vomit_mob(30);
    CHECK_EQ(d.mob_pending(), 0);
}

namespace {
// Runs the director with the infected it asks for "placed" at once and killed after `fight`
// seconds (the survivors in combat until then); returns the Out bits seen and counts.
struct Run {
    uint32_t out = 0;
    int placed = 0;               // infected of mobs and waves
    int finale_pauses = 0;
    int mobs = 0;                 // mobs called (asked for afresh)
    int stages = 0;               // OnCustomPanicStageFinished
    int panics = 0, panic_ends = 0;
    int warnings = 0;
    int tanks = 0;                // v0.51: Tanks placed
};
Run run(director::Director& d, float secs, float fight, float flow_per_s = 0) {
    Run r;
    static float flow = 0;
    float threat_left = 0;
    float tank_left = 0;  // v0.51: a placed Tank lives `fight` seconds
    if (flow_per_s == 0) flow = 0;
    for (int i = 0; i < static_cast<int>(secs * 10); ++i) {
        director::Events ev;
        ev.flow = flow += flow_per_s * 0.1f;
        ev.in_combat = threat_left > 0 || tank_left > 0;
        ev.specials_alive[static_cast<int>(special::Class::Tank)] = ev.tanks_awake = tank_left > 0 ? 1 : 0;
        const director::Orders o = d.update(0.1f, ev, threat_left > 0 ? 10 : 0);
        threat_left -= 0.1f;
        tank_left -= 0.1f;
        if (o.boss == special::Class::Tank) {
            d.boss_placed(o.boss, true);
            ++r.tanks;
            tank_left = fight;
        }
        if (o.mob) {
            d.mob_placed(o.mob);
            r.placed += o.mob;
            threat_left = fight;
        }
        r.mobs += o.mob_afresh;
        r.warnings += o.mega_mob_warning;
        if (o.out & director::kCustomPanicStageFinished) ++r.stages;
        if (o.out & director::kFinalePause) ++r.finale_pauses;
        if (o.out & director::kPanicEventStarted) ++r.panics;
        if (o.out & director::kPanicEventFinished) ++r.panic_ends;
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

// [Bin] docs/SPEC_director.md section 4: 1..2 s, the warning, the mob 2..4 s later, and 10 s after
// the last of it has come the event is over.
TEST(a_panic_event_is_one_mega_mob_then_finishes) {
    director::Director d;
    open(d, false, 1, 11);
    d.panic_event(false);
    CHECK(d.panic_stage() == director::PanicStage::InitialDelay);
    const Run r = run(d, 30, 8.f);
    CHECK_EQ(r.placed, 50);  // z_mega_mob_size
    CHECK_EQ(r.panics, 1);
    CHECK_EQ(r.warnings, 1);
    CHECK_EQ(r.panic_ends, 1);
    CHECK_EQ(r.finale_pauses, 0);
    CHECK(d.panic_stage() == director::PanicStage::Done);
    CHECK(d.mob_timer() > 60.f);  // the mobs' timer starts afresh
    // The map's PanicEvent is refused for 90 s, ForcePanicEvent only for 3.
    d.panic_event(false);
    CHECK(d.panic_stage() == director::PanicStage::Done);
    d.panic_event(true);
    CHECK(d.panic_stage() == director::PanicStage::InitialDelay);
    d.reset_mob_timer();
    step(d, 1.f);
    d.panic_event(true);  // within 3 s: the running one goes on
    director::Orders o = step(d, 1.05f);
    CHECK(d.panic_stage() != director::PanicStage::InitialDelay);
    CHECK_EQ(o.mob, 0);  // no timer mob while it lasts
    step(d, 91.f);
    d.panic_event(false);
    CHECK(d.panic_stage() == director::PanicStage::InitialDelay);
}

// [Bin] a panic event that starts with a survivor in a FINALE or BATTLEFIELD area is that arena's:
// its mob comes from there, and late in a campaign there are two waves. Once a round.
TEST(an_arena_has_its_own_panic_event) {
    director::Director d;
    open(d, false, 1, 11);
    d.set_progress(3, 5);
    director::Events ev;
    ev.one_in_arena = ev.all_in_arena = true;
    d.update(0.1f, ev, 0);
    d.panic_event(true);
    int waves = 0;
    for (int i = 0; i < 400; ++i) {
        const director::Orders o = d.update(0.1f, ev, 0);
        if (d.panic_stage() != director::PanicStage::Done) CHECK(o.mob_areas == director::MobAreas::Battlefield);
        waves += o.mob_afresh;
        d.mob_placed(o.mob);
    }
    CHECK_EQ(waves, 2);
    CHECK(d.panic_stage() == director::PanicStage::Done);
    CHECK(d.update(0.1f, ev, 0).mob_areas == director::MobAreas::Normal);
    d.panic_event(true);
    CHECK(d.update(0.1f, ev, 0).mob_areas == director::MobAreas::Normal);
}

TEST(an_onslaught_script_sends_mobs_on_its_short_timer_until_end_script) {
    director::Director d;
    open(d, false, 1, 12);
    CHECK(d.begin_script("c2_fairgrounds_onslaught"));
    CHECK(std::string(d.script_name()) == "c2_fairgrounds_onslaught");
    // [Data] MobSpawnMinTime 1, MobSpawnMaxTime 2, MobMinSize 20, MobMaxSize 30, relax 1-5 s.
    Run r = run(d, 60, 6.f);
    std::printf("  onslaught: %d mobs, %d infected in 60 s\n", r.mobs, r.placed);
    CHECK(r.mobs >= 30 && r.mobs <= 60);
    CHECK(r.placed >= 30 * 20);
    CHECK(!(r.out & director::kPanicEventFinished));
    d.end_script();
    CHECK(std::string(d.script_name()).empty());
    r = run(d, 60, 6.f);
    CHECK(r.mobs <= 1);  // back to the cvars: one mob in 90-180 s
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
// lower limits stand, and a panic wave still totals z_mega_mob_size, as room frees.
TEST(the_vita_cap_holds_over_every_layer) {
    director::Director d;
    open(d, false, 1, 21);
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
        const int now = std::min(o.mob, o.common_limit - living);
        if (now > 0) {
            d.mob_placed(now);
            living += now;
            total += now;
        }
        if (living > peak) peak = living;
        if (i % 5 == 0 && living > 0) --living;  // two killed a second
    }
    std::printf("  panic wave: %d placed in all, at most %d living\n", total, peak);
    CHECK_EQ(total, 50);
    CHECK_EQ(peak, 25);
}

TEST(begin_script_options_override_the_finale_script) {
    director::Director d;
    d.start(1, 16);
    d.set_map("c4m5_milltown_escape");
    d.finale_start(2);
    CHECK(d.finale_stage() == director::FinaleStage::CustomDelay);  // [Bin] 5 s before the first stage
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
    open(d, false, 1, 17);
    d.set_map("c2m5_concert");
    d.finale_start(2);
    CHECK(d.finale_stage() == director::FinaleStage::CustomDelay);
    CHECK_EQ(d.finale_stage_number(), 0);
    Run r = run(d, 4.8f, 6.f);
    CHECK_EQ(r.stages, 0);
    r = run(d, 0.4f, 6.f);
    CHECK(d.finale_stage() == director::FinaleStage::CustomPanic);
    CHECK_EQ(d.finale_stage_number(), 1);
    CHECK_EQ(r.stages, 1);  // [Bin] OnCustomPanicStageFinished with every stage that begins, the first too
    r = run(d, 900, 6.f);
    std::printf("  c2m5: %d stages finished, %d pauses, %d infected\n", r.stages, r.finale_pauses, r.placed);
    // [Data] 9 stages: panic, panic, delay, tank, delay, panic x2, delay, tank, delay.
    CHECK_EQ(r.stages, 9);
    CHECK_EQ(r.finale_pauses, 1);  // [Bin] between the two waves of a panic
    CHECK(r.out & director::kFinaleEscapeStarted);
    CHECK(d.finale_stage() == director::FinaleStage::HordeEscape);
    CHECK(r.tanks >= 3);  // two, then the escape's
    CHECK(r.placed >= 4 * 50);
}

TEST(a_scripted_panic_runs_its_stages_then_finishes) {
    director::Director d;
    open(d, false, 1, 18);
    d.scripted_panic("c3m1_minifinale");
    CHECK(d.event() == director::Event::ScriptedPanic);
    CHECK(d.finale_stage() == director::FinaleStage::None);  // no finale
    const Run r = run(d, 120, 6.f);
    CHECK_EQ(r.stages, 3);  // [Data] two waves, then 1 s; [Bin] and once at the end
    CHECK_EQ(r.placed, 100);
    CHECK_EQ(r.panic_ends, 1);
    CHECK(!d.take_finale_change());  // [Bin] no finale music
    CHECK(d.event() == director::Event::None);
    // [Bin] the game's own doing: the state stays that of the last stage, so after a scripted panic
    // that ends in a delay no timer mob comes.
    d.reset_mob_timer();
    CHECK_EQ(run(d, 200, 1.f).placed, 0);
}

// v0.56.1 [Bin] with the game's scripts in charge: a scripted stage's script is loaded (into
// LocalScript) before OnBeginCustomFinaleStage, only the scripts' options count, and none of
// our hand-written versions runs.
static std::vector<std::string> g_calls;
TEST(game_scripts_load_a_scripted_stage_before_its_begin_call) {
    director::Director d;
    open(d, false, 1, 20);
    d.set_map("c1m4_atrium");
    d.set_vm_scripts(true);
    g_calls.clear();
    d.on_scripted_stage = [](const char* s) { g_calls.push_back(std::string("load ") + s); };
    d.on_stage = [](int n, int t) { g_calls.push_back("begin " + std::to_string(n) + " " + std::to_string(t)); };
    d.on_end_script = [] { g_calls.push_back("end"); };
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
    step(d, 5.2f);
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
    step(d, 5);
    CHECK_EQ(d.finale_stage_number(), 1);
    step(d, 11);
    CHECK_EQ(d.finale_stage_number(), 2);
    CHECK(g_calls.size() == 4 && g_calls[2] == "end" && g_calls[3] == "begin 2 0");
    CHECK(d.take_finale_change());
}

TEST(a_scavenge_finale_waits_on_its_delay_timer) {
    director::Director d;
    open(d, false, 1, 19);
    d.set_map("c1m4_atrium");
    d.finale_start(4);
    step(d, 5.2f);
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
    const float mega = d.option(director::kMegaMobSize, 0);
    CHECK(mega >= 20 && mega < 40);  // [Data] MegaMobMinSize..MaxSize
    run(d, 40, 4.f);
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
    step(d, 5.2f);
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
    open(d, false, 1, 20);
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
    open(d, false, 1, 14);
    d.finale_start(0);
    CHECK(d.finale_stage() == director::FinaleStage::HordeAttack1);
    CHECK(d.option(director::kLockTempo, 0) == 0);  // no script's doing: a finale locks the tempo itself
    std::vector<int> states;
    Run r;
    int waves_before_escape = 0;
    for (int i = 0; i < 400; ++i) {
        const Run a = run(d, 1, 6.f, 1.f);
        r.out |= a.out;
        r.tanks += a.tanks;
        r.placed += a.placed;
        r.finale_pauses += a.finale_pauses;
        const int now = static_cast<int>(d.finale_stage());
        if (states.empty() || states.back() != now) states.push_back(now);
        if (now != 6) waves_before_escape += a.mobs;
    }
    // [Bin] waves, Tank, waves, Tank, the escape; the pauses are the four of the stages and the
    // two between the waves.
    CHECK(states == (std::vector<int>{1, 2, 4, 5, 6}));
    CHECK_EQ(waves_before_escape, 4);
    CHECK(r.out & director::kFinaleEscapeStarted);
    CHECK_EQ(r.finale_pauses, 6);
    CHECK(r.tanks > 2);  // and the escape's
    CHECK(r.placed > 4 * 50);
    d.escape_finished();
    r = run(d, 1, 6.f);
    CHECK(r.out & director::kFinaleWon);
    CHECK(r.out & director::kEscapeVehicleLeaving);
    CHECK(d.finale_stage() == director::FinaleStage::Won);
    CHECK_EQ(run(d, 30, 6.f).placed, 0);
}

TEST(a_gauntlet_runs_until_stopped) {
    using director::FinaleStage;
    director::Director d;
    open(d, false, 1, 15);
    d.finale_start(1);
    CHECK(d.finale_stage() == FinaleStage::GauntletStart);
    Run r = run(d, 0.1f, 1.f);
    CHECK_EQ(r.mobs, 1);  // [Bin] one at once
    // [Data] director_gauntlet: a mob of 5 every 5 s; [Bin] and who stands still gets longer and
    // longer rests, 5 s more every 10 s up to 30, before the next.
    r = run(d, 119.9f, 0.5f);
    std::printf("  gauntlet: %d mobs, %d infected in 120 s of standing\n", r.mobs, r.placed);
    CHECK(r.mobs >= 4 && r.mobs <= 9);
    CHECK_EQ(d.common_limit(), 7);
    // Moving on brings the next within a second of every 500 units.
    r = run(d, 60, 0.5f, 220.f);
    std::printf("  and %d mobs in 60 s of running\n", r.mobs);
    CHECK(r.mobs >= 20);
    director::Events ev;
    ev.flow = 30000;
    director::Orders o = d.update(0.1f, ev, 0);
    CHECK(o.mob_areas == director::MobAreas::NearFinale);
    // GauntletStopPanic: once the last common is dead, a Tank ...
    d.gauntlet_stop();
    CHECK(d.finale_stage() == FinaleStage::GauntletBossIncoming);
    step(d, 1.f, ev, 3);
    CHECK(d.finale_stage() == FinaleStage::GauntletBossIncoming);
    d.update(0.1f, ev, 0);
    CHECK(d.finale_stage() == FinaleStage::GauntletBoss);
    d.gauntlet_stop();  // lost: the Tank first
    CHECK(d.finale_stage() == FinaleStage::GauntletBoss);
    int tanks = 0;
    for (int i = 0; i < 300; ++i) {
        ev.tanks_awake = tanks && i < 200 ? 1 : 0;
        o = d.update(0.1f, ev, 0);
        if (o.boss == special::Class::Tank) {
            ++tanks;
            d.boss_placed(o.boss, true);
        }
    }
    CHECK_EQ(tanks, 1);
    CHECK(d.finale_stage() == FinaleStage::GauntletHorde || d.finale_stage() == FinaleStage::GauntletBonusTime);
    // ... then the second GauntletStopPanic: only chased from now on, and no word of an escape.
    d.gauntlet_stop();
    CHECK(d.finale_stage() == FinaleStage::GauntletEscape);
    d.mob_placed(d.mob_pending());
    r = run(d, 60, 0.5f);
    CHECK(d.finale_stage() == FinaleStage::GauntletEscape);
    CHECK(r.mobs >= 11);  // every MobSpawnMinTime
    CHECK(r.tanks >= 1);  // 20 s after none is awake
    CHECK(!(r.out & director::kFinaleEscapeStarted));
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
    // v0.66.0 the end saferoom is past the lift, which this test does not have: as far as one can walk.
    nav.compute_flow(a);
    std::vector<std::pair<float, int>> far;
    for (uint32_t i = 0; i < nav.area_count(); ++i) far.push_back({nav.flow(static_cast<int>(i)), static_cast<int>(i)});
    std::sort(far.begin(), far.end());
    while (nav.goal() < 0 && !far.empty()) nav.compute_flow(a, far.back().second), far.pop_back();
    CHECK(nav.goal() >= 0);
    nav.compute_route(nullptr);
    areas::State st;
    st.reset(&nav, nullptr);
    wander::Population pop;
    uint32_t rng = 12345;
    const int total = pop.place(nav, &st, wander::kDensity, &rng);
    std::printf("  route %.0f units, %d wanderers\n", nav.route_length(), total);
    CHECK_EQ(total, static_cast<int>(nav.route_length() * 0.03f + 0.5f));
    CHECK(total > 100);
    CHECK_EQ(pop.left(st, nav), total);
    for (uint32_t i = 0; i < nav.area_count(); ++i)
        if (nav.spawn_attr(static_cast<int>(i)) & (navm::kNavPlayerStart | navm::kNavCheckpoint | navm::kNavEmpty))
            CHECK_EQ(st.population(static_cast<int>(i)), 0);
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
        CHECK(!o.wanderers && o.mob == 0 && o.special == special::Class::None);
    }
    CHECK(!d.survival_running());
    d.panic_event(false);
    CHECK(d.survival_running() && d.take_survival_start() && !d.take_survival_start());
    int hordes = 0, warnings = 0, tanks = 0, specials = 0;
    float first_tank = -1, second_tank = -1;
    int wave_after_first = 0;
    for (int i = 0; i < 1300; ++i) {  // 130 s
        const director::Orders o = d.update(0.1f, ev, 0);
        if (o.mob_afresh) {
            ++hordes;
            CHECK_EQ(o.mob, 50);
        }
        warnings += o.mega_mob_warning;
        d.mob_placed(o.mob);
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
        CHECK(!o.wanderers);
        CHECK(d.panic_stage() == director::PanicStage::Done);  // [Bin] its hordes are no panic events
    }
    CHECK_EQ(warnings, 3);  // [Bin] at once, 60 s later, 58 s after that
    CHECK_EQ(hordes, 3);
    CHECK(first_tank > 39.8f && first_tank < 40.3f);
    // Stage 0 has one Tank and one stage per lull: wave 2 and a 15 s lull; wave 2 is even, so the
    // tank interval drops 80 -> 60 and the next Tank comes 15 + 60 s later.
    CHECK_EQ(wave_after_first, 2);
    CHECK(second_tank > 114.8f && second_tank < 115.4f);
    CHECK_EQ(tanks, 2);
    CHECK(specials > 0);
    std::printf("  survival: first Tank at %.1f s, %d Tanks, %d specials in %.0f s\n", first_tank, tanks, specials, d.survival_time());
}

// v0.66.0 [Bin] (0x10275700 on) a mutation's "cm_" options come before all the others.
TEST(mutation_options) {
    using namespace director;
    CHECK_EQ(std::string(mutation_key_name(kCommonLimit)), "cm_CommonLimit");
    CHECK(mutation_key_name(kDominatorLimit) == nullptr);  // (the scripts set cm_DominatorLimit; the game never reads it)
    Director d;
    d.set_vm_scripts(true);
    open(d, false);
    Options map, cm;
    map.set(kCommonLimit, 20);
    map.set(kHordeEscapeCommonLimit, 15);
    map.set(kProhibitBosses, 1);
    d.set_script_options(nullptr, nullptr, &map, nullptr);
    CHECK_EQ(d.common_limit(), 20);
    CHECK_EQ(d.tank_limit(), -1);
    cm.set(kCommonLimit, 10);
    cm.set(kTankLimit, 2);
    cm.set(kWitchLimit, 0);
    cm.set(kWanderingZombieDensityModifier, 0.003f);
    d.set_mutation_options(cm);
    CHECK_EQ(d.common_limit(), 10);
    CHECK_EQ(d.tank_limit(), 2);
    CHECK_EQ(d.witch_limit(), 0);
    CHECK_NEAR(d.wander_density(), 0.003f, 1e-6f);
    cm.set(kCommonLimit, -1);  // not set
    d.set_mutation_options(cm);
    CHECK_EQ(d.common_limit(), 20);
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
// sent them 1 s apart every time).
TEST(first_specials_arrive_one_by_one) {
    float gap_sum = 0;
    int rounds = 0;
    for (uint32_t seed = 1; seed <= 300; ++seed) {
        director::Director d;
        d.start(1, seed * 13);
        director::Events ev;
        ev.team_n = 1;
        int alive[special::kClassCount] = {};
        float first = -1, second = -1, t = 0;
        for (int i = 0; i < 1200 && second < 0; ++i, t += 0.1f) {
            for (int k = 0; k < special::kClassCount; ++k) ev.specials_alive[k] = alive[k], ev.specials_died[k] = 0;
            const director::Orders o = d.update(0.1f, ev, 0);
            if (o.special == special::Class::None) continue;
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
    std::printf("  first two specials: %.1f s apart on average (%d rounds)\n", mean_gap, rounds);
    CHECK(rounds > 250);
    CHECK(mean_gap > 3.f);
}

// v1.0.6 [Bin] (0x10264ba0) when special infected may come.
TEST(specials_wait_out_the_calm_a_tank_and_an_arena) {
    using namespace director;
    // Rounds of ten minutes with a peak every 90 s: none comes in the calm after it, some come before the next.
    int came[4] = {};
    for (uint32_t seed = 1; seed <= 40; ++seed) {
        Director d;
        d.set_vm_scripts(true);
        d.start(1, seed * 13);
        Events ev;
        ev.team_n = 1;
        for (int i = 0; i < 6000; ++i) {
            ev.team[0].felt = stress::Felt();
            if (i % 900 == 200) ev.team[0].felt.event(5);
            const Orders o = d.update(0.1f, ev, 0);
            if (o.special == special::Class::None) continue;
            ++came[static_cast<int>(d.phase())];
            d.special_placed(o.special, true);
        }
    }
    std::printf("  specials by the tempo: build-up %d, peak %d, fade %d, relax %d\n", came[0], came[1], came[2], came[3]);
    CHECK(came[0] > 100);
    CHECK_EQ(came[2] + came[3], 0);

    Director d;
    d.set_vm_scripts(true);
    open(d, false);
    Events ev;
    ev.team_n = 1;
    ev.flow = 1000;
    d.update(0.1f, ev, 0);
    CHECK(d.specials_allowed());
    // An awake Tank keeps them away until it is left 1500 behind, or a script allows them.
    ev.tanks_awake = 1;
    ev.specials_alive[static_cast<int>(special::Class::Tank)] = 1;
    d.update(0.1f, ev, 0);
    CHECK(!d.specials_allowed());
    Options o;
    o.set(kShouldAllowSpecialsWithTank, 1);
    d.set_script_options(nullptr, nullptr, &o, nullptr);
    CHECK(d.specials_allowed());
    d.set_script_options(nullptr, nullptr, nullptr, nullptr);
    CHECK(!d.specials_allowed());
    ev.flow = 2600;
    d.update(0.1f, ev, 0);
    CHECK(d.specials_allowed());
    ev.tanks_awake = 0;
    ev.specials_alive[static_cast<int>(special::Class::Tank)] = 0;
    d.update(0.1f, ev, 0);
    CHECK(d.specials_allowed());
    // All of them in the finale's area before it has begun; all of them in an arena.
    ev.all_in_finale = true;
    d.update(0.1f, ev, 0);
    CHECK(!d.specials_allowed());
    ev.all_in_finale = false;
    ev.all_in_arena = ev.one_in_arena = true;
    d.update(0.1f, ev, 0);
    CHECK(!d.specials_allowed());
}

// v1.0.6 [Bin] (0x1026cd00) no mobs by the clock with NoMobSpawns or director_no_mobs.
TEST(a_mode_may_have_no_mobs_by_the_clock) {
    using namespace director;
    for (int how = 0; how < 3; ++how) {
        Director d;
        d.set_vm_scripts(true);
        d.start(1, 5);
        d.tune.no_mobs = how == 1;
        Options o;
        if (how == 2) o.set(kNoMobSpawns, 1);
        d.set_script_options(nullptr, nullptr, &o, nullptr);
        Events ev;
        ev.team_n = 1;
        int mobs = 0;
        for (int i = 0; i < 6000; ++i) {
            const Orders r = d.update(0.1f, ev, 0);
            if (r.mob > 0) ++mobs, d.mob_placed(r.mob);
        }
        if (how == 0) CHECK(mobs > 0);
        else CHECK_EQ(mobs, 0);
    }
    // Options beyond the 64th are kept apart from the first ones.
    Options o;
    o.set(kZombieTankHealth, 2667);
    CHECK(o.has(kZombieTankHealth) && !o.has(kCommonLimit) && !o.has(kMegaMobSize));
    CHECK_NEAR(o.get(kZombieTankHealth, 0), 2667.f, 0.1f);
    o.erase(kZombieTankHealth);
    CHECK(!o.has(kZombieTankHealth));
    CHECK_EQ(std::string(key_name(kZombieTankHealth)), "ZombieTankHealth");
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

// v0.66.0 [Bin] the threat deck: a Witch, a Tank and nothing, each once a round of three; the Tank's
// card counts three times in four and only once a map.
TEST(threat_deck) {
    using T = director::Director::Threat;
    int n[4] = {}, same = 0;
    for (uint32_t seed = 1; seed <= 300; ++seed) {
        director::Director d;
        d.start(1, seed);
        int tanks = 0;
        T last = T::Refused;
        for (int k = 0; k < 4; ++k) {
            const T t = d.threat_card(false);
            CHECK(t != T::Refused);
            CHECK(d.threat_card(true) == T::Refused);  // a FINALE area keeps its threat
            d.threat_placed(t, true);
            ++n[static_cast<int>(t)];
            tanks += t == T::Tank;
            same += t == last && t == T::Witch;
            last = t;
        }
        CHECK(tanks <= 1);
    }
    std::printf("  300 maps of four threats: %d Witches, %d Tanks, %d times nothing\n", n[2], n[3], n[1]);
    CHECK(n[3] > 200 && n[3] <= 300);
    CHECK(n[2] > 350 && n[1] > 350);
    director::Director d;
    d.start(1, 5);
    const T t = d.threat_card(false);
    d.threat_placed(t, false);                         // no place: the same card again
    if (t != T::Tank) CHECK(d.threat_card(false) == t);
    d.finale_start(0);
    CHECK(d.threat_card(false) == T::Refused);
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

// v1.1.0 [Data] a chapter's own versus_boss_spawning goes before the convars; and [Bin] the second half meets its bosses
// where the first did.
TEST(versus_bosses_by_the_chapter_and_the_same_for_both_teams) {
    const float chapter[5] = {0.4f, 0.45f, 1.f, 1.f, 1.f}, none[5] = {-1.f, -1.f, 0.f, 0.f, -1.f};
    for (uint32_t seed = 1; seed <= 60; ++seed) {
        director::Director d;
        d.start(1, seed);
        d.plan_bosses(0, 10000.f, chapter);
        CHECK(d.tank_flow() >= 0 && d.witch_flow() >= 0);  // both, though it is a first map
        const float t = d.tank_flow(), w = d.witch_flow();
        d.start(1, seed + 1000);
        d.same_bosses(10000.f);
        CHECK_EQ(d.tank_flow(), t);
        CHECK_EQ(d.witch_flow(), w);
        d.plan_bosses(1, 10000.f, none);
        CHECK(d.tank_flow() < 0 && d.witch_flow() < 0);
    }
}

TEST(modes_with_teams_have_their_own_number_of_specials) {
    director::Director d;
    d.start(1, 3);
    d.set_progress(0, 5);
    d.set_teams(true);
    CHECK_EQ(d.max_specials_now(), 4);
    CHECK(fabsf(d.special_respawn_now() - 20.f) < 0.01f);
    int limit[special::kClassCount];
    d.class_limits(limit);
    for (int c = 1; c < special::kSpecialEnd; ++c) CHECK_EQ(limit[c], 1);
    CHECK_EQ(limit[static_cast<int>(special::Class::Tank)], 0);
    d.set_no_infected_bots(true);  // the Tank run
    CHECK_EQ(d.max_specials_now(), 0);
}
