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
#include <malloc.h>
#include <string.h>
#include <vitaGL.h>

#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>

#include "bench.h"
#include "infected_crowd.h"
#include "viewmodel.h"
#include "health_panel.h"
#include "menu.h"
#include "menu_draw.h"
#include "../game/weapon.h"
#include "../game/particles.h"
#include "../game/sound.h"
#include "../game/soundscape.h"
#include "../platform/audio.h"
#include "../render/particle_renderer.h"
#include "../render/fog_math.h"
#include "../platform/file.h"
#include "../platform/input.h"
#include "../platform/log.h"
#include "../platform/timer.h"
#include "../game/collision.h"
#include "../game/director.h"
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
constexpr const char* kVersion = "0.40.0 (director, saferoom fix)";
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
        snprintf(m.status, sizeof m.status, "%s: READ FAILED 0x%08X%s", name, static_cast<unsigned>(code),
                 code == -1 ? " (OUT OF MEMORY)" : "");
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
    LOGI("Left 4 Dead 2 Vita %s starting", kVersion);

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
    // The loading screen (app0:loading.rgb565, 960x544 RGB565, from the user's art) while the
    // game loads and between maps. Its texture is freed again after each load (VRAM is tight).
    static GLuint loading_tex = 0;
    auto show_loading = [&]() {
        if (!loading_tex) {
            plat::FileData lf;
            if (plat::read_file("app0:loading.rgb565", &lf) && lf.size == static_cast<size_t>(kScreenW) * kScreenH * 2) {
                glGenTextures(1, &loading_tex);
                glBindTexture(GL_TEXTURE_2D, loading_tex);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, kScreenW, kScreenH, 0, GL_RGB, GL_UNSIGNED_SHORT_5_6_5, lf.data);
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
    // Task 25: particle effects (pcfconv's particles/effects.vpcf): the weapon's muzzle flash
    // and the infected's blood.
    static particles::System fx;
    static plat::FileData fx_file;
    static render::ParticleRenderer fx_renderer;
    bool fx_ok = false;
    {
        char pp[160];
        snprintf(pp, sizeof pp, "%s/particles/effects.vpcf", kDataDir);
        const char* e = "no file (run pcfconv)";
        if (shaders_ok && plat::read_file(pp, &fx_file) && fx.load(fx_file.data, fx_file.size, &e)) {
            fx_ok = fx_renderer.init();
            e = fx_ok ? "" : "program failed";
            if (fx_ok) fx_renderer.load(kDataDir, fx.view());
        }
        LOGI("particles: %s %s%s (%u systems)", pp, fx_ok ? "ready" : "unavailable: ", fx_ok ? "" : e,
             fx_ok ? static_cast<unsigned>(fx.view().header->systems.count) : 0u);
    }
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
        }
        const snd::Stats ss = sounds.stats();
        LOGI("sound: %s %s%s in %.0f ms (%u scripts, %u KB preloaded)", sp, snd_ok ? "ready" : "unavailable: ", snd_ok ? "" : e,
             (plat::now_us() - ts) / 1000.0, sounds.ready() ? static_cast<unsigned>(sounds.view().header->scripts.count) : 0u,
             static_cast<unsigned>(ss.resident_bytes / 1024));
    }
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
    // Sound owners ([SDK] a sound replaces the one on its owner's channel): map entities by
    // index, then the player, then the infected by slot. [Ours]
    constexpr int kSndPlayer = 1 << 20, kSndInfected = kSndPlayer + 1;
    auto play_at = [&](const char* name, int owner, const float* pos, const char* gender = nullptr) {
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
        return sounds.play(name, p);
    };
    float reload_snd_t = -1;  // seconds into the reload gesture's sounds, -1 = none
    int reload_snd_next = 0;
    int muzzle_fx = 0;      // the latest muzzle flash (moved with the weapon)
    int fx_peak = 0;        // most particles alive since the last perf line
    float fx_ms_max = 0;    // slowest particle update since the last perf line
    float fx_draw_ms_max = 0;           // slowest particle draw (CPU side) since the last perf line
    uint32_t fx_drawn_max = 0, fx_draws_max = 0;  // most particles / draw calls in one frame
    weapon::State wstate;
    const weapon::ShoveTuning shove_tune;
    if (vm.active()) {  // [SDK] reloads last as long as the viewmodel's reload sequences
        if (vm.duration("ACT_VM_RELOAD") > 0) wstate.reload_time = vm.duration("ACT_VM_RELOAD");
        if (vm.duration("ACT_VM_RELOAD_EMPTY") > 0) wstate.reload_empty_time = vm.duration("ACT_VM_RELOAD_EMPTY");
    }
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
    health_panel.load(kDataDir, &hud_icons);
    // The front end (menu.h): the game's UI strings (the base file, then the update's), the
    // campaigns hudconv listed, which of their chapters are on the memory card, and its art.
    static menu::Menu ui;
    static menu::Strings ui_strings;
    static menu::Art ui_art;
    {
        for (const char* sf : {"resource/l4d360ui_english.txt", "resource/l4d360ui_tu_english.txt"}) {
            char sp2[160];
            snprintf(sp2, sizeof sp2, "%s/%s", kDataDir, sf);
            plat::FileData f;
            if (plat::read_file(sp2, &f)) ui_strings.load(f.data, f.size);
            else LOGI("menu: no %s (run hudconv)", sp2);
            f.release();
        }
        char mp[160];
        snprintf(mp, sizeof mp, "%s/resource/menu_missions.txt", kDataDir);
        plat::FileData f;
        if (plat::read_file(mp, &f)) ui.campaigns = menu::parse_missions(reinterpret_cast<const char*>(f.data), f.size);
        else LOGI("menu: no %s (run hudconv)", mp);
        f.release();
        int avail = 0, total = 0;
        for (menu::Campaign& c : ui.campaigns)
            for (menu::Chapter& ch : c.chapters) {
                ++total;
                for (int i = 0; i < maps.count && !ch.available; ++i) ch.available = strcmp(maps.names[i], ch.map.c_str()) == 0;
                avail += ch.available;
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
                if (id) sounds.stop(id);
                snd::PlayParams p;
                p.entity = c.entity;
                p.pos = c.everywhere ? nullptr : c.pos;
                p.volume = c.volume;
                // A bare wave takes the entity's level and pitch; a script keeps its own.
                const size_t n = c.name.size();
                if (n > 4 && strcasecmp(c.name.c_str() + n - 4, ".wav") == 0) {
                    p.soundlevel = c.soundlevel;
                    p.pitch = c.pitch;
                } else if (c.everywhere) {
                    p.soundlevel = 0;
                }
                id = sounds.play(c.name.c_str(), p);
                if (!id)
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
        world.set_entity_states(ents.model_states(), ents.model_count(), ents.prop_states(), ents.prop_count());
        instructor.start(ents);
        // [Data] func_simpleladder: a brush volume with its outward normal ("normal.x/y/z") and
        // the team that may climb it. Only 0 and 2 occur in the campaigns; the many team 2
        // ladders on each map stand behind player clips (on c2m1, 12 of 14 tall ones), so 2 is
        // the infected's and the survivor climbs team 0 (any) [Obs]. Ladders whose normal is not
        // roughly level are left out (no face to climb along).
        ladders.clear();
        for (uint32_t m = 0; m < map.view.header->brush_models.count; ++m) {
            const int e = static_cast<int>(map.view.brush_models[m].entity);
            if (!ents.is_class(e, "func_simpleladder")) continue;
            const std::string team = ents.value(e, "team");
            if (!team.empty() && team != "0") continue;
            move::Ladder L;
            L.model = m;
            L.normal[0] = static_cast<float>(atof(ents.value(e, "normal.x").c_str()));
            L.normal[1] = static_cast<float>(atof(ents.value(e, "normal.y").c_str()));
            L.normal[2] = static_cast<float>(atof(ents.value(e, "normal.z").c_str()));
            const float len = sqrtf(L.normal[0] * L.normal[0] + L.normal[1] * L.normal[1] + L.normal[2] * L.normal[2]);
            if (len < 1e-3f || fabsf(L.normal[2]) / len > 0.7f) continue;
            for (float& c : L.normal) c /= len;
            ladders.push_back(L);
        }
        LOGI("ladders: %zu", ladders.size());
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
        // [Data] anim_gambler.mdl Unholster_Standing_Pistol: Survivor.Unholster_Pistol at its start.
        play_at("Survivor.Unholster_Pistol", kSndPlayer, nullptr);
        LOGI("spawn at (%.0f %.0f %.0f), on ground %d, stuck %d", player.pos[0], player.pos[1], player.pos[2], player.on_ground,
             player.stuck);
    };
    auto enter_map = [&](const char* name) {
        if (ents.stats().entities) ents.log_ignored();
        ents.clear();  // points into the old map buffer
        world.set_entity_states(nullptr, 0, nullptr, 0);
        collision.clear();  // points into the old map buffer
        sky.clear();
        show_loading();
        // [SDK] precache per map: free the last map's preloaded sounds before the new map's
        // file takes the heap, then keep the ones this map names.
        if (snd_ok) sounds.precache(nullptr, 0);
        const bool loaded = load_map(map, name, world, textures);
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
        }
        hide_loading();
        if (!loaded) return;
        sky.set(textures, map.view.header->sky_texture);
        LOGI("sky: %s", sky.has_sky() ? "2D skybox" : "none");
        const uint64_t t0 = plat::now_us();
        collision.init(map.view);
        LOGI("collision: %u brushes (%u brush models), grid built in %.2f ms", collision.brush_count(), collision.model_count(),
             (plat::now_us() - t0) / 1000.0);
        LOGI("map %s loaded: free VRAM %u KB, RAM %u KB, heap in use %u KB of 131072", name,
             static_cast<unsigned>(vglMemFree(VGL_MEM_VRAM) / 1024), static_cast<unsigned>(vglMemFree(VGL_MEM_RAM) / 1024),
             static_cast<unsigned>(mallinfo().uordblks / 1024));
        respawn();
        // The director's flow runs from where the chapter starts.
        if (map.nav.ok()) {
            map.nav.compute_flow(map.nav.find_area(player.pos));
            LOGI("nav flow: %.0f units from the start to the farthest area", map.nav.max_flow());
        }
        dir.start(ui.difficulty(), static_cast<uint32_t>(plat::now_us()) | 1u);
    };
    // Leaves the map for the main menu: everything that points into it goes, and its sounds.
    auto leave_map = [&]() {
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
        LOGI("left the map: free VRAM %u KB, RAM %u KB, heap in use %u KB", static_cast<unsigned>(vglMemFree(VGL_MEM_VRAM) / 1024),
             static_cast<unsigned>(vglMemFree(VGL_MEM_RAM) / 1024), static_cast<unsigned>(mallinfo().uordblks / 1024));
    };
    // The game opens on the main menu (a benchmark script loads its own maps).
    if (shaders_ok) ui.open(menu::Screen::Main);
    hide_loading();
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
        ui.open(menu::Screen::None);
        vsync = false;
        vglWaitVblankStart(GL_FALSE);
        bench_apply();
    }
    float world_ms = 0, overlay_ms = 0;
    // The end of a chapter: the screen fades to black, then the next map loads. [Obs] the game
    // fades out once the saferoom door shuts; [Ours] 1.5 s, no scoreboard yet.
    constexpr float kTransitionFade = 1.5f;
    std::string transition_map;
    float transition_t = 0;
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
                 "%u binds, %u prog | gpu %.2f ms avg, %.2f max (%d samples) | clocks %d/%d/%d/%d | infected %d (calm %d wander %d chase %d attack %d lost %d) %u tris ai %.2f pose %.2f (%d in view, %d pvs culled, %d threads) draw %.2f, "
                 "events %u footsteps %u | %s%s pos (%.0f %.0f %.0f) yaw %.0f pitch %.0f ground %d | %s%s, %s, overlay %s, vsync %s",
                 stats.fps(), stats.avg_ms(), stats.min_ms(), stats.max_ms(), cpu_ms, move_ms, ds.chunks_drawn, ds.chunks_total,
                 world.tweaks().pvs ? "on" : "off", ds.chunks_pvs_culled, ds.view_cluster, ds.props_drawn, ds.props_total, ds.props_pvs_culled,
                 ds.prop_draws, ds.prop_triangles,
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
        // The menus (menu.h) take the pad while open; START in a game opens the pause menu.
        if (ui.active()) {
            menu::Input mi;
            mi.up = (in.pressed & SCE_CTRL_UP) != 0;
            mi.down = (in.pressed & SCE_CTRL_DOWN) != 0;
            mi.left = (in.pressed & SCE_CTRL_LEFT) != 0;
            mi.right = (in.pressed & SCE_CTRL_RIGHT) != 0;
            mi.confirm = (in.pressed & SCE_CTRL_CROSS) != 0;
            mi.back = (in.pressed & SCE_CTRL_CIRCLE) != 0;
            mi.start = (in.pressed & SCE_CTRL_START) && !(in.held & SCE_CTRL_SELECT);
            const menu::Action act = ui.update(mi, dt_ms > 0 && dt_ms < 100 ? dt_ms / 1000.f : 1.f / 60.f);
            if (act == menu::Action::Quit) {
                LOGI("exit requested (menu)");
                break;
            }
            if (act == menu::Action::StartMap) {
                char mname[64];
                snprintf(mname, sizeof mname, "%s", ui.start_map());
                for (int i = 0; i < maps.count; ++i)
                    if (strcmp(maps.names[i], mname) == 0) map_idx = i;
                LOGI("menu: single player %s (difficulty %d, character %d: placeholders)", mname, ui.difficulty(), ui.character());
                enter_map(mname);
                if (!map.ok) ui.open(menu::Screen::Main);
            }
            if (act == menu::Action::ExitToMain) leave_map();
            in = plat::InputState();
        } else if (map.ok && (in.pressed & SCE_CTRL_START) && !(in.held & SCE_CTRL_SELECT) && !benching) {
            ui.open(menu::Screen::Pause);
            in = plat::InputState();
        }
        if (!transition_map.empty() && (!map.ok || transition_t >= kTransitionFade)) {
            const std::string next = transition_map;
            transition_map.clear();
            if (map.ok) {
                int idx = -1;
                for (int i = 0; i < maps.count; ++i)
                    if (strcmp(maps.names[i], next.c_str()) == 0) idx = i;
                leave_map();
                if (idx >= 0) {
                    map_idx = idx;
                    enter_map(maps.names[idx]);
                } else {
                    LOGI("next map %s is not on the memory card", next.c_str());
                }
                if (!map.ok) ui.open(menu::Screen::Main);
            }
        }
        // The main menu (no map): its own frame.
        if (ui.active() && !map.ok) {
            glViewport(0, 0, kScreenW, kScreenH);
            glClearColor(0.f, 0.f, 0.f, 1.f);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
            if (snd_ok) sounds.update();
            menu::draw(ui, ui_strings, ui_art, kScreenW, kScreenH, false);
            vglSwapBuffers(GL_FALSE);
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
        if (walk && (in.pressed & SCE_CTRL_LEFT) && (in.held & SCE_CTRL_SELECT)) {  // director / basic spawner
            select_chord = true;
            use_director = !use_director;
            slow_for_s = 0;
            if (use_director) dir.start(ui.difficulty(), static_cast<uint32_t>(plat::now_us()) | 1u);
            LOGI("infected spawning -> %s", use_director ? "director" : "basic");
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

        // Paused: the world stands still (single player pauses [Ours]: no other players).
        const float dt = ui.active() ? 0.f : dt_ms > 0 && dt_ms < 100 ? dt_ms / 1000.f : 1.f / 60.f;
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
            pin.duck = (in.held & SCE_CTRL_DOWN) && !(in.held & SCE_CTRL_SELECT);  // crouch: hold d-pad down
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
                pv.use = use_pressed;
                pv.ground_model = pl.mv.on_ground ? pl.mv.ground_model : -1;
                ent::Effects fx;
                ents.update(dt, pv, &fx);
                for (int a = 0; a < 3; ++a) pl.mv.pos[a] += fx.carry[a];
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
                        } else {
                            LOGI("chapter over: next map %s", transition_map.c_str());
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
            const float vel_before[3] = {pl.mv.vel[0], pl.mv.vel[1], pl.mv.vel[2]};
            const bool ground_before = pl.mv.on_ground;
            player::update(pl, pin, dt, collision);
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
                wi.fire = can && !sel && (in.held & SCE_CTRL_RTRIGGER);
                wi.shove = can && pl.life == player::Life::Alive && !sel && (in.held & SCE_CTRL_LTRIGGER);
                wi.reload = can && !sel && (in.pressed & SCE_CTRL_SQUARE);
                wi.in_air = !pl.mv.on_ground && pl.mv.ladder < 0;
                wi.ducking = pl.mv.ducked;
                wi.speed = sqrtf(pl.mv.vel[0] * pl.mv.vel[0] + pl.mv.vel[1] * pl.mv.vel[1]);
                weapon::update(&wstate, wscript, shove_tune, wi, dt, &wev);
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
                if (wev.anim == weapon::Anim::Reload || wev.anim == weapon::Anim::ReloadEmpty) {
                    reload_snd_t = 0;
                    reload_snd_next = 0;
                } else if (wev.anim == weapon::Anim::Deploy) {
                    reload_snd_t = -1;
                }
                if (wev.anim != weapon::Anim::None && vm.active())
                    // [Data] v_pistolA's last-shot sequence "fire_last" has no activity of its own.
                    vm.play(weapon::anim_activity(wev.anim), wev.anim == weapon::Anim::FireLast ? "fire_last" : nullptr);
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
            static float spawn_timer = 0.f;
            spawn_timer -= dt;
            const bool can_spawn = walk && map.nav.ok() && pl.life == player::Life::Alive;
            // Fallback when the Vita can't keep up with what the director asks for.
            if (use_director && can_spawn && dt > 0) {
                slow_for_s = dt_ms > 40.f ? slow_for_s + dt : 0.f;
                if (slow_for_s > 10.f) {
                    use_director = false;
                    slow_for_s = 0;
                    LOGI("director: under 25 fps for 10 s, falling back to the basic spawner");
                }
            }
            if (use_director) {
                // What happened to the survivor since the last step.
                static float last_health = -1.f;
                static player::Life last_life = player::Life::Alive;
                director::Events ev;
                const float h = player::total_health(pl);
                if (last_health >= 0 && h < last_health) ev.damage = last_health - h;
                last_health = h;
                ev.incapacitated = pl.life == player::Life::Incapacitated && last_life == player::Life::Alive;
                last_life = pl.life;
                float dpos[32][3];
                const int nd = chars.take_deaths(dpos, 32);
                for (int k = 0; k < nd; ++k) {
                    const float dx = dpos[k][0] - player.pos[0], dy = dpos[k][1] - player.pos[1], dz = dpos[k][2] - player.pos[2];
                    ev.kill_dist[ev.kills++] = sqrtf(dx * dx + dy * dy + dz * dz);
                }
                ev.threat_near = chars.threat_near(player.pos, dir.tune.decay_threat_range);
                if (map.nav.ok()) ev.flow = map.nav.flow(map.nav.find_area(player.pos));
                const int living = chars.living();
                const director::Orders o = walk && map.nav.ok() ? dir.update(dt, ev, living) : director::Orders();
                static director::Phase last_phase = director::Phase::Relax;
                if (dir.phase() != last_phase) {
                    LOGI("director: %s -> %s (intensity %.2f, flow %.0f)", director::phase_name(last_phase), director::phase_name(dir.phase()),
                         dir.intensity(), ev.flow);
                    last_phase = dir.phase();
                }
                if (o.mob > 0) {
                    const int made = chars.spawn_mob(collision, map.nav, player.pos, player::eye_height(pl), o.mob, o.mob_behind,
                                                     dir.tune.safety_range, dir.tune.spawn_range);
                    LOGI("director: mob of %d asked (%s), %d placed; %d living", o.mob, o.mob_behind ? "behind" : "ahead", made, chars.living());
                }
                if (can_spawn && spawn_timer <= 0.f) {
                    spawn_timer = 2.f;
                    // [Bin] z_discard_range: out-of-sight infected beyond it are removed.
                    const int culled = chars.cull_far(player.pos, dir.tune.discard_range);
                    if (culled) LOGI("infected: %d far away removed", culled);
                    const int alive_now = chars.living();
                    int want = o.wanderers - alive_now;
                    if (want > dir.tune.common_limit - alive_now) want = dir.tune.common_limit - alive_now;
                    if (want > 0) {
                        static uint32_t wrng = 0x2545F491u;
                        wrng ^= wrng << 13; wrng ^= wrng >> 17; wrng ^= wrng << 5;
                        const int n = 2 + static_cast<int>(wrng % 4u);
                        chars.spawn_away(collision, map.nav, player.pos, player::eye_height(pl), n < want ? n : want, dir.tune.safety_range,
                                         dir.tune.spawn_range);
                    }
                    static int dlog = 0;
                    if (++dlog % 5 == 0)
                        LOGI("director: %s %.0f s, intensity %.2f, mob in %.0f s (charge %.2f), %d living, wanderers wanted %d", director::phase_name(dir.phase()),
                             dir.phase_time(), dir.intensity(), dir.mob_timer(), dir.mob_charge(), chars.living(), o.wanderers);
                }
            } else if (can_spawn && spawn_timer <= 0.f) {
                // The basic spawner ([Ours], the fallback): every 2 s infected far behind are
                // removed and, below 20 living, a group of 2-5 appears on a nav area 800-2000
                // units away along the mesh, out of sight.
                spawn_timer = 2.f;
                const int culled = chars.cull_far(player.pos, 3000.f);
                if (culled) LOGI("infected: %d far away removed", culled);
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
            chars.update(dt, collision, map.nav.ok() ? &map.nav : nullptr, player.pos, player::eye_height(pl),
                             pl.life != player::Life::Alive, &vp);
            if (chars.stats().ragdoll_ms > rag_ms_max) rag_ms_max = chars.stats().ragdoll_ms;
            if (chars.stats().ragdolls_awake > rag_awake_max) rag_awake_max = chars.stats().ragdolls_awake;
            // Task 26: the infected's voices ([Data] the Zombie.* scripts, "$gender" by model).
            // A state change says its line once; while a state lasts its vocal repeats after a
            // pause ([Ours] the mapping of states to scripts and the pauses).
            if (snd_ok) {
                static infected::State was[demo::kMaxAgents];
                static float quiet[demo::kMaxAgents];
                static int voice[demo::kMaxAgents];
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
                    }
                    const float head[3] = {a.pos[0], a.pos[1], a.pos[2] + 60.f};  // [Ours] about head height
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
                    if (line) voice[i] = play_at(line, kSndInfected + i, head, chars.gender(i));
                    else if (voice[i]) sounds.move(voice[i], head);
                    was[i] = st;
                }
                known = n;
            }
            // Task 19: the infected's claw hits and their hulls.
            if (walk && pl.life != player::Life::Dead) {
                float from[demo::kMaxAgents * 2][3];
                const int nh = chars.take_hits(from, demo::kMaxAgents * 2);
                for (int h = 0; h < nh; ++h) {
                    play_at("Zombie.Punch", -1, nullptr);  // [Data] the claw's hit, on the player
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
                if (chars.push_out(feet, pl.mp.hull_maxs[0], move::hull_height(pl.mv, pl.mp))) {
                    // Only as far as the world lets the hull go.
                    coll::Trace tr;
                    float hmax[3] = {pl.mp.hull_maxs[0], pl.mp.hull_maxs[1], move::hull_height(pl.mv, pl.mp)};
                    collision.trace(pl.mv.pos, feet, pl.mp.hull_mins, hmax, pl.mp.mask, &tr);
                    if (!tr.start_solid) memcpy(pl.mv.pos, tr.end, sizeof tr.end);
                }
            }
            // Task 18/19: this step's shots and shove, against the bones just posed.
            if (walk && (wev.shots > 0 || wev.shove)) {
                const rcam::Basis bs = rcam::basis(cam);
                const float eye_p[3] = {cam.pos.x, cam.pos.y, cam.pos.z};
                const float fwd[3] = {bs.fwd.x, bs.fwd.y, bs.fwd.z};
                // [Data] the script's MuzzleFlashEffect_1stPerson at the viewmodel's muzzle_flash
                // attachment ([Data] v_pistolA; [Bin] client.dll names it), once per shot.
                // [Data] the script's "single_shot" sound (Pistol.Fire), on the player.
                if (wev.shots > 0) play_at("Pistol.Fire", kSndPlayer, nullptr);
                // [Bin] client.dll's shove plays Weapon.Swing.
                if (wev.shove) play_at("Weapon.Swing", kSndPlayer, nullptr);
                if (fx_ok && wev.shots > 0) {
                    particles::ControlPoint mcp;
                    if (vm.attachment("muzzle_flash", mcp.pos, mcp.axis)) muzzle_fx = fx.start(wscript.muzzle_flash_fp, mcp);
                }
                for (int sh = 0; sh < wev.shots; ++sh) {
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
                        const int hit = chars.trace(a0, end, &inf_f, &group, hit_agents, nhit);
                        const int bp = ents.stats().entities ? ents.trace_breakable(a0, end, &bf) : -1;
                        const float span = 1.f - from_f;
                        const float fi = hit >= 0 ? from_f + inf_f * span : 2.f, fb = bp >= 0 ? from_f + bf * span : 2.f;
                        const int brush_ent = wt.fraction < 1.f && wt.model >= 0 ? ents.model_entity(wt.model) : -1;
                        const float fw = wt.fraction;
                        if (fi <= fb && fi <= fw && hit >= 0) {
                            const float dist = fi * wscript.range;
                            const bool head = group == 1;  // [Bin] hit group 1 is the head
                            const float amount = weapon::damage_at(wscript, dist) * (head ? 1.f : tune::non_head_damage_factor(pl.difficulty));
                            const bool died = chars.damage(hit, amount, head, eye_p, group);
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
                            if (ents.damage(bp, weapon::damage_at(wscript, fb * wscript.range))) ++broken;
                            --layers;
                            from_f = fb + 1.f / wscript.range;
                            continue;
                        }
                        // The world: a breakable's hull (func_breakable, or a breakable prop's collision
                        // model) is damaged; if it breaks it uses a layer and the bullet goes on
                        // (its hull is gone at once). Otherwise the bullet stops (going through world
                        // surfaces is not done, see KNOWN_ISSUES).
                        if (brush_ent >= 0 && ents.damage(brush_ent, weapon::damage_at(wscript, fw * wscript.range))) {
                            ++broken;
                            if (--layers <= 0) break;
                            collision.trace(eye_p, end, zero, zero, vmapfmt::MASK_SHOT, &wt);
                            from_f = fw;
                            continue;
                        }
                        break;
                    }
                }
                if (wev.shove) {
                    const int n = chars.shove(eye_p, fwd, shove_tune.range, shove_tune.cone_cos);
                    shoved += static_cast<unsigned>(n);
                    if (ents.stats().entities)
                        broken += static_cast<unsigned>(ents.damage_breakables_near(eye_p, fwd, shove_tune.range, shove_tune.cone_cos, shove_tune.damage));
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
            fx_renderer.draw(fx, pv, false, &pds);
            const float dms = (plat::now_us() - tdraw) / 1000.f;
            if (dms > fx_draw_ms_max) fx_draw_ms_max = dms;
            if (pds.particles > fx_drawn_max) fx_drawn_max = pds.particles;
            if (pds.draws > fx_draws_max) fx_draws_max = pds.draws;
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
                // Task 25: view-model effects (the muzzle flash) with the weapon's projection,
                // following the muzzle.
                if (fx_ok) {
                    particles::ControlPoint mcp;
                    if (muzzle_fx && fx.alive(muzzle_fx) && vm.attachment("muzzle_flash", mcp.pos, mcp.axis)) fx.move(muzzle_fx, mcp);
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
        if (fx_ok) fx.drawn();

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
        if (walk && health_panel.ok() && gb_cfg < 0 && !overlay_off) {
            render::hud_begin(kScreenW, kScreenH);
            health_panel.draw(pl, kScreenW, kScreenH);
            if (vm.active() && pl.life != player::Life::Dead) health_panel.draw_weapon(wstate.clip, kScreenW, kScreenH);
            if (vm.active() && pl.life != player::Life::Dead) {
                // The crosshair ([Bin] client.dll CHudTerrorCrosshair, cl_crosshair_* defaults:
                // colour 138 182 220, alpha 255, thickness 2, dynamic 1). Dynamic: the spread
                // in pixels p; the gap from the centre is 0.4 p (at least 2); each line is
                // the larger of 1/128 of the screen width and 0.2 p, at least twice the gap,
                // at most 1.25% of the width. [Ours] p = spread / horizontal FOV x width.
                const float W = static_cast<float>(kScreenW);
                const float p = W * wstate.spread / 90.f;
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
            render::hud_end();
        }
        // The chapter's end: fade to black, then the next map.
        if (!transition_map.empty() && map.ok) {
            transition_t += dt;
            float k = transition_t / kTransitionFade;
            if (k > 1.f) k = 1.f;
            render::hud_begin(kScreenW, kScreenH);
            render::hud_rect(0, 0, static_cast<float>(kScreenW), static_cast<float>(kScreenH), static_cast<uint32_t>(k * 255.f + 0.5f));
            render::hud_end();
        }
        // The pause menu over the frozen game.
        if (ui.active()) menu::draw(ui, ui_strings, ui_art, kScreenW, kScreenH, true);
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
