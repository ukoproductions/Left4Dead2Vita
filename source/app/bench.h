// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// On-device benchmark (task 10). If ux0:data/l4d2vita/bench.txt exists at startup, the viewer
// renders fixed viewpoints under each listed renderer configuration with vsync off, logs the
// frame times, renames the file to bench.txt.done and exits. Script format (one per line, '#'
// starts a comment):
//
//   frames <warmup> <measured>                      default 45 180
//   config <name> [shade=textured|material] [split=0|1] [f2b=0|1] [fog=0|1] [farclip=0|1]
//          [overlay=none|compact|full] [shot=0|1]  (shot: each view's last frame is written to
//          captures/bench_<view>_<config>.ppm)
//   view <map> <x> <y> <z> <yaw> <pitch>            eye position, degrees
//
//   play <map> <seconds> [shots=<s>] [walk=<s>] [stand=<s>] [look=<deg>] [run=<at>,<s>,<yaw>]
//          v0.65.0 a round of the map with its bots and infected, the player walking to its end
//          (app/play_script.h); a picture every `shots` seconds (named by the second, below one a second by the tenth)
//
//   keys <at s> <button>[:<s>] ...                  v0.67.0 the pad, by the clock from the first menu on: up down left
//          right cross circle square triangle l r start select; fwd back stepl stepr (left stick), turnl turnr
//          lookup lookdown (right stick); shot (a picture); put=<what>[:<name>] (as in "play"). "+<s>": after the one before. Ends the program after the last.
//
// Every view is measured under every config (views are grouped by map in file order), then the
// rounds are played.
// Platform-independent parsing so it can be unit-tested on the host.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace bench {

constexpr int kMaxConfigs = 8, kMaxViews = 32, kMaxPlays = 8, kMaxKeys = 160;

struct Config {
    char name[24] = "default";
    int shade = 0;  // render::ShadeMode value
    bool split_alphatest = true;
    bool front_to_back = false;
    bool fog = true;       // task 13a
    bool far_clip = true;  // task 13a
    int overlay = 1;  // 0 none, 1 compact, 2 full
    bool shot = false;  // v0.65.0
};

struct View {
    char map[64] = {};
    float pos[3] = {0, 0, 0};
    float yaw = 0, pitch = 0;
};

struct Play {  // v0.65.0
    char map[64] = {};
    float seconds = 60, shots = 0;
    float walk = 8, stand = 4;  // by turns
    // Over an edge, "drop=<who>,<at s>,<x>,<y>,<z>,<yaw>": survivor `who` (0 the player, 1.. a bot) is
    // put there at that time and runs straight on.
    struct Drop { int who = 0; float at = 0, pos[3] = {0, 0, 0}, yaw = 0; } drops[4];
    int drop_count = 0;
    // v0.66.0 "put=<what>,<at s>": the player, at that time, down (d), in a Boomer's bile (b), on the
    // last life (l) or healed again (h), to look at the screen effects; before the nearest cabinet (c),
    // fuel barrel (e), dead body (r) or button to hold down (t), which it then uses; before a Charger (k) or a Spitter (s); before a molotov's fire (f); shooting for 2 s (u). "put=t:<name>,<at s>":
    // the button of that name. "put=g:<name>,<at s>": to the middle of the entity of that name, on its floor.
    // v0.67.0 (also "t:@<entity number>") "put=p,<at s>": a gas can in hand before the map's nozzle, and poured.
    // v1.0.1 "put=x:<model>,<at s>": before any special infected, by its model's name (smoker, boomer, ..., hulk).
    // "put=y:...": and the two of them are looked at from the side from then on.
    // "put=i:<weapon class>,<at s>": that into the player's hands. "put=n,<at s>": the nearest mounted gun, fired for 3 s.
    // "put=j:<button>,<at s>": that button pressed (named as in "keys"). "put=z,<at s>": the special placed last dies of a shot.
    // v1.0.6 "put=v:<who>,<at s>": that survivor is dead (0 the player, 1.. a bot). "put=w,<at s>": the dead have been dead for
    // long enough, and the director looks for a rescue closet. "put=a:<units>,<at s>": the player so far before the closet
    // where somebody waits.
    // v1.0.6 "put=q:<word>,<at s>": a word of "keys" (chapter, lose, mob, ...); the round then goes on in the next chapter.
    // v1.0.7 "put=e:<model>,<at s>": as x, before the survivor of who joined; the bots are put beside this player.
    // v1.0.6 "put=m,<at s>": that frame's effects drawn the old way and the new, and compared (main.cpp BeforeAfterCapture).
    struct Put { char what = 0; char name[40] = {}; float at = 0; } puts[12];
    int put_count = 0;
    // v0.67.0 "eye=<at s>,<x>,<y>,<z>,<yaw>,<pitch>": what is drawn is seen from there from then on; with ",<entity>" that
    // far from it. "hud=1": the pictures show the screen's own display.
    bool hud = false;
    bool alone = false;  // v1.0.1 "alone=1": no bots
    char mode[24] = {};  // v1.0.6 "mode=<name>": that game mode (mutation3, community5, ...)
    struct Eye { float at = 0, pos[3] = {0, 0, 0}, yaw = 0, pitch = 0; char entity[40] = {}; } eyes[6];  // entity: from where that one is
    int eye_count = 0;
    // v0.67.0 "do=<at s>,<entity>,<input>": that input to the entity of that name.
    struct Do { float at = 0; char entity[40] = {}, input[24] = {}; } dos[12];
    int do_count = 0;
    // v0.66.2 "look=<degrees>": where they stand, the player looks this far down (up: negative).
    // "run=<at s>,<s>,<yaw>": they run straight on that way, their speed in the log.
    bool look_set = false;
    float look = 0;
    struct Run { float at = 0, seconds = 0, yaw = 0; } runs[4];
    int run_count = 0;
};

struct Key {  // v0.67.0
    float at = 0, seconds = 0.15f;
    char what[12] = {};
    char put[24] = {};  // v1.0.6 "put=<what>[:<name>]": as in "play", here "<what>:<name>"
};

struct Script {
    int warmup = 45, measured = 180;
    Key keys[kMaxKeys];
    int key_count = 0;
    Play plays[kMaxPlays];
    int play_count = 0;
    Config configs[kMaxConfigs];
    int config_count = 0;
    View views[kMaxViews];
    int view_count = 0;
};

// Parses `text` (not necessarily NUL-terminated). Unknown lines are skipped; returns the
// number of views and rounds. With views but no config line, one "default" config is added.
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
