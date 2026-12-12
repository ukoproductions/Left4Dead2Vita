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
    m.update(press("x"), 0.016f);  // a mode that is not done: the notice
    CHECK(m.ui_sound() == menu::UISound::Invalid);
    m.update(press("left"), 0.016f);
    m.update(press("x"), 0.016f);
    CHECK(m.ui_sound() == menu::UISound::Accept && m.screen() == menu::Screen::Solo);
    m.update(press("o"), 0.016f);
    CHECK(m.ui_sound() == menu::UISound::Back && m.screen() == menu::Screen::Main);
    m.update(press("o"), 0.016f);  // nothing to go back to: silent
    CHECK(m.ui_sound() == menu::UISound::None);
    CHECK(std::string(menu::ui_sound_wave(menu::UISound::Focus)) == "UI/menu_focus.wav");
}

TEST(main_menu_opens_single_player_and_the_rest_are_coming_soon) {
    menu::Menu m;
    m.campaigns = sample();
    m.open(menu::Screen::Main);
    CHECK(m.mode() == menu::kSinglePlayerMode && m.focus() == menu::kRowModes);
    // Another mode: X shows the notice and stays.
    CHECK(m.update(press("right"), 0.016f) == menu::Action::None);
    CHECK(m.mode() == 0);
    m.update(press("x"), 0.016f);
    CHECK(m.screen() == menu::Screen::Main && m.notice() > 0);
    // Back to Single Player and in.
    m.update(press("left"), 0.016f);
    m.update(press("x"), 0.016f);
    CHECK(m.screen() == menu::Screen::Solo);
    // The settings open on the first campaign with a converted chapter, at that chapter.
    CHECK(m.campaign() == 1 && m.chapter() == 1);
    // O goes back to the main menu; Options says coming soon; Quit quits.
    m.update(press("o"), 0.016f);
    CHECK(m.screen() == menu::Screen::Main);
    m.update(press("down"), 0.016f);
    m.update(press("down"), 0.016f);
    CHECK(m.focus() == menu::kRowOptions);
    m.update(press("x"), 0.016f);
    CHECK(m.notice() > 0 && m.screen() == menu::Screen::Main);
    m.update(press("up"), 0.016f);
    m.update(press("up"), 0.016f);
    m.update(press("up"), 0.016f);  // wraps to Quit
    CHECK(m.focus() == menu::kRowQuit);
    CHECK(m.update(press("x"), 0.016f) == menu::Action::Quit);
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
    m.update(press("x"), 0.016f);
    CHECK(m.active() && m.notice() > 0);  // Achievements: coming soon
    m.update(press("down"), 0.016f);
    m.update(press("down"), 0.016f);
    CHECK(m.focus() == menu::kRowExit);
    CHECK(m.update(press("x"), 0.016f) == menu::Action::ExitToMain);
    CHECK(m.screen() == menu::Screen::Main);
}

TEST_MAIN()
