// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.0 the picture as the game's last pass leaves it while something is wrong with the
// survivor you watch (game/screen_effect.h): local contrast, blurred and dark edges, the last
// life's colours, a Boomer's bile running down the view. Clean-room from the game's compiled
// shader (shaders/fxc/engine_post_ps20b.vcs) and its blur (blurfilter_ps20b.vcs, $kernel 4).
//
// [Bin] For each pixel, with L its brightness (0.299 0.587 0.114) and B the brightness of the
// frame shrunk to a quarter of each side and blurred:
//   k = contrast, going to `edge` between `start` and `end` of the way from the middle (1: the
//       middle of a side), smoothly;
//   colour += k x (L - B), only brighter when k is above 0;
//   colour goes to B by `blur` at the edges;
//   colour goes to its entry in the colour table (32 a side) by its weight;
//   colour x (1 - fade).
// In bile: the blobs' picture (red and green: how far the frame is pushed, blue: how thick) is
// drawn over a neutral one at the quarter size; the frame is read pushed by 0.22 x it, mirrored
// at the borders, tinted by (0.675 0.735 0) to (0.599 0.646 0) and, where thick, goes to B.
//
// Costs nothing while there is nothing to show. The rest of the time: one copy of the frame, three
// small passes and one over the whole screen.
#pragma once

#include <stdint.h>

#include <vector>

#include "../game/screen_effect.h"

namespace render {

class PostEffect {
  public:
    // Compiles the programs (false, logged: none of it is drawn). `data_dir`: for the colour table
    // (<data_dir>/textures/effects/thirdstrike.raw, from hudconv).
    bool init(const char* data_dir);
    bool ready() const { return ready_; }

    // Draws the frame as it stands (the display's back buffer) again with the effect.
    // `colours`: the last life's weight. `bile`: begin_bile was called this frame.
    void apply(const screenfx::Values& v, float colours, bool bile, int w, int h);

    // v0.66.2 The frame as it stands, for what bends the light behind it (the Spitter's acid): its
    // texture (0: none), where a point of the screen, 0..1 across and up, is found at (x, y x top).
    // The display is bound again. Its depth is lost unless main.cpp had it kept.
    unsigned scene(int w, int h, float* top);

    // Between these two the bile's blobs are drawn, with the projection `proj` (column by column):
    // anything drawn goes to their picture.
    bool begin_bile(int w, int h, float proj[16]);
    void end_bile(int w, int h);
    // v1.1.0 [Bin] client 0x102712d0: who plays the infected sees the world in their colours (materials/correction/infected.raw),
    // as a ghost in others (ghost.raw). Each frame a table's weight goes a tenth of the way to 1 or 0. Costs nothing at 0.
    enum class Sight { Survivors, Infected, Ghost };
    void see_as(Sight s);
    bool coloured() const { return sight_w_[0] > 0.f || sight_w_[1] > 0.f; }
    void apply_colours(int w, int h);  // ... and nothing else
    void set_long(bool on) { long_ = on; }  // v1.0.6 for a comparison: always the program that can do everything

  private:
    struct Target {
        unsigned fbo = 0, tex = 0;
        int w = 0, h = 0;
    };
    struct Prog {
        unsigned id = 0;
        int frame = -1, small = -1, lut = -1, bile = -1, range = -1, k = -1, top = -1, push = -1;
    };
    static bool make(Target& t, int w, int h);
    bool targets(int w, int h);
    void copy(int w, int h);

    bool ready_ = false, failed_ = false, long_ = false;
    unsigned luma_ = 0, blur_ = 0, fill_ = 0;
    int luma_tex_ = -1, luma_step_ = -1, blur_tex_ = -1, blur_step_ = -1, fill_color_ = -1;
    Prog prog_[2][2];       // [bile][colour table]
    Prog bile_only_;        // v1.0.6 with no other effect
    Prog table_only_;       // v1.1.0
    unsigned vbo_ = 0, ibo_ = 0, lut_ = 0;
    int indices_ = 0;
    float top_ = 1;
    char dir_[200] = "";
    std::vector<uint8_t> sight_[2];                   // the infected's table and the ghosts', read when first needed
    bool sight_read_ = false;
    float sight_w_[2] = {0, 0}, mixed_w_[2] = {-1, -1};
    unsigned mix_ = 0;                                // the two by their weights, over the colours as they are
    Target full_, small_[2], bile_;
};

}  // namespace render
