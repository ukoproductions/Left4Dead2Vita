// L4D2 Vita environment viewer: task 5 skeleton.
//
// Per frame: read input, update frame statistics, clear the screen, draw a stick-driven
// marker and a debug overlay, swap. At start-up it also probes the converted map in
// ux0:data/l4d2vita/maps/ with the shared .vmap reader, proving the asset path end to end.
//
// Controls: left stick moves the marker, CROSS cycles the clear colour, TRIANGLE toggles
//           the full / minimal overlay, CIRCLE toggles vsync, START + SELECT exits.
#include <psp2/ctrl.h>
#include <psp2/kernel/processmgr.h>
#include <stdio.h>
#include <string.h>
#include <vitaGL.h>

#include "../platform/file.h"
#include "../platform/input.h"
#include "../platform/log.h"
#include "../platform/timer.h"
#include "../render/debug_draw.h"
#include "vmap_reader.h"

// Note: no _newlib_heap_size_user override. Reserving a 128 MB newlib heap made vglInit()
// fail in Vita3K (vitaGL builds its RAM pool from the remaining user memory). Heap sizing is
// revisited when real map data is loaded (task 6).

namespace {

constexpr int kScreenW = 960, kScreenH = 544;
constexpr const char* kDataDir = "ux0:data/l4d2vita";
constexpr const char* kVersion = "0.1.0 (task 5 skeleton)";

struct MapProbe {
    char path[128] = {};
    char status[96] = "not checked";
    bool ok = false;
    uint32_t vertices = 0, triangles = 0, chunks = 0, materials = 0, textures = 0, brushes = 0;
    char source[64] = {};
};

void probe_map(MapProbe& p, const char* name) {
    snprintf(p.path, sizeof p.path, "%s/maps/%s.vmap", kDataDir, name);
    plat::FileData f;
    int code = 0;
    const uint64_t t0 = plat::now_us();
    if (!plat::read_file(p.path, &f, &code)) {
        snprintf(p.status, sizeof p.status, "MISSING (0x%08X)", static_cast<unsigned>(code));
        LOGI("map probe: %s not readable (0x%08X)", p.path, static_cast<unsigned>(code));
        return;
    }
    vmapfmt::VmapView v;
    const char* err = nullptr;
    if (!vmapfmt::parse_vmap(f.data, f.size, &v, &err)) {
        snprintf(p.status, sizeof p.status, "INVALID: %s", err);
        LOGI("map probe: %s invalid: %s", p.path, err);
        f.release();
        return;
    }
    const uint64_t t1 = plat::now_us();
    p.ok = true;
    p.vertices = v.header->vertices.count;
    p.triangles = v.header->indices.count / 3;
    p.chunks = v.header->chunks.count;
    p.materials = v.header->materials.count;
    p.textures = v.header->textures.count;
    p.brushes = v.header->coll_brushes.count;
    snprintf(p.source, sizeof p.source, "%s", v.header->source_name == vmapfmt::kNone ? "-" : v.str(v.header->source_name));
    snprintf(p.status, sizeof p.status, "OK %u KB read+validated in %.1f MS", static_cast<unsigned>(f.size / 1024),
             (t1 - t0) / 1000.0);
    LOGI("map probe: %s OK: %u bytes, %u verts, %u tris, %u chunks, %u materials, %u textures, %u brushes, %.2f ms",
         p.path, static_cast<unsigned>(f.size), p.vertices, p.triangles, p.chunks, p.materials, p.textures, p.brushes,
         (t1 - t0) / 1000.0);
    f.release();
}

}  // namespace

int main() {
    char log_path[128];
    snprintf(log_path, sizeof log_path, "%s/log.txt", kDataDir);
    plat::log_init(log_path);
    LOGI("L4D2 Vita viewer %s starting", kVersion);

    // NOTE: vglInit*() does not report success. It returns GL_TRUE only when it had to fall
    // back to a smaller resolution than requested (see vgl.c), GL_FALSE otherwise.
    // Plain vglInit() also enables 4x MSAA; start without MSAA (tunable in the perf pass).
    // 8 MB legacy pool for immediate-mode overlay drawing; leave 16 MB of user RAM free.
    if (vglInitExtended(0x800000, kScreenW, kScreenH, 0x1000000, SCE_GXM_MULTISAMPLE_NONE))
        LOGI("vitaGL: display resolution fell back below %dx%d", kScreenW, kScreenH);
    vglWaitVblankStart(GL_TRUE);  // lock to the 60 Hz display
    LOGI("vitaGL ready: free VRAM %u KB, RAM %u KB", static_cast<unsigned>(vglMemFree(VGL_MEM_VRAM) / 1024),
         static_cast<unsigned>(vglMemFree(VGL_MEM_RAM) / 1024));
    plat::input_init();

    MapProbe probe;
    probe_map(probe, "c1m1_rooftop");

    static const float kClear[][3] = {{0.08f, 0.09f, 0.12f}, {0.20f, 0.30f, 0.50f}, {0.25f, 0.12f, 0.10f}, {0.10f, 0.22f, 0.12f}};
    int clear_idx = 0;
    bool full_overlay = true;
    bool vsync = true;
    float mx = kScreenW * 0.5f, my = kScreenH * 0.6f;
    plat::InputState in;
    plat::FrameStats stats;
    uint64_t frames = 0;
    const uint64_t t_start = plat::now_us();
    uint32_t last_report = 0;

    for (;;) {
        const uint64_t t = plat::now_us();
        const float dt_ms = stats.tick(t);
        // Periodic perf line (every 10 windows = ~5 s), logged before any early-out so the
        // minimal-overlay mode is measured too.
        if (stats.reports() != last_report && stats.reports() % 10 == 0) {
            last_report = stats.reports();
            LOGI("perf: %.1f fps, avg %.2f ms, min %.2f, max %.2f (overlay %s, vsync %s)", stats.fps(), stats.avg_ms(),
                 stats.min_ms(), stats.max_ms(), full_overlay ? "full" : "minimal", vsync ? "on" : "off");
        }
        plat::input_update(in);
        if ((in.held & SCE_CTRL_START) && (in.held & SCE_CTRL_SELECT)) {
            LOGI("exit requested (START+SELECT) after %llu frames", static_cast<unsigned long long>(frames));
            break;
        }
        if (in.pressed & SCE_CTRL_CROSS) {
            clear_idx = (clear_idx + 1) % 4;
            LOGI("clear colour -> %d", clear_idx);
        }
        if (in.pressed & SCE_CTRL_CIRCLE) {
            vsync = !vsync;
            vglWaitVblankStart(vsync ? GL_TRUE : GL_FALSE);
            LOGI("vsync -> %s", vsync ? "on" : "off");
        }
        if (in.pressed & SCE_CTRL_TRIANGLE) {
            full_overlay = !full_overlay;
            LOGI("overlay -> %s", full_overlay ? "full" : "minimal");
        }
        if (in.pressed) {
            char names[96];
            plat::buttons_to_string(in.pressed, names, sizeof names);
            LOGI("pressed: %s", names);
        }
        // Marker speed: 400 px/s at full deflection, frame-rate independent.
        const float dt = dt_ms > 0 && dt_ms < 100 ? dt_ms / 1000.f : 1.f / 60.f;
        mx += in.lx * 400.f * dt;
        my += in.ly * 400.f * dt;
        mx = mx < 0 ? 0 : mx > kScreenW ? kScreenW : mx;
        my = my < 0 ? 0 : my > kScreenH ? kScreenH : my;

        glViewport(0, 0, kScreenW, kScreenH);
        glClearColor(kClear[clear_idx][0], kClear[clear_idx][1], kClear[clear_idx][2], 1.f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

        render::debug_begin(kScreenW, kScreenH);
        using render::rgba;
        // Marker driven by the left stick, plus a right-stick vector from it.
        render::debug_rect(mx - 12, my - 12, 24, 24, rgba(255, 190, 40));
        render::debug_rect(mx - 2 + in.rx * 60, my - 2 + in.ry * 60, 4, 4, rgba(120, 220, 255));

        float y = 16;
        const float s = 3, lh = 7 * s;
        if (!full_overlay) {
            render::debug_textf(16, y, s, rgba(140, 255, 140), "FPS %.1f  %.2f MS (MIN %.2f MAX %.2f) VSYNC %s", stats.fps(),
                                stats.avg_ms(), stats.min_ms(), stats.max_ms(), vsync ? "ON" : "OFF");
            render::debug_end();
            vglSwapBuffers(GL_FALSE);
            ++frames;
            continue;
        }
        render::debug_text(16, y, 4, rgba(255, 255, 255), "L4D2 VITA VIEWER");
        y += 7 * 4 + 4;
        render::debug_textf(16, y, s, rgba(200, 200, 200), "BUILD %s", kVersion); y += lh;
        render::debug_textf(16, y, s, rgba(140, 255, 140), "FPS %.1f  FRAME %.2f MS (MIN %.2f MAX %.2f) VSYNC %s", stats.fps(),
                            stats.avg_ms(), stats.min_ms(), stats.max_ms(), vsync ? "ON" : "OFF"); y += lh;
        render::debug_textf(16, y, s, rgba(200, 200, 200), "UPTIME %.1f S  FRAMES %llu", (t - t_start) / 1e6,
                            static_cast<unsigned long long>(frames)); y += lh;
        render::debug_textf(16, y, s, rgba(200, 200, 200), "L STICK %+.2f %+.2f (RAW %3u %3u)", in.lx, in.ly, in.raw_lx, in.raw_ly); y += lh;
        render::debug_textf(16, y, s, rgba(200, 200, 200), "R STICK %+.2f %+.2f (RAW %3u %3u)", in.rx, in.ry, in.raw_rx, in.raw_ry); y += lh;
        char held[96];
        plat::buttons_to_string(in.held, held, sizeof held);
        render::debug_textf(16, y, s, rgba(200, 200, 200), "BUTTONS %s", held); y += lh;
        render::debug_textf(16, y, s, rgba(200, 200, 200), "FREE VRAM %u KB  RAM %u KB", static_cast<unsigned>(vglMemFree(VGL_MEM_VRAM) / 1024),
                            static_cast<unsigned>(vglMemFree(VGL_MEM_RAM) / 1024)); y += lh + 8;
        render::debug_textf(16, y, s, probe.ok ? rgba(140, 255, 140) : rgba(255, 120, 100), "MAP %s", probe.path); y += lh;
        render::debug_textf(16, y, s, probe.ok ? rgba(140, 255, 140) : rgba(255, 120, 100), "  %s", probe.status); y += lh;
        if (probe.ok) {
            render::debug_textf(16, y, s, rgba(200, 200, 200), "  %s: %u VERTS %u TRIS %u CHUNKS", probe.source, probe.vertices,
                                probe.triangles, probe.chunks); y += lh;
            render::debug_textf(16, y, s, rgba(200, 200, 200), "  %u MATERIALS %u TEXTURES %u COLLISION BRUSHES", probe.materials,
                                probe.textures, probe.brushes); y += lh;
        }
        render::debug_textf(16, y + 8, 2, rgba(150, 150, 150), "OVERLAY %d VERTS", render::debug_vertex_count());
        render::debug_text(16, kScreenH - 30, s, rgba(255, 220, 120), "STICK: MOVE  X: COLOUR  O: VSYNC  TRIANGLE: OVERLAY  START+SELECT: EXIT");
        render::debug_end();

        vglSwapBuffers(GL_FALSE);
        ++frames;
    }

    LOGI("shutting down");
    plat::log_shutdown();
    // Exit through the kernel: returning from main crashed Vita3K v0.2.1 (see KNOWN_ISSUES).
    sceKernelExitProcess(0);
    return 0;
}
