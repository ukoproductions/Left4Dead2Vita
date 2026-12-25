// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Line-based logging to ux0:data/l4d2vita/log.txt and the debug console (sceClibPrintf,
// visible in Vita3K's log). Lines are queued and written by a background thread every
// ~100 ms, so a slow write never stalls a frame; a crash loses at most the last ~0.1 s.
#pragma once

#include <stdarg.h>

namespace plat {

// Creates the data directory if needed, truncates the log file and starts the writer
// thread. Safe to call once.
void log_init(const char* path);
// The Vita's C library has no "%zu" / "%zd": the size is read as the next argument and every
// later conversion shifts (a "%s" after it crashed in strlen in 0.35.2). Cast sizes to
// unsigned and use "%u".
void log_printf(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
// Writes what is still queued and closes the file.
void log_shutdown();

// How long the writer's output calls take (the longest since log_reset_max).
struct LogStats {
    float printf_max_ms = 0;  // sceClibPrintf (debug console)
    float write_max_ms = 0;   // sceIoWrite (memory card)
    unsigned bytes = 0;
    unsigned dropped = 0;     // lines lost to a full queue
    // v0.62.6 the calling thread's cost of a log call (formatting and queueing)
    float call_max_ms = 0, call_avg_us = 0;
    unsigned calls = 0;
};
LogStats log_stats();
void log_reset_max();
int log_thread();  // v0.62.6 the writer thread's id (negative: none)
// v0.66.4 In the emulator Vita3K? The writer may run on cores 1 and 2 only; there it is told that it is on
// core 0 ([Obs]: sceKernelGetCpuId is not implemented). On a Vita: 1 or 2.
bool emulated();

}  // namespace plat

#define LOGI(...) ::plat::log_printf(__VA_ARGS__)
