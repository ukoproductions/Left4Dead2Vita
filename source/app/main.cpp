// L4D2 Vita environment viewer: task 8, textured world with displacements and blended terrain.
//
// Loads converted maps from ux0:data/l4d2vita/maps/*.vmap (validated with the shared reader),
// uploads them to static GPU buffers, loads their .vtex textures (DXT blocks straight to the
// GPU) and draws them with chunk frustum culling.
//
// Controls:
//   Left stick      move (forward/back along the view, strafe)
//   Right stick     look
//   R / L           up / down
//   SQUARE (hold)   3x speed
//   CROSS           shading mode (textured / material / normals / chunks)
//   D-pad DOWN      texture filtering (trilinear / bilinear / nearest)
//   CIRCLE          return to the map's spawn point
//   D-pad L/R       previous / next map
//   D-pad UP        vsync on/off
//   TRIANGLE        full / compact overlay
//   START + SELECT  exit
#include <psp2/ctrl.h>
#include <psp2/io/dirent.h>
#include <psp2/kernel/processmgr.h>
#include <stdio.h>
#include <string.h>
#include <vitaGL.h>

#include "../platform/file.h"
#include "../platform/input.h"
#include "../platform/log.h"
#include "../platform/timer.h"
#include "../render/camera.h"
#include "../render/debug_draw.h"
#include "../render/mat4.h"
#include "../render/texture_cache.h"
#include "../render/world_renderer.h"
#include "vmap_reader.h"

// Note: no _newlib_heap_size_user override. Reserving a 128 MB newlib heap made vglInit()
// fail in Vita3K (vitaGL builds its RAM pool from the remaining user memory). Textures live
// in vitaGL's GPU pools; the newlib heap only holds one .vtex file at a time while loading.

namespace {

constexpr int kScreenW = 960, kScreenH = 544;
constexpr const char* kDataDir = "ux0:data/l4d2vita";
constexpr const char* kVersion = "0.4.1 (task 8, split blend shader)";
constexpr int kMaxMaps = 32;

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
};

bool load_map(LoadedMap& m, const char* name, render::WorldRenderer& wr, render::TextureCache& tc) {
    wr.unload();
    tc.unload();
    m.file.release();
    m.ok = false;
    snprintf(m.name, sizeof m.name, "%s", name);
    char path[160];
    snprintf(path, sizeof path, "%s/maps/%s.vmap", kDataDir, name);
    const uint64_t t0 = plat::now_us();
    int code = 0;
    if (!plat::read_file(path, &m.file, &code)) {
        snprintf(m.status, sizeof m.status, "%s: READ FAILED 0x%08X", name, static_cast<unsigned>(code));
        LOGI("%s", m.status);
        return false;
    }
    const char* err = nullptr;
    if (!vmapfmt::parse_vmap(m.file.data, m.file.size, &m.view, &err)) {
        snprintf(m.status, sizeof m.status, "%s: INVALID %s", name, err);
        LOGI("%s", m.status);
        m.file.release();
        return false;
    }
    const uint64_t t1 = plat::now_us();
    wr.load(m.view);
    const uint64_t t2 = plat::now_us();
    const size_t vram_before = vglMemFree(VGL_MEM_VRAM), ram_before = vglMemFree(VGL_MEM_RAM);
    tc.load(m.view, kDataDir, &m.tex);
    LOGI("texture memory: VRAM %ld KB, RAM %ld KB consumed",
         static_cast<long>((static_cast<long long>(vram_before) - static_cast<long long>(vglMemFree(VGL_MEM_VRAM))) / 1024),
         static_cast<long>((static_cast<long long>(ram_before) - static_cast<long long>(vglMemFree(VGL_MEM_RAM))) / 1024));
    const vmapfmt::VmapHeader& h = *m.view.header;
    m.spawn.pos = {h.spawn_origin[0], h.spawn_origin[1], h.spawn_origin[2]};
    m.spawn.yaw_deg = h.spawn_yaw_deg;
    m.spawn.pitch_deg = 0;
    m.ok = true;
    snprintf(m.status, sizeof m.status, "%s: %u TRIS %u CHUNKS %u/%u TEX", name, h.indices.count / 3, h.chunks.count, m.tex.loaded,
             m.tex.requested);
    LOGI("map %s: %u bytes, read+validate %.2f ms, GPU upload %.2f ms, spawn (%.0f %.0f %.0f) yaw %.1f", name,
         static_cast<unsigned>(m.file.size), (t1 - t0) / 1000.0, (t2 - t1) / 1000.0, m.spawn.pos.x, m.spawn.pos.y,
         m.spawn.pos.z, m.spawn.yaw_deg);
    return true;
}

}  // namespace

int main() {
    char log_path[128];
    snprintf(log_path, sizeof log_path, "%s/log.txt", kDataDir);
    plat::log_init(log_path);
    LOGI("L4D2 Vita viewer %s starting", kVersion);

    // vglInit*() returns GL_TRUE only when the resolution fell back (it does not report
    // success). Plain vglInit() would also enable 4x MSAA; start without MSAA.
    const uint64_t t_init = plat::now_us();
    if (vglInitExtended(0x800000, kScreenW, kScreenH, 0x1000000, SCE_GXM_MULTISAMPLE_NONE))
        LOGI("vitaGL: display resolution fell back below %dx%d", kScreenW, kScreenH);
    vglWaitVblankStart(GL_TRUE);
    LOGI("vitaGL ready in %.0f ms: free VRAM %u KB, RAM %u KB", (plat::now_us() - t_init) / 1000.0,
         static_cast<unsigned>(vglMemFree(VGL_MEM_VRAM) / 1024), static_cast<unsigned>(vglMemFree(VGL_MEM_RAM) / 1024));
    plat::input_init();

    render::WorldRenderer world;
    render::TextureCache textures;
    textures.init();
    const uint64_t t_sh = plat::now_us();
    const bool shaders_ok = world.init();
    LOGI("world shader compile %s in %.0f ms", shaders_ok ? "OK" : "FAILED", (plat::now_us() - t_sh) / 1000.0);

    MapList maps;
    scan_maps(maps);
    int map_idx = 0;
    for (int i = 0; i < maps.count; ++i)
        if (strcmp(maps.names[i], "c1m1_rooftop") == 0) map_idx = i;
    LoadedMap map;
    rcam::Camera cam;
    if (maps.count && shaders_ok && load_map(map, maps.names[map_idx], world, textures)) cam = map.spawn;
    LOGI("after load: free VRAM %u KB, RAM %u KB", static_cast<unsigned>(vglMemFree(VGL_MEM_VRAM) / 1024),
         static_cast<unsigned>(vglMemFree(VGL_MEM_RAM) / 1024));

    const float aspect = static_cast<float>(kScreenW) / kScreenH;
    const rmath::Mat4 proj = rmath::perspective(rmath::vfov_from_hfov(90.f * 3.14159265f / 180.f, aspect), aspect, 4.f, 16384.f);

    render::ShadeMode shade = render::ShadeMode::Textured;
    bool full_overlay = false;  // the full overlay costs ~4 ms/frame on hardware (task 5)
    bool vsync = true;
    plat::InputState in;
    plat::FrameStats stats;
    render::DrawStats ds;
    uint64_t frames = 0;
    uint32_t last_report = 0;
    float cpu_ms = 0;

    for (;;) {
        const uint64_t t = plat::now_us();
        const float dt_ms = stats.tick(t);
        if (stats.reports() != last_report && stats.reports() % 10 == 0) {
            last_report = stats.reports();
            LOGI("perf: %.1f fps, avg %.2f ms, min %.2f, max %.2f, cpu %.2f ms | %u/%u chunks, %u draws, %u tris, %u binds, %u prog | "
                 "pos (%.0f %.0f %.0f) yaw %.0f pitch %.0f | %s, %s, overlay %s, vsync %s",
                 stats.fps(), stats.avg_ms(), stats.min_ms(), stats.max_ms(), cpu_ms, ds.chunks_drawn, ds.chunks_total,
                 ds.draws, ds.triangles, ds.texture_binds, ds.program_switches, cam.pos.x, cam.pos.y, cam.pos.z, cam.yaw_deg, cam.pitch_deg,
                 render::shade_mode_name(shade), render::tex_filter_name(textures.filter()), full_overlay ? "full" : "compact",
                 vsync ? "on" : "off");
        }

        plat::input_update(in);
        if ((in.held & SCE_CTRL_START) && (in.held & SCE_CTRL_SELECT)) {
            LOGI("exit requested (START+SELECT) after %llu frames", static_cast<unsigned long long>(frames));
            break;
        }
        if (in.pressed & SCE_CTRL_CROSS) {
            shade = static_cast<render::ShadeMode>((static_cast<int>(shade) + 1) % static_cast<int>(render::ShadeMode::Count));
            LOGI("shade -> %s", render::shade_mode_name(shade));
        }
        if (in.pressed & SCE_CTRL_CIRCLE) {
            cam = map.spawn;
            LOGI("camera reset to spawn");
        }
        if (in.pressed & SCE_CTRL_TRIANGLE) full_overlay = !full_overlay;
        if (in.pressed & SCE_CTRL_DOWN) {
            textures.set_filter(static_cast<render::TexFilter>((static_cast<int>(textures.filter()) + 1) %
                                                               static_cast<int>(render::TexFilter::Count)));
            LOGI("filter -> %s", render::tex_filter_name(textures.filter()));
        }
        if (in.pressed & SCE_CTRL_UP) {
            vsync = !vsync;
            vglWaitVblankStart(vsync ? GL_TRUE : GL_FALSE);
            LOGI("vsync -> %s", vsync ? "on" : "off");
        }
        if (maps.count > 1 && (in.pressed & (SCE_CTRL_LEFT | SCE_CTRL_RIGHT))) {
            map_idx = (map_idx + ((in.pressed & SCE_CTRL_RIGHT) ? 1 : maps.count - 1)) % maps.count;
            if (load_map(map, maps.names[map_idx], world, textures)) cam = map.spawn;
        }

        const float dt = dt_ms > 0 && dt_ms < 100 ? dt_ms / 1000.f : 1.f / 60.f;
        rcam::FlyInput fi;
        fi.move_x = in.lx;
        fi.move_y = in.ly;
        fi.look_x = in.rx;
        fi.look_y = in.ry;
        fi.rise = ((in.held & SCE_CTRL_RTRIGGER) ? 1.f : 0.f) - ((in.held & SCE_CTRL_LTRIGGER) ? 1.f : 0.f);
        fi.fast = (in.held & SCE_CTRL_SQUARE) != 0;
        rcam::fly_update(cam, fi, dt);

        glViewport(0, 0, kScreenW, kScreenH);
        glClearColor(0.42f, 0.47f, 0.55f, 1.f);  // overcast sky stand-in
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        const rmath::Mat4 vp = rmath::mul(proj, rcam::view_matrix(cam));
        world.draw(vp, shade, textures, &ds);

        render::debug_begin(kScreenW, kScreenH);
        using render::rgba;
        const float s = 2, lh = 7 * s;
        float y = 8;
        render::debug_textf(8, y, s, rgba(140, 255, 140), "%.1f FPS %.2f MS  CPU %.2f MS  %u/%u CHUNKS %u DRAWS %u TRIS", stats.fps(),
                            stats.avg_ms(), cpu_ms, ds.chunks_drawn, ds.chunks_total, ds.draws, ds.triangles);
        y += lh;
        render::debug_textf(8, y, s, map.ok ? rgba(220, 220, 220) : rgba(255, 120, 100), "%s  [%s %s]", map.status,
                            render::shade_mode_name(shade), render::tex_filter_name(textures.filter()));
        y += lh;
        if (full_overlay) {
            render::debug_textf(8, y, s, rgba(220, 220, 220), "POS %.0f %.0f %.0f  YAW %.0f PITCH %.0f  VSYNC %s", cam.pos.x,
                                cam.pos.y, cam.pos.z, cam.yaw_deg, cam.pitch_deg, vsync ? "ON" : "OFF");
            y += lh;
            render::debug_textf(8, y, s, rgba(220, 220, 220), "MAP %d/%d  BUILD %s", map_idx + 1, maps.count, kVersion);
            y += lh;
            render::debug_textf(8, y, s, rgba(220, 220, 220), "TEXTURES %u KB IN %.0f MS  FREE VRAM %u KB  BINDS %u", map.tex.bytes / 1024,
                                map.tex.ms, static_cast<unsigned>(vglMemFree(VGL_MEM_VRAM) / 1024), ds.texture_binds);
            y += lh;
            render::debug_text(8, kScreenH - 2 * lh - 4, s, rgba(255, 220, 120),
                               "LSTICK MOVE  RSTICK LOOK  R/L UP/DOWN  SQUARE FAST  X SHADE  O SPAWN\n"
                               "DPAD L/R MAP  UP VSYNC  DOWN FILTER  TRIANGLE OVERLAY  START+SELECT EXIT");
        }
        render::debug_end();
        cpu_ms = (plat::now_us() - t) / 1000.f;  // CPU time to build/submit the frame

        vglSwapBuffers(GL_FALSE);
        ++frames;
    }

    LOGI("shutting down");
    world.unload();
    textures.unload();
    map.file.release();
    plat::log_shutdown();
    // Exit through the kernel: returning from main crashed Vita3K v0.2.1 (see KNOWN_ISSUES).
    sceKernelExitProcess(0);
    return 0;
}
