// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// See menu_video.h.
#include "menu_video.h"

#include <malloc.h>
#include <psp2/avplayer.h>
#include <psp2/gxm.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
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

// v0.63.4 the decoder's memory: one physically contiguous memory block per request, its size
// rounded up to 1 MB and mapped for the GPU, as [vitaGL source] samples/video_playback does
// ("Required memory alignment for physically contiguous memblocks"). Before, the requests were
// served from inside vitaGL's own phycont pool: on the Vita the player then never gave a frame
// (the menu kept its still picture), and of the 19,185 KB it took only its five 765 KB output
// frames came back when it closed, so 15 MB of the game's GPU memory stayed lost for the whole
// session (0.62.8-0.63.3 logs). vitaGL now makes its phycont pool only when the first map loads
// (main.cpp), after the player has given everything back.
constexpr uint32_t kMB = 1024u * 1024u;
// [Obs] what the player asked for in those logs: 15,360 KB of decoder memory and five frames
// of 765 KB, 20 MB in 1 MB blocks. With less phycont free it is not started.
constexpr uint32_t kNeed = 20u * kMB;

struct Block {
    SceUID uid;
    void* base;
    uint32_t size;
    bool dead;  // given back by the player; freed by the main thread after the GPU is done
};
Block s_blocks[32];
SceKernelLwMutexWork s_lock;
bool s_lock_made = false;
uint32_t s_dead = 0;           // blocks given back, not yet freed (under s_lock)
uint32_t s_asked = 0;          // requests while open (log)

void lock() { sceKernelLockLwMutex(&s_lock, 1, nullptr); }
void unlock() { sceKernelUnlockLwMutex(&s_lock, 1); }

void* alloc_cpu(void*, uint32_t align, uint32_t size) { return memalign(align, size); }
void free_cpu(void*, void* p) { free(p); }

// May run on the player's own threads: no GL calls here.
void* alloc_gpu(void*, uint32_t align, uint32_t size) {
    const uint32_t sz = (size + kMB - 1) & ~(kMB - 1);
    const SceUID uid = sceKernelAllocMemBlock("l4d2_menu_video", SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_NC_RW, sz, nullptr);
    if (uid < 0) {
        LOGI("menu video: no contiguous memory for %u KB (0x%08X)", static_cast<unsigned>(size / 1024), static_cast<unsigned>(uid));
        return nullptr;
    }
    void* base = nullptr;
    sceKernelGetMemBlockBase(uid, &base);
    const uintptr_t a = reinterpret_cast<uintptr_t>(base);
    if (!base || (align > 1 && (align & (align - 1)) == 0 && (a & (align - 1)) != 0)) {
        LOGI("menu video: a %u KB block at %p is not %u-byte aligned", static_cast<unsigned>(sz / 1024), base, static_cast<unsigned>(align));
        sceKernelFreeMemBlock(uid);
        return nullptr;
    }
    sceGxmMapMemory(base, sz, SCE_GXM_MEMORY_ATTRIB_RW);
    lock();
    for (Block& b : s_blocks)
        if (!b.uid) {
            b = Block{uid, base, sz, false};
            const unsigned n = ++s_asked;
            unlock();
            LOGI("menu video: decoder memory %u: %u bytes (alignment %u) in a %u KB block", n, static_cast<unsigned>(size),
                 static_cast<unsigned>(align), static_cast<unsigned>(sz / 1024));
            return base;
        }
    unlock();
    sceGxmUnmapMemory(base);
    sceKernelFreeMemBlock(uid);
    LOGI("menu video: more than 32 decoder memory blocks asked for");
    return nullptr;
}

// May run on the player's own threads: marked, and freed by free_dead() on the main thread
// once the GPU is done with it ([vitaGL source] the sample's glFinish before the free).
void free_gpu(void*, void* p) {
    lock();
    for (Block& b : s_blocks)
        if (b.uid && b.base == p && !b.dead) {
            b.dead = true;
            ++s_dead;
            break;
        }
    unlock();
}

// Main thread. `all`: every block, also those the player did not give back (after it closed).
// Returns the blocks freed that the player had not given back.
unsigned free_dead(bool all, uint32_t* kept_kb) {
    lock();
    const bool any = s_dead > 0 || all;
    unlock();
    if (!any) return 0;
    glFinish();
    unsigned kept = 0;
    lock();
    for (Block& b : s_blocks) {
        if (!b.uid || (!b.dead && !all)) continue;
        if (!b.dead) {
            ++kept;
            if (kept_kb) *kept_kb += b.size / 1024;
        }
        sceGxmUnmapMemory(b.base);
        sceKernelFreeMemBlock(b.uid);
        b = Block{0, nullptr, 0, false};
    }
    s_dead = 0;
    unlock();
    return kept;
}

// v0.63.4 what the player reports, for the log (its event numbers as given).
int s_events = 0;
void on_event(void*, int32_t id, int32_t source, void* data) {
    if (s_events >= 24) return;
    ++s_events;
    // 0x20 is the warning event on the PS4's player of the same family, its data a 32-bit code.
    const uintptr_t a = reinterpret_cast<uintptr_t>(data);
    if (id == 0x20 && a >= 0x81000000u && a < 0xE0000000u && (a & 3) == 0)
        LOGI("menu video: player event 0x%X (source %d, code 0x%08X)", static_cast<unsigned>(id), static_cast<int>(source),
             static_cast<unsigned>(*static_cast<const uint32_t*>(data)));
    else
        LOGI("menu video: player event 0x%X (source %d, data %p)", static_cast<unsigned>(id), static_cast<int>(source), data);
}

bool s_open = false, s_module = false, s_first = false, s_refused = false;
SceAvPlayerHandle s_player = 0;
GLuint s_tex[kFrames] = {};
SceGxmTexture* s_gxm[kFrames] = {};
int s_index = 0;
uint64_t s_open_us = 0;
uint32_t s_shown = 0;
bool s_active = false, s_late_logged = false;
int s_active_logs = 0;

uint64_t now_us() { return sceKernelGetProcessTimeWide(); }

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
    {  // v0.63.4 the decoder needs its own contiguous memory (see alloc_gpu)
        SceKernelFreeMemorySizeInfo fm;
        fm.size = sizeof fm;
        if (sceKernelGetFreeMemorySize(&fm) >= 0 && fm.size_phycont < kNeed) {
            if (!s_refused)
                LOGI("menu video: %u KB of contiguous memory free outside vitaGL, the decoder needs %u KB: the menu keeps its "
                     "still picture (vitaGL has had it since the first map)",
                     static_cast<unsigned>(fm.size_phycont / 1024), static_cast<unsigned>(kNeed / 1024));
            s_refused = true;
            return false;
        }
    }
    if (!s_lock_made) {
        sceKernelCreateLwMutex(&s_lock, "menu_video", 0, 0, nullptr);
        s_lock_made = true;
    }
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
    init.eventReplacement.eventCallback = on_event;  // v0.63.4 logged
    s_events = 0;
    s_asked = 0;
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
    s_open_us = now_us();
    s_shown = 0;
    s_active = s_late_logged = false;
    s_active_logs = 0;
    LOGI("menu video: playing %s", path);
    return true;
}

unsigned menu_video_frame() {
    if (!s_open) return 0;
    free_dead(false, nullptr);  // v0.63.4 blocks the player gave back
    const bool active = sceAvPlayerIsActive(s_player);
    const double secs = (now_us() - s_open_us) / 1e6;
    if (active != s_active && s_active_logs < 8) {  // v0.63.4
        ++s_active_logs;
        LOGI("menu video: player %s %.2f s after it opened", active ? "active" : "no longer active", secs);
    }
    s_active = active;
    if (!s_first && !s_late_logged && secs > 5.0) {
        s_late_logged = true;
        lock();
        unsigned n = 0, kb = 0;
        for (const Block& b : s_blocks)
            if (b.uid && !b.dead) {
                ++n;
                kb += b.size / 1024;
            }
        unlock();
        LOGI("menu video: no frame 5 s after it opened (player %s; %u decoder memory blocks, %u KB)", active ? "active" : "not active", n, kb);
    }
    if (active) {
        SceAvPlayerFrameInfo f;
        if (sceAvPlayerGetVideoData(s_player, &f)) {
            if (!s_shown++)
                LOGI("menu video: first frame %ux%u, %.2f s after it opened", static_cast<unsigned>(f.details.video.width),
                     static_cast<unsigned>(f.details.video.height), secs);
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
    sceAvPlayerClose(s_player);  // gives its memory back (free_gpu)
    s_player = 0;
    // v0.63.4 freed after the GPU is done, with any block the player did not give back (it is
    // closed: nothing uses them now).
    uint32_t kept_kb = 0;
    const unsigned kept = free_dead(true, &kept_kb);
    // The textures stay (not drawn again until a new first frame).
    s_open = false;
    s_first = false;
    LOGI("menu video: stopped after %u frames; %u decoder memory requests%s", static_cast<unsigned>(s_shown), static_cast<unsigned>(s_asked),
         kept ? "" : ", all given back");
    if (kept) LOGI("menu video: the player kept %u blocks (%u KB) after it closed; freed now", kept, static_cast<unsigned>(kept_kb));
}

void menu_video_shutdown() {
    menu_video_close();
    if (s_module) {  // v0.63.4 also whatever the player module holds itself
        sceSysmoduleUnloadModule(SCE_SYSMODULE_AVPLAYER);
        s_module = false;
    }
}

}  // namespace plat
