// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.67.0 How many dead infected stay (source/game/body_limit.h).
#include <vector>

#include "body_limit.h"
#include "test.h"

using bodies::Body;

namespace {
std::vector<Body> lying(int n, bool in_view, bool asleep, bodies::Kind k = bodies::Common) {
    std::vector<Body> v;
    for (int i = 0; i < n; ++i) {
        Body b;
        b.kind = k, b.in_view = in_view, b.asleep = asleep, b.order = static_cast<uint32_t>(i + 1);
        v.push_back(b);
    }
    return v;
}
int pick(const std::vector<Body>& v, const bodies::Rate& r) { return bodies::pick(v.data(), static_cast<int>(v.size()), r); }
// How many are left once nothing more goes.
size_t settle(std::vector<Body> v, const bodies::Rate& r) {
    for (int i; (i = pick(v, r)) >= 0;) v.erase(v.begin() + i);
    return v.size();
}
}  // namespace

TEST(eight_stay) {
    bodies::Rate r;
    CHECK_EQ(pick({}, r), -1);
    CHECK_EQ(pick(lying(8, true, true), r), -1);
    CHECK_EQ(pick(lying(9, true, false), r), 0);  // the oldest, however it lies
    CHECK_EQ(settle(lying(25, true, false), r), size_t{8});
}

TEST(those_out_of_view_go_first) {
    bodies::Rate r;
    std::vector<Body> v = lying(9, true, true);
    v[5].in_view = v[7].in_view = false;
    CHECK_EQ(pick(v, r), 5);
}

TEST(each_kind_has_its_own_most) {
    bodies::Rate r;
    std::vector<Body> v = lying(4, true, false, bodies::Boss);
    CHECK_EQ(pick(v, r), -1);  // three at most, but one that still falls is left alone in view
    v[2].asleep = true;
    CHECK_EQ(pick(v, r), 2);
    v = lying(8, true, true);
    for (const Body& b : lying(2, true, true, bodies::Special)) v.push_back(b);
    CHECK_EQ(pick(v, r), -1);  // ten altogether, no kind above eight
}

// g_ragdoll_max_fps 30, g_ragdoll_min_fps 10.
TEST(fewer_when_it_is_slow) {
    bodies::Rate r;
    for (int i = 0; i < 60; ++i) r.frame(1.f / 60.f);
    CHECK_NEAR(r.share, 1.f, 0.001f);
    r.frame(0.2f);  // one hitch
    CHECK_NEAR(r.share, 1.f, 0.001f);
    r.frame(1.f / 60.f);
    for (int i = 0; i < 60; ++i) r.frame(1.f / 20.f);
    CHECK_NEAR(r.share, 0.5f, 0.001f);
    CHECK_EQ(settle(lying(25, true, true), r), size_t{4});
    for (int i = 0; i < 60; ++i) r.frame(1.f / 8.f);
    CHECK_EQ(settle(lying(25, true, true), r), size_t{1});
    r.frame(1.f / 30.f);
    CHECK_EQ(settle(lying(25, true, true), r), size_t{8});
}

TEST_MAIN()
