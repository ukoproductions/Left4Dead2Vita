// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.1.0 platform/aside.h: what is handed over is done by another thread, all of it, in order.
#include <atomic>
#include <chrono>
#include <cstdarg>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <thread>
#include <vector>

#include "aside.h"
#include "file.h"
#include "test.h"

static std::vector<std::pair<std::string, std::string>> g_files;
namespace plat {
void log_printf(const char*, ...) {}
static std::atomic<size_t> g_room{64u << 20};
static std::atomic<int> g_reads{0};
size_t heap_room() { return g_room; }
void FileData::release() {
    free(data);
    data = nullptr;
    size = 0;
}
bool read_file(const char* path, FileData* out, int*) {
    ++g_reads;
    std::this_thread::sleep_for(std::chrono::milliseconds(15));
    if (path[0] == '-') return false;
    out->size = strlen(path);
    out->data = static_cast<uint8_t*>(malloc(out->size + 1));
    memcpy(out->data, path, out->size + 1);
    return true;
}
bool write_file(const char* path, const void* data, size_t size) {
    std::this_thread::sleep_for(std::chrono::milliseconds(20));  // (a slow card)
    g_files.emplace_back(path, std::string(static_cast<const char*>(data), size));
    return true;
}
}  // namespace plat

TEST(in_order_on_another_thread) {
    plat::Aside a("test");
    std::vector<int> done;
    std::thread::id who;
    CHECK(a.idle());
    for (int k = 0; k < 2000; ++k) a.post([&, k] { done.push_back(k), who = std::this_thread::get_id(); });
    a.drain();
    CHECK(done.size() == 2000);
    bool order = true;
    for (int k = 0; k < static_cast<int>(done.size()); ++k) order = order && done[static_cast<size_t>(k)] == k;
    CHECK(order);
    CHECK(who != std::this_thread::get_id());
    CHECK(a.idle());
}

TEST(what_is_still_to_do_is_done_before_it_goes) {
    std::atomic<int> n{0};
    {
        plat::Aside a("test");
        for (int k = 0; k < 50; ++k) a.post([&] { ++n; });
    }
    CHECK(n == 50);
}

TEST(files_beside_the_game) {
    const auto t0 = std::chrono::steady_clock::now();
    std::string text = "one";
    plat::write_file_later("a", text);
    text = "two";  // (what was handed over is a copy)
    plat::write_file_later("b", "b");
    plat::write_file_later("a", text);
    const double asked = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    plat::files_written();
    CHECK(asked < 20.0);
    CHECK(g_files.size() == 3);
    std::map<std::string, std::string> last;
    for (const auto& f : g_files) last[f.first] = f.second;
    CHECK(last["a"] == "two" && last["b"] == "b");
}

static bool holds(plat::FileData& f, const char* what) {
    const bool ok = f.data && f.size == strlen(what) && !memcmp(f.data, what, f.size);
    f.release();
    return ok;
}

TEST(files_read_ahead_are_read_once_and_taken) {
    using plat::Ahead;
    plat::FileData f;
    plat::g_reads = 0;
    CHECK(plat::file_ahead("x") == Ahead::None);
    CHECK(plat::ask_file_ahead("x"));
    CHECK(!plat::ask_file_ahead("x"));  // it was asked for
    CHECK(plat::file_ahead("x") == Ahead::Coming);
    CHECK(plat::take_file("x", &f) && holds(f, "x"));  // still on its way
    CHECK(plat::file_ahead("x") == Ahead::None);
    CHECK(plat::ask_file_ahead("y") && plat::ask_file_ahead("-no"));
    while (plat::file_ahead("-no") == Ahead::Coming) plat::nap(500);
    CHECK(plat::file_ahead("y") == Ahead::There && plat::file_ahead("-no") == Ahead::Missing);
    const int before = plat::g_reads;
    CHECK(plat::take_file("y", &f) && holds(f, "y"));
    CHECK(plat::g_reads == before);
    CHECK(!plat::take_file("-no", &f));  // (tried once more, and it says why)
    CHECK(plat::take_file("never asked for", &f) && holds(f, "never asked for"));
}

TEST(no_more_than_there_is_room_for) {
    int asked = 0;
    for (int k = 0; k < 10; ++k) asked += plat::ask_file_ahead(("f" + std::to_string(k)).c_str());
    CHECK(asked == plat::kMostAhead);
    plat::forget_files_ahead();
    for (int k = 0; k < 10; ++k) CHECK(plat::file_ahead(("f" + std::to_string(k)).c_str()) == plat::Ahead::None);
    plat::g_room = 1u << 20;
    CHECK(!plat::ask_file_ahead("z"));
    plat::g_room = 64u << 20;
}

TEST(taken_and_asked_for_in_any_order) {
    plat::FileData f;
    for (int k = 0; k < 400; ++k) {
        const std::string p = "p" + std::to_string(k * 7 % 5);
        plat::ask_file_ahead(p.c_str());
        if (k % 3 == 0) CHECK(plat::take_file(p.c_str(), &f) && holds(f, p.c_str()));
        if (k % 50 == 49) plat::forget_files_ahead();
    }
    plat::forget_files_ahead();
}

TEST_MAIN()
