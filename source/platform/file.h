// Whole-file reads into 16-byte-aligned memory (the .vmap/.vtex readers need >= 4).
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace plat {

struct FileData {
    uint8_t* data = nullptr;
    size_t size = 0;
    void release();  // frees data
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

// Returns false (and an SCE error code in *err_code, if given) on failure.
bool read_file(const char* path, FileData* out, int* err_code = nullptr);


}  // namespace plat
