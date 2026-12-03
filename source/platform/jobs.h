// A parallel loop over the Vita's three application CPU cores (task 14d). Two worker threads,
// one pinned to each of cores 1 and 2, wait on semaphores. parallel_for() wakes them, the
// calling thread joins in as worker 0, and the items are handed out one at a time from a
// shared counter. It returns when every item is done. Each call's items must be independent;
// `worker` (0..workers()-1) selects per-thread working memory.
#pragma once

#include <psp2/types.h>

namespace plat {

class Jobs {
public:
    using Fn = void (*)(void* ctx, int index, int worker);
    static constexpr int kMaxWorkers = 3;  // including the caller

    // Starts the workers; false if no thread could be created (parallel_for then runs
    // everything on the caller).
    bool init();
    void shutdown();
    int workers() const { return 1 + thread_count_; }

    void parallel_for(int n, Fn fn, void* ctx);

private:
    static int entry(SceSize args, void* argp);
    void run(int worker);

    SceUID thread_[kMaxWorkers - 1] = {-1, -1};
    SceUID start_[kMaxWorkers - 1] = {-1, -1};
    SceUID done_ = -1;
    int thread_count_ = 0;
    volatile bool stop_ = false;
    Fn fn_ = nullptr;
    void* ctx_ = nullptr;
    int n_ = 0;
    int next_ = 0;  // shared item counter (atomic access)
};

}  // namespace plat
