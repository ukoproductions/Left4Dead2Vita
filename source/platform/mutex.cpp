// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "mutex.h"

#include <psp2/kernel/threadmgr.h>
#include <stdint.h>

namespace plat {

namespace {
int ask(SceSize, void* argp) {
    Mutex* m = *static_cast<Mutex**>(argp);
    const bool got = m->try_lock();
    if (got) m->unlock();
    return sceKernelExitThread(got ? 1 : 0);
}
// What another thread gets: 1 the lock, 0 not, -1 no thread.
int another_gets(Mutex* m) {
    const SceUID t = sceKernelCreateThread("lock_probe", ask, 0x10000100, 0x1000, 0, SCE_KERNEL_THREAD_CPU_AFFINITY_MASK_DEFAULT, nullptr);
    if (t < 0) return -1;
    int got = -1;
    if (sceKernelStartThread(t, sizeof m, &m) >= 0) sceKernelWaitThreadEnd(t, &got, nullptr);
    sceKernelDeleteThread(t);
    return got;
}
}  // namespace

bool locks_work() {
    Mutex m;
    m.lock();
    const bool again = m.try_lock();  // by the thread that has it
    if (again) m.unlock();
    const int held = another_gets(&m);
    m.unlock();
    return again && held == 0 && another_gets(&m) == 1;
}

}  // namespace plat

// The guards of statics made when a function first runs ([ABI] Itanium C++ ABI 3.3.3, ARM's 32-bit guard: bit 0
// of the first byte says "made"). libstdc++'s own are as empty as its std::mutex here, and the posing and thinking
// workers run the same functions at the same time. Byte 1: somebody is making it now.
extern "C" {
int __cxa_guard_acquire(uint32_t* g) {
    uint8_t* b = reinterpret_cast<uint8_t*>(g);
    for (;;) {
        if (__atomic_load_n(&b[0], __ATOMIC_ACQUIRE) & 1u) return 0;
        uint8_t none = 0;
        if (__atomic_compare_exchange_n(&b[1], &none, 1, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
            if (!(__atomic_load_n(&b[0], __ATOMIC_ACQUIRE) & 1u)) return 1;
            __atomic_store_n(&b[1], 0, __ATOMIC_RELEASE);  // made between the two looks
            return 0;
        }
        sceKernelDelayThread(100);
    }
}
void __cxa_guard_release(uint32_t* g) {
    uint8_t* b = reinterpret_cast<uint8_t*>(g);
    __atomic_store_n(&b[0], 1, __ATOMIC_RELEASE);
    __atomic_store_n(&b[1], 0, __ATOMIC_RELEASE);
}
void __cxa_guard_abort(uint32_t* g) { __atomic_store_n(&reinterpret_cast<uint8_t*>(g)[1], 0, __ATOMIC_RELEASE); }
}
