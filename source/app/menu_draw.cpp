// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// See menu_draw.h.
#include "menu_draw.h"

#include <math.h>
#include <stdio.h>

#include <string>

#include "../render/texture_cache.h"

namespace menu {

namespace {

// [Data] resource/l4d360uischeme.res Colors (RGBA as 0xRRGGBBAA).
constexpr uint32_t kWhite = 0xE7E7E7FFu;       // "White" 231
constexpr uint32_t kOffWhite = 0xD8D8D8FFu;    // "OffWhite" 216
constexpr uint32_t kDisabled = 0x505050FFu;    // v0.62.8 [Ours] a survivor another player has
constexpr uint32_t kDullWhite = 0x8E8E8EFFu;   // "DullWhite" 142
constexpr uint32_t kGray = 0x404040FFu;        // "Gray" 64
constexpr uint32_t kDeepRed = 0xA81A1AFFu;     // "DeepRed": ListPanel.SelectedBgColor
constexpr uint32_t kAshHigh = 0x101010C0u;     // "AshGrayHighAlpha": Lobby.BgColor
constexpr uint32_t kBlotch = 0x781414FFu;      // HybridButton.BlotchColor "120 20 20 255"
constexpr uint32_t kSmear = 0x000000E1u;       // Frame.SmearColor [$X360] "0 0 0 225"
constexpr uint32_t kTextYellow = 0x6E6E54FFu;   // "TextYellow" 110 110 84
constexpr uint32_t kTitleGrey = 0xC8C8C8FFu;    // [SDK]/[Bin] the dialog title's 200 200 200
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

// v0.59.0: a map's chapter and campaign by its name, from any mode's list.
const Chapter* find_chapter(const Menu& m, const std::string& map, const Campaign** camp) {
    for (const Campaign& c : m.campaigns) {
        const std::vector<const std::vector<Chapter>*> lists = [&] {
            std::vector<const std::vector<Chapter>*> v{&c.chapters, &c.coop_chapters};
            for (const auto& ml : c.mode_lists) v.push_back(&ml.second);
            return v;
        }();
        for (const auto* l : lists)
            for (const Chapter& ch : *l)
                if (ch.map == map) {
                    if (camp) *camp = &c;
                    return &ch;
                }
    }
    return nullptr;
}

// v0.59.0: a game mode's name: its main menu entry's, else the mutation's ([Data]
// L4D360UI_Mode_<mode>).
std::string mode_label(const Strings& s, const std::string& mode) {
    for (int i = 0; i < kModeCount; ++i)
        if (i != kSinglePlayerMode && kModes[i].gamemode && mode == kModes[i].gamemode) return s.get(kModes[i].name);
    return s.get(("#L4D360UI_Mode_" + mode).c_str());
}

// v0.59.0: a survivor's name in the set the map's campaign uses.
const char* character_name(const Menu& m, const Strings& s, const std::string& map, int i) {
    const Campaign* c = nullptr;
    find_chapter(m, map, &c);
    if (i == kInfectedCharacter) return s.get("#L4D360UI_Infected");  // v1.1.0
    if (i < 0 || i >= kCharacterCount) i = kAnyCharacter;
    return s.get((c && c->survivor_set == 1 ? kCharactersL4D1 : kCharacters)[i]);
}

// v1.0.6 beside the Options row: its flyout ([Data] OptionsFlyout.res: 156 wide, its entries 150 x 20). [Ours] what is in
// it, and how each is set now.
void options_flyout(const Menu& m, Art& a, const Layout& L, float y) {
    const float fx = 100 + 180 + 20;
    const char* const names[Menu::kOptions] = {"Frame rate", "Voice chat", "Microphone"};
    const char* const now[Menu::kOptions] = {m.lock30() ? "Locked at 30" : "Up to 60", m.voice_on() ? "On" : "Off",
                                             !m.voice_on() ? "Off" : m.voice_open() ? "Always open" : "Hold to talk"};
    const bool heard = m.lobby.state == LobbyView::State::In && m.lobby.voice_ready;  // v1.0.7 somebody is there
    if (m.option() < 0) {
        char t[96];
        snprintf(t, sizeof t, "%s: %s. %s: %s", names[0], now[0], names[1], now[1]);
        render::hud_text(a.small, L.x(100 + 180) + L.x(30), text_y(a.small, L.y(y), L.y(20)), kOffWhite, t, true);
        return;
    }
    render::hud_rect(L.x(fx - 6), L.y(y - 4), L.x(250), L.y(Menu::kOptions * 20 + 8), kAshHigh);
    for (int i = 0; i < Menu::kOptions; ++i) {
        row(a.main, L.x(fx), L.y(y + static_cast<float>(i) * 20), L.x(150), L.y(20), names[i], i == m.option(), i != Menu::kOptMicrophone || (heard && m.voice_on()));
        render::hud_text(a.medium, L.x(fx + 160), text_y(a.medium, L.y(y + static_cast<float>(i) * 20), L.y(20)), kTextYellow, now[i], true);
    }
    const char* const tip = m.option() == Menu::kOptFrameRate ? "X: up to 60 frames a second, or an even 30."
                            : m.option() == Menu::kOptMicrophone
                                ? (!m.voice_on()               ? "Voice chat is off."
                                   : !heard                    ? "Hold the lower left corner of the screen to talk. Nobody can hear you now."
                                   : m.lobby.voice_failed      ? "The microphone can't be opened."
                                   : m.voice_open()            ? "X: the others hear you only while you hold the lower left corner of the screen."
                                                               : "Hold the lower left corner of the screen to talk. X: the microphone stays open.")
                            : m.voice_on() ? "X: nobody hears you, and you hear nobody."
                                           : "X: hear the other players, and let them hear you.";
    render::hud_text(a.small, L.x(fx), L.y(y + Menu::kOptions * 20 + 10), kDullWhite, tip, true);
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
        const bool works = m.mode_works(m.mode());
        const char* hint = works ? s.get(md.hint) : kComingSoon;
        render::hud_text(a.small, L.x(100 + 180) + L.x(30), text_y(a.small, L.y(title_y), L.y(20)), works ? kDullWhite : kOffWhite, hint, true);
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
        if (f && b.row == kRowOptions) options_flyout(m, a, L, b.y);
    }
    // v0.59.0 [Data] the mode's flyout (CampaignFlyout.res: 150 x 20 buttons on a 180-wide
    // panel). [Ours] it opens beside the title, where the hint was ("wideatopen" 180), its tip
    // under it.
    if (m.mode_flyout_open()) {
        const float fx = 100 + 180 + 20, fy = title_y;
        render::hud_rect(L.x(fx - 6), L.y(fy - 4), L.x(180), L.y(kFlyItems * 20 + 8), kAshHigh);
        for (int i = 0; i < kFlyItems; ++i) {
            const char* t = s.get(kModeFlyoutLabels[i]);
            const bool f = i == m.mode_flyout_item();
            row(a.main, L.x(fx), L.y(fy + i * 20), L.x(150), L.y(20), t, f, mode_flyout_item_works(i));
        }
        const int fi = m.mode_flyout_item();
        const char* tip = mode_flyout_item_works(fi) ? s.get(kModeFlyoutTips[fi]) : s.get_pc("#L4D360UI_MainMenu_PlayCoopWithSystemLink_Tip_Disabled");
        render::hud_text(a.small, L.x(fx), L.y(fy + kFlyItems * 20 + 10), kDullWhite, tip, true);
    }
}

// v1.1.0 [Data] dropdownroundlimit.res.
const char* const kRoundNames[3] = {"#L4D360UI_RoundLimit_1", "#L4D360UI_RoundLimit_3", "#L4D360UI_RoundLimit_5"};

void draw_solo(const Menu& m, const Strings& s, Art& a, const Layout& L) {
    // [Data] gamesettings.res ($X360 positions): the dropdowns at c-250, y 115 / 140 / 165 /
    // 190, 280 x 20, their value where the flyout opens ("wideatopen" 160); START GAME at
    // c-250, y 215 with its arrow at c-275; the level picture at c52, 125 (200 x 100) in its
    // frame at c45, 113 (246 x 123).
    const char* title_key = kModes[m.mode()].settings_title;  // v0.56.0: the mode's own title
    // v0.57.1 [Data] a mutation's: L4D360UI_GameSettings_<mutation> (l4d360ui_tu_english.txt).
    const bool mut = m.mode() == kChallengeMode;
    const bool have_mut = mut && m.mutation() >= 0 && m.mutation() < static_cast<int>(m.mutations.size());
    const std::string mut_name = have_mut ? m.mutations[static_cast<size_t>(m.mutation())].name : std::string();
    const std::string mut_title = "#L4D360UI_GameSettings_" + mut_name;
    if (have_mut) title_key = mut_title.c_str();
    render::hud_text(a.title, L.c(-250), L.y(75), kWhite, s.get(title_key ? title_key : "#L4D360UI_GameSettings_Solo"), true);
    const bool have = m.campaign() >= 0 && m.campaign() < static_cast<int>(m.campaigns.size());
    const Campaign* cp = have ? &m.campaigns[static_cast<size_t>(m.campaign())] : nullptr;
    const Chapter* ch = cp && m.chapter() < static_cast<int>(cp->chapters.size()) ? &cp->chapters[static_cast<size_t>(m.chapter())] : nullptr;
    struct R { int row; float y; const char* label; const char* tip; };
    // v0.57.1 [Ours] Mutation's settings put a Mutation row above the others (its label the main
    // menu's "MUTATION" entry, its tip the mutation's own), the rest 25 lower.
    const float dy = mut ? 25.f : 0.f;
    const std::string mut_tip = "#L4D360UI_MainMenu_PlayChallenge_Tip_" + mut_name;
    // v0.59.0 [Data] Play Online's settings (gamesettings_coopcreate.res): Game Access in the
    // character's place (its label "PERMISSIONS", its values the PC build's words).
    const bool ed = m.editing(), cr = m.creating() && !ed;  // v1.0.0 the lobby's: neither, and BACK at the end
    const R rs[] = {{kRowMission, 115 + dy, "#L4D360UI_GameSettings_Mission", "#L4D360UI_GameSettings_Tooltip_Mission"},
                    {kRowChapter, 140 + dy, "#L4D360UI_GameSettings_Chapter", "#L4D360UI_GameSettings_Tooltip_Chapter"},
                    {kRowDifficulty, 165 + dy, m.has_rounds() ? "#L4D360UI_RoundLimit" : "#L4D360UI_GameSettings_Difficulty",
                     m.has_rounds() ? "#L4D360UI_RoundLimit_Tip" : "#L4D360UI_GameSettings_Tooltip_Difficulty"},
                    {kRowCharacter, 190 + dy, "#L4D360UI_GameSettings_Character", "#L4D360UI_GameSettings_Tooltip_Character"},
                    {kRowAccess, 190 + dy, "#L4D360UI_Lobby_Change_GameAccess", kAccessTips[m.access()]},
                    {kRowMutation, 115, "#L4D360UI_MainMenu_PlayChallenge", mut_tip.c_str()}};
    const char* tip = nullptr;
    bool tip_pc = false;
    for (const R& r : rs) {
        if (r.row == kRowMutation && !mut) continue;
        if (r.row == kRowCharacter && (cr || ed)) continue;
        if (r.row == kRowAccess && !cr) continue;
        if (r.row == kRowDifficulty && !m.has_difficulty() && !m.has_rounds()) continue;  // v1.1.0 (the rows below keep their places [Ours])
        const bool f = m.focus() == r.row && m.flyout() < 0;
        row(a.large, L.c(-250), L.y(r.y), L.x(280), L.y(20), s.get(r.label), f);
        const char* v = "";
        bool avail = true;
        switch (r.row) {
            case kRowMission: if (cp) { v = s.get(cp->title.c_str()); avail = cp->available(); } break;
            case kRowChapter: if (ch) { v = s.get(ch->name.c_str()); avail = ch->available; } break;
            case kRowDifficulty: v = s.get(m.has_rounds() ? kRoundNames[m.rounds_item()] : kDifficulties[m.difficulty()]); break;
            case kRowCharacter: v = s.get(m.character_token(m.character())); break;
            case kRowMutation: v = have_mut ? s.get(("#L4D360UI_Mode_" + mut_name).c_str()) : ""; break;
            case kRowAccess: v = s.get_pc(kAccessLabels[m.access()]); break;
            default: break;
        }
        render::hud_text(a.large, L.c(-250 + 160), text_y(a.large, L.y(r.y), L.y(20)), avail ? (f ? kWhite : kOffWhite) : kGray, v, true);
        if (m.focus() == r.row) {
            tip = r.tip;
            tip_pc = r.row == kRowAccess;
        }
    }
    const bool start_f = m.focus() == kRowStart && m.flyout() < 0;
    const bool can_start = ch && ch->available;
    const float ar = L.y(20);
    image(a.image(ed ? "vgui/icon_button_arrow_left" : "vgui/icon_button_arrow_right"), L.c(-275), L.y(215 + dy), ar, ar);
    const char* st = s.get(ed ? "#L4D360UI_Back_Caps" : cr ? "#L4D360UI_GameSettings_Create_Lobby" : "#L4D360UI_StartGame");
    row(a.large, L.c(-250), L.y(215 + dy), a.large.width(st), L.y(20), st, start_f, can_start);
    if (m.focus() == kRowStart) tip = ed ? "#L4D360UI_Tooltip_Back" : cr ? "#L4D360UI_GameSettings_Tooltip_Create_Lobby" : "#L4D360UI_GameSettings_Tooltip_StartGame";
    // The tooltip line under the rows ([Ours] place).
    char line[256];
    if (m.focus() == kRowStart && !can_start)
        snprintf(line, sizeof line, "%s", "This chapter is not on the memory card: convert it with the converter.");  // [Ours]
    else
        snprintf(line, sizeof line, "%s", tip ? (tip_pc ? s.get_pc(tip) : s.get(tip)) : "");
    render::hud_text(a.small, L.c(-250), L.y(245 + dy), kDullWhite, line, true);
    // The level picture.
    unsigned pic = ch ? a.image("vgui/" + ch->image) : 0;
    if (!pic) pic = a.image("vgui/maps/any");
    image(pic, L.c(52), L.y(125), L.x(200), L.y(100), can_start ? 0xFFFFFFFFu : 0x808080FFu);
    image(a.image("vgui/campaignframe"), L.c(45), L.y(113), L.x(246), L.y(123));

    // An open dropdown: its list where the value shows ([Data] the DropDown*.res flyouts;
    // [Ours] look: Lobby.BgColor panel, the highlighted item on ListPanel.SelectedBgColor).
    if (m.flyout() >= 0) {
        const int n = m.flyout_count(m.flyout());
        float ry = rs[0].y;
        for (const R& r : rs)
            if (r.row == m.flyout()) ry = r.y;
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
                case kRowDifficulty: t = s.get(m.has_rounds() ? kRoundNames[i] : kDifficulties[i]); break;
                case kRowCharacter: t = s.get(m.character_token(m.character_at(i))); break;
                case kRowMutation: t = s.get(("#L4D360UI_Mode_" + m.mutations[static_cast<size_t>(i)].name).c_str()); break;
                case kRowAccess: t = s.get_pc(kAccessLabels[i]); break;
                default: break;
            }
            const float iy = L.y(top + i * ih);
            const bool hi = i == m.flyout_item();
            if (hi) render::hud_rect(L.c(fx), iy, L.x(fw), L.y(ih), kDeepRed);
            render::hud_text(a.large, L.c(fx + 8), text_y(a.large, iy, L.y(ih)), !avail ? kGray : hi ? kWhite : kOffWhite, t, true);
        }
        // [Data] dropdowncharacters.res HeroPortrait: the highlighted survivor's picture.
        if (m.flyout() == kRowCharacter && m.character_portrait(m.character_at(m.flyout_item()))[0])
            image(a.image(m.character_portrait(m.character_at(m.flyout_item()))), L.c(fx + fw + 8), L.y(top - 4), L.x(64), L.y(64));
        if (m.flyout() == kRowDifficulty && !m.has_rounds()) {
            snprintf(line, sizeof line, "%s", s.get(kDifficultyTips[m.flyout_item()]));
            render::hud_rect(L.c(-252), L.y(243), L.x(560), L.y(18), 0x000000A0u);
            render::hud_text(a.small, L.c(-250), L.y(245), kDullWhite, line, true);
        }
    }
}

// v0.59.2 [SDK] (Alien Swarm's CBaseModFrame, the same 360 UI; [Bin] gameui.dll checked: the
// 21-unit borders, 0.85, 0.10 / 0.05 and the 200 grey) a dialog: centred in the space above the
// footer ([Data] FooterPanel.res ypos r110), pushed up when it does not fit; its .res positions
// are relative to its top.
float dialog_top(float tall) {
    const float footer = 480.f - 110.f;
    float y = (footer - tall) * 0.5f;
    if (y + tall > footer) y = footer - tall;
    return y;
}

// DrawSmearBackground: the top border image, a fill, the bottom border image, in the frame's
// smear colour ([Data] Frame.SmearColor $X360, Frame.TopBorderImage / BottomBorderImage).
void smear(Art& a, const Layout& L, float x, float y, float w, float h) {
    const float bt = L.y(21);
    const float mid = h - 2 * bt > 0 ? h - 2 * bt : 0;
    image(a.image("vgui/menu_backgroud_top"), x, y, w, bt, kSmear);
    if (mid > 0) render::hud_rect(x, y + bt, w, mid, kSmear);
    image(a.image("vgui/menu_backgroud_bottom"), x, y + bt + mid, w, bt, kSmear);
}

// DrawDialogBackground: the title band (21 + title + subtitle + 21) and the body below it, both
// smeared across the screen; the title in ScreenTitle (FrameTitle when wider than 0.85 of the
// screen) at 0.10 of the width (0.05), the subtitle under it in DefaultMedium.
void dialog(Art& a, const Layout& L, float sw, float top, float tall, const char* major, const char* minor) {
    const float y0 = L.y(top);
    const bool wide = a.screen.width(major) > sw * 0.85f;
    const render::HudFont& tf = wide ? a.title : a.screen;
    const float major_x = (wide ? 0.05f : 0.10f) * sw;
    const float mt = tf.h.cell, nt = a.medium.h.cell;
    const float band = L.y(21) * 2 + mt + nt;
    smear(a, L, 0, y0, sw, band);
    smear(a, L, 0, y0 + band, sw, L.y(tall) - band);
    const float ty = roundf(y0 + (band - (mt + nt)) * 0.5f);
    render::hud_text(tf, roundf(major_x), ty, kTitleGrey, major, true);
    if (minor && *minor) render::hud_text(a.medium, roundf(major_x), ty + mt, kTitleGrey, minor, true);
}

// v0.67.0 a text over several lines, broken between words at `w`; the y below it.
float wrapped(const render::HudFont& f, float x, float y, float w, uint32_t colour, const char* text) {
    std::string line;
    const char* p = text;
    while (*p) {
        const char* e = p;
        while (*e && *e != ' ' && *e != '\n') ++e;
        const std::string word(p, e);
        const std::string longer = line.empty() ? word : line + " " + word;
        if (!line.empty() && f.width(longer.c_str()) > w) {
            render::hud_text(f, x, y, colour, line.c_str(), true);
            y += f.h.cell;
            line = word;
        } else {
            line = longer;
        }
        if (*e == '\n') {
            render::hud_text(f, x, y, colour, line.c_str(), true);
            y += f.h.cell;
            line.clear();
        }
        p = *e ? e + 1 : e;
    }
    if (!line.empty()) render::hud_text(f, x, y, colour, line.c_str(), true);
    return y + f.h.cell;
}

// The 360 dialog's text of a mode: its base without "team" ([SDK] NoTeamGameMode).
std::string no_team(const std::string& mode) { return mode.compare(0, 4, "team") == 0 ? mode.substr(4) : mode; }

// A string that is in the file, else empty (to fall back).
std::string have(const Strings& s, const std::string& token) {
    const char* t = s.get(token.c_str());
    return token.size() > 1 && token.compare(1, std::string::npos, t) == 0 ? std::string() : std::string(t);
}

// "%s1" replaced.
std::string fill(const std::string& fmt, const std::string& v) {
    const size_t at = fmt.find("%s1");
    return at == std::string::npos ? fmt : fmt.substr(0, at) + v + fmt.substr(at + 3);
}

// The difficulty as the 360 shows it beside a mode ([Bin] "#L4D360UI_Difficulty_%s_%s":
// "Campaign - Normal"), else the mode's name for modes without one.
std::string difficulty_line(const Strings& s, int difficulty, const std::string& mode) {
    static const char* const kNames[kDifficultyCount] = {"Easy", "Normal", "Hard", "Impossible"};
    const int d = difficulty < 0 || difficulty >= kDifficultyCount ? 1 : difficulty;
    std::string t = have(s, std::string("#L4D360UI_Difficulty_") + kNames[d] + "_" + no_team(mode));
    return t.empty() ? have(s, "#L4D360UI_Mode_" + no_team(mode)) : t;
}

// [Bin] gameui.dll FoundGameListItem::PaintBackground: the selected row 0.9 of its height,
// centred; 2-pixel lines above and below fading in to the middle; a blotch fading in over the
// first quarter (to 150) and out over the rest; colour 240 0 0.
void list_selection(float x, float y, float w, float h) {
    constexpr uint32_t kRed = 0xF0000000u;
    const float t = floorf(h * 0.9f), yy = y + floorf((h - t) * 0.5f);
    render::hud_rect_fade(x, yy, w * 0.5f, 2, kRed, 0, 255, true);
    render::hud_rect_fade(x + w * 0.5f, yy, w * 0.5f, 2, kRed, 255, 0, true);
    render::hud_rect_fade(x, yy + t - 2, w * 0.5f, 2, kRed, 0, 255, true);
    render::hud_rect_fade(x + w * 0.5f, yy + t - 2, w * 0.5f, 2, kRed, 255, 0, true);
    render::hud_rect_fade(x, yy, w * 0.25f, t, kRed, 0, 150, true);
    render::hud_rect_fade(x + w * 0.25f, yy, w * 0.75f, t, kRed, 150, 0, true);
}

// [Data] the searching spinner (common/l4d_spinner's frames), [SDK] stepped at 10 Hz.
void spinner(Art& a, float x, float y, float size) {
    static int frames = -1;
    if (frames < 0) {
        frames = 0;
        while (frames < 64 && a.image("vgui/l4d_spinner_" + std::to_string(frames))) ++frames;
    }
    if (frames > 0) image(a.image("vgui/l4d_spinner_" + std::to_string(static_cast<int>(a.time * 10.0) % frames)), x, y, size, size);
}

// v0.67.0 may it go online? In the game's question dialog ([Data] GenericConfirmation.res, 300 tall: the message
// at 95, 100, 545 wide, DefaultLarge; its two buttons at 110, 240 (no) and 260 (yes), 200 wide). [Ours] the words.
void draw_ask(const Menu& m, const Strings& s, Art& a, const Layout& L, float sw) {
    const float top = dialog_top(300);
    dialog(a, L, sw, top, 300, s.get("#L4D360UI_MainMenu_PlayOnline"), "");
    // v1.0.1 the message servers (net/meet.h).
    const float y = wrapped(a.large, L.x(95), L.y(top + 95), L.x(545), kWhite,
                            "Players find each other through free public message servers (HiveMQ, EMQX, Eclipse) and then play "
                            "directly with each other. Those servers and the players you meet see your internet address.");
    const float y2 = wrapped(a.large, L.x(95), y + L.y(6), L.x(545), kWhite,
                             "If no server answers, BitTorrent's public table is used instead. There anyone can see the address, for about an hour.");
    wrapped(a.large, L.x(95), y2 + L.y(6), L.x(545), kWhite, "After a yes, friends can invite you by your PSN name, also the next time you start the game.");
    row(a.bold, L.x(110), L.y(top + 240), L.x(200), L.y(18), "No, only this Wi-Fi", !m.ask_yes());
    row(a.bold, L.x(110), L.y(top + 260), L.x(200), L.y(18), "Yes, go online", m.ask_yes());
}

// v0.59.2 [Data] FoundGames.res ($X360, a dialog 360 tall): the title [Bin]
// "#L4D360UI_FoundFriendGames_Title_<mode>" over "#L4D360UI_FoundGames_Description"; the games
// list (GplGames 45, 125; 440 x 210, colour 32 32 32) of 30-tall rows (FoundGameListItem.res:
// name at 40, difficulty at 252, players at 400, DefaultMedium); "Searching for Games..."
// (LblSearching 80, 95; 370 x 195, FrameTitle, centred) while it is empty, the spinner
// (SearchingIcon r128, 27; 32 x 32); Create New Lobby (DrpCreateGame 100, 317; 180 x 20;
// "#L4D360UI_FoudGames_CreateNew_<mode>"); the selected game's details at c107 (campaign y 110,
// picture 135 in its frame c102, 125, chapter 230, difficulty 250, status 270, access 290,
// players 310; DefaultMedium, TextYellow). Each game shows its host's PSN name, never an address.
constexpr const char* kNoMap = "This campaign is not on your memory card";  // v1.0.3 [Ours]

// v1.0.3 [Ours] which lines of a longer list are shown: a mark in the 8 units the original keeps for its scroll bar.
void scroll_mark(const Layout& L, float x, float y, float h, int first, int shown, int n) {
    if (n <= shown) return;
    const float one = h / static_cast<float>(n);
    render::hud_rect(x - L.x(6), y, L.x(4), h, 0x404040FFu);
    render::hud_rect(x - L.x(6), y + one * static_cast<float>(first), L.x(4), one * static_cast<float>(shown), 0xA0A0A0FFu);
}

void draw_browse(const Menu& m, const Strings& s, Art& a, const Layout& L, float sw) {
    const float top = dialog_top(360);
    auto Y = [&](float v) { return L.y(top + v); };
    const std::string mode = no_team(m.game_mode() ? m.game_mode() : "coop");
    // v1.0.3 Play Online's: the lobbies of every mode ([Data] "ALL JOINABLE GAMES FOUND").
    const bool all = m.browse_all();
    std::string title = all ? std::string() : have(s, "#L4D360UI_FoundFriendGames_Title_" + mode);
    if (title.empty()) title = s.get("#L4D360UI_FoundGames_AllGames");
    dialog(a, L, sw, top, 360, title.c_str(), all ? "Select a game or a lobby to join it, or create your own." : s.get("#L4D360UI_FoundGames_Description"));
    spinner(a, sw - L.x(128), Y(27), L.x(32));
    // [Ours] which network: left/right changes it (the game has no such choice).
    char net_line[96];
    snprintf(net_line, sizeof net_line, "<  %s  >", s.get_pc(kAccessLabels[m.browse_access()]));
    render::hud_text(a.medium, L.x(45), Y(125) - a.medium.h.cell - L.y(4), kOffWhite, net_line, true);
    // v1.0.3 [Data] 210 high, its seventh line under the row of Create Lobby (317): six of them here.
    constexpr int shown = 6;
    const float lx = L.x(45), ly = Y(125), lw = L.x(440), rh = L.y(30), lh = rh * shown;
    if (!m.net_line.empty())  // v0.67.0 [Ours] how it goes with the internet
        render::hud_text(a.small, lx + lw - a.small.width(m.net_line.c_str()), Y(125) - a.small.h.cell - L.y(4), kDullWhite, m.net_line.c_str(), true);
    render::hud_rect(lx, ly, lw, lh, 0x202020FFu);
    const int n = static_cast<int>(m.games.size());
    const int first = m.focus() < n && m.focus() >= shown ? m.focus() - shown + 1 : 0;
    scroll_mark(L, lx + lw, ly, lh, first, shown, n);
    for (int i = first; i < n && i < first + shown; ++i) {
        const FoundGame& g = m.games[static_cast<size_t>(i)];
        const float ry = ly + (i - first) * rh, rw = lw - L.x(8);
        if (m.focus() == i) list_selection(lx, ry, rw, rh);
        const uint32_t c = g.open() ? kWhite : kGray;
        if (g.ping > 0 || g.reach) {  // v0.67.0 [Data] LblPing 5, 3 (24 x 24); [Ours] the number instead of its bars
            char ms[16];
            snprintf(ms, sizeof ms, "%d", g.ping > 999 ? 999 : g.ping);
            if (g.reach) snprintf(ms, sizeof ms, "%s", g.reach == 1 ? "..." : "-");  // v1.0.1
            render::hud_text(a.small, lx + L.x(5), text_y(a.small, ry, rh), kDullWhite, ms, true);
        }
        render::hud_text(a.medium, lx + L.x(40), text_y(a.medium, ry, rh), c, g.host.c_str(), true);
        const std::string d = !g.compatible ? std::string(s.get("#L4D360UI_SystemLink_OldClient_Title")) : difficulty_line(s, g.difficulty, g.mode);
        render::hud_text(a.medium, lx + L.x(252), text_y(a.medium, ry, rh), c, d.c_str(), true);
        char p[16];
        snprintf(p, sizeof p, "%d/%d", g.players, g.max_players);
        render::hud_text(a.medium, lx + L.x(400), text_y(a.medium, ry, rh), c, p, true);
    }
    if (n == 0) {
        // v0.67.0 "No Campaign Games Found" once it has looked for a while (it goes on looking).
        std::string none = m.none_found && !all ? have(s, "#L4D360UI_FoundGames_NoGamesFound_" + mode) : std::string();
        if (m.none_found && none.empty()) none = s.get("#L4D360UI_FoundGames_NoGamesFound");
        const char* t = m.none_found ? none.c_str() : s.get("#L4D360UI_FoundGames_Searching");
        render::hud_text(a.title, roundf(L.x(80) + (L.x(370) - a.title.width(t)) * 0.5f), text_y(a.title, Y(95), L.y(195)), kWhite, t, true);
    }
    const std::string cr = have(s, "#L4D360UI_FoudGames_CreateNew_" + mode);
    const char* create = cr.empty() ? s.get("#L4D360UI_GameSettings_Create_Lobby") : cr.c_str();
    row(a.bold, L.x(100), Y(317), L.x(180), L.y(20), create, m.focus() == m.browse_create_row());
    if (m.browse_access() == kAccessPublic)  // [Ours]
        row(a.bold, L.x(100), Y(342), L.x(180), L.y(20), "Join by address...", m.focus() == m.browse_create_row() + 1);
    const int gi = m.browse_game();
    if (gi >= 0) {
        const FoundGame& g = m.games[static_cast<size_t>(gi)];
        const Campaign* c = nullptr;
        const Chapter* ch = find_chapter(m, g.map, &c);
        render::hud_text(a.medium, L.c(107), Y(110), kTextYellow, c ? s.get(c->title.c_str()) : "", true);
        unsigned pic = ch ? a.image("vgui/" + ch->image) : 0;
        if (!pic) pic = a.image("vgui/maps/any");
        image(pic, L.c(107), Y(135), L.x(160), L.y(80));
        image(a.image("vgui/campaignframe"), L.c(102), Y(125), L.x(196), L.y(98));
        render::hud_text(a.medium, L.c(107), Y(230), kTextYellow, ch ? s.get(ch->name.c_str()) : g.map.c_str(), true);
        const std::string d = difficulty_line(s, g.difficulty, g.mode);
        render::hud_text(a.medium, L.c(107), Y(250), kTextYellow, d.c_str(), true);
        const char* status = !g.compatible ? s.get("#L4D360UI_SystemLink_OldClient_Title")  // [Ours]
                             : !g.have_map ? kNoMap  // v1.0.3
                             : g.reach == 1 ? "Connecting..."
                             : g.reach == 2 ? "Out of reach"  // v1.0.1
                                            // v1.0.6 [Data] "In Finale", "In Game", "In Lobby"
                                            : s.get(g.in_finale ? "#L4D360UI_FoundGames_XboxLiveInFinale" : g.in_game ? "#L4D360UI_FoundGames_XboxLiveInGame" : "#L4D360UI_FoundGames_XboxLiveInLobby");
        render::hud_text(a.medium, L.c(107), Y(270), kTextYellow, status, true);
        render::hud_text(a.medium, L.c(107), Y(290), kTextYellow, s.get_pc(kAccessLabels[m.browse_access()]), true);
        char cnt[16];
        snprintf(cnt, sizeof cnt, "%d/%d", g.players, g.max_players);
        const std::string players = fill(s.get("#L4D360UI_FoundGames_Players"), cnt);
        render::hud_text(a.medium, L.c(107), Y(310), kTextYellow, players.c_str(), true);
        if (m.notice() > 0) {
            const char* why = !g.compatible ? s.get("#L4D360UI_SystemLink_OldClient_Title")
                              : !g.have_map ? kNoMap
                              : g.in_finale ? s.get("#L4D360UI_WaitScreen_GameInFinale")  // v1.0.6
                              : g.reach == 2 ? "The two routers don't let you connect"
                                            : s.get("#L4D360UI_WaitScreen_GameFull");
            render::hud_text(a.small, L.c(107), Y(330), kOffWhite, why, true);
        }
    }
}

// v0.59.2 [Data] gamelobby.res ($X360, a dialog 380 tall): the title [Bin]
// "#L4D360UI_Lobby_Title_<mode>"; "Lobby Leader: <name>" (LblLeaderLine c-260, 100,
// DefaultBold, white); the level picture c-254, 132 (125 x 65) in its frame c-260, 125; the
// summary at c-115, y 128 / 143 / 158 / 173 / 188 (DefaultMedium, TextYellow) [Bin] in the
// order access, campaign, chapter, difficulty (or mode), server type; the rows at c-260 (180 x
// 20, DefaultBold) with their icons at c-285 (20 x 20): EDIT GAME SETTINGS 210, CHOOSE
// CHARACTER 235, INVITE FRIENDS 260, PERMISSIONS 285, START THE GAME 310; the players at c32,
// y 100 (SurvivorListItem.res: 28 tall, the ready mark at 2, 8 (12 x 12), the name at 91, 12,
// "Player Slot Available" for an empty slot). Names are PSN names.
// v1.0.6 [Data] the PC's BtnVoiceButton and its picture (180 x 15 and 15 x 15), [Ours] below the 360's rows, whose 25 it
// keeps, so the tips moved down by as much; who speaks has the sign LblPlayerVoiceStatus (40, 10 there), [Ours] the HUD's
// letter V for the 360 buttons' font.
void draw_lobby(const Menu& m, const Strings& s, Art& a, const Layout& L, float sw) {
    const LobbyView& v = m.lobby;
    const float top = dialog_top(380);
    auto Y = [&](float y) { return L.y(top + y); };
    const std::string mode = no_team(v.mode.empty() ? std::string(m.game_mode() ? m.game_mode() : "coop") : v.mode);
    std::string title = have(s, "#L4D360UI_Lobby_Title_" + mode);
    if (title.empty()) title = s.get("#L4D360UI_Lobby_Title_coop");
    dialog(a, L, sw, top, 380, title.c_str(), " ");
    if (v.state != LobbyView::State::In) {
        const char* t = v.state == LobbyView::State::Failed
                            ? s.get(v.failure.c_str())
                        : v.state == LobbyView::State::Searching ? s.get("#L4D360UI_WaitScreen_SearchingForGame")  // v0.67.0
                            : (v.access == kAccessLan ? s.get_pc("#L4D360UI_WaitScreen_JoiningSystemLink") : "Joining...");  // [Ours] Public
        if (v.state != LobbyView::State::Failed) spinner(a, sw - L.x(128), Y(27), L.x(32));  // WorkingAnim
        if (a.title.width(t) <= L.x(520)) render::hud_text(a.title, L.c(-260), Y(150), kWhite, t, true);
        else wrapped(a.large, L.c(-260), Y(150), L.x(520), kWhite, t);  // v1.0.0 the longer messages
        if (v.state == LobbyView::State::Joining && !v.players[0].name.empty())
            render::hud_text(a.large, L.c(-260), Y(185), kOffWhite, v.players[0].name.c_str(), true);
        if (v.state == LobbyView::State::Searching && !m.net_line.empty())
            render::hud_text(a.medium, L.c(-260), Y(185), kDullWhite, m.net_line.c_str(), true);
        return;
    }
    const std::string leader = fill(s.get("#L4D360UI_Lobby_LeaderLine"), v.players[0].name);
    render::hud_text(a.bold, L.c(-260), Y(100), kWhite, leader.c_str(), true);
    const Campaign* c = nullptr;
    const Chapter* ch = find_chapter(m, v.map, &c);
    unsigned pic = ch ? a.image("vgui/" + ch->image) : 0;
    if (!pic) pic = a.image("vgui/maps/any");
    image(pic, L.c(-254), Y(132), L.x(125), L.y(65));
    image(a.image("vgui/campaignframe"), L.c(-260), Y(125), L.x(158), L.y(79));
    const std::string lines[5] = {
        s.get_pc(kAccessLabels[v.access]),
        c ? s.get(c->title.c_str()) : std::string(),
        ch ? s.get(ch->name.c_str()) : v.map,
        difficulty_line(s, v.difficulty, v.mode),
        // [Ours] a Public game is hosted on a Vita, as a PC's listen server is.
        v.access != kAccessLan ? s.get("#L4D360UI_Lobby_ServerType_Listen") : std::string()};
    for (int i = 0; i < 5; ++i) render::hud_text(a.medium, L.c(-115), Y(128 + i * 15), kTextYellow, lines[i].c_str(), true);
    const bool fly = m.flyout() >= 0;
    struct R { int row; float y; const char* icon; const char* label; };
    const R rs[] = {{kLobbySettings, 210, "vgui/icon_button_settings", "#L4D360UI_Lobby_Change_GameSettings"},
                    {kLobbyCharacter, 235, "vgui/icon_button_character", "#L4D360UI_Lobby_Character"},
                    {kLobbyInvite, 260, "vgui/icon_button_friends", "#L4D360UI_Lobby_InviteFriends"},
                    {kLobbyAccess, 285, "vgui/icon_button_permissions", "#L4D360UI_Lobby_Change_GameAccess"},
                    {kLobbyStart, 310, "vgui/icon_button_arrow_right",
                     v.host ? "#L4D360UI_Lobby_StartMatchmacking" : "#L4D360UI_Lobby_RequestStartMatchmacking"},
                    {kLobbyVoice, 335, "vgui/icon_button_voice", m.voice_open() ? "#L4D360UI_Lobby_StopVoiceChat" : "#L4D360UI_Lobby_StartVoiceChat"}};
    for (const R& r : rs) {
        image(a.image(r.icon), L.c(-285), Y(r.y), L.x(20), L.y(20));
        row(a.bold, L.c(-260), Y(r.y), L.x(180), L.y(20), s.get(r.label), m.focus() == r.row && !fly && m.lobby_player() < 0, lobby_row_works(r.row, v));
    }
    render::hud_text(a.medium, L.c(-260 + 190), text_y(a.medium, Y(235), L.y(20)), kOffWhite, character_name(m, s, v.map, m.character()), true);
    render::hud_text(a.medium, L.c(-260 + 190), text_y(a.medium, Y(285), L.y(20)), kOffWhite, lines[0].c_str(), true);
    if (!v.host && m.ready()) render::hud_text(a.medium, L.c(-260 + 190), text_y(a.medium, Y(310), L.y(20)), kOffWhite, "Ready", true);  // [Ours]
    // v1.0.0 the row's tip, or why it is not for this player. v1.0.6 [Data] "Connecting to Game..." for who comes into one.
    render::hud_text(a.small, L.c(-260), Y(358), kDullWhite, v.in_game ? s.get("#L4D360UI_Lobby_ScreenHelp_Game_Started_Wait") : s.get_pc(lobby_row_tip(m.focus(), v, m.voice_open())), true);
    if (!m.net_line.empty()) {  // v0.67.0 [Ours] whether others can find it
        render::hud_text(a.small, L.c(-260), Y(372), kDullWhite, m.net_line.c_str(), true);
    } else if (v.host && !v.share.empty()) {  // [Ours] a Public host's own address, to give friends
        char t[96];
        snprintf(t, sizeof t, "Friends join with: %s", v.share.c_str());
        render::hud_text(a.small, L.c(-260), Y(372), kDullWhite, t, true);
    }
    for (int i = 0; i < 4; ++i) {
        const LobbyView::Player& p = v.players[i];
        const float y = Y(100 + i * 28);
        if (!p.present) {
            render::hud_text(a.bold, L.c(32 + 91), y + L.y(12), kDullWhite, s.get("#L4D360UI_Lobby_EmptySlotAd"), true);
            continue;
        }
        if (m.lobby_player() == i) {  // v0.67.0 the chosen player ([Data] DrpPlayer 91, 12; 150 x 15)
            const float bh = L.y(18);
            render::hud_rect(L.c(32 + 91) - L.x(4), y + L.y(12) + (a.bold.h.cell - bh) * 0.5f, L.x(150), bh, kDeepRed);
        }
        if (i != 0) image(a.image(p.ready ? "vgui/icon_ready_yes" : "vgui/icon_ready_no"), L.c(32 + 2), y + L.y(8), L.x(12), L.y(12));
        if (p.muted) render::hud_text(a.small, L.c(32 + 40), y + L.y(12), kDullWhite, "Muted", true);  // [Ours]
        else if (p.speaks && a.icons.ok()) render::hud_text(a.icons, L.c(32 + 40), y + L.y(10), kWhite, "V", true);
        render::hud_text(a.bold, L.c(32 + 91), y + L.y(12), i == v.you ? kWhite : kOffWhite, p.name.c_str(), true);
        render::hud_text(a.small, L.c(32 + 91 + 150), y + L.y(12), kDullWhite, character_name(m, s, v.map, p.character), true);
    }
    // v0.67.0 the player's flyout ([Data] DropDownLobbySteamPlayerLeader.res: 150 wide, its entries 140 x 20). v1.0.6 Mute
    // Player for everybody, Boot Player below it for the leader.
    if (m.kick_open() && m.lobby_player() >= 0) {
        const float fx = L.c(32 + 91), fy = Y(100 + static_cast<float>(m.lobby_player()) * 28 + 30);
        const char* const labels[2] = {v.players[m.lobby_player()].muted ? "#L4D360UI_UnMutePlayer" : "#L4D360UI_MutePlayer", "#L4D360UI_BootPlayer"};
        render::hud_rect(fx, fy, L.x(150), L.y(static_cast<float>(m.kick_items()) * 20 + 4), kAshHigh);
        for (int i = 0; i < m.kick_items(); ++i) {
            const float iy = fy + L.y(static_cast<float>(i) * 20 + 2);
            if (i == m.kick_item()) render::hud_rect(fx + L.x(5), iy, L.x(140), L.y(20), kDeepRed);
            render::hud_text(a.medium, fx + L.x(5 + 8), text_y(a.medium, iy, L.y(20)), i == m.kick_item() ? kWhite : kOffWhite, s.get(labels[i]), true);
        }
    }
    if (m.flyout() == kRowAccess) {  // v1.0.0 [Data] DropDownLobbyGameAccess.res: 146 wide, its entries 140 x 20
        const float fx = -260 + 180, fy = 285;
        render::hud_rect(L.c(fx), Y(fy), L.x(146), L.y(kLobbyAccesses * 20 + 5), kAshHigh);
        for (int i = 0; i < kLobbyAccesses; ++i) {
            const float iy = Y(fy + i * 20);
            const bool hi = i == m.flyout_item();
            if (hi) render::hud_rect(L.c(fx), iy, L.x(140), L.y(20), kDeepRed);
            render::hud_text(a.medium, L.c(fx + 8), text_y(a.medium, iy, L.y(20)), hi ? kWhite : kOffWhite, s.get_pc(kAccessLabels[lobby_access(i)]), true);
        }
    }
    // The character dropdown ([Data] DropDownCoopCharacters.res: 156 x 105 (v1.1.0 dropdownversuscharacters.res: 125), its buttons 70 x 20
    // at 80, the portrait 64 x 64 at 12, 20; [Ours] opening beside the row).
    if (m.flyout() == kRowCharacter) {
        const float fx = -260 + 180, fy = 235;
        render::hud_rect(L.c(fx), Y(fy), L.x(156), L.y(5.f + 20.f * static_cast<float>(m.character_count())), kAshHigh);
        for (int i = 0; i < m.character_count(); ++i) {
            const int c = m.character_at(i);
            const float iy = Y(fy + i * 20);
            const bool hi = i == m.flyout_item();
            if (hi) render::hud_rect(L.c(fx + 80), iy, L.x(70), L.y(20), kDeepRed);
            render::hud_text(a.medium, L.c(fx + 80 + 8), text_y(a.medium, iy, L.y(20)), v.taken(c) ? kDisabled : hi ? kWhite : kOffWhite, character_name(m, s, v.map, c), true);
        }
        const char* por = m.character_portrait(m.character_at(m.flyout_item()));
        image(por && *por ? a.image(por) : a.image("vgui/select_random"), L.c(fx + 12), Y(fy + 20), L.x(64), L.y(64));
    }
}

// v1.0.3 [Data] InviteFriends.res (500 x 325): the friends (GplFriendList 15, 30; f30 x 268), each 34 tall
// (InviteFriendItem.res: the picture 2, 8, the name 40, 0, how it goes 40, 16, and at 350, 8 (80 x 20) "Invite", or
// "Invite sent" in its place); BACK at 10, 300. [Ours] in the 360 dialogs' frame, the lobby's picture for friends (there
// are no avatars), and a first line for a name that is not on the list.
void draw_friends(const Menu& m, const Strings& s, Art& a, const Layout& L, float sw) {
    const float top = dialog_top(380);
    auto Y = [&](float y) { return L.y(top + y); };
    dialog(a, L, sw, top, 380, s.get("#L4D360UI_Lobby_InviteFriends"), s.get("#L4D360UI_Lobby_InviteFriends_Tip"));
    const float lx = L.c(-250 + 15), ly = Y(95), lw = L.x(470), rh = L.y(34);
    constexpr int kShown = 6;
    const int n = 1 + static_cast<int>(m.friends.size()), first = m.focus() >= kShown ? m.focus() - kShown + 1 : 0;
    render::hud_rect(lx, ly, lw, rh * kShown, 0x202020FFu);
    scroll_mark(L, lx + lw, ly, rh * kShown, first, kShown, n);
    for (int i = first; i < n && i < first + kShown; ++i) {
        const float ry = ly + static_cast<float>(i - first) * rh;
        const bool f = m.focus() == i;
        if (f) list_selection(lx, ry, lw - L.x(8), rh);
        if (i == 0) {
            render::hud_text(a.bold, lx + L.x(40), text_y(a.bold, ry, rh), f ? kWhite : kOffWhite, "Enter a PSN name...", true);
            continue;
        }
        const Friend& p = m.friends[static_cast<size_t>(i - 1)];
        using Word = Friend::Word;
        image(a.image("vgui/icon_button_friends"), lx + L.x(8), ry + L.y(7), L.x(20), L.y(20));
        render::hud_text(a.bold, lx + L.x(40), ry + L.y(1), f ? kWhite : kOffWhite, p.name.c_str(), true);
        const char* how = p.word == Word::Here   ? (m.paused() ? "In this game" : "In this lobby")
                          : p.word == Word::Has  ? "Playing, and has your invite"
                          : p.word == Word::Away ? (m.paused() ? "Not online now. The invite waits while this game is on" : "Not online now. The invite waits while this lobby is open")
                          : p.word == Word::Sent ? "..."
                                                 : "";
        render::hud_text(a.small, lx + L.x(40), ry + L.y(18), f ? kOffWhite : p.word == Word::Has || p.word == Word::Here ? kTextYellow : kDullWhite, how, true);
        const char* b = p.word == Word::None ? "Invite" : p.word == Word::Here ? "" : "Invite sent";
        render::hud_text(a.medium, lx + L.x(370), text_y(a.medium, ry, rh), p.word == Word::None && f ? kWhite : kDullWhite, b, true);
    }
    const char* tip = m.notice() > 0 && !m.online() ? "Invites need the internet"
                      : m.notice() > 0              ? (lobby_full(m.lobby) ? s.get_pc("#L4D360UI_InGameMainMenu_InviteAFriend_Disabled_Full") : "This name can't be invited now")
                      : m.focus() == 0              ? "Their game must be running, version 1.0.3 or later, and have been online once"
                                                    : "X: invite     Left: take off this list";
    render::hud_text(a.small, lx, Y(95) + rh * kShown + L.y(6), m.notice() > 0 ? kOffWhite : kDullWhite, tip, true);
    if (!m.net_line.empty()) render::hud_text(a.small, lx, Y(95) + rh * kShown + L.y(21), kDullWhite, m.net_line.c_str(), true);
}

// v1.0.3 somebody invites this player. [Ours] The 360 and Steam show that themselves; the title is the game's own for
// leaving one game for another ("Join another game?").
void draw_invite(const Menu& m, const Strings& s, Art& a, const Layout& L, float sw) {
    const float top = dialog_top(300);
    auto Y = [&](float y) { return L.y(top + y); };
    const Invite& v = m.invite;
    dialog(a, L, sw, top, 300, m.leaves() ? s.get("#L4D360UI_LeaveInviteConf") : "Game invite", "");
    const std::string line = v.from + " invites you to a game";
    render::hud_text(a.large, L.x(95), Y(95), kWhite, line.c_str(), true);
    const Campaign* c = nullptr;
    const Chapter* ch = find_chapter(m, v.map, &c);
    unsigned pic = ch ? a.image("vgui/" + ch->image) : 0;
    if (!pic) pic = a.image("vgui/maps/any");
    image(pic, L.x(101), Y(127), L.x(125), L.y(65));
    image(a.image("vgui/campaignframe"), L.x(95), Y(120), L.x(158), L.y(79));
    char cnt[16];
    snprintf(cnt, sizeof cnt, "%d/%d", v.players, v.max_players);
    const std::string lines[4] = {c ? s.get(c->title.c_str()) : std::string(), ch ? s.get(ch->name.c_str()) : v.map, difficulty_line(s, v.difficulty, v.mode),
                                  fill(s.get("#L4D360UI_FoundGames_Players"), cnt)};
    for (int i = 0; i < 4; ++i) render::hud_text(a.medium, L.x(262), Y(123 + i * 17), kTextYellow, lines[i].c_str(), true);
    const char* why = !v.compatible                  ? "They play another version of this game: you both need the same one."
                      : !v.have_map                  ? kNoMap
                      : v.in_finale                  ? s.get("#L4D360UI_WaitScreen_GameInFinale")  // v1.0.6
                      : v.players >= v.max_players   ? s.get("#L4D360UI_WaitScreen_GameFull")
                      : m.leaves()                   ? (m.paused() ? "You leave this game to join." : "You leave this lobby to join.")
                                                     : "";
    wrapped(a.medium, L.x(95), Y(206), L.x(545), kOffWhite, why);
    row(a.bold, L.x(110), Y(240), L.x(200), L.y(18), "Not now", !m.ask_yes());
    if (v.open()) row(a.bold, L.x(110), Y(260), L.x(200), L.y(18), "Join", m.ask_yes());
}

void draw_pause(const Menu& m, const Strings& s, Art& a, const Layout& L) {
    // [Data] ingamemainmenu.res: x 100; RETURN TO GAME y 135 ... EXIT TO MAIN MENU y 322.
    // [Ours] with some rows left out, the others close up (25 apart, the exit row 37 below the last as in the file).
    // v1.0.6 [Data] BtnInviteFriends: the PC's words, as the 360's row opens a flyout for its headset channels too; why it
    // does not work is the game's own ("You cannot send game invites in a LAN or offline co-op game.").
    struct B { int row; float y; const char* label; };
    const B bs[] = {{kRowReturn, 135, "#L4D360UI_InGameMainMenu_ReturnToGame"},
                    {kRowPauseInvite, 160, "#L4D360UI_Lobby_InviteFriends"},
                    {kRowPauseAchievements, 185, "#L4D360UI_MainMenu_StatsAndAchievements"},
                    {kRowPauseOptions, 210, "#L4D360UI_MainMenu_Options"},
                    {kRowExit, 247, "#L4D360UI_InGameMainMenu_ExitToMainMenu"}};
    for (const B& b : bs) {
        const bool f = m.focus() == b.row;
        const char* t = s.get(b.label);
        const bool works = m.pause_row_works(b.row), invite = b.row == kRowPauseInvite;
        row(a.main, L.x(100), L.y(b.y), a.main.width(t), L.y(20), t, f, works || !invite);
        if (f && !works) {
            const bool alone = m.lobby.state != LobbyView::State::In;
            const char* why = !invite ? kComingSoon : s.get_pc(alone ? "#L4D360UI_InGameMainMenu_InviteAFriend_Disabled" : lobby_row_tip(kLobbyInvite, m.lobby));
            render::hud_text(a.small, L.x(100 + 180) + L.x(30), text_y(a.small, L.y(b.y), L.y(20)), kOffWhite, why, true);
        }
        if (f && b.row == kRowPauseOptions) options_flyout(m, a, L, b.y);
    }
}

}  // namespace

// v1.0.3 [Ours] a line at the top while a game is on.
void draw_note(const char* text, Art& a, int screen_w, int screen_h) {
    const Layout L{static_cast<float>(screen_h) / 480.f, static_cast<float>(screen_w) * 0.5f};
    render::hud_begin(screen_w, screen_h);
    const float w = a.medium.width(text) + L.x(24), h = L.y(24);
    render::hud_rect(roundf((static_cast<float>(screen_w) - w) * 0.5f), L.y(12), roundf(w), h, kAshHigh);
    render::hud_text(a.medium, roundf((static_cast<float>(screen_w) - w) * 0.5f + L.x(12)), text_y(a.medium, L.y(12), h), kWhite, text, true);
    render::hud_end();
}

bool Art::load(const char* data_dir) {
    dir_ = data_dir;
    bool ok = render::hud_load_font(data_dir, "frametitle", &title);
    // v0.59.2: converted by hudconv 0.59.2; older data falls back to FrameTitle.
    if (!render::hud_load_font(data_dir, "screentitle", &screen)) render::hud_load_font(data_dir, "frametitle", &screen);
    if (!render::hud_load_font(data_dir, "defaultbold", &bold)) render::hud_load_font(data_dir, "defaultlarge", &bold);
    ok = render::hud_load_font(data_dir, "mainbold", &main) && ok;
    ok = render::hud_load_font(data_dir, "defaultlarge", &large) && ok;
    ok = render::hud_load_font(data_dir, "defaultmedium", &medium) && ok;
    ok = render::hud_load_font(data_dir, "uidefault", &small) && ok;
    render::hud_load_font(data_dir, "l4d_icons", &icons);  // v1.0.6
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
    // v0.59.2 [Bin] the background video (media/l4d2_background0N), 16:9 as the screen; until its
    // first frame, or without it, [Data] materials/console/background_menu_widescreen.
    else if (a.video) image(a.video, 0, 0, static_cast<float>(screen_w), static_cast<float>(screen_h));
    else image(a.image("console/background_menu_widescreen"), 0, 0, static_cast<float>(screen_w), static_cast<float>(screen_h));
    if (m.asking()) {  // v0.67.0
        draw_ask(m, s, a, L, static_cast<float>(screen_w));
        render::hud_end();
        return;
    }
    if (m.invited()) {  // v1.0.3
        draw_invite(m, s, a, L, static_cast<float>(screen_w));
        render::hud_end();
        return;
    }
    switch (m.screen()) {
        case Screen::Invite: draw_friends(m, s, a, L, static_cast<float>(screen_w)); break;
        case Screen::Main: draw_main(m, s, a, L); break;
        case Screen::Solo: draw_solo(m, s, a, L); break;
        case Screen::Pause: draw_pause(m, s, a, L); break;
        case Screen::Browse: draw_browse(m, s, a, L, static_cast<float>(screen_w)); break;
        case Screen::Lobby: draw_lobby(m, s, a, L, static_cast<float>(screen_w)); break;
        default: break;
    }
    render::hud_end();
}

}  // namespace menu
