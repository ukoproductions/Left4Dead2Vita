// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "file.h"

#include <malloc.h>
#include <psp2/io/fcntl.h>
#include <stdlib.h>

#include "heap_trace.h"

namespace plat {

void FileData::release() {
    if (!lent) free(data);
    data = nullptr;
    size = 0;
    lent = false;
}

bool read_file(const char* path, FileData* out, int* err_code) {
    *out = FileData();
    const SceUID fd = sceIoOpen(path, SCE_O_RDONLY, 0);
    if (fd < 0) {
        if (err_code) *err_code = fd;
        return false;
    }
    const SceOff size = sceIoLseek(fd, 0, SCE_SEEK_END);
    sceIoLseek(fd, 0, SCE_SEEK_SET);
    if (size < 0) {
        if (err_code) *err_code = static_cast<int>(size);
        sceIoClose(fd);
        return false;
    }
    heap_trace_tag(path);  // v0.54.5: the heap trace credits this buffer to the file
    uint8_t* buf = static_cast<uint8_t*>(memalign(16, static_cast<size_t>(size) + 1));
    heap_trace_tag(nullptr);
    if (!buf) {
        if (err_code) *err_code = -1;
        sceIoClose(fd);
        return false;
    }
    size_t got = 0;
    while (got < static_cast<size_t>(size)) {
        const int r = sceIoRead(fd, buf + got, static_cast<SceSize>(static_cast<size_t>(size) - got));
        if (r <= 0) {
            if (err_code) *err_code = r;
            free(buf);
            sceIoClose(fd);
            return false;
        }
        got += static_cast<size_t>(r);
    }
    sceIoClose(fd);
    buf[size] = 0;
    out->data = buf;
    out->size = static_cast<size_t>(size);
    return true;
}

bool FileWindow::open(const char* path) {
    close();
    const SceUID f = sceIoOpen(path, SCE_O_RDONLY, 0);
    if (f < 0) return false;
    fd = f;
    return true;
}

const uint8_t* FileWindow::get(uint64_t offset, size_t bytes) {
    if (fd < 0) return nullptr;
    if (buf && offset >= start && offset + bytes <= start + len) return buf + (offset - start);
    constexpr size_t kWindow = 1024 * 1024;
    const size_t want = bytes > kWindow ? bytes : kWindow;
    if (want > cap) {
        free(buf);
        buf = static_cast<uint8_t*>(memalign(16, want));
        cap = buf ? want : 0;
        len = 0;
        if (!buf) return nullptr;
    }
    const int r = sceIoPread(fd, buf, static_cast<SceSize>(want), static_cast<SceOff>(offset));
    if (r < 0 || static_cast<size_t>(r) < bytes) {
        len = 0;
        return nullptr;
    }
    start = offset;
    len = static_cast<size_t>(r);
    return buf;
}

void FileWindow::close() {
    if (fd >= 0) sceIoClose(fd);
    fd = -1;
    free(buf);
    buf = nullptr;
    cap = len = 0;
}

bool FileAt::open(const char* path) {
    close();
    const SceUID f = sceIoOpen(path, SCE_O_RDONLY, 0);
    if (f < 0) return false;
    const SceOff n = sceIoLseek(f, 0, SCE_SEEK_END);
    if (n < 0) {
        sceIoClose(f);
        return false;
    }
    fd = f;
    size = static_cast<size_t>(n);
    return true;
}

bool FileAt::read(uint32_t offset, void* out, size_t bytes) const {
    return fd >= 0 && sceIoPread(fd, out, static_cast<SceSize>(bytes), static_cast<SceOff>(offset)) == static_cast<int>(bytes);
}

void FileAt::close() {
    if (fd >= 0) sceIoClose(fd);
    fd = -1;
    size = 0;
}

bool read_range(const char* path, uint32_t offset, void* out, size_t size) {
    const SceUID fd = sceIoOpen(path, SCE_O_RDONLY, 0);
    if (fd < 0) return false;
    bool ok = sceIoLseek(fd, offset, SCE_SEEK_SET) == static_cast<SceOff>(offset);
    for (size_t got = 0; ok && got < size;) {
        const int r = sceIoRead(fd, static_cast<uint8_t*>(out) + got, static_cast<SceSize>(size - got));
        if (r <= 0) ok = false;
        else got += static_cast<size_t>(r);
    }
    sceIoClose(fd);
    return ok;
}

bool write_file(const char* path, const void* data, size_t size) {
    const SceUID fd = sceIoOpen(path, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
    if (fd < 0) return false;
    const bool ok = sceIoWrite(fd, data, static_cast<SceSize>(size)) == static_cast<int>(size);
    sceIoClose(fd);
    return ok;
}

}  // namespace plat
