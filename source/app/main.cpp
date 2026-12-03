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
//   L (walk)        player clips on/off (off by default: they block areas whose props we do not draw)
//   CIRCLE          respawn at the map's spawn point
//   D-pad L/R       previous / next map  D-pad UP        vsync on/off
//   D-pad DOWN      shading mode (textured / material / normals / chunks)
//   START (tap)     texture filtering    SELECT (tap)    full / compact overlay
//   START + SELECT  exit
// Task 14c (walk mode): SQUARE spawns 4 infected ahead, R removes them all.
#include <psp2/ctrl.h>
#include <psp2/io/dirent.h>
#include <psp2/kernel/processmgr.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <vitaGL.h>

#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>

#include "bench.h"
#include "infected_crowd.h"
#include "../render/fog_math.h"
#include "../platform/file.h"
#include "../platform/input.h"
#include "../platform/log.h"
#include "../platform/timer.h"
#include "../game/collision.h"
#include "../game/movement.h"
#include "../render/camera.h"
#include "../render/debug_draw.h"
#include "../render/mat4.h"
#include "../render/sky_renderer.h"
#include "../render/texture_cache.h"
#include "../render/world_renderer.h"
#include "vmap_reader.h"
#include "vnav_reader.h"
#include "../game/navmesh.h"

// Note: no _newlib_heap_size_user override. Reserving a 128 MB newlib heap made vglInit()
// fail in Vita3K (vitaGL builds its RAM pool from the remaining user memory). Textures live
// in vitaGL's GPU pools; the newlib heap only holds one .vtex file at a time while loading.

namespace {

constexpr int kScreenW = 960, kScreenH = 544;
constexpr const char* kDataDir = "ux0:data/l4d2vita";
constexpr const char* kVersion = "0.17.1 (task 15a climbing, obstacle avoidance)";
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
    // Task 14e: the region's navigation mesh (maps/<name>.vnav), if converted.
    plat::FileData nav_file;
    navm::NavMesh nav;
};

bool load_map(LoadedMap& m, const char* name, render::WorldRenderer& wr, render::TextureCache& tc) {
    wr.unload();
    tc.unload();
    m.nav.clear();
    m.nav_file.release();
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
    render::SkyRenderer sky;
    if (!sky.init()) LOGI("sky renderer unavailable (clear colour only)");
    LOGI("world shader compile %s in %.0f ms", shaders_ok ? "OK" : "FAILED", (plat::now_us() - t_sh) / 1000.0);

    static demo::InfectedCrowd chars;
    if (shaders_ok) {
        const uint64_t tc = plat::now_us();
        const size_t vram0 = vglMemFree(VGL_MEM_VRAM);
        chars.init(kDataDir, render::TexFilter::Bilinear);
        LOGI("characters %s in %.0f ms, VRAM %ld KB consumed", chars.active() ? "ready" : "unavailable", (plat::now_us() - tc) / 1000.0,
             static_cast<long>((static_cast<long long>(vram0) - static_cast<long long>(vglMemFree(VGL_MEM_VRAM))) / 1024));
    }
    float chars_ms = 0;
    render::CharacterDrawStats cs;

    MapList maps;
    scan_maps(maps);
    int map_idx = 0;
    for (int i = 0; i < maps.count; ++i)
        if (strcmp(maps.names[i], "c1m1_rooftop") == 0) map_idx = i;
    LoadedMap map;
    rcam::Camera cam;
    coll::World collision;
    move::Params mp;
    move::State player;
    bool walk = true;  // walking with collision; TRIANGLE switches to free flight
    // Player-clip brushes are invisible walls the game uses for map bounds and to back props.
    // We draw no props, so by default the viewer ignores them (L toggles them in walk mode).
    bool clips = false;
    mp.mask = vmapfmt::MASK_PLAYERSOLID & ~vmapfmt::CONTENTS_PLAYERCLIP;
    // Puts the player on the map's spawn (eye position stored in the .vmap).
    auto respawn = [&]() {
        cam = map.spawn;
        const float feet[3] = {map.spawn.pos.x, map.spawn.pos.y, map.spawn.pos.z - mp.eye_height};
        move::spawn(player, feet, collision, mp);
        chars.clear();
        LOGI("spawn at (%.0f %.0f %.0f), on ground %d, stuck %d", player.pos[0], player.pos[1], player.pos[2], player.on_ground,
             player.stuck);
    };
    auto enter_map = [&](const char* name) {
        collision.clear();  // points into the old map buffer
        sky.clear();
        if (!load_map(map, name, world, textures)) return;
        sky.set(textures, map.view.header->sky_texture);
        LOGI("sky: %s", sky.has_sky() ? "2D skybox" : "none");
        const uint64_t t0 = plat::now_us();
        collision.init(map.view);
        LOGI("collision: %u brushes, grid built in %.2f ms", collision.brush_count(), (plat::now_us() - t0) / 1000.0);
        respawn();
    };
    if (maps.count && shaders_ok) enter_map(maps.names[map_idx]);
    LOGI("after load: free VRAM %u KB, RAM %u KB", static_cast<unsigned>(vglMemFree(VGL_MEM_VRAM) / 1024),
         static_cast<unsigned>(vglMemFree(VGL_MEM_RAM) / 1024));

    const float aspect = static_cast<float>(kScreenW) / kScreenH;
    // Projection: the far plane follows the map's far clip (task 13a) when the renderer uses it.
    auto projection = [&]() {
        return rmath::perspective(rmath::vfov_from_hfov(90.f * 3.14159265f / 180.f, aspect), aspect, 4.f, world.far_z(16384.f));
    };

    render::ShadeMode shade = render::ShadeMode::Textured;
    textures.set_filter(render::TexFilter::Bilinear);  // trilinear looked the same on hardware and cost more
    bool full_overlay = false;  // the full overlay costs ~4 ms/frame on hardware (task 5)
    bool overlay_off = false;   // benchmark only
    bool vsync = true;
    plat::InputState in;
    plat::FrameStats stats;
    render::DrawStats ds;
    uint64_t frames = 0;
    uint32_t last_report = 0;
    float cpu_ms = 0, move_ms = 0;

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
        vsync = false;
        vglWaitVblankStart(GL_FALSE);
        bench_apply();
    }
    float world_ms = 0, overlay_ms = 0;

    for (;;) {
        const uint64_t t = plat::now_us();
        const float dt_ms = stats.tick(t);
        if (stats.reports() != last_report && stats.reports() % 10 == 0) {
            last_report = stats.reports();
            LOGI("perf: %.1f fps, avg %.2f ms, min %.2f, max %.2f, cpu %.2f ms (move %.3f ms) | %u/%u chunks, %u draws, %u tris, "
                 "%u binds, %u prog | infected %d (calm %d wander %d chase %d attack %d lost %d) %u tris ai %.2f pose %.2f draw %.2f, "
                 "events %u footsteps %u | %s%s pos (%.0f %.0f %.0f) yaw %.0f pitch %.0f ground %d | %s%s, %s, overlay %s, vsync %s",
                 stats.fps(), stats.avg_ms(), stats.min_ms(), stats.max_ms(), cpu_ms, move_ms, ds.chunks_drawn, ds.chunks_total,
                 ds.draws, ds.triangles, ds.texture_binds, ds.program_switches, chars.stats().agents, chars.calm(), chars.stats().by_state[1],
                 chars.chasing(), chars.stats().by_state[7], chars.stats().by_state[8], cs.triangles, chars.stats().behaviour_ms,
                 chars.stats().pose_ms, chars_ms, chars.stats().events, chars.stats().footsteps, walk ? "walk" : "fly", clips ? "+clips" : "", cam.pos.x, cam.pos.y, cam.pos.z,
                 cam.yaw_deg, cam.pitch_deg, walk && player.on_ground, render::shade_mode_name(shade),
                 world.tweaks().fog ? "" : " NOFOG", render::tex_filter_name(textures.filter()), full_overlay ? "full" : "compact", vsync ? "on" : "off");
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
        // START / SELECT act on release, so the exit chord does not also trigger them.
        if ((in.released & SCE_CTRL_START) && !(in.held & SCE_CTRL_SELECT)) {
            textures.set_filter(static_cast<render::TexFilter>((static_cast<int>(textures.filter()) + 1) %
                                                               static_cast<int>(render::TexFilter::Count)));
            LOGI("filter -> %s", render::tex_filter_name(textures.filter()));
        }
        if ((in.released & SCE_CTRL_SELECT) && !(in.held & SCE_CTRL_START)) full_overlay = !full_overlay;
        if (in.pressed & SCE_CTRL_DOWN) {  // TEXTURED, TEXTURED without fog, MATERIAL, NORMALS, CHUNKS
            bool& fog = world.tweaks().fog;
            if (shade == render::ShadeMode::Textured && fog) fog = false;
            else {
                fog = true;
                shade = static_cast<render::ShadeMode>((static_cast<int>(shade) + 1) % static_cast<int>(render::ShadeMode::Count));
            }
            LOGI("shade -> %s%s", render::shade_mode_name(shade), shade == render::ShadeMode::Textured && !fog ? " (no fog)" : "");
        }
        if (in.pressed & SCE_CTRL_CIRCLE) respawn();
        if (walk && map.ok && (in.pressed & SCE_CTRL_SQUARE)) {
            const int made = chars.spawn_group(collision, player.pos, cam.yaw_deg, 4);
            LOGI("infected: spawned %d, %d total", made, chars.count());
        }
        if (walk && (in.pressed & SCE_CTRL_RTRIGGER)) {
            chars.clear();
            LOGI("infected: cleared");
        }
        if (in.pressed & SCE_CTRL_TRIANGLE) {
            walk = !walk;
            if (walk) {  // drop in where the camera is
                const float feet[3] = {cam.pos.x, cam.pos.y, cam.pos.z - mp.eye_height};
                move::spawn(player, feet, collision, mp);
            }
            LOGI("mode -> %s", walk ? "walk" : "fly");
        }
        if (walk && (in.pressed & SCE_CTRL_LTRIGGER)) {
            clips = !clips;
            mp.mask = clips ? vmapfmt::MASK_PLAYERSOLID : (vmapfmt::MASK_PLAYERSOLID & ~vmapfmt::CONTENTS_PLAYERCLIP);
            LOGI("player clips -> %s", clips ? "on" : "off");
        }
        if (in.pressed & SCE_CTRL_UP) {
            vsync = !vsync;
            vglWaitVblankStart(vsync ? GL_TRUE : GL_FALSE);
            LOGI("vsync -> %s", vsync ? "on" : "off");
        }
        if (maps.count > 1 && (in.pressed & (SCE_CTRL_LEFT | SCE_CTRL_RIGHT))) {
            map_idx = (map_idx + ((in.pressed & SCE_CTRL_RIGHT) ? 1 : maps.count - 1)) % maps.count;
            enter_map(maps.names[map_idx]);
        }

        const float dt = dt_ms > 0 && dt_ms < 100 ? dt_ms / 1000.f : 1.f / 60.f;
        rcam::FlyInput fi;
        fi.look_x = in.rx;
        fi.look_y = in.ry;
        if (walk) {
            rcam::fly_update(cam, fi, dt);  // look only (no movement fields set)
            move::Input mi;
            mi.forward = -in.ly;
            mi.right = in.lx;
            mi.yaw_deg = cam.yaw_deg;
            mi.jump = (in.pressed & SCE_CTRL_CROSS) != 0;
            const uint64_t tm = plat::now_us();
            move::update(player, mi, dt, collision, mp);
            move_ms = (plat::now_us() - tm) / 1000.f;
            if (map.ok && player.pos[2] < map.view.header->bounds_min[2] - 1024.f) {
                LOGI("fell out of the region at (%.0f %.0f %.0f): respawn", player.pos[0], player.pos[1], player.pos[2]);
                respawn();
            }
            cam.pos = {player.pos[0], player.pos[1], player.pos[2] + mp.eye_height};
        } else {
            fi.move_x = in.lx;
            fi.move_y = in.ly;
            fi.rise = ((in.held & SCE_CTRL_RTRIGGER) ? 1.f : 0.f) - ((in.held & SCE_CTRL_LTRIGGER) ? 1.f : 0.f);
            fi.fast = (in.held & SCE_CTRL_SQUARE) != 0;
            rcam::fly_update(cam, fi, dt);
            move_ms = 0;
        }

        glViewport(0, 0, kScreenW, kScreenH);
        glClearColor(0.42f, 0.47f, 0.55f, 1.f);  // overcast sky stand-in
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        const rmath::Mat4 proj = projection();
        const rmath::Mat4 vp = rmath::mul(proj, rcam::view_matrix(cam));
        if (shade == render::ShadeMode::Textured && sky.has_sky()) {
            rcam::Camera at_origin = cam;
            at_origin.pos = {0, 0, 0};
            sky.draw(rmath::mul(proj, rcam::view_matrix(at_origin)));
        }
        const float eye[3] = {cam.pos.x, cam.pos.y, cam.pos.z};
        const uint64_t tw = plat::now_us();
        world.draw(vp, eye, shade, textures, &ds);
        world_ms = (plat::now_us() - tw) / 1000.f;

        // Task 14c: infected (behaviour and posing on the CPU, skinning on the GPU).
        cs = render::CharacterDrawStats();
        if (chars.active() && map.ok) {
            chars.update(dt, collision, map.nav.ok() ? &map.nav : nullptr, player.pos, mp.eye_height);
            const uint64_t tch = plat::now_us();
            const vmapfmt::Fog& wf = world.fog();
            float fogp[3];
            rmath::fog_params(wf.enabled && world.tweaks().fog && shade == render::ShadeMode::Textured, wf.start, wf.end, wf.max_density, fogp);
            chars.draw(vp, fogp, wf.color, &cs);
            chars_ms = (plat::now_us() - tch) / 1000.f;
        }

        const uint64_t to = plat::now_us();
        if (!overlay_off) {
            render::debug_begin(kScreenW, kScreenH);
            using render::rgba;
            const float s = 2, lh = 7 * s;
            float y = 8;
            render::debug_textf(8, y, s, rgba(140, 255, 140), "%.1f FPS %.2f MS  CPU %.2f MS  %u/%u CHUNKS %u DRAWS %u TRIS", stats.fps(),
                                stats.avg_ms(), cpu_ms, ds.chunks_drawn, ds.chunks_total, ds.draws, ds.triangles);
            y += lh;
            const float hs = sqrtf(player.vel[0] * player.vel[0] + player.vel[1] * player.vel[1]);
            render::debug_textf(8, y, s, map.ok ? rgba(220, 220, 220) : rgba(255, 120, 100), "%s  [%s%s %s]  %s%s%s %3.0f U/S", map.status,
                                render::shade_mode_name(shade), world.tweaks().fog ? "" : " NOFOG", render::tex_filter_name(textures.filter()), walk ? "WALK" : "FLY",
                                walk ? (player.on_ground ? " GROUND" : " AIR") : "", walk && clips ? " CLIPS" : "", walk ? hs : 0.f);
            y += lh;
            {
                const demo::CrowdStats& st = chars.stats();
                render::debug_textf(8, y, s, rgba(255, 200, 160),
                                    "INFECTED %d (CALM %d WANDER %d CHASE %d ATTACK %d LOST %d)  AI %.2f POSE %.2f DRAW %.2f MS  NAV %u",
                                    st.agents, chars.calm(), st.by_state[1], chars.chasing(), st.by_state[7], st.by_state[8], st.behaviour_ms,
                                    st.pose_ms, chars_ms, map.nav.area_count());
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
                                   "LSTICK MOVE  RSTICK LOOK  X JUMP  L CLIPS  TRIANGLE WALK/FLY  O SPAWN  R/L UP/DOWN  SQUARE FAST\n"
                                   "WALK: SQUARE SPAWN 4 INFECTED  R REMOVE ALL\n"
                                   "DPAD L/R MAP  UP VSYNC  DOWN SHADE/FOG  START FILTER  SELECT OVERLAY  START+SELECT EXIT");
            }
            render::debug_end();
        }
        overlay_ms = (plat::now_us() - to) / 1000.f;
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
