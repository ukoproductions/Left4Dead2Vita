// See menu_draw.h.
#include "menu_draw.h"

#include <math.h>
#include <stdio.h>

#include "../render/texture_cache.h"

namespace menu {

namespace {

// [Data] resource/l4d360uischeme.res Colors (RGBA as 0xRRGGBBAA).
constexpr uint32_t kWhite = 0xE7E7E7FFu;       // "White" 231
constexpr uint32_t kOffWhite = 0xD8D8D8FFu;    // "OffWhite" 216
constexpr uint32_t kDullWhite = 0x8E8E8EFFu;   // "DullWhite" 142
constexpr uint32_t kGray = 0x404040FFu;        // "Gray" 64
constexpr uint32_t kDeepRed = 0xA81A1AFFu;     // "DeepRed": ListPanel.SelectedBgColor
constexpr uint32_t kAshHigh = 0x101010C0u;     // "AshGrayHighAlpha": Lobby.BgColor
constexpr uint32_t kBlotch = 0x781414FFu;      // HybridButton.BlotchColor "120 20 20 255"
constexpr uint32_t kSmear = 0x000000E1u;       // Frame.SmearColor [$X360] "0 0 0 225"
constexpr const char* kComingSoon = "Coming soon";  // [Ours] by request; no string in the game

struct Layout {
    float s, cx;  // proportional scale, screen centre x
    float x(float v) const { return v * s; }
    float c(float v) const { return cx + v * s; }  // "c<v>"
    float y(float v) const { return v * s; }
};

float text_y(const render::HudFont& f, float y, float h) { return roundf(y + (h - f.h.cell) * 0.5f); }

// A hybrid button's look ([Ours] after the game's: the focused row on a dark red blotch, its
// text brightened; others dull).
void row(const render::HudFont& f, float x, float y, float w, float h, const char* text, bool focused, bool enabled = true) {
    if (focused) render::hud_rect(x - 6.f, y, w + 12.f, h, (kBlotch & 0xFFFFFF00u) | 0xD0u);
    const uint32_t c = !enabled ? kGray : focused ? kWhite : kOffWhite;
    render::hud_text(f, x, text_y(f, y, h), c, text, true);
}

void image(unsigned t, float x, float y, float w, float h, uint32_t rgba = 0xFFFFFFFFu) {
    if (t) render::hud_image(t, x, y, w, h, 0, 0, 1, 1, rgba);
}

void draw_main(const Menu& m, const Strings& s, Art& a, const Layout& L) {
    // [Data] mainmenu.res BtnGameModes (x 0, y 35): the current mode's picture (picoffsetx 100,
    // 153 square), its border, the next modes' pictures to its right (subpics 5, gap 6,
    // subpicoffsetx 50 [$WIN32], subpicoffsety -10, 86 square, names under them in "Default"),
    // and the title row under the picture with the arrows (21 square) beside it.
    // [Ours] the panel's height is not in the file: the picture's bottom sits 4 units above the
    // title row, which is placed 20 units above the first button (y 255) like the buttons' own
    // spacing.
    const float title_y = 235.f, pic = 153.f;
    const float pic_y = title_y - 4.f - pic;
    const Mode& md = kModes[m.mode()];
    image(a.image(md.image), L.x(100), L.y(pic_y), L.x(pic), L.y(pic));
    image(a.image("vgui/menu_mode_border"), L.x(100), L.y(pic_y), L.x(pic), L.y(pic));
    const float sub = 86.f, gap = 6.f;
    const float sub_y = pic_y + (pic - sub) * 0.5f - 10.f;
    for (int i = 0; i < 5; ++i) {
        const Mode& o = kModes[(m.mode() + 1 + i) % kModeCount];
        const float sx = 100.f + pic + 50.f + i * (sub + gap);
        image(a.image(o.image), L.x(sx), L.y(sub_y), L.x(sub), L.y(sub), 0xFFFFFFB0u);
        const char* nm = s.get(o.name);
        const float w = a.small.width(nm);
        render::hud_text(a.small, roundf(L.x(sx + sub * 0.5f) - w * 0.5f), L.y(sub_y + sub + 2.f), kDullWhite, nm, true);
    }
    const bool on_modes = m.focus() == kRowModes;
    const char* title = s.get(md.title);
    const float tw = a.main.width(title);
    row(a.main, L.x(100), L.y(title_y), tw, L.y(20), title, on_modes);
    if (on_modes) {
        const float ar = L.y(21);
        image(a.image("vgui/arrow_left"), L.x(100) - ar - 8.f, L.y(title_y) + (L.y(20) - ar) * 0.5f + L.y(-3), ar, ar);
        image(a.image("vgui/arrow_right"), L.x(100) + tw + L.x(7) + 6.f, L.y(title_y) + (L.y(20) - ar) * 0.5f + L.y(-3), ar, ar);
        // The hint beside the title ([Data] menuhint; "wideatopen" 180 is where the title ends).
        const char* hint = md.works ? s.get(md.hint) : kComingSoon;
        render::hud_text(a.small, L.x(100 + 180) + L.x(30), text_y(a.small, L.y(title_y), L.y(20)), md.works ? kDullWhite : kOffWhite, hint, true);
    }
    // The buttons ([Data] mainmenu.res: x 100, y 255 .. 355, 180 x 20, "MainMenuButton").
    struct B { int row; float y; const char* label; };
    const B bs[] = {{kRowAchievements, 255, "#L4D360UI_MainMenu_StatsAndAchievements"},
                    {kRowOptions, 275, "#L4D360UI_MainMenu_Options"},
                    {kRowAddons, 295, "#L4D360UI_Extras_Addons"},
                    {kRowExtras, 315, "#L4D360UI_MainMenu_Extras"},
                    {kRowQuit, 355, "#L4D360UI_MainMenu_Quit"}};
    for (const B& b : bs) {
        const bool f = m.focus() == b.row;
        const char* t = s.get(b.label);
        row(a.main, L.x(100), L.y(b.y), a.main.width(t), L.y(20), t, f);
        if (f && !Menu::main_row_works(b.row))
            render::hud_text(a.small, L.x(100 + 180) + L.x(30), text_y(a.small, L.y(b.y), L.y(20)), kOffWhite, kComingSoon, true);
    }
}

void draw_solo(const Menu& m, const Strings& s, Art& a, const Layout& L) {
    // [Data] gamesettings.res ($X360 positions): the dropdowns at c-250, y 115 / 140 / 165 /
    // 190, 280 x 20, their value where the flyout opens ("wideatopen" 160); START GAME at
    // c-250, y 215 with its arrow at c-275; the level picture at c52, 125 (200 x 100) in its
    // frame at c45, 113 (246 x 123).
    render::hud_text(a.title, L.c(-250), L.y(75), kWhite, s.get("#L4D360UI_GameSettings_Solo"), true);
    const bool have = m.campaign() >= 0 && m.campaign() < static_cast<int>(m.campaigns.size());
    const Campaign* cp = have ? &m.campaigns[static_cast<size_t>(m.campaign())] : nullptr;
    const Chapter* ch = cp && m.chapter() < static_cast<int>(cp->chapters.size()) ? &cp->chapters[static_cast<size_t>(m.chapter())] : nullptr;
    struct R { int row; float y; const char* label; const char* tip; };
    const R rs[] = {{kRowMission, 115, "#L4D360UI_GameSettings_Mission", "#L4D360UI_GameSettings_Tooltip_Mission"},
                    {kRowChapter, 140, "#L4D360UI_GameSettings_Chapter", "#L4D360UI_GameSettings_Tooltip_Chapter"},
                    {kRowDifficulty, 165, "#L4D360UI_GameSettings_Difficulty", "#L4D360UI_GameSettings_Tooltip_Difficulty"},
                    {kRowCharacter, 190, "#L4D360UI_GameSettings_Character", "#L4D360UI_GameSettings_Tooltip_Character"}};
    const char* tip = nullptr;
    bool tip_soon = false;
    for (const R& r : rs) {
        const bool f = m.focus() == r.row && m.flyout() < 0;
        row(a.large, L.c(-250), L.y(r.y), L.x(280), L.y(20), s.get(r.label), f);
        const char* v = "";
        bool avail = true;
        switch (r.row) {
            case kRowMission: if (cp) { v = s.get(cp->title.c_str()); avail = cp->available(); } break;
            case kRowChapter: if (ch) { v = s.get(ch->name.c_str()); avail = ch->available; } break;
            case kRowDifficulty: v = s.get(kDifficulties[m.difficulty()]); break;
            case kRowCharacter: v = s.get(m.character_token(m.character())); break;
            default: break;
        }
        render::hud_text(a.large, L.c(-250 + 160), text_y(a.large, L.y(r.y), L.y(20)), avail ? (f ? kWhite : kOffWhite) : kGray, v, true);
        if (m.focus() == r.row) {
            tip = r.tip;
            tip_soon = r.row == kRowDifficulty || r.row == kRowCharacter;
        }
    }
    const bool start_f = m.focus() == kRowStart && m.flyout() < 0;
    const bool can_start = ch && ch->available;
    const float ar = L.y(20);
    image(a.image("vgui/icon_button_arrow_right"), L.c(-275), L.y(215), ar, ar);
    const char* st = s.get("#L4D360UI_StartGame");
    row(a.large, L.c(-250), L.y(215), a.large.width(st), L.y(20), st, start_f, can_start);
    if (m.focus() == kRowStart) tip = "#L4D360UI_GameSettings_Tooltip_StartGame";
    // The tooltip line under the rows ([Ours] place). Difficulty and Character are placeholders.
    char line[256];
    if (m.focus() == kRowStart && !can_start)
        snprintf(line, sizeof line, "%s", "This chapter is not on the memory card: convert it with the converter.");  // [Ours]
    else if (tip_soon)
        snprintf(line, sizeof line, "%s  (%s)", s.get(tip), kComingSoon);
    else
        snprintf(line, sizeof line, "%s", tip ? s.get(tip) : "");
    render::hud_text(a.small, L.c(-250), L.y(245), kDullWhite, line, true);
    // The level picture.
    unsigned pic = ch ? a.image("vgui/" + ch->image) : 0;
    if (!pic) pic = a.image("vgui/maps/any");
    image(pic, L.c(52), L.y(125), L.x(200), L.y(100), can_start ? 0xFFFFFFFFu : 0x808080FFu);
    image(a.image("vgui/campaignframe"), L.c(45), L.y(113), L.x(246), L.y(123));

    // An open dropdown: its list where the value shows ([Data] the DropDown*.res flyouts;
    // [Ours] look: Lobby.BgColor panel, the highlighted item on ListPanel.SelectedBgColor).
    if (m.flyout() >= 0) {
        const int n = m.flyout_count(m.flyout());
        const float ry = rs[m.flyout() < 4 ? m.flyout() : 0].y;
        const float ih = 20.f;
        float top = ry;
        if (top + n * ih > 470.f) top = 470.f - n * ih;
        if (top < 10.f) top = 10.f;
        const float fx = -250 + 160 - 8, fw = 230;
        render::hud_rect(L.c(fx), L.y(top - 4), L.x(fw), L.y(n * ih + 8), kAshHigh);
        for (int i = 0; i < n; ++i) {
            const char* t = "";
            bool avail = true;
            switch (m.flyout()) {
                case kRowMission: t = s.get(m.campaigns[static_cast<size_t>(i)].title.c_str()); avail = m.campaigns[static_cast<size_t>(i)].available(); break;
                case kRowChapter: if (cp) { t = s.get(cp->chapters[static_cast<size_t>(i)].name.c_str()); avail = cp->chapters[static_cast<size_t>(i)].available; } break;
                case kRowDifficulty: t = s.get(kDifficulties[i]); break;
                case kRowCharacter: t = s.get(m.character_token(i)); break;
                default: break;
            }
            const float iy = L.y(top + i * ih);
            const bool hi = i == m.flyout_item();
            if (hi) render::hud_rect(L.c(fx), iy, L.x(fw), L.y(ih), kDeepRed);
            render::hud_text(a.large, L.c(fx + 8), text_y(a.large, iy, L.y(ih)), !avail ? kGray : hi ? kWhite : kOffWhite, t, true);
        }
        // [Data] dropdowncharacters.res HeroPortrait: the highlighted survivor's picture.
        if (m.flyout() == kRowCharacter && m.character_portrait(m.flyout_item())[0])
            image(a.image(m.character_portrait(m.flyout_item())), L.c(fx + fw + 8), L.y(top - 4), L.x(64), L.y(64));
        if (m.flyout() == kRowDifficulty) {
            snprintf(line, sizeof line, "%s  (%s)", s.get(kDifficultyTips[m.flyout_item()]), kComingSoon);
            render::hud_rect(L.c(-252), L.y(243), L.x(560), L.y(18), 0x000000A0u);
            render::hud_text(a.small, L.c(-250), L.y(245), kDullWhite, line, true);
        }
    }
}

void draw_pause(const Menu& m, const Strings& s, Art& a, const Layout& L) {
    // [Data] ingamemainmenu.res: x 100; RETURN TO GAME y 135 ... EXIT TO MAIN MENU y 322.
    // [Ours] with the online-only rows left out, the rows close up (25 apart, the exit row
    // 37 below the last as in the file).
    struct B { int row; float y; const char* label; };
    const B bs[] = {{kRowReturn, 135, "#L4D360UI_InGameMainMenu_ReturnToGame"},
                    {kRowPauseAchievements, 160, "#L4D360UI_MainMenu_StatsAndAchievements"},
                    {kRowPauseOptions, 185, "#L4D360UI_MainMenu_Options"},
                    {kRowExit, 222, "#L4D360UI_InGameMainMenu_ExitToMainMenu"}};
    for (const B& b : bs) {
        const bool f = m.focus() == b.row;
        const char* t = s.get(b.label);
        row(a.main, L.x(100), L.y(b.y), a.main.width(t), L.y(20), t, f);
        if (f && !Menu::pause_row_works(b.row))
            render::hud_text(a.small, L.x(100 + 180) + L.x(30), text_y(a.small, L.y(b.y), L.y(20)), kOffWhite, kComingSoon, true);
    }
}

}  // namespace

bool Art::load(const char* data_dir) {
    dir_ = data_dir;
    bool ok = render::hud_load_font(data_dir, "frametitle", &title);
    ok = render::hud_load_font(data_dir, "mainbold", &main) && ok;
    ok = render::hud_load_font(data_dir, "defaultlarge", &large) && ok;
    ok = render::hud_load_font(data_dir, "defaultmedium", &medium) && ok;
    ok = render::hud_load_font(data_dir, "uidefault", &small) && ok;
    ok = image("console/background_menu_widescreen") != 0 && ok;
    return ok;
}

unsigned Art::image(const std::string& name) {
    auto it = tex_.find(name);
    if (it != tex_.end()) return it->second;
    const unsigned t = render::acquire_vtex(dir_.c_str(), name.c_str(), render::TexFilter::Bilinear);
    tex_[name] = t;  // misses are remembered too (logged once)
    return t;
}

void draw(const Menu& m, const Strings& s, Art& a, int screen_w, int screen_h, bool over_game) {
    if (!m.active()) return;
    Layout L{static_cast<float>(screen_h) / 480.f, static_cast<float>(screen_w) * 0.5f};
    render::hud_begin(screen_w, screen_h);
    if (over_game) render::hud_rect(0, 0, static_cast<float>(screen_w), static_cast<float>(screen_h), kSmear);
    // [Data] materials/console/background_menu_widescreen: a 16:9 picture stored square.
    else image(a.image("console/background_menu_widescreen"), 0, 0, static_cast<float>(screen_w), static_cast<float>(screen_h));
    switch (m.screen()) {
        case Screen::Main: draw_main(m, s, a, L); break;
        case Screen::Solo: draw_solo(m, s, a, L); break;
        case Screen::Pause: draw_pause(m, s, a, L); break;
        default: break;
    }
    render::hud_end();
}

}  // namespace menu
