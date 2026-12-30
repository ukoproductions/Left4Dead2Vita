// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Parsing of the on-device benchmark script (source/app/bench.h).
#include <cstring>

#include "bench.h"
#include "test.h"

TEST(parses_frames_configs_and_views) {
    const char* txt =
        "# comment\r\n"
        "frames 10 60\r\n"
        "config legacy split=0 f2b=0\n"
        "config notex shade=material overlay=none   # trailing comment\n"
        "view c1m1_rooftop 975 5825 3280 203 55\n"
        "view short 1 2 3\n"  // too few fields: skipped
        "bogus line\n"
        "view c2m1_highway_start -1.5 2.25 -400 4 35";  // no final newline
    bench::Script s;
    CHECK_EQ(bench::parse(txt, std::strlen(txt), &s), 2);
    CHECK_EQ(s.warmup, 10);
    CHECK_EQ(s.measured, 60);
    CHECK_EQ(s.config_count, 2);
    CHECK(std::strcmp(s.configs[0].name, "legacy") == 0);
    CHECK(!s.configs[0].split_alphatest);
    CHECK(!s.configs[0].front_to_back);
    CHECK_EQ(s.configs[0].shade, 0);
    CHECK(s.configs[1].split_alphatest);
    CHECK_EQ(s.configs[1].shade, 1);
    CHECK_EQ(s.configs[1].overlay, 0);
    CHECK_EQ(s.configs[0].overlay, 1);
    CHECK(std::strcmp(s.views[0].map, "c1m1_rooftop") == 0);
    CHECK(s.views[0].pos[2] == 3280.f && s.views[0].yaw == 203.f && s.views[0].pitch == 55.f);
    CHECK(std::strcmp(s.views[1].map, "c2m1_highway_start") == 0);
    CHECK(s.views[1].pos[0] == -1.5f && s.views[1].pos[1] == 2.25f);
}

TEST(views_without_configs_get_a_default) {
    const char* txt = "view m 0 0 0 0 0\n";
    bench::Script s;
    CHECK_EQ(bench::parse(txt, std::strlen(txt), &s), 1);
    CHECK_EQ(s.config_count, 1);
    CHECK(s.configs[0].split_alphatest && !s.configs[0].front_to_back);
    CHECK_EQ(s.warmup, 45);
}

TEST(parses_rounds_to_play) {
    const char* txt = "play c1m2_streets 45 shots=5 stand=2\nplay short\nplay m 0\n";
    bench::Script s;
    CHECK_EQ(bench::parse(txt, std::strlen(txt), &s), 1);
    CHECK_EQ(s.play_count, 1);
    CHECK_EQ(s.view_count, 0);
    CHECK(std::strcmp(s.plays[0].map, "c1m2_streets") == 0);
    CHECK(s.plays[0].seconds == 45.f && s.plays[0].shots == 5.f && s.plays[0].walk == 8.f && s.plays[0].stand == 2.f);
    const char* over = "play m 9 drop=0,3,904,6268,2695,90 drop=2,8.5,-1,2,3,-45 drop=1,2\n";
    CHECK_EQ(bench::parse(over, std::strlen(over), &s), 1);
    CHECK_EQ(s.plays[0].drop_count, 2);
    CHECK(s.plays[0].drops[0].who == 0 && s.plays[0].drops[0].pos[1] == 6268.f && s.plays[0].drops[0].yaw == 90.f);
    CHECK(s.plays[0].drops[1].who == 2 && s.plays[0].drops[1].at == 8.5f && s.plays[0].drops[1].yaw == -45.f);
    const char* run = "play m 9 look=35 run=1,1.2,-90 run=5,2\n";
    CHECK_EQ(bench::parse(run, std::strlen(run), &s), 1);
    CHECK(s.plays[0].look_set && s.plays[0].look == 35.f);
    CHECK_EQ(s.plays[0].run_count, 1);
    CHECK(s.plays[0].runs[0].at == 1.f && s.plays[0].runs[0].seconds == 1.2f && s.plays[0].runs[0].yaw == -90.f);
}

// v1.0.6 a round in a mode of its own, and the words of "keys" in it.
TEST(a_round_may_have_a_mode_and_a_change_of_chapter) {
    const char* txt = "play c1m1_hotel 60 mode=mutation3 put=q:chapter,20 put=q:lose,45\nplay c1m2_streets 30\n";
    bench::Script s;
    bench::parse(txt, std::strlen(txt), &s);
    CHECK_EQ(s.play_count, 2);
    const bench::Play& p = s.plays[0];
    CHECK(std::strcmp(p.mode, "mutation3") == 0 && s.plays[1].mode[0] == 0);
    CHECK_EQ(p.put_count, 2);
    CHECK(p.puts[0].what == 'q' && std::strcmp(p.puts[0].name, "chapter") == 0 && p.puts[0].at == 20.f);
    CHECK(p.puts[1].what == 'q' && std::strcmp(p.puts[1].name, "lose") == 0);
}

// v0.67.0
TEST(parses_the_pads_script) {
    bench::Script s;
    const char* t = "keys 4 right +1.5 cross +0.5 fwd:3\nkeys 20 shot +1 end\nkeys 9\n";
    CHECK_EQ(bench::parse(t, std::strlen(t), &s), 5);
    CHECK_EQ(s.key_count, 5);
    CHECK(s.keys[0].at == 4.f && !std::strcmp(s.keys[0].what, "right") && s.keys[1].at == 5.5f);
    CHECK(s.keys[2].at == 6.f && s.keys[2].seconds == 3.f && !std::strcmp(s.keys[2].what, "fwd"));
    CHECK(s.keys[3].at == 20.f && s.keys[4].at == 21.f);
}

TEST(empty_script_has_nothing_to_run) {
    bench::Script s;
    CHECK_EQ(bench::parse("", 0, &s), 0);
    CHECK_EQ(s.config_count, 0);
}

TEST_MAIN()
