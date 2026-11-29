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

// Returns false (and an SCE error code in *err_code, if given) on failure.
bool read_file(const char* path, FileData* out, int* err_code = nullptr);

}  // namespace plat
