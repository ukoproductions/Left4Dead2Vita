// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.1.0 platform/job_slots.h on the PC's threads: every item once, nothing lost, nothing left behind after close().
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>

#include "job_slots.h"
#include "test.h"

namespace {

struct Sema {
    std::mutex m;
    std::condition_variable c;
    int n = 0;
    void signal() {
        std::lock_guard<std::mutex> g(m);
        n = 1;
        c.notify_one();
    }
    void wait(int ms) {
        std::unique_lock<std::mutex> g(m);
        c.wait_for(g, std::chrono::milliseconds(ms), [&] { return n > 0; });
        n = 0;
    }
};

struct Pool {
    plat::JobSlots slots;
    Sema start[2], done[plat::JobSlots::kLanes];
    std::atomic<bool> stop{false};
    std::vector<std::thread> t;
    void wait(plat::JobSlots::Lane l) { done[l].wait(1); }
    void signal(plat::JobSlots::Lane l) { done[l].signal(); }
    Pool() {
        for (int k = 0; k < 2; ++k)
            t.emplace_back([this, k] {
                while (!stop) {
                    start[k].wait(50);
                    slots.work(k + 1, *this);
                }
            });
    }
    ~Pool() {
        stop = true;
        for (Sema& s : start) s.signal();
        for (std::thread& x : t) x.join();
    }
    void open(plat::JobSlots::Lane l, int n, plat::JobSlots::Fn f, void* c) {
        slots.open(l, n, f, c);
        for (Sema& s : start) s.signal();
    }
};

struct Batch {
    std::vector<int> hits;  // written by whoever has the item, read after close(): a race would show here (and under tsan)
    std::vector<int> by;
    int spin = 0;
    static void item(void* c, int i, int w) {
        Batch& b = *static_cast<Batch*>(c);
        volatile int x = 0;
        for (int k = 0; k < b.spin; ++k) x = x + k;
        ++b.hits[static_cast<size_t>(i)];
        b.by[static_cast<size_t>(i)] = w;
    }
    void fit(int n, int s) { hits.assign(static_cast<size_t>(n), 0), by.assign(static_cast<size_t>(n), -1), spin = s; }
    bool all_once() const {
        for (int h : hits)
            if (h != 1) return false;
        return true;
    }
};

}  // namespace

TEST(every_item_once_in_both_lanes) {
    using plat::JobSlots;
    Pool p;
    Batch aside, now;
    uint32_t rng = 7;
    auto next = [&] { return rng = rng * 1664525u + 1013904223u, rng >> 8; };
    int helped = 0, urgent_helped = 0;
    for (int round = 0; round < 4000; ++round) {
        aside.fit(1 + static_cast<int>(next() % 40), static_cast<int>(next() % 3000));
        p.open(JobSlots::kAside, static_cast<int>(aside.hits.size()), Batch::item, &aside);
        for (int k = static_cast<int>(next() % 4); k-- > 0;) {
            now.fit(1 + static_cast<int>(next() % 12), static_cast<int>(next() % 1500));
            p.open(JobSlots::kNow, static_cast<int>(now.hits.size()), Batch::item, &now);
            p.slots.close(JobSlots::kNow, p);
            CHECK(now.all_once());
            for (int w : now.by) urgent_helped += w > 0;
        }
        p.slots.close(JobSlots::kAside, p);
        CHECK(aside.all_once());
        for (int w : aside.by) helped += w > 0;
    }
    std::printf("    workers did %d items beside the main thread and %d urgent ones\n", helped, urgent_helped);
    CHECK(helped > 1000 && urgent_helped > 100);
}

TEST(nothing_is_done_by_the_caller_that_was_not_opened) {
    Pool p;
    Batch b;
    b.fit(3, 0);
    p.open(plat::JobSlots::kNow, 3, Batch::item, &b);
    p.slots.close(plat::JobSlots::kNow, p);
    CHECK(b.all_once() && !p.slots.is_open(plat::JobSlots::kNow));
    CHECK_EQ(p.slots.close(plat::JobSlots::kNow, p), 0);  // closed: nothing more
}

TEST_MAIN()
