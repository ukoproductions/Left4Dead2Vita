// The AI Director's pacing (source/game/director.h) and the nav flow it reads
// (navm::NavMesh::compute_flow, on the converted c1m1 nav when present).
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "director.h"
#include "navmesh.h"
#include "test.h"
#include "vnav_reader.h"

namespace {

director::Orders step(director::Director& d, float secs, const director::Events& ev = director::Events(), int living = 0) {
    director::Orders last;
    for (int i = 0; i < static_cast<int>(secs * 10); ++i) {
        const director::Orders o = d.update(0.1f, ev, living);
        if (o.mob) last.mob = o.mob, last.mob_behind = o.mob_behind;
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
    CHECK(min_size >= 10 && max_size <= 30);
    // The common limit caps a mob.
    director::Director d;
    d.start(1, 5);
    int size = 0;
    for (int i = 0; i < 3000 && !size; ++i) size = d.update(0.1f, director::Events(), 25).mob;
    CHECK(size > 0 && size <= 5);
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

TEST_MAIN()
