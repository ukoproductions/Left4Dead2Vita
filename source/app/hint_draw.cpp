// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "hint_draw.h"

#include <math.h>
#include <string.h>
#include <strings.h>

namespace demo {

namespace {
// v1.0.0 the 360's bindings (controls.h) on the Vita's buttons. A small letter is a corner to touch: a, b on the rear pad, c, d
// on the screen.
const struct {
    const char* bind;
    HintKey key;
} kKeys[] = {
    {"+use", {"icon_key_generic", "", 'S'}},      {"+attack", {"icon_key_generic", "R", 0}},
    {"+attack2", {"icon_key_generic", "L", 0}},   {"+reload", {"icon_key_generic", "", 'O'}},
    {"+jump", {"icon_key_generic", "", 'X'}},     {"lastinv", {"icon_key_generic", "", 'T'}},
    {"+invnext", {"icon_key_generic", "", 'T'}},  {"+invprev", {"icon_key_generic", "", 'T'}},
    {"slot1", {"icon_key_generic", "", 'T'}},     {"slot2", {"icon_key_generic", "", 'T'}},
    {"slot3", {"icon_key_left", "", 0}},          {"slot4", {"icon_key_right", "", 0}},
    {"slot5", {"icon_key_down", "", 0}},          {"impulse 100", {"icon_key_up", "", 0}},
    {"+duck", {"icon_key_generic", "", 'a'}},     {"toggle_duck", {"icon_key_generic", "", 'a'}},
    {"+lookspin", {"icon_key_generic", "", 'b'}}, {"vocalize smartlook", {"icon_key_generic", "", 'c'}},
    {"+zoom", {"icon_key_generic", "", 'd'}},
};

void sign(char shape, float cx, float cy, float r, uint32_t c) {
    const float w = fmaxf(2.f, r * 0.28f);
    if (shape == 'X') {
        render::hud_line(cx - r, cy - r, cx + r, cy + r, w, c);
        render::hud_line(cx - r, cy + r, cx + r, cy - r, w, c);
    } else if (shape == 'S') {
        render::hud_line(cx - r, cy - r, cx + r, cy - r, w, c);
        render::hud_line(cx + r, cy - r, cx + r, cy + r, w, c);
        render::hud_line(cx + r, cy + r, cx - r, cy + r, w, c);
        render::hud_line(cx - r, cy + r, cx - r, cy - r, w, c);
    } else if (shape == 'T') {
        render::hud_line(cx, cy - r, cx + r, cy + r * 0.8f, w, c);
        render::hud_line(cx + r, cy + r * 0.8f, cx - r, cy + r * 0.8f, w, c);
        render::hud_line(cx - r, cy + r * 0.8f, cx, cy - r, w, c);
    } else if (shape >= 'a' && shape <= 'd') {  // [Ours] the Vita's screen, with the corner to touch filled in
        float hx = r * 1.5f, hy = r * 0.9f;
        const float thin = fmaxf(1.f, w * 0.6f);
        if (shape <= 'b') {  // v1.0.3 the rear pad: smaller, in the Vita's outline with its round ends
            const float ox = hx * 1.35f, oy = hy * 1.35f;
            render::hud_line(cx - hx, cy - oy, cx + hx, cy - oy, thin, c);
            render::hud_line(cx - hx, cy + oy, cx + hx, cy + oy, thin, c);
            for (float s : {-1.f, 1.f}) {
                render::hud_line(cx + s * hx, cy - oy, cx + s * ox, cy - oy * 0.4f, thin, c);
                render::hud_line(cx + s * ox, cy - oy * 0.4f, cx + s * ox, cy + oy * 0.4f, thin, c);
                render::hud_line(cx + s * ox, cy + oy * 0.4f, cx + s * hx, cy + oy, thin, c);
            }
            hx *= 0.85f;
            hy *= 0.75f;
        }
        render::hud_line(cx - hx, cy - hy, cx + hx, cy - hy, thin, c);
        render::hud_line(cx + hx, cy - hy, cx + hx, cy + hy, thin, c);
        render::hud_line(cx + hx, cy + hy, cx - hx, cy + hy, thin, c);
        render::hud_line(cx - hx, cy + hy, cx - hx, cy - hy, thin, c);
        const bool right = shape == 'b' || shape == 'd', low = shape == 'c' || shape == 'd';
        const float x = right ? cx + hx * 0.5f : cx - hx, y = low ? cy + hy * 0.5f : cy - hy * 0.5f;
        render::hud_line(x, y, x + hx * 0.5f, y, hy, c);
    } else if (shape == 'O') {
        for (int i = 0; i < 12; ++i) {
            const float a = static_cast<float>(i) * 0.5235988f, b = a + 0.5235988f;
            render::hud_line(cx + r * cosf(a), cy + r * sinf(a), cx + r * cosf(b), cy + r * sinf(b), w, c);
        }
    }
}
}  // namespace

bool hint_key(const std::string& binding, int tick, HintKey* out) {
    const HintKey* have[8];
    int n = 0;
    for (size_t at = 0; at <= binding.size() && n < 8;) {
        size_t e = binding.find(';', at);
        if (e == std::string::npos) e = binding.size();
        const std::string b = binding.substr(at, e - at);
        for (const auto& k : kKeys) {
            if (strcasecmp(k.bind, b.c_str())) continue;
            bool dup = false;
            for (int i = 0; i < n; ++i) dup = dup || (!strcmp(have[i]->icon, k.key.icon) && !strcmp(have[i]->text, k.key.text) && have[i]->shape == k.key.shape);
            if (!dup) have[n++] = &k.key;
        }
        at = e + 1;
    }
    if (!n) return false;
    *out = *have[tick % n];
    return true;
}

float hint_icon_aspect(render::HudIcons& icons, const char* name) {
    render::HudIcon ic;
    if (!strcasecmp(name, "use_binding")) name = "icon_key_generic";
    return icons.find(name, &ic) && ic.h > 0 ? ic.w / ic.h : 1.f;
}

void hint_draw(loc::Panel& panel, render::HudIcons& icons, const render::HudFont& font, double now) {
    (void)now;
    for (loc::Target& t : panel.targets()) {
        if (!t.drawing || t.alpha <= 0) continue;
        const uint32_t a = static_cast<uint32_t>(255.f * t.alpha), white = 0xFFFFFF00u | a;
        const std::string& name = t.on_screen || t.off_icon.empty() ? t.on_icon : t.off_icon;
        render::HudIcon ic;
        HintKey key;
        if (!strcasecmp(name.c_str(), "use_binding")) {
            if (hint_key(t.binding, t.bind_tick, &key) && icons.find(key.icon, &ic)) {
                render::hud_icon(ic, t.x, t.y, t.wide, t.tall, white);
                const float cx = t.x + t.wide / 2, cy = t.y + t.tall / 2;
                if (key.shape) sign(key.shape, cx, cy, t.tall * 0.2f, a);
                else if (key.text[0]) render::hud_text(font, roundf(cx - font.width(key.text) / 2) - 1, roundf(cy - font.h.cell * 0.5f) - 1, a, key.text, false);
            }
        } else if (icons.find(name.c_str(), &ic)) {
            render::hud_icon(ic, t.x, t.y, t.wide, t.tall, white);
        }
        if (t.arrow != loc::Arrow::None) {
            // [Data] mod_textures.txt has the right and the up arrows; the others are the same turned over.
            const bool side = t.arrow == loc::Arrow::Left || t.arrow == loc::Arrow::Right;
            if (icons.find(side ? "icon_arrow_right" : "icon_arrow_up", &ic)) {
                if (t.arrow == loc::Arrow::Left) std::swap(ic.u0, ic.u1);
                if (t.arrow == loc::Arrow::Down) std::swap(ic.v0, ic.v1);
                float x = t.x, y = t.y;
                if (t.arrow == loc::Arrow::Left) x -= t.wide;
                if (t.arrow == loc::Arrow::Right) x += t.wide + (t.on_screen ? t.row + 5.f : 0.f);
                if (t.arrow == loc::Arrow::Up) y -= t.tall;
                if (t.arrow == loc::Arrow::Down) y += t.tall;
                render::hud_icon(ic, x, y, t.wide, t.tall, white);
            }
        }
        if (!t.show_caption || t.caption.empty()) continue;
        const float x = t.x + t.wide + 5.f, y = t.y + t.tall / 2 - floorf(static_cast<float>(font.h.cell) / 2);
        const uint32_t color = (t.color & 0xFFFFFF00u) | a;
        auto line = [&](const std::string& s, float ly) {
            render::hud_text(font, x, ly, a, s.c_str(), false);
            render::hud_text(font, x - 1, ly - 1, color, s.c_str(), false);
        };
        if (!t.two_lines) {
            line(t.caption, y);
            continue;
        }
        // Broken at the first space past half its width (locator_split_len 0.5).
        std::string s = t.caption;
        size_t cut = std::string::npos;
        for (size_t i = s.find(' '); i != std::string::npos; i = s.find(' ', i + 1))
            if (font.width(s.substr(0, i).c_str()) > t.row) {
                cut = i;
                break;
            }
        line(s.substr(0, cut), y);
        if (cut != std::string::npos) line(s.substr(cut + 1), y + static_cast<float>(font.h.cell));
    }
}

}  // namespace demo
