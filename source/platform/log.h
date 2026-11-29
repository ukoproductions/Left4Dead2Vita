// Line-based logging to ux0:data/l4d2vita/log.txt and the debug console (sceClibPrintf,
// visible in Vita3K's log). Every line is written immediately (no buffering) so the log
// survives a crash.
#pragma once

#include <stdarg.h>

namespace plat {

// Creates the data directory if needed and truncates the log file. Safe to call once.
void log_init(const char* path);
void log_printf(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void log_shutdown();

}  // namespace plat

#define LOGI(...) ::plat::log_printf(__VA_ARGS__)
