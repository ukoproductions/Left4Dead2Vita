#include "file.h"

#include <malloc.h>
#include <psp2/io/fcntl.h>
#include <stdlib.h>

namespace plat {

void FileData::release() {
    free(data);
    data = nullptr;
    size = 0;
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
    uint8_t* buf = static_cast<uint8_t*>(memalign(16, static_cast<size_t>(size) + 1));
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

}  // namespace plat
