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

// Takes everything queued (up to `cap` bytes) into `out`.
int take(char* out, int cap) {
    sceKernelLockLwMutex(&g_mutex, 1, nullptr);
    int n = 0;
    while (g_tail != g_head && n < cap) {
        out[n++] = g_ring[g_tail];
        g_tail = (g_tail + 1) % kRing;
    }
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

int writer(SceSize, void*) {
    static char buf[16 * 1024];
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
    g_fd = sceIoOpen(path, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
    sceKernelCreateLwMutex(&g_mutex, "log", 0, 0, nullptr);
    // Lower priority than the main thread (larger number = lower), on any core.
    g_thread = sceKernelCreateThread("log_writer", writer, 0x10000100 + 40, 0x4000, 0, SCE_KERNEL_THREAD_CPU_AFFINITY_MASK_DEFAULT, nullptr);
    if (g_thread >= 0) sceKernelStartThread(g_thread, 0, nullptr);
}

void log_printf(const char* fmt, ...) {
    char line[512];
    const SceUInt64 ms = (sceKernelGetProcessTimeWide() - g_t0) / 1000;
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
        return;
    }
    sceKernelLockLwMutex(&g_mutex, 1, nullptr);
    const int used = (g_head - g_tail + kRing) % kRing;
    if (used + n >= kRing) {
        ++g_dropped;
    } else {
        for (int i = 0; i < n; ++i) {
            g_ring[g_head] = line[i];
            g_head = (g_head + 1) % kRing;
        }
    }
    sceKernelUnlockLwMutex(&g_mutex, 1);
}

LogStats log_stats() {
    LogStats s = g_stats;
    s.dropped = g_dropped;
    return s;
}

void log_reset_max() {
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
