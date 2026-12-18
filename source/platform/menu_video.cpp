// See menu_video.h.
#include "menu_video.h"

#include <malloc.h>
#include <psp2/avplayer.h>
#include <psp2/io/stat.h>
#include <psp2/sysmodule.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <vitaGL.h>

#include "log.h"

namespace plat {

namespace {

// [vitaGL source] samples/video_playback: "at least 4 with triple buffering"; it uses 5.
constexpr int kFrames = 5;

// The decoder's frame memory must be physically contiguous and GPU mapped: vitaGL holds all of
// it as its own pool, so frames come from that pool (vglAlloc), over-allocated to align.
struct Block {
    void* raw;
    void* aligned;
};
Block s_blocks[32];

void* alloc_cpu(void*, uint32_t align, uint32_t size) { return memalign(align, size); }
void free_cpu(void*, void* p) { free(p); }

void* alloc_gpu(void*, uint32_t align, uint32_t size) {
    if (align < 256) align = 256;
    for (Block& b : s_blocks) {
        if (b.raw) continue;
        void* raw = vglAlloc(size + align, VGL_MEM_PHYCONT);
        if (!raw) {
            LOGI("menu video: no contiguous memory for a frame (%u KB)", static_cast<unsigned>(size / 1024));
            return nullptr;
        }
        b.raw = raw;
        b.aligned = reinterpret_cast<void*>((reinterpret_cast<uintptr_t>(raw) + align - 1) & ~static_cast<uintptr_t>(align - 1));
        return b.aligned;
    }
    return nullptr;
}

void free_gpu(void*, void* p) {
    for (Block& b : s_blocks)
        if (b.aligned == p && b.raw) {
            glFinish();  // [vitaGL source] the GPU must be done with it first
            vglFree(b.raw);
            b = Block{nullptr, nullptr};
            return;
        }
}

bool s_open = false, s_module = false, s_first = false;
SceAvPlayerHandle s_player = 0;
GLuint s_tex[kFrames] = {};
SceGxmTexture* s_gxm[kFrames] = {};
int s_index = 0;

}  // namespace

int menu_background_number() {
    static int n = 0;
    if (!n) n = static_cast<int>(time(nullptr) % 5) + 1;  // [Bin] Plat_GetClockStart() % 5 + 1
    return n;
}

bool menu_video_open(const char* path) {
    if (s_open) return true;
    SceIoStat st;
    if (sceIoGetstat(path, &st) < 0) return false;  // not converted: the still picture stays
    if (!s_module) {
        if (sceSysmoduleLoadModule(SCE_SYSMODULE_AVPLAYER) < 0) {
            LOGI("menu video: the player module did not load");
            return false;
        }
        s_module = true;
    }
    SceAvPlayerInitData init;
    memset(&init, 0, sizeof init);
    init.memoryReplacement.allocate = alloc_cpu;
    init.memoryReplacement.deallocate = free_cpu;
    init.memoryReplacement.allocateTexture = alloc_gpu;
    init.memoryReplacement.deallocateTexture = free_gpu;
    init.basePriority = 0xA0;  // [vitaGL source]
    init.numOutputVideoFrameBuffers = kFrames;
    init.autoStart = 1;
    s_player = sceAvPlayerInit(&init);
    // v0.61.0 the handle is an address in user memory (0x81000000 and up, so negative as an
    // int: a device log showed 0x82CDF1E0); only 0 or an SCE error code (0x80xxxxxx) is a
    // failure. Before, every handle above 0x80000000 was taken for an error and the menu kept
    // its still picture.
    const uint32_t h = static_cast<uint32_t>(s_player);
    if (h == 0 || (h >> 24) == 0x80u) {
        LOGI("menu video: the player did not start (0x%08X)", static_cast<unsigned>(s_player));
        return false;
    }
    // Textures whose data the decoder's frames replace ([vitaGL source]: made 8 x 8, their own
    // data freed). Made once and kept: deleting one would have vitaGL free the decoder's memory.
    if (!s_tex[0]) glGenTextures(kFrames, s_tex);
    for (int i = 0; i < kFrames && !s_gxm[i]; ++i) {
        glBindTexture(GL_TEXTURE_2D, s_tex[i]);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 8, 8, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        s_gxm[i] = vglGetGxmTexture(GL_TEXTURE_2D);
        vglFree(vglGetTexDataPointer(GL_TEXTURE_2D));
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    if (sceAvPlayerAddSource(s_player, path) < 0) {
        LOGI("menu video: %s did not open", path);
        s_open = true;
        menu_video_close();
        return false;
    }
    sceAvPlayerSetLooping(s_player, 1);
    s_open = true;
    s_first = false;
    LOGI("menu video: playing %s", path);
    return true;
}

unsigned menu_video_frame() {
    if (!s_open) return 0;
    if (sceAvPlayerIsActive(s_player)) {
        SceAvPlayerFrameInfo f;
        if (sceAvPlayerGetVideoData(s_player, &f)) {
            s_index = (s_index + 1) % kFrames;
            // [vitaGL source] the decoder's frame as a two-plane YUV texture, converted by the GPU.
            sceGxmTextureInitLinear(s_gxm[s_index], f.pData, SCE_GXM_TEXTURE_FORMAT_YVU420P2_CSC1, f.details.video.width,
                                    f.details.video.height, 0);
            sceGxmTextureSetMinFilter(s_gxm[s_index], SCE_GXM_TEXTURE_FILTER_LINEAR);
            sceGxmTextureSetMagFilter(s_gxm[s_index], SCE_GXM_TEXTURE_FILTER_LINEAR);
            s_first = true;
        }
    }
    return s_first ? s_tex[s_index] : 0;
}

bool menu_video_is_open() { return s_open; }

void menu_video_close() {
    if (!s_open) return;
    sceAvPlayerStop(s_player);
    sceAvPlayerClose(s_player);  // frees its frames (free_gpu)
    s_player = 0;
    // The textures stay (not drawn again until a new first frame).
    s_open = false;
    s_first = false;
    LOGI("menu video: stopped");
}

}  // namespace plat
