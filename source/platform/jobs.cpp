// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "jobs.h"

#include "../game/thread_slot.h"

#include <psp2/kernel/cpu.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>

namespace plat {

namespace {
struct Start {
    Jobs* jobs;
    int worker;
};

// v0.49 (phase 10): the thread slot (game/thread_slot.h) of the calling thread: 1..3 for this
// Jobs' workers, 0 for anything else (the main thread).
const Jobs* g_slot_jobs = nullptr;
int current_slot() { return g_slot_jobs ? g_slot_jobs->current_worker() : 0; }
}  // namespace

int Jobs::current_worker() const {
    const SceUID me = sceKernelGetThreadId();
    for (int k = 0; k < thread_count_; ++k)
        if (thread_[k] == me) return k + 1;
    return 0;
}

int Jobs::entry(SceSize, void* argp) {
    const Start* s = static_cast<const Start*>(argp);  // copied by sceKernelStartThread
    Jobs* j = s->jobs;
    const int w = s->worker;
    j->cpu_[w] = sceKernelGetCpuId();
    for (;;) {
        sceKernelWaitSema(j->start_[w - 1], 1, nullptr);
        if (j->stop_) break;
        j->cpu_[w] = sceKernelGetCpuId();  // v0.49: where it really runs (diagnostics)
        j->run(w);
        sceKernelSignalSema(j->done_, 1);
    }
    return sceKernelExitDeleteThread(0);
}

void Jobs::run(int worker) {
    const uint64_t t0 = sceKernelGetProcessTimeWide();
    uint32_t done = 0;
    for (;;) {
        const int i = __atomic_fetch_add(&next_, 1, __ATOMIC_SEQ_CST);
        if (i >= n_) break;
        fn_(ctx_, i, worker);
        ++done;
    }
    // Each worker writes only its own slots; the caller reads them after the done semaphore.
    stats_.worker_items[worker] += done;
    stats_.worker_busy_us[worker] += sceKernelGetProcessTimeWide() - t0;
}

Jobs::Stats Jobs::take_stats() {
    const Stats s = stats_;
    stats_ = Stats();
    return s;
}

bool Jobs::init(bool core3) {
    done_ = sceKernelCreateSema("jobs_done", 0, 0, kMaxWorkers, nullptr);
    if (done_ < 0) return false;
    // Keep the caller (the main thread) on core 0 so it does not share a core with a worker.
    sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), SCE_KERNEL_CPU_MASK_USER_0);
    // Cores 1 and 2 only. Core 3 (SCE_KERNEL_CPU_MASK_SYSTEM, "system-reserved" in the SDK)
    // was tried in 0.23.0 on PS Vita 1000: posing 32 was 19% faster on average but 26% slower at
    // worst, so it was not used; yet from 2 s after the first loop ran on it, the whole system
    // slowed (400-1000 ms frames, 1.5 s log writes, 10x slower texture loading) for minutes.
    // Not used. [Obs]
    // v0.49 (phase 10): CPU3 again, only on request (cpu3.txt), validated below. [Obs] above:
    // without validation and measurement it is not used.
    const int mask[] = {SCE_KERNEL_CPU_MASK_USER_1, SCE_KERNEL_CPU_MASK_USER_2, SCE_KERNEL_CPU_MASK_SYSTEM};
    const int count = core3 ? 3 : 2;
    for (int k = 0; k < count; ++k) {
        start_[thread_count_] = sceKernelCreateSema("jobs_start", 0, 0, 1, nullptr);
        if (start_[thread_count_] < 0) break;
        // The same priority as the main thread (the default for user threads).
        const SceUID t = sceKernelCreateThread("jobs_worker", entry, 0x10000100, 0x10000, 0, mask[k], nullptr);
        if (t < 0) {
            sceKernelDeleteSema(start_[thread_count_]);
            start_[thread_count_] = -1;
            if (mask[k] == SCE_KERNEL_CPU_MASK_SYSTEM) core3_note_ = "thread creation with mask 0x80000 refused";
            break;
        }
        if (mask[k] == SCE_KERNEL_CPU_MASK_SYSTEM && sceKernelGetThreadCpuAffinityMask(t) != SCE_KERNEL_CPU_MASK_SYSTEM) {
            core3_note_ = "the kernel did not keep mask 0x80000";
            sceKernelDeleteThread(t);
            sceKernelDeleteSema(start_[thread_count_]);
            start_[thread_count_] = -1;
            break;
        }
        thread_[thread_count_] = t;
        Start s = {this, thread_count_ + 1};
        ++thread_count_;
        if (mask[k] == SCE_KERNEL_CPU_MASK_SYSTEM) system_core_ = true;
        sceKernelStartThread(t, sizeof s, &s);
    }
    if (system_core_) {
        // The worker records its CPU when it starts; give it up to 100 ms to be scheduled.
        const int w = thread_count_;
        for (int k = 0; k < 100 && cpu_[w] < 0; ++k) sceKernelDelayThread(1000);
        if (cpu_[w] == 3) {
            core3_note_ = "running on CPU 3";
        } else {
            core3_note_ = cpu_[w] < 0 ? "the worker never ran" : "the worker ran on another CPU";
            // Remove it: the work stays on cores 0-2.
            stop_ = true;
            sceKernelSignalSema(start_[w - 1], 1);
            sceKernelWaitThreadEnd(thread_[w - 1], nullptr, nullptr);
            sceKernelDeleteSema(start_[w - 1]);
            start_[w - 1] = thread_[w - 1] = -1;
            --thread_count_;
            stop_ = false;
            system_core_ = false;
        }
    }
    g_slot_jobs = this;
    par::set_slot_fn(current_slot);
    return thread_count_ > 0;
}

void Jobs::shutdown() {
    finish();
    if (g_slot_jobs == this) {
        par::set_slot_fn(nullptr);
        g_slot_jobs = nullptr;
    }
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

// Hands out `n` items and wakes up to `most` workers.
int Jobs::wake(int n, Fn fn, void* ctx, int most) {
    fn_ = fn;
    ctx_ = ctx;
    n_ = n;
    __atomic_store_n(&next_, 0, __ATOMIC_SEQ_CST);
    const int avail = active() - 1 < most ? active() - 1 : most;
    for (int k = 0; k < avail; ++k) sceKernelSignalSema(start_[k], 1);
    return avail;
}

void Jobs::count(int n) {
    ++stats_.calls;
    stats_.items += static_cast<uint32_t>(n);
    if (static_cast<uint32_t>(n) > stats_.max_items) stats_.max_items = static_cast<uint32_t>(n);
}

void Jobs::parallel_for(int n, Fn fn, void* ctx) {
    finish();
    if (n <= 0) return;
    // Only as many workers as there are items beyond the caller's first.
    waiting_ = wake(n, fn, ctx, n - 1);
    count(n);
    finish();
}

void Jobs::start(int n, Fn fn, void* ctx) {
    finish();
    if (n <= 0) return;
    waiting_ = wake(n, fn, ctx, n);
    count(n);
}

void Jobs::finish() {
    if (waiting_ < 0) return;
    const int helpers = waiting_;
    cpu_[0] = sceKernelGetCpuId();
    run(0);
    if (helpers > 0) {
        const uint64_t tw = sceKernelGetProcessTimeWide();
        sceKernelWaitSema(done_, helpers, nullptr);
        const uint64_t w = sceKernelGetProcessTimeWide() - tw;
        stats_.wait_us += w;
        if (w > stats_.max_wait_us) stats_.max_wait_us = w;
    }
    waiting_ = -1;
}

}  // namespace plat
