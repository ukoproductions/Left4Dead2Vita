#include "log.h"

#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/processmgr.h>
#include <stdio.h>
#include <string.h>

namespace plat {

namespace {
SceUID g_fd = -1;
SceUInt64 g_t0 = 0;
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
    sceClibPrintf("%s", line);
    if (g_fd >= 0) sceIoWrite(g_fd, line, n);
}

void log_shutdown() {
    if (g_fd >= 0) sceIoClose(g_fd);
    g_fd = -1;
}

}  // namespace plat
