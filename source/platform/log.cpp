// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "log.h"

#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <stdio.h>
#include <string.h>

namespace plat {

namespace {

// Lines are queued in a ring and written by a low-priority thread every ~100 ms, so a slow
// memory card or debug console never stalls a frame (task 17: single writes took ~300 ms on
// hardware, one per spawned infected and per perf line).
constexpr int kRing = 64 * 1024;
char g_ring[kRing];
int g_head = 0, g_tail = 0;     // write at head, read at tail
unsigned g_dropped = 0;         // lines lost to a full ring
SceKernelLwMutexWork g_mutex;
SceUID g_thread = -1;
volatile bool g_stop = false;

SceUID g_fd = -1;
SceUInt64 g_t0 = 0;
LogStats g_stats;

// v0.62.6 the main thread's own cost of each log call (formatting and queueing).
SceUInt64 g_call_max_us = 0, g_call_sum_us = 0;
unsigned g_calls = 0;
int g_writer_note = 0;  // the refused priority's error, for log_init's line

// Takes everything queued (up to `cap` bytes) into `out`. v0.62.6 in at most two copies, so
// the lock is held as briefly as possible (the main thread waits on it to queue a line).
int take(char* out, int cap) {
    sceKernelLockLwMutex(&g_mutex, 1, nullptr);
    int n = (g_head - g_tail + kRing) % kRing;
    if (n > cap) n = cap;
    const int first = n < kRing - g_tail ? n : kRing - g_tail;
    memcpy(out, g_ring + g_tail, first);
    memcpy(out + first, g_ring, n - first);
    g_tail = (g_tail + n) % kRing;
    sceKernelUnlockLwMutex(&g_mutex, 1);
    return n;
}

void write_out(const char* buf, int n) {
    if (n <= 0) return;
    const SceUInt64 t0 = sceKernelGetProcessTimeWide();
    // sceClibPrintf takes a C string; print it a line at a time from a terminated copy.
    static char line[600];
    for (int i = 0; i < n;) {
        int j = i;
        while (j < n && buf[j] != '\n') ++j;
        const int len = (j < n ? j + 1 : j) - i;
        const int c = len < static_cast<int>(sizeof line) - 1 ? len : static_cast<int>(sizeof line) - 1;
        memcpy(line, buf + i, c);
        line[c] = 0;
        sceClibPrintf("%s", line);
        i += len;
    }
    const SceUInt64 t1 = sceKernelGetProcessTimeWide();
    if (g_fd >= 0) sceIoWrite(g_fd, buf, n);
    const SceUInt64 t2 = sceKernelGetProcessTimeWide();
    const float pm = (t1 - t0) / 1000.f, wm = (t2 - t1) / 1000.f;
    if (pm > g_stats.printf_max_ms) g_stats.printf_max_ms = pm;
    if (wm > g_stats.write_max_ms) g_stats.write_max_ms = wm;
    g_stats.bytes += static_cast<unsigned>(n);
}

volatile int g_core = -1;  // where the writer runs

int writer(SceSize, void*) {
    static char buf[16 * 1024];
    g_core = sceKernelGetCpuId();
    for (;;) {
        const bool stopping = g_stop;
        int n;
        while ((n = take(buf, sizeof buf)) > 0) write_out(buf, n);
        if (stopping) break;
        sceKernelDelayThread(100 * 1000);
    }
    return sceKernelExitDeleteThread(0);
}

}  // namespace

bool emulated() {
    for (int i = 0; g_thread >= 0 && g_core < 0 && i < 50; ++i) sceKernelDelayThread(1000);
    return g_core == 0;
}

void log_init(const char* path) {
    g_t0 = sceKernelGetProcessTimeWide();
    // Create every parent directory of `path` (sceIoMkdir fails harmlessly if it exists).
    char dir[256];
    strncpy(dir, path, sizeof dir - 1);
    dir[sizeof dir - 1] = 0;
    for (char* p = strchr(dir, '/'); p; p = strchr(p + 1, '/')) {
        *p = 0;
        if (strchr(dir, ':') && dir[strlen(dir) - 1] != ':') sceIoMkdir(dir, 0777);
        *p = '/';
    }
    // v0.64.1 the last launch's log is kept as <name>_prev.txt (a restart used to lose it).
    {
        char prev[260];
        const char* dot = strrchr(path, '.');
        const size_t stem = dot ? static_cast<size_t>(dot - path) : strlen(path);
        if (stem + 10 < sizeof prev) {
            memcpy(prev, path, stem);
            snprintf(prev + stem, sizeof prev - stem, "_prev%s", dot ? dot : "");
            sceIoRemove(prev);
            sceIoRename(path, prev);
        }
    }
    g_fd = sceIoOpen(path, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
    sceKernelCreateLwMutex(&g_mutex, "log", 0, 0, nullptr);
    // Lower priority than the main thread (larger number = lower), on any core.
    // v0.62.6 the default plus 40 was refused on hardware, it seems ([SDK, from memory] user
    // threads run from 64, the highest, to 191; the default 0x10000100 is 160): with no writer,
    // every line was written to the memory card on the spot, 4-6 ms each (an 80-130 ms stall at
    // each 5-second report). Recorded here: that priority is tried and its thread never started.
    {
        const SceUID t = sceKernelCreateThread("log_probe", writer, 0x10000100 + 40, 0x4000, 0, SCE_KERNEL_THREAD_CPU_AFFINITY_MASK_DEFAULT, nullptr);
        if (t >= 0) sceKernelDeleteThread(t);
        g_writer_note = t >= 0 ? 0 : t;
    }
    // On cores 1 and 2, off the game thread's core 0 (audio.cpp, jobs.cpp).
    static const int kPrio[] = {0x10000100 + 20, 0x10000100 + 10, 0x10000100};
    for (int p : kPrio) {
        g_thread = sceKernelCreateThread("log_writer", writer, p, 0x4000, 0, SCE_KERNEL_CPU_MASK_USER_1 | SCE_KERNEL_CPU_MASK_USER_2, nullptr);
        if (g_thread >= 0) {
            sceKernelStartThread(g_thread, 0, nullptr);
            log_printf("log: writer thread at priority 0x%08X (the default plus 40: %s 0x%08X)", static_cast<unsigned>(p),
                       g_writer_note ? "refused," : "accepted", static_cast<unsigned>(g_writer_note));
            return;
        }
    }
    log_printf("log: no writer thread (0x%08X): every line is written as it comes", static_cast<unsigned>(g_thread));
}

void log_printf(const char* fmt, ...) {
    char line[512];
    const SceUInt64 call_t0 = sceKernelGetProcessTimeWide();
    const SceUInt64 ms = (call_t0 - g_t0) / 1000;
    int n = snprintf(line, sizeof line, "[%6llu.%03llu] ", ms / 1000, ms % 1000);
    va_list ap;
    va_start(ap, fmt);
    int m = vsnprintf(line + n, sizeof line - n - 1, fmt, ap);
    va_end(ap);
    if (m < 0) m = 0;
    n += m;
    if (n > static_cast<int>(sizeof line) - 2) n = sizeof line - 2;
    line[n++] = '\n';
    line[n] = 0;
    if (g_thread < 0) {  // no writer thread (before init, or it failed): write directly
        write_out(line, n);
    } else {
        sceKernelLockLwMutex(&g_mutex, 1, nullptr);
        const int used = (g_head - g_tail + kRing) % kRing;
        if (used + n >= kRing) {
            ++g_dropped;
        } else {
            const int first = n < kRing - g_head ? n : kRing - g_head;
            memcpy(g_ring + g_head, line, first);
            memcpy(g_ring, line + first, n - first);
            g_head = (g_head + n) % kRing;
        }
        sceKernelUnlockLwMutex(&g_mutex, 1);
    }
    const SceUInt64 us = sceKernelGetProcessTimeWide() - call_t0;
    if (us > g_call_max_us) g_call_max_us = us;
    g_call_sum_us += us;
    ++g_calls;
}

int log_thread() { return g_thread; }

LogStats log_stats() {
    LogStats s = g_stats;
    s.dropped = g_dropped;
    s.call_max_ms = g_call_max_us / 1000.f;
    s.call_avg_us = g_calls ? static_cast<float>(g_call_sum_us) / g_calls : 0.f;
    s.calls = g_calls;
    return s;
}

void log_reset_max() {
    g_call_max_us = g_call_sum_us = 0;
    g_calls = 0;
    g_stats.printf_max_ms = 0;
    g_stats.write_max_ms = 0;
}

void log_shutdown() {
    if (g_thread >= 0) {
        g_stop = true;
        sceKernelWaitThreadEnd(g_thread, nullptr, nullptr);
        g_thread = -1;
    }
    if (g_fd >= 0) sceIoClose(g_fd);
    g_fd = -1;
}

}  // namespace plat
