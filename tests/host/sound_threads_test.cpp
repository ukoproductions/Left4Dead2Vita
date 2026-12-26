// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.0.1: the sound system used by three threads at once, as on the Vita (the game, the mixer, the loader),
// over a small bank made here: each wave holds one value all through, so that a piece of another sound in a
// stream is heard at once.
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include "sound.h"
#include "test.h"

namespace {

struct Def {
    const char* name;
    uint32_t frames, channels;
    int32_t loop;
    int16_t value;
};
// Over 2 MB is streamed (sound.cpp kStreamBytes). Sorted by name.
const Def kDefs[] = {
    {"long.end", 1100000, 1, -1, 3000},     {"long.minus", 1050000, 1, 0, -8000}, {"long.plus", 3100000, 1, 0, 8000},
    {"long.stereo", 600000, 2, 1000, 5000}, {"short.a", 4000, 1, -1, 1000},       {"short.b", 90000, 1, 0, 2000},
    {"short.c", 30000, 2, -1, 1500},        {"short.d", 200000, 2, -1, -1500},
};
constexpr int kCount = sizeof kDefs / sizeof kDefs[0];

const std::string& bank() {
    static std::string path;
    if (!path.empty()) return path;
    std::string names;
    std::vector<vsnd::Script> scripts;
    std::vector<vsnd::Wave> waves;
    std::vector<int16_t> samples;
    for (const Def& d : kDefs) {
        vsnd::Script s = {};
        s.name = static_cast<uint32_t>(names.size());
        s.flags = d.frames < 100000 ? vsnd::SCRIPT_PRELOAD : 0;
        s.auto_queue = vsnd::kNone;
        s.volume[0] = s.volume[1] = 1.f;
        s.pitch[0] = s.pitch[1] = 100.f;
        s.wave_first = static_cast<uint32_t>(waves.size());
        s.wave_count = 1;
        vsnd::Wave w = {};
        w.name = s.name;
        w.rate = snd::kRate;
        w.channels = d.channels;
        w.frames = d.frames;
        w.loop_start = d.loop;
        w.first = static_cast<uint32_t>(samples.size());
        samples.insert(samples.end(), size_t(d.frames) * d.channels, d.value);
        names += d.name;
        names.push_back(0);
        scripts.push_back(s);
        waves.push_back(w);
    }
    while (names.size() % 4) names.push_back(0);
    vsnd::Header h = {};
    std::memcpy(h.magic, vsnd::kMagic, 4);
    h.version = vsnd::kVersion;
    h.strings = {uint32_t(sizeof h), uint32_t(names.size())};
    h.scripts = {h.strings.offset + h.strings.count, uint32_t(scripts.size())};
    h.waves = {h.scripts.offset + uint32_t(scripts.size() * sizeof(vsnd::Script)), uint32_t(waves.size())};
    h.samples = {h.waves.offset + uint32_t(waves.size() * sizeof(vsnd::Wave)), uint32_t(samples.size())};
    h.file_size = h.samples.offset + uint32_t(samples.size() * 2);
    const std::string p = (std::filesystem::temp_directory_path() / ("l4d2vita_threads_" + std::to_string(std::random_device{}()) + ".vsnd")).string();
    FILE* f = std::fopen(p.c_str(), "wb");
    if (!f) return path;
    std::fwrite(&h, sizeof h, 1, f);
    std::fwrite(names.data(), 1, names.size(), f);
    std::fwrite(scripts.data(), sizeof scripts[0], scripts.size(), f);
    std::fwrite(waves.data(), sizeof waves[0], waves.size(), f);
    std::fwrite(samples.data(), 2, samples.size(), f);
    std::fclose(f);
    static struct Gone {
        ~Gone() { std::remove(path.c_str()); }
    } gone;
    return path = p;
}

struct Threads {
    std::atomic<bool> stop{false};
    std::vector<std::thread> t;
    ~Threads() {
        stop = true;
        for (std::thread& x : t) x.join();
    }
};

double seconds() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

// A minute long under the thread checker is short enough; as a plain test it is quick.
double length() {
    const char* e = std::getenv("L4D2_THREAD_TEST_SECONDS");
    return e ? std::atof(e) : 1.2;
}

}  // namespace

// The fault behind the crashes of 1.0.0: a stream's place given to another sound while the loader was reading
// for the one before. The new one must never hold a piece of the old, nor go on from its position.
TEST(a_stream_given_to_another_sound_keeps_nothing_of_the_last) {
    snd::Sounds s;
    CHECK(s.open(bank().c_str(), nullptr));
    Threads th;
    th.t.emplace_back([&] {
        while (!th.stop)
            if (!s.service()) std::this_thread::yield();
    });
    std::mt19937 rng(7);
    static int16_t buf[2 * 512];
    int turns = 0, wrong = 0, silent = 0;
    const double until = seconds() + length();
    while (seconds() < until && wrong < 5) {
        ++turns;
        const int a = s.play("long.plus", snd::PlayParams());
        // Sometimes at once, sometimes when it has got far into its wave.
        if (turns % 8 == 0)
            for (int k = 0; k < 2600; ++k) s.mix(buf, 512);
        for (std::atomic<unsigned> k{unsigned(rng() % 6000)}; k; --k) {
        }
        s.stop(a);
        const int b = s.play("long.minus", snd::PlayParams());
        bool heard = false, bad = false;
        for (int k = 0; k < 40; ++k) {
            s.mix(buf, 512);
            for (int i = 0; i < 2 * 512; ++i) {
                heard = heard || buf[i] < 0;
                bad = bad || buf[i] > 0;
            }
            if (!heard) std::this_thread::sleep_for(std::chrono::microseconds(50));
        }
        wrong += bad;
        silent += !heard;
        s.stop(b);
    }
    std::printf("  %d times, a piece of the other sound %d times, never heard %d\n", turns, wrong, silent);
    CHECK_EQ(wrong, 0);
    CHECK(silent <= turns / 10);
}

TEST(the_game_the_mixer_and_the_loader_at_once) {
    snd::Sounds s;
    CHECK(s.open(bank().c_str(), nullptr));
    Threads th;
    th.t.emplace_back([&] {
        while (!th.stop)
            if (!s.service()) std::this_thread::yield();
    });
    std::atomic<int> mixes{0};
    th.t.emplace_back([&] {
        static int16_t buf[2 * 512];
        while (!th.stop) {
            s.mix(buf, 512);
            ++mixes;
        }
    });
    std::mt19937 rng(11);
    std::vector<int> ids;
    int played = 0, clocks = 0;
    const double until = seconds() + length();
    while (seconds() < until) {
        const unsigned what = rng() % 16;
        const float at[3] = {float(rng() % 900) - 450.f, float(rng() % 900) - 450.f, 0.f};
        if (what < 6) {
            snd::PlayParams p;
            p.pos = rng() & 1 ? at : nullptr;
            p.entity = int(rng() % 12);
            p.channel = int(rng() % 8);
            p.music = rng() % 5 == 0;
            p.held = rng() % 9 == 0;
            if (const int id = s.play(kDefs[rng() % kCount].name, p)) {
                ids.push_back(id);
                ++played;
            }
        } else if (what == 6) {
            const char* names[] = {"short.a", "short.b", "short.c"};
            s.precache(names, rng() % 4 ? 3 : 0);
        } else if (what == 7) {
            bool busy = false;
            s.give_back(200000, &busy);
        } else if (what == 8) {
            const float right[3] = {0, 1, 0};
            s.set_listener(at, right);
            s.update(seconds());
        } else if (!ids.empty()) {
            const size_t k = rng() % ids.size();
            snd::Sounds::Clock c;
            if (what == 9) s.move(ids[k], at);
            else if (what == 10) s.set_volume(ids[k], float(rng() % 100) * 0.01f);
            else if (what == 11) s.go(ids[k]);
            else if (what == 12) clocks += s.clock(ids[k], &c);
            else {
                s.stop(ids[k], what == 13 ? 0.02f : 0.f);
                ids[k] = ids.back();
                ids.pop_back();
            }
        }
    }
    for (const int id : ids) s.stop(id);
    const double by = seconds() + 5;
    while (s.stats().voices && seconds() < by) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    std::printf("  %d sounds, %d mixes, %d clocks read, %u waves loaded\n", played, mixes.load(), clocks, s.stats().loads);
    CHECK(played > 100 && mixes > 100);
    CHECK_EQ(s.stats().voices, 0);
    // Every byte is accounted for: with nothing playing all of it can be given back.
    bool busy = true;
    size_t got = 0;
    for (int k = 0; k < 2000 && (busy || s.stats().cache_bytes || s.stats().resident_bytes); ++k) {
        got += s.give_back(size_t(1) << 30, &busy);
        std::this_thread::sleep_for(std::chrono::microseconds(200));
    }
    CHECK_EQ(s.stats().cache_bytes, 0u);
    CHECK_EQ(s.stats().resident_bytes, 0u);
}

// The system's thread library is not part of the Vita program, and without it these do nothing (platform/mutex.h).
TEST(nothing_in_the_program_uses_the_locks_that_are_empty_there) {
    const char* const empty[] = {"std::mutex",       "std::recursive_mutex", "std::shared_mutex", "std::timed_mutex", "std::condition_variable",
                                 "std::thread",      "std::jthread",         "std::call_once",    "std::async",       "std::shared_ptr",
                                 "std::make_shared", "pthread_"};
    int files = 0;
    for (const auto& e : std::filesystem::recursive_directory_iterator(L4D2VITA_SOURCE_DIR)) {
        const std::string x = e.path().extension().string();
        if (!e.is_regular_file() || (x != ".h" && x != ".cpp") || e.path().filename() == "mutex.h") continue;
        FILE* f = std::fopen(e.path().string().c_str(), "rb");
        if (!f) continue;
        ++files;
        char line[2048];
        for (int n = 1; std::fgets(line, sizeof line, f); ++n) {
            if (char* c = std::strstr(line, "//")) *c = 0;
            for (const char* w : empty)
                if (std::strstr(line, w)) {
                    std::printf("  %s:%d: %s\n", e.path().string().c_str(), n, w);
                    CHECK(!"a lock that does nothing on the Vita: use plat::Mutex");
                }
        }
        std::fclose(f);
    }
    CHECK(files > 100);
}
TEST_MAIN()
