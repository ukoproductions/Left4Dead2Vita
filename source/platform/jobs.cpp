#include "jobs.h"

#include <psp2/kernel/threadmgr.h>

namespace plat {

namespace {
struct Start {
    Jobs* jobs;
    int worker;
};
}  // namespace

int Jobs::entry(SceSize, void* argp) {
    const Start* s = static_cast<const Start*>(argp);  // copied by sceKernelStartThread
    Jobs* j = s->jobs;
    const int w = s->worker;
    for (;;) {
        sceKernelWaitSema(j->start_[w - 1], 1, nullptr);
        if (j->stop_) break;
        j->run(w);
        sceKernelSignalSema(j->done_, 1);
    }
    return sceKernelExitDeleteThread(0);
}

void Jobs::run(int worker) {
    for (;;) {
        const int i = __atomic_fetch_add(&next_, 1, __ATOMIC_SEQ_CST);
        if (i >= n_) break;
        fn_(ctx_, i, worker);
    }
}

bool Jobs::init() {
    done_ = sceKernelCreateSema("jobs_done", 0, 0, kMaxWorkers, nullptr);
    if (done_ < 0) return false;
    // Keep the caller (the main thread) on core 0 so it does not share a core with a worker.
    sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), SCE_KERNEL_CPU_MASK_USER_0);
    const int mask[kMaxWorkers - 1] = {SCE_KERNEL_CPU_MASK_USER_1, SCE_KERNEL_CPU_MASK_USER_2};
    for (int k = 0; k < kMaxWorkers - 1; ++k) {
        start_[thread_count_] = sceKernelCreateSema("jobs_start", 0, 0, 1, nullptr);
        if (start_[thread_count_] < 0) break;
        // The same priority as the main thread (the default for user threads).
        const SceUID t = sceKernelCreateThread("jobs_worker", entry, 0x10000100, 0x10000, 0, mask[k], nullptr);
        if (t < 0) {
            sceKernelDeleteSema(start_[thread_count_]);
            start_[thread_count_] = -1;
            break;
        }
        thread_[thread_count_] = t;
        Start s = {this, thread_count_ + 1};
        ++thread_count_;
        sceKernelStartThread(t, sizeof s, &s);
    }
    return thread_count_ > 0;
}

void Jobs::shutdown() {
    stop_ = true;
    for (int k = 0; k < thread_count_; ++k) {
        sceKernelSignalSema(start_[k], 1);
        sceKernelWaitThreadEnd(thread_[k], nullptr, nullptr);
        sceKernelDeleteSema(start_[k]);
    }
    thread_count_ = 0;
    if (done_ >= 0) sceKernelDeleteSema(done_);
    done_ = -1;
}

void Jobs::parallel_for(int n, Fn fn, void* ctx) {
    if (n <= 0) return;
    fn_ = fn;
    ctx_ = ctx;
    n_ = n;
    __atomic_store_n(&next_, 0, __ATOMIC_SEQ_CST);
    // Wake only as many workers as there are items beyond the caller's first.
    const int helpers = n - 1 < thread_count_ ? n - 1 : thread_count_;
    for (int k = 0; k < helpers; ++k) sceKernelSignalSema(start_[k], 1);
    run(0);
    if (helpers > 0) sceKernelWaitSema(done_, helpers, nullptr);
}

}  // namespace plat
