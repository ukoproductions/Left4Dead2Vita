// L4D2 Vita environment viewer: textured world, displacements, collision and walking (task 10).
//
// Loads converted maps from ux0:data/l4d2vita/maps/*.vmap (validated with the shared reader),
// uploads them to static GPU buffers, loads their .vtex textures (DXT blocks straight to the
// GPU) and draws them with chunk frustum culling.
//
// Controls:
// Milestone 9: walking with collision (default) or free flight.
//   Left stick      walk / move          Right stick     look
//   CROSS           jump (walk mode)     TRIANGLE        walk <-> fly
//   R / L           up / down (fly)      SQUARE (hold)   3x speed (fly)
// Task 18 (walk mode): R fire, L shove, SQUARE reload (the pistol and the survivor's arms).
//   SELECT + L      player clips on/off (off by default: they block areas whose props we do not draw)
//   CIRCLE          use (walk mode, task 24: buttons, doors); respawn when dead or flying
//   SELECT + CIRCLE respawn at the map's spawn point (restarts the map's scripts)
//   D-pad L/R       previous / next map  D-pad UP        vsync on/off
//   D-pad DOWN      shading mode (textured / material / normals / chunks)
//   SELECT + DOWN   PVS culling on / off (task 16b-2)
//   START (tap)     texture filtering    SELECT (tap)    full / compact overlay
//   START + SELECT  exit
// Task 14c (walk mode): SELECT + SQUARE spawns 4 infected ahead, SELECT + CROSS removes them all.
// Task 14d: SELECT + R measures where the GPU time goes (about 2 s of flicker; see gpu_breakdown).
// The CPU/bus/GPU clocks are read (not set): the user raises them with their own tool, and the
// log and overlay show the speeds in use.
#include <deque>
#include <functional>
#include <psp2/ctrl.h>
#include <psp2/power.h>
#include <psp2/io/dirent.h>
#include <psp2/kernel/processmgr.h>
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
#include "boss_music.h"
#include "infected_crowd.h"
#include "laser_sight.h"
#include "../game/mounted_gun.h"
#include "prop_anims.h"
#include "pickups.h"
#include "survivor_bots.h"
#include "../game/items.h"
#include "../game/screen_fade.h"
#include "../game/vscript.h"
#include "../game/inferno.h"
#include "viewmodel.h"
#include "health_panel.h"
#include "game_feed.h"
#include "menu.h"
#include "menu_draw.h"
#include "multiplayer.h"
#include "net_game.h"
#include "../net/socket_vita.h"
#include "../platform/menu_video.h"  // v0.59.0
#include "../game/weapon.h"
#include "../game/particles.h"
#include "../game/sound.h"
#include "../game/soundscape.h"
#include "../platform/audio.h"
#include "../render/particle_renderer.h"
#include "../render/draw_test.h"
#include "../render/pixel_vis.h"
#include "../render/fill_test.h"
#include "../render/decals.h"
#include "../render/fog_math.h"
#include "../platform/file.h"
#include "../platform/input.h"
#include "../platform/log.h"
#include "../platform/timer.h"
#include "../platform/user.h"
#include "../platform/text_input.h"  // v0.59.0
#include "../game/collision.h"
#include "../game/campaign_stats.h"  // v0.60.0
#include "../game/time_scale.h"      // v0.60.0
#include "end_screens.h"                // v0.60.0
#include "../game/director.h"
#include "../game/talker.h"
#include "../game/entities.h"
#include "../game/convars.h"
#include "../game/game_modes.h"
#include "../game/instructor.h"
#include "../game/movement.h"
#include "../game/player.h"
#include "../render/camera.h"
#include "../render/debug_draw.h"
#include "../render/hud_draw.h"
#include "../render/mat4.h"
#include "../render/sky_renderer.h"
#include "../render/texture_cache.h"
#include "../render/world_renderer.h"
#include "vmap_reader.h"
#include "vnav_reader.h"
#include "vmap_compact.h"
#include "../render/model_light.h"
#include "../platform/heap_trace.h"
#include "../render/flashlight.h"
#include "../game/flashlight_aim.h"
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
    static constexpr int kMax = 32;
    const char* name[kMax] = {};
    float ms[kMax] = {};
    int n = 0;
    uint64_t last = 0;
    void start() {
        n = 0;
        last = plat::now_us();
    }
    void lap(const char* what) {
        const uint64_t now = plat::now_us();
        if (n < kMax) {
            name[n] = what;
            ms[n] = (now - last) / 1000.f;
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

// v0.54: each section's CPU time over a report window, from every frame (the hitch line only
// covers frames over 100 ms): the average and the worst frame, in frame order.
struct LapWindow {
    static constexpr int kMax = 32;
    const char* name[kMax] = {};
    double sum[kMax] = {};
    float max[kMax] = {};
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
                ++n;
            }
            sum[k] += f.ms[i];
            if (f.ms[i] > max[k]) max[k] = f.ms[i];
        }
        ++frames;
    }
    void format(char* out, size_t cap) const {
        size_t at = 0;
        out[0] = 0;
        for (int i = 0; i < n && frames && at + 40 < cap; ++i)
            at += static_cast<size_t>(snprintf(out + at, cap - at, " %s %.2f/%.1f", name[i], sum[i] / frames, max[i]));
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
constexpr const char* kDataDir = "ux0:data/l4d2vita";
// v0.56.0: what the game mode's convars change in the engine, read from the convar store (the
// mode's "convar" block, and scripts' Convars.SetValue) each frame.
struct ModeRules {
    bool next_difficulty_damage = false;   // [Bin] z_use_next_difficulty_damage_factor 0
    float non_head_multiplier = 1.f;       // [Bin] z_non_head_damage_factor_multiplier 1
    bool head_wounds = false;              // [Bin] z_head_damage_causes_wounds 0
    bool witch_always_kills = false;       // [Bin] z_witch_always_kills 0
    bool far_glows_disabled = false;       // [Bin] sv_disable_glow_faritems 0
    bool survivor_glows_disabled = false;  // [Bin] sv_disable_glow_survivors 0
    bool witch_shotgun_bonus = true;       // v0.56.1 [Bin] off in realism, mutation8, mutation12 (set_mode)
    void read() {
        next_difficulty_damage = cvar::get_bool("z_use_next_difficulty_damage_factor", false);
        non_head_multiplier = cvar::get_float("z_non_head_damage_factor_multiplier", 1.f);
        head_wounds = cvar::get_bool("z_head_damage_causes_wounds", false);
        witch_always_kills = cvar::get_bool("z_witch_always_kills", false);
        far_glows_disabled = cvar::get_bool("sv_disable_glow_faritems", false);
        survivor_glows_disabled = cvar::get_bool("sv_disable_glow_survivors", false);
    }
};

constexpr const char* kVersion = "0.62.8 (mounted guns, car alarms, doors that splinter, pickups and ladders like the game)";
constexpr int kMaxMaps = 128;  // all 62 shipped maps fit
constexpr int kMaxBotsForMobs = 8;  // v0.59.1: survivor bots whose eyes a mob keeps out of
static_assert(static_cast<int>(director::MobAreas::Any) == static_cast<int>(mobarea::Rule::Any), "the same order");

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
};

// v0.49: reads a .vmap without its GPU-only sections (vertices, indices, prop vertices, prop
// indices, prop colours: 29 of c1m2's 35 MB), which world.load() streams from the file
// straight into GPU buffers. Holding the whole file made the next chapter's map fail to fit
// in the heap (c1m2: OUT OF MEMORY). The kept sections move up to close the gaps; their
// header offsets are rewritten, the streamed ones get offset 0 and their file offsets go to
// gpu_off[]. Returns false with *code: an SCE error, -1 out of memory, -2 a short read.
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
    uint8_t* buf = static_cast<uint8_t*>(memalign(16, plan.size + 1));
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
        free(buf);
        *code = bad;
        return false;
    }
    buf[plan.size] = 0;
    memcpy(buf, &plan.header, sizeof plan.header);
    memcpy(gpu_off, plan.gpu_off, sizeof plan.gpu_off);
    out->data = buf;
    out->size = plan.size;
    return true;
}

bool load_map(LoadedMap& m, const char* name, render::WorldRenderer& wr, render::TextureCache& tc) {
    wr.unload();
    tc.unload();
    render::g_model_light = nullptr;
    m.light.unload();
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
    enum { kFull, kNoInfected, kNoProps, kNoAlphaTest, kNoTranslucent, kNoWorld, kNothing, kScissor, kConfigs };
    static constexpr int kRounds = 12;
    static constexpr const char* kName[kConfigs] = {"full", "no infected", "no props", "no alpha-tested", "no translucent",
                                                    "no world", "nothing (clear + overlay)", "full, 8x8 pixels shaded"};
    static constexpr uint32_t kWorldSkip[kConfigs] = {0, 0, render::SKIP_PROPS, render::SKIP_ALPHATEST, render::SKIP_TRANSLUCENT,
                                                      render::SKIP_WORLD, render::SKIP_WORLD, 0};
    static constexpr bool kDrawInfected[kConfigs] = {true, false, true, true, true, true, false, true};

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
    }
};

// 0.55.6: the before/after capture the visual rules ask for, for the half-precision particle
// inputs (kept in 0.55.7; the capture still compares them with the float programs).
// SELECT+TRIANGLE in a map freezes the game for four frames, as the pause menu does (dt 0): one
// to settle, then the same frame three times, read back after the 3D scene (before the screen
// fade, HUD and overlay): float inputs, half inputs, float again. The two float frames must match
// exactly, or the frame isn't repeatable and the comparison means nothing. Each is written as a
// PPM to ux0:data/l4d2vita/captures/, and the differences are logged. [Ours] diagnostic.
struct ParticleCapture {
    int step = -1;          // -1 idle; 0 settle; 1 float; 2 half; 3 float again
    unsigned id = 0;        // capture number, for the file names
    bool prev_half = true;  // the setting to restore
    uint8_t* first = nullptr;  // the first float frame, RGBA rows bottom-up, as read
    uint8_t* cur = nullptr;    // the frame just read

    bool active() const { return step >= 0; }
    // The precision this frame draws particles with (while capturing).
    bool half_this_frame() const { return step == 2; }

    void start(bool half_now) {
        prev_half = half_now;
        step = 0;
        ++id;
        sceIoMkdir("ux0:data/l4d2vita/captures", 0777);
        LOGI("particle capture %u: started (float, half, float again; don't touch the controls)", id);
    }

    // Writes rows top-down as an RGB PPM, 64 rows a write (0.55.6 wrote a row a time: 3.2-4.5 s a
    // frame).
    static bool write_ppm(const char* path, const uint8_t* rgba, int w, int h) {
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
    static void log_diff(unsigned id, const char* what, const uint8_t* a, const uint8_t* b, int w, int h) {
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
        LOGI("particle capture %u: %s: %u of %u pixels differ (%.3f%%), largest step %d of 255; channel values off by 1: %u, 2: %u, 3: %u, "
             "4+: %u",
             id, what, differ, static_cast<unsigned>(n), 100.0 * differ / n, maxd, hist[1], hist[2], hist[3], hist[4]);
    }

    // After the frame's 3D scene: reads it on capture frames and moves on. Returns the precision
    // to restore when the capture is over (else -1).
    int after_scene(int w, int h) {
        if (step == 0) {  // the settle frame
            step = 1;
            return -1;
        }
        const size_t bytes = static_cast<size_t>(w) * h * 4;
        uint8_t*& dst = step == 1 ? first : cur;
        if (!dst) dst = static_cast<uint8_t*>(malloc(bytes));
        if (!dst) {
            LOGI("particle capture %u: no memory for a %u KB frame; stopped", id, static_cast<unsigned>(bytes / 1024));
            return finish();
        }
        const uint64_t t0 = plat::now_us();
        glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, dst);
        static const char* kName[4] = {"", "float", "half", "float2"};
        char path[96];
        snprintf(path, sizeof path, "ux0:data/l4d2vita/captures/particles_%u_%s.ppm", id, kName[step]);
        const bool ok = write_ppm(path, dst, w, h);
        LOGI("particle capture %u: %s %s (%.0f ms)", id, path, ok ? "written" : "NOT written", (plat::now_us() - t0) / 1000.0);
        if (step == 2) log_diff(id, "half against float", first, cur, w, h);
        if (step == 3) log_diff(id, "float again against float (must be 0)", first, cur, w, h);
        if (++step > 3) return finish();
        return -1;
    }

    int finish() {
        free(first);
        free(cur);
        first = cur = nullptr;
        step = -1;
        LOGI("particle capture %u: done", id);
        return prev_half ? 1 : 0;
    }
};
}  // namespace

int main() {
    char log_path[128];
    snprintf(log_path, sizeof log_path, "%s/log.txt", kDataDir);
    plat::log_init(log_path);
    LOGI("Left 4 Dead 2 Vita %s starting", kVersion);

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
    if (vglInitExtended(0x800000, kScreenW, kScreenH, 0x1000000, SCE_GXM_MULTISAMPLE_NONE))
        LOGI("vitaGL: display resolution fell back below %dx%d", kScreenW, kScreenH);
    vglWaitVblankStart(GL_TRUE);
    plat::heap_trace_init();  // v0.54.5
    LOGI("vitaGL ready in %.0f ms: free VRAM %u KB, RAM %u KB", (plat::now_us() - t_init) / 1000.0,
         static_cast<unsigned>(vglMemFree(VGL_MEM_VRAM) / 1024), static_cast<unsigned>(vglMemFree(VGL_MEM_RAM) / 1024));
    // Pool total minus free here: vitaGL's display colour surfaces, depth/stencil and its own
    // buffers (framebuffer accounting, docs/AUDIT_vram.md).
    memory_report("after vitaGL init");
    vitagl_layout_report();  // v0.54
    plat::input_init();
    // The loading screen while the game loads and between maps: app0:loading.rgba (960x544
    // RGBA8888, the game's own start-up screen made by tools/make_boot_images_from_game.py) when
    // the VPK has it, else app0:loading.rgb565 (960x544 RGB565, from the user's art). Its texture
    // is freed again after each load (VRAM is tight). It stays on screen until the menu's first
    // frame: nothing else is drawn before it (vitaGL is built without its splash screen).
    static GLuint loading_tex = 0;
    static fade::Fade screen_fade;  // v0.52: env_fade (game/screen_fade.h)
    auto show_loading = [&]() {
        if (!loading_tex) {
            const size_t px = static_cast<size_t>(kScreenW) * kScreenH;
            plat::FileData lf;
            const bool full = plat::read_file("app0:loading.rgba", &lf) && lf.size == px * 4;
            if (!full) {
                lf.release();
                if (!plat::read_file("app0:loading.rgb565", &lf) || lf.size != px * 2) lf.release();
            }
            if (lf.data) {
                glGenTextures(1, &loading_tex);
                glBindTexture(GL_TEXTURE_2D, loading_tex);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                if (full) glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, kScreenW, kScreenH, 0, GL_RGBA, GL_UNSIGNED_BYTE, lf.data);
                else glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, kScreenW, kScreenH, 0, GL_RGB, GL_UNSIGNED_SHORT_5_6_5, lf.data);
                glBindTexture(GL_TEXTURE_2D, 0);
            }
            lf.release();
        }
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
    const bool shaders_ok = world.init();
    render::SkyRenderer sky;
    if (!sky.init()) LOGI("sky renderer unavailable (clear colour only)");
    LOGI("world shader compile %s in %.0f ms", shaders_ok ? "OK" : "FAILED", (plat::now_us() - t_sh) / 1000.0);

    static demo::InfectedCrowd chars;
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
    const items::Kind* vm_kind = nullptr;  // the viewmodel loaded
    bool vm_dual = false;
    std::string vm_arms;
    // Task 25: particle effects (pcfconv's particles/effects.vpcf): the weapon's muzzle flash
    // and the infected's blood.
    static particles::System fx;
    static plat::FileData fx_file;
    static render::ParticleRenderer fx_renderer;
    static render::PixelVis pixel_vis;  // 0.55.11: the particle renderers' pixel input
    bool fx_ok = false;
    {
        char pp[160];
        snprintf(pp, sizeof pp, "%s/particles/effects.vpcf", kDataDir);
        const char* e = "no file (run pcfconv)";
        if (shaders_ok && plat::read_file(pp, &fx_file) && fx.load(fx_file.data, fx_file.size, &e)) {
            fx_ok = fx_renderer.init();
            e = fx_ok ? "" : "program failed";
            if (fx_ok) fx_renderer.load(kDataDir, fx.view());
            if (fx_ok) {
                if (pixel_vis.init()) fx_renderer.set_pixel_vis(&pixel_vis);
                else LOGI("particles: pixel visibility unavailable (glows count as fully visible)");
                if (!fx.view().has_visibility())
                    LOGI("particles: file version %u has no visibility inputs (reconvert the particles for them)", fx.view().header->version);
            }
        }
        LOGI("particles: %s %s%s (%u systems)", pp, fx_ok ? "ready" : "unavailable: ", fx_ok ? "" : e,
             fx_ok ? static_cast<unsigned>(fx.view().header->systems.count) : 0u);
    }
    // v0.50.1: decals (pcfconv's particles/decals.txt).
    static render::Decals decals;
    const bool decals_ok = shaders_ok && decals.init() && decals.load(kDataDir);
    uint32_t decal_rng = 0x1234567u;
    // Task 26: sound (sndconv's sound/sounds.vsnd), mixed on its own thread.
    static snd::Sounds sounds;
    static plat::Audio audio;
    bool snd_ok = false;
    {
        char sp[160];
        snprintf(sp, sizeof sp, "%s/sound/sounds.vsnd", kDataDir);
        const char* e = "";
        const uint64_t ts = plat::now_us();
        if (sounds.open(sp, &e)) {
            snd_ok = audio.init(&sounds);
            if (!snd_ok) e = "no audio port";
            // v0.62.8 the second bank: the Special Infected, the Witch, the Tank and the music.
            char s2[160];
            snprintf(s2, sizeof s2, "%s/sound/sounds2.vsnd", kDataDir);
            const char* e2 = "";
            if (sounds.add(s2, &e2)) LOGI("sound: %s added (%u scripts in all)", s2, static_cast<unsigned>(sounds.view().header->scripts.count));
            else LOGI("sound: %s: %s; no Special Infected, Witch or boss music", s2, e2);
        }
        const snd::Stats ss = sounds.stats();
        LOGI("sound: %s %s%s in %.0f ms (%u scripts, %u KB preloaded)", sp, snd_ok ? "ready" : "unavailable: ", snd_ok ? "" : e,
             (plat::now_us() - ts) / 1000.0, sounds.ready() ? static_cast<unsigned>(sounds.view().header->scripts.count) : 0u,
             static_cast<unsigned>(ss.resident_bytes / 1024));
    }
    static demo::BossMusic boss_music;  // v0.62.8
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
    struct TalkJob {
        int ent = ent::kPlayerEntity;  // the speaker
        std::string who, from;
        talker::Line line;
        float wait = 0;     // to the start (predelay), then to the follow-up
        bool started = false;
    };
    static std::vector<TalkJob> talk_jobs;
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
        snprintf(sp, sizeof sp, "%s/scenes/scenes.txt", kDataDir);
        plat::FileData sf;
        if (plat::read_file(sp, &sf)) scenes.load(reinterpret_cast<const char*>(sf.data), sf.size);
        sf.release();
        LOGI("talker: %u rules, %u responses, %u scenes in %.0f ms%s", static_cast<unsigned>(talk.rules()),
             static_cast<unsigned>(talk.responses()), static_cast<unsigned>(scenes.count()),
             (plat::now_us() - t0) / 1000.0, tl ? "" : " (none: run sndconv)");
    }
    // Sound owners ([SDK] a sound replaces the one on its owner's channel): map entities by
    // index, then the player, then the infected by slot. [Ours]
    constexpr int kSndPlayer = 1 << 20, kSndInfected = kSndPlayer + 1;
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
    // v0.44: the item in hand's viewmodel ([Data] its script's viewmodel with the survivor's
    // CharacterViewmodelAddon arms), loaded on a switch in place of the last one.
    float melee_last = -10;      // v0.47: the last swing (the combo resets after 1.2 s)
    float melee_hit_at = -1;     // v0.47: when the swing's hit lands
    int melee_combo = 0;         // v0.47: the next of the script's swings
    auto stash = [&]() {
        if (inv.current().kind) inv.current().state = wstate;
    };
    auto equip = [&]() {
        items::Held& h = inv.current();
        const items::Kind* k = h.kind;
        if (!k) return;
        melee_hit_at = -1;
        melee_combo = 0;
        wscript = k->gun;
        const weapon::State keep = h.state;
        wstate = weapon::State();
        wstate.clip = keep.clip;
        wstate.reserve = keep.reserve;
        wstate.dual = keep.dual;
        wstate.upgrade = keep.upgrade;
        wstate.upgrade_left = keep.upgrade_left;
        wstate.laser = keep.laser;
        std::string arms = "v_arms_gambler_new";
        for (const auto& a : k->arms)
            if (strcasecmp(a.first.c_str(), survivor_name.c_str()) == 0) arms = a.second;
        const std::string& view = keep.dual && !k->view_dual.empty() ? k->view_dual : k->view;
        if (shaders_ok && (k != vm_kind || keep.dual != vm_dual || arms != vm_arms)) {
            const uint64_t t0 = plat::now_us();
            if (!vm.init(kDataDir, view.c_str(), arms.c_str(), render::TexFilter::Bilinear) && keep.dual)
                vm.init(kDataDir, k->view.c_str(), arms.c_str(), render::TexFilter::Bilinear);
            vm_kind = k;
            vm_dual = keep.dual;
            vm_arms = arms;
            LOGI("weapon: %s%s in hand (%s, %s), loaded in %.0f ms", k->melee.empty() ? k->cls.c_str() : k->melee.c_str(),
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
    std::vector<int> use_targets;  // the map's point_prop_use_target entities
    std::vector<int> use_targets_director;  // v0.51.5: its info_director entities (OnTeamScored)
    float throw_left = -1;       // a throwable leaving the hand: the throw sequence still playing
    bool pin_pulled = false;     // a throwable held ready (fire held)
    float chainsaw_fuel_t = 0;   // seconds of running since the last unit of fuel
    int chainsaw_voice = 0;
    // v0.44: fires, blasts and the effects that follow thrown things.
    static fire::Inferno infernos[4];
    static int flame_fx[4][fire::kMaxFlames];
    uint32_t fire_seed = 0x1234567u;
    struct FollowFx {
        int item, fx;
    };
    std::vector<FollowFx> follow_fx;  // a molotov's wick, a pipe bomb's fuse, on the flying item
    struct Whine {
        int item;     // the pickup
        float left;   // seconds to the blast
    };
    std::vector<Whine> whines;        // shot oxygen tanks, hissing before they go off
    bool body_fx_reset = false;       // v0.45: drop the effects on bodies (a new round)
    std::vector<Pickups::Event> pk_events;
    unsigned broken_extra = 0;  // broken by blasts (added to the shooting stats' count)
    // v0.62.8 the map's mounted guns, and the one you hold (-1 none).
    static constexpr int kMaxGuns = 8;
    static mgun::Gun mguns[kMaxGuns];
    static int gun_count = 0, mounted = -1, mount_shots = 0;
    static float mounted_for = 0;
    auto fx_at = [&](const char* name, const float pos[3]) {
        if (!fx_ok) return 0;
        particles::ControlPoint cp;
        memcpy(cp.pos, pos, sizeof cp.pos);
        return fx.start(name, cp);
    };
    weapon::Events wev;
    float shot_pitch = 0, shot_yaw = 0;  // the aim the shots leave along (before their own kick)
    uint32_t shot_rng = 0x9e3779b9u;
    unsigned shots_fired = 0, shots_hit = 0, headshots = 0, shoved = 0, broken = 0;
    float rag_ms_max = 0;  // task 19b: slowest frame of ragdoll stepping since the last perf line
    int rag_awake_max = 0;

    MapList maps;
    std::vector<move::Ladder> ladders;  // this map's func_simpleladder volumes
    // The AI Director paces the common infected (game/director.h). The basic spawner (task
    // 0.35.0: keep about 20 nearby) stays as the fallback: SELECT+LEFT switches, and the game
    // falls back by itself if the frame rate stays under 25 fps for 10 s while directing.
    director::Director dir;
    bool use_director = true;
    float slow_for_s = 0;
    bool map_progress_reset = true;  // a new map: the survivor's progress starts again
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
    // 0.55.11: pixel visibility's answer for a point without a hardware query ([SDK]
    // GlowSightDistance's trace: MASK_OPAQUE and debris; only the world and physics objects
    // block it, not characters).
    pixel_vis.set_sight(
        [](const float a[3], const float b[3], void* u) {
            const float zero[3] = {0, 0, 0};
            coll::Trace t;
            static_cast<const coll::World*>(u)->trace(a, b, zero, zero,
                                                      vmapfmt::CONTENTS_SOLID | vmapfmt::CONTENTS_MOVEABLE | 0x80u /* OPAQUE */ | 0x4000000u /* DEBRIS */, &t);
            return t.fraction >= 1.f;
        },
        &collision);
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
    // Task 24: the map's entities (scripting: buttons, doors, the elevator, triggers).
    static ent::System ents;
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
    // v0.53.6 breakable doors: [Bin] z_door_pound_damage 60 a blow from a common; [Obs] a
    // Tank's blow breaks a door at once (taken as more than its health).
    static ent::System* s_ents = &ents;
    chars.is_door = [](int m) { return s_ents->breakable_door(m); };
    chars.door_hit = [](int m, int blows, bool tank) {
        constexpr float kDoorPoundDamage = 60.f;
        if (s_ents->damage_door(m, tank ? 1e6f : kDoorPoundDamage * static_cast<float>(blows)))
            LOGI("door: broken by the %s", tank ? "Tank" : "infected");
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
    static auto script_event = [](const char* name, const char* k1 = nullptr, int v1 = 0, const char* k2 = nullptr, int v2 = 0) {
        // v0.60.0 the events the stats count ([Data] the highlights' descriptions: "Revived the
        // most teammates", "Healed the most teammates", "First aid kits used", ...).
        if (k1 && !strcmp(k1, "userid")) {
            const char* who = uid_character(v1);
            const bool other = k2 && !strcmp(k2, "subject") && v2 != v1;
            if (!strcmp(name, "revive_success") && other) stat_add(who, cstats::Saves);
            else if (!strcmp(name, "heal_success")) {
                stat_add(who, cstats::MedkitsUsed);
                if (other) stat_add(who, cstats::HealOther);
            } else if (!strcmp(name, "defibrillator_used")) stat_add(who, cstats::DefibsUsed);
            else if (!strcmp(name, "player_incapacitated")) stat_add(who, cstats::Incaps);
            else if (!strcmp(name, "player_death")) stat_add(who, cstats::Deaths);
        }
        if (!kUseGameScripts || !scripts.ready()) return;
        char b[160] = "{}";
        if (k1 && k2) snprintf(b, sizeof b, "{ %s = %d, %s = %d }", k1, v1, k2, v2);
        else if (k1) snprintf(b, sizeof b, "{ %s = %d }", k1, v1);
        scripts.fire_event(name, b);
    };
    // v0.53.6: the survivors as script players (userid 1 the player, 2.. the bots).
    static player::Player* s_pl = nullptr;
    static std::string* s_survivor_name = &survivor_name;
    scripts.player_query = [](int uid, const char* what, float out[3]) -> float {
        const player::Player* p = nullptr;
        if (uid == 1) p = s_pl;
        else if (uid >= 2 && uid - 2 < bots.count()) p = &bots.body(uid - 2);
        if (!p) return 0;
        if (!strcmp(what, "valid")) return 1;
        if (!strcmp(what, "health")) return p->life == player::Life::Incapacitated ? p->incap_health : p->health;
        if (!strcmp(what, "dead")) return p->life == player::Life::Dead ? 1.f : 0.f;
        if (!strcmp(what, "incap")) return p->life == player::Life::Incapacitated ? 1.f : 0.f;
        if (!strcmp(what, "bot")) return uid == 1 ? 0.f : 1.f;
        if (!strcmp(what, "origin")) memcpy(out, p->mv.pos, 12);
        return 0;
    };
    scripts.player_name = [](int uid) -> const char* {
        if (uid == 1) return s_survivor_name->c_str();
        return uid >= 2 && uid - 2 < bots.count() ? bots.name(uid - 2) : nullptr;
    };  // v0.53.4: the stage that just began, for its music
    // v0.53.4 [SDK] env_physics_blocker BlockType: 0 everyone, 1 survivors, 2 player infected,
    // 3 player and AI infected, 4 everyone and physics. [Ours] onto our masks: survivors are
    // blocked by player clip, the infected by monster clip; nobody here is a player infected.
    static coll::World* s_coll = &collision;
    static int s_blockers = 0;
    static bool s_connect_pending = false;
    scripts.spawn_blocker = [](const float o[3], const float mn[3], const float mx[3], const float ang[3], int type, bool on) {
        uint32_t contents = 0;
        switch (type) {
            case 0: contents = vmapfmt::CONTENTS_PLAYERCLIP | vmapfmt::CONTENTS_MONSTERCLIP; break;
            case 1: contents = vmapfmt::CONTENTS_PLAYERCLIP; break;
            case 3: contents = vmapfmt::CONTENTS_MONSTERCLIP; break;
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
        ++s_blockers;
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
    auto start_fire = [&](const float at[3]) {
        // A fire's slot: a free one, else the one with the fewest flames left ([Ours] 4 at once).
        int slot = 0;
        for (int i = 0; i < 4; ++i) {
            if (!infernos[i].active()) {
                slot = i;
                break;
            }
            if (infernos[i].live() < infernos[slot].live()) slot = i;
        }
        for (int f = 0; f < fire::kMaxFlames; ++f)
            if (infernos[slot].flame(f).alive && flame_fx[slot][f] && fx_ok) fx.stop(flame_fx[slot][f]);
        // The first flame on the floor under the burst ([Bin] inferno_surface_offset 20 up to look).
        float floor_at[3] = {at[0], at[1], at[2]};
        {
            const float zero[3] = {0, 0, 0};
            const float a[3] = {at[0], at[1], at[2] + 4.f}, b[3] = {at[0], at[1], at[2] - 256.f};
            coll::Trace t;
            collision.trace(a, b, zero, zero, vmapfmt::MASK_SOLID, &t);
            if (t.fraction < 1.f) memcpy(floor_at, t.end, sizeof floor_at);
        }
        fire_seed = fire_seed * 1664525u + 1013904223u;
        infernos[slot].start(floor_at, fire_seed);
        for (int f = 0; f < fire::kMaxFlames; ++f) flame_fx[slot][f] = 0;
        play_at("Inferno.Start", -1, floor_at);
        play_at("Inferno.Fire.Ignite", -1, floor_at);
    };
    // [Bin] grenadelauncher_radius_kill 180 and grenadelauncher_radius_stumble 250: the game's
    // "grenade" explosion. A pipe bomb uses it, and so do propane and oxygen tanks ([Data]
    // propdata.txt Metal.PropaneTank / Metal.OxygenTank "explosion_type" "grenade").
    auto blast = [&](const float at[3], const char* effect, const char* sound) {
        fx_at(effect, at);
        play_at(sound, -1, at);
        const int killed = chars.explode(at, 180.f, 250.f);
        if (ents.stats().entities && !s_net.client()) {  // v0.62.0 a client: the host's blast breaks them
            const float up[3] = {0, 0, 1};
            broken_extra += static_cast<unsigned>(ents.damage_breakables_near(at, up, 180.f, -1.f, 100.f, ent::System::kDmgBlast));
        }
        LOGI("blast: %d infected killed", killed);
    };
    // A carried or lying explosive prop going off: [Data] propdata.txt "explosion_type": the gas
    // can "molotov" (a fire), the fireworks crate "fireworks", propane and oxygen "grenade".
    auto prop_goes_off = [&](const items::Kind* k, const float at[3]) {
        if (!k) return;
        if (s_net.host()) s_net.go_off(k, at);  // v0.62.0 the players see it go off too
        if (k->cls == "weapon_gascan") {
            fx_at("gas_explosion_pump", at);
            start_fire(at);
        } else if (k->cls == "weapon_fireworkcrate") {
            play_at("FireworksCrate.Start", -1, at);
            start_fire(at);
        } else {
            blast(at, "explosion_huge", "PropaneTank.Burst");
        }
    };
    // Task 24b: the game instructor, from the game's own lessons and English captions.
    static instr::Instructor instructor;
    instructor.log = [](const char* line) { LOGI("%s", line); };
    {
        char lp[160], cp[160];
        snprintf(lp, sizeof lp, "%s/scripts/instructor_lessons.txt", kDataDir);
        snprintf(cp, sizeof cp, "%s/resource/left4dead2_english.txt", kDataDir);
        plat::FileData lf, cf;
        const uint64_t ti = plat::now_us();
        if (plat::read_file(lp, &lf)) {
            plat::read_file(cp, &cf);  // captions are optional (the tokens are shown without)
            instructor.load(reinterpret_cast<const char*>(lf.data), lf.size, cf.data, cf.size);
            LOGI("instructor loaded in %.0f ms", (plat::now_us() - ti) / 1000.0);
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
    // The front end (menu.h): the game's UI strings (the base file, then the update's), the
    // campaigns hudconv listed, which of their chapters are on the memory card, and its art.
    static menu::Menu ui;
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
    // Hints fading in and out, by lesson caption and target [Ours: the game fades over
    // locator_fade_time; its default is not in the binary's strings, 0.3 s here].
    struct ShownHint {
        instr::Hint h;
        float alpha = 0;
        bool live = false;
    };
    static std::vector<ShownHint> shown_hints;
    // Passes the entities' game events to the instructor and runs it for this tick.
    // Task 25: the map's info_particle_system effects, by entity.
    static std::vector<int> map_fx, map_fx_cluster;
    auto run_map_particles = [&]() {
        std::vector<ent::ParticleCommand>& cmds = ents.particle_commands();
        if (!fx_ok) {
            cmds.clear();
            return;
        }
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
                id = fx.start(c.effect.c_str(), cps, c.cp_count);
                map_fx_cluster[static_cast<size_t>(c.entity)] = map.ok ? vmapfmt::vis_cluster(map.view, c.cp[0]) : -1;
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
            if (ents.is_class(static_cast<int>(e), "ambient_generic")) continue;
            float p[3];
            ents.position(static_cast<int>(e), p);
            sounds.move(id, p);
        }
    };
    auto run_instructor = [&](float dt, const instr::View& iv) {
        run_map_particles();
        run_map_sounds();
        for (const ent::GameEvent& ev : ents.events()) instructor.event(ev, ents);
        ents.events().clear();
        instructor.update(dt, iv, ents);
    };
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
        if (!map.ok || !ents.init(map.view, &collision)) {
            ents.clear();
            LOGI("entities: none in this map (converted before v10?)");
            return;
        }
        prop_anims.setup(ents, kDataDir, render::TexFilter::Bilinear, &plat::log_printf);
        {  // v0.62.8 the mounted guns
            gun_count = 0;
            mounted = -1;
            for (int e : ents.mounted_guns()) {
                if (gun_count == kMaxGuns) break;
                mgun::Gun& g = mguns[gun_count++];
                g = mgun::Gun();
                g.entity = e;
                g.minigun = ents.value(e, "classname").rfind("prop_minigun", 0) == 0;
                ents.position(e, g.pos);
                float roll = 0;
                sscanf(ents.value(e, "angles").c_str(), "%f %f %f", &g.pitch0, &g.yaw0, &roll);
                auto num = [&](const char* k) { return static_cast<float>(atof(ents.value(e, k).c_str())); };
                mgun::limits(g, num("MaxYaw"), num("MinPitch"), num("MaxPitch"));
            }
            if (gun_count) LOGI("mounted guns: %d", gun_count);
        }
        world.set_entity_states(ents.model_states(), ents.model_count(), ents.prop_states(), ents.prop_count());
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
        }
        instructor.start(ents);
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
                // DirectorScript / MapScript / LocalScript scopes, then scriptedmode.nut and
                // ScriptMode_Init(mp_gamemode, map) (0x102799c0; it includes sm_utilities and
                // sm_spawn into MapScript and answers whether the mode is a scripted one), then
                // director_base into DirectorScript. [Ours] before mapspawn: ScriptMode_Init
                // clears the game event callbacks the map fixes register.
                scripts.set_map(round_map.c_str(), ui.difficulty());
                scripts.reset_director_scopes();
                scripts.run_file("scriptedmode", -1);
                char smi[256];
                snprintf(smi, sizeof smi,
                         "::__scripted_mode <- ScriptMode_Init(\"%s\", \"%s\"); printl(\"scriptedmode: %s \" + (::__scripted_mode ? \"is\" : \"is not\") + \" a scripted mode\");",
                         game_mode.c_str(), round_map.c_str(), game_mode.c_str());
                scripts.run_code(smi);
                scripts.run_file_into("director_base", "DirectorScript");
                // v0.53.4 [Data] mapspawn.nut runs at every map load in worldspawn's scope (it says
                // so); it loads the Last Stand update's map fixes, which act on round_start.
                // v0.56.1 [Bin] before the entities' own scripts, as VScriptServerInit runs it.
                scripts.run_file("mapspawn", 0);
            }
            scripts.spawn_entity_scripts();
            s_connect_pending = true;
        }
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
            L.climb = (team.empty() || team == "0") && (collision.model_contents(m) & vmapfmt::CONTENTS_LADDER);
            for (float& c : L.normal) c = fabsf(c / len) > 0.9999f ? (c > 0 ? 1.f : -1.f) : c / len;
            ladders.push_back(L);
        }
        {  // v0.62.8 the survivor bots' ways up and down them
            std::vector<navm::NavMesh::Ladder> nl(ladders.size());  // (the same numbering)
            for (size_t i = 0; i < ladders.size(); ++i) {
                collision.model_bounds(ladders[i].model, nl[i].mn, nl[i].mx);
                memcpy(nl[i].normal, ladders[i].normal, sizeof nl[i].normal);
                nl[i].usable = ladders[i].climb;
            }
            map.nav.set_ladders(nl.data(), static_cast<int>(nl.size()), [&](const float a[3], const float b[3]) {
                const float lo[3] = {-16.f, -16.f, 0.f}, hi[3] = {16.f, 16.f, 71.f};
                coll::Trace tr;
                collision.trace(a, b, lo, hi, vmapfmt::MASK_PLAYERSOLID, &tr);
                return !tr.start_solid && tr.fraction >= 1.f;
            });
        }
        LOGI("ladders: %u, %u join nav areas", static_cast<unsigned>(ladders.size()), static_cast<unsigned>(map.nav.ladder_links().size()));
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
        // [Data] worldspawn "musicpostfix" names the campaign's music: the mission start
        // track (scripts/game_sounds_music.txt Event.MissionStart_<postfix>), whose GameData
        // MusicAutoQueue continues into the base loop. [Bin] client.dll reads the postfix
        // (m_iszMusicPostFix) and plays "Event.MissionStart" with it.
        if (snd_ok) {
            std::string post;
            for (uint32_t e = 0; e < ents.count() && post.empty(); ++e)
                if (ents.is_class(static_cast<int>(e), "worldspawn")) post = ents.value(static_cast<int>(e), "musicpostfix");
            if (!post.empty()) {
                const std::string track = "Event.MissionStart_" + post;
                sounds.music(track.c_str());
                LOGI("music: %s", track.c_str());
            } else {
                sounds.music("");
            }
        }
        LOGI("entities started in %.2f ms", (plat::now_us() - te) / 1000.0);
    };
    // Task 17: the survivor (movement, health rules, view effects).
    player::Player pl;
    // v0.62.8 [Bin] a grenade launcher's grenade (CGrenadeLauncher_Projectile): 400 damage within
    // 180 units, three times that to a Tank, a stumble out to 250; a survivor takes 0.12 of it.
    auto launcher_blast = [&](const float at[3], int upgrade) {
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
        const int killed = chars.explode(at, 180.f, 250.f, 400.f, 3.f);
        // [Est] incendiary rounds: what it reaches burns, as a bullet's hit does.
        if (upgrade == 1) chars.ignite(at, 180.f, 30.f);
        if (ents.stats().entities) {
            const float up[3] = {0, 0, 1};
            broken_extra += static_cast<unsigned>(ents.damage_breakables_near(at, up, 180.f, -1.f, 400.f, ent::System::kDmgBlast));
        }
        for (int i = -1; i < bots.count(); ++i) {
            player::Player& p = i < 0 ? pl : bots.body(i);
            const float mid[3] = {p.mv.pos[0], p.mv.pos[1], p.mv.pos[2] + 36.f};
            const float d[3] = {mid[0] - at[0], mid[1] - at[1], mid[2] - at[2]};
            const float dist = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            if (dist >= 180.f || p.life == player::Life::Dead) continue;
            collision.trace(a, mid, zero, zero, vmapfmt::MASK_SHOT, &t);
            if (!t.start_solid && t.fraction < 1.f) continue;
            dmg::Info in;
            in.amount = 400.f * (1.f - dist / 180.f) * 0.12f;
            in.type = dmg::kBlast;
            in.attacker = dmg::Attacker::Survivor;
            in.has_from = true;
            memcpy(in.from, at, sizeof in.from);
            player::take_damage(p, in);
        }
        LOGI("launcher: burst at %.0f %.0f %.0f, %d infected killed", at[0], at[1], at[2], killed);
    };
    s_pl = &pl;  // v0.53.6: scripts' player 1
    const move::State& player = pl.mv;
    unsigned claw_hits = 0;  // since the last perf line
    float claw_taken = 0;
    bool walk = true;  // walking with collision; TRIANGLE switches to free flight
    // v0.51.1: held by a Hunter, Smoker, Jockey or Charger: the camera behind the survivor, who
    // is drawn playing `self_act` ([Obs] the game shows the pinned survivor in third person).
    bool third_person = false;
    net::BodyAction self_action = net::BodyAction::None;  // v0.62.8
    bool s_reviving = false;
    char self_act[48] = {};
    // v0.51.1 the flashlight (render/flashlight.h).
    bool flashlight_on = false;
    static render::Flashlight flash;
    static flashlight::Aim flash_aim;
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
        mode_rules.witch_shotgun_bonus = !(mode_table.is_realism(name) || !strcasecmp(name, "mutation8") || !strcasecmp(name, "mutation12"));
        const modes::Mode* md = mode_table.find(name);
        LOGI("mode: %s (base %s), %u convars%s", name, md ? md->base.c_str() : "?", static_cast<unsigned>(cv.size()),
             md ? "" : " (not in the mode table)");
    };
    // v0.53: the director's options from the game's own scripts: MapScript (<map>.nut, run
    // when the round starts) and LocalScript (BeginScript's), read by key name.
    static float script_opts_t = 0;
    auto refresh_script_options = [&]() {
        script_opts_t = 0;
        if (!kUseGameScripts || !scripts.ready()) {
            dir.set_script_options(nullptr, nullptr, nullptr, nullptr);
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
        dir.set_script_options(hl[0] ? &layer[0] : nullptr, hl[1] ? &layer[1] : nullptr, hl[2] ? &layer[2] : nullptr,
                               hl[3] ? &layer[3] : nullptr);
    };
    s_refresh_options = refresh_script_options;  // v0.56.1: for the stage hook
    auto start_round = [&]() {
        dir.start(ui.difficulty(), static_cast<uint32_t>(plat::now_us()) | 1u);
        dir.set_survival(mode_table.size() && mode_table.is_survival(game_mode.c_str()));  // v0.57.1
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
        if (map.ok && map.nav.ok()) {
            // v0.51: the map's place in its campaign ([Data] the missions file's chapter order)
            // picks the boss plan's ranges and chances.
            int kind = 1;
            for (const menu::Campaign& c : ui.campaigns)
                for (size_t k = 0; k < c.chapters.size(); ++k)
                    if (c.chapters[k].map == round_map) kind = k == 0 ? 0 : k + 1 == c.chapters.size() ? 2 : 1;
            dir.plan_bosses(kind, map.nav.max_flow());
            // v0.59.1 [Bin] the chapter's place in its campaign for the MaxSpecials default.
            for (const menu::Campaign& c : ui.campaigns)
                for (size_t k = 0; k < c.chapters.size(); ++k)
                    if (c.chapters[k].map == round_map) dir.set_progress(static_cast<int>(k), static_cast<int>(c.chapters.size()));
            LOGI("director: bosses for %s (%s map): Tank %s%.0f, Witch %s%.0f of %.0f", round_map.c_str(),
                 kind == 0 ? "first" : kind == 2 ? "finale" : "middle", dir.tank_flow() < 0 ? "none " : "at ",
                 dir.tank_flow() < 0 ? 0.f : dir.tank_flow(), dir.witch_flow() < 0 ? "none " : "at ",
                 dir.witch_flow() < 0 ? 0.f : dir.witch_flow(), map.nav.max_flow());
        }
        talk.reset_contexts();
        talk_jobs.clear();
        chars.reset_population();
        if (map.ok && map.nav.ok()) chars.populate_wanderers(map.nav, static_cast<uint32_t>(plat::now_us()) | 1u);
        map_progress_reset = true;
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
        s_blockers = 0;
        scripts.run_code("::__left_safe_area <- false;");
        scripts.fire_event("round_start");
        scripts.fire_event("round_start_post_nav");
        if (s_blockers) LOGI("script: %d clips from the map fixes", s_blockers);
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
    bool crawl_skip = false;
    // v0.62.8 [Bin] gameui.dll 0x1000bde6: going on to a chapter after the first, the loading
    // screen draws no poster: the stats panel stays up over the blurred frame until the next
    // map is in, its highlights changing every 10 s.
    static bool transition_loading = false;
    static uint64_t transition_us = 0;  // when the panel opened
    static ends::TransitionView* s_load_view = nullptr;
    static ends::Art* s_load_art = nullptr;
    static ends::FreezeFrame* s_load_freeze = nullptr;
    struct LoadPanel {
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
        for (int r = -1; r < bots.count() && r < 3; ++r) {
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
    auto respawn = [&]() {
        fold_stats();
        if (ents.stats().entities) ents.log_ignored();
        if (!round_map.empty()) start_round();  // before the map's scripts, which talk to the director
        plat::heap_mark("round start: director");
        start_entities();  // the map's scripts start over
        if (!s_net.client()) start_round_scripts();  // v0.56.1; v0.61.0 a client runs none (the host's inputs come instead)
        plat::heap_mark("entities, animated props, scripts, decals");
        cam = map.spawn;
        float feet[3] = {map.spawn.pos.x, map.spawn.pos.y, map.spawn.pos.z - pl.mp.eye_height};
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
        chars.reset_mob_areas();  // v0.59.1
        chars.reset_tallies();  // v0.50.1: the chapter report counts from here
        if (decals_ok && map.ok && !round_map.empty()) decals.load_map(kDataDir, round_map.c_str(), map.view.header->coll_planes.count);
        intro = Intro();
        cam_parents.clear();
        // v0.60.0 the escape's state.
        time_scale.reset();
        timescale_started.clear();
        outro_camera = -1;
        escape_held = false;
        // v0.44: a new round starts with one pistol ([Obs]); the map's weapons and items lie
        // where its spawns are (the choices made again).
        inv.reset(catalog);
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
            if (strcasecmp(ents.classname(static_cast<int>(e), cn, sizeof cn), "point_prop_use_target") == 0) use_targets.push_back(static_cast<int>(e));
            if (strcasecmp(cn, "info_director") == 0) use_targets_director.push_back(static_cast<int>(e));
        }
        for (int i = 0; i < 4; ++i) {
            for (int f = 0; f < fire::kMaxFlames; ++f)
                if (infernos[i].flame(f).alive && flame_fx[i][f] && fx_ok) fx.kill(flame_fx[i][f]);
            infernos[i] = fire::Inferno();
        }
        follow_fx.clear();
        whines.clear();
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
        if (pickups_ok && map.ok) pickups.setup(ents, catalog, map.nav.ok() ? &map.nav : nullptr, collision, map_melee, kDataDir, render::TexFilter::Bilinear, s_net.active() ? s_round_seed : static_cast<uint32_t>(plat::now_us()), &plat::log_printf);
        plat::heap_mark("pickups: the map's weapons and items");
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
            const char* models[3];
            const char* names[3];
            float bfeet[3][3], byaw[3];
            int n = 0;
            std::vector<std::pair<float, int>> spots;
            for (uint32_t e = 0; e < ents.count(); ++e) {
                if (!ents.is_class(static_cast<int>(e), "info_survivor_position")) continue;
                float o[3];
                ents.position(static_cast<int>(e), o);
                const float d = (o[0] - pl.mv.pos[0]) * (o[0] - pl.mv.pos[0]) + (o[1] - pl.mv.pos[1]) * (o[1] - pl.mv.pos[1]) +
                                (o[2] - pl.mv.pos[2]) * (o[2] - pl.mv.pos[2]);
                if (d > 24.f * 24.f && d < 1024.f * 1024.f && survivor_fits(o)) spots.push_back({d, static_cast<int>(e)});
            }
            std::sort(spots.begin(), spots.end());
            // v0.57.1 [Data] a mode for one player ("maxplayers" 1: Last Man on Earth) has no
            // other survivors.
            const int others = mode_table.size() && mode_table.single_player(game_mode.c_str()) ? 0 : 3;
            for (int k = 0; k < 4 && n < others; ++k) {
                if (strcasecmp(kWho[k], survivor_name.c_str()) == 0) continue;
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
                ++n;
            }
            plat::heap_mark("round start: survivor placement");
            bots.spawn(n, models, names, bfeet, byaw, collision, kDataDir, render::TexFilter::Bilinear, catalog);
            plat::heap_mark("the survivor bots: models, animation libraries");
            // v0.51.1 the player's own survivor, for the third-person view.
            for (int k = 0; k < 4; ++k)
                if (strcasecmp(kWho[k], survivor_name.c_str()) == 0) bots.load_self(kModel[k]);
            plat::heap_mark("the player's own survivor (third person)");
        }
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
    struct MapWitch {
        int spawner;
        uint32_t uid;
        bool told;
    };
    static std::vector<MapWitch> map_witches;
    uint32_t vram_min_kb = 0xFFFFFFFFu;  // v0.49: lowest free VRAM since the map loaded
    auto enter_map = [&](const char* name) {
        const uint64_t t_enter = plat::now_us();  // v0.54: the whole load, to ready to play
        // v0.61.0 the host's players load the same map alongside.
        if (!s_net.client()) s_round_seed = static_cast<uint32_t>(plat::now_us()) | 1u;  // a client has the host's
        if (s_net.host()) s_net.host_map(name, !s_net_new_game, s_round_seed, static_cast<double>(plat::now_us()) / 1e6);
        s_net_new_game = false;
        map_witches.clear();
        if (ents.stats().entities) ents.log_ignored();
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
            LOGI("survivors: set %d, playing %s", survivor_set, survivor_name.c_str());
            health_panel.set_survivor(survivor_name.c_str());
        }
        show_poster(name, 0.f);
        // [SDK] precache per map: free the last map's preloaded sounds before the new map's
        // file takes the heap, then keep the ones this map names.
        if (snd_ok) boss_music.reset(sounds);  // v0.62.8
        if (snd_ok) sounds.precache(nullptr, 0);
        plat::heap_mark("the last map's sounds released (start of the load)");  // v0.54.5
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
        sky.set(textures, map.view.header->sky_texture);
        LOGI("sky: %s", sky.has_sky() ? "2D skybox" : "none");
        const uint64_t t0 = plat::now_us();
        collision.init(map.view);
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
        // The director's flow runs from where the chapter starts.
        if (map.nav.ok()) {
            const float feet[3] = {map.spawn.pos.x, map.spawn.pos.y, map.spawn.pos.z - pl.mp.eye_height};
            map.nav.compute_flow(map.nav.find_area(feet));
            LOGI("nav flow: %.0f units from the start to the farthest area", map.nav.max_flow());
        }
        talk_map = name;
        show_poster(name, 0.8f);
        plat::heap_mark("sky, collision, nav flow");
        chars.set_map(map.nav);
        plat::heap_mark("the infected: models, animation libraries, wounds");
        {
            // v0.51.3 [Bin] Witches wander by day: worldspawn "timeofday" 2 (morning) to 4 (dusk),
            // unless sv_force_time_of_day (-1) says otherwise; or witch_force_wander (0).
            std::string tod;
            for (uint32_t e = 0; e < ents.count() && tod.empty(); ++e)
                if (ents.is_class(static_cast<int>(e), "worldspawn")) tod = ents.value(static_cast<int>(e), "timeofday");
            const int day = tod.empty() ? 0 : atoi(tod.c_str());
            chars.set_witches_wander(day >= 2 && day <= 4);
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
        show_poster(name, 1.f);
        hide_poster();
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
            sounds.music("");
            sounds.precache(nullptr, 0);
        }
        chars.clear();
        prop_anims.clear();
        pickups.clear();
        // v0.47: the bots' models and animations go too, so the next map's file finds the
        // memory they took (they load again when the team is placed). Kept loaded, the second
        // chapter's map could not be read and the game fell back to the main menu.
        bots.clear();
        l4d1.clear();  // v0.57.1
        s_l4d1_give = false;
        s_give = L4D1Give();
        scripts.shutdown();  // v0.52
        ents.clear();
        world.set_entity_states(nullptr, 0, nullptr, 0);
        collision.clear();
        sky.clear();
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
    // The game opens on the main menu (a benchmark script loads its own maps).
    if (shaders_ok) ui.open(menu::Screen::Main);
    hide_loading();
    LOGI("after load: free VRAM %u KB, RAM %u KB", static_cast<unsigned>(vglMemFree(VGL_MEM_VRAM) / 1024),
         static_cast<unsigned>(vglMemFree(VGL_MEM_RAM) / 1024));

    const float aspect = static_cast<float>(kScreenW) / kScreenH;
    // Projection: the far plane follows the map's far clip (task 13a) when the renderer uses it.
    auto projection = [&]() {
        return rmath::perspective(rmath::vfov_from_hfov(intro.fov * 3.14159265f / 180.f, aspect), aspect, 4.f, world.far_z(16384.f));
    };

    render::ShadeMode shade = render::ShadeMode::Textured;
    textures.set_filter(render::TexFilter::Bilinear);  // trilinear looked the same on hardware and cost more
    bool full_overlay = false;  // the full overlay costs ~4 ms/frame on hardware (task 5)
    bool overlay_off = false;   // benchmark only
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
            benching = bench::parse(reinterpret_cast<const char*>(bf.data), bf.size, &bs) > 0;
            bf.release();
            LOGI("bench: %d views x %d configs, %d warmup + %d measured frames each%s", bs.view_count, bs.config_count, bs.warmup,
                 bs.measured, benching ? "" : " (nothing to run)");
        }
    }
    auto bench_apply = [&]() {  // sets up the current (view, config) pair
        const bench::View& v = bs.views[b_view];
        if (strcmp(map.name, v.map) != 0 || !map.ok) {
            int idx = -1;
            for (int i = 0; i < maps.count; ++i)
                if (strcmp(maps.names[i], v.map) == 0) idx = i;
            if (idx < 0) LOGI("bench: map %s not found", v.map);
            else { map_idx = idx; enter_map(maps.names[idx]); }
        }
        const bench::Config& c = bs.configs[b_cfg];
        shade = static_cast<render::ShadeMode>(c.shade);
        world.tweaks().front_to_back = c.front_to_back;
        world.tweaks().fog = c.fog;
        world.tweaks().far_clip = c.far_clip;
        overlay_off = c.overlay == 0;
        full_overlay = c.overlay == 2;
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
                    dir.finale_start(c.value);
                    scripts.fire_event(c.value == 1 ? "gauntlet_finale_start" : "finale_start");  // v0.53.4
                    break;
                case ent::DirectorCommand::GauntletStopPanic: dir.gauntlet_stop(); break;
                case ent::DirectorCommand::EscapeFinished: dir.escape_finished(); break;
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
                    // v0.51.3 [Bin] info_zombie_spawn: population "witch" or "witch_bride" (the
                    // bride: spawnflag 0x1000, models/infected/witch_bride.mdl; ours takes the
                    // chapter's Witch model, which is the bride where the bride is placed, c6m1).
                    if (strcasecmp(c.param.c_str(), "witch") == 0 || strcasecmp(c.param.c_str(), "witch_bride") == 0) {
                        float at[3];
                        ents.position(c.value, at);
                        float pitch = 0, yaw = 0, roll = 0;
                        sscanf(ents.value(c.value, "angles").c_str(), "%f %f %f", &pitch, &yaw, &roll);
                        const uint32_t id = chars.active() ? chars.spawn_witch_at(at, yaw) : 0;
                        if (id) map_witches.push_back({c.value, id, false});
                        else note = " (no Witch model or no room)";
                    } else {
                        note = " (only Witch populations are spawned)";
                    }
                    break;
                }
                case ent::DirectorCommand::StartleZombie:
                    for (const MapWitch& w : map_witches)
                        if (w.spawner == c.value) chars.startle(w.uid);
                    break;
            }
            static const char* const kNames[] = {"PanicEvent", "ForcePanicEvent", "ScriptedPanicEvent", "BeginScript", "EndScript",
                                                 "RunScriptCode", "EndCustomScriptedStage", "FinaleStart", "GauntletStopPanic",
                                                 "FinaleEscapeFinished", "AdvanceFinaleState", "ForceSurvivorPositions",
                                                 "ReleaseSurvivorPositions", "StartIntro", "FinishIntro", "SpawnZombie",
                                                 "StartleZombie", "FinaleEscapeForceSurvivorPositions"};
            LOGI("director: map asks %s(%s)%s; script '%s', finale '%s' stage %d, panic %s, finale %s", kNames[c.kind], c.param.c_str(), note,
                 dir.script_name(), dir.finale_script_name(), dir.finale_stage_number(), director::panic_stage_name(dir.panic_stage()),
                 director::finale_stage_name(dir.finale_stage()));
        }
        cmds.clear();
        post_script_fires();
    };
    // v0.47: the intro cameras' inputs.
    auto run_view_commands = [&]() {
        std::vector<ent::ViewCommand>& vc = ents.view_commands();
        for (const ent::ViewCommand& c : vc) {
            switch (c.kind) {
                case ent::ViewCommand::ParentAttachment: {
                    const std::string pn = ents.value(c.entity, "parentname");
                    const int par = pn.empty() ? -1 : ents.find(pn.c_str());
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
                        [&](const char* t) { return game_feed.text_for(t); }, [](const char* ch) { return std::string(demo::survivor_shown_name(ch)); },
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
    auto talk_ask = [&](int e, const std::string& who, const std::string& concept, const talker::Facts& extra, const std::string& from) {
        talker::Facts f = {{"concept", concept}, {"Who", who}, {"name", who}, {"map", talk_map}, {"gamemode", "coop"},
                           {"speaking", "0"}, {"Coughing", "0"}};
        if (const player::Player* sp = speaker_body(e)) {
            // [Data] the survivors' rules test "Team" "Survivor" (IsSurvivor), "Incapacitated",
            // "OnThirdStrike", "NumberOfTeamAlive", "Is<Who>Alive", "DistTo<Who>". v0.47: "Team"
            // was "2", so no survivor-only rule could match.
            f.push_back({"classname", "player"});
            f.push_back({"Team", "Survivor"});
            f.push_back({"Incapacitated", sp->life == player::Life::Incapacitated ? "1" : "0"});
            f.push_back({"OnThirdStrike", sp->incap_count >= 2 ? "1" : "0"});
            int alive = 0;
            char num[16];
            auto team_fact = [&](const char* name, const player::Player& o) {
                const bool up = o.life != player::Life::Dead;
                alive += up ? 1 : 0;
                f.push_back({std::string("Is") + name + "Alive", up ? "1" : "0"});
                const float d[3] = {o.mv.pos[0] - sp->mv.pos[0], o.mv.pos[1] - sp->mv.pos[1], o.mv.pos[2] - sp->mv.pos[2]};
                snprintf(num, sizeof num, "%.0f", sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]));
                f.push_back({std::string("DistTo") + name, num});
            };
            team_fact(survivor_name.c_str(), pl);
            for (int b = 0; b < bots.count(); ++b) team_fact(bots.name(b), bots.body(b));
            snprintf(num, sizeof num, "%d", alive);
            f.push_back({"NumberOfTeamAlive", num});
        } else if (e >= 0) {
            char cn[64];
            ents.classname(e, cn, sizeof cn);
            f.push_back({"classname", cn});
        }
        if (!from.empty()) f.push_back({"From", from});
        for (const talker::Fact& x : extra) f.push_back(x);
        TalkJob j;
        j.ent = e;
        j.who = who;
        j.from = from;
        if (!talk.speak(who, f, &j.line)) {
            LOGI("talker: %s has nothing to say to %s", who.c_str(), concept.c_str());
            return;
        }
        j.wait = j.line.predelay;
        LOGI("talker: %s says %s (rule %s)%s%s", who.c_str(), j.line.what.empty() ? "nothing" : j.line.what.c_str(), j.line.rule.c_str(),
             j.line.has_fire ? ", fires" : "", j.line.has_then ? ", then more" : "");
        talk_jobs.push_back(j);
    };
    // v0.47: a survivor (the player's or a bot) speaking up about what just happened to them:
    // the game's own concepts ([Data] scripts/talker: PlayerIncapacitated, PlayerReviveFriend,
    // RevivedByFriend, PlayerReloading, PlayerFriendlyFire, EatPills, SurvivorDied, ...), answered
    // by the response rules. Nothing is said over a line the speaker is already saying.
    auto survivor_say = [&](int speaker, const char* concept, const talker::Facts& extra) {
        const player::Player* sp = speaker_body(speaker);
        if (!sp || sp->life == player::Life::Dead) return;
        for (const TalkJob& j : talk_jobs)
            if (j.ent == speaker) return;
        talk_ask(speaker, talk_name(speaker), concept, extra, std::string());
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
                if (!concept.empty()) talk_ask(sp, who, concept, extra, std::string());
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
            } else if (!strcasecmp(c.input.c_str(), "SetGlowEnabled") || !strcasecmp(c.input.c_str(), "RemoveWeaponUpgrades")) {
                // [Ours] nothing to do: no survivor outlines are drawn, and these carry no upgrades.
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
    auto script_option_set = [&](const char* key) {
        const char* names[1] = {key};
        for (const char* t : {"ChallengeScript", "LocalScript", "MapScript", "DirectorScript"}) {
            float v = 0;
            bool has[1] = {false};
            if (scripts.ready() && scripts.read_numbers(t, names, 1, &v, has) && has[0]) return v != 0;
        }
        return false;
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
            cls = script_option_set("cm_TempHealthOnly") ? "weapon_pain_pills" : "weapon_first_aid_kit";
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
    auto run_talk = [&](float dt) {
        run_survivor_commands();  // v0.57.1
        talk.advance(dt);
        std::vector<ent::TalkCommand>& cmds = ents.talk_commands();
        for (const ent::TalkCommand& c : cmds) {
            const size_t sp = c.param.find_first_of(" ,");
            const std::string concept = c.param.substr(0, sp);
            talker::Facts extra;
            if (sp != std::string::npos) parse_facts(c.param.substr(sp + 1), c.activator, &extra);
            const std::string who = talk_name(c.speaker);
            if (!who.empty() && !concept.empty()) talk_ask(c.speaker, who, concept, extra, std::string());
        }
        cmds.clear();
        for (size_t k = 0; k < talk_jobs.size();) {
            TalkJob& j = talk_jobs[k];
            j.wait -= dt;
            if (j.wait > 0) { ++k; continue; }
            if (!j.started) {
                j.started = true;
                float secs = 0;
                std::string sound = j.line.what;
                if (j.line.scene && !j.line.what.empty()) {
                    const talker::Scenes::Scene* sc = scenes.find(j.line.what);
                    if (sc) {
                        secs = sc->seconds;
                        sound = sc->sounds.empty() ? std::string() : sc->sounds[0];
                    } else {
                        LOGI("talker: scene %s not in scenes.txt (run sndconv)", j.line.what.c_str());
                        sound.clear();
                    }
                }
                // v0.62.0 together: the host's survivors' lines go to everyone; a client's bots
                // are the host's (their lines come from it).
                if (!sound.empty() && s_net.host()) {
                    if (j.ent == ent::kPlayerEntity) s_net.speak(survivor_name.c_str(), sound.c_str());
                    else if (bot_of(j.ent) >= 0) s_net.speak(bots.name(bot_of(j.ent)), sound.c_str());
                }
                if (!sound.empty() && s_net.client() && bot_of(j.ent) >= 0) sound.clear();
                if (!sound.empty()) {
                    if (j.ent == ent::kPlayerEntity) {
                        play_at(sound.c_str(), kSndPlayer, nullptr);
                    } else if (bot_of(j.ent) >= 0 || l4d1_of(j.ent) >= 0) {
                        const player::Player& bp = *speaker_body(j.ent);
                        const float pos[3] = {bp.mv.pos[0], bp.mv.pos[1], bp.mv.pos[2] + 64.f};
                        play_at(sound.c_str(), -1, pos);
                    } else if (j.ent >= 0) {
                        float pos[3];
                        ents.position(j.ent, pos);
                        play_at(sound.c_str(), j.ent, pos);
                    }
                }
                if (j.line.has_fire) ents.post(j.line.fire_target.c_str(), j.line.fire_input.c_str(), j.line.fire_param.c_str(), j.line.fire_delay);
                if (!j.line.has_then) {
                    talk_jobs.erase(talk_jobs.begin() + static_cast<long>(k));
                    continue;
                }
                j.wait = secs + j.line.then_delay;
                ++k;
                continue;
            }
            // The follow-up: "self", "from", a name (a survivor or a map entity), or "any" /
            // "all" (another speaker: the survivor when someone else spoke). [Ours] without the
            // other three survivors, "any" from the survivor finds no one.
            const talker::Line l = j.line;
            const std::string who = j.who, from = j.from;
            const int self = j.ent;
            talk_jobs.erase(talk_jobs.begin() + static_cast<long>(k));
            int target = -100;
            std::string tname;
            if (strcasecmp(l.then_who.c_str(), "self") == 0) { target = self; tname = who; }
            else if (strcasecmp(l.then_who.c_str(), "from") == 0) {
                if (strcasecmp(from.c_str(), survivor_name.c_str()) == 0) { target = ent::kPlayerEntity; tname = survivor_name; }
                else if (!from.empty() && speaker_named(from.c_str()) != -100) { target = speaker_named(from.c_str()); tname = from; }  // v0.57.1
                else if (!from.empty()) { target = ents.find(from.c_str()); tname = from; }
            } else if (strcasecmp(l.then_who.c_str(), "any") == 0 || strcasecmp(l.then_who.c_str(), "all") == 0) {
                // v0.47: another survivor still up, the bots included ([Ours] at random).
                std::vector<int> cand;
                if (self != ent::kPlayerEntity && pl.life != player::Life::Dead) cand.push_back(ent::kPlayerEntity);
                for (int b = 0; b < bots.count(); ++b)
                    if (kBotSpeaker - b != self && bots.body(b).life != player::Life::Dead) cand.push_back(kBotSpeaker - b);
                if (!cand.empty()) {
                    target = cand[static_cast<size_t>(plat::now_us() % cand.size())];
                    tname = talk_name(target);
                }
            } else if (strcasecmp(l.then_who.c_str(), survivor_name.c_str()) == 0) {
                target = ent::kPlayerEntity;
                tname = survivor_name;
            } else if ([&] {
                           const int s = speaker_named(l.then_who.c_str());  // v0.57.1 the L4D1 survivors too
                           if (s == -100) return false;
                           target = s;
                           tname = talk_name(s);
                           return true;
                       }()) {
            } else {
                target = ents.find(l.then_who.c_str());
                tname = l.then_who;
            }
            if (target == -100 || (target < 0 && target != ent::kPlayerEntity && bot_of(target) < 0 && l4d1_of(target) < 0)) {
                LOGI("talker: follow-up %s for %s: no such speaker here", l.then_concept.c_str(), l.then_who.c_str());
                continue;
            }
            talker::Facts extra;
            parse_facts(l.then_contexts, -1, &extra);
            talk_ask(target, tname, l.then_concept, extra, who);
        }
    };
    // The director's outputs back to the map.
    auto fire_director_outputs = [&](const director::Orders& o) {
        const uint32_t out = o.out;
        if (out & director::kPanicEventFinished) ents.fire_director("OnPanicEventFinished");
        if (out & director::kCustomPanicStageFinished) ents.fire_director("OnCustomPanicStageFinished");
        if (out & director::kUserDefinedScriptEvent1) ents.fire_director("OnUserDefinedScriptEvent1");
        if (out & director::kFinalePause) ents.fire_finale("FinalePause");
        if (out & director::kFinaleEscapeStarted) ents.fire_finale("FinaleEscapeStarted");
        if (out & director::kEscapeVehicleLeaving) ents.fire_finale("EscapeVehicleLeaving");
        if (out & director::kFinaleWon) {
            ents.fire_finale("FinaleWon");
            // v0.60.0 the outro's env_outtro_stats starts the stats crawl; [Ours] a finale
            // without one goes back to the menu 30 s after it is won.
            campaign_end_t = 30.f;
        }
        if (out) LOGI("director: outputs 0x%x (finale '%s' stage %d, panic %s, finale %s)", static_cast<unsigned>(out), dir.finale_script_name(),
                      dir.finale_stage_number(), director::panic_stage_name(dir.panic_stage()), director::finale_stage_name(dir.finale_stage()));
        if (o.mega_mob_warning) LOGI("director: mega mob warning (its sound is not played yet)");
        post_script_fires();
    };
    float transition_t = 0;
    ThreadClocks thread_clocks;  // v0.49 phase 10 diagnostics
    const SceUID main_thread = sceKernelGetThreadId();
    // GPU time, sampled (task 14d): every kGpuSampleEvery frames the GPU is drained before the
    // frame and waited for after it is submitted, so the wait is that frame's GPU work. A
    // sampled frame loses the CPU/GPU overlap and may miss one vsync. [Ours] diagnostic.
    constexpr uint64_t kGpuSampleEvery = 30;
    float gpu_sum = 0, gpu_max = 0;
    int gpu_n = 0;
    GpuBreakdown gb;
    ParticleCapture pcap;      // 0.55.6
    CircularPoolUse circ_use;  // v0.54

    // v0.61.0 playing together (app/net_game.h): a game the lobby started, on either side.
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
        chars.reset_tallies();
        campaign_stats.reset();
        pl.damage_taken = 0;
        for (int b = 0; b < bots.count(); ++b) bots.body(b).damage_taken = 0;
        apply_mode(st.mode);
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
    net_hooks.load_map = [&](const char* name, bool next_chapter, uint32_t seed) {
        s_round_seed = seed;
        if (!next_chapter || !map.ok) {
            net::Start st;
            snprintf(st.mode, sizeof st.mode, "%s", s_net_mode.empty() ? game_mode.c_str() : s_net_mode.c_str());
            snprintf(st.map, sizeof st.map, "%s", name);
            st.difficulty = static_cast<uint8_t>(ui.difficulty());
            if (map.ok) leave_map();
            return net_start_game(st);
        }
        int idx = -1;
        for (int i = 0; i < maps.count; ++i)
            if (strcasecmp(maps.names[i], name) == 0) idx = i;
        if (idx < 0) return false;
        // [Obs] the team keeps its weapons and items into the next chapter (as alone); the
        // host has the health.
        stash();
        items::Inventory keep_inv = inv;
        keep_inv.slot(items::kCarried) = items::Held();
        fold_stats();
        if (!transition_map.empty()) transition_load_begin();  // v0.62.8
        transition_map.clear();
        leave_map();
        map_idx = idx;
        enter_map(maps.names[idx]);
        transition_load_end();
        if (!map.ok) return false;
        inv = keep_inv;
        if (!inv.slot(inv.active()).kind) {
            items::Held none;
            inv.select(items::kSecondary, &none);
        }
        equip();
        s_net.client_ready(maps.names[idx]);
        return true;
    };
    net_hooks.ended = [&](const char* why) {
        LOGI("net game: ended (%s)", why);
        if (map.ok) leave_map();
        ents.set_follower(false);
        ents.set_record(false);
        chars.set_puppet(false);
        pickups.set_follower(false);
        pickups.set_record(false);
        s_mp.leave(static_cast<double>(plat::now_us()) / 1e6);
        ui.open(menu::Screen::Main);
    };
    net_hooks.item_used = [&](player::Player& p, const char* who, net::ItemUse item) {
        // As the player's own (the numbers above): [Bin] pain_pills_health_value 50,
        // adrenaline_health_buffer 25, not at pain_pills_health_threshold 99 or more; a kit
        // heals 80% of the missing health and clears the incaps.
        if (p.life != player::Life::Alive) return;
        if (item == net::ItemUse::KitSelf) {
            if (p.health >= 100.f) return;
            p.health += (100.f - p.health) * 0.8f;
            if (p.health > 100.f) p.health = 100.f;
            if (p.temp_health > 100.f - p.health) p.temp_health = 100.f - p.health;
            p.incap_count = 0;
            stat_add(who, cstats::MedkitsUsed);
        } else {
            if (p.health + p.temp_health >= 99.f) return;
            const bool adren = item == net::ItemUse::Adrenaline;
            p.temp_health += adren ? 25.f : 50.f;
            if (p.health + p.temp_health > 100.f) p.temp_health = 100.f - p.health;
            stat_add(who, adren ? cstats::AdrenalinesUsed : cstats::PillsUsed);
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
        }
    };
    net_hooks.help = [&](const char* helper, net::HelpKind kind, const char* target) {
        player::Player* p = net_body(target);
        if (!p) return;
        // As the player's own (the numbers there): a kit 80% of the missing health, a revive
        // and a defibrillator through player::revive / defibrillate.
        if (kind == net::HelpKind::HealOther) {
            if (p->life != player::Life::Alive || p->health >= 100.f) return;
            p->health += (100.f - p->health) * 0.8f;
            if (p->health > 100.f) p->health = 100.f;
            if (p->temp_health > 100.f - p->health) p->temp_health = 100.f - p->health;
            p->incap_count = 0;
            stat_add(helper, cstats::HealOther);
            game_feed.notice("#L4D_OnAwardMedic", demo::survivor_shown_name(helper), demo::survivor_shown_name(target));
        } else if (kind == net::HelpKind::Revive) {
            if (p->life != player::Life::Incapacitated) return;
            player::revive(*p);
            stat_add(helper, cstats::Saves);
        } else {
            if (p->life != player::Life::Dead) return;
            player::defibrillate(*p);
            stat_add(helper, cstats::DefibsUsed);
        }
        LOGI("net game: %s helped %s (%d)", helper, target, static_cast<int>(kind));
    };
    net_hooks.go_off = [&](const items::Kind* k, const float at[3]) { prop_goes_off(k, at); };
    net_hooks.shoot_item = [&](int pk) {
        // The host's own handling of a shot explosive (see the bullet trace below).
        const items::Kind* pkk = pickups.kind(pk);
        float at[3];
        if (pkk && pkk->cls == "weapon_oxygentank") {
            bool whining = false;
            for (const Whine& w : whines) whining |= w.item == pk;
            if (!whining && pickups.position(pk, ents, at)) {
                whines.push_back({pk, 2.f});
                play_at("OxygenTank.Whine", -1, at);
                chars.set_lure(at);
                chars.hear_lure(at, 750.f);
            }
        } else if (pkk) {
            pickups.destroy(pk, ents, at);
            prop_goes_off(pkk, at);
        }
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
    net_hooks.took = [&](const net::NetItem& got, const items::Kind* k) {
        stash();
        if (got.box == Pickups::kLaserBox) {  // v0.62.8
            take_laser();
            return;
        }
        if (got.box) {
            items::Held& p = inv.slot(items::kPrimary);
            if (p.kind && p.kind->gun.clip_size > 0) {
                p.state.upgrade = got.box;
                p.state.upgrade_left = p.kind->gun.clip_size;
                if (inv.active() == items::kPrimary) {
                    wstate.upgrade = got.box;
                    wstate.upgrade_left = p.state.upgrade_left;
                }
            }
            play_at("BaseCombatCharacter.AmmoPickup", kSndPlayer, nullptr);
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
        play_at("Player.PickupWeapon", kSndPlayer, nullptr);
        if (inv.active() != was || k->slot == inv.active()) equip();
        LOGI("pickup: %s (the host's)", k->cls.c_str());
    };
    net_hooks.speak = [&](const char* who, const char* sound) {
        float at[3];
        if (net_bot_pos(who, at)) play_at(sound, -1, at);
    };
    net_hooks.feed = [&](int cls, const char* by) {
        const special::Class c = static_cast<special::Class>(cls);
        if (cls >= 0 && cls < special::kClassCount && *special::killed_token(c))
            game_feed.notice(special::killed_token(c), demo::survivor_shown_name(by), nullptr, true);
    };
    net_hooks.gunfire = [&](const char* who, const items::Kind* k, const float at[3]) {
        ents.note_gunfire(at);  // v0.62.8 (a client's does nothing)
        for (int b = 0; gun_count && b < bots.count(); ++b)  // v0.62.8 on a mounted gun
            if (strcasecmp(bots.name(b), who) == 0 && bots.action(b) == net::BodyAction::MountedGun) {
                const int g = mgun::nearest(mguns, gun_count, bots.body(b).mv.pos);
                if (g < 0) break;
                play_at(mguns[g].minigun ? "Minigun.Fire" : "50cal.Fire", -1, at);
                particles::ControlPoint mcp;
                if (fx_ok && prop_anims.attachment(mguns[g].entity, "muzzle_flash", ents, mcp.pos, mcp.axis))
                    fx.start(mguns[g].minigun ? "weapon_muzzle_flash_minigun" : "weapon_muzzle_flash_50cal", mcp);
                return;
            }
        play_at(k && !k->snd_shot.empty() ? k->snd_shot.c_str() : "Pistol.Fire", -1, at);
    };
    for (;;) {
        {
            // v0.56.0: the mode's rules from the convars (a script may have changed one).
            const bool sg = mode_rules.survivor_glows_disabled, fg = mode_rules.far_glows_disabled;
            mode_rules.read();
            pl.witch_always_kills = mode_rules.witch_always_kills;
            if (sg != mode_rules.survivor_glows_disabled || fg != mode_rules.far_glows_disabled)
                instructor.set_disabled_groups(mode_rules.survivor_glows_disabled, mode_rules.far_glows_disabled);
        }
        const int gb_cfg = gb.active() ? gb.config() : -1;  // breakdown configuration this frame
        const bool pcap_frame = pcap.active();  // 0.55.6: frozen capture frames aren't GPU samples
        const bool gpu_sample = gb_cfg >= 0 || frames % kGpuSampleEvery == 0 || time_gpu_next;
        time_gpu_next = false;
        if (gpu_sample) glFinish();  // nothing of the previous frame still on the GPU
        const uint64_t t = plat::now_us();
        static FrameLaps laps;
        static char laps_text[256] = "";
        static LapWindow lap_window;  // v0.54
        laps.start();
        const float dt_ms = stats.tick(t);
        if (stats.reports() != last_report && stats.reports() % 10 == 0) {
            last_report = stats.reports();
            const Clocks clk = Clocks::now();
            LOGI("perf: %.1f fps, avg %.2f ms, min %.2f, max %.2f, cpu %.2f ms (move %.3f ms) | %u/%u chunks (pvs %s: %u culled, cluster %d), props %u/%u (%u pvs culled, %u fading, %u faded out; %u draws, %u tris), %u draws, %u tris, "
                 "%u binds, %u prog | gpu %.2f ms avg, %.2f max (%d samples) | clocks %d/%d/%d/%d | infected %d (calm %d wander %d chase %d attack %d lost %d) %u tris ai %.2f pose %.2f (%d in view, %d pvs culled, %d threads) draw %.2f, "
                 "events %u footsteps %u | %s%s pos (%.0f %.0f %.0f) yaw %.0f pitch %.0f ground %d | %s%s, %s, overlay %s, vsync %s",
                 stats.fps(), stats.avg_ms(), stats.min_ms(), stats.max_ms(), cpu_ms, move_ms, ds.chunks_drawn, ds.chunks_total,
                 world.tweaks().pvs ? "on" : "off", ds.chunks_pvs_culled, ds.view_cluster, ds.props_drawn, ds.props_total, ds.props_pvs_culled,
                 ds.props_fading, ds.props_faded_out, ds.prop_draws, ds.prop_triangles,
                 ds.draws, ds.triangles, ds.texture_binds, ds.program_switches, gpu_n ? gpu_sum / gpu_n : 0.f, gpu_max, gpu_n, clk.cpu, clk.bus, clk.gpu, clk.xbar, chars.stats().agents, chars.calm(), chars.stats().by_state[1],
                 chars.chasing(), chars.stats().by_state[7], chars.stats().by_state[8], cs.triangles, chars.stats().behaviour_ms,
                 chars.stats().pose_ms, chars.stats().posed, chars.stats().pvs_culled, chars.stats().pose_threads, chars_ms, chars.stats().events, chars.stats().footsteps, walk ? "walk" : "fly", clips ? "+clips" : "", cam.pos.x, cam.pos.y, cam.pos.z,
                 cam.yaw_deg, cam.pitch_deg, walk && player.on_ground, render::shade_mode_name(shade),
                 world.tweaks().fog ? "" : " NOFOG", render::tex_filter_name(textures.filter()), full_overlay ? "full" : "compact", vsync ? "on" : "off");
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
            // The background log writer's slowest calls since the last perf line.
            // v0.49: the thread and memory diagnostics cost 10-19 ms on the Vita (c1m1 logs),
            // so they run every sixth report (30 s), not every 5 s. No mallinfo() (it walks the
            // whole heap).
            if (stats.reports() % 60 == 0) {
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
                char sec[640];
                lap_window.format(sec, sizeof sec);
                LOGI("cpu sections over %u frames (avg/max ms):%s", lap_window.frames, sec);
                if (bots_ok && lap_window.frames) {  // v0.54.2: the bots section, by phase
                    double ph[SurvivorBots::kPhaseCount];
                    bots.take_phase_ms(ph);
                    size_t at = 0;
                    sec[0] = 0;
                    for (int k = 0; k < SurvivorBots::kPhaseCount && at + 24 < sizeof sec; ++k)
                        at += static_cast<size_t>(snprintf(sec + at, sizeof sec - at, " %s %.2f", SurvivorBots::phase_name(k), ph[k] / lap_window.frames));
                    const double work = bots.take_pose_work_ms() / lap_window.frames;  // v0.54.4
                    LOGI("bots by phase (avg ms per frame):%s posework %.2f", sec, work);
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
                        LOGI("world parts over %u frames, GPU busy at the start (avg/max ms):%s; total %.2f; %u prop instances looked at a frame",
                             busy.frames, sec, total / busy.frames, busy.props_visited / busy.frames);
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
                    LOGI("pixel visibility: %u sets now (peak %u); a frame: %.1f proxies drawn, %.1f traced (no query free), %.1f reads not back; end of view %.3f ms avg, %.2f max",
                         ps.sets, ps.sets_peak, static_cast<double>(ps.issued) / lap_window.frames, static_cast<double>(ps.no_query) / lap_window.frames,
                         static_cast<double>(ps.not_ready) / lap_window.frames, ps.end_view_ms / lap_window.frames, ps.end_view_ms_max);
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
        if (benching) {
            // dt_ms is the previous frame's duration; the first `warmup` frames are discarded.
            if (b_frame > bs.warmup) b_res.add(dt_ms, cpu_ms, world_ms, overlay_ms);
            if (++b_frame > bs.warmup + bs.measured) {
                const bench::View& v = bs.views[b_view];
                LOGI("bench | %-20s view %2d | %-10s | avg %6.2f ms  min %6.2f  max %6.2f | cpu %5.2f  world %5.2f  overlay %5.2f | %u chunks %u draws "
                     "%u tris %u binds %u prog",
                     v.map, b_view, bs.configs[b_cfg].name, b_res.avg(), b_res.min_ms, b_res.max_ms, b_res.avg_cpu(),
                     b_res.avg_world(), b_res.avg_overlay(), ds.chunks_drawn, ds.draws, ds.triangles, ds.texture_binds, ds.program_switches);
                if (++b_cfg == bs.config_count) { b_cfg = 0; ++b_view; }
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
        const bool start_select = (in.held & SCE_CTRL_START) && (in.held & SCE_CTRL_SELECT);
        if (start_select) {
            LOGI("exit requested (START+SELECT) after %llu frames", static_cast<unsigned long long>(frames));
            break;
        }
        // v0.59.0: the menus' multiplayer (app/multiplayer.h) and the on-screen keyboard.
        static bool s_mp_named = false;
        if (!s_mp_named) {
            s_mp_named = true;
            // The build both ends must share: kVersion's "a.b.c" as a*10000 + b*100 + c.
            int va = 0, vb = 0, vc = 0;
            sscanf(kVersion, "%d.%d.%d", &va, &vb, &vc);
            s_mp.set_identity(static_cast<uint32_t>(va * 10000 + vb * 100 + vc), plat::user_name());
        }
        const double mp_now = static_cast<double>(plat::now_us()) / 1e6;
        if (plat::text_input_active()) {
            std::string typed;
            const int r = plat::text_input_poll(&typed);
            if (r == 1) {
                ui.lobby = menu::LobbyView();
                if (s_mp.join_address(typed.c_str(), mp_now)) ui.open_lobby();
                else ui.notify();
            }
            in = plat::InputState();  // the dialog has the pad
        }
        laps.lap("menus");  // v0.62.6 (was part of pre-ents)
        if (s_mp.active()) s_mp.update(mp_now, &ui);
        {  // v0.61.0 a client: the host started the game (its map comes as a game message)
            net::Start st;
            int c = 0;
            if (s_mp.take_start(&st, &c)) {
                s_net_character = c;
                s_net_mode = st.mode;  // v0.62.1 the host's mode, for its maps
                s_net.begin_client(s_mp.client_session(), net_hooks);
                ents.set_follower(true);
                chars.set_puppet(true);
                pickups.set_follower(true);
            }
        }
        if (s_net.active()) {  // v0.61.0 the game's messages, in and out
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
                nw.self_name = survivor_name.c_str();
                nw.who = survivor_set == 1 ? kWhoL4D1 : kWhoL4D2;
                nw.pickups = pickups_ok ? &pickups : nullptr;
                nw.data_dir = kDataDir;
                nw.self_action = self_action;
                nw.self_laser = wstate.laser && inv.active() == items::kPrimary;
                nw.chapter = [&](const char* who, int32_t out[net::kNetChapterStats]) {  // v0.62.8
                    static_assert(net::kNetChapterStats == ends::kChapterStats, "the panel's numbers");
                    for (int r = -1; r < bots.count(); ++r)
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
        {  // v0.62.8 the players' PSN names, shown for their survivors
            const char* const* who = survivor_set == 1 ? kWhoL4D1 : kWhoL4D2;
            for (int c = 0; c < 4; ++c) demo::set_player_name(c, who[c], s_net.active() ? s_mp.name_of(c) : "");
        }
        laps.lap("net");  // v0.62.6 the multiplayer's messages, in and out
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
            const menu::Action act = ui.update(mi, dt_ms > 0 && dt_ms < 100 ? dt_ms / 1000.f : 1.f / 60.f);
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
                pl.damage_taken = 0;
                for (int b = 0; b < bots.count(); ++b) bots.body(b).damage_taken = 0;
                apply_mode(ui.game_mode());  // v0.56.0
                enter_map(mname);
                if (!map.ok) ui.open(menu::Screen::Main);
            }
            if (act == menu::Action::ExitToMain) {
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
            // v0.59.0 multiplayer.
            switch (act) {
                case menu::Action::Browse: s_mp.browse(ui.browse_access(), mp_now); break;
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
                    if (!plat::text_input_open("Join by address (IP or IP:port)", "", 21, plat::TextInputType::Url)) ui.notify();
                    break;
                case menu::Action::LobbyChanged: s_mp.set_info(ui.character(), ui.ready()); break;
                case menu::Action::LobbyStart: {
                    // v0.61.0 the host starts the lobby's game.
                    net::Start st;
                    int hc = 0;
                    if (!s_mp.start_game(mp_now, &st, &hc)) {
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
                case menu::Action::LeaveLobby: s_mp.leave(mp_now); break;
                default: break;
            }
            in = plat::InputState();
        } else if (map.ok && (in.pressed & SCE_CTRL_START) && !(in.held & SCE_CTRL_SELECT) && !benching) {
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
        if (map.ok && s_net.self_held()) in = plat::InputState();
        // v0.51.6 [Bin] engine.dll's main menu music: "*#music/l4d2/l4d2_c%d_pc.mp3", where %d is
        // the menu background's number, 1..5 (the -background option, else a number taken from
        // the clock, mod 5, plus 1; chosen once). [Ours] it plays the same track's .wav (the
        // console files beside it, l4d2_c%d.wav), as our bank holds no MP3; once, not looped.
        // A map starting fades it out.
        {
            static int menu_bg = 0;
            static int menu_music = -1;
            static bool menu_music_done = false;
            if (!menu_bg) menu_bg = plat::menu_background_number();  // v0.59.2: the video's number too
            if (map.ok) {
                if (menu_music >= 0) sounds.stop(menu_music, 1.5f);
                menu_music = -1;
                menu_music_done = false;
            } else if (snd_ok && ui.screen() == menu::Screen::Main && menu_music < 0 && !menu_music_done) {
                char mw[48];
                snprintf(mw, sizeof mw, "music/l4d2/l4d2_c%d.wav", menu_bg);
                const int id = play_at(mw, -1, nullptr);
                menu_music = id > 0 ? id : -1;
                menu_music_done = true;
                LOGI("menu: music %s (%s)", mw, id > 0 ? "playing" : "not in the sound bank");
            }
        }
        // v0.62.8: a joined player goes on when the host says so (its Map message; before, both
        // the wait and the message loaded the map).
        if (!transition_map.empty() && (!map.ok || (transition_t >= kTransitionFade && !(s_net.client() && transition_map[0] != '*')))) {
            const std::string next = transition_map;
            transition_map.clear();
            if (map.ok) {
                int idx = -1;
                for (int i = 0; i < maps.count; ++i)
                    if (strcasecmp(maps.names[i], next.c_str()) == 0) idx = i;
                // v0.47: [Obs] the team keeps its weapons, items and health into the next
                // chapter. [Ours] a carried prop stays behind; temporary health is not kept; a
                // survivor down or dead at the end starts the chapter afresh.
                const bool keep_alive = pl.life == player::Life::Alive && idx >= 0;
                const float keep_health = pl.health;
                const int keep_incaps = pl.incap_count;
                if (idx >= 0) transition_load_begin();  // v0.62.8
                stash();
                items::Inventory keep_inv = inv;
                keep_inv.slot(items::kCarried) = items::Held();
                SurvivorBots::Carried keep_bots[SurvivorBots::kMax];
                const int keep_n = bots.carry(keep_bots, SurvivorBots::kMax);
                leave_map();
                if (idx >= 0) {
                    map_idx = idx;
                    enter_map(maps.names[idx]);
                } else {
                    LOGI("next map %s is not on the memory card", next.c_str());
                }
                transition_load_end();
                if (map.ok && keep_alive) {
                    inv = keep_inv;
                    if (!inv.slot(inv.active()).kind) {
                        items::Held none;
                        inv.select(items::kSecondary, &none);
                    }
                    pl.health = keep_health;
                    pl.incap_count = keep_incaps;
                    equip();
                    bots.restore(keep_bots, keep_n);
                    LOGI("chapter: the team's weapons, items and health carried over");
                }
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
            if (snd_ok) sounds.update();
            menu::draw(ui, ui_strings, ui_art, kScreenW, kScreenH, false);
            // v0.59.0: the keyboard; v0.59.2: the ad hoc link's dialog.
            vglSwapBuffers(plat::text_input_active() || net::adhoc_dialog_active() ? GL_TRUE : GL_FALSE);
            ++frames;
            continue;
        }
        if ((in.released & SCE_CTRL_SELECT) && !(in.held & SCE_CTRL_START)) {
            if (!select_chord) full_overlay = !full_overlay;
            select_chord = false;
        }
        if ((in.pressed & SCE_CTRL_DOWN) && (in.held & SCE_CTRL_SELECT)) {  // task 16b-2: PVS on/off (A/B)
            select_chord = true;
            world.tweaks().pvs = !world.tweaks().pvs;
            LOGI("pvs -> %s", world.tweaks().pvs ? "on" : "off");
        } else if ((in.pressed & SCE_CTRL_RIGHT) && (in.held & SCE_CTRL_SELECT)) {  // TEXTURED, TEXTURED without fog, MATERIAL, NORMALS, CHUNKS (d-pad down crouches now)
            select_chord = true;
            bool& fog = world.tweaks().fog;
            if (shade == render::ShadeMode::Textured && fog) fog = false;
            else {
                fog = true;
                shade = static_cast<render::ShadeMode>((static_cast<int>(shade) + 1) % static_cast<int>(render::ShadeMode::Count));
            }
            LOGI("shade -> %s%s", render::shade_mode_name(shade), shade == render::ShadeMode::Textured && !fog ? " (no fog)" : "");
        }
        // CIRCLE: use while walking and alive; respawn when dead or flying. SELECT+CIRCLE: respawn.
        bool use_pressed = false;
        // v0.61.0 together: only the host starts the round over (its players load it again); a
        // client's survivor is the host's to bring back.
        auto round_again = [&]() {
            if (s_net.client()) return;
            s_round_seed = static_cast<uint32_t>(plat::now_us()) | 1u;
            if (s_net.host() && map.ok && map_idx >= 0 && map_idx < maps.count)
                s_net.host_map(maps.names[map_idx], false, s_round_seed, static_cast<double>(plat::now_us()) / 1e6);
            respawn();
        };
        if ((in.pressed & SCE_CTRL_CIRCLE) && (in.held & SCE_CTRL_SELECT)) {
            select_chord = true;
            round_again();
        } else if (in.pressed & SCE_CTRL_CIRCLE) {
            if (walk && pl.life != player::Life::Dead) use_pressed = true;
            else round_again();
        }
        if (walk && map.ok && (in.pressed & SCE_CTRL_SQUARE) && (in.held & SCE_CTRL_SELECT)) {
            select_chord = true;
            const int made = chars.spawn_group(collision, player.pos, cam.yaw_deg, 4);
            LOGI("infected: spawned %d, %d total", made, chars.count());
        }
        if ((in.pressed & SCE_CTRL_RTRIGGER) && (in.held & SCE_CTRL_SELECT) && !gb.active()) {
            select_chord = true;
            gb.start();
            LOGI("gpu breakdown: started (%d frames)", GpuBreakdown::kConfigs * GpuBreakdown::kRounds);
        }
        // 0.55.6: SELECT+TRIANGLE: the particle precision before/after capture (ParticleCapture).
        if ((in.pressed & SCE_CTRL_TRIANGLE) && (in.held & SCE_CTRL_SELECT)) {
            select_chord = true;
            if (!map.ok || ui.active() || pcap.active() || gb.active()) {
                LOGI("particle capture: only in a map, unpaused, with nothing else measuring");
            } else if (!fx_renderer.prepare_capture()) {
                LOGI("particle capture: the float and half-precision particle programs aren't both available");
            } else {
                pcap.start(fx_renderer.half_inputs());
            }
        }
        if (pcap.active() && !map.ok) fx_renderer.set_half_inputs(pcap.finish() == 1);  // the map went away
        if (pcap.active() && pcap.step >= 1) fx_renderer.set_half_inputs(pcap.half_this_frame());
        if (walk && (in.pressed & SCE_CTRL_CROSS) && (in.held & SCE_CTRL_SELECT)) {
            select_chord = true;
            chars.clear();
            LOGI("infected: cleared");
        }
        if (walk && (in.pressed & SCE_CTRL_LEFT) && (in.held & SCE_CTRL_SELECT)) {  // director / basic spawner
            select_chord = true;
            use_director = !use_director;
            slow_for_s = 0;
            LOGI("infected spawning -> %s", use_director ? "director" : "basic");
        }
        if ((in.pressed & SCE_CTRL_TRIANGLE) && !(in.held & SCE_CTRL_SELECT)) {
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
        if (walk && (in.pressed & SCE_CTRL_LTRIGGER) && (in.held & SCE_CTRL_SELECT)) {
            select_chord = true;
            clips = !clips;
            pl.mp.mask = clips ? vmapfmt::MASK_PLAYERSOLID : (vmapfmt::MASK_PLAYERSOLID & ~vmapfmt::CONTENTS_PLAYERCLIP);
            LOGI("player clips -> %s", clips ? "on" : "off");
        }
        // v0.51.1: D-pad up is the flashlight ([Ours] the Vita's button for the game's
        // impulse 100); SELECT + up switches vsync (before: up alone).
        if (walk && map.ok && !ui.active() && (in.pressed & SCE_CTRL_UP) && !(in.held & SCE_CTRL_SELECT) && pl.life != player::Life::Dead) {
            flashlight_on = !flashlight_on;
            play_at(flashlight_on ? "Player.FlashlightOn" : "Player.FlashlightOff", kSndPlayer, nullptr);  // [Data]
            LOGI("flashlight -> %s", flashlight_on ? "on" : "off");
        }
        if ((in.pressed & SCE_CTRL_UP) && (in.held & SCE_CTRL_SELECT)) {
            vsync = !vsync;
            vglWaitVblankStart(vsync ? GL_TRUE : GL_FALSE);
            LOGI("vsync -> %s", vsync ? "on" : "off");
        }

        // Paused: the world stands still (single player pauses [Ours]: no other players).
        // 0.55.6: a particle capture freezes the game as the pause menu does.
        // v0.62.0 together, the game goes on under the pause menu (as online in the game).
        const bool paused = (ui.active() && !(s_net.active() && map.ok)) || pcap.active();
        const float real_dt = paused ? 0.f : dt_ms > 0 && dt_ms < 100 ? dt_ms / 1000.f : 1.f / 60.f;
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
            pin.look_x = in.rx;
            pin.look_y = in.ry;
            pin.jump = (in.pressed & SCE_CTRL_CROSS) && !(in.held & SCE_CTRL_SELECT);
            if (intro.held || intro.active() || escape_held) {  // v0.47: held in place for the intro (v0.60.0 and the escape)
                pin.forward = pin.right = pin.look_x = pin.look_y = 0;
                pin.jump = false;
            }
            pin.duck = (in.held & SCE_CTRL_DOWN) && !(in.held & SCE_CTRL_SELECT);  // crouch: hold d-pad down
            {  // v0.53.5 [SDK] trigger_auto_crouch: inside one, the survivor ducks
                const float probe[3] = {player.pos[0], player.pos[1], player.pos[2] + 1.f};
                if (collision.in_trigger(probe, 1)) pin.duck = true;
            }
            pin.ladders = ladders.empty() ? nullptr : ladders.data();
            pin.ladder_count = static_cast<int>(ladders.size());
            const player::Life before = pl.life;
            // Task 24: the map's entities first (they move the platform the player stands on).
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
                // v0.50.1: the bots and the infected, for the end saferoom's rule.
                static float team_feet[8 * 3];
                static float inf_feet[256 * 3];
                pv.team_count = 0;
                for (int b = 0; b < bots.count() && pv.team_count < 8; ++b) {
                    const player::Player& bp = bots.body(b);
                    if (bp.life == player::Life::Dead) continue;
                    memcpy(team_feet + pv.team_count * 3, bp.mv.pos, 3 * sizeof(float));
                    ++pv.team_count;
                }
                pv.team = team_feet;
                pv.infected_count = chars.living_feet(inf_feet, 256);
                pv.infected = inf_feet;
                {
                    // v0.62.8 [Bin] logic_director_query counts the survivors on their feet.
                    float hp = pl.life == player::Life::Alive ? static_cast<float>(pl.health) : 0.f;
                    for (int b = 0; b < bots.count(); ++b)
                        if (bots.body(b).life == player::Life::Alive) hp += static_cast<float>(bots.body(b).health);
                    ents.set_team_health(hp);
                }
                // v0.44: a weapon or item aimed at within reach is taken before anything else is used.
                if (use_pressed && pickups_ok && pickups.count() && s_net.client()) {
                    // v0.62.0 together: the host decides who gets it (the answer: net_hooks.took).
                    const int t = pickups.target(collision, ents, pv.eye, pv.fwd);
                    if (t >= 0) {
                        use_pressed = false;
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
                                snprintf(rq.cls, sizeof rq.cls, "%s", cur.kind->wire().c_str());
                                rq.clip = static_cast<int16_t>(cur.state.clip < -1 ? -1 : cur.state.clip > 1000 ? 1000 : cur.state.clip);
                                rq.reserve = static_cast<int16_t>(cur.state.reserve < -2 ? -2 : cur.state.reserve > 2000 ? 2000 : cur.state.reserve);
                            }
                        }
                        if (pickups.box_type(t) == Pickups::kLaserBox) {
                            const items::Held& p = inv.slot(items::kPrimary);
                            wants = p.kind && !p.state.laser && !(inv.active() == items::kPrimary && wstate.laser);
                        }
                        if (wants) s_net.client_item_req(rq);
                    }
                }
                if (use_pressed && pickups_ok && pickups.count() && !s_net.client()) {
                    const int t = pickups.target(collision, ents, pv.eye, pv.fwd);
                    if (t >= 0) {
                        use_pressed = false;
                        stash();
                        const int was = inv.active();
                        const items::Kind* tk = pickups.kind(t);
                        const bool ammo = pickups.is_ammo(t);
                        const bool ammo_only = tk && tk->slot == items::kPrimary && inv.slot(items::kPrimary).kind == tk;  // v0.62.8
                        if (pickups.box_type(t) == Pickups::kLaserBox) {
                            take_laser();
                        } else if (const int bt = pickups.box_type(t)) {
                            // [Obs] a deployed upgrade box: the primary's next clip's worth of special rounds.
                            items::Held& p = inv.slot(items::kPrimary);
                            if (p.kind && p.kind->gun.clip_size > 0) {
                                p.state.upgrade = bt;
                                p.state.upgrade_left = p.kind->gun.clip_size;
                                if (inv.active() == items::kPrimary) {
                                    wstate.upgrade = bt;
                                    wstate.upgrade_left = p.state.upgrade_left;
                                }
                                pickups.box_used(t);
                                play_at("BaseCombatCharacter.AmmoPickup", kSndPlayer, nullptr);
                                LOGI("upgrade: %s rounds x%d", bt == 1 ? "incendiary" : "explosive", p.state.upgrade_left);
                            }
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
                    }
                }
                // v0.62.8 a mounted gun: taken, or let go.
                if (use_pressed && gun_count) {
                    const int g = mounted >= 0 ? mounted : pl.life == player::Life::Alive ? mgun::find(mguns, gun_count, pv.eye, pv.fwd) : -1;
                    bool taken = false;
                    for (int b = 0; g >= 0 && mounted < 0 && b < bots.count(); ++b)
                        taken |= bots.action(b) == net::BodyAction::MountedGun && mgun::nearest(mguns, gun_count, bots.body(b).mv.pos) == g;
                    if (g >= 0 && !taken) {
                        use_pressed = false;
                        mounted = mounted >= 0 ? -1 : g;
                        mounted_for = 0;
                        LOGI("mounted gun: %s", mounted >= 0 ? "taken" : "let go");
                    }
                }
                pv.use = use_pressed;
                pv.ground_model = pl.mv.on_ground ? pl.mv.ground_model : -1;
                ent::Effects fx;
                laps.lap("pre-ents");
                ents.update(dt, pv, &fx);
                if (s_net.client()) s_net.client_use(ents.take_follower_use());  // v0.61.0 the host does it
                laps.lap("ents");
                {
                    static std::vector<float> nav_boxes;  // v0.62.8
                    if (ents.take_nav_blockers(&nav_boxes) && map.nav.ok()) {
                        map.nav.set_blockers(nav_boxes);
                        LOGI("nav: %u blockers closed", static_cast<unsigned>(nav_boxes.size() / 6));
                    }
                }
                run_director_commands();
                run_view_commands();
                run_talk(dt);
                scripts.set_time(ents.now());  // v0.52: RunScriptCode / RunScriptFile / CallScriptFunction
                scripts.set_frame_time(dt);
                scripts.run_entity_commands();
                // v0.56.1: weapon spawns the scripts made (c14m2's gas cans) become pickups.
                for (int se : ents.take_runtime_spawned())
                    if (pickups_ok && map.ok) pickups.add_runtime(ents, catalog, se, kDataDir, render::TexFilter::Bilinear);
                // v0.53.4: the player has joined once the map's first script work ran
                // (mapspawn's RunScriptFile of the map fixes): player_connect_full.
                if (s_connect_pending && kUseGameScripts && scripts.ready()) {
                    s_connect_pending = false;
                    s_blockers = 0;
                    scripts.fire_event("player_connect_full", "{ userid = 1 }");
                    if (s_blockers) LOGI("script: %d clips from the map fixes", s_blockers);
                }
                laps.lap("talk");
                prop_anims.update(dt, ents);
                laps.lap("prop anims");
                for (int a = 0; a < 3; ++a) pl.mv.pos[a] += fx.carry[a];
                // v0.50.1: a bot standing on a moving brush (an elevator, a lift) rides it too.
                for (int b = 0; b < bots.count(); ++b) {
                    player::Player& bp = bots.body(b);
                    if (bp.life == player::Life::Dead || bp.mv.ground_model < 0) continue;
                    float d[3];
                    ents.model_carry(bp.mv.ground_model, bp.mv.pos, d);
                    for (int a = 0; a < 3; ++a) bp.mv.pos[a] += d[a];
                }
                if (transition_map.empty()) {
                    transition_map = ents.take_level_change();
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
                            if (snd_ok) sounds.music("Event.SafeRoom");
                        }
                    }
                }
                // trigger_push: at least the push speed along its direction (its base velocity). [Ours]
                const float pl2 = fx.push[0] * fx.push[0] + fx.push[1] * fx.push[1] + fx.push[2] * fx.push[2];
                if (pl2 > 0) {
                    const float plen = sqrtf(pl2);
                    const float along = (pl.mv.vel[0] * fx.push[0] + pl.mv.vel[1] * fx.push[1] + pl.mv.vel[2] * fx.push[2]) / plen;
                    if (along < plen)
                        for (int a = 0; a < 3; ++a) pl.mv.vel[a] += fx.push[a] / plen * (plen - along);
                    if (fx.push[2] > 0) pl.mv.on_ground = false;
                }
                if (fx.damage > 0 && pl.life != player::Life::Dead) {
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
                instr::View iv;
                iv.present = true;
                memcpy(iv.eye, pv.eye, sizeof iv.eye);
                memcpy(iv.fwd, pv.fwd, sizeof iv.fwd);
                memcpy(iv.feet, pv.feet, sizeof iv.feet);
                iv.health = pl.health;
                iv.use_target = fx.use_target;
                run_instructor(dt, iv);
                laps.lap("instructor");
            }
            const uint64_t tm = plat::now_us();
            const float vel_before[3] = {pl.mv.vel[0], pl.mv.vel[1], pl.mv.vel[2]};
            const bool ground_before = pl.mv.on_ground;
            // v0.50: held by a special: no control of the legs; the special moves them.
            demo::InfectedCrowd::PinInfo held;
            const bool pinned_now = walk && chars.pin_of(-1, &held);
            third_person = pinned_now && pl.life != player::Life::Dead;
            // v0.62.8 [Obs] healing yourself, pouring gas and delivering the cola show your survivor
            // in third person; the others see the same action.
            self_action = net::BodyAction::None;
            if (walk && !pinned_now && pl.life == player::Life::Alive) {
                const items::Kind* ck = inv.current().kind;
                if (heal_who == -1) self_action = net::BodyAction::HealSelf;
                else if (heal_who >= 0) self_action = net::BodyAction::HealFriend;
                else if (item_target >= 0 && ck && ck->slot == items::kCarried)
                    self_action = ck->cls == "weapon_gascan" ? net::BodyAction::PourGas : net::BodyAction::PlaceCola;
                else if (s_reviving) self_action = net::BodyAction::Revive;
            }
            if (mounted >= 0 && (pinned_now || !walk || pl.life != player::Life::Alive || heal_who != -2)) mounted = -1;
            float mount_push[2];
            if (mounted >= 0 && chars.staggered(-1, mount_push)) mounted = -1;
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
                }
            }
            const bool action_view = self_action == net::BodyAction::HealSelf || self_action == net::BodyAction::PourGas ||
                                     self_action == net::BodyAction::PlaceCola;
            if (third_person) SurvivorBots::held_activity(held.pin, held.speed > 0, pl.mv.on_ground, self_act, sizeof self_act);
            else if (action_view) {
                third_person = true;
                snprintf(self_act, sizeof self_act, "%s", SurvivorBots::action_activity(self_action));
            }
            else self_act[0] = 0;  // v0.52: the intro draws you with your own movement's activity
            // v0.50 [Obs] healing holds the healer still, and the one being healed.
            const bool being_healed = walk && bots_ok && bots.healing_player(nullptr) >= 0;
            float stagger_vel[2];
            const bool staggered_now = walk && !pinned_now && chars.staggered(-1, stagger_vel);  // v0.50
            if (pinned_now || heal_who != -2 || being_healed || staggered_now) {
                pin.forward = pin.right = 0;
                pin.jump = false;
                if (pinned_now) pin.duck = false;
            }
            if (staggered_now && pl.life == player::Life::Alive) {
                pl.mv.vel[0] = stagger_vel[0];
                pl.mv.vel[1] = stagger_vel[1];
            }
            // v0.62.8 [Bin] past the other players; the bots never push you.
            if (walk && bots_ok && !pinned_now && heal_who == -2 && !being_healed && !staggered_now) {
                player::Mate mates[8];
                player::avoid_teammates(pl, false, mates, bots.mates(-1, nullptr, mates, 8), collision, &pin);
            }
            player::update(pl, pin, dt, collision);
            if (mounted >= 0) mgun::aim(mguns[mounted], &pl.yaw, &pl.pitch);  // the view stays in its arc
            if (pinned_now) {
                float to[3];
                memcpy(to, pl.mv.pos, sizeof to);
                using P = infected::Pin;
                if (held.pin == P::Tongue || held.pin == P::Ride) {
                    to[0] += held.dir[0] * held.speed * dt;
                    to[1] += held.dir[1] * held.speed * dt;
                } else if (held.pin == P::Carry || held.pin == P::Pound) {
                    to[0] = held.at[0];
                    to[1] = held.at[1];
                }
                coll::Trace tr;
                float hmax[3] = {pl.mp.hull_maxs[0], pl.mp.hull_maxs[1], move::hull_height(pl.mv, pl.mp)};
                collision.trace(pl.mv.pos, to, pl.mp.hull_mins, hmax, pl.mp.mask, &tr);
                if (!tr.start_solid) memcpy(pl.mv.pos, tr.end, sizeof tr.end);
                pl.mv.vel[0] = pl.mv.vel[1] = 0;
            }
            // [Data] game_sounds_player.txt Player.JumpLand on landing; [SDK, from memory] only
            // from a fall of at least PLAYER_MIN_BOUNCE_SPEED (200 units/s).
            if (walk && !ground_before && pl.mv.on_ground && -vel_before[2] >= 200.f) {
                const float feet[3] = {pl.mv.pos[0], pl.mv.pos[1], pl.mv.pos[2]};
                play_at("Player.JumpLand", -1, feet);
            }
            move_ms = (plat::now_us() - tm) / 1000.f;
            // Task 19: running into glass: [Bin] the glass impact table, for the speed the player
            // was moving into the pane.
            if (ents.stats().entities) {
                float mn[3], mx[3];
                for (int k = 0; k < 3; ++k) {
                    mn[k] = pl.mv.pos[k] + pl.mp.hull_mins[k] - 2.f;
                    mx[k] = pl.mv.pos[k] + (k == 2 ? move::hull_height(pl.mv, pl.mp) : pl.mp.hull_maxs[k]) + 2.f;
                }
                broken += static_cast<unsigned>(ents.impact_glass(mn, mx, vel_before));
            }
            if (pl.life != before) LOGI("player: %s -> %s", player::life_name(before), player::life_name(pl.life));
            // Task 18: the pistol. [Bin]/[SDK] an incapacitated survivor still fires a pistol
            // but cannot shove; the dead do neither.
            {
                weapon::Input wi;
                const bool sel = (in.held & SCE_CTRL_SELECT) != 0;
                const bool can = pl.life != player::Life::Dead;
                // v0.44: D-pad left / right step through what is carried ([Ours] the Vita's
                // buttons for the game's weapon wheel).
                if (walk && can && !sel && mounted < 0 && (in.pressed & (SCE_CTRL_LEFT | SCE_CTRL_RIGHT)) && item_target < 0 && item_hold <= 0 && throw_left < 0 &&
                    item_use_left < 0) {
                    pin_pulled = false;
                    if (chainsaw_voice && snd_ok) sounds.stop(chainsaw_voice, 0.2f);
                    chainsaw_voice = 0;
                    const int from = inv.active() == items::kCarried ? items::kPrimary - 1 : inv.active();
                    const int to = inv.next_filled(from < 0 ? items::kCarried - 1 : from, (in.pressed & SCE_CTRL_RIGHT) ? 1 : -1);
                    stash();
                    items::Held dropped;
                    if (inv.select(to, &dropped)) {
                        if (dropped.kind && pickups_ok && s_net.client()) {  // v0.62.0 the host puts it down
                            net::NetItem rq;
                            rq.op = net::ItemOp::Drop;
                            snprintf(rq.cls, sizeof rq.cls, "%s", dropped.kind->wire().c_str());
                            memcpy(rq.pos, pl.mv.pos, sizeof rq.pos);
                            rq.vec[1] = pl.yaw;
                            s_net.client_item_req(rq);
                        } else if (dropped.kind && pickups_ok) {
                            pickups.drop(dropped, pl.mv.pos, pl.yaw, kDataDir, render::TexFilter::Bilinear);
                        }
                        equip();
                    }
                }
                const items::Kind* hk = inv.current().kind;
                const bool gun = hk && hk->gun_like() && mounted < 0;
                // v0.50: held by a special, the hands are busy too.
                wi.fire = gun && can && !sel && !pinned_now && !staggered_now && (in.held & SCE_CTRL_RTRIGGER);
                // v0.50: with the kit out, attack2 at a hurt teammate in reach heals them instead.
                int heal_friend = -1;
                if (hk && hk->cls == "weapon_first_aid_kit" && can && !sel && !pinned_now && (in.held & SCE_CTRL_LTRIGGER)) {
                    const rcam::Basis hb = rcam::basis(cam);
                    const float he[3] = {cam.pos.x, cam.pos.y, cam.pos.z}, hf[3] = {hb.fwd.x, hb.fwd.y, hb.fwd.z};
                    heal_friend = bots.in_reach(he, hf, 96.f, player::Life::Alive);  // [Bin] player_use_radius
                    if (heal_friend >= 0 && bots.body(heal_friend).health >= 100.f && heal_who != heal_friend) heal_friend = -1;
                }
                wi.shove = can && pl.life == player::Life::Alive && !sel && !pinned_now && mounted < 0 && heal_friend < 0 && (in.held & SCE_CTRL_LTRIGGER);
                wi.reload = gun && can && !sel && !pinned_now && !staggered_now && (in.pressed & SCE_CTRL_SQUARE);
                wi.in_air = !pl.mv.on_ground && pl.mv.ladder < 0;
                wi.ducking = pl.mv.ducked;
                wi.speed = sqrtf(pl.mv.vel[0] * pl.mv.vel[0] + pl.mv.vel[1] * pl.mv.vel[1]);
                weapon::update(&wstate, wscript, shove_tune, wi, dt, &wev);
                // v0.62.8 the mounted guns: yours fires, the others follow whoever holds them.
                mount_shots = 0;
                for (int g = 0; g < gun_count; ++g) {
                    const bool mine = g == mounted;
                    for (int b = 0; !mine && b < bots.count(); ++b) {
                        const player::Player& bp = bots.body(b);
                        if (bots.action(b) != net::BodyAction::MountedGun || mgun::nearest(mguns, gun_count, bp.mv.pos) != g) continue;
                        float y = bp.yaw, p = bp.pitch;
                        mgun::aim(mguns[g], &y, &p);
                    }
                    const mgun::Step st = mgun::update(mguns[g], mine && walk && !sel && (in.held & SCE_CTRL_RTRIGGER), dt);
                    const int ge = mguns[g].entity;
                    if (st.started) ents.fire_output(ge, "OnFireStart");
                    if (st.stopped) ents.fire_output(ge, "OnFireStop");
                    if (mguns[g].minigun && (st.started || st.stopped)) play_at(st.started ? "Minigun.SpinUp" : "Minigun.SpinDown", -1, mguns[g].pos);
                    if (st.overheated) LOGI("mounted gun: too hot");
                    if (mine && mguns[g].hot && (in.pressed & SCE_CTRL_RTRIGGER)) play_at("Default.ClipEmpty_Rifle", kSndPlayer, nullptr);
                    if (mine) mount_shots = st.shots;
                    prop_anims.set_aim(ge, mguns[g].aim_yaw, mguns[g].aim_pitch);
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
                const bool fire_down = walk && can && !sel && mounted < 0 && !pinned_now && !staggered_now && (in.held & SCE_CTRL_RTRIGGER);  // v0.50: not while pinned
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
                        if (fire_down && standing) {
                            if (!snd_ok || !chainsaw_voice || !sounds.playing(chainsaw_voice)) chainsaw_voice = play_at("Chainsaw.FullThrottle", kSndPlayer, nullptr);
                            chainsaw_fuel_t += dt;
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
                        if (item_clock - melee_last > 1.2f) melee_combo = 0;
                        melee_last = item_clock;
                        float hit_in = 0;
                        if (!hk->swings.empty()) {
                            const items::Kind::Swing& sw = hk->swings[static_cast<size_t>(melee_combo) % hk->swings.size()];
                            melee_combo = (melee_combo + 1) % static_cast<int>(hk->swings.size());
                            if (vm.active() && !vm.play(sw.activity.c_str())) vm.play("ACT_VM_PRIMARYATTACK");
                            hit_in = sw.start;
                        } else if (vm.active() && !vm.play("ACT_VM_PRIMARYATTACK") && !vm.play("ACT_VM_HITCENTER")) {
                            vm.play("ACT_VM_SWINGHARD");
                        }
                        melee_hit_at = item_clock + hit_in;
                    }
                    if (!chainsaw && melee_hit_at >= 0 && item_clock >= melee_hit_at && standing) {
                        melee_hit_at = -1;
                        int hits = 0;
                        chars.set_attacker(-1);
                        const int killed = chars.melee(eye_i, fwd_i, 70.f, shove_tune.cone_cos, -1.f, 4, &hits);
                        chars.set_attacker(-2);
                        if (ents.stats().entities)
                            {
                                const float reach[3] = {eye_i[0] + fwd_i[0] * 70.f, eye_i[1] + fwd_i[1] * 70.f, eye_i[2] + fwd_i[2] * 70.f};
                                ents.melee_car(eye_i, reach);  // v0.62.8
                                broken += static_cast<unsigned>(ents.damage_breakables_near(eye_i, fwd_i, 70.f, shove_tune.cone_cos, hk->damage > 0 ? hk->damage : 50.f, ent::System::kDmgMelee));
                            }
                        const std::string& snd = hits > 0 && !hk->snd_hit.empty() ? hk->snd_hit : hk->snd_miss;
                        if (!snd.empty()) play_at(snd.c_str(), kSndPlayer, nullptr);
                        if (hits) LOGI("melee: %d hit, %d killed", hits, killed);
                    }
                } else if (hk && hk->slot == items::kKit && hk->cls != "weapon_first_aid_kit") {
                    // [Bin] upgrade_pack_use_duration 1.9 s held: the box goes down in front
                    // (upgradepack_max_drop_dist 30). [Bin] defibrillator_use_duration 3 s held on a
                    // dead survivor (v0.45: a bot) within player_use_radius 96 brings them back.
                    const bool defib = hk->cls == "weapon_defibrillator";
                    if (fire_down && standing && !defib) {
                        item_hold += dt;
                        if (item_hold >= 1.9f && pickups_ok) {
                            const float yr = pl.yaw * 3.14159265f / 180.f;
                            const float at[3] = {pl.mv.pos[0] + cosf(yr) * 30.f, pl.mv.pos[1] + sinf(yr) * 30.f, pl.mv.pos[2]};
                            const int type = hk->cls == "weapon_upgradepack_incendiary" ? 1 : 2;
                            if (s_net.client()) {  // v0.62.0
                                net::NetItem rq;
                                rq.op = net::ItemOp::Deploy;
                                rq.box = static_cast<uint8_t>(type);
                                memcpy(rq.pos, at, sizeof rq.pos);
                                rq.vec[1] = pl.yaw + 180.f;
                                s_net.client_item_req(rq);
                            } else {
                                pickups.deploy_box(type, at, pl.yaw + 180.f, kDataDir, render::TexFilter::Bilinear);
                            }
                            LOGI("upgrade pack: %s box deployed", type == 1 ? "incendiary" : "explosive");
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
                            if (fire_press) LOGI("defibrillator: no dead survivor in reach");
                            item_hold = 0;
                        } else {
                            if (item_hold == 0) play_at("Defibrillator.UseStart", kSndPlayer, nullptr);
                            item_hold += dt;
                            if (item_hold >= 3.f) {
                                if (s_net.client()) s_net.client_help(net::HelpKind::Defib, bots.name(t));  // v0.62.0 the host does it
                                else player::defibrillate(bots.body(t));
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
                            const char* trail = hk->cls == "weapon_molotov" ? "weapon_molotov_thrown"
                                                : hk->cls == "weapon_pipe_bomb" ? "weapon_pipebomb_fuse" : nullptr;
                            if (trail && it >= 0) follow_fx.push_back({it, fx_at(trail, from)});
                        }
                        if (hk->cls == "weapon_molotov") play_at("Molotov.Throw", kSndPlayer, nullptr);
                        LOGI("throw: %s at %.0f units/s", hk->cls.c_str(), speed);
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
                            p.health += (100.f - p.health) * 0.8f;
                            if (p.health > 100.f) p.health = 100.f;
                            if (p.temp_health > 100.f - p.health) p.temp_health = 100.f - p.health;
                            p.incap_count = 0;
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
                        pl.temp_health += adren ? 25.f : 50.f;
                        stat_add(survivor_name.c_str(), adren ? cstats::AdrenalinesUsed : cstats::PillsUsed);  // v0.60.0
                        if (pl.health + pl.temp_health > 100.f) pl.temp_health = 100.f - pl.health;
                        if (!hk->snd_shot.empty()) play_at(hk->snd_shot.c_str(), kSndPlayer, nullptr);
                        const char* act = adren ? "ACT_VM_USE" : "ACT_VM_USE_PAINPILLS";
                        item_use_left = vm.active() && vm.play(act) ? vm.duration(act) : 0.5f;
                        LOGI("%s: temporary health %.0f", adren ? "adrenaline" : "pills", pl.temp_health);
                    }
                } else if (hk && hk->slot == items::kCarried) {
                    // A carried prop: [Data] a point_prop_use_target takes it while fire is held at it
                    // (OnUseStarted, then OnUseFinished; let go: OnUseCancelled). [Bin]
                    // cola_bottles_use_range 75, gas_can_use_duration 2 s ([Ours] both for every
                    // carried prop). [Ours] its spawnflags 1 takes gas cans, 2 the cola.
                    int t = -1;
                    // v0.51.6 [Ours] a pour under way holds while fire is held and the target
                    // stays in range; only starting one needs the aim (a device log showed the
                    // pour restarting a dozen times as the aim drifted off the nozzle).
                    if (fire_down && item_target >= 0 && ents.alive(item_target)) {
                        float p[3];
                        ents.position(item_target, p);
                        const float d[3] = {p[0] - eye_i[0], p[1] - eye_i[1], p[2] - eye_i[2]};
                        if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] <= (75.f + 32.f) * (75.f + 32.f)) t = item_target;
                    }
                    if (fire_down && t < 0) {
                        const bool cola = hk->cls == "weapon_cola_bottles";
                        for (int e : use_targets) {
                            if (!ents.alive(e)) continue;
                            const int sf = atoi(ents.value(e, "spawnflags").c_str());
                            if (sf != 0 && !(sf & (cola ? 2 : 1))) continue;
                            float p[3];
                            ents.position(e, p);
                            const float d[3] = {p[0] - eye_i[0], p[1] - eye_i[1], p[2] - eye_i[2]};
                            const float len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                            if (len > 75.f + 32.f) continue;  // [Ours] the eye is above the feet the range is from
                            if (len > 1.f && (d[0] * fwd_i[0] + d[1] * fwd_i[1] + d[2] * fwd_i[2]) / len < 0.5f) continue;
                            t = e;
                            break;
                        }
                    }
                    if (fire_press && t < 0 && !use_targets.empty()) {  // v0.51.5: why a pour did not start
                        float best = 1e9f, best_cos = 0;
                        int best_e = -1;
                        for (int e : use_targets) {
                            float p[3];
                            ents.position(e, p);
                            const float d[3] = {p[0] - eye_i[0], p[1] - eye_i[1], p[2] - eye_i[2]};
                            const float len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                            if (len < best) {
                                best = len;
                                best_e = e;
                                best_cos = len > 1.f ? (d[0] * fwd_i[0] + d[1] * fwd_i[1] + d[2] * fwd_i[2]) / len : 1.f;
                            }
                        }
                        LOGI("carry: fire with %s, nearest use target %d at %.0f units (aim cos %.2f, alive %d; needs <= 107 and >= 0.50)",
                             hk->cls.c_str(), best_e, best, best_cos, best_e >= 0 && ents.alive(best_e));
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
                            LOGI("carry: delivering to entity %d", t);
                        }
                        item_hold += dt;
                        if (item_hold >= 2.f) {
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
                        // [Obs] fire away from a target throws the prop. [Bin] the drop's target is
                        // gascan_throw_force 32 units ahead of the eye along the view. [SDK]
                        // Weapon_Drop: the weapon starts 10 units ahead of the shoot position (2D
                        // facing) and is tossed with VecCheckToss(start, target, height ratio 0.2,
                        // gravity x1); when no toss fits it just falls.
                        const float pr = pl.pitch * 3.14159265f / 180.f, yr = pl.yaw * 3.14159265f / 180.f;
                        const float dir[3] = {cosf(pr) * cosf(yr), cosf(pr) * sinf(yr), -sinf(pr)};
                        float vel[3] = {0, 0, 0}, from[3], to[3];
                        for (int k = 0; k < 3; ++k) to[k] = eye_i[k] + dir[k] * 32.f;
                        from[0] = eye_i[0] + cosf(yr) * 10.f;
                        from[1] = eye_i[1] + sinf(yr) * 10.f;
                        from[2] = eye_i[2];
                        weapon::check_toss(from, to, 0.2f, 800.f, [](void* c, const float a[3], const float b[3], float out[3]) {
                            const float zero[3] = {0, 0, 0};
                            coll::Trace t;
                            static_cast<const coll::World*>(c)->trace(a, b, zero, zero, vmapfmt::MASK_SOLID, &t);
                            memcpy(out, t.end, 12);
                            return t.fraction;
                        }, &collision, vel);
                        char act[48];
                        snprintf(act, sizeof act, "ACT_VM_THROW_GASCAN");
                        if (vm.active()) vm.play(act);
                        if (s_net.client()) {  // v0.62.0
                            net::NetItem rq;
                            rq.op = net::ItemOp::Throw;
                            snprintf(rq.cls, sizeof rq.cls, "%s", inv.current().kind ? inv.current().kind->wire().c_str() : "");
                            memcpy(rq.pos, from, sizeof rq.pos);
                            memcpy(rq.vec, vel, sizeof rq.vec);
                            s_net.client_item_req(rq);
                        } else {
                            pickups.throw_item(inv.current(), from, vel, false, kDataDir, render::TexFilter::Bilinear);
                        }
                        inv.consume();
                        equip();
                    }
                }
            }
            // v0.45: reviving a downed bot: CIRCLE held while aiming at them within [Bin]
            // player_use_radius 96, for survivor_revive_duration 5 s.
            {
                static float revive_hold = 0;
                static int revive_bot = -1;
                int t = -1;
                if (pl.life == player::Life::Alive && (in.held & SCE_CTRL_CIRCLE) && !(in.held & SCE_CTRL_SELECT)) {
                    const float yr = pl.yaw * 3.14159265f / 180.f, pr = pl.pitch * 3.14159265f / 180.f;
                    const float fwd[3] = {cosf(pr) * cosf(yr), cosf(pr) * sinf(yr), -sinf(pr)};
                    const float eye[3] = {cam.pos.x, cam.pos.y, cam.pos.z};
                    t = bots.in_reach(eye, fwd, 96.f, player::Life::Incapacitated);
                }
                if (t != revive_bot) {
                    revive_bot = t;
                    revive_hold = 0;
                    if (t >= 0) LOGI("reviving %s", bots.name(t));
                }
                s_reviving = t >= 0;
                if (t >= 0 && (revive_hold += dt) >= 5.f) {
                    if (s_net.client()) s_net.client_help(net::HelpKind::Revive, bots.name(t));  // v0.62.0 the host does it
                    else player::revive(bots.body(t));
                    LOGI("revived %s", bots.name(t));
                    { script_event("revive_success", "userid", 1, "subject", t + 2); }
                    revive_bot = -1;
                    revive_hold = 0;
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
                {
                    const float ge[3] = {cam.pos.x, cam.pos.y, cam.pos.z};
                    const rcam::Basis gb = rcam::basis(cam);
                    const float gf[3] = {gb.fwd.x, gb.fwd.y, gb.fwd.z};
                    pickups.set_far_glows(!mode_rules.far_glows_disabled);  // v0.56.0
                    pickups.glow_update(dt, ge, gf, collision, ents);  // v0.50
                }
                laps.lap("pickups");
                for (const Pickups::Event& e : pk_events) {
                    const std::string& c = e.kind ? e.kind->cls : std::string();
                    if (e.type == Pickups::Event::Beep) {
                        play_at("PipeBomb.TimerBeep", -1, e.pos);
                        // [Data] the beep's GameData Reaction "SeekAndDestroy"; [Bin] heard within
                        // z_force_attack_from_sound_range 750, the hearers go for the bomb.
                        chars.hear_lure(e.pos, 750.f);
                        fx_at("weapon_pipebomb_blinking_light", e.pos);
                    } else if (e.type == Pickups::Event::Bounce) {
                        if (c == "weapon_pipe_bomb") play_at("PipeBomb.Bounce", -1, e.pos);
                    } else if (e.type == Pickups::Event::Explode) {
                        blast(e.pos, "weapon_pipebomb", "BaseGrenade.Explode");
                    } else if (c == "weapon_grenade_launcher") {
                        launcher_blast(e.pos, e.upgrade);
                    } else if (c == "weapon_molotov") {
                        fx_at("molotov_explosion", e.pos);
                        start_fire(e.pos);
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
                for (size_t k = 0; k < follow_fx.size();) {
                    float p[3];
                    if (!fx_ok || !fx.alive(follow_fx[k].fx) || !pickups.position(follow_fx[k].item, ents, p)) {
                        if (fx_ok && follow_fx[k].fx) fx.stop(follow_fx[k].fx);
                        follow_fx[k] = follow_fx.back();
                        follow_fx.pop_back();
                        continue;
                    }
                    particles::ControlPoint cp;
                    memcpy(cp.pos, p, sizeof cp.pos);
                    fx.move(follow_fx[k].fx, cp);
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
                    pickups.destroy(whines[k].item, ents, at);
                    prop_goes_off(wk, at);
                    whines[k] = whines.back();
                    whines.pop_back();
                }
                // The pipe bomb (or whining tank) the hearers run to (hear_lure).
                float lure[3];
                if (pickups.live_pipe_bomb(lure)) chars.set_lure(lure);
                else if (!whines.empty() && pickups.position(whines[0].item, ents, lure)) chars.set_lure(lure);
                else chars.set_lure(nullptr);
                // Fires: spread, set commons alight, burn the survivor ([Bin] inferno_damage 40 a second).
                struct GroundCtx {
                    const coll::World* w;
                };
                GroundCtx gc{&collision};
                auto ground = [](void* c, const float from[3], const float to[3], float out[3]) -> bool {
                    const coll::World& w = *static_cast<GroundCtx*>(c)->w;
                    const float zero[3] = {0, 0, 0};
                    const float a[3] = {from[0], from[1], from[2] + fire::kSurfaceOffset}, b[3] = {to[0], to[1], to[2] + fire::kSurfaceOffset};
                    coll::Trace t;
                    w.trace(a, b, zero, zero, vmapfmt::MASK_SOLID, &t);
                    if (t.fraction < 1.f) return false;
                    const float d[3] = {b[0], b[1], b[2] - 96.f};
                    w.trace(b, d, zero, zero, vmapfmt::MASK_SOLID, &t);
                    if (t.fraction >= 1.f || t.normal[2] < 0.5f) return false;
                    memcpy(out, t.end, 12);
                    return true;
                };
                bool in_fire = false;
                bool bot_in_fire[8] = {};  // v0.56.1: the bots burn too
                for (int i = 0; i < 4; ++i) {
                    fire::Inferno& inf = infernos[i];
                    if (!inf.active()) continue;
                    inf.update(dt, ground, &gc);
                    int idx[fire::kMaxFlames];
                    int n = inf.take_started(idx, fire::kMaxFlames);
                    for (int k = 0; k < n; ++k) flame_fx[i][idx[k]] = fx_at("molotov_groundfire", inf.flame(idx[k]).pos);
                    n = inf.take_ended(idx, fire::kMaxFlames);
                    for (int k = 0; k < n; ++k)
                        if (flame_fx[i][idx[k]] && fx_ok) {
                            fx.stop(flame_fx[i][idx[k]]);
                            flame_fx[i][idx[k]] = 0;
                        }
                    if (!inf.active()) play_at("Inferno.FadeOut", -1, inf.origin());
                    for (int f = 0; f < fire::kMaxFlames; ++f)
                        if (inf.flame(f).alive) chars.ignite(inf.flame(f).pos, fire::kSpacing * 0.5f + 13.f, 30.f);  // [Bin] z_burning_lifetime 30
                    if (inf.burns(pl.mv.pos, 16.f)) in_fire = true;
                    for (int b = 0; bots_ok && b < bots.count() && b < 8; ++b)
                        if (inf.burns(bots.body(b).mv.pos, 16.f)) bot_in_fire[b] = true;
                }
                for (int b = 0; bots_ok && b < bots.count() && b < 8 && dt > 0; ++b) {
                    player::Player& bp = bots.body(b);
                    if (!bot_in_fire[b] || bp.life == player::Life::Dead) continue;
                    dmg::Info d;  // the same fire damage as on the player, scaled by player::take_damage
                    d.amount = fire::kDamage * dt;
                    d.type = dmg::kBurn;
                    d.attacker = dmg::Attacker::World;
                    player::take_damage(bp, d);
                }
                if (in_fire && pl.life != player::Life::Dead && dt > 0) {
                    dmg::Info d;
                    d.amount = fire::kDamage * dt;
                    d.type = dmg::kBurn;
                    d.attacker = dmg::Attacker::World;
                    player::take_damage(pl, d);
                }
                if (chars.take_ignited() > 0) {  // [Data] game_sounds_infected_common: a common catching fire
                    float bp[1][3];
                    if (chars.burning(bp, 1)) play_at("Zombie.IgniteScream", -1, bp[0]);
                }
                // v0.45: effects on the bodies: [Data] burning_character on a burning common,
                // boomer_vomit_infected on a biled one (particles/*.pcf), following each by its id.
                if (fx_ok) {
                    struct BodyFx {
                        uint32_t id;
                        uint8_t kind;  // 0 fire, 1 bile, 2 spit, 3 acid (v0.50)
                        int fx;
                        bool seen;
                    };
                    static std::vector<BodyFx> body_fx;
                    if (body_fx_reset) {
                        for (const BodyFx& f : body_fx)
                            if (f.fx) fx.stop(f.fx);
                        body_fx.clear();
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
                            fx.start(fe[k].name, cp);
                        }
                        static float sp_pos[16][3];
                        static uint32_t sp_id[16];
                        const int ns = chars.spit_blobs(sp_pos, 8);
                        chars.spit_ids(sp_id, 8);
                        const int na = chars.acid_pools(sp_pos + ns, 8, sp_id + ns);
                        for (int k = 0; k < ns + na; ++k) {
                            const uint8_t kind = k < ns ? 2 : 3;  // 2 spit, 3 acid
                            BodyFx* found = nullptr;
                            for (BodyFx& f : body_fx)
                                if (f.id == sp_id[k] && f.kind == kind) found = &f;
                            const char* nm = kind == 2 ? "spitter_projectile" : "spitter_areaofdenial";
                            if (!found) {
                                body_fx.push_back({sp_id[k], kind, fx_at(nm, sp_pos[k]), true});
                                continue;
                            }
                            found->seen = true;
                            if (found->fx && fx.alive(found->fx)) {
                                particles::ControlPoint cp;
                                memcpy(cp.pos, sp_pos[k], sizeof cp.pos);
                                fx.move(found->fx, cp);
                            } else {
                                found->fx = fx_at(nm, sp_pos[k]);
                            }
                        }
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
            cam.pos = {player.pos[0], player.pos[1], player.pos[2] + player::eye_height(pl)};
            cam.yaw_deg = pl.yaw + pl.punch[1];
            cam.pitch_deg = pl.pitch + pl.punch[0];
            cam.roll_deg = player::view_roll(pl);
            intro.fov = 90.f;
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
            // v0.51.1 held by a special: [Bin] client.dll's third-person camera, cam_idealdist 150
            // behind the view (cam_idealpitch / cam_idealyaw 0), stopped by the world
            // (cam_collision 1; [SDK, from memory] a 14-unit box, CAM_HULL_OFFSET); no kick or roll.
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
            if (third_person && !intro.active() && outro_camera < 0) {
                cam.yaw_deg = pl.yaw;
                cam.pitch_deg = pl.pitch;
                cam.roll_deg = 0;
                const rcam::Basis tb = rcam::basis(cam);
                const float from3[3] = {cam.pos.x, cam.pos.y, cam.pos.z};
                const float to3[3] = {from3[0] - tb.fwd.x * 150.f, from3[1] - tb.fwd.y * 150.f, from3[2] - tb.fwd.z * 150.f};
                const float hmn[3] = {-14.f, -14.f, -14.f}, hmx[3] = {14.f, 14.f, 14.f};
                coll::Trace tr;
                collision.trace(from3, to3, hmn, hmx, vmapfmt::MASK_SOLID, &tr);
                if (!tr.start_solid) cam.pos = {tr.end[0], tr.end[1], tr.end[2]};
            }
            if (bots_ok) {
                // v0.52: your own survivor is drawn while the intro camera is outside your body
                // ([Obs] the game shows all four in its opening), until the last third of the
                // move into the eyes ([Ours] 1 s of the 1.5 s), where it would fill the view.
                const bool intro_body = intro.active() && (!intro.moving || intro.move_t < 1.f);
                if (third_person || intro_body) bots.pose_self(pl, inv, self_act, dt);
                else bots.hide_self();
            }
        } else {
            fi.move_x = in.lx;
            fi.move_y = in.ly;
            fi.rise = ((in.held & SCE_CTRL_RTRIGGER) ? 1.f : 0.f) - ((in.held & SCE_CTRL_LTRIGGER) ? 1.f : 0.f);
            fi.fast = (in.held & SCE_CTRL_SQUARE) != 0;
            cam.roll_deg = 0;
            rcam::fly_update(cam, fi, dt);
            if (ents.stats().entities) {  // scripts keep running while flying
                ent::PlayerView pv;
                ent::Effects fx;
                ents.update(dt, pv, &fx);
                run_director_commands();
                run_view_commands();
                run_talk(dt);
                scripts.set_time(ents.now());  // v0.52: RunScriptCode / RunScriptFile / CallScriptFunction
                scripts.set_frame_time(dt);
                scripts.run_entity_commands();
                // v0.56.1: weapon spawns the scripts made (c14m2's gas cans) become pickups.
                for (int se : ents.take_runtime_spawned())
                    if (pickups_ok && map.ok) pickups.add_runtime(ents, catalog, se, kDataDir, render::TexFilter::Bilinear);
                // v0.53.4: the player has joined once the map's first script work ran
                // (mapspawn's RunScriptFile of the map fixes): player_connect_full.
                if (s_connect_pending && kUseGameScripts && scripts.ready()) {
                    s_connect_pending = false;
                    s_blockers = 0;
                    scripts.fire_event("player_connect_full", "{ userid = 1 }");
                    if (s_blockers) LOGI("script: %d clips from the map fixes", s_blockers);
                }
                prop_anims.update(dt, ents);
                run_instructor(dt, instr::View());
            }
            move_ms = 0;
        }

        glViewport(0, 0, kScreenW, kScreenH);
        glClearColor(0.42f, 0.47f, 0.55f, 1.f);  // overcast sky stand-in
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
            flash.on = flashlight_on && walk && map.ok && pl.life != player::Life::Dead;
            if (flash.on && !flash.cookie) {
                static bool tried = false;
                if (!tried) {
                    tried = true;
                    flash.cookie = render::load_vtex_file(kDataDir, "effects/flashlight001", render::TexFilter::Bilinear);
                    if (flash.cookie) {
                        glBindTexture(GL_TEXTURE_2D, flash.cookie);
                        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
                        glBindTexture(GL_TEXTURE_2D, 0);
                    }
                    LOGI("flashlight: cookie %s", flash.cookie ? "loaded" : "missing (textures/effects/flashlight001.vtex: reconvert the HUD)");
                }
            }
            if (!flash.on) flash_aim.reset();
            if (flash.on) {
                // [Bin] the eye and the eye angles (no view punch).
                rcam::Camera lc;
                lc.yaw_deg = pl.yaw;
                lc.pitch_deg = pl.pitch;
                const rcam::Basis lb = rcam::basis(lc);
                flashlight::Input fi;
                const float eh = player::eye_height(pl);
                const float e0[3] = {player.pos[0], player.pos[1], player.pos[2] + eh};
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
                if (vm.active() && !third_person && vm.attachment_at("flashlight", e0, lf, lr, lu, ap, ax)) {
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
            render::g_flashlight = &flash;
            chars.set_player_flashlight(flash.on);
            fired_ago += dt;  // v0.51.2 [Bin] the player's weapon-fired timer (the Witch reads it)
            chars.set_player_fired_ago(fired_ago);
        }
        world.tweaks().skip = gb_cfg >= 0 ? GpuBreakdown::kWorldSkip[gb_cfg] : 0;
        const uint64_t tw = plat::now_us();
        laps.lap("update");
        world.set_gpu_idle_next(gpu_sample);  // 0.55.10: this frame began with glFinish
        {
            // 0.55.12: the props' fade inputs. [Bin] the FOV factor is the player's current FOV over
            // the default one (90, the FOV in play; cameras set their own).
            const rcam::Basis fb = rcam::basis(cam);
            const float fup[3] = {fb.up.x, fb.up.y, fb.up.z};
            world.set_prop_fade_view(propfade::fov_factor(intro.fov, 90.f), fup, static_cast<float>(kScreenH));
        }
        world.draw(vp, eye, shade, textures, &ds);
        laps.lap("world");
        world_ms = (plat::now_us() - tw) / 1000.f;

        // Task 14c: infected (behaviour and posing on the CPU, skinning on the GPU).
        cs = render::CharacterDrawStats();
        if (!chars.active() && map.ok && walk && map.nav.ok() && !s_net.client()) {
            // No skinning program: the map's events still run their course.
            const director::Orders o = dir.update(dt, director::Events(), 0);
            dir.horde_placed(o.horde);
            dir.mob_placed(o.mob);
            fire_director_outputs(o);
        }
        // v0.62.3 the same step on a client (before, this whole block ran only on the host, so a
        // client drew no survivors, infected or items): the host's own parts are skipped, and its
        // infected stand where the host has them.
        if (chars.active() && map.ok) {
            if (s_net.client()) {
                chars.update_puppets(dt, collision, &vp);
            } else {  // the host (or alone): the director, the spawns and the infected's own step
            static float spawn_timer = 0.f;
            spawn_timer -= dt;
            // v0.62.4 while a player's survivor stands: this Vita's, or one played on another Vita.
            bool someone_up = pl.life == player::Life::Alive;
            for (int b = 0; b < bots.count() && !someone_up; ++b)
                someone_up = bots.control(b) == SurvivorBots::Control::Remote && bots.shown(b) && bots.body(b).life == player::Life::Alive;
            const bool can_spawn = walk && map.nav.ok() && someone_up;
            // Fallback when the Vita can't keep up with what the director asks for.
            if (use_director && can_spawn && dt > 0) {
                slow_for_s = dt_ms > 40.f ? slow_for_s + dt : 0.f;
                if (slow_for_s > 10.f) {
                    use_director = false;
                    slow_for_s = 0;
                    LOGI("director: under 25 fps for 10 s, falling back to the basic spawner");
                }
            }
            // What happened to the survivors since the last step (the director's input).
            // v0.62.4 [Bin] the whole team, as the game's director: each survivor has its own
            // intensity (slot 0 the player, slot 1 + b bot b, a player on another Vita being one
            // of the bots); the flow is the furthest survivor's (GetFurthestSurvivorFlow) and the
            // speed the lead survivor's ("the rate at which the lead survivor is moving along the
            // flow"); the spawns measure from every survivor standing or down.
            static float last_health[director::kMaxTeam];
            static player::Life last_life[director::kMaxTeam];
            static bool team_seen[director::kMaxTeam] = {};
            director::Events ev;
            float team_feet[director::kMaxTeam][3], team_eye_h[director::kMaxTeam];
            int team_n = 0;
            {
                const player::Player* who[director::kMaxTeam] = {};
                who[0] = &pl;
                ev.team_n = 1;
                for (int b = 0; b < bots.count() && 1 + b < director::kMaxTeam; ++b) {
                    who[1 + b] = bots.shown(b) ? &bots.body(b) : nullptr;
                    ev.team_n = 2 + b;
                }
                float dpos[32][3];
                const int nd = chars.take_deaths(dpos, 32);
                float lead_flow = -1.f, lead_speed = 0;
                for (int s = 0; s < ev.team_n; ++s) {
                    director::SurvivorEvents& se = ev.team[s];
                    const player::Player* sp = who[s];
                    if (!sp) {
                        team_seen[s] = false;
                        continue;
                    }
                    const float* feet = s == 0 ? player.pos : sp->mv.pos;
                    const float h = player::total_health(*sp);
                    if (team_seen[s] && h < last_health[s]) se.damage = last_health[s] - h;
                    se.incapacitated = team_seen[s] && sp->life == player::Life::Incapacitated && last_life[s] == player::Life::Alive;
                    if (s == 0 && se.incapacitated) survivor_say(ent::kPlayerEntity, "PlayerIncapacitated", {});
                    last_health[s] = h;
                    last_life[s] = sp->life;
                    team_seen[s] = true;
                    if (sp->life == player::Life::Dead) continue;
                    for (int k = 0; k < nd; ++k) {
                        const float dx = dpos[k][0] - feet[0], dy = dpos[k][1] - feet[1], dz = dpos[k][2] - feet[2];
                        se.kill_dist[se.kills++] = sqrtf(dx * dx + dy * dy + dz * dz);
                    }
                    se.threat_near = chars.threat_near(feet, dir.tune.decay_threat_range);
                    memcpy(team_feet[team_n], feet, sizeof team_feet[team_n]);
                    team_eye_h[team_n++] = player::eye_height(*sp);
                    if (map.nav.ok()) {
                        const float f = map.nav.flow(map.nav.find_area(feet));
                        if (f > lead_flow) {
                            lead_flow = f;
                            const float* v = s == 0 ? player.vel : sp->mv.vel;
                            lead_speed = sqrtf(v[0] * v[0] + v[1] * v[1]);
                        }
                    }
                }
                // The player's own fields, as before (the log and the scripts read them).
                ev.damage = ev.team[0].damage;
                ev.incapacitated = ev.team[0].incapacitated;
                ev.threat_near = false;
                for (int s = 0; s < ev.team_n; ++s) ev.threat_near = ev.threat_near || ev.team[s].threat_near;
                chars.specials_alive(ev.specials_alive);
                for (int k = 0; k < special::kClassCount; ++k) {
                    ev.specials_died[k] = special_died[k];
                    special_died[k] = 0;
                }
                ev.flow = lead_flow;
                ev.speed = lead_speed;
                chars.set_team(team_feet, team_eye_h, team_n);
            }
            static float max_flow_reached = -1.f;  // the survivors' progress: wanderers stay ahead of it
            static bool left_start = false;        // v0.43.2: out of the starting safe area yet
            if (map_progress_reset) {
                max_flow_reached = -1.f;
                left_start = false;
                map_progress_reset = false;
            }
            if (ev.flow > max_flow_reached) max_flow_reached = ev.flow;
            if (!left_start && map.nav.ok()) {
                // [Data] the start room and the saferooms are the nav areas marked PLAYER_START or
                // CHECKPOINT; the first step onto any other area leaves the start for good.
                // v0.62.4 by any player's survivor (this Vita's or another's): [Est] the bots
                // never lead the way out.
                int who_left = -1;
                for (int s = 0; s < 1 + bots.count() && who_left < 0; ++s) {
                    if (s > 0 && (bots.control(s - 1) != SurvivorBots::Control::Remote || !bots.shown(s - 1))) continue;
                    const int here = map.nav.find_area(s == 0 ? player.pos : bots.body(s - 1).mv.pos);
                    if (here >= 0 && !(map.nav.spawn_attr(here) & (navm::kNavPlayerStart | navm::kNavCheckpoint))) who_left = s;
                }
                if (who_left >= 0) {
                    left_start = true;
                    LOGI("director: %s has left the starting safe area (flow %.0f)",
                         who_left == 0 ? "the survivor" : bots.name(who_left - 1), ev.flow);
                    scripts.fire_event("player_left_safe_area");  // v0.53.4
                    scripts.run_code("::__left_safe_area <- true;");
                }
            }
            ev.in_start_area = !left_start;
            // The director runs in both modes: the map's panic events and finales need it. In
            // the basic mode only its map-event hordes are used.
            director::Orders o;
            // v0.53: scripts change their options as they run (Update(), counters).
            // [Ours] the scripts' Update() once a second, as the options are re-read.
            if ((script_opts_t += dt) >= 1.f || s_stage_began) {
                if (!s_stage_began && kUseGameScripts && scripts.ready()) {
                    scripts.call_in("MapScript", "Update");
                    scripts.call_in("LocalScript", "Update");
                }
                s_stage_began = false;  // v0.56.1: stage music is played by the finale music rule below
                refresh_script_options();
            }
            s_living = chars.living();
            {  // v0.53.6: a Tank died (the director's count of living Tanks fell)
                static int tanks_before = 0;
                if (dir.tanks_alive() < tanks_before) script_event("tank_killed");
                tanks_before = dir.tanks_alive();
            }
            s_flow = ev.flow;
            s_speed = ev.speed;
            s_combat = ev.threat_near;
            if (walk && map.nav.ok()) o = dir.update(dt, ev, chars.living());
            fire_director_outputs(o);
            // v0.57.1 [Bin] the survival round started (server.dll 0x1028e640): "<map>_survival"
            // loaded (0x1028e716), survival_round_start fired, Music::OnSurvivalStart's event.
            if (dir.take_survival_start()) {
                LOGI("survival: the round starts");
                if (kUseGameScripts && scripts.ready()) {
                    const std::string sn = round_map + "_survival";
                    LOGI("survival: %s.nut %s", sn.c_str(), scripts.run_file_into(sn.c_str(), "MapScript") ? "loaded" : "not found");
                    refresh_script_options();
                }
                script_event("survival_round_start");
                if (snd_ok && sounds.known("Event.SurvivalStart")) sounds.music("Event.SurvivalStart");
            }
            if (dir.take_finale_change() && kUseGameScripts && scripts.ready()) {
                // v0.56.1 [Bin] the finale's music (server.dll 0x1028a3b0, on every finale state
                // set): a custom stage with an A_CustomFinaleMusic<N> option plays that event
                // ("" nothing); otherwise the options' OnChangeFinaleStage(from, to) is called
                // (director_base's picks from its finaleStageList) and OnChangeFinaleMusic plays.
                int to = -1;
                switch (dir.finale_stage()) {
                    case director::FinaleStage::HordeAttack1: to = 1; break;  // FINALE_HORDE_ATTACK_1
                    case director::FinaleStage::HalftimeBoss: to = 2; break;
                    case director::FinaleStage::HordeAttack2: to = 4; break;
                    case director::FinaleStage::FinalBoss: to = 5; break;
                    case director::FinaleStage::HordeEscape: to = 6; break;
                    case director::FinaleStage::CustomPanic: to = 7; break;
                    case director::FinaleStage::CustomTank: to = 8; break;
                    case director::FinaleStage::CustomScripted: to = 9; break;
                    case director::FinaleStage::CustomDelay: to = 10; break;
                    case director::FinaleStage::Gauntlet: to = 12; break;  // FINALE_GAUNTLET_START
                    default: break;
                }
                if (to >= 0) {
                    char code[512];
                    snprintf(code, sizeof code,
                             "::__finale_music <- \"\"; { local o = DirectorScript.GetDirectorOptions(); if (o != null) {"
                             " local k = \"A_CustomFinaleMusic%d\"; if (%d > 0 && (k in o)) ::__finale_music <- o[k].tostring();"
                             " else if (\"OnChangeFinaleStage\" in o) { o.OnChangeFinaleStage(%d, %d);"
                             " if (\"OnChangeFinaleMusic\" in o) ::__finale_music <- o.OnChangeFinaleMusic.tostring(); } } }",
                             dir.finale_stage_number(), dir.finale_stage_number(), s_finale_state, to);
                    scripts.run_code(code);
                    const std::string m = scripts.read_root_string("__finale_music");
                    if (!m.empty() && snd_ok && sounds.known(m.c_str())) {
                        sounds.music(m.c_str());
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
            static director::PanicStage last_panic = director::PanicStage::None;
            if (dir.panic_stage() != last_panic) {
                LOGI("director: %s -> %s (%d still to come)", director::panic_stage_name(last_panic), director::panic_stage_name(dir.panic_stage()),
                     dir.horde_left());
                last_panic = dir.panic_stage();
            }
            // v0.50: a special infected, and the mob a Boomer's vomit calls.
            if (o.special != special::Class::None) {
                const bool ok = chars.has_special(o.special) &&
                                chars.spawn_special(o.special, collision, map.nav, player.pos, player::eye_height(pl), dir.tune.safety_range,
                                                    o.spawn_range);
                dir.special_placed(o.special, ok);
                if (!chars.has_special(o.special)) dir.special_placed(o.special, false);
            }
            // v0.51: a Tank or Witch: on the map's flow, or (a finale's Tank) near the survivors.
            if (o.boss != special::Class::None) {
                const bool have = chars.has_special(o.boss);
                bool ok = false;
                if (have && o.boss_flow >= 0) ok = chars.spawn_boss(o.boss, collision, map.nav, o.boss_flow);
                else if (have)
                    ok = chars.spawn_special(o.boss, collision, map.nav, player.pos, player::eye_height(pl), dir.tune.safety_range, o.spawn_range);
                dir.boss_placed(o.boss, ok, !have);
                if (!have) LOGI("director: no %s model (convert it with chrconv); skipped", special::model_name(o.boss));
                if (ok && o.boss == special::Class::Tank) script_event("tank_spawn");  // v0.53.6
            }
            for (int k = chars.take_vomited(); k > 0; --k) dir.vomit_mob();
            // v0.59.1 [Bin] mobs keep out of every survivor's sight: the player's eyes and the bots'.
            float mob_eyes[1 + kMaxBotsForMobs][3];
            int mob_eye_n = 0;
            mob_eyes[mob_eye_n][0] = player.pos[0], mob_eyes[mob_eye_n][1] = player.pos[1];
            mob_eyes[mob_eye_n++][2] = player.pos[2] + player::eye_height(pl);
            for (int b = 0; b < bots.count() && mob_eye_n < 1 + kMaxBotsForMobs; ++b) {
                if (!bots.shown(b) || bots.body(b).life == player::Life::Dead) continue;
                const player::Player& bp = bots.body(b);
                mob_eyes[mob_eye_n][0] = bp.mv.pos[0], mob_eyes[mob_eye_n][1] = bp.mv.pos[1];
                mob_eyes[mob_eye_n++][2] = bp.mv.pos[2] + player::eye_height(bp);
            }
            const mobarea::Rule mob_rule = static_cast<mobarea::Rule>(o.mob_areas);
            if (o.horde > 0) {
                // A panic wave: wanderers join first, then the rest arrive out of sight.
                const int grabbed = chars.recruit(player.pos, o.horde, o.spawn_range, o.reserved_wanderers);
                const int made = grabbed < o.horde ? chars.spawn_mob(collision, map.nav, player.pos, mob_eyes, mob_eye_n, o.horde - grabbed,
                                                                     o.horde_behind, dir.tune.safety_range, o.spawn_range, mob_rule)
                                                   : 0;
                dir.horde_placed(grabbed + made);
                LOGI("director: horde of %d asked, %d wanderers grabbed, %d placed; %d still to come, %d living", o.horde, grabbed, made,
                     dir.horde_left(), chars.living());
            }
            // [Bin] z_discard_range: infected out of sight beyond it are removed (often, so
            // the ones left behind go soon after they drop out of view).
            static float cull_timer = 0.f;
            cull_timer -= dt;
            if (can_spawn && cull_timer <= 0.f) {
                cull_timer = 0.5f;
                const int culled = chars.cull_far(player.pos, use_director ? dir.tune.discard_range : 3000.f);
                if (culled) LOGI("infected: %d far away removed, %d living", culled, chars.living());
            }
            if (!use_director) dir.mob_placed(o.mob);  // the basic spawner makes its own
            if (use_director) {
                if (o.mob > 0) {
                    // [Bin] a mob first grabs wanderers, then the rest spawn, up to CommonLimit;
                    // the director keeps what is left as pending (MobMaxPending).
                    const int grabbed = chars.recruit(player.pos, o.mob, o.spawn_range, o.reserved_wanderers);
                    int room = o.common_limit - chars.living();
                    int want = o.mob - grabbed;
                    if (want > room) want = room;
                    const int made = want > 0 ? chars.spawn_mob(collision, map.nav, player.pos, mob_eyes, mob_eye_n, want, o.mob_behind,
                                                                dir.tune.safety_range, o.spawn_range, mob_rule)
                                              : 0;
                    dir.mob_placed(grabbed + made);
                    LOGI("director: mob of %d asked (%s), %d wanderers grabbed, %d placed; %d pending, %d living", o.mob,
                         o.mob_behind ? "behind" : "ahead", grabbed, made, dir.mob_pending(), chars.living());
                }
                if (can_spawn && spawn_timer <= 0.f) {
                    // v0.43.2: the wandering population of the nearest areas out of sight
                    // (game/wanderers.h), between z_spawn_safety_range and the spawn range, up to
                    // the director's wanderer count and CommonLimit. [Ours] checked every second.
                    spawn_timer = 1.f;
                    const int alive_now = chars.living();
                    int want = o.wanderers - alive_now;
                    if (want > o.common_limit - alive_now) want = o.common_limit - alive_now;
                    if (want > 0)
                        chars.maintain_wanderers(collision, map.nav, player.pos, player::eye_height(pl), want, dir.tune.safety_range,
                                                 o.spawn_range, max_flow_reached);
                    static int dlog = 0;
                    if (++dlog % 5 == 0)
                        LOGI("director: %s %.0f s, intensity %.2f, mob in %.0f s (charge %.2f), %d living (limit %d), wanderers wanted %d, "
                             "script '%s', panic %s, finale %s",
                             director::phase_name(dir.phase()), dir.phase_time(), dir.intensity(), dir.mob_timer(), dir.mob_charge(),
                             chars.living(), o.common_limit, o.wanderers, dir.script_name(), director::panic_stage_name(dir.panic_stage()),
                             director::finale_stage_name(dir.finale_stage()));
                }
            } else if (can_spawn && spawn_timer <= 0.f) {
                // The basic spawner ([Ours], the fallback): every 2 s, below 20 living, a group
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
            {
                demo::InfectedCrowd::Other others[SurvivorBots::kMax];
                for (int k = 0; k < bots.count(); ++k) {
                    const player::Player& bp = bots.body(k);
                    memcpy(others[k].feet, bp.mv.pos, sizeof others[k].feet);
                    others[k].eye_height = player::eye_height(bp);
                    others[k].down = bp.life == player::Life::Incapacitated;
                    others[k].dead = bp.life == player::Life::Dead;
                }
                chars.set_others(others, bots.count(), pl.life == player::Life::Dead);
            }
            {
                const rcam::Basis lb = rcam::basis(cam);  // v0.51: the Witch sees where the player looks
                const float look[3] = {lb.fwd.x, lb.fwd.y, lb.fwd.z};
                chars.set_player_look(look);
            }
            chars.update(dt, collision, map.nav.ok() ? &map.nav : nullptr, player.pos, player::eye_height(pl),
                             pl.life != player::Life::Alive, &vp);
            }  // v0.62.3 the host's part
            if (snd_ok && chars.active()) {
                // v0.62.8 the bosses' music, worked out on every player's own Vita.
                demo::BossMusic::Witch ws[8];
                int nw = 0, tanks = 0;
                static float walk_at[demo::kMaxAgents];   // [Ours] each Witch's path: twice a second
                static float walk_len[demo::kMaxAgents];
                static uint32_t walk_uid[demo::kMaxAgents];
                for (int i = 0; i < chars.count(); ++i) {
                    const infected::Agent& a = chars.agent(i);
                    if (a.state == infected::State::Dead) continue;
                    if (a.cls == special::Class::Tank) ++tanks;
                    if (a.cls != special::Class::Witch || nw >= 8) continue;
                    demo::BossMusic::Witch& w = ws[nw++];
                    w.attacking = (a.startled || a.state == infected::State::Chase || a.state == infected::State::Attack) && !a.retreating;
                    w.burning = a.burning;
                    if (chars.witches_wander() && a.personal_left >= 0)
                        w.patience = a.personal_left / chars.tuning().sp.witch_wander_personal_time;
                    const float d0 = a.pos[0] - player.pos[0], d1 = a.pos[1] - player.pos[1], d2 = a.pos[2] - player.pos[2];
                    const float straight = sqrtf(d0 * d0 + d1 * d1 + d2 * d2);
                    if (straight >= 1800.f) continue;
                    if (walk_uid[i] != chars.uid(i) || (walk_at[i] -= dt) <= 0.f) {
                        walk_uid[i] = chars.uid(i);
                        walk_at[i] = 0.5f;
                        walk_len[i] = 1e9f;
                        static navm::Path wp;
                        if (map.nav.ok() && map.nav.find_path(player.pos, a.pos, 18.f, 16.f, &wp, 72.f)) {
                            float len = 0, at[3] = {player.pos[0], player.pos[1], player.pos[2]};
                            for (int k = 0; k <= wp.count; ++k) {
                                const float* q = k < wp.count ? wp.pts[k] : a.pos;
                                len += sqrtf((q[0] - at[0]) * (q[0] - at[0]) + (q[1] - at[1]) * (q[1] - at[1]) + (q[2] - at[2]) * (q[2] - at[2]));
                                memcpy(at, q, sizeof at);
                            }
                            walk_len[i] = len;
                        }
                    }
                    w.distance = walk_len[i];
                }
                boss_music.update(dt, sounds, ws, nw, tanks, dir.finale_stage() != director::FinaleStage::None, chars.witches_wander(),
                                  strstr(chars.special_model(special::Class::Witch), "bride") != nullptr);
            }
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
            // v0.45: the bots after the infected have moved (their claw hits are in).
            if (walk && bots.count()) {
                SurvivorBots::Context bc;
                bc.world = &collision;
                bc.nav = map.nav.ok() ? &map.nav : nullptr;
                bc.crowd = &chars;
                bc.human = &pl;
                const float heye[3] = {cam.pos.x, cam.pos.y, cam.pos.z};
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
                // v0.56.1: the burning flames, for the bots to walk out of fire.
                static float bot_flames[4 * fire::kMaxFlames][3];
                int nfl = 0;
                for (const fire::Inferno& inf : infernos)
                    if (inf.active())
                        for (int f = 0; f < fire::kMaxFlames; ++f)
                            if (inf.flame(f).alive) memcpy(bot_flames[nfl++], inf.flame(f).pos, 12);
                bc.flames = nfl ? bot_flames : nullptr;
                bc.flame_count = nfl;
                if (pickups_ok) {
                    bc.pickups = &pickups;
                    bc.ents = &ents;
                }
                bc.data_dir = kDataDir;
                bc.hold = intro.held || intro.active() || escape_held || !transition_map.empty();
                bc.human_inv = &inv;  // v0.49: bots hand the player pills
                bot_events.clear();
                const player::Life human_was = pl.life;
                bots.update(dt, bc, &bot_events);
                laps.lap("bots");
                for (const SurvivorBots::Event& e : bot_events) {
                    switch (e.type) {
                        case SurvivorBots::Event::Shot:
                            // [Data] the gun's SoundData "single_shot".
                            play_at(e.kind && !e.kind->snd_shot.empty() ? e.kind->snd_shot.c_str() : "Pistol.Fire", -1, e.pos);
                            chars.hear_noise(collision, e.pos);  // gunfire is heard, a bot's too
                            ents.note_gunfire(e.pos);  // v0.62.8
                            if (s_net.host()) s_net.note_shot(bots.name(e.bot));  // v0.62.0
                            break;
                        case SurvivorBots::Event::Shove: play_at("Weapon.Swing", -1, e.pos); break;
                        case SurvivorBots::Event::Sound:
                            if (e.sound) play_at(e.sound, -1, e.pos);
                            break;
                        case SurvivorBots::Event::ReviveStart:
                            LOGI("bots: %s starts reviving %s", bots.name(e.bot), e.target < 0 ? "the player" : bots.name(e.target));
                            survivor_say(kBotSpeaker - e.bot, "PlayerReviveFriend", {{"Subject", e.target < 0 ? survivor_name : std::string(bots.name(e.target))}});
                            break;
                        case SurvivorBots::Event::Revived:
                            LOGI("bots: %s revived %s", bots.name(e.bot), e.target < 0 ? "the player" : bots.name(e.target));
                            script_event("revive_success", "userid", e.bot + 2, "subject", e.target < 0 ? 1 : e.target + 2);
                            survivor_say(e.target < 0 ? ent::kPlayerEntity : kBotSpeaker - e.target, "RevivedByFriend", {{"Subject", bots.name(e.bot)}});
                            break;
                        case SurvivorBots::Event::Incapacitated:
                            LOGI("bots: %s is down", bots.name(e.bot));
                            script_event("player_incapacitated", "userid", e.bot + 2);
                            survivor_say(kBotSpeaker - e.bot, "PlayerIncapacitated", {});
                            break;
                        case SurvivorBots::Event::Died: {
                            LOGI("bots: %s died", bots.name(e.bot));
                            script_event("player_death", "userid", e.bot + 2);
                            // [Data] SurvivorDied: one of the others reacts ([Ours] the nearest up).
                            int who = pl.life != player::Life::Dead ? ent::kPlayerEntity : -1;
                            for (int b = 0; b < bots.count() && who < 0; ++b)
                                if (b != e.bot && bots.body(b).life != player::Life::Dead) who = kBotSpeaker - b;
                            if (who != -1) survivor_say(who, "SurvivorDied", {{"Subject", bots.name(e.bot)}});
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
                            LOGI("bots: %s healed %s", bots.name(e.bot), e.target < 0 ? "the player" : "itself");
                            script_event("heal_success", "userid", e.bot + 2, "subject", e.target < 0 ? 1 : e.bot + 2);
                            if (e.target < 0) game_feed.notice("#L4D_OnAwardMedic", demo::survivor_shown_name(bots.name(e.bot)), demo::survivor_shown_name(survivor_name.c_str()));
                            if (e.target < 0) survivor_say(ent::kPlayerEntity, "PlayerThanks", {{"Subject", bots.name(e.bot)}});
                            break;
                        case SurvivorBots::Event::Pills:
                            survivor_say(kBotSpeaker - e.bot, "EatPills", {});
                            if (const items::Kind* pk = catalog.find("weapon_pain_pills"))
                                if (!pk->snd_shot.empty()) play_at(pk->snd_shot.c_str(), -1, e.pos);  // [Data] PainPills.Use
                            LOGI("bots: %s took pills", bots.name(e.bot));
                            stat_add(bots.name(e.bot), cstats::PillsUsed);  // v0.60.0
                            break;
                        case SurvivorBots::Event::GavePills:  // v0.49
                            LOGI("bots: %s gave the player pills", bots.name(e.bot));
                            game_feed.notice("#L4D_OnAwardSharing", demo::survivor_shown_name(bots.name(e.bot)), demo::survivor_shown_name(survivor_name.c_str()));
                            break;
                        case SurvivorBots::Event::Speak:  // v0.48: the legs' concepts (silent where no rule answers)
                            if (e.speech) survivor_say(kBotSpeaker - e.bot, e.speech, {});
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
                    l4d1_events.clear();
                    l4d1.update(dt, lc, &l4d1_events);
                    for (const SurvivorBots::Event& e : l4d1_events) {
                        switch (e.type) {
                            case SurvivorBots::Event::Shot:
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
                // v0.53.6: the player's own down and death, as game events.
                if (human_was != player::Life::Incapacitated && pl.life == player::Life::Incapacitated) script_event("player_incapacitated", "userid", 1);
                if (human_was != player::Life::Dead && pl.life == player::Life::Dead) script_event("player_death", "userid", 1);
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
            if (chars.stats().ragdoll_ms > rag_ms_max) rag_ms_max = chars.stats().ragdoll_ms;
            if (chars.stats().ragdolls_awake > rag_awake_max) rag_awake_max = chars.stats().ragdolls_awake;
            laps.lap("events");  // v0.54: the step's game events, awards and the bots' push-out
            // Task 26: the infected's voices ([Data] the Zombie.* scripts, "$gender" by model).
            // A state change says its line once; while a state lasts its vocal repeats after a
            // pause ([Ours] the mapping of states to scripts and the pauses).
            if (snd_ok) {
                static infected::State was[demo::kMaxAgents];
                static float quiet[demo::kMaxAgents];
                static int voice[demo::kMaxAgents];
                static int loop_id[demo::kMaxAgents];          // v0.59.1: a special's looping sound
                static const char* loop_of[demo::kMaxAgents];
                static int known = 0;
                using S = infected::State;
                auto gap = [&](float lo, float hi) {
                    return lo + (hi - lo) * static_cast<float>(anim::next_random(&shot_rng) >> 8) / 16777216.f;
                };
                const int n = chars.count();
                for (int i = 0; i < n; ++i) {
                    const infected::Agent& a = chars.agent(i);
                    const S st = a.state;
                    if (i >= known) {  // new: silent until its first pause ends
                        was[i] = st;
                        quiet[i] = gap(0.5f, 4.f);
                        voice[i] = 0;
                        if (loop_id[i]) sounds.stop(loop_id[i]);
                        loop_id[i] = 0;
                        loop_of[i] = nullptr;
                    }
                    const float head[3] = {a.pos[0], a.pos[1], a.pos[2] + 60.f};  // [Ours] about head height
                    // v0.59.1: sounds at the body this step (animation sound events; a special's
                    // tongue, impacts, ...), and a special's loop (BoomerZombie.Gurgle,
                    // SmokerZombie.TongueFly, JockeyZombie.Ride) while its behaviour keeps it.
                    const bool six = a.cls != special::Class::None && !special::boss(a.cls);
                    const char* cls_name = six ? "player" : nullptr;
                    for (int k = 0; k < a.sfx_n; ++k) play_at(a.sfx[k], kSndInfected + i, head, nullptr, cls_name);
                    const char* want_loop = st == S::Dead ? nullptr : a.loop;
                    if (want_loop != loop_of[i] && !(want_loop && loop_of[i] && strcmp(want_loop, loop_of[i]) == 0)) {
                        if (loop_id[i]) sounds.stop(loop_id[i], 0.1f);
                        // [Est] a loop has no owner, so the voice lines do not cut it.
                        loop_id[i] = want_loop ? play_at(want_loop, -1, head, nullptr, cls_name) : 0;
                        loop_of[i] = want_loop;
                    } else if (loop_id[i]) {
                        sounds.move(loop_id[i], head);
                    }
                    if (six) {
                        // v0.59.1 [Bin] a special says what its behaviour picks (infected.cpp
                        // special_voice), its death line included.
                        if (a.say) voice[i] = play_at(a.say, kSndInfected + i, head, nullptr, cls_name);
                        else if (voice[i]) sounds.move(voice[i], head);
                        chars.consume_sounds(i, voice[i] && sounds.playing(voice[i]));
                        was[i] = st;
                        continue;
                    }
                    const char* line = nullptr;
                    const bool angry_before = was[i] == S::Chase || was[i] == S::Attack || was[i] == S::Climb || was[i] == S::Land ||
                                              was[i] == S::Shoved || was[i] == S::Lost;
                    if (st != was[i]) {
                        if (st == S::Dead) line = "Zombie.Die";
                        else if (st == S::Shoved) line = "Zombie.Shoved";
                        else if (st == S::React) line = "Zombie.BecomeAlert";
                        else if (st == S::Chase && !angry_before) line = "Zombie.BecomeEnraged";
                        if (line) quiet[i] = gap(0.5f, 1.5f);
                    } else if (st != S::Dead && (quiet[i] -= dt) <= 0.f && !(voice[i] && sounds.playing(voice[i]))) {
                        const bool calm = st == S::Idle || st == S::Wander || st == S::Shamble || st == S::Sit || st == S::Lie;
                        line = st == S::Sit || st == S::Lie ? "Zombie.Sleeping"
                               : calm                       ? "Zombie.Wander"
                               : st == S::Attack            ? "Zombie.RageAtVictim"
                               : st == S::React || st == S::Lost ? "Zombie.Alert"
                                                            : "Zombie.Rage";
                        quiet[i] = calm ? gap(3.f, 8.f) : gap(0.3f, 1.5f);
                    }
                    // v0.51.2 the Tank and (v0.51.1) the Witch say what their behaviour picks
                    // ([Bin], infected.cpp tank_voice / witch_step); [Bin] HulkZombie.Die from
                    // the Tank's death.
                    if (a.cls == special::Class::Tank) {
                        line = st == S::Dead ? (st != was[i] ? "HulkZombie.Die" : nullptr) : a.say;
                    } else if (a.cls == special::Class::Witch) {
                        line = st == S::Dead ? (st != was[i] ? "WitchZombie.Die" : nullptr) : a.say;
                    }
                    if (line) voice[i] = play_at(line, kSndInfected + i, head, chars.gender(i));
                    else if (voice[i]) sounds.move(voice[i], head);
                    chars.consume_sounds(i, voice[i] && sounds.playing(voice[i]));
                    was[i] = st;
                }
                for (int i = n; i < known; ++i)  // v0.59.1: slots gone: their loops stop
                    if (loop_id[i]) {
                        sounds.stop(loop_id[i]);
                        loop_id[i] = 0;
                        loop_of[i] = nullptr;
                    }
                known = n;
            }
            laps.lap("voices");  // v0.54
            // v0.51.3: the mission is lost when no survivor is left standing (all incapacitated or
            // dead): the Tanks' victory ([Bin] the game's mission_lost; our round then waits for
            // the player's respawn). Standing again clears it.
            if (walk && map.ok && !s_net.client()) {  // v0.62.3 the host's
                static bool lost = false;
                bool standing = pl.life == player::Life::Alive;
                for (int b = 0; b < bots.count() && !standing; ++b) standing = bots.body(b).life == player::Life::Alive;
                if (!standing && !lost) {
                    lost = true;
                    ++campaign_stats.restarts;  // v0.60.0 [Est] a lost round is restarted
                    const int n = chars.mission_lost();
                    LOGI("mission lost: %d Tank(s) celebrate", n);
                } else if (standing && lost) {
                    lost = false;
                    chars.clear_victory();
                }
            }
            // Task 19: the infected's claw hits and their hulls.
            if (walk && pl.life != player::Life::Dead && !s_net.client()) {  // v0.62.3 the host's
                float from[demo::kMaxAgents * 2][3];
                special::Class hit_cls[demo::kMaxAgents * 2];
                const int nh = chars.take_hits(from, demo::kMaxAgents * 2, hit_cls);
                // v0.50: the specials' pins, spit and charges.
                const float sd = chars.take_special_damage(-1);
                if (sd > 0) {
                    dmg::Info d;
                    d.amount = sd;
                    d.type = dmg::kSlash;
                    d.attacker = dmg::Attacker::Infected;
                    const player::Life before = pl.life;
                    player::take_damage(pl, d);
                    if (pl.life != before) LOGI("player: %s -> %s (special)", player::life_name(before), player::life_name(pl.life));
                }
                for (int h = 0; h < nh; ++h) {
                    const bool down = pl.life == player::Life::Incapacitated;
                    dmg::Info d;
                    if (hit_cls[h] == special::Class::Tank) {
                        play_at(down ? "HulkZombie.PunchIncap" : "HulkZombie.Punch", -1, nullptr);  // [Data]
                        d.amount = demo::InfectedCrowd::tank_damage(static_cast<int>(pl.difficulty));
                        // v0.51.1 [Bin] a standing survivor is thrown (z_tank_throw_force); [Data]
                        // getting up takes the survivor's ACT_TERROR_TANKPUNCH_LAND clip.
                        if (pl.life == player::Life::Alive)
                            player::fling(pl, from[h], chars.tuning().sp.tank_throw_force,
                                          bots_ok ? bots.act_length("ACT_TERROR_TANKPUNCH_LAND") : 0.f, collision);
                    } else if (hit_cls[h] == special::Class::Witch) {
                        play_at("WitchZombie.ShredVictim", -1, nullptr);  // [Data]
                        d.amount = down ? chars.tuning().sp.witch_kill_hit : chars.tuning().sp.witch_damage;  // [Bin]
                        d.from_witch = true;  // v0.56.0
                    } else {
                        if (!player::mob_hit_allowed(pl)) continue;  // v0.56.0 [Bin] z_throttle_hit_interval
                        play_at("Zombie.Punch", -1, nullptr);  // [Data] the claw's hit, on the player
                        d.amount = tune::common_claw_damage(pl.difficulty, down);
                    }
                    d.type = dmg::kSlash | dmg::kClub;  // [Ours] the claw's damage type bits
                    d.attacker = dmg::Attacker::Infected;
                    d.has_from = true;
                    memcpy(d.from, from[h], sizeof d.from);
                    const player::Life before = pl.life;
                    const player::Result r = player::take_damage(pl, d);
                    ++claw_hits;
                    claw_taken += r.taken;
                    if (pl.life != before) LOGI("player: %s -> %s (claw)", player::life_name(before), player::life_name(pl.life));
                }
                float feet[3];
                memcpy(feet, pl.mv.pos, sizeof feet);
                if (chars.push_out(feet, pl.mp.hull_maxs[0], move::hull_height(pl.mv, pl.mp))) {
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
                wscript.range = mgun::kRange;
                wscript.range_modifier = 1.f;
                wscript.penetration_layers = g.minigun ? 16 : 1;  // [Bin] the minigun's go through the infected
                wscript.wound_ammo = true;
                wev = weapon::Events();
                wev.shots = mount_shots;
                wev.spread = g.rules().spread;
            }
            if (walk && (wev.shots > 0 || wev.shove)) {
                const rcam::Basis bs = rcam::basis(cam);
                const float eye_p[3] = {cam.pos.x, cam.pos.y, cam.pos.z};
                const float fwd[3] = {bs.fwd.x, bs.fwd.y, bs.fwd.z};
                // [Data] the script's MuzzleFlashEffect_1stPerson at the viewmodel's muzzle_flash
                // attachment ([Data] v_pistolA; [Bin] client.dll names it), once per shot.
                // [Data] the script's "single_shot" sound (Pistol.Fire), on the player.
                // v0.44: upgrade pack rounds: one used per shot.
                const int shot_upgrade = !from_mount && wev.shots > 0 && wstate.upgrade_left > 0 ? wstate.upgrade : 0;
                if (shot_upgrade && --wstate.upgrade_left <= 0) wstate.upgrade = 0;
                if (wev.shots > 0) {
                    fired_ago = 0;
                    const items::Kind* sk = inv.current().kind;
                    if (from_mount) play_at(mguns[mounted].minigun ? "Minigun.Fire" : "50cal.Fire", kSndPlayer, nullptr);
                    else play_at(sk && !sk->snd_shot.empty() ? sk->snd_shot.c_str() : "Pistol.Fire", kSndPlayer, nullptr);
                    chars.hear_noise(collision, eye_p);  // v0.43: gunfire alerts calm infected in earshot
                    ents.note_gunfire(eye_p);  // v0.62.8 a car with an alarm chirps
                    if (s_net.active()) s_net.note_shot(survivor_name.c_str());  // v0.62.0 the others hear it
                }
                // [Bin] client.dll's shove plays Weapon.Swing.
                if (wev.shove) play_at("Weapon.Swing", kSndPlayer, nullptr);
                if (fx_ok && from_mount) {
                    // [Bin] its muzzle flash, a casing and a tracer from its "muzzle_flash" to the hit.
                    particles::ControlPoint mcp[2], shell;
                    const mgun::Gun& g = mguns[mounted];
                    if (prop_anims.attachment(g.entity, "muzzle_flash", ents, mcp[0].pos, mcp[0].axis)) {
                        fx.start(g.minigun ? "weapon_muzzle_flash_minigun" : "weapon_muzzle_flash_50cal", mcp[0]);
                        const float zero[3] = {0, 0, 0};
                        float end[3];
                        for (int k = 0; k < 3; ++k) end[k] = eye_p[k] + fwd[k] * mgun::kRange;
                        coll::Trace t;
                        collision.trace(eye_p, end, zero, zero, vmapfmt::MASK_SHOT, &t);
                        memcpy(mcp[1].pos, t.end, sizeof mcp[1].pos);
                        fx.start(g.minigun ? "weapon_tracers_minigun" : "weapon_tracers_50cal", mcp, 2);
                    }
                    if (prop_anims.attachment(g.entity, "shell", ents, shell.pos, shell.axis))
                        fx.start(g.minigun ? "weapon_shell_casing_minigun" : "weapon_shell_casing_50cal", shell);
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
                        pickups.throw_item(gh, from, vel, true, kDataDir, render::TexFilter::Bilinear);
                    }
                }
                for (int sh = 0; !launcher && sh < wev.shots; ++sh) {
                    // [Bin] CTerrorGun::FireBullet: pitch and yaw each get a uniform random offset
                    // within +-spread degrees, on top of the view (which carries the punch).
                    const float r1 = static_cast<float>(anim::next_random(&shot_rng) >> 8) / 16777216.f;
                    const float r2 = static_cast<float>(anim::next_random(&shot_rng) >> 8) / 16777216.f;
                    rcam::Camera sc = cam;
                    sc.pitch_deg = shot_pitch + (r1 * 2.f - 1.f) * wev.spread;
                    sc.yaw_deg = shot_yaw + (r2 * 2.f - 1.f) * wev.spread;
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
                    int layers = wscript.penetration_layers > 0 ? wscript.penetration_layers : 1;
                    int hit_agents[16], nhit = 0;
                    float from_f = 0;  // the bullet's progress along eye..end
                    while (layers > 0) {
                        float a0[3];
                        for (int k = 0; k < 3; ++k) a0[k] = eye_p[k] + (end[k] - eye_p[k]) * from_f;
                        float inf_f = 1.f, bf = 2.f;
                        int group = 0;
                        int hitbox = -1;
                        const int hit = chars.trace(a0, end, &inf_f, &group, hit_agents, nhit, &hitbox);
                        const int bp = ents.stats().entities ? ents.trace_breakable(a0, end, &bf) : -1;
                        float pkf = 2.f;
                        const int pk = pickups_ok ? pickups.trace_explosive(ents, a0, end, &pkf) : -1;
                        const float span = 1.f - from_f;
                        const float fi = hit >= 0 ? from_f + inf_f * span : 2.f, fb = bp >= 0 ? from_f + bf * span : 2.f;
                        const float fp = pk >= 0 ? from_f + pkf * span : 2.f;
                        // v0.45: a teammate in the way. [Bin] survivor_friendly_fire_factor_<difficulty>
                        // (easy 0, normal 0.1, hard 0.3, expert 0.5) of the bullet's damage; the
                        // survivor uses up a layer like a wall.
                        float sbf = 2.f;
                        const int sbh = bots.count() ? bots.trace(a0, end, &sbf) : -1;
                        const float fs = sbh >= 0 ? from_f + sbf * span : 2.f;
                        if (sbh >= 0 && fs <= fi && fs <= fb && fs <= fp && fs <= wt.fraction) {
                            static const float kFF[4] = {0.f, 0.1f, 0.3f, 0.5f};
                            dmg::Info d;
                            d.amount = weapon::damage_at(wscript, fs * wscript.range) * kFF[static_cast<int>(pl.difficulty)];
                            d.type = dmg::kBullet;
                            d.attacker = dmg::Attacker::Survivor;
                            d.has_from = true;
                            memcpy(d.from, eye_p, sizeof d.from);
                            if (d.amount > 0) player::take_damage(bots.body(sbh), d);
                            LOGI("shot: hit %s (friendly fire, %.1f)", bots.name(sbh), d.amount);
                            stat_add(survivor_name.c_str(), cstats::FriendlyFire);  // v0.60.0 an incident
                            // [Data] PlayerFriendlyFire: the one shot complains (IsDamageTypeBullet).
                            survivor_say(kBotSpeaker - sbh, "PlayerFriendlyFire", {{"DamageType", "DMG_BULLET"}, {"Subject", survivor_name}});
                            --layers;
                            from_f = fs + 1.f / wscript.range;
                            continue;
                        }
                        if (pk >= 0 && fp <= fi && fp <= fb && fp <= wt.fraction) {
                            // v0.44: a gas can, propane or oxygen tank or fireworks crate shot ([Obs] it goes off).
                            const items::Kind* pkk = pickups.kind(pk);
                            float at[3];
                            if (s_net.client()) {  // v0.62.0 the host sets it off (its whine too)
                                net::NetItem rq;
                                rq.op = net::ItemOp::Destroy;
                                rq.index = static_cast<uint16_t>(pk);
                                s_net.client_item_req(rq);
                            } else if (pkk && pkk->cls == "weapon_oxygentank") {
                                // [Data] Metal.OxygenTank: "explosion_delay" 2 s with the
                                // "explosion_buildup" OxygenTank.Whine first, whose GameData
                                // Reaction "SeekAndDestroy" draws the commons within [Bin]
                                // z_force_attack_from_sound_range 750 to it.
                                bool whining = false;
                                for (const Whine& w : whines) whining |= w.item == pk;
                                if (!whining && pickups.position(pk, ents, at)) {
                                    whines.push_back({pk, 2.f});
                                    play_at("OxygenTank.Whine", -1, at);
                                    chars.set_lure(at);
                                    chars.hear_lure(at, 750.f);
                                    LOGI("shot: oxygen tank whines");
                                }
                            } else {
                                pickups.destroy(pk, ents, at);
                                LOGI("shot: %s goes off", pkk ? pkk->cls.c_str() : "?");
                                prop_goes_off(pkk, at);
                            }
                            --layers;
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
                            const float amount = weapon::damage_at(wscript, dist) * bonus *
                                                 (head ? 1.f : tune::non_head_damage_factor(pl.difficulty, mode_rules.next_difficulty_damage,
                                                                                            mode_rules.non_head_multiplier));
                            chars.set_attacker(-1);
                            const bool died = chars.damage(hit, amount, head, eye_p, group);
                            chars.set_attacker(-2);
                            {
                                // v0.50.2: wounds and dismemberment (game/cutouts.h).
                                float hpw[3], dirw[3];
                                for (int k = 0; k < 3; ++k) {
                                    hpw[k] = eye_p[k] + (end[k] - eye_p[k]) * fi;
                                    dirw[k] = (end[k] - eye_p[k]) / wscript.range;
                                }
                                // v0.56.0 [Bin] z_head_damage_causes_wounds: a head hit wounds with any ammo.
                                chars.bullet_wound(hit, hitbox, hpw, dirw, wscript.wound_ammo || (head && mode_rules.head_wounds),
                                                   wscript.sniper_ammo, died);
                            }
                            // v0.50.1 [SDK] TraceBleed: blood on the world behind the hit, up to 172
                            // units along the shot: 1 trace (spread 0.1) under 10 damage, 2 (0.2)
                            // under 25, else 4 (0.3); each that reaches the world leaves a "Blood" decal.
                            if (decals_ok) {
                                static int blood_group = -2;
                                if (blood_group == -2) blood_group = decals.group("Blood");
                                const int cnt = amount < 10.f ? 1 : amount < 25.f ? 2 : 4;
                                const float noise = amount < 10.f ? 0.1f : amount < 25.f ? 0.2f : 0.3f;
                                float hp3[3], dir[3];
                                for (int k = 0; k < 3; ++k) {
                                    hp3[k] = eye_p[k] + (end[k] - eye_p[k]) * fi;
                                    dir[k] = (end[k] - eye_p[k]) / wscript.range;
                                }
                                for (int c = 0; c < cnt && blood_group >= 0; ++c) {
                                    float d[3];
                                    for (int k = 0; k < 3; ++k) {
                                        decal_rng = decal_rng * 1664525u + 1013904223u;
                                        d[k] = dir[k] + noise * (static_cast<float>(decal_rng >> 8) / 8388608.f - 1.f);
                                    }
                                    const float b1[3] = {hp3[0] + d[0] * 172.f, hp3[1] + d[1] * 172.f, hp3[2] + d[2] * 172.f};
                                    coll::Trace bt;
                                    collision.trace(hp3, b1, zero, zero, vmapfmt::MASK_SHOT, &bt);
                                    if (bt.fraction < 1.f && !bt.start_solid && bt.model < 0) {
                                        decal_rng = decal_rng * 1664525u + 1013904223u;
                                        place_decal(blood_group, bt, static_cast<float>(decal_rng % 360u));
                                    }
                                }
                            }
                            if (shot_upgrade) {
                                // [Obs] incendiary rounds set the hit alight; explosive rounds burst
                                // ([Ours] knocking down those within 60).
                                float hp2[3];
                                for (int k = 0; k < 3; ++k) hp2[k] = eye_p[k] + (end[k] - eye_p[k]) * fi;
                                const infected::Agent& ua = chars.agent(hit);
                                if (shot_upgrade == 1) chars.ignite(ua.pos, 8.f, 30.f);  // [Bin] z_burning_lifetime 30
                                else chars.explode(hp2, 0.f, 60.f);
                            }
                            if (snd_ok) {
                                float hp[3];
                                for (int k = 0; k < 3; ++k) hp[k] = eye_p[k] + (end[k] - eye_p[k]) * fi;
                                play_at("Zombie.BulletImpact", -1, hp);
                                const infected::Agent& ha = chars.agent(hit);
                                const float hh[3] = {ha.pos[0], ha.pos[1], ha.pos[2] + 60.f};
                                if (!died) play_at("Zombie.Shot", kSndInfected + hit, hh, chars.gender(hit));
                            }
                            if (fx_ok) {
                                // [Bin] server.dll (the infected's bullet hit): blood_impact_infected_01
                                // at the trace's end, angles VectorAngles(-shot direction), control point
                                // 1 at the infected's origin (no motion, see particles.cpp). [SDK] the
                                // angles' matrix: forward, left (horizontal, no roll), up.
                                particles::ControlPoint bcp;
                                for (int k = 0; k < 3; ++k) {
                                    bcp.pos[k] = eye_p[k] + (end[k] - eye_p[k]) * fi;
                                    bcp.axis[0][k] = -dir[k];
                                }
                                // The reversed direction's yaw is the shot's + 180: its left is the shot's right.
                                bcp.axis[1][0] = sb.right.x;
                                bcp.axis[1][1] = sb.right.y;
                                bcp.axis[1][2] = sb.right.z;
                                const float* f0 = bcp.axis[0];
                                const float* l0 = bcp.axis[1];
                                bcp.axis[2][0] = f0[1] * l0[2] - f0[2] * l0[1];  // up = forward x left
                                bcp.axis[2][1] = f0[2] * l0[0] - f0[0] * l0[2];
                                bcp.axis[2][2] = f0[0] * l0[1] - f0[1] * l0[0];
                                fx.start("blood_impact_infected_01", bcp);
                                // [Bin] a killing hit (damage at least the health) with the head flag
                                // set: blood_impact_headshot_01 at the damage position, pointing straight
                                // down, when a 0..10 roll is at most 4. Reading that flag as the headshot
                                // is ours.
                                if (died && head && anim::next_random(&shot_rng) % 11u <= 4u) {
                                    particles::ControlPoint hcp;
                                    memcpy(hcp.pos, bcp.pos, sizeof hcp.pos);
                                    const float down[3][3] = {{0, 0, -1}, {0, 1, 0}, {1, 0, 0}};
                                    memcpy(hcp.axis, down, sizeof down);
                                    fx.start("blood_impact_headshot_01", hcp);
                                }
                            }
                            ++shots_hit;
                            if (head) ++headshots;
                            if (died) LOGI("shot: infected %d killed (%s, %.0f damage at %.0f units)", hit, head ? "headshot" : "body", amount, dist);
                            if (nhit < 16) hit_agents[nhit++] = hit;
                            const float cpm = wscript.character_penetration_max_distance;
                            if (!(cpm > 0 && dist <= cpm)) --layers;
                            from_f = fi;
                            continue;
                        }
                        if (fb <= fw && bp >= 0) {
                            if (ents.damage(bp, weapon::damage_at(wscript, fb * wscript.range), ent::System::kDmgBullet)) ++broken;
                            --layers;
                            from_f = fb + 1.f / wscript.range;
                            continue;
                        }
                        // The world: a breakable's hull (func_breakable, or a breakable prop's collision
                        // model) is damaged; if it breaks it uses a layer and the bullet goes on
                        // (its hull is gone at once). Otherwise the bullet stops (going through world
                        // surfaces is not done, see KNOWN_ISSUES).
                        if (brush_ent >= 0 && ents.damage(brush_ent, weapon::damage_at(wscript, fw * wscript.range), ent::System::kDmgBullet)) {
                            ++broken;
                            if (--layers <= 0) break;
                            collision.trace(eye_p, end, zero, zero, vmapfmt::MASK_SHOT, &wt);
                            from_f = fw;
                            continue;
                        }
                        // v0.50.1 [Data] the impact decal of the surface's game material (the
                        // static world and brush entities that stay; [Ours] none on moving ones).
                        if (decals_ok && fw < 1.f && wt.model < 0) {
                            const int g = decals.group_for(decals.material(wt.plane));
                            const float roll = static_cast<float>(anim::next_random(&shot_rng) % 360u);
                            place_decal(g >= 0 ? g : decals.group_for('C'), wt, roll);
                        }
                        break;
                    }
                }
                if (wev.shove) {
                    const int n = chars.shove(eye_p, fwd, shove_tune.range, shove_tune.cone_cos);
                    shoved += static_cast<unsigned>(n);
                    if (ents.stats().entities)
                        broken += static_cast<unsigned>(ents.damage_breakables_near(eye_p, fwd, shove_tune.range, shove_tune.cone_cos, shove_tune.damage, ent::System::kDmgClub));
                    if (n) LOGI("shove: %d infected", n);
                }
            }
            if (from_mount) wscript = held_script;
            wev = weapon::Events();
            const uint64_t tch = plat::now_us();
            const vmapfmt::Fog& wf = world.fog();
            float fogp[3];
            rmath::fog_params(wf.enabled && world.tweaks().fog && shade == render::ShadeMode::Textured, wf.start, wf.end, wf.max_density, fogp);
            laps.lap("shots");  // v0.54: was "misc", now split
            if (gb_cfg < 0 || GpuBreakdown::kDrawInfected[gb_cfg]) chars.draw(vp, fogp, wf.color, &cs);
            // v0.60.0 [Ours] the survivors held for the escape are out of sight (where the game
            // puts them is not read yet).
            if (bots_ok && !escape_held) bots.draw(vp, fogp, wf.color, &cs);
            if (l4d1_ok && l4d1.count()) l4d1.draw(vp, fogp, wf.color, &cs);  // v0.57.1
            laps.lap("draw chars");
            prop_anims.draw(vp, fogp, wf.color, ents, &cs);
            if (pickups_ok) {
                const float pe[3] = {cam.pos.x, cam.pos.y, cam.pos.z};
                // v0.54.3: items outside the camera's PVS are not drawn, like the infected.
                struct PickupPvs {
                    render::WorldRenderer* w;
                    float eye[3];
                };
                static PickupPvs ppc;
                ppc.w = &world;
                memcpy(ppc.eye, pe, sizeof pe);
                pickups.set_visibility([](void* c, const float* mn, const float* mx) {
                    PickupPvs* p = static_cast<PickupPvs*>(c);
                    return p->w->box_in_pvs(p->eye, mn, mx);
                }, &ppc);
                pickups.draw(vp, fogp, wf.color, ents, pe, &cs);
            }
            chars_ms = (plat::now_us() - tch) / 1000.f;
        }
        laps.lap("prop draws");  // v0.54.2: animated props and pickups

        // Task 26: the listener is the camera.
        if (snd_ok) {
            const rcam::Basis lb = rcam::basis(cam);
            const float lp[3] = {cam.pos.x, cam.pos.y, cam.pos.z}, lr[3] = {lb.right.x, lb.right.y, lb.right.z};
            sounds.set_listener(lp, lr);
            sounds.update();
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
            memcpy(dv.fog_color, wf.color, sizeof dv.fog_color);
            decals.draw(dv);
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
            pv.tan_half_vfov = tanf(rmath::vfov_from_hfov(90.f * 3.14159265f / 180.f, aspect) * 0.5f);
            const vmapfmt::Fog& wf = world.fog();
            rmath::fog_params(wf.enabled && world.tweaks().fog && shade == render::ShadeMode::Textured, wf.start, wf.end, wf.max_density, pv.fog);
            memcpy(pv.fog_color, wf.color, sizeof pv.fog_color);
            render::ParticleDrawStats pds;
            const uint64_t tdraw = plat::now_us();
            pixel_vis.begin_frame(dt, e3);
            fx_renderer.draw(fx, pv, false, &pds);
            // 0.55.11: [Bin]/[SDK] the main view's pixel visibility tests, after the world, models,
            // glows and particles and before the view model, against this scene's depth.
            pixel_vis.end_view(vp, e3, r3, u3, kScreenH);
            const float dms = (plat::now_us() - tdraw) / 1000.f;
            if (dms > fx_draw_ms_max) fx_draw_ms_max = dms;
            if (pds.particles > fx_drawn_max) fx_drawn_max = pds.particles;
            if (pds.draws > fx_draws_max) fx_draws_max = pds.draws;
        }
        laps.lap("particles");  // v0.54.2

        // Task 18: the weapon in the survivor's hands, over everything else in the world.
        if (vm.active()) {
            vm.update(dt);
            {
                // v0.44: the viewmodel's own sound events (reloads, pumps, deploys); the pistol keeps
                // the survivor gesture's reload sounds above.
                const char* const* names = nullptr;
                const int n = vm.take_sounds(&names);
                const items::Kind* vk = inv.current().kind;
                if (!(vk && vk->cls == "weapon_pistol"))
                    for (int k = 0; k < n; ++k) play_at(names[k], kSndPlayer, nullptr);
            }
            if (walk && pl.life != player::Life::Dead && gb_cfg < 0 && !intro.active() && outro_camera < 0 && !third_person && mounted < 0) {
                // [Bin] cl_viewmodelfovsurvivor 51 against cl_fov 90: the same ratio of
                // half-angle tangents as the world's projection.
                const float world_vfov = rmath::vfov_from_hfov(90.f * 3.14159265f / 180.f, aspect);
                const float vm_vfov = 2.f * atanf(tanf(world_vfov * 0.5f) * tanf(51.f * 0.5f * 3.14159265f / 180.f));
                const rmath::Mat4 vproj = rmath::perspective(vm_vfov, aspect, 1.f, 32768.f);  // v0.62.8 far enough for the laser's dot
                rcam::Basis bs = rcam::basis(cam);
                if (cam.roll_deg != 0) {
                    const float r = cam.roll_deg * 3.14159265f / 180.f, cr = cosf(r), sr = sinf(r);
                    const rmath::Vec3 right = rmath::add(rmath::scale(bs.right, cr), rmath::scale(bs.up, -sr));
                    const rmath::Vec3 up = rmath::add(rmath::scale(bs.up, cr), rmath::scale(bs.right, sr));
                    bs.right = right;
                    bs.up = up;
                }
                const float e3[3] = {cam.pos.x, cam.pos.y, cam.pos.z}, f3[3] = {bs.fwd.x, bs.fwd.y, bs.fwd.z},
                            r3[3] = {bs.right.x, bs.right.y, bs.right.z}, u3[3] = {bs.up.x, bs.up.y, bs.up.z};
                vm.draw(vproj, rcam::view_matrix(cam), e3, f3, r3, u3, &cs);
                laps.lap("viewmodel");
                // Task 25: view-model effects (the muzzle flash) with the weapon's projection,
                // following the muzzle.
                if (fx_ok) {
                    particles::ControlPoint mcp;
                    if (muzzle_fx && fx.alive(muzzle_fx) && (vm.attachment(muzzle_name(), mcp.pos, mcp.axis) || vm.attachment("muzzle_flash", mcp.pos, mcp.axis)))
                        fx.move(muzzle_fx, mcp);
                    render::ParticleView pv;
                    pv.view_proj = rmath::mul(vproj, rcam::view_matrix(cam));
                    memcpy(pv.eye, e3, sizeof e3);
                    memcpy(pv.fwd, f3, sizeof f3);
                    memcpy(pv.right, r3, sizeof r3);
                    memcpy(pv.up, u3, sizeof u3);
                    pv.tan_half_vfov = tanf(vm_vfov * 0.5f);
                    fx_renderer.draw(fx, pv, true, nullptr);
                }
            }
        }
        if (fx_ok) {
            fx.drawn();
            pixel_vis.end_scene();  // [Bin] PixelVisibility_EndScene: after the view model
        }

        laps.lap("fx");
        // 0.55.6: the particle capture reads the 3D scene here, before the fade, HUD and overlay.
        if (pcap.active()) {
            const int restore = pcap.after_scene(kScreenW, kScreenH);
            if (restore >= 0) fx_renderer.set_half_inputs(restore == 1);
        }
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
        if (!overlay_off) {
            render::debug_begin(kScreenW, kScreenH);
            using render::rgba;
            // Damage flash ([Bin] z_damage_screen_fade_alpha / _duration; the colour is [Ours]).
            if (walk && player::flash_alpha(pl) > 0)
                render::debug_rect(0, 0, kScreenW, kScreenH, rgba(255, 0, 0, static_cast<uint8_t>(player::flash_alpha(pl) * 255.f)));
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
                                    pl.life == player::Life::Dead ? "  O RESPAWN" : "");
                y += lh;
            }
            {
                const demo::CrowdStats& st = chars.stats();
                render::debug_textf(8, y, s, rgba(255, 200, 160),
                                    "INFECTED %d (CALM %d WANDER %d CHASE %d ATTACK %d LOST %d)  AI %.2f POSE %.2f (%d IN VIEW) DRAW %.2f MS  NAV %u",
                                    st.agents, chars.calm(), st.by_state[1], chars.chasing(), st.by_state[7], st.by_state[8], st.behaviour_ms,
                                    st.pose_ms, st.posed, chars_ms, map.nav.area_count());
                y += lh;
            }
            if (full_overlay) {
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
                                   "LSTICK MOVE  RSTICK LOOK  X JUMP  O USE  SELECT+O RESPAWN  TRIANGLE WALK/FLY  FLY: R/L UP/DOWN  SQUARE FAST\n"
                                   "WALK: SQUARE SPAWN 4 INFECTED  R REMOVE ALL  L TEST HIT  SELECT+L CLIPS  SELECT+R GPU BREAKDOWN\n"
                                   "DPAD L/R MAP  UP VSYNC  DOWN SHADE/FOG  SELECT+DOWN PVS  START FILTER  SELECT OVERLAY  START+SELECT EXIT");
            }
            render::debug_end();
        }
        // Instructor hints (task 24b), laid out as the game's locator does [Data]: the lesson's
        // onscreen_icon (scripts/mod_textures.txt) on the target, the binding's key icon, then the
        // caption in InstructorTitle with its drop shadow, no background (Locator.res leaves
        // LocatorBG without an image). "use_binding" as the icon shows the key alone. Off screen
        // (unless no_offscreen): the offscreen_icon at the screen edge with icon_arrow_plain
        // turned towards the target. Sizes [Ours, after Alien Swarm's locator]: icons 0.04 of
        // the screen width, 5 pixels apart. The Vita's use button is CIRCLE, drawn on the key
        // cap as "O" [Ours]; the game's console button glyphs are a font we do not have.
        {
            const float fade_step = dt / 0.3f;
            for (ShownHint& sh : shown_hints) sh.live = false;
            if (walk && instructor.drawing())
                for (const instr::Hint& h : instructor.hints()) {
                    ShownHint* m = nullptr;
                    for (ShownHint& sh : shown_hints)
                        if (sh.h.target == h.target && sh.h.caption == h.caption) m = &sh;
                    if (!m) {
                        shown_hints.push_back(ShownHint());
                        m = &shown_hints.back();
                    }
                    m->h = h;
                    m->live = true;
                }
            for (size_t i = 0; i < shown_hints.size();) {
                ShownHint& sh = shown_hints[i];
                sh.alpha = fminf(1.f, fmaxf(0.f, sh.alpha + (sh.live ? fade_step : -fade_step)));
                if (!sh.live && sh.alpha <= 0.f) shown_hints.erase(shown_hints.begin() + static_cast<long>(i));
                else ++i;
            }
        }
        if (!shown_hints.empty() && hint_font.ok()) {
            render::hud_begin(kScreenW, kScreenH);
            const float isz = roundf(kScreenW * 0.04f), gap = 5.f;
            float stack = 0;
            for (const ShownHint& sh : shown_hints) {
                const instr::Hint& h = sh.h;
                const uint32_t a = static_cast<uint32_t>(sh.alpha * 255.f + 0.5f);
                const uint32_t white = 0xFFFFFF00u | a;
                float sx = kScreenW * 0.5f, sy = kScreenH * 0.68f + stack;
                bool off = false;
                float arrow = 0;
                if (h.target != ent::kPlayerEntity) {
                    const rmath::Vec4 c = rmath::transform(vp, rmath::v3(h.pos[0], h.pos[1], h.pos[2]));
                    bool on = c.w > 1.f;
                    float nx = 0, ny = 0;
                    if (on) {
                        nx = c.x / c.w;
                        ny = c.y / c.w;
                        on = fabsf(nx) <= 0.95f && fabsf(ny) <= 0.9f;
                    }
                    if (!on) {
                        if (!h.offscreen) continue;
                        off = true;
                        nx = c.w > 0.f ? c.x / c.w : -c.x;
                        ny = c.w > 0.f ? c.y / c.w : -c.y;
                        arrow = atan2f(-ny, nx);  // towards the target, clockwise on screen from +x
                        const float m = fmaxf(fabsf(nx) / 0.85f, fabsf(ny) / 0.8f);
                        if (m > 1e-4f) { nx /= m; ny /= m; }
                    }
                    sx = (nx * 0.5f + 0.5f) * kScreenW;
                    sy = (0.5f - ny * 0.5f) * kScreenH;
                }
                const bool use_key = !h.binding.empty();
                const char* key = use_key ? (strcasecmp(h.binding.c_str(), "+use") == 0 ? "O" : "?") : "";
                const std::string& iname = off && !h.offscreen_icon.empty() ? h.offscreen_icon : h.icon;
                const bool icon_is_key = strcasecmp(iname.c_str(), "use_binding") == 0;
                render::HudIcon icon, keycap, arr;
                const bool has_icon = !icon_is_key && hud_icons.find(iname.c_str(), &icon);
                const bool has_key = use_key && hud_icons.find("icon_key_generic", &keycap);
                // Width of the row: [icon] [key] caption.
                const float tw = hint_font.width(h.caption.c_str());
                float row = tw;
                if (has_icon) row += isz + gap;
                if (has_key) row += isz + gap;
                // The first icon sits on the target; the row stays on screen.
                float x = sx - isz * 0.5f, y = sy - isz * 0.5f;
                if (h.target == ent::kPlayerEntity) x = sx - row * 0.5f;
                x = fminf(fmaxf(x, 8.f), kScreenW - row - 8.f);
                y = fminf(fmaxf(y, 8.f), kScreenH - isz - 8.f);
                if (has_icon) {
                    render::hud_icon(icon, x, y, isz, isz, white);
                    if (off && hud_icons.find("icon_arrow_plain", &arr)) {
                        // The arrow image points down; turned to point at the target, outside the icon.
                        const float ax = x + isz * 0.5f + cosf(arrow) * isz * 0.75f - isz * 0.25f;
                        const float ay = y + isz * 0.5f + sinf(arrow) * isz * 0.75f - isz * 0.25f;
                        render::hud_icon(arr, ax, ay, isz * 0.5f, isz * 0.5f, white, arrow - 1.5707963f);
                    }
                    x += isz + gap;
                }
                if (has_key) {
                    render::hud_icon(keycap, x, y, isz, isz, white);
                    const float kw = hint_font.width(key);
                    render::hud_text(hint_font, roundf(x + (isz - kw) * 0.5f), roundf(y + (isz - hint_font.h.cell) * 0.5f), 0x00000000u | a, key, false);
                    x += isz + gap;
                }
                render::hud_text(hint_font, x, roundf(y + (isz - hint_font.h.cell) * 0.5f), (h.color & 0xFFFFFF00u) | a, h.caption.c_str(), true);
                if (h.target == ent::kPlayerEntity) stack += isz + 8.f;
            }
            render::hud_end();
        }
        // Task 19: the survivor's health panel and weapon slot (bottom right, the game's own layout and images).
        if (walk && health_panel.ok() && gb_cfg < 0 && !overlay_off && !intro.active() && outro_camera < 0 && transition_map.empty() && !crawl.active()) {
            render::hud_begin(kScreenW, kScreenH);
            health_panel.draw(pl, kScreenW, kScreenH);
            // v0.48: the teammates, bottom left (CHudTeamDisplay), with the names the game shows.
            for (int b = 0; b < bots.count() && b < 4; ++b) {
                demo::HealthPanel::Mate m;
                m.p = &bots.body(b);
                m.who = bots.name(b);
                m.name = demo::survivor_shown_name(m.who);  // v0.62.8 a player's PSN name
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
            if (vm.active() && pl.life != player::Life::Dead) {
                // The crosshair ([Bin] client.dll CHudTerrorCrosshair, cl_crosshair_* defaults:
                // colour 138 182 220, alpha 255, thickness 2, dynamic 1). Dynamic: the spread
                // in pixels p; the gap from the centre is 0.4 p (at least 2); each line is
                // the larger of 1/128 of the screen width and 0.2 p, at least twice the gap,
                // at most 1.25% of the width. [Ours] p = spread / horizontal FOV x width.
                const float W = static_cast<float>(kScreenW);
                const float p = W * wstate.spread * (wstate.laser ? 0.4f : 1.f) / 90.f;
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
            // v0.50: the Smokers' tongues ([Ours] a line from the mouth; the game draws a rope
            // with its own material).
            {
                float ta[4][3], tb[4][3];
                const int nt = chars.tongues(ta, tb, 4);
                for (int k = 0; k < nt; ++k) {
                    const rmath::Vec4 a4 = rmath::transform(vp, rmath::v3(ta[k][0], ta[k][1], ta[k][2]));
                    const rmath::Vec4 b4 = rmath::transform(vp, rmath::v3(tb[k][0], tb[k][1], tb[k][2]));
                    if (a4.w <= 1.f || b4.w <= 1.f) continue;
                    const float ax = (a4.x / a4.w * 0.5f + 0.5f) * kScreenW, ay = (0.5f - a4.y / a4.w * 0.5f) * kScreenH;
                    const float bx = (b4.x / b4.w * 0.5f + 0.5f) * kScreenW, by = (0.5f - b4.y / b4.w * 0.5f) * kScreenH;
                    float wdt = 600.f / (0.5f * (a4.w + b4.w));
                    wdt = wdt < 1.5f ? 1.5f : wdt > 8.f ? 8.f : wdt;
                    render::hud_line(ax, ay, bx, by, wdt, 0x7A2E34FFu);
                }
            }
            // v0.50: covered in a Boomer's bile: [Ours] the view tinted green, fading out.
            if (chars.bile_left(-1) > 0) {
                float k = chars.bile_left(-1) / 5.f;
                if (k > 1.f) k = 1.f;
                render::hud_rect(0, 0, static_cast<float>(kScreenW), static_cast<float>(kScreenH), 0x50701000u | static_cast<uint32_t>(150.f * k));
            }
            // v0.50: the teammates' names over their heads while in sight, and the notices.
            for (int b = 0; b < bots.count(); ++b) {
                const player::Player& bp = bots.body(b);
                if (bp.life == player::Life::Dead) continue;
                const float head[3] = {bp.mv.pos[0], bp.mv.pos[1], bp.mv.pos[2] + player::eye_height(bp) + 14.f};  // [Obs] just over the head
                const float eye_n[3] = {cam.pos.x, cam.pos.y, cam.pos.z}, zero_n[3] = {0, 0, 0};
                coll::Trace tn;
                collision.trace(eye_n, head, zero_n, zero_n, vmapfmt::MASK_SOLID, &tn);
                if (tn.fraction < 0.99f) continue;  // behind a wall
                game_feed.draw_name(vp, head, demo::survivor_shown_name(bots.name(b)), kScreenW, kScreenH);
            }
            game_feed.draw(kScreenW, kScreenH);
            // v0.57.1 [Data] scripts/hudlayout.res HudSurvivalTimer (c-220, y -2 on the 360) and
            // resource/ui/hud/hudsurvivaltimer.res CurrentTimeDigits (25, 36; 150 x 28, west;
            // "07:89.00": minutes, seconds, hundredths). [Ours] the clock alone, in the HUD's
            // number font ("SurvivalNumbers" and the panel's art are not converted yet).
            if (dir.survival_mode()) {
                static render::HudFont clock_font;
                if (!clock_font.ok()) render::hud_load_font(kDataDir, "hudhealth", &clock_font);
                if (clock_font.ok()) {
                    const float s = static_cast<float>(kScreenH) / 480.f;
                    const float t = dir.survival_time();
                    const int cs = static_cast<int>(t * 100.f);
                    char clock[16];
                    snprintf(clock, sizeof clock, "%02d:%02d.%02d", cs / 6000, (cs / 100) % 60, cs % 100);
                    const float x = static_cast<float>(kScreenW) * 0.5f + (-220.f + 25.f) * s, y = (-2.f + 36.f) * s;
                    render::hud_text(clock_font, roundf(x), roundf(y + (28.f * s - clock_font.h.cell) * 0.5f), 0xD8D8D8FFu, clock, false);
                }
            }
            float healed_frac = 0;
            const int healer = bots_ok ? bots.healing_player(&healed_frac) : -1;
            // v0.51.6 [Data] the carried prop's use bar: "#L4D_progress_using_gas_can" ("POURING
            // FUEL") or "#L4D_progress_using_cola_bottles", over gas_can_use_duration (2 s).
            if (item_target >= 0 && inv.current().kind && inv.current().kind->slot == items::kCarried)
                game_feed.draw_progress(inv.current().kind->cls == "weapon_cola_bottles" ? "#L4D_progress_using_cola_bottles" : "#L4D_progress_using_gas_can",
                                        nullptr, nullptr, item_hold / 2.f, kScreenW, kScreenH);
            else if (heal_who == -1)
                game_feed.draw_progress("#L4D_progress_heal", nullptr, nullptr, item_hold / 5.f, kScreenW, kScreenH);
            else if (healer >= 0)
                game_feed.draw_progress("#L4D_progress_being_healed", "#L4D_progress_healing_player", demo::survivor_shown_name(bots.name(healer)),
                                        healed_frac, kScreenW, kScreenH);
            else if (heal_who >= 0)
                game_feed.draw_progress("#L4D_progress_heal_friend", "#L4D_progress_healing_target", demo::survivor_shown_name(bots.name(heal_who)),
                                        item_hold / 5.f, kScreenW, kScreenH);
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
        vglSwapBuffers(GL_FALSE);
        ++frames;
    }

    if (ents.stats().entities) ents.log_ignored();
    LOGI("shutting down");
    world.unload();
    textures.unload();
    map.file.release();
    plat::log_shutdown();
    // Exit through the kernel: returning from main crashed Vita3K v0.2.1 (see KNOWN_ISSUES).
    sceKernelExitProcess(0);
    return 0;
}
