// A parallel loop over the Vita's CPU cores (task 14d). Worker threads pinned to cores 1 and 2,
// and (optionally) one on core 3, the system core, wait on semaphores. parallel_for() wakes them, the
// calling thread joins in as worker 0, and the items are handed out one at a time from a
// shared counter. It returns when every item is done. Each call's items must be independent;
// `worker` (0..workers()-1) selects per-thread working memory.
#pragma once

#include <psp2/types.h>

namespace plat {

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
    // everything on the caller).
    bool init();
    void shutdown();
    int workers() const { return 1 + thread_count_; }

    void parallel_for(int n, Fn fn, void* ctx);

private:
    static int entry(SceSize args, void* argp);
    void run(int worker);

    SceUID thread_[kMaxWorkers - 1] = {-1, -1, -1};
    SceUID start_[kMaxWorkers - 1] = {-1, -1, -1};
    int active_ = 0;
    bool system_core_ = false;
    SceUID done_ = -1;
    int thread_count_ = 0;
    volatile bool stop_ = false;
    Fn fn_ = nullptr;
    void* ctx_ = nullptr;
    int n_ = 0;
    int next_ = 0;  // shared item counter (atomic access)
};

}  // namespace plat
