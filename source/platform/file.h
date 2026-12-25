// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Whole-file reads into 16-byte-aligned memory (the .vmap/.vtex readers need >= 4).
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace plat {

struct FileData {
    uint8_t* data = nullptr;
    size_t size = 0;
    bool lent = false;  // v0.66.6 data is somebody else's: release() only forgets it
    void release();     // frees data
};

// v0.49: reads from an open file through one reusable window, for streaming big sections
// straight to the GPU without holding them in memory. get() returns a pointer valid until
// the next get(); null on a read error.
struct FileWindow {
    int fd = -1;
    uint8_t* buf = nullptr;
    size_t cap = 0, len = 0;
    uint64_t start = 0;
    bool open(const char* path);
    const uint8_t* get(uint64_t offset, size_t bytes);
    void close();  // also frees the window
};

// v0.66.0: short reads from anywhere in an open file, straight into the caller's memory.
struct FileAt {
    int fd = -1;
    size_t size = 0;
    bool open(const char* path);
    bool read(uint32_t offset, void* out, size_t bytes) const;  // all of them, or false
    void close();
};

// Returns false (and an SCE error code in *err_code, if given) on failure.
bool read_file(const char* path, FileData* out, int* err_code = nullptr);
// v0.63.0: `size` bytes from `offset` on; false unless all of them were read.
bool read_range(const char* path, uint32_t offset, void* out, size_t size);
// v0.63.0: writes a small file whole.
bool write_file(const char* path, const void* data, size_t size);


}  // namespace plat
