// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.1.0 the game's own panel layouts (resource/ui/*.res) as a flat list of what to draw. [SDK] vgui Panel::ApplySettings and
// BuildGroup: a control's xpos and ypos may start with "r" (from the right or the bottom) or "c" (from the middle), wide and tall
// with "f" (the whole, less so much); "zpos" says what lies over what; "pin_to_sibling" puts it at another control's corner; and
// a value holds only where its condition does ("[$X360]"). The Vita, like the 360, is driven with a pad, and is wide but not high
// definition: X360 and X360WIDE hold, WIN32 and X360HIDEF don't (as tools/l4d2conv chooses the fonts).
//
// Nothing of the game's own numbers is in here: the converter copies the files from the player's installation.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <string>
#include <vector>

namespace res {

enum class Align : uint8_t { NorthWest, North, NorthEast, West, Center, East, SouthWest, South, SouthEast };

struct Control {
    std::string name, type;            // "CurrentTimeDigits", "Label"
    std::string text, font;            // Label: labelText, font
    std::string image, bg_image;       // ImagePanel's image; CircularProgressBar's fg_image and bg_image
    std::string icon;                  // CIconPanel: a name of scripts/mod_textures.txt
    std::string sibling;               // pin_to_sibling
    int pin = 0, pin_sibling = 0;      // whose corners meet: 0 upper left, 1 upper right, 2 lower left, 3 lower right
    float x = 0, y = 0, w = 0, h = 0;  // in 480ths of the screen's height, from its panel's corner
    int z = 0;
    uint32_t color = 0;                // RGBA: fgcolor_override, drawcolor or fillcolor
    bool has_color = false;
    uint32_t bg = 0;                   // bgcolor_override
    Align align = Align::West;
    bool visible = true, wrap = false;
    float alpha = 1;
    float src_corner = 0, draw_corner = 0;  // ScalableImagePanel
    int parent = -1;                   // the control it is in, by its place in the list
};

struct Layout {
    std::vector<Control> controls;
    std::vector<int> order;            // how they are drawn, the lowest first
    float w = 0, h = 0;                // the panel they are in
    int find(const char* name) const;  // -1: none
    // Where control i is, from the panel's corner.
    void place(int i, float* x, float* y) const;
};

// `wide` x `tall`: the panel's size, in the same units. False when the text holds no panel.
bool parse(const char* text, size_t size, float wide, float tall, Layout* out);
// "[$X360 && !$WIN32]" for the Vita.
bool condition(const char* s, size_t n);
// "255 64 64 255", or a colour of clientscheme.res by name ("MediumGray"); false: neither.
bool color(const std::string& s, uint32_t* rgba);
// "../vgui/hud/Splatter1" and "HUD\PZ_charge_meter" as names of textures: "vgui/hud/splatter1".
std::string image_name(const std::string& image);

}  // namespace res
