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
#include <psp2/ctrl.h>
#include <psp2/power.h>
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
#include "viewmodel.h"
#include "health_panel.h"
#include "../game/weapon.h"
#include "../render/fog_math.h"
#include "../platform/file.h"
#include "../platform/input.h"
#include "../platform/log.h"
#include "../platform/timer.h"
#include "../game/collision.h"
#include "../game/entities.h"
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
#include "../game/navmesh.h"

// Note: no _newlib_heap_size_user override. Reserving a 128 MB newlib heap made vglInit()
// fail in Vita3K (vitaGL builds its RAM pool from the remaining user memory). Textures live
// in vitaGL's GPU pools; the newlib heap only holds one .vtex file at a time while loading.

namespace {

constexpr int kScreenW = 960, kScreenH = 544;
constexpr const char* kDataDir = "ux0:data/l4d2vita";
constexpr const char* kVersion = "0.29.0 (task 18: pistol and shove, infected die, glass breaks)";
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
}  // namespace

int main() {
    char log_path[128];
    snprintf(log_path, sizeof log_path, "%s/log.txt", kDataDir);
    plat::log_init(log_path);
    LOGI("L4D2 Vita viewer %s starting", kVersion);

    // vglInit*() returns GL_TRUE only when the resolution fell back (it does not report
    // success). Plain vglInit() would also enable 4x MSAA; start without MSAA.
    const uint64_t t_init = plat::now_us();
    // GXM's parameter buffer stays at vitaGL's default (16 MB): 32 MB was measured in task 14d
    // (0.20.3) and changed nothing on 300k-triangle frames while costing 16 MB of VRAM.
    if (vglInitExtended(0x800000, kScreenW, kScreenH, 0x1000000, SCE_GXM_MULTISAMPLE_NONE))
        LOGI("vitaGL: display resolution fell back below %dx%d", kScreenW, kScreenH);
    vglWaitVblankStart(GL_TRUE);
    LOGI("vitaGL ready in %.0f ms: free VRAM %u KB, RAM %u KB", (plat::now_us() - t_init) / 1000.0,
         static_cast<unsigned>(vglMemFree(VGL_MEM_VRAM) / 1024), static_cast<unsigned>(vglMemFree(VGL_MEM_RAM) / 1024));
    plat::input_init();
    {
        const Clocks c = Clocks::now();
        LOGI("clocks at start: cpu %d bus %d gpu %d xbar %d MHz", c.cpu, c.bus, c.gpu, c.xbar);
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
        chars.init(kDataDir, render::TexFilter::Bilinear);
        LOGI("characters %s in %.0f ms, VRAM %ld KB consumed", chars.active() ? "ready" : "unavailable", (plat::now_us() - tc) / 1000.0,
             static_cast<long>((static_cast<long long>(vram0) - static_cast<long long>(vglMemFree(VGL_MEM_VRAM))) / 1024));
    }
    float chars_ms = 0;
    render::CharacterDrawStats cs;

    // Task 18: the pistol (rules from the game's weapon script, drawn with the Gambler's arms:
    // the c1 survivors' Nick; [Data] survivor script CharacterViewmodelAddon).
    static demo::ViewModel vm;
    weapon::Script wscript;
    {
        char wp[160];
        snprintf(wp, sizeof wp, "%s/scripts/weapon_pistol.txt", kDataDir);
        plat::FileData wf;
        const bool have = plat::read_file(wp, &wf) && weapon::parse_script(reinterpret_cast<const char*>(wf.data), wf.size, &wscript);
        wf.release();
        LOGI("weapon: %s (damage %.0f, cycle %.3f s, clip %d, range modifier %.2f)", have ? "scripts/weapon_pistol.txt" : "built-in pistol values",
             wscript.damage, wscript.cycle_time, wscript.clip_size, wscript.range_modifier);
    }
    if (shaders_ok) vm.init(kDataDir, "v_pistolA", "v_arms_gambler_new", render::TexFilter::Bilinear);
    weapon::State wstate;
    const weapon::ShoveTuning shove_tune;
    if (vm.active()) {  // [SDK] reloads last as long as the viewmodel's reload sequences
        if (vm.duration("ACT_VM_RELOAD") > 0) wstate.reload_time = vm.duration("ACT_VM_RELOAD");
        if (vm.duration("ACT_VM_RELOAD_EMPTY") > 0) wstate.reload_empty_time = vm.duration("ACT_VM_RELOAD_EMPTY");
    }
    weapon::Events wev;
    uint32_t shot_rng = 0x9e3779b9u;
    unsigned shots_fired = 0, shots_hit = 0, headshots = 0, shoved = 0, broken = 0;

    MapList maps;
    scan_maps(maps);
    int map_idx = 0;
    for (int i = 0; i < maps.count; ++i)
        if (strcmp(maps.names[i], "c1m1_rooftop") == 0) map_idx = i;
    LoadedMap map;
    rcam::Camera cam;
    coll::World collision;
    // Task 24: the map's entities (scripting: buttons, doors, the elevator, triggers).
    static ent::System ents;
    ents.log = [](const char* line) { LOGI("%s", line); };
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
    health_panel.load(kDataDir);
    // Hints fading in and out, by lesson caption and target [Ours: the game fades over
    // locator_fade_time; its default is not in the binary's strings, 0.3 s here].
    struct ShownHint {
        instr::Hint h;
        float alpha = 0;
        bool live = false;
    };
    static std::vector<ShownHint> shown_hints;
    // Passes the entities' game events to the instructor and runs it for this tick.
    auto run_instructor = [&](float dt, const instr::View& iv) {
        for (const ent::GameEvent& ev : ents.events()) instructor.event(ev, ents);
        ents.events().clear();
        instructor.update(dt, iv, ents);
    };
    auto start_entities = [&]() {
        world.set_entity_states(nullptr, 0, nullptr, 0);
        const uint64_t te = plat::now_us();
        if (!map.ok || !ents.init(map.view, &collision)) {
            ents.clear();
            LOGI("entities: none in this map (converted before v10?)");
            return;
        }
        world.set_entity_states(ents.model_states(), ents.model_count(), ents.prop_states(), ents.prop_count());
        instructor.start(ents);
        LOGI("entities started in %.2f ms", (plat::now_us() - te) / 1000.0);
    };
    // Task 17: the survivor (movement, health rules, view effects).
    player::Player pl;
    const move::State& player = pl.mv;
    unsigned claw_hits = 0;  // since the last perf line
    float claw_taken = 0;
    bool walk = true;  // walking with collision; TRIANGLE switches to free flight
    // Player-clip brushes are invisible walls the game uses for map bounds and to back props.
    // We draw no props, so by default the viewer ignores them (L toggles them in walk mode).
    bool clips = false;
    pl.mp.mask = vmapfmt::MASK_PLAYERSOLID & ~vmapfmt::CONTENTS_PLAYERCLIP;
    // Puts the player on the map's spawn (eye position stored in the .vmap).
    auto respawn = [&]() {
        if (ents.stats().entities) ents.log_ignored();
        start_entities();  // the map's scripts start over
        cam = map.spawn;
        const float feet[3] = {map.spawn.pos.x, map.spawn.pos.y, map.spawn.pos.z - pl.mp.eye_height};
        player::spawn(pl, feet, cam.yaw_deg, collision);
        pl.pitch = cam.pitch_deg;
        chars.clear();
        weapon::Events e;
        weapon::deploy(&wstate, wscript, &e);
        if (vm.active()) vm.play("ACT_VM_DEPLOY");
        LOGI("spawn at (%.0f %.0f %.0f), on ground %d, stuck %d", player.pos[0], player.pos[1], player.pos[2], player.on_ground,
             player.stuck);
    };
    auto enter_map = [&](const char* name) {
        if (ents.stats().entities) ents.log_ignored();
        ents.clear();  // points into the old map buffer
        world.set_entity_states(nullptr, 0, nullptr, 0);
        collision.clear();  // points into the old map buffer
        sky.clear();
        if (!load_map(map, name, world, textures)) return;
        sky.set(textures, map.view.header->sky_texture);
        LOGI("sky: %s", sky.has_sky() ? "2D skybox" : "none");
        const uint64_t t0 = plat::now_us();
        collision.init(map.view);
        LOGI("collision: %u brushes (%u brush models), grid built in %.2f ms", collision.brush_count(), collision.model_count(),
             (plat::now_us() - t0) / 1000.0);
        LOGI("map %s loaded: free VRAM %u KB, RAM %u KB", name, static_cast<unsigned>(vglMemFree(VGL_MEM_VRAM) / 1024),
             static_cast<unsigned>(vglMemFree(VGL_MEM_RAM) / 1024));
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
    bool select_chord = false;  // SELECT was used in a chord: its release does not toggle the overlay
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
    // GPU time, sampled (task 14d): every kGpuSampleEvery frames the GPU is drained before the
    // frame and waited for after it is submitted, so the wait is that frame's GPU work. A
    // sampled frame loses the CPU/GPU overlap and may miss one vsync. [Ours] diagnostic.
    constexpr uint64_t kGpuSampleEvery = 30;
    float gpu_sum = 0, gpu_max = 0;
    int gpu_n = 0;
    GpuBreakdown gb;

    for (;;) {
        const int gb_cfg = gb.active() ? gb.config() : -1;  // breakdown configuration this frame
        const bool gpu_sample = gb_cfg >= 0 || frames % kGpuSampleEvery == 0;
        if (gpu_sample) glFinish();  // nothing of the previous frame still on the GPU
        const uint64_t t = plat::now_us();
        const float dt_ms = stats.tick(t);
        if (stats.reports() != last_report && stats.reports() % 10 == 0) {
            last_report = stats.reports();
            const Clocks clk = Clocks::now();
            LOGI("perf: %.1f fps, avg %.2f ms, min %.2f, max %.2f, cpu %.2f ms (move %.3f ms) | %u/%u chunks (pvs %s: %u culled, cluster %d), props %u/%u (%u pvs culled; %u draws, %u tris), %u draws, %u tris, "
                 "%u binds, %u prog | gpu %.2f ms avg, %.2f max (%d samples) | clocks %d/%d/%d/%d | infected %d (calm %d wander %d chase %d attack %d lost %d) %u tris ai %.2f pose %.2f (%d in view, %d threads) draw %.2f, "
                 "events %u footsteps %u | %s%s pos (%.0f %.0f %.0f) yaw %.0f pitch %.0f ground %d | %s%s, %s, overlay %s, vsync %s",
                 stats.fps(), stats.avg_ms(), stats.min_ms(), stats.max_ms(), cpu_ms, move_ms, ds.chunks_drawn, ds.chunks_total,
                 world.tweaks().pvs ? "on" : "off", ds.chunks_pvs_culled, ds.view_cluster, ds.props_drawn, ds.props_total, ds.props_pvs_culled,
                 ds.prop_draws, ds.prop_triangles,
                 ds.draws, ds.triangles, ds.texture_binds, ds.program_switches, gpu_n ? gpu_sum / gpu_n : 0.f, gpu_max, gpu_n, clk.cpu, clk.bus, clk.gpu, clk.xbar, chars.stats().agents, chars.calm(), chars.stats().by_state[1],
                 chars.chasing(), chars.stats().by_state[7], chars.stats().by_state[8], cs.triangles, chars.stats().behaviour_ms,
                 chars.stats().pose_ms, chars.stats().posed, chars.stats().pose_threads, chars_ms, chars.stats().events, chars.stats().footsteps, walk ? "walk" : "fly", clips ? "+clips" : "", cam.pos.x, cam.pos.y, cam.pos.z,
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
            // The background log writer's slowest calls since the last perf line.
            const plat::LogStats ls = plat::log_stats();
            plat::log_reset_max();
            gpu_sum = gpu_max = 0;
            gpu_n = 0;
            LOGI("log io: printf max %.1f ms, write max %.1f ms, %u bytes, %u dropped", ls.printf_max_ms, ls.write_max_ms, ls.bytes,
                 ls.dropped);
        }
        // The perf line covers only its last window: report every long frame.
        if (!benching && dt_ms > 100.f) LOGI("hitch: %.0f ms frame (previous frame cpu %.2f ms)", dt_ms, cpu_ms);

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
        if ((in.released & SCE_CTRL_SELECT) && !(in.held & SCE_CTRL_START)) {
            if (!select_chord) full_overlay = !full_overlay;
            select_chord = false;
        }
        if ((in.pressed & SCE_CTRL_DOWN) && (in.held & SCE_CTRL_SELECT)) {  // task 16b-2: PVS on/off (A/B)
            select_chord = true;
            world.tweaks().pvs = !world.tweaks().pvs;
            LOGI("pvs -> %s", world.tweaks().pvs ? "on" : "off");
        } else if (in.pressed & SCE_CTRL_DOWN) {  // TEXTURED, TEXTURED without fog, MATERIAL, NORMALS, CHUNKS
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
        if ((in.pressed & SCE_CTRL_CIRCLE) && (in.held & SCE_CTRL_SELECT)) {
            select_chord = true;
            respawn();
        } else if (in.pressed & SCE_CTRL_CIRCLE) {
            if (walk && pl.life != player::Life::Dead) use_pressed = true;
            else respawn();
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
        if (walk && (in.pressed & SCE_CTRL_CROSS) && (in.held & SCE_CTRL_SELECT)) {
            select_chord = true;
            chars.clear();
            LOGI("infected: cleared");
        }
        if (in.pressed & SCE_CTRL_TRIANGLE) {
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
            player::Input pin;
            pin.forward = -in.ly;
            pin.right = in.lx;
            pin.look_x = in.rx;
            pin.look_y = in.ry;
            pin.jump = (in.pressed & SCE_CTRL_CROSS) && !(in.held & SCE_CTRL_SELECT);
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
                pv.eye[0] = cam.pos.x;
                pv.eye[1] = cam.pos.y;
                pv.eye[2] = cam.pos.z;
                const float yr = pl.yaw * 3.14159265f / 180.f, pr = pl.pitch * 3.14159265f / 180.f;
                pv.fwd[0] = cosf(pr) * cosf(yr);
                pv.fwd[1] = cosf(pr) * sinf(yr);
                pv.fwd[2] = -sinf(pr);
                pv.use = use_pressed;
                pv.ground_model = pl.mv.on_ground ? pl.mv.ground_model : -1;
                ent::Effects fx;
                ents.update(dt, pv, &fx);
                for (int a = 0; a < 3; ++a) pl.mv.pos[a] += fx.carry[a];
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
                instr::View iv;
                iv.present = true;
                memcpy(iv.eye, pv.eye, sizeof iv.eye);
                memcpy(iv.fwd, pv.fwd, sizeof iv.fwd);
                memcpy(iv.feet, pv.feet, sizeof iv.feet);
                iv.health = pl.health;
                iv.use_target = fx.use_target;
                run_instructor(dt, iv);
            }
            const uint64_t tm = plat::now_us();
            player::update(pl, pin, dt, collision);
            move_ms = (plat::now_us() - tm) / 1000.f;
            if (pl.life != before) LOGI("player: %s -> %s", player::life_name(before), player::life_name(pl.life));
            // Task 18: the pistol. [Bin]/[SDK] an incapacitated survivor still fires a pistol
            // but cannot shove; the dead do neither.
            {
                weapon::Input wi;
                const bool sel = (in.held & SCE_CTRL_SELECT) != 0;
                const bool can = pl.life != player::Life::Dead;
                wi.fire = can && !sel && (in.held & SCE_CTRL_RTRIGGER);
                wi.shove = can && pl.life == player::Life::Alive && !sel && (in.held & SCE_CTRL_LTRIGGER);
                wi.reload = can && !sel && (in.pressed & SCE_CTRL_SQUARE);
                wi.in_air = !pl.mv.on_ground;
                wi.speed = sqrtf(pl.mv.vel[0] * pl.mv.vel[0] + pl.mv.vel[1] * pl.mv.vel[1]);
                weapon::update(&wstate, wscript, shove_tune, wi, dt, &wev);
                if (wev.punch > 0) pl.punch[0] -= wev.punch;  // [Data] VerticalPunch: the view kicks up
                if (wev.anim != weapon::Anim::None && vm.active())
                    // [Data] v_pistolA's last-shot sequence "fire_last" has no activity of its own.
                    vm.play(weapon::anim_activity(wev.anim), wev.anim == weapon::Anim::FireLast ? "fire_last" : nullptr);
            }
            if (map.ok && player.pos[2] < map.view.header->bounds_min[2] - 1024.f) {
                LOGI("fell out of the region at (%.0f %.0f %.0f): respawn", player.pos[0], player.pos[1], player.pos[2]);
                respawn();
            }
            // Camera from the survivor's eye, with the hit kick and the incapacitated roll.
            cam.pos = {player.pos[0], player.pos[1], player.pos[2] + player::eye_height(pl)};
            cam.yaw_deg = pl.yaw + pl.punch[1];
            cam.pitch_deg = pl.pitch + pl.punch[0];
            cam.roll_deg = player::view_roll(pl);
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
        world.tweaks().skip = gb_cfg >= 0 ? GpuBreakdown::kWorldSkip[gb_cfg] : 0;
        const uint64_t tw = plat::now_us();
        world.draw(vp, eye, shade, textures, &ds);
        world_ms = (plat::now_us() - tw) / 1000.f;

        // Task 14c: infected (behaviour and posing on the CPU, skinning on the GPU).
        cs = render::CharacterDrawStats();
        if (chars.active() && map.ok) {
            chars.update(dt, collision, map.nav.ok() ? &map.nav : nullptr, player.pos, player::eye_height(pl),
                             pl.life != player::Life::Alive, &vp);
            // Task 19: the infected's claw hits and their hulls.
            if (walk && pl.life != player::Life::Dead) {
                float from[demo::kMaxAgents * 2][3];
                const int nh = chars.take_hits(from, demo::kMaxAgents * 2);
                for (int h = 0; h < nh; ++h) {
                    dmg::Info d;
                    d.amount = tune::common_claw_damage(pl.difficulty, pl.life == player::Life::Incapacitated);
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
                if (chars.push_out(feet, pl.mp.hull_maxs[0], pl.mp.hull_maxs[2])) {
                    // Only as far as the world lets the hull go.
                    coll::Trace tr;
                    collision.trace(pl.mv.pos, feet, pl.mp.hull_mins, pl.mp.hull_maxs, pl.mp.mask, &tr);
                    if (!tr.start_solid) memcpy(pl.mv.pos, tr.end, sizeof tr.end);
                }
            }
            // Task 18/19: this step's shots and shove, against the bones just posed.
            if (walk && (wev.shots > 0 || wev.shove)) {
                const rcam::Basis bs = rcam::basis(cam);
                const float eye_p[3] = {cam.pos.x, cam.pos.y, cam.pos.z};
                const float fwd[3] = {bs.fwd.x, bs.fwd.y, bs.fwd.z};
                for (int sh = 0; sh < wev.shots; ++sh) {
                    // [Ours] spread: a uniform point in a cone of `spread` degrees (diameter).
                    const float r1 = static_cast<float>(anim::next_random(&shot_rng) >> 8) / 16777216.f;
                    const float r2 = static_cast<float>(anim::next_random(&shot_rng) >> 8) / 16777216.f;
                    const float rad = tanf(wev.spread * 0.5f * 3.14159265f / 180.f) * sqrtf(r1), ang = r2 * 6.2831853f;
                    float dir[3];
                    for (int k = 0; k < 3; ++k) {
                        const float rv = k == 0 ? bs.right.x : k == 1 ? bs.right.y : bs.right.z;
                        const float uv = k == 0 ? bs.up.x : k == 1 ? bs.up.y : bs.up.z;
                        dir[k] = fwd[k] + rv * rad * cosf(ang) + uv * rad * sinf(ang);
                    }
                    const float dl = sqrtf(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
                    float a0[3], end[3];
                    for (int k = 0; k < 3; ++k) {
                        dir[k] /= dl;
                        a0[k] = eye_p[k];
                        end[k] = eye_p[k] + dir[k] * wscript.range;  // [Data] "Range"
                    }
                    ++shots_fired;
                    float travelled = 0;
                    // Up to 4 breakables on the way (the bullet goes on through broken glass [Ours]).
                    for (int seg = 0; seg < 4; ++seg) {
                        coll::Trace tr;
                        const float zero[3] = {0, 0, 0};
                        collision.trace(a0, end, zero, zero, vmapfmt::MASK_SHOT, &tr);
                        float bf = 1.f;
                        const int bp = ents.stats().entities ? ents.trace_breakable(a0, end, &bf) : -1;
                        float inf_f = 1.f;
                        int group = 0;
                        const int hit = chars.trace(a0, end, &inf_f, &group);
                        const float seg_len = sqrtf((end[0] - a0[0]) * (end[0] - a0[0]) + (end[1] - a0[1]) * (end[1] - a0[1]) + (end[2] - a0[2]) * (end[2] - a0[2]));
                        const float world_f = tr.fraction;
                        const int brush_ent = tr.fraction < 1.f && tr.model >= 0 ? ents.model_entity(tr.model) : -1;
                        if (hit >= 0 && inf_f <= world_f && (bp < 0 || inf_f <= bf)) {
                            const float dist = travelled + inf_f * seg_len;
                            const bool head = group == 1;  // [Bin] hit group 1 is the head
                            const float amount = weapon::damage_at(wscript, dist) * (head ? 1.f : tune::non_head_damage_factor(pl.difficulty));
                            const bool died = chars.damage(hit, amount, head, eye_p);
                            ++shots_hit;
                            if (head) ++headshots;
                            if (died) LOGI("shot: infected %d killed (%s, %.0f damage at %.0f units)", hit, head ? "headshot" : "body", amount, dist);
                            break;
                        }
                        const bool prop_first = bp >= 0 && bf <= world_f;
                        const int be = prop_first ? bp : brush_ent;
                        const float f = prop_first ? bf : world_f;
                        if (be >= 0 && ents.damage(be, weapon::damage_at(wscript, travelled + f * seg_len))) {
                            ++broken;
                            travelled += f * seg_len;
                            for (int k = 0; k < 3; ++k) a0[k] += (end[k] - a0[k]) * f + dir[k] * 1.f;
                            continue;
                        }
                        break;  // the world (or something unbreakable) stopped it
                    }
                }
                if (wev.shove) {
                    const int n = chars.shove(eye_p, fwd, shove_tune.range, shove_tune.cone_cos);
                    shoved += static_cast<unsigned>(n);
                    if (n) LOGI("shove: %d infected", n);
                }
            }
            wev = weapon::Events();
            const uint64_t tch = plat::now_us();
            const vmapfmt::Fog& wf = world.fog();
            float fogp[3];
            rmath::fog_params(wf.enabled && world.tweaks().fog && shade == render::ShadeMode::Textured, wf.start, wf.end, wf.max_density, fogp);
            if (gb_cfg < 0 || GpuBreakdown::kDrawInfected[gb_cfg]) chars.draw(vp, fogp, wf.color, &cs);
            chars_ms = (plat::now_us() - tch) / 1000.f;
        }

        // Task 18: the weapon in the survivor's hands, over everything else in the world.
        if (vm.active()) {
            vm.update(dt);
            if (walk && pl.life != player::Life::Dead && gb_cfg < 0) {
                // [Bin] cl_viewmodelfovsurvivor 51 against cl_fov 90: the same ratio of
                // half-angle tangents as the world's projection.
                const float world_vfov = rmath::vfov_from_hfov(90.f * 3.14159265f / 180.f, aspect);
                const float vm_vfov = 2.f * atanf(tanf(world_vfov * 0.5f) * tanf(51.f * 0.5f * 3.14159265f / 180.f));
                const rmath::Mat4 vproj = rmath::perspective(vm_vfov, aspect, 1.f, 1024.f);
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
            }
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
            // Health, large at the bottom left until the HUD (task 20), so it reads while hits
            // kick the view.
            if (walk) {
                const float hsz = 5, font_adv = 4;  // 3x5 font, 4 pixels per character
                const float hy = kScreenH - (full_overlay ? 3 * lh + 12 : 0) - 7 * hsz - 10;
                const bool down = pl.life != player::Life::Alive;
                const uint32_t col = pl.life == player::Life::Dead ? rgba(255, 80, 80)
                                     : down                         ? rgba(255, 160, 80)
                                     : player::limping(pl)          ? rgba(255, 230, 90)
                                                                    : rgba(140, 255, 140);
                render::debug_rect(4, hy - 6, 16 + 15 * font_adv * hsz, 5 * hsz + 12, rgba(0, 0, 0, 140));  // fits "DEAD  O RESPAWN"
                if (pl.life == player::Life::Dead)
                    render::debug_text(12, hy, hsz, col, "DEAD  O RESPAWN");
                else if (down)
                    render::debug_textf(12, hy, hsz, col, "DOWN %.0f", pl.incap_health);
                else if (pl.temp_health >= 0.5f)
                    render::debug_textf(12, hy, hsz, col, "HP %.0f +%.0f", pl.health, pl.temp_health);
                else
                    render::debug_textf(12, hy, hsz, col, "HP %.0f", pl.health);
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
        // Task 19: the survivor's health panel (bottom left, the game's own layout and images).
        if (walk && health_panel.ok() && gb_cfg < 0 && !overlay_off) {
            render::hud_begin(kScreenW, kScreenH);
            health_panel.draw(pl, kScreenW, kScreenH);
            render::hud_end();
        }
        overlay_ms = (plat::now_us() - to) / 1000.f;
        cpu_ms = (plat::now_us() - t) / 1000.f;  // CPU time to build/submit the frame
        if (gpu_sample) {
            // vitaGL hands the scene to the GPU here; its end is when the GPU is done.
            const uint64_t tg = plat::now_us();
            glFinish();
            const float g = (plat::now_us() - tg) / 1000.f;
            if (gb_cfg >= 0) {
                glDisable(GL_SCISSOR_TEST);
                world.tweaks().skip = 0;
                if (gb.add(g)) {
                    gb.report(cam.pos.x, cam.pos.y, cam.pos.z, cam.yaw_deg, cam.pitch_deg, ds.triangles, chars.stats().posed, cs.triangles);
                }
            } else {
                gpu_sum += g;
                if (g > gpu_max) gpu_max = g;
                ++gpu_n;
            }
        }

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
