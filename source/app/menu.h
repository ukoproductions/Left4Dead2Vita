// The front end: the main menu, the single player game settings and the pause menu, after the
// game's own 360 UI ([Data] resource/ui/l4d360ui/mainmenu.res, gamesettings.res,
// ingamemainmenu.res, dropdowndifficulty.res, dropdowncharacters.res; strings from
// resource/l4d360ui_english.txt; campaigns from missions/campaign*.txt via hudconv).
//
// This half is the menus' state and navigation only (no drawing), so it is tested on the host;
// menu_draw.cpp draws it.
//
// Scope [Ours, by request]: Single Player, Campaign and Realism start a game (v0.56.0: the
// last two when the converted data has the game's mode table). The other game modes and the
// Achievements / Options / Add-ons / Extras buttons say "Coming soon". The Difficulty and
// Character choices are used by the game (v0.56.0 difficulty, v0.51 character).
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <string>
#include <utility>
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
    // v0.59.0: the PC build's text ($WIN32) where it differs: the LAN wording ("LAN Game", not
    // the 360's "System Link Game"), by the user's choice.
    const char* get_pc(const char* token) const;
    size_t size() const { return map_.size(); }

private:
    std::unordered_map<std::string, std::string> map_;  // lower-case token -> UTF-8 text
    std::unordered_map<std::string, std::string> pc_;   // the same, as the PC build reads them
    mutable std::string miss_;
};

// True if a "[...]" condition (without the brackets) holds on the Vita (see Strings).
bool condition_holds(const char* cond);
bool condition_holds_pc(const char* cond);  // v0.59.0: as the PC build ($WIN32)

struct Chapter {
    std::string map, name, image;  // name: string token; image: under materials/vgui/
    bool available = false;        // its .vmap is on the memory card
    std::string variants;          // v0.51.1 [Data] "Tank=hulk_l4d1,Witch=witch_bride" (missions *Variant)
};
struct Campaign {
    std::string title, image;
    // v0.51.3 [Data] the mission's "poster": posterImage and posterImage_widescreen (textures
    // under materials/) and "fullscreen".
    std::string poster, poster_wide;
    bool poster_fullscreen = false;
    // v0.51.5 [Data] poster "character_order" (empty: the set's own order).
    std::string character_order;
    // v0.60.0 [Data] the mission's "OuttroImage" (the stats crawl's title; its texture).
    std::string outtro_image;
    std::string melee;  // v0.62.8 [Data] "meleeweapons" ("fireaxe;crowbar;...")
    // v0.57.1 [Data] the mission's other "modes" lists (versus, survival, scavenge, a mutation's
    // own), and its coop list; `chapters` holds the list of the mode being set up.
    std::vector<std::pair<std::string, std::vector<Chapter>>> mode_lists;
    std::vector<Chapter> coop_chapters;
    bool has_list(const std::string& mode) const;
    const std::vector<Chapter>* list(const std::string& mode) const;
    int survivor_set = 2;  // v0.45: [Data] missions "survivor_set": 1 the L4D1 four, 2 the L4D2 four
    std::vector<Chapter> chapters;
    bool available() const;
};
// hudconv's resource/menu_missions.txt.
std::vector<Campaign> parse_missions(const char* text, size_t size);
// v0.51.3: its "default_poster" line (loadingposterdefault.res), or empty.
std::string parse_default_poster(const char* text, size_t size);

// [Data] mainmenu.res BtnGameModes, in its order. Single Player is the entry the update's file
// comments out (BtnPlaySolo, vgui/menu_mode_singleplayer, "SoloPlay").
struct Mode {
    const char* name;   // caps name under its picture
    const char* image;  // under materials/
    const char* title;  // the title row
    const char* hint;   // shown beside the title
    bool works;
    // v0.56.0: the game mode it starts (mp_gamemode, [Data] scripts/gamemodes.txt) and its game
    // settings screen's title ([Data] l4d360ui_english.txt L4D360UI_GameSettings_MP_<mode>;
    // Single Player keeps L4D360UI_GameSettings_Solo). Null for modes that don't start yet.
    const char* gamemode;
    const char* settings_title;
};
constexpr int kModeCount = 9;
extern const Mode kModes[kModeCount];
constexpr int kSinglePlayerMode = kModeCount - 1;
constexpr int kChallengeMode = 1;  // v0.57.1: Mutation, its mode chosen from Menu::mutations

// v0.57.1 [Data] a mutation of gamemodes.txt (not "hidden"): its mp_gamemode name and base.
struct Mutation {
    std::string name, base;
};

// [Data] dropdowndifficulty.res and dropdowncharacters.res.
constexpr int kDifficultyCount = 4;
extern const char* const kDifficulties[kDifficultyCount];  // tokens, Easy .. Impossible ("Expert")
extern const char* const kDifficultyTips[kDifficultyCount];
constexpr int kCharacterCount = 5;
extern const char* const kCharacters[kCharacterCount];  // tokens: Nick, Rochelle, Coach, Ellis, Random
extern const char* const kCharacterPortraits[kCharacterCount];  // vgui/s_panel_*, "" for Random
extern const char* const kCharactersL4D1[kCharacterCount];       // v0.46: Bill, Zoey, Louis, Francis, Random
extern const char* const kCharacterPortraitsL4D1[kCharacterCount];

// v0.59.0: Browse is the found games list ([Data] FoundGames.res), Lobby the game lobby
// ([Data] gamelobby.res).
enum class Screen { None, Main, Solo, Pause, Browse, Lobby };
enum class Action {
    None, StartMap, Resume, ExitToMain, Quit,
    // v0.59.0 multiplayer: the app acts on these.
    CreateLobby,    // Custom Match's settings: host a game (access(): LAN or Public)
    Browse,         // look for games (browse_access() says where); also when that changes
    Join,           // join games[browse_game()]
    JoinByAddress,  // ask for an address (the Vita's text dialog), then join it
    LobbyChanged,   // the player changed their character or ready flag
    LobbyStart,     // the host starts the game
    LeaveLobby,     // leave (or close) the lobby; the menu is back on the main menu
};
// v0.51.6 [SDK] the menu's interface sounds (Alien Swarm's CBaseModPanel::PlayUISound, the
// same L4D360UI code; [Bin] gameui.dll holds these wave names): focus moved, accepted, back,
// refused.
enum class UISound { None, Focus, Accept, Back, Invalid };
const char* ui_sound_wave(UISound s);  // "UI/menu_focus.wav" ...; nullptr for None

struct Input {
    bool up = false, down = false, left = false, right = false;
    bool confirm = false, back = false, start = false;  // CROSS, CIRCLE, START
};

// Main menu rows: the game modes carousel, then the buttons ([Data] mainmenu.res; the
// Change Gamers and blog rows are hidden there).
enum MainRow { kRowModes, kRowAchievements, kRowOptions, kRowAddons, kRowExtras, kRowQuit, kMainRows };
// Game settings rows ([Data] gamesettings.res).
enum SoloRow { kRowMission, kRowChapter, kRowDifficulty, kRowCharacter, kRowStart, kSoloRows };
constexpr int kRowMutation = kSoloRows;  // v0.57.1: Mutation's settings only, above Mission
constexpr int kRowAccess = kSoloRows + 1;  // v0.59.0: Custom Match's settings only, above Create Lobby

// v0.59.0 [Data] CampaignFlyout.res (and each mode's flyout): X on a mode opens these.
enum ModeFlyoutItem { kFlyQuickMatch, kFlySinglePlayer, kFlyCustomMatch, kFlyFriends, kFlyItems };
extern const char* const kModeFlyoutLabels[kFlyItems];
extern const char* const kModeFlyoutTips[kFlyItems];
// [Ours] Quick Match needs a matchmaking service; there is none yet.
inline bool mode_flyout_item_works(int i) { return i != kFlyQuickMatch; }

// v0.59.0 [Data] DropDownGameAccess.res: of its choices, the local network one (System Link on
// the 360, "LAN Game" on the PC: the PC's words, by the user's choice) is ad hoc, and Public is
// Direct IP. Invite Only and Friends Only need a service and are left out.
enum Access { kAccessLan, kAccessPublic, kAccessCount };
extern const char* const kAccessLabels[kAccessCount];
extern const char* const kAccessTips[kAccessCount];

// v0.59.0: a game the app found (its host's PSN name, never its address).
struct FoundGame {
    std::string host, mode, map;
    int players = 0, max_players = 4, difficulty = 1;
    bool in_game = false, compatible = true;
};
// v0.59.0: the lobby as the app sees it (names are PSN names).
struct LobbyView {
    enum class State { Joining, Failed, In } state = State::Joining;
    std::string failure;  // why joining failed or the lobby ended
    bool host = false;
    int you = -1;  // your slot
    struct Player {
        bool present = false;
        std::string name;
        int character = 4;
        bool ready = false;
    } players[4];
    std::string mode, map, share;  // share: what the host tells friends (Public games), else empty
    int difficulty = 1, access = kAccessLan;
    // v0.62.8 survivor `c` is another player's (Random, 4, never is).
    bool taken(int c) const {
        if (c >= 4) return false;
        for (int i = 0; i < 4; ++i)
            if (i != you && players[i].present && players[i].character == c) return true;
        return false;
    }
};
// v0.59.2 Lobby rows ([Data] gamelobby.res $X360: BtnChangeGameSettings, DrpCharacter,
// DrpInviteFriends, DrpGameAccess, BtnStartGame; Circle leaves, as the 360 has no Leave row). A
// joined player's start row is the game's BtnRequestStart, kept as our Ready toggle [Ours].
enum LobbyRow { kLobbySettings, kLobbyCharacter, kLobbyInvite, kLobbyAccess, kLobbyStart, kLobbyRows };
// [Ours] the lobby rows that work: changing settings, inviting and permissions need what the
// Vita build does not have yet (a lobby's settings are fixed when it is made; no invite service).
inline bool lobby_row_works(int row) { return row == kLobbyCharacter || row == kLobbyStart; }

// Pause rows ([Data] ingamemainmenu.res; the vote, invite, leaderboard and idle rows are for
// games with other players and are left out offline).
enum PauseRow { kRowReturn, kRowPauseAchievements, kRowPauseOptions, kRowExit, kPauseRows };

class Menu {
public:
    std::vector<Campaign> campaigns;
    std::vector<Mutation> mutations;  // v0.57.1: Mutation's choices (the app fills it)
    std::vector<FoundGame> games;     // v0.59.0: the found games (the app fills it)
    LobbyView lobby;                  // v0.59.0: the lobby (the app fills it)

    void open(Screen s);
    Screen screen() const { return screen_; }
    bool active() const { return screen_ != Screen::None; }
    void close() { screen_ = Screen::None; }  // v0.61.0 a game the lobby started is on
    // One frame of input. On Action::StartMap, start_map() names the chapter.
    Action update(const Input& in, float dt);
    // The interface sound the last update() asks for.
    UISound ui_sound() const { return ui_sound_; }
    const char* start_map() const;

    // State, for drawing.
    int focus() const { return focus_; }
    int mode() const { return mode_; }
    // v0.56.0: whether mode i starts a game: it works and the mode table has its game mode
    // (set_mode_available; Single Player and Campaign need no table, as before).
    bool mode_works(int i) const {
        return i >= 0 && i < kModeCount && kModes[i].works && available_[i] && (i != kChallengeMode || !mutations.empty());
    }
    void set_mode_available(int i, bool on) { if (i >= 0 && i < kModeCount) available_[i] = on; }
    // v0.57.1: Mutation's is the chosen mutation.
    const char* game_mode() const;
    int mutation() const { return mutation_; }
    // v0.57.1: mode i's base mode ([Data] gamemodes.txt "base"; the app sets it).
    void set_mode_base(int i, const std::string& base) { if (i >= 0 && i < kModeCount) base_[i] = base; }
    const std::string& mode_base(int i) const { return base_[i]; }
    // v0.57.1: each campaign's chapters become the mode's own list (the missions' "modes"
    // section of the mode, else of its base; realism plays coop's). Call after a mode change.
    void use_mode_list();
    std::string list_name() const;
    int campaign() const { return campaign_; }
    int chapter() const { return chapter_; }
    int difficulty() const { return difficulty_; }
    void set_difficulty(int d) { difficulty_ = d < 0 ? 0 : d > 3 ? 3 : d; }  // v0.61.0 the host's, on a client
    int character() const { return character_; }
    // v0.46: the character list's name token and portrait for the selected campaign's
    // [Data] "survivor_set" (1: Bill, Zoey, Louis, Francis in Nick's .. Ellis's places).
    const char* character_token(int i) const;
    const char* character_portrait(int i) const;
    // The dropdown open on the game settings screen (-1: none) and its highlighted item.
    int flyout() const { return flyout_; }
    int flyout_item() const { return fly_item_; }
    int flyout_count(int row) const;
    // v0.59.0 multiplayer state.
    bool mode_flyout_open() const { return mode_fly_; }
    int mode_flyout_item() const { return mode_fly_item_; }
    bool creating() const { return create_; }  // the settings screen is Custom Match's
    int access() const { return access_; }
    int browse_access() const { return browse_access_; }
    int browse_game() const { return focus_ < static_cast<int>(games.size()) ? focus_ : -1; }
    // v0.59.2: the games, then [Data] FoundGames.res DrpCreateGame ("Create New <mode> Lobby"),
    // then (Public) Join by address [Ours].
    int browse_create_row() const { return static_cast<int>(games.size()); }
    int browse_rows() const { return static_cast<int>(games.size()) + 1 + (browse_access_ == kAccessPublic ? 1 : 0); }
    bool ready() const { return ready_; }
    // The lobby was opened by the app (hosting, or joining a game it was asked to).
    void open_lobby() { open(Screen::Lobby); }
    // The notice for the focused row (what was asked for can't be done now).
    void notify() { notice_ = 2.f; }
    // A short-lived notice ("Coming soon") for the focused row, seconds left.
    float notice() const { return notice_; }
    // Whether a main or pause row is one of the placeholders.
    static bool main_row_works(int row) { return row == kRowModes || row == kRowQuit; }
    static bool pause_row_works(int row) { return row == kRowReturn || row == kRowExit; }

private:
    void pick_first_available_chapter();
    Action update_inner(const Input& in, float dt);
    UISound ui_sound_ = UISound::None;
    Screen screen_ = Screen::None;
    int focus_ = 0;
    int mode_ = kSinglePlayerMode;
    int campaign_ = 0, chapter_ = 0;
    int difficulty_ = 1;  // [Data] dropdowndifficulty.res InitialFocus BtnNormal
    int character_ = 0;
    int flyout_ = -1, fly_item_ = 0;
    float notice_ = 0;
    bool available_[kModeCount] = {true, true, true, true, true, true, true, true, true};
    std::string base_[kModeCount];
    int mutation_ = 0;
    std::string list_ = "coop";
    bool mode_fly_ = false;
    int mode_fly_item_ = kFlySinglePlayer;
    bool create_ = false;
    int access_ = kAccessLan, browse_access_ = kAccessLan;
    bool ready_ = false;
};

}  // namespace menu
