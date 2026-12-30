// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "health_panel.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "../platform/log.h"
#include "../render/texture_cache.h"

namespace demo {

bool HealthPanel::load(const char* data_dir, render::HudIcons* icons) {
    data_dir_ = data_dir;
    auto tex = [&](const char* name) {
        const unsigned t = render::acquire_vtex(data_dir, name, render::TexFilter::Bilinear);
        if (!t) LOGI("health panel: no textures/%s.vtex (run hudconv)", name);
        return t;
    };
    bg_ = tex("vgui/hud/healthbar_bg_player");
    bar_[0] = tex("vgui/hud/healthbar_withglow_green");
    bar_[1] = tex("vgui/hud/healthbar_withglow_orange");
    bar_[2] = tex("vgui/hud/healthbar_withglow_red");
    bar_[3] = tex("vgui/hud/healthbar_withglow_white");
    head_ = tex("vgui/s_panel_gambler");
    head_incap_ = tex("vgui/s_panel_gambler_incap");
    dead_ = tex("vgui/hud/overlay_dead");
    render::hud_load_font(data_dir, "hudhealth", &number_);
    render::hud_load_font(data_dir, "l4d_icons", &icon_);
    if (!render::hud_load_font(data_dir, "l4d_icons_large", &icon_large_)) icon_large_ = icon_;  // v1.0.6; not in files converted before
    render::hud_load_font(data_dir, "hudammo", &ammo_);
    pistol_icon_ = tex("vgui/hud/icon_pistol");
    // [Data] scripts/mod_textures.txt: the item slots' icons (vgui/hud/iconsheet).
    if (icons) {
        const char* names[3] = {"icon_equip_molotov", "icon_equip_medkit", "icon_equip_pills"};
        for (int i = 0; i < 3; ++i) slot_ok_[i] = icons->find(names[i], &slot_icon_[i]);
    }
    // v0.48: the teammates' panels. [Data] teammatepanel.res: the slots' small icons.
    icons_sheet_ = icons;
    mate_bg_ = render::acquire_vtex(data_dir, "vgui/hud/healthbar_bg_1", render::TexFilter::Bilinear);
    if (!mate_bg_) LOGI("health panel: no vgui/hud/healthbar_bg_1 (rerun hudconv); the teammates use the player's background");
    LOGI("health panel %s", ok() ? "ready" : "unavailable");
    return ok();
}

const HealthPanel::Head* HealthPanel::head_of(const char* who) {
    if (!data_dir_ || !who) return nullptr;
    for (int i = 0; i < head_count_; ++i)
        if (strcasecmp(heads_[i].who, who) == 0) return &heads_[i];
    // [Data] the portraits are named by model, not talker name: TeenGirl is s_panel_teenangst.
    static const char* const kMap[][2] = {{"Gambler", "gambler"}, {"Producer", "producer"}, {"Coach", "coach"},
                                          {"Mechanic", "mechanic"}, {"NamVet", "namvet"}, {"TeenGirl", "teenangst"},
                                          {"Manager", "manager"}, {"Biker", "biker"}};
    const char* stem = nullptr;
    for (const auto& m : kMap)
        if (strcasecmp(m[0], who) == 0) stem = m[1];
    if (!stem || head_count_ == 8) return nullptr;
    char name[64];
    Head& h = heads_[head_count_++];
    snprintf(h.who, sizeof h.who, "%s", who);
    snprintf(name, sizeof name, "vgui/s_panel_%s", stem);
    h.head = render::acquire_vtex(data_dir_, name, render::TexFilter::Bilinear);
    snprintf(name, sizeof name, "vgui/s_panel_%s_incap", stem);
    h.incap = render::acquire_vtex(data_dir_, name, render::TexFilter::Bilinear);
    if (!h.head || !h.incap) LOGI("health panel: no %s portrait (run hudconv)", stem);
    return &h;
}

void HealthPanel::set_survivor(const char* who) {
    const Head* h = head_of(who);
    if (!h) return;
    if (h->head) head_ = h->head;
    if (h->incap) head_incap_ = h->incap;
}

void HealthPanel::draw_teammate(int slot, const Mate& m, int screen_w, int screen_h) {
    if (!ok() || !m.p) return;
    const player::Player& p = *m.p;
    const float k = static_cast<float>(screen_h) / 480.f;
    (void)screen_w;
    // [Data] CHudTeamDisplay: xpos 5, ypos r73; TeamPlayer1..4 at xpos 0, 138, 276, 414.
    const float ox = (5.f + 138.f * static_cast<float>(slot)) * k, oy = static_cast<float>(screen_h) - 73.f * k;
    auto img = [&](unsigned t, float x, float y, float w, float h, uint32_t c = 0xFFFFFFFFu, float u1 = 1.f) {
        if (t) render::hud_image(t, ox + x * k, oy + y * k, w * k, h * k, 0, 0, u1, 1, c);
    };
    auto label = [&](float x, float y, float tall, const char* s) {
        if (!number_.ok()) return;
        render::hud_text(number_, ox + x * k, oy + y * k + (tall * k - number_.h.cell) * 0.5f, 0xFFFFFFFFu, s, false);
    };
    const Head* h = head_of(m.who);
    const bool incap = p.life == player::Life::Incapacitated;
    char num[16];
    // v1.0.6 [Data] "Voice", over the rest (zpos 3): the letter V of L4D_Icons while the player speaks.
    auto voice = [&](float x, float y) {
        if (m.speaks && icon_.ok()) render::hud_text(icon_, ox + x * k, oy + y * k, 0xFFFFFFFFu, "V", false);
    };
    if (incap) {
        // teammatepanel_incap.res: the incapacitated portrait as the background (xpos -2, ypos 2,
        // 160 x 80), the bar at 11 42 (121 x 12), the name at 11 56, the status at 108 18.
        img(h ? h->incap : 0, -2, 2, 160, 80);
        const float f = p.incap_health / p.tune.incap_health;
        if (f > 0) img(bar_[2], 11, 42, 121 * (f > 1 ? 1 : f), 12, 0xFFFFFFFFu, f > 1 ? 1 : f);
        snprintf(num, sizeof num, "%d", static_cast<int>(ceilf(p.incap_health)));
        label(108, 18, 12, num);
        label(11, 56, 12, m.name);
        voice(21, 0);
        return;
    }
    // teammatepanel.res: BackgroundImage -3 9 (143 x 70), drawColor 80 76 82 255; Head 3 16
    // (35 x 35); Health 40 40 (94 x 12); Name 13 55; Status 4 0; the slot icons 84/98/112 23 (14 x 14).
    img(mate_bg_ ? mate_bg_ : bg_, -3, 9, 143, 70, 0x504C52FFu);
    img(h ? h->head : 0, 3, 16, 35, 35);
    const float total = player::total_health(p);
    if (p.life == player::Life::Alive) {
        const int which = total >= p.tune.limp_health ? 0 : total >= 25.f ? 1 : 2;
        float f = p.health / p.tune.max_health;
        f = f < 0 ? 0 : f > 1 ? 1 : f;
        if (f > 0) img(bar_[which], 40, 40, 94 * f, 12, 0xFFFFFFFFu, f);
        float t = p.temp_health / p.tune.max_health;
        if (f + t > 1) t = 1 - f;
        if (t > 0) render::hud_image(bar_[3], ox + (40 + 94 * f) * k, oy + 40 * k, 94 * t * k, 12 * k, f, 0, f + t, 1, 0xFFFFFFFFu);
    }
    snprintf(num, sizeof num, "%d", p.life == player::Life::Dead ? 0 : static_cast<int>(ceilf(total)));
    label(4, 0, 12, num);
    label(13, 55, 12, m.name);
    const char* held[3] = {m.throwable, m.kit, m.pills};
    const float ix[3] = {84, 98, 112};
    for (int i = 0; i < 3; ++i)
        if (const render::HudIcon* ic = small_icon(held[i])) render::hud_icon(*ic, ox + ix[i] * k, oy + 23 * k, 14 * k, 14 * k, 0xFFFFFFFFu);
    if (p.life == player::Life::Dead) img(dead_, 0, 16, 256, 128);
    voice(26, 3);
}

void HealthPanel::draw(const player::Player& p, int screen_w, int screen_h, bool speaks) const {
    if (!ok()) return;
    const float k = static_cast<float>(screen_h) / 480.f;
    // [Data] CHudLocalPlayerDisplay: xpos r160, ypos r91 (from the right and bottom edges, in
    // proportional units); its LocalPlayer panel at 0 0. usetitlesafe: no inset on the Vita.
    const float ox = static_cast<float>(screen_w) - 160.f * k, oy = static_cast<float>(screen_h) - 91.f * k;
    auto img = [&](unsigned t, float x, float y, float w, float h, uint32_t c = 0xFFFFFFFFu, float u1 = 1.f) {
        render::hud_image(t, ox + x * k, oy + y * k, w * k, h * k, 0, 0, u1, 1, c);
    };
    // A west-aligned label: text centred vertically in its box ([SDK] vgui Label).
    auto label = [&](const render::HudFont& f, float x, float y, float tall, const char* s) {
        if (!f.ok()) return;
        render::hud_text(f, ox + x * k, oy + y * k + (tall * k - f.h.cell) * 0.5f, 0xFFFFFFFFu, s, false);
    };
    // Bar image by health: [Bin] survivor_limp_health (40) is where the survivor limps; below
    // 25 the bar is red [Ours]. Temporary health follows in white [Ours].
    auto bar = [&](float x, float y, float w, float h, float frac, float temp_frac, int which) {
        frac = frac < 0 ? 0 : frac > 1 ? 1 : frac;
        if (frac > 0) img(bar_[which], x, y, w * frac, h, 0xFFFFFFFFu, frac);
        float t = temp_frac;
        if (frac + t > 1) t = 1 - frac;
        if (t > 0) render::hud_image(bar_[3], ox + (x + w * frac) * k, oy + y * k, w * t * k, h * k, frac, 0, frac + t, 1, 0xFFFFFFFFu);
    };
    // v1.0.6 [Data] "Voice", over the rest (zpos 3): the letter V of L4D_Icons_large while this player's microphone sends.
    auto voice = [&](float x, float y) {
        if (speaks && icon_large_.ok()) render::hud_text(icon_large_, ox + x * k, oy + y * k, 0xFFFFFFFFu, "V", false);
    };
    char num[16];
    if (p.life == player::Life::Incapacitated) {
        // localplayerpanel_incap.res: the incapacitated portrait as the background, a thinner bar.
        img(head_incap_, -2, 16, 150, 75);
        bar(11, 54, 113, 12, p.incap_health / p.tune.incap_health, 0, 2);
        label(icon_, 12, 60, 26, ",");
        snprintf(num, sizeof num, "%d", static_cast<int>(ceilf(p.incap_health)));
        label(number_, 23, 60, 26, num);
        voice(30, 0);
        return;
    }
    // localplayerpanel.res. [Data] BackgroundImage drawColor 80 76 82 255.
    img(bg_, 0, 25, 220, 55, 0x504C52FFu);
    img(head_, 7, 36, 36, 35);
    const float total = player::total_health(p);
    const int which = total >= p.tune.limp_health ? 0 : total >= 25.f ? 1 : 2;
    if (p.life == player::Life::Alive) bar(44, 56, 111, 17, p.health / p.tune.max_health, p.temp_health / p.tune.max_health, which);
    label(icon_, 46, 31, 26, ",");
    snprintf(num, sizeof num, "%d", p.life == player::Life::Dead ? 0 : static_cast<int>(ceilf(total)));
    label(number_, 56, 32, 26, num);
    if (p.life == player::Life::Dead) img(dead_, 20, 28, 256, 128);
    voice(28, 12);
}

const render::HudIcon* HealthPanel::small_icon(const char* name) {
    if (!name || !icons_sheet_) return nullptr;
    for (int i = 0; i < small_count_; ++i)
        if (strcmp(small_[i].name, name) == 0) return small_[i].ok ? &small_[i].icon : nullptr;
    if (small_count_ == 8) return nullptr;
    Small& s = small_[small_count_++];
    snprintf(s.name, sizeof s.name, "%s", name);
    s.ok = icons_sheet_->find(name, &s.icon);
    return s.ok ? &s.icon : nullptr;
}

const HealthPanel::Icon* HealthPanel::icon(const char* name) {
    if (!name || !name[0] || !data_dir_) return nullptr;
    for (int i = 0; i < icon_count_; ++i)
        if (strcmp(icons_[i].name, name) == 0) return icons_[i].tex ? &icons_[i] : nullptr;
    if (icon_count_ == static_cast<int>(sizeof icons_ / sizeof icons_[0])) return nullptr;
    Icon& ic = icons_[icon_count_++];
    snprintf(ic.name, sizeof ic.name, "%s", name);
    ic.tex = render::acquire_vtex(data_dir_, name, render::TexFilter::Bilinear, nullptr, nullptr, &ic.w, &ic.h);
    return ic.tex ? &ic : nullptr;
}

void HealthPanel::draw_weapon(const Slot slots[5], int clip, int reserve, int screen_w, int screen_h) {
    const float k = static_cast<float>(screen_h) / 480.f;
    // [Data] scripts/hudlayout.res HudWeaponSelection: the panel at xpos r98, ypos c-90, 100 wide;
    // boxes end RightSideIndent 10 from its right edge. Rows from the top [Obs: the game's
    // 1200 x 750 HUD screenshot, to the pixel]: the primary weapon at PrimaryWeaponsYPos 10
    // (PrimaryWeaponBoxWide 53 x Tall 28), the secondary weapon's box (PistolBoxWide 53 x Tall
    // 24) at 40.1, then the throwable, medkit and pills slots (IconSize 24 square) every 26.24.
    const float px = static_cast<float>(screen_w) - 98.f * k, py = static_cast<float>(screen_h) * 0.5f - 90.f * k;
    const float right = px + (100.f - 10.f) * k;
    const float box_w = 53.f, pitch = 26.24f, isz = 24.f;
    const float one = 1.f;  // the outlines are one pixel at every size [Obs]
    auto outline = [&](float x, float y, float w, float h, float t, uint32_t c) {
        render::hud_rect(x, y, w, t, c);
        render::hud_rect(x, y + h - t, w, t, c);
        render::hud_rect(x, y + t, t, h - 2 * t, c);
        render::hud_rect(x + w - t, y + t, t, h - 2 * t, c);
    };
    // [Data] resource/clientscheme.res: SelectionSelectedBoxBg 0 0 0 190 (the weapon in hand),
    // SelectionEmptyBoxBg 0 0 0 80; SelectedItemColor 142 214 57. [Obs] every box has a faint
    // light outline (white at 16%); the one in hand a green one 1.5 units wide.
    const uint32_t sel = 0x8ED639FFu, edge = 0xFFFFFF29u;
    const float gt = fmaxf(1.f, roundf(1.5f * k));
    // The icon inside a box, its aspect kept, against the box's right edge [Obs: the pistol].
    auto draw_icon = [&](const Slot& sl, float bx, float by, float bw, float bh, uint32_t color) {
        const Icon* ic = icon(sl.icon);
        if (!ic || !ic->w || !ic->h) return false;
        const float tw = static_cast<float>(sl.w ? sl.w : static_cast<int>(ic->w)), th = static_cast<float>(sl.h ? sl.h : static_cast<int>(ic->h));
        float h = bh - 2.f * k, w = h * tw / th;
        if (w > bw - 2.f * k) {
            w = bw - 2.f * k;
            h = w * th / tw;
        }
        const float u0 = static_cast<float>(sl.x) / static_cast<float>(ic->w), v0 = static_cast<float>(sl.y) / static_cast<float>(ic->h);
        render::hud_image(ic->tex, bx + bw - w - 1.f * k, by + (bh - h) * 0.5f, w, h, u0, v0, u0 + tw / static_cast<float>(ic->w),
                          v0 + th / static_cast<float>(ic->h), color);
        return true;
    };
    // The two weapon boxes.
    const float rows_y[2] = {10.f, 40.1f}, rows_h[2] = {28.f, 24.f};
    for (int r = 0; r < 2; ++r) {
        const Slot& sl = slots[r];
        if (!sl.icon && r == 0) continue;  // [Obs] no primary: no box
        const float x0 = right - box_w * k, y0 = py + rows_y[r] * k, bw = box_w * k, bh = rows_h[r] * k;
        render::hud_rect(x0, y0, bw, bh, sl.active ? 0x000000BEu : 0x00000050u);
        if (sl.active) outline(x0 - gt * 0.5f, y0 - gt * 0.5f, bw + gt, bh + gt, gt, sel);
        else outline(x0, y0, bw, bh, one, edge);
        if (!draw_icon(sl, x0, y0, bw, bh, sl.active ? sel : 0xFFFFFFA0u) && r == 1 && pistol_icon_)
            render::hud_image(pistol_icon_, right - isz * k, y0 + 2.f * k, isz * k, isz * k, 0.5f, 0, 1.f, 1.f, sel);
        if (sl.active && clip >= 0 && ammo_.ok()) {
            // [Data] HudAmmo, PrimaryAmmoXPos 22: the count ends there [Obs], centred in the box.
            char num[16];
            snprintf(num, sizeof num, "%d", clip);
            render::hud_text(ammo_, roundf(x0 + 22.f * k - ammo_.width(num)), roundf(y0 + (bh - ammo_.h.cell) * 0.5f), sel, num, false);
            if (reserve >= 0) {  // [Ours] the reserve left of the box
                snprintf(num, sizeof num, "%d", reserve);
                render::hud_text(ammo_, roundf(x0 - 6.f * k - ammo_.width(num)), roundf(y0 + (bh - ammo_.h.cell) * 0.5f), sel, num, false);
            }
        }
    }
    // The item slots: empty ones faint (SelectionEmptyBoxBg and the sheet's icon at 29% [Obs]),
    // a held one with its own icon.
    for (int i = 0; i < 3; ++i) {
        const Slot& sl = slots[2 + i];
        const float sx = right - isz * k, sy = py + (40.1f + pitch * static_cast<float>(i + 1)) * k;
        render::hud_rect(sx, sy, isz * k, isz * k, sl.active ? 0x000000BEu : 0x00000050u);
        if (sl.active) outline(sx - gt * 0.5f, sy - gt * 0.5f, isz * k + gt, isz * k + gt, gt, sel);
        else outline(sx, sy, isz * k, isz * k, one, edge);
        if (sl.icon && draw_icon(sl, sx, sy, isz * k, isz * k, sl.active ? sel : 0xFFFFFFFFu)) continue;
        if (slot_ok_[i]) render::hud_icon(slot_icon_[i], sx, sy, isz * k, isz * k, sl.icon ? 0xFFFFFFFFu : 0xFFFFFF4Au);
    }
}

}  // namespace demo
