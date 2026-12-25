// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.62.5: net/interp.h, showing another Vita's survivors smoothly. A sender 30 times a second
// over a link with uneven delays and losses, shown at an uneven 30-45 frames a second.
#include <math.h>
#include <stdio.h>

#include "interp.h"
#include "test.h"

namespace {

struct Sample {
    double t = 0;
    float x = 0;
};

// xorshift32
uint32_t rng_state = 12345;
float rnd() {
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 17;
    rng_state ^= rng_state << 5;
    return static_cast<float>(rng_state % 100000u) / 100000.f;
}

}  // namespace

TEST(clock_unwraps_the_millisecond_stamp) {
    netinterp::Clock c;
    CHECK(fabs(c.unwrap(0xFFFFFF00u) - 0xFFFFFF00u / 1000.0) < 1e-6);
    const double a = c.unwrap(0xFFFFFFF0u), b = c.unwrap(0x10u);  // across the wrap
    CHECK(fabs((b - a) - 0.032) < 1e-6);
    CHECK(fabs((c.unwrap(0x8u) - b) + 0.008) < 1e-6);  // an older stamp: back, not a wrap
}

TEST(history_gives_the_two_samples_around_a_time) {
    netinterp::History<Sample, 4> h;
    int a, b;
    float f;
    h.around(1.0, &a, &b, &f);
    CHECK(a == -1 && b == -1);
    for (int k = 0; k < 6; ++k) CHECK(h.push({k * 0.1, static_cast<float>(k)}));
    CHECK(!h.push({0.3, 9}));  // older than the newest: dropped
    CHECK_EQ(h.size(), 4);     // the last 4: 0.2 .. 0.5
    h.around(0.35, &a, &b, &f);
    CHECK(h.at(a).x == 3 && h.at(b).x == 4 && fabsf(f - 0.5f) < 1e-4f);
    h.around(0.1, &a, &b, &f);
    CHECK(a == 0 && b == 0);
    h.around(0.9, &a, &b, &f);
    CHECK(a == 3 && b == 3);
    CHECK(fabsf(netinterp::lerp_angle(350.f, 10.f, 0.5f) - 360.f) < 1e-3f);  // the short way
    CHECK(fabsf(netinterp::lerp_angle(10.f, 350.f, 0.5f) - 0.f) < 1e-3f);
}

// A survivor walking at 220 units a second: shown between real snapshots, its steps from frame
// to frame stay even (no stutter), the time shown never goes back, and the delay stays small.
struct Run {
    int frames = 0, back = 0, extrapolated = 0;
    double worst_step = 0, worst_delay = 0, mean_delay = 0, mean_err = 0;
};

Run walk(double lat_min, double lat_spread, float loss) {
    netinterp::Clock clock;
    netinterp::History<Sample, 16> hist;
    const double offset = 1234.5;  // the sender's clock is not ours
    const float speed = 220.f;
    struct InFlight {
        double arrive;
        Sample s;
    };
    InFlight flight[64];
    int nf = 0;
    double next_send = 0, now = 0, last_shown = -1, sum_err = 0, sum_delay = 0;
    float last_x = 0;
    Run r;
    for (int f = 0; f < 3000; ++f) {
        const double dt = 1.0 / (30.0 + 15.0 * rnd());
        now += dt;
        while (next_send <= now) {  // the sender, 30 a second
            if (rnd() > loss && nf < 64)
                flight[nf++] = {next_send + lat_min + lat_spread * rnd(), {next_send + offset, speed * static_cast<float>(next_send)}};
            next_send += 1.0 / 30.0;
        }
        for (int k = 0; k < nf;) {
            if (flight[k].arrive <= now) {
                clock.sample(flight[k].s.t, now);
                hist.push(flight[k].s);
                flight[k] = flight[--nf];
            } else {
                ++k;
            }
        }
        if (!clock.ready()) continue;
        const double shown = clock.advance(now);
        int a, b;
        float fr;
        hist.around(shown, &a, &b, &fr);
        const float x = hist.at(a).x + (hist.at(b).x - hist.at(a).x) * fr;
        if (f > 300) {  // after the start
            ++r.frames;
            if (shown < last_shown) ++r.back;
            if (a == b) ++r.extrapolated;
            const double step = (x - last_x) / speed - dt;  // seconds of walking more or less than the frame
            r.worst_step = fmax(r.worst_step, fabs(step));
            const double delay = (now + offset) - shown;
            r.worst_delay = fmax(r.worst_delay, delay);
            sum_delay += delay;
            sum_err += fabs(x - speed * static_cast<float>(shown - offset));
        }
        last_shown = shown;
        last_x = x;
    }
    r.mean_delay = sum_delay / r.frames;
    r.mean_err = sum_err / r.frames;
    std::printf("  link %.0f-%.0f ms, %.0f%% lost: worst step off by %.1f ms of walking, delay %.0f ms (worst %.0f), %d of %d past the newest\n",
                lat_min * 1000, (lat_min + lat_spread) * 1000, loss * 100, r.worst_step * 1000, r.mean_delay * 1000, r.worst_delay * 1000,
                r.extrapolated, r.frames);
    return r;
}

TEST(a_walker_over_a_jittery_link_moves_smoothly) {
    const Run bad = walk(0.015, 0.06, 0.03);  // uneven: 15-75 ms, 3% lost
    CHECK_EQ(bad.back, 0);
    CHECK(bad.worst_step < 0.012);              // within 12 ms of walking of the frame's own length
    CHECK(bad.worst_delay < 0.2);               // never more than 200 ms behind
    CHECK(bad.extrapolated < bad.frames / 50);  // almost always between two real snapshots
    CHECK(bad.mean_err < 0.5);                  // where the walker really was at that time
    const Run lan = walk(0.008, 0.012, 0.0);    // a quiet link, as the two Vitas' logs (8-20 ms)
    CHECK_EQ(lan.back, 0);
    CHECK(lan.worst_step < 0.012);
    CHECK(lan.mean_delay < 0.09);               // little delay when the link is steady
    CHECK(lan.extrapolated < lan.frames / 50);
}

// v0.62.6 the host's copy of a client climbing stairs (8 high, 12 deep; a hull 32 wide), shown
// 80 ms behind between the client's places, at an uneven 25-40 frames a second. Checking the
// shown point each frame (0.62.5) found it inside a step's edge at times and swept from the
// body instead: the body stalled, then jumped (seen on the Vitas as a doubled survivor). Each
// place checked once as it comes: every frame's step even.
namespace {
float step_floor(float x) { return x < 0 ? 0.f : 8.f * floorf(x / 12.f); }
float floor_under(float x) {  // the highest floor under the hull (x - 16 .. x + 16)
    float h = 0;
    for (float u = x - 16.f; u <= x + 16.f; u += 0.5f) h = fmaxf(h, step_floor(u));
    return h;
}
bool stairs_fit(const float p[3]) { return p[2] + 1e-3f >= floor_under(p[0]); }
bool stairs_sweep(const float a[3], const float z[3], float end[3]) {
    if (!stairs_fit(a)) return false;
    float last[3] = {a[0], a[1], a[2]};
    for (int k = 1; k <= 64; ++k) {
        const float f = k / 64.f;
        const float q[3] = {a[0] + (z[0] - a[0]) * f, a[1] + (z[1] - a[1]) * f, a[2] + (z[2] - a[2]) * f};
        if (!stairs_fit(q)) break;
        last[0] = q[0], last[1] = q[1], last[2] = q[2];
    }
    end[0] = last[0], end[1] = last[1], end[2] = last[2];
    return true;
}
struct Place {
    double t = 0;
    float pos[3] = {};
};
int climb_uneven_frames(bool check_once) {
    const float speed = 220.f;
    netinterp::History<Place, 16> hist;
    double next_send = 0, now = 0, checked_t = 0;
    bool checked = false;
    float checked_pos[3] = {}, body[3] = {-40.f, 0, 0}, last[3] = {};
    int uneven = 0, frames = 0;
    rng_state = 777;
    for (int f = 0; f < 300; ++f) {
        const double dt = 1.0 / (25.0 + 15.0 * rnd());
        now += dt;
        while (next_send <= now) {  // the client's places, 30 a second, on the stairs
            Place pl;
            pl.t = next_send;
            pl.pos[0] = -40.f + speed * static_cast<float>(next_send);
            pl.pos[2] = floor_under(pl.pos[0]);
            hist.push(pl);
            next_send += 1.0 / 30.0;
        }
        if (check_once) {
            for (int k = 0; k < hist.size(); ++k) {
                Place& s = hist.at(k);
                if (checked && s.t <= checked_t) continue;
                netinterp::check_place(checked ? checked_pos : body, s.pos, checked ? s.t - checked_t : 0.0, !checked, stairs_fit,
                                       stairs_sweep);
                checked_pos[0] = s.pos[0], checked_pos[1] = s.pos[1], checked_pos[2] = s.pos[2];
                checked_t = s.t;
                checked = true;
            }
        }
        int a, b;
        float fr;
        hist.around(now - 0.08, &a, &b, &fr);
        float to[3];
        for (int k = 0; k < 3; ++k) to[k] = hist.at(a).pos[k] + (hist.at(b).pos[k] - hist.at(a).pos[k]) * fr;
        if (check_once) {
            body[0] = to[0], body[1] = to[1], body[2] = to[2];
        } else if (stairs_fit(to)) {  // 0.62.5: the shown point checked each frame
            body[0] = to[0], body[1] = to[1], body[2] = to[2];
        } else {
            float e[3];
            if (stairs_sweep(body, to, e)) body[0] = e[0], body[1] = e[1], body[2] = e[2];
            else body[0] = to[0], body[1] = to[1], body[2] = to[2];
        }
        if (f > 20 && hist.size() > 2) {
            ++frames;
            if (fabs((body[0] - last[0]) - speed * dt) > 4.0) ++uneven;
        }
        last[0] = body[0], last[1] = body[1], last[2] = body[2];
    }
    std::printf("  %s: %d of %d frames uneven\n", check_once ? "each place checked once" : "the shown point checked each frame", uneven,
                frames);
    return uneven;
}
}  // namespace

TEST(a_client_climbing_stairs_moves_evenly_on_the_host) {
    CHECK(climb_uneven_frames(false) > 0);  // the 0.62.5 way: the fault, reproduced
    CHECK_EQ(climb_uneven_frames(true), 0);
}

TEST(a_place_is_kept_out_of_walls_and_to_a_speed) {
    // A wall at x >= 100: a claimed place inside it is swept to the wall's face.
    auto fits = [](const float p[3]) { return p[0] + 16.f <= 100.f; };
    auto sweep = [&](const float a[3], const float z[3], float end[3]) {
        if (!fits(a)) return false;
        end[0] = fminf(z[0], 84.f), end[1] = z[1], end[2] = z[2];
        return true;
    };
    const float from[3] = {50.f, 0, 0};
    float to[3] = {120.f, 0, 0};
    netinterp::check_place(from, to, 0.1, false, fits, sweep);
    CHECK_NEAR(to[0], 84.f, 1e-3f);
    // Too far for the time between: no further than 1000 units/s plus 64.
    float far[3] = {50.f, 5000.f, 0};
    netinterp::check_place(from, far, 0.1, false, [](const float*) { return true; }, sweep);
    CHECK_NEAR(far[1], 164.f, 0.01f);
}

TEST_MAIN()
