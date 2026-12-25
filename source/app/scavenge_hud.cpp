// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "scavenge_hud.h"

#include <stdio.h>

#include "../platform/log.h"
#include "../render/texture_cache.h"
#include "end_screens.h"

namespace demo {

void ScavengeHud::load(const char* data_dir, render::HudIcons* icons) {
    icons_ = icons;
    if (!render::hud_load_font(data_dir, "frametitle", &digits_)) LOGI("scavenge counter: no font frametitle");
    if (!render::hud_load_font(data_dir, "defaultlarge", &large_)) LOGI("scavenge counter: no font defaultlarge");
    panel_ = render::acquire_vtex(data_dir, "vgui/hud/scalablepanel_bgmidgrey_glow", render::TexFilter::Bilinear, nullptr, nullptr, &panel_w_, &panel_h_, nullptr, true);
    if (!panel_) LOGI("scavenge counter: its panel is not converted (data from before 0.67.0): a plain one is drawn");
}

bool ScavengeHud::scored(const ent::System::Scavenge& s) {
    const bool more = s.on && s.score > last_ && s.score > 0;
    last_ = s.score;
    return more;
}

void ScavengeHud::draw(const ent::System::Scavenge& s, int screen_w, int screen_h) {
    if (!s.on || !digits_.ok() || !large_.ok()) return;
    const float k = static_cast<float>(screen_h) / 480.f;
    const float x = static_cast<float>(screen_w) * 0.5f - 42.f * k, y = 23.f * k;
    const uint32_t white = 0xFFFFFFFFu;
    if (panel_) ends::scalable(panel_, panel_w_, panel_h_, x, y, 85.f * k, 43.f * k, 16.f, 5.f * k, white);
    else render::hud_rect(x, y, 85.f * k, 43.f * k, 0x00000090u);  // [Ours] until hudconv has run again
    render::HudIcon can;
    if (icons_ && icons_->find("icon_gas_can", &can)) render::hud_image(can.tex, x + 3.f * k, y + 7.f * k, 30.f * k, 30.f * k, can.u0, can.v0, can.u1, can.v1, white);
    // The three labels stand on the same line (24 tall from 10 down, their text at the bottom).
    const float bottom = y + 34.f * k;
    char t[16];
    snprintf(t, sizeof t, "%d", s.score);
    render::hud_text(digits_, x + 49.f * k - digits_.width(t), bottom - digits_.h.cell, white, t, false);
    render::hud_text(large_, x + 55.f * k - large_.width("/") * 0.5f, bottom - large_.h.cell, white, "/", false);
    snprintf(t, sizeof t, "%d", s.goal);
    render::hud_text(large_, x + 61.f * k, bottom - large_.h.cell, white, t, false);
}

}  // namespace demo
