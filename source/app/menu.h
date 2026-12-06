// The front end: the main menu, the single player game settings and the pause menu, after the
// game's own 360 UI ([Data] resource/ui/l4d360ui/mainmenu.res, gamesettings.res,
// ingamemainmenu.res, dropdowndifficulty.res, dropdowncharacters.res; strings from
// resource/l4d360ui_english.txt; campaigns from missions/campaign*.txt via hudconv).
//
// This half is the menus' state and navigation only (no drawing), so it is tested on the host;
// menu_draw.cpp draws it.
//
// Scope [Ours, by request]: only Single Player starts a game. The other game modes and the
// Achievements / Options / Add-ons / Extras buttons say "Coming soon". The Difficulty and
// Character choices are placeholders: they can be picked and are kept, but nothing uses them yet.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <string>
#include <unordered_map>
#include <vector>

namespace menu {

// Localised strings: a "lang { Tokens { "key" "text" [cond] } }" file (UTF-16LE as shipped, or
// UTF-8). Conditions are evaluated for the Vita as the 360 build's: $X360 and $ENGLISH true,
// everything else ($WIN32, $DEMO, other languages, $X360GUEST, ...) false. For a repeated key
// the last entry whose condition holds wins.
class Strings {
public:
    bool load(const uint8_t* data, size_t size);
    // "#Token" (or "Token") -> its text; unknown tokens come back as given (without '#').
    const char* get(const char* token) const;
    size_t size() const { return map_.size(); }

private:
    std::unordered_map<std::string, std::string> map_;  // lower-case token -> UTF-8 text
    mutable std::string miss_;
};

// True if a "[...]" condition (without the brackets) holds on the Vita (see Strings).
bool condition_holds(const char* cond);

struct Chapter {
    std::string map, name, image;  // name: string token; image: under materials/vgui/
    bool available = false;        // its .vmap is on the memory card
};
struct Campaign {
    std::string title, image;
    std::vector<Chapter> chapters;
    bool available() const;
};
// hudconv's resource/menu_missions.txt.
std::vector<Campaign> parse_missions(const char* text, size_t size);

// [Data] mainmenu.res BtnGameModes, in its order. Single Player is the entry the update's file
// comments out (BtnPlaySolo, vgui/menu_mode_singleplayer, "SoloPlay").
struct Mode {
    const char* name;   // caps name under its picture
    const char* image;  // under materials/
    const char* title;  // the title row
    const char* hint;   // shown beside the title
    bool works;
};
constexpr int kModeCount = 9;
extern const Mode kModes[kModeCount];
constexpr int kSinglePlayerMode = kModeCount - 1;

// [Data] dropdowndifficulty.res and dropdowncharacters.res.
constexpr int kDifficultyCount = 4;
extern const char* const kDifficulties[kDifficultyCount];  // tokens, Easy .. Impossible ("Expert")
extern const char* const kDifficultyTips[kDifficultyCount];
constexpr int kCharacterCount = 5;
extern const char* const kCharacters[kCharacterCount];  // tokens: Nick, Rochelle, Coach, Ellis, Random
extern const char* const kCharacterPortraits[kCharacterCount];  // vgui/s_panel_*, "" for Random

enum class Screen { None, Main, Solo, Pause };
enum class Action { None, StartMap, Resume, ExitToMain, Quit };

struct Input {
    bool up = false, down = false, left = false, right = false;
    bool confirm = false, back = false, start = false;  // CROSS, CIRCLE, START
};

// Main menu rows: the game modes carousel, then the buttons ([Data] mainmenu.res; the
// Change Gamers and blog rows are hidden there).
enum MainRow { kRowModes, kRowAchievements, kRowOptions, kRowAddons, kRowExtras, kRowQuit, kMainRows };
// Game settings rows ([Data] gamesettings.res).
enum SoloRow { kRowMission, kRowChapter, kRowDifficulty, kRowCharacter, kRowStart, kSoloRows };
// Pause rows ([Data] ingamemainmenu.res; the vote, invite, leaderboard and idle rows are for
// games with other players and are left out offline).
enum PauseRow { kRowReturn, kRowPauseAchievements, kRowPauseOptions, kRowExit, kPauseRows };

class Menu {
public:
    std::vector<Campaign> campaigns;

    void open(Screen s);
    Screen screen() const { return screen_; }
    bool active() const { return screen_ != Screen::None; }
    // One frame of input. On Action::StartMap, start_map() names the chapter.
    Action update(const Input& in, float dt);
    const char* start_map() const;

    // State, for drawing.
    int focus() const { return focus_; }
    int mode() const { return mode_; }
    int campaign() const { return campaign_; }
    int chapter() const { return chapter_; }
    int difficulty() const { return difficulty_; }
    int character() const { return character_; }
    // The dropdown open on the game settings screen (-1: none) and its highlighted item.
    int flyout() const { return flyout_; }
    int flyout_item() const { return fly_item_; }
    int flyout_count(int row) const;
    // A short-lived notice ("Coming soon") for the focused row, seconds left.
    float notice() const { return notice_; }
    // Whether a main or pause row is one of the placeholders.
    static bool main_row_works(int row) { return row == kRowModes || row == kRowQuit; }
    static bool pause_row_works(int row) { return row == kRowReturn || row == kRowExit; }

private:
    void pick_first_available_chapter();
    Screen screen_ = Screen::None;
    int focus_ = 0;
    int mode_ = kSinglePlayerMode;
    int campaign_ = 0, chapter_ = 0;
    int difficulty_ = 1;  // [Data] dropdowndifficulty.res InitialFocus BtnNormal
    int character_ = 0;
    int flyout_ = -1, fly_item_ = 0;
    float notice_ = 0;
};

}  // namespace menu
