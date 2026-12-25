// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.0: the file of compiled shaders (shared/shader_store.h).
#include "shader_store.h"

#include <string>

#include "test.h"

using shaderstore::Store;

static std::vector<uint8_t> prog(uint8_t v, size_t n) { return std::vector<uint8_t>(n, v); }

TEST(keys_follow_the_stage_and_the_whole_text) {
    const char* a = "float4 main() : COLOR { return 1; }";
    CHECK(shaderstore::key(0, a) == shaderstore::key(0, std::string(a).c_str()));
    CHECK(shaderstore::key(0, a) != shaderstore::key(1, a));
    CHECK(shaderstore::key(0, a) != shaderstore::key(0, "float4 main() : COLOR { return 2; }"));
    CHECK(shaderstore::key(0, "") != shaderstore::key(1, ""));
}

TEST(programs_come_back_as_they_were_kept) {
    Store s;
    CHECK(!s.changed() && !s.find(1));
    const auto a = prog(7, 13), b = prog(9, 4096), c = prog(3, 1);
    s.add(0x1122334455667788ull, a.data(), a.size());
    s.add(2, b.data(), b.size());
    s.add(3, c.data(), c.size());
    CHECK(s.changed() && s.size() == 3);
    const std::vector<uint8_t> f = s.pack(5);
    CHECK(f.size() % 4 == 0);
    Store r;
    CHECK(r.parse(f.data(), f.size(), 5));
    CHECK(r.size() == 3 && !r.changed());
    CHECK(r.find(0x1122334455667788ull) && r.find(0x1122334455667788ull)->bytes == a);
    CHECK(r.find(2) && r.find(2)->bytes == b);
    CHECK(r.find(3) && r.find(3)->bytes == c);
    CHECK(!r.find(4));
}

TEST(only_the_programs_of_this_run_are_written_again) {
    Store s;
    const auto a = prog(1, 8), b = prog(2, 8), c = prog(3, 8);
    s.add(1, a.data(), a.size());
    s.add(2, b.data(), b.size());
    const std::vector<uint8_t> f = s.pack(5);
    Store r;
    CHECK(r.parse(f.data(), f.size(), 5));
    CHECK(r.find(1));  // the second one's text has changed since: nobody asks for it
    r.add(3, c.data(), c.size());
    CHECK(r.changed());
    const std::vector<uint8_t> g = r.pack(5);
    Store t2;
    CHECK(t2.parse(g.data(), g.size(), 5));
    CHECK(t2.size() == 2 && t2.find(1) && t2.find(3) && !t2.find(2));
    CHECK(r.pack(5, true).size() > g.size());
    r.saved();
    CHECK(!r.changed());
    r.drop(1);
    CHECK(r.changed() && !r.find(1) && r.size() == 2);
    r.add(3, a.data(), a.size());
    CHECK(r.size() == 2 && r.find(3)->bytes == a);
}

TEST(a_damaged_file_is_not_read) {
    Store s;
    const auto a = prog(1, 30), b = prog(2, 50);
    s.add(1, a.data(), a.size());
    s.add(2, b.data(), b.size());
    const std::vector<uint8_t> f = s.pack(5);
    Store r;
    CHECK(!r.parse(f.data(), f.size(), 6));  // written by another vitaGL
    CHECK(!r.parse(nullptr, 0, 5));
    for (size_t n = 0; n < f.size(); ++n) CHECK(!r.parse(f.data(), n, 5));  // cut short anywhere
    for (size_t i = 0; i < f.size(); ++i) {                                 // any one byte changed
        std::vector<uint8_t> g = f;
        g[i] ^= 0x10;
        CHECK(!r.parse(g.data(), g.size(), 5));
    }
    CHECK(r.size() == 0);
    std::vector<uint8_t> longer = f;
    longer.push_back(0);
    CHECK(!r.parse(longer.data(), longer.size(), 5));
    CHECK(r.parse(f.data(), f.size(), 5) && r.size() == 2);
}

TEST_MAIN()
