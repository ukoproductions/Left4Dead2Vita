// Draws the menus of menu.h with the HUD drawer (render/hud_draw.h): the game's own images and
// fonts as converted by hudconv, laid out by the .res files' positions.
//
// Layout [SDK vgui]: .res positions are "proportional": 640x480 units scaled by the screen
// height / 480; "c-250" is 250 units left of the screen's centre.
#pragma once

#include <string>
#include <unordered_map>

#include "../render/hud_draw.h"
#include "menu.h"

namespace menu {

class Art {
public:
    // Fonts and the fixed images; chapter pictures load on first use.
    bool load(const char* data_dir);
    unsigned image(const std::string& name);  // materials-relative name; 0 if missing
    render::HudFont title, main, large, medium, small;

private:
    std::string dir_;
    std::unordered_map<std::string, unsigned> tex_;
};

// over_game: the pause menu over the frozen game (its smear instead of the background).
void draw(const Menu& m, const Strings& s, Art& a, int screen_w, int screen_h, bool over_game);

}  // namespace menu
