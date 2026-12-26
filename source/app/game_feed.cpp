// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "game_feed.h"

#include <math.h>
#include <string.h>
#include <strings.h>

#include "menu.h"

namespace demo {

namespace {
constexpr size_t kMaxNotices = 6;     // [Data] HudDeathNotice MaxDeathNotices
constexpr float kNoticeTime = 6.f;    // [Ours] seconds on screen, the last one fading
constexpr float kNoticeTop = 0.38f;   // [Obs] first line's top, fraction of the screen height
constexpr float kNoticeLeft = 10.f / 640.f;  // [Obs] left margin, fraction of the width
constexpr uint32_t kWhite = 0xE6E6E600u;     // [Obs] award text
constexpr uint32_t kRed = 0xE0202000u;       // [Obs] a special's kill: red text...
constexpr uint32_t kRedBox = 0x40000000u;    // ...on a dark red box
constexpr uint32_t kNameBlue = 0x8AB6DB00u;  // [Data] clientscheme "Blue" 138 182 219, [Obs] the name colour
}  // namespace

bool GameFeed::load(const char* data_dir, const menu::Strings* strings) {
    strings_ = strings;
    return render::hud_load_font(data_dir, "uidefault", &font_);
}

void GameFeed::notice(const char* token, const char* s1, const char* s2, bool kill) {
    if (!strings_ || !token) return;
    const char* pat = strings_->get(token);
    const char* bare = token[0] == '#' ? token + 1 : token;
    if (!pat || strcmp(pat, bare) == 0) return;  // not in the strings
    Line l;
    l.text = format_notice(pat, s1, s2);
    l.kill = kill;
    lines_.push_back(l);
    if (lines_.size() > kMaxNotices) lines_.erase(lines_.begin());
}

std::string GameFeed::pattern(const char* token) const {
    if (!strings_ || !token) return {};
    const char* pat = strings_->get(token);
    return pat && strcmp(pat, token[0] == '#' ? token + 1 : token) != 0 ? pat : "";
}

std::string GameFeed::text_for(const char* token, const char* s1, const char* s2) const {
    if (!strings_ || !token) return {};
    const char* pat = strings_->get(token);
    const char* bare = token[0] == '#' ? token + 1 : token;
    if (!pat || strcmp(pat, bare) == 0) return {};
    return format_notice(pat, s1, s2);
}

void GameFeed::draw_progress(const char* title_token, const char* line_token, const char* s1, float frac, int screen_w, int screen_h) const {
    if (!font_.ok()) return;
    // [Obs] a bar about a third of the screen wide below the crosshair, the title above it and
    // the other survivor's name under it; [Ours] the exact sizes and colours.
    const float sw = static_cast<float>(screen_w), sh = static_cast<float>(screen_h);
    const float w = roundf(sw * 0.3f), h = 10.f, x = roundf((sw - w) * 0.5f), y = roundf(sh * 0.62f);
    frac = frac < 0 ? 0 : frac > 1 ? 1 : frac;
    const std::string title = text_for(title_token);
    if (!title.empty()) {
        const float tw = font_.width(title.c_str());
        render::hud_text(font_, roundf((sw - tw) * 0.5f), y - static_cast<float>(font_.h.cell) - 3.f, kWhite | 0xFFu, title.c_str(), true);
    }
    render::hud_rect(x - 2.f, y - 2.f, w + 4.f, h + 4.f, 0x000000A0u);
    render::hud_rect(x, y, roundf(w * frac), h, 0xE6E6E6FFu);
    if (line_token && s1) {
        const std::string line = text_for(line_token, s1);
        if (!line.empty()) {
            const float lw = font_.width(line.c_str());
            render::hud_text(font_, roundf((sw - lw) * 0.5f), y + h + 5.f, kWhite | 0xFFu, line.c_str(), true);
        }
    }
}

void GameFeed::draw_hint(const char* text, int screen_w, int screen_h) const {
    if (!font_.ok() || !text || !*text) return;
    const float tw = font_.width(text);
    render::hud_text(font_, roundf((static_cast<float>(screen_w) - tw) * 0.5f), roundf(static_cast<float>(screen_h) * 0.58f), kWhite | 0xFFu, text,
                     true);
}

void GameFeed::update(float dt) {
    for (Line& l : lines_) l.age += dt;
    while (!lines_.empty() && lines_.front().age >= kNoticeTime) lines_.erase(lines_.begin());
}

void GameFeed::draw(int screen_w, int screen_h) const {
    if (!font_.ok() || lines_.empty()) return;
    const float x = roundf(kNoticeLeft * static_cast<float>(screen_w));
    float y = roundf(kNoticeTop * static_cast<float>(screen_h));
    const float step = static_cast<float>(font_.h.cell) + 4.f;
    for (const Line& l : lines_) {
        const float a = fminf(1.f, kNoticeTime - l.age);  // the last second fades
        const uint32_t alpha = static_cast<uint32_t>(fmaxf(0.f, a) * 255.f + 0.5f);
        if (l.kill) {
            const float w = font_.width(l.text.c_str());
            const uint32_t box_a = static_cast<uint32_t>(fmaxf(0.f, a) * 160.f + 0.5f);
            render::hud_rect(x - 3.f, y - 1.f, w + 6.f, static_cast<float>(font_.h.cell) + 2.f, kRedBox | box_a);
            render::hud_text(font_, x, y, kRed | alpha, l.text.c_str(), false);
        } else {
            render::hud_text(font_, x, y, kWhite | alpha, l.text.c_str(), true);
        }
        y += step;
    }
}

void GameFeed::draw_name(const rmath::Mat4& vp, const float head[3], const char* name, int screen_w, int screen_h) const {
    if (!font_.ok() || !name) return;
    const rmath::Vec4 c = rmath::transform(vp, rmath::v3(head[0], head[1], head[2]));
    if (c.w <= 1.f) return;
    const float nx = c.x / c.w, ny = c.y / c.w;
    if (fabsf(nx) > 1.f || fabsf(ny) > 1.f) return;
    const float w = font_.width(name);
    const float sx = (nx * 0.5f + 0.5f) * static_cast<float>(screen_w);
    const float sy = (0.5f - ny * 0.5f) * static_cast<float>(screen_h);
    render::hud_text(font_, roundf(sx - w * 0.5f), roundf(sy - static_cast<float>(font_.h.cell)), kNameBlue | 0xFFu, name, true);
}

}  // namespace demo
