// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Task 19: the local survivor's health panel, laid out from the game's own HUD files
// ([Data] resource/ui/hud/localplayerpanel.res and localplayerpanel_incap.res, placed by
// scripts/hudlayout.res CHudLocalPlayerDisplay: x r160, y r91, the bottom right), and the
// weapon slots above it (HudWeaponSelection) and drawn with its images and fonts
// (converted by hudconv). Coordinates are the game's 640x480 proportional units, scaled by
// screen height / 480 ([SDK] vgui proportional scaling).
#pragma once

#include <stdint.h>

#include "../game/player.h"
#include "../render/hud_draw.h"

namespace demo {

class HealthPanel {
public:
    // `icons`: the loaded mod_textures.txt icons (the item slots use the shared icon sheet).
    bool load(const char* data_dir, render::HudIcons* icons);
    bool ok() const { return bg_ != 0; }
    // Between render::hud_begin and hud_end.
    // v0.46: the survivor the player is ([Data] talker name: "Gambler", "NamVet", ...): the
    // panel's portrait becomes materials/vgui/s_panel_<name> and its _incap.
    void set_survivor(const char* who);
    void draw(const player::Player& p, int screen_w, int screen_h, bool speaks = false) const;
    // HudWeaponSelection: v0.44: a slot per carried weapon and item, each with its own icon
    // ([Data] the weapon scripts' TextureData), the one in hand outlined, the clip count (and the
    // reserve, if `reserve` >= 0) in the gun in hand's box.
    struct Slot {
        const char* icon = nullptr;     // texture name ("vgui/hud/icon_rifle"); null: empty slot
        int x = 0, y = 0, w = 0, h = 0; // the icon's rectangle in texels (w 0: whole texture)
        bool active = false;
    };
    // slots: primary, secondary, throwable, kit, pills. `clip` < 0: no count.
    void draw_weapon(const Slot slots[5], int clip, int reserve, int screen_w, int screen_h);
    // v0.48: a teammate's panel (CHudTeamDisplay, [Data] scripts/hudlayout.res and
    // resource/ui/hud/teamdisplayhud.res, teammatepanel.res and teammatepanel_incap.res):
    // `slot` 0..3 from the left, `who` the talker name (portrait), `name` the shown name, and
    // the small icons of a held throwable, kit and pills.
    struct Mate {
        const player::Player* p = nullptr;
        const char* who = "";
        const char* name = "";
        // The held items' small icons ([Data] mod_textures.txt icon_equip_*_small), null if none.
        const char* throwable = nullptr;
        const char* kit = nullptr;
        const char* pills = nullptr;
        bool speaks = false;  // v1.0.6 its player's voice is heard ([Data] "Voice", voice_icon "voice_player")
    };
    void draw_teammate(int slot, const Mate& m, int screen_w, int screen_h);
    // v1.0.1 what the panels will show, loaded while the map is: a survivor's portraits, a weapon's icon.
    void ready(const char* who) { head_of(who); }
    void ready_icon(const char* name) { icon(name); }

private:
    struct Icon {
        char name[64] = {};
        unsigned tex = 0;
        uint32_t w = 0, h = 0;
    };
    const Icon* icon(const char* name);  // loaded on first use
    struct Head {
        char who[16];
        unsigned head, incap;
    };
    Head heads_[8] = {};
    const Head* head_of(const char* who);  // v0.48: loads a portrait pair on first use
    render::HudIcons* icons_sheet_ = nullptr;
    struct Small {
        char name[40];
        render::HudIcon icon;
        bool ok;
    };
    Small small_[8] = {};
    int small_count_ = 0;
    const render::HudIcon* small_icon(const char* name);
    unsigned mate_bg_ = 0;           // vgui/hud/healthbar_bg_1  // v0.46: the portraits loaded so far, by talker name
    int head_count_ = 0;
    const char* data_dir_ = nullptr;
    Icon icons_[48];
    int icon_count_ = 0;
    unsigned pistol_icon_ = 0;
    render::HudIcon slot_icon_[3] = {};  // empty throwable, medkit, pills slots
    bool slot_ok_[3] = {};
    render::HudFont ammo_;
    unsigned bg_ = 0, bar_[4] = {}, head_ = 0, head_incap_ = 0, dead_ = 0;  // bar: green, orange, red, white
    render::HudFont number_, icon_, icon_large_;  // [Data] HUDHealth, L4D_Icons, L4D_Icons_large
};

}  // namespace demo
