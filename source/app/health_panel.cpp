#include "health_panel.h"

#include <math.h>
#include <stdio.h>

#include "../platform/log.h"
#include "../render/texture_cache.h"

namespace demo {

bool HealthPanel::load(const char* data_dir) {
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
    LOGI("health panel %s", ok() ? "ready" : "unavailable");
    return ok();
}

void HealthPanel::draw(const player::Player& p, int screen_w, int screen_h) const {
    (void)screen_w;
    if (!ok()) return;
    const float k = static_cast<float>(screen_h) / 480.f;
    // [Data] CHudTeamDisplay: xpos 5, ypos r73; the local player's panel is the first one, at 0 0.
    // usetitlesafe: no inset on the Vita [Ours].
    const float ox = 5.f * k, oy = static_cast<float>(screen_h) - 73.f * k;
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

}  // namespace demo
