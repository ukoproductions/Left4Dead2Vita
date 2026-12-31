// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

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
    int versus_points = 0;         // v1.1.0 [Data] VersusCompletionScore; 0: not known (data from before 1.1.0)
    float boss[5] = {-1, -1, -1, -1, -1};  // [Data] versus_boss_spawning: from, to, Tank's and Witch's chance, both near each other; -1: the convar's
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
    bool sides = false;  // v1.1.0 [Data] "playercontrolledzombies": players play the infected too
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
constexpr int kAnyCharacter = 4;       // Random
constexpr int kInfectedCharacter = 5;  // v1.1.0 [Data] dropdownversuscharacters.res: Infected, before Random; in modes with two teams
constexpr int kRoundLimits[3] = {1, 3, 5};  // v1.1.0 [Data] dropdownroundlimit.res: Scavenge's

// v0.59.0: Browse is the found games list ([Data] FoundGames.res), Lobby the game lobby
// ([Data] gamelobby.res).
enum class Screen { None, Main, Solo, Pause, Browse, Lobby, Invite };  // Invite: v1.0.3 [Data] InviteFriends.res
enum class Action {
    None, StartMap, Resume, ExitToMain, Quit,
    // v0.59.0 multiplayer: the app acts on these.
    QuickMatch,     // v0.67.0 look for a public game of this mode and join it, or host one
    LobbyKick,      // v0.67.0 the host sends a player away (kick_slot())
    CreateLobby,    // Custom Match's settings: host a game (access(): LAN or Public)
    Browse,         // look for games (browse_access() says where); also when that changes
    Join,           // join games[browse_game()]
    JoinByAddress,  // ask for an address (the Vita's text dialog), then join it
    LobbyChanged,   // the player changed their character or ready flag
    LobbyStart,     // the host starts the game
    LobbySettings,  // v1.0.0 the host changed the lobby's mission, chapter or difficulty (start_map(), difficulty())
    LobbyAccess,    // v1.0.0 the host changed who may join (access())
    LeaveLobby,     // leave (or close) the lobby; the menu is back on the main menu
    // v1.0.3 invites by PSN name.
    InviteType,     // ask for a friend's name (the Vita's text dialog), then invite them
    InviteFriend,   // invite friend_name()
    InviteForget,   // take friend_name() off the list
    InviteJoin,     // go to the lobby of `invite`
    InviteLater,    // don't
    FrameRate,      // v0.67.0 the player changed lock30()
    VoiceChat,      // v1.0.6 the player changed voice_on()
    LobbyMute,      // v1.0.6 the player mutes mute_name(), or hears them again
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
// v0.67.0 Quick Match too: public games are found over the internet (net/online.h).
inline bool mode_flyout_item_works(int) { return true; }

// v0.59.0 [Data] DropDownGameAccess.res: of its choices, the local network one (System Link on
// the 360, "LAN Game" on the PC: the PC's words, by the user's choice) is ad hoc, and Public is
// Direct IP. Friends Only needs a service and is left out. v1.0.0 Private: the lobby is on nobody's list, and who has
// the host's address joins by it.
enum Access { kAccessLan, kAccessPublic, kAccessPrivate, kAccessCount };
constexpr int kBrowseCount = kAccessPublic + 1;  // where games are looked for: LAN, Public
extern const char* const kAccessLabels[kAccessCount];
extern const char* const kAccessTips[kAccessCount];

// v0.59.0: a game the app found (its host's PSN name, never its address).
struct FoundGame {
    std::string host, mode, map;
    int players = 0, max_players = 4, difficulty = 1;
    bool in_game = false, in_finale = false, compatible = true;  // v1.0.6 a game that is on can be joined, but not in its finale
    int ping = 0;  // v0.67.0 milliseconds
    int reach = 0;  // v1.0.1 0 this Vita talks to its host, 1 the way there is being opened, 2 the routers don't let it through
    uint32_t id = 0;  // v1.0.3 another number for each game
    bool have_map = true;
    bool open() const { return compatible && have_map && !in_finale && players < max_players && reach != 2; }
};
// v0.59.0: the lobby as the app sees it (names are PSN names).
struct LobbyView {
    enum class State { Searching, Joining, Failed, In } state = State::Joining;  // v0.67.0 Searching: Quick Match
    std::string failure;  // why joining failed or the lobby ended
    bool host = false;
    bool in_game = false;  // v1.0.6 the game is on: this player came late, or looks at it from the pause menu
    int you = -1;  // your slot
    struct Player {
        bool present = false;
        std::string name;
        int character = 4;
        bool ready = false;
        bool speaks = false, muted = false;  // v1.0.6 voice chat (the app fills them)
    } players[4];
    std::string mode, map, share;  // share: what the host tells friends (Public games), else empty
    int difficulty = 1, access = kAccessLan;
    bool sides = false;  // v1.1.0 a mode with two teams: Infected can be chosen
    // v1.0.6 voice chat: whether anybody here can hear this player, and whether the microphone could not be opened.
    bool voice_ready = false, voice_failed = false, voice_off = false;  // off: by the options
    // v0.62.8 survivor `c` is another player's (Random, 4, never is).
    bool taken(int c) const {
        if (c >= 4) return false;
        for (int i = 0; i < 4; ++i)
            if (i != you && players[i].present && players[i].character == c) return true;
        return false;
    }
};
// v1.0.3 [Data] InviteFriends.res, InviteFriendItem.res: who can be invited, and how it goes with that.
struct Friend {
    std::string name;
    enum class Word { None, Sent, Away, Has, Here } word = Word::None;  // Away: invited, but their game has not answered
};
// ... and an invite that has come in.
struct Invite {
    bool on = false;
    uint32_t id = 0;  // another number for each
    std::string from, mode, map;
    int players = 0, max_players = 4, difficulty = 1;
    bool compatible = true, have_map = true, in_finale = false;
    bool open() const { return compatible && have_map && !in_finale && players < max_players; }
};

// v0.59.2 Lobby rows ([Data] gamelobby.res $X360: BtnChangeGameSettings, DrpCharacter,
// DrpInviteFriends, DrpGameAccess, BtnStartGame; Circle leaves, as the 360 has no Leave row). A
// joined player's start row is the game's BtnRequestStart, kept as our Ready toggle [Ours].
// v1.0.6 The last one is the PC's BtnVoiceButton (START VOICE CHAT): the 360 leaves that to its headset.
enum LobbyRow { kLobbySettings, kLobbyCharacter, kLobbyInvite, kLobbyAccess, kLobbyStart, kLobbyVoice, kLobbyRows };
// The lobby rows that work. v1.0.0 the settings and the permissions are the leader's, and a LAN game's access stays as it
// is ([Data] their "disabled" tips). v1.0.3 Inviting: [Data] not in a LAN game, nor when it is full; [Ours] the leader's.
inline bool lobby_full(const LobbyView& v) {
    for (const LobbyView::Player& p : v.players)
        if (!p.present) return false;
    return true;
}
inline bool lobby_row_works(int row, const LobbyView& v) {
    if (row == kLobbyInvite) return v.host && v.access != kAccessLan && !lobby_full(v);
    if (v.in_game && row != kLobbyVoice) return false;  // v1.0.6
    if (row == kLobbySettings) return v.host;
    if (row == kLobbyAccess) return v.host && v.access != kAccessLan;
    if (row == kLobbyVoice) return v.voice_ready && !v.voice_off;
    return row == kLobbyCharacter || row == kLobbyStart;
}
// v1.0.0 [Data] gamelobby.res: the row's tip, or why it does not work (tokens).
const char* lobby_row_tip(int row, const LobbyView& v, bool voice_open = false);
// v1.0.0 [Data] DropDownLobbyGameAccess.res: Private, (Friends Only), Public.
constexpr int kLobbyAccesses = 2;
constexpr int lobby_access(int item) { return item == 0 ? kAccessPrivate : kAccessPublic; }

// Pause rows ([Data] ingamemainmenu.res; the idle, vote and leaderboard rows are left out). v1.0.6 The invites' row.
enum PauseRow { kRowReturn, kRowPauseInvite, kRowPauseAchievements, kRowPauseOptions, kRowExit, kPauseRows };

class Menu {
public:
    std::vector<Campaign> campaigns;
    std::vector<Mutation> mutations;  // v0.57.1: Mutation's choices (the app fills it)
    std::vector<FoundGame> games;     // v0.59.0: the found games (the app fills it)
    LobbyView lobby;                  // v0.59.0: the lobby (the app fills it)
    std::vector<Friend> friends;      // v1.0.3 (the app fills it)
    Invite invite;                    // v1.0.3 (the app fills it)
    std::string net_line;             // v0.67.0: how it goes with the internet (the app fills it)
    bool none_found = false;          // v0.67.0: looked long enough to say that there are no games now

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
    // v1.1.0 modes with two teams, by the app; whether the chosen one is such a mode (in the lobby: the lobby's).
    void set_mode_sides(int i, bool on) { if (i >= 0 && i < kModeCount) sides_[i] = on; }
    bool two_sides() const;
    std::string chosen_base() const;
    // [Data] only Co-op's and Realism's settings have a difficulty (gamesettings_*create.res, L4D360UI_Difficulty_*); [Data] texts for
    // a round limit are Scavenge's, [Ours] in the difficulty's place.
    bool has_difficulty() const;
    bool has_rounds() const { return chosen_base() == "scavenge"; }
    int rounds() const { return kRoundLimits[rounds_]; }
    int rounds_item() const { return rounds_; }
    // The list of characters: what its line i stands for, and where a character is in it.
    int character_count() const { return kCharacterCount + (two_sides() ? 1 : 0); }
    int character_at(int i) const { return !two_sides() || i < kAnyCharacter ? i : i == kAnyCharacter ? kInfectedCharacter : kAnyCharacter; }
    int character_line(int c) const { return c < kAnyCharacter ? c : !two_sides() ? kAnyCharacter : c == kInfectedCharacter ? kAnyCharacter : kAnyCharacter + 1; }
    // v0.57.1: each campaign's chapters become the mode's own list (the missions' "modes"
    // section of the mode, else of its base; realism plays coop's). Call after a mode change.
    void use_mode_list();
    std::string list_name() const;
    int campaign() const { return campaign_; }
    int chapter() const { return chapter_; }
    int difficulty() const { return has_difficulty() ? difficulty_ : 1; }  // v1.1.0 the others are played on Normal
    void set_difficulty(int d) { difficulty_ = d < 0 ? 0 : d > 3 ? 3 : d; }  // v0.61.0 the host's, on a client
    int character() const { return character_ == kInfectedCharacter && !two_sides() ? kAnyCharacter : character_; }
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
    // v1.0.0 [Data] gamesettings_coopedit.res: the settings screen is the lobby's. Its last row is BACK.
    bool editing() const { return edit_; }
    int access() const { return access_; }
    int browse_access() const { return browse_access_; }
    // v1.0.3 the list is Play Online's (all open lobbies), not Play With Friends'.
    bool browse_all() const { return browse_all_; }
    int browse_game() const { return focus_ < static_cast<int>(games.size()) ? focus_ : -1; }
    // v0.59.2: the games, then [Data] FoundGames.res DrpCreateGame ("Create New <mode> Lobby"),
    // then (Public) Join by address [Ours].
    int browse_create_row() const { return static_cast<int>(games.size()); }
    int browse_rows() const { return static_cast<int>(games.size()) + 1 + (browse_access_ == kAccessPublic ? 1 : 0); }
    bool ready() const { return ready_; }
    // v0.67.0 [Ours] public games are found through a network that shows this Vita's internet address to others, so
    // the player is asked before the first public search or lobby. Yes holds until the app ends; after a No the
    // public screens keep to this Wi-Fi, and the next one asks again.
    bool asking() const { return ask_ != Action::None; }
    bool ask_yes() const { return ask_yes_; }  // which button is chosen
    // v1.0.3 what the player said this time: -1 not asked yet, 0 no, 1 yes. After a yes friends can invite them.
    int answer() const { return answer_; }
    // The question of an invite is on the screen; it comes up over any menu (in a game, over the pause menu).
    bool invited() const { return invite.on && ask_ == Action::None && screen_ != Screen::None; }
    bool leaves() const { return screen_ == Screen::Pause || screen_ == Screen::Lobby || screen_ == Screen::Invite; }  // it means leaving something
    bool paused() const { return screen_ == Screen::Pause || (screen_ == Screen::Invite && invite_from_ == Screen::Pause); }  // v1.0.6
    const std::string& friend_name() const { return friend_name_; }
    // v0.67.0 [Data] gamelobby.res: right from the lobby's rows are the players, and a player opens a flyout. Of the
    // leader's (DropDownLobbySteamPlayerLeader.res) only Kick Player works here, so only the host goes there.
    int lobby_player() const { return player_; }   // the chosen player's slot; -1: the rows have the focus
    bool kick_open() const { return kick_open_; }  // the flyout of that player
    int kick_slot() const { return kick_slot_; }
    // v1.0.6 [Data] DropDownLobbySteamPlayer.res, ...Leader.res: "Mute Player", and for the leader "Boot Player" below it.
    int kick_item() const { return kick_item_; }
    int kick_items() const { return lobby.host ? 2 : 1; }
    const std::string& mute_name() const { return mute_name_; }
    // v1.0.6 the microphone: open from START VOICE CHAT to STOP VOICE CHAT, or until the others are left. v1.0.7 In the game
    // too, where the options have it (kOptMicrophone).
    bool voice_open() const { return voice_open_ && voice_on_ && lobby.state == LobbyView::State::In; }
    void close_voice() { voice_open_ = false; }
    bool online() const { return online_; }    // may go online
    // The lobby was opened by the app (hosting, or joining a game it was asked to).
    void open_lobby() { open(Screen::Lobby); }
    // The notice for the focused row (what was asked for can't be done now).
    void notify() { notice_ = 2.f; }
    // A short-lived notice ("Coming soon") for the focused row, seconds left.
    float notice() const { return notice_; }
    // Whether a main or pause row is one of the placeholders.
    static bool main_row_works(int row) { return row == kRowModes || row == kRowOptions || row == kRowQuit; }
    bool pause_row_works(int row) const {
        if (row == kRowPauseInvite) return lobby.state == LobbyView::State::In && lobby_row_works(kLobbyInvite, lobby);  // v1.0.6
        return row == kRowReturn || row == kRowPauseOptions || row == kRowExit;
    }
    // v0.67.0 [Ours] by request: the frame rate, up to the screen's 60 or an even 30. The Options rows switch it (the
    // game's own option screens are not here yet).
    bool lock30() const { return lock30_; }
    void set_lock30(bool on) { lock30_ = on; }
    // v1.0.6 The Options rows open a flyout, as the game's do ([Data] OptionsFlyout.res); [Ours] what is in it.
    // v1.0.7 kOptMicrophone: open all the time, or while the button is held. It can be opened only while somebody can hear it,
    // and is not kept: nobody's microphone is open because it was yesterday.
    enum Option { kOptFrameRate, kOptVoice, kOptMicrophone, kOptions };
    int option() const { return option_; }  // the focused one, -1 while the flyout is closed
    bool voice_on() const { return voice_on_; }
    void set_voice_on(bool on) { voice_on_ = on; }

private:
    void pick_first_available_chapter();
    void settle();  // the mode's own maps, on a campaign that is there
    int64_t browse_at(int row) const;
    void follow_list(float dt);
    Action ask_first(Action a);
    Action update_inner(const Input& in, float dt);
    UISound ui_sound_ = UISound::None;
    Screen screen_ = Screen::None;
    Screen invite_from_ = Screen::Lobby;  // v1.0.6 where the friends' list was opened
    int focus_ = 0;
    int mode_ = kSinglePlayerMode;
    int campaign_ = 0, chapter_ = 0;
    int difficulty_ = 1;  // [Data] dropdowndifficulty.res InitialFocus BtnNormal
    int character_ = 0;
    int flyout_ = -1, fly_item_ = 0;
    float notice_ = 0;
    bool available_[kModeCount] = {true, true, true, true, true, true, true, true, true};
    std::string base_[kModeCount];
    bool sides_[kModeCount] = {};
    int rounds_ = 1;  // [Ours] best of three at first
    int mutation_ = 0;
    std::string list_ = "coop";
    bool mode_fly_ = false;
    int mode_fly_item_ = kFlyQuickMatch;
    bool create_ = false;
    bool edit_ = false;
    int kept_[4] = {};  // v1.0.0 the lobby's mission, chapter, difficulty and mutation while they are edited
    // v0.67.0 Public first: it finds games on this Wi-Fi and, if the player agrees, on the internet.
    int access_ = kAccessPublic, browse_access_ = kAccessPublic;
    // v1.0.3 what the list's focus is on: a game (its id), or one of these.
    static constexpr int64_t kOnFirst = -1, kOnCreate = -2, kOnAddress = -3;
    int64_t browse_on_ = kOnFirst, browse_seen_ = kOnFirst;
    float browse_age_ = 0;
    bool browse_all_ = false, said_no_ = false;
    bool ready_ = false;
    Action ask_ = Action::None;  // what goes on once the question is answered
    bool ask_yes_ = true, online_ = false, answered_ = false;
    int answer_ = -1;
    uint32_t invite_seen_ = 0;
    bool rings_ = false;
    std::string friend_name_;
    float ask_age_ = 0;
    int player_ = -1, kick_slot_ = -1;
    bool kick_open_ = false;
    int kick_item_ = 0;
    std::string kick_name_, mute_name_;
    bool lock30_ = false;
    int option_ = -1;
    bool voice_on_ = true, voice_open_ = false;
    Action options(const Input& in, int vert);
};

}  // namespace menu
