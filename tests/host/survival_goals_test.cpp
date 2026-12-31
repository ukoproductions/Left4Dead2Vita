// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "survival_goals.h"

#include <string.h>

#include "test.h"

using namespace survival;

TEST(survival_goals_of_a_first_round_are_the_medals) {
    const float none[2] = {0, 0};
    Target t[kMaxTargets];
    CHECK(targets(none, 2, 0, 0, t) == 3);
    CHECK(t[0].kind == Goal::Medal && t[0].time == 240.f && t[2].time == 600.f);
}

TEST(survival_goals_stand_by_time) {
    // one came to 5 minutes, one to 8: bronze is behind both, silver is between them
    const float best[2] = {480.f, 300.f};
    Target t[kMaxTargets];
    const int n = targets(best, 2, 500.f, 0, t);
    CHECK(n == 5);
    CHECK(t[0].kind == Goal::Player && t[0].who == 1);
    CHECK(t[1].kind == Goal::Medal && t[1].who == 1);
    CHECK(t[2].kind == Goal::Player && t[2].who == 0);
    CHECK(t[3].kind == Goal::Team);
    CHECK(t[4].kind == Goal::Medal && t[4].who == 2);
    // a player without a time: every medal
    const float some[2] = {700.f, 0};
    CHECK(targets(some, 2, 0, 0, t) == 4);
    // the other team's time alone
    CHECK(targets(some, 2, 0, 90.f, t) == 1 && t[0].kind == Goal::Versus);
}

TEST(survival_clock_counts_and_tells) {
    const float none = 0;
    Target t[kMaxTargets];
    Clock c;
    c.start(t, targets(&none, 1, 0, 0, t));
    int seconds = 0, reached = 0;
    bool all = false;
    for (int i = 0; i <= 620 * 30; ++i) {
        const Clock::Now n = c.update(static_cast<float>(i) / 30.f);
        seconds += n.second;
        reached += n.reached;
        all = all || n.all;
    }
    CHECK(reached == 3 && all && c.beaten);
    CHECK(seconds == 15);
    CHECK(!c.next());
}

TEST(survival_clock_hand) {
    const float none = 0;
    Target t[kMaxTargets];
    Clock c;
    c.start(t, targets(&none, 1, 0, 0, t));
    CHECK_NEAR(c.left(60.f), 0.75f, 1e-4f);
    c.update(240.f);
    CHECK_NEAR(c.left(330.f), 0.5f, 1e-4f);
}

TEST(survival_records_are_kept) {
    Records r;
    CHECK(r.note("c1m4_atrium", 100.f));
    CHECK(!r.note("c1m4_atrium", 90.f));
    CHECK(r.note("c1m4_atrium", 130.25f));
    const std::string k = Records::team_key("c1m4_atrium", {"b", "a\t"});
    CHECK(k == Records::team_key("c1m4_atrium", {"a ", "b"}));
    r.note(k, 50.f);
    const std::string s = r.write();
    Records q;
    q.read(s.c_str(), s.size());
    CHECK_NEAR(q.best("c1m4_atrium"), 130.25f, 0.01f);
    CHECK_NEAR(q.best(k), 50.f, 0.01f);
    CHECK(q.best("nowhere") == 0);
    for (size_t n = 0; n < s.size(); ++n) q.read(s.c_str(), n);
    q.read("a\tnan\nb\t-3\n\t4\nc", 16);
    CHECK(q.best("a") == 0 && q.best("b") == 0);
}

TEST(survival_time_text) {
    char t[16];
    clock_text(0, t);
    CHECK(!strcmp(t, "00:00.00"));
    clock_text(245.5f, t);
    CHECK(!strcmp(t, "04:05.50"));
    CHECK(medals(239.f) == 0 && medals(240.f) == 1 && medals(420.f) == 2 && medals(6000.f) == 3);
}

TEST_MAIN()
