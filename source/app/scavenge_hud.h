// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.67.0 the counter of the gas cans poured into the car (CHudScavengeProgress; [Data] scripts/hudlayout.res:
// 85 x 43 at the top of the screen's middle, resource/ui/hud/hudscavengeprogress.res): the can, how many are in and
// how many it takes. [Bin] client.dll: shown while the map's game_scavenge_progress_display is on; a new can plays
// "Scavenge.point_scored".
#pragma once

#include "../game/entities.h"
#include "../render/hud_draw.h"

namespace demo {

class ScavengeHud {
public:
    void load(const char* data_dir, render::HudIcons* icons);
    void draw(const ent::System::Scavenge& s, int screen_w, int screen_h);
    // True once for every can that came in while it is shown.
    bool scored(const ent::System::Scavenge& s);

private:
    render::HudIcons* icons_ = nullptr;
    render::HudFont digits_, large_;
    unsigned panel_ = 0;
    uint32_t panel_w_ = 0, panel_h_ = 0;
    int last_ = 0;
};

}  // namespace demo
