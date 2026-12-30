// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// The front end's state and navigation (source/app/menu.h) on the game's own strings and the
// campaigns hudconv lists (assets/converted, when converted).
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "menu.h"
#include "game_feed.h"
#include "test.h"

namespace {

std::vector<uint8_t> read(const std::string& p) {
    std::vector<uint8_t> b;
    FILE* f = std::fopen(p.c_str(), "rb");
    if (!f) return b;
    std::fseek(f, 0, SEEK_END);
    b.resize(static_cast<size_t>(std::ftell(f)));
    std::fseek(f, 0, SEEK_SET);
    if (std::fread(b.data(), 1, b.size(), f) != b.size()) b.clear();
    std::fclose(f);
    return b;
}

const std::string kDir = std::string(L4D2VITA_ROOT) + "/assets/converted/";

menu::Input press(const char* what) {
    menu::Input in;
    if (!strcmp(what, "up")) in.up = true;
    if (!strcmp(what, "down")) in.down = true;
    if (!strcmp(what, "left")) in.left = true;
    if (!strcmp(what, "right")) in.right = true;
    if (!strcmp(what, "x")) in.confirm = true;
    if (!strcmp(what, "o")) in.back = true;
    if (!strcmp(what, "start")) in.start = true;
    return in;
}

// X on a mode: v0.59.0 its flyout opens, and Single Player is taken from it.
void enter(menu::Menu& m) {
    m.update(press("x"), 0.016f);
    if (!m.mode_flyout_open()) return;
    m.update(press("down"), 0.016f);  // v0.67.0 it opens on Quick Match, the file's first
    m.update(press("x"), 0.016f);
}

// Two campaigns: the first with nothing converted, the second with its second chapter only.
std::vector<menu::Campaign> sample() {
    const char* text =
        "// test\n"
        "campaign\t#A\tmaps/a\n"
        "chapter\ta1\t#A1\tmaps/a1\n"
        "campaign\t#B\tmaps/b\n"
        "chapter\tb1\t#B1\tmaps/b1\n"
        "chapter\tb2\t#B2\tmaps/b2\r\n";
    std::vector<menu::Campaign> c = menu::parse_missions(text, strlen(text));
    if (c.size() == 2 && c[1].chapters.size() == 2) c[1].chapters[1].available = true;
    return c;
}

}  // namespace

TEST(conditions_follow_the_360_build) {
    CHECK(menu::condition_holds("$X360"));
    CHECK(!menu::condition_holds("$WIN32"));
    CHECK(menu::condition_holds("!$WIN32"));
    CHECK(menu::condition_holds("$X360 && $ENGLISH"));
    CHECK(!menu::condition_holds("$X360 && ($GERMAN || $FRENCH)"));
    CHECK(menu::condition_holds("$X360 && (!$GERMAN && !$FRENCH && !$POLISH)"));
    CHECK(!menu::condition_holds("$X360GUEST"));
}

TEST(strings_pick_the_entry_whose_condition_holds) {
    const char* text =
        "\"lang\"\n{\n\"Tokens\"\n{\n"
        "\"Menu_Thing\"\t\"PC TEXT\" [$WIN32]\n"
        "\"Menu_Thing\"\t\"PAD TEXT\" [$X360]\n"
        "\"Two\"\t\"line one\\nline two\"\n"
        "}\n}\n";
    menu::Strings s;
    CHECK(s.load(reinterpret_cast<const uint8_t*>(text), strlen(text)));
    CHECK(!strcmp(s.get("#menu_thing"), "PAD TEXT"));
    CHECK(!strcmp(s.get("Two"), "line one\nline two"));
    CHECK(!strcmp(s.get("#Nope"), "Nope"));
}

// v0.50: the HUD's notices come from the game's own strings: each token the feed uses is there
// with its %s1 / %s2, and the names go in as the game shows them.
TEST(the_feed_notices_read_the_game_strings) {
    menu::Strings s;
    const std::vector<uint8_t> g = read(kDir + "resource/left4dead2_english.txt");
    if (g.empty()) { std::printf("  SKIP: run hudconv\n"); return; }
    CHECK(s.load(g.data(), g.size()));
    for (const char* t : {"#L4D_OnAwardProtector", "#L4D_OnAwardMedic", "#L4D_OnAwardSharing"}) {
        const char* v = s.get(t);
        CHECK(strcmp(v, t + 1) != 0);
        CHECK(strstr(v, "%s1") && strstr(v, "%s2"));
    }
    const std::string line = demo::format_notice(s.get("#L4D_OnAwardProtector"), demo::survivor_shown_name("Coach"), demo::survivor_shown_name("Gambler"));
    std::printf("  %s\n", line.c_str());
    CHECK(line == "Coach protected Nick");
}

TEST(the_game_strings_name_every_menu_entry) {
    menu::Strings s;
    const std::vector<uint8_t> base = read(kDir + "resource/l4d360ui_english.txt");
    const std::vector<uint8_t> tu = read(kDir + "resource/l4d360ui_tu_english.txt");
    if (base.empty() || tu.empty()) { std::printf("  SKIP: run hudconv\n"); return; }
    CHECK(s.load(base.data(), base.size()));
    CHECK(s.load(tu.data(), tu.size()));
    std::printf("  %zu strings\n", s.size());
    auto known = [&](const char* tok) {
        const char* v = s.get(tok);
        const bool ok = strcmp(v, tok[0] == '#' ? tok + 1 : tok) != 0;
        if (!ok) std::printf("  missing %s\n", tok);
        return ok;
    };
    for (const menu::Mode& m : menu::kModes) {
        CHECK(known(m.name));
        CHECK(known(m.title));
        if (strcmp(m.hint, " ")) CHECK(known(m.hint));
        if (m.settings_title) CHECK(known(m.settings_title));  // v0.57.1
    }
    // v0.59.0: the multiplayer screens' words (the LAN ones as the PC build has them).
    for (const char* t : menu::kModeFlyoutLabels) CHECK(known(t));
    for (const char* t : menu::kModeFlyoutTips) CHECK(known(t));
    for (const char* t : {"#L4D360UI_GameSettings_Create_Lobby", "#L4D360UI_GameSettings_Tooltip_Create_Lobby",
                          "#L4D360UI_Lobby_Change_GameAccess", "#L4D360UI_Lobby_Character", "#L4D360UI_Lobby_StartMatchmacking",
                          "#L4D360UI_Lobby_RequestStartMatchmacking", "#L4D360UI_Lobby_LeaveLobby", "#L4D360UI_Back_Caps", "#L4D360UI_Tooltip_Back",
                          "#L4D360UI_Access_Private", "#L4D360UI_Access_Tooltip_Invite", "#L4D360UI_Lobby_Change_GameSettings_Tip",
                          "#L4D360UI_Lobby_Change_GameSettings_DisabledTip", "#L4D360UI_Lobby_Change_GameAccess_Tip", "#L4D360UI_Lobby_Change_GameAccess_Disabled_Tip",
                          "#L4D360UI_Lobby_Change_GameAccess_Disabled_Syslink_Tip", "#L4D360UI_Lobby_StartMatchmacking_Tip", "#L4D360UI_Lobby_RequestStartMatchmacking_Tip",
                          "#L4D360UI_Lobby_InviteFriends_Tip", "#L4D360UI_FoundGames_JoinGame",
                          "#L4D360UI_FoundGames_NoGamesFound", "#L4D360UI_FoundGames_Searching", "#L4D360UI_WaitScreen_SystemLinkFailed"})
        CHECK(known(t));
    CHECK(!strcmp(s.get_pc("#L4D360UI_Access_LAN"), "LAN Game"));
    CHECK(!strcmp(s.get("#L4D360UI_Access_LAN"), "System Link Game"));
    CHECK(!strcmp(s.get_pc("#L4D360UI_FoundGames_SystemLink"), "LAN GAMES FOUND"));
    CHECK(!strcmp(s.get_pc("#L4D360UI_WaitScreen_JoiningSystemLink"), "Joining a LAN Game..."));
    CHECK(!strcmp(s.get_pc("#L4D360UI_Access_Public"), "Public Game"));  // no PC variant: the shared one
    // v0.57.1: what Mutation's settings show for each mutation.
    for (const char* mu : {"mutation1", "mutation10", "mutation20", "community2", "community6"}) {
        for (const char* pre : {"#L4D360UI_Mode_", "#L4D360UI_GameSettings_", "#L4D360UI_MainMenu_PlayChallenge_Tip_"}) {
            const std::string t = std::string(pre) + mu;
            CHECK(known(t.c_str()));
        }
    }
    for (const char* t : menu::kDifficulties) CHECK(known(t));
    for (const char* t : menu::kDifficultyTips) CHECK(known(t));
    for (const char* t : menu::kCharacters) CHECK(known(t));
    std::printf("  single player: \"%s\" / \"%s\"; difficulties %s %s %s %s; characters %s %s %s %s %s\n",
                s.get(menu::kModes[menu::kSinglePlayerMode].name), s.get(menu::kModes[menu::kSinglePlayerMode].title),
                s.get(menu::kDifficulties[0]), s.get(menu::kDifficulties[1]), s.get(menu::kDifficulties[2]), s.get(menu::kDifficulties[3]),
                s.get(menu::kCharacters[0]), s.get(menu::kCharacters[1]), s.get(menu::kCharacters[2]), s.get(menu::kCharacters[3]),
                s.get(menu::kCharacters[4]));
    const std::vector<uint8_t> ml = read(kDir + "resource/menu_missions.txt");
    const std::vector<menu::Campaign> cs = menu::parse_missions(reinterpret_cast<const char*>(ml.data()), ml.size());
    size_t chapters = 0;
    for (const menu::Campaign& c : cs) {
        CHECK(known(c.title.c_str()));
        for (const menu::Chapter& ch : c.chapters) {
            CHECK(known(ch.name.c_str()));
            ++chapters;
        }
    }
    std::printf("  %zu campaigns, %zu chapters; first \"%s\": \"%s\"; last \"%s\"\n", cs.size(), chapters,
                cs.empty() ? "" : s.get(cs[0].title.c_str()), cs.empty() ? "" : s.get(cs[0].chapters[0].name.c_str()),
                cs.empty() ? "" : s.get(cs.back().title.c_str()));
    CHECK(cs.size() == 14 && chapters == 57);
    // v0.51.3: every campaign names its loading posters, converted; and the default poster.
    for (const menu::Campaign& c : cs) {
        CHECK(c.poster_fullscreen && !c.poster.empty() && !c.poster_wide.empty());
        CHECK(!read(kDir + "textures/" + c.poster_wide + ".vtex").empty());
    }
    const std::string dp = menu::parse_default_poster(reinterpret_cast<const char*>(ml.data()), ml.size());
    std::printf("  posters: first %s, default %s\n", cs.empty() ? "" : cs[0].poster_wide.c_str(), dp.c_str());
    CHECK(dp == "vgui/loadingscreen_default");
    CHECK(!read(kDir + "textures/vgui/loadingbar.vtex").empty() && !read(kDir + "textures/vgui/loadingbar_bg.vtex").empty());
    // v0.51.4: the spinner's 10 frames, the labels' strings and fonts.
    for (int f = 0; f < 10; ++f) CHECK(!read(kDir + "textures/vgui/l4d_spinner_" + std::to_string(f) + ".vtex").empty());
    std::printf("  footer: \"%s\" / \"%s\"\n", s.get("#L4D360UI_Loading_GameMode_coop"), s.get("#L4D360UI_Loading_Starring"));
    CHECK(std::strcmp(s.get("#L4D360UI_Loading_GameMode_coop"), "Joining a Campaign game.") == 0);
    CHECK(std::strncmp(s.get("#L4D360UI_Loading_Starring"), "Starring:", 9) == 0);
    for (const char* fn : {"defaultlarge", "defaultmedium", "defaultbold"}) CHECK(!read(kDir + "fonts/" + fn + ".vfnt").empty());
}

// v0.51.6: the interface sounds ([SDK] PlayUISound; [Bin] gameui.dll's wave names).
TEST(menu_inputs_ask_for_the_interface_sounds) {
    menu::Menu m;
    m.campaigns = sample();
    m.open(menu::Screen::Main);
    m.update(press("right"), 0.016f);
    CHECK(m.ui_sound() == menu::UISound::Focus);
    m.update(press("right"), 0.016f);  // v0.56.0: Mutation (Campaign now starts games)
    m.update(press("x"), 0.016f);  // a mode that is not done: the notice
    CHECK(m.ui_sound() == menu::UISound::Invalid);
    m.update(press("left"), 0.016f);
    m.update(press("left"), 0.016f);
    m.update(press("x"), 0.016f);
    CHECK(m.ui_sound() == menu::UISound::Accept && m.screen() == menu::Screen::Solo);
    m.update(press("o"), 0.016f);
    CHECK(m.ui_sound() == menu::UISound::Back && m.screen() == menu::Screen::Main);
    m.update(press("o"), 0.016f);  // nothing to go back to: silent
    CHECK(m.ui_sound() == menu::UISound::None);
    CHECK(std::string(menu::ui_sound_wave(menu::UISound::Focus)) == "UI/menu_focus.wav");
}

// v0.56.0: Campaign and Realism open the game settings and name their game mode; Realism only
// when the mode table has it.
TEST(campaign_and_realism_start_their_game_modes) {
    menu::Menu m;
    m.campaigns = sample();
    m.open(menu::Screen::Main);
    CHECK(std::string(m.game_mode()) == "coop");  // Single Player
    m.update(press("right"), 0.016f);
    CHECK(m.mode() == 0 && std::string(m.game_mode()) == "coop");
    enter(m);
    CHECK(m.screen() == menu::Screen::Solo);
    CHECK(std::string(menu::kModes[0].settings_title) == "#L4D360UI_GameSettings_MP_coop");
    m.update(press("o"), 0.016f);  // v0.56.1: back on the main menu, still on Campaign
    CHECK(m.screen() == menu::Screen::Main && m.mode() == 0);
    for (int i = 0; i < 2; ++i) m.update(press("right"), 0.016f);
    CHECK(m.mode() == 2 && std::string(m.game_mode()) == "realism");
    m.set_mode_available(2, false);  // no mode table
    m.update(press("x"), 0.016f);
    CHECK(m.screen() == menu::Screen::Main && m.notice() > 0);
    m.set_mode_available(2, true);
    enter(m);
    CHECK(m.screen() == menu::Screen::Solo);
    // Start: the map and the mode go together.
    for (int i = 0; i < menu::kRowStart; ++i) m.update(press("down"), 0.016f);
    CHECK(m.update(press("x"), 0.016f) == menu::Action::StartMap);
    CHECK(std::string(m.game_mode()) == "realism");
}

TEST(main_menu_opens_single_player_and_the_rest_are_coming_soon) {
    menu::Menu m;
    m.campaigns = sample();
    m.open(menu::Screen::Main);
    CHECK(m.mode() == menu::kSinglePlayerMode && m.focus() == menu::kRowModes);
    // A mode that can't start (Mutation with no mutations): X shows the notice and stays.
    CHECK(m.update(press("right"), 0.016f) == menu::Action::None);
    m.update(press("right"), 0.016f);
    CHECK(m.mode() == 1);
    m.update(press("x"), 0.016f);
    CHECK(m.screen() == menu::Screen::Main && m.notice() > 0);
    // Back to Single Player and in.
    m.update(press("left"), 0.016f);
    m.update(press("left"), 0.016f);
    m.update(press("x"), 0.016f);
    CHECK(m.screen() == menu::Screen::Solo);
    // The settings open on the first campaign with a converted chapter, at that chapter.
    CHECK(m.campaign() == 1 && m.chapter() == 1);
    // O goes back to the main menu; Options switches the frame rate (v0.67.0); Add-ons says coming soon; Quit quits.
    m.update(press("o"), 0.016f);
    CHECK(m.screen() == menu::Screen::Main);
    m.update(press("down"), 0.016f);
    m.update(press("down"), 0.016f);
    CHECK(m.focus() == menu::kRowOptions);
    // v1.0.6 its flyout: the frame rate, and voice chat below it.
    CHECK(m.update(press("x"), 0.016f) == menu::Action::None && m.option() == menu::Menu::kOptFrameRate && m.ui_sound() == menu::UISound::Accept);
    CHECK(!m.lock30() && m.update(press("x"), 0.016f) == menu::Action::FrameRate && m.lock30());
    CHECK(m.notice() <= 0 && m.screen() == menu::Screen::Main && m.ui_sound() == menu::UISound::Accept);
    m.update(press("down"), 0.016f);
    CHECK(m.option() == menu::Menu::kOptVoice && m.focus() == menu::kRowOptions && m.ui_sound() == menu::UISound::Focus);
    CHECK(m.voice_on() && m.update(press("x"), 0.016f) == menu::Action::VoiceChat && !m.voice_on() && m.lock30());
    CHECK(m.update(press("x"), 0.016f) == menu::Action::VoiceChat && m.voice_on());
    m.update(press("down"), 0.016f);
    CHECK(m.option() == menu::Menu::kOptMicrophone && m.update(press("x"), 0.016f) == menu::Action::None && !m.voice_open() && m.notice() > 0);  // v1.0.7 nobody is there
    m.update(press("down"), 0.016f);
    CHECK(m.option() == menu::Menu::kOptFrameRate);
    m.update(press("o"), 0.016f);
    CHECK(m.option() == -1 && m.screen() == menu::Screen::Main && m.focus() == menu::kRowOptions);
    m.update(press("down"), 0.016f);
    m.update(press("x"), 0.016f);
    CHECK(m.focus() == menu::kRowAddons && m.notice() > 0 && m.lock30());
    m.update(press("up"), 0.016f);
    m.update(press("x"), 0.016f);
    CHECK(m.update(press("x"), 0.016f) == menu::Action::FrameRate && !m.lock30());
    m.update(press("o"), 0.016f);
    {   // The pause menu's row does the same and stays open; START goes back to the game from there too.
        menu::Menu p;
        p.open(menu::Screen::Pause);
        for (int k = 0; k < 3; ++k) p.update(press("down"), 0.016f);
        CHECK(p.focus() == menu::kRowPauseOptions && p.update(press("x"), 0.016f) == menu::Action::None && p.option() == 0);
        CHECK(p.update(press("x"), 0.016f) == menu::Action::FrameRate && p.lock30() && p.screen() == menu::Screen::Pause);
        CHECK(p.update(press("o"), 0.016f) == menu::Action::None && p.screen() == menu::Screen::Pause && p.option() == -1);
        p.update(press("x"), 0.016f);
        CHECK(p.update(press("start"), 0.016f) == menu::Action::Resume && !p.active());
        p.open(menu::Screen::Pause);
        CHECK(p.option() == -1);
    }
    m.update(press("up"), 0.016f);
    m.update(press("up"), 0.016f);
    m.update(press("up"), 0.016f);  // wraps to Quit
    CHECK(m.focus() == menu::kRowQuit);
    CHECK(m.update(press("x"), 0.016f) == menu::Action::Quit);
}

// v0.57.1: each mode's own maps (hudconv's "modechapter" lines from the missions' "modes").
TEST(every_mode_plays_its_own_map_list) {
    const char* text =
        "campaign\t#A\tmaps/a\n"
        "chapter\ta1\t#A1\tmaps/a1\n"
        "chapter\ta2\t#A2\tmaps/a2\n"
        "modechapter\tversus\ta1\t#VS_A1\tmaps/a1\n"
        "modechapter\tsurvival\ta2\t#SV_A2\tmaps/a2s\tTank=hulk_l4d1\n"
        "modechapter\tmutation10\ta1\t#M10_A1\tmaps/a1\n";
    menu::Menu m;
    m.campaigns = menu::parse_missions(text, strlen(text));
    CHECK(m.campaigns.size() == 1);
    menu::Campaign& c = m.campaigns[0];
    CHECK(c.chapters.size() == 2 && c.coop_chapters.size() == 2 && c.mode_lists.size() == 3);
    CHECK(c.has_list("survival") && !c.has_list("scavenge"));
    CHECK(c.list("survival")->at(0).variants == "Tank=hulk_l4d1");
    for (auto* l : {&c.chapters, &c.coop_chapters}) (*l)[1].available = true;
    for (auto& ml : c.mode_lists) ml.second[0].available = true;
    m.set_mode_base(5, "survival");
    m.set_mode_base(3, "versus");
    m.set_mode_base(4, "versus");  // Realism Versus (mutation12): versus's list
    m.set_mode_base(2, "realism");
    m.open(menu::Screen::Main);
    for (int i = 0; i < 4; ++i) m.update(press("right"), 0.016f);  // Single Player -> Survival
    CHECK(m.mode() == 3);
    m.update(press("right"), 0.016f);
    m.update(press("right"), 0.016f);
    CHECK(m.mode() == 5 && std::string(m.game_mode()) == "survival");
    enter(m);
    CHECK(m.screen() == menu::Screen::Solo && m.list_name() == "survival");
    CHECK(m.campaigns[0].chapters.size() == 1 && m.campaigns[0].chapters[0].name == "#SV_A2");
    CHECK(std::string(m.start_map()) == "a2");
    m.update(press("o"), 0.016f);
    m.update(press("left"), 0.016f);  // Realism Versus: no list of its own, versus's
    CHECK(std::string(m.game_mode()) == "mutation12");
    enter(m);
    CHECK(m.list_name() == "versus" && m.campaigns[0].chapters[0].name == "#VS_A1");
    m.update(press("o"), 0.016f);
    for (int i = 0; i < 2; ++i) m.update(press("left"), 0.016f);  // Realism: the coop list
    CHECK(m.mode() == 2);
    enter(m);
    CHECK(m.list_name() == "coop" && m.campaigns[0].chapters.size() == 2 && m.campaigns[0].chapters[1].available);
    CHECK(m.chapter() == 1);
}

// v0.57.1: Mutation's settings start with the mutation; its list may be its own (mutation10).
TEST(mutation_is_chosen_on_its_settings_screen) {
    const char* text =
        "campaign\t#A\tmaps/a\n"
        "chapter\ta1\t#A1\tmaps/a1\n"
        "chapter\ta2\t#A2\tmaps/a2\n"
        "modechapter\tmutation10\ta2\t#M10_A2\tmaps/a2\n";
    menu::Menu m;
    m.campaigns = menu::parse_missions(text, strlen(text));
    for (auto* l : {&m.campaigns[0].chapters, &m.campaigns[0].coop_chapters}) (*l)[0].available = (*l)[1].available = true;
    for (auto& ml : m.campaigns[0].mode_lists) ml.second[0].available = true;
    m.open(menu::Screen::Main);
    m.update(press("right"), 0.016f);
    m.update(press("right"), 0.016f);
    CHECK(m.mode() == menu::kChallengeMode);
    m.update(press("x"), 0.016f);  // no mutations: refused
    CHECK(m.screen() == menu::Screen::Main && m.notice() > 0);
    m.mutations = {{"mutation1", "coop"}, {"mutation10", "coop"}};
    enter(m);
    CHECK(m.screen() == menu::Screen::Solo && m.focus() == menu::kRowMutation);
    CHECK(std::string(m.game_mode()) == "mutation1" && m.list_name() == "coop");
    m.update(press("right"), 0.016f);  // the next mutation, its own list
    CHECK(std::string(m.game_mode()) == "mutation10" && m.list_name() == "mutation10");
    CHECK(m.campaigns[0].chapters.size() == 1 && std::string(m.start_map()) == "a2");
    m.update(press("x"), 0.016f);  // the dropdown
    CHECK(m.flyout() == menu::kRowMutation && m.flyout_count(menu::kRowMutation) == 2);
    m.update(press("up"), 0.016f);
    m.update(press("x"), 0.016f);
    CHECK(std::string(m.game_mode()) == "mutation1" && m.campaigns[0].chapters.size() == 2);
    // Down from Mutation reaches Mission, then on to Start; up from Mutation wraps to Start.
    m.update(press("down"), 0.016f);
    CHECK(m.focus() == menu::kRowMission);
    m.update(press("up"), 0.016f);
    m.update(press("up"), 0.016f);
    CHECK(m.focus() == menu::kRowStart);
    CHECK(m.update(press("x"), 0.016f) == menu::Action::StartMap);
}

// v0.59.0: a mode's flyout; Play Online's settings create a lobby with a Game Access choice.
TEST(play_online_creates_a_lobby) {
    menu::Menu m;
    m.campaigns = sample();
    m.open(menu::Screen::Main);
    m.update(press("right"), 0.016f);  // Campaign
    m.update(press("x"), 0.016f);
    CHECK(m.mode_flyout_open() && m.mode_flyout_item() == menu::kFlyQuickMatch);
    m.update(press("o"), 0.016f);
    CHECK(!m.mode_flyout_open() && m.screen() == menu::Screen::Main);
    m.update(press("x"), 0.016f);
    m.update(press("down"), 0.016f);
    CHECK(m.mode_flyout_item() == menu::kFlySinglePlayer);
    m.update(press("down"), 0.016f);
    CHECK(m.mode_flyout_item() == menu::kFlyCustomMatch);
    // v1.0.3 the list of all open lobbies first; Create Lobby is its last row but one.
    CHECK(m.update(press("x"), 0.016f) == menu::Action::None && m.asking());
    CHECK(m.update(press("o"), 1.f) == menu::Action::Browse && m.screen() == menu::Screen::Browse && m.browse_all() && !m.online());
    CHECK(m.browse_access() == menu::kAccessPublic && m.browse_game() == -1 && m.focus() == m.browse_create_row());
    CHECK(m.update(press("x"), 1.f) == menu::Action::LeaveLobby);
    CHECK(m.screen() == menu::Screen::Solo && m.creating());
    // Circle: back to the list, and again. The no still holds.
    CHECK(m.update(press("o"), 0.016f) == menu::Action::Browse && m.screen() == menu::Screen::Browse && !m.asking());
    CHECK(m.update(press("x"), 1.f) == menu::Action::LeaveLobby && m.screen() == menu::Screen::Solo && m.creating());
    // Down through the rows: Game Access in the character's place.
    m.update(press("down"), 0.016f);
    m.update(press("down"), 0.016f);
    m.update(press("down"), 0.016f);
    CHECK(m.focus() == menu::kRowAccess && m.access() == menu::kAccessPublic);  // v0.67.0 Public first
    m.update(press("right"), 0.016f);
    CHECK(m.access() == menu::kAccessPrivate);  // v1.0.0
    m.update(press("right"), 0.016f);
    CHECK(m.access() == menu::kAccessLan);
    m.update(press("right"), 0.016f);
    CHECK(m.access() == menu::kAccessPublic);
    m.update(press("x"), 0.016f);  // its dropdown
    CHECK(m.flyout() == menu::kRowAccess && m.flyout_count(menu::kRowAccess) == menu::kAccessCount);
    m.update(press("up"), 0.016f);
    m.update(press("x"), 0.016f);
    CHECK(m.access() == menu::kAccessLan);
    m.update(press("down"), 0.016f);
    CHECK(m.focus() == menu::kRowStart);
    CHECK(m.update(press("x"), 0.016f) == menu::Action::CreateLobby);
    CHECK(m.screen() == menu::Screen::Lobby && std::string(m.start_map()) == "b2");
    // The lobby: while it isn't up, only leaving (Circle) works.
    m.lobby.state = menu::LobbyView::State::Joining;
    m.update(press("up"), 0.016f);  // v1.0.6 the voice chat's row is the last
    m.update(press("up"), 0.016f);
    CHECK(m.focus() == menu::kLobbyStart);
    CHECK(m.update(press("x"), 0.016f) == menu::Action::None && m.notice() > 0);
    m.lobby.state = menu::LobbyView::State::In;
    m.lobby.host = true;
    CHECK(m.update(press("x"), 0.016f) == menu::Action::LobbyStart);
    for (int i = 0; i < 3; ++i) m.update(press("up"), 0.016f);
    CHECK(m.focus() == menu::kLobbyCharacter);
    CHECK(m.update(press("right"), 0.016f) == menu::Action::LobbyChanged && m.character() == 1);
    m.update(press("x"), 0.016f);  // the character dropdown
    m.update(press("down"), 0.016f);
    CHECK(m.update(press("x"), 0.016f) == menu::Action::LobbyChanged && m.character() == 2);
    // v0.62.8 another player's survivor can't be picked, and is stepped over.
    m.lobby.you = 0;
    m.lobby.players[0].present = m.lobby.players[1].present = true;
    m.lobby.players[0].character = 2;
    m.lobby.players[1].character = 3;
    m.update(press("x"), 0.016f);
    m.update(press("down"), 0.016f);
    CHECK(m.update(press("x"), 0.016f) == menu::Action::None && m.character() == 2);
    m.update(press("o"), 0.016f);
    CHECK(m.update(press("right"), 0.016f) == menu::Action::LobbyChanged && m.character() == 4);
    CHECK(m.update(press("o"), 0.016f) == menu::Action::LeaveLobby && m.screen() == menu::Screen::Main);
    // Single Player from the flyout is the old settings screen.
    enter(m);
    CHECK(m.screen() == menu::Screen::Solo && !m.creating());
}

// v0.59.0: Play With Friends lists the games found (by their hosts' names); a joined player
// votes to start.
TEST(found_games_are_joined_by_name_or_address) {
    menu::Menu m;
    m.campaigns = sample();
    m.open(menu::Screen::Main);
    m.update(press("right"), 0.016f);
    m.update(press("x"), 0.016f);
    for (int i = 0; i < 3; ++i) m.update(press("down"), 0.016f);
    CHECK(m.mode_flyout_item() == menu::kFlyFriends);
    // v0.67.0 Public comes first, and going online is asked about; here: no, only this Wi-Fi.
    CHECK(m.update(press("x"), 0.016f) == menu::Action::None && m.asking() && m.ask_yes());
    CHECK(m.update(press("o"), 1.f) == menu::Action::Browse && !m.asking() && !m.online());
    CHECK(m.screen() == menu::Screen::Browse && m.browse_access() == menu::kAccessPublic && m.browse_rows() == 2);
    CHECK(m.update(press("left"), 0.016f) == menu::Action::Browse);
    // v0.59.2: with no games the list holds only Create New Lobby.
    CHECK(m.browse_access() == menu::kAccessLan && m.browse_rows() == 1);
    menu::FoundGame g;
    g.host = "Zoey_PSN";
    g.id = 1;
    m.games.push_back(g);
    g.host = "Full";
    g.id = 2;
    g.players = 4;
    m.games.push_back(g);
    m.update(press("down"), 0.016f);
    CHECK(m.browse_game() == 1);
    CHECK(m.update(press("x"), 0.016f) == menu::Action::None && m.notice() > 0);  // full
    m.update(press("up"), 0.016f);
    CHECK(m.update(press("x"), 0.016f) == menu::Action::Join && m.screen() == menu::Screen::Lobby);
    // A joined player's start row votes to start (their ready flag). v0.59.2: the 360 rows, the
    // ones that need a service refusing.
    m.lobby.state = menu::LobbyView::State::In;
    m.lobby.host = false;
    CHECK(m.focus() == menu::kLobbySettings);
    CHECK(m.update(press("x"), 0.016f) == menu::Action::None && m.notice() > 0);
    for (int i = 0; i < 4; ++i) m.update(press("down"), 0.016f);
    CHECK(m.focus() == menu::kLobbyStart);
    CHECK(m.update(press("x"), 0.016f) == menu::Action::LobbyChanged && m.ready());
    CHECK(m.update(press("x"), 0.016f) == menu::Action::LobbyChanged && !m.ready());
    CHECK(m.update(press("o"), 0.016f) == menu::Action::LeaveLobby);
    // Public: Join by address after Create New Lobby.
    m.update(press("x"), 0.016f);
    for (int i = 0; i < 3; ++i) m.update(press("down"), 0.016f);
    CHECK(m.update(press("x"), 0.016f) == menu::Action::Browse && m.browse_access() == menu::kAccessLan);  // as it was left
    m.games.clear();
    // v0.67.0 asked again after a no; this time yes.
    CHECK(m.update(press("right"), 0.016f) == menu::Action::None && m.asking());
    CHECK(m.update(press("x"), 1.f) == menu::Action::Browse && m.online() && m.browse_access() == menu::kAccessPublic);
    CHECK(m.browse_rows() == 2 && m.browse_game() == -1 && m.browse_create_row() == 0);
    m.update(press("down"), 0.016f);
    CHECK(m.update(press("x"), 0.016f) == menu::Action::JoinByAddress);
    // Create New Lobby: the mode's settings to make a lobby on that network.
    m.update(press("up"), 0.016f);
    CHECK(m.update(press("x"), 0.016f) == menu::Action::LeaveLobby && m.screen() == menu::Screen::Solo);
    CHECK(m.creating() && m.access() == menu::kAccessPublic);
}

// v0.67.0: nobody goes online without having been asked, and only once.
TEST(going_online_is_asked_once) {
    menu::Menu m;
    m.campaigns = sample();
    m.open(menu::Screen::Main);
    m.update(press("right"), 0.016f);
    m.update(press("x"), 0.016f);
    CHECK(m.mode_flyout_item() == menu::kFlyQuickMatch && menu::mode_flyout_item_works(menu::kFlyQuickMatch));
    // Quick Match: the question first. Up and down go between its two buttons, nothing else gets through.
    CHECK(m.update(press("x"), 0.016f) == menu::Action::None && m.asking() && m.ask_yes() && !m.online());
    CHECK(m.update(press("left"), 0.016f) == menu::Action::None && m.asking());
    CHECK(m.update(press("x"), 0.016f) == menu::Action::None && m.asking());  // pressed twice in a hurry: no answer
    CHECK(m.update(press("down"), 0.016f) == menu::Action::None && !m.ask_yes() && m.ui_sound() == menu::UISound::Focus);
    // No: it goes on all the same, on this Wi-Fi alone.
    CHECK(m.update(press("x"), 1.f) == menu::Action::QuickMatch && !m.online() && m.screen() == menu::Screen::Lobby);
    CHECK(m.access() == menu::kAccessPublic && std::string(m.start_map()) == "b2");
    CHECK(m.update(press("o"), 0.016f) == menu::Action::LeaveLobby);
    // Again, and yes.
    m.update(press("x"), 0.016f);
    CHECK(m.update(press("x"), 0.016f) == menu::Action::None && m.asking() && m.ask_yes());
    CHECK(m.update(press("x"), 1.f) == menu::Action::QuickMatch && m.online());
    m.update(press("o"), 0.016f);
    // From now on it does not ask: a public lobby, a public list.
    m.update(press("x"), 0.016f);
    m.update(press("down"), 0.016f);
    m.update(press("down"), 0.016f);
    CHECK(m.mode_flyout_item() == menu::kFlyCustomMatch);
    CHECK(m.update(press("x"), 0.016f) == menu::Action::Browse && !m.asking() && m.browse_all());
    m.update(press("x"), 1.f);
    m.update(press("up"), 0.016f);
    CHECK(m.focus() == menu::kRowStart && m.access() == menu::kAccessPublic);
    CHECK(m.update(press("x"), 0.016f) == menu::Action::CreateLobby && !m.asking());
    m.update(press("o"), 0.016f);
    // LAN never asks.
    menu::Menu n;
    n.campaigns = sample();
    n.open(menu::Screen::Main);
    n.update(press("right"), 0.016f);
    n.update(press("x"), 0.016f);
    n.update(press("down"), 0.016f);
    n.update(press("down"), 0.016f);
    n.update(press("x"), 0.016f);
    CHECK(n.update(press("o"), 1.f) == menu::Action::Browse);
    CHECK(n.update(press("left"), 0.016f) == menu::Action::Browse && n.browse_access() == menu::kAccessLan);
    n.update(press("x"), 1.f);
    n.update(press("up"), 0.016f);
    n.update(press("up"), 0.016f);
    CHECK(n.focus() == menu::kRowAccess && n.access() == menu::kAccessLan);
    n.update(press("down"), 0.016f);
    CHECK(n.update(press("x"), 0.016f) == menu::Action::CreateLobby && !n.asking() && !n.online());
}

// v1.0.3: Play Online lists the open lobbies. The list changes while it is looked at, the choice doesn't.
TEST(the_open_lobbies_are_a_list_to_pick_from) {
    menu::Menu m;
    m.campaigns = sample();
    m.open(menu::Screen::Main);
    m.update(press("right"), 0.016f);
    m.update(press("x"), 0.016f);
    m.update(press("down"), 0.016f);
    m.update(press("down"), 0.016f);
    m.update(press("x"), 0.016f);
    CHECK(m.asking() && m.update(press("x"), 1.f) == menu::Action::Browse && m.online() && m.answer() == 1);
    auto game = [](const char* host, uint32_t id) {
        menu::FoundGame g;
        g.host = host;
        g.id = id;
        g.players = 1;
        return g;
    };
    m.update(press(""), 0.5f);
    CHECK(m.browse_rows() == 2 && m.browse_game() == -1);
    // The first one comes just as X is pressed for Create Lobby: that is not a choice.
    m.games.push_back(game("Zoey", 7));
    CHECK(m.update(press("x"), 0.016f) == menu::Action::None && m.screen() == menu::Screen::Browse && m.browse_game() == 0);
    m.update(press("down"), 0.016f);
    CHECK(m.focus() == m.browse_create_row());
    m.update(press("up"), 0.016f);
    CHECK(m.browse_game() == 0);
    // Others come before it: the choice stays with Zoey's.
    m.games.insert(m.games.begin(), game("Louis", 8));
    m.games.insert(m.games.begin(), game("Bill", 9));
    m.update(press(""), 0.016f);
    CHECK(m.browse_game() == 2 && m.ui_sound() == menu::UISound::None);
    m.games.erase(m.games.begin());
    CHECK(m.update(press("x"), 0.016f) == menu::Action::Join && m.games[1].host == "Zoey" && m.screen() == menu::Screen::Lobby);
    // The one that was chosen goes away under the player's thumb: X doesn't join its neighbour.
    m.open(menu::Screen::Browse);
    m.games.push_back(game("Francis", 10));
    m.update(press(""), 0.016f);
    m.update(press("down"), 0.016f);
    CHECK(m.browse_game() == 1);
    m.games.erase(m.games.begin() + 1);
    CHECK(m.update(press("x"), 0.016f) == menu::Action::None && m.browse_game() == 1);
    CHECK(m.update(press("x"), 1.f) == menu::Action::Join);
    // On a button it stays on the button.
    m.open(menu::Screen::Browse);
    m.update(press(""), 0.016f);
    m.update(press("up"), 0.016f);
    CHECK(m.focus() == m.browse_create_row() + 1);
    m.games.push_back(game("Coach", 11));
    CHECK(m.update(press("x"), 0.016f) == menu::Action::JoinByAddress);
    m.update(press("up"), 0.016f);
    m.games.clear();
    CHECK(m.update(press("x"), 0.016f) == menu::Action::LeaveLobby && m.screen() == menu::Screen::Solo && m.creating());
    // Lobbies that can't be joined say so.
    m.open(menu::Screen::Browse);
    menu::FoundGame g = game("Rochelle", 12);
    CHECK(g.open());
    g.in_game = true;  // v1.0.6 it is on: whoever comes takes a bot's place
    CHECK(g.open());
    g.in_finale = true;
    CHECK(!g.open());
    g.in_finale = false;
    g.have_map = false;
    CHECK(!g.open());
    m.games.push_back(g);
    CHECK(m.update(press("x"), 1.f) == menu::Action::None && m.notice() > 0 && m.ui_sound() == menu::UISound::Invalid);
}

// v1.0.3: the leader invites friends by name, from the lobby.
TEST(the_leader_invites_friends) {
    using Word = menu::Friend::Word;
    menu::Menu m;
    m.campaigns = sample();
    m.open_lobby();
    menu::LobbyView& v = m.lobby;
    v.state = menu::LobbyView::State::In;
    v.host = true;
    v.you = 0;
    v.access = menu::kAccessPublic;
    v.players[0].present = true;
    CHECK(menu::lobby_row_works(menu::kLobbyInvite, v));
    CHECK(std::string(menu::lobby_row_tip(menu::kLobbyInvite, v)) == "#L4D360UI_Lobby_InviteFriends_Tip");
    m.update(press("down"), 0.016f);
    m.update(press("down"), 0.016f);
    CHECK(m.focus() == menu::kLobbyInvite);
    CHECK(m.update(press("x"), 0.016f) == menu::Action::None && m.screen() == menu::Screen::Invite && m.focus() == 0);
    // A name to type; that needs the internet, so it is asked about.
    CHECK(m.update(press("x"), 0.016f) == menu::Action::None && m.asking());
    CHECK(m.update(press("x"), 1.f) == menu::Action::InviteType && m.online());
    menu::Friend f;
    f.name = "Louis_99";
    m.friends.push_back(f);
    f.name = "Zoey";
    m.friends.push_back(f);
    CHECK(m.update(press("down"), 0.016f) == menu::Action::None && m.focus() == 1);
    CHECK(m.update(press("x"), 0.016f) == menu::Action::InviteFriend && m.friend_name() == "Louis_99");
    m.friends[0].word = Word::Sent;
    m.update(press("up"), 0.016f);
    m.update(press("up"), 0.016f);
    CHECK(m.focus() == 2);
    CHECK(m.update(press("left"), 0.016f) == menu::Action::InviteForget && m.friend_name() == "Zoey");
    m.friends.pop_back();
    m.friends[0].word = Word::Here;
    CHECK(m.update(press("x"), 0.016f) == menu::Action::None && m.focus() == 1 && m.notice() > 0);  // who is here already
    CHECK(m.update(press("o"), 0.016f) == menu::Action::None && m.screen() == menu::Screen::Lobby && m.focus() == menu::kLobbyInvite);
    // With friends on the list it opens on the first of them. The lobby ends meanwhile: back there, where it says why.
    m.update(press("x"), 0.016f);
    CHECK(m.screen() == menu::Screen::Invite && m.focus() == 1);
    v.state = menu::LobbyView::State::Failed;
    m.update(press(""), 0.016f);
    CHECK(m.screen() == menu::Screen::Lobby);
    // Not when it is full, in a LAN game, or by somebody who has joined ([Data] the tips).
    v.state = menu::LobbyView::State::In;
    for (auto& p : v.players) p.present = true;
    CHECK(!menu::lobby_row_works(menu::kLobbyInvite, v));
    CHECK(m.update(press("x"), 0.016f) == menu::Action::None && m.screen() == menu::Screen::Lobby && m.notice() > 0);
    CHECK(std::string(menu::lobby_row_tip(menu::kLobbyInvite, v)) == "#L4D360UI_InGameMainMenu_InviteAFriend_Disabled_Full");
    v.players[3].present = false;
    v.access = menu::kAccessLan;
    CHECK(!menu::lobby_row_works(menu::kLobbyInvite, v));
    CHECK(std::string(menu::lobby_row_tip(menu::kLobbyInvite, v)) == "#L4D360UI_InGameMainMenu_InviteAFriend_Disabled");
    v.access = menu::kAccessPrivate;
    CHECK(menu::lobby_row_works(menu::kLobbyInvite, v));
    v.host = false;
    CHECK(!menu::lobby_row_works(menu::kLobbyInvite, v));
}

// v1.0.3: an invite is a question over whatever menu is open, and nothing else gets through meanwhile.
TEST(an_invite_is_a_question) {
    menu::Menu m;
    m.campaigns = sample();
    m.open(menu::Screen::Main);
    m.update(press("right"), 0.016f);
    auto invite = [&](uint32_t id) {
        m.invite.on = true;
        m.invite.id = id;
        m.invite.from = "Zoey";
        m.invite.map = "b2";
        m.invite.players = 1;
    };
    CHECK(!m.invited() && m.answer() == -1);
    invite(1);
    CHECK(m.invited() && !m.leaves());
    // It comes in just as X is pressed: that is no answer. It rings.
    CHECK(m.update(press("x"), 0.016f) == menu::Action::None && m.ui_sound() == menu::UISound::Accept && m.ask_yes());
    CHECK(m.update(press("x"), 0.1f) == menu::Action::None && !m.mode_flyout_open());
    CHECK(m.update(press("down"), 1.f) == menu::Action::None && !m.ask_yes());
    CHECK(m.update(press("up"), 0.016f) == menu::Action::None && m.ask_yes());
    CHECK(m.update(press("x"), 0.016f) == menu::Action::InviteJoin && !m.invited());
    // Not now, with either button; the menu behind is as it was.
    invite(2);
    m.update(press(""), 1.f);
    CHECK(m.update(press("o"), 0.016f) == menu::Action::InviteLater && m.screen() == menu::Screen::Main && m.mode() == 0);
    invite(3);
    m.update(press(""), 1.f);
    m.update(press("down"), 0.016f);
    CHECK(m.update(press("x"), 0.016f) == menu::Action::InviteLater);
    // From a game (over the pause menu) or a lobby: "Not now" is what is marked at first.
    m.open(menu::Screen::Pause);
    invite(4);
    m.update(press(""), 1.f);
    CHECK(m.leaves() && !m.ask_yes() && m.update(press("x"), 0.016f) == menu::Action::InviteLater && m.screen() == menu::Screen::Pause);
    // While the game is on there is no question (the app shows a line instead).
    m.close();
    invite(5);
    CHECK(!m.invited() && m.update(press("x"), 1.f) == menu::Action::None);
    // One that can't be joined: only "Not now".
    m.open(menu::Screen::Main);
    invite(6);
    m.invite.have_map = false;
    m.update(press(""), 1.f);
    m.update(press("up"), 0.016f);
    CHECK(!m.ask_yes() && m.update(press("x"), 0.016f) == menu::Action::InviteLater);
    // The question about the internet goes first.
    invite(7);
    m.invite.on = false;
    m.update(press("x"), 0.016f);
    m.update(press("x"), 0.016f);
    CHECK(m.asking());
    m.invite.on = true;
    CHECK(!m.invited() && m.update(press("o"), 1.f) == menu::Action::QuickMatch && m.answer() == 0);
}

// v0.67.0: the host goes to the players with right, and can send one away.
TEST(the_host_can_kick_a_player) {
    menu::Menu m;
    m.campaigns = sample();
    m.open(menu::Screen::Lobby);
    menu::LobbyView& v = m.lobby;
    v.state = menu::LobbyView::State::In;
    v.host = true;
    v.you = 0;
    v.players[0].present = true;
    v.players[0].name = "Me";
    CHECK(m.update(press("right"), 0.016f) == menu::Action::None && m.lobby_player() == -1);  // nobody there
    v.players[1].present = v.players[3].present = true;
    v.players[1].name = "One";
    v.players[3].name = "Three";
    v.players[1].character = v.players[3].character = 4;
    m.update(press("right"), 0.016f);
    CHECK(m.lobby_player() == 1 && !m.kick_open() && m.ui_sound() == menu::UISound::Focus);
    m.update(press("down"), 0.016f);
    CHECK(m.lobby_player() == 3);
    m.update(press("down"), 0.016f);
    CHECK(m.lobby_player() == 1);
    m.update(press("up"), 0.016f);
    CHECK(m.lobby_player() == 3);
    m.update(press("x"), 0.016f);
    CHECK(m.kick_open());
    CHECK(m.update(press("o"), 0.016f) == menu::Action::None && !m.kick_open() && m.lobby_player() == 3);
    m.update(press("x"), 0.016f);
    // v1.0.6 "Mute Player" is the first entry and stays with the player; "Boot Player" is the leader's, below it.
    CHECK(m.kick_items() == 2 && m.kick_item() == 0);
    CHECK(m.update(press("x"), 0.016f) == menu::Action::LobbyMute && m.mute_name() == "Three" && m.lobby_player() == 3 && !m.kick_open());
    m.update(press("x"), 0.016f);
    m.update(press("down"), 0.016f);
    CHECK(m.kick_item() == 1 && m.lobby_player() == 3);
    CHECK(m.update(press("x"), 0.016f) == menu::Action::LobbyKick && m.kick_slot() == 3 && m.lobby_player() == -1);
    v.players[3] = menu::LobbyView::Player();
    // Somebody else has taken the place meanwhile: they are not the one that was meant.
    m.update(press("right"), 0.016f);
    m.update(press("x"), 0.016f);
    CHECK(m.lobby_player() == 1 && m.kick_open());
    v.players[1].name = "Another";
    CHECK(m.update(press("x"), 0.016f) == menu::Action::None && m.lobby_player() == -1 && !m.kick_open());
    // Circle goes back to the rows first, then out of the lobby. v1.0.6 a guest can only mute, the leader too.
    m.update(press("right"), 0.016f);
    CHECK(m.update(press("o"), 0.016f) == menu::Action::None && m.lobby_player() == -1 && m.screen() == menu::Screen::Lobby);
    v.host = false;
    v.you = 1;
    m.update(press("right"), 0.016f);
    CHECK(m.lobby_player() == 0);
    m.update(press("x"), 0.016f);
    CHECK(m.kick_open() && m.kick_items() == 1);
    m.update(press("down"), 0.016f);
    CHECK(m.kick_item() == 0);
    CHECK(m.update(press("x"), 0.016f) == menu::Action::LobbyMute && m.mute_name() == "Me");
    m.update(press("o"), 0.016f);
    CHECK(m.lobby_player() == -1 && m.screen() == menu::Screen::Lobby);
    CHECK(m.update(press("o"), 0.016f) == menu::Action::LeaveLobby);
}

// v1.0.6 START VOICE CHAT: open until it is stopped, the lobby is left or the app closes it, and only while somebody can hear it.
TEST(the_lobbys_microphone_is_opened_and_closed) {
    menu::Menu m;
    m.campaigns = sample();
    m.open(menu::Screen::Lobby);
    menu::LobbyView& v = m.lobby;
    v.state = menu::LobbyView::State::In;
    v.host = true;
    m.update(press("up"), 0.016f);
    CHECK(m.focus() == menu::kLobbyVoice);
    CHECK(!menu::lobby_row_works(menu::kLobbyVoice, v) && m.update(press("x"), 0.016f) == menu::Action::None && !m.voice_open() && m.notice() > 0);
    CHECK(std::string(menu::lobby_row_tip(menu::kLobbyVoice, v)) == "#L4D360UI_Lobby_StartVoiceChat_Disabled_Tip");
    v.voice_ready = true;
    CHECK(std::string(menu::lobby_row_tip(menu::kLobbyVoice, v)) == "#L4D360UI_Lobby_StartVoiceChat_Tip");
    m.update(press("x"), 0.016f);
    CHECK(m.voice_open() && m.ui_sound() == menu::UISound::Accept);
    CHECK(std::string(menu::lobby_row_tip(menu::kLobbyVoice, v, true)) == "#L4D360UI_Lobby_StopVoiceChat_Tip");
    m.update(press("up"), 0.016f);
    CHECK(m.voice_open() && m.focus() == menu::kLobbyStart);
    m.update(press("down"), 0.016f);
    m.update(press("x"), 0.016f);
    CHECK(!m.voice_open());
    m.update(press("x"), 0.016f);
    m.close_voice();
    CHECK(!m.voice_open());
    m.update(press("x"), 0.016f);
    CHECK(m.voice_open());
    v.state = menu::LobbyView::State::Failed;
    CHECK(!m.voice_open());
    v.state = menu::LobbyView::State::In;
    CHECK(m.update(press("o"), 0.016f) == menu::Action::LeaveLobby && !m.voice_open());
    m.open(menu::Screen::Lobby);
    CHECK(!m.voice_open());
    v.voice_off = true;
    CHECK(!menu::lobby_row_works(menu::kLobbyVoice, v));
}

// v1.0.7 (a player's report: "I can hear people in the lobby but not in the game") the game begins, and the microphone stays open
// until it is stopped in the pause menu's options, voice chat is turned off or the game is left.
TEST(the_microphone_stays_open_in_the_game) {
    menu::Menu m;
    m.campaigns = sample();
    m.open(menu::Screen::Lobby);
    m.lobby.state = menu::LobbyView::State::In;
    m.lobby.host = m.lobby.voice_ready = true;
    m.update(press("up"), 0.016f);
    m.update(press("x"), 0.016f);
    CHECK(m.voice_open());
    m.close();  // the map is there
    m.lobby.in_game = true;
    CHECK(m.voice_open() && !m.active());
    m.open(menu::Screen::Pause);
    CHECK(m.voice_open());
    while (m.focus() != menu::kRowPauseOptions) m.update(press("down"), 0.016f);
    m.update(press("x"), 0.016f);
    m.update(press("up"), 0.016f);
    CHECK(m.option() == menu::Menu::kOptMicrophone);
    m.update(press("x"), 0.016f);
    CHECK(!m.voice_open() && m.ui_sound() == menu::UISound::Accept);
    m.update(press("x"), 0.016f);
    CHECK(m.voice_open());  // it can be opened here too: who came into a running game never saw the lobby
    m.update(press("up"), 0.016f);
    m.update(press("x"), 0.016f);
    CHECK(!m.voice_on() && !m.voice_open());
    m.update(press("x"), 0.016f);
    CHECK(m.voice_on() && m.voice_open());
    m.update(press("o"), 0.016f);
    while (m.focus() != menu::kRowExit) m.update(press("down"), 0.016f);
    CHECK(m.update(press("x"), 0.016f) == menu::Action::ExitToMain && !m.voice_open());
    m.open(menu::Screen::Lobby);
    CHECK(!m.voice_open());  // the next lobby begins with it closed
}

// v1.0.0 the leader changes the lobby's settings and who may join. A guest does not, nor anybody a LAN game's access.
TEST(the_leader_edits_the_lobby) {
    menu::Menu m;
    m.campaigns = sample();
    m.campaigns[1].chapters[0].available = true;
    m.open(menu::Screen::Main);
    m.update(press("right"), 0.016f);  // Campaign
    m.update(press("x"), 0.016f);
    m.update(press("down"), 0.016f);
    m.update(press("down"), 0.016f);
    m.update(press("x"), 0.016f);  // Play Online: v1.0.3 the list first, only of this Wi-Fi
    CHECK(m.asking() && m.update(press("o"), 1.f) == menu::Action::Browse && !m.online());
    m.update(press("x"), 1.f);
    CHECK(m.creating() && !m.editing());
    for (int i = 0; i < 4; ++i) m.update(press("down"), 0.016f);
    CHECK(m.update(press("x"), 0.016f) == menu::Action::CreateLobby && !m.asking() && !m.online());  // (asked once is enough)
    CHECK(std::string(m.start_map()) == "b1" && m.difficulty() == 1);
    menu::LobbyView& v = m.lobby;
    v.state = menu::LobbyView::State::In;
    v.host = true;
    v.you = 0;
    v.access = m.access();
    v.players[0].present = true;
    // EDIT GAME SETTINGS: mission, chapter, difficulty, BACK.
    CHECK(m.focus() == menu::kLobbySettings);
    CHECK(m.update(press("x"), 0.016f) == menu::Action::None && m.editing() && m.screen() == menu::Screen::Solo && m.focus() == menu::kRowMission);
    m.update(press("down"), 0.016f);
    m.update(press("right"), 0.016f);
    CHECK(m.focus() == menu::kRowChapter && std::string(m.start_map()) == "b2");
    m.update(press("down"), 0.016f);
    m.update(press("right"), 0.016f);
    CHECK(m.focus() == menu::kRowDifficulty && m.difficulty() == 2);
    m.update(press("down"), 0.016f);
    CHECK(m.focus() == menu::kRowStart);
    CHECK(m.update(press("x"), 0.016f) == menu::Action::LobbySettings && m.screen() == menu::Screen::Lobby && !m.editing());
    CHECK(std::string(m.start_map()) == "b2" && m.difficulty() == 2 && m.focus() == menu::kLobbySettings);
    // Nothing changed: nothing to tell.
    m.update(press("x"), 0.016f);
    CHECK(m.editing() && m.update(press("o"), 0.016f) == menu::Action::None && m.screen() == menu::Screen::Lobby);
    // A chapter that is not on the card is refused; left all the same, the lobby keeps what it had.
    m.campaigns[1].chapters[0].available = false;
    m.update(press("x"), 0.016f);
    m.update(press("down"), 0.016f);
    m.update(press("left"), 0.016f);
    CHECK(std::string(m.start_map()) == "b1");
    m.update(press("down"), 0.016f);
    m.update(press("down"), 0.016f);
    CHECK(m.update(press("x"), 0.016f) == menu::Action::None && m.editing() && m.notice() > 0);
    CHECK(m.update(press("o"), 0.016f) == menu::Action::None && m.screen() == menu::Screen::Lobby && std::string(m.start_map()) == "b2");
    // PERMISSIONS: private and public.
    for (int i = 0; i < 3; ++i) m.update(press("down"), 0.016f);
    CHECK(m.focus() == menu::kLobbyAccess);
    m.update(press("x"), 0.016f);
    CHECK(m.flyout() == menu::kRowAccess && m.flyout_item() == 1);
    m.update(press("up"), 0.016f);
    CHECK(m.update(press("x"), 0.016f) == menu::Action::LobbyAccess && m.access() == menu::kAccessPrivate && m.flyout() == -1);
    v.access = m.access();
    m.update(press("x"), 0.016f);
    CHECK(m.flyout_item() == 0 && m.update(press("x"), 0.016f) == menu::Action::None && m.flyout() == -1);  // as it is
    m.update(press("x"), 0.016f);
    m.update(press("down"), 0.016f);
    CHECK(m.update(press("x"), 0.016f) == menu::Action::None && m.asking());  // public again: online?
    CHECK(m.update(press("x"), 1.f) == menu::Action::LobbyAccess && m.online() && m.access() == menu::kAccessPublic);
    v.access = menu::kAccessLan;
    m.update(press("x"), 0.016f);
    CHECK(m.flyout() == -1 && m.notice() > 0);
    CHECK(std::string(menu::lobby_row_tip(menu::kLobbyAccess, v)) == "#L4D360UI_Lobby_Change_GameAccess_Disabled_Syslink_Tip");
    v.access = menu::kAccessPublic;
    v.host = false;
    m.update(press("x"), 0.016f);
    CHECK(m.flyout() == -1);
    for (int i = 0; i < 3; ++i) m.update(press("up"), 0.016f);
    CHECK(m.focus() == menu::kLobbySettings && m.update(press("x"), 0.016f) == menu::Action::None && !m.editing() && m.notice() > 0);
    CHECK(std::string(menu::lobby_row_tip(menu::kLobbySettings, v)) == "#L4D360UI_Lobby_Change_GameSettings_DisabledTip");
}

TEST(game_settings_pick_and_start_a_converted_chapter) {
    menu::Menu m;
    m.campaigns = sample();
    m.open(menu::Screen::Main);
    m.update(press("x"), 0.016f);
    CHECK(m.screen() == menu::Screen::Solo && m.focus() == menu::kRowMission);
    // Difficulty and Character are placeholders: they can be picked and are kept.
    m.update(press("down"), 0.016f);
    m.update(press("down"), 0.016f);
    CHECK(m.focus() == menu::kRowDifficulty && m.difficulty() == 1);
    m.update(press("x"), 0.016f);
    CHECK(m.flyout() == menu::kRowDifficulty && m.flyout_item() == 1);
    m.update(press("down"), 0.016f);
    m.update(press("down"), 0.016f);
    m.update(press("x"), 0.016f);
    CHECK(m.flyout() < 0 && m.difficulty() == 3);
    m.update(press("down"), 0.016f);
    m.update(press("right"), 0.016f);
    m.update(press("right"), 0.016f);
    CHECK(m.character() == 2);
    // A chapter that is not converted cannot start.
    m.update(press("up"), 0.016f);
    m.update(press("up"), 0.016f);
    CHECK(m.focus() == menu::kRowChapter);
    m.update(press("x"), 0.016f);
    m.update(press("up"), 0.016f);
    m.update(press("x"), 0.016f);
    CHECK(m.chapter() == 0);
    m.update(press("down"), 0.016f);
    m.update(press("down"), 0.016f);
    m.update(press("down"), 0.016f);
    CHECK(m.focus() == menu::kRowStart);
    CHECK(m.update(press("x"), 0.016f) == menu::Action::None && m.notice() > 0);
    // The converted one starts.
    m.update(press("up"), 0.016f);
    m.update(press("up"), 0.016f);
    m.update(press("up"), 0.016f);
    m.update(press("right"), 0.016f);
    CHECK(m.chapter() == 1);
    m.update(press("down"), 0.016f);
    m.update(press("down"), 0.016f);
    m.update(press("down"), 0.016f);
    CHECK(m.update(press("x"), 0.016f) == menu::Action::StartMap);
    CHECK(!strcmp(m.start_map(), "b2") && !m.active());
    // The choices stay for next time.
    CHECK(m.difficulty() == 3 && m.character() == 2);
}

TEST(pause_resumes_and_exits_to_the_main_menu) {
    menu::Menu m;
    m.open(menu::Screen::Pause);
    CHECK(m.update(press("start"), 0.016f) == menu::Action::Resume && !m.active());
    m.open(menu::Screen::Pause);
    CHECK(m.update(press("o"), 0.016f) == menu::Action::Resume);
    m.open(menu::Screen::Pause);
    m.update(press("down"), 0.016f);
    CHECK(m.focus() == menu::kRowPauseInvite);
    m.update(press("x"), 0.016f);
    CHECK(m.screen() == menu::Screen::Pause && m.notice() > 0 && !m.pause_row_works(menu::kRowPauseInvite));  // alone: nobody can be invited
    m.update(press("down"), 0.016f);
    m.update(press("x"), 0.016f);
    CHECK(m.active() && m.notice() > 0);  // Achievements: coming soon
    m.update(press("down"), 0.016f);
    m.update(press("down"), 0.016f);
    CHECK(m.focus() == menu::kRowExit);
    CHECK(m.update(press("x"), 0.016f) == menu::Action::ExitToMain);
    CHECK(m.screen() == menu::Screen::Main);
}

// v1.0.6: friends can be invited while the game is on; that leads back to the pause menu, not to a lobby.
TEST(friends_are_invited_from_the_pause_menu) {
    menu::Menu m;
    menu::LobbyView& v = m.lobby;
    v.state = menu::LobbyView::State::In;
    v.host = v.in_game = true;
    v.you = 0;
    v.access = menu::kAccessPublic;
    v.players[0].present = true;
    // The lobby's own rows are not for a game that is on; the invites are.
    CHECK(menu::lobby_row_works(menu::kLobbyInvite, v) && !menu::lobby_row_works(menu::kLobbySettings, v) && !menu::lobby_row_works(menu::kLobbyCharacter, v) &&
          !menu::lobby_row_works(menu::kLobbyStart, v));
    m.open(menu::Screen::Pause);
    CHECK(m.paused() && m.leaves());
    m.update(press("down"), 0.016f);
    CHECK(m.pause_row_works(menu::kRowPauseInvite));
    CHECK(m.update(press("x"), 0.016f) == menu::Action::None && m.screen() == menu::Screen::Invite && m.focus() == 0 && m.paused());
    CHECK(m.update(press("x"), 0.016f) == menu::Action::None && m.asking());  // that needs the internet
    CHECK(m.update(press("x"), 1.f) == menu::Action::InviteType && m.online());
    CHECK(m.update(press("o"), 0.016f) == menu::Action::None && m.screen() == menu::Screen::Pause && m.focus() == menu::kRowPauseInvite);
    // The game ends for this player meanwhile: back too.
    m.update(press("x"), 0.016f);
    CHECK(m.screen() == menu::Screen::Invite);
    v.state = menu::LobbyView::State::Failed;
    m.update(press(""), 0.016f);
    CHECK(m.screen() == menu::Screen::Pause && !m.pause_row_works(menu::kRowPauseInvite));
    // Who has joined, a full game, a LAN game: not.
    v.state = menu::LobbyView::State::In;
    v.host = false;
    CHECK(!m.pause_row_works(menu::kRowPauseInvite));
    v.host = true;
    v.access = menu::kAccessLan;
    CHECK(!m.pause_row_works(menu::kRowPauseInvite));
    v.access = menu::kAccessPrivate;
    CHECK(m.pause_row_works(menu::kRowPauseInvite));
    for (auto& p : v.players) p.present = true;
    CHECK(!m.pause_row_works(menu::kRowPauseInvite));
    CHECK(m.update(press("x"), 0.016f) == menu::Action::None && m.screen() == menu::Screen::Pause && m.notice() > 0);
}

TEST_MAIN()
