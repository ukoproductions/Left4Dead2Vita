// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Host tests for the platform-independent parts of the Vita runtime (source/).
#include <cmath>
#include <cstring>
#include <set>
#include <string>

#include "font3x5.h"
#include "input.h"
#include "test.h"
#include "timer.h"

TEST(font_table_is_well_formed) {
    std::set<char> seen;
    std::set<std::string> bitmaps;
    for (int i = 0; i < font3x5::kGlyphCount; ++i) {
        const font3x5::Glyph& g = font3x5::kGlyphs[i];
        CHECK(seen.insert(g.ch).second);  // no duplicate characters
        for (int r = 0; r < 5; ++r) CHECK(g.rows[r] <= 0b111);
        std::string key(reinterpret_cast<const char*>(g.rows), 5);
        if (g.ch != ' ') CHECK(bitmaps.insert(key).second);  // every visible glyph is distinct
    }
    // Every character the overlay prints must have a real glyph (no '?' fallback).
    const char* used = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ .,:-+/()%=_[]<>!?#*'";
    for (const char* p = used; *p; ++p) CHECK_EQ(font3x5::glyph(*p).ch, *p);
    CHECK_EQ(font3x5::glyph('a').ch, 'A');           // lower case maps to upper
    CHECK_EQ(font3x5::glyph('~').ch, '?');           // unknown -> '?'
    for (int y = 0; y < 5; ++y)
        for (int x = 0; x < 3; ++x) CHECK(!font3x5::pixel(font3x5::glyph(' '), x, y));
    // Orientation: '1' has its flag at top-left and a full base row; 'L' has a left column.
    CHECK(font3x5::pixel(font3x5::glyph('1'), 0, 1));
    for (int x = 0; x < 3; ++x) CHECK(font3x5::pixel(font3x5::glyph('1'), x, 4));
    for (int y = 0; y < 5; ++y) CHECK(font3x5::pixel(font3x5::glyph('L'), 0, y));
    CHECK(!font3x5::pixel(font3x5::glyph('L'), 2, 0));
}

TEST(stick_normalization) {
    float x, y;
    plat::stick_normalize(128, 128, 0.15f, &x, &y);
    CHECK_EQ(x, 0.f); CHECK_EQ(y, 0.f);
    plat::stick_normalize(140, 128, 0.15f, &x, &y);  // inside the dead zone (12/127 < 0.15)
    CHECK_EQ(x, 0.f);
    plat::stick_normalize(255, 128, 0.15f, &x, &y);
    CHECK_NEAR(x, 1.f, 1e-6); CHECK_NEAR(y, 0.f, 1e-6);
    plat::stick_normalize(0, 128, 0.15f, &x, &y);
    CHECK_NEAR(x, -1.f, 1e-6);
    plat::stick_normalize(128, 0, 0.15f, &x, &y);    // stick up -> negative y (screen convention)
    CHECK_NEAR(y, -1.f, 1e-6);
    plat::stick_normalize(255, 255, 0.15f, &x, &y);  // diagonal clamps to unit length
    CHECK_NEAR(std::sqrt(x * x + y * y), 1.f, 1e-5);
    CHECK_NEAR(x, y, 1e-6);
    // Just past the dead zone the output starts near 0 (rescaled, no jump).
    plat::stick_normalize(static_cast<uint8_t>(128 + 21), 128, 0.15f, &x, &y);  // 21/127 = 0.165
    CHECK(x > 0.f && x < 0.03f);
}

TEST(button_names) {
    char buf[96];
    plat::buttons_to_string(0, buf, sizeof buf);
    CHECK_EQ(std::string(buf), std::string("-"));
    plat::buttons_to_string(0x00004000 | 0x00000100 | 0x00000008, buf, sizeof buf);  // CROSS L START
    CHECK_EQ(std::string(buf), std::string("START L CROSS"));
    char tiny[8];
    plat::buttons_to_string(0xFFFFFFFFu, tiny, sizeof tiny);  // truncation stays NUL-terminated
    CHECK(std::strlen(tiny) < sizeof tiny);
}

TEST(frame_stats_window) {
    plat::FrameStats fs(500000);
    uint64_t t = 1000000;
    CHECK_EQ(fs.tick(t), 0.f);  // first call only sets the baseline
    for (int i = 0; i < 60; ++i) {  // 60 frames at 60 Hz = 1 s = two windows
        t += 16667;
        CHECK_NEAR(fs.tick(t), 16.667f, 1e-3);
    }
    CHECK_EQ(fs.reports(), uint32_t(2));  // windows close on frames 30 (500,010 us) and 60 (1,000,020 us)
    CHECK_NEAR(fs.fps(), 60.f, 0.1f);
    CHECK_NEAR(fs.avg_ms(), 16.667f, 1e-3);
    t += 50000;  // one 50 ms hitch
    fs.tick(t);
    for (int i = 0; i < 40; ++i) { t += 16667; fs.tick(t); }
    CHECK(fs.reports() >= 2);
    CHECK_NEAR(fs.max_ms(), 50.f, 1e-3);
    CHECK_NEAR(fs.min_ms(), 16.667f, 1e-3);
}

TEST(frame_times_median_and_tail) {
    plat::FrameTimes ft;
    CHECK_EQ(ft.take().frames, uint32_t(0));
    // 100 frames: 1..100 ms. Nearest rank: median 50, p95 95, p99 99.
    for (int i = 100; i >= 1; --i) ft.add(static_cast<float>(i));
    const plat::FrameTimes::Summary s = ft.take();
    CHECK_EQ(s.frames, uint32_t(100));
    CHECK_NEAR(s.avg, 50.5f, 1e-4);
    CHECK_EQ(s.median, 50.f);
    CHECK_EQ(s.p95, 95.f);
    CHECK_EQ(s.p99, 99.f);
    CHECK_EQ(s.worst, 100.f);
    CHECK_EQ(s.over_16, uint32_t(84));  // 17..100
    CHECK_EQ(s.over_33, uint32_t(67));  // 34..100
    CHECK_NEAR(s.seconds, 5.05f, 1e-4);
    // Started over; one frame is its own median and tail.
    ft.add(12.5f);
    const plat::FrameTimes::Summary one = ft.take();
    CHECK_EQ(one.frames, uint32_t(1));
    CHECK_EQ(one.median, 12.5f);
    CHECK_EQ(one.p99, 12.5f);
}

// v1.0.0 the 360's bumpers and pressed sticks are touched; v1.0.3 the bumpers on the rear pad.
TEST(touches_are_buttons) {
    auto screen = [](float x, float y) { return plat::touch_button(x, y, false, false); };
    auto rear = [](float x, float y) { return plat::touch_button(x, y, true, false); };
    CHECK_EQ(rear(0.05f, 0.1f), plat::kTouchLB);
    CHECK_EQ(rear(0.45f, 0.45f), plat::kTouchLB);
    CHECK_EQ(rear(0.95f, 0.1f), plat::kTouchRB);
    CHECK_EQ(rear(0.55f, 0.45f), plat::kTouchRB);
    for (float x : {0.05f, 0.5f, 0.95f}) CHECK_EQ(rear(x, 0.55f), 0u);  // fingers rest on its lower half
    CHECK_EQ(screen(0.05f, 0.9f), plat::kTouchLS);
    CHECK_EQ(screen(0.95f, 0.9f), plat::kTouchRS);
    for (float x : {0.05f, 0.25f, 0.5f, 0.75f, 0.95f}) CHECK_EQ(screen(x, 0.1f), 0u);
    for (float x : {0.25f, 0.5f, 0.75f}) CHECK_EQ(screen(x, 0.9f), 0u);  // the middle is no button
    // A PS TV has no rear pad.
    CHECK_EQ(plat::touch_button(0.05f, 0.1f, false, true), plat::kTouchLB);
    CHECK_EQ(plat::touch_button(0.95f, 0.1f, false, true), plat::kTouchRB);
    CHECK_EQ(plat::touch_button(0.5f, 0.1f, false, true), 0u);
    for (float bad : {-0.1f, 1.1f, NAN})
        for (bool r : {false, true}) CHECK_EQ(plat::touch_button(bad, 0.1f, r, true) | plat::touch_button(0.1f, bad, r, true), 0u);
    CHECK_EQ((plat::kTouchLB | plat::kTouchRB | plat::kTouchLS | plat::kTouchRS) & 0x40FFFFFFu, 0u);  // none is a SCE_CTRL_* bit
}

TEST_MAIN()
