// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "res_panel.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "../platform/file.h"
#include "../platform/log.h"
#include "../render/texture_cache.h"
#include "end_screens.h"

namespace ui {

namespace {

struct Picture {
    std::string name;
    unsigned tex;
    uint32_t w, h;
};
struct Font {
    std::string file;
    render::HudFont f;
};
std::string s_dir;
render::HudIcons* s_icons = nullptr;
std::function<std::string(const char*)> s_localize;
std::vector<Picture> s_pictures;
std::vector<Font*> s_fonts;

const Picture& picture(const std::string& name) {
    for (const Picture& p : s_pictures)
        if (p.name == name) return p;
    Picture p{name, 0, 0, 0};
    if (!name.empty()) {
        p.tex = render::acquire_vtex(s_dir.c_str(), name.c_str(), render::TexFilter::Bilinear, nullptr, nullptr, &p.w, &p.h, nullptr, true);
        if (!p.tex) LOGI("panels: %s is not converted", name.c_str());
    }
    s_pictures.push_back(p);
    return s_pictures.back();
}

const render::HudFont* font_file(const char* file) {
    for (const Font* f : s_fonts)
        if (f->file == file) return f->f.ok() ? &f->f : nullptr;
    Font* f = new Font;
    f->file = file;
    render::hud_load_font(s_dir.c_str(), file, &f->f);
    s_fonts.push_back(f);
    return f->f.ok() ? &f->f : nullptr;
}

uint32_t faded(uint32_t rgba, float a) {
    a = a < 0 ? 0 : a > 1 ? 1 : a;
    return (rgba & 0xFFFFFF00u) | static_cast<uint32_t>(static_cast<float>(rgba & 0xFFu) * a + 0.5f);
}

}  // namespace

void panels_init(const char* data_dir, render::HudIcons* icons, std::function<std::string(const char*)> localize) {
    s_dir = data_dir;
    s_icons = icons;
    s_localize = std::move(localize);
}

const render::HudFont* panel_font(const char* scheme_name) {
    // [Data] resource/clientscheme.res for the 360: the face is one for all but the big digits, so a font of the same size serves.
    static const struct {
        const char *scheme, *file, *older;
    } kFonts[] = {{"SurvivalNumbers", "survivalnumbers", "frametitle"},     // 38
                  {"HudNumbers", "hudnumbers", "defaultlarge"},             // 28
                  {"FrameTitle", "frametitle", "defaultlarge"},             // 24
                  {"TransitionTitle", "frametitle", "defaultlarge"},        // 24
                  {"MenuTitle", "defaultlarge", "hudhealth"},               // 18
                  {"DefaultLarge", "defaultlarge", "hudhealth"},            // 18
                  {"InstructorTitle", "instructortitle", "defaultlarge"},   // 18, with a shadow
                  {"PlayerDisplayHealth", "playerdisplayhealth", "uidefault"},  // 15
                  {"PlayerDisplayName", "uidefault", "defaultmedium"},      // 14
                  {"Default", "uidefault", "defaultmedium"},                // 14
                  {"InstructorTitle_ss", "uidefault", "defaultmedium"},     // 14, with a shadow
                  {"BodyText_medium", "uidefault", "defaultmedium"},        // 14
                  {"OuttroStatsCrawl", "uidefault", "defaultmedium"},       // 14
                  {"PlayerName", "uidefault", "defaultmedium"},
                  {"MenuSubTitle", "client_defaultmedium", "uidefault"},    // 12
                  {"DefaultMedium", "client_defaultmedium", "uidefault"},   // 12
                  {"L4D_Icons", "l4d_icons", "l4d_icons"}};
    for (const auto& f : kFonts)
        if (!strcasecmp(f.scheme, scheme_name)) {
            const render::HudFont* r = font_file(f.file);
            return r ? r : font_file(f.older);
        }
    return font_file("uidefault");
}

unsigned panel_picture(const char* texture) { return picture(texture).tex; }
std::string panel_word(const char* token) { return s_localize ? s_localize(token) : std::string(token); }

bool ResPanel::load(const char* res, float wide, float tall) {
    tried_ = true;
    char path[256];
    snprintf(path, sizeof path, "%s/%s", s_dir.c_str(), res);
    plat::FileData f;
    if (!plat::read_file(path, &f)) {
        LOGI("panels: no %s (data from before 1.1.0)", res);
        return false;
    }
    const bool ok = res::parse(reinterpret_cast<const char*>(f.data), f.size, wide, tall, &l_);
    f.release();
    live_.assign(l_.controls.size(), Live{});
    for (size_t i = 0; i < live_.size(); ++i) live_[i].visible = l_.controls[i].visible, live_[i].alpha = l_.controls[i].alpha;
    LOGI("panels: %s, %u controls", res, static_cast<unsigned>(l_.controls.size()));
    return ok;
}

ResPanel& ResPanel::text(const char* control, const std::string& t) {
    const int i = index(control);
    if (i >= 0) l_.controls[static_cast<size_t>(i)].text = t;
    return *this;
}
ResPanel& ResPanel::show(const char* control, bool on) {
    const int i = index(control);
    if (i >= 0) live_[static_cast<size_t>(i)].visible = on;
    return *this;
}
ResPanel& ResPanel::fade(const char* control, float alpha) {
    const int i = index(control);
    if (i >= 0) live_[static_cast<size_t>(i)].alpha = alpha;
    return *this;
}
ResPanel& ResPanel::tint(const char* control, uint32_t rgba) {
    const int i = index(control);
    if (i >= 0) l_.controls[static_cast<size_t>(i)].color = rgba, l_.controls[static_cast<size_t>(i)].has_color = true;
    return *this;
}
ResPanel& ResPanel::icon(const char* control, const char* icon) {
    const int i = index(control);
    if (i >= 0) l_.controls[static_cast<size_t>(i)].icon = icon;
    return *this;
}
ResPanel& ResPanel::image(const char* control, const char* texture) {
    const int i = index(control);
    if (i >= 0) l_.controls[static_cast<size_t>(i)].image = texture;
    return *this;
}
ResPanel& ResPanel::bar(const char* control, float part) {
    const int i = index(control);
    if (i >= 0) live_[static_cast<size_t>(i)].part = part < 0 ? 0 : part > 1 ? 1 : part;
    return *this;
}
ResPanel& ResPanel::at(const char* control, float x, float y) {
    const int i = index(control);
    if (i >= 0) l_.controls[static_cast<size_t>(i)].x = x, l_.controls[static_cast<size_t>(i)].y = y;
    return *this;
}

void ResPanel::draw_text(const res::Control& c, float x, float y, float s, uint32_t rgba) const {
    std::string t = c.text;
    if (!t.empty() && t[0] == '#' && s_localize) t = s_localize(t.c_str());
    if (t.empty() || t[0] == '%') return;  // "%classname%": what the code did not fill in
    const render::HudFont* f = panel_font(c.font.c_str());
    if (!f) return;
    const bool shadow = !strncasecmp(c.font.c_str(), "InstructorTitle", 15);
    const float w = c.w * s, h = c.h * s;
    // [SDK] TextImage: with "wrap" a line breaks at the last space that fits.
    std::vector<std::string> lines;
    std::string line;
    for (size_t at = 0; at <= t.size();) {
        const size_t nl = t.find('\n', at), sp = t.find(' ', at);
        const size_t e = nl < sp ? nl : sp;
        const std::string word = t.substr(at, e == std::string::npos ? std::string::npos : e - at);
        const std::string with = line.empty() ? word : line + " " + word;
        if (c.wrap && !line.empty() && w > 0 && f->width(with.c_str()) > w) {
            lines.push_back(line);
            line = word;
        } else {
            line = with;
        }
        if (e == std::string::npos) break;
        if (e == nl) lines.push_back(line), line.clear();
        at = e + 1;
    }
    lines.push_back(line);
    const int col = static_cast<int>(c.align) % 3, row = static_cast<int>(c.align) / 3;
    const float tall = f->h.cell * static_cast<float>(lines.size());
    float ty = y + (row == 0 ? 0 : row == 1 ? (h - tall) * 0.5f : h - tall);
    for (const std::string& l : lines) {
        const float lw = f->width(l.c_str());
        render::hud_text(*f, roundf(x + (col == 0 ? 0 : col == 1 ? (w - lw) * 0.5f : w - lw)), roundf(ty), rgba, l.c_str(), shadow);
        ty += f->h.cell;
    }
}

void ResPanel::draw_label(const char* control, float ox, float oy, int screen_h) const {
    const int i = index(control);
    if (i < 0 || !live_[static_cast<size_t>(i)].visible) return;
    const res::Control& c = l_.controls[static_cast<size_t>(i)];
    const float s = static_cast<float>(screen_h) / 480.f;
    float ux, uy;
    l_.place(i, &ux, &uy);
    draw_text(c, ox + ux * s, oy + uy * s, s, c.has_color ? c.color : 0xC0C0C0FFu);
}

void ResPanel::draw(float ox, float oy, int screen_h, float alpha) const {
    const float s = static_cast<float>(screen_h) / 480.f;
    for (int i : l_.order) {
        const res::Control& c = l_.controls[static_cast<size_t>(i)];
        float a = alpha;
        bool on = true;
        for (int k = i; k >= 0; k = l_.controls[static_cast<size_t>(k)].parent) {
            on = on && live_[static_cast<size_t>(k)].visible;
            a *= live_[static_cast<size_t>(k)].alpha;
        }
        if (!on || a < 0.004f) continue;
        float ux, uy;
        l_.place(i, &ux, &uy);
        const float x = ox + ux * s, y = oy + uy * s, w = c.w * s, h = c.h * s;
        auto type = [&](const char* t) { return !strcasecmp(c.type.c_str(), t); };
        const uint32_t white = faded(0xFFFFFFFFu, a);
        if (type("Label") || type("Button")) {
            if (c.bg & 0xFFu) render::hud_rect(x, y, w, h, faded(c.bg, a));
            draw_text(c, x, y, s, faded(c.has_color ? c.color : 0xC0C0C0FFu, a));  // [Data] clientscheme FgColor: Gray
        } else if (type("CIconPanel") || !c.icon.empty()) {
            render::HudIcon ic;
            if (!c.icon.empty() && s_icons && s_icons->find(c.icon.c_str(), &ic)) render::hud_icon(ic, x, y, w, h, c.has_color ? faded(c.color, a) : white);
        } else if (type("CircularProgressBar")) {
            const Picture back = picture(c.bg_image), front = picture(c.image);
            if (back.tex) render::hud_image(back.tex, x, y, w, h, 0, 0, 1, 1, white);
            if (front.tex) render::hud_pie(front.tex, x, y, w, h, live_[static_cast<size_t>(i)].part, white);
        } else if (type("HealthPanel")) {
            // [Bin] client.dll's HealthPanel: the glowing bar of the survivors' panels, as much of it as there is health.
            const float part = live_[static_cast<size_t>(i)].part;
            const Picture bar = picture(c.image.empty() ? "vgui/hud/healthbar_withglow_white" : c.image);
            if (bar.tex) render::hud_image(bar.tex, x, y, w * part, h, 0, 0, part, 1, c.has_color ? faded(c.color, a) : white);
            else render::hud_rect(x, y, w * part, h, c.has_color ? faded(c.color, a) : white);
        } else if (!c.image.empty()) {
            const Picture p = picture(c.image);
            const uint32_t col = c.has_color ? faded(c.color, a) : white;
            if (!p.tex) continue;
            if (type("ScalableImagePanel")) ends::scalable(p.tex, p.w, p.h, x, y, w, h, c.src_corner, c.draw_corner * s, col);
            else render::hud_image(p.tex, x, y, w, h, 0, 0, 1, 1, col);
        } else if (type("ImagePanel")) {  // "fillcolor" alone
            if (c.has_color) render::hud_rect(x, y, w, h, faded(c.color, a));
        } else if (c.bg & 0xFFu) {  // Panel, EditablePanel
            render::hud_rect(x, y, w, h, faded(c.bg, a));
        }
    }
}

}  // namespace ui
