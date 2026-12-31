// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.1.0 one of the game's own panels (resource/ui/*.res, copied by the converter), drawn as its layout says (game/res_layout.h):
// the modes' clocks, score boards and what a player infected sees. The code says only what changes: a text, what shows, how much of
// a bar. Fonts and pictures are loaded as a panel first needs them and are shared by all of them.
#pragma once

#include <stdint.h>

#include <functional>
#include <string>
#include <vector>

#include "../game/res_layout.h"
#include "../render/hud_draw.h"

namespace ui {

// What the panels share. `localize` turns "#Token" into the player's language.
void panels_init(const char* data_dir, render::HudIcons* icons, std::function<std::string(const char*)> localize);
// A font of clientscheme.res by name ("SurvivalNumbers"); the nearest there is with data from an older converter.
const render::HudFont* panel_font(const char* scheme_name);

// A picture by its texture's name (0: not converted), and a token in the player's language.
unsigned panel_picture(const char* texture);
std::string panel_word(const char* token);

class ResPanel {
public:
    // `res`: "resource/ui/hud/hudsurvivaltimer.res"; `wide` x `tall`: its size in 480ths. False: not converted (data from before 1.1.0).
    bool load(const char* res, float wide, float tall);
    bool ok() const { return !l_.controls.empty(); }
    bool tried() const { return tried_; }  // loaded, or there is none
    const res::Layout& layout() const { return l_; }

    // What the code changes. A name the layout does not have is passed over.
    ResPanel& text(const char* control, const std::string& t);
    ResPanel& show(const char* control, bool on);
    ResPanel& fade(const char* control, float alpha);          // 0..1
    ResPanel& tint(const char* control, uint32_t rgba);
    ResPanel& icon(const char* control, const char* icon);     // scripts/mod_textures.txt; "" none
    ResPanel& image(const char* control, const char* texture); // "vgui/hud/..."
    ResPanel& bar(const char* control, float part);            // CircularProgressBar, HealthPanel: 0..1
    ResPanel& at(const char* control, float x, float y);       // moved there

    // Its corner at (x, y), in pixels of a screen `screen_h` high.
    void draw(float x, float y, int screen_h, float alpha = 1.f) const;
    // One label again, over what was drawn since.
    void draw_label(const char* control, float x, float y, int screen_h) const;

private:
    struct Live {
        bool visible = true;
        float alpha = 1, part = 1;
    };
    int index(const char* control) const { return l_.find(control); }
    void draw_text(const res::Control& c, float x, float y, float s, uint32_t rgba) const;
    res::Layout l_;
    std::vector<Live> live_;
    bool tried_ = false;
};

}  // namespace ui
