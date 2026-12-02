// On-device benchmark (task 10). If ux0:data/l4d2vita/bench.txt exists at startup, the viewer
// renders fixed viewpoints under each listed renderer configuration with vsync off, logs the
// frame times, renames the file to bench.txt.done and exits. Script format (one per line, '#'
// starts a comment):
//
//   frames <warmup> <measured>                      default 45 180
//   config <name> [shade=textured|material] [split=0|1] [f2b=0|1] [fog=0|1] [farclip=0|1]
//          [overlay=none|compact|full]
//   view <map> <x> <y> <z> <yaw> <pitch>            eye position, degrees
//
// Every view is measured under every config (views are grouped by map in file order).
// Platform-independent parsing so it can be unit-tested on the host.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace bench {

constexpr int kMaxConfigs = 8, kMaxViews = 32;

struct Config {
    char name[24] = "default";
    int shade = 0;  // render::ShadeMode value
    bool split_alphatest = true;
    bool front_to_back = false;
    bool fog = true;       // task 13a
    bool far_clip = true;  // task 13a
    int overlay = 1;  // 0 none, 1 compact, 2 full
};

struct View {
    char map[64] = {};
    float pos[3] = {0, 0, 0};
    float yaw = 0, pitch = 0;
};

struct Script {
    int warmup = 45, measured = 180;
    Config configs[kMaxConfigs];
    int config_count = 0;
    View views[kMaxViews];
    int view_count = 0;
};

// Parses `text` (not necessarily NUL-terminated). Unknown lines are skipped; returns the
// number of views. With views but no config line, one "default" config is added.
int parse(const char* text, size_t len, Script* out);

struct Result {
    double sum_ms = 0, sum_cpu = 0, sum_world = 0, sum_overlay = 0;
    float min_ms = 1e9f, max_ms = 0;
    int frames = 0;
    void add(float frame_ms, float cpu_ms, float world_ms, float overlay_ms) {
        sum_overlay += overlay_ms;
        sum_ms += frame_ms;
        sum_cpu += cpu_ms;
        sum_world += world_ms;
        if (frame_ms < min_ms) min_ms = frame_ms;
        if (frame_ms > max_ms) max_ms = frame_ms;
        ++frames;
    }
    float avg() const { return frames ? static_cast<float>(sum_ms / frames) : 0.f; }
    float avg_cpu() const { return frames ? static_cast<float>(sum_cpu / frames) : 0.f; }
    float avg_overlay() const { return frames ? static_cast<float>(sum_overlay / frames) : 0.f; }
    float avg_world() const { return frames ? static_cast<float>(sum_world / frames) : 0.f; }
};

}  // namespace bench
