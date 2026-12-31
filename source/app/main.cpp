// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// L4D2 Vita environment viewer: textured world, displacements, collision and walking (task 10).
//
// Loads converted maps from ux0:data/l4d2vita/maps/*.vmap (validated with the shared reader),
// uploads them to static GPU buffers, loads their .vtex textures (DXT blocks straight to the
// GPU) and draws them with chunk frustum culling.
//
// Controls: the game's Xbox 360 layout (controls.h; README.md has the table).
// For testing (only in a test build, kTestDisplay): SELECT (tap) goes through the test display: off, compact, full. While it
//   is on, SELECT with: TRIANGLE walk or fly (flying: R / L up and down, SQUARE 3x speed), CIRCLE the round again, SQUARE 4
//   infected ahead, CROSS no infected, D-pad LEFT director or the basic spawner, L player clips, R where the GPU time goes
//   (task 14d, gpu_breakdown), START leaves the game, D-pad UP vsync, RIGHT shading and fog, DOWN PVS culling, the screen's
//   lower left corner a before/after capture.
// The CPU/bus/GPU clocks are read (not set): the user raises them with their own tool, and the
// log and overlay show the speeds in use.
#include <array>
#include <deque>
#include <functional>
#include <psp2/display.h>
#include <psp2/ctrl.h>
#include <psp2/power.h>
#include <psp2/io/dirent.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/rng.h>
#include <math.h>

#include <algorithm>
#include <map>
#include <stdio.h>
#include <stdlib.h>
#include <malloc.h>
#include <string.h>
#include <vitaGL.h>
#include <psp2/kernel/sysmem.h>

#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>

#include "bench.h"
#include "closets.h"
#include "controls.h"
#include "play_script.h"
#include "game_music.h"
#include "infected_crowd.h"
#include "ledge_map.h"
#include "laser_sight.h"
#include "../game/splatter.h"
#include "../game/mounted_gun.h"
#include "../game/footsteps.h"
#include "../game/noise.h"
#include "../game/infected_voice.h"  // v0.66.0
#include "prop_anims.h"
#include "map_bodies.h"
#include "physics_feed.h"
#include "rope_feed.h"
#include "pickups.h"
#include "play_infected.h"
#include "survivor_bots.h"
#ifdef L4D2VITA_ONLINE_TEST
#include "sweep_check.h"
#endif
#include "../game/items.h"
#include "../game/screen_fade.h"
#include "../game/vscript.h"
#include "../game/hit_marks.h"
#include "../game/inferno.h"
#include "../game/inferno_ground.h"
#include "viewmodel.h"
#include "voice_chat.h"
#include "health_panel.h"
#include "game_feed.h"
#include "menu.h"
#include "menu_draw.h"
#include "multiplayer.h"
#include "net_game.h"
#include "spawning.h"
#include "../net/socket_vita.h"
#include "../platform/aside.h"
#include "../platform/menu_video.h"  // v0.59.0
#include "../game/weapon.h"
#include "../game/zoom.h"
#include "../game/particles.h"
#include "../game/sound.h"
#include "../game/soundscape.h"
#include "../platform/audio.h"
#include "../render/particle_renderer.h"
#include "../render/draw_test.h"
#include "../render/lamp_light.h"
#include "../render/pixel_vis.h"
#include "lamp_glows.h"
#include "team_glow.h"
#include "../render/fill_test.h"
#include "../render/decals.h"
#include "../render/team_marks.h"
#include "../render/fog_math.h"
#include "../platform/file.h"
#include "../platform/input.h"
#include "../platform/mutex.h"
#include "../platform/log.h"
#include "../platform/timer.h"
#include "../platform/user.h"
#include "../platform/message.h"  // v0.67.0
#include "../platform/text_input.h"  // v0.59.0
#include "../game/collision.h"
#include "../game/penetration.h"  // v0.62.9
#include "../game/campaign_stats.h"  // v0.60.0
#include "../game/carry.h"  // v1.0.6
#include "../game/time_scale.h"      // v0.60.0
#include "round_play.h"
#include "score_table.h"
#include "scavenge_hud.h"
#include "end_screens.h"                // v0.60.0
#include "../game/director.h"
#include "../game/talker.h"
#include "../game/map_notes.h"
#include "../game/mutation.h"
#include "../game/pill_change.h"
#include "../game/entities.h"
#include "../game/convars.h"
#include "../game/game_modes.h"
#include "../game/instructor.h"
#include "hint_draw.h"
#include "hint_feed.h"
#include "talk_feed.h"
#include "../game/movement.h"
#include "../game/outside_view.h"
#include "../game/spectator.h"
#include "../game/player.h"
#include "../render/camera.h"
#include "../render/debug_draw.h"
#include "../render/hud_draw.h"
#include "../render/mat4.h"
#include "../render/sky_renderer.h"
#include "../render/texture_cache.h"
#include "../render/post_effect.h"
#include "../render/shader_cache.h"
#include "../render/world_renderer.h"
#include "../render/water_renderer.h"
#include "vmap_reader.h"
#include "vnav_reader.h"
#include "vmap_compact.h"
#include "../render/model_light.h"
#include "../platform/heap_trace.h"
#include "../render/flashlight.h"
#include "../render/mem_guard.h"
#include "../render/exposure_meter.h"
#include "../render/tone.h"
#include "../game/flashlight_aim.h"
#include "../game/blood_pool.h"
#include "../game/cinematic_light.h"
#include "../game/screen_effect.h"
#include "../game/blast.h"
#include "../game/screen_shake.h"
#include "../game/navmesh.h"

// Note: no _newlib_heap_size_user override. Reserving a 128 MB newlib heap made vglInit()
// fail in Vita3K (vitaGL builds its RAM pool from the remaining user memory). Textures live
// in vitaGL's GPU pools; the newlib heap only holds one .vtex file at a time while loading.

// v0.49 (phase 10): CPU use per thread and per core since the last call, from the kernel's
// per-thread run time (SceKernelThreadInfo::runClocks, microseconds) and each thread's affinity
// and last CPU. Per-core figures count only this game's pinned threads (main on core 0, the
// posing workers on their cores), not other processes. Plus the job system's queue depth,
// per-worker items and busy time, and the main thread's wait for the workers.
struct ThreadClocks {
    static constexpr int kMax = 8;
    SceUID id[kMax] = {};
    uint64_t last[kMax] = {};
    uint64_t wall = 0;
};

void thread_report(ThreadClocks& tc, SceUID main_tid, plat::Jobs& jobs, const plat::Audio& audio) {
    const SceUID ids[ThreadClocks::kMax] = {main_tid, jobs.worker_thread(1), jobs.worker_thread(2), jobs.worker_thread(3),
                                            audio.out_thread(), audio.load_thread(), plat::log_thread(), -1};
    const char* names[ThreadClocks::kMax] = {"main", "jobs1", "jobs2", "jobs3", "audio_out", "audio_load", "log", ""};
    const uint64_t now = sceKernelGetProcessTimeWide();
    const uint64_t dt = tc.wall ? now - tc.wall : 0;
    tc.wall = now;
    char line[512];
    int o = 0;
    float core[4] = {};
    for (int i = 0; i < ThreadClocks::kMax; ++i) {
        if (ids[i] < 0 || (i > 0 && ids[i] == 0)) continue;
        SceKernelThreadInfo ti;
        memset(&ti, 0, sizeof ti);
        ti.size = sizeof ti;
        if (sceKernelGetThreadInfo(ids[i], &ti) < 0) continue;
        const uint64_t run = ti.runClocks;
        const uint64_t d = tc.id[i] == ids[i] && dt ? run - tc.last[i] : 0;
        tc.id[i] = ids[i];
        tc.last[i] = run;
        const float pct = dt ? 100.f * static_cast<float>(d) / static_cast<float>(dt) : 0.f;
        const int mask = ti.currentCpuAffinityMask;
        for (int c = 0; c < 4; ++c)
            if (mask == (0x10000 << c)) core[c] += pct;
        if (o < static_cast<int>(sizeof line) - 64)
            o += snprintf(line + o, sizeof line - static_cast<size_t>(o), " %s %.0f%% (mask 0x%x, cpu %d, prio %d)", names[i], pct,
                          static_cast<unsigned>(mask), static_cast<int>(ti.lastExecutedCpuId), static_cast<int>(ti.currentPriority));
    }
    if (!dt) return;  // first call: baseline only
    LOGI("threads over %.1f s:%s", dt / 1e6, line);
    const plat::Jobs::Stats js = jobs.take_stats();
    LOGI("cores (pinned game threads): cpu0 %.0f%%, cpu1 %.0f%%, cpu2 %.0f%%, cpu3 %.0f%% | jobs: %u calls, %u items (largest %u), "
         "per worker items %u/%u/%u/%u busy %.0f/%.0f/%.0f/%.0f ms, main waited %.1f ms (worst %.2f ms), %d active",
         core[0], core[1], core[2], core[3], js.calls, js.items, js.max_items, js.worker_items[0], js.worker_items[1], js.worker_items[2],
         js.worker_items[3], js.worker_busy_us[0] / 1000.0, js.worker_busy_us[1] / 1000.0, js.worker_busy_us[2] / 1000.0,
         js.worker_busy_us[3] / 1000.0, js.wait_us / 1000.0, js.max_wait_us / 1000.0, jobs.active());
}

// v0.49 VRAM audit (phases 7-9): every vitaGL pool's free and total space, and the largest
// block still allocatable in VRAM and RAM (vitaGL reports only the total free; the largest
// block is found by trying allocations, halving the step, to 64 KB). Called at load points
// only: it allocates and frees.
uint32_t largest_block_kb(vglMemType type) {
    const uint32_t free_b = static_cast<uint32_t>(vglMemFree(type));
    uint32_t lo = 0, hi = free_b;
    while (hi - lo > 64 * 1024) {
        const uint32_t mid = lo + (hi - lo) / 2;
        void* p = vglAlloc(mid, type);
        if (p) {
            vglFree(p);
            lo = mid;
        } else {
            hi = mid;
        }
    }
    return lo / 1024;
}

// v0.63.4 vitaGL's phycont pool, made when the first map loads (vitaGL starts without one so the
// menu video can have that memory). The block is tried first, 1 MB smaller each time, because
// vitaGL does not check that its own allocation worked (vgl_mem_provide_phycont).
void give_vitagl_phycont() {
    if (vglMemTotal(VGL_MEM_PHYCONT)) return;
    SceKernelFreeMemorySizeInfo fm;
    fm.size = sizeof fm;
    if (sceKernelGetFreeMemorySize(&fm) < 0) return;
    constexpr size_t kMB = 1024u * 1024u;
    for (size_t sz = fm.size_phycont & ~(kMB - 1); sz >= kMB; sz -= kMB) {
        const SceUID probe = sceKernelAllocMemBlock("phycont_probe", SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_NC_RW, sz, nullptr);
        if (probe < 0) continue;
        sceKernelFreeMemBlock(probe);
        vglPhycontMemLazyInit(sz);
        LOGI("vitagl: phycont pool of %u KB made for the game (%u KB free outside vitaGL)", static_cast<unsigned>(vglMemTotal(VGL_MEM_PHYCONT) / 1024),
             static_cast<unsigned>(fm.size_phycont / 1024));
        return;
    }
    LOGI("vitagl: no phycont pool (%u KB free outside vitaGL)", static_cast<unsigned>(fm.size_phycont / 1024));
}

void memory_report(const char* when) {
    LOGI("memory %s: VRAM %u of %u KB free (largest block %u KB), RAM %u of %u KB (largest %u KB), phycont %u of %u KB, "
         "cdlg %u of %u KB, heap in use %u KB",
         when, static_cast<unsigned>(vglMemFree(VGL_MEM_VRAM) / 1024), static_cast<unsigned>(vglMemTotal(VGL_MEM_VRAM) / 1024),
         largest_block_kb(VGL_MEM_VRAM), static_cast<unsigned>(vglMemFree(VGL_MEM_RAM) / 1024),
         static_cast<unsigned>(vglMemTotal(VGL_MEM_RAM) / 1024), largest_block_kb(VGL_MEM_RAM),
         static_cast<unsigned>(vglMemFree(VGL_MEM_PHYCONT) / 1024), static_cast<unsigned>(vglMemTotal(VGL_MEM_PHYCONT) / 1024),
         static_cast<unsigned>(vglMemFree(VGL_MEM_BUDGET) / 1024), static_cast<unsigned>(vglMemTotal(VGL_MEM_BUDGET) / 1024),
         static_cast<unsigned>(mallinfo().uordblks / 1024));
}

// v0.54 (optimisation baseline): vitaGL's own buffers, read from the globals its release build
// exports (no change to vitaGL). What each is, how big, and which pool it landed in; and the
// circular pool's use per frame. [vitaGL source: vgl.c, gxm.c, ffp.c]
extern "C" {
extern uint8_t* circular_data_pool[];
extern uint8_t* circular_data_pool_ptr[];
extern uint8_t* circular_data_pool_limit[];
extern int vgl_circular_idx;
extern uint32_t circular_data_pool_size;
extern uint8_t gxm_display_buffer_count;
extern uint32_t gxm_param_buf_size;
extern void* gxm_color_surfaces_addr[];
extern SceGxmDepthStencilSurface gxm_depth_stencil_surface;
extern void* vdm_ring_buffer_addr[];
extern void* vertex_ring_buffer_addr[];
extern void* fragment_ring_buffer_addr[];
extern int legacy_pool_size;
vglMemType vgl_mem_get_type_by_addr(void* addr);
}

const char* vgl_pool_name(void* p) {
    if (!p) return "none";
    switch (vgl_mem_get_type_by_addr(p)) {
        case VGL_MEM_VRAM: return "VRAM";
        case VGL_MEM_RAM: return "RAM";
        case VGL_MEM_PHYCONT: return "phycont";
        case VGL_MEM_BUDGET: return "cdlg";
        case VGL_MEM_EXTERNAL: return "heap";
        default: return "?";
    }
}

void vitagl_layout_report() {
    const uint32_t color = (960u * 544u * 4u + (1u << 20) - 1u) & ~((1u << 20) - 1u);  // vitaGL aligns each to 1 MB
    const uint32_t depth = 960u * 544u * 4u, stencil = 960u * 544u;
    LOGI("vitagl layout: %u display colour surfaces, %u KB each (%u KB of pixels, rounded to 1 MB) in %s/%s/%s; depth %u KB in %s, "
         "stencil %u KB in %s",
         gxm_display_buffer_count, color / 1024, 960u * 544u * 4u / 1024, vgl_pool_name(gxm_color_surfaces_addr[0]),
         vgl_pool_name(gxm_color_surfaces_addr[1]), vgl_pool_name(gxm_display_buffer_count > 2 ? gxm_color_surfaces_addr[2] : nullptr),
         depth / 1024, vgl_pool_name(gxm_depth_stencil_surface.depthData), stencil / 1024,
         vgl_pool_name(gxm_depth_stencil_surface.stencilData));
    LOGI("vitagl layout: circular pool %u KB (%u KB per display buffer) in %s/%s/%s; immediate-mode pool %d KB reserved from it at "
         "each scene start; GXM parameter buffer %u KB (allocated by GXM); rings: VDM %u KB in %s, vertex %u KB in %s, fragment %u KB in %s, "
         "fragment USSE %u KB; shader patcher 3 x 1024 KB",
         circular_data_pool_size / 1024, circular_data_pool_size / gxm_display_buffer_count / 1024, vgl_pool_name(circular_data_pool[0]),
         vgl_pool_name(circular_data_pool[1]), vgl_pool_name(gxm_display_buffer_count > 2 ? circular_data_pool[2] : nullptr),
         legacy_pool_size / 1024, gxm_param_buf_size / 1024, SCE_GXM_DEFAULT_VDM_RING_BUFFER_SIZE / 1024,
         vgl_pool_name(vdm_ring_buffer_addr[0]), SCE_GXM_DEFAULT_VERTEX_RING_BUFFER_SIZE / 1024, vgl_pool_name(vertex_ring_buffer_addr[0]),
         SCE_GXM_DEFAULT_FRAGMENT_RING_BUFFER_SIZE / 1024, vgl_pool_name(fragment_ring_buffer_addr[0]),
         SCE_GXM_DEFAULT_FRAGMENT_USSE_RING_BUFFER_SIZE / 1024);
}

// The circular pool's use by the frame being finished (call just before vglSwapBuffers). A frame
// that outgrows its share gets separate allocations from vitaGL, freed a few frames later.
struct CircularPoolUse {
    uint32_t window_peak = 0, peak = 0, over_frames = 0, window_over = 0, frames = 0;
    void sample() {
        const int i = vgl_circular_idx;
        const uint32_t used = static_cast<uint32_t>(circular_data_pool_ptr[i] - circular_data_pool[i]);
        const bool over = circular_data_pool_ptr[i] > circular_data_pool_limit[i];
        if (used > window_peak) window_peak = used;
        if (used > peak) peak = used;
        if (over) {
            ++over_frames;
            ++window_over;
        }
        ++frames;
    }
};

// v0.49: where a frame's CPU time went, by section (each lap is the time since the previous
// one), so a hitch line can name the part that took it.
struct FrameLaps {
    static constexpr int kMax = 72;  // v0.63.3 (was 32): the hint system's parts; v1.0.6 (was 48): the last ones fell out
    const char* name[kMax] = {};
    float ms[kMax] = {};
    int n = 0;
    uint64_t last = 0;
#ifdef L4D2VITA_TEST_DISPLAY  // v1.0.6 what this thread asked of the collision world in each section
    const coll::World* world = nullptr;
    uint32_t swept[kMax][4] = {}, before[4] = {};
    void count(int at) {
        for (int k = 0; world && k < 4; ++k) {
            const uint32_t c = world->swept(0, k);
            if (at >= 0) swept[at][k] = c - before[k];
            before[k] = c;
        }
    }
#else
    void count(int) {}
#endif
    void start() {
        n = 0;
        last = plat::now_us();
        count(-1);
    }
    void lap(const char* what) {
        const uint64_t now = plat::now_us();
        if (n < kMax) {
            name[n] = what;
            ms[n] = (now - last) / 1000.f;
            count(n);
            ++n;
        }
        last = now;
    }
    void format(char* out, size_t cap) const {  // the sections over 1 ms, in frame order
        size_t at = 0;
        out[0] = 0;
        for (int i = 0; i < n && at + 32 < cap; ++i)
            if (ms[i] >= 1.f) at += static_cast<size_t>(snprintf(out + at, cap - at, " %s %.1f", name[i], ms[i]));
    }
};

// v0.63.3: the frame's laps, for code that times its own parts (the hint system).
FrameLaps* g_laps = nullptr;
void frame_lap(const char* what) {
    if (g_laps) g_laps->lap(what);
}

// v0.54: each section's CPU time over a report window, from every frame (the hitch line only
// covers frames over 100 ms): the average and the worst frame, in frame order.
struct LapWindow {
    static constexpr int kMax = 64;
    const char* name[kMax] = {};
    double sum[kMax] = {};
    float max[kMax] = {};
#ifdef L4D2VITA_TEST_DISPLAY
    uint32_t swept[kMax][4] = {};
#endif
    int n = 0;
    uint32_t frames = 0;
    void add(const FrameLaps& f) {
        for (int i = 0; i < f.n; ++i) {
            int k = 0;
            while (k < n && name[k] != f.name[i] && strcmp(name[k], f.name[i]) != 0) ++k;
            if (k == n) {
                if (n == kMax) continue;
                name[n] = f.name[i];
                sum[n] = 0;
                max[n] = 0;
#ifdef L4D2VITA_TEST_DISPLAY
                memset(swept[n], 0, sizeof swept[n]);
#endif
                ++n;
            }
            sum[k] += f.ms[i];
#ifdef L4D2VITA_TEST_DISPLAY
            for (int q = 0; q < 4; ++q) swept[k][q] += f.swept[i][q];
#endif
            if (f.ms[i] > max[k]) max[k] = f.ms[i];
        }
        ++frames;
    }
    // From section *from on, as many as fit; *from moves past them (v0.63.3: a log line holds
    // 512 characters, so the list goes out over several lines).
    // With no frames there is nothing to show: *from goes to the end, so a caller's loop ends.
    void format(char* out, size_t cap, int* from) const {
        size_t at = 0;
        out[0] = 0;
        if (!frames) {
            *from = n;
            return;
        }
        for (; *from < n; ++*from) {
            char one[96];
            const int w = snprintf(one, sizeof one, " %s %.2f/%.1f", name[*from], sum[*from] / frames, max[*from]);
            const size_t len = w < 0 ? 0 : static_cast<size_t>(w) < sizeof one ? static_cast<size_t>(w) : sizeof one - 1;
            if (at + len >= cap) {
                if (at == 0) {  // one that cannot fit even alone: cut, so the list still moves on
                    memcpy(out, one, cap - 1);
                    out[cap - 1] = 0;
                    ++*from;
                }
                return;
            }
            memcpy(out + at, one, len + 1);
            at += len;
        }
    }
    void reset() {
        for (int i = 0; i < n; ++i) sum[i] = max[i] = 0;
        frames = 0;
    }
};

// vitaGL's own (gxm.c, not in vitaGL.h): frees everything on its purge lists now.
extern "C" void drain_garbage_collector(void);

namespace {

constexpr int kScreenW = 960, kScreenH = 544;
// v0.65.0 a test build can keep its data apart (-DL4D2VITA_DATA=...).
namespace btn = demo::btn;  // v1.0.0 the 360's buttons (controls.h)
// v1.0.0 the test display and its keys are in test builds only (cmake -DL4D2VITA_TEST_DISPLAY=ON).
#ifdef L4D2VITA_TEST_DISPLAY
constexpr bool kTestDisplay = true;
#else
constexpr bool kTestDisplay = false;
#endif
#ifndef L4D2VITA_DATA
#define L4D2VITA_DATA "ux0:data/l4d2vita"
#endif
constexpr const char* kDataDir = L4D2VITA_DATA;
constexpr const char* kSettings = L4D2VITA_DATA "/settings.txt";  // v0.67.0 what the player chose: "fps 30" or "fps 60"
constexpr const char* kHintCounts = L4D2VITA_DATA "/game_instructor_counts.txt";  // v0.63.0 [SDK] save/game_instructor_counts.txt
// v0.56.0: what the game mode's convars change in the engine, read from the convar store (the
// mode's "convar" block, and scripts' Convars.SetValue) each frame.
struct ModeRules {
    bool next_difficulty_damage = false;   // [Bin] z_use_next_difficulty_damage_factor 0
    float non_head_multiplier = 1.f;       // [Bin] z_non_head_damage_factor_multiplier 1
    bool head_wounds = false;              // [Bin] z_head_damage_causes_wounds 0
    bool witch_always_kills = false;       // [Bin] z_witch_always_kills 0
    bool far_glows_disabled = false;       // [Bin] sv_disable_glow_faritems 0
    bool survivor_glows_disabled = false;  // [Bin] sv_disable_glow_survivors 0
    bool rescue_disabled = false;          // v1.0.6 [Bin] sv_rescue_disabled 0
    bool witch_shotgun_bonus = true;       // v0.56.1 [Bin] off in realism, mutation8, mutation12 (set_mode)
    bool realism = false;                  // v1.0.6 [Bin] 0x102d9a60 the mode is based on it
    void read() {
        next_difficulty_damage = cvar::get_bool("z_use_next_difficulty_damage_factor", false);
        non_head_multiplier = cvar::get_float("z_non_head_damage_factor_multiplier", 1.f);
        head_wounds = cvar::get_bool("z_head_damage_causes_wounds", false);
        witch_always_kills = cvar::get_bool("z_witch_always_kills", false);
        far_glows_disabled = cvar::get_bool("sv_disable_glow_faritems", false);
        survivor_glows_disabled = cvar::get_bool("sv_disable_glow_survivors", false);
        rescue_disabled = cvar::get_bool("sv_rescue_disabled", false);
    }
};

// What a frame of more than 100 ms counts for: nobody is to jump through a wall after a long wait.
#ifdef L4D2VITA_ONLINE_TEST
constexpr float kSlowStep = 0.05f;  // (the emulator needs 190 ms for some views: a round would take an hour)
#else
constexpr float kSlowStep = 1.f / 60.f;
#endif
constexpr const char* kVersion = "1.1.0 (playing as the infected, rounds and scores of every mode)";
// The build both ends of a multiplayer game must share: "a.b.c" as a*10000 + b*100 + c. v1.0.2 The first version that this one
// plays together with. To be raised with every change of the game's rules or of what its Vitas tell each other; a new way
// to find each other is none (that has numbers of its own: net::kProtocolVersion, net/meet.h), nor is a word that older
// ones pass over (v1.0.3 net::GameMsg::Hurt: without it only the marks for hits are missing).
constexpr uint32_t kPlaysWith = 10100;  // v1.1.0 rounds, teams, the infected players are
constexpr int kMaxMaps = 128;  // all 62 shipped maps fit

struct MapList {
    char names[kMaxMaps][64];
    int count = 0;
};



void scan_maps(MapList& list) {
    list.count = 0;
    char dir[128];
    snprintf(dir, sizeof dir, "%s/maps", kDataDir);
    const SceUID d = sceIoDopen(dir);
    if (d < 0) {
        LOGI("no maps directory %s (0x%08X)", dir, static_cast<unsigned>(d));
        return;
    }
    SceIoDirent e;
    while (list.count < kMaxMaps && sceIoDread(d, &e) > 0) {
        const size_t n = strlen(e.d_name);
        if (n > 5 && n - 5 < sizeof list.names[0] && strcmp(e.d_name + n - 5, ".vmap") == 0) {
            memcpy(list.names[list.count], e.d_name, n - 5);
            list.names[list.count][n - 5] = 0;
            ++list.count;
        }
    }
    sceIoDclose(d);
    // Stable order (directory order is not guaranteed).
    for (int i = 0; i < list.count; ++i)
        for (int j = i + 1; j < list.count; ++j)
            if (strcmp(list.names[j], list.names[i]) < 0) {
                char t[64];
                memcpy(t, list.names[i], 64);
                memcpy(list.names[i], list.names[j], 64);
                memcpy(list.names[j], t, 64);
            }
    LOGI("found %d map(s)", list.count);
}

struct LoadedMap {
    char name[64] = {};
    plat::FileData file;
    vmapfmt::VmapView view;
    bool ok = false;
    char status[96] = "no map";
    rcam::Camera spawn;
    render::TextureLoadStats tex;
    // Task 14e: the region's navigation mesh (maps/<name>.vnav), if converted.
    plat::FileData nav_file;
    navm::NavMesh nav;
    // v0.50: the map's light for models (maps/<name>.vlgt), if converted.
    render::ModelLight light;
    render::LampLight lamps;  // v0.66.4 what its lamps that change light (maps/<name>.vlamp)
};

// v0.49: reads a .vmap without its GPU-only sections (vertices, indices, prop vertices, prop
// indices, prop colours: 29 of c1m2's 35 MB), which world.load() streams from the file
// straight into GPU buffers. Holding the whole file made the next chapter's map fail to fit
// in the heap (c1m2: OUT OF MEMORY). The kept sections move up to close the gaps; their
// header offsets are rewritten, the streamed ones get offset 0 and their file offsets go to
// gpu_off[]. Returns false with *code: an SCE error, -1 out of memory, -2 a short read.
// v0.66.6 [Ours] what a map keeps in memory is one piece of up to 16.4 MB, and between the maps the heap is full of
// small holes: after an hour's play there may be none that large, and the next chapter could not be loaded. So the first
// map takes room for the largest there is ([Data] c5m3_cemetery, 16,347 KB), and every map after it uses that.
constexpr uint32_t kMapRoom = 16400u * 1024u;
uint8_t* s_map_room = nullptr;

bool read_vmap_compact(const char* path, plat::FileData* out, uint32_t gpu_off[5], int* code) {
    *out = plat::FileData();
    const SceUID fd = sceIoOpen(path, SCE_O_RDONLY, 0);
    if (fd < 0) {
        *code = fd;
        return false;
    }
    vmapfmt::VmapHeader h;
    vmapfmt::CompactPlan plan;
    if (sceIoPread(fd, &h, sizeof h, 0) != static_cast<int>(sizeof h) || memcmp(h.magic, vmapfmt::kVmapMagic, 4) != 0 ||
        !vmapfmt::plan_compact(h, &plan)) {
        sceIoClose(fd);
        *code = -2;
        return false;
    }
    if (!s_map_room) s_map_room = static_cast<uint8_t*>(memalign(16, kMapRoom));
    const bool lent = s_map_room && plan.size < kMapRoom;
    uint8_t* buf = lent ? s_map_room : static_cast<uint8_t*>(memalign(16, plan.size + 1));
    if (!buf) {
        sceIoClose(fd);
        *code = -1;
        return false;
    }
    uint32_t dst = 0;
    int bad = 0;
    const bool ok = vmapfmt::for_each_kept(plan, h.file_size, [&](uint32_t off, uint32_t bytes) {
        while (bytes) {
            const uint32_t chunk = bytes > 4u * 1024 * 1024 ? 4u * 1024 * 1024 : bytes;
            const int r = sceIoPread(fd, buf + dst, chunk, off);
            if (r != static_cast<int>(chunk)) {
                bad = r < 0 ? r : -2;
                return false;
            }
            off += chunk;
            dst += chunk;
            bytes -= chunk;
        }
        return true;
    });
    sceIoClose(fd);
    if (!ok) {
        if (!lent) free(buf);
        *code = bad;
        return false;
    }
    buf[plan.size] = 0;
    memcpy(buf, &plan.header, sizeof plan.header);
    memcpy(gpu_off, plan.gpu_off, sizeof plan.gpu_off);
    out->data = buf;
    out->size = plan.size;
    out->lent = lent;
    return true;
}

bool load_map(LoadedMap& m, const char* name, render::WorldRenderer& wr, render::TextureCache& tc) {
    wr.unload();
    tc.unload();
    render::g_model_light = nullptr;
    m.light.unload();
    render::g_lamp_light = nullptr;
    m.lamps.unload();
    m.nav.clear();
    m.nav_file.release();
    m.file.release();
    m.ok = false;
    snprintf(m.name, sizeof m.name, "%s", name);
    char path[160];
    snprintf(path, sizeof path, "%s/maps/%s.vmap", kDataDir, name);
    const uint64_t t0 = plat::now_us();
    int code = 0;
    uint32_t gpu_off[5] = {0, 0, 0, 0, 0};
    if (!read_vmap_compact(path, &m.file, gpu_off, &code)) {
        snprintf(m.status, sizeof m.status, "%s: READ FAILED 0x%08X%s", name, static_cast<unsigned>(code),
                 code == -1 ? " (OUT OF MEMORY)" : code == -2 ? " (SHORT OR BAD FILE)" : "");
        LOGI("%s", m.status);
        return false;
    }
    const char* err = nullptr;
    if (!vmapfmt::parse_vmap(m.file.data, m.file.size, &m.view, &err, true)) {
        snprintf(m.status, sizeof m.status, "%s: INVALID %s", name, err);
        LOGI("%s", m.status);
        m.file.release();
        return false;
    }
    const uint64_t t1 = plat::now_us();
    // v0.49 (VRAM phase 6, after the c1m1 hardware log): the textures first, so they get VRAM
    // (read per pixel); then the geometry, which vitaGL puts in VRAM while it fits and in its
    // RAM pool after (read per vertex). Prop geometry in the RAM pool outright cost GPU time:
    // ~18 ms where 0.49's earlier build took ~10 ms on the same c1m1 views.
    const size_t vram_before = vglMemFree(VGL_MEM_VRAM), ram_before = vglMemFree(VGL_MEM_RAM);
    if (m.lamps.load(kDataDir, name, m.view)) render::g_lamp_light = &m.lamps;  // v0.66.4 it hears where the pages go
    tc.load(m.view, kDataDir, &m.tex);
    LOGI("texture memory: VRAM %ld KB, RAM %ld KB consumed",
         static_cast<long>((static_cast<long long>(vram_before) - static_cast<long long>(vglMemFree(VGL_MEM_VRAM))) / 1024),
         static_cast<long>((static_cast<long long>(ram_before) - static_cast<long long>(vglMemFree(VGL_MEM_RAM))) / 1024));
    const size_t gv0 = vglMemFree(VGL_MEM_VRAM), gr0 = vglMemFree(VGL_MEM_RAM);
    plat::FileWindow gpu_src;
    bool world_ok = gpu_src.open(path) && wr.load(m.view, &gpu_src, gpu_off);
    gpu_src.close();
    if (!world_ok) {
        snprintf(m.status, sizeof m.status, "%s: GPU DATA FAILED (out of memory or bad file)", name);
        LOGI("%s", m.status);
        wr.unload();
        tc.unload();
        render::g_lamp_light = nullptr;
        m.lamps.unload();
        m.file.release();
        return false;
    }
    LOGI("geometry memory: VRAM %ld KB, RAM %ld KB consumed",
         static_cast<long>((static_cast<long long>(gv0) - static_cast<long long>(vglMemFree(VGL_MEM_VRAM))) / 1024),
         static_cast<long>((static_cast<long long>(gr0) - static_cast<long long>(vglMemFree(VGL_MEM_RAM))) / 1024));
    const uint64_t t2 = plat::now_us();
    {
        // v0.49: cube map reflections (maps/<name>.venv), uploaded and the file freed.
        char ep[160];
        snprintf(ep, sizeof ep, "%s/maps/%s.venv", kDataDir, name);
        plat::FileData ef;
        int ecode = 0;
        venvfmt::View ev;
        const char* eerr = nullptr;
        if (!plat::read_file(ep, &ef, &ecode)) {
            LOGI("reflections: no %s (0x%08X)", ep, static_cast<unsigned>(ecode));
        } else if (!venvfmt::parse(ef.data, ef.size, &ev, &eerr)) {
            LOGI("reflections: %s invalid: %s", ep, eerr);
        } else {
            const size_t vr0 = vglMemFree(VGL_MEM_VRAM);
            wr.load_envmaps(ev, kDataDir);
            LOGI("reflections: VRAM %ld KB consumed",
                 static_cast<long>((static_cast<long long>(vr0) - static_cast<long long>(vglMemFree(VGL_MEM_VRAM))) / 1024));
        }
        ef.release();
    }
    if (m.light.load(kDataDir, name, &m.view)) render::g_model_light = &m.light;
    const vmapfmt::VmapHeader& h = *m.view.header;
    m.spawn.pos = {h.spawn_origin[0], h.spawn_origin[1], h.spawn_origin[2]};
    m.spawn.yaw_deg = h.spawn_yaw_deg;
    m.spawn.pitch_deg = 0;
    m.ok = true;
    {
        char np[160];
        snprintf(np, sizeof np, "%s/maps/%s.vnav", kDataDir, name);
        int ncode = 0;
        vnavfmt::VnavView nv;
        const char* nerr = nullptr;
        if (!plat::read_file(np, &m.nav_file, &ncode)) {
            LOGI("navigation: no %s (0x%08X); infected walk straight lines", np, static_cast<unsigned>(ncode));
        } else if (!vnavfmt::parse_vnav(m.nav_file.data, m.nav_file.size, &nv, &nerr)) {
            LOGI("navigation: %s invalid: %s", np, nerr);
            m.nav_file.release();
        } else {
            m.nav.init(nv);
            LOGI("navigation: %u areas, %u connections", nv.area_count(), nv.header->connections.count);
        }
    }
    snprintf(m.status, sizeof m.status, "%s: %u TRIS %u CHUNKS %u/%u TEX", name, h.indices.count / 3, h.chunks.count, m.tex.loaded,
             m.tex.requested);
    LOGI("map %s: %u bytes, read+validate %.2f ms, GPU upload %.2f ms, spawn (%.0f %.0f %.0f) yaw %.1f", name,
         static_cast<unsigned>(m.file.size), (t1 - t0) / 1000.0, (t2 - t1) / 1000.0, m.spawn.pos.x, m.spawn.pos.y,
         m.spawn.pos.z, m.spawn.yaw_deg);
    return true;
}


// Task 14d: clock speeds in use (MHz). Read only: the user sets them with their own tool
// (the defaults for applications are CPU 333, bus 222, GPU 111, GPU crossbar 111).
struct Clocks {
    int cpu, bus, gpu, xbar;
    static Clocks now() {
        return {scePowerGetArmClockFrequency(), scePowerGetBusClockFrequency(), scePowerGetGpuClockFrequency(),
                scePowerGetGpuXbarClockFrequency()};
    }
};

// Task 14d: where the GPU time goes. For kRounds rounds, each frame draws one of kConfigs
// variants of the same view (some draws left out), drains the GPU before it and waits for it
// after it. The differences from the full frame are what each part costs. On a tile-based GPU
// they are not strictly additive: leaving out an occluder can reveal what it hid. [Ours]
// diagnostic; the frames it leaves things out of are visible as flicker.
struct GpuBreakdown {
    // v0.63.4 also: the flashlight (the world's added pass and the characters' term), the
    // survivors, the particles, and the view model and HUD (left out of every other variant, so
    // "full" is the 3D scene alone) added back one at a time.
    // v0.64.0 also: the world's flashlight as the added pass it was until 0.63 (kFlashTwoPass).
    enum { kFull, kNoInfected, kNoProps, kNoAlphaTest, kNoTranslucent, kNoWorld, kNothing, kScissor, kNoFlashlight, kNoSurvivors,
           kNoParticles, kPlusViewmodel, kPlusHud, kFlashTwoPass, kConfigs };
    static constexpr int kRounds = 12;
    static constexpr const char* kName[kConfigs] = {"full", "no infected", "no props", "no alpha-tested", "no translucent",
                                                    "no world", "nothing (clear + overlay)", "full, 8x8 pixels shaded",
                                                    "no flashlight", "no survivors", "no particles", "full + view model",
                                                    "full + HUD", "flashlight as two passes"};
    static constexpr uint32_t kWorldSkip[kConfigs] = {0, 0, render::SKIP_PROPS, render::SKIP_ALPHATEST, render::SKIP_TRANSLUCENT,
                                                      render::SKIP_WORLD, render::SKIP_WORLD, 0, 0, 0, 0, 0, 0, 0};
    static constexpr bool kDrawInfected[kConfigs] = {true, false, true, true, true, true, false, true, true, true, true, true, true, true};
    static bool flashlight(int cfg) { return cfg != kNoFlashlight; }
    static bool survivors(int cfg) { return cfg != kNoSurvivors && cfg != kNothing; }
    static bool particles(int cfg) { return cfg != kNoParticles && cfg != kNothing; }

    int frame = -1;  // -1 = idle
    float ms[kConfigs][kRounds];

    bool active() const { return frame >= 0; }
    void start() { frame = 0; }
    int config() const { return frame % kConfigs; }
    // Records this frame's GPU time; true when the run is complete.
    bool add(float g) {
        ms[frame % kConfigs][frame / kConfigs] = g;
        if (++frame < kConfigs * kRounds) return false;
        frame = -1;
        return true;
    }
    static float median(const float* v) {
        float t[kRounds];
        memcpy(t, v, sizeof t);
        for (int i = 1; i < kRounds; ++i)
            for (int j = i; j > 0 && t[j - 1] > t[j]; --j) { const float x = t[j]; t[j] = t[j - 1]; t[j - 1] = x; }
        return 0.5f * (t[kRounds / 2 - 1] + t[kRounds / 2]);
    }
    void report(float x, float y, float z, float yaw, float pitch, unsigned world_tris, int infected_in_view, unsigned infected_tris) const {
        float m[kConfigs];
        for (int c = 0; c < kConfigs; ++c) m[c] = median(ms[c]);
        LOGI("gpu breakdown at (%.0f %.0f %.0f) yaw %.0f pitch %.0f: %u world tris, %d infected in view (%u tris); medians of %d:", x, y, z,
             yaw, pitch, world_tris, infected_in_view, infected_tris, kRounds);
        for (int c = 0; c < kConfigs; ++c) {
            float lo = ms[c][0], hi = ms[c][0];
            for (int r = 1; r < kRounds; ++r) { lo = ms[c][r] < lo ? ms[c][r] : lo; hi = ms[c][r] > hi ? ms[c][r] : hi; }
            LOGI("gpu breakdown:   %-26s %6.2f ms (%.2f-%.2f)", kName[c], m[c], lo, hi);
        }
        LOGI("gpu breakdown: infected %.2f, props %.2f, alpha-tested %.2f, translucent %.2f, whole world %.2f, sky+clear+overlay %.2f, "
             "geometry only (8x8) %.2f ms",
             m[kFull] - m[kNoInfected], m[kFull] - m[kNoProps], m[kFull] - m[kNoAlphaTest], m[kFull] - m[kNoTranslucent],
             m[kFull] - m[kNoWorld], m[kNoWorld] - (m[kFull] - m[kNoInfected]), m[kScissor]);
        LOGI("gpu breakdown: flashlight %.2f, survivors %.2f, particles %.2f, view model %.2f, HUD %.2f ms", m[kFull] - m[kNoFlashlight],
             m[kFull] - m[kNoSurvivors], m[kFull] - m[kNoParticles], m[kPlusViewmodel] - m[kFull], m[kPlusHud] - m[kFull]);
        LOGI("gpu breakdown: flashlight in the surfaces' own pass %.2f ms, as two passes %.2f ms (the same pass saves %.2f ms)",
             m[kFull] - m[kNoFlashlight], m[kFlashTwoPass] - m[kNoFlashlight], m[kFlashTwoPass] - m[kFull]);
    }
};

// 0.55.6: the before/after capture the visual rules ask for: SELECT and the lower left corner. v0.64.0 with the
// flashlight on: its light drawn in the surfaces' own pass against the added pass it was until 0.63. v1.0.6
// without: the effects as they are drawn against every sprite's whole square, the goo's all over each other
// (render/particle_renderer.h).
// It freezes the game for four frames, as the pause menu does (dt 0): one to settle, then the same frame three
// times, read back after the 3D scene (before the screen fade, HUD and overlay): A, B, A again (the old way, the
// new, the old again). The two A frames must match exactly, or the frame isn't repeatable and the
// comparison means nothing. Each is written as a PPM to ux0:data/l4d2vita/captures/, and the differences are
// logged. [Ours] diagnostic.
struct BeforeAfterCapture {
    enum Subject { kEffects, kFlashlight };
    Subject subject = kEffects;
    int step = -1;          // -1 idle; 0 settle; 1 A; 2 B; 3 A again
    unsigned id = 0;        // capture number, for the file names
    uint8_t* first = nullptr;  // the first A frame, RGBA rows bottom-up, as read
    uint8_t* cur = nullptr;    // the frame just read

    bool active() const { return step >= 0; }
    // The old way this frame: every one but the second.
    bool old_way(Subject s) const { return subject == s && step >= 0 && step != 2; }
    const char* what() const { return subject == kFlashlight ? "flashlight capture" : "effects capture"; }

    void start(Subject s) {
        subject = s;
        step = 0;
        ++id;
        sceIoMkdir(L4D2VITA_DATA "/captures", 0777);
        LOGI("%s %u: started (the old way, the new, the old again; don't touch the controls)", what(), id);
    }

    // Writes rows top-down as an RGB PPM, 64 rows a write (0.55.6 wrote a row a time: 3.2-4.5 s a
    // frame).
    static bool write_ppm(const char* path, const uint8_t* rgba, int w, int h) {  // (the benchmark's pictures too)
        const SceUID fd = sceIoOpen(path, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
        if (fd < 0) return false;
        char head[32];
        const int hn = snprintf(head, sizeof head, "P6\n%d %d\n255\n", w, h);
        bool ok = sceIoWrite(fd, head, hn) == hn;
        constexpr int kRows = 64;
        uint8_t* chunk = static_cast<uint8_t*>(malloc(static_cast<size_t>(w) * 3 * kRows));
        for (int y = h - 1; ok && chunk && y >= 0;) {
            int n = 0;
            for (; n < kRows && y >= 0; ++n, --y) {
                const uint8_t* src = rgba + static_cast<size_t>(y) * w * 4;
                uint8_t* dst = chunk + static_cast<size_t>(n) * w * 3;
                for (int x = 0; x < w; ++x) {
                    dst[x * 3 + 0] = src[x * 4 + 0];
                    dst[x * 3 + 1] = src[x * 4 + 1];
                    dst[x * 3 + 2] = src[x * 4 + 2];
                }
            }
            ok = sceIoWrite(fd, chunk, n * w * 3) == n * w * 3;
        }
        free(chunk);
        sceIoClose(fd);
        return ok && chunk;
    }

    // Per-channel differences between two frames (RGB): pixels that differ, the largest step, and
    // how many channel values differ by 1, 2, 3 and 4 or more.
    static void log_diff(const char* who, unsigned id, const char* what, const uint8_t* a, const uint8_t* b, int w, int h) {
        unsigned differ = 0, hist[5] = {};
        int maxd = 0;
        const size_t n = static_cast<size_t>(w) * h;
        for (size_t i = 0; i < n; ++i) {
            bool any = false;
            for (int c = 0; c < 3; ++c) {
                const int d = abs(static_cast<int>(a[i * 4 + c]) - static_cast<int>(b[i * 4 + c]));
                if (!d) continue;
                any = true;
                maxd = d > maxd ? d : maxd;
                ++hist[d < 4 ? d : 4];
            }
            differ += any;
        }
        LOGI("%s %u: %s: %u of %u pixels differ (%.3f%%), largest step %d of 255; channel values off by 1: %u, 2: %u, 3: %u, "
             "4+: %u",
             who, id, what, differ, static_cast<unsigned>(n), 100.0 * differ / n, maxd, hist[1], hist[2], hist[3], hist[4]);
    }

    // After the frame's 3D scene: reads it on capture frames and moves on.
    void after_scene(int w, int h) {
        if (step == 0) {  // the settle frame
            step = 1;
            return;
        }
        const size_t bytes = static_cast<size_t>(w) * h * 4;
        uint8_t*& dst = step == 1 ? first : cur;
        if (!dst) dst = static_cast<uint8_t*>(malloc(bytes));
        if (!dst) {
            LOGI("%s %u: no memory for a %u KB frame; stopped", what(), id, static_cast<unsigned>(bytes / 1024));
            return finish();
        }
        const uint64_t t0 = plat::now_us();
        glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, dst);
        static const char* kName[4] = {"", "old", "new", "old2"};
        char path[96];
        snprintf(path, sizeof path, L4D2VITA_DATA "/captures/%s_%u_%s.ppm", subject == kFlashlight ? "flashlight" : "effects", id, kName[step]);
        const bool ok = write_ppm(path, dst, w, h);
        LOGI("%s %u: %s %s (%.0f ms)", what(), id, path, ok ? "written" : "NOT written", (plat::now_us() - t0) / 1000.0);
        if (step == 2) log_diff(what(), id, "the new way against the old", first, cur, w, h);
        if (step == 3) log_diff(what(), id, "the old way against itself (must be 0)", first, cur, w, h);
        if (++step > 3) finish();
    }

    void finish() {
        free(first);
        free(cur);
        first = cur = nullptr;
        step = -1;
        LOGI("%s %u: done", what(), id);
    }
};

// A projected light's cookie (hudconv's textures), clamped at its edges.
unsigned load_cookie(const char* name) {
    const unsigned t = render::load_vtex_file(kDataDir, name, render::TexFilter::Bilinear);
    if (t) {
        glBindTexture(GL_TEXTURE_2D, t);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glBindTexture(GL_TEXTURE_2D, 0);
    }
    LOGI("light: cookie %s %s", name, t ? "loaded" : "missing (run the converter's menu and HUD step again)");
    return t;
}

// The flashlight's and the red light's, each read once. v1.1.0 with the first map (a user's log: when they were first needed
// the picture stood still, 0.14 s and 0.09 s).
unsigned flashlight_cookie() {
    static bool tried = false;
    static unsigned t = 0;
    if (!tried) tried = true, t = load_cookie("effects/flashlight001");
    return t;
}
unsigned spotlight_cookie() {
    static bool tried = false;
    static unsigned t = 0;
    if (!tried) tried = true, t = load_cookie("effects/spotlight");
    return t;
}

}  // namespace

int main() {
    char log_path[128];
    snprintf(log_path, sizeof log_path, "%s/log.txt", kDataDir);
    plat::log_init(log_path);
    LOGI("Left 4 Dead 2 Vita %s starting", kVersion);
    // v0.67.0 the maps' and scripts' random picks (rand) were the same after every start of the game.
    unsigned start_seed = static_cast<unsigned>(plat::now_us());
    sceKernelGetRandomNumber(&start_seed, sizeof start_seed);
    srand(start_seed);
    {  // v0.63.3: NEON posing only if it gives the scalar code's bits on this machine
        char simd[192];
        anim::check_simd(simd, sizeof simd);
        LOGI("%s", simd);
    }

    // vglInit*() returns GL_TRUE only when the resolution fell back (it does not report
    // success). Plain vglInit() would also enable 4x MSAA; start without MSAA.
    const uint64_t t_init = plat::now_us();
    {
        // v0.49 VRAM audit phase 7: what the system offers before vitaGL takes its pools.
        SceKernelFreeMemorySizeInfo fm;
        fm.size = sizeof fm;
        if (sceKernelGetFreeMemorySize(&fm) >= 0)
            LOGI("system memory before vitaGL: user %u KB, CDRAM %u KB, phycont %u KB", static_cast<unsigned>(fm.size_user / 1024),
                 static_cast<unsigned>(fm.size_cdram / 1024), static_cast<unsigned>(fm.size_phycont / 1024));
    }
    // GXM's parameter buffer stays at vitaGL's default (16 MB): 32 MB was measured in task 14d
    // (0.20.3) and changed nothing on 300k-triangle frames while costing 16 MB of VRAM.
    // v0.63.4 as vglInitExtended (no cdlg pool), but no phycont pool yet: until the first map the
    // menu video's decoder needs that memory as its own blocks (platform/menu_video.cpp), and
    // give_vitagl_phycont() makes the pool, the same size as before, when the first map loads.
    // [vitaGL source] utils/mem_utils.h SCE_KERNEL_MAX_MAIN_CDIALOG_MEM_SIZE (not in vitaGL.h), the
    // cdlg threshold vglInitExtended passes.
    constexpr int kAllCdlg = 0x8C6000;
    // v0.66.6 the memory for what is sent anew each frame: vitaGL's default is 32 MB, a third for each of its three
    // display buffers, of which 8 MB each time went to glBegin's vertices (its first argument). This program never
    // calls glBegin, and all it did send came to 1.3 MB a frame at most (the logs of 0.54 to 0.66 from the Vita). So
    // 4 MB each and nothing for glBegin: 20 MB more for textures and models. A frame that needs more still gets it
    // ([vitaGL source] vgl_reserve_data_pool).
    vglSetCircularPoolSize(12u * 1024u * 1024u);
    if (vglInitWithCustomThreshold(0, kScreenW, kScreenH, 0x1000000, 0, 0x7FFFFFFF, kAllCdlg, SCE_GXM_MULTISAMPLE_NONE))
        LOGI("vitaGL: display resolution fell back below %dx%d", kScreenW, kScreenH);
    vglWaitVblankStart(GL_TRUE);
    render::meter::install();  // v0.66.4
    plat::heap_trace_init();  // v0.54.5
    LOGI("vitaGL ready in %.0f ms: free VRAM %u KB, RAM %u KB", (plat::now_us() - t_init) / 1000.0,
         static_cast<unsigned>(vglMemFree(VGL_MEM_VRAM) / 1024), static_cast<unsigned>(vglMemFree(VGL_MEM_RAM) / 1024));
    // Pool total minus free here: vitaGL's display colour surfaces, depth/stencil and its own
    // buffers (framebuffer accounting, docs/AUDIT_vram.md).
    memory_report("after vitaGL init");
    vitagl_layout_report();  // v0.54
    plat::input_init();
    // The loading screen while the game loads and between maps: app0:loading.rgba (960x544
    // RGBA8888), the game's own start-up screen, put into the VPK by the converter's appconv. Its
    // texture is freed again after each load (VRAM is tight). It stays on screen until the menu's
    // first frame: nothing else is drawn before it (vitaGL is built without its splash screen).
    static GLuint loading_tex = 0;
    // A picture of the game's that the converter's appconv put into the app: `w` x `h` RGBA8888. 0: not there.
    auto app_picture = [](const char* path, int w, int h) -> GLuint {
        plat::FileData lf;
        if (!plat::read_file(path, &lf) || lf.size != static_cast<size_t>(w) * static_cast<size_t>(h) * 4) lf.release();
        GLuint tex = 0;
        if (lf.data) {
            glGenTextures(1, &tex);
            glBindTexture(GL_TEXTURE_2D, tex);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, lf.data);
            glBindTexture(GL_TEXTURE_2D, 0);
        }
        lf.release();
        return tex;
    };
    static fade::Fade screen_fade;  // v0.52: env_fade (game/screen_fade.h)
    auto show_loading = [&]() {
        if (!loading_tex) loading_tex = app_picture("app0:loading.rgba", kScreenW, kScreenH);
        if (!loading_tex) return;
        for (int k = 0; k < 2; ++k) {  // both buffers, so the image stays up during the load
            glViewport(0, 0, kScreenW, kScreenH);
            glClearColor(0, 0, 0, 1);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            render::hud_begin(kScreenW, kScreenH);
            render::hud_image(loading_tex, 0, 0, static_cast<float>(kScreenW), static_cast<float>(kScreenH), 0, 0, 1, 1, 0xffffffffu);
            render::hud_end();
            vglSwapBuffers(GL_FALSE);
        }
    };
    auto hide_loading = [&]() {
        if (loading_tex) glDeleteTextures(1, &loading_tex);
        loading_tex = 0;
    };
    show_loading();
    {
        const Clocks c = Clocks::now();
        LOGI("clocks at start: cpu %d bus %d gpu %d xbar %d MHz", c.cpu, c.bus, c.gpu, c.xbar);
    }
    // 0.55.3: "ux0:data/l4d2vita/filltest.txt" runs the per-pixel fill test once (render/fill_test.h,
    // a few seconds; nothing new on screen), then the file is deleted and start-up carries on.
    // [Ours] diagnostic.
    {
        char fp[128];
        snprintf(fp, sizeof fp, "%s/filltest.txt", kDataDir);
        SceIoStat st;
        if (sceIoGetstat(fp, &st) >= 0) {
            render::run_fill_test(kDataDir, kScreenW, kScreenH);
            const int rm = sceIoRemove(fp);
            LOGI("fill test: %s %s", fp, rm >= 0 ? "deleted" : "could not be deleted");
            show_loading();
        }
    }
    // 0.55.8: "ux0:data/l4d2vita/drawtest.txt" runs the per-draw CPU cost test once
    // (render/draw_test.h, a few seconds), then the file is deleted. [Ours] diagnostic.
    {
        char fp[128];
        snprintf(fp, sizeof fp, "%s/drawtest.txt", kDataDir);
        SceIoStat st;
        if (sceIoGetstat(fp, &st) >= 0) {
            render::run_draw_test(kScreenW, kScreenH);
            const int rm = sceIoRemove(fp);
            LOGI("draw test: %s %s", fp, rm >= 0 ? "deleted" : "could not be deleted");
            show_loading();
        }
    }

    render::WorldRenderer world;
    render::TextureCache textures;
    textures.init();
    const uint64_t t_sh = plat::now_us();
    render::shader_cache_open(kDataDir);  // v0.66.0 the programs compiled by earlier runs
#ifdef L4D2VITA_ONLINE_TEST
    render::shader_lab(kDataDir);
#endif
    const bool shaders_ok = world.init();
    static render::WaterRenderer water;  // v0.65.0
    const bool water_ok = shaders_ok && water.init();
    render::SkyRenderer sky;
    autoexp::Exposure exposure;  // v0.66.4 how bright the scene is shown
    bool exposure_starts = true;
    if (!sky.init()) LOGI("sky renderer unavailable (clear colour only)");
    LOGI("world shader compile %s in %.0f ms", shaders_ok ? "OK" : "FAILED", (plat::now_us() - t_sh) / 1000.0);

    static demo::InfectedCrowd chars;
    static demo::Spawning spawning;  // v0.66.0 where they appear and disappear
    static demo::RescueClosets closets;  // v1.0.6 how the dead come back
    if (shaders_ok) {
        const uint64_t tc = plat::now_us();
        const size_t vram0 = vglMemFree(VGL_MEM_VRAM);
        // v0.49 (phase 10): "ux0:data/l4d2vita/cpu3.txt" asks for a posing worker on CPU3
        // (needs a plugin such as CapUnlocker; validated by plat::Jobs and kept only if the
        // posing benchmark measures it faster). Without the file: cores 0-2 as before.
        bool core3 = false;
        {
            char cp[128];
            snprintf(cp, sizeof cp, "%s/cpu3.txt", kDataDir);
            plat::FileData cf;
            if (plat::read_file(cp, &cf)) {
                core3 = !(cf.size >= 3 && memcmp(cf.data, "off", 3) == 0);
                cf.release();
            }
            LOGI("CPU3: %s", core3 ? "requested by cpu3.txt" : "not requested (no cpu3.txt, or it says off)");
        }
        chars.init(kDataDir, render::TexFilter::Bilinear, core3);
        LOGI("characters %s in %.0f ms, VRAM %ld KB consumed", chars.active() ? "ready" : "unavailable", (plat::now_us() - tc) / 1000.0,
             static_cast<long>((static_cast<long long>(vram0) - static_cast<long long>(vglMemFree(VGL_MEM_VRAM))) / 1024));
    }
    // v0.45: the other three survivors, as bots.
    static SurvivorBots bots;
    const bool bots_ok = shaders_ok && bots.init();
    if (bots_ok) bots.set_jobs(&chars.jobs());  // v0.54.4: posed on the infected's job workers
    std::vector<SurvivorBots::Event> bot_events;
    // v0.57.1 [Bin] the L4D1 survivors (The Passing): info_l4d1_survivor_spawn's characters, a
    // second team that holds the positions the map puts it at and fights from there
    // (L4D1SurvivorBehavior / L4D1SurvivorLegsBattleStations), and hands the players items.
    static SurvivorBots l4d1;
    const bool l4d1_ok = bots_ok && l4d1.init();
    if (l4d1_ok) l4d1.set_jobs(&chars.jobs());
    std::vector<SurvivorBots::Event> l4d1_events;
    // v0.43: animated prop_dynamic entities (SetAnimation).
    static PropAnims prop_anims;
    if (shaders_ok && !prop_anims.init()) LOGI("animated props: skinning program unavailable");
    static MapBodies map_bodies;  // v0.66.0
    if (shaders_ok) map_bodies.init();
    float chars_ms = 0;
    render::CharacterDrawStats cs;

    // Task 18 / v0.44: the survivor's weapons and items, from the game's own weapon and melee
    // scripts (chrconv --weapons view copies them with an index, scripts/weapons.txt). Without
    // the index (an older conversion) only the pistol's script is read.
    static demo::ViewModel vm;
    static items::Catalog catalog;
    static items::Inventory inv;
    static Pickups pickups;
    {
        std::vector<std::string> names;
        char ip[160];
        snprintf(ip, sizeof ip, "%s/scripts/weapons.txt", kDataDir);
        plat::FileData idx;
        if (plat::read_file(ip, &idx)) {
            std::string line;
            for (size_t k = 0; k <= idx.size; ++k) {
                const char c = k < idx.size ? static_cast<char>(idx.data[k]) : '\n';
                if (c == '\n' || c == '\r') {
                    if (!line.empty()) names.push_back(line);
                    line.clear();
                } else if (c != ' ' && c != '\t') {
                    line += c;
                }
            }
        }
        idx.release();
        if (names.empty()) names.push_back("weapon_pistol");
        unsigned read = 0;
        for (const std::string& n : names) {
            char wp[192];
            snprintf(wp, sizeof wp, "%s/scripts/%s.txt", kDataDir, n.c_str());
            plat::FileData wf;
            if (plat::read_file(wp, &wf) && catalog.add(n, reinterpret_cast<const char*>(wf.data), wf.size)) ++read;
            wf.release();
        }
        LOGI("weapons: %u of %u scripts read%s", read, static_cast<unsigned>(names.size()),
             names.size() <= 1 ? " (convert \"Weapons and arms\" for the rest)" : "");
    }
    weapon::Script wscript;  // the weapon in hand's rules (copied from its catalog entry)
    if (const items::Kind* p = catalog.find("weapon_pistol")) wscript = p->gun;
    LOGI("weapon: pistol (damage %.0f, cycle %.3f s, clip %d, range modifier %.2f)", wscript.damage, wscript.cycle_time,
         wscript.clip_size, wscript.range_modifier);
    const bool pickups_ok = shaders_ok && pickups.init();
    static demo::TeamGlow team_glow;  // v1.0.6 the survivors' outlines through walls
    const bool team_glow_ok = bots_ok && team_glow.init();
    const items::Kind* vm_kind = nullptr;  // the viewmodel loaded
    bool vm_dual = false;
    std::string vm_arms;
    // Task 25: particle effects (pcfconv's particles/effects.vpcf): the weapon's muzzle flash
    // and the infected's blood.
    static particles::System fx;
    static plat::FileData fx_file;
    static render::ParticleRenderer fx_renderer;
    static render::PixelVis pixel_vis;  // 0.55.11: the particle renderers' pixel input
    static LampGlows lamp_glows;        // v0.66.4
    bool fx_ok = false;
    int depth_kept = 0;          // v0.66.2 the display's depth: 0 not kept, 1 written out at the scene's end, 2 read back
    uint32_t goo_frames = 0;     // frames with a copy of the picture since the last log line
    {
        char pp[160];
        snprintf(pp, sizeof pp, "%s/particles/effects.vpcf", kDataDir);
        const char* e = "no file (run pcfconv)";
        if (shaders_ok && plat::read_file(pp, &fx_file) && fx.load(fx_file.data, fx_file.size, &e)) {
            fx_ok = fx_renderer.init();
            e = fx_ok ? "" : "program failed";
            if (fx_ok) fx_renderer.load(kDataDir, fx.view());
            if (fx_ok) {
                if (!lamp_glows.init()) LOGI("lamp glows: unavailable");
                if (pixel_vis.init()) fx_renderer.set_pixel_vis(&pixel_vis);
                else LOGI("particles: pixel visibility unavailable (glows count as fully visible)");
                if (!fx.view().has_visibility())
                    LOGI("particles: file version %u has no visibility inputs (reconvert the particles for them)", fx.view().header->version);
                if (!fx.view().v6())
                    LOGI("particles: file version %u: run the converter's step \"Particle effects\" again; until then the Spitter's acid is drawn wrongly", fx.view().header->version);
            }
        }
        LOGI("particles: %s %s%s (%u systems)", pp, fx_ok ? "ready" : "unavailable: ", fx_ok ? "" : e,
             fx_ok ? static_cast<unsigned>(fx.view().header->systems.count) : 0u);
    }
    // v0.50.1: decals (pcfconv's particles/decals.txt).
    static render::Decals decals;
    const bool decals_ok = shaders_ok && decals.init() && decals.load(kDataDir);
    // v0.66.0 the picture while down, pinned, in bile, on the last life (game/screen_effect.h),
    // and the bile running down the view: [Data] boomer_fx.pcf boomer_vomit_screeneffect, a
    // "screen space effect" with its own small system.
    static render::PostEffect post;
    static screenfx::ScreenEffect screen_fx;
    static particles::System bile_fx;
    static int bile_run = 0;
    static float bile_seen = 0;
    bool bile_system = false;
    if (shaders_ok && post.init(kDataDir) && fx_ok) {
        const char* e = nullptr;
        bile_system = bile_fx.load(fx_file.data, fx_file.size, &e) && bile_fx.view().find("boomer_vomit_screeneffect") >= 0;
        if (!bile_system) LOGI("screen effects: no boomer_vomit_screeneffect in the particles (run the converter's particle step again)");
    }
    // v1.1.0 the blood and mud that hits throw on the picture (game/splatter.h): systems of their own, as the bile's.
    static particles::System splat_fx;
    static splatter::Queue splats;
    bool splat_ok = false;
    if (shaders_ok && fx_ok) {
        const char* e = nullptr;
        splat_ok = splat_fx.load(fx_file.data, fx_file.size, &e) && splat_fx.view().find("screen_blood_splatter") >= 0;
        if (!splat_ok) LOGI("screen effects: no screen_blood_splatter in the particles (run the converter's particle step again)");
    }
    render::shader_cache_save();  // v0.66.0 every program of the start is linked by now
    uint32_t decal_rng = 0x1234567u;
    // Task 26: sound (sndconv's sound/sounds.vsnd), mixed on its own thread.
    static snd::Sounds sounds;
    static plat::Audio audio;
    bool snd_ok = false;
    int menu_music = 0;  // v1.0.1 the main menu's track: its voice, 0 none
    {
        char sp[160];
        snprintf(sp, sizeof sp, "%s/sound/sounds.vsnd", kDataDir);
        const char* e = "";
        const uint64_t ts = plat::now_us();
        if (sounds.open(sp, &e)) {
            LOGI("locks: %s", plat::locks_work() ? "they keep other threads out" : "THEY DO NOTHING");  // v1.0.1 (platform/mutex.h)
            snd_ok = audio.init(&sounds);
            if (!snd_ok) e = "no audio port";
            // v0.66.6 when the heap is full the sounds nobody plays go (they are read again when needed).
            if (snd_ok) plat::heap_reclaim([](void* who, size_t need) -> size_t {
                bool busy = true;
                for (int t = 0; t < 40 && busy; ++t) {
                    if (const size_t got = static_cast<snd::Sounds*>(who)->give_back(need, &busy)) return got;
                    if (busy) sceKernelDelayThread(500);  // the mixer has them for a moment
                }
                return 0;
            }, &sounds);
            // v0.62.8 the second bank: the Special Infected, the Witch, the Tank and the music.
            char s2[160];
            snprintf(s2, sizeof s2, "%s/sound/sounds2.vsnd", kDataDir);
            const char* e2 = "";
            if (sounds.add(s2, &e2)) LOGI("sound: %s added (%u scripts in all)", s2, static_cast<unsigned>(sounds.view().header->scripts.count));
            else LOGI("sound: %s: %s; no Special Infected, Witch or boss music", s2, e2);
            // v0.65.0 the third bank: the footsteps.
            snprintf(s2, sizeof s2, "%s/sound/footsteps.vsnd", kDataDir);
            if (sounds.add(s2, &e2)) LOGI("sound: %s added (%u scripts in all)", s2, static_cast<unsigned>(sounds.view().header->scripts.count));
            else LOGI("sound: %s: %s; no footsteps (run sndconv --footsteps-only)", s2, e2);
            // v0.66.0 the fourth: the voices the first bank was made without (pilots, boatmen, soldiers); a
            // converter since 0.66.0 puts them in the first bank, and then there is none.
            snprintf(s2, sizeof s2, "%s/sound/extra.vsnd", kDataDir);
            if (sounds.add(s2, &e2)) LOGI("sound: %s added (%u scripts in all)", s2, static_cast<unsigned>(sounds.view().header->scripts.count));
            else LOGI("sound: %s: %s (it is only made when the others lack something)", s2, e2);  // v0.67.0
        }
        {  // v0.66.0 the last: the quiet pieces between the fights, a bank of its own because of its size.
            char s2[160];
            const char* e2 = "";
            snprintf(s2, sizeof s2, "%s/sound/atmosphere.vsnd", kDataDir);
            if (snd_ok && sounds.add(s2, &e2)) LOGI("sound: %s added (%u scripts in all)", s2, static_cast<unsigned>(sounds.view().header->scripts.count));
            else if (snd_ok) LOGI("sound: %s: %s; no quiet background music (the converter's step of that name)", s2, e2);
        }
        const snd::Stats ss = sounds.stats();
        LOGI("sound: %s %s%s in %.0f ms (%u scripts, %u KB preloaded)", sp, snd_ok ? "ready" : "unavailable: ", snd_ok ? "" : e,
             (plat::now_us() - ts) / 1000.0, sounds.ready() ? static_cast<unsigned>(sounds.view().header->scripts.count) : 0u,
             static_cast<unsigned>(ss.resident_bytes / 1024));
    }
    static demo::GameMusic game_music;  // v0.66.0
    if (snd_ok) game_music.open((std::string(kDataDir) + "/sound/music.txt").c_str(), &sounds);
    static std::vector<std::pair<uint32_t, int>> hurt_now;  // v0.66.0 the commons hit this frame, and by whom
    // Soundscapes ([Data] the map's env_soundscape entities and sndconv's soundscapes.txt).
    static snd::Soundscapes soundscapes;
    bool ss_ok = false;
    if (snd_ok) {
        char sp[160];
        snprintf(sp, sizeof sp, "%s/sound/soundscapes.txt", kDataDir);
        plat::FileData sf;
        if (plat::read_file(sp, &sf)) ss_ok = soundscapes.load(reinterpret_cast<const char*>(sf.data), sf.size);
        sf.release();
        LOGI("soundscapes: %d definitions%s", soundscapes.definitions(), ss_ok ? "" : " (none: run sndconv --map)");
    }
    // [Data] the mix groups' volumes (scripts/soundmixers.txt, Default_Mix): music 0.7,
    // ambience 0.55, most others 0.6-0.85. Without them everything played at full volume and
    // the sum clipped.
    static snd::SoundMixers mixers;
    if (snd_ok) {
        char mp[160];
        snprintf(mp, sizeof mp, "%s/sound/soundmixers.txt", kDataDir);
        plat::FileData mf;
        if (plat::read_file(mp, &mf) && mixers.load(reinterpret_cast<const char*>(mf.data), mf.size)) sounds.set_mixers(&mixers);
        mf.release();
        LOGI("sound mixers: %u group rules%s", static_cast<unsigned>(mixers.group_count()), mixers.ready() ? " (Default_Mix)" : " (none: run sndconv)");
    }
    // v0.43: the response system ([Data] scripts/talker/*.txt and the scene table, by sndconv).
    static talker::System talk;
    static talker::Scenes scenes;
    // v0.63.0 who speaks when and about what (app/talk_feed.h); the sounds of lines under way: one
    // scene can have several, each at its time, some from another of its actors.
    static demo::TalkFeed talkers(talk);
    struct TalkSound {
        int speaker = ent::kPlayerEntity, actor = ent::kPlayerEntity;
        float wait = 0;
        std::string sound;
        int voice = 0;  // playing
        int scene = -1;  // v0.66.0 the map's scene (entity) it belongs to
    };
    static std::vector<TalkSound> talk_sounds;
    static int s_chapter = 0;  // in its campaign, from 0
    static std::string survivor_name = "Gambler";
    // v0.45: the two survivor sets ([Data] talker names; models/survivors/survivor_<name>.mdl).
    static const char* const kWhoL4D2[] = {"Gambler", "Producer", "Coach", "Mechanic"};
    static const char* const kModelL4D2[] = {"survivor_gambler", "survivor_producer", "survivor_coach", "survivor_mechanic"};
    static const char* const kWhoL4D1[] = {"NamVet", "TeenGirl", "Manager", "Biker"};
    static const char* const kModelL4D1[] = {"survivor_namvet", "survivor_teenangst", "survivor_manager", "survivor_biker"};
    static int survivor_set = 2;
    static std::string talk_map;
    // v0.59.0 the menus' multiplayer (app/multiplayer.h); v0.61.0 the game played together
    // (app/net_game.h). s_net_character: the survivor the lobby gave this Vita (-1 none).
    static mp::Multiplayer s_mp;
    static demo::NetGame s_net;
    static demo::VoiceChat s_voice;  // v1.0.6
    if (snd_ok) sounds.set_over(&s_voice);
    static int s_net_character = -1;
    static bool s_net_new_game = false;  // the next enter_map starts a game (not a chapter)
    static uint32_t s_round_seed = 0;
    static std::string s_net_mode;  // v0.62.1 a client: the mode the host started     // v0.62.0 the round's item choices, the host's on every Vita
    {
        const uint64_t t0 = plat::now_us();
        auto read = [](const std::string& path, std::string* text) {
            std::string lp = path;
            for (char& c : lp) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
            char fp[256];
            snprintf(fp, sizeof fp, "%s/%s", kDataDir, lp.c_str());
            plat::FileData fd;
            if (!plat::read_file(fp, &fd)) return false;
            text->assign(reinterpret_cast<const char*>(fd.data), fd.size);
            fd.release();
            return true;
        };
        talk.log = [](const char* l) { LOGI("%s", l); };
        talk.rng = static_cast<uint32_t>(plat::now_us()) | 1u;
        const bool tl = talk.load(read, {"scripts/talker/response_rules.txt", "scripts/talker/terror_player.txt"});
        char sp[160];
        // v0.63.0 lines.txt says when each sound of a scene comes; scenes.txt is sndconv's older one.
        snprintf(sp, sizeof sp, "%s/scenes/lines.txt", kDataDir);
        plat::FileData sf;
        if (!plat::read_file(sp, &sf)) {
            LOGI("talker: no scenes/lines.txt (run sndconv of 0.63.0): the older scenes.txt");
            snprintf(sp, sizeof sp, "%s/scenes/scenes.txt", kDataDir);
            plat::read_file(sp, &sf);
        }
        if (sf.data) scenes.load(reinterpret_cast<const char*>(sf.data), sf.size);
        sf.release();
        LOGI("talker: %u rules, %u responses, %u scenes in %.0f ms%s", static_cast<unsigned>(talk.rules()),
             static_cast<unsigned>(talk.responses()), static_cast<unsigned>(scenes.count()),
             (plat::now_us() - t0) / 1000.0, tl ? "" : " (none: run sndconv)");
    }
    // v0.63.0 what faces do in those scenes: the tables now, a scene's part when it plays.
    static face::SceneFile face_scenes;
    static plat::FileData face_tables;
    static plat::FileAt face_file;  // v1.0.1 stays open: it was opened again for every line a survivor speaks
    {
        uint8_t head[sizeof(vfacefmt::SceneHeader)];
        face_file.open((std::string(kDataDir) + "/scenes/faces.vfsc").c_str());
        uint32_t n = face_file.read(0, head, sizeof head) ? face::SceneFile::tables_size(head, sizeof head) : 0;
        if (n && (face_tables.data = static_cast<uint8_t*>(memalign(16, n)))) {
            face_tables.size = n;
            if (face_file.read(0, face_tables.data, n)) face_scenes.open(face_tables.data, n);
        }
        LOGI("faces: %s (%u KB of tables)", face_scenes.ok() ? "ready" : "none (no scenes/faces.vfsc: run sndconv)", static_cast<unsigned>(n / 1024));
        bots.set_scenes(&face_scenes);
        l4d1.set_scenes(&face_scenes);
    }
    auto face_scene = [](const std::string& scene, const std::string& sound, face::Scene* out) {
        uint32_t at = 0, n = 0;
        if (!(scene.empty() ? face_scenes.spoken(sound, &at, &n) : face_scenes.scene(scene, &at, &n)) || n > (1u << 20)) return false;
        std::vector<uint8_t> b(n);
        return face_file.read(at, b.data(), n) && face_scenes.parse(b.data(), n, out);
    };
    // v1.1.0 The same beside the game (platform/aside.h), for the lines spoken in play: the scene comes a frame or two
    // later and is taken up where it would be by then.
    struct FaceAsk {
        uint32_t id = 0;
        int speaker = 0;
        bool cast = false;       // every actor its own part; else `sound` alone, by the speaker
        float at = 0;            // where in the scene now
        std::string sound;
        std::vector<int> quiet;  // who was hushed since
    };
    struct FaceRead {
        uint32_t id = 0;
        bool ok = false;
        face::Scene scene;
    };
    static plat::Aside face_reader("face_reader");
    static plat::Mutex face_mu;  // face_got
    static std::vector<FaceRead> face_got;
    static std::vector<FaceAsk> face_asks;
    auto ask_face = [](const std::string& scene, const std::string& sound, FaceAsk a) {
        uint32_t at = 0, n = 0;
        if (!(scene.empty() ? face_scenes.spoken(sound, &at, &n) : face_scenes.scene(scene, &at, &n)) || n > (1u << 20)) return;
        static uint32_t last = 0;
        a.id = ++last;
        a.sound = sound;
        const uint32_t id = a.id;
        face_asks.push_back(std::move(a));
        face_reader.post([id, at, n] {
            FaceRead r;
            r.id = id;
            std::vector<uint8_t> b(n);
            r.ok = face_file.read(at, b.data(), n) && face_scenes.parse(b.data(), n, &r.scene);
            std::lock_guard<plat::Mutex> l(face_mu);
            face_got.push_back(std::move(r));
        });
    };
    // Sound owners ([SDK] a sound replaces the one on its owner's channel): map entities by
    // index, then the player, then the infected by slot. [Ours]
    constexpr int kSndPlayer = 1 << 20, kSndInfected = kSndPlayer + 1;
    static noise::Level s_loud[SurvivorBots::kMax + 1];  // v1.1.0 (game/noise.h) 0 this Vita's survivor, then the others
    auto play_at = [&](const char* name, int owner, const float* pos, const char* gender = nullptr, const char* classname = nullptr) {
        if (!snd_ok) return 0;
        snd::PlayParams p;
        p.entity = owner;
        p.pos = pos;
        p.gender = gender;
        // [Ours] the owners' classes for the mix groups: the survivor is the local player.
        if (owner == kSndPlayer) {
            p.classname = "player";
            p.local_player = true;
        } else if (owner >= kSndInfected) {
            p.classname = "infected";
        }
        if (classname) p.classname = classname;  // v0.59.1: [Bin] a special infected is a player
        return sounds.play(name, p);
    };
    float reload_snd_t = -1;  // seconds into the reload gesture's sounds, -1 = none
    int reload_snd_next = 0;
    int muzzle_fx = 0;      // the latest muzzle flash (moved with the weapon)
    bool dual_left = true;  // v0.50: dual pistols: the last shot was the left gun's
    // v0.50: the muzzle the last shot left ([Data] v_dual_pistolA: muzzle_flash_r and _l).
    auto muzzle_name = [&]() { return vm_dual ? (dual_left ? "muzzle_flash_l" : "muzzle_flash_r") : "muzzle_flash"; };
    int fx_peak = 0;        // most particles alive since the last perf line
    float fx_ms_max = 0;    // slowest particle update since the last perf line
    float fx_draw_ms_max = 0;           // slowest particle draw (CPU side) since the last perf line
    uint32_t fx_drawn_max = 0, fx_draws_max = 0;  // most particles / draw calls in one frame
    weapon::State wstate;  // the weapon in hand's state; stored back into the inventory on a switch
    const weapon::ShoveTuning shove_tune;
    // v1.0.6 the view through a rifle's scope, and the picture of its glass (not in files converted before 1.0.6: then the
    // view narrows, and the crosshair stays).
    static zoom::Sight sight;
    static unsigned scope_tex = 0;
    auto has_glass = [&] { return inv.current().kind && zoom::scope_of(inv.current().kind->cls.c_str()).glass; };
    auto scope_glass = [&] {
        static bool looked = false;
        if (!has_glass()) return false;
        if (!looked) scope_tex = render::acquire_vtex(kDataDir, "vgui/hud/scope_sniper_ul", render::TexFilter::Bilinear);
        looked = true;
        return scope_tex != 0;
    };
    // v0.44: the item in hand's viewmodel ([Data] its script's viewmodel with the survivor's
    // CharacterViewmodelAddon arms), loaded on a switch in place of the last one.
    float melee_last = -10;      // v0.47: the last swing (the combo resets after 1.2 s)
    swing::Swing melee_swing;    // v1.1.0 the swing that is on (game/melee_swing.h)
    float melee_force[3] = {0, 0, 0};
    uint8_t melee_flags = 0;     // blow::Flags of the weapon in hand
    bool melee_broke = false;    // it has struck what can break
    float saw_cuts_until = -1;   // v1.1.0 the chainsaw meets something
    int saw_spray = 0;           // ... its blood (fx)
    int melee_combo = 0;         // v0.47: the next of the script's swings
    auto stash = [&]() {
        if (inv.current().kind) inv.current().state = wstate;
    };
    // v1.0.1 what a thing is shown with in the player's hands.
    struct Hands {
        std::string view, arms;
    };
    auto hands = [&](const items::Kind* k, bool dual, const char* who = nullptr) {  // v1.0.5 `who`: a teammate's
        Hands h{dual && !k->view_dual.empty() ? k->view_dual : k->view, "v_arms_gambler_new"};
        for (const auto& a : k->arms)
            if (strcasecmp(a.first.c_str(), who ? who : survivor_name.c_str()) == 0) h.arms = a.second;
        return h;
    };
    auto equip = [&]() {
        items::Held& h = inv.current();
        const items::Kind* k = h.kind;
        if (!k) return;
        melee_swing = swing::Swing();
        melee_combo = 0;
        sight.end();
        wscript = k->gun;
        const weapon::State keep = h.state;
        wstate = weapon::State();
        wstate.clip = keep.clip;
        wstate.reserve = keep.reserve;
        wstate.dual = keep.dual;
        wstate.upgrade = keep.upgrade;
        wstate.upgrade_left = keep.upgrade_left;
        wstate.laser = keep.laser;
        const Hands with = hands(k, keep.dual);
        const std::string &view = with.view, &arms = with.arms;
        if (shaders_ok && (k != vm_kind || keep.dual != vm_dual || arms != vm_arms)) {
            const uint64_t t0 = plat::now_us();
            if (!vm.init(kDataDir, view.c_str(), arms.c_str(), render::TexFilter::Bilinear) && keep.dual)
                vm.init(kDataDir, k->view.c_str(), arms.c_str(), render::TexFilter::Bilinear);
            vm_kind = k;
            vm_dual = keep.dual;
            vm_arms = arms;
            LOGI("weapon: %s%s in hand (%s, %s) after %.1f ms", k->melee.empty() ? k->cls.c_str() : k->melee.c_str(),
                 keep.dual ? " (dual)" : "", view.c_str(), arms.c_str(), (plat::now_us() - t0) / 1000.f);
        }
        if (vm.active()) {
            // [SDK] reloads last as long as the viewmodel's reload sequences; [Ours] a shotgun's
            // shell-by-shell reload as its start, one loop per shell of a clip, and its end.
            const float r = vm.duration("ACT_VM_RELOAD"), loop = vm.duration("ACT_VM_RELOAD_LOOP"), end = vm.duration("ACT_VM_RELOAD_END");
            if (r > 0) wstate.reload_time = loop > 0 ? r + loop * static_cast<float>(wscript.clip_size) + end : r;
            const float re = vm.duration("ACT_VM_RELOAD_EMPTY");
            wstate.reload_empty_time = re > 0 ? re : wstate.reload_time;
            // v0.47: a shotgun loads shell by shell ([Data] ReloadDuration): its start and end
            // sequences' own lengths around one ReloadDuration per shell.
            if (wscript.reload_duration > 0) {
                if (r > 0) wstate.reload_start_time = r;
                if (end > 0) wstate.reload_end_time = end;
            }
            // [Data] some viewmodels' sequences carry the item in their activities' names (the
            // pills', the throwables' shared library, the carried props').
            const char* suf = k->view == "v_painpills"            ? "_PAINPILLS"
                              : k->cls == "weapon_pipe_bomb"       ? "_PIPEBOMB"
                              : k->slot == items::kThrowable       ? "_MOLOTOV"
                              : k->slot == items::kCarried && k->view != "v_cola" && k->view != "v_gnome" ? "_GASCAN"
                                                                   : "";
            char idle[48], deploy[48];
            snprintf(idle, sizeof idle, "ACT_VM_IDLE%s", suf);
            snprintf(deploy, sizeof deploy, "ACT_VM_DEPLOY%s", suf);
            vm.set_idle(idle);
            if (!vm.play(deploy) && !vm.play("ACT_VM_DEPLOY") && !vm.play("ACT_VM_DRAW") && !vm.play(idle)) vm.play("ACT_VM_IDLE");
        }
        weapon::Events e;
        weapon::deploy(&wstate, wscript, &e);
        if (!k->gun_like()) wstate.clip = keep.clip;
    };
    float item_clock = 0;        // the hand's own clock (melee refire, item use)
    float item_hold = 0;         // a kit applied / a prop delivered so far (s)
    int heal_who = -2;           // v0.50: being healed with the kit: -1 the player, k bot k, -2 nobody
    unsigned heal_voice = 0;     // v0.50: the bandaging sound while it lasts
    float item_use_left = -1;    // pills taken: the use sequence still playing
    float melee_next = 0;
    bool item_was_down = false;
    int item_target = -1;        // the point_prop_use_target being filled
    std::vector<carry::Target> use_targets;  // the map's point_prop_use_target entities
    std::vector<int> use_targets_director;  // v0.51.5: its info_director entities (OnTeamScored)
    float throw_left = -1;       // a throwable leaving the hand: the throw sequence still playing
    bool pin_pulled = false;     // a throwable held ready (fire held)
    float chainsaw_fuel_t = 0;   // seconds of running since the last unit of fuel
    int chainsaw_voice = 0;
    // v0.44: fires, blasts and the effects that follow thrown things.
    static fire::Inferno infernos[4];
    static int fire_fx[4], fire_shown[4];  // v0.66.2 each one's effect, a control point a piece, and how many it has
    static fire::MapGround fire_ground;
    uint32_t fire_seed = 0x1234567u;
    // A molotov's wick; v1.1.0 [Bin] client.dll 0x10305220 a pipe bomb's fuse and its one light, whoever threw it: where the
    // model has the place for them ("fuse", "pipebomb_light"), gone with the bomb.
    struct FollowFx {
        int item;
        int fx[2];
        const char* at[2];
    };
    std::vector<FollowFx> follow_fx;
    struct Whine {
        int item;     // the pickup
        float left;   // seconds to the blast
    };
    std::vector<Whine> whines;        // shot oxygen tanks, hissing before they go off
    std::vector<int> going_off;       // v0.65.0 explosive props out of health (set_off)
    // Infected that the map's own entities brought in: info_zombie_spawn's (`told`: its OnStartled is out,
    // or it is no Witch) and v0.66.0 commentary_zombie_spawner's, until they die.
    struct MapWitch {
        int spawner;
        uint32_t uid;
        bool told;
    };
    static std::vector<MapWitch> map_witches;
    struct MapSpawn {
        int spawner;
        uint32_t uid;
    };
    static std::vector<MapSpawn> map_spawns;
    // v0.66.0 [Bin] (0x1028afb0) The Sacrifice's finale: lost with nobody left who is steered by a person, or
    // fewer than two alive, until one of them has saved the others.
    struct Sacrifice {
        bool on = false, won = false, lost = false;
        float since = 0;  // seconds since it was lost
    };
    static Sacrifice sacrifice;
    static std::vector<ent::DirectorCommand> concepts_asked;  // v0.66.0 FireConceptToAny, for run_talk
    struct SceneCast {  // v0.66.0 who has a part in a scene of the map
        int scene;
        std::vector<int> actors;
    };
    static std::vector<SceneCast> scene_casts;
    bool body_fx_reset = false;       // v0.45: drop the effects on bodies (a new round)
    std::vector<Pickups::Event> pk_events;
    unsigned broken_extra = 0;  // broken by blasts (added to the shooting stats' count)
    // v0.62.8 the map's mounted guns, and the one you hold (-1 none).
    static constexpr int kMaxGuns = 8;
    bool test_look = false;  // (the test display's put=A)
    float test_look_at[2] = {0, 0}, test_box[3] = {0, 0, 0};
    static mgun::Gun mguns[kMaxGuns];
    static int gun_count = 0, mounted = -1, mount_shots = 0;
    // v1.0.1 [Bin client.dll 0x10301cc0, 0x10301aa0, 0x10301b50] a minigun has one muzzle effect and one for its casings:
    // they begin when it begins to shoot, go with it, and stop when it stops. Neither ever ends by itself. (Each shot
    // began new ones, and they stayed: after 28 shots 3,700 particles in every frame until the chapter was over.)
    struct GunFx {
        int muzzle = 0, casings = 0, smoke = 0;
        float left = 0;  // another player's: seconds since a shot of theirs was heard, counted down
        mgun::Show show;               // v1.1.0
        mgun::Hum hum = mgun::Hum::None;
        int voice = 0;                 // the one sound it makes
    };
    static GunFx gun_fx[kMaxGuns];
    static float mounted_for = 0;
    static float mount_way[2] = {0, 0};  // v1.1.0 where the minigun pointed as it last fired (yaw, pitch)
    auto fx_at = [&](const char* name, const float pos[3]) {
        if (!fx_ok) return 0;
        particles::ControlPoint cp;
        memcpy(cp.pos, pos, sizeof cp.pos);
        return fx.start(name, cp);
    };
    // v1.1.0 [Bin] client.dll 0x102f4e10, 0x10016190 (cl_tracers 1): every bullet draws its way, from the muzzle to where it
    // ended; `rounds` 1 incendiary, 2 explosive. And 0x102f35b0 what those two do there besides (`met`: 1 the world or a
    // thing, 2 somebody).
    auto tracer = [&](const float from[3], const float to[3], int rounds) {
        if (!fx_ok) return;
        particles::ControlPoint cp[2];
        memcpy(cp[0].pos, from, sizeof cp[0].pos);
        memcpy(cp[1].pos, to, sizeof cp[1].pos);
        fx.start(rounds == 1 ? "weapon_tracers_incendiary" : rounds == 2 ? "weapon_tracers_explosive" : "weapon_tracers", cp, 2);
    };
    auto round_lands = [&](const float at[3], const float normal[3], int rounds, int met, bool buckshot) {
        if (!fx_ok || !rounds || !met) return;
        particles::ControlPoint cp;
        memcpy(cp.pos, at, sizeof cp.pos);
        float* const f = cp.axis[0];
        float* const l = cp.axis[1];
        float* const u = cp.axis[2];
        memcpy(f, normal, sizeof cp.axis[0]);
        const float flat = sqrtf(f[0] * f[0] + f[1] * f[1]);
        l[0] = flat > 1e-4f ? -f[1] / flat : 0.f, l[1] = flat > 1e-4f ? f[0] / flat : 1.f, l[2] = 0.f;
        u[0] = f[1] * l[2] - f[2] * l[1], u[1] = f[2] * l[0] - f[0] * l[2], u[2] = f[0] * l[1] - f[1] * l[0];
        fx.start(rounds == 1 ? "impact_incendiary_generic" : met == 1 ? "impact_explosive_ammo_world"
                             : buckshot ? "impact_explosive_ammo_large" : "impact_explosive_ammo_small", cp);
    };
    // v0.66.2 the effect of a spreading fire or acid follows its pieces; `ignite`: a fire's are heard.
    auto spread_fx = [&](const char* name, const fire::Inferno& of, int* id, int* shown, bool ignite) {
        for (int k = *shown; k < of.count(); ++k) {
            particles::ControlPoint cp;
            memcpy(cp.pos, of.flame(k).pos, sizeof cp.pos);
            if (fx_ok && k == 0) *id = fx.start(name, cp);
            else if (fx_ok && *id) fx.move(*id, k, cp);
            if (ignite) play_at("Inferno.Fire.Ignite", -1, cp.pos);
        }
        *shown = of.count();
    };
    weapon::Events wev;
    float shot_pitch = 0, shot_yaw = 0;  // the aim the shots leave along (before their own kick)
    uint32_t shot_rng = 0x9e3779b9u;
    unsigned shots_fired = 0, shots_hit = 0, headshots = 0, shoved = 0, broken = 0;
    float rag_ms_max = 0;  // task 19b: slowest frame of ragdoll stepping since the last perf line
    int rag_awake_max = 0;

    MapList maps;
    std::vector<move::Ladder> ladders;  // this map's
    // The AI Director paces the common infected (game/director.h). The basic spawner (task
    // 0.35.0: keep about 20 nearby) stays as the fallback: SELECT+LEFT switches, and the game
    // falls back by itself if the frame rate stays under 25 fps for 10 s while directing.
    director::Director dir;
    bool use_director = true;
    bool map_progress_reset = true;  // a new map: the survivor's progress starts again
    bool left_start = false;         // v0.43.2: out of the starting safe area yet
    scan_maps(maps);
    int map_idx = 0;
    for (int i = 0; i < maps.count; ++i)
        if (strcmp(maps.names[i], "c1m1_rooftop") == 0) map_idx = i;
    LoadedMap map;
    rcam::Camera cam;
    // v0.47: a map's intro ([Data] c1m1: info_director OnGameplayStart -> relay_intro_start):
    // each survivor's view goes through a point_viewcontrol_survivor (SetViewControl) riding an
    // animated prop's attachment (SetParentAttachment: ghostanim_intro "Attachment_1", playing
    // c1m1_intro beside the rescue helicopter's c1m1_intro_chopper), with that camera's "fov"
    // (35). StartMovement then carries the view into the survivor's eyes; the survivors are held
    // in place from ForceSurvivorPositions to ReleaseSurvivorPositions.
    struct Intro {
        int camera = -1;              // the camera entity the player sees through
        int parent = -1;              // the animated prop it rides
        std::string attachment;
        bool held = false;            // ForceSurvivorPositions .. ReleaseSurvivorPositions
        bool moving = false;          // StartMovement: into the eyes
        float move_t = 0, cam_fov = 90.f, fov = 90.f;
        float from[3] = {0, 0, 0}, from_yaw = 0, from_pitch = 0;
        float age = 0;                // [Ours] an intro whose StartMovement never comes ends after 30 s
        bool active() const { return camera >= 0; }
    } intro;
    struct CamParent {
        int parent = -1;
        std::string attachment;
    };
    std::map<int, CamParent> cam_parents;  // camera entity -> the prop and attachment it rides
    coll::World collision;
    // v0.66.2 what particles are put on: the map, and its water when they ask for it ([Bin] mask 0x600400b, + 0x30).
    fx.set_world([](void* ctx, const float a[3], const float b[3], bool water, float n[3]) {
        const float zero[3] = {0, 0, 0};
        coll::Trace t;
        static_cast<const coll::World*>(ctx)->trace(a, b, zero, zero, vmapfmt::MASK_SOLID | (water ? vmapfmt::CONTENTS_WATER : 0u), &t);
        if (n) memcpy(n, t.normal, sizeof t.normal);
        return t.start_solid ? 0.f : t.fraction;
    }, &collision);
    // v0.65.0 footsteps (game/footsteps.h). [SDK] CGameMovement::CheckWater's level: in water at
    // the feet (1), at the middle of the hull (2), at the eyes (3).
    auto water_level = [&](const float pos[3], float height, float eye_z) {
        auto wet = [&](float z) {
            const float p[3] = {pos[0], pos[1], pos[2] + z}, o[3] = {0, 0, 0};
            coll::Trace t;
            collision.trace(p, p, o, o, vmapfmt::CONTENTS_WATER, &t);
            return t.start_solid || (t.fraction < 1.f && (t.contents & vmapfmt::CONTENTS_WATER));
        };
        if (!wet(1.f)) return 0;
        if (!wet(height * 0.5f)) return 1;
        return wet(eye_z) ? 3 : 2;
    };
    struct Walk {
        const char* cls;        // steps::class_name
        const char* classname;  // the mix groups' class (null: by owner)
        int owner;
        bool ladder, left, forced, nextbot;
        float height, eye_z, run_speed;
    };
    // One footstep of a walker standing at `pos`: its surface under the feet (a line 64 units
    // down), its sound at the feet.
    auto foot_step = [&](const Walk& w, const float pos[3], const float vel[3], steps::Timer& timer) {
        if (!snd_ok || !decals_ok) return;
        const vsurffmt::View& sv = decals.surfaces();
        if (sv.version < 2) return;  // maps converted before 0.65.0 have no footstep surfaces
        const double now = static_cast<double>(plat::now_us()) / 1e6;
        if (!timer.due(now, w.forced)) return;
        steps::Step s;
        s.left = w.left;
        s.forced = w.forced;
        s.nextbot = w.nextbot;
        s.ladder = w.ladder;
        s.run_speed = w.run_speed;
        memcpy(s.vel, vel, sizeof s.vel);
        s.water = w.ladder ? 0 : water_level(pos, w.height, w.eye_z);
        int plane = -1;
        if (!w.ladder && s.water == 0) {
            const float a[3] = {pos[0], pos[1], pos[2] + 1.f}, b[3] = {pos[0], pos[1], pos[2] - 64.f}, o[3] = {0, 0, 0};
            coll::Trace t;
            collision.trace(a, b, o, o, vmapfmt::MASK_SOLID, &t);
            if (t.start_solid || t.fraction >= 1.f) return;
            plane = t.plane;
        }
        char nm[2][128];
        if (!steps::names(sv, s, w.cls, steps::surface(sv, s, plane), nm)) return;
        timer.start(now);
        const char* name = nm[0][0] && sounds.known(nm[0]) ? nm[0] : nm[1][0] && sounds.known(nm[1]) ? nm[1] : nullptr;
        if (name) play_at(name, w.owner, pos, nullptr, w.classname);
    };
    constexpr int kSndBodies = 1 << 21;  // the other survivors' bodies (their CHAN_BODY steps)
    static steps::Timer s_feet[2][SurvivorBots::kPlayerBody + 1];
    static bool s_grounded[2][SurvivorBots::kPlayerBody + 1] = {};
    static bool s_ground_seen[2][SurvivorBots::kPlayerBody + 1] = {};
    // The steps of one set of survivors (0 the team, 1 the L4D1 survivors): their animations'
    // events on the ground, and one when they land ([Est] a jump in water splashes too).
    auto survivor_steps = [&](SurvivorBots& set, int k, const player::Player& pl) {
        auto one = [&](int body, const player::Player& p, bool left, bool forced) {
            if (k == 0 && (forced || !p.mv.ducked)) s_loud[body == SurvivorBots::kPlayerBody ? 0 : body + 1].make();
            Walk w;
            w.cls = "Survivor";
            w.classname = nullptr;
            w.owner = body == SurvivorBots::kPlayerBody ? kSndPlayer : kSndBodies + k * 64 + body;
            w.ladder = p.mv.ladder >= 0;
            w.left = left;
            w.forced = forced;
            w.nextbot = false;
            w.height = move::hull_height(p.mv, p.mp);
            w.eye_z = p.mv.ducked ? p.mp.duck_eye_height : p.mp.eye_height;
            w.run_speed = steps::kRunSpeed;
            foot_step(w, p.mv.pos, p.mv.vel, s_feet[k][body]);
        };
        for (const SurvivorBots::Foot& f : set.feet()) {
            const player::Player& p = f.body == SurvivorBots::kPlayerBody ? pl : set.body(f.body);
            if (p.life == player::Life::Alive && (p.mv.on_ground || p.mv.ladder >= 0)) one(f.body, p, f.left, false);
        }
        set.clear_feet();
        for (int b = 0; b <= SurvivorBots::kPlayerBody; ++b) {
            if (b < SurvivorBots::kPlayerBody && b >= set.count()) continue;
            if (b == SurvivorBots::kPlayerBody && k != 0) continue;
            const player::Player& p = b == SurvivorBots::kPlayerBody ? pl : set.body(b);
            const bool on = p.mv.on_ground, was_on = s_grounded[k][b];
            if (s_ground_seen[k][b] && p.life == player::Life::Alive && on != was_on) {
                if (on) one(b, p, true, true);  // [Bin] the landing
                else if (p.mv.vel[2] > 0 && water_level(p.mv.pos, 72.f, 62.f) > 0) one(b, p, true, true);
            }
            s_grounded[k][b] = on;
            s_ground_seen[k][b] = true;
        }
    };
    // 0.55.11: pixel visibility's answer for a point without a hardware query ([SDK]
    // GlowSightDistance's trace: MASK_OPAQUE and debris; only the world and physics objects
    // block it, not characters).
    pixel_vis.set_sight(
        [](const float a[3], const float b[3], void* u) {
            return static_cast<const coll::World*>(u)->clear(a, b, vmapfmt::CONTENTS_SOLID | vmapfmt::CONTENTS_MOVEABLE | 0x80u /* OPAQUE */ | 0x4000000u /* DEBRIS */);
        },
        &collision);
    map.light.set_world(&collision);  // v0.66.4
    map.lamps.init(&chars.jobs());
    world.set_jobs(&chars.jobs());  // v1.1.0
    fx_renderer.set_jobs(&chars.jobs());
    const auto on_all_cores = [](void* jobs, int n, void (*fn)(void*, int, int), void* arg) { static_cast<plat::Jobs*>(jobs)->parallel_for(n, fn, arg); };
    fx.set_parallel(on_all_cores, &chars.jobs());
    pixel_vis.set_parallel(on_all_cores, &chars.jobs());
    // v0.50.2: a decal clipped to the face of the brush the trace hit.
    auto place_decal = [&](int g, const coll::Trace& t, float roll) {
        static float clip[64][4];
        uint32_t pc = 0;
        const vmapfmt::Plane* bp = collision.brush_planes(t.brush, &pc);
        int nc = 0;
        for (uint32_t k = 0; k < pc && nc < 64; ++k, ++nc) {
            clip[nc][0] = bp[k].n[0];
            clip[nc][1] = bp[k].n[1];
            clip[nc][2] = bp[k].n[2];
            clip[nc][3] = bp[k].d;
        }
        decals.add(g, t.end, t.normal, roll, &decal_rng, clip, nc);
    };
    // v1.1.0 The blood of hits (game/blow.h, InfectedCrowd::struck): whoever dealt them.
    auto draw_bleeds = [&](const blow::Bleed* b, int n) {
        const float eye[3] = {cam.pos.x, cam.pos.y, cam.pos.z}, zero[3] = {0, 0, 0};
        static int blood_group = -2;
        if (blood_group == -2) blood_group = decals_ok ? decals.group("Blood") : -1;
        auto roll = [&]() { return decal_rng = decal_rng * 1664525u + 1013904223u; };
        for (int i = 0; i < n; ++i) {
            const blow::Bleed& e = b[i];
            const float lo[3] = {e.at[0] - 48.f, e.at[1] - 48.f, e.at[2] - 48.f}, hi[3] = {e.at[0] + 48.f, e.at[1] + 48.f, e.at[2] + 48.f};
            const bool here = world.box_in_pvs(eye, lo, hi);  // what is behind walls bleeds unseen
            if (e.by == -1 && !e.own) {  // v1.1.0 [Bin] server.dll 0x103c5302, 0x103ebd02, 0x103cb2f0: on the picture of who struck
                const float d[3] = {e.at[0] - eye[0], e.at[1] - eye[1], e.at[2] - eye[2]};
                if (e.kind == blow::Kind::Bullet) splats.near_hit(sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]));
                if (e.kind == blow::Kind::Swing) splats.add(e.dir[0] != 0 || e.dir[1] != 0 || e.dir[2] != 0 ? splatter::Kind::Slash : splatter::Kind::Club, 1);
                if (e.kind == blow::Kind::Saw) splats.sawed(static_cast<float>(roll() >> 8) / 16777216.f);
            }
            if (e.kind != blow::Kind::None && !e.own) {
                // v0.50.1 [SDK] TraceBleed: blood on the world behind the hit, up to 172 units along it; each trace that
                // reaches the world leaves a "Blood" decal.
                for (int c = 0; c < e.stains && blood_group >= 0; ++c) {
                    float to[3];
                    for (int k = 0; k < 3; ++k) to[k] = e.at[k] + (e.dir[k] + blow::noise(e.stains) * (static_cast<float>(roll() >> 8) / 8388608.f - 1.f)) * 172.f;
                    coll::Trace t;
                    collision.trace(e.at, to, zero, zero, vmapfmt::MASK_SHOT, &t);
                    if (t.fraction < 1.f && !t.start_solid && t.model < 0) place_decal(blood_group, t, static_cast<float>(roll() % 360u));
                }
                bool heard = false;  // one sound for each infected a frame: a shell's pellets are one
                for (int j = 0; j < i && !heard; ++j) heard = b[j].uid == e.uid && b[j].kind == e.kind && !b[j].own;
                if (!heard && e.kind == blow::Kind::Bullet) play_at("Zombie.BulletImpact", -1, e.at);
                // v1.1.0 [Bin] 0x1040678f, 0x104034f4: a club or a blade by where it lands.
                if (!heard && e.kind == blow::Kind::Swing && e.group >= 1 && e.group <= 7)
                    play_at(e.group == 1 ? "Melee.HitHead" : e.group <= 3 ? "Melee.HitBody" : "Melee.HitLimb", -1, e.at);
                if (fx_ok && here) {
                    // [Bin] 0x103fee00: blood_impact_infected_01 where it was hit (_shotgun for buckshot), its angles
                    // VectorAngles(-dir): no direction looks straight down.
                    particles::ControlPoint cp;
                    memcpy(cp.pos, e.at, sizeof cp.pos);
                    float* const f = cp.axis[0];
                    float* const l = cp.axis[1];
                    float* const u = cp.axis[2];
                    for (int k = 0; k < 3; ++k) f[k] = -e.dir[k];
                    const float flat = sqrtf(f[0] * f[0] + f[1] * f[1]);
                    if (flat < 1e-3f && fabsf(f[2]) < 1e-3f) f[2] = -1.f;
                    l[0] = flat < 1e-3f ? 0.f : -f[1] / flat, l[1] = flat < 1e-3f ? 1.f : f[0] / flat, l[2] = 0;
                    u[0] = f[1] * l[2] - f[2] * l[1], u[1] = f[2] * l[0] - f[0] * l[2], u[2] = f[0] * l[1] - f[1] * l[0];
                    if (!e.buckshot || !fx.start("blood_impact_infected_01_shotgun", cp)) fx.start("blood_impact_infected_01", cp);
                }
            }
            if (e.burst && fx_ok && here) {  // [Bin] pointing straight down
                particles::ControlPoint cp;
                memcpy(cp.pos, e.at, sizeof cp.pos);
                const float down[3][3] = {{0, 0, -1}, {0, 1, 0}, {1, 0, 0}};
                memcpy(cp.axis, down, sizeof down);
                fx.start("blood_impact_headshot_01", cp);
            }
        }
    };
    // Task 24: the map's entities (scripting: buttons, doors, the elevator, triggers).
    static ent::System ents;
    static demo::PhysicsFeed physics;  // v1.1.0 (app/physics_feed.h)
    static demo::RopeFeed s_ropes;  // v1.1.0 (app/rope_feed.h)
    chars.magnet = [&](const float mid[3], float force[3]) { return ents.ragdoll_magnet(mid, force); };  // v1.1.0
    if (shaders_ok && !s_ropes.init(kScreenW)) LOGI("ropes: unavailable (a program did not build)");
    // This map's ladders, and what the nav mesh makes of them. Again (not `fresh`) when one that belongs to an
    // entity has moved, appeared or gone: c11m2's crane lowers one, c8m3's lift has one once it is up.
    struct LadderNow { uint32_t brush; bool there; float mn[3]; };  // there: solid, and at rest
    std::vector<LadderNow> ladders_now, ladders_seen;               // as linked, as last looked at
    float ladders_look = 0;
    auto entity_ladders = [&](std::vector<LadderNow>* out) {
        out->clear();
        for (const uint32_t b : collision.ladder_brushes()) {
            const int m = collision.brush_model(b);
            if (m < 0 || collision.any_side_for_infected(b)) continue;
            LadderNow l{b, collision.model_solid(static_cast<uint32_t>(m)), {0, 0, 0}};
            float mx[3];
            collision.brush_bounds(b, l.mn, mx);
            out->push_back(l);
        }
    };
    auto link_ladders = [&](bool fresh) {
        // [Data] func_simpleladder: a brush volume with its outward normal ("normal.x/y/z") and
        // the team that may climb it. Only 0 and 2 occur in the campaigns; the many team 2
        // ladders on each map stand behind player clips (on c2m1, 12 of 14 tall ones), so 2 is
        // the infected's and the survivor climbs team 0 (any) [Obs]. v0.62.8 [Bin] a normal that
        // points up is a ladder climbed from any side (move::ladder_face); before, those were left out.
        ladders.clear();
        for (uint32_t m = 0; m < map.view.header->brush_models.count; ++m) {
            const int e = static_cast<int>(map.view.brush_models[m].entity);
            if (!ents.is_class(e, "func_simpleladder")) continue;
            const std::string team = ents.value(e, "team");
            move::Ladder L;
            L.model = m;
            L.normal[0] = static_cast<float>(atof(ents.value(e, "normal.x").c_str()));
            L.normal[1] = static_cast<float>(atof(ents.value(e, "normal.y").c_str()));
            L.normal[2] = static_cast<float>(atof(ents.value(e, "normal.z").c_str()));
            const float len = sqrtf(L.normal[0] * L.normal[0] + L.normal[1] * L.normal[1] + L.normal[2] * L.normal[2]);
            if (len < 1e-3f) continue;
            L.theirs = (collision.model_contents(m) & vmapfmt::CONTENTS_LADDER) != 0;  // v1.1.0
            L.climb = L.theirs && (team.empty() || team == "0");
            for (float& c : L.normal) c = fabsf(c / len) > 0.9999f ? (c > 0 ? 1.f : -1.f) : c / len;
            ladders.push_back(L);
        }
        // v0.66.0 [Bin] 0x102d2f00: any other brush made to be climbed, of the world or of an entity. Behind
        // them those the mesh leaves out: with a side for the infected, or not there now.
        size_t linked = ladders.size();
        if (fresh) {
            entity_ladders(&ladders_now);
            ladders_seen = ladders_now;
        }
        auto there = [&](uint32_t b) {
            for (const LadderNow& l : ladders_now)
                if (l.brush == b) return l.there;
            return collision.brush_model(b) < 0;
        };
        for (int part = 0; part < 2; ++part) {
            for (const uint32_t b : collision.ladder_brushes()) {
                if ((!collision.any_side_for_infected(b) && there(b)) != (part == 0)) continue;
                move::Ladder L;
                L.brush = static_cast<int>(b);
                L.normal[0] = L.normal[1] = 0;
                L.normal[2] = 1;
                ladders.push_back(L);
            }
            if (part == 0) linked = ladders.size();
        }
        // v0.62.8 the survivor bots' ways up and down them
        std::vector<navm::NavMesh::Ladder> nl(linked);  // (the same numbering)
        for (size_t i = 0; i < linked; ++i) {
            move::ladder_bounds(collision, ladders[i], nl[i].mn, nl[i].mx);
            memcpy(nl[i].normal, ladders[i].normal, sizeof nl[i].normal);
            nl[i].usable = ladders[i].climb;
        }
        map.nav.set_ladders(nl.data(), static_cast<int>(nl.size()), [&](const float a[3], const float b[3]) {
            const float lo[3] = {-16.f, -16.f, 0.f}, hi[3] = {16.f, 16.f, 71.f};
            coll::Trace tr;
            collision.trace(a, b, lo, hi, vmapfmt::MASK_PLAYERSOLID, &tr);
            return !tr.start_solid && tr.fraction >= 1.f;
        });
        LOGI("ladders: %u (%u brushes that are not func_simpleladders, %u of them for survivors now), %u links join nav areas (%u ladders in the nav file)%s",
             static_cast<unsigned>(ladders.size()), static_cast<unsigned>(collision.ladder_brushes().size()),
             static_cast<unsigned>(std::count_if(ladders.begin(), ladders.begin() + static_cast<long>(linked), [](const move::Ladder& l) { return l.brush >= 0; })),
             static_cast<unsigned>(map.nav.ladder_links().size()), static_cast<unsigned>(map.nav.view_ladders()), fresh ? "" : ", again");
    };
    auto watch_ladders = [&]() {
        std::vector<LadderNow> now;
        entity_ladders(&now);
        auto same = [](const LadderNow& a, const LadderNow& b) {
            return a.brush == b.brush && fabsf(a.mn[0] - b.mn[0]) + fabsf(a.mn[1] - b.mn[1]) + fabsf(a.mn[2] - b.mn[2]) < 0.5f;
        };
        const std::vector<LadderNow> before = ladders_seen;
        ladders_seen = now;
        bool changed = now.size() != ladders_now.size();
        for (size_t i = 0; i < now.size(); ++i) {
            now[i].there = now[i].there && i < before.size() && same(before[i], now[i]);
            changed = changed || i >= ladders_now.size() || now[i].there != ladders_now[i].there || (now[i].there && !same(now[i], ladders_now[i]));
        }
        if (!changed) return;
        ladders_now = now;
        link_ladders(false);
        bots.new_way();
    };
    // v0.52: the game's own VScripts (game/vscript.h), from the converted scripts/vscripts:
    // the game's search order ([Data] gameinfo.txt: update, the DLC folders, left4dead2), then
    // a flat scripts/vscripts.
    static vscript::Host scripts;
    // Off: info_director's script inputs go to our hand-written versions (director_scripts.cpp)
    // as before v0.52.
    static constexpr bool kUseGameScripts = true;
    // v0.53.2: what the game scripts' Director.* calls read (set each tick by the director's update).
    static director::Director* s_dir = &dir;
    static int s_living = 0;
    static float s_flow = 0, s_speed = 0;
    // v0.57.1 [Bin] Director.L4D1SurvivorGiveItem() ("Let the L4D1 survivors know that now is a
    // good time to give the players an item"): a flag an L4D1 survivor takes (server.dll
    // 0x1025cf00 / 0x1025cf10), then SurvivorAttractAndGiveItem.
    static bool s_l4d1_give = false;
    struct L4D1Give {
        int giver = -1;                       // the L4D1 survivor giving, or -1
        const items::Kind* kind = nullptr;    // what it gives
        float attract_left = 0;               // SurvivorAttractForItemGive's timeout
        float talk_in = 0;                    // its next call
        int recipient = -100;                 // SurvivorGiveItem's: a speaker id, -100 none
        float throw_in = -1;                  // SurvivorGiveItem's wait (-1: still attracting)
        bool limited_left = true;             // the chainsaw / M60 not handed out yet
    };
    static L4D1Give s_give;
    static bool s_combat = false;
    static bool s_stage_began = false;
    static std::function<void()> s_refresh_options;  // v0.56.1
    static int s_finale_state = 0;  // v0.56.1: the game's FINALE_* state last set (finale music)
    // v0.65.0 doors, windows and whatever else the infected run into (game/obstacle.h).
    static ent::System* s_ents = &ents;
    static auto* const s_play_at = &play_at;
    chars.obstacle = [](int m, obst::By by, obst::Obstacle* o) { return s_ents->obstacle(m, by, o); };
    chars.thing = [](int m) {  // v0.66.6 the same for the commons' way
        bpath::Thing t;
        s_ents->way_thing(m, &t);
        return t;
    };
    chars.blow = [](int m, obst::Striker who, int count, const float from[3], uint32_t uid) {
        s_ents->set_pusher(ent::infected_entity(uid));  // v1.1.0
        for (int i = 0; i < count; ++i) {
            const char* sound = "";
            const bool broke = s_ents->blow(m, who, from, &sound);
            if (*sound) (*s_play_at)(sound, -1, from);
            if (broke) {
                LOGI("broken by the infected (%d): model %d", static_cast<int>(who), m);
                break;
            }
        }
    };
    // v1.0.6 what a Tank's rock asks the map (game/rock.h).
    static const coll::World* s_world = &collision;
    static auto* const s_decals = &decals;
    chars.ground_under = [](const float feet[3]) {
        const float a[3] = {feet[0], feet[1], feet[2] + 1.f}, b[3] = {feet[0], feet[1], feet[2] - 64.f}, o[3] = {0, 0, 0};
        coll::Trace t;
        s_world->trace(a, b, o, o, vmapfmt::MASK_SOLID, &t);
        return static_cast<char>(t.start_solid || t.fraction >= 1.f ? 0 : s_decals->material(t.plane));
    };
    chars.door_near = [](const float at[3], float range) { return s_ents->shut_door_near(at, range); };
    chars.rock_on = [](int model, const float at[3]) {
        const int e = s_ents->model_entity(model);
        return e >= 0 && s_ents->damage_by_tank(e, rock::kThing, ent::System::kDmgClub, at);
    };
    // v0.53.6: a game event with integer fields, e.g. script_event("revive_success", "userid", 1, "subject", 3).
    // v0.60.0 the campaign's statistics (game/campaign_stats.h), kept by character.
    static cstats::Campaign campaign_stats;
    static auto uid_character = [](int uid) -> const char* {
        if (uid == 1) return survivor_name.c_str();
        return uid >= 2 && uid - 2 < bots.count() ? bots.name(uid - 2) : nullptr;
    };
    static auto stat_add = [](const char* character, cstats::Stat st, int n = 1) {
        if (character && *character) campaign_stats.add(character, st, n);
    };
    static demo::HintFeed* s_hints = nullptr;  // set below, once it is made
    static player::Player* s_hint_self = nullptr;
    static demo::RoundPlay rounds;  // v1.1.0 (app/round_play.h; set up below)
    static demo::PlayInfected s_pz;  // v1.1.0 (app/play_infected.h)
    static demo::ScoreTable s_score;  // v1.1.0
    static render::TeamMarks s_marks;  // v1.1.0 what the infected alone see on the walls
    if (shaders_ok && !s_marks.init()) LOGI("climbing marks: unavailable (a program did not build)");
    static auto script_event = [](const char* name, const char* k1 = nullptr, int v1 = 0, const char* k2 = nullptr, int v2 = 0, const char* k3 = nullptr, int v3 = 0) {
        // v0.66.0 [Bin] the picture after pills and after being healed ("subject": who got it).
        if (k2 && !strcmp(k2, "subject") && v2 == 1) {
            if (!strcmp(name, "pills_used")) screen_fx.pills();
            else if (!strcmp(name, "heal_success")) screen_fx.healed();
        }
        // v0.60.0 the events the stats count ([Data] the highlights' descriptions: "Revived the
        // most teammates", "Healed the most teammates", "First aid kits used", ...).
        if (k1 && !strcmp(k1, "userid")) {
            const char* who = uid_character(v1);
            const bool other = k2 && !strcmp(k2, "subject") && v2 != v1;
            if (!strcmp(name, "revive_success") && other) stat_add(who, cstats::Saves);
            else if (!strcmp(name, "heal_success")) {
                stat_add(who, cstats::MedkitsUsed);
                if (other) stat_add(who, cstats::HealOther);
            } else if (!strcmp(name, "defibrillator_used")) stat_add(who, cstats::DefibsUsed), rounds.defib_used();
            else if (!strcmp(name, "player_incapacitated")) stat_add(who, cstats::Incaps);
            else if (!strcmp(name, "player_death")) stat_add(who, cstats::Deaths);
        }
        {  // v0.63.0 and the hints: player fields by userid
            instr::Event he(name);
            auto field = [&](const char* k, int v) {
                const bool pid = !strcmp(k, "userid") || !strcmp(k, "subject") || !strcmp(k, "victim") || !strcmp(k, "attacker") || !strcmp(k, "guilty") || !strcmp(k, "giver") || !strcmp(k, "rescuer");
                he.set(k, pid ? demo::HintFeed::player(v) : v);
            };
            if (k1) field(k1, v1);
            if (k2) field(k2, v2);
            if (k3) field(k3, v3);
            if (!strcmp(name, "revive_success") && k2) {
                const player::Player* sp = v2 == 1 ? s_hint_self : v2 - 2 < bots.count() ? &bots.body(v2 - 2) : nullptr;
                he.set("lastlife", sp && player::last_life(*sp)).set("ledge_hang", sp && sp->hang.was);
            }
            // The feed itself sees these: down, dead, taken, a Tank (HintFeed::watch_survivor).
            if (strcmp(name, "player_incapacitated") && strcmp(name, "player_death") && strcmp(name, "item_pickup") && strcmp(name, "tank_spawn") &&
                strncmp(name, "player_ledge_", 13))
                s_hints->fire(he);
        }
        if (!kUseGameScripts || !scripts.ready()) return;
        if (k2 && !k3 && !strcmp(name, "revive_success")) {  // v1.0.6 [Data] the scripts ask whether it was over an edge
            const player::Player* sp = v2 == 1 ? s_hint_self : v2 - 2 < bots.count() ? &bots.body(v2 - 2) : nullptr;
            k3 = "ledge_hang", v3 = sp && sp->hang.was;
        }
        char b[160] = "{}";
        if (k1 && k2 && k3) snprintf(b, sizeof b, "{ %s = %d, %s = %d, %s = %d }", k1, v1, k2, v2, k3, v3);
        else if (k1 && k2) snprintf(b, sizeof b, "{ %s = %d, %s = %d }", k1, v1, k2, v2);
        else if (k1) snprintf(b, sizeof b, "{ %s = %d }", k1, v1);
        scripts.fire_event(name, b);
    };
    // v0.53.6: the survivors as script players (userid 1 the player, 2.. the bots).
    static player::Player* s_pl = nullptr;
    static std::string* s_survivor_name = &survivor_name;
    static uint32_t s_came_dead = 0;  // v1.0.6 while player_transitioned is told: who had died in the last chapter (a bit each)
    static auto script_player = [](int uid) -> player::Player* { return uid == 1 ? s_pl : uid >= 2 && uid - 2 < bots.count() ? &bots.body(uid - 2) : nullptr; };
    scripts.player_query = [](int uid, const char* what, float out[3]) -> float {
        const player::Player* p = script_player(uid);
        if (!p) return 0;
        // v1.0.6 [SDK] m_lifeState, and what a survivor's health is made of.
        if (!strcmp(what, "life")) return p->life == player::Life::Dead || (s_came_dead >> (uid - 1) & 1u) ? 2.f : 0.f;
        if (!strcmp(what, "temp")) return p->temp_health;
        if (!strcmp(what, "revived")) return static_cast<float>(p->incap_count);
        if (!strcmp(what, "third")) return p->third || player::last_life(*p) ? 1.f : 0.f;
        if (!strcmp(what, "fading")) return p->fading ? 1.f : 0.f;
        if (!strcmp(what, "valid")) return 1;
        if (!strcmp(what, "health")) return p->life == player::Life::Incapacitated ? p->incap_health : p->health;
        if (!strcmp(what, "dead")) return p->life == player::Life::Dead ? 1.f : 0.f;
        if (!strcmp(what, "incap")) return p->life == player::Life::Incapacitated ? 1.f : 0.f;  // [Bin] hanging counts
        if (!strcmp(what, "ledge")) return p->hang.on ? 1.f : 0.f;  // v0.65.0
        if (!strcmp(what, "bot")) return uid == 1 ? 0.f : 1.f;
        if (!strcmp(what, "origin")) memcpy(out, p->mv.pos, 12);
        return 0;
    };
    scripts.player_set = [](int uid, const char* what, float v) {  // v1.0.6 (another player's goes to its Vita with the host's word)
        player::Player* p = script_player(uid);
        if (!p || s_net.client()) return;
        if (!strcmp(what, "health")) (p->life == player::Life::Incapacitated ? p->incap_health : p->health) = v;
        else if (!strcmp(what, "temp")) p->temp_health = v;
        else if (!strcmp(what, "revived")) p->incap_count = static_cast<int>(v);
        else if (!strcmp(what, "third")) p->third = v != 0.f;
        else if (!strcmp(what, "fading")) p->fading = v != 0.f;
    };
    // v1.0.6 what only this player hears, by name, one voice each: the heart of who is on the last life ([Bin] 0x1031fd46), and
    // what a script plays to them.
    static std::vector<std::pair<std::string, int>> s_own_sounds;
    static std::function<int(const char*)> s_play_own;
    static auto own_sound = [](const char* name, bool on) {
        for (size_t k = 0; k < s_own_sounds.size(); ++k) {
            if (strcasecmp(s_own_sounds[k].first.c_str(), name)) continue;
            if (on && sounds.playing(s_own_sounds[k].second)) return;
            sounds.stop(s_own_sounds[k].second, 0.1f);
            s_own_sounds.erase(s_own_sounds.begin() + static_cast<std::ptrdiff_t>(k));
            break;
        }
        const int id = on && s_play_own ? s_play_own(name) : 0;
        if (id) s_own_sounds.push_back({name, id});
    };
    s_play_own = [&](const char* name) { return play_at(name, kSndPlayer, nullptr); };
    scripts.player_sound = [](int uid, const char* name, bool on) {
        if (uid == 1) own_sound(name, on);
    };
    scripts.player_name = [](int uid) -> const char* {
        if (uid == 1) return s_survivor_name->c_str();
        return uid >= 2 && uid - 2 < bots.count() ? bots.name(uid - 2) : nullptr;
    };  // v0.53.4: the stage that just began, for its music
    // v0.53.4 [SDK] env_physics_blocker BlockType: 0 everyone, 1 survivors, 2 player infected,
    // 3 player and AI infected, 4 everyone and physics. v0.66.0 [Bin] (0x100b8a50) it only stops those
    // who move as players do: the survivors and the special infected, never a common or the Witch.
    static coll::World* s_coll = &collision;
    static int s_blockers = 0;
    static bool s_connect_pending = false;
    scripts.spawn_blocker = [](const float o[3], const float mn[3], const float mx[3], const float ang[3], int type, bool on) {
        uint32_t contents = 0;
        switch (type) {
            case 0: contents = vmapfmt::CONTENTS_PLAYERCLIP | vmapfmt::CONTENTS_TEAM2; break;
            case 1: contents = vmapfmt::CONTENTS_PLAYERCLIP; break;
            case 3: contents = vmapfmt::CONTENTS_TEAM2; break;
            case 4: contents = vmapfmt::CONTENTS_SOLID; break;
            case -1: break;  // v0.53.5: trigger_auto_crouch (vscript.cpp passes BlockType -1)
            default: return;  // 2: player infected only
        }
        // The box turned by its yaw ([Ours] the bounds of the turned box; pitch and roll are 0
        // in the game's fixes).
        const float y = ang[1] * 3.14159265f / 180.f, c = cosf(y), s = sinf(y);
        float lo[3] = {1e9f, 1e9f, o[2] + mn[2]}, hi[3] = {-1e9f, -1e9f, o[2] + mx[2]};
        for (int k = 0; k < 4; ++k) {
            const float lx = (k & 1) ? mx[0] : mn[0], ly = (k & 2) ? mx[1] : mn[1];
            const float wx = o[0] + c * lx - s * ly, wy = o[1] + s * lx + c * ly;
            lo[0] = fminf(lo[0], wx);
            hi[0] = fmaxf(hi[0], wx);
            lo[1] = fminf(lo[1], wy);
            hi[1] = fmaxf(hi[1], wy);
        }
        if (type == -1) s_coll->add_trigger(lo, hi, 1);
        else s_coll->add_box(lo, hi, contents, on);
    };  // v0.53.3: options to re-read after the stage hook
    dir.on_stage = [](int num, int type) {
        if (!kUseGameScripts || !scripts.ready()) return;
        // v0.56.1 [Bin] called on LocalScript; the finale's function is found in MapScript.
        scripts.call_in("LocalScript", "OnBeginCustomFinaleStage", 2, num, type, true);
        if (s_refresh_options) s_refresh_options();  // the stage's options, before it starts
        s_stage_began = true;
    };
    // v0.56.1 [Bin] a scripted stage: LocalScript emptied, the stage's script run into it.
    dir.on_scripted_stage = [](const char* script) {
        if (!kUseGameScripts || !scripts.ready()) return;
        if (script && *script) {
            if (!scripts.run_file_into(script, "LocalScript")) LOGI("director: scripted stage script %s: missing or failed", script);
        } else {
            scripts.clear_table("LocalScript");
        }
    };
    // v0.66.0 [Bin] a scripted stage or panic is over: LocalScript is emptied, and its options are gone.
    dir.on_end_script = [] {
        if (!kUseGameScripts || !scripts.ready()) return;
        scripts.clear_table("LocalScript");
        if (s_refresh_options) s_refresh_options();
    };
    // v0.57.1 [Bin] Director.ForceSurvivalStart(): "Starts the survival round, even if the
    // survivors haven't activated the radio".
    scripts.director_call = [](const char* n, float, bool* known) -> float {
        *known = true;
        if (!strcmp(n, "ResetMobTimer")) { s_dir->reset_mob_timer(); return 0; }
        if (!strcmp(n, "PlayMegaMobWarningSounds")) { s_dir->mega_mob_warning(); return 0; }
        if (!strcmp(n, "ForceNextStage")) { s_dir->advance_finale(); return 0; }
        if (!strcmp(n, "GetCommonInfectedCount")) return static_cast<float>(s_living);
        if (!strcmp(n, "GetPendingMobCount")) return static_cast<float>(s_dir->mob_pending());
        if (!strcmp(n, "GetFurthestSurvivorFlow")) return s_flow;  // v0.62.4 the furthest survivor's, the bots and other players included
        if (!strcmp(n, "GetAveragedSurvivorSpeed")) return s_speed;
        if (!strcmp(n, "IsTankInPlay")) return s_dir->tanks_alive() > 0 ? 1.f : 0.f;
        if (!strcmp(n, "IsAnySurvivorInCombat")) return s_combat ? 1.f : 0.f;
        if (!strcmp(n, "L4D1SurvivorGiveItem")) { s_l4d1_give = true; return 0; }  // v0.57.1
        if (!strcmp(n, "ForceSurvivalStart")) {  // v0.57.1
            if (s_dir->survival_mode()) s_dir->survival_start();
            return 0;
        }
        // v0.56.1 [SDK] Director.UserDefinedEvent1..4(): the info_director's
        // OnUserDefinedScriptEvent<N> output (c7m3's "wave over" line).
        if (!strncmp(n, "UserDefinedEvent", 16) && n[16] >= '1' && n[16] <= '4' && !n[17]) {
            char out[40];
            snprintf(out, sizeof out, "OnUserDefinedScriptEvent%c", n[16]);
            char cn[32];
            for (uint32_t e = 0; e < s_ents->count(); ++e)
                if (!strcasecmp(s_ents->classname(static_cast<int>(e), cn, sizeof cn), "info_director")) s_ents->fire_output(static_cast<int>(e), out);
            return 0;
        }
        *known = false;
        return 0;
    };
    scripts.log = [](const char* l) { LOGI("%s", l); };
    scripts.read_file = [](const char* rel, std::string* out) {
        static const char* const kPaths[] = {"game/update/", "game/left4dead2_dlc3/", "game/left4dead2_dlc2/", "game/left4dead2_dlc1/",
                                             "game/left4dead2/", ""};
        std::string lr = rel;
        for (char& c : lr) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
        for (const char* sp : kPaths) {
            char fp[320];
            snprintf(fp, sizeof fp, "%s/%sscripts/vscripts/%s", kDataDir, sp, lr.c_str());
            plat::FileData fd;
            if (!plat::read_file(fp, &fd)) continue;
            out->assign(reinterpret_cast<const char*>(fd.data), fd.size);
            fd.release();
            return true;
        }
        return false;
    };
    ents.log = [](const char* line) { LOGI("%s", line); };
    // v0.66.0 what the entity system asks about scenes, survivors and the props' attachments.
    ents.scene_info = [](const std::string& file, mapscene::Info* out) { return scenes.map_scene(file, out); };
    ents.survivor = [](const char* who, bool* alive) {
        const int id = talkers.find(who);
        if (id == talker::kNobody) return -1;
        if (alive) *alive = talkers.alive(id);
        return id;
    };
    ents.attachment = [](int prop, const char* name, float pos[3], float axis[3][3]) { return prop_anims.attachment(prop, name, ents, pos, axis); };
    // v0.66.0 [SDK] UTIL_ScreenShake: what shakes the screens near `at` this frame (radius 0: everywhere);
    // the player's own share of it is worked out with the camera.
    static std::vector<ent::ShakeCommand> shake_asks;
    static shake::View view_shake;
    auto shake_at = [&](const float at[3], float amplitude, float frequency, float duration, float radius) {
        ent::ShakeCommand c;
        memcpy(c.at, at, sizeof c.at);
        c.amplitude = amplitude;
        c.frequency = frequency;
        c.duration = duration;
        c.radius = radius;
        if (shake_asks.size() < 64) shake_asks.push_back(c);
    };
    static bool fire_of_crackers[4] = {};  // v0.66.0 a fireworks crate's: func_extinguisher asks for them by themselves
    static int fire_by[4] = {};            // v1.0.3 whose it is (Boom::by)
    // v0.66.2 `normal`: the surface it struck (null: whatever is under it), `push`: what threw it there.
    auto start_fire = [&](const float at[3], int most = fire::kMaxFlames, bool crackers = false, const float* normal = nullptr, const float* push = nullptr,
                          int by = Pickups::kNobody) {
        // A fire's slot: a free one, else the one with the fewest pieces ([Ours] 4 at once).
        int slot = 0;
        for (int i = 0; i < 4; ++i) {
            if (!infernos[i].active()) {
                slot = i;
                break;
            }
            if (infernos[i].count() < infernos[slot].count()) slot = i;
        }
        if (fire_fx[slot] && fx_ok) fx.stop(fire_fx[slot]);
        fire_fx[slot] = fire_shown[slot] = 0;
        float on[3] = {at[0], at[1], at[2]}, up[3] = {0, 0, 1};
        if (normal) {
            memcpy(up, normal, sizeof up);
        } else {  // [Bin] 0x103cda00: straight down, from 10 above
            const float zero[3] = {0, 0, 0}, a[3] = {at[0], at[1], at[2] + 10.f}, b[3] = {at[0], at[1], at[2] - 65536.f};
            coll::Trace t;
            collision.trace(a, b, zero, zero, vmapfmt::MASK_SOLID, &t);
            if (t.fraction < 1.f && !t.start_solid) {
                memcpy(on, t.end, sizeof on);
                memcpy(up, t.normal, sizeof up);
            }
        }
        fire_seed = fire_seed * 1664525u + 1013904223u;
        fire_ground = {&collision, &map.nav, false};
        fire_of_crackers[slot] = crackers;
        fire_by[slot] = by;
        if (!infernos[slot].start(fire::kFire, on, up, push, fire_seed, fire::ground(&fire_ground), most)) return;  // deep water
        if (crackers) return;
        play_at("Inferno.Start", -1, on);
        play_at("Inferno.StartSweeten", -1, on);
    };
    // v0.66.0 [Bin] (CFriendlyFireAwardTemplate 0x10379420) the player hurt a teammate: an incident every 2 s at
    // most, and half a second later (0x10348fc0) the one hurt says something about it.
    struct Complaint {
        int who = -1;  // a teammate
        float wait = 0;
        const char* type = "";
    };
    static Complaint complaint;
    static double friendly_fire_next = 0;
    auto mate_hurt = [&](int who, uint32_t type) {
        if (ents.now() < friendly_fire_next && friendly_fire_next - ents.now() <= 2.0) return;
        friendly_fire_next = ents.now() + 2.0;
        stat_add(survivor_name.c_str(), cstats::FriendlyFire);  // v0.60.0 an incident
        if (s_hints)
            s_hints->fire(instr::Event("friendly_fire").set("attacker", demo::HintFeed::player(1)).set("victim", demo::HintFeed::who(who))
                              .set("guilty", demo::HintFeed::player(1)).set("type", static_cast<double>(type)));  // v0.63.0
        talkers.say(ent::kPlayerEntity, "Fault", {{"FaultName", "FriendlyFire"}, {"Subject", bots.name(who)}});  // v1.0.6 [Bin] 0x1030a8c0
        // [Bin] not when it is in a fight that the player is not in.
        const player::Player& v = bots.body(who);
        if (v.attacked_ago < 1.f && s_pl->attacked_ago > 1.f) return;
        if (complaint.who < 0) complaint = {who, 0.5f, type & dmg::kBullet ? "DMG_BULLET" : type & dmg::kBlast ? "DMG_BLAST" : type & dmg::kBurn ? "DMG_BURN" : "DMG_GENERIC"};
    };
    // v0.66.0 an explosion by the game's rules (game/blast.h): what it does to the infected, the survivors,
    // whatever breaks, and the gas cans and tanks lying there (out of health: they go off next).
    struct Boom {
        float at[3] = {0, 0, 0};
        float radius = 400.f, amount = 25.f;  // [Bin] CPipeBombProjectile (server.dll 0x103de7e0)
        uint32_t type = ent::System::kDmgBlast | ent::System::kDmgBlastSurface;
        int by = Pickups::kNobody;  // whose it is: -1 the player, 0.. a teammate; else the map's
        bool launcher = false;
        int spares = 0;             // [Bin] the game's class number: 1 survivors and special infected, 4 commons and Witches
        bool round = false;         // v1.1.0 an explosive round's burst: not on what the round itself hit, an infected (its
        uint32_t spare_uid = 0;     // uid), a survivor (-1 the player) or an entity
        int spare_mate = -2, spare_entity = -1;
    };
    auto boom = [&](const Boom& b) {
        if (s_net.client()) return 0;  // v0.62.0 the host's does it
        const float src[3] = {b.at[0], b.at[1], b.at[2] + 1.f}, zero[3] = {0, 0, 0};
        auto clear = [&](const float from[3], const float to[3]) {
            coll::Trace t;
            collision.trace(from, to, zero, zero, vmapfmt::MASK_SHOT, &t);
            return t.fraction >= 1.f;
        };
        const bool ours = b.by >= -1;
        demo::InfectedCrowd::Blast ib;
        memcpy(ib.at, b.at, sizeof ib.at);
        ib.radius = b.radius;
        ib.amount = b.amount;
        ib.by_survivor = ours;
        ib.launcher = b.launcher;
        ib.round = b.round;
        ib.spare = b.spare_uid;
        ib.spare_specials = b.spares == 1;
        ib.spare_commons = b.spares == 4;
        chars.set_attacker(ours ? b.by : -2);
        const int killed = chars.active() ? chars.explode(ib, collision) : 0;
        chars.set_attacker(-2);
        for (int i = -1; b.spares != 1 && i < bots.count(); ++i) {
            player::Player& p = i < 0 ? *s_pl : bots.body(i);
            if (p.life == player::Life::Dead || i == b.spare_mate) continue;
            const float up = move::hull_height(p.mv, p.mp) * 0.5f;
            const float mid[3] = {p.mv.pos[0], p.mv.pos[1], p.mv.pos[2] + up};
            const float full = blast::arrives(b.amount, b.radius, src, mid);
            if (full <= 0) continue;
            blast::Doer by;
            by.survivor = ours;
            by.self = ours && b.by == i;
            by.bot = b.by >= 0 && bots.control(b.by) == SurvivorBots::Control::Brain;
            by.launcher = b.launcher;
            by.round = b.round;
            dmg::Info d;
            d.amount = blast::at_least(full * blast::seen(src, p.mv.pos, up, p.yaw, clear) * blast::friendly(s_pl->difficulty, b.type, by));
            if (d.amount <= 0) continue;
            d.type = b.type;
            d.attacker = ours ? dmg::Attacker::Survivor : dmg::Attacker::World;
            d.has_from = true;
            memcpy(d.from, b.at, sizeof d.from);
            if (ours) d.by = dmg::By::survivor(b.by);  // v1.0.3
            const float health = p.health + p.temp_health;
            const bool down = p.life != player::Life::Alive;
            const float took = player::take_damage(p, d).taken;
            LOGI("blast: %s takes %.1f", i < 0 ? "the player" : bots.name(i), took);
            if (blast::stumbles(took, b.amount, health, down, by, 0)) chars.stagger_survivor(i, b.at);
            if (took > 0 && i >= 0 && b.by == -1) mate_hurt(i, b.type);
        }
        if (ents.stats().entities) {
            ents.set_attacker(!ours ? -1 : b.by < 0 ? ent::kPlayerEntity : ent::mate_entity(b.by));
            broken_extra += static_cast<unsigned>(ents.blast(b.at, b.radius, b.amount, b.type, b.spare_entity));
            ents.set_attacker(ent::kPlayerEntity);
        }
        int near[64];
        const int n = pickups_ok ? pickups.explosives(ents, near, 64) : 0;
        for (int i = 0; i < n; ++i) {
            // [Bin] CGasCan (0x103ce470): bombs and tanks leave gas cans alone, a barrel's blast or the map's does not.
            if (!b.round && b.type == (ent::System::kDmgBlast | ent::System::kDmgBlastSurface) && pickups.kind(near[i])->cls == "weapon_gascan") continue;
            float mn[3], mx[3], mid[3];
            if (!pickups.box(near[i], ents, mn, mx)) continue;
            for (int k = 0; k < 3; ++k) mid[k] = (mn[k] + mx[k]) * 0.5f;
            const float full = blast::arrives(b.amount, b.radius, src, mid);
            if (full <= 0) continue;
            coll::Trace t;
            collision.trace(src, mid, zero, zero, vmapfmt::MASK_SHOT, &t);
            if (t.fraction < 1.f && ents.model_entity(t.model) != pickups.entity(near[i])) continue;
            if (pickups.hurt_explosive(near[i], full, b.by)) going_off.push_back(near[i]);
        }
        return killed;
    };
    // v1.1.0 [Bin] server.dll 0x103c4c30: an explosive round bursts where it ends (weapon::burst_radius), beside what it does
    // to whom it hits: the same damage, less the farther off. `b`: whom it leaves out, and whose it is.
    auto burst = [&](const float at[3], float damage, bool on_world, Boom b) {
        if (s_net.client()) {  // the host's does it (net::HitMsg)
            if (b.by == -1 && chars.net_damage && damage > 0) chars.net_damage(b.spare_uid, damage, false, at, on_world ? 1 : 0, demo::InfectedCrowd::kBurst, nullptr);
            return;
        }
        memcpy(b.at, at, sizeof b.at);
        b.radius = weapon::burst_radius(damage, on_world);
        b.amount = damage;
        b.type = ent::System::kDmgBlast;
        b.round = true;
        boom(b);
    };
    // v1.1.0 [Bin] server.dll 0x103de18d: what a pipe bomb looks like going off, by what lies up to 128 below it: water, dirt
    // (game materials D, K and O) or anything else; and there, not where the bomb is.
    auto bomb_looks = [&](const float at[3]) {
        const float zero[3] = {0, 0, 0}, low[3] = {at[0], at[1], at[2] - 128.f};
        coll::Trace t;
        collision.trace(at, low, zero, zero, vmapfmt::MASK_SOLID | vmapfmt::CONTENTS_WATER, &t);
        if (t.fraction >= 1.f && !t.start_solid) {
            fx_at("weapon_pipebomb", at);
        } else if (t.contents & vmapfmt::CONTENTS_WATER) {
            // the surface: down onto it from up to 512 above, or from below the ceiling
            const float high[3] = {t.end[0], t.end[1], t.end[2] + 512.f};
            coll::Trace up, down;
            collision.trace(t.end, high, zero, zero, vmapfmt::MASK_SOLID, &up);
            collision.trace(up.end, t.end, zero, zero, vmapfmt::CONTENTS_WATER, &down);
            const bool found = down.fraction < 1.f && !down.start_solid;
            fx_at("weapon_pipebomb_water", found ? down.end : t.end);
            if (found) fx_at("weapon_pipebomb_water_splash", down.end);
        } else {
            const char m = decals_ok && !t.start_solid ? static_cast<char>(decals.material(t.plane)) : 'C';
            fx_at(m == 'D' || m == 'K' || m == 'O' ? "weapon_pipebomb_dirt" : "weapon_pipebomb", t.start_solid ? at : t.end);
        }
    };
    // A pipe bomb. Propane and oxygen tanks ([Data] "explosion_type" "grenade") go off as one, at their
    // middle ([Bin] 0x1019d330).
    auto bomb = [&](const float at[3], const char* effect, const char* sound, int by) {
        if (effect) fx_at(effect, at);
        else bomb_looks(at);  // v1.1.0
        play_at(sound, -1, at);
        Boom b;
        memcpy(b.at, at, sizeof b.at);
        b.by = by;
        const int killed = boom(b);
        shake_at(at, 50.f, 150.f, 1.f, 750.f);  // v0.66.0 [Bin] pipe_bomb_shake_amplitude, _radius
        LOGI("blast: %d infected killed", killed);
    };
    // v0.66.0 [Bin] CFuelBarrelProp (server.dll 0x102c0a40): a fuel barrel out of health. 25 damage in 400
    // units, its own shake, and a fire of 8 flames; its pieces are the entity system's (barrel_fx their trails).
    static std::vector<int> barrel_fx;
    auto run_barrels = [&]() {
        for (const ent::System::Blown& b : ents.blown()) {
            fx_at("weapon_pipebomb", b.at);
            play_at("BaseGrenade.Explode", -1, b.at);
            Boom bm;
            memcpy(bm.at, b.at, sizeof bm.at);
            bm.type = ent::System::kDmgBlast | ent::System::kDmgBarrel;
            bm.by = b.by == ent::kPlayerEntity ? -1 : ent::is_mate(b.by) ? ent::kMateEntity - b.by : Pickups::kNobody;
            const int killed = boom(bm);
            shake_at(b.at, 20.f, 2.5f, 1.5f, 1000.f);
            start_fire(b.at, 8, false, nullptr, nullptr, bm.by);
            LOGI("fuel barrel %d goes up: %d infected killed", b.entity, killed);
        }
        ents.blown().clear();
        if (!fx_ok) return;
        bool up;
        particles::ControlPoint cp;
        for (int i = 0; ents.flying_piece(i, &up, cp.pos); ++i) {
            if (barrel_fx.size() <= static_cast<size_t>(i)) barrel_fx.resize(static_cast<size_t>(i) + 1, 0);
            int& id = barrel_fx[static_cast<size_t>(i)];
            if (up && !id) id = fx.start("barrel_fly", cp);
            else if (up) fx.move(id, cp);
            else if (id) {
                fx.stop(id);
                id = 0;
            }
        }
    };
    // A carried or lying explosive prop going off: [Data] propdata.txt "explosion_type": the gas
    // can "molotov" (a fire), the fireworks crate "fireworks", propane and oxygen "grenade".
    auto prop_goes_off = [&](const items::Kind* k, const float at[3], int by = Pickups::kNobody) {
        if (!k) return;
        if (s_net.host()) s_net.go_off(k, at);  // v0.62.0 the players see it go off too
        if (k->cls == "weapon_gascan") {
            fx_at("gas_explosion_pump", at);
            start_fire(at, fire::kMaxFlames, false, nullptr, nullptr, by);
        } else if (k->cls == "weapon_fireworkcrate") {
            play_at("FireworksCrate.Start", -1, at);
            start_fire(at, fire::kMaxFlames, true, nullptr, nullptr, by);
        } else {
            bomb(at, "explosion_huge", "PropaneTank.Burst", by);
        }
    };
    // v0.65.0 an explosive prop out of health (Pickups::hurt_explosive) goes off: in the next step
    // of the thrown things below, so that one tank's blast sets off the next.
    // [Data] Metal.OxygenTank: "explosion_delay" 2 s with the "explosion_buildup" OxygenTank.Whine
    // first, whose GameData Reaction "SeekAndDestroy" draws the commons within [Bin]
    // z_force_attack_from_sound_range 750 to it.
    auto set_off = [&](int pk) {
        const items::Kind* k = pickups.kind(pk);
        float at[3];
        if (!k) return;
        if (k->cls == "weapon_oxygentank") {
            for (const Whine& w : whines)
                if (w.item == pk) return;
            if (!pickups.position(pk, ents, at)) return;
            whines.push_back({pk, 2.f});
            play_at("OxygenTank.Whine", -1, at);
            chars.set_lure(at);
            chars.hear_lure(at, 750.f);
            LOGI("oxygen tank %d whines", pk);
            return;
        }
        const int by = pickups.owner(pk);  // v0.66.0 whoever set it off
        pickups.destroy(pk, ents, at);
        LOGI("%s %d goes off", k->cls.c_str(), pk);
        prop_goes_off(k, at, by);
    };
    // Task 24b: the game instructor, from the game's own lessons and English captions.
    static instr::Instructor instructor;
    instructor.log = [](const char* line) { LOGI("%s", line); };
    instructor.verbose = true;  // v0.63.0 which hints open and close, for the log
    static demo::HintFeed hints(instructor);
    static double hint_save_at = 0;
    s_hints = &hints;
    chars.on_hurt = [](uint32_t uid, special::Class c, int by, float amount, int group, bool died) {
        // v0.66.0 [Bin] what the player's survivor deals to commons and Witches drives the horde's music.
        if (by == -1 && (c == special::Class::None || c == special::Class::Witch)) game_music.dealt(amount);
        if (c == special::Class::None && !died && by >= -1) hurt_now.push_back({uid, by});
        hints.infected_hurt(uid, c, by, amount, group, died);
        if (died) talkers.killed(uid, c, by);  // v0.63.0
    };
    chars.on_shove = [](uint32_t uid, special::Class c, int by) { hints.infected_shoved(uid, c, by); };
    {
        char lp[160], cp[160];
        snprintf(lp, sizeof lp, "%s/scripts/instructor_lessons.txt", kDataDir);
        snprintf(cp, sizeof cp, "%s/resource/left4dead2_english.txt", kDataDir);
        plat::FileData lf, cf;
        const uint64_t ti = plat::now_us();
        if (plat::read_file(lp, &lf)) {
            plat::read_file(cp, &cf);  // captions are optional (the tokens are shown without)
            instructor.load(reinterpret_cast<const char*>(lf.data), lf.size, cf.data, cf.size);
            cf.release();
            snprintf(cp, sizeof cp, "%s/resource/l4d360ui_tu_english.txt", kDataDir);  // v0.66.0 the update's
            if (plat::read_file(cp, &cf)) LOGI("instructor: %d captions of the update", instructor.add_captions(cf.data, cf.size));
            LOGI("instructor loaded in %.0f ms", (plat::now_us() - ti) / 1000.0);
            // v0.63.0 [SDK] save/game_instructor_counts.txt: the hints already learned.
            plat::FileData sv;
            if (plat::read_file(kHintCounts, &sv)) instructor.restore(reinterpret_cast<const char*>(sv.data), sv.size);
            sv.release();
        } else {
            LOGI("instructor: no %s (run tools/convert_test_maps.sh and deploy)", lp);
        }
        lf.release();
        cf.release();
    }
    // The instructor's look (task 24b): the game's icon sheet and its InstructorTitle font.
    static render::HudIcons hud_icons;
    static render::HudFont hint_font;
    hud_icons.load(kDataDir);
    render::hud_load_font(kDataDir, "instructortitle", &hint_font);
    static demo::HealthPanel health_panel;
    health_panel.load(kDataDir, &hud_icons);
    // v1.0.3 the marks that say where a hit came from (game/hit_marks.h): [Data] VGUI/damageindicator's
    // picture, sprites/640_pain_up.
    static hitmark::Marks hit_marks;
    const GLuint pain_tex = app_picture("app0:pain.rgba", 128, 64);
    if (!pain_tex) LOGI("hud: no pain.rgba in the app (made without the converter): no marks for hits");
    static demo::ScavengeHud scavenge_hud;  // v0.67.0
    scavenge_hud.load(kDataDir, &hud_icons);
    // The front end (menu.h): the game's UI strings (the base file, then the update's), the
    // campaigns hudconv listed, which of their chapters are on the memory card, and its art.
    static menu::Menu ui;
    static bool s_invites = false;  // v1.0.3 the player said yes to going online the last time: friends can invite them
    // v1.0.4 this start has been listening for five seconds. Until then the settings say "invites starting": a start that
    // stopped before that leaves it so, and the next one does without them, whatever it was (1.0.3 hung at every start
    // once the answer had been kept, and only removing the file by hand helped).
    static bool s_invites_proven = false;
    {   // v0.67.0
        plat::FileData set;
        if (plat::read_file(kSettings, &set)) {
            const std::string all(reinterpret_cast<const char*>(set.data), set.size);
            ui.set_lock30(all.find("fps 30") != std::string::npos);
            ui.set_voice_on(all.find("voice off") == std::string::npos);  // v1.0.6
            s_invites = all.find("invites on") != std::string::npos;  // v1.0.3
            if (all.find("invites starting") != std::string::npos) LOGI("settings: the last start stopped while the invites began: off until this player goes online again");
            set.release();
        }
        LOGI("settings: frame rate %s", ui.lock30() ? "locked at 30" : "up to 60");
    }
    // v0.56.0: the game mode table ([Data] scripts/gamemodes.txt) and the rules the current
    // mode's convars set (ModeRules).
    static modes::Table mode_table;
    static ModeRules mode_rules;
    static std::string game_mode = "coop";  // mp_gamemode
    static std::string round_map;  // the map being played (v0.56.1: declared before the entity start)
    static menu::Strings ui_strings;
    static std::string default_poster;  // v0.51.3 loadingposterdefault.res
    static demo::GameFeed game_feed;
static int special_died[special::kClassCount] = {};  // v0.50: specials killed since the director last looked  // v0.50: the notices, top left, and the names over heads
    // v1.1.0 the best times of the modes that are played in rounds (a text file on the memory card).
    constexpr const char* kRecords = L4D2VITA_DATA "/besttimes.txt";
    static std::string s_chapter_after;  // Versus: where it goes on once both teams have played this one
    static bool s_round_heard = false, s_round_told = false;  // a joined Vita: the host spoke of it; it was told our best time
    static int s_cans = -1, s_cans_seen = 0;  // Scavenge: how many there are, how many were poured in
    static menu::Art ui_art;
    {
        // v0.50: left4dead2_english.txt too (the HUD's notices).
        for (const char* sf : {"resource/l4d360ui_english.txt", "resource/l4d360ui_tu_english.txt", "resource/left4dead2_english.txt"}) {
            char sp2[160];
            snprintf(sp2, sizeof sp2, "%s/%s", kDataDir, sf);
            plat::FileData f;
            if (plat::read_file(sp2, &f)) ui_strings.load(f.data, f.size);
            else LOGI("menu: no %s (run hudconv)", sp2);
            f.release();
        }
        if (!game_feed.load(kDataDir, &ui_strings)) LOGI("feed: no uidefault font (run hudconv)");
        ui::panels_init(kDataDir, &hud_icons, [](const char* t) { return game_feed.text_for(t); });  // v1.1.0
        char mp[160];
        {
            // v0.56.0 [Data] the game's mode table (hudconv copies scripts/gamemodes.txt).
            char gp[160];
            snprintf(gp, sizeof gp, "%s/scripts/gamemodes.txt", kDataDir);
            plat::FileData gf;
            if (plat::read_file(gp, &gf) && mode_table.load(reinterpret_cast<const char*>(gf.data), gf.size))
                LOGI("modes: %u in the mode table", static_cast<unsigned>(mode_table.size()));
            else LOGI("modes: no %s (run hudconv); Realism stays off", gp);
            gf.release();
            for (int i = 0; i < menu::kModeCount; ++i) {
                const char* g = menu::kModes[i].gamemode;
                // [Ours] co-op needs no table (as before 0.56.0); other modes must be in it.
                if (g && strcmp(g, "coop") != 0) ui.set_mode_available(i, mode_table.find(g) != nullptr);
                // v0.57.1: its base mode picks its maps (the missions' "modes" lists).
                const modes::Mode* md = g ? mode_table.find(g) : nullptr;
                std::string base = md ? md->base : std::string("coop");
                for (char& ch : base) ch = static_cast<char>(tolower(static_cast<unsigned char>(ch)));
                ui.set_mode_base(i, base);
                ui.set_mode_sides(i, g && (mode_table.is_versus(g) || mode_table.is_scavenge(g) || mode_table.player_controlled_zombies(g)));  // v1.1.0
            }
            // v0.57.1 [Data] Mutation's choices: the table's mutations and community modes, those
            // not "hidden" (Realism Versus and Versus Survival have entries of their own).
            ui.mutations.clear();
            for (const modes::Mode& md : mode_table.all()) {
                if (md.hidden || (strncasecmp(md.name.c_str(), "mutation", 8) != 0 && strncasecmp(md.name.c_str(), "community", 9) != 0)) continue;
                menu::Mutation mu;
                mu.name = md.name;
                mu.base = md.base;
                for (char& ch : mu.base) ch = static_cast<char>(tolower(static_cast<unsigned char>(ch)));
                const char* const mg = md.name.c_str();
                mu.sides = mode_table.is_versus(mg) || mode_table.is_scavenge(mg) || mode_table.player_controlled_zombies(mg);  // v1.1.0
                ui.mutations.push_back(mu);
            }
            ui.set_mode_available(menu::kChallengeMode, !ui.mutations.empty());
            LOGI("modes: %u mutations", static_cast<unsigned>(ui.mutations.size()));
        }
        snprintf(mp, sizeof mp, "%s/resource/menu_missions.txt", kDataDir);
        plat::FileData f;
        if (plat::read_file(mp, &f)) {
            ui.campaigns = menu::parse_missions(reinterpret_cast<const char*>(f.data), f.size);
            default_poster = menu::parse_default_poster(reinterpret_cast<const char*>(f.data), f.size);
        } else LOGI("menu: no %s (run hudconv)", mp);
        f.release();
        int avail = 0, total = 0;
        auto mark = [&](std::vector<menu::Chapter>& list, bool count) {
            for (menu::Chapter& ch : list) {
                for (int i = 0; i < maps.count && !ch.available; ++i) ch.available = strcmp(maps.names[i], ch.map.c_str()) == 0;
                if (count) {
                    ++total;
                    avail += ch.available;
                }
            }
        };
        for (menu::Campaign& c : ui.campaigns) {
            mark(c.chapters, true);
            mark(c.coop_chapters, false);  // v0.57.1: every mode's list
            for (auto& ml : c.mode_lists) mark(ml.second, false);
        }
        // v0.57.1: a mode whose maps the missions file does not list (converted before 0.57.1)
        // can't start.
        for (int i = 0; i < menu::kModeCount; ++i) {
            if (i == menu::kChallengeMode) continue;
            std::string l = ui.mode_base(i);
            if (l.empty() || l == "realism") l = "coop";
            bool any = false;
            for (const menu::Campaign& c : ui.campaigns) any |= c.has_list(l);
            if (!any && ui.mode_works(i)) {
                ui.set_mode_available(i, false);
                LOGI("menu: no %s maps in %s (run hudconv again)", l.c_str(), mp);
            }
        }
        const bool art_ok = ui_art.load(kDataDir);
        LOGI("menu: %u strings, %u campaigns, %d of %d chapters converted, art %s", static_cast<unsigned>(ui_strings.size()),
             static_cast<unsigned>(ui.campaigns.size()), avail, total, art_ok ? "ready" : "incomplete (run hudconv)");
    }
    // Task 25: the map's info_particle_system effects, by entity.
    // v0.62.9 for pen::through: the game material of a collision plane.
    const pen::MaterialFn plane_material = [](void* d, int plane) { return static_cast<render::Decals*>(d)->material(plane); };
    static std::vector<int> map_fx, map_fx_cluster;
    // v0.62.9 effects whose points ride an animated prop: the props' own events, and particle
    // systems (and their cpointN targets) given to one by SetParent and SetParentAttachment.
    struct RideFx {
        int id = 0, point = 0;   // the effect and its control point
        int prop = -1;           // the animated prop
        std::string attachment;  // "" its origin
        int entity = -1;         // v0.66.0 or: the entity whose place it is (it hangs on something, or its parent moves)
    };
    static std::vector<RideFx> ride_fx;
    auto ride_point = [&](int prop, const std::string& at, particles::ControlPoint* cp) {
        return (!at.empty() && prop_anims.attachment(prop, at.c_str(), ents, cp->pos, cp->axis)) || prop_anims.origin(prop, ents, cp->pos, cp->axis);
    };
    auto ride_place = [&](const RideFx& r, particles::ControlPoint* cp) {
        if (r.entity < 0) return ride_point(r.prop, r.attachment, cp);
        ents.placement(r.entity, cp->pos, cp->axis);
        return ents.alive(r.entity);
    };
    auto run_map_particles = [&]() {
        std::vector<ent::ParticleCommand>& cmds = ents.particle_commands();
        if (!fx_ok) {
            cmds.clear();
            prop_anims.events().clear();
            return;
        }
        for (size_t i = 0; i < ride_fx.size();) {
            particles::ControlPoint cp;
            const RideFx& r = ride_fx[i];
            if (!fx.alive(r.id) || !ride_place(r, &cp)) {
                ride_fx[i] = ride_fx.back();
                ride_fx.pop_back();
                continue;
            }
            fx.move(r.id, r.point, cp);
            ++i;
        }
        for (const PropAnims::Event& ev : prop_anims.events()) {
            particles::ControlPoint cp;
            if (!ride_point(ev.entity, ev.attachment, &cp)) continue;
            if (ev.sound) {
                play_at(ev.name.c_str(), ev.entity, cp.pos);
                continue;
            }
            RideFx r;
            r.id = fx.start(ev.name.c_str(), cp);
            r.prop = ev.entity;
            r.attachment = ev.attachment;
            LOGI("particles: %s from prop %d (%s)%s", ev.name.c_str(), ev.entity, ev.attachment.c_str(),
                 r.id ? "" : ": not in effects.vpcf (convert the particles again)");
            if (r.id && ev.follow && ride_fx.size() < 64) ride_fx.push_back(r);
        }
        prop_anims.events().clear();
        if (map_fx.size() != ents.count()) {
            map_fx.assign(ents.count(), 0);
            map_fx_cluster.assign(ents.count(), -1);
        }
        for (const ent::ParticleCommand& c : cmds) {
            if (c.entity < 0 || static_cast<size_t>(c.entity) >= map_fx.size()) continue;
            int& id = map_fx[static_cast<size_t>(c.entity)];
            if (c.kind == ent::ParticleCommand::Start) {
                if (id) fx.stop(id);
                particles::ControlPoint cps[ent::ParticleCommand::kMaxPoints];
                // [SDK] AngleVectors: control point 0 faces the entity's angles.
                const float d2r = 0.017453292f;
                const float sp = sinf(c.angles[0] * d2r), cp = cosf(c.angles[0] * d2r), sy = sinf(c.angles[1] * d2r),
                            cy = cosf(c.angles[1] * d2r), sr = sinf(c.angles[2] * d2r), cr = cosf(c.angles[2] * d2r);
                const float axis[3][3] = {{cp * cy, cp * sy, -sp},
                                          {sr * sp * cy - cr * sy, sr * sp * sy + cr * cy, sr * cp},  // left = -right
                                          {cr * sp * cy + sr * sy, cr * sp * sy - sr * cy, cr * cp}};
                for (int k = 0; k < c.cp_count; ++k) memcpy(cps[k].pos, c.cp[k], sizeof cps[k].pos);
                memcpy(cps[0].axis, axis, sizeof axis);
                RideFx rides[ent::ParticleCommand::kMaxPoints];
                int nride = 0;
                for (int k = 0; k < c.cp_count; ++k) {  // v0.62.9
                    const auto it = c.cp_entity[k] >= 0 ? cam_parents.find(c.cp_entity[k]) : cam_parents.end();
                    if (it == cam_parents.end() || !ride_point(it->second.parent, it->second.attachment, &cps[k])) {
                        if (c.cp_entity[k] >= 0 && ents.rides(c.cp_entity[k])) {  // v0.66.0
                            ents.placement(c.cp_entity[k], cps[k].pos, cps[k].axis);
                            rides[nride].point = k;
                            rides[nride++].entity = c.cp_entity[k];
                        }
                        continue;
                    }
                    rides[nride].point = k;
                    rides[nride].prop = it->second.parent;
                    rides[nride++].attachment = it->second.attachment;
                }
                id = fx.start(c.effect.c_str(), cps, c.cp_count);
                for (int k = 0; k < nride && id; ++k) {
                    rides[k].id = id;
                    if (ride_fx.size() < 64) ride_fx.push_back(rides[k]);
                }
                map_fx_cluster[static_cast<size_t>(c.entity)] = map.ok && !nride ? vmapfmt::vis_cluster(map.view, c.cp[0]) : -1;
                if (!id) LOGI("particles: %s not in effects.vpcf (entity %d)", c.effect.c_str(), c.entity);
            } else if (id) {
                if (c.kind == ent::ParticleCommand::Stop) fx.stop(id);
                else fx.kill(id);
                id = 0;
            }
        }
        cmds.clear();
    };
    // Task 26: the map's ambient_generic sounds, by entity.
    static std::vector<int> map_snd;
    auto run_map_sounds = [&]() {
        std::vector<ent::SoundCommand>& cmds = ents.sound_commands();
        if (!snd_ok) {
            cmds.clear();
            return;
        }
        if (map_snd.size() != ents.count()) map_snd.assign(ents.count(), 0);
        for (const ent::SoundCommand& c : cmds) {
            if (c.music) {  // v0.66.0 ambient_music: the maps' own pieces go through the music
                game_music.map_piece(c);
                continue;
            }
            if (c.entity < 0 || static_cast<size_t>(c.entity) >= map_snd.size()) continue;
            int& id = map_snd[static_cast<size_t>(c.entity)];
            if (c.kind == ent::SoundCommand::Play) {
                if (id && !c.over) sounds.stop(id);
                snd::PlayParams p;
                p.entity = c.entity;
                p.volume = c.volume;
                // A bare wave takes the entity's level and pitch ("play everywhere": no
                // position, no fall-off). [SDK, from memory] a sound script is emitted from the
                // entity with the script's own level and pitch whatever the flag says: the
                // flag only replaces the radius level, which a script ignores. (v0.49: the
                // mall's alarm, flagged everywhere with Objects.emergency_alarm_loop at
                // SNDLVL_150dB, played with no direction at all.)
                const size_t n = c.name.size();
                if (n > 4 && strcasecmp(c.name.c_str() + n - 4, ".wav") == 0) {
                    p.pos = c.everywhere ? nullptr : c.pos;
                    p.soundlevel = c.soundlevel;
                    p.pitch = c.pitch;
                } else {
                    p.pos = c.pos;
                    if (c.exact) p.pitch = c.pitch;  // v0.66.0 a turning thing's own
                    p.exact_volume = c.exact;
                }
                const int played = sounds.play(c.name.c_str(), p);
                if (!c.over) id = played;
                if (!played)
                    LOGI("sound: %s %s (entity %d)", c.name.c_str(),
                         sounds.view().find(c.name.c_str()) < 0 ? "not in sounds.vsnd" : "not started (no voice or stream free)", c.entity);
            } else if (id) {
                if (c.kind == ent::SoundCommand::Volume) {
                    sounds.set_volume(id, c.volume);
                } else {
                    sounds.stop(id, c.fade);
                    id = 0;
                }
            }
        }
        cmds.clear();
        // Sounds on moving entities (the elevator, doors) move with them.
        for (size_t e = 0; e < map_snd.size(); ++e) {
            int& id = map_snd[e];
            if (!id) continue;
            if (!sounds.playing(id)) {
                id = 0;
                continue;
            }
            float p[3];
            if (ents.sound_place(static_cast<int>(e), p)) sounds.move(id, p);
        }
    };
    // v0.63.0: the hints' events and what they ask of the world (app/hint_feed.h); `self` false in
    // free flight.
    static std::vector<std::pair<std::string, std::string>> map_updates;  // v1.0.6 (game/map_notes.h) class, keys
    static uint8_t s_music_sizes[3] = {25, 8, 3};  // v0.66.0 [Bin] director_music_dynamic_mob_size, ..., the scripts' options over them
    static bool vehicle_ready = false;             // v0.66.0 the map has just said that the rescue is there
    static bool final_battle_told = false;         // v0.66.0 this finale's last piece has begun
    demo::HintFeed::Frame hint_frame;
    // v1.0.6 for what this player says of what they look at (demo::TalkFeed::look), and of who is in their way.
    struct SmartLook {
        int at = instr::kNull;
        const items::Kind* kind = nullptr;
        std::string item;
        float dist = 0;
        bool pressed = false, back = false, moves = false;
    };
    static SmartLook smart;
    constexpr double kSpeakAfter = 0.25;  // v1.0.6 [Ours] held for this long the button opens the microphone
    static double speak_since = 0;
    static float sawing_for = 0;  // [Bin] 0x103ca783: seconds the chainsaw has cut
    static std::string hint_sound;  // [SDK] "Instructor.LessonStart"
    instructor.sound = [](const char* n) { hint_sound = n; };
    hints.lap = frame_lap;  // v0.63.3
    ents.lap = frame_lap;
    auto run_instructor = [&](float dt, bool self) {
        run_map_particles();
        run_map_sounds();
        frame_lap("map fx");
        hint_frame.walking = self;
        hints.update(dt, hint_frame, self && !intro.held && !intro.active());
        if (!hint_sound.empty()) {
            play_at(hint_sound.c_str(), -1, nullptr);
            hint_sound.clear();
        }
        if (instructor.counts_changed()) hint_save_at = 5.0;
        if (hint_save_at > 0 && (hint_save_at -= static_cast<double>(dt)) <= 0) {
            const std::string t = instructor.save();
            plat::write_file_later(kHintCounts, t);  // v1.1.0 (the card took 123 and 235 ms in a user's game)
        }
    };
    // v1.0.6 [Bin] 0x102759d0: can the dead come back by the rescue closets? In the modes based on co-op, unless a
    // mutation's script says otherwise (cm_AllowSurvivorRescue).
    static auto rescues_allowed = [] {
        static const char* const kName[1] = {"cm_AllowSurvivorRescue"};
        for (const char* scope : {"ChallengeScript", "LocalScript", "MapScript", "DirectorScript"}) {
            float v = 0;
            bool has = false;
            if (kUseGameScripts && scripts.ready() && scripts.read_numbers(scope, kName, 1, &v, &has) && has) return v != 0.f;
        }
        return !mode_table.size() || mode_table.is_coop(game_mode.c_str());
    };
    static bool s_rescues = true;  // ... as last read
    // v1.0.6 what a mutation's script changes (game/mutation.h); on every Vita: each runs the mode's script itself.
    static mutation::Rules s_rules;
    static auto read_rules = [] {
        s_rules = mutation::Rules();
        for (const char* scope : {"ChallengeScript", "LocalScript", "MapScript", "DirectorScript"}) {
            float v[mutation::kOptions];
            bool has[mutation::kOptions];
            if (kUseGameScripts && scripts.ready() && scripts.read_numbers(scope, mutation::names(), mutation::kOptions, v, has)) s_rules.add(v, has);
        }
        chars.set_headshots_only(s_rules.on(mutation::kHeadshots));
        if (!s_rules.has[mutation::kDecay]) return;
        char b[24];  // [Bin] 0x10266480 the convar follows it
        snprintf(b, sizeof b, "%g", static_cast<double>(s_rules.v[mutation::kDecay]));
        cvar::set("pain_pills_decay_rate", b);
    };
    static ent::System::VersusPicks s_versus_picks;  // v1.1.0 what the first half's logic_versus_random picked
    static Pickups::Round s_round;    // v1.0.6 what this round knows before its things lie there
    static bool s_begins = true;      // ... and whether it is the chapter that was started with
    static bool s_net_brought = false;  // (a joined player's Vita: it is not, by the host's word)
    auto start_entities = [&]() {
        world.set_entity_states(nullptr, 0, nullptr, 0);
        for (int& id : map_fx)
            if (id) {
                fx.kill(id);
                id = 0;
            }
        for (int& id : map_snd)
            if (id) {
                sounds.stop(id);
                id = 0;
            }
        ladders.clear();
        const uint64_t te = plat::now_us();
        s_ropes.clear(physics.thread());
        physics.stop();  // v1.1.0
        if (!map.ok || !ents.init(map.view, &collision, round_map.c_str())) {
            ents.clear();
            LOGI("entities: none in this map (converted before v10?)");
            return;
        }
        s_round.words = mutation::Things();
        s_round.lived.assign(ents.count(), 0);
        for (uint32_t e = 0; e < ents.count(); ++e) s_round.lived[e] = ents.alive(static_cast<int>(e));
        lamp_glows.load(kDataDir, map.lamps.file(), ents);  // v0.66.4
        team_glow.reset();
        prop_anims.setup(ents, kDataDir, render::TexFilter::Bilinear, &plat::log_printf);
        map_bodies.setup(ents, kDataDir, round_map.c_str(), render::TexFilter::Bilinear);  // v0.66.0
        {  // v0.62.8 the mounted guns
            gun_count = 0;
            mounted = -1;
            for (GunFx& gx : gun_fx) {
                if (gx.muzzle && fx_ok) fx.kill(gx.muzzle);
                if (gx.casings && fx_ok) fx.kill(gx.casings);
                gx = GunFx();
            }
            for (int e : ents.mounted_guns()) {
                if (gun_count == kMaxGuns) break;
                mgun::Gun& g = mguns[gun_count++];
                g = mgun::Gun();
                g.entity = e;
                g.minigun = ents.value(e, "classname").rfind("prop_minigun", 0) == 0;
                ents.position(e, g.pos);
                float roll = 0;
                sscanf(ents.value(e, "angles").c_str(), "%f %f %f", &g.pitch0, &g.yaw0, &roll);
                g.roll0 = roll;
                auto num = [&](const char* k) { return static_cast<float>(atof(ents.value(e, k).c_str())); };
                mgun::limits(g, num("MaxYaw"), num("MinPitch"), num("MaxPitch"));
            }
            if (gun_count) LOGI("mounted guns: %d", gun_count);
        }
        world.set_entity_states(ents.model_states(), ents.model_count(), ents.prop_states(), ents.prop_count(), ents.prop_shown_bits(),
                                ents.prop_moved_bits(), ents.prop_glow_count());  // v0.63.4 the bits
        {
            // v0.56.0 [Bin] info_gamemode's outputs for the mode (no table: co-op, as before).
            using MO = ent::System::ModeOutputs;
            const char* gm = game_mode.c_str();
            MO mo = MO::Coop;
            if (mode_table.size()) {
                mo = mode_table.is_survival(gm)   ? MO::Survival
                     : mode_table.is_versus(gm)   ? MO::Versus
                     : mode_table.is_coop(gm)     ? MO::Coop
                     : mode_table.is_scavenge(gm) ? MO::Scavenge
                                                  : MO::None;
            }
            ents.set_mode_outputs(mo);
            ents.set_match_begins(rounds.told().round == 0 && !rounds.told().second);  // v1.1.0
        }
        hints.set_frame(demo::HintFeed::Frame());
        hints.start(ents);
        instructor.set_disabled_groups(mode_rules.survivor_glows_disabled, mode_rules.far_glows_disabled);  // v0.56.0
        // v0.52: a fresh script VM per map; the entities' own scripts ("vscripts") run now.
        if (scripts.init(&ents)) {
            {
                const modes::Mode* md = mode_table.find(game_mode.c_str());
                scripts.set_mode(game_mode.c_str(), md ? md->base.c_str() : "coop",
                                 mode_table.player_controlled_zombies(game_mode.c_str()));  // v0.56.0
            }
            dir.set_vm_scripts(kUseGameScripts);  // v0.56.1
            if (kUseGameScripts) {
                // v0.56.1 [Bin] the director's script start (server.dll 0x1026f080): fresh
                // DirectorScript / MapScript / LocalScript scopes, then scriptedmode.nut into MapScript
                // (v1.0.6; at the root what a mutation's script says never arrived) and
                // ScriptMode_Init(mp_gamemode, map) (0x102799c0; it includes sm_utilities and
                // sm_spawn and answers whether the mode is a scripted one), then
                // director_base into DirectorScript. [Ours] before mapspawn: ScriptMode_Init
                // clears the game event callbacks the map fixes register.
                scripts.set_map(round_map.c_str(), ui.difficulty(), s_begins);
                scripts.reset_director_scopes();
                scripts.begin_mode(game_mode.c_str(), round_map.c_str());
                scripts.run_file_into("director_base", "DirectorScript");
                // v0.53.4 [Data] mapspawn.nut runs at every map load in worldspawn's scope (it says
                // so); it loads the Last Stand update's map fixes, which act on round_start.
                // v0.56.1 [Bin] before the entities' own scripts, as VScriptServerInit runs it.
                scripts.run_file("mapspawn", 0);
            }
            scripts.spawn_entity_scripts();
            s_connect_pending = true;
            if (kUseGameScripts)  // v1.0.6
                s_round.words = mutation::things([](const char* fn, const char* about, int number, float* value, std::string* text) {
                    return static_cast<int>(scripts.ask(fn, about, number, value, text));
                });
        }
        read_rules();
        catalog.first = s_round.words.first;
        catalog.rich = mode_table.size() && (mode_table.is_survival(game_mode.c_str()) || mode_table.is_scavenge(game_mode.c_str()));
        pickups.set_round(&s_round);
        ents.set_versus_picks(&s_versus_picks);  // v1.1.0
        link_ladders(true);
        {  // v0.62.9 the lifts
            std::vector<navm::NavMesh::Lift> lifts;
            for (uint32_t i = 0; i < ents.count(); ++i) {
                navm::NavMesh::Lift l;
                if (ents.lift(static_cast<int>(i), l.mn, l.mx, &l.floors)) lifts.push_back(l);
            }
            map.nav.set_lifts(lifts);
            LOGI("nav: %u lifts, %u links", static_cast<unsigned>(lifts.size()), static_cast<unsigned>(map.nav.lift_links()));
        }
        {  // v0.66.0 what the map marks on the mesh, and the way to its end: over the ladders and lifts
            const float from[3] = {map.spawn.pos.x, map.spawn.pos.y, map.spawn.pos.z - vmapfmt::kStartAboveFeet};
            spawning.prepare(&map.nav, ents, collision, round_map.c_str(), from);
            s_rescues = rescues_allowed();
            if (s_net.client()) closets.clear();
            else closets.start(ents, map.nav, s_rescues);
            bots.new_way();
        }
        if (ss_ok) {
            soundscapes.stop(sounds);
            std::vector<snd::Soundscapes::Emitter> ems;
            for (uint32_t i = 0; i < ents.count(); ++i) {
                const int e = static_cast<int>(i);
                if (!ents.is_class(e, "env_soundscape") || !ents.alive(e)) continue;
                snd::Soundscapes::Emitter em;
                ents.position(e, em.pos);
                const std::string r = ents.value(e, "radius");
                em.radius = r.empty() ? -1.f : static_cast<float>(atof(r.c_str()));
                em.soundscape = ents.value(e, "soundscape");
                for (int k = 0; k < 8; ++k) {
                    char key[16];
                    snprintf(key, sizeof key, "position%d", k);
                    const std::string t = ents.value(e, key);
                    const int te = t.empty() ? -1 : ents.find(t.c_str());
                    if (te >= 0) {
                        ents.position(te, em.positions[k]);
                        em.has_position[k] = true;
                    }
                }
                ems.push_back(em);
            }
            LOGI("soundscapes: %u env_soundscape entities", static_cast<unsigned>(ems.size()));
            soundscapes.set_emitters(std::move(ems));
        }
        // 0.55.12 [Bin] C_World passes the worldspawn's minpropscreenwidth, maxpropscreenwidth to
        // modelinfo SetLevelScreenFadeRange (the props' screen-size fade; absent keys are 0, which
        // turns it off: the server's CWorld leaves them unset). c8m4_interior and
        // c10m3_ranchhouse set them.
        {
            float smin = 0.f, smax = 0.f;
            for (uint32_t e = 0; e < ents.count(); ++e)
                if (ents.is_class(static_cast<int>(e), "worldspawn")) {
                    smin = static_cast<float>(std::atof(std::string(ents.value(static_cast<int>(e), "minpropscreenwidth")).c_str()));
                    smax = static_cast<float>(std::atof(std::string(ents.value(static_cast<int>(e), "maxpropscreenwidth")).c_str()));
                    break;
                }
            world.set_level_screen_fade(smin, smax);
            if (smin > 0.f) LOGI("props: level screen fade %.0f to %.0f pixels", smin, smax);
        }
        // v0.66.0 the round's music (game/music.h). [Data] worldspawn's "musicpostfix" names the campaign's own
        // pieces, "startmusictype" the one in the start room.
        if (snd_ok) {
            demo::GameMusic::Map gm;
            for (uint32_t e = 0; e < ents.count(); ++e)
                if (ents.is_class(static_cast<int>(e), "worldspawn")) {
                    gm.postfix = ents.value(static_cast<int>(e), "musicpostfix");
                    gm.start_type = atoi(ents.value(static_cast<int>(e), "startmusictype").c_str());
                    break;
                }
            gm.survivor = survivor_name;
            gm.l4d1 = survivor_set == 1;
            gm.late = s_net.catching_up();  // v1.0.6
            gm.first_chapter = false;
            for (const menu::Campaign& mc : ui.campaigns)
                if (!mc.chapters.empty() && mc.chapters[0].map == round_map) gm.first_chapter = true;
            if (mode_table.size()) {
                gm.survival = mode_table.is_survival(game_mode.c_str());
                gm.scavenge = mode_table.is_scavenge(game_mode.c_str());
                gm.versus = mode_table.is_versus(game_mode.c_str());
            }
            game_music.start(gm, static_cast<double>(plat::now_us()) / 1e6);
            final_battle_told = false;
        }
        LOGI("entities started in %.2f ms", (plat::now_us() - te) / 1000.0);
    };
    // Task 17: the survivor (movement, health rules, view effects).
    player::Player pl;
    bool pl_absent = false;  // v1.1.0 this player plays the infected: their survivor isn't there
    s_hint_self = &pl;
    // v0.62.8 [Bin] a grenade launcher's grenade (CGrenadeLauncher_Projectile): 400 damage within
    // 180 units, three times that to a Tank, a stumble out to 250; a survivor takes 0.12 of it.
    auto launcher_blast = [&](const float at[3], int upgrade, int by) {
        const float zero[3] = {0, 0, 0};
        // [SDK] the surface under the blast: from 8 above it to 24 below.
        const float a[3] = {at[0], at[1], at[2] + 8.f}, b[3] = {at[0], at[1], at[2] - 24.f};
        coll::Trace t;
        collision.trace(a, b, zero, zero, vmapfmt::MASK_SHOT, &t);
        const bool hit = !t.start_solid && t.fraction < 1.f;
        const uint8_t mat = hit && decals_ok && t.model < 0 ? decals.material(t.plane) : 0;
        const bool soft = mat == 'D' || mat == 'N' || mat == 'J';  // dirt, sand, grass
        fx_at(soft ? "weapon_grenadelauncher_dirt" : "weapon_grenadelauncher", at);
        play_at("GrenadeLauncher.Explode", -1, at);
        if (hit && decals_ok && t.model < 0) {
            const int g = decals.group("Scorch");
            if (g >= 0) place_decal(g, t, static_cast<float>(anim::next_random(&decal_rng) % 360u));
        }
        if (s_net.client()) return;  // the host's blast does the damage
        Boom bm;
        memcpy(bm.at, at, sizeof bm.at);
        bm.radius = 180.f;
        bm.amount = 400.f;
        bm.by = by;
        bm.launcher = true;
        const int killed = boom(bm);
        // [Est] incendiary rounds: what it reaches burns, as a bullet's hit does.
        if (upgrade == 1) chars.ignite(at, 180.f, 30.f);
        LOGI("launcher: burst at %.0f %.0f %.0f, %d infected killed", at[0], at[1], at[2], killed);
    };
    s_pl = &pl;  // v0.53.6: scripts' player 1
    const move::State& player = pl.mv;
    unsigned claw_hits = 0;  // since the last perf line
    float claw_taken = 0;
    bool walk = true;  // walking with collision; TRIANGLE switches to free flight
    // v0.51.1: held by a Hunter, Smoker, Jockey or Charger: the camera behind the survivor, who
    // is drawn as `self_hold` says ([Obs] the game shows the pinned survivor in third person).
    bool third_person = false;
    net::BodyAction self_action = net::BodyAction::None;  // v0.62.8
    int self_action_on = -2, s_reviving_who = -2;  // v0.63.0 whom: -1 yourself, 0.. a bot
    bool s_reviving = false;
    float revive_hold = 0, revive_takes = 5.f;  // v0.65.0 how long the player has been lifting, of how long
    uint8_t hold_moves = 0;                     // v0.66.0 ent::Effects::Hold: what a volume of the map makes them do
    int pressing = -1;                          // v0.66.0 the button they hold down (func_button_timed), and how far it is
    float pressing_frac = 0;
    static bool s_water_slows = true;           // v0.65.0 [Bin] the scripts' WaterSlowsMovement (1 unless they say)
    outside::View outside_view;                 // v0.65.0 the camera behind one's own survivor
    spectate::Spectator spec;                   // v1.0.5 what a player sees whose survivor is dead (docs/SPEC_spectator.md)
    spectate::Subject spec_of;                  // whom the camera is about
    spectate::Input spec_in;
    float spec_from[3] = {0, 0, 0}, spec_dead_for[8] = {};
    bool vm_borrowed = false;                   // the viewmodel is that of the teammate whose eyes the view goes through
    viewmotion::Bob view_bob;                   // v1.0.6
    int vm_of = -1;
    uint32_t vm_shots = 0;
    outside::Why outside_why = outside::Why::None;
    float outside_other[3] = {0, 0, 0};         // towards what the hands are on; the carrying Charger's velocity
    SurvivorBots::Hold self_hold;
    // v0.51.1 the flashlight (render/flashlight.h).
    bool flashlight_on = false;
    static render::Flashlight flash;
    static flashlight::Aim flash_aim;
    // v0.66.0 the light on the player while held or hanging (game/cinematic_light.h).
    static cinelight::Cinematic cine;
    cinelight::Input cine_in;
    infected::Pin pin_now = infected::Pin::None;  // v0.66.0 what holds the player this frame
    static render::Flashlight cine_light;
    bool day_map = false;    // v0.66.6 worldspawn "timeofday" 2 to 4
    float fired_ago = 1e9f;  // v0.51.2: seconds since the player last fired  // v0.51.2 [Bin] where it sits (game/flashlight_aim.h)
    // Player-clip brushes are invisible walls the game uses for map bounds and to back props:
    // [SDK] MASK_PLAYERSOLID includes them, so a survivor is blocked by them (v0.43: on by
    // default; SELECT+L still toggles them in walk mode for looking around).
    bool clips = true;
    pl.mp.mask = vmapfmt::MASK_PLAYERSOLID;
    // v0.43.2: the round starts (a new map, or the map started over): the director, the
    // talker's contexts, the wandering population and the survivor's progress all start afresh.
    // Before this, starting over kept a running panic wave, which then came at the start.
    // v0.56.0: the game mode (mp_gamemode) the menu started, its table ([Data]
    // scripts/gamemodes.txt) and the rules its convars set, read each frame (scripts can
    // change convars too).
    auto apply_mode = [&](const char* name) {
        game_mode = name;
        cvar::reset();
        // [Bin] the mode's convars from the defaults: its base mode's block, then its own.
        const auto cv = mode_table.convars(name);
        for (const auto& kv : cv) cvar::set(kv.first.c_str(), kv.second.c_str());
        mode_rules.read();
        mode_rules.realism = mode_table.is_realism(name);
        mode_rules.witch_shotgun_bonus = !(mode_table.is_realism(name) || !strcasecmp(name, "mutation8") || !strcasecmp(name, "mutation12"));
        const modes::Mode* md = mode_table.find(name);
        LOGI("mode: %s (base %s), %u convars%s", name, md ? md->base.c_str() : "?", static_cast<unsigned>(cv.size()),
             md ? "" : " (not in the mode table)");
    };
    // v1.1.0 A chapter of the mode being played: what it is worth in Versus, and the one after it ("": it is the last).
    auto chapter_of = [&](const std::string& map, std::string* next) -> const menu::Chapter* {
        for (const menu::Campaign& c : ui.campaigns)
            for (size_t k = 0; k < c.chapters.size(); ++k)
                if (c.chapters[k].map == map) {
                    if (next) *next = k + 1 < c.chapters.size() ? c.chapters[k + 1].map : std::string();
                    return &c.chapters[k];
                }
        return nullptr;
    };
    auto versus_points = [&](const std::string& map) {
        for (const menu::Campaign& c : ui.campaigns)
            for (size_t k = 0; k < c.chapters.size(); ++k)
                if (c.chapters[k].map == map)
                    // [Data] the last chapter is worth 800, each one before it 100 less (for data from before 1.1.0, which does not say).
                    return c.chapters[k].versus_points > 0 ? c.chapters[k].versus_points : 800 - 100 * static_cast<int>(c.chapters.size() - 1 - k);
        return 400;
    };
    auto new_rounds = [&](const std::string& map) {
        const char* gm = game_mode.c_str();
        const bool table = mode_table.size() > 0;
        const demo::RoundPlay::Kind k = !table                           ? net::RoundKind::None
                                        : mode_table.is_survival(gm)     ? net::RoundKind::Survival
                                        : mode_table.is_scavenge(gm)     ? net::RoundKind::Scavenge
                                        : mode_table.is_versus(gm)       ? net::RoundKind::Versus
                                                                         : net::RoundKind::None;
        rounds.new_game(k, table && mode_table.player_controlled_zombies(gm), ui.rounds(), versus_points(map));
        s_pz.new_game();
        s_chapter_after.clear();
    };
    // v0.53: the director's options from the game's own scripts: MapScript (<map>.nut, run
    // when the round starts) and LocalScript (BeginScript's), read by key name.
    static float script_opts_t = 0;
    auto refresh_script_options = [&]() {
        script_opts_t = 0;
        if (!kUseGameScripts || !scripts.ready()) {
            dir.set_script_options(nullptr, nullptr, nullptr, nullptr);
            dir.set_mutation_options(director::Options());
            return;
        }
        const char* names[director::kKeyCount];
        for (int k = 0; k < director::kKeyCount; ++k) names[k] = director::key_name(static_cast<director::Key>(k));
        float v[director::kKeyCount];
        bool has[director::kKeyCount];
        // v0.56.1 [Bin] the four scopes' DirectorOptions, as director_base's GetDirectorOptions()
        // stacks them (ChallengeScript, LocalScript, MapScript, DirectorScript).
        director::Options layer[4];
        bool hl[4];
        static const char* const kScopes[4] = {"ChallengeScript", "LocalScript", "MapScript", "DirectorScript"};
        for (int s = 0; s < 4; ++s) {
            hl[s] = scripts.read_numbers(kScopes[s], names, director::kKeyCount, v, has);
            for (int k = 0; k < director::kKeyCount; ++k)
                if (has[k]) layer[s].set(static_cast<director::Key>(k), v[k]);
        }
        {  // v0.66.0 [Bin] how many commons make a horde for the music (a finale's scripts want fewer)
            static const char* const kSizes[3] = {"MusicDynamicMobSpawnSize", "MusicDynamicMobStopSize", "MusicDynamicMobScanStopSize"};
            static const int kUsual[3] = {25, 8, 3};
            bool set[3] = {};
            for (int k = 0; k < 3; ++k) s_music_sizes[k] = static_cast<uint8_t>(kUsual[k]);
            for (int s = 0; s < 4; ++s) {
                float mv[3];
                bool mh[3];
                if (!scripts.read_numbers(kScopes[s], kSizes, 3, mv, mh)) continue;
                for (int k = 0; k < 3; ++k)
                    if (mh[k] && !set[k]) set[k] = true, s_music_sizes[k] = static_cast<uint8_t>(mv[k] < 0 ? 0 : mv[k] > 255 ? 255 : mv[k]);
            }
        }
        s_water_slows = true;
        for (int s = 0; s < 4; ++s) {  // v0.65.0 [Bin] 0x10274476
            static const char* const kWater[1] = {"WaterSlowsMovement"};
            float wv = 1.f;
            bool wh = false;
            scripts.read_numbers(kScopes[s], kWater, 1, &wv, &wh);
            if (!wh) continue;
            s_water_slows = wv != 0.f;
            break;
        }
        s_rescues = rescues_allowed();
        dir.set_script_options(hl[0] ? &layer[0] : nullptr, hl[1] ? &layer[1] : nullptr, hl[2] ? &layer[2] : nullptr,
                               hl[3] ? &layer[3] : nullptr);
        // v0.66.0 a mutation's own ("cm_CommonLimit" ...), the first of the scopes that sets each.
        director::Options mutation;
        const char* cm_names[director::kKeyCount];
        director::Key cm_keys[director::kKeyCount];
        int cm_n = 0;
        for (int k = 0; k < director::kKeyCount; ++k)
            if (const char* cn = director::mutation_key_name(static_cast<director::Key>(k))) {
                cm_names[cm_n] = cn;
                cm_keys[cm_n++] = static_cast<director::Key>(k);
            }
        for (int s = 3; s >= 0; --s) {
            if (!scripts.read_numbers(kScopes[s], cm_names, cm_n, v, has)) continue;
            for (int k = 0; k < cm_n; ++k)
                if (has[k]) mutation.set(cm_keys[k], v[k]);
        }
        dir.set_mutation_options(mutation);
    };
    s_refresh_options = refresh_script_options;  // v0.56.1: for the stage hook
    static bool chapter_changed = false;  // v0.66.0 this round follows another chapter
    // v0.66.0 [Bin] being brought back by a defibrillator is as hard on a survivor as going down, on Easy and
    // Normal in the modes based on co-op.
    // v1.0.6 [Data] gamemodes.txt: the convars with which a mode changes the numbers of the survivors, the director and the
    // infected ([Bin] their defaults); read again once a second, as a script may set them too.
    struct BodyNumbers {
        float decay = 0.27f, kit = 0.8f, pills = 50.f;
        int down = 2;
        void to(player::Player& p) const {
            p.tune.temp_decay_rate = decay;
            p.tune.first_aid_heal_percent = kit;
            p.tune.pain_pills_health = pills;
            p.tune.max_incapacitated_count = down;
        }
    } body_numbers;
    bool endless_ammo = false;  // [Bin] 0x102c8eba sv_infinite_primary_ammo: the first weapon's reserve does not run out
    auto mode_numbers = [&]() {
        const auto cv = [](const char* name, float usual) { return cvar::get_float(name, usual); };
        body_numbers.decay = cv("pain_pills_decay_rate", 0.27f);
        body_numbers.kit = cv("first_aid_heal_percent", 0.8f);
        body_numbers.pills = cv("pain_pills_health_value", 50.f);
        body_numbers.down = static_cast<int>(s_rules.has[mutation::kMostDown] ? s_rules.v[mutation::kMostDown] : cv("survivor_max_incapacitated_count", 2.f));
        endless_ammo = cv("sv_infinite_primary_ammo", 0.f) != 0.f;
        static const director::Tuning usual;
        director::Tuning& t = dir.tune;
        t.intensity_decay_time = cv("intensity_decay_time", usual.intensity_decay_time);
        t.relax_min = cv("director_relax_min_interval", usual.relax_min);
        t.relax_max = cv("director_relax_max_interval", usual.relax_max);
        t.no_mobs = cvar::get_bool("director_no_mobs", false);
        t.mobs_behind_chance = static_cast<int>(cv("z_spawn_mobs_behind_chance", static_cast<float>(usual.mobs_behind_chance)));
        t.special_respawn = cv("director_special_respawn_interval", usual.special_respawn);
        t.special_initial_min = cv("director_special_initial_spawn_delay_min", usual.special_initial_min);
        t.special_initial_max = cv("director_special_initial_spawn_delay_max", usual.special_initial_max);
        t.wander_density = cv("z_wandering_density", usual.wander_density);
        {  // v1.1.0
            static const char* const kLimit[special::kClassCount] = {nullptr, "z_smoker_limit", "z_boomer_limit", "z_hunter_limit", "z_spitter_limit",
                                                                     "z_jockey_limit", "z_charger_limit", nullptr, nullptr};
            for (int c = 0; c < special::kClassCount; ++c)
                if (kLimit[c]) t.class_limit[c] = static_cast<int>(cv(kLimit[c], 1.f));
            t.team_specials = static_cast<int>(cv("z_max_player_zombies", 4.f));
            t.team_respawn = cv("versus_special_respawn_interval", 20.f);
        }
        if (map.ok) {  // v1.0.6 [Bin] client.dll 0x101d4c15, 0x101d4cae, 0x101d4d88, 0x101cd5c6: all but a -1 stands for the map's (Nightmare)
            vmapfmt::Fog f = world.map_fog();
            if (cvar::get_bool("fog_override", false)) {
                const auto over = [&cv](const char* name, float* v) {
                    const float is = cv(name, -1.f);
                    if (is != -1.f) *v = is;
                };
                f.enabled = cvar::get_bool("fog_enable", true);
                over("fog_start", &f.start);
                over("fog_end", &f.end);
                over("fog_maxdensity", &f.max_density);
                float rgb[3];
                if (sscanf(cvar::get("fog_color"), "%f %f %f", &rgb[0], &rgb[1], &rgb[2]) == 3)
                    for (int k = 0; k < 3; ++k)
                        if (rgb[k] >= 0.f && rgb[k] <= 255.f) f.color[k] = rgb[k] / 255.f;
            }
            const vmapfmt::Fog& is = world.fog();
            if (f.enabled != is.enabled || f.start != is.start || f.end != is.end || f.max_density != is.max_density || memcmp(f.color, is.color, sizeof f.color)) {
                world.set_fog(f);
                LOGI("fog: the mode's, %s, %.0f to %.0f, %.2f", f.enabled ? "on" : "off", f.start, f.end, f.max_density);
            }
        }
        // [Bin] 0x10266340 the mode's word in place of z_tank_health, before the difficulty's share.
        chars.set_numbers(cv, dir.option(director::kZombieTankHealth, cv("z_tank_health", 4000.f)));
    };
    auto brought_back = [&](player::Player& p) {
        if (s_rules.on(mutation::kFades)) player::fade(p);  // v1.0.6 [Bin] 0x1031f630, 0x102cdc33
        if (ui.difficulty() <= 1 && (!mode_table.size() || mode_table.is_coop(game_mode.c_str()))) p.felt.event(5);
    };
    auto start_round = [&]() {
        const float mob_in = dir.mob_timer();
        dir.start(ui.difficulty(), static_cast<uint32_t>(plat::now_us()) | 1u);
        if (chapter_changed) dir.carry_mob_timer(mob_in);  // v0.66.0 [Bin]
        chapter_changed = false;
        const bool table = mode_table.size() > 0;
        dir.set_survival(table && mode_table.is_survival(game_mode.c_str()));  // v0.57.1
        dir.set_tempo_locked(table && (mode_table.is_versus(game_mode.c_str()) || mode_table.is_scavenge(game_mode.c_str())));  // v0.66.0 [Bin]
        dir.set_teams(table && (mode_table.is_versus(game_mode.c_str()) || mode_table.is_scavenge(game_mode.c_str()) || mode_table.player_controlled_zombies(game_mode.c_str())));
        // v0.56.0: the survivor's damage rules follow the chosen difficulty too ([Bin] z_difficulty
        // is one setting); before this only the director and the scripts used it.
        pl.difficulty = static_cast<tune::Difficulty>(ui.difficulty());
        {
            // [Bin] z_difficulty's values (scripts read Convars.GetStr("z_difficulty")).
            static const char* const kZd[4] = {"Easy", "Normal", "Hard", "Impossible"};
            const int di = ui.difficulty() < 0 ? 0 : ui.difficulty() > 3 ? 3 : ui.difficulty();
            cvar::set("z_difficulty", kZd[di]);
        }
        dir.set_map(round_map.c_str());
        collision.clear_boxes();  // the map fixes' clips of the last round (start_round_scripts)
        s_finale_state = 0;
        chars.set_difficulty(static_cast<int>(ui.difficulty()));  // v0.51: the bosses' numbers
        // v0.59.1 [Bin] the chapter's place in its campaign ([Data] the missions file's chapter order) for
        // the MaxSpecials default.
        for (const menu::Campaign& c : ui.campaigns)
            for (size_t k = 0; k < c.chapters.size(); ++k)
                if (c.chapters[k].map == round_map) {
                    s_chapter = static_cast<int>(k);  // v0.63.0
                    dir.set_progress(static_cast<int>(k), static_cast<int>(c.chapters.size()));
                }
        talk.reset_contexts();
        for (const TalkSound& t : talk_sounds)
            if (t.voice) sounds.stop(t.voice, 0.1f);
        talk_sounds.clear();
        talkers.start();
        {   // v1.0.6 [Bin] what the game adds to the map as it starts (game/map_notes.h): what the survivors remark
            // on, and the clips of later updates, which the scripts' start puts in (start_round_scripts).
            map_updates.clear();
            char np[160];
            snprintf(np, sizeof np, "%s/maps/%s_commentary.txt", kDataDir, round_map.c_str());
            plat::FileData nf;
            int spots = 0;
            if (!round_map.empty() && plat::read_file(np, &nf)) {
                mapnotes::read(reinterpret_cast<const char*>(nf.data), nf.size, [&](const std::string& cls, const std::string& keys) {
                    if (strcasecmp(cls.c_str(), "info_remarkable")) {
                        map_updates.push_back({cls, keys});
                        return;
                    }
                    float at[3] = {0, 0, 0};
                    if (sscanf(mapnotes::value(keys, "origin").c_str(), "%f %f %f", &at[0], &at[1], &at[2]) != 3) return;
                    talkers.spot(at, mapnotes::value(keys, "contextsubject"));
                    ++spots;
                });
                nf.release();
            }
            LOGI("map notes: %d things to remark on, %u later changes", spots, static_cast<unsigned>(map_updates.size()));
        }
        map_progress_reset = true;
    };
    // v0.66.0 where the round's infected come from (app/spawning.h), once its entities stand and its
    // scripts have run.
    auto start_spawning = [&]() {
        if (!map.ok || round_map.empty() || s_net.client()) return;
        const char* gm = game_mode.c_str();
        const bool table = mode_table.size() > 0, versus = table && mode_table.is_versus(gm);
        if (versus && map.nav.ok()) {
            // v0.51 the one Tank and Witch of a map ([Bin] only in the modes based on versus; v0.66.0: in the
            // others they wait along the way): the chapter's place picks their ranges and chances.
            int kind = 1;
            for (const menu::Campaign& c : ui.campaigns)
                for (size_t k = 0; k < c.chapters.size(); ++k)
                    if (c.chapters[k].map == round_map) kind = k == 0 ? 0 : k + 1 == c.chapters.size() ? 2 : 1;
            const menu::Chapter* ch = chapter_of(round_map, nullptr);
            if (rounds.told().second) dir.same_bosses(map.nav.max_flow());  // v1.1.0
            else dir.plan_bosses(kind, map.nav.max_flow(), ch ? ch->boss : nullptr);
            LOGI("director: bosses for %s (%s map): Tank %s%.0f, Witch %s%.0f of %.0f", round_map.c_str(),
                 kind == 0 ? "first" : kind == 2 ? "finale" : "middle", dir.tank_flow() < 0 ? "none " : "at ",
                 dir.tank_flow() < 0 ? 0.f : dir.tank_flow(), dir.witch_flow() < 0 ? "none " : "at ",
                 dir.witch_flow() < 0 ? 0.f : dir.witch_flow(), map.nav.max_flow());
        }
        spawning.start({&chars, &collision, &map.nav, &ents, &dir}, !table || mode_table.is_coop(gm), !versus,
                       static_cast<uint32_t>(plat::now_us()) | 1u);
    };
    // v0.56.1: the round's script work, in the VM start_entities() made. Before 0.56.1 this ran
    // in start_round(), into the VM start_entities() then replaced, so no map script ever ran
    // in the live VM and round_start never reached it.
    auto start_round_scripts = [&]() {
        if (!kUseGameScripts || !scripts.ready() || round_map.empty()) {
            dir.set_script_options(nullptr, nullptr, nullptr, nullptr);
            return;
        }
        // v0.53 [SDK] the map's own script, if it has one, into MapScript.
        scripts.run_file_into(round_map.c_str(), "MapScript");
        refresh_script_options();
        // v0.53.4: the round's events; the map fixes make their clips on round_start (made
        // afresh each round, as the game's entities are; start_round cleared the old ones).
        s_blockers = ents.blockers();
        for (const std::pair<std::string, std::string>& u : map_updates)  // v1.0.6 (the joined players get them from here)
            if (!strcasecmp(u.first.c_str(), "env_player_blocker") || !strcasecmp(u.first.c_str(), "env_physics_blocker")) ents.spawn(u.first.c_str(), u.second.c_str());
        if (ents.blockers() > s_blockers) LOGI("map notes: %d clips", ents.blockers() - s_blockers);
        s_blockers = ents.blockers();
        scripts.run_code("::__left_safe_area <- false;");
        scripts.fire_event("round_start");
        if (ents.blockers() > s_blockers) LOGI("script: %d clips from the map fixes", ents.blockers() - s_blockers);
    };
    // Puts the player on the map's spawn (eye position stored in the .vmap).
    // v0.60.0 the end of a chapter (app/end_screens.h): [Bin] the change level starts at the
    // changelevel think after the door shuts; the players stop and the stats panel opens over
    // the frozen frame as it blurs in (cl_transition_blur_fade_time 2.0, pow(f, 0.7)); the
    // next map loads ChangeLevelNow's 0.5 s plus changelevel_pause_interval (8) later.
    constexpr float kTransitionBlurTime = 2.0f, kTransitionBlurPow = 0.7f;
    constexpr float kTransitionFade = 0.5f + 8.f;
    static ends::Art end_art;
    static ends::FreezeFrame freeze;
    static ends::Crawl crawl;
    ends::TransitionView transition_view;
    bool transition_frozen = false;  // the frame was captured
    // v0.60.0 the escape: [Bin] func_timescale (game/time_scale.h), each entity's started flag;
    // point_viewcontrol_multiplayer (every player's view through the camera, a cut);
    // FinaleEscapeForceSurvivorPositions (the survivors held, out of sight [Ours]).
    timescale::Blend time_scale;
    std::map<int, bool> timescale_started;
    int outro_camera = -1;
    float outro_fov = 90.f;
    bool escape_held = false;
    bool rescue_here = false;  // v0.66.3 [Bin] (director + 0x164) the rescue waits for the survivors
    bool crawl_skip = false;
    bool invite_note = false;  // v1.0.3
    // v0.62.8 [Bin] gameui.dll 0x1000bde6: going on to a chapter after the first, the loading
    // screen draws no poster: the stats panel stays up over the blurred frame until the next
    // map is in, its highlights changing every 10 s.
    static bool transition_loading = false;
    static uint64_t transition_us = 0;  // when the panel opened
    static ends::TransitionView* s_load_view = nullptr;
    static ends::Art* s_load_art = nullptr;
    static ends::FreezeFrame* s_load_freeze = nullptr;
    struct LoadPanel {
        // v0.67.0 nothing else runs while a map loads: the other players hear that this one is still there, and the
        // Vita stays awake.
        static void alive() {
            if (s_mp.active()) s_mp.still_here(static_cast<double>(plat::now_us()) / 1e6);
            s_voice.pause();  // v1.0.6 what was said meanwhile could not be sent
            plat::stay_awake();
        }
        static void draw(int swaps) {
            const uint64_t now = plat::now_us();
            s_load_view->time = static_cast<double>(now - transition_us) / 1e6;
            for (int k = 0; k < swaps; ++k) {
                glViewport(0, 0, kScreenW, kScreenH);
                glClearColor(0, 0, 0, 1);
                glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
                render::hud_begin(kScreenW, kScreenH);
                s_load_freeze->draw(1.f, kScreenW, kScreenH);
                ends::draw_transition(*s_load_art, *s_load_view, kScreenW, kScreenH);
                render::hud_end();
                vglSwapBuffers(GL_FALSE);
            }
        }
        // Between a map's textures: [SDK] the spinner steps at 10 Hz.
        static void tick() {
            alive();
            static uint64_t last = 0;
            if (!transition_loading || plat::now_us() - last < 100000) return;
            draw(1);
            last = plat::now_us();
        }
    };
    s_load_view = &transition_view;
    s_load_art = &end_art;
    s_load_freeze = &freeze;
    textures.on_texture = &LoadPanel::tick;
    auto transition_load_begin = [&]() {
        if (!transition_frozen || !end_art.loaded) return;
        transition_loading = true;
        freeze.release_full();
    };
    auto transition_load_end = [&]() {
        transition_loading = false;
        transition_frozen = false;
        freeze.release();
    };
    // v0.62.8 a survivor's numbers this chapter (-1 the player), in the highlights' order.
    auto chapter_numbers = [&](int r, int32_t out[ends::kChapterStats]) {
        const demo::InfectedCrowd::Tally& t = chars.tally(r);
        out[ends::kTankDamage] = static_cast<int32_t>(t.tank_damage + 0.5f);
        out[ends::kMeleeKills] = t.melee;
        out[ends::kWitchDamage] = static_cast<int32_t>(t.witch_damage + 0.5f);
        out[ends::kInfectedKilled] = t.commons + t.specials;
        out[ends::kSpecialsKilled] = t.specials;
        out[ends::kHeadshots] = t.headshots;
    };
    // v0.60.0 the stats panel's text ([Data] TransitionStatsSurvivor.res and its strings): the
    // title, "Loading: "<campaign>" - <next chapter>" (#L4D_s_loading), and the highlights
    // (v0.62.8 all of them: ends::chapter_highlights).
    auto build_transition_view = [&](const std::string& next) {
        ends::TransitionView v;
        v.title = game_feed.text_for("#L4D_ReportScreen_Title_Safe");
        v.loading = game_feed.text_for("#L4D360UI_Loading");
        for (const menu::Campaign& c : ui.campaigns)
            for (const menu::Chapter& ch : c.chapters)
                if (ch.map == next) {
                    const std::string ct = game_feed.text_for(c.title.c_str()), cn = game_feed.text_for(ch.name.c_str());
                    v.next_map = game_feed.text_for("#L4D_s_loading", ct.c_str(), cn.c_str());
                }
        std::vector<ends::ChapterRow> team;
        const std::string me = plat::user_name();
        for (int r = pl_absent ? 0 : -1; r < bots.count() && r < (pl_absent ? 4 : 3); ++r) {
            const char* who = r < 0 ? survivor_name.c_str() : bots.name(r);
            ends::ChapterRow row;
            row.name = r < 0 && !me.empty() ? me : std::string(demo::survivor_shown_name(who));
            if (!s_net.client() || !s_net.chapter_stats(who, row.v)) chapter_numbers(r, row.v);
            team.push_back(row);
        }
        v.highlights = ends::chapter_highlights(team, [&](const char* t) { return game_feed.text_for(t); });
        return v;
    };
    // v0.60.0: the chapter's tallies into the campaign's statistics, then cleared (before a
    // respawn, which starts the survivors afresh, and before the stats crawl).
    auto fold_stats = [&]() {
        for (int r = -1; r < bots.count() && r + 1 < demo::InfectedCrowd::kTallies; ++r) {
            const char* who = r < 0 ? survivor_name.c_str() : bots.name(r);
            if (!who || !*who) continue;
            const demo::InfectedCrowd::Tally& t = chars.tally(r);
            using special::Class;
            auto k = [&](Class c) { return t.killed[static_cast<int>(c)]; };
            stat_add(who, cstats::CommonKilled, t.commons);
            // [Est] the Special Infected: the six classes (not the Tank or the Witch).
            stat_add(who, cstats::SpecialsKilled, k(Class::Smoker) + k(Class::Boomer) + k(Class::Hunter) + k(Class::Spitter) + k(Class::Jockey) +
                                                      k(Class::Charger));
            stat_add(who, cstats::HuntersKilled, k(Class::Hunter));
            stat_add(who, cstats::BoomersKilled, k(Class::Boomer));
            stat_add(who, cstats::SmokersKilled, k(Class::Smoker));
            stat_add(who, cstats::ChargersKilled, k(Class::Charger));
            stat_add(who, cstats::JockeysKilled, k(Class::Jockey));
            stat_add(who, cstats::SpittersKilled, k(Class::Spitter));
            stat_add(who, cstats::TanksKilled, k(Class::Tank));
            stat_add(who, cstats::WitchesKilled, k(Class::Witch));
            stat_add(who, cstats::MeleeKills, t.melee);
            stat_add(who, cstats::Shots, t.shots);
            stat_add(who, cstats::Hits, t.hits);
            stat_add(who, cstats::Headshots, t.hit_headshots);
            stat_add(who, cstats::TankDamage, static_cast<int>(t.tank_damage + 0.5f));
            stat_add(who, cstats::WitchDamage, static_cast<int>(t.witch_damage + 0.5f));
            player::Player& p = r < 0 ? pl : bots.body(r);
            stat_add(who, cstats::DamageTaken, static_cast<int>(p.damage_taken + 0.5f));
            p.damage_taken = 0;
        }
        chars.reset_tallies();
    };
    bool test_alone = false;  // v1.0.1 a test's round without the bots (bench::Play::alone)
    // v1.0.6 what the last chapter handed on (game/handover.h); it is given again whenever this one starts over.
    struct Handed {
        std::string map;                                // for this chapter; "": there is nothing
        std::string who;                                // the player's survivor
        std::string mark;                               // the landmark's name
        float was[3] = {0, 0, 0};                       // ... and where it stood
        std::vector<Pickups::Left> things;
        std::vector<SurvivorBots::Carried> team;  // the player too
        bool arrived = false;                           // they have come in: from now on the chapter starts over
        const SurvivorBots::Carried* of(const char* name) const {
            for (const SurvivorBots::Carried& c : team)
                if (!strcasecmp(c.name, name)) return &c;
            return nullptr;
        }
    } handed;
    auto hand_on = [&](const char* next) {
        Handed h;
        h.map = next;
        h.who = survivor_name;
        stash();
        SurvivorBots::Carried all[SurvivorBots::kMax + 1];
        SurvivorBots::carry(survivor_name.c_str(), pl, inv, &all[0]);
        h.team.assign(all, all + 1 + bots.carry(all + 1, SurvivorBots::kMax));
        if (s_net.client()) return h;  // what lies there is the host's to bring
        h.mark = ents.landmark_to(next);
        if (!pickups_ok || !map.nav.ok() || !ents.landmark(h.mark.c_str(), h.was)) {
            LOGI("chapter: no landmark to %s, nothing goes along but what the team carries", next);
            return h;
        }
        const handover::Rooms rooms = map.nav.saferooms();
        const int room = handover::room_at(rooms, h.was);
        if (room < 0) return h;
        const handover::Box box = handover::around(rooms[static_cast<size_t>(room)], handover::kAround);
        pickups.leftovers(ents, box, &h.things);
        for (int k = -1; k < bots.count(); ++k) {  // [Bin] 0x102b80fa what is in the hands leaves them
            const player::Player& p = k < 0 ? pl : bots.body(k);
            const items::Held& held = (k < 0 ? inv : bots.inventory(k)).slot(items::kCarried);
            if (!held.kind || p.life == player::Life::Dead || !box.holds(p.mv.pos)) continue;
            if (!handover::prop_goes_along(held.kind->cls.c_str()) && held.kind->cls != "weapon_cola_bottles") continue;
            Pickups::Left l;
            l.kind = held.kind;
            l.put_down = l.in_hand = true;
            l.held = held;
            l.held.spawner = -1;
            memcpy(l.pos, p.mv.pos, sizeof l.pos);
            l.pos[2] += 40.f;  // [Ours] about where the hands are
            h.things.push_back(l);
        }
        LOGI("chapter: %d things go along to %s (landmark %s)", static_cast<int>(h.things.size()), next, h.mark.c_str());
        return h;
    };
    // v1.0.6 the medicine ahead becomes what the team needs (game/pill_change.h).
    pills::Change medicine;
    const auto medicine_is = [&](int i) {
        const items::Kind* k = pickups.kind(i);
        if (!k || !pickups.lies(i, ents)) return pills::Is::Gone;
        if (k->cls == "weapon_first_aid_kit") return pills::Is::Kit;
        if (k->cls == "weapon_defibrillator") return pills::Is::Defibrillator;
        return k->cls == "weapon_pain_pills" || k->cls == "weapon_adrenaline" ? pills::Is::Pills : pills::Is::Gone;
    };
    auto medicine_begins = [&]() {
        std::vector<pills::Thing> lie;
        const bool on = pickups_ok && map.ok && map.nav.ok() && !s_net.client() && ui.difficulty() < 3 && s_rules.on(mutation::kPills, true) &&
                        cvar::get_bool("director_convert_pills", true) && (!mode_table.size() || mode_table.is_coop(game_mode.c_str()));
        for (int i = 0; on && i < pickups.count(); ++i) {
            float at[3];
            if (medicine_is(i) == pills::Is::Gone || !pickups.position(i, ents, at, true)) continue;
            pills::Thing t;
            t.item = i;
            t.flow = map.nav.flow(map.nav.nearest_area(at, 10000.f));
            if (t.flow != navm::NavMesh::kNoFlow) lie.push_back(t);
        }
        if (on) LOGI("medicine: %d lie on the way", static_cast<int>(lie.size()));
        medicine.start(std::move(lie));
    };
    // v1.1.0 who sits in place `slot` of the lobby: their PSN name, "" nobody.
    static auto own_name = []() -> const std::string& {
        static std::string me;
        if (me.empty()) me = plat::user_name();
        return me;
    };
    static auto round_name = [](int slot) -> const char* {
        if (!s_net.active()) {
            static std::string me;
            if (slot == 0 && me.empty()) me = plat::user_name();
            return slot == 0 ? me.c_str() : "";
        }
        return s_mp.name_at(slot);
    };
    // ... and who plays survivor `c` now: "" a bot (its player plays the infected in this half).
    static auto plays_survivor = [](int c) -> const char* {
        const int slot = s_net.active() ? s_mp.slot_of(c) : -1;
        return slot < 0 || rounds.infected(slot) ? "" : s_mp.name_of(c);
    };
    {
        demo::RoundPlay::Hooks rh;
        rh.sound = [](const char* n) { s_play_own(n); };
        rh.text = [](const char* t, const char* a, const char* b) { return game_feed.text_for(t, a, b); };
        rh.name = [](int slot) { return std::string(round_name(slot)); };
        rounds.init(kDataDir, rh);
        demo::PlayInfected::Hooks ph;  // v1.1.0 who plays the infected
        ph.sound = rh.sound;
        ph.text = [](const char* t, const char* a) { return game_feed.text_for(t, a); };
        ph.tell = [&](int slot, const net::PzSelfMsg& m) { s_net.pz_self(slot, m); };
        ph.ask = [&](const net::PzActMsg& m) { s_net.pz_act(m); };
        ph.tell_ghosts = [&](int slot, const net::GhostsMsg& m) { s_net.ghosts(slot, m); };
        ph.tell_board = [&](const net::BoardMsg& m) {
            s_score.heard(m);
            s_net.board(m);
        };
        ph.born = [&](int slot, special::Class c, uint32_t) {
            if (c == special::Class::Tank) game_feed.notice("#L4D_tank_is_becoming", round_name(slot));
        };
        ph.tank = [&](int) {};
        ph.key = [&](const char* binding, float right, float mid, float h) {
            demo::HintKey k;
            render::HudIcon ic;
            if (!demo::hint_key(binding, 0, &k) || !hud_icons.find(k.icon, &ic) || ic.h <= 0) return;
            const float wide = h * ic.w / ic.h;
            render::hud_icon(ic, right - wide, mid - h * 0.5f, wide, h, 0xFFFFFFFFu);
            if (k.text[0] && hint_font.ok())
                render::hud_text(hint_font, roundf(right - wide * 0.5f - hint_font.width(k.text) * 0.5f) - 1, roundf(mid - static_cast<float>(hint_font.h.cell) * 0.5f) - 1, 0x000000FFu, k.text, false);
        };
        s_pz.init(ph);
        plat::FileData rf;
        if (plat::read_file(kRecords, &rf)) {
            rounds.records().read(reinterpret_cast<const char*>(rf.data), rf.size);
            rf.release();
        }
    }
    auto pz_place = [&]() {  // v1.1.0 the map, for who plays the infected
        demo::PlayInfected::Place w;
        w.solid = &collision;
        w.nav = map.nav.ok() ? &map.nav : nullptr;
        w.crowd = &chars;
        w.ladders = ladders.empty() ? nullptr : ladders.data();
        w.ladder_count = static_cast<int>(ladders.size());
        w.ents = s_net.client() ? nullptr : &ents;
        return w;
    };
    // v1.1.0 The host, before a half begins (and before its map is told to the others): who plays the infected in it.
    auto take_sides = [&]() {
        if (s_net.client()) return;
        for (int k = 1; k < net::kMaxPlayers; ++k) rounds.seat(k, s_net.active() && round_name(k)[0]);
        for (int k = 0; k < net::kMaxPlayers; ++k) {
            const bool on = rounds.infected(k) && (k == 0 || (s_net.active() && round_name(k)[0]));
            s_net.set_infected(k, on);
            s_pz.set_player(k, on);
        }
        s_pz.set_self(0);
        s_pz.begin();
        pl_absent = s_pz.infected(0);
    };
    auto respawn = [&]() {
        take_sides();
        fold_stats();
        if (ents.stats().entities) ents.log_ignored();
        s_begins = s_net.client() ? !s_net_brought : handed.map != round_map;  // v1.0.6 [Bin] 0x1025bf30
        for (const auto& s : s_own_sounds) sounds.stop(s.second);
        s_own_sounds.clear();
        if (!round_map.empty()) start_round();  // before the map's scripts, which talk to the director
        plat::heap_mark("round start: director");
        start_entities();  // the map's scripts start over
        if (!s_net.client()) start_round_scripts();  // v0.56.1; v0.61.0 a client runs none (the host's inputs come instead)
        read_rules();
        mode_numbers();
        plat::heap_mark("entities, animated props, scripts, decals");
        cam = map.spawn;
        float feet[3] = {map.spawn.pos.x, map.spawn.pos.y, map.spawn.pos.z - vmapfmt::kStartAboveFeet};
        // v0.57.1 [Data] info_survivor_position "GameMode": in survival and scavenge the team
        // starts at the positions kept for that mode (c1m4's survival_spawnpoints), the lowest
        // "Order" first ([Est] the player on the first that fits).
        if (mode_table.size() && (mode_table.is_survival(game_mode.c_str()) || mode_table.is_scavenge(game_mode.c_str()))) {
            const char* want = mode_table.is_survival(game_mode.c_str()) ? "survival" : "scavenge";
            int best = -1, best_order = 1 << 30;
            for (uint32_t e = 0; e < ents.count(); ++e) {
                if (!ents.is_class(static_cast<int>(e), "info_survivor_position")) continue;
                if (strcasecmp(ents.value(static_cast<int>(e), "GameMode").c_str(), want) != 0) continue;
                const int ord = atoi(ents.value(static_cast<int>(e), "Order").c_str());
                if (ord < best_order) {
                    best_order = ord;
                    best = static_cast<int>(e);
                }
            }
            if (best >= 0) {
                ents.position(best, feet);
                float a0 = 0, a1 = 0, a2 = 0;
                if (sscanf(ents.value(best, "angles").c_str(), "%f %f %f", &a0, &a1, &a2) == 3) cam.yaw_deg = a1;
                cam.pos.x = feet[0];
                cam.pos.y = feet[1];
                cam.pos.z = feet[2] + pl.mp.eye_height;
                LOGI("spawn: the %s start position", want);
            }
        }
        player::spawn(pl, feet, cam.yaw_deg, collision);
        pl.pitch = cam.pitch_deg;
        chars.clear();
        s_versus_picks.half(rounds.told().second);  // v1.1.0
        start_spawning();  // v0.66.0
        chars.reset_tallies();  // v0.50.1: the chapter report counts from here
        if (decals_ok && map.ok && !round_map.empty()) decals.load_map(kDataDir, round_map.c_str(), map.view.header->coll_planes.count);
        if (map.ok && !round_map.empty() && ents.stats().entities) {  // v1.1.0 (after the surfaces: what the floor is made of)
            physics.start(kDataDir, round_map.c_str(), map.view, decals_ok ? &decals.surfaces() : nullptr, ents, collision);
            physics.props.set_follower(s_net.client());
            const uint64_t t0 = plat::now_us();
            s_ropes.setup(kDataDir, ents, collision, &chars.jobs(), physics.thread());
            if (s_ropes.count()) LOGI("ropes: made in %.0f ms", (plat::now_us() - t0) / 1000.f);
        }
        if (map.ok && !round_map.empty()) {  // v1.1.0 the walls that stop the infected alone
            char path[256];
            snprintf(path, sizeof path, "%s/maps/%s.vteam", kDataDir, round_map.c_str());
            plat::FileData file;
            vteamfmt::View walls;
            if (plat::read_file(path, &file) && !vteamfmt::parse(static_cast<const uint8_t*>(file.data), file.size, &walls)) LOGI("maps/%s.vteam: not one of this version's", round_map.c_str());
            collision.set_team_walls(walls);
            s_marks.load(kDataDir, walls);
            LOGI("walls: %u brushes for the infected that people play, %u boxes no Charger charges across", walls.brush_count, walls.box_count);
            file.release();
        }
        if (water_ok && map.ok && !round_map.empty()) {  // v0.65.0
            const bool wet = water.load(kDataDir, round_map.c_str(), map.view.header->materials.count);
            world.set_left_out(wet ? water.materials() : std::vector<uint8_t>());
        }
        if (!round_map.empty()) {  // v1.1.0 the round stands
            rounds.set_up(game_mode + ":" + round_map, !s_net.client());
            s_cans = -1;
            s_cans_seen = 0;
            s_round_heard = s_round_told = false;
        }
        intro = Intro();
        cam_parents.clear();
        // v0.60.0 the escape's state.
        time_scale.reset();
        timescale_started.clear();
        outro_camera = -1;
        escape_held = false;
        rescue_here = false;
        // v0.44: a new round starts with one pistol ([Obs]); the map's weapons and items lie
        // where its spawns are (the choices made again).
        inv.reset(catalog);
        const bool brought = map.ok && !round_map.empty() && handed.map == round_map;  // v1.0.6
        if (brought)
            if (const SurvivorBots::Carried* me = handed.of(survivor_name.c_str())) SurvivorBots::give(*me, &pl, &inv);
        equip();
        plat::heap_mark("the player's viewmodel and weapons");
        item_hold = 0;
        heal_who = -2;
        heal_voice = 0;
        item_use_left = -1;
        item_target = -1;
        use_targets.clear();
        use_targets_director.clear();
        for (uint32_t e = 0; e < ents.count(); ++e) {
            char cn[48];
            if (strcasecmp(ents.classname(static_cast<int>(e), cn, sizeof cn), "point_prop_use_target") == 0) {
                carry::Target ut;
                ut.entity = static_cast<int>(e);
                ut.spawnflags = static_cast<uint32_t>(atoi(ents.value(ut.entity, "spawnflags").c_str()));
                use_targets.push_back(ut);
            }
            if (strcasecmp(cn, "info_director") == 0) use_targets_director.push_back(static_cast<int>(e));
        }
        for (int i = 0; i < 4; ++i) {
            if (fire_fx[i] && fx_ok) fx.kill(fire_fx[i]);
            fire_fx[i] = fire_shown[i] = 0;
            infernos[i] = fire::Inferno();
        }
        follow_fx.clear();
        for (int& id : barrel_fx) {  // v0.66.0
            if (id && fx_ok) fx.kill(id);
            id = 0;
        }
        view_shake.clear();
        shake_asks.clear();
        whines.clear();
        going_off.clear();
        map_witches.clear();
        map_spawns.clear();
        sacrifice = Sacrifice();
        concepts_asked.clear();
        scene_casts.clear();
        body_fx_reset = true;
        chars.set_lure(nullptr);
        throw_left = -1;
        pin_pulled = false;
        if (chainsaw_voice && snd_ok) sounds.stop(chainsaw_voice);
        chainsaw_voice = 0;
        plat::heap_mark("round start: inventory, targets");
        // v0.62.8 [Data] the mission's "meleeweapons": the ones this map has.
        std::string map_melee;
        {
            const char* here = map_idx >= 0 && map_idx < maps.count ? maps.names[map_idx] : "";
            for (const menu::Campaign& mc : ui.campaigns)
                for (const menu::Chapter& ch : mc.coop_chapters.empty() ? mc.chapters : mc.coop_chapters)
                    if (ch.map == here && !mc.melee.empty()) map_melee = mc.melee;
        }
        pickups.set_versus(mode_table.size() && mode_table.is_versus(game_mode.c_str()));  // v1.1.0
        if (pickups_ok && map.ok) pickups.setup(ents, catalog, map.nav.ok() ? &map.nav : nullptr, collision, map_melee, kDataDir, render::TexFilter::Bilinear, s_net.active() ? s_round_seed : static_cast<uint32_t>(plat::now_us()), &plat::log_printf);
        // v0.66.0 [Bin] CPropHealthCabinet (server.dll 0x102c1870): what the cabinets hold. First aid kits
        // where its box is within 150 units of the nearest saferoom's or it stands in a finale (in a mode
        // based on versus also in a saferoom); else pills.
        if (pickups_ok && map.ok) {
            int filled = 0;
            const std::vector<int> cabs = ents.cabinets();
            for (const int e : cabs) {
                float pos[4][3], ang[4][3], axis[3][3], lo[3], hi[3], mid[3];
                unsigned has = 0;
                for (int k = 0; k < 4; ++k) {
                    char at[8];
                    snprintf(at, sizeof at, "item%d", k + 1);
                    if (!prop_anims.attachment(e, at, ents, pos[k], axis)) continue;
                    has |= 1u << k;
                    const float level = sqrtf(axis[0][0] * axis[0][0] + axis[0][1] * axis[0][1]), deg = 180.f / 3.14159265f;
                    ang[k][0] = atan2f(-axis[0][2], level) * deg;  // [SDK] MatrixAngles
                    ang[k][1] = atan2f(axis[0][1], axis[0][0]) * deg;
                    ang[k][2] = atan2f(axis[1][2], axis[2][2]) * deg;
                }
                if (!has) continue;  // its doors are not converted: it stays shut
                ents.position(e, mid);
                const int bm = ents.model_of(e);
                if (bm >= 0) collision.model_bounds(static_cast<uint32_t>(bm), lo, hi);
                else memcpy(lo, mid, sizeof lo), memcpy(hi, mid, sizeof hi);
                bool kits = false;
                if (map.nav.ok()) {
                    const int a = map.nav.nearest_area(mid, 10000.f);
                    const bool versus = mode_table.size() && mode_table.is_versus(game_mode.c_str());
                    const uint32_t safe = navm::kNavFinale | (versus ? static_cast<uint32_t>(navm::kNavCheckpoint) : 0u);
                    kits = map.nav.near_saferoom(lo, hi, 150.f) || (a >= 0 && (map.nav.spawn_attr(a) & safe));
                }
                pickups.fill_cabinet(ents, catalog, e, kits, pos, ang, has, s_net.active() ? s_round_seed : static_cast<uint32_t>(plat::now_us()),
                                     kDataDir, render::TexFilter::Bilinear);
                ++filled;
            }
            if (!cabs.empty()) LOGI("health cabinets: %d, %d filled", static_cast<int>(cabs.size()), filled);
        }
        // v1.0.6 what the last chapter left at its end lies here now, in the place of this map's own (game/handover.h).
        handover::Join join;
        handover::Rooms rooms;
        int room = -1;
        if (brought && !s_net.client() && map.nav.ok() && ents.landmark(handed.mark.c_str(), join.is)) {
            memcpy(join.was, handed.was, sizeof join.was);
            join.turned = handover::turns(handed.mark.c_str());
            rooms = map.nav.saferooms();
            room = handover::room_at(rooms, join.is);
        }
        if (room >= 0 && pickups_ok) {
            const handover::Box box = handover::around(rooms[static_cast<size_t>(room)], handover::kAround);
            int gone = 0;
            if (!handed.things.empty()) {
                gone = pickups.make_room(ents, box);
                for (Pickups::Left l : handed.things) {
                    join.carry(l.pos);
                    l.ang[1] = join.carry_yaw(l.ang[1]);
                    pickups.bring(l, kDataDir, render::TexFilter::Bilinear);
                }
            }
            for (const int e : ents.cabinets()) {  // ([Ours] also when the chapter starts over; the game then shuts it on them)
                float at[3];
                ents.position(e, at);
                if (box.holds(at)) ents.cabinet_used(e);
            }
            LOGI("chapter: %d things lie as the last one left them, %d of this map's own are gone for them", static_cast<int>(handed.things.size()), gone);
        }
        {   // v1.0.6 [Bin] what a fallen survivor may have on him (0x10402cdf)
            uncommon::Odds odds;
            odds.jar = cvar::get_float("sv_infected_ceda_vomitjar_probability", odds.jar);
            odds.riot = cvar::get_float("sv_infected_riot_control_tonfa_probability", odds.riot);
            odds.police = cvar::get_float("sv_infected_police_tonfa_probability", odds.police);
            odds.pipe_bombs = pickups.density(place::kPipeBomb);
            odds.pills = pickups.density(place::kPills);
            for (int l = 2; l < uncommon::kLoads; ++l)
                if (!s_round.words.on_fallen(uncommon::kLoadClass[l])) odds.none |= 1u << l;
            if (mode_table.size() && mode_table.is_versus(game_mode.c_str())) odds.none |= uncommon::kPills | uncommon::kKit;
            if (s_rules.on(mutation::kFades)) odds.none |= uncommon::kKit;
            chars.set_odds(odds);
            chars.set_turned(s_round.words.zombie);
        }
        if (!s_net.client() && kUseGameScripts && scripts.ready() && !round_map.empty()) {
            // v1.0.6 [Bin] once the item manager has done its part on the same event (0x102a0c50): what a mode's script turns
            // the spawns into, it does with those that are left.
            s_blockers = ents.blockers();
            scripts.fire_event("round_start_post_nav");
            if (ents.blockers() > s_blockers) LOGI("script: %d clips from the map fixes", ents.blockers() - s_blockers);
        }
        // v1.0.6 the gnome that has to come along (game/mutation.h), and with whom the rescue leaves.
        if (map.nav.ok()) {
            float board[3] = {0, 0, 0};
            const int ra = map.nav.rescue_area();
            if (ra >= 0) map.nav.middle(ra, board);
            ents.set_rescue(s_rules.gnome(), s_rules.on(mutation::kFirstOut), ra >= 0 ? board : nullptr);
        }
        if (s_rules.gnome() && s_begins && pickups_ok && map.nav.ok() && !s_net.client())
            if (const items::Kind* gk = catalog.find("weapon_gnome")) {  // [Bin] 0x1027b940
                uint32_t rng = static_cast<uint32_t>(plat::now_us()) | 1u;
                float at[3] = {feet[0], feet[1], feet[2]};
                const auto near_start = [&](const char* cls) {  // the nearest spawn of that class
                    float best = mutation::kGnomeNear;
                    int e = -1;
                    for (uint32_t k = 0; k < ents.count(); ++k) {
                        if (!ents.is_class(static_cast<int>(k), cls) || !ents.alive(static_cast<int>(k))) continue;
                        float o[3];
                        ents.position(static_cast<int>(k), o);
                        const float d = sqrtf((o[0] - feet[0]) * (o[0] - feet[0]) + (o[1] - feet[1]) * (o[1] - feet[1]) + (o[2] - feet[2]) * (o[2] - feet[2]));
                        if (d < best) best = d, e = static_cast<int>(k);
                    }
                    if (e >= 0) ents.position(e, at);
                    return e >= 0;
                };
                if (!near_start("weapon_melee_spawn")) {
                    if (!near_start("weapon_ammo_spawn")) near_start("weapon_first_aid_kit_spawn");
                    const auto room_for_it = [&](const float p[3]) {
                        const float lo[3] = {-8.f, -8.f, 0.f}, hi[3] = {8.f, 8.f, 72.f};
                        coll::Trace t;
                        collision.trace(p, p, lo, hi, 0x200400bu, &t);
                        return !t.start_solid && !t.all_solid;
                    };
                    float spot[3];
                    if (mutation::gnome_spot(map.nav, at, room_for_it, &rng, spot)) memcpy(at, spot, sizeof at);
                }
                Pickups::Left g;
                g.kind = g.held.kind = gk;
                g.put_down = g.in_hand = g.held.glows = true;
                g.held.spawner = -1;
                memcpy(g.pos, at, sizeof g.pos);
                g.pos[2] += mutation::kGnomeUp;
                pickups.bring(g, kDataDir, render::TexFilter::Bilinear);
                LOGI("gnome: it lies at (%.0f %.0f %.0f)", at[0], at[1], at[2]);
            }
        plat::heap_mark("pickups: the map's weapons and items");
        // ... and the team stands where it stood. Once the chapter starts over: anywhere in the room, looking at the
        // nearest thing to take ([Bin] 0x102589d0).
        std::vector<float> places, room_doors;  // three floats each
        uint32_t place_rng = static_cast<uint32_t>(plat::now_us()) | 1u;
        if (room >= 0)
            for (uint32_t e = 0; e < ents.count(); ++e) {
                const int bm = ents.is_class(static_cast<int>(e), "prop_door_rotating_checkpoint") ? ents.model_of(static_cast<int>(e)) : -1;
                float lo[3], hi[3];
                if (bm < 0 || !ents.alive(static_cast<int>(e))) continue;
                collision.model_bounds(static_cast<uint32_t>(bm), lo, hi);
                for (int k = 0; k < 3; ++k) room_doors.push_back(0.5f * (lo[k] + hi[k]));
            }
        auto hull_way = [&](const float feet[3], bool ducked, float down) {
            const float mins[3] = {-16.f, -16.f, 0.f}, maxs[3] = {16.f, 16.f, ducked ? pl.mp.duck_hull_height : 72.f};
            const float a[3] = {feet[0], feet[1], feet[2] + 2.f}, b[3] = {feet[0], feet[1], feet[2] + 2.f - down};
            coll::Trace t;
            collision.trace(a, b, mins, maxs, vmapfmt::MASK_PLAYERSOLID, &t);
            return t.start_solid || t.all_solid ? -1.f : t.fraction;
        };
        auto room_free = [&](const float feet[3], bool ducked) {
            for (size_t k = 0; k + 3 <= places.size(); k += 3)
                if (fabsf(places[k] - feet[0]) < 33.f && fabsf(places[k + 1] - feet[1]) < 33.f && fabsf(places[k + 2] - feet[2]) < 72.f) return false;
            return hull_way(feet, ducked, 0.f) >= 0.f;
        };
        auto room_floor = [&](const float feet[3], bool ducked) {
            const float f = hull_way(feet, ducked, 128.f);
            return f >= 0.f && f < 1.f;
        };
        auto stands = [&](const char* who, float feet[3], float* yaw, float* pitch) {
            const SurvivorBots::Carried* c = room >= 0 ? handed.of(who) : nullptr;
            if (!c) return false;
            if (c->alive && !handed.arrived) {
                float want[3] = {c->pos[0], c->pos[1], c->pos[2]};
                join.carry(want);
                if (!handover::near_spot(map.nav, want, c->ducked, room_free, room_floor, &place_rng, feet)) {
                    LOGI("chapter: no free place for %s near (%.0f %.0f %.0f)", who, want[0], want[1], want[2]);
                    // [Ours] the game leaves them there; ours may be outside the map (a chapter ended far from the room).
                    float in[3];
                    if (!room_floor(feet, c->ducked) && handover::room_spot(map.nav, rooms[static_cast<size_t>(room)], room_doors, room_free, &place_rng, in))
                        memcpy(feet, in, sizeof in);
                }
                *yaw = join.carry_yaw(c->yaw);
                *pitch = c->pitch;
            } else {
                if (!handover::room_spot(map.nav, rooms[static_cast<size_t>(room)], room_doors, room_free, &place_rng, feet)) return false;
                const float eye[3] = {feet[0], feet[1], feet[2] + 35.5f};
                float at[3] = {0, 0, 0};
                pickups.nearest_spawn(ents, eye, at);
                *yaw = atan2f(at[1] - eye[1], at[0] - eye[0]) * 180.f / 3.14159265f;
                *pitch = 0;
            }
            places.insert(places.end(), feet, feet + 3);
            return true;
        };
        {
            float feet[3] = {0, 0, 0}, yaw = 0, pitch = 0;
            if (stands(survivor_name.c_str(), feet, &yaw, &pitch)) {
                move::spawn(pl.mv, feet, collision, pl.mp);
                pl.yaw = yaw, pl.pitch = pitch;
                if (!handed.arrived && handed.of(survivor_name.c_str())->ducked) pl.mv.ducked = true, pl.mv.duck_amount = 1.f;
            }
        }
        // v0.45: the other survivors start at the map's info_survivor_position spots nearest the
        // player's start ([Data] the start positions the game places the team on), else beside
        // the player. [Data] the talker names: Gambler = Nick, Producer = Rochelle, Coach,
        // Mechanic = Ellis, each models/survivors/survivor_<name>.mdl.
        // v0.49: a survivor is only placed where its standing hull is clear (the gun shop in
        // c1m2 has info_survivor_position spots inside the counter: a bot placed there could
        // not move). [SDK] the standing hull 32 x 32 x 72.
        auto survivor_fits = [&](const float feet[3]) {
            const float mins[3] = {-16.f, -16.f, 0.f}, maxs[3] = {16.f, 16.f, 72.f};
            const float a[3] = {feet[0], feet[1], feet[2] + 2.f};
            coll::Trace t;
            collision.trace(a, a, mins, maxs, vmapfmt::MASK_PLAYERSOLID, &t);
            return !t.start_solid && !t.all_solid;
        };
        auto survivor_reaches = [&](const float from[3], const float to[3]) {
            const float mins[3] = {-16.f, -16.f, 0.f}, maxs[3] = {16.f, 16.f, 72.f};
            const float a[3] = {from[0], from[1], from[2] + 18.f}, b[3] = {to[0], to[1], to[2] + 18.f};
            coll::Trace t;
            collision.trace(a, b, mins, maxs, vmapfmt::MASK_PLAYERSOLID, &t);
            return t.fraction >= 1.f && !t.start_solid;
        };
        if (bots_ok && map.ok) {
            const char* const* kWho = survivor_set == 1 ? kWhoL4D1 : kWhoL4D2;
            const char* const* kModel = survivor_set == 1 ? kModelL4D1 : kModelL4D2;
            const char* models[4];
            const char* names[4];
            float bfeet[4][3], byaw[4];
            int n = 0;
            std::vector<std::pair<float, int>> spots;
            const char* start_mode = !mode_table.size() ? "" : mode_table.is_survival(game_mode.c_str()) ? "survival" : mode_table.is_scavenge(game_mode.c_str()) ? "scavenge" : "";
            for (uint32_t e = 0; e < ents.count(); ++e) {
                if (!ents.is_class(static_cast<int>(e), "info_survivor_position")) continue;
                // v0.67.0 [Data] "GameMode": 168 of them are Survival's or Scavenge's own; a point_template keeps others.
                const std::string of = ents.value(static_cast<int>(e), "GameMode");
                if (of.empty() ? !ents.alive(static_cast<int>(e)) : strcasecmp(of.c_str(), start_mode) != 0) continue;
                float o[3];
                ents.position(static_cast<int>(e), o);
                const float d = (o[0] - pl.mv.pos[0]) * (o[0] - pl.mv.pos[0]) + (o[1] - pl.mv.pos[1]) * (o[1] - pl.mv.pos[1]) +
                                (o[2] - pl.mv.pos[2]) * (o[2] - pl.mv.pos[2]);
                if ((pl_absent || d > 24.f * 24.f) && d < 1024.f * 1024.f && survivor_fits(o)) spots.push_back({d, static_cast<int>(e)});
            }
            std::sort(spots.begin(), spots.end());
            // v0.57.1 [Data] a mode for one player ("maxplayers" 1: Last Man on Earth) has no
            // other survivors.
            const int others = test_alone || s_rules.on(mutation::kNoBots) || (mode_table.size() && mode_table.single_player(game_mode.c_str())) ? 0 : pl_absent ? 4 : 3;
            for (int k = 0; k < 4 && n < others; ++k) {
                if (!pl_absent && strcasecmp(kWho[k], survivor_name.c_str()) == 0) continue;
                models[n] = kModel[k];
                names[n] = kWho[k];
                byaw[n] = pl.yaw;
                if (static_cast<size_t>(n) < spots.size()) {
                    ents.position(spots[static_cast<size_t>(n)].second, bfeet[n]);
                    const std::string ang = ents.value(spots[static_cast<size_t>(n)].second, "angles");
                    float a0 = 0, a1 = 0, a2 = 0;
                    if (sscanf(ang.c_str(), "%f %f %f", &a0, &a1, &a2) == 3) byaw[n] = a1;
                } else {
                    // Beside the player, at the first of a ring of spots a survivor fits in and
                    // can walk to from the player ([Ours] spacing); else on the player.
                    const float yr = pl.yaw * 3.14159265f / 180.f;
                    memcpy(bfeet[n], pl.mv.pos, sizeof bfeet[n]);
                    bool placed = false;
                    for (int ring = 1; ring <= 3 && !placed; ++ring)
                        for (int k = 0; k < 8 && !placed; ++k) {
                            const float a = yr + 3.14159265f * (1.f + 0.25f * static_cast<float>((k + 2 * n) % 8));
                            const float r = 40.f * static_cast<float>(ring);
                            const float c[3] = {pl.mv.pos[0] + cosf(a) * r, pl.mv.pos[1] + sinf(a) * r, pl.mv.pos[2]};
                            bool taken = false;
                            for (int j = 0; j < n; ++j)
                                if (fabsf(bfeet[j][0] - c[0]) < 33.f && fabsf(bfeet[j][1] - c[1]) < 33.f) taken = true;
                            if (taken || !survivor_fits(c) || !survivor_reaches(pl.mv.pos, c)) continue;
                            memcpy(bfeet[n], c, sizeof bfeet[n]);
                            placed = true;
                        }
                }
                float bpitch = 0;
                stands(names[n], bfeet[n], &byaw[n], &bpitch);  // v1.0.6
                ++n;
            }
            plat::heap_mark("round start: survivor placement");
            bots.spawn(n, models, names, bfeet, byaw, collision, kDataDir, render::TexFilter::Bilinear, catalog);
            if (brought) bots.restore(handed.team.data(), static_cast<int>(handed.team.size()));  // v1.0.6
            plat::heap_mark("the survivor bots: models, animation libraries");
            // v0.51.1 the player's own survivor, for the third-person view.
            for (int k = 0; k < 4 && !pl_absent; ++k)
                if (strcasecmp(kWho[k], survivor_name.c_str()) == 0) bots.load_self(kModel[k]);
            plat::heap_mark("the player's own survivor (third person)");
        }
        if (pl_absent) pl.life = player::Life::Dead;  // v1.1.0
        for (int k = pl_absent ? 1 : 0; k <= bots.count() && !s_net.client(); ++k) {  // v1.0.6 who comes to life here, and not only comes along
            const char* who = k ? bots.name(k - 1) : survivor_name.c_str();
            const SurvivorBots::Carried* c = brought ? handed.of(who) : nullptr;
            player::Player& p = k ? bots.body(k - 1) : pl;
            body_numbers.to(p);
            if (c && c->alive) continue;
            if (s_rules.on(mutation::kFades)) player::fade(p);
            if (s_rules.on(mutation::kHealingGnome)) player::soothe(p, mutation::kGnomeGift), p.incap_count = 0;
        }
        if (!s_net.client() && kUseGameScripts && scripts.ready()) {  // the scripts may speak of them from now on
            scripts.run_code("::__players_in <- true;");
            for (int k = 0; k <= bots.count(); ++k) scripts.fire_event("player_spawn", ("{ userid = " + std::to_string(k + 1) + " }").c_str());
        }
        if (brought) {  // v1.0.6
            const bool arrives = !handed.arrived;
            handed.arrived = true;
            for (int k = 0; k <= bots.count() && !s_net.client(); ++k) {  // [Bin] 0x102b9d01 while the dead are still dead
                const SurvivorBots::Carried* c = handed.of(k ? bots.name(k - 1) : survivor_name.c_str());
                s_came_dead = c && !c->alive && arrives ? 1u << k : 0u;
                script_event("player_transitioned", "userid", k + 1);
                s_came_dead = 0;
            }
        }
        medicine_begins();
        // v0.57.1 [Data] info_l4d1_survivor_spawn "character" ([Bin] 4 NamVet, 5 TeenGirl,
        // 6 Biker, 7 Manager): each loaded now and kept out of the world until its
        // SpawnSurvivor input.
        s_l4d1_give = false;
        s_give = L4D1Give();
        if (l4d1_ok && map.ok) {
            static const char* const kCharWho[4] = {"NamVet", "TeenGirl", "Biker", "Manager"};  // characters 4..7
            static const char* const kCharModel[4] = {"survivor_namvet", "survivor_teenangst", "survivor_biker", "survivor_manager"};
            const char* models[3];
            const char* names[3];
            float lfeet[3][3], lyaw[3];
            int n = 0;
            for (uint32_t e = 0; e < ents.count() && n < 3; ++e) {
                if (!ents.is_class(static_cast<int>(e), "info_l4d1_survivor_spawn")) continue;
                const int ch = atoi(ents.value(static_cast<int>(e), "character").c_str());
                if (ch < 4 || ch > 7) continue;
                bool dup = false;
                for (int k = 0; k < n; ++k)
                    if (strcasecmp(names[k], kCharWho[ch - 4]) == 0) dup = true;
                if (dup) continue;
                names[n] = kCharWho[ch - 4];
                models[n] = kCharModel[ch - 4];
                ents.position(static_cast<int>(e), lfeet[n]);
                float a0 = 0, a1 = 0, a2 = 0;
                lyaw[n] = sscanf(ents.value(static_cast<int>(e), "angles").c_str(), "%f %f %f", &a0, &a1, &a2) == 3 ? a1 : 0.f;
                ++n;
            }
            if (n) {
                l4d1.spawn(n, models, names, lfeet, lyaw, collision, kDataDir, render::TexFilter::Bilinear, catalog);
                for (int k = 0; k < l4d1.count(); ++k) l4d1.set_shown(k, false);
                LOGI("l4d1: %d survivors loaded, waiting for SpawnSurvivor", l4d1.count());
                plat::heap_mark("the L4D1 survivors");
            }
        }
        // [Data] anim_gambler.mdl Unholster_Standing_Pistol: Survivor.Unholster_Pistol at its start.
        play_at("Survivor.Unholster_Pistol", kSndPlayer, nullptr);
        LOGI("spawn at (%.0f %.0f %.0f), on ground %d, stuck %d", player.pos[0], player.pos[1], player.pos[2], player.on_ground,
             player.stuck);
    };
    // v0.51.3: the game's loading screen while a map loads ([Data] resource/ui/l4d360ui/
    // loadingprogress.res; [Bin] gameui.dll's LoadingProgress, level loading with a poster):
    // - the poster: the mission's "poster" (posterImage_widescreen when "fullscreen" is set and
    //   the screen is at least 1.5999 wide to 1 tall, else posterImage; a map in no mission
    //   takes loadingposterdefault.res). Fullscreen, it is stretched over the screen (below 2:1;
    //   from 2:1 the game letterboxes it at 16:9 with 20-unit fades, which 960x544 never is);
    //   otherwise it fills its panel (480 units wide, centred, full height) on black.
    // - ProTotalProgress at r158 r45, 135 x 33: vgui/loadingbar drawn as far as the progress
    //   (its texture cropped the same), then vgui/loadingbar_bg over the whole bar.
    // - LoadingText at r223 r55, 200 x 20, DefaultBold, right-aligned: #L4D360UI_Loading
    //   ("Loading"), Label.TextColor (OffWhite 216).
    // Units are the res file's 480-tall space ([SDK] proportional: x screen tall / 480); the
    // 360's title-safe inset ("usetitlesafe") is not applied ([SDK] PC and HD only, as here).
    // The game's progress comes from its engine's load stages; ours from our own load steps
    // ([Ours] the fractions in enter_map). Not drawn: the 360's loading tips.
    // v0.51.4, the rest of the poster screen ([Bin] gameui.dll LoadingProgress, poster type):
    // - CampaignFooter: from r60 across the screen, 200 tall (past the bottom), filled with its
    //   bgcolor_override 0 0 0 175, drawn after the poster and before the spinner and bar.
    // - WorkingAnim (common/l4d_spinner, 10 frames): 45 units square, centred 85 + 22.5 units in
    //   from the right and 70 down (its corner at W - 85 - 45/2, 70 - 45/2), white. It steps one
    //   frame per progress update at most every 0.1 s, the first no sooner than 0.2 s after the
    //   screen opens. [Ours] the frame wraps over the texture's frames (the game's counter only
    //   climbs; the material system picks the frame).
    // - GameModeLabel at 22, r55 (DefaultLarge): #L4D360UI_Loading_GameMode_coop ("Joining a
    //   Campaign game."); StarringLabel at 22, r39 (DefaultMedium): #L4D360UI_Loading_Starring.
    //   Both north-west, Label.TextColor. The game builds the survivors' names into the dialog
    //   variable "playernames", but the PlayerNames label has no text token to take it, so on
    //   the PC nothing follows "Starring: " (vgui's Label rebuilds only tokenised text); the same
    //   here. The campaign's title and tagline are drawn only in languages other than english.
    // [Ours] the mode is always coop: our menu starts campaign games only.
    // v0.51.5 (asked for; the PC leaves it empty, above): the names after "Starring: " follow the
    // finale's credits ([Bin] client.dll's outro crawl): the player's name "as <survivor>"
    // (#L4D360UI_Loading_As_Coach ...), each bot by its survivor's name "as Himself" or "as
    // Herself", in the poster's character_order (else the set's own order: Nick, Rochelle,
    // Coach, Ellis), joined by ", " ([Bin] gameui.dll). The player's name is the Vita's user
    // name ([Ours]; the game shows the Steam name).
    auto starring_line = [&](const menu::Campaign* cp) -> std::string {
        struct Who {
            const char* token;  // character_order's word
            const char* talker;
            const char* shown;  // #L4D360UI_<talker>: the name
            const char* as;     // #L4D360UI_Loading_As_<name>
            bool female;
        };
        static const Who kWho[] = {{"gambler", "Gambler", "#L4D360UI_Gambler", "#L4D360UI_Loading_As_Nick", false},
                                   {"producer", "Producer", "#L4D360UI_Producer", "#L4D360UI_Loading_As_Rochelle", true},
                                   {"coach", "Coach", "#L4D360UI_Coach", "#L4D360UI_Loading_As_Coach", false},
                                   {"mechanic", "Mechanic", "#L4D360UI_Mechanic", "#L4D360UI_Loading_As_Ellis", false},
                                   {"namvet", "NamVet", "#L4D360UI_NamVet", "#L4D360UI_Loading_As_Bill", false},
                                   {"teengirl", "TeenGirl", "#L4D360UI_TeenGirl", "#L4D360UI_Loading_As_Zoey", true},
                                   {"manager", "Manager", "#L4D360UI_Manager", "#L4D360UI_Loading_As_Louis", false},
                                   {"biker", "Biker", "#L4D360UI_Biker", "#L4D360UI_Loading_As_Francis", false}};
        // [Bin] SetPosterData: the set's own order, then each character_order word takes its slot.
        const int base = survivor_set == 1 ? 4 : 0;
        int order[4] = {base, base + 1, base + 2, base + 3};
        if (cp && !cp->character_order.empty()) {
            int n = 0;
            size_t i = 0;
            const std::string& o = cp->character_order;
            while (i <= o.size() && n < 4) {
                size_t e = o.find(';', i);
                if (e == std::string::npos) e = o.size();
                const std::string w = o.substr(i, e - i);
                for (int k = 0; k < 8; ++k)
                    if (strcasecmp(w.c_str(), kWho[k].token) == 0) order[n] = k;
                ++n;
                i = e + 1;
            }
        }
        std::string line;
        for (int n = 0; n < 4; ++n) {
            const Who& w = kWho[order[n]];
            std::string one;
            if (strcasecmp(w.talker, survivor_name.c_str()) == 0) {
                std::string me = plat::user_name();
                if (me.empty()) me = ui_strings.get(w.shown);
                one = me + " " + ui_strings.get(w.as);
            } else if (demo::survivor_has_player(w.talker)) {  // v0.62.9 the others of the game too
                one = std::string(demo::survivor_shown_name(w.talker)) + " " + ui_strings.get(w.as);
            } else {
                one = std::string(ui_strings.get(w.shown)) + " " +
                      ui_strings.get(w.female ? "#L4D360UI_Loading_As_Herself" : "#L4D360UI_Loading_As_Himself");
            }
            if (!line.empty()) line += ", ";
            line += one;
        }
        return line;
    };
    struct LoadingPoster {
        std::string starring;
        std::string map;
        unsigned poster = 0, bar = 0, bar_bg = 0;
        bool fullscreen = false;
        std::vector<unsigned> spinner;  // its frames
        int frame = 0;
        uint64_t frame_us = 0;  // the last step
    };
    static LoadingPoster lp;
    static render::HudFont lp_font, lp_large, lp_medium;
    auto hide_poster = [&]() {
        for (unsigned* t : {&lp.poster, &lp.bar, &lp.bar_bg})
            if (*t) {
                glDeleteTextures(1, t);
                *t = 0;
            }
        if (!lp.spinner.empty()) glDeleteTextures(static_cast<GLsizei>(lp.spinner.size()), lp.spinner.data());
        lp.spinner.clear();
        lp.map.clear();
    };
    auto show_poster = [&](const char* name, float progress) {
        LoadPanel::alive();
        if (transition_loading) {  // v0.62.8 the stats panel is the loading screen
            LoadPanel::draw(2);
            return;
        }
        const float W = static_cast<float>(kScreenW), H = static_cast<float>(kScreenH);
        if (lp.map != name) {
            hide_poster();
            lp.map = name;
            const menu::Campaign* cp = nullptr;
            for (const menu::Campaign& c : ui.campaigns)
                for (const menu::Chapter& ch : c.chapters)
                    if (strcasecmp(ch.map.c_str(), name) == 0) cp = &c;
            std::string tex = default_poster;
            lp.fullscreen = false;
            lp.starring = starring_line(cp);
            if (cp && !cp->poster.empty()) {
                lp.fullscreen = cp->poster_fullscreen;
                tex = lp.fullscreen && W / H >= 1.5999f && !cp->poster_wide.empty() ? cp->poster_wide : cp->poster;
            }
            if (!tex.empty()) lp.poster = render::load_vtex_file(kDataDir, tex.c_str(), render::TexFilter::Bilinear);
            lp.bar = render::load_vtex_file(kDataDir, "vgui/loadingbar", render::TexFilter::Bilinear);
            lp.bar_bg = render::load_vtex_file(kDataDir, "vgui/loadingbar_bg", render::TexFilter::Bilinear);
            if (!lp_font.ok()) render::hud_load_font(kDataDir, "defaultbold", &lp_font);
            if (!lp_large.ok()) render::hud_load_font(kDataDir, "defaultlarge", &lp_large);
            if (!lp_medium.ok()) render::hud_load_font(kDataDir, "defaultmedium", &lp_medium);
            for (int f = 0; f < 64; ++f) {
                char sn[48];
                snprintf(sn, sizeof sn, "vgui/l4d_spinner_%d", f);
                const unsigned t = render::load_vtex_file(kDataDir, sn, render::TexFilter::Bilinear);
                if (!t) break;
                lp.spinner.push_back(t);
            }
            lp.frame = 0;
            lp.frame_us = plat::now_us() + 200000;  // [Bin] the first step 0.2 s on
            LOGI("loading screen: %s poster %s%s", name, tex.empty() ? "(none)" : tex.c_str(), lp.poster ? "" : " (not converted)");
        }
        if (!lp.poster) {  // not converted: the old still
            show_loading();
            return;
        }
        const float s = H / 480.f;
        const float p = progress < 0.f ? 0.f : progress > 1.f ? 1.f : progress;
        {  // [Bin] SetProgress: the spinner steps when 0.1 s have passed since the last step
            const uint64_t now = plat::now_us();
            if (now > lp.frame_us + 100000) {
                lp.frame_us = now;
                ++lp.frame;
            }
        }
        for (int k = 0; k < 2; ++k) {  // both buffers, so the screen stays up during the load
            glViewport(0, 0, kScreenW, kScreenH);
            glClearColor(0, 0, 0, 1);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            render::hud_begin(kScreenW, kScreenH);
            if (lp.fullscreen) {
                render::hud_image(lp.poster, 0, 0, W, H, 0, 0, 1, 1, 0xFFFFFFFFu);
            } else {
                const float pw = floorf(480.f * s);
                render::hud_image(lp.poster, floorf(W * 0.5f - 240.f * s), 0, pw, H, 0, 0, 1, 1, 0xFFFFFFFFu);
            }
            {  // CampaignFooter
                const float fy = H - floorf(60.f * s);
                render::hud_rect(0, fy, W, floorf(200.f * s), 0x000000AFu);
            }
            if (!lp.spinner.empty()) {  // WorkingAnim
                const float sz = floorf(45.f * s), half = floorf(sz * 0.5f);
                const float sx = W - half - floorf(85.f * s), sy = floorf(70.f * s) - half;
                render::hud_image(lp.spinner[static_cast<size_t>(lp.frame) % lp.spinner.size()], sx, sy, sz, sz, 0, 0, 1, 1, 0xFFFFFFFFu);
            }
            const float bx = W - floorf(158.f * s), by = H - floorf(45.f * s), bw = floorf(135.f * s), bh = floorf(33.f * s);
            const float fill = floorf(p * bw);
            if (lp.bar && fill > 0) render::hud_image(lp.bar, bx, by, fill, bh, 0, 0, fill / bw, 1, 0xFFFFFFFFu);
            if (lp.bar_bg) render::hud_image(lp.bar_bg, bx, by, bw, bh, 0, 0, 1, 1, 0xFFFFFFFFu);
            if (lp_font.ok()) {
                const char* text = ui_strings.get("#L4D360UI_Loading");
                const float lx = W - floorf(223.f * s), ly = H - floorf(55.f * s), lw = floorf(200.f * s), lh = floorf(20.f * s);
                render::hud_text(lp_font, lx + lw - lp_font.width(text), roundf(ly + (lh - lp_font.h.cell) * 0.5f), 0xD8D8D8FFu, text, false);
            }
            if (lp_large.ok())  // GameModeLabel, north-west
                render::hud_text(lp_large, floorf(22.f * s), H - floorf(55.f * s), 0xD8D8D8FFu,
                                 ui_strings.get("#L4D360UI_Loading_GameMode_coop"), false);
            if (lp_medium.ok()) {  // StarringLabel, north-west, then PlayerNames pinned to its top right
                const char* st = ui_strings.get("#L4D360UI_Loading_Starring");
                const float sx = floorf(22.f * s), sy = H - floorf(39.f * s);
                render::hud_text(lp_medium, sx, sy, 0xD8D8D8FFu, st, false);
                // PlayerNames is 475 wide with "wrap": the line breaks after the last name that fits.
                const float nx = sx + lp_medium.width(st), nw = floorf(475.f * s);
                std::string rest = lp.starring;
                float ny = sy;
                for (int row = 0; row < 2 && !rest.empty(); ++row) {
                    std::string cut = rest;
                    while (lp_medium.width(cut.c_str()) > nw) {
                        const size_t k = cut.rfind(", ");
                        if (k == std::string::npos) break;
                        cut.resize(k + 1);  // keep the comma
                    }
                    render::hud_text(lp_medium, nx, ny, 0xD8D8D8FFu, cut.c_str(), false);
                    rest = rest.size() > cut.size() ? rest.substr(cut.size() + (rest[cut.size()] == ' ' ? 1 : 0)) : std::string();
                    ny += lp_medium.h.cell;
                }
            }
            render::hud_end();
            vglSwapBuffers(GL_FALSE);
        }
    };
    // v0.51.3: Witches the map spawned (info_zombie_spawn), by spawner: OnStartled fires from the
    // spawner once she is startled.
    uint32_t vram_min_kb = 0xFFFFFFFFu;  // v0.49: lowest free VRAM since the map loaded
    auto enter_map = [&](const char* name) {
        const uint64_t t_enter = plat::now_us();  // v0.54: the whole load, to ready to play
        if (handed.map != name) handed = Handed();  // v1.0.6
        // v0.63.4 the menu video gives its contiguous memory back before anything loads, and
        // vitaGL takes it (once, at the first map).
        plat::menu_video_shutdown();
        give_vitagl_phycont();
        // v0.61.0 the host's players load the same map alongside.
        if (!s_net.client()) s_round_seed = static_cast<uint32_t>(plat::now_us()) | 1u;  // a client has the host's
        take_sides();  // v1.1.0
        if (s_net.host()) {
            s_net.host_map(name, !s_net_new_game, handed.map == name, s_round_seed, static_cast<double>(plat::now_us()) / 1e6);
            s_mp.now_on(name);  // v1.0.6
        }
        s_net_new_game = false;
        if (ents.stats().entities) ents.log_ignored();
        s_ropes.clear(physics.thread());
        physics.stop();
        ents.clear();  // points into the old map buffer
        world.set_entity_states(nullptr, 0, nullptr, 0);
        collision.clear();  // points into the old map buffer
        sky.clear();
        {  // v0.51.5: picked before the loading screen, which names who plays whom
            // [Data] the talker's "Who" names: Gambler = Nick, Producer = Rochelle, Coach, Mechanic = Ellis;
            // v0.45: on a campaign whose missions file says "survivor_set" 1, the L4D1 four take
            // the same places ([Obs]: NamVet = Bill, TeenGirl = Zoey, Manager = Louis, Biker = Francis).
            survivor_set = 2;
            for (const menu::Campaign& cp : ui.campaigns)
                for (const menu::Chapter& ch : cp.chapters)
                    if (strcasecmp(ch.map.c_str(), name) == 0) survivor_set = cp.survivor_set;
            const char* const* who = survivor_set == 1 ? kWhoL4D1 : kWhoL4D2;
            const int c = s_net.active() && s_net_character >= 0 ? s_net_character : ui.character();
            survivor_name = who[(c >= 0 && c < 4) ? c : static_cast<int>(plat::now_us() % 4u)];
            // v1.0.6 [Bin] 0x102b71d2 one drawn by lot stays the same from chapter to chapter.
            for (int k = 0; k < 4 && !handed.map.empty() && !(c >= 0 && c < 4); ++k)
                if (!strcasecmp(who[k], handed.who.c_str())) survivor_name = who[k];
            LOGI("survivors: set %d, playing %s", survivor_set, survivor_name.c_str());
            for (int k = 0; k < 4; ++k) demo::set_player_name(k, who[k], plays_survivor(k));  // v0.62.9 known by now
            health_panel.set_survivor(survivor_name.c_str());
        }
        // v1.0.1 [Bin gameui.dll 0x1000b9e0, 0x1000ab00] a level begins to load: the menu's music stops at once, before
        // the loading screen opens. (It went on until the map was there.)
        if (menu_music > 0) {
            sounds.stop(menu_music);
            LOGI("menu: music stopped, a map loads");
        }
        menu_music = 0;
        show_poster(name, 0.f);
        // [SDK] precache per map: free the last map's preloaded sounds before the new map's
        // file takes the heap, then keep the ones this map names.
        if (snd_ok) game_music.silence();  // v0.66.0
        if (snd_ok) sounds.precache(nullptr, 0);
        plat::heap_mark("the last map's sounds released (start of the load)");  // v0.54.5
        lamp_glows.unload();  // v0.66.4
        vm.drop_others();     // v1.0.1
        plat::forget_files_ahead();
        const bool loaded = load_map(map, name, world, textures);
        plat::heap_mark("the map: file, world, props, textures");
        show_poster(name, 0.6f);
        // v0.49: the PVS debug toggle (SELECT + d-pad down, next to crouch) is easy to hit by
        // accident and doubled the draws on every later map (log56: off at 228 s, c1m2 and
        // c1m3 drawn without it). Every map starts with it on.
        if (!world.tweaks().pvs) {
            world.tweaks().pvs = true;
            LOGI("pvs -> on (reset for the new map)");
        }
        game_feed.clear();
        if (loaded && snd_ok) {
            std::vector<std::string> words;  // every quoted value in the entity text
            if (const char* t = map.view.entities)
                for (const char* p = t; *p; ++p) {
                    if (*p != '"') continue;
                    const char* q = strchr(p + 1, '"');
                    if (!q) break;
                    if (q - p > 1 && q - p < 160) words.emplace_back(p + 1, q);
                    p = q;
                }
            std::vector<const char*> names;
            for (const char* g : vsnd::kGameSounds) names.push_back(g);
            for (const std::string& w : words) names.push_back(w.c_str());
            const uint64_t tp = plat::now_us();
            const uint32_t bytes = sounds.precache(names.data(), names.size());
            LOGI("sound: precached %u KB for %s in %.0f ms", bytes / 1024u, name, (plat::now_us() - tp) / 1000.0);
            plat::heap_mark("the map's precached sounds");
        }
        show_poster(name, 0.7f);
        hide_loading();
        if (!loaded) {
            hide_poster();
            return;
        }
        sky.set(textures, map.view.header->sky_texture, map.lamps.ok() ? map.lamps.file().header->sky : nullptr, world.exposure());  // v0.66.4
        exposure_starts = true;
        render::meter::start();
        LOGI("sky: %s", sky.has_sky() ? "2D skybox" : "none");
        const uint64_t t0 = plat::now_us();
        collision.init(map.view);
#ifdef L4D2VITA_ONLINE_TEST
        demo::check_sweeps(collision, map.view);
#endif
        LOGI("collision: %u brushes (%u brush models), grid built in %.2f ms", collision.brush_count(), collision.model_count(),
             (plat::now_us() - t0) / 1000.0);
        LOGI("map %s loaded: free VRAM %u KB, RAM %u KB, heap in use %u KB, heap grown to %u KB of 131072", name,
             static_cast<unsigned>(vglMemFree(VGL_MEM_VRAM) / 1024), static_cast<unsigned>(vglMemFree(VGL_MEM_RAM) / 1024),
             static_cast<unsigned>(mallinfo().uordblks / 1024), static_cast<unsigned>(mallinfo().arena / 1024));
        {
            uint32_t sn = 0, sb = 0;
            render::shared_vtex_stats(&sn, &sb);
            LOGI("memory: %u shared textures (%u KB; %u uploads skipped for identical contents; %u KB saved as RGB); map kept in "
                 "memory %u KB of %u KB (the rest streamed to the GPU)",
                 sn, sb / 1024, render::shared_vtex_same_content_count(), render::rgb_texture_saved_bytes() / 1024,
                 static_cast<unsigned>(map.file.size / 1024), static_cast<unsigned>(map.view.header->file_size / 1024));
            memory_report("map loaded");
            vram_min_kb = static_cast<uint32_t>(vglMemFree(VGL_MEM_VRAM) / 1024);
        }
        {  // v0.66.0 what each nav area sees of the others
            char vp[160];
            snprintf(vp, sizeof vp, "%s/maps/%s.vvis", kDataDir, name);
            spawning.load(vp, static_cast<uint32_t>(map.nav_file.size), map.nav);
        }
        talk_map = name;
        show_poster(name, 0.8f);
        plat::heap_mark("sky, collision, what the nav areas see");
        {   // v0.66.0 the bodies the map's own entities bring in
            std::vector<std::string> sets, models;
            for (int e = 0; e < static_cast<int>(ents.count()); ++e)
                if (ents.is_class(e, "info_zombie_spawn")) {
                    std::string set = ents.value(e, "population");
                    if (!set.empty() && std::find(sets.begin(), sets.end(), set) == sets.end()) sets.push_back(std::move(set));
                }
            ents.asked_of("SpawnZombie", &models);  // commentary_zombie_spawner's is told which
            if (!strcmp(name, "c1m4_atrium") && (!mode_table.size() || mode_table.is_coop(game_mode.c_str()))) models.push_back(uncommon::kJimmy);  // v1.0.6
            chars.set_map_wants(std::move(sets), std::move(models));
        }
        chars.set_map(map.nav);
        plat::heap_mark("the infected: models, animation libraries, wounds");
        {
            // v0.51.3 [Bin] Witches wander by day: worldspawn "timeofday" 2 (morning) to 4 (dusk),
            // unless sv_force_time_of_day (-1) says otherwise; or witch_force_wander (0).
            std::string tod;
            for (uint32_t e = 0; e < ents.count() && tod.empty(); ++e)
                if (ents.is_class(static_cast<int>(e), "worldspawn")) tod = ents.value(static_cast<int>(e), "timeofday");
            const int day = tod.empty() ? 0 : atoi(tod.c_str());
            day_map = day >= 2 && day <= 4;
            chars.set_witches_wander(day_map);
            LOGI("map: timeofday %d, Witches %s", day, day >= 2 && day <= 4 ? "wander" : "sit");
        }
        show_poster(name, 0.9f);
        {
            // v0.51.1 [Data] the chapter's special models (missions "TankVariant" ...).
            const char* var = "";
            for (const menu::Campaign& cp : ui.campaigns)
                for (const menu::Chapter& ch : cp.chapters)
                    if (strcasecmp(ch.map.c_str(), name) == 0) var = ch.variants.c_str();
            chars.set_special_variants(var);
        }
        round_map = name;
        plat::heap_mark("special infected variants");
        respawn();  // starts the round
        plat::heap_mark("the rest of the round start");
        if (shaders_ok) {   // v1.0.1 what the player carries, and what lies nearest to the start: loaded now, not when it is taken
            const uint64_t h0 = plat::now_us();
            std::vector<const items::Kind*> done;
            int held = 0;
            auto one = [&](const items::Kind* k, bool dual) {
                if (!k || k->view.empty() || held >= demo::ViewModel::kGuns) return;
                const Hands h = hands(k, dual);
                if (vm.ready(kDataDir, h.view.c_str(), h.arms.c_str(), render::TexFilter::Bilinear)) ++held;
            };
            for (int s = 0; s < items::kSlots; ++s)
                if (const items::Kind* k = inv.slot(s).kind) {
                    one(k, inv.slot(s).state.dual);
                    done.push_back(k);
                }
            std::vector<std::pair<float, const items::Kind*>> near;
            for (int i = 0; i < pickups.count(); ++i) {
                const items::Kind* k = pickups.kind(i);
                float at[3];
                if (!k || k->view.empty() || !pickups.position(i, ents, at, true)) continue;
                const float d[3] = {at[0] - cam.pos.x, at[1] - cam.pos.y, at[2] - cam.pos.z};
                near.push_back({d[0] * d[0] + d[1] * d[1] + d[2] * d[2], k});
            }
            std::sort(near.begin(), near.end());
            for (const auto& [d2, k] : near) {
                if (held >= demo::ViewModel::kGuns) break;
                if (k->cls == "weapon_pistol" && !k->view_dual.empty() && std::find(done.begin(), done.end(), nullptr) == done.end()) {
                    one(k, true);  // the second one makes a pair
                    done.push_back(nullptr);
                }
                if (std::find(done.begin(), done.end(), k) != done.end()) continue;
                done.push_back(k);
                one(k, false);
                bots.know(k);
            }
            // Their pictures too: the survivors' were read when the introduction ended (0.2 s).
            for (int b = 0; b < bots.count(); ++b) health_panel.ready(bots.name(b));
            for (int i = 0; i < pickups.count(); ++i)
                if (const items::Kind* k = pickups.kind(i)) health_panel.ready_icon(k->icon.c_str());
            plat::heap_mark("weapons near the start");
            LOGI("weapons: %d ready to be taken in hand, %.0f ms", held, (plat::now_us() - h0) / 1000.0);
            flashlight_cookie();
            spotlight_cookie();
            end_art.load(kDataDir);  // v1.1.0 the panel of a chapter's end: 0.4 s, once
        }
        {   // v1.0.1 what the infected and the survivors can show: the reader's rest, while the picture is still up
            const uint64_t r0 = plat::now_us();
            bots.read_ahead();
            const bool all = render::animations_read(4000);
            plat::heap_mark("animations read ahead");
            LOGI("animations: read ahead%s after %.0f ms more", all ? "" : " in part", (plat::now_us() - r0) / 1000.0);
        }
        show_poster(name, 1.f);
        if (!s_net.catching_up()) hide_poster();  // v1.0.6 (else it stays until they are there)
        hide_loading();
        LOGI("map %s: ready to play %.0f ms after the load began", name, (plat::now_us() - t_enter) / 1000.0);  // v0.54
    };
    // Leaves the map for the main menu: everything that points into it goes, and its sounds.
    auto leave_map = [&]() {
        if (!transition_loading) {  // v0.60.0
            freeze.release();
            transition_frozen = false;
        }
        crawl.stop();
        render::anim_usage_report(true);  // v0.54.7: per library, before anything unloads
        round_map.clear();
        if (ents.stats().entities) ents.log_ignored();
        for (int& id : map_fx)
            if (id) {
                fx.kill(id);
                id = 0;
            }
        for (int& id : map_snd)
            if (id) {
                sounds.stop(id);
                id = 0;
            }
        if (ss_ok) soundscapes.stop(sounds);
        if (snd_ok) {
            game_music.silence();  // v0.66.0
            sounds.precache(nullptr, 0);
        }
        chars.clear();
        spawning.unload();  // v0.66.0
        closets.clear();
        prop_anims.clear();
        map_bodies.clear();
        pickups.clear();
        // v0.47: the bots' models and animations go too, so the next map's file finds the
        // memory they took (they load again when the team is placed). Kept loaded, the second
        // chapter's map could not be read and the game fell back to the main menu.
        bots.clear();
        l4d1.clear();  // v0.57.1
        s_l4d1_give = false;
        s_give = L4D1Give();
        scripts.shutdown();  // v0.52
        s_ropes.clear(physics.thread());
        physics.stop();
        ents.clear();
        world.set_entity_states(nullptr, 0, nullptr, 0);
        collision.clear();
        sky.clear();
        water.unload();  // v0.65.0
        world.set_left_out({});
        world.unload();
        textures.unload();
        map.nav.clear();
        map.nav_file.release();
        map.file.release();
        map.ok = false;
        // v0.49: vitaGL frees deleted textures and buffers only some frames later (its
        // garbage collector runs from vglSwapBuffers; we build it without HAVE_GC_ON_FINISH).
        // The next map loads with no frame in between, so without this about 30 MB of VRAM
        // and 24 MB of its RAM pool were still held: c1m2 ran out of both and its later
        // textures drew white.
        fade::clear(screen_fade);
        glFinish();
        drain_garbage_collector();
        memory_report("left the map");
        LOGI("left the map: free VRAM %u KB, RAM %u KB, heap in use %u KB, heap grown to %u KB", static_cast<unsigned>(vglMemFree(VGL_MEM_VRAM) / 1024),
             static_cast<unsigned>(vglMemFree(VGL_MEM_RAM) / 1024), static_cast<unsigned>(mallinfo().uordblks / 1024),
             static_cast<unsigned>(mallinfo().arena / 1024));
    };
    // v0.67.0 [Ours] what the player has to put right first is said in the system's own window, which needs no file
    // of the game: before, a Vita without them stayed on an empty screen.
    if (!shaders_ok || maps.count == 0 || ui_strings.size() == 0) {
        LOGI("start: shaders %s, %d maps, %u strings", shaders_ok ? "ready" : "NOT ready", maps.count, static_cast<unsigned>(ui_strings.size()));
        char why[512];
        if (!shaders_ok)
            snprintf(why, sizeof why, "The game's shaders could not be built.\n\nThey need the file libshacccg.suprx in ur0:data/.");
        else
            snprintf(why, sizeof why,
                     "The game's files are missing or incomplete in %s.\n\nThey are made from your own copy of Left 4 Dead 2: run L4D2VitaConverter on a PC, "
                     "then copy the l4d2vita folder it writes to ux0:data/.",
                     kDataDir);
        plat::message_box(why);
        LOGI("shutting down");
        plat::log_shutdown();
        plat::files_written();
        sceKernelExitProcess(0);
    }
    // The game opens on the main menu (a benchmark script loads its own maps).
    ui.open(menu::Screen::Main);
    hide_loading();
    LOGI("after load: free VRAM %u KB, RAM %u KB", static_cast<unsigned>(vglMemFree(VGL_MEM_VRAM) / 1024),
         static_cast<unsigned>(vglMemFree(VGL_MEM_RAM) / 1024));

    const float aspect = static_cast<float>(kScreenW) / kScreenH;
    // Projection: the far plane follows the map's far clip (task 13a) when the renderer uses it.
    auto projection = [&]() {
        return rmath::perspective(rmath::vfov_of(intro.fov * 3.14159265f / 180.f), aspect, 4.f, world.far_z(16384.f));
    };

    render::ShadeMode shade = render::ShadeMode::Textured;
    textures.set_filter(render::TexFilter::Bilinear);  // trilinear looked the same on hardware and cost more
    // v0.67.0 [Ours] the test display: 0 off, 1 compact, 2 full (~4 ms a frame on hardware, task 5). SELECT goes
    // through them; the game starts without it. The test keys work only while it is on, and not for a player who has
    // joined somebody's game.
    int test_text = 0;
    bool overlay_off = false;   // benchmark only: no HUD either
    bool lost_round_over = false;  // v1.0.0 nobody was standing for kLostTime: the round starts again
    constexpr float kLostTime = 7.f;  // [Bin] server 0x102690f0 and 0x102691c2
    static const float kBlack[3] = {0, 0, 0};
    // The fade of a lost round, not one that the map has started since.
    auto clear_lost_fade = [&] {
        if ((screen_fade.flags & fade::kStayOut) && screen_fade.duration == kLostTime) fade::clear(screen_fade);
    };
    bool vsync = true;
    plat::InputState in;
    bool select_chord = false;  // SELECT was used in a chord: its release does not toggle the overlay
    plat::FrameStats stats;
    render::DrawStats ds;
    uint64_t frames = 0;
    uint32_t last_report = 0;
    float cpu_ms = 0, move_ms = 0;
    float last_gpu_ms = -1;  // v0.49: the last frame's GPU time when it was timed, else -1
    bool time_gpu_next = false;

    // Benchmark script (see bench.h): runs instead of interactive control when present.
    bench::Script bs;
    bool benching = false;
    int b_view = 0, b_cfg = 0, b_frame = 0;
    bench::Result b_res;
    char bench_path[128];
    snprintf(bench_path, sizeof bench_path, "%s/bench.txt", kDataDir);
    {
        plat::FileData bf;
        if (plat::read_file(bench_path, &bf)) {
            const int todo = bench::parse(reinterpret_cast<const char*>(bf.data), bf.size, &bs);
            benching = bs.view_count > 0;
            bf.release();
            LOGI("bench: %d views x %d configs, %d warmup + %d measured frames each; %d rounds to play, %d keys to press%s", bs.view_count, bs.config_count, bs.warmup,
                 bs.measured, bs.play_count, bs.key_count, todo ? "" : " (nothing to run)");
        }
    }
    // v0.65.0 the script's rounds, after its views.
    demo::PlayScript play;
    demo::KeyScript keys(bs);  // v0.67.0
    int p_run = -1;
    float p_told = 0;
    char shot_name[64] = {};  // the next picture's
    auto play_next = [&]() {
        if (++p_run >= bs.play_count) return false;
        const bench::Play& p = bs.plays[p_run];
        int idx = -1;
        for (int i = 0; i < maps.count; ++i)
            if (strcmp(maps.names[i], p.map) == 0) idx = i;
        if (idx < 0) {
            LOGI("play: map %s not found", p.map);
            play.start(bench::Play());
            return true;
        }
        map_idx = idx;
        overlay_off = !p.hud;
        test_alone = p.alone;
        walk = true;
        if (map.ok) leave_map();  // v0.66.6 as from chapter to chapter
        if (p.mode[0] || p_run > 0) apply_mode(p.mode[0] ? p.mode : "coop"), new_rounds(p.map);  // v1.0.6
        enter_map(maps.names[idx]);
        play.start(p);
        p_told = 0;
        LOGI("play: %s for %.0f s (walks %.0f s, stands %.0f s)", p.map, p.seconds, p.walk, p.stand);
        return true;
    };
    bool bench_shot = false;
    auto take_shot = [&]() {  // the picture just drawn, before the swap
        bench_shot = false;
        uint8_t* px = static_cast<uint8_t*>(malloc(static_cast<size_t>(kScreenW) * kScreenH * 4));
        if (!px) return;
        glReadPixels(0, 0, kScreenW, kScreenH, GL_RGBA, GL_UNSIGNED_BYTE, px);
        sceIoMkdir(L4D2VITA_DATA "/captures", 0777);
        char sp[128];
        if (shot_name[0]) snprintf(sp, sizeof sp, L4D2VITA_DATA "/captures/%s.ppm", shot_name);
        else snprintf(sp, sizeof sp, L4D2VITA_DATA "/captures/bench_%d_%s.ppm", b_view, bs.configs[b_cfg].name);
        shot_name[0] = 0;
        LOGI("bench: %s %s", sp, BeforeAfterCapture::write_ppm(sp, px, kScreenW, kScreenH) ? "written" : "NOT written");
        free(px);
    };
    auto bench_apply = [&]() {  // sets up the current (view, config) pair
        const bench::View& v = bs.views[b_view];
        if (strcmp(map.name, v.map) != 0 || !map.ok) {
            int idx = -1;
            for (int i = 0; i < maps.count; ++i)
                if (strcmp(maps.names[i], v.map) == 0) idx = i;
            if (idx < 0) LOGI("bench: map %s not found", v.map);
            else {
                map_idx = idx;
                if (map.ok) leave_map();
                enter_map(maps.names[idx]);
            }
        }
        const bench::Config& c = bs.configs[b_cfg];
        shade = static_cast<render::ShadeMode>(c.shade);
        world.tweaks().front_to_back = c.front_to_back;
        world.tweaks().fog = c.fog;
        world.tweaks().far_clip = c.far_clip;
        overlay_off = c.overlay == 0;
        test_text = c.overlay;
        walk = false;
        cam.pos = {v.pos[0], v.pos[1], v.pos[2]};
        cam.yaw_deg = v.yaw;
        cam.pitch_deg = v.pitch;
        b_frame = 0;
        b_res = bench::Result();
    };
    if (benching) {
        ui.open(menu::Screen::None);
        vsync = false;
        vglWaitVblankStart(GL_FALSE);
        bench_apply();
    } else if (bs.play_count) {
        ui.open(menu::Screen::None);
        play_next();
    }
    float world_ms = 0, overlay_ms = 0;
    std::string transition_map;
    float campaign_end_t = -1;  // > 0: the rescue left; back to the menu when it runs out
    // The map's info_director / trigger_finale requests go to the director (in both spawning
    // modes: the map's events must still finish when the basic spawner runs).
    // EntFire calls the director's scripts make go to the map's entities.
    auto post_script_fires = [&]() {
        std::vector<director::Fire> fires;
        dir.take_fires(&fires);
        for (const director::Fire& f : fires) {
            ents.post(f.target, f.input, f.param, f.delay);
            LOGI("director: script fires %s.%s(%s) in %.1f s", f.target, f.input, f.param, f.delay);
        }
    };
    // v0.56.1 [Bin] a custom finale's or scripted panic's stages from the game's script, as the
    // director reads them (server.dll 0x10289a90): A_CustomFinale<N> (the STAGE_ type) and
    // A_CustomFinaleValue<N> (waves, tanks, seconds, or the script a scripted stage loads), N up
    // to A_CustomFinale_StageCount, from the options LocalScript, then MapScript, give.
    auto read_vm_stages = [&](director::ScriptDef* def, std::deque<std::string>* strs) {
        auto num = [&](const char* key, float* out) {
            const char* names[1] = {key};
            bool has[1];
            for (const char* t : {"LocalScript", "MapScript"}) {
                scripts.read_numbers(t, names, 1, out, has);
                if (has[0]) return true;
            }
            return false;
        };
        auto str = [&](const char* key) {
            std::string r = scripts.read_string("LocalScript", key);
            return r.empty() ? scripts.read_string("MapScript", key) : r;
        };
        float cv = 0;
        const int count = num("A_CustomFinale_StageCount", &cv) ? static_cast<int>(cv) : 32;
        for (int i = 1; i <= count; ++i) {
            char tn[40], vn[40];
            snprintf(tn, sizeof tn, "A_CustomFinale%d", i);
            snprintf(vn, sizeof vn, "A_CustomFinaleValue%d", i);
            float t = 0, v = 0;
            if (!num(tn, &t)) break;
            director::Stage st;
            st.type = static_cast<director::StageType>(static_cast<int>(t));
            st.value = num(vn, &v) ? v : 0.f;
            if (st.type == director::StageType::Scripted) {
                strs->push_back(str(vn));
                st.script = strs->back().c_str();
            }
            def->stages.push_back(st);
        }
    };
    auto run_director_commands = [&]() {
        for (MapWitch& w : map_witches)
            if (!w.told && chars.startled(w.uid)) {
                w.told = true;
                ents.fire_output(w.spawner, "OnStartled");
                LOGI("map: Witch of entity %d startled", w.spawner);
            }
        std::vector<ent::DirectorCommand>& cmds = ents.director_commands();
        for (const ent::DirectorCommand& c : cmds) {
            const char* note = "";
            switch (c.kind) {
                case ent::DirectorCommand::Panic: dir.panic_event(false); break;
                case ent::DirectorCommand::ForcePanic: dir.panic_event(true); break;
                case ent::DirectorCommand::ScriptedPanic:
                    if (dir.vm_scripts() && scripts.ready()) {
                        // v0.56.1 [Bin] the script runs into LocalScript; its stages come from it.
                        static director::ScriptDef panic_def;
                        static std::deque<std::string> panic_strs;
                        panic_def = director::ScriptDef{};
                        panic_def.name = "game scripted panic";
                        panic_strs.clear();
                        if (scripts.run_file_into(c.param.c_str(), "LocalScript")) read_vm_stages(&panic_def, &panic_strs);
                        else note = " (no such script)";
                        refresh_script_options();
                        dir.scripted_panic_def(&panic_def);
                    } else {
                        dir.scripted_panic(c.param.c_str());
                    }
                    break;
                case ent::DirectorCommand::BeginScript:
                    // v0.52: the game's own script runs in the VM. The director's numbers
                    // still come from our versions until it reads DirectorOptions from the VM.
                    // Our version still gives the stages, fires and special code; the options
                    // come from the game's script (LocalScript.DirectorOptions) when it ran.
                    if (!dir.begin_script(c.param.c_str())) note = " (no version of ours)";
                    if (kUseGameScripts && scripts.ready()) {
                        scripts.clear_table("LocalScript");  // a missing file leaves none
                        if (scripts.run_file_into(c.param.c_str(), "LocalScript")) note = "";
                        refresh_script_options();
                    }
                    break;
                case ent::DirectorCommand::EndScript:
                    dir.end_script();
                    scripts.clear_table("LocalScript");  // v0.53
                    refresh_script_options();
                    break;
                case ent::DirectorCommand::RunScript:
                    // v0.52: the game's script code in the VM; our hand-written versions
                    // (director_scripts.cpp) are kept and used when kUseGameScripts is off.
                    if (kUseGameScripts && scripts.ready()) {
                        if (!scripts.run_code(c.param.c_str())) note = " (script failed; see script: lines)";
                    } else if (!dir.script_call(c.param.c_str())) note = " (no version of this script code yet)";
                    break;
                case ent::DirectorCommand::EndCustomStage: dir.end_custom_stage(); break;
                case ent::DirectorCommand::FinaleStart:
                    // v0.56.1 [Bin] (server.dll 0x1028a9b0..): a gauntlet finale (type 1) runs
                    // director_gauntlet into LocalScript; then the map's finale script
                    // (<map>_finale) runs into MapScript, beside the map's own script. Its
                    // DirectorOptions give the stages (read_vm_stages); with none, the standard
                    // finale runs (none of our versions is used while the game's scripts run).
                    dir.set_finale_override(nullptr);
                    if (dir.vm_scripts() && scripts.ready()) {
                        static director::ScriptDef vm_finale;
                        static std::deque<std::string> stage_scripts;
                        vm_finale = director::ScriptDef{};
                        vm_finale.name = "game finale script";
                        stage_scripts.clear();
                        if (c.value == 1) scripts.run_file_into("director_gauntlet", "LocalScript");
                        const std::string fname = round_map + "_finale";
                        if (scripts.run_file_into(fname.c_str(), "MapScript") && c.value != 1) read_vm_stages(&vm_finale, &stage_scripts);
                        dir.set_finale_override(&vm_finale);
                        LOGI("director: finale script %s.nut: %u custom stages", fname.c_str(), static_cast<unsigned>(vm_finale.stages.size()));
                        refresh_script_options();
                    }
                    sacrifice = Sacrifice();
                    sacrifice.on = c.param == "sacrifice";  // v0.66.0
                    dir.finale_start(c.value);
                    scripts.fire_event(c.value == 1 ? "gauntlet_finale_start" : "finale_start");  // v0.53.4
                    if (c.value != 1) ents.end_rescue_doors();  // v1.0.6
                    if (c.value != 1 && !(mode_table.size() && (mode_table.is_survival(game_mode.c_str()) || mode_table.is_scavenge(game_mode.c_str()))))
                        s_mp.finale();  // v1.0.6 [Bin] matchmaking.dll 0x100036a0
                    hints.fire(instr::Event(c.value == 1 ? "gauntlet_finale_start" : "finale_start").set("rushes", 0).set("campaign", "L4D2C" + std::to_string(atoi(round_map.c_str() + 1))));
                    break;
                case ent::DirectorCommand::GauntletStopPanic: dir.gauntlet_stop(); break;
                case ent::DirectorCommand::EscapeFinished:
                    dir.escape_finished();
                    rescue_here = false;
                    hints.fire(instr::Event("finale_vehicle_leaving").set("survivorcount", 1 + bots.count()));  // v0.63.0
                    break;
                case ent::DirectorCommand::AdvanceFinale: dir.advance_finale(); break;
                case ent::DirectorCommand::ForceSurvivorPositions: intro.held = true; break;
                case ent::DirectorCommand::ReleaseSurvivorPositions: intro.held = false; break;
                case ent::DirectorCommand::StartIntro: break;
                case ent::DirectorCommand::EscapeForcePositions:
                    escape_held = true;
                    break;
                case ent::DirectorCommand::FinishIntro:
                    intro.held = false;
                    if (intro.active() && !intro.moving) intro = Intro();
                    break;
                case ent::DirectorCommand::SpawnZombie: {
                    // [Bin] info_zombie_spawn (server.dll 0x1029bd80): one of its population, right where it
                    // stands, facing its way; a common rushes in at once. Then the output for what came.
                    float at[3], pitch = 0, yaw = 0, roll = 0;
                    ents.position(c.value, at);
                    sscanf(ents.value(c.value, "angles").c_str(), "%f %f %f", &pitch, &yaw, &roll);
                    const uint32_t id = chars.active() ? chars.spawn_from(c.param.c_str(), at, yaw) : 0;
                    if (!id) {
                        note = s_net.client() ? " (the host's)" : " (no model of its population, or no room)";
                        break;
                    }
                    const special::Class cls = chars.class_of_uid(id);
                    map_witches.push_back({c.value, id, cls != special::Class::Witch});
                    static const char* const kSpawned[special::kClassCount] = {"OnSpawnNormal", "OnSpawnSmoker", "OnSpawnBoomer", "OnSpawnHunter", "OnSpawnSpitter",
                                                                               "OnSpawnJockey", "OnSpawnCharger", "OnSpawnTank", "OnSpawnWitch"};
                    ents.fire_output(c.value, kSpawned[static_cast<int>(cls)]);
                    break;
                }
                // v0.66.0 [Bin] 0x1025e520: whoever has the best answer to it, at once.
                case ent::DirectorCommand::FireConcept: concepts_asked.push_back(c); break;
                // v0.66.0 The Sacrifice ([Bin] 0x10295950, 0x102958c0, 0x10295610).
                case ent::DirectorCommand::SacrificeRun: script_event("player_begin_sacrifice_run", "userid", 1); break;
                case ent::DirectorCommand::SacrificeSucceeded:
                    sacrifice.won = true;
                    script_event("player_complete_sacrifice", "userid", 1);
                    break;
                case ent::DirectorCommand::SacrificeFailed: sacrifice.lost = true; break;
                // [Bin] 0x10295590: a gauntlet's Tank need not wait for a good place to come from; ours asks for
                // it at once anyway.
                case ent::DirectorCommand::ForceTank: break;
                case ent::DirectorCommand::EscapeStarted:  // [Bin] 0x1025c7b0
                    hints.fire(instr::Event("finale_vehicle_incoming").set("campaign", "L4D2C" + std::to_string(atoi(round_map.c_str() + 1))));
                    break;
                case ent::DirectorCommand::VehicleReady: vehicle_ready = rescue_here = true; break;  // [Bin] 0x1028a000
                case ent::DirectorCommand::StartleZombie:
                    for (const MapWitch& w : map_witches)
                        if (w.spawner == c.value) chars.startle(w.uid);
                    break;
            }
            static const char* const kNames[] = {"PanicEvent", "ForcePanicEvent", "ScriptedPanicEvent", "BeginScript", "EndScript",
                                                 "RunScriptCode", "EndCustomScriptedStage", "FinaleStart", "GauntletStopPanic",
                                                 "FinaleEscapeFinished", "AdvanceFinaleState", "ForceSurvivorPositions",
                                                 "ReleaseSurvivorPositions", "StartIntro", "FinishIntro", "SpawnZombie",
                                                 "StartleZombie", "FinaleEscapeForceSurvivorPositions", "FireConceptToAny",
                                                 "SacrificePlayerBeginsRun", "SacrificeEscapeSucceeded", "SacrificeEscapeFailed",
                                                 "ForceTankSpawn", "FinaleEscapeStarted", "FinaleEscapeVehicleReadyForSurvivors"};
            LOGI("director: map asks %s(%s)%s; script '%s', finale '%s' stage %d, panic %s, finale %s", kNames[c.kind], c.param.c_str(), note,
                 dir.script_name(), dir.finale_script_name(), dir.finale_stage_number(), director::panic_stage_name(dir.panic_stage()),
                 director::finale_stage_name(dir.finale_stage()));
        }
        cmds.clear();
        post_script_fires();
    };
    // v0.66.0 what the map's smaller entities do to the world (ent::WorldCommand).
    auto run_world_commands = [&]() {
        for (const ent::WorldCommand& c : ents.world_commands()) {
            const int by = c.activator == ent::kPlayerEntity ? -1 : ent::is_mate(c.activator) ? ent::kMateEntity - c.activator : Pickups::kNobody;
            switch (c.kind) {
                case ent::WorldCommand::Explode:
                case ent::WorldCommand::Hurt: {
                    const bool bang = c.kind == ent::WorldCommand::Explode;
                    if (bang && !(c.flags & 64)) play_at("BaseExplosionEffect.Sound", -1, c.spot);  // [SDK] SF_ENVEXPLOSION_NOSOUND
                    if (c.amount <= 0) break;
                    Boom b;
                    memcpy(b.at, c.at, sizeof b.at);
                    b.radius = c.radius;
                    b.amount = c.amount;
                    b.type = c.type;
                    b.spares = c.spares;
                    b.by = bang ? Pickups::kNobody : by;
                    const int killed = boom(b);
                    LOGI("map: %.0f damage within %.0f of (%.0f %.0f %.0f), %d infected killed", c.amount, c.radius, c.at[0], c.at[1], c.at[2], killed);
                    break;
                }
                case ent::WorldCommand::PutOut: {
                    for (int i = 0; i < 4; ++i) {
                        float lo[3], hi[3];
                        if (!infernos[i].active() || !(c.flags & (fire_of_crackers[i] ? 4u : 1u)) || !infernos[i].box(lo, hi)) continue;
                        bool apart = false;
                        for (int k = 0; k < 3; ++k) apart = apart || lo[k] > c.hi[k] || hi[k] < c.lo[k];
                        if (!apart) infernos[i].put_out();
                    }
                    if (c.flags & 2) chars.clear_spit(c.lo, c.hi);
                    break;
                }
                case ent::WorldCommand::Rock: {
                    // [SDK] AngleVectors: that way when it has nothing to throw at.
                    float pitch = 0, yaw = 0, roll = 0;
                    sscanf(ents.value(c.entity, "angles").c_str(), "%f %f %f", &pitch, &yaw, &roll);
                    const float p = pitch * 0.017453292f, y = yaw * 0.017453292f, way[3] = {cosf(p) * cosf(y), cosf(p) * sinf(y), -sinf(p)};
                    chars.throw_rock(c.at, c.flags & 1 ? c.spot : nullptr, way, c.amount);
                    break;
                }
                case ent::WorldCommand::SpawnZombie: {
                    const uint32_t id = chars.active() ? chars.spawn_named(c.what.c_str(), c.at, c.yaw) : 0;
                    if (id) map_spawns.push_back({c.entity, id});
                    LOGI("map: entity %d brings in %s%s", c.entity, c.what.c_str(), id || s_net.client() ? "" : " (no such model, or no room)");
                    break;
                }
            }
        }
        ents.world_commands().clear();
        for (size_t k = map_spawns.size(); k-- > 0;) {
            if (chars.alive_uid(map_spawns[k].uid)) continue;
            const int spawner = map_spawns[k].spawner;
            map_spawns.erase(map_spawns.begin() + static_cast<long>(k));
            ents.zombie_died(spawner);
        }
    };
    // v1.1.0 The physics' part of a tick, after the entities': who is about, what it did to them, what it sounded like.
    auto run_physics = [&](float dt, bool walks) {
        phys::Props& props = physics.props;
        if (!props.on()) return;
        static std::vector<phys::Person> people;
        people.clear();
        const auto add = [&](const player::Player& p, int id) {
            if (p.life == player::Life::Dead) return;
            phys::Person o;
            o.id = id;
            memcpy(o.feet, p.mv.pos, sizeof o.feet);
            memcpy(o.vel, p.mv.vel, sizeof o.vel);
            o.radius = p.mp.hull_maxs[0];
            o.height = move::hull_height(p.mv, p.mp);
            o.down = p.life != player::Life::Alive || p.hang.on;
            people.push_back(o);
        };
        if (walks && !pl_absent) add(pl, ent::kPlayerEntity);
        if (!s_net.client()) {
            for (int b = 0; b < bots.count(); ++b) add(bots.body(b), ent::mate_entity(b));
            for (int i = 0; i < chars.count(); ++i) {
                const infected::Agent& a = chars.agent(i);
                if (!infected::alive(&a)) continue;
                phys::Person o;
                o.id = ent::infected_entity(chars.uid(i));
                memcpy(o.feet, a.pos, sizeof o.feet);
                memcpy(o.vel, a.fly, sizeof o.vel);
                o.radius = chars.tuning().hull_radius;
                o.height = chars.tuning().hull_height;
                o.player = a.cls != special::Class::None && a.cls != special::Class::Witch;
                o.survivor = false;
                people.push_back(o);
            }
        }
        physics.end(dt, people);
        for (const phys::Clank& c : props.clanks()) {
            if (!snd_ok) break;
            snd::PlayParams p;
            p.pos = c.at;
            p.volume = c.volume;
            sounds.play(c.sound, p);
        }
        props.clanks().clear();
        for (const phys::Props::Lift& l : props.lifts()) {
            player::Player* const p = l.id == ent::kPlayerEntity ? &pl : ent::is_mate(l.id) && ent::mate_index(l.id) < bots.count() ? &bots.body(ent::mate_index(l.id)) : nullptr;
            if (!p || (p != &pl && bots.control(ent::mate_index(l.id)) != SurvivorBots::Control::Brain)) continue;
            memcpy(p->mv.pos, l.feet, sizeof l.feet);
        }
        props.lifts().clear();
        for (const phys::Crushed& c : props.crushed()) {  // [Bin] 0x102dd370; the push is whose the prop's was for ten seconds
            if (c.by == c.id) continue;
            const float from[3] = {c.at[0] - c.force[0] * 1e-3f, c.at[1] - c.force[1] * 1e-3f, c.at[2] - c.force[2] * 1e-3f};
            if (ent::is_infected(c.id)) {
                for (int i = 0; i < chars.count(); ++i) {
                    if (ent::infected_entity(chars.uid(i)) != c.id) continue;
                    chars.set_attacker(c.by == ent::kPlayerEntity ? -1 : ent::is_mate(c.by) ? ent::mate_index(c.by) : -2);
                    chars.damage(i, c.damage, false, from);
                    chars.set_attacker(-2);
                    break;
                }
                continue;
            }
            const int b = ent::is_mate(c.id) ? ent::mate_index(c.id) : -1;
            if (c.id != ent::kPlayerEntity && (b < 0 || b >= bots.count())) continue;
            player::Player& p = b < 0 ? pl : bots.body(b);
            dmg::Info d;
            d.type = dmg::kCrush;
            d.amount = c.damage;
            d.attacker = ent::is_infected(c.by) ? dmg::Attacker::Infected : dmg::Attacker::World;
            if (ent::is_infected(c.by)) d.by = dmg::By::infected(static_cast<uint32_t>(ent::kInfectedEntity - c.by));
            d.has_from = true;
            memcpy(d.from, from, sizeof d.from);
            const player::Life before = p.life;
            const float took = player::take_damage(p, d).taken;
            LOGI("physics: %s hit by entity %d: %.0f (%s -> %s)", b < 0 ? "the player" : bots.name(b), c.entity, took, player::life_name(before), player::life_name(p.life));
        }
        props.crushed().clear();
    };
    // v0.47: the intro cameras' inputs.
    auto run_view_commands = [&]() {
        std::vector<ent::ViewCommand>& vc = ents.view_commands();
        for (const ent::ViewCommand& c : vc) {
            switch (c.kind) {
                case ent::ViewCommand::ParentAttachment: {
                    const std::string pn = ents.value(c.entity, "parentname");
                    const int given = ents.given_parent(c.entity);  // v0.62.9 the SetParent input
                    const int par = given >= 0 ? given : pn.empty() ? -1 : ents.find(pn.c_str());
                    cam_parents[c.entity] = {par, c.param};
                    break;
                }
                case ent::ViewCommand::ViewControl: {
                    // [Data] info_survivor_position "SurvivorName": the survivor that position
                    // is for (nick, rochelle, coach, ellis; bill, zoey, louis, francis).
                    static const char* const kTalker[8] = {"Gambler", "Producer", "Coach", "Mechanic", "NamVet", "TeenGirl", "Manager", "Biker"};
                    static const char* const kName[8] = {"nick", "rochelle", "coach", "ellis", "bill", "zoey", "louis", "francis"};
                    const std::string who = ents.value(c.entity, "SurvivorName");
                    bool mine = false;
                    for (int k = 0; k < 8; ++k)
                        if (strcasecmp(survivor_name.c_str(), kTalker[k]) == 0 && strcasecmp(who.c_str(), kName[k]) == 0) mine = true;
                    if (!mine) break;
                    const int camera = ents.find(c.param.c_str());
                    if (camera < 0) break;
                    intro.camera = camera;
                    intro.moving = false;
                    const std::string f = ents.value(camera, "fov");
                    intro.cam_fov = f.empty() ? 90.f : static_cast<float>(atof(f.c_str()));
                    if (intro.cam_fov <= 1.f) intro.cam_fov = 90.f;
                    intro.fov = intro.cam_fov;
                    LOGI("intro: the view goes through %s (fov %.0f)", c.param.c_str(), intro.cam_fov);
                    break;
                }
                case ent::ViewCommand::Fade: {  // v0.52 [SDK] env_fade (game/screen_fade.h)
                    float rgb[3] = {0, 0, 0};
                    sscanf(ents.value(c.entity, "rendercolor").c_str(), "%f %f %f", &rgb[0], &rgb[1], &rgb[2]);
                    for (float& v : rgb) v /= 255.f;
                    const std::string ra = ents.value(c.entity, "renderamt");
                    const float amt = ra.empty() ? 255.f : static_cast<float>(atof(ra.c_str()));
                    const int sf = atoi(ents.value(c.entity, "spawnflags").c_str());
                    fade::start(screen_fade, rgb, amt / 255.f, static_cast<float>(atof(ents.value(c.entity, "duration").c_str())),
                                static_cast<float>(atof(ents.value(c.entity, "holdtime").c_str())), sf);
                    LOGI("fade: %s %s over %.1f s", ents.value(c.entity, "targetname").c_str(), (sf & fade::kIn) ? "in" : "out", screen_fade.duration);
                    break;
                }
                case ent::ViewCommand::CameraEnable: {
                    // v0.60.0 point_viewcontrol_multiplayer Enable: every player's view goes
                    // through it at once ([Obs] a hard cut), with its "fov".
                    const std::string f = ents.value(c.entity, "fov");
                    outro_camera = c.entity;
                    outro_fov = f.empty() ? 90.f : static_cast<float>(atof(f.c_str()));
                    if (outro_fov <= 1.f) outro_fov = 90.f;
                    LOGI("camera: the view goes through %s (fov %.0f)", ents.value(c.entity, "targetname").c_str(), outro_fov);
                    break;
                }
                case ent::ViewCommand::CameraDisable:
                    if (outro_camera == c.entity) {
                        outro_camera = -1;
                        LOGI("camera: %s off", ents.value(c.entity, "targetname").c_str());
                    }
                    break;
                case ent::ViewCommand::TimeScale: {
                    // v0.60.0 [Bin] func_timescale: Start blends to desiredTimescale, Stop back
                    // to 1 and Reset to 1 at once (Start only while not started, the others only while started).
                    auto key = [&](const char* k, float d) {
                        const std::string v = ents.value(c.entity, k);
                        return v.empty() ? d : static_cast<float>(atof(v.c_str()));
                    };
                    const float accel = key("acceleration", 0.05f), min_rate = key("minBlendRate", 0.1f), mul = key("blendDeltaMultiplier", 3.f);
                    bool& started = timescale_started[c.entity];
                    if (c.param == "start" && !started) {
                        started = true;
                        time_scale.blend_to(key("desiredTimescale", 1.f), accel, min_rate, mul);
                    } else if (c.param == "stop" && started) {
                        started = false;
                        time_scale.blend_to(1.f, accel, min_rate, mul);
                    } else if (c.param == "reset" && started) {
                        started = false;
                        time_scale.reset();
                    }
                    LOGI("time scale: %s %s", ents.value(c.entity, "targetname").c_str(), c.param.c_str());
                    break;
                }
                case ent::ViewCommand::StatsCrawl:
                case ent::ViewCommand::Credits: {
                    // v0.60.0 [Bin] env_outtro_stats RollStatsCrawl: the stats crawl
                    // (scripts/stats_crawl.txt, the campaign's OuttroImage). [Ours] RollCredits
                    // (the Credits map's Valve names) rolls the same crawl.
                    if (crawl.active()) break;
                    fold_stats();
                    for (cstats::Survivor& sv : campaign_stats.survivors) {
                        sv.alive = false;
                        sv.local = strcasecmp(sv.character.c_str(), survivor_name.c_str()) == 0;
                        if (sv.local) sv.player = plat::user_name();
                        if (sv.local) sv.alive = pl.life != player::Life::Dead;
                        for (int b = 0; b < bots.count(); ++b)
                            if (strcasecmp(sv.character.c_str(), bots.name(b)) == 0) sv.alive = bots.body(b).life != player::Life::Dead;
                    }
                    for (int r = -1; r < bots.count(); ++r) campaign_stats.at(r < 0 ? survivor_name.c_str() : bots.name(r));
                    end_art.load(kDataDir);
                    char path[256];
                    snprintf(path, sizeof path, "%s/scripts/stats_crawl.txt", kDataDir);
                    plat::FileData f;
                    if (!plat::read_file(path, &f)) {
                        LOGI("stats crawl: no %s (run hudconv)", path);
                        break;
                    }
                    static const char* const kDiff[4] = {"#L4D360UI_Difficulty_easy", "#L4D360UI_Difficulty_normal", "#L4D360UI_Difficulty_hard",
                                                         "#L4D360UI_Difficulty_impossible"};
                    const int di = ui.difficulty() < 0 ? 0 : ui.difficulty() > 3 ? 3 : ui.difficulty();
                    cstats::Params cp;
                    std::vector<cstats::Line> lines;
                    cstats::build_crawl(
                        reinterpret_cast<const char*>(f.data), f.size, campaign_stats, kDiff[di],
                        [&](const char* t) { return game_feed.pattern(t); }, [](const char* ch) { return std::string(demo::survivor_shown_name(ch)); },
                        [](const char* ch) { return !strcasecmp(ch, "Producer") || !strcasecmp(ch, "TeenGirl") || !strcasecmp(ch, "TeenAngst"); }, &cp,
                        &lines);
                    f.release();
                    // The campaign's OuttroImage overrides the file's image.
                    std::string img = cp.image;
                    const char* here = map_idx >= 0 && map_idx < maps.count ? maps.names[map_idx] : "";
                    for (const menu::Campaign& mc : ui.campaigns)
                        for (const menu::Chapter& ch : mc.chapters)
                            if (ch.map == here && !mc.outtro_image.empty()) img = mc.outtro_image;
                    static unsigned crawl_image = 0;
                    static uint32_t ciw = 0, cih = 0;
                    if (crawl_image) render::release_vtex(crawl_image);
                    crawl_image = img.empty() ? 0 : render::acquire_vtex(kDataDir, img.c_str(), render::TexFilter::Bilinear, nullptr, nullptr, &ciw, &cih, nullptr, true);
                    crawl.start(std::move(lines), cp, crawl_image, ciw, cih, end_art, kScreenH);
                    campaign_end_t = -1;
                    LOGI("stats crawl: %u survivors, %.0f s played, image %s%s", static_cast<unsigned>(campaign_stats.survivors.size()),
                         campaign_stats.mission_time, img.c_str(), crawl_image ? "" : " (not converted)");
                    break;
                }
                case ent::ViewCommand::StartMovement:
                    if (c.entity == intro.camera && !intro.moving) {
                        intro.moving = true;
                        intro.move_t = 0;
                        memcpy(intro.from, &cam.pos, sizeof intro.from);
                        intro.from_yaw = cam.yaw_deg;
                        intro.from_pitch = cam.pitch_deg;
                        LOGI("intro: into the survivor's eyes");
                    }
                    break;
            }
        }
        vc.clear();
    };
    // v0.43: the response system. SpeakResponseConcept asks come from the map; each answer
    // plays its scene's sound on the speaker, fires its entity input and queues its follow-up.
    // v0.47: the bots speak too: speaker ids kBotSpeaker - i.
    constexpr int kBotSpeaker = -1000;
    auto bot_of = [&](int e) { return e <= kBotSpeaker && e > kBotSpeaker - 100 && kBotSpeaker - e < bots.count() ? kBotSpeaker - e : -1; };
    // v0.57.1: the L4D1 survivors speak as kL4D1Speaker - i.
    constexpr int kL4D1Speaker = -1100;
    auto l4d1_of = [&](int e) { return e <= kL4D1Speaker && e > kL4D1Speaker - 100 && kL4D1Speaker - e < l4d1.count() && l4d1.shown(kL4D1Speaker - e) ? kL4D1Speaker - e : -1; };
    auto speaker_body = [&](int e) -> const player::Player* {
        if (e == ent::kPlayerEntity) return &pl;
        const int b = bot_of(e);
        if (b >= 0) return &bots.body(b);
        const int l = l4d1_of(e);
        return l >= 0 ? &l4d1.body(l) : nullptr;
    };
    // v0.57.1: a survivor's speaker id by its talker name ("Biker"), or -100.
    auto speaker_named = [&](const char* name) -> int {
        if (strcasecmp(name, survivor_name.c_str()) == 0) return ent::kPlayerEntity;
        for (int b = 0; b < bots.count(); ++b)
            if (strcasecmp(name, bots.name(b)) == 0) return kBotSpeaker - b;
        for (int b = 0; b < l4d1.count(); ++b)
            if (l4d1.shown(b) && strcasecmp(name, l4d1.name(b)) == 0) return kL4D1Speaker - b;
        return -100;
    };
    auto talk_name = [&](int e) -> std::string {
        if (e == ent::kPlayerEntity) return survivor_name;
        if (bot_of(e) >= 0) return bots.name(bot_of(e));
        if (l4d1_of(e) >= 0) return l4d1.name(l4d1_of(e));
        if (e < 0) return std::string();
        char tn[96];
        ents.targetname(e, tn, sizeof tn);
        return tn;
    };
    // v0.63.0: what a survivor says about what just happened to them, by the game's own concepts and
    // rules ([Bin] CTerrorPlayer::SpeakIfAllowed, game/expresser.h). A client asks the host.
    auto survivor_say = [&](int speaker, const char* concept, const talker::Facts& extra) {
        // v0.67.0 [Bin] a poured can: "Score" and how many are still needed ([Data] "Ten to go!", "One more!").
        if (extra.empty() && !strcmp(concept, "PlayerPourFinished") && ents.scavenge().goal > 0) {
            talkers.say(speaker, concept, {{"Score", std::to_string(ents.scavenge().score)}, {"ToWin", std::to_string(ents.scavenge().to_win())}});
            return;
        }
        talkers.say(speaker, concept, extra);
    };
    // v0.66.1 the player slammed by a Charger, or thrown out of its way.
    auto charger_knock = [&] {
        demo::InfectedCrowd::Knock knock;
        if (!walk || !bots_ok || s_net.client() || !chars.take_knock(-1, &knock) || pl.life == player::Life::Dead) return;
        const player::Life was = pl.life;
        const player::Result r = bots.take_knock(pl, knock, collision);
        LOGI("player: %s by a Charger, %.0f damage",
             knock.kind == demo::InfectedCrowd::Knock::Rock ? "knocked flat by a Tank's rock, not" : knock.kind == demo::InfectedCrowd::Knock::Thrown ? "thrown aside"
             : knock.wall ? "slammed against a wall" : "slammed on the ground", r.taken);
        if (pl.life != was) LOGI("player: %s -> %s (Charger or rock)", player::life_name(was), player::life_name(pl.life));
    };
    // v0.65.0 survivor `who` (-1 the player, else a bot) caught an edge, stepped down from it or let
    // go: the game's events ([Bin] 0x10320d5a, 0x10316c75), and whatever held it lets go of it.
    auto ledge_step = [&](int who, const player::Player& p) {
        using Did = player::Hang::Did;
        if (p.hang.did == Did::Nothing) return;
        const char* name = who < 0 ? survivor_name.c_str() : bots.name(who);
        const float* a = p.mv.pos;
        LOGI("ledge: %s %s at (%.0f %.0f %.0f)", name, p.hang.did == Did::Grabbed ? "hangs" : p.hang.did == Did::Released ? "steps down" : "lets go",
             a[0], a[1], a[2]);
        script_event(p.hang.did == Did::Grabbed ? "player_ledge_grab" : "player_ledge_release", "userid", who + 2);
        if (p.hang.did == Did::Grabbed && who < 0) chars.let_go_of(-1);
    };
    // v0.65.0 the cry of a long fall ([Bin] 0x1031e510). (Its music: game_music.h.)
    auto long_falls = [&]() {
        static bool hung[5] = {}, fell[5] = {};
        static double cry_ok[5] = {}, look_ok[5] = {};
        const double now = static_cast<double>(plat::now_us()) / 1e6;
        for (int s = 0; s <= bots.count() && s < 5; ++s) {
            if (s > 0 && !bots.shown(s - 1)) continue;
            const player::Player& p = s == 0 ? pl : bots.body(s - 1);
            const bool hangs = p.hang.on, falls = p.life == player::Life::Alive && p.hang.falling && !p.mv.on_ground;
            // The cry: at 560 units/s, not again for 5 s, nor for 5 s after a hold; not over water.
            if (hangs && !hung[s]) cry_ok[s] = now + 5.0;
            const bool slipped = falls && !fell[s];
            hung[s] = hangs;
            fell[s] = falls;
            if (p.life != player::Life::Alive || p.mv.on_ground || p.mv.ladder >= 0 || p.falls_free > 0) continue;
            if (!slipped && (p.mv.vel[2] > -560.f || now < cry_ok[s] || now < look_ok[s])) continue;
            look_ok[s] = now + 0.1;
            const float end[3] = {p.mv.pos[0], p.mv.pos[1], p.mv.pos[2] - 1000.f}, o[3] = {0, 0, 0};
            coll::Trace t;
            if (!slipped && collision.has_water()) {
                collision.trace(p.mv.pos, end, o, o, vmapfmt::CONTENTS_WATER, &t);
                if (t.start_solid || t.fraction < 1.f) continue;
            }
            cry_ok[s] = now + 5.0;
            std::string who = s == 0 ? survivor_name : std::string(bots.name(s - 1));
            for (char& c : who) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
            play_at("Player.Fall", s == 0 ? kSndPlayer : kSndBodies + s - 1, s == 0 ? nullptr : p.mv.pos, who.c_str(), "player");
        }
    };
    // [Bin] z_reload_chatter_intensity 0.25, z_reload_chatter_nearby_friend_range 600: a reload
    // is called out in a fight (the director's intensity at least 0.25 [Ours: the team's]) with a
    // friend near enough to hear it.
    auto reload_chatter = [&](int speaker) -> bool {
        const player::Player* sp = speaker_body(speaker);
        if (!sp || dir.intensity() < 0.25f) return false;
        auto near = [&](const player::Player& o) {
            if (&o == sp || o.life == player::Life::Dead) return false;
            const float d[3] = {o.mv.pos[0] - sp->mv.pos[0], o.mv.pos[1] - sp->mv.pos[1], o.mv.pos[2] - sp->mv.pos[2]};
            return d[0] * d[0] + d[1] * d[1] + d[2] * d[2] < 600.f * 600.f;
        };
        if (near(pl)) return true;
        for (int b = 0; b < bots.count(); ++b)
            if (near(bots.body(b))) return true;
        return false;
    };
    auto parse_facts = [&](const std::string& spec, int activator, talker::Facts* out) {
        // "key:value" items, space or comma separated; "!activator" names whoever caused it.
        size_t p = 0;
        while (p < spec.size()) {
            while (p < spec.size() && (spec[p] == ' ' || spec[p] == ',')) ++p;
            size_t e = p;
            while (e < spec.size() && spec[e] != ' ' && spec[e] != ',') ++e;
            const std::string item = spec.substr(p, e - p);
            p = e;
            const size_t c = item.find(':');
            if (c == std::string::npos || c == 0) continue;
            std::string v = item.substr(c + 1);
            if (strcasecmp(v.c_str(), "!activator") == 0) v = talk_name(activator);
            out->push_back({item.substr(0, c), v});
        }
    };
    // v0.57.1 [SDK] inputs sent to a survivor by name ("!francis") and info_l4d1_survivor_spawn's
    // SpawnSurvivor (ent::SurvivorCommand). [Data] c6m1 / c6m3's relays: SpawnSurvivor, then
    // TeleportToSurvivorPosition <info_survivor_position> (its "HideWeapons" puts the gun
    // away), ReleaseFromSurvivorPosition, Kill, SpeakResponseConcept, SetGlowEnabled,
    // RemoveWeaponUpgrades.
    static bool s_ahead = false;  // v1.0.6 (net_hooks.run_ahead)
    auto run_survivor_commands = [&]() {
        std::vector<ent::SurvivorCommand>& sc = ents.survivor_commands();
        auto yaw_of = [&](int e) {
            float a0 = 0, a1 = 0, a2 = 0;
            return sscanf(ents.value(e, "angles").c_str(), "%f %f %f", &a0, &a1, &a2) == 3 ? a1 : 0.f;
        };
        for (const ent::SurvivorCommand& c : sc) {
            if (c.entity >= 0) {
                const int ch = atoi(ents.value(c.entity, "character").c_str());
                const int b = l4d1.by_character(ch);
                if (b < 0) {
                    LOGI("l4d1: SpawnSurvivor: character %d not loaded", ch);
                    continue;
                }
                float f[3];
                ents.position(c.entity, f);
                l4d1.place(b, f, yaw_of(c.entity), false, collision);
                l4d1.set_shown(b, true);
                LOGI("l4d1: %s spawned at (%.0f %.0f %.0f)", l4d1.name(b), f[0], f[1], f[2]);
                continue;
            }
            // [Data] the names the maps use, to the talker's.
            static const char* const kNames[][2] = {{"bill", "NamVet"},  {"zoey", "TeenGirl"},     {"francis", "Biker"}, {"louis", "Manager"},
                                                    {"nick", "Gambler"}, {"rochelle", "Producer"}, {"coach", "Coach"},   {"ellis", "Mechanic"}};
            const char* who = nullptr;
            for (const auto& k : kNames)
                if (c.who == k[0]) who = k[1];
            const int sp = who ? speaker_named(who) : -100;
            const int lb = l4d1_of(sp);
            if (sp == -100) {
                LOGI("io: !%s.%s: no such survivor here", c.who.c_str(), c.input.c_str());
                continue;
            }
            if (!strcasecmp(c.input.c_str(), "SpeakResponseConcept")) {
                const size_t s = c.param.find_first_of(" ,");
                const std::string concept = c.param.substr(0, s);
                talker::Facts extra;
                if (s != std::string::npos) parse_facts(c.param.substr(s + 1), -1, &extra);
                if (!concept.empty() && !s_ahead) talkers.speech.speak(sp, concept, extra);
            } else if (lb >= 0 && !strcasecmp(c.input.c_str(), "TeleportToSurvivorPosition")) {
                const int pos = ents.find(c.param.c_str());
                if (pos < 0) {
                    LOGI("l4d1: %s: no survivor position %s", who, c.param.c_str());
                    continue;
                }
                float f[3];
                ents.position(pos, f);
                l4d1.place(lb, f, yaw_of(pos), atoi(ents.value(pos, "HideWeapons").c_str()) != 0, collision);
                LOGI("l4d1: %s to %s", who, c.param.c_str());
            } else if (lb >= 0 && !strcasecmp(c.input.c_str(), "ReleaseFromSurvivorPosition")) {
                l4d1.set_hide_gun(lb, false);
            } else if (lb >= 0 && !strcasecmp(c.input.c_str(), "Kill")) {
                l4d1.set_shown(lb, false);
                if (s_give.giver == lb) {
                    s_give.giver = -1;
                    s_give.kind = nullptr;
                }
                LOGI("l4d1: %s removed", who);
            } else if (!strcasecmp(c.input.c_str(), "SetGlowEnabled")) {  // v1.0.6
                team_glow.enable(lb >= 0 ? lb : bot_of(sp) + 1, lb >= 0, atoi(c.param.c_str()) != 0);
                LOGI("io: !%s.SetGlowEnabled %s", c.who.c_str(), c.param.c_str());
            } else if (!strcasecmp(c.input.c_str(), "RemoveWeaponUpgrades")) {
                // [Ours] nothing to do: these carry no upgrades.
            } else {
                LOGI("io: !%s.%s: not handled", c.who.c_str(), c.input.c_str());
            }
        }
        sc.clear();
    };
    // v0.57.1 [Bin] what an L4D1 survivor hands out (server.dll 0x103b00e0), over the living
    // survivors of the players' team (team 2: not the L4D1 survivors):
    // - more of them under 50 health than carrying a first aid kit: a first aid kit, or pain
    //   pills when the mode's cm_TempHealthOnly is set;
    // - else, while neither has been handed out, RandomInt(0, 100) below 2 a chainsaw, below 4
    //   an M60 ([Est] the limited flag's start: available until one is given);
    // - else RandomInt(0, 4): a molotov, bile jar, pipe bomb, pain pills or adrenaline.
    uint32_t give_rng = static_cast<uint32_t>(plat::now_us()) | 1u;
    auto give_random = [&]() {
        give_rng ^= give_rng << 13;
        give_rng ^= give_rng >> 17;
        give_rng ^= give_rng << 5;
        return give_rng;
    };
    auto l4d1_pick_item = [&]() -> const items::Kind* {
        int kits = 0, hurt = 0;
        auto tally = [&](const player::Player& p, const items::Inventory& iv) {
            if (p.life == player::Life::Dead) return;
            const items::Held& k = iv.slot(items::kKit);
            if (k.kind && k.kind->cls == "weapon_first_aid_kit") ++kits;
            if (p.health < 50.f) ++hurt;
        };
        tally(pl, inv);
        for (int b = 0; b < bots.count(); ++b) tally(bots.body(b), bots.inventory(b));
        const char* cls = nullptr;
        if (hurt > kits) {
            cls = s_rules.on(mutation::kFades) ? "weapon_pain_pills" : "weapon_first_aid_kit";
        } else {
            if (s_give.limited_left) {
                const uint32_t r = give_random() % 101u;
                if (r < 2) cls = "weapon_chainsaw";
                else if (r < 4) cls = "weapon_rifle_m60";
                if (cls) s_give.limited_left = false;
            }
            static const char* const kPick[5] = {"weapon_molotov", "weapon_vomitjar", "weapon_pipe_bomb", "weapon_pain_pills", "weapon_adrenaline"};
            if (!cls) cls = kPick[give_random() % 5u];
        }
        return catalog.find(cls);
    };
    // [SDK] Weapon_Drop toward a target: VecCheckToss(start, target, height ratio 0.2, gravity
    // x1): an arc whose top is halfway, as high as the space above allows (300 up, 15 under a
    // ceiling), at most 0.2 of the distance above the higher end. False: no arc (just dropped).
    auto toss = [&](const float a[3], const float b[3], float out[3]) {
        const float g = 800.f;  // [SDK] sv_gravity
        float mid[3] = {(a[0] + b[0]) * 0.5f, (a[1] + b[1]) * 0.5f, (a[2] + b[2]) * 0.5f};
        const float up[3] = {mid[0], mid[1], mid[2] + 300.f};
        const float zero[3] = {0, 0, 0};
        coll::Trace t;
        collision.trace(mid, up, zero, zero, vmapfmt::CONTENTS_SOLID, &t);  // [SDK] MASK_SOLID_BRUSHONLY
        mid[2] += 300.f * t.fraction;
        if (t.fraction < 1.f) mid[2] -= 15.f;
        const float d[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
        const float hmax = 0.2f * sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        const float hi = a[2] > b[2] ? a[2] : b[2];
        if (mid[2] - hi > hmax) mid[2] = hi + hmax;
        if (mid[2] < a[2] || mid[2] < b[2]) return false;
        const float t1 = sqrtf((mid[2] - a[2]) / (0.5f * g)), t2 = sqrtf((mid[2] - b[2]) / (0.5f * g));
        if (t1 < 0.1f) return false;
        for (int k = 0; k < 3; ++k) out[k] = d[k] / (t1 + t2);
        out[2] = g * t1;
        return true;
    };
    // [Bin] SurvivorGiveItem's aim (server.dll 0x103af8f0): of the info_targets named
    // "throw_item_target" in sight of the giver's eye (mask 0x2006041), the one whose level
    // direction lines up best with `dir`.
    auto pick_throw_target = [&](const float eye[3], const float dir[3], float out[3]) {
        float best = -1.f;
        bool found = false;
        char tn[64];
        for (uint32_t e = 0; e < ents.count(); ++e) {
            if (!ents.is_class(static_cast<int>(e), "info_target")) continue;
            ents.targetname(static_cast<int>(e), tn, sizeof tn);
            if (strcasecmp(tn, "throw_item_target") != 0) continue;
            float p[3];
            ents.position(static_cast<int>(e), p);
            const float zero[3] = {0, 0, 0};
            coll::Trace t;
            collision.trace(eye, p, zero, zero, 0x2006041u, &t);
            if (t.fraction < 1.f || t.start_solid) continue;
            float d[3] = {p[0] - eye[0], p[1] - eye[1], 0};
            const float l = sqrtf(d[0] * d[0] + d[1] * d[1]);
            if (l > 0) {
                d[0] /= l;
                d[1] /= l;
            }
            const float dot = d[0] * dir[0] + d[1] * dir[1];
            if (dot > best) {
                best = dot;
                memcpy(out, p, sizeof(float) * 3);
                found = true;
            }
        }
        return found;
    };
    // [Bin] SurvivorAttractAndGiveItem: an L4D1 survivor that took the director's flag holds the
    // item and calls out (SurvivorAttractForItemGive), looking at the survivor it might give it
    // to: of the players' team up, not down, within 800 of its eye and in sight, the nearest,
    // within 450 the one looking most toward it. Once that one looks straight at it (cosine above
    // 0.9) it says SurvivorBotTakeThisItem and throws 2 s later (SurvivorGiveItem), toward the
    // throw_item_target that lies their way. Until then it says SurvivorBotAttractPlayerForThrow
    // every 3 to 5 s (the first after 0.1); after survivor_give_attract_timeout (12 s) "No-one
    // came to get the item, throwing it anyway" toward the target it faces.
    auto l4d1_give_update = [&](float dt, const float heye_unused[3], const float hfwd[3]) {
        (void)heye_unused;
        auto end_give = [&]() {
            if (s_give.giver >= 0) l4d1.set_look(s_give.giver, nullptr);
            s_give.giver = -1;
            s_give.kind = nullptr;
            s_give.recipient = -100;
            s_give.throw_in = -1;
        };
        if (s_l4d1_give && s_give.giver < 0) {
            // [Est] the first L4D1 survivor up takes it (the game: one not busy).
            for (int i = 0; i < l4d1.count(); ++i)
                if (l4d1.shown(i) && l4d1.body(i).life == player::Life::Alive) {
                    s_give.giver = i;
                    break;
                }
            if (s_give.giver >= 0) {
                s_l4d1_give = false;
                s_give.kind = l4d1_pick_item();
                s_give.attract_left = 12.f;  // [Bin] survivor_give_attract_timeout
                s_give.talk_in = 0.1f;
                s_give.throw_in = -1;
                s_give.recipient = -100;
                LOGI("l4d1: %s will give %s", l4d1.name(s_give.giver), s_give.kind ? s_give.kind->cls.c_str() : "nothing");
            }
        }
        const int g = s_give.giver;
        if (g < 0) return;
        if (!s_give.kind || !l4d1.shown(g) || l4d1.body(g).life != player::Life::Alive) {
            end_give();
            return;
        }
        float geye[3];
        l4d1.eye(g, geye);
        auto start_give = [&](int recipient) {
            s_give.recipient = recipient;
            s_give.throw_in = 2.f;
            if (recipient != -100) survivor_say(kL4D1Speaker - g, "SurvivorBotTakeThisItem", {{"GiveTarget", talk_name(recipient)}});
            else survivor_say(kL4D1Speaker - g, "SurvivorBotTakeThisItem", {});
        };
        if (s_give.throw_in >= 0) {
            const player::Player* rp = s_give.recipient != -100 ? speaker_body(s_give.recipient) : nullptr;
            if (rp) {
                const float at[3] = {rp->mv.pos[0], rp->mv.pos[1], rp->mv.pos[2] + move::hull_height(rp->mv, rp->mp) * 0.5f};
                l4d1.set_look(g, at);
            }
            s_give.throw_in -= dt;
            if (s_give.throw_in > 0) return;
            float dir[3];
            if (rp) {
                const float* f = l4d1.body(g).mv.pos;
                dir[0] = rp->mv.pos[0] - f[0];
                dir[1] = rp->mv.pos[1] - f[1];
                dir[2] = 0;
                const float l = sqrtf(dir[0] * dir[0] + dir[1] * dir[1]);
                if (l > 0) {
                    dir[0] /= l;
                    dir[1] /= l;
                }
            } else {
                l4d1.forward(g, dir);
            }
            float to[3], vel[3] = {0, 0, 0};
            const bool aimed = pick_throw_target(geye, dir, to);
            if (aimed && !toss(geye, to, vel)) vel[0] = vel[1] = vel[2] = 0;
            items::Held h;
            h.kind = s_give.kind;
            if (pickups_ok) pickups.throw_item(h, geye, vel, false, kDataDir, render::TexFilter::Bilinear);
            LOGI("l4d1: %s throws %s%s", l4d1.name(g), s_give.kind->cls.c_str(), aimed ? " to a throw_item_target" : " down (no target in sight)");
            end_give();
            return;
        }
        s_give.attract_left -= dt;
        s_give.talk_in -= dt;
        if (s_give.attract_left <= 0) {
            LOGI("l4d1: %s: no-one came to get the item, throwing it anyway", l4d1.name(g));
            start_give(-100);
            return;
        }
        int best = -100;
        float best_d2 = 3.4e38f, best_dot = -1.f, best_at[3] = {0, 0, 0};
        auto consider = [&](int id, const player::Player& p, const float fwd[3]) {
            if (p.life != player::Life::Alive) return;
            const float c[3] = {p.mv.pos[0], p.mv.pos[1], p.mv.pos[2] + move::hull_height(p.mv, p.mp) * 0.5f};  // [Bin] WorldSpaceCenter
            const float d[3] = {c[0] - geye[0], c[1] - geye[1], c[2] - geye[2]};
            const float d2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
            if (d2 > 640000.f) return;                        // [Bin] 800
            if (d2 > 202500.f && best_dot > -1.f) return;     // [Bin] 450
            if (best_d2 <= d2) return;
            const float zero[3] = {0, 0, 0};
            coll::Trace t;
            collision.trace(c, geye, zero, zero, 0x2006041u, &t);
            if (t.fraction < 1.f || t.start_solid) return;
            if (d2 < 202500.f) {
                const float l = sqrtf(d2);
                const float dot = l > 0 ? -(d[0] * fwd[0] + d[1] * fwd[1] + d[2] * fwd[2]) / l : 1.f;
                if (best_dot > dot) return;
                best_dot = dot;
            }
            best_d2 = d2;
            best = id;
            memcpy(best_at, c, sizeof best_at);
        };
        consider(ent::kPlayerEntity, pl, hfwd);
        for (int b = 0; b < bots.count(); ++b) {
            float f[3];
            bots.forward(b, f);
            consider(kBotSpeaker - b, bots.body(b), f);
        }
        if (best == -100) return;
        l4d1.set_look(g, best_at);
        if (best_dot > 0.9f) {
            LOGI("l4d1: %s: %s is close enough and looking", l4d1.name(g), talk_name(best).c_str());
            start_give(best);
            return;
        }
        if (s_give.talk_in <= 0) {
            survivor_say(kL4D1Speaker - g, "SurvivorBotAttractPlayerForThrow", {{"GiveTarget", talk_name(best)}});
            s_give.talk_in = 3.f + 2.f * static_cast<float>(give_random() % 10000u) / 10000.f;  // [Bin] RandomFloat(3, 5)
        }
    };
    auto talk_place = [&](int id, float at[3]) -> bool {  // a speaker's mouth, about
        if (!talkers.position(id, at)) return false;
        if (demo::TalkFeed::survivor(id) && id > kL4D1Speaker) bots.waits(id == ent::kPlayerEntity ? -1 : kBotSpeaker - id, at);  // v1.0.6
        if (id < 0) at[2] += 64.f;
        return true;
    };
    auto face_stop = [&](int id) {
        for (FaceAsk& a : face_asks) a.quiet.push_back(id);
        if (id == ent::kPlayerEntity) bots.stop_scene(-1);
        else if (id <= kL4D1Speaker) l4d1.stop_scene(kL4D1Speaker - id);
        else if (id <= kBotSpeaker) bots.stop_scene(kBotSpeaker - id);
    };
    auto face_play = [&](int id, const face::Scene& s, int actor, float at) {
        if (id == ent::kPlayerEntity) bots.act_scene(-1, s, actor, at);
        else if (id <= kL4D1Speaker) l4d1.act_scene(kL4D1Speaker - id, s, actor, at);
        else if (id <= kBotSpeaker) bots.act_scene(kBotSpeaker - id, s, actor, at);
    };
    auto talk_hush = [&](int id) {  // its line stops, what is still to come of it too
        face_stop(id);
        for (size_t k = talk_sounds.size(); k-- > 0;) {
            TalkSound& t = talk_sounds[k];
            if (t.speaker != id) continue;
            if (t.voice) sounds.stop(t.voice, 0.05f);
            talk_sounds.erase(talk_sounds.begin() + static_cast<long>(k));
        }
    };
    auto talk_play = [&](TalkSound& t) {
        float at[3];
        if (!talk_place(t.actor, at)) return;
        for (int s = 0; s <= bots.count() && s <= SurvivorBots::kMax; ++s)
            if (t.actor == (s ? demo::TalkFeed::kBot - (s - 1) : ent::kPlayerEntity)) s_loud[s].make();
        if (t.actor == ent::kPlayerEntity) t.voice = play_at(t.sound.c_str(), kSndPlayer, nullptr);
        else t.voice = play_at(t.sound.c_str(), t.actor >= 0 ? t.actor : -1, at);
    };
    talkers.on_length = [&](const talker::Line& l, float* scene, float* speech) {
        const talker::Scenes::Scene* sc = scenes.find(l.what);
        if (!sc) return false;
        *scene = sc->seconds;
        *speech = sc->speech;
        return true;
    };
    talkers.on_start = [&](int id, const talker::Line& l) {
        TalkSound t;
        t.speaker = t.actor = id;
        t.wait = l.predelay;
        t.sound = l.what;
        if (!l.scene) {
            talk_sounds.push_back(t);
            return;
        }
        const talker::Scenes::Scene* sc = scenes.find(l.what);
        for (size_t k = 0; sc && k < sc->sounds.size(); ++k) {
            const talker::Scenes::Sound& x = sc->sounds[k];
            if (k > 0 && !x.timed) break;  // a table from before 0.63.0 does not say when the others come
            t.sound = x.name;
            t.wait = l.predelay + x.at;
            // [SDK] a scene's actors are found by name; its "!self" style ones are the speaker.
            const int who = x.actor.empty() ? talker::kNobody : talkers.find(x.actor);
            t.actor = who == talker::kNobody || sc->sounds.size() == 1 ? id : who;
            talk_sounds.push_back(t);
        }
        // The faces: each actor of the scene does its own part (take_faces).
        if (!sc) return;
        FaceAsk a;
        a.speaker = id;
        a.cast = true;
        a.at = -l.predelay;
        ask_face(l.what, std::string(), std::move(a));
    };
    auto take_faces = [&]() {
        std::vector<FaceRead> got;
        {
            std::lock_guard<plat::Mutex> l(face_mu);
            got.swap(face_got);
        }
        for (const FaceRead& r : got) {
            size_t k = 0;
            while (k < face_asks.size() && face_asks[k].id != r.id) ++k;
            if (k == face_asks.size()) continue;
            const FaceAsk a = std::move(face_asks[k]);
            face_asks.erase(face_asks.begin() + static_cast<long>(k));
            if (!r.ok) continue;
            auto hushed = [&](int who) { return std::find(a.quiet.begin(), a.quiet.end(), who) != a.quiet.end(); };
            if (!a.cast) {
                for (const face::Event& e : r.scene.events)
                    if (e.kind == vfacefmt::EV_SPEAK && strcasecmp(e.name.c_str(), a.sound.c_str()) == 0) {
                        if (!hushed(a.speaker)) face_play(a.speaker, r.scene, e.actor, e.start + a.at);
                        break;
                    }
                continue;
            }
            for (size_t p = 0; p < r.scene.actors.size(); ++p) {
                const int who = r.scene.actors.size() == 1 ? a.speaker : talkers.find(r.scene.actors[p]);
                if (demo::TalkFeed::survivor(who) && who != talker::kNobody && !hushed(who)) face_play(who, r.scene, static_cast<int>(p), a.at);
            }
        }
    };
#ifdef L4D2VITA_TEST_DISPLAY
    talkers.speech.log = [](const char* l) { LOGI("%s", l); };
#endif
    talkers.on_stop = [&](int id) { talk_hush(id); };
    talkers.on_fire = [&](const talker::Line& l) { ents.post(l.fire_target.c_str(), l.fire_input.c_str(), l.fire_param.c_str(), l.fire_delay); };
    talkers.on_ask = [&](const std::string& concept, const talker::Facts& facts) { s_net.client_ask(concept, facts); };
    hints.heard = [](const instr::Event& ev) { talkers.heard(ev); };
    // v0.66.0 the maps' own scenes (ent::SceneCommand): their faces from the start on, each sound when the
    // entity says it. Whoever has a part in one says nothing else meanwhile.
    auto run_scene_commands = [&]() {
        for (const ent::SceneCommand& c : ents.scene_commands()) {
            size_t k = 0;
            while (k < scene_casts.size() && scene_casts[k].scene != c.scene) ++k;
            if (c.kind == ent::SceneCommand::Start) {
                if (k == scene_casts.size()) scene_casts.push_back({c.scene, {}});
                SceneCast& sc = scene_casts[k];
                sc.actors.clear();
                face::Scene fsc;
                mapscene::Info info;
                if (!face_scene(c.name, std::string(), &fsc) || !scenes.map_scene(c.name, &info)) continue;
                for (size_t a = 0; a < fsc.actors.size(); ++a) {
                    const int who = ents.scene_actor(c.scene, fsc.actors[a]);
                    if (who == -1 || !demo::TalkFeed::survivor(who) || !talkers.alive(who)) continue;
                    talkers.speech.hush(who);
                    talk_hush(who);
                    face_play(who, fsc, static_cast<int>(a), 0.f);
                    talkers.speech.busy(who, info.seconds);
                    sc.actors.push_back(who);
                }
            } else if (c.kind == ent::SceneCommand::Say) {
                if (demo::TalkFeed::survivor(c.actor) && !talkers.alive(c.actor)) continue;  // the dead say nothing
                TalkSound t;
                t.speaker = t.actor = c.actor;
                t.sound = c.name;
                t.scene = c.scene;
                talk_sounds.push_back(t);
            } else if (c.kind == ent::SceneCommand::Stop) {
                for (size_t i = talk_sounds.size(); i-- > 0;) {
                    if (talk_sounds[i].scene != c.scene) continue;
                    if (talk_sounds[i].voice) sounds.stop(talk_sounds[i].voice, 0.05f);
                    talk_sounds.erase(talk_sounds.begin() + static_cast<long>(i));
                }
                if (k == scene_casts.size()) continue;
                for (const int who : scene_casts[k].actors) {
                    talkers.speech.hush(who);
                    face_stop(who);
                }
                scene_casts.erase(scene_casts.begin() + static_cast<long>(k));
            }
        }
        ents.scene_commands().clear();
    };
    auto run_talk = [&](float dt) {
        run_survivor_commands();  // v0.57.1
        talk.advance(dt);
        frame_lap("map words");  // v1.1.0
        demo::TalkFeed::Frame tf;
        tf.self = &pl;
        tf.inv = &inv;
        tf.bots = &bots;
        tf.others = &l4d1;
        tf.crowd = chars.active() ? &chars : nullptr;
        tf.ents = &ents;
        tf.world = &collision;
        tf.nav = map.nav.ok() ? &map.nav : nullptr;
        tf.self_name = survivor_name;
        tf.map = talk_map;
        tf.mode = game_mode;
        tf.chapter = s_chapter;
        memcpy(tf.eye, hint_frame.eye, sizeof tf.eye);
        memcpy(tf.fwd, hint_frame.fwd, sizeof tf.fwd);
        for (int k = 0; k < 4; ++k) tf.intensity[k] = dir.intensity_of(k);
        tf.talk = hint_frame.walking && !intro.held && !intro.active() && !escape_held && transition_map.empty();
        tf.remote = s_net.client();
        {  // v1.0.6
            tf.looked_at = smart.at;
            tf.looked_item = smart.item;
            tf.looked_dist = smart.dist;
            tf.speak = smart.pressed;
            tf.back = smart.back;
            tf.moves = smart.moves;
            smart.pressed = false;
            const vmapfmt::Fog& tg = world.fog();
            tf.fog = tg.enabled != 0 && tg.end > tg.start && tg.max_density > 0.f;
            tf.fog_start = tg.start;
            tf.fog_end = tg.end;
            tf.fog_density = tg.max_density;
            tf.rescue_here = rescue_here;
        }
        frame_lap("talk facts");
        talkers.update(dt, tf);
        frame_lap("talk rules");
        run_scene_commands();  // v0.66.0
        for (const ent::DirectorCommand& c : concepts_asked) {
            const size_t sp = c.param.find_first_of(" ,");
            talker::Facts extra;
            if (sp != std::string::npos) parse_facts(c.param.substr(sp + 1), c.activator, &extra);
            const bool somebody = c.activator == ent::kPlayerEntity || ent::is_mate(c.activator);
            if (!s_net.client() && !c.param.empty()) talkers.speech.any(c.param.substr(0, sp), extra, somebody ? c.activator : talker::kNobody, 0.f);
        }
        concepts_asked.clear();
        take_faces();
        frame_lap("scenes");
        bots.update_faces(dt);
        l4d1.update_faces(dt);
        for (FaceAsk& a : face_asks) a.at += dt;
        frame_lap("faces");
        std::vector<ent::TalkCommand>& cmds = ents.talk_commands();
        for (const ent::TalkCommand& c : cmds) {
            const size_t sp = c.param.find_first_of(" ,");
            const std::string concept = c.param.substr(0, sp);
            talker::Facts extra;
            if (sp != std::string::npos) parse_facts(c.param.substr(sp + 1), c.activator, &extra);
            if (!talk_name(c.speaker).empty() && !concept.empty() && !(s_net.client() && demo::TalkFeed::survivor(c.speaker)))
                talkers.speech.speak(c.speaker, concept, extra);
        }
        cmds.clear();
        if (complaint.who >= 0 && (complaint.wait -= dt) <= 0) {  // v0.66.0
            if (complaint.who < bots.count())
                survivor_say(kBotSpeaker - complaint.who, "PlayerFriendlyFire", {{"DamageType", complaint.type}, {"Subject", survivor_name}});
            complaint.who = -1;
        }
        for (size_t k = 0; k < talk_sounds.size();) {
            TalkSound& t = talk_sounds[k];
            if (!t.voice) {
                if ((t.wait -= dt) > 0) {
                    ++k;
                    continue;
                }
                talk_play(t);
                // v0.62.0 together: the survivors' lines go to everyone.
                if (s_net.host() && t.scene < 0 && demo::TalkFeed::survivor(t.actor)) s_net.speak(talkers.name(t.actor).c_str(), t.sound.c_str());
            }
            float at[3];
            if (!t.voice || !sounds.playing(t.voice)) {
                talk_sounds.erase(talk_sounds.begin() + static_cast<long>(k));
                continue;
            }
            if (t.actor < 0 && t.actor != ent::kPlayerEntity && talk_place(t.actor, at)) sounds.move(t.voice, at);
            ++k;
        }
    };
    // v0.66.0 what every survivor's music hears of: told here, and by the host to the players who joined.
    static bool s_finale = false;  // v1.0.6 [Bin] m_isFinale, as a joined player's Vita knows it
    auto music_heard = [&](const net::MusicMsg& m) {
        if (m.cue == net::Cue::State) s_finale = m.finale;
        if (!snd_ok) return;
        game_music.cue(m, static_cast<double>(plat::now_us()) / 1e6);
        if (m.cue == net::Cue::MegaMob) play_at("MegaMobIncoming", -1, nullptr);  // [Bin] 0x1025cef0
    };
    // v1.0.0 [Bin] 0x102690e5: a lost round goes black over 7 s; it is everybody's.
    auto round_lost_fade = [&] { fade::start(screen_fade, kBlack, 1.f, kLostTime, 0.f, fade::kStayOut); };
    auto music_cue = [&](net::Cue what, uint32_t piece = 0) {
        net::MusicMsg m;
        m.cue = what;
        m.piece = piece;
        music_heard(m);
        s_net.music(m);
    };
    // [Bin] 0x103084b0: once in a finale, when the escape begins or the rescue is there.
    auto final_battle = [&]() {
        if (final_battle_told || s_net.client()) return;
        final_battle_told = true;
        music_cue(net::Cue::FinalBattle);
        // v1.0.6 [Bin] 0x103084b0: and every survivor who lives has seen it.
        for (int s = 0; s <= bots.count(); ++s)
            if ((s == 0 ? pl : bots.body(s - 1)).life != player::Life::Dead) survivor_say(s == 0 ? ent::kPlayerEntity : kBotSpeaker - (s - 1), "FinalVehicleSpotted", {});
    };
    // v1.1.0 Versus: whoever lives is in the end saferoom, or was rescued.
    auto versus_made_it = [&]() {
        bool safe[4] = {}, alive[4] = {};
        for (int s = 0; s < 4 && s <= bots.count(); ++s) {
            const player::Player& p = s == 0 ? pl : bots.body(s - 1);
            alive[s] = safe[s] = p.life != player::Life::Dead && !(s == 0 && pl_absent);
        }
        rounds.won(safe, alive);
        for (int s = 0; s <= bots.count(); ++s) (s == 0 ? pl : bots.body(s - 1)).falls_free = 60.f;
        LOGI("versus: the survivors made it, %u and %u points", static_cast<unsigned>(rounds.told().chapter[0]), static_cast<unsigned>(rounds.told().chapter[1]));
    };
    // The host, every frame: mobs, wide views, and what the director is at (again every 5 s, for whoever has
    // just joined).
    static double s_music_told = 0;
    auto tell_music = [&]() {
        if (const int s = dir.take_mob_signal()) music_cue(s == 2 ? net::Cue::MobBehind : net::Cue::Mob);
        if (const uint8_t v = spawning.take_vistas())
            for (int s = 0; s <= bots.count() && s < 8; ++s)
                if (v & (1u << s)) music_cue(net::Cue::Revealed, demo::GameMusic::hash(s == 0 ? survivor_name.c_str() : bots.name(s - 1)));
        static net::MusicMsg told;
        double& told_at = s_music_told;
        const double now = static_cast<double>(plat::now_us()) / 1e6;
        net::MusicMsg m;
        m.finale = dir.in_finale();
        m.resting = dir.phase() == director::Phase::Relax;
        m.spawn = s_music_sizes[0];
        m.stop = s_music_sizes[1];
        m.scan = s_music_sizes[2];
        if (m.finale == told.finale && m.resting == told.resting && m.spawn == told.spawn && m.stop == told.stop && m.scan == told.scan &&
            now < told_at + 5.0 && now >= told_at)
            return;
        told = m;
        told_at = now;
        music_heard(m);
        s_net.music(m);
    };
    // The director's outputs back to the map.
    auto fire_director_outputs = [&](const director::Orders& o) {
        const uint32_t out = o.out;
        if (out & director::kPanicEventStarted) {  // v0.66.0 [Bin] every panic event's
            hints.fire(instr::Event("create_panic_event").set("userid", demo::HintFeed::player(1)));  // v0.63.0
            script_event("create_panic_event", "userid", 1);
        }
        if (out & director::kPanicEventFinished) script_event("panic_event_finished");  // v0.66.0 (the output of that name never fires)
        if (out & director::kCustomPanicStageFinished) ents.fire_director("OnCustomPanicStageFinished");
        if (out & director::kUserDefinedScriptEvent1) ents.fire_director("OnUserDefinedScriptEvent1");
        if (out & director::kFinalePause) ents.fire_finale("FinalePause");
        if (out & director::kFinaleEscapeStarted) {
            ents.fire_finale("FinaleEscapeStarted");
            final_battle();
            hints.fire(instr::Event("finale_vehicle_incoming").set("campaign", "L4D2C" + std::to_string(atoi(round_map.c_str() + 1))));  // v0.63.0
        }
        if (out & director::kEscapeVehicleLeaving) {
            ents.fire_finale("EscapeVehicleLeaving");
            music_cue(net::Cue::Won);  // v0.66.0 [Bin] 0x10286850
        }
        if (out & director::kFinaleWon) {
            ents.fire_finale("FinaleWon");
            music_cue(net::Cue::Won);  // v0.66.0 [Bin] 0x10261dd0
            // v0.60.0 the outro's env_outtro_stats starts the stats crawl; [Ours] a finale
            // without one goes back to the menu 30 s after it is won.
            campaign_end_t = 30.f;
            if (rounds.kind() == net::RoundKind::Versus) campaign_end_t = -1, versus_made_it();  // v1.1.0 the other team has yet to play it
        }
        if (out) LOGI("director: outputs 0x%x (finale '%s' stage %d, panic %s, finale %s)", static_cast<unsigned>(out), dir.finale_script_name(),
                      dir.finale_stage_number(), director::panic_stage_name(dir.panic_stage()), director::finale_stage_name(dir.finale_stage()));
        if (o.mega_mob_warning) {  // v0.66.0 [Bin] 0x1025cef0: the sound at every player, and what the survivors say
            LOGI("director: mega mob warning");
            music_cue(net::Cue::MegaMob);
            for (int s = 0; s <= bots.count(); ++s)
                if ((s == 0 ? pl : bots.body(s - 1)).life != player::Life::Dead) survivor_say(s == 0 ? ent::kPlayerEntity : kBotSpeaker - (s - 1), "PlayerWarnMegaMob", {});
        }
        post_script_fires();
    };
    float transition_t = 0;
    ThreadClocks thread_clocks;  // v0.49 phase 10 diagnostics
    const SceUID main_thread = sceKernelGetThreadId();
    // GPU time, sampled (task 14d): every kGpuSampleEvery frames the GPU is drained before the
    // frame and waited for after it is submitted, so the wait is that frame's GPU work. A
    // sampled frame loses the CPU/GPU overlap and may miss one vsync. [Ours] diagnostic.
    // v1.0.1 in test builds only: players' logs of 1.0.0 show two frames of twice the length for
    // each sample, about two hitches a second.
    constexpr uint64_t kGpuSampleEvery = 30;
    float gpu_sum = 0, gpu_max = 0;
    int gpu_n = 0;
    GpuBreakdown gb;
    BeforeAfterCapture pcap;   // 0.55.6
    CircularPoolUse circ_use;  // v0.54

    // v0.61.0 playing together (app/net_game.h): a game the lobby started, on either side.
    bool start_over = false;  // v1.0.6 the same chapter again, not a new game
    auto net_start_game = [&](const net::Start& st) {
        char mname[64];
        snprintf(mname, sizeof mname, "%s", st.map);
        int idx = -1;
        for (int i = 0; i < maps.count; ++i)
            if (strcmp(maps.names[i], mname) == 0) idx = i;
        if (idx < 0) return false;  // not on this Vita
        map_idx = idx;
        ui.set_difficulty(st.difficulty);
        LOGI("net game: %s %s (difficulty %d, character %d)", st.mode, mname, st.difficulty, s_net_character);
        if (!start_over) handed = Handed();  // v1.0.6
        chars.reset_tallies();
        campaign_stats.reset();
        talkers.campaign_roll(static_cast<uint32_t>(plat::now_us()));  // v0.63.0
        pl.damage_taken = 0;
        for (int b = 0; b < bots.count(); ++b) bots.body(b).damage_taken = 0;
        apply_mode(st.mode);
        if (!start_over) {  // v1.1.0
            new_rounds(mname);
            for (int k = 0; k < net::kMaxPlayers && s_net.host(); ++k) rounds.set_team(k, s_mp.team_of(k));
        }
        rounds.set_self(s_net.client() ? s_mp.slot_of(s_net_character) : 0);
        ents.set_follower(s_net.client());
        ents.set_record(s_net.host());
        chars.set_puppet(s_net.client());
        pickups.set_follower(s_net.client());
        pickups.set_record(s_net.host());
        s_net_new_game = true;
        enter_map(mname);
        if (!map.ok) return false;
        if (s_net.client()) s_net.client_ready(mname);
        return true;
    };
    demo::NetGame::Hooks net_hooks;
    net_hooks.round = [&](const net::RoundMsg& m) { rounds.heard(m), s_round_heard = true; };  // v1.1.0
    net_hooks.round_ask = [&](int slot, const net::RoundAskMsg& m) { rounds.asked(slot, m); };
    net_hooks.pz_moves = [&](int slot, const net::CmdMsg& m, double) { s_pz.moves(slot, m); };
    net_hooks.pz_act = [&](int slot, const net::PzActMsg& m) { s_pz.acts(slot, m); };
    net_hooks.pz_self = [&](const net::PzSelfMsg& m) { s_pz.heard(m); };
    net_hooks.ghosts = [&](const net::GhostsMsg& m) { s_pz.heard(m); };
    net_hooks.board = [&](const net::BoardMsg& m) { s_score.heard(m); };
    // v1.0.6 a thing leaves the player's hands, or their body (the host's list is everyone's).
    auto let_go = [&](const items::Held& d, const float from[3], const float vel[3]) {
        if (s_net.client()) s_net.client_throw(d, from, vel);
        else pickups.throw_item(d, from, vel, false, kDataDir, render::TexFilter::Bilinear);
    };
    // v1.0.1 They go down or (v1.0.6) die: what was being done with the thing in hand ends. True: it is swallowed or thrown
    // already, only the movement was left.
    auto hands_stop = [&] {
        const bool spent = item_use_left >= 0 || throw_left >= 0;
        item_use_left = throw_left = -1;
        pin_pulled = false;
        if (chainsaw_voice && snd_ok) sounds.stop(chainsaw_voice, 0.2f);
        chainsaw_voice = 0;
        if (item_target >= 0) {
            if (inv.current().kind && inv.current().kind->cls == "weapon_gascan") {
                play_at("Player.UsingGasCanStop", kSndPlayer, nullptr);
                survivor_say(ent::kPlayerEntity, "PlayerPourCancelled", {});
            }
            ents.fire_output(item_target, "OnUseCancelled");
            item_target = -1;
        }
        item_hold = 0;
        return spent;
    };
    // v1.0.6 What a survivor who dies had falls behind them (items::Inventory::die, carry::dead_toss). `floored`: they
    // were down.
    auto things_fall = [&](const player::Player& p, bool floored, const std::vector<items::Held>& fall) {
        if (!pickups_ok) return;
        const float eye[3] = {p.mv.pos[0], p.mv.pos[1], p.mv.pos[2] + (floored ? p.tune.incap_eye_height : move::eye_height(p.mv, p.mp))};
        const float middle[3] = {p.mv.pos[0], p.mv.pos[1], p.mv.pos[2] + 0.5f * move::hull_height(p.mv, p.mp)};
        float from[3], to[3];
        carry::dead_toss(eye, middle, p.yaw, from, to);
        const auto line = [](void* c, const float a[3], const float b[3], float out[3]) {
            const float zero[3] = {0, 0, 0};
            coll::Trace t;
            static_cast<const coll::World*>(c)->trace(a, b, zero, zero, vmapfmt::MASK_SOLID, &t);
            memcpy(out, t.end, 12);
            return t.fraction;
        };
        for (const items::Held& h : fall) {
            float vel[3] = {0, 0, 0};
            if (!weapon::check_toss(from, to, 0.2f, 800.f, line, &collision, vel)) vel[0] = vel[1] = vel[2] = 0;
            let_go(h, from, vel);
            LOGI("dead: %s falls at (%.0f %.0f %.0f)", h.kind->cls.c_str(), from[0], from[1], from[2]);
        }
    };
    // v1.0.6 The rescue closets (game/rescue.h): what the rule decided here, or what the host tells of it. `who`, `by`: -1
    // the player, 0.. a bot.
    struct ClosetNews {
        net::ClosetWhat what = net::ClosetWhat::Waits;
        int who = -1, by = demo::RescueClosets::kNobody;
        float pos[3] = {0, 0, 0}, yaw = 0;
        int entity = -1, door = -1;
    };
    auto closet_news = [&](const ClosetNews& n) {
        const auto name = [&](int w) { return w < 0 ? survivor_name.c_str() : bots.name(w); };
        const auto speaker = [&](int w) { return w < 0 ? static_cast<int>(ent::kPlayerEntity) : kBotSpeaker - w; };
        const bool freed = n.by != demo::RescueClosets::kNobody;
        switch (n.what) {
            case net::ClosetWhat::Waits:
                LOGI("closets: %s waits at (%.0f %.0f %.0f)", name(n.who), n.pos[0], n.pos[1], n.pos[2]);
                bots.wait_at(n.who, n.pos, n.yaw);
                break;
            case net::ClosetWhat::Calls:
                bots.wait_at(n.who, n.pos, n.yaw);
                if (!s_net.client()) talkers.speech.last_words(speaker(n.who), "CallForRescue", {});
                if (!s_net.client() && kUseGameScripts && scripts.ready()) {
                    char b[80];
                    snprintf(b, sizeof b, "{ userid = %d, subject = %d }", n.who + 2, n.entity);
                    scripts.fire_event("survivor_call_for_help", b);
                }
                hints.fire(instr::Event("survivor_call_for_help").set("userid", demo::HintFeed::who(n.who)).set("subject", n.entity));
                break;
            case net::ClosetWhat::Abandoned:
                LOGI("closets: %s waits there no more", name(n.who));
                bots.wait_over(n.who);
                script_event("survivor_rescue_abandoned");
                break;
            default: {  // [Bin] 0x102cd900
                LOGI("closets: %s is free at (%.0f %.0f %.0f), by %s", name(n.who), n.pos[0], n.pos[1], n.pos[2], freed ? name(n.by) : "nobody");
                bots.wait_over(n.who);
                talk_hush(speaker(n.who));
                const char* gm = game_mode.c_str();
                const bool bare = s_chapter == 0 || (mode_table.size() && (mode_table.is_versus(gm) || mode_table.is_scavenge(gm)));
                if (n.who < 0) {
                    player::spawn(pl, n.pos, n.yaw, collision);
                    inv.rescued(catalog, bare);
                    equip();
                    if (s_net.client()) s_net.self_back();
                } else if (!s_net.client()) {
                    bots.rescued(n.who, n.pos, n.yaw, bare, collision);
                }
                if (n.who < 0 || !s_net.client()) {
                    player::Player& p = n.who < 0 ? pl : bots.body(n.who);
                    body_numbers.to(p);
                    p.health = rescue::kHealth;
                    p.temp_health = 0;
                    brought_back(p);
                    if (!s_net.client() && kUseGameScripts && scripts.ready()) scripts.fire_event("player_spawn", ("{ userid = " + std::to_string(n.who + 2) + " }").c_str());
                }
                if (freed) {
                    if (!s_net.client()) survivor_say(speaker(n.who), "PlayerThanks", {{"Subject", name(n.by)}});
                    game_feed.notice("#L4D_OnAwardRescuer", demo::survivor_shown_name(name(n.by)), demo::survivor_shown_name(name(n.who)));
                }
                if (!s_net.client() && n.who >= 0 && bots.control(n.who) == SurvivorBots::Control::Brain)  // [Bin] 0x10397468
                    talkers.speech.after(speaker(n.who), "SurvivorBotRescued", {}, 1.f + static_cast<float>(give_random() % 1000u) / 1000.f);
                script_event("survivor_rescued", "victim", n.who + 2, "rescuer", freed ? n.by + 2 : 0, "dooridx", n.door);
                break;
            }
        }
    };
    net_hooks.closet = [&](const net::ClosetMsg& m) {
        const auto whose = [&](const char* name) {
            if (!strcasecmp(name, survivor_name.c_str())) return -1;
            for (int b = 0; b < bots.count(); ++b)
                if (!strcasecmp(bots.name(b), name)) return b;
            return static_cast<int>(demo::RescueClosets::kNobody);
        };
        ClosetNews n;
        n.what = m.what;
        n.who = whose(m.who);
        if (n.who == demo::RescueClosets::kNobody) return;
        if (m.by[0]) n.by = whose(m.by);
        memcpy(n.pos, m.pos, sizeof n.pos);
        n.yaw = m.yaw;
        n.entity = m.entity;
        closet_news(n);
    };
    // v0.53.4: the player has joined once the map's first script work ran (mapspawn's RunScriptFile of the map fixes):
    // player_connect_full.
    auto first_scripts_ran = [&] {
        if (!s_connect_pending || !kUseGameScripts || !scripts.ready()) return;
        s_connect_pending = false;
        s_blockers = ents.blockers();
        scripts.fire_event("player_connect_full", "{ userid = 1 }");
        if (ents.blockers() > s_blockers) LOGI("script: %d clips from the map fixes", ents.blockers() - s_blockers);
    };
    // v1.0.6 This Vita came into a game that is on: the map's things go through what the host's have been through, in steps
    // of a tenth of a second at most. Nothing of it is seen or heard, but what goes on until it is stopped (an effect, a
    // sound, a fade) is there at the end. Neither the infected nor the survivors are in it: their places come afterwards.
    static size_t effects = 0, noises = 0;  // as many as it left
    net_hooks.run_ahead = [&](double to) {
        if (!map.ok || !ents.stats().entities) return;
        const uint64_t t0 = plat::now_us();
        uint64_t looked = t0;
        const double from = ents.now();
        s_ahead = true;
        for (;;) {
            const double left = to - static_cast<double>(ents.now());
            if (left < 0.0005) break;
            const float h = left > 0.1 ? 0.1f : static_cast<float>(left), was = ents.now();
            ent::Effects none;
            ents.update(h, ent::PlayerView(), &none);
            run_director_commands();
            run_view_commands();
            fade::update(screen_fade, h);
            run_survivor_commands();
            scripts.set_time(ents.now());
            scripts.set_frame_time(h);
            scripts.run_entity_commands();
            first_scripts_ran();
            prop_anims.update(h, ents);
            prop_anims.events().clear();
            if (plat::now_us() - looked > 100000) {
                looked = plat::now_us();
                show_poster(round_map.c_str(), 1.f);
            }
            if (ents.now() <= was) break;  // (a day into a map)
        }
        s_ahead = false;
        ents.take_runtime_spawned();  // the host's list of the things that lie about has them
        ents.world_commands().clear();
        ents.talk_commands().clear();
        ents.scene_commands().clear();
        ents.actor_commands().clear();
        ents.shake_commands().clear();
        ents.blown().clear();
        ents.events().clear();
        ents.rescue_opened().clear();
        ents.follower_damage().clear();
        ents.follower_outputs().clear();
        ents.take_level_change();
        ents.take_gnome_wanted();
        ents.take_follower_use();
        concepts_asked.clear();
        // From the last to the first: the last word on each thing counts.
        std::vector<ent::ParticleCommand>& pc = ents.particle_commands();
        std::vector<uint8_t> done;
        if (pc.size() != effects) {
            done.assign(ents.count(), 0);
            for (size_t k = pc.size(); k-- > 0;) {
                const size_t e = static_cast<size_t>(pc[k].entity);
                const bool last = e < done.size() && !done[e];
                if (e < done.size()) done[e] = 1;
                if (!last || pc[k].kind != ent::ParticleCommand::Start || !fx.endless(pc[k].effect.c_str())) pc.erase(pc.begin() + static_cast<long>(k));
            }
            effects = pc.size();
        }
        std::vector<ent::SoundCommand>& sc = ents.sound_commands();
        if (sc.size() != noises) {
            done.assign(ents.count(), 0);
            std::map<size_t, float> volume;
            for (size_t k = sc.size(); k-- > 0;) {
                const size_t e = static_cast<size_t>(sc[k].entity);
                bool stays = false;
                if (e < done.size() && !done[e] && !sc[k].over && !sc[k].music) {
                    if (sc[k].kind == ent::SoundCommand::Volume) {
                        volume.insert({e, sc[k].volume});
                    } else {
                        done[e] = 1;
                        stays = sc[k].kind == ent::SoundCommand::Play && sounds.loops(sc[k].name.c_str());
                        if (const auto v = volume.find(e); stays && v != volume.end()) sc[k].volume = v->second;
                    }
                }
                if (!stays) sc.erase(sc.begin() + static_cast<long>(k));
            }
            noises = sc.size();
        }
        if (to - from > 5.0)
            LOGI("net game: %.0f s of the map gone through in %.0f ms (%d effects, %d sounds go on)", to - from, (plat::now_us() - t0) / 1000.0, static_cast<int>(pc.size()),
                 static_cast<int>(sc.size()));
    };
    net_hooks.arrived = [&] {
        hints.set_frame(demo::HintFeed::Frame());
        hints.start(ents);
        const bool held = intro.held;  // it is still on
        intro = Intro();
        intro.held = held;
        view_shake.clear();
        shake_asks.clear();
    };
    net_hooks.carries = [&](const items::Inventory::Whole& has) {
        inv.set_whole(has);
        equip();
        LOGI("net game: the host says what this survivor carries: %s in hand", inv.current().kind ? inv.current().kind->cls.c_str() : "nothing");
    };
    // The host: somebody plays bot `slot`'s survivor from now on; or nobody does any more.
    net_hooks.seated = [&](int slot) {
        s_music_told = 0;  // what the director is at
        for (int k = -1; k < bots.count(); ++k) {
            net::ClosetMsg cm;
            if (!bots.waits(k, cm.pos, &cm.yaw)) continue;
            cm.what = net::ClosetWhat::Waits;
            snprintf(cm.who, sizeof cm.who, "%s", k < 0 ? survivor_name.c_str() : bots.name(k));
            s_net.closet(cm, slot);
        }
        const char* const* who = survivor_set == 1 ? kWhoL4D1 : kWhoL4D2;
        const int c = rounds.infected(slot) ? -1 : s_net.character_of(slot);  // v1.1.0
        for (int b = 0; b < bots.count() && c >= 0 && c < 4; ++b)
            if (!strcasecmp(bots.name(b), who[c])) script_event("bot_player_replace", "player", b + 2, "bot", b + 2);
    };
    net_hooks.left = [&](int b) {
        items::Held h;
        if (pickups_ok && bots.put_down(b, &h)) {  // a bot carries nothing in its arms
            const float* at = bots.body(b).mv.pos;
            const float at2[3] = {at[0], at[1], at[2] + 40.f}, still[3] = {0, 0, 0};
            pickups.throw_item(h, at2, still, false, kDataDir, render::TexFilter::Bilinear);
        }
        script_event("player_bot_replace", "player", b + 2, "bot", b + 2);
    };
    net_hooks.load_map = [&](const net::MapMsg& m) {
        const char* const name = m.map;
        s_round_seed = m.seed;
        s_net_brought = m.brought;
        {  // v1.1.0
            const int slot = s_mp.slot_of(s_net_character);
            pl_absent = slot >= 0 && (m.infected >> slot & 1u);
            s_pz.set_self(slot >= 0 ? slot : 0);
            s_pz.heard(net::PzSelfMsg());
        }
        effects = noises = 0;
        if (!m.next_chapter || !map.ok) {
            net::Start st;
            snprintf(st.mode, sizeof st.mode, "%s", s_net_mode.empty() ? game_mode.c_str() : s_net_mode.c_str());
            snprintf(st.map, sizeof st.map, "%s", name);
            st.difficulty = static_cast<uint8_t>(ui.difficulty());
            start_over = map.ok && round_map == name;  // v1.0.6
            if (map.ok) leave_map();
            const bool started = net_start_game(st);
            start_over = false;
            return started;
        }
        int idx = -1;
        for (int i = 0; i < maps.count; ++i)
            if (strcasecmp(maps.names[i], name) == 0) idx = i;
        if (idx < 0) return false;
        // The team keeps its weapons and items into the next chapter (game/handover.h); the host has the health.
        Handed h = hand_on(maps.names[idx]);
        fold_stats();
        if (!transition_map.empty()) transition_load_begin();  // v0.62.8
        transition_map.clear();
        leave_map();
        map_idx = idx;
        if (rounds.kind() == net::RoundKind::Versus) h = Handed();  // v1.1.0
        handed = std::move(h);
        enter_map(maps.names[idx]);
        transition_load_end();
        if (!map.ok) return false;
        s_net.client_ready(maps.names[idx]);
        return true;
    };
    net_hooks.ended = [&](const char* why) {
        LOGI("net game: ended (%s)", why);
        if (map.ok) leave_map();
        pl_absent = false;  // v1.1.0
        s_pz.heard(net::PzSelfMsg());
        ents.set_follower(false);
        ents.set_record(false);
        chars.set_puppet(false);
        pickups.set_follower(false);
        pickups.set_record(false);
        s_mp.leave(static_cast<double>(plat::now_us()) / 1e6);
        ui.open(menu::Screen::Lobby);  // v1.0.0 with the reason; it used to end in the main menu without a word
        ui.lobby = menu::LobbyView();
        ui.lobby.state = menu::LobbyView::State::Failed;
        ui.lobby.failure = why;
    };
    static auto uid_of = [](const char* who) {  // v1.0.6 the scripts' number of a survivor (0: nobody)
        if (!strcasecmp(who, survivor_name.c_str())) return 1;
        for (int b = 0; b < bots.count(); ++b)
            if (!strcasecmp(bots.name(b), who)) return b + 2;
        return 0;
    };
    net_hooks.item_used = [&](player::Player& p, const char* who, net::ItemUse item) {
        // As the player's own (the numbers above): [Bin] pain_pills_health_value 50,
        // adrenaline_health_buffer 25, not at pain_pills_health_threshold 99 or more; a kit
        // heals 80% of the missing health and clears the incaps.
        if (p.life != player::Life::Alive) return;
        if (item == net::ItemUse::KitSelf) {
            if (p.health >= 100.f) return;
            player::use_kit(p);
            script_event("heal_success", "userid", uid_of(who), "subject", uid_of(who));  // v1.0.6 (counted there)
        } else {
            if (p.health + p.temp_health >= 99.f) return;
            const bool adren = item == net::ItemUse::Adrenaline;
            player::use_pills(p, adren);
            if (s_rules.on(mutation::kFades) && !adren) p.incap_count = 0;  // v1.0.6 [Bin] 0x103dd83d
            stat_add(who, adren ? cstats::AdrenalinesUsed : cstats::PillsUsed);
            script_event(adren ? "adrenaline_used" : "pills_used", "userid", uid_of(who), "subject", uid_of(who));
        }
        LOGI("net game: %s used %s", who, item == net::ItemUse::KitSelf ? "a kit" : item == net::ItemUse::Adrenaline ? "adrenaline" : "pills");
    };
    // v0.62.0 together: the host's side of what its players do, and a client's side of the
    // host's answers.
    auto net_body = [&](const char* name) -> player::Player* {
        if (!name) return nullptr;
        if (strcasecmp(name, survivor_name.c_str()) == 0) return &pl;
        for (int b = 0; b < bots.count(); ++b)
            if (strcasecmp(bots.name(b), name) == 0) return &bots.body(b);
        return nullptr;
    };
    auto net_bot_pos = [&](const char* name, float out[3]) {
        for (int b = 0; b < bots.count(); ++b)
            if (strcasecmp(bots.name(b), name) == 0) {
                const player::Player& bp = bots.body(b);
                out[0] = bp.mv.pos[0], out[1] = bp.mv.pos[1], out[2] = bp.mv.pos[2] + 64.f;
                return true;
            }
        return false;
    };
    net_hooks.item_done = [&](const char* who, const net::NetItem& it) {
        if (it.op == net::ItemOp::Throw && (it.flags & net::NetItem::kLive)) {
            const std::string c = it.cls;
            if (c == "weapon_grenade_launcher") return;
            stat_add(who, c == "weapon_molotov" ? cstats::MolotovsUsed : c == "weapon_pipe_bomb" ? cstats::PipebombsUsed : cstats::BilesUsed);
            float at[3];
            if (c == "weapon_molotov" && net_bot_pos(who, at)) play_at("Molotov.Throw", -1, at);
            talkers.say(talkers.find(who), "ThrewGrenade", {{"GrenadeType", c == "weapon_molotov" ? "Molotov" : c == "weapon_pipe_bomb" ? "PipeBomb" : "VomitJar"}});
        }
    };
    net_hooks.help = [&](const char* helper, net::HelpKind kind, const char* target) {
        player::Player* p = net_body(target);
        if (!p) return;
        // As the player's own (the numbers there): a kit 80% of the missing health, a revive
        // and a defibrillator through player::revive / defibrillate.
        if (kind == net::HelpKind::HealOther) {
            if (p->life != player::Life::Alive || p->health >= 100.f) return;
            player::use_kit(*p);
            script_event("heal_success", "userid", uid_of(helper), "subject", uid_of(target));  // v1.0.6 (counted there)
            talkers.say(talkers.find(target), "HealedByFriend", {{"Subject", helper}});
            game_feed.notice("#L4D_OnAwardMedic", demo::survivor_shown_name(helper), demo::survivor_shown_name(target));
        } else if (kind == net::HelpKind::Revive) {
            if (p->life != player::Life::Incapacitated) return;
            const bool hung = p->hang.on;
            int bot = -1;
            for (int b = 0; b < bots.count(); ++b)
                if (&bots.body(b) == p) bot = b;
            if (bot >= 0) bots.revive(bot, collision, map.nav.ok() ? &map.nav : nullptr);
            else player::revive(*p, &collision, map.nav.ok() ? &map.nav : nullptr);
            script_event("revive_success", "userid", uid_of(helper), "subject", uid_of(target));
            talkers.say(talkers.find(target), "RevivedByFriend", {{"Subject", helper}, {"ReviveType", hung ? "Ledge" : "Incap"}});
        } else {
            if (p->life != player::Life::Dead) return;
            player::defibrillate(*p);
            brought_back(*p);
            script_event("defibrillator_used", "userid", uid_of(helper), "subject", uid_of(target));
        }
        LOGI("net game: %s helped %s (%d)", helper, target, static_cast<int>(kind));
    };
    net_hooks.go_off = [&](const items::Kind* k, const float at[3]) { prop_goes_off(k, at); };
    static player::Player::Struck told_hit;  // v1.0.3 by a joined player's host
    net_hooks.hurt = [&](float amount, const dmg::By& by) {
        told_hit = {amount, by};
        if (by.kind == dmg::By::Kind::Infected && chars.muddy(static_cast<uint32_t>(by.id))) splats.add(splatter::Kind::Mud, 1);  // v1.1.0
    };
    // v1.0.6 what lies about where a trigger hurts it: a can or a tank goes off when its health is used up (one that
    // fell into the sea in c14m2's finale: its spawner makes another).
    std::vector<ent::Loose> loose;
    auto hurt_loose = [&](const ent::Effects& fx) {
        for (const ent::Effects::Hit& q : fx.loose_hurt) {
            const int i = ent::kLooseEntity - q.id;
            if (pickups_ok && pickups.hurt_explosive(i, q.damage)) set_off(i);
        }
    };
    net_hooks.round_burst = [&](const float at[3], float damage, bool on_world, uint32_t spare, int by) {
        Boom b;
        b.by = by;
        b.spare_uid = spare;
        burst(at, damage, on_world, b);
    };
    // v1.1.0 a shot of `team`'s member i as others see it: [Data] its gun's MuzzleFlashEffect_3rdPerson and EjectBrassEffect.
    auto shot_seen = [&](const SurvivorBots& team, int i, const items::Kind* k) {
        particles::ControlPoint cp, shell;
        if (!fx_ok || !k) return;
        if (k->gun.muzzle_flash_tp[0] && team.gun_point(i, SurvivorBots::GunPoint::Muzzle, cp.pos, cp.axis)) fx.start(k->gun.muzzle_flash_tp, cp);
        if (k->gun.brass[0] && team.gun_point(i, SurvivorBots::GunPoint::Shell, shell.pos, shell.axis)) fx.start(k->gun.brass, shell);
    };
    // What its bots' bullets did (SurvivorBots::flights).
    auto show_flights = [&](const SurvivorBots& team, bool ours) {
        for (const SurvivorBots::Flight& f : team.flights()) {
            float from[3], axis[3][3];
            if (team.gun_point(f.bot, SurvivorBots::GunPoint::Muzzle, from, axis)) tracer(from, f.to, f.rounds);
            round_lands(f.to, f.normal, f.rounds, f.met, f.buckshot);
            if (f.burst <= 0) continue;
            Boom b;
            b.by = ours ? f.bot : Pickups::kNobody;
            b.spare_uid = f.uid;
            burst(f.to, f.burst, f.met == SurvivorBots::Flight::World, b);
        }
    };
    net_hooks.shoot_item = [&](int pk) {
        // The client's shots have used up its health (see the bullet trace below).
        set_off(pk);
    };
    // v0.62.8 [Bin] a laser sight box: the primary weapon gets one, for good ("Player.LaserOn").
    auto take_laser = [&]() -> bool {
        items::Held& p = inv.slot(items::kPrimary);
        if (!p.kind || p.kind->gun.clip_size <= 0 || p.state.laser) return false;
        p.state.laser = true;
        if (inv.active() == items::kPrimary) wstate.laser = true;
        play_at("Player.LaserOn", kSndPlayer, nullptr);
        LOGI("upgrade: a laser sight");
        return true;
    };
    // v1.1.0 [Bin] 0x103e7a80, 0x10356c20: a clip of special rounds for the primary (weapon::take_upgrade), out of box `t`.
    auto may_take_rounds = [&](int kind, int t) -> bool {  // and why not, for the hints
        const items::Held& p = inv.slot(items::kPrimary);
        const bool had = pickups.box_had(t, 0), none = !p.kind || p.kind->gun.clip_size <= 0;
        if (had) script_event("upgrade_item_already_used", "userid", 1, "upgradeclass", kind);
        else if (none) hints.fire(instr::Event("upgrade_failed_no_primary").set("userid", demo::HintFeed::player(1)).set("upgrade", kind == 1 ? "INCENDIARY_AMMO" : "EXPLOSIVE_AMMO"));
        return !had && !none;
    };
    auto take_rounds = [&](int kind, int t) -> bool {
        items::Held& p = inv.slot(items::kPrimary);
        if (!p.kind || p.kind->gun.clip_size <= 0) return false;
        if (p.state.clip < 0) p.state.clip = weapon::clip_cap(p.state, p.kind->gun);
        weapon::take_upgrade(&p.state, kind, p.kind->gun.clip_size, items::ammo_max(p.kind->ammo), p.kind->cls == "weapon_rifle_m60");
        if (inv.active() == items::kPrimary) wstate = p.state;
        pickups.box_used(t, 0);
        play_at("Player.AwardUpgrade", kSndPlayer, nullptr);
        hints.fire(instr::Event("receive_upgrade").set("userid", demo::HintFeed::player(1)).set("upgrade", kind == 1 ? "INCENDIARY_AMMO" : "EXPLOSIVE_AMMO"));
        script_event("upgrade_pack_added", "userid", 1, "upgradeid", kind);
        LOGI("upgrade: %s rounds x%d", kind == 1 ? "incendiary" : "explosive", p.state.upgrade_left);
        return true;
    };
    net_hooks.took = [&](const net::NetItem& got, const items::Kind* k) {
        stash();
        if (got.box == Pickups::kLaserBox) {  // v0.62.8
            take_laser();
            return;
        }
        if (got.box) {
            take_rounds(got.box, got.index);  // v1.1.0
            return;
        }
        if (got.flags & net::NetItem::kAmmo) {
            inv.refill();
            if (inv.active() == items::kPrimary) wstate.reserve = inv.current().state.reserve;
            play_at("BaseCombatCharacter.AmmoPickup", kSndPlayer, nullptr);
            return;
        }
        if (!k) return;
        const int was = inv.active();
        items::Held dropped;  // the host put it down already
        const bool ammo_only = k->slot == items::kPrimary && inv.slot(k->slot).kind == k;  // v0.62.8
        if (!inv.take(k, &dropped)) return;
        items::Held& h = inv.slot(k->slot);
        if (ammo_only) {
            if (got.reserve >= 0) h.state.reserve = got.reserve;
            if (inv.active() == items::kPrimary) wstate.reserve = h.state.reserve;
            play_at("BaseCombatCharacter.AmmoPickup", kSndPlayer, nullptr);
            return;
        }
        if (got.clip >= 0 || got.reserve != -2) {
            h.state.clip = got.clip;
            h.state.reserve = got.reserve;
            h.state.dual = (got.flags & net::NetItem::kDual) != 0;
            h.state.upgrade = got.upgrade;
            h.state.upgrade_left = got.upgrade_left;
            h.state.laser = (got.flags & net::NetItem::kLaser) != 0;
        }
        h.glows = (got.flags & net::NetItem::kGlows) != 0;  // v0.66.0
        play_at("Player.PickupWeapon", kSndPlayer, nullptr);
        if (inv.active() != was || k->slot == inv.active()) equip();
        LOGI("pickup: %s (the host's)", k->cls.c_str());
    };
    net_hooks.speak = [&](const char* who, const char* sound) {  // a client: what the host has them say
        const int id = talkers.find(who);
        if (id == talker::kNobody || id >= 0) return;
        talk_hush(id);
        TalkSound t;
        t.speaker = t.actor = id;
        t.sound = sound;
        talk_play(t);
        if (t.voice) talk_sounds.push_back(t);
        FaceAsk a;
        a.speaker = id;
        ask_face(std::string(), sound, std::move(a));
    };
    net_hooks.ask = [&](const char* who, const char* concept, const talker::Facts& facts) {  // the host: what a client's survivor has to say
        const int id = talkers.find(who);
        if (id != talker::kNobody && id <= kBotSpeaker) survivor_say(id, concept, facts);
    };
    net_hooks.feed = [&](int cls, const char* by) {
        const special::Class c = static_cast<special::Class>(cls);
        if (cls >= 0 && cls < special::kClassCount && *special::killed_token(c))
            game_feed.notice(special::killed_token(c), demo::survivor_shown_name(by), nullptr, true);
    };
    net_hooks.music = [&](const net::MusicMsg& m) {
        music_heard(m);
        if (m.cue == net::Cue::Lost) round_lost_fade();  // v1.0.1 the host's round is lost for all
    };  // v0.66.0 a client: what the host tells
    net_hooks.gunfire = [&](const char* who, const items::Kind* k, const float at[3]) {
        if (k && k->blade()) {  // v1.0.6 a swing, no shot
            if (!k->snd_miss.empty()) play_at(k->snd_miss.c_str(), -1, at);
            return;
        }
        ents.note_gunfire(at);  // v0.62.8 (a client's does nothing)
        for (int b = 0; b < bots.count() && b < SurvivorBots::kMax; ++b)
            if (strcasecmp(bots.name(b), who) == 0) s_loud[b + 1].make();
        if (s_net.host()) {  // v0.66.6 the infected hear another player's gun as they do the host's
            for (int b = 0; b < bots.count(); ++b)
                if (strcasecmp(bots.name(b), who) == 0) chars.survivor_sound(1 + b, true);
            chars.hear_noise(collision, at);
        }
        for (int b = 0; gun_count && b < bots.count(); ++b)  // v0.62.8 on a mounted gun
            if (strcasecmp(bots.name(b), who) == 0 && bots.action(b) == net::BodyAction::MountedGun) {
                const int g = mgun::nearest(mguns, gun_count, bots.body(b).mv.pos);
                if (g < 0) break;
                particles::ControlPoint mcp;
                if (mguns[g].minigun) {
                    gun_fx[g].left = 0.35f;  // [Ours] until the next shot is heard, one a think
                    mguns[g].spin = mguns[g].rules().spin_fire;
                    return;
                }
                play_at("50cal.Fire", -1, at);
                if (fx_ok && prop_anims.attachment(mguns[g].entity, "muzzle_flash", ents, mcp.pos, mcp.axis))
                    fx.start("weapon_muzzle_flash_50cal", mcp);
                return;
            }
        play_at(k && !k->snd_shot.empty() ? k->snd_shot.c_str() : "Pistol.Fire", -1, at);
        for (int b = 0; k && k->gun_like() && b < bots.count(); ++b) {  // v1.1.0
            if (strcasecmp(bots.name(b), who) != 0) continue;
            shot_seen(bots, b, k);
            // [Ours] its bullets' ways aren't sent: along its aim, as far off it as the gun shoots standing still.
            const player::Player& p = bots.body(b);
            const int rounds = bots.rounds_of(b), n = rounds == 2 || k->gun.bullets < 1 ? 1 : k->gun.bullets;
            float from[3], axis[3][3];
            if (k->cls == "weapon_grenade_launcher" || !bots.gun_point(b, SurvivorBots::GunPoint::Muzzle, from, axis)) break;
            auto rnd = [&]() { return static_cast<float>(anim::next_random(&shot_rng) >> 8) / 16777216.f; };
            float eye[3];
            const float zero[3] = {0, 0, 0};
            player::eye_at(p, eye);
            const float up = p.pitch + (rnd() * 2.f - 1.f) * k->gun.min_standing, side = p.yaw + (rnd() * 2.f - 1.f) * k->gun.min_standing;
            for (int i = 0; i < n; ++i) {
                float pitch = up, yaw = side;
                const float one = rnd(), other = rnd();
                weapon::pellet(k->gun, i, one, other, &pitch, &yaw);
                const float y = yaw * 3.14159265f / 180.f, q = pitch * 3.14159265f / 180.f, dir[3] = {cosf(q) * cosf(y), cosf(q) * sinf(y), -sinf(q)};
                float end[3];
                for (int c = 0; c < 3; ++c) end[c] = eye[c] + dir[c] * k->gun.range;
                coll::Trace t;
                collision.trace(eye, end, zero, zero, vmapfmt::MASK_SHOT, &t);
                float hit = 1.f;
                int group = 0;
                const bool body = chars.trace(eye, t.end, &hit, &group) >= 0;
                for (int c = 0; c < 3; ++c) end[c] = eye[c] + (t.end[c] - eye[c]) * (body ? hit : 1.f);
                tracer(from, end, rounds);
                const float back[3] = {-dir[0], -dir[1], -dir[2]};
                round_lands(end, body ? back : t.normal, rounds, body ? 2 : t.fraction < 1.f ? 1 : 0, k->gun.buckshot_ammo);
            }
            break;
        }
    };
    for (;;) {
        {
            // v0.56.0: the mode's rules from the convars (a script may have changed one).
            const bool sg = mode_rules.survivor_glows_disabled, fg = mode_rules.far_glows_disabled;
            mode_rules.read();
            pl.witch_always_kills = mode_rules.witch_always_kills;
            body_numbers.to(pl);  // v1.0.6
            for (int b = 0; b < bots.count(); ++b) body_numbers.to(bots.body(b));
            if (sg != mode_rules.survivor_glows_disabled || fg != mode_rules.far_glows_disabled)
                instructor.set_disabled_groups(mode_rules.survivor_glows_disabled, mode_rules.far_glows_disabled);
        }
        const int gb_cfg = gb.active() ? gb.config() : -1;  // breakdown configuration this frame
        const bool pcap_frame = pcap.active();  // 0.55.6: frozen capture frames aren't GPU samples
        const bool gpu_sample = gb_cfg >= 0 || (kTestDisplay && (frames % kGpuSampleEvery == 0 || time_gpu_next));
        time_gpu_next = false;
        if (gpu_sample) glFinish();  // nothing of the previous frame still on the GPU
        const uint64_t t = plat::now_us();
        static FrameLaps laps;
        g_laps = &laps;
#ifdef L4D2VITA_TEST_DISPLAY
        laps.world = &collision;
#endif
        static char laps_text[256] = "";
        static LapWindow lap_window;  // v0.54
        laps.start();
        const float dt_ms = stats.tick(t);
        static plat::FrameTimes frame_times;  // v0.63.3
        if (dt_ms > 0) frame_times.add(dt_ms);
        if (stats.reports() != last_report && stats.reports() % 10 == 0) {
            last_report = stats.reports();
            const Clocks clk = Clocks::now();
            {  // v0.63.3 every frame since the last report, not only the last half second
                const plat::FrameTimes::Summary ft = frame_times.take();
                LOGI("frames: %u in %.1f s: avg %.2f ms, median %.2f, p95 %.2f, p99 %.2f, worst %.2f; %u over 16.7 ms, %u over 33.3 ms",
                     ft.frames, ft.seconds, ft.avg, ft.median, ft.p95, ft.p99, ft.worst, ft.over_16, ft.over_33);
            }
            LOGI("perf: %.1f fps, avg %.2f ms, min %.2f, max %.2f, cpu %.2f ms (move %.3f ms) | %u/%u chunks (pvs %s: %u culled, cluster %d), props %u/%u (%u pvs culled, %u fading, %u faded out; %u draws, %u tris), %u draws, %u tris, "
                 "%u binds, %u prog | gpu %.2f ms avg, %.2f max (%d samples) | clocks %d/%d/%d/%d | %d bodies, infected %d (calm %d wander %d chase %d attack %d lost %d) %u tris ai %.2f pose %.2f (%d in view, %d pvs culled, %d threads) draw %.2f, "
                 "events %u footsteps %u | %s%s pos (%.0f %.0f %.0f) yaw %.0f pitch %.0f ground %d | %s%s, %s, overlay %s, vsync %s",
                 stats.fps(), stats.avg_ms(), stats.min_ms(), stats.max_ms(), cpu_ms, move_ms, ds.chunks_drawn, ds.chunks_total,
                 world.tweaks().pvs ? "on" : "off", ds.chunks_pvs_culled, ds.view_cluster, ds.props_drawn, ds.props_total, ds.props_pvs_culled,
                 ds.props_fading, ds.props_faded_out, ds.prop_draws, ds.prop_triangles,
                 ds.draws, ds.triangles, ds.texture_binds, ds.program_switches, gpu_n ? gpu_sum / gpu_n : 0.f, gpu_max, gpu_n, clk.cpu, clk.bus, clk.gpu, clk.xbar, chars.stats().agents - chars.stats().living, chars.stats().living, chars.calm(), chars.stats().by_state[1],
                 chars.chasing(), chars.stats().by_state[7], chars.stats().by_state[8], cs.triangles, chars.stats().behaviour_ms,
                 chars.stats().pose_ms, chars.stats().posed, chars.stats().pvs_culled, chars.stats().pose_threads, chars_ms, chars.stats().events, chars.stats().footsteps, walk ? "walk" : "fly", clips ? "+clips" : "", cam.pos.x, cam.pos.y, cam.pos.z,
                 cam.yaw_deg, cam.pitch_deg, walk && player.on_ground, render::shade_mode_name(shade),
                 world.tweaks().fog ? "" : " NOFOG", render::tex_filter_name(textures.filter()), test_text == 2 ? "full" : test_text ? "compact" : "off", vsync ? "on" : "off");
            if (cs.flash_merged)  // v0.64.1
                LOGI("characters last frame: %u drawn in %u draws, %u of them lit by the flashlight in their own pass", cs.characters, cs.draws,
                     cs.flash_merged);
            if (chars.count()) LOGI("infected: %.2f ms of thinking on all cores last frame", chars.stats().think_ms);  // v1.0.6
            if (claw_hits)
                LOGI("claws: %u hits, %.0f taken (%s); health %.0f+%.0f, %s", claw_hits, claw_taken, tune::difficulty_name(pl.difficulty), pl.health,
                     pl.temp_health, player::life_name(pl.life));
            claw_hits = 0;
            claw_taken = 0;
            if (shots_fired || shoved || broken)
                LOGI("weapon: %u shots, %u hit infected (%u headshots), %d killed in all, %u shoved, %u broken; clip %d%s", shots_fired, shots_hit,
                     headshots, chars.kills(), shoved, broken, wstate.clip, weapon::reloading(wstate) ? " (reloading)" : "");
            shots_fired = shots_hit = headshots = shoved = broken = 0;
            if (snd_ok) {
                const snd::Stats ss = sounds.stats();
                LOGI("sound: %d voices (%d waiting, %d streams), cache %u KB, %u loads, %u underruns, %u missing", ss.voices, ss.waiting,
                     ss.streams, static_cast<unsigned>(ss.cache_bytes / 1024), static_cast<unsigned>(ss.loads),
                     static_cast<unsigned>(ss.underruns), static_cast<unsigned>(ss.missing));
                for (std::string u; !(u = sounds.next_unknown()).empty();) LOGI("sound: none called %s", u.c_str());  // v1.0.1
            }
            if (chars.stats().ragdolls || rag_awake_max)
                LOGI("ragdolls: %d (%d awake now, at most %d), slowest frame %.2f ms", chars.stats().ragdolls, chars.stats().ragdolls_awake,
                     rag_awake_max, rag_ms_max);
            rag_ms_max = 0;
            rag_awake_max = 0;
            if (fx_peak)
                LOGI("particles: at most %d alive, slowest update %.2f ms; draw at most %u particles in %u draws, slowest %.2f ms", fx_peak,
                     fx_ms_max, static_cast<unsigned>(fx_drawn_max), static_cast<unsigned>(fx_draws_max), fx_draw_ms_max);
            fx_peak = 0;
            fx_ms_max = 0;
            fx_draw_ms_max = 0;
            fx_drawn_max = fx_draws_max = 0;
            if (goo_frames) LOGI("particles: the picture copied for the acid's goo in %u frames", static_cast<unsigned>(goo_frames));
            goo_frames = 0;
            // The background log writer's slowest calls since the last perf line.
            // v0.49: the thread and memory diagnostics cost 10-19 ms on the Vita (c1m1 logs),
            // so they run every sixth report (30 s), not every 5 s. No mallinfo() (it walks the
            // whole heap).
            // v1.1.0 in the test programs alone: 9 ms are more than half a frame.
            if (kTestDisplay && stats.reports() % 60 == 0) {
                const uint64_t tr0 = plat::now_us();
                thread_report(thread_clocks, main_thread, chars.jobs(), audio);
                const uint32_t vf = static_cast<uint32_t>(vglMemFree(VGL_MEM_VRAM) / 1024);
                if (vf < vram_min_kb) vram_min_kb = vf;
                LOGI("memory in play: VRAM free %u KB (lowest at these reports %u KB), RAM free %u KB; diagnostics took %.2f ms", vf,
                     vram_min_kb, static_cast<unsigned>(vglMemFree(VGL_MEM_RAM) / 1024), (plat::now_us() - tr0) / 1000.0);
            }
            // v0.54: vitaGL's circular pool (per-frame vertex, uniform and immediate-mode data).
            LOGI("vitagl: circular pool peak this window %u KB of %u KB per frame (%u frames over), highest %u KB, %u of %u frames over in all",
                 circ_use.window_peak / 1024, circular_data_pool_size / gxm_display_buffer_count / 1024, circ_use.window_over,
                 circ_use.peak / 1024, circ_use.over_frames, circ_use.frames);
            circ_use.window_peak = circ_use.window_over = 0;
            {  // v0.54: where the main thread's frame went, section by section (average/worst ms)
                char sec[400];
                int from = 0;
                lap_window.format(sec, sizeof sec, &from);
                LOGI("cpu sections over %u frames (avg/max ms):%s", lap_window.frames, sec);
                while (from < lap_window.n) {
                    lap_window.format(sec, sizeof sec, &from);
                    LOGI("cpu sections (more):%s", sec);
                }
#ifdef L4D2VITA_TEST_DISPLAY
                {
                    size_t at = 0;
                    sec[0] = 0;
                    for (int k = 0; k < lap_window.n && at + 48 < sizeof sec && lap_window.frames; ++k) {
                        const uint32_t* q = lap_window.swept[k];
                        const float f = static_cast<float>(lap_window.frames);
                        if (q[0] + q[1] + q[2] + q[3] >= lap_window.frames / 4)
                            at += static_cast<size_t>(snprintf(sec + at, sizeof sec - at, " %s %.1f/%.1f/%.1f/%.1f", lap_window.name[k], q[0] / f, q[1] / f, q[2] / f, q[3] / f));
                    }
                    static uint32_t before[4] = {};
                    uint32_t all[4] = {};
                    for (int k = 0; k < 4; ++k) {
                        uint32_t c = 0;
                        for (int sl = 1; sl < par::kSlots; ++sl) c += collision.swept(sl, k);
                        all[k] = c - before[k];
                        before[k] = c;
                    }
                    const float f = lap_window.frames ? static_cast<float>(lap_window.frames) : 1.f;
                    LOGI("swept a frame (lines/looks/boxes/near):%s; by the workers %.1f/%.1f/%.1f/%.1f", sec, all[0] / f, all[1] / f, all[2] / f, all[3] / f);
                }
#endif
                if (bots_ok && lap_window.frames) {  // v0.54.2: the bots section, by phase
                    double ph[SurvivorBots::kPhaseCount];
                    bots.take_phase_ms(ph);
                    size_t at = 0;
                    sec[0] = 0;
                    for (int k = 0; k < SurvivorBots::kPhaseCount && at + 24 < sizeof sec; ++k)
                        at += static_cast<size_t>(snprintf(sec + at, sizeof sec - at, " %s %.2f", SurvivorBots::phase_name(k), ph[k] / lap_window.frames));
                    const double work = bots.take_pose_work_ms() / lap_window.frames;  // v0.54.4
                    LOGI("bots by phase (avg ms per frame):%s posework %.2f", sec, work);
                    const SurvivorBots::WayCount wc = bots.take_ways();  // v0.66.3
                    if (wc.ways || wc.put_on) LOGI("bots: %d ways worked out in %u frames, put on %d times", wc.ways, lap_window.frames, wc.put_on);
                    const navm::NavMesh::Work nw = map.nav.take_work();  // v0.67.0
                    if (nw.searches) LOGI("nav: %u searches (%u without a way), %u areas looked at, %u at most in one; joined up %u times", nw.searches, nw.vain, nw.areas, nw.most, nw.joins);
                }
                {  // 0.55.10: the world section by part, and submission with the GPU busy or idle
                    render::WorldRenderer::PartTimes busy, idle;
                    world.take_parts(&busy, &idle);
                    if (busy.frames) {
                        size_t at = 0;
                        double total = 0;
                        sec[0] = 0;
                        for (int k = 0; k < render::WorldRenderer::kPartCount && at + 32 < sizeof sec; ++k) {
                            total += busy.ms[k];
                            at += static_cast<size_t>(snprintf(sec + at, sizeof sec - at, " %s %.2f/%.1f", render::WorldRenderer::part_name(k),
                                                               busy.ms[k] / busy.frames, busy.max_ms[k]));
                        }
                        LOGI("world parts over %u frames, GPU busy at the start (avg/max ms):%s; total %.2f; %u prop instances took the full test a frame; "
                             "%u draws a frame lit by the flashlight in their own pass",
                             busy.frames, sec, total / busy.frames, busy.props_visited / busy.frames, busy.flash_merged / busy.frames);
                        // Per draw, the passes that draw: GPU busy at the frame's start vs idle.
                        static const int kPassParts[] = {render::WorldRenderer::kPartOpaque, render::WorldRenderer::kPartAlphaTest,
                                                         render::WorldRenderer::kPartFlashlight, render::WorldRenderer::kPartTranslucent};
                        at = 0;
                        sec[0] = 0;
                        for (int k : kPassParts) {
                            const double ub = busy.draws[k] ? busy.ms[k] * 1000.0 / busy.draws[k] : 0.0;
                            const double ui = idle.draws[k] ? idle.ms[k] * 1000.0 / idle.draws[k] : 0.0;
                            at += static_cast<size_t>(snprintf(sec + at, sizeof sec - at, " %s %.1f/%.1f (%u draws)", render::WorldRenderer::part_name(k), ub,
                                                               ui, busy.draws[k] / busy.frames));
                        }
                        LOGI("world us a draw, GPU busy/idle at the start (%u/%u frames):%s", busy.frames, idle.frames, sec);
                    }
                }
                if (fx_ok && lap_window.frames) {  // 0.55.11
                    const render::PixelVis::Stats ps = pixel_vis.take_stats();
                    LOGI("pixel visibility: %u sets now (peak %u); a frame: %.1f proxies drawn, %.1f traced (no query free), %.1f reads not back; end of view %.3f ms avg, %.2f max; %s",
                         ps.sets, ps.sets_peak, static_cast<double>(ps.issued) / lap_window.frames, static_cast<double>(ps.no_query) / lap_window.frames,
                         static_cast<double>(ps.not_ready) / lap_window.frames, ps.end_view_ms / lap_window.frames, ps.end_view_ms_max, ps.counts);
                }
                if (map.lamps.ok() && lap_window.frames) {  // v0.66.4
                    const render::LampLight::Stats ls = map.lamps.take_stats();
                    const LampGlows::Stats gs = lamp_glows.take_stats();
                    const float n = static_cast<float>(gs.frames ? gs.frames : 1);
                    LOGI("lamps: %u lightmaps and %u props lit anew (%u colours) in %u frames, %.2f ms avg, %.2f max; glows a frame: %.1f sprites, %.1f beams, %.1f draws, %.3f ms avg, %.2f max",
                         ls.patches, ls.props, ls.colors, ls.frames, static_cast<double>(ls.frames ? ls.ms / static_cast<float>(ls.frames) : 0.f), static_cast<double>(ls.ms_max),
                         static_cast<double>(static_cast<float>(gs.sprites) / n), static_cast<double>(static_cast<float>(gs.beams) / n),
                         static_cast<double>(static_cast<float>(gs.draws) / n), static_cast<double>(gs.ms / n), static_cast<double>(gs.ms_max));
                }
                {   // v0.66.4
                    uint32_t bins[autoexp::kSteps];
                    const autoexp::Rule& r = ents.tone_rule();
                    const float us = render::meter::cost();
                    if (map.ok && render::meter::seen(bins))
                        LOGI("exposure: %.2f of %.2f to %.2f (the map's light is stored at %.2f); the picture's brightest %.0f %% begin at %.2f, half of it at %.3f; %.0f us a frame to read",
                             static_cast<double>(exposure.now()), static_cast<double>(r.lo), static_cast<double>(r.hi), static_cast<double>(world.exposure()), static_cast<double>(r.bright),
                             static_cast<double>(autoexp::begins(bins, r.bright, -1.f)), static_cast<double>(autoexp::begins(bins, 50.f, -1.f)), static_cast<double>(us));
                }
                plat::heap_trace_report();  // v0.54.5: the heap's growth and who caused it
                render::anim_usage_report(false);  // v0.54.7
                if (pickups_ok)  // v0.54.3: the pickup culling, on the window's last frame
                    LOGI("pickups: %d drawn of %d in draw range", pickups.last_drawn(), pickups.last_in_range());
                lap_window.reset();
            }
            const plat::LogStats ls = plat::log_stats();
            plat::log_reset_max();
            gpu_sum = gpu_max = 0;
            gpu_n = 0;
            LOGI("log io: printf max %.1f ms, write max %.1f ms, %u bytes, %u dropped; a call %.0f us avg, %.2f ms max (%u calls)",
                 ls.printf_max_ms, ls.write_max_ms, ls.bytes, ls.dropped, static_cast<double>(ls.call_avg_us),
                 static_cast<double>(ls.call_max_ms), ls.calls);
        }
        laps.lap("report");
        // The perf line covers only its last window: report every long frame.
        // v0.49: with where the previous frame's CPU time went, and its GPU time (a frame after
        // a hitch is always timed on the GPU).
        if (!benching && dt_ms > 100.f) {
            LOGI("hitch: %.0f ms frame (previous frame cpu %.2f ms, gpu %.2f ms:%s)", dt_ms, cpu_ms, last_gpu_ms, laps_text);
            time_gpu_next = true;
        }

        plat::input_update(in);
        if (!kTestDisplay) {  // v1.0.0 SELECT is BACK, the 360's scores, which are not in yet: it must not hold the other buttons up
            for (uint32_t* b : {&in.held, &in.pressed, &in.released}) *b &= ~static_cast<uint32_t>(SCE_CTRL_SELECT);
        }
        if (keys.on()) {  // v0.67.0
            in = keys.drive(dt_ms / 1000.f, &bench_shot);
            if (bench_shot) snprintf(shot_name, sizeof shot_name, "keys_%03d", static_cast<int>(keys.time()));
            if (keys.over()) {
                char done[140];
                snprintf(done, sizeof done, "%s.done", bench_path);
                sceIoRemove(done);
                sceIoRename(bench_path, done);
                LOGI("keys: finished; script renamed to %s", done);
                break;
            }
        }
        if (benching) {
            // dt_ms is the previous frame's duration; the first `warmup` frames are discarded.
            if (b_frame > bs.warmup) b_res.add(dt_ms, cpu_ms, world_ms, overlay_ms);
            bench_shot = b_frame + 1 == bs.warmup + bs.measured && bs.configs[b_cfg].shot;  // v0.65.0 (read before the swap; v0.66.4 this view's own)
            if (++b_frame > bs.warmup + bs.measured) {
                const bench::View& v = bs.views[b_view];
                LOGI("bench | %-20s view %2d | %-10s | avg %6.2f ms  min %6.2f  max %6.2f | cpu %5.2f  world %5.2f  overlay %5.2f | %u chunks %u draws "
                     "%u tris %u binds %u prog",
                     v.map, b_view, bs.configs[b_cfg].name, b_res.avg(), b_res.min_ms, b_res.max_ms, b_res.avg_cpu(),
                     b_res.avg_world(), b_res.avg_overlay(), ds.chunks_drawn, ds.draws, ds.triangles, ds.texture_binds, ds.program_switches);
                if (++b_cfg == bs.config_count) { b_cfg = 0; ++b_view; }
                if (b_view == bs.view_count && bs.play_count) {  // v0.65.0 on to the rounds
                    benching = false;
                    --b_view;
                    vsync = true;
                    vglWaitVblankStart(GL_TRUE);
                    play_next();
                    continue;
                }
                if (b_view == bs.view_count) {
                    char done[140];
                    snprintf(done, sizeof done, "%s.done", bench_path);
                    sceIoRemove(done);
                    sceIoRename(bench_path, done);
                    LOGI("bench finished; script renamed to %s", done);
                    break;
                }
                bench_apply();
            }
            // Ignore the pads while benchmarking, except the START+SELECT exit chord.
            if (!((in.held & SCE_CTRL_START) && (in.held & SCE_CTRL_SELECT))) in = plat::InputState();
        }
        static float p_look[3] = {0, 0, 0};
        static bool p_looks = false;  // v0.66.0 at the cabinet or barrel the script dealt with
        if (p_run >= 0 && !((in.held & SCE_CTRL_START) && (in.held & SCE_CTRL_SELECT))) {
            // v0.65.0 a scripted round: the pads are the script's.
            // (its clock stands while the map's intro plays: nobody can move then)
            const float pdt = intro.active() || intro.held ? 0.f : dt_ms > 0 && dt_ms < 100 ? dt_ms / 1000.f : kSlowStep;
            float at[3];
            const float* look = nullptr;
            float nearest = 1e30f;
            for (int k = 0; k < bots.count(); ++k) {
                if (!bots.shown(k) || bots.body(k).life == player::Life::Dead) continue;
                const float* f = bots.body(k).mv.pos;
                const float d = hypotf(f[0] - pl.mv.pos[0], f[1] - pl.mv.pos[1]);
                if (d >= nearest || d < 40.f) continue;
                nearest = d;
                at[0] = f[0], at[1] = f[1], at[2] = f[2] + 45.f;
                look = at;
            }
            for (int b = 0; b < bots.count(); ++b) {  // v0.66.1 a teammate in a Charger's hands is watched
                demo::InfectedCrowd::PinInfo pin;
                if (!chars.pin_of(b, &pin) || pin.cls != special::Class::Charger) continue;
                memcpy(p_look, bots.body(b).mv.pos, sizeof p_look);
                p_look[2] += 36.f;
                p_looks = true;
            }
            if (p_looks) look = p_look;
            const bool steers = pl_absent && s_pz.out();  // v1.1.0 an infected goes to the survivors, not to the map's end
            in = map.ok ? play.drive(pdt, map.nav, steers && look ? look : bots.way_out(), pl, look, steers) : plat::InputState();
            if (play.take_stuck()) {  // a door in the way is opened, as the bots open theirs
                const float yr = pl.yaw * 3.14159265f / 180.f;
                const float a[3] = {pl.mv.pos[0], pl.mv.pos[1], pl.mv.pos[2] + 36.f};
                const float z[3] = {a[0] + cosf(yr) * 64.f, a[1] + sinf(yr) * 64.f, a[2]};
                const float mn[3] = {-8, -8, -8}, mx[3] = {8, 8, 8};
                coll::Trace t;
                collision.trace(a, z, mn, mx, vmapfmt::MASK_PLAYERSOLID, &t);
                LOGI("play: held up at (%.0f %.0f %.0f), facing %.0f: %s", a[0], a[1], pl.mv.pos[2], pl.yaw,
                     t.fraction >= 1.f ? "nothing ahead" : t.model >= 0 ? ents.bot_open_door(t.model, pl.mv.pos) ? "opens a door" : "an entity" : "a wall or a prop");
            }
            if (const bench::Play::Drop* d = play.drop_due()) {
                player::Player& p = d->who <= 0 || d->who > bots.count() ? pl : bots.body(d->who - 1);
                const float yr = d->yaw * 3.14159265f / 180.f;
                memcpy(p.mv.pos, d->pos, sizeof p.mv.pos);
                p.yaw = d->yaw;
                p.pitch = 0;
                p.mv.vel[0] = cosf(yr) * p.tune.speed;
                p.mv.vel[1] = sinf(yr) * p.tune.speed;
                p.mv.vel[2] = d->who > 0 ? 120.f : 0.f;  // a bot does not run over it by itself: a small hop
                p.mv.on_ground = false;
                LOGI("play: survivor %d put at the edge (%.0f %.0f %.0f), going %.0f", d->who, d->pos[0], d->pos[1], d->pos[2], d->yaw);
            }
            if (const bench::Play::Do* d = play.do_due()) {  // v0.67.0
                ents.post(d->entity, d->input, "", 0);
                LOGI("play: %s %s", d->entity, d->input);
            }
            if (play.time() >= p_told) {
                p_told = play.time() + 1.f;
                for (int b = -1; b < bots.count(); ++b) {  // v0.66.1
                    demo::InfectedCrowd::PinInfo pin;
                    if (!chars.pin_of(b, &pin)) continue;
                    const player::Player& p = b < 0 ? pl : bots.body(b);
                    LOGI("play: %s at (%.1f %.1f %.1f) is held (%d) by a special at (%.1f %.1f %.1f) for %.1f s, body to face %.0f, clip at %.2f", b < 0 ? "the player" : bots.name(b), p.mv.pos[0], p.mv.pos[1],
                         p.mv.pos[2], static_cast<int>(pin.pin), pin.at[0], pin.at[1], pin.at[2], pin.since, pin.yaw, pin.cycle);
                }
                LOGI("play: %.0f s, the player at (%.0f %.0f %.0f), health %.0f+%.0f%s", play.time(), pl.mv.pos[0], pl.mv.pos[1], pl.mv.pos[2], pl.health, pl.temp_health,
                     pl.life == player::Life::Alive ? play.walking() ? ", walking" : ", standing" : ", down or dead");
                bots.log_state();
            }
            static float p_ran = 0;  // v0.66.2 while they run: how fast, and what is around them
            if (play.running() && play.time() >= p_ran) {
                p_ran = play.time() + 0.1f;
                LOGI("play: runs %.0f units a second at (%.0f %.0f %.0f), health %.1f, keeps %.2f of its speed%s", hypotf(pl.mv.vel[0], pl.mv.vel[1]), pl.mv.pos[0], pl.mv.pos[1], pl.mv.pos[2],
                     pl.health, pl.slowed, chars.in_acid(-1) ? ", in acid" : "");
            }
            if (play.shot_due()) {
                bench_shot = true;
                const bool fine = play.shots() < 1.f;  // v1.0.1
                snprintf(shot_name, sizeof shot_name, fine ? "play%d_%04d" : "play%d_%03d", p_run, static_cast<int>(play.time() * (fine ? 10.f : 1.f)));
            }
            if ((play.over() || !map.ok || (!transition_map.empty() && !play.changes_chapter())) && !play_next()) {
                char done[140];
                snprintf(done, sizeof done, "%s.done", bench_path);
                sceIoRemove(done);
                sceIoRename(bench_path, done);
                LOGI("play: finished; script renamed to %s", done);
                break;
            }
        }
        // v1.0.6 what the script of a round, or of the keys, puts somewhere.
        const bench::Play::Put* put = p_run >= 0 ? play.put_due() : nullptr;
        if (!put && kTestDisplay && map.ok) put = keys.put_due();
        if (put) {
            const char w = put->what;
            if (w == 'q') keys.say(put->name);  // v1.0.6
            if (w == 'p' && !use_targets.empty()) {  // v0.67.0 a can from the map into the player's hands
                for (int i = 0; i < pickups.count(); ++i)
                    if (pickups.kind(i) && pickups.kind(i)->cls == "weapon_gascan" && pickups.take(i, inv, ents, kDataDir, render::TexFilter::Bilinear)) break;
                equip();
                play.hold_fire(3.5f, true);
            }
            if (const int e = w == 'g' ? ents.find(put->name) : -1; e >= 0 && ents.model_of(e) >= 0) {
                float lo[3], hi[3];
                collision.model_bounds(static_cast<uint32_t>(ents.model_of(e)), lo, hi);
                const float mid[2] = {(lo[0] + hi[0]) * 0.5f, (lo[1] + hi[1]) * 0.5f}, zero[3] = {0, 0, 0};
                float o[3];
                ents.own_origin(e, o);  // (what it is stood on lies there or a little below; a car's roof further up)
                const float a[3] = {mid[0], mid[1], o[2] + 72.f}, b[3] = {mid[0], mid[1], lo[2] - 64.f};
                coll::Trace t;
                collision.trace(a, b, zero, zero, vmapfmt::MASK_PLAYERSOLID, &t);
                t.end[2] += 1.f;
                move::spawn(pl.mv, t.end, collision, pl.mp);
                LOGI("play: put on %s at (%.0f %.0f %.0f)", put->name, pl.mv.pos[0], pl.mv.pos[1], pl.mv.pos[2]);
            }
            if (float to[3]; w == 'g' && sscanf(put->name, "%f/%f/%f", &to[0], &to[1], &to[2]) == 3) {  // v1.0.6 "g:<x>/<y>/<z>[/<yaw>]": a place
                move::spawn(pl.mv, to, collision, pl.mp);
                sscanf(put->name, "%*f/%*f/%*f/%f", &pl.yaw);
                LOGI("play: put at (%.0f %.0f %.0f)", pl.mv.pos[0], pl.mv.pos[1], pl.mv.pos[2]);
            }
            // v1.1.0 "A:<yaw>/<pitch>": looks there, until the next one ("A:": as it likes); "A:box": at the ammunition box put down last
            if (w == 'A') {
                test_look = sscanf(put->name, "%f/%f", &test_look_at[0], &test_look_at[1]) == 2;
                if (!strcmp(put->name, "box")) {
                    const float d[3] = {test_box[0] - pl.mv.pos[0], test_box[1] - pl.mv.pos[1], test_box[2] + 6.f - pl.mv.pos[2] - player::eye_height(pl)};
                    test_look = true, test_look_at[0] = atan2f(d[1], d[0]) * 57.29578f, test_look_at[1] = -atan2f(d[2], hypotf(d[0], d[1])) * 57.29578f;
                }
            }
            if (w == 'b') chars.put_bile(-1);
            if (float to[3]; w == 'o' && sscanf(put->name, "%f/%f/%f", &to[0], &to[1], &to[2]) == 3) {  // v1.1.0 "o:<x>/<y>/<z>": the bots, there
                for (int b = 0; b < bots.count(); ++b) {
                    const float at[3] = {to[0] + (b & 1 ? 20.f : -20.f), to[1] + (b & 2 ? 20.f : -20.f), to[2]};
                    move::spawn(bots.body(b).mv, at, collision, bots.body(b).mp);
                    bots.body(b).health = 100.f;
                }
                LOGI("play: the bots put at (%.0f %.0f %.0f)", to[0], to[1], to[2]);
            }
            if (w == 'u') play.hold_fire(put->name[0] ? static_cast<float>(atof(put->name)) : 2.f, put->name[0] != 0);  // v0.66.2 the player shoots; v1.0.6 "u:<s>": held down for that long
            const char* melee_name = w == 'i' && !strncmp(put->name, "melee/", 6) ? put->name + 6 : nullptr;  // v1.1.0 "i:melee/<name>"
            if (const items::Kind* k = w != 'i' ? nullptr : melee_name ? catalog.find("weapon_melee", melee_name) : catalog.find(put->name)) {  // v1.0.1 into the player's hands
                stash();
                items::Held gone;
                inv.take(k, &gone);
                inv.select(k->slot, &gone);
                equip();
            }
            if (w == 'n' && gun_count) {  // v1.0.1 the nearest mounted gun, fired for 3 s
                int g = 0;
                const auto far = [&](int i) {
                    const float d[3] = {mguns[i].pos[0] - pl.mv.pos[0], mguns[i].pos[1] - pl.mv.pos[1], mguns[i].pos[2] - pl.mv.pos[2]};
                    return d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
                };
                for (int i = 1; i < gun_count; ++i)
                    if (far(i) < far(g)) g = i;
                const float yr = mguns[g].yaw0 * 3.14159265f / 180.f;
                const float at[3] = {mguns[g].pos[0] - cosf(yr) * 48.f, mguns[g].pos[1] - sinf(yr) * 48.f, mguns[g].pos[2] + 8.f};
                move::spawn(pl.mv, at, collision, pl.mp);
                pl.yaw = mguns[g].yaw0;
                mounted = g;
                mounted_for = 0;
                play.hold_fire(3.f, true);
                LOGI("play: at mounted gun %d of %d (%s)", g, gun_count, mguns[g].minigun ? "minigun" : "50 calibre");
            }
            if (w == 'f') {  // v0.66.2 a molotov bursts before the player, thrown their way
                const float yr = pl.yaw * 3.14159265f / 180.f, zero[3] = {0, 0, 0}, push[3] = {cosf(yr) * 400.f, sinf(yr) * 400.f, 0};
                const float eye[3] = {pl.mv.pos[0], pl.mv.pos[1], pl.mv.pos[2] + 40.f}, to[3] = {eye[0] + push[0] * 0.55f, eye[1] + push[1] * 0.55f, eye[2]};
                coll::Trace t, f;
                collision.trace(eye, to, zero, zero, vmapfmt::MASK_SOLID, &t);
                const float low[3] = {t.end[0], t.end[1], t.end[2] - 400.f};
                collision.trace(t.end, low, zero, zero, vmapfmt::MASK_SOLID, &f);
                start_fire(f.end, fire::kMaxFlames, false, f.normal, push);
                LOGI("play: a fire at (%.0f %.0f %.0f)", f.end[0], f.end[1], f.end[2]);
            }
            if (w == 'j') play.press(put->name);
            if (w == 'm' && !pcap.active()) pcap.start(BeforeAfterCapture::kEffects);  // v1.0.6
            static uint32_t p_newest = 0;
            if (w == 'z') {
                const float eye[3] = {pl.mv.pos[0], pl.mv.pos[1], pl.mv.pos[2] + player::eye_height(pl)};
                LOGI("play: the special placed last %s", chars.damage_uid(p_newest, 1e6f, false, eye, 0) ? "is shot" : "is not there");
            }
            int own = w == 'k' ? static_cast<int>(special::Class::Charger) : w == 's' ? static_cast<int>(special::Class::Spitter) : 0;
            for (int c = 1; c < special::kClassCount && (w == 'x' || w == 'y' || w == 'e'); ++c)  // v1.0.1
                if (!strcasecmp(put->name, special::model_name(static_cast<special::Class>(c)))) own = c;
            const float* near = pl.mv.pos;
            for (int b = bots.count(); b-- > 0 && w == 'e';)  // v1.0.7 "e:<model>": for who joined; the bots come to this player
                if (bots.control(b) == SurvivorBots::Control::Remote) near = bots.body(b).mv.pos, chars.spare(b, 0.f), chars.spare(-1, 20.f);
                else move::spawn(bots.body(b).mv, pl.mv.pos, collision, bots.body(b).mp), chars.spare(b, 20.f);
            if (own > 0) {  // from where it has a clear run
                for (int k = 0; k < 48; ++k) {  // (v1.0.6 in a narrow place from nearer)
                    const float yr = (pl.yaw + 22.5f * static_cast<float>(k % 16)) * 3.14159265f / 180.f, far = 450.f - 125.f * static_cast<float>(k / 16), zero[3] = {0, 0, 0};
                    const float mid[3] = {near[0], near[1], near[2] + 36.f}, to[3] = {mid[0] + cosf(yr) * far, mid[1] + sinf(yr) * far, mid[2]};
                    const float lo[3] = {-20, -20, -12}, hi[3] = {20, 20, 20}, low[3] = {to[0], to[1], to[2] - 100.f};
                    coll::Trace t, f;
                    collision.trace(mid, to, lo, hi, vmapfmt::MASK_PLAYERSOLID, &t);
                    collision.trace(to, low, zero, zero, vmapfmt::MASK_PLAYERSOLID, &f);
                    if (t.fraction < 1.f || t.start_solid || f.fraction >= 1.f || f.start_solid) continue;
                    const bool made = chars.place_special(static_cast<special::Class>(own), f.end, yr * 180.f / 3.14159265f + 180.f);
                    if (made && own != static_cast<int>(special::Class::Boomer)) chars.set_newest_health(20000.f);  // the bots leave time to watch it
                    if (made) p_newest = chars.newest();
                    if (play.looks()) pl.yaw = remainderf(yr * 180.f / 3.14159265f, 360.f);
                    if (w == 'y') {  // from the side of both, 260 units off
                        const float sx = -sinf(yr), sy = cosf(yr);
                        const float mid2[3] = {(mid[0] + f.end[0]) * 0.5f, (mid[1] + f.end[1]) * 0.5f, mid[2] + 30.f};
                        float best = -1.f, from[3] = {0, 0, 0};
                        for (const float side : {1.f, -1.f}) {
                            const float want[3] = {mid2[0] + sx * side * 300.f, mid2[1] + sy * side * 300.f, mid2[2] + 20.f};
                            coll::Trace s;
                            collision.trace(mid2, want, zero, zero, vmapfmt::MASK_SOLID, &s);
                            if (s.fraction > best) {
                                best = s.fraction;
                                for (int c = 0; c < 3; ++c) from[c] = mid2[c] + (want[c] - mid2[c]) * s.fraction * 0.94f;
                            }
                        }
                        const float at[3] = {mid2[0] - from[0], mid2[1] - from[1], mid[2] - from[2]};
                        play.watch(from, atan2f(at[1], at[0]) * 57.29578f, atan2f(-at[2], hypotf(at[0], at[1])) * 57.29578f);
                    }
                    LOGI("play: a %s at (%.0f %.0f %.0f): %s", special::model_name(static_cast<special::Class>(own)), f.end[0], f.end[1], f.end[2], made ? "placed" : "no model");
                    break;
                }
            }
            if (w == 'v') {  // v1.0.6 "v:<who>": survivor `who` (0 the player, 1.. a bot) is dead at once
                const int who_dies = atoi(put->name);
                if (who_dies <= bots.count()) (who_dies < 1 ? pl : bots.body(who_dies - 1)).life = player::Life::Dead;
                LOGI("play: survivor %d is dead", who_dies);
            }
            if (w == 'w') closets.hurry();  // the dead have waited long enough for the rescue closets
            if (w == 'a') {  // before the place where somebody waits, "a:<how far>", looking there
                float at[3];
                for (int b = -1; b < bots.count(); ++b) {
                    if (!bots.waits(b, at)) continue;
                    const float far = put->name[0] ? static_cast<float>(atof(put->name)) : 200.f;
                    float to[3] = {at[0], at[1], at[2]};
                    for (int i = 0; i < closets.count(); ++i) {
                        const rescue::Spot& s = closets.spot(i);
                        if (s.pos[0] != at[0] || s.pos[1] != at[1]) continue;
                        const float yr = s.yaw * 3.14159265f / 180.f;
                        to[0] += cosf(yr) * far, to[1] += sinf(yr) * far, to[2] += 4.f;
                    }
                    move::spawn(pl.mv, to, collision, pl.mp);
                    pl.yaw = atan2f(at[1] - pl.mv.pos[1], at[0] - pl.mv.pos[0]) * 57.29578f;
                    LOGI("play: %.0f before the closet where %s waits, at (%.0f %.0f %.0f)", far, b < 0 ? "the player" : bots.name(b), pl.mv.pos[0], pl.mv.pos[1], pl.mv.pos[2]);
                    break;
                }
            }
            if (w == 'l') pl.incap_count = pl.tune.max_incapacitated_count;
            if (w == 'h') {
                pl.incap_count = 0;
                pl.health = 100;
                script_event("heal_success", "userid", 1, "subject", 1);
            }
            if (w == 'd') {
                dmg::Info hit;
                hit.amount = 1000.f;
                player::take_damage(pl, hit);
                pl.pitch = 55.f;  // the ground before it, where the blood goes
            }
            if ((w == 'o' || w == 'm') && bots.count()) {  // a teammate goes down (o), is covered in bile (m)
                player::Player& mate = bots.body(0);
                dmg::Info hit;
                hit.amount = 1000.f;
                if (w == 'o') player::take_damage(mate, hit);
                else chars.put_bile(0);
                memcpy(p_look, mate.mv.pos, sizeof p_look);
                p_look[2] += 24.f;
                p_looks = true;
                LOGI("play: %s %s at (%.0f %.0f %.0f)", bots.name(0), w == 'o' ? "goes down" : "is covered in bile", p_look[0], p_look[1], p_look[2]);
            }
            // The nearest cabinet opened (c), fuel barrel blown up (e) or dead body (r), from a clear place by it;
            // the nearest button to hold down (t), held until it is done.
            if (w == 'c' || w == 'e' || w == 'r' || w == 't' || w == 'p') {
                int pick = -1;
                float best = 1e18f, at[3] = {0, 0, 0};
                if (w == 'r') pick = map_bodies.nearest(pl.mv.pos, at);
                const bool named = w == 't' && put->name[0];
                for (uint32_t x = 0; x < ents.count() && w == 't'; ++x) {
                    const int xe = static_cast<int>(x);
                    if (!ents.alive(xe) || ents.model_of(xe) < 0) continue;
                    if (named ? put->name[0] == '@' ? xe != atoi(put->name + 1) : ents.value(xe, "targetname") != put->name : !ents.is_class(xe, "func_button_timed")) continue;
                    float lo[3], hi[3];
                    collision.model_bounds(static_cast<uint32_t>(ents.model_of(xe)), lo, hi);
                    const float o[3] = {(lo[0] + hi[0]) * 0.5f, (lo[1] + hi[1]) * 0.5f, (lo[2] + hi[2]) * 0.5f};
                    const float d = (o[0] - pl.mv.pos[0]) * (o[0] - pl.mv.pos[0]) + (o[1] - pl.mv.pos[1]) * (o[1] - pl.mv.pos[1]);
                    if (d < best) best = d, pick = xe, memcpy(at, o, sizeof at);
                }
                if (w == 'p' && !use_targets.empty()) ents.position(pick = use_targets[0].entity, at);
                for (uint32_t x = 0; x < ents.count() && w != 'r' && w != 't' && w != 'p'; ++x) {
                    const int xe = static_cast<int>(x);
                    if (!ents.alive(xe) || !ents.is_class(xe, w == 'c' ? "prop_health_cabinet" : "prop_fuel_barrel")) continue;
                    float o[3];
                    ents.position(xe, o);
                    const float d = (o[0] - pl.mv.pos[0]) * (o[0] - pl.mv.pos[0]) + (o[1] - pl.mv.pos[1]) * (o[1] - pl.mv.pos[1]);
                    if (d < best) best = d, pick = xe, memcpy(at, o, sizeof at);
                }
                if (pick >= 0) {
                    float ang[2] = {0, 0};
                    sscanf(ents.value(pick, "angles").c_str(), "%f %f", &ang[0], &ang[1]);
                    const float far = w == 'c' || w == 't' || w == 'p' ? 60.f : w == 'r' ? 110.f : 300.f;
                    bool near_it = false;  // v0.67.0 who can reach the button from where they stand stays (in a lift)
                    if (w == 't') {
                        const float e[3] = {pl.mv.pos[0], pl.mv.pos[1], pl.mv.pos[2] + player::eye_height(pl)}, none[3] = {0, 0, 0};
                        const float d[3] = {at[0] - e[0], at[1] - e[1], at[2] - e[2]}, flat = sqrtf(d[0] * d[0] + d[1] * d[1]);
                        coll::Trace t;
                        collision.trace(e, at, none, none, vmapfmt::MASK_SOLID, &t);
                        if (flat * flat + d[2] * d[2] < 80.f * 80.f && (t.fraction >= 1.f || ents.model_entity(t.model) == pick)) {
                            near_it = true;
                            pl.yaw = atan2f(d[1], d[0]) * 180.f / 3.14159265f;
                            pl.pitch = -atan2f(d[2], flat) * 180.f / 3.14159265f;
                        }
                    }
                    for (int k = 0; k < 32 && !near_it; ++k) {  // v0.66.3 first where the map's ways lead, then anywhere
                        const float yr = (ang[1] + 22.5f * static_cast<float>(k)) * 3.14159265f / 180.f, zero[3] = {0, 0, 0};
                        const float to[3] = {at[0] + cosf(yr) * far, at[1] + sinf(yr) * far, at[2]};
                        coll::Trace t, f;
                        collision.trace(to, at, zero, zero, vmapfmt::MASK_SOLID, &t);
                        if (t.start_solid || (t.fraction < 1.f && ents.model_entity(t.model) != pick)) continue;
                        const float down[3] = {to[0], to[1], to[2] - 200.f};
                        collision.trace(to, down, zero, zero, vmapfmt::MASK_PLAYERSOLID, &f);
                        if (f.fraction >= 1.f) continue;
                        static navm::Path p_way;
                        if (k < 16 && (map.nav.find_area(f.end, 20.f) < 0 || !map.nav.find_path(pl.mv.pos, f.end, 18.f, 16.f, &p_way, 57.f, true))) continue;
                        f.end[2] += 1.f;
                        move::spawn(pl.mv, f.end, collision, pl.mp);
                        pl.yaw = yr * 180.f / 3.14159265f + 180.f;
                        pl.pitch = -atan2f(at[2] - (f.end[2] + player::eye_height(pl)), far) * 180.f / 3.14159265f;
                        break;
                    }
                    if (w == 'c') ents.use_entity(pick, pl.mv.pos);
                    else if (w == 'e') ents.damage(pick, 25.f, ent::System::kDmgBullet, pl.mv.pos);
                    if (w == 't') {
                        if (!named) ents.post(ents.value(pick, "targetname").c_str(), "Unlock", "", 0);
                        play.hold_use(static_cast<float>(atof(ents.value(pick, "use_time").c_str())) + 0.5f);
                    }
                    memcpy(p_look, at, sizeof p_look);
                    p_looks = true;
                    LOGI("play: %s %d at (%.0f %.0f %.0f) from (%.0f %.0f %.0f)", w == 'c' ? "cabinet" : w == 'r' ? "body" : w == 't' ? "button" : "barrel", pick, at[0], at[1], at[2], pl.mv.pos[0],
                         pl.mv.pos[1], pl.mv.pos[2]);
                }
            }
            LOGI("play: put the player in state %c: %s", w, player::life_name(pl.life));
        }
        const bool start_select = kTestDisplay && (in.held & SCE_CTRL_START) && (in.held & SCE_CTRL_SELECT);
        if (start_select) {
            LOGI("exit requested (START+SELECT) after %llu frames", static_cast<unsigned long long>(frames));
            break;
        }
        // v0.59.0: the menus' multiplayer (app/multiplayer.h) and the on-screen keyboard.
        static bool s_mp_named = false;
        if (!s_mp_named) {
            s_mp_named = true;
            s_mp.set_identity(kPlaysWith, plat::user_name());
            s_mp.set_data_dir(kDataDir);  // v0.67.0
            for (int i = 0; i < maps.count; ++i) s_mp.add_map(maps.names[i]);  // v1.0.0
            s_mp.set_most([](const char* mode) {  // v1.0.6
                const modes::Mode* md = mode_table.find(mode);
                return md ? md->maxplayers : 0;
            });
        }
        const double mp_now = static_cast<double>(plat::now_us()) / 1e6;
        auto save_settings = [&]() {
            const std::string set = std::string(ui.lock30() ? "fps 30\n" : "fps 60\n") + (!s_invites ? "invites off\n" : s_invites_proven ? "invites on\n" : "invites starting\n") +
                                    (ui.voice_on() ? "voice on\n" : "voice off\n");
            if (!plat::write_file(kSettings, set.data(), set.size())) LOGI("settings: could not write %s", kSettings);
        };
        static bool s_typing_friend = false;  // v1.0.3
        if (plat::text_input_active()) {
            std::string typed;
            const int r = plat::text_input_poll(&typed);
            if (r == 1 && s_typing_friend) {
                if (!s_mp.invite(typed, mp_now)) ui.notify();
            } else if (r == 1) {
                ui.lobby = menu::LobbyView();
                if (s_mp.join_address(typed.c_str(), mp_now)) ui.open_lobby();
                else ui.notify();
            }
            in = plat::InputState();  // the dialog has the pad
        }
        laps.lap("menus");  // v0.62.6 (was part of pre-ents)
        if (s_mp.active()) s_mp.update(mp_now, &ui);
        {  // v1.1.0 whether the infected can be chosen in that lobby
            const char* const lm = ui.lobby.mode.c_str();
            ui.lobby.sides = mode_table.size() > 0 && (mode_table.is_versus(lm) || mode_table.is_scavenge(lm) || mode_table.player_controlled_zombies(lm));
        }
        // v1.0.3 invites: waited for in the menus and while playing alone, once the player has said yes to going online.
        // The answer is kept: their friends can reach them as soon as the game runs.
        if (ui.answer() >= 0 && s_invites != (ui.answer() == 1)) {
            s_invites = !s_invites;
            save_settings();
            LOGI("settings: friends can%s invite this player", s_invites ? "" : "not");
        }
        // v1.0.4 not in the menu's first three seconds: its picture, video and music come first.
        static const double s_menu_since = mp_now;
        const bool invites = s_invites && mp_now - s_menu_since > 3.0;
        if (invites && !s_invites_proven) {
            static double s_since = 0;
            if (s_since <= 0) s_since = mp_now, save_settings();
            else if (mp_now - s_since > 5.0) s_invites_proven = true, save_settings();
        }
        s_mp.listen(invites, map.ok, mp_now);
        s_mp.show_invite(mp_now, &ui);
        static uint32_t s_noted = 0;
        static double s_note_until = 0;
        if (map.ok && !ui.active() && ui.invite.on && s_noted != ui.invite.id) {
            s_noted = ui.invite.id;
            s_note_until = mp_now + 8.0;
        }
        invite_note = map.ok && !ui.active() && ui.invite.on && mp_now < s_note_until;
        {  // v0.61.0 a client: the host started the game (its map comes as a game message)
            net::Start st;
            int c = 0;
            if (s_mp.take_start(&st, &c)) {
                s_net_character = c;
                s_net_mode = st.mode;  // v0.62.1 the host's mode, for its maps
                ui.set_difficulty(st.difficulty);  // v1.0.0 and its difficulty, not the one last chosen on this Vita
                s_net.begin_client(s_mp.client_session(), net_hooks);
                ents.set_follower(true);
                chars.set_puppet(true);
                pickups.set_follower(true);
            }
        }
        for (mp::Multiplayer::Guest g; s_mp.take_guest(&g);) {  // v1.0.6 people come and go while the game is on
            if (!s_net.active()) continue;
            game_feed.notice(g.came ? "#Cstrike_TitlesTXT_Game_connected" : "#Cstrike_TitlesTXT_Game_disconnected", g.name.c_str());
            if (!g.came && s_net.host()) {  // v1.1.0 their infected goes on by itself
                rounds.seat(g.slot, false);
                s_pz.set_player(g.slot, false);
            }
            if (!g.came || !s_net.host()) continue;
            if (rounds.on()) {
                rounds.seat_late(g.slot);
                s_net.set_infected(g.slot, rounds.infected(g.slot));
                s_pz.set_player(g.slot, rounds.infected(g.slot));
            }
            const char* const* who = survivor_set == 1 ? kWhoL4D1 : kWhoL4D2;
            bool there[4] = {}, alive[4] = {};
            for (int c = 0; c < 4; ++c)
                for (int b = 0; b < bots.count(); ++b)
                    if (!strcasecmp(who[c], bots.name(b))) there[c] = true, alive[c] = bots.body(b).life != player::Life::Dead;
            const int c = s_mp.seat(g.slot, there, alive);
            if (c >= 0) s_net.join(g.slot, c, map.ok && transition_map.empty() && !crawl.active());
            else LOGI("net game: no survivor is left for %s", g.name.c_str());
        }
        if (s_net.active()) {  // v0.61.0 the game's messages, in and out
            if (map.ok) stash();  // v1.0.6 the others hear what is in the hands
            if (!s_mp.active()) {
                s_net.end();
            } else {
                demo::NetGame::World nw;
                nw.ents = &ents;
                nw.crowd = &chars;
                nw.bots = &bots;
                nw.self = &pl;
                nw.self_inv = &inv;
                nw.catalog = &catalog;
                nw.stats = &campaign_stats;
                nw.self_name = pl_absent ? "" : survivor_name.c_str();
                nw.who = survivor_set == 1 ? kWhoL4D1 : kWhoL4D2;
                nw.pickups = pickups_ok ? &pickups : nullptr;
                nw.data_dir = kDataDir;
                nw.physics = &physics;  // v1.1.0
                nw.self_action = self_action;
                nw.self_laser = wstate.laser && inv.active() == items::kPrimary;
                nw.self_upgrade = static_cast<uint8_t>(inv.active() == items::kPrimary && wstate.upgrade_left > 0 ? wstate.upgrade : 0);  // v1.1.0
                nw.chapter = [&](const char* who, int32_t out[net::kNetChapterStats]) {  // v0.62.8
                    static_assert(net::kNetChapterStats == ends::kChapterStats, "the panel's numbers");
                    for (int r = pl_absent ? 0 : -1; r < bots.count(); ++r)
                        if (strcmp(r < 0 ? survivor_name.c_str() : bots.name(r), who) == 0) chapter_numbers(r, out);
                };
                s_net.set_world(nw);
                ents.set_follower(s_net.client());
                ents.set_record(s_net.host());
                chars.set_puppet(s_net.client());
                pickups.set_follower(s_net.client());
                pickups.set_record(s_net.host());
                s_net.update(mp_now, 0.f);
                if (map.ok && ui.screen() == menu::Screen::Lobby) ui.close();  // the game is on
            }
        }
        {  // v1.0.6 voice chat (app/voice_chat.h): in the lobby and in the game
            using Speak = demo::VoiceChat::Speak;
            const bool lobby = ui.screen() == menu::Screen::Lobby && ui.lobby.state == menu::LobbyView::State::In;
            if (in.pressed & btn::kSpeak) speak_since = mp_now;
            const bool held = (in.held & btn::kSpeak) && !(in.held & SCE_CTRL_SELECT) && mp_now - speak_since >= kSpeakAfter;
            const bool game = s_net.active() && map.ok;
            s_voice.set_on(ui.voice_on());
            // v1.0.7 the microphone opened in the lobby stays open in the game, and the options can open it there.
            s_voice.update(mp_now, s_mp, (lobby || game) && held ? Speak::Held : ui.voice_open() ? Speak::Open : Speak::No);
            if (!s_voice.possible()) ui.close_voice();  // nobody is there: whoever comes next is not listened in on
            ui.lobby.voice_ready = s_voice.possible();
            ui.lobby.voice_off = !s_voice.on();
            ui.lobby.voice_failed = s_voice.microphone_failed();
            for (int k = 0; k < net::kMaxPlayers; ++k) {
                ui.lobby.players[k].speaks = s_voice.speaks(k);
                ui.lobby.players[k].muted = s_voice.muted(ui.lobby.players[k].name);
            }
        }
        {  // v0.62.8 the players' PSN names, shown for their survivors
            const char* const* who = survivor_set == 1 ? kWhoL4D1 : kWhoL4D2;
            for (int c = 0; c < 4; ++c) demo::set_player_name(c, who[c], plays_survivor(c));
        }
        {   // v1.0.6 who comes into a game that is on has the loading picture until their survivor is theirs.
            static bool behind = false;
            if (map.ok && s_net.catching_up()) {
                behind = true;
                show_poster(round_map.c_str(), 1.f);
                if (snd_ok) sounds.update(mp_now);
                ++frames;
                continue;
            }
            if (behind) hide_poster();
            behind = false;
        }
        laps.lap("net");  // v0.62.6 the multiplayer's messages, in and out
        // v0.67.0 where nobody presses a button for a while: with others, in a cutscene, between chapters, dead.
        if (s_mp.active() || (map.ok && !ui.active() && (intro.held || intro.active() || escape_held || crawl.active() || !transition_map.empty() || pl.life == player::Life::Dead)))
            plat::stay_awake();
        if (!s_net.active()) {  // v0.62.0 alone: every system is its own again
            ents.set_follower(false);
            ents.set_record(false);
            chars.set_puppet(false);
            pickups.set_follower(false);
            pickups.set_record(false);
        }
        if (net::adhoc_dialog_active()) in = plat::InputState();  // v0.59.2: the dialog has the pad
        // The menus (menu.h) take the pad while open; START in a game opens the pause menu.
        if (ui.active() && !plat::text_input_active()) {
            menu::Input mi;
            mi.up = (in.pressed & SCE_CTRL_UP) != 0;
            mi.down = (in.pressed & SCE_CTRL_DOWN) != 0;
            mi.left = (in.pressed & SCE_CTRL_LEFT) != 0;
            mi.right = (in.pressed & SCE_CTRL_RIGHT) != 0;
            mi.confirm = (in.pressed & SCE_CTRL_CROSS) != 0;
            mi.back = (in.pressed & SCE_CTRL_CIRCLE) != 0;
            mi.start = (in.pressed & SCE_CTRL_START) && !(in.held & SCE_CTRL_SELECT);
            const menu::Action act = ui.update(mi, dt_ms > 0 && dt_ms < 100 ? dt_ms / 1000.f : kSlowStep);
            if (const char* uw = menu::ui_sound_wave(ui.ui_sound())) play_at(uw, -1, nullptr);
            if (act == menu::Action::Quit) {
                LOGI("exit requested (menu)");
                break;
            }
            if (act == menu::Action::StartMap) {
                char mname[64];
                snprintf(mname, sizeof mname, "%s", ui.start_map());
                for (int i = 0; i < maps.count; ++i)
                    if (strcmp(maps.names[i], mname) == 0) map_idx = i;
                LOGI("menu: %s %s (difficulty %d, character %d)", ui.game_mode(), mname, ui.difficulty(), ui.character());
                // v0.60.0 a new campaign: its statistics start here.
                chars.reset_tallies();
                campaign_stats.reset();
                handed = Handed();  // v1.0.6
        talkers.campaign_roll(static_cast<uint32_t>(plat::now_us()));  // v0.63.0
                pl.damage_taken = 0;
                for (int b = 0; b < bots.count(); ++b) bots.body(b).damage_taken = 0;
                apply_mode(ui.game_mode());  // v0.56.0
                new_rounds(mname);           // v1.1.0
                for (int k = 0; k < net::kMaxPlayers; ++k) rounds.set_team(k, ui.character() == menu::kInfectedCharacter ? 1 : 0);
                enter_map(mname);
                if (!map.ok) ui.open(menu::Screen::Main);
            }
            const bool goes = act == menu::Action::InviteJoin;  // v1.0.3 from a game or a lobby to another one
            if (act == menu::Action::ExitToMain || (goes && map.ok)) {
                leave_map();
                if (s_net.active()) {  // v0.61.0 leaving the game leaves the lobby too
                    s_net.end();
                    s_mp.leave(mp_now);
                }
                ents.set_follower(false);  // v0.62.0 alone again
                ents.set_record(false);
                chars.set_puppet(false);
                pickups.set_follower(false);
                pickups.set_record(false);
            }
            if (act == menu::Action::FrameRate) {  // v0.67.0
                save_settings();
                LOGI("settings: frame rate %s", ui.lock30() ? "locked at 30" : "up to 60");
            }
            if (act == menu::Action::VoiceChat) {  // v1.0.6
                save_settings();
                LOGI("settings: voice chat %s", ui.voice_on() ? "on" : "off");
            }
            // v0.59.0 multiplayer.
            switch (act) {
                case menu::Action::Browse:
                    ui.games.clear();
                    ui.none_found = false;
                    s_mp.browse(ui.browse_access(), ui.online(), mp_now);
                    break;
                case menu::Action::QuickMatch:  // v0.67.0
                    ui.lobby = menu::LobbyView();
                    if (!s_mp.quick_match(ui, mp_now)) {
                        ui.lobby.state = menu::LobbyView::State::Failed;
                        ui.lobby.failure = "#L4D360UI_WaitScreen_SystemLinkFailed";
                    }
                    break;
                case menu::Action::LobbyKick: s_mp.kick(ui.kick_slot(), mp_now); break;
                case menu::Action::LobbyMute: s_voice.mute(ui.mute_name(), !s_voice.muted(ui.mute_name())); break;  // v1.0.6
                case menu::Action::LobbySettings: s_mp.change_settings(ui); break;  // v1.0.0
                case menu::Action::LobbyAccess: s_mp.change_access(ui, mp_now); break;
                case menu::Action::CreateLobby:
                    ui.lobby = menu::LobbyView();
                    if (!s_mp.host(ui, mp_now)) {
                        ui.lobby.state = menu::LobbyView::State::Failed;
                        ui.lobby.failure = "#L4D360UI_WaitScreen_SystemLinkFailed";
                    }
                    break;
                case menu::Action::Join:
                    ui.lobby = menu::LobbyView();
                    if (!s_mp.join_found(ui.browse_game(), mp_now)) {
                        ui.lobby.state = menu::LobbyView::State::Failed;
                        ui.lobby.failure = "#L4D360UI_WaitScreen_SystemLinkFailed";
                    }
                    break;
                case menu::Action::JoinByAddress:
                    // [Ours] the dialog's title.
                    s_typing_friend = false;
                    if (!plat::text_input_open("Join by address (IP or IP:port)", "", 21, plat::TextInputType::Url)) ui.notify();
                    break;
                // v1.0.3 invites. [Ours] a PSN name has 16 characters at the most.
                case menu::Action::InviteType:
                    s_typing_friend = true;
                    if (!ui.online() || !plat::text_input_open("Your friend's PSN name", "", 16, plat::TextInputType::Text)) ui.notify();
                    break;
                case menu::Action::InviteFriend:
                    if (!ui.online() || !s_mp.invite(ui.friend_name(), mp_now)) ui.notify();
                    break;
                case menu::Action::InviteForget: s_mp.forget(ui.friend_name()); break;
                case menu::Action::InviteLater: s_mp.refuse_invite(); break;
                case menu::Action::InviteJoin:
                    ui.lobby = menu::LobbyView();
                    if (!s_mp.join_invite(mp_now)) {
                        ui.lobby.state = menu::LobbyView::State::Failed;
                        ui.lobby.failure = "#L4D360UI_WaitScreen_SystemLinkFailed";
                    }
                    ui.open_lobby();
                    break;
                case menu::Action::LobbyChanged: s_mp.set_info(ui.character(), ui.ready()); break;
                case menu::Action::LobbyStart: {
                    // v0.61.0 the host starts the lobby's game.
                    net::Start st;
                    int hc = 0;
                    if (!s_mp.start_game(mp_now, &st, &hc, ui.lobby.sides)) {
                        ui.notify();
                        break;
                    }
                    int slot_char[net::kMaxPlayers];
                    for (int k = 0; k < net::kMaxPlayers; ++k) {
                        const net::LobbyPlayer& lp = s_mp.host_session()->lobby().players[k];
                        slot_char[k] = lp.present ? lp.character : -1;
                    }
                    s_net.begin_host(s_mp.host_session(), net_hooks, slot_char);
                    s_net_character = hc;
                    if (!net_start_game(st)) {
                        s_net.end();
                        ui.open(menu::Screen::Main);
                    }
                    break;
                }
                case menu::Action::LeaveLobby:
                    s_mp.leave(mp_now);
                    ui.net_line.clear();
                    break;
                default: break;
            }
            in = plat::InputState();
        } else if (map.ok && (in.pressed & SCE_CTRL_START) && !(in.held & SCE_CTRL_SELECT) && !benching) {
            if (!s_mp.active()) ui.lobby = menu::LobbyView();  // v1.0.6 there is nobody to invite into
            ui.open(menu::Screen::Pause);
            in = plat::InputState();
        }
        // v0.60.0 the end screens have the pad: [Bin] the players stop for the stats panel; the
        // crawl takes the vote to skip (CROSS, the 360's A).
        crawl_skip = crawl.active() && (in.pressed & SCE_CTRL_CROSS);
        // v0.62.0 together: CROSS is this Vita's vote; [Bin] COuttroStats ends the outro when
        // every player has voted (the host counts; a client takes the host's word).
        if (s_net.active() && crawl.active()) {
            if (crawl_skip) s_net.vote_skip();
            crawl_skip = s_net.skip_now();
        }
        if (map.ok && (!transition_map.empty() || crawl.active())) in = plat::InputState();
        // v0.61.0 held on the host (a special's pin, a throw): it moves this survivor.
        // v1.0.7 But who looks around while a Hunter is on them, or opens the menu, may: once this Vita knows what has them, the
        // same rules hold them as on the host (below). A host from before 1.0.7 does not say it.
        if (map.ok && s_net.self_held() && !chars.pin_of(-1, nullptr) && player::controlled(pl)) in = plat::InputState();
        // v0.51.6 [Bin] engine.dll's main menu music: "*#music/l4d2/l4d2_c%d_pc.mp3", where %d is
        // the menu background's number, 1..5 (the -background option, else a number taken from
        // the clock, mod 5, plus 1; chosen once). [Ours] it plays the same track's .wav (the
        // console files beside it, l4d2_c%d.wav), as our bank holds no MP3.
        // v1.0.1 [Bin gameui.dll 0x1000a810, 0x1000a120] whenever the menu's background is drawn and the track is not
        // to be heard it begins again, at volume 0.15 (0x10162008). It stops where a level begins to load.
        {
            static int menu_bg = 0;
            static bool menu_music_none = false;  // not in the bank
            if (!menu_bg) menu_bg = plat::menu_background_number();  // v0.59.2: the video's number too
            if (map.ok) {
                menu_music = 0;
            } else if (snd_ok && !menu_music_none && (menu_music > 0 ? !sounds.playing(menu_music) : ui.screen() == menu::Screen::Main)) {
                char mw[48];
                snprintf(mw, sizeof mw, "music/l4d2/l4d2_c%d.wav", menu_bg);
                snd::PlayParams mp;
                mp.volume = 0.15f;
                mp.exact_volume = true;
                menu_music = sounds.play(mw, mp);
                menu_music_none = menu_music <= 0;
                LOGI("menu: music %s (%s)", mw, menu_music > 0 ? "playing" : "not in the sound bank");
            }
        }
        // v0.62.8: a joined player goes on when the host says so (its Map message; before, both
        // the wait and the message loaded the map).
        if (!transition_map.empty() && (!map.ok || (transition_t >= kTransitionFade && !(s_net.client() && transition_map[0] != '*')))) {
            const std::string next = transition_map;
            transition_map.clear();
            chapter_changed = true;  // v0.66.0
            if (map.ok) {
                int idx = -1;
                for (int i = 0; i < maps.count; ++i)
                    if (strcasecmp(maps.names[i], next.c_str()) == 0) idx = i;
                // What lies in the saferoom, the team and what it carries go along (v1.0.6 game/handover.h).
                if (idx >= 0) transition_load_begin();  // v0.62.8
                Handed h = hand_on(next.c_str());
                leave_map();
                if (idx >= 0) {
                    map_idx = idx;
                    if (rounds.kind() == net::RoundKind::Versus) h = Handed();  // v1.1.0 [Obs] every half begins with a pistol and full health
                    handed = std::move(h);
                    handed.map = maps.names[idx];
                    if (!s_net.client()) rounds.next_chapter(versus_points(maps.names[idx]));  // v1.1.0
                    enter_map(maps.names[idx]);
                } else {
                    LOGI("next map %s is not on the memory card", next.c_str());
                }
                transition_load_end();
                if (!map.ok) {
                    LOGI("next chapter %s did not load (%s): back to the main menu", next.c_str(), map.status);
                    ui.open(menu::Screen::Main);
                }
            }
        }
        // v0.59.2: the background video plays only behind the main menu (no map).
        if (!(ui.active() && !map.ok) && plat::menu_video_is_open()) plat::menu_video_close();
        // The main menu (no map): its own frame.
        if (ui.active() && !map.ok) {
            static bool s_video_tried = false;
            if (!plat::menu_video_is_open() && !s_video_tried) {
                char vp[128];
                snprintf(vp, sizeof vp, "%s/media/l4d2_background%02d.mp4", kDataDir, plat::menu_background_number());
                s_video_tried = !plat::menu_video_open(vp);  // a missing video is not retried
            }
            ui_art.video = plat::menu_video_frame();
            ui_art.time = static_cast<double>(plat::now_us()) / 1e6;
            glViewport(0, 0, kScreenW, kScreenH);
            glClearColor(0.f, 0.f, 0.f, 1.f);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
            if (snd_ok) sounds.update(static_cast<double>(plat::now_us()) / 1e6);
            menu::draw(ui, ui_strings, ui_art, kScreenW, kScreenH, false);
            // v0.59.0: the keyboard; v0.59.2: the ad hoc link's dialog.
            if (bench_shot) take_shot();  // v0.67.0
            vglSwapBuffers(plat::text_input_active() || net::adhoc_dialog_active() ? GL_TRUE : GL_FALSE);
            ++frames;
            continue;
        }
        if ((in.held & SCE_CTRL_SELECT) && (in.pressed & ~SCE_CTRL_SELECT)) select_chord = true;
        // v1.1.0 Held, BACK shows the score table; in a test build a short press still changes the test display.
        static float s_select_for = 0;
        s_select_for = in.held & SCE_CTRL_SELECT ? s_select_for + dt_ms * 0.001f : 0.f;
        if (kTestDisplay && s_select_for > 0.3f) select_chord = true;
        if (kTestDisplay && (in.released & SCE_CTRL_SELECT) && !(in.held & SCE_CTRL_START)) {
            if (!select_chord) test_text = (test_text + 1) % 3;
            select_chord = false;
        }
        const bool testing = kTestDisplay && test_text > 0 && !s_net.client();  // v0.67.0
        const bool test_key = testing && (in.held & SCE_CTRL_SELECT);
        if (keys.board > 0) keys.board -= dt_ms * 0.001f;
        const bool score_open = ((!testing && s_select_for > (kTestDisplay ? 0.3f : 0.f)) || keys.board > 0) && !(in.held & SCE_CTRL_START) && !rounds.board_up() && !intro.active() && outro_camera < 0;
        if ((in.pressed & SCE_CTRL_DOWN) && test_key) {  // task 16b-2: PVS on/off (A/B)
            world.tweaks().pvs = !world.tweaks().pvs;
            LOGI("pvs -> %s", world.tweaks().pvs ? "on" : "off");
        } else if ((in.pressed & SCE_CTRL_RIGHT) && test_key) {  // TEXTURED, TEXTURED without fog, MATERIAL, NORMALS, CHUNKS (d-pad down crouches now)
            select_chord = true;
            bool& fog = world.tweaks().fog;
            if (shade == render::ShadeMode::Textured && fog) fog = false;
            else {
                fog = true;
                shade = static_cast<render::ShadeMode>((static_cast<int>(shade) + 1) % static_cast<int>(render::ShadeMode::Count));
            }
            LOGI("shade -> %s%s", render::shade_mode_name(shade), shade == render::ShadeMode::Textured && !fog ? " (no fog)" : "");
        }
        // Use while walking and alive; the round again when dead or flying. SELECT+CIRCLE: the round again (a test key).
        bool use_pressed = false;
        // v0.61.0 together: only the host starts the round over (its players load it again); a
        // client's survivor is the host's to bring back.
        auto round_again = [&]() {
            if (s_net.client()) return;
            s_round_seed = static_cast<uint32_t>(plat::now_us()) | 1u;
            take_sides();  // v1.1.0
            if (s_net.host() && map.ok && map_idx >= 0 && map_idx < maps.count) {
                s_net.host_map(maps.names[map_idx], false, handed.map == round_map, s_round_seed, static_cast<double>(plat::now_us()) / 1e6);
                s_mp.now_on(maps.names[map_idx]);  // v1.0.6
            }
            respawn();
        };
        const int who = kTestDisplay && map.ok ? keys.take_loss() : 0;
        if (who == 7) {  // v1.0.4
            int n = 0;
            for (int b = 0; b < bots.count(); ++b)
                if (bots.control(b) == SurvivorBots::Control::Remote) bots.body(b).life = player::Life::Dead, ++n;
            LOGI("keys: %d who joined dead", n);
        } else if (who == 8 && !s_net.client()) {  // v1.1.0
            net::RoundAskMsg ask;
            ask.team = static_cast<uint8_t>(1 - rounds.team_of(0));
            rounds.asked(0, ask);
            LOGI("keys: this player is in team %d now", ask.team);
            lost_round_over = true;
        } else if (who >= 4 && !s_net.client()) {  // v1.0.3
            int n = 0;
            if (who == 5) {
                static const char* const kNames[] = {"smoker", "boomer", "hunter", "spitter", "jockey", "charger"};
                for (int k = 0; k < 6; ++k) {
                    const float yr = (pl.yaw + 50.f - 20.f * static_cast<float>(k)) * 3.14159265f / 180.f;
                    float at[3] = {pl.mv.pos[0] + 220.f * cosf(yr), pl.mv.pos[1] + 220.f * sinf(yr), pl.mv.pos[2] + 8.f};
                    const float up[3] = {at[0], at[1], at[2] + 64.f}, down[3] = {at[0], at[1], at[2] - 128.f};  // on a slope: on its floor
                    const float lo[3] = {-16, -16, 0}, hi[3] = {16, 16, 4};
                    coll::Trace tr;
                    collision.trace(up, down, lo, hi, vmapfmt::MASK_SOLID, &tr);
                    if (!tr.start_solid && tr.fraction < 1.f) at[2] = tr.end[2] + 1.f;
                    n += chars.spawn_named(kNames[k], at, pl.yaw + 180.f) != 0;
                }
            } else {
                static demo::InfectedCrowd::NetAgent a[demo::kMaxAgents];
                bool had[demo::kMaxAgents] = {};
                uint32_t before[demo::kMaxAgents];
                const int b = chars.export_net(a, demo::kMaxAgents);
                for (int k = 0; k < b; ++k) before[k] = a[k].uid;
                n = chars.spawn_group(collision, pl.mv.pos, pl.yaw, 4);
                const int c = who == 4 ? chars.export_net(a, demo::kMaxAgents) : 0;
                for (int k = 0; k < c; ++k) {
                    for (int j = 0; j < b; ++j) had[k] |= before[j] == a[k].uid;
                    if (!had[k]) chars.damage_uid(a[k].uid, 1000.f, false, pl.mv.pos, 0);
                }
                int whom = 0;  // "mob": they go for the first who joined, else for this player
                for (int b2 = bots.count(); b2-- > 0;)
                    if (bots.control(b2) != SurvivorBots::Control::Brain) whom = b2 + 1;
                if (who == 6) chars.alert_within(pl.mv.pos, 1000.f, whom);
            }
            LOGI("keys: %d %s", n, who == 4 ? "bodies" : who == 5 ? "specials" : "infected");
        } else if (who && who < 4) {
            pl.life = player::Life::Dead;
            for (int b = 0; b < bots.count(); ++b)
                if (who == 2 || (who == 3 && bots.control(b) != SurvivorBots::Control::Brain)) bots.body(b).life = player::Life::Dead;
            LOGI("keys: %s dead", who == 2 ? "the team is" : who == 3 ? "every person is" : "this player is");
        }
        if (kTestDisplay && keys.heal)
            for (int b = 0; b < bots.count(); ++b)
                if (bots.body(b).life == player::Life::Alive) bots.body(b).health = 100;
        if (const int h = kTestDisplay && map.ok ? keys.take_hatch() : 0)  // v1.1.0 (everybody's ghosts)
            for (int s = 0; s < net::kMaxPlayers; ++s) s_pz.hatch(s, static_cast<special::Class>(h));
        if (lost_round_over) {
            lost_round_over = false;
            if (walk && map.ok) {
                if (cvar::get_bool("sv_permawipe", false) && transition_map.empty()) {  // v1.0.6 [Bin] 0x102618e0 Iron Man: that was it
                    LOGI("the team is lost for good: %s", game_mode.c_str());
                    transition_map = "*campaign over*";
                    transition_t = 0;
                } else {
                    fade::clear(screen_fade);  // before the round's start sets the map's own fades
                    round_again();
                }
            }
        } else if ((in.pressed & SCE_CTRL_CIRCLE) && test_key) {
            round_again();
        } else if ((in.pressed & btn::kUse) && !(in.held & SCE_CTRL_SELECT) && walk && pl.life != player::Life::Dead) {
            use_pressed = true;  // v1.0.1 the dead don't start the round again: it does so itself when it is lost
        }
        if (walk && map.ok && (in.pressed & SCE_CTRL_SQUARE) && test_key) {
            const int made = chars.spawn_group(collision, player.pos, cam.yaw_deg, 4);
            LOGI("infected: spawned %d, %d total", made, chars.count());
        }
        if ((in.pressed & SCE_CTRL_RTRIGGER) && test_key && !gb.active() && !pcap.active()) {
            gb.start();
            LOGI("gpu breakdown: started (%d frames)", GpuBreakdown::kConfigs * GpuBreakdown::kRounds);
        }
        // 0.55.6: SELECT+the lower left corner (v1.0.0): the old way against the new (BeforeAfterCapture).
        // v1.0.6 [Data] the 360's left stick click: "vocalize smartlook"; and which way the player means to go.
        // With other players in the game the button is also the one to talk to them with (app/voice_chat.h), while it is held:
        // the survivor speaks when it was let go before that.
        if (!s_net.active() ? (in.pressed & btn::kSpeak) != 0 : (in.released & btn::kSpeak) && mp_now - speak_since < kSpeakAfter)
            if (!test_key && walk && map.ok && !ui.active()) smart.pressed = true;
        smart.moves = walk && (fabsf(in.lx) > 0.2f || fabsf(in.ly) > 0.2f);
        smart.back = in.ly > 0.2f && in.ly > fabsf(in.lx);
        if ((in.pressed & btn::kSpeak) && test_key) {
            if (!map.ok || ui.active() || pcap.active() || gb.active()) {
                LOGI("before/after capture: only in a map, unpaused, with nothing else measuring");
            } else if (flashlight_on && !world.flash_same_pass()) {
                LOGI("flashlight capture: the same-pass flashlight programs aren't available");
            } else {
                pcap.start(flashlight_on ? BeforeAfterCapture::kFlashlight : BeforeAfterCapture::kEffects);
            }
        }
        if (pcap.active() && !map.ok) pcap.finish();  // the map went away
        if (walk && (in.pressed & SCE_CTRL_CROSS) && test_key) {
            chars.clear();
            LOGI("infected: cleared");
        }
        if (walk && (in.pressed & SCE_CTRL_LEFT) && test_key) {  // director / basic spawner
            use_director = !use_director;
            LOGI("infected spawning -> %s", use_director ? "director" : "basic");
        }
        if ((in.pressed & SCE_CTRL_TRIANGLE) && (test_key || !walk)) {
            walk = !walk;
            if (walk) {  // drop in where the camera is
                const float feet[3] = {cam.pos.x, cam.pos.y, cam.pos.z - player::eye_height(pl)};
                move::spawn(pl.mv, feet, collision, pl.mp);  // keeps health
                pl.yaw = cam.yaw_deg;
                pl.pitch = cam.pitch_deg;
            }
            LOGI("mode -> %s", walk ? "walk" : "fly");
        }
        // SELECT+L toggles player clips.
        if (walk && (in.pressed & SCE_CTRL_LTRIGGER) && test_key) {
            clips = !clips;
            pl.mp.mask = clips ? vmapfmt::MASK_PLAYERSOLID : (vmapfmt::MASK_PLAYERSOLID & ~vmapfmt::CONTENTS_PLAYERCLIP);
            LOGI("player clips -> %s", clips ? "on" : "off");
        }
        // v0.51.1: D-pad up is the flashlight (impulse 100); SELECT + up switches vsync.
        if (walk && map.ok && !ui.active() && (in.pressed & btn::kFlashlight) && !(in.held & SCE_CTRL_SELECT) && pl.life != player::Life::Dead) {
            flashlight_on = !flashlight_on;
            play_at(flashlight_on ? "Player.FlashlightOn" : "Player.FlashlightOff", kSndPlayer, nullptr);  // [Data]
            LOGI("flashlight -> %s", flashlight_on ? "on" : "off");
        }
        if ((in.pressed & SCE_CTRL_UP) && test_key) {
            vsync = !vsync;
            vglWaitVblankStart(vsync ? GL_TRUE : GL_FALSE);
            LOGI("vsync -> %s", vsync ? "on" : "off");
        }

        // Paused: the world stands still (single player pauses [Ours]: no other players).
        // 0.55.6: a particle capture freezes the game as the pause menu does.
        // v0.62.0 together, the game goes on under the pause menu (as online in the game).
        const bool paused = (ui.active() && !(s_net.active() && map.ok)) || pcap.active();
        const float real_dt = paused ? 0.f : dt_ms > 0 && dt_ms < 100 ? dt_ms / 1000.f : kSlowStep;
        // v0.60.0 [Bin] func_timescale: the game runs at the time scale, blended on real time.
        // v0.61.0 the host holds the game until its players have the map loaded.
        const bool net_wait = s_net.waiting(static_cast<double>(plat::now_us()) / 1e6);
        const float dt = map.ok ? (net_wait ? 0.f : real_dt * time_scale.update(real_dt)) : real_dt;
        if (map.ok && !crawl.active()) campaign_stats.mission_time += real_dt;  // v0.60.0
        if (!map.ok) campaign_end_t = -1;
        if (campaign_end_t > 0 && map.ok) {
            campaign_end_t -= dt;
            if (campaign_end_t <= 0 && transition_map.empty()) {
                LOGI("campaign over: the rescue left; back to the main menu");
                transition_map = "*campaign over*";  // not a map: the fade, then the menu
                transition_t = 0;
            }
        }
        rcam::FlyInput fi;
        fi.look_x = in.rx;
        fi.look_y = in.ry;
        if (walk) {
            player::Input pin;
            pin.forward = -in.ly;
            pin.right = in.lx;
            pin.look_x = in.rx * sight.share();  // v1.0.6 [SDK] CHud::Think: as much slower as the view is narrower
            pin.look_y = in.ry * sight.share();
            pin.jump = (in.pressed & btn::kJump) && !(in.held & SCE_CTRL_SELECT);
            pin.jump_held = (in.held & btn::kJump) && !(in.held & SCE_CTRL_SELECT);  // v0.65.0
            pin.turn_around = (in.pressed & btn::kTurnAround) && pl.life != player::Life::Dead;  // v1.0.0
            spec_in = spectate::Input();
            if (pl_absent && map.ok) pl.life = player::Life::Dead;  // v1.1.0 (their own survivor is a bot's)
            const bool as_infected = pl_absent && s_pz.out();
            if (float turned = 0; as_infected && s_pz.take_turned(&turned)) pl.yaw = turned, pl.pitch = 0;
            if (kTestDisplay && test_look) pl.yaw = test_look_at[0], pl.pitch = test_look_at[1], pin.look_x = pin.look_y = 0;
            if (kTestDisplay && as_infected && keys.aiming(dt)) {
                float best = 1e30f;
                for (int b = 0; b < bots.count(); ++b) {
                    const player::Player& p = bots.body(b);
                    const float d[3] = {p.mv.pos[0] - pl.mv.pos[0], p.mv.pos[1] - pl.mv.pos[1], p.mv.pos[2] - pl.mv.pos[2]}, flat = sqrtf(d[0] * d[0] + d[1] * d[1]);
                    if (p.life == player::Life::Dead || !bots.shown(b) || flat + fabsf(d[2]) >= best) continue;
                    best = flat + fabsf(d[2]);
                    pl.yaw = atan2f(d[1], d[0]) * 57.29578f;
                    pl.pitch = -atan2f(d[2], fmaxf(flat, 1.f)) * 57.29578f;
                }
            }
            if (pl.life == player::Life::Dead && !as_infected) {  // v1.0.5 the stick turns the view, not the body
                const bool free_pad = !(in.held & SCE_CTRL_SELECT);
                spec_in.left = -in.rx * 150.f * dt;
                spec_in.down = in.ry * 110.f * dt;
                spec_in.next = free_pad && (in.pressed & btn::kFire);
                spec_in.previous = free_pad && (in.pressed & btn::kShove);
                spec_in.mode = free_pad && (in.pressed & btn::kJump);
                pin.look_x = pin.look_y = 0;
            }
            if (intro.held || intro.active() || escape_held) {  // v0.47: held in place for the intro (v0.60.0 and the escape)
                pin.forward = pin.right = pin.look_x = pin.look_y = 0;
                pin.jump = pin.turn_around = false;
            }
            // v1.0.0 [Data] "toggle_duck": pressed, the survivor crouches until it is pressed again.
            static bool crouching = false;
            if (in.pressed & btn::kCrouch) crouching = !crouching;
            if (pl.life != player::Life::Alive) crouching = false;
            pin.duck = crouching;
            {  // v0.53.5 trigger_auto_crouch. v0.66.3 [Bin] 0x102c8900: inside one the survivor crouches by
               // itself where only a crouched hull gets on, not everywhere in it.
                const float probe[3] = {player.pos[0], player.pos[1], player.pos[2] + 1.f};
                pin.auto_duck = collision.in_trigger(probe, 1) || (hold_moves & ent::Effects::kAutoDuck);
                // v0.66.0 [Bin] 0x101fccd0: the map's own (trigger_playermovement too)
                if (hold_moves & ent::Effects::kDuck) pin.duck = true;
                if (hold_moves & ent::Effects::kNoJump) pin.jump = false;
                pin.walk = (hold_moves & ent::Effects::kWalk) != 0;
            }
            pin.ladders = ladders.empty() ? nullptr : ladders.data();
            pin.ladder_count = static_cast<int>(ladders.size());
            // v0.63.2: the camera behind the survivor is for drawing only. What this frame looks at,
            // reaches and uses starts from the eye again (a pour measured its range from the
            // camera it had itself moved 150 units back, so it cancelled and began again).
            if ((third_person || spec.view() != spectate::View::None) && !intro.active() && outro_camera < 0) {
                float ee[3];
                player::eye_at(pl, ee);
                cam.pos = {ee[0], ee[1], ee[2]};
                cam.yaw_deg = pl.yaw + pl.punch[1];
                cam.pitch_deg = pl.pitch + pl.punch[0];
            }
            const player::Life before = pl.life;
            // Task 24: the map's entities first (they move the platform the player stands on).
            int lift = -1;  // v0.66.0 the teammate USE would help up
            if (!ents.stats().entities) pressing = -1;
            if (ents.stats().entities) {
                ent::PlayerView pv;
                pv.present = true;
                pv.alive = pl.life != player::Life::Dead;
                pv.incapacitated = pl.life == player::Life::Incapacitated;
                memcpy(pv.feet, pl.mv.pos, sizeof pv.feet);
                memcpy(pv.mins, pl.mp.hull_mins, sizeof pv.mins);
                memcpy(pv.maxs, pl.mp.hull_maxs, sizeof pv.maxs);
                pv.maxs[2] = move::hull_height(pl.mv, pl.mp);  // crouched: the ducked hull
                pv.eye[0] = cam.pos.x;
                pv.eye[1] = cam.pos.y;
                pv.eye[2] = cam.pos.z;
                const float yr = pl.yaw * 3.14159265f / 180.f, pr = pl.pitch * 3.14159265f / 180.f;
                pv.fwd[0] = cosf(pr) * cosf(yr);
                pv.fwd[1] = cosf(pr) * sinf(yr);
                pv.fwd[2] = -sinf(pr);
                // v0.50.1: the bots and the infected, for the end saferoom's rule; v0.66.0 for everything
                // that moves, hurts or notices somebody.
                static ent::Body others[8 + demo::kMaxAgents];
                // v1.0.6 [Bin] who has the gnome in the hands is healed by it, or is as good as covered in bile (mutation.h).
                const auto holds_gnome = [&](int who) {
                    const items::Kind* k = who < 0 ? inv.current().kind : bots.weapon(who);
                    return k && k->cls == "weapon_gnome" && (who < 0 ? pl : bots.body(who)).life == player::Life::Alive;
                };
                for (int k = -1; k < bots.count() && s_rules.gnome() && !s_net.client(); ++k) {
                    const bool has = holds_gnome(k);
                    chars.set_marked(k, has && s_rules.on(mutation::kVip));
                    if (has && s_rules.on(mutation::kHealingGnome)) player::soothe(k < 0 ? pl : bots.body(k), mutation::kGnomeRate * dt);
                }
                if (ents.take_gnome_wanted()) hints.fire(instr::Event("explain_need_gnome_to_continue"));
                static std::string who_model[9];  // [Data] filter_activator_model: the survivors' models
                auto model_of = [&](int at, const char* who) -> const char* {
                    const char* const* names = survivor_set == 1 ? kWhoL4D1 : kWhoL4D2;
                    const char* const* models = survivor_set == 1 ? kModelL4D1 : kModelL4D2;
                    who_model[at].clear();
                    for (int k = 0; k < 4; ++k)
                        if (strcasecmp(names[k], who) == 0) who_model[at] = std::string("models/survivors/") + models[k] + ".mdl";
                    return who_model[at].c_str();
                };
                pv.model = model_of(8, survivor_name.c_str());
                for (int b = 0; b < bots.count() && pv.other_count < 8; ++b) {
                    const player::Player& bp = bots.body(b);
                    if (bp.life == player::Life::Dead) continue;
                    ent::Body& o = others[pv.other_count++];
                    o = ent::Body();
                    o.id = ent::mate_entity(b);
                    memcpy(o.feet, bp.mv.pos, sizeof o.feet);
                    o.height = move::hull_height(bp.mv, bp.mp);
                    o.ground = bp.mv.on_ground ? bp.mv.ground_model : -1;
                    o.down = bp.life == player::Life::Incapacitated;
                    o.model = model_of(b, bots.name(b));
                    bots.eye(b, o.eye);  // v0.66.0 trigger_look, held buttons
                    bots.forward(b, o.fwd);
                    o.health = bp.health;
                    o.adrenaline = bp.adrenaline > 0;
                    o.human = bots.control(b) != SurvivorBots::Control::Brain;
                    o.holding = bots.action(b) == net::BodyAction::PressButton;
                    o.gnome = holds_gnome(b);  // v1.0.6
                }
                static char in_hand[64];  // v0.62.9
                snprintf(in_hand, sizeof in_hand, "%s", inv.current().kind ? inv.current().kind->cls.c_str() : "");
                pv.weapon = in_hand;
                pv.other_count += chars.bodies(others + pv.other_count, demo::kMaxAgents);
                pv.others = others;
                {
                    // v0.62.8 [Bin] logic_director_query counts the survivors on their feet.
                    float hp = pl.life == player::Life::Alive ? static_cast<float>(pl.health) : 0.f;
                    for (int b = 0; b < bots.count(); ++b)
                        if (bots.body(b).life == player::Life::Alive) hp += static_cast<float>(bots.body(b).health);
                    ents.set_team_health(hp);
                }
                // v0.66.0 [Bin] What USE acts on, what is outlined and what the hints speak of: found among
                // everything usable at once (game/use_search.h, docs/SPEC_use.md).
                static std::vector<use::Thing> usable;
                static std::vector<use::Box> in_the_way;
                usable.clear();
                in_the_way.clear();
                use::Found act, look;
                const use::Found first{0, true};
                if (pv.alive && mounted >= 0) {  // USE lets go of it
                    use::Thing t;
                    if (ents.thing(mguns[mounted].entity, &t)) {
                        t.kind = use::Kind::Gun;
                        t.id = mounted;
                        usable.push_back(t);
                        act = first;  // v1.1.0 (nothing is looked at: the gun one holds has no outline)
                    }
                } else if (const int down = ents.held_button(ent::kPlayerEntity); pv.alive && down >= 0) {
                    use::Thing t;
                    if (ents.thing(down, &t)) {
                        usable.push_back(t);
                        act = look = first;
                    }
                } else if (float shoved[2]; pv.alive && pl.mv.ladder < 0 && player::controlled(pl) && !chars.pin_of(-1, nullptr) && !chars.staggered(-1, shoved)) {
                    const float from[3] = {pv.feet[0], pv.feet[1], pv.eye[2]}, around = use::kLook + use::kMargin;
                    ents.list_usable(&usable, from, around);
                    if (pickups_ok) pickups.list_usable(ents, &usable, from, around);
                    for (int g = 0; g < gun_count; ++g) {
                        use::Thing t;
                        if (use::distance2(mguns[g].pos, from) > (around + 64.f) * (around + 64.f) || !ents.thing(mguns[g].entity, &t)) continue;
                        t.kind = use::Kind::Gun;
                        t.id = g;
                        usable.push_back(t);
                    }
                    for (int b = 0; b < bots.count(); ++b) {
                        const player::Player& bp = bots.body(b);
                        if (bp.life == player::Life::Dead || !bots.shown(b)) continue;
                        use::Thing t;
                        t.kind = use::Kind::Mate;
                        t.id = b;
                        // [Bin] client.dll 0x10282d30: who is down, and held by nothing, goes before everything else.
                        t.priority = bp.life == player::Life::Incapacitated && !chars.pin_of(b, nullptr) ? use::kOver : 0;
                        t.glows = false;
                        memcpy(t.lo, bp.mp.hull_mins, sizeof t.lo);
                        memcpy(t.hi, bp.mp.hull_maxs, sizeof t.hi);
                        t.hi[2] = move::hull_height(bp.mv, bp.mp);
                        for (int k = 0; k < 3; ++k) t.at[k * 4 + 3] = bp.mv.pos[k];
                        usable.push_back(t);
                    }
                    for (int k = 0; k < pv.other_count; ++k) {
                        const ent::Body& o = others[k];
                        if (o.team == 2 || use::distance2(o.feet, from) > (around + 128.f) * (around + 128.f)) continue;
                        in_the_way.push_back({{o.feet[0] - o.radius, o.feet[1] - o.radius, o.feet[2]}, {o.feet[0] + o.radius, o.feet[1] + o.radius, o.feet[2] + o.height}});
                    }
                    laps.lap("use list");  // v0.67.0
                    use::Query q;
                    memcpy(q.eye, pv.eye, sizeof q.eye);
                    memcpy(q.fwd, pv.fwd, sizeof q.fwd);
                    memcpy(q.feet, pv.feet, sizeof q.feet);
                    if (inv.current().kind && inv.current().kind->slot == items::kCarried) q.least = use::kCarrying;
                    use::Search(usable, in_the_way, &collision).both(q, &act, &look);
                    laps.lap("use search");
                    // [Bin] with nothing found, somebody who is down and at least nearly in view.
                    if (act.thing < 0 || look.thing < 0) {
                        const int d = bots.down_in_use(pv.eye, pv.fwd, -1, collision, nullptr);
                        if (d >= 0 && !chars.pin_of(d, nullptr)) lift = d;
                    }
                }
                const use::Thing* on = act.thing >= 0 ? &usable[static_cast<size_t>(act.thing)] : nullptr;
                const use::Thing* seen = look.thing >= 0 ? &usable[static_cast<size_t>(look.thing)] : nullptr;
                auto as_hint = [&](const use::Thing& t) {
                    return t.kind == use::Kind::Item ? instr::kItem + t.id : t.kind == use::Kind::Mate ? demo::HintFeed::who(t.id)
                         : t.kind == use::Kind::Gun ? mguns[t.id].entity : t.id;
                };
                hint_frame.use = seen && look.near ? as_hint(*seen) : !seen && lift >= 0 ? demo::HintFeed::who(lift) : instr::kNull;
                hint_frame.looked_at = seen && seen->glows ? as_hint(*seen) : instr::kNull;
                {  // v1.0.6
                    const bool item = seen && seen->glows && seen->kind == use::Kind::Item;
                    const items::Kind* ik = item ? pickups.kind(seen->id) : nullptr;
                    if (smart.at != hint_frame.looked_at || smart.kind != ik)
                        smart.item = !item ? std::string() : pickups.is_ammo(seen->id) ? "Ammo" : pickups.box_type(seen->id) == Pickups::kLaserBox ? "LaserSights"
                                     : ik && ik->cls == "weapon_pistol" ? "SecondPistol" : demo::TalkFeed::item_name(ik);
                    smart.at = hint_frame.looked_at;
                    smart.kind = ik;
                    if (seen) {
                        const float to[3] = {seen->at[3], seen->at[7], seen->at[11]};
                        smart.dist = sqrtf(use::distance2(to, pv.eye));
                    }
                }
                if (on) lift = on->kind == use::Kind::Mate && on->priority == use::kOver ? on->id : -1;
                {
                    // [Bin] client.dll 0x1026fe30: cl_glow_item, cl_glow_item_far, and cl_glow_thirdstrike_item
                    // while the last life has the colours.
                    const bool show = seen && seen->glows && (look.near || !mode_rules.far_glows_disabled);
                    uint32_t colour = look.near ? ent::kGlowUse : ent::kGlowFar;
                    if (screen_fx.last_life_colours() > 0.f) colour = 0xFFu;
                    const float rgb[3] = {static_cast<float>(colour & 255u) / 255.f, static_cast<float>(colour >> 8 & 255u) / 255.f,
                                          static_cast<float>(colour >> 16 & 255u) / 255.f};
                    const bool item = show && seen->kind == use::Kind::Item, prop = item && pickups.carried_prop(seen->id);
                    pickups.look_at(item && !prop ? seen->id : -1, rgb);
                    ents.look_at(!show ? -1 : prop ? pickups.entity(seen->id) : seen->kind == use::Kind::Entity ? seen->id
                                 : seen->kind == use::Kind::Gun ? mguns[seen->id].entity : -1, colour);
                }
                pv.target = on && on->kind == use::Kind::Entity ? on->id : -1;
                pv.use = use_pressed && pv.target >= 0;
                if (use_pressed && on && on->kind == use::Kind::Item && s_net.client()) {
                    // v0.62.0 together: the host decides who gets it (the answer: net_hooks.took).
                    const int t = on->id;
                    net::NetItem rq;
                    rq.op = net::ItemOp::Take;
                    rq.index = static_cast<uint16_t>(t);
                    // What its slot has now goes down in its place (as the player's own take).
                    const items::Kind* tk = pickups.kind(t);
                    bool wants = true;
                    if (tk && !pickups.is_ammo(t) && !pickups.box_type(t)) {
                        stash();
                        // v0.62.8 nothing it would change (the same gun with full ammo, a
                        // second kit): not asked for. The same gun goes along, for its ammo.
                        wants = inv.can_take(tk);
                        const items::Held& cur = inv.slot(tk->slot);
                        if (cur.kind && (cur.kind != tk || tk->slot == items::kPrimary)) {
                            if (cur.state.laser) rq.flags |= net::NetItem::kLaser;
                            if (cur.glows) rq.flags |= net::NetItem::kGlows;  // v0.66.0
                            snprintf(rq.cls, sizeof rq.cls, "%s", cur.kind->wire().c_str());
                            rq.clip = static_cast<int16_t>(cur.state.clip < -1 ? -1 : cur.state.clip > 1000 ? 1000 : cur.state.clip);
                            rq.reserve = static_cast<int16_t>(cur.state.reserve < -2 ? -2 : cur.state.reserve > 2000 ? 2000 : cur.state.reserve);
                        }
                    }
                    if (pickups.box_type(t) == Pickups::kLaserBox) {
                        const items::Held& p = inv.slot(items::kPrimary);
                        wants = p.kind && !p.state.laser && !(inv.active() == items::kPrimary && wstate.laser);
                    } else if (pickups.box_type(t)) {
                        wants = may_take_rounds(pickups.box_type(t), t);  // v1.1.0
                    }
                    if (wants) s_net.client_item_req(rq);
                } else if (use_pressed && on && on->kind == use::Kind::Item) {
                    const int t = on->id;
                    stash();
                    const int was = inv.active();
                    const items::Kind* tk = pickups.kind(t);
                    const bool ammo = pickups.is_ammo(t);
                    const bool ammo_only = tk && tk->slot == items::kPrimary && inv.slot(items::kPrimary).kind == tk;  // v0.62.8
                    if (pickups.box_type(t) == Pickups::kLaserBox) {
                        take_laser();
                    } else if (const int bt = pickups.box_type(t)) {
                        if (may_take_rounds(bt, t)) take_rounds(bt, t);  // v1.1.0
                    } else if (pickups.take(t, inv, ents, kDataDir, render::TexFilter::Bilinear)) {
                        play_at(ammo || ammo_only ? "BaseCombatCharacter.AmmoPickup" : "Player.PickupWeapon", kSndPlayer, nullptr);
                        if (ammo || ammo_only) {
                            LOGI("pickup: ammo (primary reserve %d)", inv.slot(items::kPrimary).state.reserve);
                            if (inv.active() == items::kPrimary) wstate.reserve = inv.current().state.reserve;
                        } else {
                            LOGI("pickup: %s", tk ? (tk->melee.empty() ? tk->cls.c_str() : tk->melee.c_str()) : "?");
                            if (inv.active() != was || (tk && tk->slot == inv.active())) equip();
                        }
                    } else {
                        LOGI("pickup: nothing taken (already carried or full)");
                    }
                } else if (use_pressed && on && on->kind == use::Kind::Gun) {  // v0.62.8 a mounted gun: taken, or let go
                    const int g = on->id;
                    bool taken = false;
                    for (int b = 0; mounted < 0 && b < bots.count(); ++b)
                        taken |= bots.action(b) == net::BodyAction::MountedGun && mgun::nearest(mguns, gun_count, bots.body(b).mv.pos) == g;
                    if (mounted >= 0 || (!taken && pl.life == player::Life::Alive && mgun::may_take(mguns[g], pv.feet))) {
                        mounted = mounted >= 0 ? -1 : g;
                        mounted_for = 0;
                        LOGI("mounted gun: %s", mounted >= 0 ? "taken" : "let go");
                    }
                }
                {   // v0.66.0 a button that has to be held (func_button_timed)
                    float v[2];
                    pv.use_held = (in.held & btn::kUse) && !(in.held & SCE_CTRL_SELECT);
                    pv.hands_free = pl.life == player::Life::Alive && heal_who == -2 && item_target < 0 && !s_reviving && item_use_left < 0 && mounted < 0 &&
                                    !pl.hang.on && player::controlled(pl) && !chars.pin_of(-1, nullptr) && !chars.staggered(-1, v) && bots.healing_player(nullptr) < 0;
                    pv.health = pl.health;
                    pv.adrenaline = pl.adrenaline > 0;
                }
                pv.ground_model = pl.mv.on_ground ? pl.mv.ground_model : -1;
                ent::Effects fx;
                loose.clear();
                if (pickups_ok) pickups.list_loose(&loose);  // v1.0.6
                pv.loose = loose.data();
                pv.loose_count = static_cast<int>(loose.size());
                laps.lap("pre-ents");
                physics.begin(dt);  // v1.1.0 what the step beside the last frame has moved
                laps.lap("physics");
                ents.update(dt, pv, &fx);
                hurt_loose(fx);
                if (s_net.client()) s_net.client_use(ents.take_follower_use());  // v0.61.0 the host does it
                {   // v0.66.0 [Bin] 0x100873b0, 0x10315a20: whoever holds one down stands still, and what the hands did ends
                    const int was = pressing;
                    pressing = ents.held_button(ent::kPlayerEntity, &pressing_frac);
                    if (pressing >= 0 && was < 0) {
                        if (pl.mv.on_ground) pl.mv.vel[0] = pl.mv.vel[1] = pl.mv.vel[2] = 0;
                        if (weapon::reloading(wstate)) {
                            stash();
                            equip();
                        }
                        LOGI("button: held down");
                    }
                    if (pressing < 0 && was >= 0) LOGI("button: let go");
                }
                laps.lap("ents");
                {
                    static std::vector<float> nav_boxes;  // v0.62.8
                    if (ents.take_nav_blockers(&nav_boxes) && map.nav.ok()) {
                        spawning.set_blockers(&map.nav, nav_boxes);
                        LOGI("nav: %u blockers closed", static_cast<unsigned>(nav_boxes.size() / 8));
                    }
                    if (map.nav.ok() && spawning.remeasure(&map.nav, dt)) bots.new_way();  // v0.67.0
                    if (map.nav.ok()) spawning.apply_regions(&map.nav, ents, collision);  // v0.66.0 ApplyNavAttributes
                }
                laps.lap("nav state");  // v0.67.0
                run_director_commands();
                run_world_commands();
                run_view_commands();
                run_talk(dt);
                laps.lap("talk");
                scripts.set_time(ents.now());  // v0.52: RunScriptCode / RunScriptFile / CallScriptFunction
                scripts.set_frame_time(dt);
                scripts.run_entity_commands();
                // v0.56.1: weapon spawns the scripts made (c14m2's gas cans) become pickups.
                for (int se : ents.take_runtime_spawned())
                    if (pickups_ok && map.ok) pickups.add_runtime(ents, catalog, se, kDataDir, render::TexFilter::Bilinear);
                first_scripts_ran();
                laps.lap("scripts");
                run_physics(dt, true);
                laps.lap("physics");
                prop_anims.update(dt, ents);
                laps.lap("prop anims");
                for (int a = 0; a < 3; ++a) {
                    pl.mv.pos[a] += fx.carry[a];
                    pl.mv.vel[a] += fx.impulse[a];
                }
                if (fx.impulse[2] > 0) pl.mv.on_ground = false;
                hold_moves = fx.hold;  // v0.66.0 trigger_playermovement, trigger_auto_crouch: from the next step on
                if (!ladders_now.empty() && (ladders_look -= dt) <= 0) {
                    ladders_look = 0.5f;
                    watch_ladders();
                }
                if (fx.laser && inv.active() == items::kPrimary) take_laser();
                pl.yaw = remainderf(pl.yaw + fx.turn[1], 360.f);  // v0.66.0 round with a turning floor
                pl.pitch = pl.pitch + fx.turn[0] > 89.f ? 89.f : pl.pitch + fx.turn[0] < -89.f ? -89.f : pl.pitch + fx.turn[0];
                // v0.50.1: a bot standing on a moving brush (an elevator, a lift) rides it too.
                for (int b = 0; b < bots.count(); ++b) {
                    player::Player& bp = bots.body(b);
                    if (bp.life == player::Life::Dead || bp.mv.ground_model < 0) continue;
                    float d[3];
                    ents.model_carry(bp.mv.ground_model, bp.mv.pos, d);
                    for (int a = 0; a < 3; ++a) bp.mv.pos[a] += d[a];
                }
                // v0.66.0 what the map did to the others.
                for (int b = 0; b < bots.count(); ++b) bots.set_hold(b, 0);
                for (const ent::Effects::Other& o : fx.others) {
                    if (o.who < 0 || o.who >= pv.other_count || !ent::is_mate(others[o.who].id)) continue;
                    const int b = ent::kMateEntity - others[o.who].id;
                    if (b < 0 || b >= bots.count()) continue;
                    player::Player& bp = bots.body(b);
                    if (o.hold) bots.set_hold(b, o.hold);
                    if (o.laser) bots.give_laser(b);
                    if (bots.control(b) == SurvivorBots::Control::Brain) {  // another Vita moves its own survivor
                        for (int a = 0; a < 3; ++a) {
                            bp.mv.pos[a] += o.carry[a];
                            bp.mv.vel[a] += o.impulse[a];
                        }
                        if (o.impulse[2] > 0) bp.mv.on_ground = false;
                        bp.yaw = remainderf(bp.yaw + o.turn[1], 360.f);
                        if (o.push[0] != 0 || o.push[1] != 0 || o.push[2] != 0) move::push(bp.mv, o.push);
                    }
                    if (o.damage > 0 && !s_net.client() && bp.life != player::Life::Dead) {
                        dmg::Info d;
                        d.amount = o.damage;
                        d.type = o.damage_type;
                        d.attacker = dmg::Attacker::World;
                        const player::Result r = player::take_damage(bp, d);
                        LOGI("trigger_hurt: %s takes %.0f (type 0x%x)", bots.name(b), r.taken, static_cast<unsigned>(o.damage_type));
                    }
                }
                chars.world_moved(dt, collision, ents, others, pv.other_count, fx);
                for (const ent::System::ActorCommand& c : ents.actor_commands()) {
                    if (ent::is_infected(c.who)) {
                        chars.map_input(c.who, c.input.c_str(), c.param.c_str());
                        continue;
                    }
                    const int b = ent::is_mate(c.who) ? ent::kMateEntity - c.who : -1;
                    if (c.who != ent::kPlayerEntity && (b < 0 || b >= bots.count())) continue;
                    player::Player& p = b < 0 ? pl : bots.body(b);
                    if (strncasecmp(c.input.c_str(), "IgnoreFallDamage", 16) == 0) {
                        const float s = static_cast<float>(atof(c.param.c_str()));
                        p.falls_free = s > 0 ? s : 10.f;  // [Bin]
                        p.falls_free_once = c.input.size() == 16;
                    } else {
                        LOGI("map: \"%s\" to a survivor, not done", c.input.c_str());
                    }
                }
                ents.actor_commands().clear();
                if (transition_map.empty()) {
                    transition_map = ents.take_level_change();
                    if (!transition_map.empty() && rounds.kind() == net::RoundKind::Versus) {  // v1.1.0 they made it: the half is over
                        if (!rounds.board_up()) versus_made_it();
                        transition_map.clear();
                    }
#ifdef L4D2VITA_ONLINE_TEST
                    if (keys.take_chapter())
                        for (const menu::Campaign& c : ui.campaigns)
                            for (size_t k = 0; k + 1 < c.chapters.size(); ++k)
                                if (map_idx >= 0 && c.chapters[k].map == maps.names[map_idx]) transition_map = c.chapters[k + 1].map;
#endif
                    transition_t = 0;
                    // [Ours] a chapter only moves forward: a changelevel naming this map or an
                    // earlier chapter of its campaign (left in some start saferooms) is ignored.
                    if (!transition_map.empty()) {
                        const char* here = map_idx >= 0 && map_idx < maps.count ? maps.names[map_idx] : "";
                        bool back = strcmp(transition_map.c_str(), here) == 0;
                        for (const menu::Campaign& c : ui.campaigns) {
                            int at = -1, to = -1;
                            for (size_t k = 0; k < c.chapters.size(); ++k) {
                                if (c.chapters[k].map == here) at = static_cast<int>(k);
                                if (c.chapters[k].map == transition_map) to = static_cast<int>(k);
                            }
                            if (at >= 0 && to >= 0 && to <= at) back = true;
                        }
                        if (back) {
                            LOGI("chapter over ignored: %s is not ahead of %s", transition_map.c_str(), here);
                            transition_map.clear();
                        } else if (mode_table.size() && mode_table.single_chapter(game_mode.c_str())) {
                            // v0.57.1 [Bin] a one-chapter mode ("singlechapter", 0x102d9d10): the
                            // game ends with the chapter (the fade, then the menu).
                            LOGI("chapter over: %s plays one chapter; back to the main menu", game_mode.c_str());
                            transition_map = "*campaign over*";
                            transition_view = build_transition_view(std::string());
                            transition_frozen = false;
                        } else {
                            LOGI("chapter over: next map %s", transition_map.c_str());
                            transition_view = build_transition_view(transition_map);
                            transition_frozen = false;
                            music_cue(net::Cue::SafeRoom);
                            survivor_say(ent::kPlayerEntity, "PlayerTransition", {});  // [Bin] 0x10253950
                        }
                    }
                }
                // v0.66.0 [SDK] trigger_push gives a base velocity (before: at least its speed that way).
                if (fx.push[0] != 0 || fx.push[1] != 0 || fx.push[2] != 0) move::push(pl.mv, fx.push);
                if (fx.strip && inv.current().kind) {  // v0.62.9
                    LOGI("carry: %s taken away (player_weaponstrip)", inv.current().kind->cls.c_str());
                    inv.consume();
                    equip();
                }
                if (fx.damage > 0 && pl.life != player::Life::Dead && !s_net.client()) {  // a client: the host hurts it
                    dmg::Info d;
                    d.amount = fx.damage;
                    d.type = fx.damage_type;
                    d.attacker = dmg::Attacker::World;
                    const player::Result r = player::take_damage(pl, d);
                    LOGI("trigger_hurt: %.0f taken (type 0x%x)", r.taken, static_cast<unsigned>(fx.damage_type));
                }
                if (fx.used >= 0) {
                    char cn[48];
                    LOGI("use: entity %d (%s)", fx.used, ents.classname(fx.used, cn, sizeof cn));
                }
                laps.lap("player");  // v0.62.6 the instructor apart
                {
                    demo::HintFeed::Frame& hf = hint_frame;
                    hf.self = &pl;
                    hf.inv = &inv;
                    hf.bots = bots_ok ? &bots : nullptr;
                    hf.crowd = chars.active() ? &chars : nullptr;
                    hf.pickups = pickups_ok ? &pickups : nullptr;
                    hf.ents = &ents;
                    hf.world = &collision;
                    hf.nav = map.nav.ok() ? &map.nav : nullptr;
                    hf.self_name = survivor_name.c_str();
                    hf.mode = game_mode.c_str();
                    hf.campaign = "L4D2C" + std::to_string(atoi(round_map.c_str() + 1));  // [Data] the missions' names
                    memcpy(hf.eye, pv.eye, sizeof hf.eye);
                    memcpy(hf.fwd, pv.fwd, sizeof hf.fwd);
                    hf.action = self_action;
                    hf.action_on = self_action_on;
                    hf.reloading = wstate.reload_done >= 0;
                    hf.on_gun = mounted >= 0;
                    const items::Held& hg = inv.current();
                    hf.clip = hg.kind && hg.kind->gun_like() ? wstate.clip : -1;
                    hf.clip_size = wscript.clip_size;
                    hf.reserve = wstate.reserve;
                    hf.laser = wstate.laser;
                }
                run_instructor(dt, true);
                laps.lap("instructor");
            }
            const uint64_t tm = plat::now_us();
            const float vel_before[3] = {pl.mv.vel[0], pl.mv.vel[1], pl.mv.vel[2]};
            const bool ground_before = pl.mv.on_ground;
            // v0.50: held by a special: no control of the legs; the special moves them.
            // v0.66.1 a Charger that has you takes its step first: the two are drawn from one spot.
            if (walk && !s_net.client()) chars.lead(dt, collision, map.nav.ok() ? &map.nav : nullptr);
            charger_knock();
            demo::InfectedCrowd::PinInfo held;
            const bool held_now = walk && chars.pin_of(-1, &held);
            if (held_now && held.pin == infected::Pin::Ride) held.speed = player::ridden_speed(pl, held.least);
            if (walk && bots_ok && !s_net.client()) bots.let_go(pl, held_now ? &held : nullptr);  // v1.0.7 (a client hears it from the host)
            // v0.65.0 hanging from an edge: the hands are busy as they are when held.
            const bool hung_before = pl.hang.on;
            const bool pinned_now = held_now || hung_before;
            // v0.66.1 [Bin] nor do they do anything while thrown, slammed or getting up.
            const bool helpless = pinned_now || !player::controlled(pl);
            pl.sawing = false;  // set below while its chainsaw cuts
            float push[2] = {0, 0};
            const bool staggered_now = walk && !helpless && pl.life == player::Life::Alive && chars.staggered(-1, push);  // v0.50
            // v0.62.8 [Obs] healing yourself, pouring gas and delivering the cola show your survivor
            // in third person; the others see the same action.
            self_action = net::BodyAction::None;
            self_action_on = -2;
            if (walk && !helpless && pl.life == player::Life::Alive) {
                const items::Kind* ck = inv.current().kind;
                if (heal_who == -1) self_action = net::BodyAction::HealSelf;
                else if (heal_who >= 0) self_action = net::BodyAction::HealFriend;
                else if (item_target >= 0 && ck && ck->slot == items::kCarried)
                    self_action = ck->cls == "weapon_gascan" ? net::BodyAction::PourGas : net::BodyAction::PlaceCola;
                else if (s_reviving) self_action = net::BodyAction::Revive;
                else if (pressing >= 0) self_action = net::BodyAction::PressButton;  // v0.66.0
                if (heal_who >= -1) self_action_on = heal_who;
                else if (s_reviving) self_action_on = s_reviving_who;
            }
            if (mounted >= 0 && (helpless || staggered_now || !walk || pl.life != player::Life::Alive || heal_who != -2)) mounted = -1;
            if (mounted >= 0) {
                mounted_for += dt;
                // [Bin] from mounted_gun_mount_cooldown_time on, moving or a shove lets go of it.
                if (mounted_for > mgun::kHoldTime && (fabsf(pin.forward) > 0.3f || fabsf(pin.right) > 0.3f || (in.held & SCE_CTRL_LTRIGGER))) {
                    mounted = -1;
                    LOGI("mounted gun: let go");
                } else {
                    self_action = net::BodyAction::MountedGun;
                    pin.forward = pin.right = 0;
                    pin.jump = false;
                    float to[3];  // v1.1.0 [Bin] 0x102d8310: their feet go to the gun's own spot, over a step if there is one
                    mgun::stand(mguns[mounted], survivor_name.c_str(), to);
                    const float d2 = (to[0] - pl.mv.pos[0]) * (to[0] - pl.mv.pos[0]) + (to[1] - pl.mv.pos[1]) * (to[1] - pl.mv.pos[1]) + (to[2] - pl.mv.pos[2]) * (to[2] - pl.mv.pos[2]);
                    if (d2 > 1.f) move::go_to(pl.mv, to, collision, pl.mp);
                }
            }
            // v0.65.0 why the view is outside ([Bin] client.dll 0x1026b4d0, game/outside_view.h; until
            // now healing or lifting a friend stayed in first person).
            {
                using W = outside::Why;
                using P = infected::Pin;
                static float dragged_for = 0, carried_at[3];
                const bool was_carried = outside_why == W::Carried;
                dragged_for = held_now && held.pin == P::Tongue ? dragged_for + dt : 0;
                const bool rising = pl.life == player::Life::Alive && !pl.flung && pl.getup > 0;
                const bool hands_on = heal_who >= 0 || self_action == net::BodyAction::PourGas || self_action == net::BodyAction::PlaceCola;
                outside_why = !walk || pl.life == player::Life::Dead ? W::None
                            : pl.hang.on ? W::Ledge
                            : held_now && held.pin == P::Choke ? W::Tongue
                            : held_now && (held.pin == P::Pounce || held.pin == P::Pound) ? W::Held
                            : held_now && held.pin == P::Ride ? W::Ridden
                            : held_now && held.pin == P::Carry ? W::Carried
                            : rising && held::slammed(pl.rise) ? W::Slammed  // v0.66.1
                            : rising && pl.rise == held::Rise::FromPounce ? W::Held
                            : dragged_for > 1.f ? W::Dragged
                            : hands_on ? W::Use
                            : self_action == net::BodyAction::PressButton ? W::UseButton
                            : self_action == net::BodyAction::HealSelf ? W::UseSelf
                            : self_action == net::BodyAction::Revive ? W::Lift
                            : staggered_now || pl.seen_from_outside > 0 || (rising && (pl.rise == held::Rise::FromPound || pl.rise == held::Rise::ChargerThrown || pl.rise == held::Rise::HitByRock)) ? W::Thrown : W::None;
                if (outside_why == W::Use || outside_why == W::UseButton) {
                    const float mid[3] = {pl.mv.pos[0], pl.mv.pos[1], pl.mv.pos[2] + move::hull_height(pl.mv, pl.mp) * 0.5f};
                    float to[3] = {mid[0], mid[1], mid[2]};
                    if (heal_who >= 0 && heal_who < bots.count()) {
                        const player::Player& q = bots.body(heal_who);
                        memcpy(to, q.mv.pos, sizeof to);
                        to[2] += move::hull_height(q.mv, q.mp) * 0.5f;
                    } else if (item_target >= 0) {
                        ents.position(item_target, to);
                    } else if (pressing >= 0) {
                        float lo[3], hi[3];
                        if (ents.bounds(pressing, lo, hi))
                            for (int k = 0; k < 3; ++k) to[k] = (lo[k] + hi[k]) * 0.5f;
                    }
                    for (int k = 0; k < 3; ++k) outside_other[k] = to[k] - mid[k];
                } else if (outside_why == W::Carried) {  // how fast the Charger goes
                    for (int k = 0; k < 3; ++k) outside_other[k] = was_carried && dt > 0 ? (held.at[k] - carried_at[k]) / dt : 0.f;
                    memcpy(carried_at, held.at, sizeof carried_at);
                }
                third_person = outside_why != W::None || outside_view.dist > 0.f;
                // v0.66.0 [Bin] whom that light is on; the tongue's first direction with the grab.
                using C = cinelight::Why;
                static bool on_tongue = false;
                const bool tongue = held_now && (held.pin == P::Tongue || held.pin == P::Choke);
                if (tongue && !on_tongue)
                    for (int k = 0; k < 2; ++k) cine_in.pull[k] = pl.mv.pos[k] - held.at[k];
                on_tongue = tongue;
                cine_in.why = !walk || pl.life == player::Life::Dead ? C::None
                            : held_now && held.pin == P::Pounce ? C::Pounced
                            : held_now && held.pin == P::Ride ? C::Ridden
                            : held_now && held.pin == P::Pound ? C::Pounded
                            : pl.hang.on ? C::Ledge
                            : held_now && held.pin == P::Choke ? C::Hung
                            : dragged_for > 1.f ? C::Dragged
                            : self_action == net::BodyAction::HealSelf ? C::HealSelf : C::None;
                memcpy(cine_in.other, held.at, sizeof cine_in.other);
                pin_now = held_now ? held.pin : P::None;
            }
            // v0.50 [Obs] healing holds the healer still, and the one being healed.
            const bool being_healed = walk && bots_ok && bots.healing_player(nullptr) >= 0;
            if (pinned_now || heal_who != -2 || being_healed || staggered_now) {
                pin.forward = pin.right = 0;
                pin.jump = false;
                if (pinned_now) pin.duck = false;
            }
            // v0.66.1 [Bin] its clip moves a stumbling survivor.
            float stumble_vel[2];
            const bool stumbles = bots_ok && bots.stumble(SurvivorBots::kPlayerBody, pl, inv.current().kind, staggered_now ? push : nullptr, dt, stumble_vel, &self_hold);
            const float friction_was = pl.mp.friction;
            if (stumbles) {
                pl.mv.vel[0] = stumble_vel[0];
                pl.mv.vel[1] = stumble_vel[1];
                pl.mp.friction = 0;
            }
            // v0.62.8 [Bin] past the other players; the bots never push you.
            if (walk && bots_ok && !helpless && heal_who == -2 && !being_healed && !staggered_now) {
                player::Mate mates[8];
                player::avoid_teammates(pl, false, mates, bots.mates(-1, nullptr, mates, 8), collision, &pin);
            }
            // v0.65.0 what hanging from ledges and being down go by.
            {
                const bool by_tongue = held_now && (held.pin == infected::Pin::Tongue || held.pin == infected::Pin::Choke);
                pin.standing = bots_ok && bots.count() ? bots.standing() : pl.life == player::Life::Alive ? 1 : 0;
                pin.helped = bots_ok && bots.lifted(-1);
                pin.pounced = held_now && held.pin == infected::Pin::Pounce;
                pin.tongued = by_tongue;
                pin.climb = bots_ok ? bots.climb(-1) : nullptr;
                static demo::LedgeMap ledge_map;
                static ledge::Env ledges;
                ledge_map.ents = &ents;
                ledge_map.world = &collision;
                ledge_map.nav = map.nav.ok() ? &map.nav : nullptr;
                const bool hands_free = heal_who == -2 && item_target < 0 && !s_reviving && pressing < 0 && item_use_left < 0 &&
                                        (!held_now || by_tongue || held.pin == infected::Pin::Ride);
                ledges = ledge_map.env(pl, SurvivorBots::character_number(survivor_name.c_str()), pin.standing, hands_free);
                if (s_net.client()) ledges.enabled = false;  // the host decides who hangs
                pin.ledges = walk && !intro.active() && outro_camera < 0 ? &ledges : nullptr;
            }
            // [Bin] (0x102c9470) hands on somebody or something else: it stands where it is.
            if (s_reviving || pressing >= 0 || item_target >= 0) pin.forward = pin.right = 0, pin.jump = false;  // v1.0.6 [Bin] 0x103c1ff0: who delivers, too
            pin.water_slows = s_water_slows;
            // v0.65.0 what the player runs into and stands on (ent::System::run_into, stand_on).
            static ent::Runner runner;
            runner.ents = walk && ents.stats().entities ? &ents : nullptr;
            runner.hurt = 0;
            pl.mp.gives_way = runner.ents ? &ent::Runner::gives_way : nullptr;
            pl.mp.gives_way_to = &runner;
            pl.mp.usable = runner.ents ? &ent::Runner::usable : nullptr;
            const float pos_before[3] = {pl.mv.pos[0], pl.mv.pos[1], pl.mv.pos[2]};
            player::update(pl, pin, dt, collision);
            pl.mp.friction = friction_was;
            if (stumbles && !pl.mv.on_ground) chars.end_stagger(-1);
            if (!stumbles) {  // v0.52: the intro draws you with your own movement's activity (v0.65.0 and hanging: SurvivorBots::ledge_act)
                SurvivorBots::hold_of(pl, held_now ? &held : nullptr, &self_hold);
                // The Jockey takes its step after you: where its clip will be then.
                if (held_now && held.pin == infected::Pin::Ride) self_hold.cycle = fmodf(held.cycle + held.rate * dt, 1.f);
                if (!self_hold.act[0] && outside_why >= outside::Why::Use) {
                    snprintf(self_hold.act, sizeof self_hold.act, "%s", SurvivorBots::action_activity(self_action));
                    self_hold.armed = true;
                }
            }
            if (runner.ents && pl.mv.on_ground && pl.mv.ground_model >= 0) ents.stand_on(pl.mv.ground_model);
            if (runner.hurt > 0) {
                dmg::Info d;
                d.amount = runner.hurt;
                d.type = dmg::kSlash;
                d.attacker = dmg::Attacker::World;
                player::take_damage(pl, d);
            }
            ledge_step(-1, pl);
            {   // v0.65.0 a fall that will hurt is told once, with what holding on goes by
                static bool told = false;
                if (pl.mv.on_ground || pl.hang.on) told = false;
                else if (!told && walk && pl.life == player::Life::Alive && ledge::falling_to(pl.mv, pl.mp, collision) >= 95.f) {
                    told = true;
                    LOGI("ledge: over an edge at (%.0f %.0f %.0f), %d on their feet, %s%s%s%s", pl.mv.pos[0], pl.mv.pos[1], pl.mv.pos[2], pin.standing,
                         !pin.ledges ? "not looked for" : pin.ledges->able ? "hands free" : "hands not free", pin.ledges && !pin.ledges->enabled ? ", not here" : "",
                         pin.jump_held ? ", jump held" : "", pl.ladder_ago < 1.f ? ", just off a ladder" : "");
                }
            }
            if (mounted >= 0) mgun::aim(mguns[mounted], &pl.yaw, &pl.pitch);  // the view stays in its arc
            pl.at_gun = mounted >= 0;
            if (pl.at_gun) mgun::eye(mguns[mounted], pl.pitch, pl.gun_eye);
            if (held_now && !pl.hang.on && held::together(held.pin, held.since, held.carried)) {
                // v0.66.1 [Bin] on the Charger's own spot (game/held.h), whatever stands there.
                memcpy(pl.mv.pos, pos_before, sizeof pos_before);
                held::draw_in(held.pin, held.since, held.at, dt, pl.mv.pos);
                pl.mv.vel[0] = pl.mv.vel[1] = pl.mv.vel[2] = 0;
                pl.mv.ladder = -1;
            } else if (held_now && !pl.hang.on) {
                float to[3];
                memcpy(to, pl.mv.pos, sizeof to);
                using P = infected::Pin;
                if (held.pin == P::Tongue || held.pin == P::Ride) {
                    to[0] += held.dir[0] * held.speed * dt;
                    to[1] += held.dir[1] * held.speed * dt;
                }
                coll::Trace tr;
                float hmax[3] = {pl.mp.hull_maxs[0], pl.mp.hull_maxs[1], move::hull_height(pl.mv, pl.mp)};
                collision.trace(pl.mv.pos, to, pl.mp.hull_mins, hmax, pl.mp.mask, &tr);
                if (!tr.start_solid) memcpy(pl.mv.pos, tr.end, sizeof tr.end);
                pl.mv.vel[0] = pl.mv.vel[1] = 0;
            }
            const bool host_moves = walk && !pl_absent && s_net.place_self(&pl);  // v1.0.7
            if (pl_absent && walk) {  // v1.1.0 what this player's infected does
                static bool low = false;
                demo::PlayInfected::Input pi;
                const bool still = intro.held || intro.active() || escape_held || (in.held & SCE_CTRL_SELECT) != 0;
                if (!as_infected) low = false;
                if (!still) {
                    if (in.pressed & btn::kCrouch) low = !low;
                    pi.forward = -in.ly;
                    pi.right = in.lx;
                    pi.jump = (in.pressed & btn::kJump) != 0;
                    pi.attack = (in.pressed & btn::kFire) != 0;
                    pi.claw = (in.pressed & btn::kShove) != 0;
                    pi.use = use_pressed;
                }
                pi.duck = low;
                pi.yaw = pl.yaw;
                pi.pitch = pl.pitch;
                s_pz.set_self(s_net.client() ? s_mp.slot_of(s_net_character) : 0);
                static float s_walls_in = 0;
                if ((s_walls_in -= dt) <= 0 && s_pz.out()) {  // v1.1.0 a wall for the infected goes with its entity
                    s_walls_in = 1.f;
                    collision.check_team_walls([](void* c, int e) { return static_cast<const ent::System*>(c)->alive(e); }, &ents);
                }
                s_pz.self_frame(dt, pi, pz_place(), !s_net.client());
                s_net.pz_moves(true, s_pz.cmd(pi));
                if (s_pz.out()) {
                    memcpy(pl.mv.pos, s_pz.body().pos, sizeof pl.mv.pos);
                    memcpy(pl.mv.vel, s_pz.body().vel, sizeof pl.mv.vel);
                    pl.mv.on_ground = s_pz.body().on_ground;
                }
            } else {
                s_net.pz_moves(false, net::CmdMsg());
            }
            chars.set_unseen(pl_absent && !s_pz.outside() ? s_pz.uid() : 0);
            // [Data] game_sounds_player.txt Player.JumpLand on landing; [SDK, from memory] only
            // from a fall of at least PLAYER_MIN_BOUNCE_SPEED (200 units/s).
            if (walk && !host_moves && !ground_before && pl.mv.on_ground && -vel_before[2] >= 200.f) {
                const float feet[3] = {pl.mv.pos[0], pl.mv.pos[1], pl.mv.pos[2]};
                play_at("Player.JumpLand", -1, feet);
            }
            move_ms = (plat::now_us() - tm) / 1000.f;
            if (pl.life != before) LOGI("player: %s -> %s", player::life_name(before), player::life_name(pl.life));
            // Task 18: the pistol. [Bin]/[SDK] an incapacitated survivor still fires a pistol
            // but cannot shove; the dead do neither.
            {
                weapon::Input wi;
                const bool sel = (in.held & SCE_CTRL_SELECT) != 0;
                const bool can = pl.life != player::Life::Dead;
                // v1.0.6 [Bin] game/carry.h how what is carried leaves the hands: where from, and how fast. The cola and a
                // gas can are tossed: the drop's target is gascan_throw_force 32 units ahead of the eye along the view;
                // [SDK] Weapon_Drop: it starts 10 units ahead of the shoot position and is tossed with
                // VecCheckToss(start, target, height ratio 0.2, gravity x1); when no toss fits it just falls. The
                // rest becomes a prop again, pushed along the view by a throw.
                auto leave_hands = [&](const items::Kind* k, bool thrown, const float eye[3], float from[3], float vel[3]) {
                    const float pr = pl.pitch * 3.14159265f / 180.f, yr = pl.yaw * 3.14159265f / 180.f;
                    const float dir[3] = {cosf(pr) * cosf(yr), cosf(pr) * sinf(yr), -sinf(pr)};
                    const auto line = [](void* c, const float a[3], const float b[3], float out[3]) {
                        const float zero[3] = {0, 0, 0};
                        coll::Trace t;
                        static_cast<const coll::World*>(c)->trace(a, b, zero, zero, vmapfmt::MASK_SOLID, &t);
                        memcpy(out, t.end, 12);
                        return t.fraction;
                    };
                    vel[0] = vel[1] = vel[2] = 0;
                    if (carry::tossed(k->cls.c_str())) {
                        float to[3];
                        for (int i = 0; i < 3; ++i) to[i] = eye[i] + dir[i] * 32.f;
                        from[0] = eye[0] + cosf(yr) * 10.f;
                        from[1] = eye[1] + sinf(yr) * 10.f;
                        from[2] = eye[2];
                        if (thrown) weapon::check_toss(from, to, 0.2f, 800.f, line, &collision, vel);
                        return;
                    }
                    float lo[3], hi[3];
                    if (!pickups.model_box(k, kDataDir, render::TexFilter::Bilinear, lo, hi)) {
                        lo[0] = lo[1] = -6.f, hi[0] = hi[1] = 6.f;  // [Ours] not converted
                        lo[2] = 0, hi[2] = 16.f;
                    }
                    carry::prop_start(eye, dir, lo, hi, [](void* c, const float a[3], const float b[3]) {
                        const float zero[3] = {0, 0, 0};
                        coll::Trace t;
                        static_cast<const coll::World*>(c)->trace(a, b, zero, zero, vmapfmt::MASK_SOLID, &t);
                        return t.fraction;
                    }, &collision, from);
                    // v1.0.6 [Bin] 0x103cec60 the gnome that has to come along is put down, never thrown.
                    const float v = thrown && !(k->cls == "weapon_gnome" && s_rules.on(mutation::kVip)) ? carry::throw_speed(carry::mass(k->cls.c_str())) : 0.f;
                    for (int i = 0; i < 3; ++i) vel[i] = dir[i] * v;
                };
                auto put_down = [&](const items::Held& d) {  // another weapon is taken in hand, or they go down
                    if (!d.kind || !pickups_ok) return;
                    float from[3], vel[3];
                    const float eye[3] = {pl.mv.pos[0], pl.mv.pos[1], pl.mv.pos[2] + player::eye_height(pl)};
                    leave_hands(d.kind, false, eye, from, vel);
                    let_go(d, from, vel);
                };
                // v1.0.1 Down on the ground only the pistol or the Magnum is in hand; once up, a hidden melee weapon comes back
                // (items::Inventory::go_down). Who hangs from an edge can't use a weapon anyway.
                const bool floored = pl.life == player::Life::Incapacitated && !pl.hang.on;
                if (floored != inv.down()) {
                    const bool spent = floored && hands_stop();
                    if (spent) inv.consume();
                    else stash();
                    items::Held dropped;
                    const bool other = floored ? inv.go_down(catalog, &dropped) : inv.get_up();
                    put_down(dropped);
                    if (other || spent) equip();
                    if (inv.current().kind) LOGI("player: %s, %s in hand", floored ? "down" : "no longer down", inv.current().kind->cls.c_str());
                }
                // v1.0.0 as on the 360: a button swaps the main weapon and the sidearm, the D-pad has the throwable, the first
                // aid and the pills ("lastinv", "slot3" to "slot5"). An empty slot does nothing.
                int to = -1;
                if (in.pressed & btn::kLastWeapon) to = inv.last();
                else if (in.pressed & btn::kThrowable) to = items::kThrowable;
                else if (in.pressed & btn::kFirstAid) to = items::kKit;
                else if (in.pressed & btn::kPills) to = items::kPills;
                if (to >= 0 && (to == inv.active() || !inv.slot(to).kind)) to = -1;
                if (walk && can && !sel && !helpless && mounted < 0 && pressing < 0 && to >= 0 && item_target < 0 && item_hold <= 0 && throw_left < 0 &&
                    item_use_left < 0) {
                    pin_pulled = false;
                    if (chainsaw_voice && snd_ok) sounds.stop(chainsaw_voice, 0.2f);
                    chainsaw_voice = 0;
                    stash();
                    items::Held dropped;
                    if (inv.select(to, &dropped)) {
                        put_down(dropped);
                        equip();
                    }
                }
                // v1.0.6 [Bin] 0x103e0640 an M60 whose belt is empty is thrown away.
                if (inv.active() == items::kPrimary && inv.current().kind && inv.current().kind->spent(wstate) && walk && can && mounted < 0) {
                    stash();
                    const items::Held spent = inv.current();
                    inv.consume();
                    put_down(spent);
                    equip();
                    LOGI("player: %s is empty and gone", spent.kind->cls.c_str());
                }
                const items::Kind* hk = inv.current().kind;
                const bool gun = hk && hk->gun_like() && mounted < 0;
                if (endless_ammo && gun && inv.active() == items::kPrimary) wstate.reserve = -2;  // v1.0.6
                // v0.50: held by a special, the hands are busy too.
                wi.fire = gun && can && !sel && !helpless && !staggered_now && !s_reviving && pressing < 0 && (in.held & SCE_CTRL_RTRIGGER);
                // v0.50: with the kit out, attack2 at a hurt teammate in reach heals them instead.
                int heal_friend = -1;
                if (hk && hk->cls == "weapon_first_aid_kit" && can && !sel && !helpless && (in.held & SCE_CTRL_LTRIGGER)) {
                    const rcam::Basis hb = rcam::basis(cam);
                    const float he[3] = {cam.pos.x, cam.pos.y, cam.pos.z}, hf[3] = {hb.fwd.x, hb.fwd.y, hb.fwd.z};
                    heal_friend = bots.in_reach(he, hf, 96.f, player::Life::Alive);  // [Bin] player_use_radius
                    if (heal_friend >= 0 && bots.body(heal_friend).health >= 100.f && heal_who != heal_friend) heal_friend = -1;
                }
                wi.shove = can && pl.life == player::Life::Alive && !sel && !helpless && !s_reviving && pressing < 0 && mounted < 0 && heal_friend < 0 && (in.held & SCE_CTRL_LTRIGGER);
                wi.reload = gun && can && !sel && !helpless && !staggered_now && pressing < 0 && (in.pressed & btn::kReload);
                wi.in_air = !pl.mv.on_ground;
                wi.ducking = pl.mv.ducked;
                wi.down = floored;
                wi.dragged = held_now && held.pin == infected::Pin::Tongue;
                wi.speed = sqrtf(pl.mv.vel[0] * pl.mv.vel[0] + pl.mv.vel[1] * pl.mv.vel[1] + pl.mv.vel[2] * pl.mv.vel[2]);
                wi.view = sight.share();
                weapon::update(&wstate, wscript, shove_tune, wi, dt, &wev);
                {   // v1.0.6 [Bin] 0x103e0640 two seconds of the M60's fire: they have something to say about it
                    static float mg_for = 0;
                    const float was = mg_for;
                    mg_for = wi.fire && wstate.clip > 0 && hk && hk->cls == "weapon_rifle_m60" ? mg_for + dt : 0.f;
                    if (was < 2.f && mg_for >= 2.f) survivor_say(ent::kPlayerEntity, "MGUsed", {});
                }
                {   // v1.0.6 the scope
                    if (wev.anim == weapon::Anim::Reload || wev.anim == weapon::Anim::ReloadEmpty) sight.end();
                    const bool blocked = !pl.mv.on_ground || helpless || staggered_now || floored || pl.life != player::Life::Alive || weapon::reloading(wstate) || wev.shove;
                    const bool pressed = gun && can && !sel && !s_reviving && pressing < 0 && mounted < 0 && (in.pressed & btn::kZoom);
                    if (sight.update(dt, hk ? zoom::scope_of(hk->cls.c_str()) : zoom::Scope(), pressed, blocked)) play_at("Default.Zoom", kSndPlayer, nullptr);
                    pl.scoped = sight.narrowed();
                }
                // v0.62.8 the mounted guns: yours fires, the others follow whoever holds them.
                mount_shots = 0;
                for (int g = 0; g < gun_count; ++g) {
                    const bool mine = g == mounted;
                    bool manned = mine;
                    for (int b = 0; !mine && b < bots.count(); ++b) {
                        const player::Player& bp = bots.body(b);
                        if (bots.action(b) != net::BodyAction::MountedGun || mgun::nearest(mguns, gun_count, bp.mv.pos) != g) continue;
                        float y = bp.yaw, p = bp.pitch;
                        mgun::aim(mguns[g], &y, &p);
                        manned = true;
                    }
                    mgun::turn(mguns[g], manned, dt);
                    GunFx& gx = gun_fx[g];
                    gx.left = fmaxf(0.f, gx.left - dt);
                    const mgun::Step st = mgun::update(mguns[g], mine ? walk && !sel && (in.held & SCE_CTRL_RTRIGGER) : gx.left > 0.f, dt);
                    const int ge = mguns[g].entity;
                    if (st.started) ents.fire_output(ge, "OnFireStart");
                    if (st.stopped) ents.fire_output(ge, "OnFireStop");
                    // v1.1.0 [Bin] client.dll 0x10301140: one sound at a time, that goes on (its shots are a loop); the next ends it.
                    if (const mgun::Hum now = mgun::hum(mguns[g]); now != gx.hum) {
                        if (gx.voice) sounds.stop(gx.voice, now == mgun::Hum::None ? 0.2f : 0.f);
                        gx.voice = now == mgun::Hum::None ? 0 : play_at(mgun::sound_of(now), mine ? kSndPlayer : -1, mine ? nullptr : mguns[g].pos);
                        gx.hum = now;
                    }
                    if (st.overheated && mine) hints.fire(instr::Event("mounted_gun_overheated").set("userid", demo::HintFeed::player(1)));
                    if (st.overheated) LOGI("mounted gun: too hot");
                    if (mine && mguns[g].hot && (in.pressed & SCE_CTRL_RTRIGGER)) play_at("Default.ClipEmpty_Rifle", kSndPlayer, nullptr);
                    if (mine) mount_shots = st.shots;
                    if (mine && !(mguns[g].minigun && mguns[g].firing && mguns[g].spin >= mguns[g].rules().spin_fire))
                        mount_way[0] = mguns[g].yaw0 + mguns[g].aim_yaw, mount_way[1] = mguns[g].pitch0 + mguns[g].aim_pitch;
                    prop_anims.set_aim(ge, mguns[g].aim_yaw, mguns[g].aim_pitch);
                    if (mguns[g].minigun && fx_ok) {  // v1.0.1
                        const bool on = mguns[g].firing && mguns[g].spin >= mguns[g].rules().spin_fire;
                        particles::ControlPoint muzzle[2], shell;
                        if (on && prop_anims.attachment(ge, "muzzle_flash", ents, muzzle[0].pos, muzzle[0].axis)) {
                            // [Bin] its second point: where it points to, 10000 units off at most.
                            const float zero[3] = {0, 0, 0};
                            float end[3];
                            for (int k = 0; k < 3; ++k) end[k] = muzzle[0].pos[k] + muzzle[0].axis[0][k] * 10000.f;
                            coll::Trace t;
                            collision.trace(muzzle[0].pos, end, zero, zero, vmapfmt::MASK_SHOT, &t);
                            memcpy(muzzle[1].pos, t.end, sizeof muzzle[1].pos);
                            if (!gx.muzzle) gx.muzzle = fx.start("weapon_muzzle_flash_minigun", muzzle, 2);
                            else fx.move(gx.muzzle, 0, muzzle[0]), fx.move(gx.muzzle, 1, muzzle[1]);
                            if (prop_anims.attachment(ge, "shell", ents, shell.pos, shell.axis)) {
                                if (!gx.casings) gx.casings = fx.start("weapon_shell_casing_minigun", shell);
                                else fx.move(gx.casings, shell);
                            }
                        } else {
                            if (gx.muzzle) fx.stop(gx.muzzle);
                            if (gx.casings) fx.stop(gx.casings);
                            gx.muzzle = gx.casings = 0;
                        }
                        // v1.1.0 [Bin] 0x103014b0 what one sees of its bullets (mgun::Show): none of them is one of those that hit.
                        if (const uint8_t what = gx.show.step(on, dt); what && gx.muzzle) {
                            const float r = static_cast<float>(anim::next_random(&shot_rng) >> 8) / 16777216.f, a = static_cast<float>(anim::next_random(&shot_rng) >> 8) / 16777216.f;
                            float pitch = mguns[g].pitch0 + mguns[g].aim_pitch, yaw = mguns[g].yaw0 + mguns[g].aim_yaw;
                            mgun::stray(mguns[g].rules().spread, r, a, &pitch, &yaw);
                            const float py = yaw * 3.14159265f / 180.f, pp = pitch * 3.14159265f / 180.f, zero[3] = {0, 0, 0};
                            const float to[3] = {muzzle[0].pos[0] + cosf(pp) * cosf(py) * mgun::kShowReach, muzzle[0].pos[1] + cosf(pp) * sinf(py) * mgun::kShowReach,
                                                 muzzle[0].pos[2] - sinf(pp) * mgun::kShowReach};
                            coll::Trace t;
                            collision.trace(muzzle[0].pos, to, zero, zero, vmapfmt::MASK_SHOT, &t);
                            if (what & mgun::Show::kTracer) tracer(muzzle[0].pos, t.end, 0);
                            if ((what & mgun::Show::kHole) && decals_ok && t.fraction < 1.f && !t.start_solid && t.model < 0) {
                                const int dg = decals.group_for(decals.material(t.plane));
                                place_decal(dg >= 0 ? dg : decals.group_for('C'), t, static_cast<float>(anim::next_random(&shot_rng) % 360u));
                            }
                        }
                        // [Bin] and it smokes while it is too hot.
                        particles::ControlPoint hot;
                        if (mguns[g].hot && prop_anims.attachment(ge, "muzzle_flash", ents, hot.pos, hot.axis)) {
                            if (!gx.smoke) gx.smoke = fx.start("minigun_overheat_smoke", hot);
                            else fx.move(gx.smoke, hot);
                        } else if (gx.smoke) {
                            fx.stop(gx.smoke);
                            gx.smoke = 0;
                        }
                    }
                }
                // [SDK] the bullets leave along the aim as it is when the trigger is pulled
                // (eye angles plus the punch already there); the shot's own kick comes after
                // ([Data] VerticalPunch). Applying the kick first put every bullet 2 degrees
                // above the crosshair.
                shot_pitch = pl.pitch + pl.punch[0];
                shot_yaw = pl.yaw + pl.punch[1];
                if (wev.punch > 0) pl.punch[0] -= wev.punch;
                // [Data] the reload's sounds are events of the survivor's own reload gesture
                // (anim_gambler.mdl Reload_Standing_Pistol, ACT_RELOAD_PISTOL: 66 frames at 30 fps),
                // played at the gesture's own rate. [Ours] the gesture starts with the reload.
                if ((wev.anim == weapon::Anim::Reload || wev.anim == weapon::Anim::ReloadEmpty) && reload_chatter(ent::kPlayerEntity))
                    survivor_say(ent::kPlayerEntity, "PlayerReloading", {});
                if (wev.anim == weapon::Anim::Reload || wev.anim == weapon::Anim::ReloadEmpty) {
                    reload_snd_t = hk && hk->cls == "weapon_pistol" ? 0 : -1;  // v0.44: the other guns' reload sounds are not done yet
                    reload_snd_next = 0;
                } else if (wev.anim == weapon::Anim::Deploy) {
                    reload_snd_t = -1;
                }
                if (wev.anim != weapon::Anim::None && vm.active()) {
                    // [Data] v_pistolA's last-shot sequence "fire_last" has no activity of its own.
                    // v0.47: the shell loop at one cycle per shell ([Data] ReloadDuration).
                    float rate = 1.f;
                    if (wev.anim == weapon::Anim::ReloadLoop && wscript.reload_duration > 0) {
                        const float len = vm.duration("ACT_VM_RELOAD_LOOP");
                        if (len > 0) rate = len / wscript.reload_duration;
                    }
                    if (wi.down && (wev.anim == weapon::Anim::Reload || wev.anim == weapon::Anim::ReloadEmpty)) rate = 1.f / weapon::kDownReload;  // v1.0.1
                    // v0.50 [Data] v_dual_pistolA: the shots go right, left, right ... (fire_right
                    // ACT_VM_PRIMARYATTACK, fire_left ACT_VM_SECONDARYATTACK; the last shot's
                    // ACT_VM_DRYFIRE / ACT_VM_DRYFIRE_LEFT), each from its own gun.
                    const bool shot_anim = wev.anim == weapon::Anim::Fire || wev.anim == weapon::Anim::FireLast;
                    if (shot_anim && vm_dual) {
                        dual_left = !dual_left;
                        const char* act = wev.anim == weapon::Anim::Fire ? (dual_left ? "ACT_VM_SECONDARYATTACK" : "ACT_VM_PRIMARYATTACK")
                                                                         : (dual_left ? "ACT_VM_DRYFIRE_LEFT" : "ACT_VM_DRYFIRE");
                        if (!vm.play(act)) vm.play(weapon::anim_activity(wev.anim));
                    } else {
                        vm.play(weapon::anim_activity(wev.anim), wev.anim == weapon::Anim::FireLast ? "fire_last" : nullptr, rate);
                    }
                }
                laps.lap("weapon");  // v0.62.6 the gun's own update apart
                // v0.44: what is in hand when it is not a gun.
                item_clock += dt;
                const bool fire_down = walk && can && !sel && mounted < 0 && !helpless && !staggered_now && !s_reviving && (in.held & SCE_CTRL_RTRIGGER);  // v0.50: not while pinned
                const bool fire_press = fire_down && !item_was_down;
                item_was_down = fire_down;
                const bool standing = pl.life == player::Life::Alive;
                const float eye_i[3] = {cam.pos.x, cam.pos.y, cam.pos.z};
                const rcam::Basis ib = rcam::basis(cam);
                const float fwd_i[3] = {ib.fwd.x, ib.fwd.y, ib.fwd.z};
                if (heal_who != -2 && !(hk && hk->cls == "weapon_first_aid_kit")) {  // v0.50: put away mid-heal
                    if (heal_voice && snd_ok) sounds.stop(heal_voice, 0.1f);
                    heal_voice = 0;
                    heal_who = -2;
                    item_hold = 0;
                }
                if (item_use_left >= 0) {  // pills or adrenaline taken: the sequence ends, then the hand is empty
                    item_use_left -= dt;
                    if (item_use_left < 0) {
                        inv.consume();
                        equip();
                    }
                } else if (hk && !gun && (!hk->melee.empty() || hk->cls == "weapon_chainsaw")) {
                    // Melee: [Bin] melee_range 70; [Data] the script's refire_delay. [Obs] a swing
                    // kills a common infected; [Ours] the shove's cone, up to 4 of them.
                    const bool chainsaw = hk->cls == "weapon_chainsaw";
                    if (chainsaw) {
                        // [Bin] the chainsaw: chainsaw_damage 100 every chainsaw_hit_interval 0.1 s
                        // within chainsaw_attack_distance 50, chainsaw_attack_cone 30 degrees. [Data]
                        // clip_size 30: fuel. [Bin] one unit of fuel per second of revving (none while
                        // idling); empty, it is dropped and the pistol comes back ([Obs]). [Bin] once a
                        // second, idling or revving, it draws the commons within chainsaw_attract_distance 500.
                        static float attract = 0;
                        if ((attract -= dt) <= 0) {
                            attract = 1.f;
                            chars.alert_within(pl.mv.pos, 500.f);
                        }
                        pl.sawing = fire_down && standing;  // v0.66.1 [Bin] CChainsaw's state 3
                        if (pl.sawing) self_action = net::BodyAction::Saw;  // v1.0.6
                        // v1.0.6 [Bin] 0x103cb40d: after 2 s of cutting ([Ours] asked five times a second, not every frame).
                        const float sawed = sawing_for;
                        sawing_for = pl.sawing ? sawing_for + dt : 0.f;
                        if (sawing_for >= 2.f && static_cast<int>(sawing_for * 5.f) != static_cast<int>(sawed * 5.f)) survivor_say(ent::kPlayerEntity, "ChainsawUsed", {});
                        if (fire_down && standing) {
                            if (!snd_ok || !chainsaw_voice || !sounds.playing(chainsaw_voice)) chainsaw_voice = play_at("Chainsaw.FullThrottle", kSndPlayer, nullptr);
                            if (!s_rules.on(mutation::kFuel)) chainsaw_fuel_t += dt;  // v1.0.6
                            if (chainsaw_fuel_t >= 1.f) {
                                chainsaw_fuel_t -= 1.f;
                                if (--wstate.clip <= 0) {
                                    if (chainsaw_voice && snd_ok) sounds.stop(chainsaw_voice);
                                    chainsaw_voice = 0;
                                    play_at("Chainsaw.Die", kSndPlayer, nullptr);
                                    inv.consume();
                                    items::Held none;
                                    inv.take(catalog.find("weapon_pistol"), &none);
                                    inv.select(items::kSecondary, &none);
                                    equip();
                                    LOGI("chainsaw: out of fuel");
                                }
                            }
                            if (item_clock >= melee_next) {
                                melee_next = item_clock + 0.1f;
                                if (vm.active() && !vm.play("ACT_VM_SWINGHIT")) vm.play("ACT_VM_SWINGHARD");
                                int hits = 0;
                                chars.set_attacker(-1);
                                const int killed = chars.melee(eye_i, fwd_i, 50.f, cosf(30.f * 3.14159265f / 180.f), 100.f, 4, &hits);
                                chars.set_attacker(-2);
                                if (hits) play_at("Chainsaw.Gore", kSndPlayer, nullptr);
                                if (hits) saw_cuts_until = item_clock + 0.15f;  // v1.1.0 till its next bite
                                if (killed) LOGI("chainsaw: %d killed", killed);
                            }
                        } else if (chainsaw_voice && snd_ok && sounds.playing(chainsaw_voice)) {
                            sounds.stop(chainsaw_voice, 0.2f);
                            chainsaw_voice = 0;
                            play_at("Chainsaw.Idle", kSndPlayer, nullptr);
                        }
                    } else if (fire_down && standing && item_clock >= melee_next) {
                        // v0.47: [Data] the script's "primaryattacks" in turn (the bat: HITCENTER,
                        // HITLEFT, HITRIGHT, 0.9 s each), back to the first after [Bin]
                        // melee_combo_reset_time 1.2 s without a swing; the hit lands at the
                        // swing's "starttime". Before this every swing was the slow strong
                        // attack (ACT_VM_SWINGHARD, 1 s). [Ours] holding fire keeps swinging.
                        melee_next = item_clock + hk->refire;
                        if (s_net.active()) s_net.note_shot(survivor_name.c_str());  // v1.0.6 the others see the swing
                        if (item_clock - melee_last > 1.2f) melee_combo = 0;
                        melee_last = item_clock;
                        // v1.1.0 [Bin] 0x103ec343 its swish as it begins; then it sweeps (0x103ebe90).
                        if (!hk->swings.empty()) {
                            const items::Kind::Swing& sw = hk->swings[static_cast<size_t>(melee_combo) % hk->swings.size()];
                            melee_combo = (melee_combo + 1) % static_cast<int>(hk->swings.size());
                            if (vm.active() && !vm.play(sw.activity.c_str())) vm.play("ACT_VM_PRIMARYATTACK");
                            melee_swing.begin(sw.from, sw.to, sw.start, sw.end);
                            memcpy(melee_force, sw.force, sizeof melee_force);
                        } else {
                            if (vm.active() && !vm.play("ACT_VM_PRIMARYATTACK") && !vm.play("ACT_VM_HITCENTER")) vm.play("ACT_VM_SWINGHARD");
                            melee_swing.begin(swing::Side::E, swing::Side::W, 0.f, 0.2f);
                        }
                        melee_broke = false;
                        melee_flags = static_cast<uint8_t>((hk->slashes ? blow::kSlash : 0) | (hk->clubs ? blow::kClub : 0) | (hk->decapitates ? blow::kHeads : 0));
                        if (!hk->snd_miss.empty()) play_at(hk->snd_miss.c_str(), kSndPlayer, nullptr);
                    }
                    if (!standing || chainsaw) melee_swing.on = false;
                    if (melee_swing.on) {
                        const float vp_ = -asinf(fmaxf(-1.f, fminf(1.f, fwd_i[2]))) * 180.f / 3.14159265f, vy_ = atan2f(fwd_i[1], fwd_i[0]) * 180.f / 3.14159265f;
                        demo::InfectedCrowd::Swung hit;
                        chars.set_attacker(-1);
                        chars.swing(&melee_swing, dt, eye_i, vp_, vy_, melee_flags, melee_force, collision, &hit);
                        chars.set_attacker(-2);
                        // [Ours] what can break is struck once, as the swing begins to sweep.
                        if (!melee_broke && melee_swing.t >= melee_swing.start) {
                            melee_broke = true;
                            if (ents.stats().entities) {
                                const float reach[3] = {eye_i[0] + fwd_i[0] * 70.f, eye_i[1] + fwd_i[1] * 70.f, eye_i[2] + fwd_i[2] * 70.f};
                                ents.melee_car(eye_i, reach);  // v0.62.8
                                broken += static_cast<unsigned>(ents.damage_breakables_near(eye_i, fwd_i, 70.f, shove_tune.cone_cos, hk->damage > 0 ? hk->damage : 50.f, ent::System::kDmgMelee));
                            }
                        }
                        if (hit.met && !hk->snd_hit.empty()) play_at(hk->snd_hit.c_str(), kSndPlayer, nullptr);
                        if (hit.met) LOGI("melee: %d hit, %d killed", hit.met, hit.killed);
                    }
                } else if (hk && hk->slot == items::kKit && hk->cls != "weapon_first_aid_kit") {
                    // [Bin] upgrade_pack_use_duration 1.9 s held: the box goes down in front
                    // (upgradepack_max_drop_dist 30). [Bin] defibrillator_use_duration 3 s held on a
                    // dead survivor (v0.45: a bot) within player_use_radius 96 brings them back.
                    const bool defib = hk->cls == "weapon_defibrillator";
                    if (fire_down && standing && !defib) {
                        if (item_hold == 0) {  // v1.0.6 [Bin] 0x103d2610, 0x103d2650
                            play_at("Player.AmmoPackUse", kSndPlayer, nullptr);
                            script_event("upgrade_pack_begin", "userid", 1);
                        }
                        item_hold += dt;
                        if (item_hold >= 1.9f && pickups_ok) {
                            // v1.1.0 [Bin] 0x103d2710: 30 ahead (upgradepack_max_drop_dist) as far as there is room, on the
                            // ground up to 30 below; none there: where one stands. It faces as its survivor does.
                            const float yr = pl.yaw * 3.14159265f / 180.f, zero[3] = {0, 0, 0};
                            const float ahead[3] = {pl.mv.pos[0] + cosf(yr) * 30.f, pl.mv.pos[1] + sinf(yr) * 30.f, pl.mv.pos[2]};
                            coll::Trace out, ground;
                            collision.trace(pl.mv.pos, ahead, zero, zero, vmapfmt::MASK_SOLID, &out);
                            const float below[3] = {out.end[0], out.end[1], out.end[2] - 30.f};
                            collision.trace(out.end, below, zero, zero, vmapfmt::MASK_SOLID, &ground);
                            float at[3];
                            memcpy(at, ground.fraction < 1.f ? ground.end : pl.mv.pos, sizeof at);
                            const int type = hk->cls == "weapon_upgradepack_incendiary" ? 1 : 2;
                            if (s_net.client()) {  // v0.62.0
                                net::NetItem rq;
                                rq.op = net::ItemOp::Deploy;
                                rq.box = static_cast<uint8_t>(type);
                                memcpy(rq.pos, at, sizeof rq.pos);
                                rq.vec[1] = pl.yaw;
                                s_net.client_item_req(rq);
                            } else {
                                pickups.deploy_box(type, at, pl.yaw, kDataDir, render::TexFilter::Bilinear);
                            }
                            LOGI("upgrade pack: %s box deployed", type == 1 ? "incendiary" : "explosive");
                            memcpy(test_box, at, sizeof test_box);
                            script_event("upgrade_pack_used", "userid", 1, "upgradeid", type);
                            item_hold = 0;
                            inv.consume();
                            equip();
                        }
                    } else if (fire_down && standing && defib) {
                        const float yr = pl.yaw * 3.14159265f / 180.f, pr = pl.pitch * 3.14159265f / 180.f;
                        const float fwd[3] = {cosf(pr) * cosf(yr), cosf(pr) * sinf(yr), -sinf(pr)};
                        const float eye[3] = {cam.pos.x, cam.pos.y, cam.pos.z};
                        const int t = bots.in_reach(eye, fwd, 96.f, player::Life::Dead);
                        if (t < 0) {
                            if (fire_press) {
                                LOGI("defibrillator: no dead survivor in reach");
                                const int up = bots.in_reach(eye, fwd, 96.f, player::Life::Alive);  // v0.63.0 not that kind of help
                                if (up >= 0) script_event("defibrillator_used_fail", "userid", 1, "subject", up + 2);
                            }
                            item_hold = 0;
                        } else {
                            if (item_hold == 0) play_at("Defibrillator.UseStart", kSndPlayer, nullptr);
                            item_hold += dt;
                            if (item_hold >= 3.f) {
                                if (s_net.client()) s_net.client_help(net::HelpKind::Defib, bots.name(t));  // v0.62.0 the host does it
                                else player::defibrillate(bots.body(t)), brought_back(bots.body(t));
                                play_at("Defibrillator.Use", kSndPlayer, nullptr);
                                LOGI("defibrillator: %s is back", bots.name(t));
                                script_event("defibrillator_used", "userid", 1, "subject", t + 2);
                                item_hold = 0;
                                inv.consume();
                                equip();
                            }
                        }
                    } else {
                        item_hold = 0;
                    }
                } else if (hk && hk->slot == items::kThrowable) {
                    // [Obs] fire held pulls the pin (or lights the wick), letting go throws.
                    // [SDK, from memory] the CS grenade throw the game's grenades come from: the pitch
                    // eased 10 degrees up, speed (90 - pitch) * 6 up to 750, plus the thrower's velocity.
                    const char* suf = hk->cls == "weapon_pipe_bomb" ? "_PIPEBOMB" : "_MOLOTOV";
                    char act[48];
                    if (throw_left >= 0) {
                        throw_left -= dt;
                        if (throw_left < 0) {
                            inv.consume();
                            equip();
                        }
                    } else if (fire_press && standing) {
                        pin_pulled = true;
                        snprintf(act, sizeof act, "ACT_VM_PULLPIN%s", suf);
                        if (vm.active()) vm.play(act);
                    } else if (pin_pulled && !fire_down) {
                        pin_pulled = false;
                        snprintf(act, sizeof act, "ACT_VM_THROW%s", suf);
                        throw_left = vm.active() && vm.play(act) ? vm.duration(act) * 0.6f : 0.3f;
                        float pitch = pl.pitch;  // [SDK] down is positive
                        pitch = pitch < 0 ? -10.f + pitch * (80.f / 90.f) : -10.f + pitch * (100.f / 90.f);
                        float speed = (90.f - pitch) * 6.f;
                        if (speed > 750.f) speed = 750.f;
                        const float pr = pitch * 3.14159265f / 180.f, yr = pl.yaw * 3.14159265f / 180.f;
                        const float dir[3] = {cosf(pr) * cosf(yr), cosf(pr) * sinf(yr), -sinf(pr)};
                        float vel[3], from[3];
                        for (int k = 0; k < 3; ++k) {
                            vel[k] = dir[k] * speed + pl.mv.vel[k];
                            from[k] = eye_i[k] + dir[k] * 16.f;
                        }
                        if (pickups_ok && s_net.client()) {  // v0.62.0 the host throws it; it flies here as the host's
                            net::NetItem rq;
                            rq.op = net::ItemOp::Throw;
                            snprintf(rq.cls, sizeof rq.cls, "%s", hk->wire().c_str());
                            rq.flags = net::NetItem::kLive;
                            memcpy(rq.pos, from, sizeof rq.pos);
                            memcpy(rq.vec, vel, sizeof rq.vec);
                            s_net.client_item_req(rq);
                        } else if (pickups_ok) {
                            const int it = pickups.throw_item(inv.current(), from, vel, true, kDataDir, render::TexFilter::Bilinear);
                            pickups.set_owner(it, -1);
                        }
                        if (hk->cls == "weapon_molotov") play_at("Molotov.Throw", kSndPlayer, nullptr);
                        LOGI("throw: %s at %.0f units/s", hk->cls.c_str(), speed);
                        survivor_say(ent::kPlayerEntity, "ThrewGrenade",  // [Bin] 0x1024de90
                                     {{"GrenadeType", hk->cls == "weapon_molotov" ? "Molotov" : hk->cls == "weapon_pipe_bomb" ? "PipeBomb" : "VomitJar"}});
                        stat_add(survivor_name.c_str(), hk->cls == "weapon_molotov"     ? cstats::MolotovsUsed
                                                        : hk->cls == "weapon_pipe_bomb" ? cstats::PipebombsUsed
                                                                                         : cstats::BilesUsed);
                    }
                } else if (hk && hk->slot == items::kKit && hk->cls == "weapon_first_aid_kit") {
                    // [Bin] first_aid_kit_use_duration 5 s held; first_aid_heal_percent 0.8 of the
                    // missing health, up to first_aid_kit_max_heal 100; [Obs] it clears black and
                    // white. v0.50: attack heals the player, attack2 the teammate looked at (the same
                    // 5 s); [Obs] both stand still, a bar shows the time left, and letting go or the
                    // teammate leaving reach starts it over. [Data] Player.BandagingWounds plays.
                    int who = -2;
                    if (standing && heal_friend >= 0) who = heal_friend;
                    else if (standing && fire_down && pl.health < 100.f) who = -1;
                    if (fire_press && standing && who == -2 && pl.health >= 100.f) LOGI("first aid: already at full health");
                    if (who != heal_who) {
                        item_hold = 0;
                        if (heal_voice && snd_ok) sounds.stop(heal_voice, 0.1f);
                        heal_voice = who != -2 ? play_at("Player.BandagingWounds", kSndPlayer, nullptr) : 0;
                        heal_who = who;
                    }
                    if (who != -2) {
                        item_hold += dt;
                        if (item_hold >= 5.f) {
                            player::Player& p = who == -1 ? pl : bots.body(who);
                            if (s_net.client() && who == -1) s_net.client_item(net::ItemUse::KitSelf);  // v0.61.0
                            if (s_net.client() && who >= 0) s_net.client_help(net::HelpKind::HealOther, bots.name(who));  // v0.62.0
                            player::use_kit(p);
                            script_event("heal_success", "userid", 1, "subject", who < 0 ? 1 : who + 2);  // v0.53.6
                            if (who == -1) LOGI("first aid: health %.0f", p.health);
                            else {
                                LOGI("first aid: %s healed to %.0f", bots.name(who), p.health);
                                game_feed.notice("#L4D_OnAwardMedic", demo::survivor_shown_name(survivor_name.c_str()),
                                                 demo::survivor_shown_name(bots.name(who)));
                            }
                            item_hold = 0;
                            heal_who = -2;
                            heal_voice = 0;
                            inv.consume();
                            equip();
                        }
                    }
                } else if (hk && hk->slot == items::kPills) {
                    // [Bin] pain_pills_health_value 50 (adrenaline_health_buffer 25) temporary health,
                    // not taken at pain_pills_health_threshold 99 or more; [Ours] up to 100 in all.
                    const bool adren = hk->cls == "weapon_adrenaline";
                    if (fire_press && standing && pl.health + pl.temp_health < 99.f) {
                        if (s_net.client()) s_net.client_item(adren ? net::ItemUse::Adrenaline : net::ItemUse::Pills);  // v0.61.0
                        player::use_pills(pl, adren);  // v0.65.0 adrenaline's 15 s too
                        if (s_rules.on(mutation::kFades) && !adren) pl.incap_count = 0;  // v1.0.6 [Bin] 0x103dd83d
                        stat_add(survivor_name.c_str(), adren ? cstats::AdrenalinesUsed : cstats::PillsUsed);  // v0.60.0
                        if (!hk->snd_shot.empty()) play_at(hk->snd_shot.c_str(), kSndPlayer, nullptr);
                        const char* act = adren ? "ACT_VM_USE" : "ACT_VM_USE_PAINPILLS";
                        item_use_left = vm.active() && vm.play(act) ? vm.duration(act) : 0.5f;
                        LOGI("%s: temporary health %.0f", adren ? "adrenaline" : "pills", pl.temp_health);
                        script_event(adren ? "adrenaline_used" : "pills_used", "userid", 1, "subject", 1);
                    }
                } else if (hk && hk->slot == items::kCarried) {
                    // v1.0.6 [Bin] game/carry.h: a point_prop_use_target takes the cola or a gas can while fire is held
                    // (OnUseStarted, then OnUseFinished; let go: OnUseCancelled). Once begun it goes on for as long as
                    // the button is down: who does it stands still.
                    const carry::Rule* rule = carry::rule(hk->cls.c_str());
                    int t = fire_down && rule && item_target >= 0 && ents.alive(item_target) ? item_target : -1;
                    if (fire_down && t < 0 && rule && !use_targets.empty()) {
                        static std::vector<carry::Target> there;
                        there.clear();
                        for (carry::Target& u : use_targets) {
                            if (!ents.alive(u.entity)) continue;
                            ents.position(u.entity, u.at);
                            there.push_back(u);
                        }
                        const int k = carry::find(*rule, eye_i, fwd_i, there.data(), static_cast<int>(there.size()),
                                                  [](void* c, const float a[3], const float b[3]) {
                            const float zero[3] = {0, 0, 0};
                            coll::Trace s;
                            static_cast<const coll::World*>(c)->trace(a, b, zero, zero, 0x608bu, &s);  // [Bin] what a view does not go through
                            return s.fraction >= 1.f;
                        }, &collision);
                        if (k >= 0) t = there[static_cast<size_t>(k)].entity;
                        if (fire_press && t < 0) {  // v0.51.5: why it did not start
                            float best = 1e9f, best_cos = 0;
                            for (const carry::Target& u : there) {
                                const float d[3] = {u.at[0] - eye_i[0], u.at[1] - eye_i[1], u.at[2] - eye_i[2]};
                                const float len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                                if (len >= best) continue;
                                best = len;
                                best_cos = len > 0 ? (d[0] * fwd_i[0] + d[1] * fwd_i[1] + d[2] * fwd_i[2]) / len : 1.f;
                            }
                            LOGI("carry: fire with %s, the nearest place for it is %.0f units away (at most %.0f), %.2f in view (at least %.2f)", hk->cls.c_str(),
                                 best, rule->range, best_cos, rule->tolerance);
                        }
                    }
                    if (item_target >= 0 && t != item_target) {
                        // v0.51.6 [Data] game_sounds_player.txt; [Bin] the PlayerPourCancelled concept.
                        if (hk->cls == "weapon_gascan") {
                            play_at("Player.UsingGasCanStop", kSndPlayer, nullptr);
                            survivor_say(ent::kPlayerEntity, "PlayerPourCancelled", {});
                        }
                        ents.fire_output(item_target, "OnUseCancelled");
                        item_target = -1;
                        item_hold = 0;
                    }
                    if (t >= 0) {
                        if (item_target < 0) {
                            item_target = t;
                            item_hold = 0;
                            ents.fire_output(t, "OnUseStarted");
                            // v0.51.6 [Data] Player.UsingGasCan / Player.UsingColaBottles (the
                            // carried prop's use sound); [Bin] the PlayerPourStarted concept.
                            play_at(hk->cls == "weapon_gascan" ? "Player.UsingGasCan" : "Player.UsingColaBottles", kSndPlayer, nullptr);
                            if (hk->cls == "weapon_gascan") survivor_say(ent::kPlayerEntity, "PlayerPourStarted", {});
                            else survivor_say(ent::kPlayerEntity, "PlayerUsingColaBottles", {});  // v1.0.6 [Bin] 0x103cc580
                            LOGI("carry: delivering to entity %d", t);
                        }
                        item_hold += dt;
                        if (item_hold >= rule->duration * (pl.adrenaline > 0 ? 0.5f : 1.f)) {  // v1.0.6 [Bin] adrenaline_backpack_speedup
                            ents.fire_output(t, "OnUseFinished");
                            // v0.51.5 [Bin] a gas can poured scores for the team: info_director's
                            // OnTeamScored (c1m4: GasCanPoured() and the gascan branch). [Ours]
                            // the cola (c2m1's gun shop) does not score.
                            if (hk->cls == "weapon_gascan") {
                                for (int de : use_targets_director) ents.fire_output(de, "OnTeamScored");
                                survivor_say(ent::kPlayerEntity, "PlayerPourFinished", {});
                            }
                            LOGI("carry: delivered");
                            item_target = -1;
                            item_hold = 0;
                            inv.consume();
                            equip();
                        }
                    } else if (fire_press && pickups_ok) {
                        // [Obs] fire away from a target throws it.
                        float vel[3] = {0, 0, 0}, from[3];
                        leave_hands(hk, true, eye_i, from, vel);
                        char act[48];
                        snprintf(act, sizeof act, "ACT_VM_THROW_GASCAN");
                        if (vm.active()) vm.play(act);
                        let_go(inv.current(), from, vel);
                        inv.consume();
                        equip();
                    }
                }
            }
            // v0.45: reviving a downed bot: use held, for [Bin] survivor_revive_duration 5 s (half
            // with adrenaline). v0.65.0 or one that hangs from an edge: whom by the game's own rule
            // (SurvivorBots::down_in_use), and it goes on while the helper is within 125 of them.
            {
                static int revive_bot = -1;
                int t = -1;
                const bool wants = pl.life == player::Life::Alive && !helpless && !pl.hang.on && heal_who == -2 && pressing < 0 && (in.held & btn::kUse) && !(in.held & SCE_CTRL_SELECT);
                if (wants && revive_bot >= 0 && revive_bot < bots.count() && bots.body(revive_bot).life == player::Life::Incapacitated) {
                    float at[3];
                    SurvivorBots::lift_point(bots.body(revive_bot), at);
                    const float d[3] = {at[0] - pl.mv.pos[0], at[1] - pl.mv.pos[1], at[2] - pl.mv.pos[2]};
                    if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] <= 125.f * 125.f) t = revive_bot;
                }
                if (wants && t < 0) t = lift;  // v0.66.0 the search that USE makes for everything
                if (t != revive_bot) {
                    revive_bot = t;
                    revive_hold = 0;
                    if (t >= 0) LOGI("reviving %s", bots.name(t));
                }
                s_reviving = t >= 0;
                s_reviving_who = t;
                revive_takes = 5.f *  // [Bin] survivor_revive_duration
                                (pl.adrenaline > 0 ? pl.tune.adrenaline_help : 1.f);
                if (t >= 0 && (revive_hold += dt) >= revive_takes) {
                    const bool hung = bots.body(t).hang.on;
                    if (s_net.client()) s_net.client_help(net::HelpKind::Revive, bots.name(t));  // v0.62.0 the host does it
                    else bots.revive(t, collision, map.nav.ok() ? &map.nav : nullptr);
                    LOGI("revived %s%s", bots.name(t), hung ? " (over the edge)" : "");
                    { script_event("revive_success", "userid", 1, "subject", t + 2); }
                    revive_bot = -1;
                    revive_hold = 0;
                    s_reviving = false;
                    s_reviving_who = -2;
                }
            }
            // v0.44: thrown things, fires and lures.
            if (pickups_ok && map.ok) {
                pk_events.clear();
                laps.lap("player");
                {
                    // v0.62.8 what a launched grenade bursts on besides the world.
                    struct BodyCtx {
                        demo::InfectedCrowd* chars;
                        ent::System* ents;
                        SurvivorBots* bots;
                    };
                    static BodyCtx body_ctx;
                    body_ctx = {&chars, &ents, &bots};
                    pickups.body_ctx = &body_ctx;
                    pickups.body_hit = [](void* c, const float a[3], const float b[3]) {
                        BodyCtx& x = *static_cast<BodyCtx*>(c);
                        float best = 2.f, f = 1.f;
                        int g = 0, hb = -1;
                        if (x.chars->trace(a, b, &f, &g, nullptr, 0, &hb) >= 0) best = f;
                        f = 2.f;
                        if (x.ents->stats().entities && x.ents->trace_breakable(a, b, &f) >= 0 && f < best) best = f;
                        f = 2.f;
                        if (x.bots->count() && x.bots->trace(a, b, &f) >= 0 && f < best) best = f;
                        return best;
                    };
                }
                pickups.update(dt, collision, ents, &pk_events);
                if (scavenge_hud.scored(ents.scavenge())) play_at("Scavenge.point_scored", -1, nullptr);  // v0.67.0
                laps.lap("pickups");
                {   // v1.1.0 [Ours] what may be in hand next is made ready, one step each quarter of a second: what is carried, the
                    // pistol of who goes down, what lies nearest.
                    static float look = 0;
                    if (shaders_ok && !pl_absent && (look -= dt) <= 0) {
                        look = 0.25f;
                        const auto soon = [&](const items::Kind* k, bool dual, bool now) {
                            if (!k || k->view.empty()) return false;
                            const Hands h = hands(k, dual);
                            return vm.foresee(kDataDir, h.view.c_str(), h.arms.c_str(), render::TexFilter::Bilinear, now) ||
                                   (now && pickups.foresee(k, kDataDir, render::TexFilter::Bilinear));
                        };
                        bool did = false;
                        for (int s = 0; s < items::kSlots && !did; ++s) did = soon(inv.slot(s).kind, inv.slot(s).state.dual, true);
                        const items::Kind* const pistol = catalog.find("weapon_pistol");
                        const items::Held& second = inv.slot(items::kSecondary);
                        if (!did && second.kind != pistol) did = soon(pistol, false, true);
                        const items::Kind* near = nullptr;
                        float best = 200.f * 200.f;
                        for (int i = 0; i < pickups.count() && !did; ++i) {
                            const items::Kind* const k = pickups.kind(i);
                            float at[3];
                            if (!k || k->view.empty() || !pickups.position(i, ents, at)) continue;
                            const float d[3] = {at[0] - pl.mv.pos[0], at[1] - pl.mv.pos[1], at[2] - pl.mv.pos[2]}, d2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
                            if (d2 >= best || (k == inv.slot(k->slot).kind && k != pistol)) continue;
                            best = d2, near = k;
                        }
                        if (near) soon(near, near == pistol && second.kind == pistol && !near->view_dual.empty(), false);
                    }
                }
                laps.lap("hands ahead");
                for (const Pickups::Event& e : pk_events) {
                    const std::string& c = e.kind ? e.kind->cls : std::string();
                    if (e.type == Pickups::Event::Beep) {
                        play_at("PipeBomb.TimerBeep", -1, e.pos);
                        // [Data] the beep's GameData Reaction "SeekAndDestroy"; [Bin] heard within
                        // z_force_attack_from_sound_range 750, the hearers go for the bomb.
                        chars.hear_lure(e.pos, 750.f);
                    } else if (e.type == Pickups::Event::Bounce) {
                        if (c == "weapon_pipe_bomb") play_at("PipeBomb.Bounce", -1, e.pos);
                    } else if (e.type == Pickups::Event::Explode) {
                        bomb(e.pos, nullptr, "BaseGrenade.Explode", e.by);
                    } else if (c == "weapon_grenade_launcher") {
                        launcher_blast(e.pos, e.upgrade, e.by);
                    } else if (c == "weapon_molotov") {
                        fx_at("molotov_explosion", e.pos);
                        start_fire(e.pos, fire::kMaxFlames, false, e.normal, e.push, e.by);
                    } else if (c == "weapon_vomitjar") {
                        // [Bin] vomitjar_radius 110, vomitjar_duration_infected_bot 20 s. [Bin] the
                        // splash places an info_goal_infected_chase, whose InfectedChaseGoal.Attract
                        // has [Data] GameData Reaction "ChaseFromAnywhere": every common comes,
                        // however far.
                        fx_at("vomit_jar", e.pos);
                        const int n = chars.bile(e.pos, 110.f, 20.f, 1e9f);
                        LOGI("bile: %d infected covered", n);
                    }
                }
                for (int i = 0; fx_ok && i < pickups.count(); ++i) {  // v1.1.0 whoever threw it
                    const items::Kind* const live = pickups.live_kind(i);
                    const bool pipe = live && live->cls == "weapon_pipe_bomb";
                    if (!pipe && !(live && live->cls == "weapon_molotov")) continue;
                    bool has = false;
                    for (const FollowFx& f : follow_fx) has = has || f.item == i;
                    float p[3];
                    if (has || !pickups.position(i, ents, p)) continue;
                    if (pipe) follow_fx.push_back({i, {fx_at("weapon_pipebomb_fuse", p), fx_at("weapon_pipebomb_blinking_light", p)}, {"fuse", "pipebomb_light"}});
                    else follow_fx.push_back({i, {fx_at("weapon_molotov_thrown", p), 0}, {"wick", nullptr}});
                }
                for (size_t k = 0; k < follow_fx.size();) {
                    FollowFx& f = follow_fx[k];
                    float p[3];
                    if (!fx_ok || !pickups.live_kind(f.item) || !pickups.position(f.item, ents, p)) {
                        if (fx_ok && f.fx[0]) fx.stop(f.fx[0]);
                        if (fx_ok && f.fx[1]) fx.kill(f.fx[1]);  // the light goes out with the bomb
                        follow_fx[k] = follow_fx.back();
                        follow_fx.pop_back();
                        continue;
                    }
                    for (int w = 0; w < 2; ++w) {
                        if (!f.fx[w]) continue;
                        particles::ControlPoint cp;
                        if (!pickups.attachment(f.item, f.at[w], cp.pos, cp.axis)) memcpy(cp.pos, p, sizeof cp.pos);
                        fx.move(f.fx[w], cp);
                    }
                    ++k;
                }
                // Whining oxygen tanks go off after their delay.
                for (size_t k = 0; k < whines.size();) {
                    if ((whines[k].left -= dt) > 0) {
                        ++k;
                        continue;
                    }
                    float at[3];
                    const items::Kind* wk = pickups.kind(whines[k].item);
                    const int by = pickups.owner(whines[k].item);
                    pickups.destroy(whines[k].item, ents, at);
                    prop_goes_off(wk, at, by);
                    whines[k] = whines.back();
                    whines.pop_back();
                }
                run_barrels();  // v0.66.0
                for (std::vector<int> now; !going_off.empty();) {  // v0.65.0 what blasts and fires set off
                    now.swap(going_off);
                    for (const int pk : now) set_off(pk);
                    now.clear();
                }
                // The pipe bomb (or whining tank) the hearers run to (hear_lure).
                float lure[3];
                if (pickups.live_pipe_bomb(lure)) chars.set_lure(lure);
                else if (!whines.empty() && pickups.position(whines[0].item, ents, lure)) chars.set_lure(lure);
                else chars.set_lure(nullptr);
                // Fires: spread, set commons alight, burn the survivor ([Bin] inferno_damage 40 a second).
                // v0.65.0 [Bin] what a fire touches takes its damage five times a second
                // (fire::Inferno::bites, touches): the infected catch fire, survivors, doors and
                // whatever else breaks are hurt, gas cans and tanks go off.
                fire_ground = {&collision, &map.nav, false};
                for (int i = 0; i < 4; ++i) {
                    fire::Inferno& inf = infernos[i];
                    if (!inf.active()) continue;
                    inf.update(dt, fire::ground(&fire_ground));
                    // v0.66.2 [Bin] client.dll 0x102925d0: one effect for all of it, a control point a piece.
                    spread_fx("molotov_groundfire", inf, &fire_fx[i], &fire_shown[i], !fire_of_crackers[i]);
                    if (!inf.active()) {
                        if (fire_fx[i] && fx_ok) fx.stop(fire_fx[i]);
                        fire_fx[i] = 0;
                        play_at("Inferno.FadeOut", -1, inf.origin());
                    }
                    const float burn = inf.active() ? inf.burn() : 0.f;
                    if (burn <= 0) continue;
                    chars.ignite_in(inf, 30.f);  // [Bin] z_burning_lifetime 30
                    for (int b = -1; b < (bots_ok ? bots.count() : 0); ++b) {
                        player::Player& p = b < 0 ? pl : bots.body(b);
                        if (p.life == player::Life::Dead) continue;
                        const float mn[3] = {p.mv.pos[0] - 16.f, p.mv.pos[1] - 16.f, p.mv.pos[2]};
                        const float mx[3] = {p.mv.pos[0] + 16.f, p.mv.pos[1] + 16.f, p.mv.pos[2] + move::hull_height(p.mv, p.mp)};
                        if (!inf.touches(mn, mx, fire::map_clear, &fire_ground)) continue;
                        dmg::Info d;  // player::take_damage scales it by the difficulty
                        d.amount = burn;
                        d.type = dmg::kBurn;
                        d.attacker = dmg::Attacker::World;
                        if (fire_by[i] >= -1) d.by = dmg::By::survivor(fire_by[i]);  // v1.0.3
                        player::take_damage(p, d);
                    }
                    if (s_net.client()) continue;  // the host's fire burns the map's things
                    float lo[3], hi[3], at[fire::kMaxFlames][3];
                    if (ents.stats().entities && inf.box(lo, hi)) broken_extra += static_cast<unsigned>(ents.burn(at, inf.centres(at), fire::kReach, lo, hi, burn));
                    int near[64];
                    const int nn = pickups_ok ? pickups.explosives(ents, near, 64) : 0;
                    for (int k = 0; k < nn; ++k)
                        if (pickups.box(near[k], ents, lo, hi) && inf.touches(lo, hi) && pickups.hurt_explosive(near[k], burn)) going_off.push_back(near[k]);
                }
                // v0.45: effects on the bodies: [Data] burning_character on a burning common,
                // boomer_vomit_infected on a biled one (particles/*.pcf), following each by its id.
                if (fx_ok) {
                    struct BodyFx {
                        uint32_t id;
                        uint8_t kind;  // 0 fire, 1 bile, 2 spit (v0.50)
                        int fx;
                        bool seen;
                    };
                    static std::vector<BodyFx> body_fx;
                    struct PoolFx {  // v0.66.2 the Spitter's acid
                        uint32_t id;
                        int fx, shown, sound;
                        bool seen;
                        float at[3];
                    };
                    static std::vector<PoolFx> pool_fx;
                    struct TongueFx {  // v1.0.1
                        uint32_t id;
                        int fx;
                        bool seen;
                        particles::ControlPoint cp[2];
                    };
                    static std::vector<TongueFx> tongue_fx;
                    struct ClipFx {  // v1.0.6 what a clip hung on a point of an infected
                        uint32_t uid;
                        int point, fx;
                        bool on_body;  // v1.1.0
                    };
                    static std::vector<ClipFx> clip_fx;
                    struct RockFx {  // v1.0.6 what goes with a Tank's rock: chips and dust, and the sound of its flight
                        uint32_t id;
                        int fx, sound;
                        bool seen;
                    };
                    static std::vector<RockFx> rock_fx;
                    if (body_fx_reset) {
                        for (const ClipFx& f : clip_fx) fx.stop(f.fx);
                        clip_fx.clear();
                        for (const RockFx& f : rock_fx) {
                            if (f.fx) fx.stop(f.fx);
                            if (f.sound) sounds.stop(f.sound, 0.1f);
                        }
                        rock_fx.clear();
                        for (const BodyFx& f : body_fx)
                            if (f.fx) fx.stop(f.fx);
                        body_fx.clear();
                        for (const PoolFx& p : pool_fx) {
                            if (p.fx) fx.stop(p.fx);
                            if (p.sound) sounds.stop(p.sound, 0.1f);
                        }
                        pool_fx.clear();
                        for (const TongueFx& t : tongue_fx)
                            if (t.fx) fx.kill(t.fx);
                        tongue_fx.clear();
                        body_fx_reset = false;
                    }
                    for (BodyFx& f : body_fx) f.seen = false;
                    static float bpos[demo::kMaxAgents][3];
                    static uint32_t bids[demo::kMaxAgents];
                    for (uint8_t kind = 0; kind < 2; ++kind) {
                        const int n = kind == 0 ? chars.burning(bpos, demo::kMaxAgents, bids) : chars.biled(bpos, demo::kMaxAgents, bids);
                        for (int k = 0; k < n; ++k) {
                            const float at[3] = {bpos[k][0], bpos[k][1], bpos[k][2] + 36.f};
                            BodyFx* found = nullptr;
                            for (BodyFx& f : body_fx)
                                if (f.id == bids[k] && f.kind == kind) found = &f;
                            if (!found) {
                                body_fx.push_back({bids[k], kind, fx_at(kind == 0 ? "burning_character" : "boomer_vomit_infected", at), true});
                                continue;
                            }
                            found->seen = true;
                            if (found->fx && fx.alive(found->fx)) {
                                particles::ControlPoint cp;
                                memcpy(cp.pos, at, sizeof cp.pos);
                                fx.move(found->fx, cp);
                            } else {
                                found->fx = fx_at(kind == 0 ? "burning_character" : "boomer_vomit_infected", at);
                            }
                        }
                    }
                    // v0.50: the specials' effects: one-offs, then the spit in flight and the acid
                    // pools, each followed by its own effect while it lasts.
                    {
                        demo::InfectedCrowd::FxEvent fe[16];
                        const int nf = chars.take_fx(fe, 16);
                        for (int k = 0; k < nf; ++k) {
                            particles::ControlPoint cp;
                            memcpy(cp.pos, fe[k].pos, sizeof cp.pos);
                            const float yr = fe[k].yaw * 3.14159265f / 180.f;
                            const float f[3] = {cosf(yr), sinf(yr), 0}, l[3] = {-sinf(yr), cosf(yr), 0}, u[3] = {0, 0, 1};
                            memcpy(cp.axis[0], f, 12);
                            memcpy(cp.axis[1], l, 12);
                            memcpy(cp.axis[2], u, 12);
                            if (fe[k].turned) memcpy(cp.axis, fe[k].axis, sizeof cp.axis);  // v1.0.6
                            const int made = fe[k].name ? fx.start(fe[k].name, cp) : 0;
                            if (made && fe[k].uid) clip_fx.push_back({fe[k].uid, fe[k].point, made, fe[k].on_body});
                            if (fe[k].thud) play_at("HulkZombie.ThrownProjectileHit", -1, fe[k].pos);  // v1.0.6 [Bin] 0x10368a3e
                            // v0.66.0 [Bin] a Boomer bursting (server.dll 0x10382600), a Tank's rock (0x10368400).
                            if (fe[k].thud || (fe[k].name && !strcmp(fe[k].name, "boomer_explode")))
                                shake_at(fe[k].pos, 50.f, 150.f, 1.f, 750.f);
                        }
                        for (size_t k = 0; k < clip_fx.size();) {  // v1.0.6
                            particles::ControlPoint cp;
                            const bool on = fx.alive(clip_fx[k].fx);
                            if (on && chars.point_on(clip_fx[k].uid, clip_fx[k].point, cp.pos, cp.axis, clip_fx[k].on_body)) {
                                fx.move(clip_fx[k++].fx, cp);
                                continue;
                            }
                            if (on && clip_fx[k].on_body && chars.has(clip_fx[k].uid)) {  // out of sight: it goes on where it was
                                ++k;
                                continue;
                            }
                            if (on) fx.stop(clip_fx[k].fx);
                            clip_fx[k] = clip_fx.back();
                            clip_fx.pop_back();
                        }
                        demo::InfectedCrowd::RockSeen rk[8];
                        const int nr = chars.rocks_seen(rk, 8);
                        for (RockFx& f : rock_fx) f.seen = false;
                        for (int k = 0; k < nr; ++k) {
                            RockFx* f = nullptr;
                            for (RockFx& o : rock_fx)
                                if (o.id == rk[k].id) f = &o;
                            if (!f) {
                                const int made = fx_at(rk[k].trunk ? "tank_rock_throw_stump" : "tank_rock_throw_rock", rk[k].pos);
                                rock_fx.push_back({rk[k].id, made, rk[k].flies ? play_at("HulkZombie.Throw.FlyLoop", -1, rk[k].pos) : 0, true});
                                continue;
                            }
                            f->seen = true;
                            if (f->sound) sounds.move(f->sound, rk[k].pos);
                            particles::ControlPoint cp;
                            memcpy(cp.pos, rk[k].pos, sizeof cp.pos);
                            if (f->fx && fx.alive(f->fx)) fx.move(f->fx, cp);
                        }
                        for (size_t k = 0; k < rock_fx.size();) {
                            if (rock_fx[k].seen) {
                                ++k;
                                continue;
                            }
                            if (rock_fx[k].fx) fx.stop(rock_fx[k].fx);
                            if (rock_fx[k].sound) sounds.stop(rock_fx[k].sound, 0.05f);
                            rock_fx[k] = rock_fx.back();
                            rock_fx.pop_back();
                        }
                        float sp_pos[8][3];
                        uint32_t sp_id[8];
                        const int nb = chars.take_bounces(sp_pos, 8);
                        for (int k = 0; k < nb; ++k) play_at("SpitProjectile.Bounce", -1, sp_pos[k]);
                        const int ns = chars.spit_blobs(sp_pos, 8, sp_id);
                        for (int k = 0; k < ns; ++k) {
                            BodyFx* found = nullptr;
                            for (BodyFx& f : body_fx)
                                if (f.id == sp_id[k] && f.kind == 2) found = &f;
                            if (!found) {
                                body_fx.push_back({sp_id[k], 2, fx_at("spitter_projectile", sp_pos[k]), true});
                                continue;
                            }
                            found->seen = true;
                            particles::ControlPoint cp;
                            memcpy(cp.pos, sp_pos[k], sizeof cp.pos);
                            if (found->fx) fx.move(found->fx, cp);
                        }
                        // v0.66.2 [Bin] client.dll 0x102925d0: a pool is one effect, a control point a piece;
                        // it hisses from the start (server.dll 0x10384bbd) and fades out at its end.
                        for (PoolFx& p : pool_fx) p.seen = false;
                        for (int k = 0; k < chars.acid_count(); ++k) {
                            uint32_t id = 0;
                            const fire::Inferno& f = chars.acid(k, &id);
                            PoolFx* p = nullptr;
                            for (PoolFx& q : pool_fx)
                                if (q.id == id) p = &q;
                            if (!p) {
                                pool_fx.push_back({id, 0, 0, play_at("SpitterZombie.Acid", -1, f.origin()), true, {}});
                                p = &pool_fx.back();
                                memcpy(p->at, f.origin(), sizeof p->at);
                            }
                            p->seen = true;
                            spread_fx("spitter_areaofdenial", f, &p->fx, &p->shown, false);
                        }
                        for (size_t k = 0; k < pool_fx.size();) {
                            if (pool_fx[k].seen) {
                                ++k;
                                continue;
                            }
                            if (pool_fx[k].fx) fx.stop(pool_fx[k].fx);
                            if (pool_fx[k].sound) sounds.stop(pool_fx[k].sound, 0.1f);
                            play_at("SpitterZombie.Acid.fadeout", -1, pool_fx[k].at);
                            pool_fx[k] = pool_fx.back();
                            pool_fx.pop_back();
                        }
                    }
                    // v1.0.1 [Bin] client.dll 0x1028f770: while a Smoker's tongue is out it is an effect from his
                    // mouth to its tip, the back of whoever it holds; let go, it falls where it was.
                    {
                        demo::InfectedCrowd::Tongue tg[4];
                        const int nt = chars.tongues(tg, 4);
                        for (TongueFx& t : tongue_fx) t.seen = false;
                        for (int k = 0; k < nt; ++k) {
                            TongueFx* t = nullptr;
                            for (TongueFx& u : tongue_fx)
                                if (u.id == tg[k].id) t = &u;
                            const bool made = !t;
                            if (made) tongue_fx.push_back({tg[k].id, 0, true, {}}), t = &tongue_fx.back();
                            t->seen = true;
                            memcpy(t->cp[0].pos, tg[k].from, sizeof tg[k].from);
                            memcpy(t->cp[1].pos, tg[k].to, sizeof tg[k].to);
                            if (tg[k].who >= -1 && tg[k].who < bots.count()) {
                                const player::Player& held = tg[k].who < 0 ? pl : bots.body(tg[k].who);
                                if (!bots.back_of(tg[k].who, held.mv.pos, t->cp[1].pos)) {  // [Ours] not drawn: about there
                                    const float yr = held.yaw * 3.14159265f / 180.f;
                                    t->cp[1].pos[0] = held.mv.pos[0] - cosf(yr) * 6.f;
                                    t->cp[1].pos[1] = held.mv.pos[1] - sinf(yr) * 6.f;
                                    t->cp[1].pos[2] = held.mv.pos[2] + (held.mv.ducked ? 32.f : 48.f);
                                }
                            }
                            if (!t->fx || !fx.alive(t->fx)) t->fx = fx.start("smoker_tongue", t->cp, 2);
                            else fx.move(t->fx, 0, t->cp[0]), fx.move(t->fx, 1, t->cp[1]);
                            if (made) LOGI("tongue: out, effect %d", t->fx);
                        }
                        for (size_t k = 0; k < tongue_fx.size();) {
                            if (tongue_fx[k].seen) {
                                ++k;
                                continue;
                            }
                            if (tongue_fx[k].fx) fx.kill(tongue_fx[k].fx), fx.start("smoker_tongue_fall", tongue_fx[k].cp, 2);
                            tongue_fx[k] = tongue_fx.back();
                            tongue_fx.pop_back();
                        }
                    }
                    // v0.66.0 [Bin] client.dll 0x1025d780: the bile on another survivor, for 17 s of
                    // the time it lasts (the player's own runs down the view instead).
                    for (int k = 0; k < bots.count(); ++k) {
                        const float left = chars.bile_left(k);
                        if (left <= 0 || chars.tuning().sp.bile_time - left >= 17.f || bots.body(k).life == player::Life::Dead) continue;
                        const float* p = bots.body(k).mv.pos;
                        const float at[3] = {p[0], p[1], p[2] + 36.f};
                        BodyFx* found = nullptr;
                        for (BodyFx& f : body_fx)
                            if (f.id == static_cast<uint32_t>(k) && f.kind == 4) found = &f;
                        if (!found) {
                            body_fx.push_back({static_cast<uint32_t>(k), 4, fx_at("boomer_vomit_survivor", at), true});
                            continue;
                        }
                        found->seen = true;
                        if (found->fx && fx.alive(found->fx)) {
                            particles::ControlPoint cp;
                            memcpy(cp.pos, at, sizeof cp.pos);
                            fx.move(found->fx, cp);
                        }
                    }
                    // v1.0.1 what follows a burst Boomer's legs and pieces, once each.
                    {
                        demo::InfectedCrowd::Trailing tr[12];
                        const int nt = chars.trailing(tr, 12);
                        for (int k = 0; k < nt; ++k) {
                            BodyFx* found = nullptr;
                            for (BodyFx& f : body_fx)
                                if (f.id == tr[k].id && f.kind == 5) found = &f;
                            if (!found) {
                                body_fx.push_back({tr[k].id, 5, fx_at(tr[k].name, tr[k].pos), true});
                                continue;
                            }
                            found->seen = true;
                            if (!found->fx || !fx.alive(found->fx)) continue;
                            particles::ControlPoint cp;
                            memcpy(cp.pos, tr[k].pos, sizeof cp.pos);
                            fx.move(found->fx, cp);
                        }
                    }
                    // v0.66.0 the blood under a survivor who is down or killed (game/blood_pool.h).
                    static blood::Body blood_of[SurvivorBots::kMax + 1];
                    for (int k = 0; k <= bots.count() && k <= SurvivorBots::kMax; ++k) {
                        const player::Player& p = k == 0 ? pl : bots.body(k - 1);
                        const blood::Pool pool = blood::due(blood_of[k], p.life == player::Life::Incapacitated, p.life == player::Life::Dead, p.mv.vel, dt);
                        if (pool == blood::Pool::None || map.nav.nearest_area(p.mv.pos, blood::kNavNear) < 0) continue;
                        const float down[3] = {p.mv.pos[0], p.mv.pos[1], p.mv.pos[2] - blood::kDeep}, none[3] = {0, 0, 0};
                        coll::Trace t;
                        collision.trace(p.mv.pos, down, none, none, 0x400bu /* [Bin] solid, window, grate, moveable */, &t);
                        if (t.fraction >= 1.f || t.start_solid) continue;
                        particles::ControlPoint cp;
                        memcpy(cp.pos, t.end, sizeof cp.pos);
                        blood::axes(t.normal, cp.axis);
                        fx.start(pool == blood::Pool::Down ? "blood_incapacitated" : "blood_bleedout", cp);
                    }
                    for (size_t k = 0; k < body_fx.size();) {
                        if (body_fx[k].seen) {
                            ++k;
                            continue;
                        }
                        if (body_fx[k].fx) fx.stop(body_fx[k].fx);
                        body_fx[k] = body_fx.back();
                        body_fx.pop_back();
                    }
                }
            }
            if (reload_snd_t >= 0) {
                struct Ev {
                    float cycle;
                    const char* name;
                };
                static const Ev kReload[] = {{0.092f, "Pistol.ClipOut"}, {0.446f, "Pistol.ClipIn"}, {0.477f, "Pistol.ClipLocked"},
                                             {0.631f, "Pistol.Slideback"}, {0.692f, "Pistol.SlideForward"}};
                constexpr float kLen = 65.f / 30.f;  // [SDK] cycle 1 is the last frame
                if (!weapon::reloading(wstate) && reload_snd_t > 0) reload_snd_t = -1;  // cancelled or done
                else {
                    reload_snd_t += dt;
                    while (reload_snd_next < 5 && reload_snd_t >= kReload[reload_snd_next].cycle * kLen)
                        play_at(kReload[reload_snd_next++].name, kSndPlayer + 0, nullptr);
                    if (reload_snd_next >= 5) reload_snd_t = -1;
                }
            }
            if (map.ok && player.pos[2] < map.view.header->bounds_min[2] - 1024.f) {
                LOGI("fell out of the region at (%.0f %.0f %.0f): respawn", player.pos[0], player.pos[1], player.pos[2]);
                round_again();
            }
            // Camera from the survivor's eye, with the hit kick and the incapacitated roll.
            // v0.63.5 the eye eased over steps as the game eases it (player::stair_view_offset).
            cam.pos = {player.pos[0], player.pos[1], player.pos[2] + player::eye_height(pl) + player::stair_view_offset(pl, dt)};
            if (pl.at_gun) cam.pos = {pl.gun_eye[0], pl.gun_eye[1], pl.gun_eye[2]};  // v1.1.0
            cam.yaw_deg = pl.yaw + pl.punch[1];
            cam.pitch_deg = pl.pitch + pl.punch[0];
            cam.roll_deg = player::view_roll(pl);
            if (pl_absent && s_pz.out()) {  // v1.1.0
                cam.pos.z = pl.mv.pos[2] + s_pz.eye_height();
                cam.yaw_deg = pl.yaw;
                cam.pitch_deg = pl.pitch;
                cam.roll_deg = 0;
                if (s_pz.outside()) {  // [Ours] behind it, as far as the wall
                    const rcam::Basis pb = rcam::basis(cam);
                    const float from[3] = {cam.pos.x, cam.pos.y, cam.pos.z}, half[3] = {6.f, 6.f, 6.f}, less[3] = {-6.f, -6.f, -6.f};
                    const float to[3] = {from[0] - pb.fwd.x * 110.f, from[1] - pb.fwd.y * 110.f, from[2] - pb.fwd.z * 110.f + 12.f};
                    coll::Trace tr;
                    collision.trace(from, to, less, half, vmapfmt::MASK_SOLID, &tr);
                    cam.pos = {tr.end[0], tr.end[1], tr.end[2]};
                }
            }
            if (pl.life == player::Life::Dead) sight.reset();
            intro.fov = sight.angle();
            if (intro.active() && (intro.age += dt) > 30.f) {
                LOGI("intro: no StartMovement after 30 s: first person");
                intro = Intro();
            }
            if (intro.active()) {
                // v0.47: the intro camera: where its prop's attachment is now (else where the
                // camera entity stands), then, once moving, eased into the eyes ([Ours] over
                // 1.5 s, its fov back to the player's 90).
                float cp[3], cax[3][3];
                bool got = false;
                const auto it = cam_parents.find(intro.camera);
                if (it != cam_parents.end() && it->second.parent >= 0)
                    got = prop_anims.attachment(it->second.parent, it->second.attachment.c_str(), ents, cp, cax);
                float cyaw = 0, cpitch = 0;
                if (got) {
                    cyaw = atan2f(cax[0][1], cax[0][0]) * 180.f / 3.14159265f;
                    cpitch = -asinf(fmaxf(-1.f, fminf(1.f, cax[0][2]))) * 180.f / 3.14159265f;
                } else {
                    ents.position(intro.camera, cp);
                    float a0 = 0, a1 = 0, a2 = 0;
                    sscanf(ents.value(intro.camera, "angles").c_str(), "%f %f %f", &a0, &a1, &a2);
                    cpitch = a0;
                    cyaw = a1;
                }
                if (!intro.moving) {
                    cam.pos = {cp[0], cp[1], cp[2]};
                    cam.yaw_deg = cyaw;
                    cam.pitch_deg = cpitch;
                    cam.roll_deg = 0;
                    intro.fov = intro.cam_fov;
                    pl.yaw = cyaw;  // [Ours] the survivor then looks the way the camera did
                    pl.pitch = 0;
                } else {
                    intro.move_t += dt;
                    const float u = fminf(1.f, intro.move_t / 1.5f), k = u * u * (3.f - 2.f * u);
                    float dyaw = cam.yaw_deg - intro.from_yaw;
                    while (dyaw > 180.f) dyaw -= 360.f;
                    while (dyaw < -180.f) dyaw += 360.f;
                    cam.pos = {intro.from[0] + (cam.pos.x - intro.from[0]) * k, intro.from[1] + (cam.pos.y - intro.from[1]) * k,
                               intro.from[2] + (cam.pos.z - intro.from[2]) * k};
                    cam.yaw_deg = intro.from_yaw + dyaw * k;
                    cam.pitch_deg = intro.from_pitch + (cam.pitch_deg - intro.from_pitch) * k;
                    intro.fov = intro.cam_fov + (90.f - intro.cam_fov) * k;
                    if (u >= 1.f) {
                        intro = Intro();
                        LOGI("intro: over, first person");
                    }
                }
            }
            // v0.60.0 the escape's camera (point_viewcontrol_multiplayer): where it is now (on its
            // SetParentAttachment, else where it stands), with its fov.
            if (outro_camera >= 0 && !intro.active()) {
                float cp[3], cax[3][3];
                bool got = false;
                const auto it = cam_parents.find(outro_camera);
                if (it != cam_parents.end() && it->second.parent >= 0)
                    got = prop_anims.attachment(it->second.parent, it->second.attachment.c_str(), ents, cp, cax);
                if (got) {
                    cam.yaw_deg = atan2f(cax[0][1], cax[0][0]) * 180.f / 3.14159265f;
                    cam.pitch_deg = -asinf(fmaxf(-1.f, fminf(1.f, cax[0][2]))) * 180.f / 3.14159265f;
                } else {
                    ents.position(outro_camera, cp);
                    float a0 = 0, a1 = 0, a2 = 0;
                    sscanf(ents.value(outro_camera, "angles").c_str(), "%f %f %f", &a0, &a1, &a2);
                    cam.pitch_deg = a0;
                    cam.yaw_deg = a1;
                }
                cam.pos = {cp[0], cp[1], cp[2]};
                cam.roll_deg = 0;
                intro.fov = outro_fov;
            }
            {  // v1.0.5 whose survivor is dead sees its body for 6 s, then a teammate's game.
                spectate::Target who[8];
                int n = 0;
                for (int b = 0; b < bots.count() && b < 8; ++b) {
                    const bool dead = bots.body(b).life == player::Life::Dead;
                    spec_dead_for[b] = dead ? spec_dead_for[b] + dt : 0.f;
                    if (!bots.shown(b)) continue;
                    who[n].id = b;
                    who[n].dead = dead;
                    who[n++].dead_for = spec_dead_for[b];
                }
                const float look[2] = {pl.yaw, pl.pitch};
                const spectate::View was = spec.view();
                const int was_of = spec.target();
                spec.update(pl.life == player::Life::Dead && !(pl_absent && s_pz.out()), look, spec_in, who, n, dt, pl_absent);
                const int b = spec.target();
                if (spec.view() != was || b != was_of) {
                    static const char* const kViews[] = {"over", "the own body", "from behind", "through the eyes"};
                    LOGI("spectating: %s %s", kViews[static_cast<int>(spec.view())], b >= 0 ? bots.name(b) : "");
                }
                bots.unseen = spec.view() == spectate::View::Eyes ? b : -1;
                if (spec.view() == spectate::View::None || intro.active() || outro_camera >= 0) {
                    spec_from[0] = cam.pos.x, spec_from[1] = cam.pos.y, spec_from[2] = cam.pos.z;
                } else {
                    const player::Player& p = b >= 0 ? bots.body(b) : pl;
                    const char* name = b >= 0 ? bots.name(b) : survivor_name.c_str();
                    spec_of = spectate::Subject();
                    memcpy(spec_of.feet, p.mv.pos, sizeof spec_of.feet);
                    spec_of.hull = move::hull_height(p.mv, p.mp);
                    spec_of.eye = b >= 0 ? player::eye_height(p) : spectate::kDeadEye;
                    spec_of.yaw = pl.yaw;
                    spec_of.pitch = pl.pitch;
                    if (b >= 0) {
                        float f[3];
                        bots.forward(b, f);
                        spec_of.yaw = atan2f(f[1], f[0]) * 180.f / 3.14159265f;
                        spec_of.pitch = -asinf(fmaxf(-1.f, fminf(1.f, f[2]))) * 180.f / 3.14159265f;
                        spec_of.roll = player::view_roll(p);
                    }
                    spec_of.tall = strcasecmp(name, "Coach") == 0 || strcasecmp(name, "Biker") == 0;
                    float at[3], ang[3];
                    spec.camera(spec_of, collision, spec_from, dt, at, ang);
                    cam.pos = {at[0], at[1], at[2]};
                    cam.yaw_deg = ang[0];
                    cam.pitch_deg = ang[1];
                    cam.roll_deg = ang[2];
                    memcpy(spec_from, at, sizeof spec_from);
                }
                // [Bin] client.dll 0x10066c20: through the eyes, the watched one's viewmodel.
                const items::Kind* k = spec.view() == spectate::View::Eyes && shaders_ok ? bots.weapon(b) : nullptr;
                if (k) {
                    const bool dual = k->slot == items::kSecondary && bots.inventory(b).slot(items::kSecondary).state.dual;
                    const Hands with = hands(k, dual, bots.name(b));
                    if (k != vm_kind || dual != vm_dual || with.arms != vm_arms) {
                        vm.init(kDataDir, with.view.c_str(), with.arms.c_str(), render::TexFilter::Bilinear);
                        vm_kind = k;
                        vm_dual = dual;
                        vm_arms = with.arms;
                        vm.set_idle("ACT_VM_IDLE");
                        if (!vm.play("ACT_VM_DEPLOY") && !vm.play("ACT_VM_DRAW")) vm.play("ACT_VM_IDLE");
                    }
                    vm_borrowed = true;
                    if (b != vm_of) vm_shots = bots.shots_of(b);
                    if (vm_shots != bots.shots_of(b)) vm.play("ACT_VM_PRIMARYATTACK");
                    vm_shots = bots.shots_of(b);
                    vm_of = b;
                } else if (pl_absent && s_pz.alive() && shaders_ok) {  // v1.1.0 [Data] scripts/weapon_<class>_claw.txt "viewmodel"
                    static const char* const kClaws[special::kClassCount] = {nullptr, "v_claw_smoker", "v_claw_boomer", "v_claw_hunter", "v_spitter_arms",
                                                                             "v_jockey_arms", "v_charger_arms", "v_claw_hulk", nullptr};
                    static uint32_t of = 0;
                    static int clawed = 0, used = 0;
                    const int c = static_cast<int>(s_pz.cls());
                    if (of != s_pz.uid() || !vm_borrowed) {
                        of = s_pz.uid();
                        clawed = s_pz.clawed(), used = s_pz.used();
                        if (kClaws[c] && vm.init(kDataDir, kClaws[c], nullptr, render::TexFilter::Bilinear)) {
                            vm.set_idle("ACT_VM_IDLE");
                            if (!vm.play("ACT_VM_DEPLOY")) vm.play("ACT_VM_IDLE");
                        }
                        vm_kind = nullptr;
                        vm_arms.clear();
                    }
                    vm_borrowed = true;
                    vm_of = -1;
                    if (clawed != s_pz.clawed()) clawed = s_pz.clawed(), vm.play("ACT_VM_PRIMARYATTACK");
                    if (used != s_pz.used()) {
                        using C = special::Class;
                        used = s_pz.used();
                        const C k2 = s_pz.cls();
                        vm.play(k2 == C::Hunter || k2 == C::Jockey ? "ACT_VM_LUNGE" : k2 == C::Smoker ? "ACT_VM_TONGUE" : k2 == C::Boomer || k2 == C::Spitter ? "ACT_VM_VOMIT"
                                                                                                                                                           : "ACT_VM_PRIMARYATTACK");
                    }
                } else {
                    vm_of = -1;
                    if (vm_borrowed && pl.life != player::Life::Dead) {  // back: the own weapon again
                        vm_borrowed = false;
                        equip();
                    }
                }
            }
            if (!intro.active() && outro_camera < 0 && spec.view() == spectate::View::None) {
                outside_view.update(outside_why, outside_why == outside::Why::Use || outside_why == outside::Why::UseButton ? outside_other : nullptr, dt);
                if (outside_view.dist > 0.f) {
                    cam.yaw_deg = pl.yaw;
                    cam.pitch_deg = pl.pitch;
                    cam.roll_deg = 0;
                    const rcam::Basis tb = rcam::basis(cam);
                    const float from3[3] = {cam.pos.x, cam.pos.y, cam.pos.z}, fwd3[3] = {tb.fwd.x, tb.fwd.y, tb.fwd.z};
                    float to3[3];
                    const float* carry = outside_why == outside::Why::Carried ? outside_other : nullptr;
                    outside_view.place(from3, fwd3, carry, collision, to3);
                    cam.pos = {to3[0], to3[1], to3[2]};
                }
            }
            if (bots_ok) {
                // v0.52: your own survivor is drawn while the intro camera is outside your body
                // ([Obs] the game shows all four in its opening), until the last third of the
                // move into the eyes ([Ours] 1 s of the 1.5 s), where it would fill the view.
                const bool intro_body = intro.active() && (!intro.moving || intro.move_t < 1.f);
                if (pl_absent) bots.hide_self();
                else if (third_person || intro_body || spec.view() != spectate::View::None) bots.pose_self(pl, inv, self_hold, dt);
                else {
                    bots.hide_self();
                    bots.step_self(pl, inv, dt);  // v0.65.0 the footsteps
                }
            }
        } else {
            fi.move_x = in.lx;
            fi.move_y = in.ly;
            fi.rise = ((in.held & SCE_CTRL_RTRIGGER) ? 1.f : 0.f) - ((in.held & SCE_CTRL_LTRIGGER) ? 1.f : 0.f);
            fi.fast = (in.held & SCE_CTRL_SQUARE) != 0;
            cam.roll_deg = 0;
            rcam::fly_update(cam, fi, dt);
            {  // v0.66.0 nobody looks at anything from up here: no outline stays behind
                const float none[3] = {0, 0, 0};
                pickups.look_at(-1, none);
                ents.look_at(-1, 0);
            }
            if (ents.stats().entities) {  // scripts keep running while flying
                ent::PlayerView pv;
                ent::Effects fx;
                loose.clear();
                if (pickups_ok) pickups.list_loose(&loose);  // v1.0.6
                pv.loose = loose.data();
                pv.loose_count = static_cast<int>(loose.size());
                physics.begin(dt);
                ents.update(dt, pv, &fx);
                run_physics(dt, false);
                hurt_loose(fx);
                run_director_commands();
                run_world_commands();
                run_view_commands();
                run_talk(dt);
                scripts.set_time(ents.now());  // v0.52: RunScriptCode / RunScriptFile / CallScriptFunction
                scripts.set_frame_time(dt);
                scripts.run_entity_commands();
                // v0.56.1: weapon spawns the scripts made (c14m2's gas cans) become pickups.
                for (int se : ents.take_runtime_spawned())
                    if (pickups_ok && map.ok) pickups.add_runtime(ents, catalog, se, kDataDir, render::TexFilter::Bilinear);
                first_scripts_ran();
                prop_anims.update(dt, ents);
                run_instructor(dt, false);
            }
            move_ms = 0;
        }

        // v0.66.0 the screen shake: on the eye and its roll for what is drawn from here on; put back before
        // the next frame looks, aims and reaches from it. The intro's and the escape's cameras keep still.
        const rcam::Camera still_cam = cam;
        if (walk && !intro.active() && outro_camera < 0) {  // v1.0.6 its up and down as they walk
            const bool theirs = spec.view() == spectate::View::Eyes && spec.target() >= 0;
            const move::State& mv = theirs ? bots.body(spec.target()).mv : pl.mv;
            if (theirs || (pl.life != player::Life::Dead && spec.view() == spectate::View::None))
                cam.pos.z += view_bob.step(dt, hypotf(mv.vel[0], mv.vel[1]), mv.on_ground, mv.ducked, false);
        }
        if (const bench::Play::Eye* e = play.active() ? play.eye() : nullptr) {  // v0.67.0 the test's own place to look from
            float at[3] = {0, 0, 0};
            if (const int en = e->entity[0] ? ents.find(e->entity) : -1; en >= 0 && !prop_anims.middle(en, ents, at)) ents.position(en, at);
            cam.pos = {at[0] + e->pos[0], at[1] + e->pos[1], at[2] + e->pos[2]};
            cam.yaw_deg = e->yaw;
            cam.pitch_deg = e->pitch;
        }
        {
            for (const ent::ShakeCommand& c : ents.shake_commands()) {
                if (!c.seen) continue;
                if (c.kind == ent::ShakeCommand::Start) {
                    if (shake_asks.size() < 64) shake_asks.push_back(c);
                } else {
                    view_shake.command(c.kind == ent::ShakeCommand::Stop        ? shake::Command::Stop
                                       : c.kind == ent::ShakeCommand::Amplitude ? shake::Command::Amplitude
                                                                                : shake::Command::Frequency,
                                       c.amplitude, c.frequency, c.duration);
                }
            }
            ents.shake_commands().clear();
            const float mid[3] = {pl.mv.pos[0], pl.mv.pos[1], pl.mv.pos[2] + 0.5f * move::hull_height(pl.mv, pl.mp)};
            for (const ent::ShakeCommand& c : shake_asks) {
                if (pl.life == player::Life::Dead || (!c.in_air && !pl.mv.on_ground)) continue;
                const float a = shake::felt(c.at, mid, c.amplitude, c.radius);
                if (a > 0) view_shake.command(shake::Command::Start, a, c.frequency, c.duration);
            }
            shake_asks.clear();
            view_shake.update(dt);
            if (walk && map.ok && !intro.active() && outro_camera < 0) {
                cam.pos.x += view_shake.offset()[0];
                cam.pos.y += view_shake.offset()[1];
                cam.pos.z += view_shake.offset()[2];
                cam.roll_deg += view_shake.roll();
            }
        }

        // v0.66.4 the game's exposure, by what its last pictures showed (game/auto_exposure.h). The converter has
        // brightened the map's light by one of its own for good, so the scene is shown at the ratio of the two.
        float exposed = 1.f;
        if (map.ok && world.exposure() > 0.f) {
            const autoexp::Rule& rule = ents.tone_rule();
            uint32_t bins[autoexp::kSteps];
            if (exposure_starts) exposure.start(rule);
            else if (render::meter::seen(bins)) exposure.update(autoexp::wanted(bins, exposure.now(), rule), dt, rule, benching);
            exposure_starts = false;
            exposed = tone::shown_light(exposure.now() / world.exposure());
        }

        // v0.66.0 the light on the player while held or hanging, and the scene under it.
        {
            memcpy(cine_in.body, player.pos, sizeof cine_in.body);
            cine_in.height = move::hull_height(pl.mv, pl.mp);
            cine_in.yaw_deg = pl.yaw;
            if (!walk || !map.ok) cine_in.why = cinelight::Why::None;
            const cinelight::Light& L = cine.update(cine_in, dt);
            cine_light.on = L.on && world.red_light_ready() && shade == render::ShadeMode::Textured;
            if (cine_light.on && !cine_light.cookie) {
                cine_light.cookie = spotlight_cookie();
                cine_light.on = cine_light.cookie != 0;
            }
            render::g_scene = exposed;
            if (cine_light.on) {
                cine_light.cinematic = true;
                memcpy(cine_light.pos, L.pos, sizeof cine_light.pos);
                memcpy(cine_light.rgb, L.rgb, sizeof cine_light.rgb);
                cine_light.far_z = cinelight::kFar;
                const rmath::Vec3 r{L.right[0], L.right[1], L.right[2]}, u{L.up[0], L.up[1], L.up[2]}, f{L.fwd[0], L.fwd[1], L.fwd[2]},
                    o{L.pos[0], L.pos[1], L.pos[2]};
                cine_light.vp = rmath::mul(rmath::perspective(L.fov * 3.14159265f / 180.f, 1.f, cinelight::kNear, cinelight::kFar),
                                           rmath::view_from_basis(r, u, f, o));
                render::g_scene = exposed * cinelight::to_display(L.scene);
            }
        }
        // [Bin] the fog's colour takes the scene's tonemap scale with everything it covers (v0.66.4: render/tone.h fog).
        float fog_rgb[3];
        world.shown_fog(fog_rgb);

        // v0.66.2 the goo of the Spitter's acid bends the picture behind it. That picture is copied
        // before the particles, which ends the display's scene: its depth is written out and read
        // back, in the frames that have acid. [vitaGL source] to be said before the first draw.
        {
            const bool keep = fx_ok && post.ready() && gb_cfg < 0 && fx_renderer.bends_light(fx, false);
            if (depth_kept != (keep ? 1 : 0)) vglSetFramebufferStoreLoadMode(0, keep ? GL_TRUE : GL_FALSE, GL_FALSE);
            depth_kept = keep ? 1 : 0;
        }
        glViewport(0, 0, kScreenW, kScreenH);
        glClearColor(0.42f * render::g_scene, 0.47f * render::g_scene, 0.55f * render::g_scene, 1.f);  // overcast sky stand-in
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);  // stencil: glow outlines
        const rmath::Mat4 proj = projection();
        const rmath::Mat4 vp = rmath::mul(proj, rcam::view_matrix(cam));
        if (gb_cfg == GpuBreakdown::kScissor) {  // only an 8x8 corner is shaded: geometry cost
            glEnable(GL_SCISSOR_TEST);
            glScissor(0, 0, 8, 8);
        }
        if (shade == render::ShadeMode::Textured && sky.has_sky() && gb_cfg != GpuBreakdown::kNothing) {
            rcam::Camera at_origin = cam;
            at_origin.pos = {0, 0, 0};
            sky.draw(rmath::mul(proj, rcam::view_matrix(at_origin)));
        }
        const float eye[3] = {cam.pos.x, cam.pos.y, cam.pos.z};
        // v0.51.1 the flashlight; v0.51.2 placed as client.dll places it (game/flashlight_aim.h).
        {
            // v1.0.5 [Ours] who watches a teammate has the light from their eye: nobody tells whose light is on.
            const bool theirs = spec.target() >= 0;
            flash.on = flashlight_on && walk && map.ok && (pl.life != player::Life::Dead || theirs);
            if (flash.on && !flash.cookie) flash.cookie = flashlight_cookie();
            if (!flash.on) flash_aim.reset();
            if (flash.on) {
                // [Bin] the eye and the eye angles (no view punch).
                rcam::Camera lc;
                lc.yaw_deg = theirs ? spec_of.yaw : pl.yaw;
                lc.pitch_deg = theirs ? spec_of.pitch : pl.pitch;
                const rcam::Basis lb = rcam::basis(lc);
                flashlight::Input fi;
                const float eh = theirs ? spec_of.eye : player::eye_height(pl);
                const float* feet = theirs ? spec_of.feet : pl.mv.pos;
                float e0[3] = {feet[0], feet[1], feet[2] + eh};
                if (!theirs) player::eye_at(pl, e0);
                const float lf[3] = {lb.fwd.x, lb.fwd.y, lb.fwd.z}, lr[3] = {lb.right.x, lb.right.y, lb.right.z},
                            lu[3] = {lb.up.x, lb.up.y, lb.up.z};
                memcpy(fi.eye.pos, e0, sizeof e0);
                memcpy(fi.eye.fwd, lf, sizeof lf);
                memcpy(fi.eye.right, lr, sizeof lr);
                memcpy(fi.eye.up, lu, sizeof lu);
                const items::Kind* fk = inv.current().kind;
                fi.weapon_slot = fk ? fk->slot : -1;
                fi.on_ladder = pl.mv.ladder >= 0;
                // [Bin] the viewmodel's "flashlight" attachment (axes: forward, left, up).
                float ap[3], ax[3][3];
                if (vm.active() && !third_person && !theirs && vm.attachment_at("flashlight", e0, lf, lr, lu, ap, ax)) {
                    fi.attachment = true;
                    memcpy(fi.att.pos, ap, sizeof ap);
                    for (int k = 0; k < 3; ++k) {
                        fi.att.fwd[k] = ax[0][k];
                        fi.att.right[k] = -ax[1][k];
                        fi.att.up[k] = ax[2][k];
                    }
                }
                const flashlight::Light L = flash_aim.update(fi, collision);
                memcpy(flash.pos, L.pos, sizeof flash.pos);
                flash.far_z = L.far_z;
                const rmath::Vec3 r{L.right[0], L.right[1], L.right[2]}, u{L.up[0], L.up[1], L.up[2]}, f{L.fwd[0], L.fwd[1], L.fwd[2]},
                    o{L.pos[0], L.pos[1], L.pos[2]};
                flash.vp = rmath::mul(rmath::perspective(L.fov * 3.14159265f / 180.f, 1.f, L.near_z, L.far_z), rmath::view_from_basis(r, u, f, o));
            }
            render::g_flashlight = gb_cfg >= 0 && !GpuBreakdown::flashlight(gb_cfg) ? nullptr  // v0.63.4
                                 : cine_light.on ? &cine_light : &flash;                       // v0.66.0 [SDK] in its place
            chars.set_player_flashlight(flash.on && !theirs);
            fired_ago += dt;  // v0.51.2 [Bin] the player's weapon-fired timer (the Witch reads it)
            chars.set_player_fired_ago(fired_ago);
        }
        world.tweaks().skip = gb_cfg >= 0 ? GpuBreakdown::kWorldSkip[gb_cfg] : 0;
        // v0.64.0 the world's flashlight as the added pass: the breakdown's row for it, and the
        // flashlight capture's first and last frames. The surfaces' own pass in play.
        world.tweaks().flash_two_pass = gb_cfg == GpuBreakdown::kFlashTwoPass || pcap.old_way(BeforeAfterCapture::kFlashlight);
        fx_renderer.set_whole(pcap.old_way(BeforeAfterCapture::kEffects));
        flash.two_pass = world.tweaks().flash_two_pass;  // v0.64.1 the characters too
        laps.lap("update");
        // v1.0.6 The world's draw calls: only this thread can issue them. With infected to think for it does so while
        // the workers think (between begin_update and end_update below), else right here.
        const auto draw_world = [&]() {
            const uint64_t tw = plat::now_us();
            world.set_gpu_idle_next(gpu_sample);  // 0.55.10: this frame began with glFinish
            {
                // 0.55.12: the props' fade inputs. [Bin] the FOV factor is the player's current FOV over
                // the default one (90, the FOV in play; cameras set their own).
                const rcam::Basis fb = rcam::basis(cam);
                const float fup[3] = {fb.up.x, fb.up.y, fb.up.z};
                world.set_prop_fade_view(propfade::fov_factor(intro.fov, 90.f), fup, static_cast<float>(kScreenH));
            }
            if (water.active())  // v0.65.0 the water, between the solid and the blended surfaces
                world.before_blended = [&](const rmath::Mat4& v, const float e[3], const float fg[3]) {
                    water.draw(v, e, fg, fog_rgb, textures, static_cast<double>(plat::now_us()) / 1e6);
                };
            else
                world.before_blended = nullptr;
            world.set_time(static_cast<double>(ents.now()));
            world.draw(vp, eye, shade, textures, &ds);
            laps.lap("world");
            world_ms = (plat::now_us() - tw) / 1000.f;
        };
        map.lamps.set(ents.light_styles());  // v0.66.4 (before any worker asks what light there is)
        const bool world_later = chars.active() && map.ok && !s_net.client();
        if (!world_later) draw_world();

        // Task 14c: infected (behaviour and posing on the CPU, skinning on the GPU).
        cs = render::CharacterDrawStats();
        if (!chars.active() && map.ok && walk && map.nav.ok() && !s_net.client()) {
            // No skinning program: the map's events still run their course.
            const director::Orders o = dir.update(dt, director::Events(), 0);
            dir.mob_placed(o.mob);
            if (o.special != special::Class::None) dir.special_placed(o.special, false);
            if (o.boss != special::Class::None) dir.boss_placed(o.boss, false, true);
            fire_director_outputs(o);
        }
        // v0.62.3 the same step on a client (before, this whole block ran only on the host, so a
        // client drew no survivors, infected or items): the host's own parts are skipped, and its
        // infected stand where the host has them.
        if (chars.active() && map.ok) {
            // Where the survivors are and how, for the crowd.
            auto tell_survivors = [&]() {
                demo::InfectedCrowd::Other others[SurvivorBots::kMax];
                for (int k = 0; k < bots.count(); ++k) {
                    const player::Player& bp = bots.body(k);
                    memcpy(others[k].feet, bp.mv.pos, sizeof others[k].feet);
                    others[k].eye_height = player::eye_height(bp);
                    others[k].down = bp.life == player::Life::Incapacitated;
                    others[k].dead = bp.life == player::Life::Dead;
                    others[k].height = move::hull_height(bp.mv, bp.mp);  // v0.66.1
                    others[k].character = SurvivorBots::character_number(bots.name(k));
                    others[k].on_ladder = bp.mv.ladder >= 0;  // v0.66.6
                    others[k].flashlight = flash.on && !others[k].dead;  // the bots' follow the player's
                    const float yr = bp.yaw * 3.14159265f / 180.f, pr = bp.pitch * 3.14159265f / 180.f;
                    others[k].look[0] = cosf(pr) * cosf(yr), others[k].look[1] = cosf(pr) * sinf(yr), others[k].look[2] = -sinf(pr);
                }
                chars.set_player_body(SurvivorBots::character_number(survivor_name.c_str()), move::hull_height(pl.mv, pl.mp));
                chars.set_others(others, bots.count(), pl.life == player::Life::Dead);
            };
            if (s_net.client()) {
                tell_survivors();  // v0.66.2 who stands in the acid it shows
                chars.set_player_feet(player.pos);
                chars.update_puppets(dt, collision, &vp);
            } else {  // the host (or alone): the director, the spawns and the infected's own step
            static float spawn_timer = 0.f;
            spawn_timer -= dt;
            // While a player's survivor lives: this Vita's, or one played on another Vita.
            bool someone_up = pl.life != player::Life::Dead;
            const bool all_bots = s_pz.players() > 0;  // v1.1.0 somebody plays the infected: bots do for a team
            for (int b = 0; b < bots.count() && !someone_up; ++b)
                someone_up = (all_bots || bots.control(b) == SurvivorBots::Control::Remote) && bots.shown(b) && bots.body(b).life != player::Life::Dead;
            const bool can_spawn = walk && map.nav.ok() && someone_up;
            // What happened to the survivors since the last step (the director's input).
            // v0.62.4 [Bin] the whole team, as the game's director: each survivor has its own
            // intensity (slot 0 the player, slot 1 + b bot b, a player on another Vita being one
            // of the bots); the flow is the furthest survivor's (GetFurthestSurvivorFlow) and the
            // speed the lead survivor's ("the rate at which the lead survivor is moving along the
            // flow").
            // v0.66.0 [Bin] what wore each one down is its own to say (game/stress.h): wounds, going down
            // and ledges in game/player; the infected dying near it and those it sees here.
            const demo::Spawning::Scene scene = {&chars, &collision, &map.nav, &ents, &dir};
            director::Events ev;
            {
                player::Player* who[director::kMaxTeam] = {};
                who[0] = &pl;
                ev.team_n = 1;
                for (int b = 0; b < bots.count() && 1 + b < director::kMaxTeam; ++b) {
                    who[1 + b] = bots.shown(b) ? &bots.body(b) : nullptr;
                    ev.team_n = 2 + b;
                }
                demo::InfectedCrowd::Death dead[32];
                const int nd = chars.take_deaths(dead, 32);
                for (int k = 0; k < nd && pickups_ok; ++k) {  // v1.0.6 [Bin] 0x10403d50: at its middle, thrown up a little
                    const float middle[3] = {dead[k].pos[0], dead[k].pos[1], dead[k].pos[2] + 36.f};
                    if (dead[k].punctured) play_at("CEDA.suit.deflate", -1, middle);
                    for (int l = 0; l < uncommon::kLoads; ++l) {
                        const items::Kind* const kind = dead[k].load & (1u << l) ? catalog.named(uncommon::kLoadClass[l]) : nullptr;
                        if (!kind) continue;
                        const auto side = [] { return static_cast<float>(rand() % 1001) * 0.1f - 50.f; };
                        const float vel[3] = {side(), side(), 100.f};
                        pickups.throw_item(items::fresh(kind), middle, vel, false, kDataDir, render::TexFilter::Bilinear);
                        LOGI("infected: %s falls from a dead one at (%.0f %.0f %.0f)", kind->cls.c_str(), middle[0], middle[1], middle[2]);
                    }
                }
                spawning.set_survivors(ev.team_n);
                for (int s = 0; s < ev.team_n; ++s) {
                    director::SurvivorEvents& se = ev.team[s];
                    player::Player* sp = who[s];
                    spawning.set_survivor(s, sp, map.nav);
                    se.alive = sp && sp->life != player::Life::Dead;
                    if (!sp) continue;
                    if (se.alive) {
                        for (int k = 0; k < nd; ++k) {
                            const float dx = dead[k].pos[0] - sp->mv.pos[0], dy = dead[k].pos[1] - sp->mv.pos[1], dz = dead[k].pos[2] - sp->mv.pos[2];
                            sp->felt.event(stress::death(dead[k].cls, sqrtf(dx * dx + dy * dy + dz * dz), dead[k].speed));
                        }
                        if (map.nav.ok()) spawning.look_out(s, sp, scene, dt);
                        ev.biled = ev.biled || chars.bile_left(s - 1) > 0;
                        ev.in_combat = ev.in_combat || bots.fighting(s);
                    }
                    se.felt = sp->felt.take();
                }
                const int lead = spawning.tell(&ev, map.nav);
                if (lead >= 0 && who[lead]) ev.speed = hypotf(who[lead]->mv.vel[0], who[lead]->mv.vel[1]);
                ev.tanks_awake = chars.tanks_awake();
                chars.specials_alive(ev.specials_alive);
                s_pz.add_waiting(ev.specials_alive);  // v1.1.0 their places are taken
                for (int k = 0; k < special::kClassCount; ++k) {
                    ev.specials_died[k] = special_died[k];
                    special_died[k] = 0;
                }
            }
            static float start_waits = 0;  // v1.1.0
            if (map_progress_reset) {
                start_waits = 0;
                left_start = false;
                map_progress_reset = false;
            }
            if (!left_start && map.nav.ok()) {
                // [Data] the start room and the saferooms are the nav areas marked PLAYER_START or
                // CHECKPOINT; the first step onto any other area leaves the start for good.
                // v0.62.4 by any player's survivor (this Vita's or another's): [Est] the bots
                // never lead the way out.
                int who_left = -1;
                for (int s = 0; s < 1 + bots.count() && who_left < 0; ++s) {
                    if (s > 0 && ((bots.control(s - 1) != SurvivorBots::Control::Remote && !all_bots) || !bots.shown(s - 1))) continue;
                    if (s == 0 && pl_absent) continue;
                    const int here = map.nav.find_area(s == 0 ? player.pos : bots.body(s - 1).mv.pos);
                    if (here >= 0 && !(map.nav.spawn_attr(here) & (navm::kNavPlayerStart | navm::kNavCheckpoint))) who_left = s;
                }
                bool forced = false;
                if (who_left < 0 && rounds.kind() == net::RoundKind::Versus && !rounds.board_up()) {
                    // v1.1.0 [Data] versus_force_start_time. The game has no team of nothing but bots (allow_all_bot_survivor_team
                    // 0): when nobody plays a survivor, they set off after [Ours] 20 s.
                    bool person = !pl_absent;
                    for (int b = 0; b < bots.count(); ++b) person = person || bots.control(b) == SurvivorBots::Control::Remote;
                    forced = (start_waits += dt) >= (person ? versus::kForceStart : 20.f);
                }
                if (who_left >= 0 || forced) {
                    left_start = true;
                    LOGI("director: %s has left the starting safe area (flow %.0f)",
                         forced ? "time is up: everybody" : who_left == 0 ? "the survivor" : bots.name(who_left - 1), ev.flow);
                    scripts.fire_event("player_left_safe_area");  // v0.53.4
                    if (who_left >= 0) hints.fire(instr::Event("player_left_start_area").set("userid", demo::HintFeed::who(who_left - 1)).set("playercount", 1 + bots.count()));
                    scripts.run_code("::__left_safe_area <- true;");
                }
            }
            ev.in_start_area = !left_start;
            // The director runs in both modes: the map's panic events and finales need it.
            director::Orders o;
            // v0.53: scripts change their options as they run (Update(), counters).
            // [Ours] the scripts' Update() once a second, as the options are re-read.
            if ((script_opts_t += dt) >= 1.f || s_stage_began) {
                if (!s_stage_began && kUseGameScripts && scripts.ready())  // v1.0.6 [Bin] 0x10266950 every scope's own
                    for (const char* scope : {"DirectorScript", "MapScript", "LocalScript", "ChallengeScript"}) scripts.call_in(scope, "Update");
                s_stage_began = false;  // v0.56.1: stage music is played by the finale music rule below
                refresh_script_options();
                read_rules();
                mode_numbers();
            }
            s_living = chars.living();
            {  // v0.53.6: a Tank died (the director's count of living Tanks fell)
                static int tanks_before = 0;
                if (dir.tanks_alive() < tanks_before) script_event("tank_killed");
                tanks_before = dir.tanks_alive();
            }
            s_flow = ev.flow;
            s_speed = ev.speed;
            s_combat = ev.in_combat;  // v0.66.0 [Bin]
            if (walk && map.nav.ok()) o = dir.update(dt, ev, chars.living());
            fire_director_outputs(o);
            if (vehicle_ready) final_battle();  // v0.66.0
            vehicle_ready = false;
            tell_music();
            // v0.57.1 [Bin] the survival round started (server.dll 0x1028e640): "<map>_survival"
            // loaded (0x1028e716), survival_round_start fired, Music::OnSurvivalStart's event.
            if (rounds.on() && !s_net.client()) {  // v1.1.0 (app/round_play.h)
                demo::RoundPlay::In ri;
                ri.left_start = left_start;
                ri.survival_on = dir.survival_mode() && dir.survival_running();
                ri.survival_time = dir.survival_time();
                ri.setup_time = dir.option(director::kSurvivalSetupTime, 0);
                const bool scav = rounds.kind() == net::RoundKind::Scavenge;
                if (scav) {
                    if (pickups_ok && (s_cans < 0 || rounds.scavenge().phase == scavenge::Phase::Setup)) {  // the map's scripts put them there
                        const int was = s_cans;
                        s_cans = pickups.scavenge_cans(ents);
                        if (s_cans != was) LOGI("scavenge: %d cans", s_cans);
                    }
                    static float cluster_in = 0;  // v1.1.0 cm_SingleScavengeCluster: once the map's scripts have made the places
                    if (rounds.scavenge().phase != scavenge::Phase::Setup) cluster_in = 0;
                    else if (pickups_ok && s_cans > 0 && dir.option(director::kSingleScavengeCluster, 0) != 0 && cluster_in >= 0 && (cluster_in += dt) > 2.f) {
                        cluster_in = -1.f;
                        const int use = ents.find_class("point_prop_use_target");
                        float at[3] = {pl.mv.pos[0], pl.mv.pos[1], pl.mv.pos[2]};
                        if (use >= 0) ents.position(use, at);
                        pickups.clusters_begin(ents, at, cvar::get_float("scavenge_cluster_range_squared", 100000.f), s_round_seed);
                    }
                    const int score = ents.scavenge().score;
                    for (; s_cans_seen < score; ++s_cans_seen) {
                        float bonus = dir.option(director::kScavengeBonusTime, scavenge::kCanTime);
                        if (pickups.cluster_can_poured()) bonus += scavenge::kClusterTime;
                        rounds.can_poured(bonus);
                        s_play_own("Scavenge.point_scored");
                    }
                    ri.cans_left = s_cans > 0 ? (s_cans > score ? s_cans - score : 0) : -1;
                    ri.initial_time = dir.option(director::kScavengeInitialTime, scavenge::kInitialTime);
                    auto has_can = [](const items::Inventory& i) { return i.current().kind && i.current().kind->cls == "weapon_gascan"; };
                    ri.holding = pl.life == player::Life::Alive && !pl_absent && has_can(inv);
                    for (int b = 0; b < bots.count() && !ri.holding; ++b) ri.holding = bots.body(b).life == player::Life::Alive && has_can(bots.inventory(b));
                }
                if (rounds.kind() == net::RoundKind::Versus && map.nav.ok()) {
                    static float way[4] = {}, again_in = 0;
                    static uint32_t of_round = 0;
                    if (of_round != s_round_seed) of_round = s_round_seed, memset(way, 0, sizeof way);
                    if ((again_in -= dt) <= 0) {
                        again_in = 0.5f;
                        const float whole = map.nav.max_flow();
                        for (int s = 0; s < 4 && s <= bots.count() && whole > 0; ++s) {
                            const player::Player& p = s == 0 ? pl : bots.body(s - 1);
                            const int a = map.nav.find_area(p.mv.pos);
                            if (a >= 0 && p.life != player::Life::Dead && map.nav.flow(a) != navm::NavMesh::kNoFlow) way[s] = map.nav.flow(a) / whole;
                        }
                    }
                    static float bitten[4] = {}, hurt = 0;
                    for (int s = 0; s < 4 && s <= bots.count(); ++s) {
                        const float d = (s == 0 ? pl : bots.body(s - 1)).damage_by_specials;
                        if (d > bitten[s]) hurt += d - bitten[s];
                        bitten[s] = d;
                    }
                    if (hurt >= 1.f) rounds.damage_done(static_cast<int>(hurt)), hurt -= floorf(hurt);
                    for (int s = 0; s < 4; ++s) {
                        ri.way[s] = way[s];
                        ri.alive[s] = s <= bots.count() && (s == 0 ? !pl_absent && pl.life != player::Life::Dead : bots.body(s - 1).life != player::Life::Dead);
                    }
                }
                const demo::RoundPlay::Out ro = rounds.host_frame(dt, ri);
                if (ro.start && !scav) {
                    LOGI("versus survival: the setup time is over");
                    dir.survival_start();
                } else if (ro.start) {  // [Bin] 0x102862d0
                    LOGI("scavenge: round %d, half %d begins", rounds.scavenge().round + 1, rounds.scavenge().second ? 2 : 1);
                    left_start = true;
                    if (kUseGameScripts && scripts.ready()) {
                        const std::string sn = round_map + "_scavenge";
                        LOGI("scavenge: %s.nut %s", sn.c_str(), scripts.run_file_into(sn.c_str(), "MapScript") ? "loaded" : "not found");
                        refresh_script_options();
                    }
                    ents.fire_director("OnScavengeRoundStart");
                    script_event("scavenge_round_start", "round", rounds.scavenge().round + 1, "firsthalf", rounds.scavenge().second ? 0 : 1);
                    music_cue(net::Cue::ScavengeStart);
                }
                if (ro.level) {
                    music_cue(net::Cue::ScavengeLevel, static_cast<uint32_t>(ro.level));
                    ents.fire_director("OnScavengeIntensityChanged", std::to_string(ro.level).c_str());
                }
                if (ro.overtime) ents.fire_director("OnScavengeOvertimeStart"), script_event("begin_scavenge_overtime"), music_cue(net::Cue::ScavengeOvertime);
                if (ro.extended) ents.fire_director("OnScavengeOvertimeCancel"), music_cue(net::Cue::ScavengeOvertimeEnd);
                if (ro.tied) script_event("scavenge_score_tied");
                if (ro.marker) game_feed.notice("#L4D_VS_REACHED_MARKER", std::to_string(ro.marker * 25).c_str());
                if (ro.ended && scav) ents.fire_director("OnScavengeTimerExpired");
                {
                    static bool up = false;
                    if (rounds.board_up() && !up && scav) {
                        const bool half = !rounds.scavenge().second;
                        script_event(half ? "scavenge_round_halftime" : rounds.scavenge().phase == scavenge::Phase::MatchOver ? "scavenge_match_finished" : "scavenge_round_finished");
                        music_cue(half ? net::Cue::ScavengeHalf : net::Cue::ScavengeEnd);
                    }
                    up = rounds.board_up();
                }
                if (ro.again) {
                    LOGI("round: the map again, team %d plays the survivors", rounds.told().survivors);
                    lost_round_over = true;
                } else if (ro.match_over) {
                    std::string next;
                    if (rounds.kind() == net::RoundKind::Versus) chapter_of(round_map, &next);
                    transition_map = next.empty() ? "*campaign over*" : next;
                    transition_t = 0;
                    transition_view = build_transition_view(next);
                    transition_frozen = false;
                    LOGI("round: the match goes on in %s", transition_map.c_str());
                }
                s_net.round(rounds.told(), static_cast<double>(plat::now_us()) / 1e6);
            }
            if (dir.take_survival_start()) {
                LOGI("survival: the round starts");
                if (kUseGameScripts && scripts.ready()) {
                    const std::string sn = round_map + "_survival";
                    LOGI("survival: %s.nut %s", sn.c_str(), scripts.run_file_into(sn.c_str(), "MapScript") ? "loaded" : "not found");
                    refresh_script_options();
                }
                script_event("survival_round_start");
                music_cue(net::Cue::SurvivalStart);
            }
            if (dir.take_finale_change() && kUseGameScripts && scripts.ready()) {
                // v0.56.1 [Bin] the finale's music (server.dll 0x1028a3b0, on every finale state
                // set): a custom stage with an A_CustomFinaleMusic<N> option plays that event
                // ("" nothing); otherwise the options' OnChangeFinaleStage(from, to) is called
                // (director_base's picks from its finaleStageList) and OnChangeFinaleMusic plays.
                const int to = static_cast<int>(dir.finale_stage());  // v0.66.0 the game's own numbers
                // v1.0.6 [Bin] 0x1028ab20: the mall's finale has begun.
                if (dir.finale_stage() == director::FinaleStage::CustomDelay && s_finale_state <= 0 && round_map == "c1m4_atrium" &&
                    (!mode_table.size() || mode_table.is_coop(game_mode.c_str())))
                    chars.jimmy_may_come();
                if (to > 0 && dir.finale_stage() != director::FinaleStage::Won) {
                    const std::string m = scripts.finale_music(dir.finale_stage_number(), s_finale_state, to);
                    if (!m.empty()) {
                        music_cue(net::Cue::Stage, demo::GameMusic::hash(m.c_str()));
                        LOGI("director: finale state %d -> %d, music %s", s_finale_state, to, m.c_str());
                    }
                    s_finale_state = to;
                }
            }
            static director::Phase last_phase = director::Phase::Relax;
            if (dir.phase() != last_phase) {
                LOGI("director: %s -> %s (intensity %.2f, flow %.0f)", director::phase_name(last_phase), director::phase_name(dir.phase()),
                     dir.intensity(), ev.flow);
                last_phase = dir.phase();
            }
            static director::PanicStage last_panic = director::PanicStage::Done;
            if (dir.panic_stage() != last_panic) {
                LOGI("director: panic %s -> %s (%d still to come)", director::panic_stage_name(last_panic),
                     director::panic_stage_name(dir.panic_stage()), dir.mob_pending());
                last_panic = dir.panic_stage();
            }
            if (walk && map.nav.ok()) {  // v1.0.6 the medicine on the way
                pills::One team[1 + SurvivorBots::kMax];
                float ahead = 0;
                for (int k = 0; k <= bots.count(); ++k) {
                    const player::Player& p = k ? bots.body(k - 1) : pl;
                    const items::Kind* kit = (k ? bots.inventory(k - 1) : inv).slot(items::kKit).kind;
                    team[k].alive = p.life != player::Life::Dead;
                    team[k].health = p.life == player::Life::Incapacitated ? p.incap_health : p.health;
                    team[k].kit = kit && kit->cls == "weapon_first_aid_kit";
                    team[k].defibrillator = kit && kit->cls == "weapon_defibrillator";
                    team[k].last_life = player::last_life(p);
                    const int a = team[k].alive ? map.nav.nearest_area(p.mv.pos, 300.f) : -1;
                    if (a >= 0 && map.nav.flow(a) != navm::NavMesh::kNoFlow) ahead = fmaxf(ahead, map.nav.flow(a));
                }
                static demo::Spawning::Scene s_scene;
                s_scene = scene;
                pills::World w;
                w.is = medicine_is;
                w.seen = [&](int i) {
                    float at[3];
                    if (!pickups.position(i, ents, at, true)) return false;
                    at[2] += 4.f;  // [Est] its middle
                    return spawning.watched(s_scene, at, map.nav.nearest_area(at, 10000.f), pills::kSeen);
                };
                w.become = [&](int i, pills::Is to) {  // (it comes to life anew: the mode's script has its say)
                    const std::string cls = s_round.words.spawned(to == pills::Is::Kit ? "weapon_first_aid_kit" : "weapon_defibrillator");
                    const items::Kind* k = cls.empty() ? nullptr : catalog.find(cls.c_str());
                    if (!k) return;
                    LOGI("medicine: thing %d becomes %s", i, k->cls.c_str());
                    pickups.turn(i, k, kDataDir, render::TexFilter::Bilinear);
                };
                medicine.step(dt, ahead, team, 1 + bots.count(), w);
            }
            if (walk && map.nav.ok()) {  // v1.0.6 the rescue closets
                static std::vector<rescue::Event> closet_events;
                closet_events.clear();
                demo::RescueClosets::Frame cf;
                cf.spawning = &spawning;
                cf.scene = &scene;
                cf.bots = &bots;
                cf.self = &pl;
                cf.allowed = s_rescues && !mode_rules.rescue_disabled;
                cf.left_start = left_start;
                static std::vector<ent::System::RescueOpened> opened;
                opened = ents.rescue_opened();
                closets.update(dt, cf, &closet_events);
                for (const ent::System::RescueOpened& o : opened)
                    script_event("rescue_door_open", "userid", o.who == ent::kPlayerEntity ? 1 : ent::is_mate(o.who) ? ent::mate_index(o.who) + 2 : 0, "entindex", o.door);
                for (const rescue::Event& e : closet_events) {
                    if (e.type == rescue::Event::ShutDoor) {
                        ents.shut_door(e.door);
                        continue;
                    }
                    const rescue::Spot& at = closets.spot(e.spot);
                    ClosetNews n;
                    n.what = e.type == rescue::Event::Waits ? net::ClosetWhat::Waits : e.type == rescue::Event::Calls ? net::ClosetWhat::Calls
                           : e.type == rescue::Event::Free ? net::ClosetWhat::Free : net::ClosetWhat::Abandoned;
                    n.who = demo::RescueClosets::who(e.who);
                    n.by = demo::RescueClosets::who(e.by);
                    memcpy(n.pos, at.pos, sizeof n.pos);
                    n.yaw = remainderf(at.yaw, 360.f);
                    n.entity = at.entity;
                    n.door = e.door;
                    if (s_net.host()) {
                        net::ClosetMsg cm;
                        cm.what = n.what;
                        snprintf(cm.who, sizeof cm.who, "%s", n.who < 0 ? survivor_name.c_str() : bots.name(n.who));
                        if (n.by != demo::RescueClosets::kNobody) snprintf(cm.by, sizeof cm.by, "%s", n.by < 0 ? survivor_name.c_str() : bots.name(n.by));
                        memcpy(cm.pos, n.pos, sizeof cm.pos);
                        cm.yaw = n.yaw;
                        cm.entity = static_cast<uint16_t>(n.entity);
                        s_net.closet(cm);
                    }
                    closet_news(n);
                }
            }
            {  // the mobs a Boomer's bile calls
                int told[demo::InfectedCrowd::kSurvivors];
                const int n = chars.take_vomited(told);
                for (int k = 0; k < n; ++k) dir.vomit_mob(told[k]);
            }
            if (use_director) {
                // v0.66.0 mobs, wanderers, special infected, Tanks and Witches, and what goes again (app/spawning.h).
                if (can_spawn) {
                    const vmapfmt::Fog& wf = world.fog();
                    const uint64_t ts = plat::now_us();
                    const demo::Spawning::Did did = spawning.step(scene, o, wf.enabled ? wf.end : 0.f, left_start, dt);
                    static float spawn_ms_max = 0;
                    spawn_ms_max = std::max(spawn_ms_max, static_cast<float>(plat::now_us() - ts) / 1000.f);
                    if (did.tank) script_event("tank_spawn");  // v0.53.6
                    static int made = 0, gone = 0, wand = 0;
                    made += did.mob;
                    wand += did.wanderers;
                    gone += did.gone;
                    if (spawn_timer <= 0.f) {
                        spawn_timer = 5.f;
                        LOGI("director: %s %.0f s, intensity %.2f, next mob (%d) in %.0f s, %d pending, %d living (limit %d); since: %d of mobs, "
                             "%d wanderers%s, %d taken away, at most %.1f ms; script '%s', panic %s, finale %s",
                             director::phase_name(dir.phase()), dir.phase_time(), dir.intensity(), dir.mob_size(), dir.mob_timer(), dir.mob_pending(),
                             chars.living(), o.common_limit, made, wand, o.wanderers ? "" : " (none allowed)", gone, spawn_ms_max, dir.script_name(),
                             director::panic_stage_name(dir.panic_stage()), director::finale_stage_name(dir.finale_stage()));
                        made = gone = wand = 0;
                        spawn_ms_max = 0;
                    }
                }
            } else {
                // the basic spawner makes its own; what the director asks for does not come
                dir.mob_placed(o.mob);
                if (o.special != special::Class::None) dir.special_placed(o.special, false);
                if (o.boss != special::Class::None) dir.boss_placed(o.boss, false, true);
            }
            if (!use_director && can_spawn && spawn_timer <= 0.f) {
                // The basic spawner ([Ours], for comparisons): every 2 s, below 20 living, a group
                // of 2-5 appears on a nav area 800-2000 units away along the mesh, out of sight.
                spawn_timer = 2.f;
                const int living = chars.living();
                if (living < 20) {
                    static uint32_t group_rng = 0x9E3779B9u;
                    group_rng ^= group_rng << 13; group_rng ^= group_rng >> 17; group_rng ^= group_rng << 5;
                    const int n = 2 + static_cast<int>(group_rng % 4u);
                    const int made = chars.spawn_away(collision, map.nav, player.pos, player::eye_height(pl),
                                                      n < 20 - living ? n : 20 - living, 800.f, 2000.f);
                    if (made) LOGI("infected: %d living, %d total", chars.living(), chars.count());
                }
            }
            {
                // Infected outside the camera's PVS are neither posed nor drawn, like the world.
                struct PvsCtx {
                    render::WorldRenderer* w;
                    float eye[3];
                };
                static PvsCtx pc;
                pc.w = &world;
                pc.eye[0] = cam.pos.x;
                pc.eye[1] = cam.pos.y;
                pc.eye[2] = cam.pos.z;
                chars.set_visibility([](void* c, const float* mn, const float* mx) {
                    PvsCtx* p = static_cast<PvsCtx*>(c);
                    return p->w->box_in_pvs(p->eye, mn, mx);
                }, &pc);
            }
            tell_survivors();
            {
                const rcam::Basis lb = rcam::basis(cam);  // v0.51: the Witch sees where the player looks
                const float look[3] = {lb.fwd.x, lb.fwd.y, lb.fwd.z};
                chars.set_player_look(look);
            }
            {  // v0.66.6 what the commons go by (game/common_mind.h)
                demo::InfectedCrowd::Scene cs;
                cs.panic = dir.event() != director::Event::None || mode_table.is_survival(game_mode.c_str());
                cs.daylight = day_map;
                const vmapfmt::Fog& cf = world.fog();
                cs.fog_end = cf.enabled && cf.max_density >= 1.f ? cf.end : 0.f;
                cs.areas = &spawning.state();
                cs.player_on_ladder = pl.mv.ladder >= 0;
                // v1.0.6 what the special infected go by (game/lurk.h).
                cs.specials.finale = dir.in_finale();
                cs.specials.event = !dir.in_finale() && dir.panic_stage() != director::PanicStage::Done;
                cs.specials.aggressive = mode_table.is_survival(game_mode.c_str()) || mode_table.is_versus(game_mode.c_str()) ||
                                         mode_table.is_scavenge(game_mode.c_str()) || dir.option(director::kAggressiveSpecials, 0) != 0;
                cs.specials.retreat = dir.option(director::kSpecialsRetreat, 0) != 0;
                cs.specials.calm = dir.calm();
                cs.specials.mob_in = dir.mob_pending() > 0 ? 0.f : dir.mob_timer();
                chars.set_scene(cs);
            }
            bots.set_back_cans(dir.option(director::kGasCansOnBacks, 0) != 0);
            // [Ours] with nobody on the infected's side the Tank run has the director's Tanks after all.
            dir.set_no_infected_bots(s_pz.players() > 0 && dir.option(director::kTankRun, 0) != 0);
            if (s_pz.players() > 0) {  // v1.1.0 (app/play_infected.h)
                const auto cv = [](const char* n, float usual) { return cvar::get_float(n, usual); };
                demo::PlayInfected::Rules pr;
                pr.running = !rounds.board_up() && transition_map.empty();
                pr.left_start = left_start;
                pr.begun = !rounds.on() || rounds.kind() == net::RoundKind::Versus || (rounds.kind() == net::RoundKind::Scavenge ? rounds.scavenge().live() : dir.survival_running());
                pr.escaped = campaign_end_t > 0;
                pr.disabled = cvar::get_bool("director_no_specials", false);
                pr.n.delay_min = cv("z_ghost_delay_min", pr.n.delay_min);
                pr.n.delay_max = cv("z_ghost_delay_max", pr.n.delay_max);
                pr.n.delay_least = cv("z_ghost_delay_minspawn", pr.n.delay_least);
                pr.n.safety = cv("z_spawn_safety_range", pr.n.safety);
                pr.n.travel = cv("z_ghost_travel_distance", pr.n.travel);
                pr.n.frustration = cv("z_frustration", 1.f) != 0.f;
                pr.n.lifetime = cv("z_frustration_lifetime", pr.n.lifetime);
                pr.n.frustration_wait = cv("z_frustration_spawn_delay", pr.n.frustration_wait);
                dir.class_limits(pr.limit);
                pr.tanks_too = rounds.halves();
                pr.run = dir.option(director::kTankRun, 0) != 0;
                pr.run_delay = dir.option(director::kTankRunSpawnDelay, pr.run_delay);
                pr.run_behind = dir.option(director::kSpawnBehindSurvivorsDistance, pr.run_behind);
                demo::PlayInfected::Survivor team[SurvivorBots::kMax + 1];
                int n = 0;
                for (int s = pl_absent ? 1 : 0; s <= bots.count(); ++s) {
                    if (s && !bots.shown(s - 1)) continue;
                    const player::Player& p = s ? bots.body(s - 1) : pl;
                    demo::PlayInfected::Survivor& t = team[n++];
                    memcpy(t.feet, p.mv.pos, sizeof t.feet);
                    memcpy(t.eye, p.mv.pos, sizeof t.eye);
                    t.eye[2] += player::eye_height(p);
                    const float yr = p.yaw * 3.14159265f / 180.f, pr2 = p.pitch * 3.14159265f / 180.f;
                    t.fwd[0] = cosf(pr2) * cosf(yr), t.fwd[1] = cosf(pr2) * sinf(yr), t.fwd[2] = -sinf(pr2);
                    t.alive = p.life != player::Life::Dead;
                    t.loud = s_loud[s].can_warp();
                    t.up = p.life == player::Life::Alive && player::controlled(p);
                    t.area = map.nav.ok() ? map.nav.nearest_area(p.mv.pos, 300.f) : -1;
                    if (t.area >= 0 && map.nav.has_flow(t.area)) t.flow = map.nav.flow(t.area);
                    if (const int by = p.struck.amount > 0 && p.struck.by.kind == dmg::By::Kind::Infected ? s_pz.slot_of(static_cast<uint32_t>(p.struck.by.id)) : -1; by >= 0)
                        s_pz.hurt_by(by, p.struck.amount);
                }
                s_pz.host_frame(dt, pr, pz_place(), team, n);
            }
            chars.set_small_acid(left_start && !mode_table.is_survival(game_mode.c_str()) && !mode_table.is_scavenge(game_mode.c_str()));  // v0.66.2
            chars.begin_update(dt, collision, map.nav.ok() ? &map.nav : nullptr, player.pos, player::eye_height(pl),
                               pl.life != player::Life::Alive, &vp);
            laps.lap("infected");
            draw_world();
            chars.end_update();
            }  // v0.62.3 the host's part
            laps.lap("infected");
            {
                // v0.50: specials killed ([Data] "%s1 killed a Hunter", red).
                demo::InfectedCrowd::SpecialKill sk[16];
                const int nk = chars.take_special_kills(sk, 16);
                for (int k = 0; k < nk; ++k) {
                    ++special_died[static_cast<int>(sk[k].cls)];
                    if (sk[k].by == -2) continue;
                    const char* by = sk[k].by < 0 ? survivor_name.c_str() : bots.name(sk[k].by);
                    if (s_net.host()) s_net.feed(static_cast<int>(sk[k].cls), by);  // v0.62.0
                    if (*special::killed_token(sk[k].cls))
                        game_feed.notice(special::killed_token(sk[k].cls), demo::survivor_shown_name(by), nullptr, true);
                    LOGI("feed: %s killed a %s", by, special::model_name(sk[k].cls));
                }
                game_feed.update(dt);
            }
            // v1.0.6 [Bin] 0x1032f499 cm_AutoReviveFromSpecialIncap: who goes down while one of them holds it.
            const auto gets_up = [&](int who) {
                if (s_net.client() || !s_rules.on(mutation::kGetsUp) || !chars.pin_of(who, nullptr)) return;
                chars.let_go_of(who);
                const navm::NavMesh* nav = map.nav.ok() ? &map.nav : nullptr;
                if (who < 0) player::revive(pl, &collision, nav);
                else bots.revive(who, collision, nav);
                chars.spare(who, mutation::kSpared);
                LOGI("%s gets up by itself", who < 0 ? "the player" : bots.name(who));
            };
            // v0.45: the bots after the infected have moved (their claw hits are in).
            if (walk && bots.count()) {
                SurvivorBots::Context bc;
                bc.world = &collision;
                bc.material = plane_material;  // v0.62.9
                bc.material_ctx = &decals;
                bc.nav = map.nav.ok() ? &map.nav : nullptr;
                bc.crowd = &chars;
                bc.human = &pl;
                const float heye[3] = {still_cam.pos.x, still_cam.pos.y, still_cam.pos.z};
                const float hyr = pl.yaw * 3.14159265f / 180.f, hpr = pl.pitch * 3.14159265f / 180.f;
                const float hfwd[3] = {cosf(hpr) * cosf(hyr), cosf(hpr) * sinf(hyr), -sinf(hpr)};
                bc.human_eye = heye;
                bc.human_fwd = hfwd;
                bc.ladders = ladders.empty() ? nullptr : ladders.data();
                bc.ladder_count = static_cast<int>(ladders.size());
                bc.difficulty = pl.difficulty;
                bc.witch_always_kills = pl.witch_always_kills;
                bc.next_difficulty_damage = mode_rules.next_difficulty_damage;
                bc.non_head_multiplier = mode_rules.non_head_multiplier;
                bc.witch_shotgun_bonus = mode_rules.witch_shotgun_bonus;
                bc.realism = mode_rules.realism;
                bc.fires = infernos;  // v0.56.1: for the bots to walk out of
                bc.fire_count = 4;
                if (pickups_ok) {
                    bc.pickups = &pickups;
                    bc.ents = &ents;
                }
                bc.data_dir = kDataDir;
                bc.hold = intro.held || intro.active() || escape_held || !transition_map.empty();
                bc.human_inv = &inv;  // v0.49: bots hand the player pills
                // v0.65.0 what the bots judge the player and the round by.
                float team_intensity[1 + SurvivorBots::kMax] = {};
                for (int k = 0; k <= bots.count() && k <= SurvivorBots::kMax; ++k) team_intensity[k] = dir.intensity_of(k);
                bc.intensity = team_intensity;
                bc.human_fired_ago = fired_ago;
                bc.human_flashlight = flashlight_on;
                bc.human_reviving = s_reviving ? s_reviving_who : -2;
                bc.human_healing = heal_who == -1;
                bc.left_safe = left_start || !map.nav.ok();
                bc.gauntlet = dir.event() == director::Event::Gauntlet;  // v0.66.1
                // v0.66.3 what their ways cost, and where the round stands.
                bc.area_light = spawning.light();
                bc.areas = map.nav.ok() ? &spawning.state() : nullptr;
                bc.human_character = SurvivorBots::character_number(survivor_name.c_str());
                bc.event = dir.event() != director::Event::None;
                bc.panic = dir.panic_stage() != director::PanicStage::Done;
                bc.vehicle_comes = dir.finale_stage() == director::FinaleStage::HordeEscape;
                bc.escaping = rescue_here;
                bc.claw = s_rules.claw();  // v1.0.6 what the mode changes
                bc.hurry = s_rules.on(mutation::kHurry);
                bc.fades = s_rules.on(mutation::kFades);
                bc.endless_fuel = s_rules.on(mutation::kFuel);
                bc.saws = !strcasecmp(game_mode.c_str(), "mutation7");
                bc.approach = cvar::get_bool("sb_melee_approach_victim", false);
                bc.blades = static_cast<int>(cvar::get_float("sb_max_team_melee_weapons", 0.f));
                bc.blind = cvar::get_float("sb_vomit_blind_time", 5.f);
                bc.words = &s_round.words;
                bc.endless_ammo = endless_ammo;
                bc.versus = mode_table.is_versus(game_mode.c_str());
                bc.bots_only = pl_absent;  // v1.1.0
                for (int b = 0; b < bots.count(); ++b) bc.bots_only = bc.bots_only && bots.control(b) != SurvivorBots::Control::Remote;
                bc.scavenge = mode_table.is_scavenge(game_mode.c_str());
                bc.survival = mode_table.is_survival(game_mode.c_str());
                float bomb_at[3];
                if (pickups_ok && pickups.live_pipe_bomb(bomb_at)) bc.pipe_bomb = bomb_at;
                SurvivorBots::Context::Trapped trapped[1 + SurvivorBots::kMax];  // v1.0.6
                bc.trapped = trapped;
                bc.trapped_count = closets.trapped(trapped, 1 + SurvivorBots::kMax);
                bot_events.clear();
                const player::Life human_was = pl.life;
                bots.update(dt, bc, &bot_events);
                survivor_steps(bots, 0, pl);  // v0.65.0 (the player's too)
                long_falls();
                laps.lap("bots");
                {  // v1.0.6 another survivor's chainsaw at work: its sound goes where they go
                    static int saw[SurvivorBots::kMax] = {};
                    for (int b = 0; b < SurvivorBots::kMax; ++b) {
                        const bool on = b < bots.count() && bots.action(b) == net::BodyAction::Saw && bots.body(b).life == player::Life::Alive;
                        if (!on && !saw[b]) continue;
                        if (on) {
                            const player::Player& bp = bots.body(b);
                            const float at[3] = {bp.mv.pos[0], bp.mv.pos[1], bp.mv.pos[2] + 40.f};
                            if (saw[b] && sounds.playing(saw[b])) sounds.move(saw[b], at);
                            else saw[b] = play_at("Chainsaw.FullThrottle", -1, at);
                        } else {
                            sounds.stop(saw[b], 0.2f);
                            saw[b] = 0;
                        }
                    }
                }
                show_flights(bots, true);  // v1.1.0
                for (const SurvivorBots::Event& e : bot_events) {
                    switch (e.type) {
                        case SurvivorBots::Event::Shot:
                            // [Data] the gun's SoundData "single_shot".
                            play_at(e.kind && !e.kind->snd_shot.empty() ? e.kind->snd_shot.c_str() : "Pistol.Fire", -1, e.pos);
                            shot_seen(bots, e.bot, e.kind);  // v1.1.0
                            chars.survivor_sound(1 + e.bot, true);  // gunfire is heard, a bot's too
                            if (e.bot >= 0 && e.bot < SurvivorBots::kMax) s_loud[e.bot + 1].make();
                            chars.hear_noise(collision, e.pos);  // the specials (the commons go by survivor_sound)
                            ents.note_gunfire(e.pos);  // v0.62.8
                            talkers.fired(e.bot);
                            if (s_net.host()) s_net.note_shot(bots.name(e.bot));  // v0.62.0
                            break;
                        case SurvivorBots::Event::Shove: play_at("Weapon.Swing", -1, e.pos); break;
                        case SurvivorBots::Event::Spent: {  // v1.0.6 an empty M60
                            items::Held spent;
                            spent.kind = e.kind;
                            spent.state.clip = spent.state.reserve = 0;
                            const float still[3] = {0, 0, 0};
                            if (pickups_ok) pickups.throw_item(spent, e.pos, still, false, kDataDir, render::TexFilter::Bilinear);
                            break;
                        }
                        case SurvivorBots::Event::Swing:  // v1.0.6 its sound comes as it strikes
                            if (s_net.host()) s_net.note_shot(bots.name(e.bot));
                            break;
                        case SurvivorBots::Event::Sound:
                            if (e.sound) play_at(e.sound, -1, e.pos);
                            break;
                        case SurvivorBots::Event::ReviveStart:
                            LOGI("bots: %s starts reviving %s", bots.name(e.bot), e.target < 0 ? "the player" : bots.name(e.target));
                            break;
                        case SurvivorBots::Event::Revived:
                            LOGI("bots: %s revived %s", bots.name(e.bot), e.target < 0 ? "the player" : bots.name(e.target));
                            script_event("revive_success", "userid", e.bot + 2, "subject", e.target < 0 ? 1 : e.target + 2);
                            break;
                        case SurvivorBots::Event::LedgeGrab:  // v0.65.0
                        case SurvivorBots::Event::LedgeRelease:
                        case SurvivorBots::Event::LedgeFall: ledge_step(e.bot, bots.body(e.bot)); break;
                        case SurvivorBots::Event::Incapacitated:
                            LOGI("bots: %s is down", bots.name(e.bot));
                            script_event("player_incapacitated", "userid", e.bot + 2);
                            gets_up(e.bot);
                            break;
                        case SurvivorBots::Event::Died: {
                            LOGI("bots: %s died", bots.name(e.bot));
                            script_event("player_death", "userid", e.bot + 2);
                            if (bots.control(e.bot) == SurvivorBots::Control::Brain) {  // v1.0.6 (another player's Vita says itself what falls)
                                std::vector<items::Held> fall;
                                const bool floored = bots.inventory(e.bot).down();
                                bots.lose(e.bot, &fall);
                                things_fall(bots.body(e.bot), floored, fall);
                            }
                            break;
                        }
                        case SurvivorBots::Event::Reload:
                            if (reload_chatter(kBotSpeaker - e.bot)) survivor_say(kBotSpeaker - e.bot, "PlayerReloading", {});
                            break;
                        case SurvivorBots::Event::Took:
                            // The same sounds as the player's pickups.
                            play_at(e.kind ? "Player.PickupWeapon" : "BaseCombatCharacter.AmmoPickup", -1, e.pos);
                            LOGI("bots: %s took %s", bots.name(e.bot), e.kind ? e.kind->cls.c_str() : "ammo");
                            script_event("item_pickup", "userid", e.bot + 2);
                            break;
                        case SurvivorBots::Event::Healed:
                            LOGI("bots: %s healed %s", bots.name(e.bot), e.target < 0 ? "the player" : e.target == e.bot ? "itself" : bots.name(e.target));
                            script_event("heal_success", "userid", e.bot + 2, "subject", e.target < 0 ? 1 : e.target + 2);
                            if (e.target != e.bot)  // v0.65.0 (another bot's too)
                                game_feed.notice("#L4D_OnAwardMedic", demo::survivor_shown_name(bots.name(e.bot)),
                                                 demo::survivor_shown_name(e.target < 0 ? survivor_name.c_str() : bots.name(e.target)));
                            break;
                        case SurvivorBots::Event::Pills:
                        {
                            const bool shot = e.kind && e.kind->cls == "weapon_adrenaline";  // v1.0.6
                            if (e.kind && !e.kind->snd_shot.empty()) play_at(e.kind->snd_shot.c_str(), -1, e.pos);  // [Data] PainPills.Use
                            LOGI("bots: %s took %s", bots.name(e.bot), shot ? "adrenaline" : "pills");
                            script_event(shot ? "adrenaline_used" : "pills_used", "userid", e.bot + 2, "subject", e.bot + 2);
                            stat_add(bots.name(e.bot), shot ? cstats::AdrenalinesUsed : cstats::PillsUsed);  // v0.60.0
                            break;
                        }
                        case SurvivorBots::Event::GavePills:  // v0.49
                            LOGI("bots: %s gave the player pills", bots.name(e.bot));
                            hints.fire(instr::Event("weapon_given").set("userid", demo::HintFeed::player(1)).set("giver", demo::HintFeed::who(e.bot))
                                           .set("weapon", inv.slot(items::kPills).kind && inv.slot(items::kPills).kind->cls == "weapon_adrenaline" ? 23 : 15));  // [Data] the lessons' numbers
                            game_feed.notice("#L4D_OnAwardSharing", demo::survivor_shown_name(bots.name(e.bot)), demo::survivor_shown_name(survivor_name.c_str()));
                            break;
                        case SurvivorBots::Event::CloseDoor:  // v0.65.0 [Bin] SurvivorCloseDoor
                            ents.use_entity(e.target, e.pos);
                            break;
                        case SurvivorBots::Event::Speak:  // v0.48: the legs' concepts (silent where no rule answers)
                            if (e.speech && e.subject != sbot::kNobody)  // v1.0.6
                                survivor_say(kBotSpeaker - e.bot, e.speech, {{"Subject", e.subject < 0 ? survivor_name : std::string(bots.name(e.subject))}});
                            else if (e.speech) survivor_say(kBotSpeaker - e.bot, e.speech, {});
                            break;
                        default: break;
                    }
                }
                // v0.57.1 the L4D1 survivors: stationed, their gunfire heard, their calls spoken.
                if (l4d1_ok && l4d1.count()) {
                    SurvivorBots::Context lc = bc;
                    lc.stationed = true;
                    lc.pickups = nullptr;
                    lc.ents = nullptr;
                    lc.human_inv = nullptr;
                    lc.intensity = nullptr;  // v0.65.0 the director's are the main team's
                    lc.human_reviving = -2;
                    l4d1_events.clear();
                    l4d1.update(dt, lc, &l4d1_events);
                    survivor_steps(l4d1, 1, pl);  // v0.65.0
                    show_flights(l4d1, false);  // v1.1.0
                    for (const SurvivorBots::Event& e : l4d1_events) {
                        switch (e.type) {
                            case SurvivorBots::Event::Shot:
                                shot_seen(l4d1, e.bot, e.kind);
                                play_at(e.kind && !e.kind->snd_shot.empty() ? e.kind->snd_shot.c_str() : "Pistol.Fire", -1, e.pos);
                                chars.hear_noise(collision, e.pos);
                                ents.note_gunfire(e.pos);  // v0.62.8
                                break;
                            case SurvivorBots::Event::Shove: play_at("Weapon.Swing", -1, e.pos); break;
                            case SurvivorBots::Event::Sound:
                                if (e.sound) play_at(e.sound, -1, e.pos);
                                break;
                            case SurvivorBots::Event::Speak:
                                if (e.speech) survivor_say(kL4D1Speaker - e.bot, e.speech, {});
                                break;
                            default: break;
                        }
                    }
                    l4d1_give_update(dt, heye, hfwd);
                }
                if (human_was == player::Life::Incapacitated && pl.life == player::Life::Alive) LOGI("player: revived by a bot");
                {
                    // v0.50: kills that saved a teammate under attack (InfectedCrowd::take_protects).
                    demo::InfectedCrowd::Protect pr[8];
                    const int np = chars.take_protects(pr, 8);
                    for (int k = 0; k < np; ++k) {
                        const char* by = pr[k].by < 0 ? survivor_name.c_str() : bots.name(pr[k].by);
                        const char* saved = pr[k].saved < 0 ? survivor_name.c_str() : bots.name(pr[k].saved);
                        game_feed.notice("#L4D_OnAwardProtector", demo::survivor_shown_name(by), demo::survivor_shown_name(saved));
                        LOGI("feed: %s protected %s", by, saved);
                        stat_add(by, cstats::Protects);  // v0.60.0
                    }
                }
            }
            // v0.53.6 the player's own down and death, as game events; v1.0.6 whatever did it, whenever in the frame, and
            // what they had falls.
            if (static player::Life own_was = player::Life::Alive; pl_absent) {
                own_was = pl.life;  // v1.1.0
            } else if (walk && map.ok && own_was != pl.life) {
                if (pl.life == player::Life::Incapacitated) {
                    script_event("player_incapacitated", "userid", 1);
                    gets_up(-1);
                }
                if (pl.life == player::Life::Dead) {
                    script_event("player_death", "userid", 1);
                    const bool floored = inv.down();
                    if (hands_stop()) inv.consume();
                    else stash();
                    std::vector<items::Held> fall;
                    inv.die(catalog, &fall);
                    things_fall(pl, floored, fall);
                    equip();
                }
                own_was = pl.life;
            }
            if (chars.stats().ragdoll_ms > rag_ms_max) rag_ms_max = chars.stats().ragdoll_ms;
            if (chars.stats().ragdolls_awake > rag_awake_max) rag_awake_max = chars.stats().ragdolls_awake;
            laps.lap("events");  // v0.54: the step's game events, awards and the bots' push-out
            // Task 26: the infected's voices and other sounds of their bodies.
            if (snd_ok) {
                struct Mouth {  // v0.66.0 one for each infected, by its id (their places in the crowd change)
                    uint32_t uid = 0;
                    bool here = false;
                    infected::State was = infected::State::Idle;
                    int voice = 0;
                    int loop_id = 0;                // v0.59.1: a special's looping sound
                    const char* loop_of = nullptr;
                    steps::Timer feet;
                    float at[3] = {0, 0, 0};
                    ivoice::Voice says;             // v0.66.0 a common's (game/infected_voice.h)
                };
                static std::vector<Mouth> mouths;
                using S = infected::State;
                auto gap = [&](float lo, float hi) {
                    return lo + (hi - lo) * static_cast<float>(anim::next_random(&shot_rng) >> 8) / 16777216.f;
                };
                for (Mouth& m : mouths) m.here = false;
                for (int i = 0; i < chars.count(); ++i) {
                    const infected::Agent& a = chars.agent(i);
                    const S st = a.state;
                    const uint32_t uid = chars.uid(i);
                    Mouth* m = nullptr;
                    for (Mouth& o : mouths)
                        if (o.uid == uid) m = &o;
                    const bool fresh = !m;
                    if (fresh) {
                        mouths.emplace_back();
                        m = &mouths.back();
                        m->uid = uid;
                        m->was = st;
                        memcpy(m->at, a.pos, sizeof m->at);
                    }
                    m->here = true;
                    const int owner = kSndInfected + static_cast<int>(uid & 0x7FFFFu);  // [SDK] a new sound cuts off the one on its owner's channel
                    const float head[3] = {a.pos[0], a.pos[1], a.pos[2] + 60.f};  // [Ours] about head height
                    {  // v0.65.0 its footsteps (game/footsteps.h)
                        const uint8_t mask = chars.take_steps(i);
                        const bool witch = a.cls == special::Class::Witch, nextbot = a.cls == special::Class::None || witch;
                        // v0.66.0 [Bin] z_tank_footstep_shake_amplitude 5, _duration 2, _radius 750, and
                        // _interval: no sooner than 0.4 s after the last.
                        if (mask && a.cls == special::Class::Tank) {
                            static double next_shake = 0;
                            const double at_s = static_cast<double>(plat::now_us()) * 1e-6;
                            if (at_s >= next_shake) {
                                next_shake = at_s + 0.4;
                                shake_at(a.pos, 5.f, 150.f, 2.f, 750.f);
                            }
                        }
                        if (mask && !fresh) {
                            float v[3];
                            for (int k = 0; k < 3; ++k) v[k] = dt > 0 ? (a.pos[k] - m->at[k]) / dt : 0.f;
                            Walk w;
                            w.cls = steps::class_name(a.cls, false);
                            w.classname = nextbot ? nullptr : "player";
                            w.owner = owner;
                            w.ladder = false;
                            w.forced = false;
                            w.nextbot = nextbot;
                            w.height = 72.f;
                            w.eye_z = 62.f;
                            w.run_speed = witch ? 0.f : steps::kRunSpeed;
                            for (int f = 0; f < 2; ++f)
                                if (mask & (1u << f)) {
                                    w.left = f == 0;
                                    // [Bin] a Hunter only splashes in water.
                                    if (w.cls[0] || water_level(a.pos, w.height, w.eye_z) > 0) foot_step(w, a.pos, v, m->feet);
                                }
                        }
                        memcpy(m->at, a.pos, sizeof m->at);
                    }
                    // v0.59.1: sounds at the body this step (animation sound events; a special's
                    // tongue, impacts, ...), and a special's loop (BoomerZombie.Gurgle,
                    // SmokerZombie.TongueFly, JockeyZombie.Ride) while its behaviour keeps it.
                    const bool six = a.cls != special::Class::None && !special::boss(a.cls);
                    const char* cls_name = six ? "player" : nullptr;
                    for (int k = 0; k < a.sfx_n; ++k) {
                        play_at(a.sfx[k], owner, head, nullptr, cls_name);
                        // v0.66.0 [Bin] a Charger's blow (server.dll 0x10302f10), and its run into someone or,
                        // with someone, into a wall (0x10361d70, 0x10331690).
                        if (!strcmp(a.sfx[k], "ChargerZombie.Pummel")) shake_at(a.pos, 2.5f, 75.f, 1.f, 72.f);
                        else if (!strcmp(a.sfx[k], "ChargerZombie.HitPerson") || !strcmp(a.sfx[k], "ChargerZombie.ImpactHard"))
                            shake_at(a.pos, 5.f, 150.f, 1.5f, 120.f);
                    }
                    const char* want_loop = st == S::Dead ? nullptr : a.loop;
                    if (want_loop != m->loop_of && !(want_loop && m->loop_of && strcmp(want_loop, m->loop_of) == 0)) {
                        if (m->loop_id) sounds.stop(m->loop_id, 0.1f);
                        // [Est] a loop has no owner, so the voice lines do not cut it.
                        m->loop_id = want_loop ? play_at(want_loop, -1, head, nullptr, cls_name) : 0;
                        m->loop_of = want_loop;
                    } else if (m->loop_id) {
                        sounds.move(m->loop_id, head);
                    }
                    const char* line = nullptr;
                    if (a.cls == special::Class::None) {
                        // v0.66.0 [Bin] a common: game/infected_voice.h.
                        ivoice::Now n;
                        n.mood = chars.mood(i);
                        n.sees = chars.sees(i);
                        n.shoved = st == S::Shoved;
                        n.burning = chars.runs_on_fire(i);
                        n.dead = st == S::Dead;
                        n.head_shot = a.head_shot;
                        n.music = game_music.raging(uid);
                        if (n.shoved && !m->says.shoved && !n.dead) play_at("Weapon.HitInfected", -1, head);  // [Bin] straight out
                        line = ivoice::step(m->says, n, dt, gap);
                        for (const std::pair<uint32_t, int>& h : hurt_now) {
                            if (h.first != uid) continue;
                            if (h.second != -1) play_at("Zombie.BulletImpact", -1, head);  // (this player's own: where it hit)
                            if (const char* cry = ivoice::shot(m->says)) line = cry;
                        }
                    } else {
                        // v0.59.1, v0.51 [Bin] the others say what their behaviour picks (infected.cpp special_voice,
                        // tank_voice, witch_step), a special's death line included.
                        line = a.say;
                        if (!six && st == S::Dead)
                            line = m->was == S::Dead ? nullptr : a.cls == special::Class::Tank ? "HulkZombie.Die" : "WitchZombie.Die";
                    }
                    if (line) bots.hear(uid, head);  // v0.65.0 [Bin] the bots notice what they hear
                    if (line && a.cls != special::Class::None && st != S::Dead) talkers.cried(uid, a.cls, head);  // v1.0.6 and so do the survivors
                    if (line && !strcmp(line, "SpitterZombie.Spit")) talkers.spits(a.pos);
                    if (line) m->voice = play_at(line, owner, head, chars.gender(i), cls_name);
                    else if (m->voice) sounds.move(m->voice, head);
                    chars.consume_sounds(i, m->voice && sounds.playing(m->voice));
                    m->was = st;
                }
                for (size_t k = 0; k < mouths.size();) {  // those who are gone: their loops stop
                    if (mouths[k].here) {
                        ++k;
                        continue;
                    }
                    if (mouths[k].loop_id) sounds.stop(mouths[k].loop_id);
                    mouths[k] = mouths.back();
                    mouths.pop_back();
                }
            }
            hurt_now.clear();
            if (!s_net.client() && kUseGameScripts && scripts.ready()) {  // v1.0.6 who was hurt, for the scripts that ask
                static float took[1 + SurvivorBots::kMax] = {};
                static bool asked = false;
                static uint32_t n = 0;
                if (n++ % 32 == 0) asked = scripts.hears("player_hurt");
                for (int k = 0; k <= bots.count() && k <= SurvivorBots::kMax; ++k) {
                    const float now_t = (k ? bots.body(k - 1) : pl).damage_taken;
                    if (asked && now_t > took[k]) scripts.fire_event("player_hurt", ("{ userid = " + std::to_string(k + 1) + " }").c_str());
                    took[k] = now_t;
                }
            }
            {  // v1.0.6 [Bin] 0x1031fd46 the heart of who is on the last life, for that player alone
                static bool beats = false;
                const bool now_b = walk && player::heart_beats(pl);
                if (now_b != beats) own_sound("Player.Heartbeat", beats = now_b);
            }
            laps.lap("voices");  // v0.54
            // v0.51.3: the mission is lost when no survivor is left standing (all incapacitated or
            // dead): the Tanks' victory ([Bin] the game's mission_lost). v1.0.0 [Bin] 0x102690e5: the
            // picture goes black over 7 s, and 7 s after the loss the round starts again by itself.
            if (walk && map.ok && !s_net.client()) {  // v0.62.3 the host's
                static bool lost = false;
                static float lost_for = 0;
                bool standing = pl.life == player::Life::Alive;
                int alive = pl.life != player::Life::Dead, people = alive;
                for (int b = 0; b < bots.count(); ++b) {
                    const player::Life l = bots.body(b).life;
                    standing |= l == player::Life::Alive;
                    if (l == player::Life::Dead) continue;
                    ++alive;
                    if (bots.control(b) != SurvivorBots::Control::Brain) ++people;
                }
                // v1.0.1 [Bin] 0x1026d7ee: when no person is alive any more (down is alive), the bots don't count
                // ("allow_all_bot_survivor_team" is 0). A campaign that is won can't be lost.
                if (people < 1 && s_pz.players() < 1) standing = false;
                if (campaign_end_t > 0) standing = true;
                if (sacrifice.on) {  // v0.66.0
                    if (!sacrifice.won && (people < 1 || alive < 2)) sacrifice.lost = true;
                    if (sacrifice.won) standing = true;
                    else if (sacrifice.lost && (sacrifice.since += dt) >= 2.f) standing = false;
                }
                if (rounds.on() && rounds.kind() != net::RoundKind::Survival && !rounds.scavenge().live() && rounds.kind() == net::RoundKind::Scavenge) standing = true;  // v1.1.0 only while it runs
                if (rounds.board_up()) standing = lost ? standing : true;  // it is decided already
                if (!standing && !lost) {
                    lost = true;
                    ++campaign_stats.restarts;  // v0.60.0 [Est] a lost round is restarted
                    music_cue(net::Cue::Lost);  // v0.66.0 [Bin] 0x1025ec80
                    const int n = chars.mission_lost();
                    LOGI("mission lost: %d Tank(s) celebrate", n);
                    lost_for = 0;
                    if (rounds.on()) {  // v1.1.0 its board comes up, and it says when it goes on
                        int kills[net::kNetKillClasses] = {};
                        for (int t = -1; t < bots.count(); ++t) {
                            const demo::InfectedCrowd::Tally& y = chars.tally(t);
                            kills[0] += y.commons;
                            for (int c = 1; c < net::kNetKillClasses && c < special::kClassCount; ++c) kills[c] += y.killed[c];
                        }
                        rounds.lost(kills);
                    } else {
                        round_lost_fade();
                    }
                } else if (lost && !standing) {
                    if (!rounds.on()) lost_for += dt;
                    if (lost_for >= kLostTime) {
                        LOGI("the round starts again");
                        lost_for = 0;
                        lost_round_over = true;  // at the next frame's start
                    }
                } else if (standing && lost) {
                    lost = false;
                    clear_lost_fade();
                    chars.clear_victory();
                }
            }
            // Task 19: the infected's claw hits and their hulls.
            if (walk && pl.life != player::Life::Dead && !s_net.client()) {  // v0.62.3 the host's
                float from[demo::kMaxAgents * 2][3];
                special::Class hit_cls[demo::kMaxAgents * 2];
                uint32_t hit_uid[demo::kMaxAgents * 2];  // v1.0.3
                const int nh = chars.take_hits(from, demo::kMaxAgents * 2, hit_cls, hit_uid);
                // v0.50: the specials' pins, spit and charges.
                const float sd = chars.take_special_damage(-1);
                if (sd > 0) {
                    dmg::Info d;
                    d.amount = sd;
                    d.type = dmg::kSlash;
                    d.attacker = dmg::Attacker::Infected;
                    d.by = chars.damage_by(-1);
                    const player::Life before = pl.life;
                    player::take_damage(pl, d);
                    if (pl.life != before) LOGI("player: %s -> %s (special)", player::life_name(before), player::life_name(pl.life));
                }
                const float acid = chars.take_acid_damage(-1);  // v0.66.1
                if (acid > 0) {
                    dmg::Info d;
                    d.amount = acid;
                    d.type = dmg::kAcid;
                    d.attacker = dmg::Attacker::Infected;
                    d.by = chars.acid_by(-1);
                    const player::Life before = pl.life;
                    player::take_damage(pl, d);
                    if (pl.life != before) LOGI("player: %s -> %s (acid)", player::life_name(before), player::life_name(pl.life));
                }
                charger_knock();  // v0.66.1
                float push[3];
                if (chars.take_run_aside(-1, push) && pl.life == player::Life::Alive) player::run_aside(pl, push);  // v0.66.6
                for (int h = 0; h < nh; ++h) {
                    const bool down = pl.life == player::Life::Incapacitated;
                    dmg::Info d;
                    if (hit_cls[h] == special::Class::Tank) {
                        play_at(down ? "HulkZombie.PunchIncap" : "HulkZombie.Punch", -1, nullptr);  // [Data]
                        d.amount = down ? demo::InfectedCrowd::tank_damage_down(static_cast<int>(pl.difficulty))  // v1.0.6
                                        : demo::InfectedCrowd::tank_damage(static_cast<int>(pl.difficulty));
                        // v0.51.1 [Bin] a standing survivor is thrown (z_tank_throw_force); [Data]
                        // getting up takes the survivor's ACT_TERROR_TANKPUNCH_LAND clip.
                        if (pl.life == player::Life::Alive)
                            player::fling(pl, from[h], chars.tuning().sp.tank_throw_force,
                                          bots_ok ? bots.act_length("ACT_TERROR_TANKPUNCH_LAND") : 0.f, collision);
                    } else if (hit_cls[h] == special::Class::Witch) {
                        play_at("WitchZombie.ShredVictim", -1, nullptr);  // [Data]
                        d.amount = down ? chars.tuning().sp.witch_kill_hit : chars.tuning().sp.witch_damage;  // [Bin]
                        d.from_witch = true;  // v0.56.0
                    } else if (hit_cls[h] != special::Class::None) {  // v1.1.0 a player's claws
                        play_at("Zombie.Punch", -1, nullptr);
                        d.amount = demo::InfectedCrowd::claw_damage(hit_cls[h]);
                    } else {
                        if (!player::mob_hit_allowed(pl)) continue;  // v0.56.0 [Bin] z_throttle_hit_interval
                        play_at("Zombie.Punch", -1, nullptr);  // [Data] the claw's hit, on the player
                        d.amount = tune::common_claw_damage(pl.difficulty, down, s_rules.claw());
                        d.common = true;
                    }
                    d.type = dmg::kSlash | dmg::kClub;  // [Ours] the claw's damage type bits
                    d.attacker = dmg::Attacker::Infected;
                    d.has_from = true;
                    memcpy(d.from, from[h], sizeof d.from);
                    d.by = dmg::By::infected(hit_uid[h]);
                    if (chars.muddy(hit_uid[h])) splats.add(splatter::Kind::Mud, 1);  // v1.1.0 [Bin] 0x104140a7
                    const player::Life before = pl.life;
                    const player::Result r = player::take_damage(pl, d);
                    hints.survivor_hurt(-1, from[h], hit_cls[h], static_cast<int>(d.type), r.taken);  // v0.63.0
                    talkers.hurt(-1, hit_cls[h]);
                    ++claw_hits;
                    claw_taken += r.taken;
                    if (pl.life != before) LOGI("player: %s -> %s (claw)", player::life_name(before), player::life_name(pl.life));
                }
                float feet[3];
                memcpy(feet, pl.mv.pos, sizeof feet);
                if (!s_net.place_self(&pl) && chars.push_out(feet, pl.mp.hull_maxs[0], move::hull_height(pl.mv, pl.mp))) {
                    // Only as far as the world lets the hull go.
                    coll::Trace tr;
                    float hmax[3] = {pl.mp.hull_maxs[0], pl.mp.hull_maxs[1], move::hull_height(pl.mv, pl.mp)};
                    collision.trace(pl.mv.pos, feet, pl.mp.hull_mins, hmax, pl.mp.mask, &tr);
                    if (!tr.start_solid) memcpy(pl.mv.pos, tr.end, sizeof tr.end);
                }
            }
            laps.lap("claws");  // v0.54: the mission-lost check and the infected's claw hits
            // Task 18/19: this step's shots and shove, against the bones just posed.
            // v0.62.8 a mounted gun's shots go the way of any gun's, with its own numbers, from the eye.
            const weapon::Script held_script = wscript;
            const bool from_mount = walk && mounted >= 0 && mount_shots > 0;
            if (from_mount) {
                const mgun::Gun& g = mguns[mounted];
                wscript = weapon::Script();
                wscript.damage = g.rules().damage;
                wscript.range = g.minigun ? mgun::kReach : mgun::kRange;
                wscript.range_modifier = 1.f;
                wscript.penetration_layers = 1;
                if (g.minigun) wscript.damage = mgun::kStray, wscript.push = 1.f;  // v1.1.0 [Bin] of the one that flies (0x103d7da0); its push next to none
                wscript.wound_ammo = wscript.heavy_ammo = true;  // [Bin] AMMO_TYPE_MINIGUN, both of them
                wev = weapon::Events();
                wev.shots = mount_shots;
                wev.spread = g.rules().spread;
            }
            if (walk && (wev.shots > 0 || wev.shove)) {
                const rcam::Basis bs = rcam::basis(cam);
                const float eye_p[3] = {still_cam.pos.x, still_cam.pos.y, still_cam.pos.z};
                const float fwd[3] = {bs.fwd.x, bs.fwd.y, bs.fwd.z};
                // [Data] the script's MuzzleFlashEffect_1stPerson at the viewmodel's muzzle_flash
                // attachment ([Data] v_pistolA; [Bin] client.dll names it), once per shot.
                // [Data] the script's "single_shot" sound (Pistol.Fire), on the player.
                // v0.44: upgrade pack rounds: one used per shot.
                const int shot_upgrade = !from_mount && wev.shots > 0 && wstate.upgrade_left > 0 ? wstate.upgrade : 0;
                const bool bursts = shot_upgrade == 2;  // v1.1.0 an explosive round
                const uint32_t bullet_type = ent::System::kDmgBullet | (wscript.buckshot_ammo ? ent::System::kDmgBuckshot : 0u) |  // v0.65.0
                                             (bursts ? ent::System::kDmgBlast : 0u);
                if (shot_upgrade && --wstate.upgrade_left <= 0) wstate.upgrade = 0;
                if (wev.shots > 0) {
                    fired_ago = 0;
                    const items::Kind* sk = inv.current().kind;
                    if (from_mount && !mguns[mounted].minigun) shake_at(eye_p, 1.f, 0.5f, 0.3f, 120.f);  // v0.66.0 [Bin] 0x103db3e0
                    if (!from_mount) game_music.fired(wscript.music_speed);  // v0.66.0
                    if (from_mount && !mguns[mounted].minigun) play_at("50cal.Fire", kSndPlayer, nullptr);  // v1.1.0 the minigun's: gun_fx
                    if (!from_mount) play_at(sk && !sk->snd_shot.empty() ? sk->snd_shot.c_str() : "Pistol.Fire", kSndPlayer, nullptr);
                    chars.survivor_sound(0, true);  // v0.43 gunfire alerts calm infected in earshot
                    s_loud[0].make();
                    chars.hear_noise(collision, eye_p);  // the specials (the commons go by survivor_sound)
                    ents.note_gunfire(eye_p);  // v0.62.8 a car with an alarm chirps
                    if (s_net.active()) s_net.note_shot(survivor_name.c_str());  // v0.62.0 the others hear it
                }
                // [Bin] client.dll's shove plays Weapon.Swing.
                if (wev.shove) play_at("Weapon.Swing", kSndPlayer, nullptr);
                if (fx_ok && from_mount) {
                    // [Bin] its muzzle flash and a casing (the 50-calibre's; the minigun's go on while it shoots: gun_fx).
                    particles::ControlPoint mcp, shell;
                    const mgun::Gun& g = mguns[mounted];
                    if (!g.minigun && prop_anims.attachment(g.entity, "muzzle_flash", ents, mcp.pos, mcp.axis)) fx.start("weapon_muzzle_flash_50cal", mcp);
                    if (!g.minigun && prop_anims.attachment(g.entity, "shell", ents, shell.pos, shell.axis))
                        fx.start("weapon_shell_casing_50cal", shell);
                } else if (fx_ok && wev.shots > 0 && third_person) {
                    shot_seen(bots, -1, inv.current().kind);  // v1.1.0
                } else if (fx_ok && wev.shots > 0) {
                    particles::ControlPoint mcp;
                    if (vm.attachment(muzzle_name(), mcp.pos, mcp.axis) || vm.attachment("muzzle_flash", mcp.pos, mcp.axis))
                        muzzle_fx = fx.start(wscript.muzzle_flash_fp, mcp);
                }
                // v0.62.8 [Bin] the grenade launcher: a grenade from 16 ahead of the eye and 4 to its
                // right (nothing if an 8-unit box does not fit there), 1200 along the view and 100
                // up, each shot a little off.
                const items::Kind* lk = inv.current().kind;
                const bool launcher = lk && lk->cls == "weapon_grenade_launcher" && pickups_ok && !from_mount;
                for (int sh = 0; launcher && sh < wev.shots; ++sh) {
                    ++shots_fired;
                    rcam::Camera sc = cam;
                    sc.pitch_deg = shot_pitch;
                    sc.yaw_deg = shot_yaw;
                    const rcam::Basis sb = rcam::basis(sc);
                    const float f[3] = {sb.fwd.x, sb.fwd.y, sb.fwd.z}, r[3] = {sb.right.x, sb.right.y, sb.right.z},
                                u[3] = {sb.up.x, sb.up.y, sb.up.z};
                    const float ru = static_cast<float>(anim::next_random(&shot_rng) >> 8) / 16777216.f * 20.f - 10.f;
                    const float rr = static_cast<float>(anim::next_random(&shot_rng) >> 8) / 16777216.f * 20.f - 10.f;
                    float from[3], vel[3];
                    for (int k = 0; k < 3; ++k) {
                        from[k] = eye_p[k] + f[k] * 16.f + r[k] * 4.f;
                        vel[k] = f[k] * 1200.f + u[k] * (100.f + ru) + r[k] * rr;
                    }
                    const float bmin[3] = {-8, -8, -8}, bmax[3] = {8, 8, 8};
                    coll::Trace lt;
                    collision.trace(eye_p, from, bmin, bmax, vmapfmt::MASK_SOLID, &lt);
                    if (lt.start_solid || lt.fraction < 1.f) continue;
                    items::Held gh = inv.current();
                    gh.state.upgrade = shot_upgrade;
                    if (s_net.client()) {
                        net::NetItem rq;
                        rq.op = net::ItemOp::Throw;
                        snprintf(rq.cls, sizeof rq.cls, "%s", lk->wire().c_str());
                        rq.flags = net::NetItem::kLive;
                        rq.upgrade = static_cast<uint8_t>(shot_upgrade);
                        memcpy(rq.pos, from, sizeof rq.pos);
                        memcpy(rq.vec, vel, sizeof rq.vec);
                        s_net.client_item_req(rq);
                    } else {
                        pickups.set_owner(pickups.throw_item(gh, from, vel, true, kDataDir, render::TexFilter::Bilinear), -1);
                    }
                }
                int bullets = launcher ? 0 : wev.shots;
                if (from_mount && mguns[mounted].minigun) {
                    // v1.1.0 [Bin] server.dll 0x103d7da0 (game/mounted_gun.h): each think five bullets, spread over the way the gun has
                    // turned since the last; each may hit everybody in its cone, one time in four. The last flies if none hit.
                    const float to[2] = {mguns[mounted].yaw0 + mguns[mounted].aim_yaw, mguns[mounted].pitch0 + mguns[mounted].aim_pitch}, zero[3] = {0, 0, 0};
                    int strays = 0;
                    for (int think = 0; think < wev.shots; ++think) {
                        bool any = false;
                        for (int b = 1; b <= mgun::kBullets; ++b) {
                            const float part = (static_cast<float>(think) + static_cast<float>(b) / mgun::kBullets) / static_cast<float>(wev.shots);
                            const float y = (mount_way[0] + mgun::wrap(to[0] - mount_way[0]) * part) * 3.14159265f / 180.f, p = (mount_way[1] + (to[1] - mount_way[1]) * part) * 3.14159265f / 180.f;
                            const float dir[3] = {cosf(p) * cosf(y), cosf(p) * sinf(y), -sinf(p)};
                            auto reaches = [&](const float at[3]) {
                                if (static_cast<int>(anim::next_random(&shot_rng) % 101u) > mgun::kLuck) return false;
                                coll::Trace t;
                                collision.trace(eye_p, at, zero, zero, vmapfmt::MASK_SHOT, &t);
                                return t.fraction >= 1.f;
                            };
                            float at[3];
                            for (int i = 0; i < chars.count(); ++i) {
                                const infected::Agent& o = chars.agent(i);
                                const float head[3] = {o.pos[0], o.pos[1], o.pos[2] + infected::Tuning().eye_height};
                                if (!infected::alive(&o) || !mgun::in_cone(eye_p, dir, o.pos, head, at) || !reaches(at)) continue;
                                any = true;
                                blow::Blow bw;
                                bw.kind = blow::Kind::Bullet;
                                bw.flags = blow::kWounds;
                                bw.yaw = to[0];
                                bw.amount = mguns[mounted].rules().damage;
                                for (int k = 0; k < 3; ++k) bw.at[k] = at[k], bw.dir[k] = dir[k];
                                chars.set_attacker(-1);
                                chars.set_blow(&bw);
                                chars.damage(i, bw.amount, false, eye_p, 0);
                                chars.set_blow(nullptr);
                                chars.set_attacker(-2);
                                ++shots_hit;
                            }
                            for (int i = 0; i < chars.rocks(); ++i) {
                                const float* const rp = chars.rock(i).pos;
                                if (!mgun::in_cone(eye_p, dir, rp, rp, at) || !reaches(at)) continue;
                                any = true;
                                if (chars.hurt_rock(chars.rock(i).id, mguns[mounted].rules().damage, eye_p)) script_event("tank_rock_killed", "userid", 1);
                            }
                        }
                        if (!any) ++strays;
                    }
                    mount_way[0] = to[0], mount_way[1] = to[1];
                    bullets = strays;
                }
                // v1.1.0 [Bin] server.dll 0x103c7650: a shot goes off the aim once, anywhere within the spread to either side and up and
                // down; its pellets go round that (weapon::pellet). An explosive one is one slug that does what they all do.
                const int per = wscript.bullets > 1 ? wscript.bullets : 1;
                const float whole = bursts ? static_cast<float>(per) : 1.f;
                float off[2] = {0, 0};
                auto chance = [&]() { return static_cast<float>(anim::next_random(&shot_rng) >> 8) / 16777216.f; };
                // Where the bullets' ways begin to be seen: at the muzzle. [SDK] FormatViewModelAttachment: the hands have a field of
                // view of their own; what is at their edge there is brought to the same place in the world's.
                float muzzle_p[3], muzzle_x[3][3];
                bool muzzle_seen = false;
                if (from_mount) {
                    muzzle_seen = !mguns[mounted].minigun && prop_anims.attachment(mguns[mounted].entity, "muzzle_flash", ents, muzzle_p, muzzle_x);
                } else if (third_person) {
                    muzzle_seen = bots.gun_point(-1, SurvivorBots::GunPoint::Muzzle, muzzle_p, muzzle_x);
                } else {
                    const float side[3] = {bs.right.x, bs.right.y, bs.right.z}, over[3] = {bs.up.x, bs.up.y, bs.up.z};
                    muzzle_seen = vm.attachment_at(muzzle_name(), eye_p, fwd, side, over, muzzle_p, muzzle_x) ||
                                  vm.attachment_at("muzzle_flash", eye_p, fwd, side, over, muzzle_p, muzzle_x);
                    const float wide = tanf(sight.angle() * 0.5f * 3.14159265f / 180.f) / tanf(zoom::hands_angle(51.f, sight.angle()) * 0.5f * 3.14159265f / 180.f);
                    float a = 0, b = 0, c = 0;
                    for (int k = 0; muzzle_seen && k < 3; ++k) {
                        const float d = muzzle_p[k] - eye_p[k];
                        a += d * fwd[k], b += d * side[k] * wide, c += d * over[k] * wide;
                    }
                    for (int k = 0; muzzle_seen && k < 3; ++k) muzzle_p[k] = eye_p[k] + fwd[k] * a + side[k] * b + over[k] * c;
                }
                for (int sh = 0; sh < bullets; ++sh) {
                    const int pellet = sh % per;
                    if (bursts && pellet) continue;
                    rcam::Camera sc = cam;
                    if (from_mount) {
                        // [Bin] 0x103db810: along the gun, off it any way round.
                        const mgun::Gun& g = mguns[mounted];
                        sc.pitch_deg = g.pitch0 + g.aim_pitch;
                        sc.yaw_deg = g.yaw0 + g.aim_yaw;
                        const float r = chance(), a = chance();
                        mgun::stray(wev.spread, r, a, &sc.pitch_deg, &sc.yaw_deg);
                    } else {
                        if (pellet == 0) off[0] = (chance() * 2.f - 1.f) * wev.spread, off[1] = (chance() * 2.f - 1.f) * wev.spread;
                        sc.pitch_deg = shot_pitch + off[0];
                        sc.yaw_deg = shot_yaw + off[1];
                        const float r = chance(), a = chance();
                        weapon::pellet(wscript, pellet, r, a, &sc.pitch_deg, &sc.yaw_deg);
                    }
                    const rcam::Basis sb = rcam::basis(sc);
                    const float dir[3] = {sb.fwd.x, sb.fwd.y, sb.fwd.z};
                    float end[3];
                    for (int k = 0; k < 3; ++k) end[k] = eye_p[k] + dir[k] * wscript.range;  // [Data] "Range"
                    ++shots_fired;
                    chars.note_shot(-1);  // v0.60.0 accuracy
                    // [Bin] CTerrorPlayer::FireBullet: everything along the line, nearest first; each
                    // hit takes the full damage at its distance and uses a layer (an infected within
                    // CharacterPenetrationMaxDistance does not); the bullet stops when the layers
                    // run out or at the world.
                    coll::Trace wt;
                    const float zero[3] = {0, 0, 0};
                    collision.trace(eye_p, end, zero, zero, vmapfmt::MASK_SHOT, &wt);
                    int layers = wscript.penetration_layers > 0 && !bursts ? wscript.penetration_layers : 1;
                    float stop = 1.f;  // v1.1.0 where it ended, along eye..end; at what: 0 nothing, 1 the world or a thing, 2 somebody
                    int met = 0;
                    Boom left_out;     // whom the burst there spares: what the round hit itself
                    int hit_agents[16], nhit = 0;
                    float from_f = 0;  // the bullet's progress along eye..end
                    // v0.62.9 the world from where the bullet is now (wt.fraction stays along eye..end).
                    auto retrace = [&]() {
                        float a1[3];
                        for (int k = 0; k < 3; ++k) a1[k] = eye_p[k] + (end[k] - eye_p[k]) * from_f;
                        collision.trace(a1, end, zero, zero, vmapfmt::MASK_SHOT, &wt);
                        wt.fraction = from_f + wt.fraction * (1.f - from_f);
                    };
                    // [Bin] a hit beyond PenetrationMaxDistance is the bullet's last.
                    const float pen_max = wscript.penetration_max_distance;
                    for (int guard = 0; layers > 0 && from_f < 1.f && guard < 64; ++guard) {
                        float a0[3];
                        for (int k = 0; k < 3; ++k) a0[k] = eye_p[k] + (end[k] - eye_p[k]) * from_f;
                        float inf_f = 1.f, bf = 2.f;
                        int group = 0;
                        int hitbox = -1;
                        const int hit = chars.trace(a0, end, &inf_f, &group, hit_agents, nhit, &hitbox);
                        const int bp = ents.stats().entities ? ents.trace_breakable(a0, end, &bf) : -1;
                        float pkf = 2.f;
                        const int pk = pickups_ok ? pickups.trace_explosive(ents, a0, end, &pkf) : -1;
                        float rkf = 2.f;
                        const int rk = chars.rocks() ? chars.trace_rock(a0, end, &rkf) : -1;  // v1.0.6
                        const float span = 1.f - from_f;
                        const float fi = hit >= 0 ? from_f + inf_f * span : 2.f, fb = bp >= 0 ? from_f + bf * span : 2.f;
                        const float fp = pk >= 0 ? from_f + pkf * span : 2.f;
                        // v0.45: a teammate in the way; it uses up a layer like a wall. v0.66.0 [Bin] the
                        // rules of game/blast.h: less below Expert, nothing when it was not aimed at.
                        float sbf = 2.f;
                        const int sbh = bots.count() ? bots.trace(a0, end, &sbf) : -1;
                        const float fs = sbh >= 0 ? from_f + sbf * span : 2.f;
                        if (sbh >= 0 && fs <= fi && fs <= fb && fs <= fp && fs <= wt.fraction) {
                            player::Player& mate = bots.body(sbh);
                            const float view[3] = {sb.fwd.x, sb.fwd.y, sb.fwd.z};
                            const bool meant = blast::aimed_at(eye_p, view, mate.mv.pos, mate.mp.hull_maxs[0], move::hull_height(mate.mv, mate.mp));
                            blast::Doer me;
                            me.survivor = true;
                            dmg::Info d;
                            d.type = wscript.buckshot_ammo ? dmg::kBullet | ent::System::kDmgBuckshot : dmg::kBullet;
                            d.amount = meant ? blast::at_least(weapon::damage_at(wscript, fs * wscript.range) * whole * blast::friendly(pl.difficulty, d.type, me)) : 0.f;
                            d.attacker = dmg::Attacker::Survivor;
                            d.has_from = true;
                            memcpy(d.from, eye_p, sizeof d.from);
                            d.by = dmg::By::survivor(-1);
                            LOGI("shot: hit %s (friendly fire, %.1f%s)", bots.name(sbh), d.amount, meant ? "" : ", not aimed at");
                            if (d.amount > 0 && player::take_damage(mate, d).taken > 0) mate_hurt(sbh, d.type);
                            --layers;
                            stop = fs, met = 2, left_out.spare_mate = sbh;
                            from_f = fs + 1.f / wscript.range;
                            continue;
                        }
                        const float fr = rk >= 0 ? from_f + rkf * span : 2.f;
                        if (rk >= 0 && fr <= fi && fr <= fb && fr <= fp && fr <= wt.fraction) {  // v1.0.6 a Tank's rock
                            if (chars.hurt_rock(chars.rock(rk).id, weapon::damage_at(wscript, fr * wscript.range) * whole, eye_p)) script_event("tank_rock_killed", "userid", 1);
                            --layers;
                            stop = fr, met = 1;
                            from_f = fr + 1.f / wscript.range;
                            continue;
                        }
                        if (pk >= 0 && fp <= fi && fp <= fb && fp <= wt.fraction) {
                            // v0.44: a gas can, propane or oxygen tank or fireworks crate shot. v0.65.0
                            // it has health to lose ([Bin] 0x10197a80: buckshot counts double).
                            if (pickups.hurt_explosive(pk, weapon::damage_at(wscript, fp * wscript.range) * whole * (wscript.buckshot_ammo ? 2.f : 1.f), -1)) {
                                if (s_net.client()) {  // v0.62.0 the host sets it off (its whine too)
                                    net::NetItem rq;
                                    rq.op = net::ItemOp::Destroy;
                                    rq.index = static_cast<uint16_t>(pk);
                                    s_net.client_item_req(rq);
                                } else {
                                    set_off(pk);
                                }
                            }
                            --layers;
                            stop = fp, met = 1;
                            from_f = fp + 1.f / wscript.range;
                            continue;
                        }
                        const int brush_ent = wt.fraction < 1.f && wt.model >= 0 ? ents.model_entity(wt.model) : -1;
                        const float fw = wt.fraction;
                        if (fi <= fb && fi <= fw && hit >= 0) {
                            const float dist = fi * wscript.range;
                            const bool head = group == 1;  // [Bin] hit group 1 is the head
                            float bonus = 1.f;  // v0.56.1 [Bin] tune::shotgun_bonus
                            if (wscript.buckshot_ammo) {
                                const infected::Agent& o = chars.agent(hit);
                                if (o.cls == special::Class::None || (o.cls == special::Class::Witch && mode_rules.witch_shotgun_bonus)) {
                                    const float dx = o.pos[0] - pl.mv.pos[0], dy = o.pos[1] - pl.mv.pos[1], dz = o.pos[2] - pl.mv.pos[2];
                                    bonus = tune::shotgun_bonus(sqrtf(dx * dx + dy * dy + dz * dz));
                                }
                            }
                            float amount = weapon::damage_at(wscript, dist) * whole * bonus *
                                           infected::bullet_factor(chars.agent(hit).cls, group, wscript.buckshot_ammo,  // v0.62.9
                                                                   tune::non_head_damage_factor(pl.difficulty, mode_rules.next_difficulty_damage,
                                                                                                mode_rules.non_head_multiplier));
                            const float bleeds = amount;
                            amount = chars.round_takes(hit, amount, head, wscript, mode_rules.realism);  // v1.0.6
                            chars.set_attacker(-1);
                            chars.set_round(static_cast<uint8_t>((wscript.buckshot_ammo ? demo::InfectedCrowd::kBuckshot : 0) |  // v0.66.0
                                                                 (shot_upgrade == 1 ? demo::InfectedCrowd::kFireRound : shot_upgrade ? demo::InfectedCrowd::kBlastRound : 0)));
                            // v1.1.0 its blood and the wound it leaves (game/blow.h, InfectedCrowd::struck), the same for everybody.
                            blow::Blow bw;
                            bw.kind = blow::Kind::Bullet;
                            // v0.56.0 [Bin] z_head_damage_causes_wounds: a head hit wounds with any ammo.
                            bw.flags = static_cast<uint8_t>((wscript.wound_ammo || (head && mode_rules.head_wounds) ? blow::kWounds : 0) | (wscript.sniper_ammo ? blow::kSniper : 0));
                            bw.hitbox = hitbox;
                            bw.yaw = cam.yaw_deg;
                            bw.amount = bleeds;
                            for (int k = 0; k < 3; ++k) {
                                bw.at[k] = eye_p[k] + (end[k] - eye_p[k]) * fi;
                                bw.dir[k] = (end[k] - eye_p[k]) / wscript.range;
                            }
                            chars.set_blow(&bw);
                            const bool died = chars.damage(hit, amount, head, eye_p, group);
                            chars.set_blow(nullptr);
                            chars.set_round(0);
                            chars.set_attacker(-2);
                            stop = fi, met = 2, left_out.spare_uid = chars.uid(hit);  // v1.1.0
                            const float back[3] = {-dir[0], -dir[1], -dir[2]};
                            if (shot_upgrade == 1) round_lands(bw.at, back, 1, 2, wscript.buckshot_ammo);
                            ++shots_hit;
                            if (head) ++headshots;
                            if (died) LOGI("shot: infected %d killed (%s, %.0f damage at %.0f units)", hit, head ? "headshot" : "body", amount, dist);
                            if (nhit < 16) hit_agents[nhit++] = hit;
                            const float cpm = wscript.character_penetration_max_distance;
                            if (bursts || !(cpm > 0 && dist <= cpm)) --layers;
                            // v0.62.9 [Bin] a bullet never goes through a Tank.
                            if (chars.agent(hit).cls == special::Class::Tank || (pen_max > 0 && dist > pen_max)) layers = 0;
                            from_f = fi;
                            continue;
                        }
                        // v1.1.0 the physics props: a small one has no hull in the way, only its body.
                        float sf = fw >= 1.f ? 1.f : (fw - from_f) / span;
                        const int small = physics.props.on() && fi > fw && fb > fw ? physics.props.small_on(a0, end, &sf) : -1;
                        if (small >= 0) {
                            const float fs2 = from_f + sf * span;
                            float at[3];
                            for (int k = 0; k < 3; ++k) at[k] = eye_p[k] + (end[k] - eye_p[k]) * fs2;
                            physics.props.shot(small, dir, wscript.push, at, ent::kPlayerEntity);
                            if (ents.damage(small, weapon::damage_at(wscript, fs2 * wscript.range) * whole, bullet_type, pl.mv.pos)) ++broken;
                            --layers;
                            stop = fs2, met = 1, left_out.spare_entity = small;
                            from_f = fs2 + 1.f / wscript.range;
                            continue;
                        }
                        if (fb <= fw && bp >= 0) {
                            if (physics.props.on()) {
                                float at[3];
                                for (int k = 0; k < 3; ++k) at[k] = eye_p[k] + (end[k] - eye_p[k]) * fb;
                                physics.props.shot(bp, dir, wscript.push, at, ent::kPlayerEntity);
                            }
                            if (ents.damage(bp, weapon::damage_at(wscript, fb * wscript.range) * whole, bullet_type, pl.mv.pos)) ++broken;
                            --layers;
                            stop = fb, met = 1, left_out.spare_entity = bp;
                            from_f = fb + 1.f / wscript.range;
                            continue;
                        }
                        // The world: a breakable's hull (func_breakable, or a breakable prop's collision
                        // model) is damaged; if it breaks it uses a layer and the bullet goes on
                        // (its hull is gone at once). Otherwise it may go through (game/penetration.h).
                        if (brush_ent >= 0 && physics.props.on()) physics.props.shot(brush_ent, dir, wscript.push, wt.end, ent::kPlayerEntity);
                        stop = fw, met = fw < 1.f ? 1 : 0;  // v1.1.0
                        if (brush_ent >= 0) left_out.spare_entity = brush_ent;
                        if (brush_ent >= 0 && ents.damage(brush_ent, weapon::damage_at(wscript, fw * wscript.range) * whole, bullet_type, pl.mv.pos)) {
                            ++broken;
                            if (--layers <= 0) break;
                            from_f = fw;
                            retrace();
                            continue;
                        }
                        // v0.50.1 [Data] the impact decal of the surface's game material (the
                        // static world and brush entities that stay; [Ours] none on moving ones).
                        if (decals_ok && fw < 1.f && wt.model < 0 && !(from_mount && mguns[mounted].minigun)) {  // v1.1.0 the minigun's: mgun::Show
                            const int g = decals.group_for(decals.material(wt.plane));
                            const float roll = static_cast<float>(anim::next_random(&shot_rng) % 360u);
                            place_decal(g >= 0 ? g : decals.group_for('C'), wt, roll);
                        }
                        if (fw >= 1.f || bursts) break;
                        float out[3];
                        if (!pen::through(collision, wt, dir, fw * wscript.range, wscript.penetration_power, pen_max, plane_material, &decals, &layers, out)) break;
                        from_f = ((out[0] - eye_p[0]) * dir[0] + (out[1] - eye_p[1]) * dir[1] + (out[2] - eye_p[2]) * dir[2]) / wscript.range;
                        retrace();
                    }
                    // v1.1.0 its way, and what a special round does where it ends.
                    float at[3];
                    const float back[3] = {-dir[0], -dir[1], -dir[2]};
                    for (int k = 0; k < 3; ++k) at[k] = eye_p[k] + (end[k] - eye_p[k]) * stop;
                    chars.shot_dead(eye_p, at);
                    if (muzzle_seen && fx_ok && from_mount) {
                        particles::ControlPoint way[2];
                        memcpy(way[0].pos, muzzle_p, sizeof way[0].pos);
                        memcpy(way[1].pos, at, sizeof way[1].pos);
                        fx.start("weapon_tracers_50cal", way, 2);
                    } else if (muzzle_seen) {
                        tracer(muzzle_p, at, shot_upgrade);
                    }
                    if (!from_mount && (bursts || met == 1)) round_lands(at, met == 1 && wt.fraction <= stop + 1e-4f ? wt.normal : back, shot_upgrade, met, wscript.buckshot_ammo);
                    if (bursts && met) {
                        left_out.by = -1;
                        burst(at, weapon::damage_at(wscript, stop * wscript.range) * whole, met == 1, left_out);
                    }
                }
                if (wev.shove) {
                    chars.set_attacker(-1);
                    const int n = chars.shove(eye_p, fwd, shove_tune.range, shove_tune.cone_cos);
                    chars.set_attacker(-2);
                    shoved += static_cast<unsigned>(n);
                    if (ents.stats().entities)
                        broken += static_cast<unsigned>(ents.damage_breakables_near(eye_p, fwd, shove_tune.range, shove_tune.cone_cos, shove_tune.damage, ent::System::kDmgClub));
                    if (n) LOGI("shove: %d infected", n);
                }
            }
            if (from_mount) wscript = held_script;
            wev = weapon::Events();
            {  // v1.1.0 the blood of all hits of this frame: the player's, the bots', the other Vitas'
                static blow::Bleed bl[64];
                const int nb = chars.take_bleeds(bl, 64);
                if (nb) draw_bleeds(bl, nb);
            }
            const uint64_t tch = plat::now_us();
            const vmapfmt::Fog& wf = world.fog();
            float fogp[3];
            rmath::fog_params(wf.enabled && world.tweaks().fog && shade == render::ShadeMode::Textured, wf.start, wf.end, wf.max_density, fogp);
            laps.lap("shots");  // v0.54: was "misc", now split
            // v0.54.3: items outside the camera's PVS are not drawn, like the infected. v0.66.0 the animated
            // props and the dead bodies too. v1.0.6 and the survivors.
            struct ModelPvs {
                render::WorldRenderer* w;
                float eye[3];
                rmath::Mat4 vp;
            };
            static ModelPvs mpc;
            mpc.w = &world;
            mpc.eye[0] = cam.pos.x;
            mpc.eye[1] = cam.pos.y;
            mpc.eye[2] = cam.pos.z;
            mpc.vp = vp;
            bool (*const model_in_pvs)(void*, const float*, const float*) = [](void* c, const float* mn, const float* mx) {
                ModelPvs* p = static_cast<ModelPvs*>(c);
                return p->w->box_in_pvs(p->eye, mn, mx);
            };
            {  // v1.1.0 the other infected players' ghosts, for one of them
                demo::InfectedCrowd::Ghost g[demo::InfectedCrowd::kGhosts];
                if (kTestDisplay && pl_absent && keys.ghosts > 0) {  // a test: a Hunter who runs about, a crouched Boomer, a Tank
                    static float s_run = 0;
                    s_run += dt, keys.ghosts -= dt;
                    net::GhostsMsg m;
                    m.n = 3;
                    static const uint8_t kCls[3] = {3, 2, 7};
                    const float fy = cam.yaw_deg * 3.14159265f / 180.f;
                    for (int k = 0; k < 3; ++k) {
                        net::GhostsMsg::One& o = m.who[k];
                        const float side = static_cast<float>(k - 1) * 90.f + (k == 0 ? 60.f * sinf(s_run) : 0.f);
                        o.slot = static_cast<uint8_t>(k), o.cls = kCls[k], o.low = k == 1;
                        o.pos[0] = cam.pos.x + 260.f * cosf(fy) + side * sinf(fy), o.pos[1] = cam.pos.y + 260.f * sinf(fy) - side * cosf(fy), o.pos[2] = pl.mv.pos[2];
                        if (k == 0) o.vel[0] = 60.f * cosf(s_run) * sinf(fy), o.vel[1] = -60.f * cosf(s_run) * cosf(fy);
                        o.yaw = remainderf(cam.yaw_deg + 180.f, 360.f);
                    }
                    s_pz.heard(m);
                }
                const int n = pl_absent ? s_pz.ghosts(dt, g) : 0;
                if (n || chars.ghost_slot(0) >= 0) chars.show_ghosts(dt, g, n, &vp);
            }
            if (gb_cfg < 0 || GpuBreakdown::kDrawInfected[gb_cfg]) chars.draw(vp, fogp, fog_rgb, &cs);
            // v0.60.0 [Ours] the survivors held for the escape are out of sight (where the game
            // puts them is not read yet).
            const bool draw_survivors = gb_cfg < 0 || GpuBreakdown::survivors(gb_cfg);  // v0.63.4
            bots.set_visibility(model_in_pvs, &mpc);
            l4d1.set_visibility(model_in_pvs, &mpc);
            if (bots_ok && !escape_held && draw_survivors) bots.draw(vp, fogp, fog_rgb, &cs);
            if (l4d1_ok && l4d1.count() && draw_survivors) l4d1.draw(vp, fogp, fog_rgb, &cs);  // v0.57.1
            laps.lap("draw chars");
            prop_anims.draw(vp, fogp, fog_rgb, ents, &cs, model_in_pvs, &mpc);
            if (map_bodies.count()) {
                MapBodies::View bv;
                bv.vp = &vp;
                bv.fog = fogp;
                bv.fog_color = fog_rgb;
                bv.in_pvs = model_in_pvs;
                bv.alpha = [](void* c, const float* mn, const float* mx, const propfade::Range& r) {
                    ModelPvs* p = static_cast<ModelPvs*>(c);
                    return p->w->prop_opacity(p->vp, p->eye, mn, mx, r);
                };
                bv.ctx = &mpc;
                map_bodies.draw(bv, ents, &cs);
            }
            if (s_ropes.count() && shade == render::ShadeMode::Textured) {  // v1.1.0
                render::DecalView rv;
                rv.view_proj = vp;
                memcpy(rv.fog, fogp, sizeof rv.fog);
                memcpy(rv.fog_color, fog_rgb, sizeof rv.fog_color);
                s_ropes.draw(rv, mpc.eye, model_in_pvs, &mpc, physics.thread());
                s_ropes.update(paused ? 0.f : dt, mpc.eye, ents, collision, physics.thread());
            }
            if (pickups_ok) {
                pickups.set_visibility(model_in_pvs, &mpc);
                pickups.draw(vp, fogp, fog_rgb, ents, mpc.eye, &cs);
            }
            chars_ms = (plat::now_us() - tch) / 1000.f;
        }
        laps.lap("prop draws");  // v0.54.2: animated props and pickups

        // What has befallen survivor `s` (0 the player), as this Vita knows it: a joined player's has it from the host.
        const auto fate_of = [&](int s) {
            const player::Player& p = s == 0 ? pl : bots.body(s - 1);
            music::Fate f = demo::GameMusic::fate_of(chars, s - 1, p);
            f.here = s == 0 || bots.shown(s - 1);
            demo::NetGame::Plight held;
            if (s_net.client() && s_net.plight(s == 0 ? survivor_name.c_str() : bots.name(s - 1), &held)) {
                f.held = static_cast<music::Fate::Hold>(held.held);
                f.biled = held.biled;
                f.burned = held.burned;
                if (s > 0) f.falling = held.falling;
            }
            return f;
        };
        // v0.66.0 the music, as this Vita's survivor hears it (game/music.h).
        if (snd_ok && map.ok && dt > 0) {
            const rcam::Basis mb = rcam::basis(cam);
            demo::GameMusic::Frame mf;
            mf.now = static_cast<double>(plat::now_us()) / 1e6;
            mf.crowd = &chars;
            mf.nav = map.nav.ok() ? &map.nav : nullptr;
            mf.spawning = &spawning;
            mf.world = &collision;
            mf.team_n = 1;
            for (int s = 0; s <= bots.count() && s < demo::InfectedCrowd::kSurvivors; ++s) {
                mf.team[s] = fate_of(s);
                mf.team_n = s + 1;
            }
            mf.health = pl.life == player::Life::Incapacitated ? pl.incap_health : pl.health;
            mf.eye[0] = cam.pos.x, mf.eye[1] = cam.pos.y, mf.eye[2] = cam.pos.z;
            mf.look[0] = mb.fwd.x, mf.look[1] = mb.fwd.y, mf.look[2] = mb.fwd.z;
            mf.adrenaline = pl.adrenaline > 0;
            game_music.update(mf);
            laps.lap("music");
        }
        // Task 26: the listener is the camera.
        if (snd_ok) {
            const rcam::Basis lb = rcam::basis(cam);
            const float lp[3] = {cam.pos.x, cam.pos.y, cam.pos.z}, lr[3] = {lb.right.x, lb.right.y, lb.right.z};
            sounds.set_listener(lp, lr);
            sounds.update(static_cast<double>(plat::now_us()) / 1e6);
            if (ss_ok && map.ok) {
                static std::string ss_last;
                soundscapes.update(dt, sounds, lp, [&](const float* a, const float* b) {
                    coll::Trace tr;
                    const float zero[3] = {0, 0, 0};
                    collision.trace(a, b, zero, zero, vmapfmt::CONTENTS_SOLID, &tr);
                    return tr.fraction >= 1.f;
                });
                if (soundscapes.current() != ss_last) {
                    ss_last = soundscapes.current();
                    LOGI("soundscape -> %s", ss_last.c_str());
                }
            }
        }
        laps.lap("sound");  // v0.54.2
        // v0.50.1: decals on the world, after the opaque geometry.
        if (decals_ok && map.ok && shade == render::ShadeMode::Textured) {
            render::DecalView dv;
            dv.view_proj = vp;
            const vmapfmt::Fog& wf = world.fog();
            rmath::fog_params(wf.enabled && world.tweaks().fog, wf.start, wf.end, wf.max_density, dv.fog);
            memcpy(dv.fog_color, fog_rgb, sizeof dv.fog_color);
            decals.draw(dv);
            if ((pl_absent || (kTestDisplay && keys.ghosts > 0)) && s_marks.count()) {  // v1.1.0
                const float eye[3] = {cam.pos.x, cam.pos.y, cam.pos.z};
                s_marks.draw(dv, eye, static_cast<double>(plat::now_us()) / 1e6, [](void* c, int e) -> const float* {
                    static const float still[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
                    const ent::System& all = *static_cast<const ent::System*>(c);
                    return e == 0 ? still : all.drawn(e) ? all.transform(e).m : nullptr;
                }, &ents);
            }
        }
        laps.lap("decals");  // v0.54.2
        // Task 25: particles in the world, after the opaque geometry.
        if (fx_ok) {
            const uint64_t tp = plat::now_us();
            // [SDK] the map's effects sleep while their entity (control point 0) is outside the
            // camera cluster's PVS, as a dormant client entity's do.
            if (map.ok && map.view.vis_nodes && !map_fx.empty()) {
                static std::vector<uint8_t> row;
                static int row_cluster = -2;
                const float e3[3] = {cam.pos.x, cam.pos.y, cam.pos.z};
                const int cl = vmapfmt::vis_cluster(map.view, e3);
                if (cl != row_cluster) {
                    row.assign((map.view.header->cluster_count + 7) / 8, 0);
                    row_cluster = vmapfmt::vis_pvs_row(map.view, cl, row.data()) ? cl : -1;
                }
                for (size_t i = 0; i < map_fx.size(); ++i) {
                    if (!map_fx[i]) continue;
                    const int c = map_fx_cluster[i];
                    const bool vis = row_cluster < 0 || c < 0 || (row[static_cast<size_t>(c) >> 3] & (1u << (c & 7)));
                    fx.set_dormant(map_fx[i], !vis);
                }
            }
            {
                // [SDK] the systems' level of detail: culled to this frame's view.
                const rmath::Frustum fr = rmath::frustum_from(vp);
                float planes[6][4];
                for (int k = 0; k < 6; ++k) {
                    planes[k][0] = fr.p[k].a;
                    planes[k][1] = fr.p[k].b;
                    planes[k][2] = fr.p[k].c;
                    planes[k][3] = fr.p[k].d;
                }
                const float eye[3] = {cam.pos.x, cam.pos.y, cam.pos.z};
                fx.set_view(eye, planes);
            }
            // v0.62.8 the laser sights (laser_sight.h).
            if (walk) {
                static laser::Own own;
                static int own_fx = 0, other_fx[9] = {};
                const float zero[3] = {0, 0, 0};
                // Where a line from a to b ends: the world, an infected or a survivor.
                auto spot = [&](const float a[3], float b[3], int skip_bot, bool* stuck) {
                    coll::Trace t;
                    collision.trace(a, b, zero, zero, vmapfmt::MASK_SHOT, &t);
                    *stuck = t.start_solid;
                    if (t.start_solid) return false;
                    const bool world = t.fraction < 1.f;
                    memcpy(b, t.end, sizeof t.end);
                    float f = 1.f, best = 2.f;
                    int g = 0, hb = -1;
                    if (chars.trace(a, b, &f, &g, nullptr, 0, &hb) >= 0) best = f;
                    f = 2.f;
                    const int s = bots.count() ? bots.trace(a, b, &f) : -1;
                    if (s >= 0 && s != skip_bot && f < best) best = f;
                    if (best <= 1.f)
                        for (int k = 0; k < 3; ++k) b[k] = a[k] + (b[k] - a[k]) * best;
                    return world || best <= 1.f;
                };
                float gp[3], gx[3][3];
                const rcam::Basis lb = rcam::basis(cam);
                const float e0[3] = {cam.pos.x, cam.pos.y, cam.pos.z}, lf[3] = {lb.fwd.x, lb.fwd.y, lb.fwd.z},
                            lr[3] = {lb.right.x, lb.right.y, lb.right.z}, lu[3] = {lb.up.x, lb.up.y, lb.up.z};
                const bool mine = wstate.laser && mounted < 0 && wstate.reload_done < 0 && pl.life != player::Life::Dead && inv.active() == items::kPrimary &&
                                  inv.current().kind;
                if (mine && !third_person && vm.active() && vm.attachment_at("flashlight", e0, lf, lr, lu, gp, gx)) {
                    const float* v = pl.mv.vel;
                    const float roll = static_cast<float>(anim::next_random(&shot_rng) >> 8) / 16777216.f;
                    laser::Line l = laser::own_line(own, gp, gx[0], e0, lf, wstate.spread, sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]),
                                                    static_cast<float>(fmod(plat::now_us() / 1e6, 3600.0)), dt, fired_ago, roll);
                    bool stuck = false;
                    const bool hit = spot(l.from, l.to, -2, &stuck);
                    particles::ControlPoint cp[4];
                    for (int c = 0; c < 4; ++c) {
                        memcpy(cp[c].pos, gp, sizeof gp);
                        memcpy(cp[c].axis, gx, sizeof gx);
                    }
                    if (hit && l.dot) memcpy(cp[2].pos, l.to, sizeof l.to);
                    if (!stuck)
                        for (int k = 0; k < 3; ++k) cp[3].pos[k] = gp[k] + gx[0][k] * laser::kBeam;
                    if (!own_fx || !fx.alive(own_fx)) own_fx = fx.start("weapon_laser_sight_FP", cp, 4);
                    else
                        for (int c = 0; c < 4; ++c) fx.move(own_fx, c, cp[c]);
                } else if (own_fx) {
                    fx.kill(own_fx);
                    own_fx = 0;
                }
                for (int i = -1; i < 8; ++i) {
                    int& h = other_fx[i + 1];
                    const bool on = i < 0 ? mine && third_person : i < bots.count() && bots.has_laser(i) && bots.body(i).life != player::Life::Dead;
                    float f[3];
                    if (!on || !bots.laser_from(i, gp, f)) {
                        if (h) fx.kill(h);
                        h = 0;
                        continue;
                    }
                    float to[3];
                    for (int k = 0; k < 3; ++k) to[k] = gp[k] + f[k] * laser::kOtherRange;
                    bool stuck = false;
                    spot(gp, to, i, &stuck);
                    if (stuck) memcpy(to, gp, sizeof to);
                    particles::ControlPoint cp[3];
                    memcpy(cp[0].pos, gp, sizeof gp);
                    memcpy(cp[1].pos, gp, sizeof gp);
                    memcpy(cp[2].pos, to, sizeof to);
                    if (!h || !fx.alive(h)) h = fx.start("weapon_laser_sight", cp, 3);
                    else
                        for (int c = 0; c < 3; ++c) fx.move(h, c, cp[c]);
                }
            }
            fx.update(dt);
            const float ms = (plat::now_us() - tp) / 1000.f;
            if (ms > fx_ms_max) fx_ms_max = ms;
            if (fx.particle_count() > fx_peak) fx_peak = fx.particle_count();
            const rcam::Basis bs = rcam::basis(cam);
            render::ParticleView pv;
            pv.view_proj = vp;
            const float e3[3] = {cam.pos.x, cam.pos.y, cam.pos.z}, f3[3] = {bs.fwd.x, bs.fwd.y, bs.fwd.z},
                        r3[3] = {bs.right.x, bs.right.y, bs.right.z}, u3[3] = {bs.up.x, bs.up.y, bs.up.z};
            memcpy(pv.eye, e3, sizeof e3);
            memcpy(pv.fwd, f3, sizeof f3);
            memcpy(pv.right, r3, sizeof r3);
            memcpy(pv.up, u3, sizeof u3);
            pv.tan_half_vfov = tanf(rmath::vfov_of(intro.fov * 3.14159265f / 180.f) * 0.5f);
            pv.pixels = static_cast<float>(kScreenH);
            const vmapfmt::Fog& wf = world.fog();
            rmath::fog_params(wf.enabled && world.tweaks().fog && shade == render::ShadeMode::Textured, wf.start, wf.end, wf.max_density, pv.fog);
            memcpy(pv.fog_color, fog_rgb, sizeof pv.fog_color);
            render::ParticleDrawStats pds;
            const uint64_t tdraw = plat::now_us();
            if (depth_kept == 1 && fx_renderer.bends_light(fx, true) && (pv.scene = post.scene(kScreenW, kScreenH, &pv.scene_top)) != 0) {
                vglSetFramebufferStoreLoadMode(0, GL_FALSE, GL_TRUE);
                depth_kept = 2;
                ++goo_frames;
            }
            pixel_vis.begin_frame(dt, e3);
            if (gb_cfg < 0 || GpuBreakdown::particles(gb_cfg)) fx_renderer.draw(fx, pv, false, &pds);
            if (map.ok && map.lamps.ok() && (gb_cfg < 0 || GpuBreakdown::particles(gb_cfg))) {  // v0.66.4 the glows over the lamps
                struct Ctx {
                    render::WorldRenderer* w;
                    const float* eye;
                    const rmath::Mat4* vp;
                } ctx{&world, e3, &vp};
                LampGlows::View gv;
                gv.vp = vp;
                memcpy(gv.eye, e3, sizeof e3);
                memcpy(gv.fwd, f3, sizeof f3);
                memcpy(gv.right, r3, sizeof r3);
                memcpy(gv.up, u3, sizeof u3);
                memcpy(gv.fog, pv.fog, sizeof gv.fog);
                gv.exposure = world.exposure();
                gv.scene = render::g_scene;  // (with the exposure in it)
                gv.pixels = static_cast<float>(kScreenH) * 0.5f / pv.tan_half_vfov;
                gv.in_pvs = [](void* c, const float mn[3], const float mx[3]) {
                    const Ctx* p = static_cast<const Ctx*>(c);
                    return p->w->box_in_pvs(p->eye, mn, mx);
                };
                gv.opacity = [](void* c, const float mn[3], const float mx[3], const propfade::Range& r) {
                    const Ctx* p = static_cast<const Ctx*>(c);
                    return p->w->prop_opacity(*p->vp, p->eye, mn, mx, r);
                };
                gv.ctx = &ctx;
                lamp_glows.draw(gv, ents, collision, pixel_vis, dt);
            }
            // 0.55.11: [Bin]/[SDK] the main view's pixel visibility tests, after the world, models,
            // glows and particles and before the view model, against this scene's depth.
            pixel_vis.end_view(vp, e3, r3, u3, kScreenH);
            const float dms = (plat::now_us() - tdraw) / 1000.f;
            if (dms > fx_draw_ms_max) fx_draw_ms_max = dms;
            if (pds.particles > fx_drawn_max) fx_drawn_max = pds.particles;
            if (pds.draws > fx_draws_max) fx_draws_max = pds.draws;
        }
        laps.lap("particles");  // v0.54.2

        for (int s = 0; s <= SurvivorBots::kMax; ++s) {  // v1.1.0
            if (s > bots.count()) {
                s_loud[s].clear();
                continue;
            }
            const player::Player& p = s ? bots.body(s - 1) : pl;
            s_loud[s].update(dt, p.life == player::Life::Incapacitated || p.hang.on || (p.life == player::Life::Alive && fate_of(s).held != music::Fate::Free));
        }
        // v1.0.6 [Bin] the survivors' outlines through walls (game/survivor_glow.h): after all of the world. None in the death
        // camera, in Realism (sv_disable_glow_survivors) and, [Ours], while a camera of the map's shows the picture.
        if (team_glow_ok && walk && map.ok && gb_cfg < 0) {
            if (mode_rules.survivor_glows_disabled || escape_held || intro.active() || outro_camera >= 0 || (pl.life == player::Life::Dead && spec.target() < 0 && !(pl_absent && s_pz.out()))) {
                team_glow.rest();
            } else {
                demo::TeamGlow::Frame tg;
                const bool theirs = spec.target() >= 0;
                const player::Player& who = theirs ? bots.body(spec.target()) : pl;
                const rcam::Basis gb = rcam::basis(cam);
                tg.by.view[0] = cam.pos.x, tg.by.view[1] = cam.pos.y, tg.by.view[2] = cam.pos.z;
                tg.by.fwd[0] = gb.fwd.x, tg.by.fwd[1] = gb.fwd.y, tg.by.fwd[2] = gb.fwd.z;
                memcpy(tg.by.eye, who.mv.pos, sizeof tg.by.eye);
                tg.by.eye[2] += player::eye_height(who);
                tg.by.down = who.life == player::Life::Incapacitated;
                tg.whose = theirs ? spec.target() + 1 : 0;
                tg.dt = dt;
                tg.bots = &bots;
                tg.guests = l4d1_ok ? &l4d1 : nullptr;
                tg.crowd = &chars;
                tg.world = &collision;
                tg.self = &pl;
                music::Fate fates[demo::TeamGlow::kTeam];
                tg.fate = fates;
                tg.team = 0;
                for (int s = 0; s <= bots.count() && s < demo::TeamGlow::kTeam; ++s) fates[tg.team++] = fate_of(s);
                float loud[demo::TeamGlow::kTeam] = {};
                if (pl_absent) {  // v1.1.0 one of the infected looks
                    for (int s = 0; s < tg.team && s <= SurvivorBots::kMax; ++s) loud[s] = s_loud[s].outline();
                    tg.loud = loud;
                    tg.own = s_pz.uid();
                    tg.now = static_cast<float>(fmod(static_cast<double>(plat::now_us()) / 1e6, 6.283185307179586));  // (ten beats a turn)
                }
                team_glow.update(tg);
#ifdef L4D2VITA_ONLINE_TEST
                if (static int was = 0; team_glow.shown() != was) LOGI("outlines: %d shown", was = team_glow.shown());
#endif
                team_glow.draw(vp, tg, &cs);
            }
            laps.lap("outlines");
        }

        // Task 18: the weapon in the survivor's hands, over everything else in the world.
        if (vm.active()) {
            if (walk) {  // v1.0.6
                const bool theirs = vm_borrowed && spec.target() >= 0;
                const player::Player& who = theirs ? bots.body(spec.target()) : pl;
                const items::Kind* k = theirs ? bots.weapon(spec.target()) : inv.current().kind;
                vm.carry(dt, who.mv.vel, theirs ? spec_of.yaw : pl.yaw, theirs ? spec_of.pitch : pl.pitch, player::run_speed(who), player::kWalkSpeed,
                         k && k->cls == "weapon_molotov" ? 1.f : player::standing(who));
            }
            vm.update(dt);
            {
                // v0.44: the viewmodel's own sound events (reloads, pumps, deploys); the pistol keeps
                // the survivor gesture's reload sounds above.
                const char* const* names = nullptr;
                const int n = vm.take_sounds(&names);
                const items::Kind* vk = inv.current().kind;
                if (!vm_borrowed && !(vk && vk->cls == "weapon_pistol"))
                    for (int k = 0; k < n; ++k) play_at(names[k], kSndPlayer, nullptr);
                // v1.1.0 and the casings they throw out: "effect attachment".
                const char(*brass)[64] = nullptr;
                const int thrown = vm.take_casings(&brass);
                for (int k = 0; fx_ok && !third_person && k < thrown; ++k) {
                    char what[64], where[64] = "shell";
                    particles::ControlPoint cp;
                    if (sscanf(brass[k], "%63s %63s", what, where) >= 1 && vm.attachment(where, cp.pos, cp.axis)) fx.start(what, cp);
                }
            }
            if (walk && (spec.view() == spectate::View::Eyes ? vm_borrowed : pl_absent ? s_pz.alive() && !s_pz.outside() && vm_borrowed : pl.life != player::Life::Dead) && (gb_cfg < 0 || gb_cfg == GpuBreakdown::kPlusViewmodel) && !intro.active() &&
                outro_camera < 0 && !third_person && mounted < 0 && !(sight.narrowed() && has_glass())) {
                // [Bin] cl_viewmodelfovsurvivor 51, counted like the world's.
                const float vm_vfov = rmath::vfov_of(zoom::hands_angle(51.f, sight.angle()) * 3.14159265f / 180.f);
                const rmath::Mat4 vproj = rmath::perspective(vm_vfov, aspect, 1.f, 32768.f);  // v0.62.8 far enough for the laser's dot
                rcam::Basis bs = rcam::basis(cam);
                // v0.66.0 [SDK] CalcViewModelView: the weapon takes a tenth of the shake over the view's own.
                const float vm_roll = cam.roll_deg + shake::kWeaponShare * view_shake.roll();
                if (vm_roll != 0) {
                    const float r = vm_roll * 3.14159265f / 180.f, cr = cosf(r), sr = sinf(r);
                    const rmath::Vec3 right = rmath::add(rmath::scale(bs.right, cr), rmath::scale(bs.up, -sr));
                    const rmath::Vec3 up = rmath::add(rmath::scale(bs.up, cr), rmath::scale(bs.right, sr));
                    bs.right = right;
                    bs.up = up;
                }
                const float* sk = view_shake.offset();
                const float e3[3] = {cam.pos.x + shake::kWeaponShare * sk[0], cam.pos.y + shake::kWeaponShare * sk[1], cam.pos.z + shake::kWeaponShare * sk[2]},
                            f3[3] = {bs.fwd.x, bs.fwd.y, bs.fwd.z}, r3[3] = {bs.right.x, bs.right.y, bs.right.z}, u3[3] = {bs.up.x, bs.up.y, bs.up.z};
                vm.draw(vproj, rcam::view_matrix(cam), e3, f3, r3, u3, &cs);
                laps.lap("viewmodel");
                // Task 25: view-model effects (the muzzle flash) with the weapon's projection,
                // following the muzzle.
                if (fx_ok) {
                    particles::ControlPoint mcp;
                    if (muzzle_fx && fx.alive(muzzle_fx) && (vm.attachment(muzzle_name(), mcp.pos, mcp.axis) || vm.attachment("muzzle_flash", mcp.pos, mcp.axis)))
                        fx.move(muzzle_fx, mcp);
                    // v1.1.0 [Bin] client.dll 0x102f7ff0: the chainsaw sprays from its "attach_blood" for as long as it cuts something.
                    if (saw_spray || item_clock < saw_cuts_until) {
                        const bool on = item_clock < saw_cuts_until && vm.attachment("attach_blood", mcp.pos, mcp.axis);
                        if (!on) fx.stop(saw_spray), saw_spray = 0;
                        else if (saw_spray && fx.alive(saw_spray)) fx.move(saw_spray, mcp);
                        else saw_spray = fx.start("blood_chainsaw_constant_fp", mcp);
                    }
                    render::ParticleView pv;
                    pv.view_proj = rmath::mul(vproj, rcam::view_matrix(cam));
                    memcpy(pv.eye, e3, sizeof e3);
                    memcpy(pv.fwd, f3, sizeof f3);
                    memcpy(pv.right, r3, sizeof r3);
                    memcpy(pv.up, u3, sizeof u3);
                    pv.tan_half_vfov = tanf(vm_vfov * 0.5f);
                    pv.pixels = static_cast<float>(kScreenH);
                    fx_renderer.draw(fx, pv, true, nullptr);
                }
            }
        }
        if (fx_ok) {
            fx.drawn();
            pixel_vis.end_scene();  // [Bin] PixelVisibility_EndScene: after the view model
        }

        laps.lap("fx");
        // v0.66.0 what being down, pinned, biled, ... does to the picture (render/post_effect).
        if (map.ok && walk && post.ready() && gb_cfg < 0) {
            screenfx::Input si;
            si.alive = pl.life != player::Life::Dead;
            si.down = pl.life == player::Life::Incapacitated;
            si.ledge = pl.hang.on;
            si.health = si.down ? pl.incap_health : pl.health;
            using P = infected::Pin;
            si.pinned = pin_now == P::Pounce || pin_now == P::Pound;
            si.choked = pin_now == P::Choke;
            si.helped = bots_ok && si.down && bots.reviving_player(&si.help_done) >= 0;
            const float bile_time = chars.tuning().sp.bile_time, bile_left = si.alive ? chars.bile_left(-1) : 0.f;
            si.bile = bile_time > 0.f ? bile_left / bile_time : 0.f;
            si.adrenaline = pl.adrenaline > 0.f;
            si.last_life = si.alive && player::last_life(pl);
            si.intensity = dir.intensity_of(0);
            const screenfx::Values& sv = screen_fx.update(si, dt);
            // [Bin] client.dll 0x1025d780: the bile's blobs start with each new covering, unless
            // they still run, and stop after 17 s or with the bile.
            if (bile_system) {
                const bool want = bile_left > 0.f && bile_time - bile_left < 17.f;
                if (want && !bile_fx.alive(bile_run) && bile_left > bile_seen) {
                    // [Bin] 0x10151310: a screen-space effect's control point stands at the
                    // origin, facing along x with its right along y.
                    particles::ControlPoint cp;
                    const float ax[3][3] = {{1, 0, 0}, {0, -1, 0}, {0, 0, 1}};
                    memset(cp.pos, 0, sizeof cp.pos);
                    memcpy(cp.axis, ax, sizeof ax);
                    bile_run = bile_fx.start("boomer_vomit_screeneffect", cp);
                } else if (!want && bile_run) {
                    bile_fx.kill(bile_run);
                    bile_run = 0;
                }
                bile_seen = bile_left;
                if (bile_run) bile_fx.update(dt);
            }
            bool blobs = bile_run && bile_fx.particle_count() > 0;
            render::ParticleView bv;
            if (blobs && post.begin_bile(kScreenW, kScreenH, bv.view_proj.m)) {
                const float ex[4][3] = {{0, 0, 0}, {0, 0, -1}, {1, 0, 0}, {0, 1, 0}};
                memcpy(bv.eye, ex[0], sizeof bv.eye);
                memcpy(bv.fwd, ex[1], sizeof bv.fwd);
                memcpy(bv.right, ex[2], sizeof bv.right);
                memcpy(bv.up, ex[3], sizeof bv.up);
                bv.tan_half_vfov = 1.f;
                const float scene = render::g_scene;
                render::g_scene = 1.f;
                fx_renderer.draw(bile_fx, bv, true, nullptr);
                render::g_scene = scene;
                bile_fx.drawn();
                post.end_bile(kScreenW, kScreenH);
            } else {
                blobs = false;
            }
            post.set_long(pcap.old_way(BeforeAfterCapture::kEffects));  // v1.0.6
            using Sight = render::PostEffect::Sight;
            post.see_as(!pl_absent || !s_pz.out() ? Sight::Survivors : s_pz.ghost() ? Sight::Ghost : Sight::Infected);  // v1.1.0
            if (blobs || !screen_fx.plain()) post.apply(sv, screen_fx.last_life_colours(), blobs, kScreenW, kScreenH);
            else if (post.coloured()) post.apply_colours(kScreenW, kScreenH);
            laps.lap("screen effect");
        }
        // v1.1.0 [Bin] client.dll 0x102bf810: the blood and mud on the picture, one of what is due a frame.
        if (splat_ok && map.ok) {
            splatter::Kind kind;
            if (const int n = splats.step(dt, &kind)) {
                particles::ControlPoint cp;  // as the bile's: at the origin, facing along x with its right along y
                const float ax[3][3] = {{1, 0, 0}, {0, -1, 0}, {0, 0, 1}};
                memset(cp.pos, 0, sizeof cp.pos);
                memcpy(cp.axis, ax, sizeof ax);
                for (int k = 0; k < n; ++k) splat_fx.start(splatter::effect(kind), cp);
                if (pl.life != player::Life::Dead) play_at("Blood.Splat", kSndPlayer, nullptr);
            }
            if (!splat_fx.instances().empty()) {
                splat_fx.update(dt);
                render::ParticleView sv;
                memset(sv.view_proj.m, 0, sizeof sv.view_proj.m);
                for (float* v : {sv.eye, sv.fwd, sv.right, sv.up}) memset(v, 0, sizeof sv.eye);
                sv.view_proj.m[0] = sv.view_proj.m[5] = 0.01f, sv.view_proj.m[10] = -0.01f, sv.view_proj.m[15] = 1.f;
                sv.fwd[2] = -1.f, sv.right[0] = 1.f, sv.up[1] = 1.f;
                sv.tan_half_vfov = 1.f;
                const float scene = render::g_scene;
                render::g_scene = 1.f;
                glDisable(GL_DEPTH_TEST);
                fx_renderer.draw(splat_fx, sv, true, nullptr);
                render::g_scene = scene;
                splat_fx.drawn();
            }
        }
        // 0.55.6: the capture reads the 3D scene here, before the fade, HUD and overlay (v1.0.6: with the screen's effect).
        if (pcap.active()) pcap.after_scene(kScreenW, kScreenH);
        // v0.60.0 the stats panel's frozen frame: the world as drawn, before the HUD ([Data]
        // _rt_SmallFB0 is the scene's).
        if (!transition_map.empty() && map.ok && !transition_frozen) {
            end_art.load(kDataDir);
            transition_frozen = freeze.capture(kScreenW, kScreenH);
            transition_us = plat::now_us();
        }
        // v0.52: env_fade's screen fade, under the HUD.
        fade::update(screen_fade, map.ok ? dt : 0.f);
        if (const float fa = fade::alpha(screen_fade); fa > 0.f && map.ok) {
            render::debug_begin(kScreenW, kScreenH);
            render::debug_rect(0, 0, kScreenW, kScreenH,
                               render::rgba(static_cast<uint8_t>(screen_fade.rgb[0] * 255.f), static_cast<uint8_t>(screen_fade.rgb[1] * 255.f),
                                            static_cast<uint8_t>(screen_fade.rgb[2] * 255.f), static_cast<uint8_t>(fa * 255.f)));
            render::debug_end();
        }
        const uint64_t to = plat::now_us();
        // Damage flash ([Bin] z_damage_screen_fade_alpha / _duration; the colour is [Ours]).
        if (!overlay_off && walk && player::flash_alpha(pl) > 0) {
            render::debug_begin(kScreenW, kScreenH);
            render::debug_rect(0, 0, kScreenW, kScreenH, render::rgba(255, 0, 0, static_cast<uint8_t>(player::flash_alpha(pl) * 255.f)));
            render::debug_end();
        }
        if (!kTestDisplay && !overlay_off && !map.ok) {  // without a map there is nothing but why to show
            render::debug_begin(kScreenW, kScreenH);
            render::debug_textf(8, 8, 2, render::rgba(255, 120, 100), "%s", map.status);
            render::debug_end();
        }
        if (kTestDisplay && !overlay_off && (test_text || !map.ok)) {
            render::debug_begin(kScreenW, kScreenH);
            using render::rgba;
            const float s = 2, lh = 7 * s;
            float y = 8;
            static Clocks overlay_clk = Clocks::now();  // CPU / GPU, refreshed twice a second
            if (frames % 30 == 0) overlay_clk = Clocks::now();
            render::debug_textf(8, y, s, rgba(140, 255, 140), "%.1f FPS %.2f MS  CPU %.2f MS  %u/%u CHUNKS %s%u DRAWS %u TRIS  %d/%d MHZ", stats.fps(),
                                stats.avg_ms(), cpu_ms, ds.chunks_drawn, ds.chunks_total, world.tweaks().pvs ? "" : "NOPVS ", ds.draws, ds.triangles, overlay_clk.cpu,
                                overlay_clk.gpu);
            y += lh;
            const float hs = sqrtf(player.vel[0] * player.vel[0] + player.vel[1] * player.vel[1]);
            render::debug_textf(8, y, s, map.ok ? rgba(220, 220, 220) : rgba(255, 120, 100), "%s  [%s%s %s]  %s%s%s %3.0f U/S", map.status,
                                render::shade_mode_name(shade), world.tweaks().fog ? "" : " NOFOG", render::tex_filter_name(textures.filter()), walk ? "WALK" : "FLY",
                                walk ? (player.on_ground ? " GROUND" : " AIR") : "", walk && clips ? " CLIPS" : "", walk ? hs : 0.f);
            y += lh;
            if (walk) {
                const bool down = pl.life != player::Life::Alive;
                render::debug_textf(8, y, s,
                                    pl.life == player::Life::Dead ? rgba(255, 80, 80)
                                    : down                         ? rgba(255, 160, 80)
                                    : player::last_life(pl)        ? rgba(230, 230, 230)
                                                                   : rgba(140, 220, 255),
                                    "HEALTH %.0f +%.0f TEMP  %s%s%s  DOWNED %d/%d  %s%s", down ? pl.incap_health : pl.health, pl.temp_health,
                                    player::life_name(pl.life), player::limping(pl) ? " LIMP" : "", player::last_life(pl) ? " LAST LIFE" : "",
                                    pl.incap_count, pl.tune.max_incapacitated_count, tune::difficulty_name(pl.difficulty),
                                    pl.life == player::Life::Dead ? "  SQUARE RESPAWN" : "");
                y += lh;
            }
            {
                const demo::CrowdStats& st = chars.stats();
                render::debug_textf(8, y, s, rgba(255, 200, 160),
                                    "INFECTED %d (CALM %d WANDER %d CHASE %d ATTACK %d LOST %d) BODIES %d  AI %.2f POSE %.2f (%d IN VIEW) DRAW %.2f MS  NAV %u",
                                    st.living, chars.calm(), st.by_state[1], chars.chasing(), st.by_state[7], st.by_state[8], st.agents - st.living, st.behaviour_ms,
                                    st.pose_ms, st.posed, chars_ms, map.nav.area_count());
                y += lh;
            }
            if (test_text == 2) {
                render::debug_textf(8, y, s, rgba(220, 220, 220), "EYE %.0f %.0f %.0f  YAW %.0f PITCH %.0f  VSYNC %s", cam.pos.x,
                                    cam.pos.y, cam.pos.z, cam.yaw_deg, cam.pitch_deg, vsync ? "ON" : "OFF");
                y += lh;
                render::debug_textf(8, y, s, rgba(220, 220, 220), "COLLISION %u BRUSHES  LAST TRACE %u TESTS  MOVE %.3f MS",
                                    collision.brush_count(), collision.last_tests(), move_ms);
                y += lh;
                render::debug_textf(8, y, s, rgba(220, 220, 220), "MAP %d/%d  BUILD %s", map_idx + 1, maps.count, kVersion);
                y += lh;
                render::debug_textf(8, y, s, rgba(220, 220, 220), "TEXTURES %u KB IN %.0f MS  FREE VRAM %u KB  BINDS %u", map.tex.bytes / 1024,
                                    map.tex.ms, static_cast<unsigned>(vglMemFree(VGL_MEM_VRAM) / 1024), ds.texture_binds);
                y += lh;
                render::debug_text(8, kScreenH - 3 * lh - 4, s, rgba(255, 220, 120),
                                   "X JUMP  O RELOAD  SQUARE USE  TRIANGLE LAST WEAPON  R FIRE  L SHOVE  UP LIGHT  LEFT/RIGHT/DOWN THROW, HEAL, PILLS\n"
                                   "REAR TOUCHPAD, UPPER LEFT: CROUCH, UPPER RIGHT: TURN ROUND  START MENU  SELECT THIS TEXT  SELECT+  TRIANGLE FLY  O RESTART  SQUARE INFECTED\n"
                                   "X CLEAR  L CLIPS  R GPU TEST  LEFT DIRECTOR  RIGHT SHADE/FOG  UP VSYNC  DOWN PVS  START EXIT  LOWER LEFT CAPTURE");
            }
            render::debug_end();
        }
        // Instructor hints (game/locator.h, app/hint_draw.h): where the game's locator puts them.
        if (walk && hint_font.ok()) {
            // v0.63.1: static, with its own copy: the panel keeps the frame and places new hints with it
            // on the next update, after this block is gone.
            struct HintView {
                rmath::Mat4 vp;
            };
            static HintView hv;
            hv.vp = vp;
            loc::Frame lf;
            lf.w = kScreenW;
            lf.h = kScreenH;
            lf.ctx = &hv;
            lf.project = [](void* c, const float at[3], float* x, float* y) {
                const rmath::Vec4 p = rmath::transform(static_cast<HintView*>(c)->vp, rmath::v3(at[0], at[1], at[2]));
                const bool front = p.w > 0.001f;
                // [SDK] ScreenTransform: behind the eye it is thrown far off to the same side.
                const float k = front ? 1.f / p.w : 100000.f;
                *x = (p.x * k * 0.5f + 0.5f) * static_cast<float>(kScreenW);
                *y = (0.5f - p.y * k * 0.5f) * static_cast<float>(kScreenH);
                return front;
            };
            lf.text_width = [](void*, const char* t) { return hint_font.width(t); };
            lf.icon_aspect = [](void*, const char* n) { return demo::hint_icon_aspect(hud_icons, n); };
            const float hy = pl.yaw * 3.14159265f / 180.f, hp = pl.pitch * 3.14159265f / 180.f;
            const float he[3] = {cam.pos.x, cam.pos.y, cam.pos.z};
            memcpy(lf.eye, he, sizeof he);
            lf.right[0] = sinf(hy);
            lf.right[1] = -cosf(hy);
            lf.right[2] = 0;
            lf.up[0] = sinf(hp) * cosf(hy);
            lf.up[1] = sinf(hp) * sinf(hy);
            lf.up[2] = cosf(hp);
            lf.yaw = pl.yaw;
            instructor.locators().layout(lf, instructor.now(), dt);
            if (!overlay_off && (gb_cfg < 0 || gb_cfg == GpuBreakdown::kPlusHud)) {
                render::hud_begin(kScreenW, kScreenH);
                demo::hint_draw(instructor.locators(), hud_icons, hint_font, instructor.now());
                render::hud_end();
            }
        }
        // v1.0.3 where the hits came from. A joined player's: only what the host says, who does the hurting.
        const player::Player::Struck struck = s_net.client() ? told_hit : pl.struck;
        pl.struck = told_hit = {};
        if (walk && (struck.amount > 0 || hit_marks.count())) {
            hitmark::View hv;
            hv.eye[0] = cam.pos.x, hv.eye[1] = cam.pos.y, hv.eye[2] = cam.pos.z;
            hv.yaw = cam.yaw_deg;
            hv.pitch = cam.pitch_deg;
            hv.width = kScreenW;
            hv.height = kScreenH;
            const hitmark::Finder attacker = [&](const dmg::By& by, float at[3]) {
                const player::Player* p = nullptr;
                switch (by.kind) {
                    case dmg::By::Kind::World: at[0] = at[1] = at[2] = 0; return true;
                    case dmg::By::Kind::Infected: return chars.eyes_of(static_cast<uint32_t>(by.id), at);
                    case dmg::By::Kind::Survivor: p = by.id < 0 ? &pl : by.id < bots.count() ? &bots.body(by.id) : nullptr; break;
                    default: break;
                }
                if (!p) return false;
                memcpy(at, p->mv.pos, 12);
                at[2] += move::eye_height(p->mv, p->mp);
                return true;
            };
            const double t = static_cast<double>(plat::now_us()) / 1e6;
            if (struck.amount > 0 && pl.life != player::Life::Dead) {
                static uint32_t seed = 1;
                float noise[3];
                for (float& n : noise) {
                    seed = seed * 1664525u + 1013904223u;
                    n = static_cast<float>(seed >> 8) / 8388607.5f - 1.f;
                }
                hit_marks.hit(struck.amount, struck.by, attacker, hv, t, noise);
#ifdef L4D2VITA_ONLINE_TEST
                LOGI("marks: %.1f by %d/%d, %d now", static_cast<double>(struck.amount), static_cast<int>(struck.by.kind), static_cast<int>(struck.by.id), hit_marks.count());
#endif
            }
            hitmark::Quad q[hitmark::kMost];
            const int n = hit_marks.draw(attacker, hv, t, q, hitmark::kMost);
            if (n && pain_tex && pl.life != player::Life::Dead && !overlay_off && !intro.active() && outro_camera < 0 && transition_map.empty() && !crawl.active()) {
                render::hud_begin(kScreenW, kScreenH);
                for (int k = 0; k < n; ++k)
                    render::hud_image_added(pain_tex, q[k].x, q[k].y, q[k].w, q[k].h, 0, 0, 1, 1, 0xffffff00u | static_cast<uint32_t>(q[k].alpha * 255.f), q[k].angle);
                render::hud_end();
            }
        }
        // Task 19: the survivor's health panel and weapon slot (bottom right, the game's own layout and images).
        if (walk && health_panel.ok() && (gb_cfg < 0 || gb_cfg == GpuBreakdown::kPlusHud) && !overlay_off && !intro.active() && outro_camera < 0 && transition_map.empty() && !crawl.active()) {
            render::hud_begin(kScreenW, kScreenH);
            if (sight.narrowed() && scope_glass() && pl.life == player::Life::Alive && !third_person) {  // v1.0.6 [Bin] 0x1022d6b0
                const zoom::Glass g = zoom::glass(kScreenW, kScreenH);
                const float a = 1.f / 512.f, b = 511.f / 512.f;
                const auto part = [&](int x0, int y0, int x1, int y1, bool right, bool low) {
                    render::hud_image_glass(scope_tex, static_cast<float>(x0), static_cast<float>(y0), static_cast<float>(x1 - x0), static_cast<float>(y1 - y0),
                                            right ? b : a, low ? b : a, right ? a : b, low ? a : b);
                };
                part(g.x0, g.y0, g.cx, g.cy, false, false);
                part(g.cx - 1, g.y0, g.x1, g.cy + 1, true, false);
                part(g.cx, g.cy, g.x1, g.y1, true, true);
                part(g.x0, g.cy, g.cx, g.y1, false, true);
                render::hud_rect(0, 0, static_cast<float>(g.x0 + 5), static_cast<float>(kScreenH), 0x000000FFu);
                render::hud_rect(static_cast<float>(g.x1 - 5), 0, static_cast<float>(kScreenW - g.x1 + 5), static_cast<float>(kScreenH), 0x000000FFu);
                render::hud_cover_around(static_cast<float>(g.cx), static_cast<float>(g.cy), static_cast<float>(g.cx - g.x0) * 0.6f);  // the clear part of the lens
            }
            if (pl.life == player::Life::Dead && !pl_absent) {
                // v1.0.5 [Data] resource/ui/spectatorsurvivor.res: a black bar, the skull and "YOU ARE DEAD".
                static render::HudFont title, small;
                static render::HudIcon skull;
                static int have = -1;
                if (have < 0) {
                    render::hud_load_font(kDataDir, "frametitle", &title);
                    render::hud_load_font(kDataDir, "uidefault", &small);  // [Data] clientscheme's BodyText_medium is the same one
                    have = hud_icons.find("icon_skull", &skull) ? 1 : 0;
                }
                const float k = static_cast<float>(kScreenH) / 480.f;
                render::hud_rect(0, 0, static_cast<float>(kScreenW), 75.f * k, 0x000000FFu);
                if (have) render::hud_icon(skull, 61.f * k, 34.f * k, 24.f * k, 24.f * k, 0xFFFFFFFFu);
                const std::string words = game_feed.text_for("#L4D_pz_spectator_title");
                if (title.ok()) render::hud_text(title, 89.f * k, 34.f * k, 0xFFFFFFFFu, words.c_str(), false);
                // v1.0.6 [Bin] client.dll 0x102cc7a0: the line below it. A finale goes on; or somebody else is on their feet
                // and somebody is free, then in the modes based on co-op they will come; or nobody is left.
                bool stands = false, free = false;
                for (int b = 0; b < bots.count(); ++b) {
                    const player::Player& p = bots.body(b);
                    if (!bots.shown(b) || p.life == player::Life::Dead) continue;
                    demo::NetGame::Plight held;
                    demo::InfectedCrowd::PinInfo pin;
                    stands |= p.life == player::Life::Alive;
                    free |= !(s_net.client() ? s_net.plight(bots.name(b), &held) && held.held : chars.pin_of(b, &pin));
                }
                const bool come = !mode_table.size() || mode_table.is_coop(game_mode.c_str());
                const bool event = s_net.client() ? s_finale : dir.event() != director::Event::None;  // [Bin] 0x1025c710
                const char* below = event ? "#L4D_Scenario_Finale_Death_Message" : !(stands && free) ? "#L4D_Scenario_Survivors_Dead"
                                    : come ? "#L4D_Instructor_notify_awaiting_rescue" : nullptr;
                if (below && small.ok()) render::hud_text(small, 100.f * k, 57.f * k, 0xA81A1AFFu, game_feed.text_for(below).c_str(), false);
            }
            // v1.0.6 whose voice is heard: a survivor's player's.
            auto speaks = [&](const char* who) {
                const char* const* const all = survivor_set == 1 ? kWhoL4D1 : kWhoL4D2;
                for (int c = 0; s_net.active() && c < 4; ++c)
                    if (strcmp(all[c], who) == 0) return s_voice.speaks(s_mp.slot_of(c));
                return false;
            };
            if (!pl_absent) health_panel.draw(pl, kScreenW, kScreenH, speaks(survivor_name.c_str()));
            else if (!rounds.board_up() && !score_open) s_pz.draw(kScreenW, kScreenH);  // v1.1.0
            if (rounds.kind() != net::RoundKind::Scavenge) scavenge_hud.draw(ents.scavenge(), kScreenW, kScreenH);  // v0.67.0 (a finale's)
            // v0.48: the teammates, bottom left (CHudTeamDisplay), with the names the game shows.
            for (int b = 0; b < bots.count() && b < 4; ++b) {
                demo::HealthPanel::Mate m;
                m.p = &bots.body(b);
                m.who = bots.name(b);
                m.name = demo::survivor_shown_name(m.who);  // v0.62.8 a player's PSN name
                m.speaks = speaks(m.who);
                const items::Inventory& bi = bots.inventory(b);
                // [Data] the small icons mod_textures.txt has: pipe bomb, molotov (also the bile jar
                // [Ours], which has none), medkit, ammo pack (the upgrade packs and the defibrillator
                // [Ours]), pills and adrenaline.
                if (const items::Kind* t = bi.slot(items::kThrowable).kind)
                    m.throwable = t->cls == "weapon_pipe_bomb" ? "icon_equip_pipebomb_small" : "icon_equip_molotov_small";
                if (const items::Kind* t = bi.slot(items::kKit).kind)
                    m.kit = t->cls == "weapon_first_aid_kit" ? "icon_equip_medkit_small" : "icon_equip_ammopack_small";
                if (const items::Kind* t = bi.slot(items::kPills).kind)
                    m.pills = t->cls == "weapon_adrenaline" ? "icon_equip_adrenaline_small" : "icon_equip_pills_small";
                health_panel.draw_teammate(b, m, kScreenW, kScreenH);
            }
            if (vm.active() && pl.life != player::Life::Dead) {
                const items::Kind* hk = inv.current().kind;
                const bool gun = hk && hk->gun_like();
                demo::HealthPanel::Slot hs[5];
                for (int k = 0; k < 5; ++k) {
                    const items::Kind* sk = inv.slot(k).kind;
                    if (!sk) continue;
                    hs[k].icon = sk->icon.empty() ? nullptr : sk->icon.c_str();
                    hs[k].x = sk->icon_x;
                    hs[k].y = sk->icon_y;
                    hs[k].w = sk->icon_w;
                    hs[k].h = sk->icon_h;
                    hs[k].active = inv.active() == k;
                    if (!hs[k].icon && k == items::kSecondary) hs[k].icon = "vgui/hud/icon_pistol";
                }
                const bool fuel = hk && hk->cls == "weapon_chainsaw";
                health_panel.draw_weapon(hs, gun || fuel ? wstate.clip : -1, gun && wstate.reserve >= 0 ? wstate.reserve : -1, kScreenW,
                                         kScreenH);
            }
            if ((vm.active() || mounted >= 0) && pl.life != player::Life::Dead && !(sight.narrowed() && scope_glass())) {
                // The crosshair ([Bin] client.dll CHudTerrorCrosshair, cl_crosshair_* defaults:
                // colour 138 182 220, alpha 255, thickness 2, dynamic 1). Dynamic: the spread
                // in pixels p; the gap from the centre is 0.4 p (at least 2); each line is
                // the larger of 1/128 of the screen width and 0.2 p, at least twice the gap,
                // at most 1.25% of the width. [Ours] p = spread / horizontal FOV x width.
                const float W = static_cast<float>(kScreenW);
                const float p = W * (mounted >= 0 ? mgun::kAimSpread : wstate.spread) / 90.f;  // v1.1.0 [Bin] 0x102fa5c0 at a mounted gun 3.5
                int gap = static_cast<int>(p * 0.4f);
                if (gap < 2) gap = 2;
                float len = p * 2.f * 0.1f;
                const float unit = static_cast<float>(kScreenW / 128);
                if (len < unit) len = unit;
                int ilen = static_cast<int>(len);
                if (ilen < 2 * gap) ilen = 2 * gap;
                const float frac = static_cast<float>(ilen) / W;
                ilen = static_cast<int>(W * (frac > 0.0125f ? 0.0125f : frac) + 0.5f);
                const int t = 2, cx = kScreenW / 2, cy = kScreenH / 2, ht = t / 2;
                const uint32_t c = 0x8AB6DCFFu;
                render::hud_rect(static_cast<float>(cx - gap - ilen), static_cast<float>(cy - ht), static_cast<float>(ilen), t, c);
                render::hud_rect(static_cast<float>(cx + gap), static_cast<float>(cy - ht), static_cast<float>(ilen), t, c);
                render::hud_rect(static_cast<float>(cx - ht), static_cast<float>(cy - gap - ilen), t, static_cast<float>(ilen), c);
                render::hud_rect(static_cast<float>(cx - ht), static_cast<float>(cy + gap), t, static_cast<float>(ilen), c);
            }
            // v0.50: the Smokers' tongues: [Ours] a line, where the game's own effect is missing (an
            // older conversion).
            if (!fx_ok || fx.view().find("smoker_tongue") < 0) {
                demo::InfectedCrowd::Tongue tg[4];
                const int nt = chars.tongues(tg, 4);
                for (int k = 0; k < nt; ++k) {
                    const float *ta = tg[k].from, *tb = tg[k].to;
                    const rmath::Vec4 a4 = rmath::transform(vp, rmath::v3(ta[0], ta[1], ta[2]));
                    const rmath::Vec4 b4 = rmath::transform(vp, rmath::v3(tb[0], tb[1], tb[2]));
                    if (a4.w <= 1.f || b4.w <= 1.f) continue;
                    const float ax = (a4.x / a4.w * 0.5f + 0.5f) * kScreenW, ay = (0.5f - a4.y / a4.w * 0.5f) * kScreenH;
                    const float bx = (b4.x / b4.w * 0.5f + 0.5f) * kScreenW, by = (0.5f - b4.y / b4.w * 0.5f) * kScreenH;
                    float wdt = 600.f / (0.5f * (a4.w + b4.w));
                    wdt = wdt < 1.5f ? 1.5f : wdt > 8.f ? 8.f : wdt;
                    render::hud_line(ax, ay, bx, by, wdt, 0x7A2E34FFu);
                }
            }
            // v0.50: covered in a Boomer's bile: [Ours] the view tinted green, fading out, where the
            // game's own effect is missing (an older conversion).
            if (chars.bile_left(-1) > 0 && !(bile_system && post.ready())) {
                float k = chars.bile_left(-1) / 5.f;
                if (k > 1.f) k = 1.f;
                render::hud_rect(0, 0, static_cast<float>(kScreenW), static_cast<float>(kScreenH), 0x50701000u | static_cast<uint32_t>(150.f * k));
            }
            // v0.50: the teammates' names over their heads while in sight, and the notices.
            for (int b = 0; b < bots.count(); ++b) {
                const player::Player& bp = bots.body(b);
                if (bp.life == player::Life::Dead || b == bots.unseen) continue;
                const float head[3] = {bp.mv.pos[0], bp.mv.pos[1], bp.mv.pos[2] + player::eye_height(bp) + 14.f};  // [Obs] just over the head
                const float eye_n[3] = {cam.pos.x, cam.pos.y, cam.pos.z}, zero_n[3] = {0, 0, 0};
                coll::Trace tn;
                collision.trace(eye_n, head, zero_n, zero_n, vmapfmt::MASK_SOLID, &tn);
                if (tn.fraction < 0.99f) continue;  // behind a wall
                game_feed.draw_name(vp, head, demo::survivor_shown_name(bots.name(b)), kScreenW, kScreenH);
            }
            game_feed.draw(kScreenW, kScreenH);
            rounds.frame(dt);
            if (rounds.take_records_changed()) {
                const std::string t = rounds.records().write();
                plat::write_file_later(kRecords, t);
            }
            if (s_net.client() && s_round_heard && !s_round_told) {  // our best time counts for the team's goals
                s_round_told = true;
                net::RoundAskMsg am;
                am.best = rounds.own_best();
                am.team = 2;
                s_net.round_ask(am);
            }
            rounds.draw(kScreenW, kScreenH);  // v1.1.0 the modes' clocks and boards (before: Survival's clock alone)
            float healed_frac = 0;
            const int healer = bots_ok ? bots.healing_player(&healed_frac) : -1;
            float lifted_frac = 0;
            const int lifter = bots_ok && pl.life == player::Life::Incapacitated ? bots.reviving_player(&lifted_frac) : -1;  // v0.65.0
            // v0.51.6 [Data] the carried prop's use bar: "#L4D_progress_using_gas_can" ("POURING
            // FUEL") or "#L4D_progress_using_cola_bottles", over gas_can_use_duration (2 s).
            if (pressing >= 0) {  // v0.66.0 [Bin] client.dll 0x10295580: the button's own words
                std::string title, line;
                ents.button_texts(pressing, &title, &line);
                game_feed.draw_progress(title.c_str(), line.empty() ? nullptr : line.c_str(), nullptr, pressing_frac, kScreenW, kScreenH);
            } else if (item_target >= 0 && inv.current().kind && inv.current().kind->slot == items::kCarried)
                game_feed.draw_progress(inv.current().kind->cls == "weapon_cola_bottles" ? "#L4D_progress_using_cola_bottles_alt1" : "#L4D_progress_using_gas_can",
                                        nullptr, nullptr, item_hold / 2.f, kScreenW, kScreenH);
            else if (heal_who == -1)
                game_feed.draw_progress("#L4D_progress_heal", nullptr, nullptr, item_hold / 5.f, kScreenW, kScreenH);
            else if (healer >= 0)
                game_feed.draw_progress("#L4D_progress_being_healed", "#L4D_progress_healing_player", demo::survivor_shown_name(bots.name(healer)),
                                        healed_frac, kScreenW, kScreenH);
            else if (heal_who >= 0)
                game_feed.draw_progress("#L4D_progress_heal_friend", "#L4D_progress_healing_target", demo::survivor_shown_name(bots.name(heal_who)),
                                        item_hold / 5.f, kScreenW, kScreenH);
            else if (s_reviving && s_reviving_who >= 0 && s_reviving_who < bots.count())  // v0.65.0 [Bin] client.dll 0x10295580
                game_feed.draw_progress(bots.body(s_reviving_who).hang.on ? "#L4D_progress_helping_friend_up" : "#L4D_progress_reviving_friend", nullptr, nullptr,
                                        revive_hold / revive_takes, kScreenW, kScreenH);
            else if (lifter >= 0)
                game_feed.draw_progress(pl.hang.on ? "#L4D_progress_being_helped_up" : "#L4D_progress_being_revived", "#L4D_progress_reviving_player",
                                        demo::survivor_shown_name(bots.name(lifter)), lifted_frac, kScreenW, kScreenH);
            if (score_open) {  // v1.1.0 (app/score_table.h)
                demo::ScoreTable::Page g;
                const char* const gm = game_mode.c_str();
                const bool table = mode_table.size() > 0;
                const bool versus = table && mode_table.is_versus(gm), survival = table && mode_table.is_survival(gm), scavenge = table && mode_table.is_scavenge(gm);
                const char* const as = versus ? "#L4D_Versus" : survival ? "#L4D_Survival" : scavenge ? "#L4D_Scavenge"
                                       : pl.difficulty == tune::Difficulty::Easy   ? "#L4D_DifficultyEasy"
                                       : pl.difficulty == tune::Difficulty::Normal ? "#L4D_DifficultyNormal"
                                       : pl.difficulty == tune::Difficulty::Hard   ? "#L4D_DifficultyHard" : "#L4D_DifficultyImpossible";
                for (const menu::Campaign& c : ui.campaigns)
                    for (size_t k = 0; k < c.chapters.size(); ++k)
                        if (c.chapters[k].map == map.name && g.images.empty()) {
                            for (const menu::Chapter& ch : c.chapters) g.images.push_back(ch.image);
                            g.current = static_cast<int>(k);
                            g.title = ui_strings.get(c.title.c_str());
                            if (!versus && !survival && !scavenge) g.chapter = ui_strings.get(c.chapters[k].name.c_str());
                        }
                g.title += ", " + game_feed.text_for(as) + (mode_rules.realism ? " " + game_feed.text_for("#L4D_Realism") : std::string());
                g.survival = survival;
                for (int k = 0; k < 3; ++k) g.medal[k] = survival::kMedalTimes[2 - k];
                const net::BoardMsg& told = s_score.told();
                const int mine = s_net.client() ? s_mp.slot_of(s_net_character) : 0;
                const char* const* const all = survivor_set == 1 ? kWhoL4D1 : kWhoL4D2;
                auto add = [&](const player::Player& p, const char* who, const items::Inventory& has, bool me) {
                    demo::ScoreTable::Survivor o;
                    o.p = &p;
                    o.who = who;
                    o.me = me;
                    int slot = me ? mine : -1;
                    for (int c = 0; s_net.active() && !me && c < 4; ++c)
                        if (!strcmp(all[c], who)) slot = s_mp.slot_of(c);
                    if (slot >= 0 && rounds.infected(slot)) slot = -1;  // a bot stands in for them in this half
                    o.name = me ? round_name(mine)[0] ? round_name(mine) : own_name().c_str() : demo::survivor_shown_name(who);
                    if (slot >= 0 && slot < net::kMaxPlayers) o.ping = told.who[slot].ping, o.best = rounds.told().best[slot];
                    if (const items::Kind* t = has.slot(items::kThrowable).kind) o.throwable = t->cls == "weapon_pipe_bomb" ? "icon_equip_pipebomb_small" : "icon_equip_molotov_small";
                    if (const items::Kind* t = has.slot(items::kKit).kind) o.kit = t->cls == "weapon_first_aid_kit" ? "icon_equip_medkit_small" : "icon_equip_ammopack_small";
                    if (const items::Kind* t = has.slot(items::kPills).kind) o.pills = t->cls == "weapon_adrenaline" ? "icon_equip_adrenaline_small" : "icon_equip_pills_small";
                    g.survivors.push_back(o);
                };
                if (!pl_absent) add(pl, survivor_name.c_str(), inv, true);
                for (int b = 0; b < bots.count() && g.survivors.size() < 4; ++b) add(bots.body(b), bots.name(b), bots.inventory(b), false);
                g.infected = rounds.on() && rounds.halves();
                for (int k = 0; g.infected && k < net::kMaxPlayers; ++k) {
                    const char* const n = k == mine ? own_name().c_str() : round_name(k);
                    if (!n[0] || !rounds.infected(k)) continue;
                    demo::ScoreTable::Infected o;
                    o.name = n, o.score = told.who[k].score, o.ping = told.who[k].ping, o.me = k == mine;
                    g.pz.push_back(o);
                }
                s_score.draw(g, &rounds, kScreenH);
            }
            render::hud_end();
        }
        // v0.60.0 the chapter's end: the frozen frame blurring in under the stats panel, then
        // the next map (app/end_screens.h).
        if (!transition_map.empty() && map.ok) {
            // v0.62.8 a joined player: the host's last word on the numbers comes within 2 s.
            if (s_net.client() && transition_t < 2.5f && transition_t + real_dt >= 2.5f && transition_map[0] != '*')
                transition_view = build_transition_view(transition_map);
            transition_t += real_dt;
            const float f = fminf(1.f, transition_t / kTransitionBlurTime);
            render::hud_begin(kScreenW, kScreenH);
            freeze.draw(powf(f, kTransitionBlurPow), kScreenW, kScreenH);
            transition_view.time = static_cast<double>(plat::now_us() - transition_us) / 1e6;
            ends::draw_transition(end_art, transition_view, kScreenW, kScreenH);
            render::hud_end();
        }
        // v0.60.0 the finale's stats crawl, then the main menu.
        if (crawl.active() && map.ok) {
            if (!crawl.update(real_dt, crawl_skip)) {
                LOGI("stats crawl: over%s; back to the main menu", crawl_skip ? " (skipped)" : "");
                game_music.credits();  // [Bin] the client says "outtro_stats_done" (0x102c1d21), the server ends the music (0x1025ed60)
                leave_map();
                ui.open(menu::Screen::Main);
                if (s_net.active()) {  // v0.62.0 the campaign is over: so is the game together
                    s_net.end();
                    s_mp.leave(static_cast<double>(plat::now_us()) / 1e6);
                    ents.set_follower(false);
                    ents.set_record(false);
                    chars.set_puppet(false);
                    pickups.set_follower(false);
                    pickups.set_record(false);
                }
            } else {
                render::hud_begin(kScreenW, kScreenH);
                // [Bin] one player: "Return to Lobby" (the 360's text; more players vote to skip).
                static const std::string skip_text = game_feed.text_for("#L4D360UI_ReturnToLobby");
                // v0.62.0 [Data] more players: "Vote to Skip" (#L4D_vote_skip_outtro, the 360's).
                static const std::string vote_text = game_feed.text_for("#L4D_vote_skip_outtro");
                crawl.draw(end_art, kScreenW, kScreenH, s_net.active() ? vote_text : skip_text);
                render::hud_end();
            }
        }
        // The pause menu over the frozen game.
        if (ui.active()) menu::draw(ui, ui_strings, ui_art, kScreenW, kScreenH, true);
        else if (invite_note) menu::draw_note((ui.invite.from + " invites you to a game. START to answer").c_str(), ui_art, kScreenW, kScreenH);
        overlay_ms = (plat::now_us() - to) / 1000.f;
        cpu_ms = (plat::now_us() - t) / 1000.f;  // CPU time to build/submit the frame
        laps.lap("hud");
        laps.format(laps_text, sizeof laps_text);
        lap_window.add(laps);  // v0.54
        last_gpu_ms = -1;
        if (gpu_sample) {
            // vitaGL hands the scene to the GPU here; its end is when the GPU is done.
            const uint64_t tg = plat::now_us();
            glFinish();
            const float g = (plat::now_us() - tg) / 1000.f;
            last_gpu_ms = g;
            if (gb_cfg >= 0) {
                glDisable(GL_SCISSOR_TEST);
                world.tweaks().skip = 0;
                if (gb.add(g)) {
                    gb.report(cam.pos.x, cam.pos.y, cam.pos.z, cam.yaw_deg, cam.pitch_deg, ds.triangles, chars.stats().posed, cs.triangles);
                }
            } else if (!pcap_frame && !pcap.active()) {
                gpu_sum += g;
                if (g > gpu_max) gpu_max = g;
                ++gpu_n;
            }
        }

        circ_use.sample();  // v0.54: the circular pool's use by this frame
#ifdef L4D2VITA_GUARD
        if (map.ok) render::guard::check(bench_shot ? "at the picture" : "after the frame");
#endif
        if (bench_shot) take_shot();  // v0.65.0 the benchmark's picture of this view
        {   // v0.66.4 the HUD is no part of what the exposure goes by
            uint64_t over[render::meter::kCoverH];
            render::hud_take_cover(over);
            render::meter::covered(over);
        }
        if (vsync && ui.lock30()) {  // v0.67.0 an even 30: no frame sooner than two of the screen's after the one before
            static int last = 0;
            while (static_cast<unsigned>(sceDisplayGetVcount() - last) < 2u) sceDisplayWaitVblankStart();
            last = sceDisplayGetVcount();
        }
        vglSwapBuffers(plat::text_input_active() ? GL_TRUE : GL_FALSE);  // v1.0.6 a friend's name is typed in a game too
        cam = still_cam;  // v0.66.0 the shake is for drawing only
        ++frames;
    }

    if (s_mp.active()) s_mp.leave(static_cast<double>(plat::now_us()) / 1e6);  // v0.67.0 the others are told
    if (ents.stats().entities) ents.log_ignored();
    LOGI("shutting down");
    water.unload();
    world.unload();
    textures.unload();
    map.file.release();
    plat::log_shutdown();
    // Exit through the kernel: returning from main crashed Vita3K v0.2.1 (see KNOWN_ISSUES).
    plat::files_written();
    sceKernelExitProcess(0);
    return 0;
}
