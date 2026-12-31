// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// A parallel loop over the Vita's CPU cores (task 14d). Worker threads pinned to cores 1 and 2,
// and (optionally) one on core 3, the system core, wait on semaphores. parallel_for() wakes them, the
// calling thread joins in as worker 0, and the items are handed out one at a time from a
// shared counter. It returns when every item is done. Each call's items must be independent;
// `worker` (0..workers()-1) selects per-thread working memory.
#pragma once

#include <psp2/types.h>
#include <stdint.h>

#include "job_slots.h"

namespace plat {

// v1.1.0 The calling thread is the physics': par::kPhysics from now on.
void claim_physics_slot();

class Jobs {
public:
    using Fn = void (*)(void* ctx, int index, int worker);
    static constexpr int kMaxWorkers = 4;  // including the caller

    // How many of the started workers parallel_for uses (1..workers()); all by default. The
    // core-3 worker is the last one, so active(3) leaves it idle.
    void set_active(int n) { active_ = n < 1 ? 1 : (n > workers() ? workers() : n); }
    int active() const { return active_ ? active_ : workers(); }
    // True if a worker runs on core 3 (the system core).
    bool has_system_core() const { return system_core_; }

    // Starts the workers; false if no thread could be created (parallel_for then runs
    // everything on the caller). v0.49 (phase 10): with `core3`, also a worker on CPU3
    // (SCE_KERNEL_CPU_MASK_SYSTEM, 0x80000: free to games only with a plugin such as
    // CapUnlocker). It is kept only if the kernel accepts the mask and the thread is then seen
    // running on CPU 3; otherwise it is removed and the work stays on cores 0-2. core3_note()
    // says what happened.
    bool init(bool core3 = false);
    const char* core3_note() const { return core3_note_; }
    // The CPU each worker last reported running on (-1: not seen); 0 is the caller.
    int worker_cpu(int w) const { return w > 0 && w < kMaxWorkers ? cpu_[w] : -1; }
    SceUID worker_thread(int w) const { return w > 0 && w <= thread_count_ ? thread_[w - 1] : -1; }

    // v0.49 diagnostics since the last take_stats(): calls, items, the largest call (queue
    // depth), items and busy microseconds per worker, and how long the caller waited for the
    // workers after finishing its own share (sync wait).
    struct Stats {
        uint32_t calls = 0, items = 0, max_items = 0;
        uint32_t worker_items[kMaxWorkers] = {};
        uint64_t worker_busy_us[kMaxWorkers] = {};
        uint64_t wait_us = 0, max_wait_us = 0;
    };
    Stats take_stats();
    // v0.49: 1..workers()-1 on a worker thread, 0 on any other thread.
    int current_worker() const;
    void shutdown();
    int workers() const { return 1 + thread_count_; }

    void parallel_for(int n, Fn fn, void* ctx);

    // v1.0.6 The same without the caller: the workers begin, the caller goes on with something else (it issues
    // draw calls, which only it can), and finish() helps with what is left and waits for the rest. One such batch at
    // a time: start() finishes the one before. What the items use is not to be touched in between.
    // Without a worker finish() does it all.
    // v1.1.0 parallel_for() leaves it running: the workers put it aside after the item they are at and help with the urgent
    // one first (job_slots.h). Before, parallel_for() waited for all of it.
    void start(int n, Fn fn, void* ctx);
    void finish();
    bool started() const { return aside_; }

private:
    static int entry(SceSize args, void* argp);
    friend class JobSlots;
    void run(int worker);
    void wake(int most);
    void count(int n);
    void close(JobSlots::Lane l);
    void wait(JobSlots::Lane l);  // for JobSlots
    void signal(JobSlots::Lane l);
    JobSlots slots_;
    bool aside_ = false;  // start(), until finish()

    SceUID thread_[kMaxWorkers - 1] = {-1, -1, -1};
    SceUID start_[kMaxWorkers - 1] = {-1, -1, -1};
    int active_ = 0;
    bool system_core_ = false;
    const char* core3_note_ = "not requested";
    volatile int cpu_[kMaxWorkers] = {-1, -1, -1, -1};
    Stats stats_;
    SceUID done_[JobSlots::kLanes] = {-1, -1};
    int thread_count_ = 0;
    volatile bool stop_ = false;
};

}  // namespace plat
