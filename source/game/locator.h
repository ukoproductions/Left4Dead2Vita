// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// The locator (v0.63.0): where the instructor's hints are drawn. [SDK] Alien Swarm SDK
// hud_locator_target.cpp; its convars' defaults checked against L4D2's client.dll [Bin]:
// locator_fade_time 0.3, locator_lerp_rest 2.25, locator_lerp_time 1.75, locator_lerp_speed 5,
// locator_pulse_time 1, locator_icon_min/max_size 1.0/1.75, locator_split_maxwide_percent 0.8.
//
// A new hint shows under the crosshair for 2.25 seconds ("presenting"), then moves to its
// target over 1.75. One on this Vita's own survivor stays under the crosshair, stacked with the
// others. A target off the screen gets its other icon on an oval around the middle with an
// arrow. Far ones (60 feet) are half the size and lose their caption; hidden ones are not drawn.
#pragma once

#include <stdint.h>

#include <string>
#include <vector>

namespace loc {

enum Flag : uint32_t {  // LOCATOR_ICON_FX_*
    kPulseSlow = 1, kPulseFast = 2, kPulseUrgent = 4, kAlphaSlow = 8, kAlphaFast = 16, kAlphaUrgent = 32,
    kShakeNarrow = 64, kShakeWide = 128, kStatic = 256, kFadeIn = 512, kFadeOut = 1024, kNoOffscreen = 2048, kForceCaption = 4096
};
enum class Arrow : uint8_t { None, Left, Right, Up, Down };

struct Target {
    // Set by the instructor.
    std::string caption, binding, on_icon, off_icon;
    uint32_t color = 0xFFFFFFFFu;  // RGBA
    uint32_t flags = 0;
    float at[3] = {0, 0, 0};
    int what = -1;                 // the thing it points at, for the sight test
    // The panel's own.
    int id = 0;
    bool visible = true, on_screen = true, occluded = false, drawing = false, released = false, touched = true;
    float alpha = 0, dist = 0;
    float x = 0, y = 0, cx = 0, cy = 0, last_x = 0, last_y = 0, wide = 0, tall = 0, row = 0;
    double fade_at = 0, lerp_at = 0, pulse_at = 0, sight_at = 0, bind_at = 0;
    int declutter = 0, last_declutter = 0, bind_tick = 0;
    bool two_lines = false;
    float shown_tall = 0;          // the icon's size this frame
    bool show_caption = false;
    Arrow arrow = Arrow::None;
};

// The app's part of a frame.
struct Frame {
    float w = 960, h = 544;
    // World to screen pixels; false behind the eye (x, y then are mirrored as the game's are).
    bool (*project)(void* ctx, const float at[3], float* x, float* y) = nullptr;
    void* ctx = nullptr;  // kept until the next layout (Panel::frame): must live that long
    float eye[3] = {0, 0, 0}, right[3] = {0, -1, 0}, up[3] = {0, 0, 1}, yaw = 0;
    float (*text_width)(void* ctx, const char* utf8) = nullptr;
    float (*icon_aspect)(void* ctx, const char* icon) = nullptr;  // width over height
};

class Panel {
public:
    static constexpr int kMax = 10;  // MAX_LOCATOR_TARGETS
    void clear() { t_.clear(); }
    int add(double now);             // -1: too many
    Target* get(int id);
    void remove(int id, double now);  // fades out
    static void set_visible(Target* t, bool on, double now);
    static bool presenting(const Target& t, double now);
    static void present_start(Target* t, double now) { t->lerp_at = now; }
    static void present_end(Target* t, double now);
    static bool is_static(const Target& t, double now) { return (t.flags & kStatic) || presenting(t, now); }
    // Whether its place is on the screen (the instructor asks when a lesson starts).
    void place(Target* t, const Frame& f, double now, bool set);
    // Lays every target out for this frame: those with drawing set are to be drawn.
    void layout(const Frame& f, double now, float dt);
    void end_update(double now);      // those the instructor did not touch this update fade out
    std::vector<Target>& targets() { return t_; }
    Frame frame;                      // kept from the last layout

private:
    float static_y_ = 0;
    std::vector<Target> t_;
    int next_ = 1;
    uint32_t rng_ = 1;
};

}  // namespace loc
