// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.63.0: draws the instructor's hints where game/locator.h puts them. [SDK] hud_locator_target:
// icons from [Data] scripts/mod_textures.txt, the caption in InstructorTitle with the PC's
// one-pixel drop shadow. "use_binding" as the icon is the key to press, alone: the game's key
// cap (icon_key_generic) with the button's sign in black, as the PC draws a key's name.
#pragma once

#include "../game/locator.h"
#include "../render/hud_draw.h"

namespace demo {

// This Vita's button for a [Data] binding ("+use"); `tick` goes through several ("a;b").
// Null: no button does it here.
struct HintKey {
    const char* icon;  // the cap
    const char* text;  // on it ("" none)
    char shape;        // 'O' 'X' 'S' 'T' a PlayStation button's sign, 0 none
};
bool hint_key(const std::string& binding, int tick, HintKey* out);

void hint_draw(loc::Panel& panel, render::HudIcons& icons, const render::HudFont& font, double now);
float hint_icon_aspect(render::HudIcons& icons, const char* name);

}  // namespace demo
