// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.0.1 A lock that locks. std::mutex does nothing in this program: libstdc++ first asks whether the pthread
// library is linked in (its functions are weak symbols there), and it is not, so every std::mutex and every
// lock_guard on one was empty on the Vita. (A player's crash of 1.0.0: the sound loader's std::length_error,
// a stream handed to another sound between two of its reads.) This is the system's own light mutex; a thread
// may take it again while it has it. Use it with std::lock_guard<plat::Mutex>.
#pragma once

#ifdef __vita__
#include <psp2/kernel/threadmgr.h>
#else
#include <chrono>
#include <thread>
#endif

#include <mutex>

namespace plat {

class Mutex {
public:
#ifdef __vita__
    Mutex() { sceKernelCreateLwMutex(&work_, "plat::Mutex", SCE_KERNEL_MUTEX_ATTR_RECURSIVE, 0, nullptr); }
    ~Mutex() { sceKernelDeleteLwMutex(&work_); }
    void lock() { sceKernelLockLwMutex(&work_, 1, nullptr); }
    bool try_lock() { return sceKernelTryLockLwMutex(&work_, 1) >= 0; }
    void unlock() { sceKernelUnlockLwMutex(&work_, 1); }
#else
    Mutex() = default;
    void lock() { m_.lock(); }
    bool try_lock() { return m_.try_lock(); }
    void unlock() { m_.unlock(); }
#endif
    Mutex(const Mutex&) = delete;
    Mutex& operator=(const Mutex&) = delete;

private:
#ifdef __vita__
    SceKernelLwMutexWork work_;
#else
    std::recursive_mutex m_;
#endif
};

// Tries, at start, whether a held one keeps another thread out and lets it in afterwards; for the log.
bool locks_work();

// This thread waits so many microseconds, for others.
#ifdef __vita__
inline void nap(unsigned us) { sceKernelDelayThread(us); }
#else
inline void nap(unsigned us) { std::this_thread::sleep_for(std::chrono::microseconds(us)); }
#endif

}  // namespace plat
