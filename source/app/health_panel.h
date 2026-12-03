// Task 19: the local survivor's health panel, laid out from the game's own HUD files
// ([Data] resource/ui/hud/localplayerpanel.res and localplayerpanel_incap.res, placed by
// scripts/hudlayout.res CHudTeamDisplay: x 5, y r73) and drawn with its images and fonts
// (converted by hudconv). Coordinates are the game's 640x480 proportional units, scaled by
// screen height / 480 ([SDK] vgui proportional scaling).
#pragma once

#include "../game/player.h"
#include "../render/hud_draw.h"

namespace demo {

class HealthPanel {
public:
    bool load(const char* data_dir);
    bool ok() const { return bg_ != 0; }
    // Between render::hud_begin and hud_end.
    void draw(const player::Player& p, int screen_w, int screen_h) const;

private:
    unsigned bg_ = 0, bar_[4] = {}, head_ = 0, head_incap_ = 0, dead_ = 0;  // bar: green, orange, red, white
    render::HudFont number_, icon_;
};

}  // namespace demo
