// Task 19: the local survivor's health panel, laid out from the game's own HUD files
// ([Data] resource/ui/hud/localplayerpanel.res and localplayerpanel_incap.res, placed by
// scripts/hudlayout.res CHudLocalPlayerDisplay: x r160, y r91, the bottom right), and the
// weapon slots above it (HudWeaponSelection) and drawn with its images and fonts
// (converted by hudconv). Coordinates are the game's 640x480 proportional units, scaled by
// screen height / 480 ([SDK] vgui proportional scaling).
#pragma once

#include "../game/player.h"
#include "../render/hud_draw.h"

namespace demo {

class HealthPanel {
public:
    // `icons`: the loaded mod_textures.txt icons (the item slots use the shared icon sheet).
    bool load(const char* data_dir, render::HudIcons* icons);
    bool ok() const { return bg_ != 0; }
    // Between render::hud_begin and hud_end.
    void draw(const player::Player& p, int screen_w, int screen_h) const;
    // HudWeaponSelection: the pistol's row with its clip count, and the empty item slots.
    void draw_weapon(int clip, int screen_w, int screen_h) const;

private:
    unsigned pistol_icon_ = 0;
    render::HudIcon slot_icon_[3] = {};  // empty throwable, medkit, pills slots
    bool slot_ok_[3] = {};
    render::HudFont ammo_;
    unsigned bg_ = 0, bar_[4] = {}, head_ = 0, head_incap_ = 0, dead_ = 0;  // bar: green, orange, red, white
    render::HudFont number_, icon_;
};

}  // namespace demo
