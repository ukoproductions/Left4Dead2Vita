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
}

TEST(empty_script_has_nothing_to_run) {
    bench::Script s;
    CHECK_EQ(bench::parse("", 0, &s), 0);
    CHECK_EQ(s.config_count, 0);
}

TEST_MAIN()
