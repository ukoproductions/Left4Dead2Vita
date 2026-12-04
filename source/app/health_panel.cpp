#include "health_panel.h"

#include <math.h>
#include <stdio.h>

#include "../platform/log.h"
#include "../render/texture_cache.h"

namespace demo {

bool HealthPanel::load(const char* data_dir, render::HudIcons* icons) {
    auto tex = [&](const char* name) {
        const unsigned t = render::load_vtex_file(data_dir, name, render::TexFilter::Bilinear);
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
    render::hud_load_font(data_dir, "hudammo", &ammo_);
    pistol_icon_ = tex("vgui/hud/icon_pistol");
    // [Data] scripts/mod_textures.txt: the item slots' icons (vgui/hud/iconsheet).
    if (icons) {
        const char* names[3] = {"icon_equip_molotov", "icon_equip_medkit", "icon_equip_pills"};
        for (int i = 0; i < 3; ++i) slot_ok_[i] = icons->find(names[i], &slot_icon_[i]);
    }
    LOGI("health panel %s", ok() ? "ready" : "unavailable");
    return ok();
}

void HealthPanel::draw(const player::Player& p, int screen_w, int screen_h) const {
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
    char num[16];
    if (p.life == player::Life::Incapacitated) {
        // localplayerpanel_incap.res: the incapacitated portrait as the background, a thinner bar.
        img(head_incap_, -2, 16, 150, 75);
        bar(11, 54, 113, 12, p.incap_health / p.tune.incap_health, 0, 2);
        label(icon_, 12, 60, 26, ",");
        snprintf(num, sizeof num, "%d", static_cast<int>(ceilf(p.incap_health)));
        label(number_, 23, 60, 26, num);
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
}

void HealthPanel::draw_weapon(int clip, int screen_w, int screen_h) const {
    if (!pistol_icon_) return;
    const float k = static_cast<float>(screen_h) / 480.f;
    // [Data] scripts/hudlayout.res HudWeaponSelection: the panel at xpos r98, ypos c-90, 100 wide;
    // boxes end RightSideIndent 10 from its right edge. Rows from the top [Obs: the game's
    // 1200 x 750 HUD screenshot, to the pixel]: the primary weapon at PrimaryWeaponsYPos 10
    // (PrimaryWeaponBoxWide 53 x Tall 28; none carried here), the secondary weapon's box
    // (PistolBoxWide 53 x Tall 24) at 40.1, then the throwable, medkit and pills slots (IconSize
    // 24 square) every 26.24 units: the rows are 2.2 units apart on screen.
    const float px = static_cast<float>(screen_w) - 98.f * k, py = static_cast<float>(screen_h) * 0.5f - 90.f * k;
    const float right = px + (100.f - 10.f) * k;
    const float pistol_y = 40.1f, pistol_w = 53.f, pistol_h = 24.f, pitch = 26.24f;
    const float icon = 24.f;
    const float one = 1.f;  // the outlines are one pixel at every size [Obs]
    auto outline = [&](float x, float y, float w, float h, float t, uint32_t c) {
        render::hud_rect(x, y, w, t, c);
        render::hud_rect(x, y + h - t, w, t, c);
        render::hud_rect(x, y + t, t, h - 2 * t, c);
        render::hud_rect(x + w - t, y + t, t, h - 2 * t, c);
    };
    // [Data] resource/clientscheme.res: SelectionSelectedBoxBg 0 0 0 190 (the weapon in hand),
    // SelectionEmptyBoxBg 0 0 0 80; SelectedItemColor 142 214 57. [Obs] every box has a faint
    // light outline (white at 16%); the weapon in hand a green one 1.5 units wide, across the
    // box's edge.
    const uint32_t sel = 0x8ED639FFu, edge = 0xFFFFFF29u;
    const float x0 = right - pistol_w * k, y0 = py + pistol_y * k;
    render::hud_rect(x0, y0, pistol_w * k, pistol_h * k, 0x000000BEu);
    const float gt = fmaxf(1.f, roundf(1.5f * k));
    outline(x0 - gt * 0.5f, y0 - gt * 0.5f, pistol_w * k + gt, pistol_h * k + gt, gt, sel);
    // [Data] weapon_pistol.txt TextureData "weapon": vgui/hud/icon_pistol x 64, 64 x 64 (the right
    // half of the sheet); IconSize 24 against the box's right edge [Obs], IconYPos_lodef 2 (the
    // Vita's 544 lines are not high definition, as for the fonts).
    render::hud_image(pistol_icon_, right - icon * k, y0 + 2.f * k, icon * k, icon * k, 0.5f, 0, 1.f, 1.f, sel);
    // [Data] PistolAmmoFont HudAmmo, PrimaryAmmoXPos 22: the count ends there [Obs], centred in
    // the box [Obs: the first screenshot's pistol].
    char num[8];
    snprintf(num, sizeof num, "%d", clip);
    if (ammo_.ok())
        render::hud_text(ammo_, roundf(x0 + 22.f * k - ammo_.width(num)), roundf(y0 + (pistol_h * k - ammo_.h.cell) * 0.5f), sel, num, false);
    // The item slots, empty: SelectionEmptyBoxBg, the outline, the slot's icon at 29% [Obs].
    for (int i = 0; i < 3; ++i) {
        const float sx = right - icon * k, sy = py + (pistol_y + pitch * static_cast<float>(i + 1)) * k;
        render::hud_rect(sx, sy, icon * k, icon * k, 0x00000050u);
        outline(sx, sy, icon * k, icon * k, one, edge);
        if (slot_ok_[i]) render::hud_icon(slot_icon_[i], sx, sy, icon * k, icon * k, 0xFFFFFF4Au);
    }
}

}  // namespace demo
