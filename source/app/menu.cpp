// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// See menu.h.
#include "menu.h"

#include <ctype.h>
#include <string.h>

namespace menu {

const Mode kModes[kModeCount] = {
    {"#L4D360UI_ModeCaps_COOP", "vgui/menu_mode_campaign", "#L4D360UI_MainMenu_CoOp", "#L4D360UI_MainMenu_CoOp_Tip", true, "coop", "#L4D360UI_GameSettings_MP_coop"},
    // v0.57.1: the mutation is chosen on its settings screen (Menu::mutations).
    {"#L4D360UI_ModeCaps_CHALLENGE", "vgui/menu_mode_mutation", "#L4D360UI_MainMenu_PlayChallenge", " ", true, nullptr, nullptr},
    {"#L4D360UI_ModeCaps_REALISM", "vgui/menu_mode_realism", "#L4D360UI_MainMenu_Realism", "#L4D360UI_MainMenu_Realism_Tip", true, "realism", "#L4D360UI_GameSettings_MP_realism"},
    // v0.57.1: the rest start their modes too ([Data] gamemodes.txt; the settings titles from
    // l4d360ui_english.txt / l4d360ui_tu_english.txt).
    {"#L4D360UI_ModeCaps_VERSUS", "vgui/menu_mode_versus", "#L4D360UI_MainMenu_Versus", "#L4D360UI_MainMenu_Versus_Tip", true, "versus", "#L4D360UI_GameSettings_MP_versus"},
    {"#L4D360UI_ModeCaps_mutation12_short", "vgui/menu_mode_realismversus", "#L4D360UI_ModeCaps_mutation12",
     "#L4D360UI_MainMenu_PlayChallenge_Tip_mutation12", true, "mutation12", "#L4D360UI_GameSettings_mutation12"},
    {"#L4D360UI_ModeCaps_SURVIVAL", "vgui/menu_mode_survival", "#L4D360UI_MainMenu_Survival", "#L4D360UI_MainMenu_Survival_Tip", true, "survival", "#L4D360UI_GameSettings_MP_survival"},
    {"#L4D360UI_ModeCaps_mutation15_short", "vgui/menu_mode_versussurvival", "#L4D360UI_ModeCaps_mutation15",
     "#L4D360UI_MainMenu_PlayChallenge_Tip_mutation15", true, "mutation15", "#L4D360UI_GameSettings_mutation15"},
    {"#L4D360UI_ModeCaps_SCAVENGE", "vgui/menu_mode_scavenge", "#L4D360UI_MainMenu_Scavenge", "#L4D360UI_MainMenu_Scavenge_Tip", true, "scavenge", "#L4D360UI_GameSettings_MP_scavenge"},
    {"#L4D360UI_ModeCaps_offline_SP", "vgui/menu_mode_singleplayer", "#L4D360UI_MainMenu_PlaySolo", "#L4D360UI_MainMenu_PlaySolo_Tip", true, "coop", "#L4D360UI_GameSettings_Solo"},
};

const char* const kDifficulties[kDifficultyCount] = {"#L4D360UI_Difficulty_Easy", "#L4D360UI_Difficulty_Normal",
                                                     "#L4D360UI_Difficulty_Hard", "#L4D360UI_Difficulty_Impossible"};
const char* const kDifficultyTips[kDifficultyCount] = {
    "#L4D360UI_Difficulty_Tooltip_Easy", "#L4D360UI_Difficulty_Tooltip_Normal", "#L4D360UI_Difficulty_Tooltip_Hard",
    "#L4D360UI_Difficulty_Tooltip_Impossible"};
const char* const kCharacters[kCharacterCount] = {"#L4D360UI_Gambler", "#L4D360UI_Producer", "#L4D360UI_Coach", "#L4D360UI_Mechanic",
                                                  "#L4D360UI_Random"};
const char* const kCharacterPortraits[kCharacterCount] = {"vgui/s_panel_gambler", "vgui/s_panel_producer", "vgui/s_panel_coach",
                                                          "vgui/s_panel_mechanic", ""};
// v0.46: [Data] l4d360ui_english.txt L4D360UI_NamVet "Bill", _TeenGirl "Zoey", _Manager "Louis",
// _Biker "Francis"; materials/vgui/s_panel_<namvet|teenangst|manager|biker>.
const char* const kCharactersL4D1[kCharacterCount] = {"#L4D360UI_NamVet", "#L4D360UI_TeenGirl", "#L4D360UI_Manager", "#L4D360UI_Biker",
                                                      "#L4D360UI_Random"};
const char* const kCharacterPortraitsL4D1[kCharacterCount] = {"vgui/s_panel_namvet", "vgui/s_panel_teenangst", "vgui/s_panel_manager",
                                                              "vgui/s_panel_biker", ""};

// v0.59.0 [Data] CampaignFlyout.res, in its order; the PC build's label for the custom match
// entry (BtnPlayCoopWithAnyone [$WIN32] "#L4D360UI_MainMenu_PlayOnline": the 360's names Xbox
// LIVE).
const char* const kModeFlyoutLabels[kFlyItems] = {"#L4D360UI_QuickMatch", "#L4D360UI_Mode_offline_SP",
                                                  "#L4D360UI_MainMenu_PlayOnline", "#L4D360UI_MainMenu_PlayCoopWithFriends"};
const char* const kModeFlyoutTips[kFlyItems] = {"#L4D360UI_QuickMatch_Tip", "#L4D360UI_MainMenu_PlaySolo_Tip",
                                                "#L4D360UI_MainMenu_PlayCoopWithAnyone_Tip",
                                                "#L4D360UI_MainMenu_PlayCoopWithFriends_Tip"};
// v0.59.0 [Data] DropDownGameAccess.res (read with Strings::get_pc).
const char* const kAccessLabels[kAccessCount] = {"#L4D360UI_Access_LAN", "#L4D360UI_Access_Public", "#L4D360UI_Access_Private"};
const char* const kAccessTips[kAccessCount] = {"#L4D360UI_Access_Tooltip_LAN", "#L4D360UI_Access_Tooltip_Public", "#L4D360UI_Access_Tooltip_Invite"};

const char* lobby_row_tip(int row, const LobbyView& v, bool voice_open) {
    switch (row) {
        case kLobbySettings: return v.host ? "#L4D360UI_Lobby_Change_GameSettings_Tip" : "#L4D360UI_Lobby_Change_GameSettings_DisabledTip";
        case kLobbyCharacter: return "#L4D360UI_GameSettings_Tooltip_Character";
        case kLobbyInvite:  // v1.0.3
            return v.access == kAccessLan ? "#L4D360UI_InGameMainMenu_InviteAFriend_Disabled"
                   : lobby_full(v)        ? "#L4D360UI_InGameMainMenu_InviteAFriend_Disabled_Full"
                   : v.host               ? "#L4D360UI_Lobby_InviteFriends_Tip"
                                          : "Only the lobby leader can invite.";  // [Ours]
        case kLobbyAccess:
            return v.access == kAccessLan ? "#L4D360UI_Lobby_Change_GameAccess_Disabled_Syslink_Tip"
                   : v.host               ? "#L4D360UI_Lobby_Change_GameAccess_Tip"
                                          : "#L4D360UI_Lobby_Change_GameAccess_Disabled_Tip";
        case kLobbyVoice:  // v1.0.6 [Data] gamelobby.res BtnVoiceButton
            return v.voice_off      ? "Voice chat is off (see Options)."  // [Ours]
                   : !v.voice_ready ? "#L4D360UI_Lobby_StartVoiceChat_Disabled_Tip"
                   : v.voice_failed ? "The microphone can't be opened."  // [Ours]
                   : voice_open     ? "#L4D360UI_Lobby_StopVoiceChat_Tip"
                                    : "#L4D360UI_Lobby_StartVoiceChat_Tip";
        default: return v.host ? "#L4D360UI_Lobby_StartMatchmacking_Tip" : "#L4D360UI_Lobby_RequestStartMatchmacking_Tip";
    }
}

namespace {

std::string lower(const char* p, size_t n) {
    std::string s(p, n);
    for (char& c : s) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
    return s;
}

// UTF-16LE (with or without BOM) to UTF-8.
std::string utf16le_to_utf8(const uint8_t* p, size_t n) {
    std::string out;
    out.reserve(n / 2);
    size_t i = (n >= 2 && p[0] == 0xFF && p[1] == 0xFE) ? 2 : 0;
    for (; i + 1 < n; i += 2) {
        uint32_t c = p[i] | (p[i + 1] << 8);
        if (c >= 0xD800 && c < 0xDC00 && i + 3 < n) {
            const uint32_t d = p[i + 2] | (p[i + 3] << 8);
            if (d >= 0xDC00 && d < 0xE000) {
                c = 0x10000 + ((c - 0xD800) << 10) + (d - 0xDC00);
                i += 2;
            }
        }
        if (c < 0x80) out += static_cast<char>(c);
        else if (c < 0x800) { out += static_cast<char>(0xC0 | (c >> 6)); out += static_cast<char>(0x80 | (c & 0x3F)); }
        else if (c < 0x10000) {
            out += static_cast<char>(0xE0 | (c >> 12));
            out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (c & 0x3F));
        } else {
            out += static_cast<char>(0xF0 | (c >> 18));
            out += static_cast<char>(0x80 | ((c >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (c & 0x3F));
        }
    }
    return out;
}

// Condition grammar: or := and ('||' and)*; and := unary ('&&' unary)*; unary := '!' unary |
// '(' or ')' | '$' NAME.
struct Cond {
    const char* p;
    bool pc = false;  // v0.59.0: evaluate as the PC build ($WIN32) instead
    void ws() { while (*p == ' ' || *p == '\t') ++p; }
    bool unary() {
        ws();
        if (*p == '!') { ++p; return !unary(); }
        if (*p == '(') {
            ++p;
            const bool v = expr();
            ws();
            if (*p == ')') ++p;
            return v;
        }
        if (*p == '$') ++p;
        const char* s = p;
        while (isalnum(static_cast<unsigned char>(*p)) || *p == '_') ++p;
        const std::string name = lower(s, static_cast<size_t>(p - s));
        // The Vita is taken as the 360 build in English ([Ours]: pad-driven, like the 360 UI).
        return name == (pc ? "win32" : "x360") || name == "english";
    }
    bool conj() {
        bool v = unary();
        for (;;) {
            ws();
            if (p[0] == '&' && p[1] == '&') { p += 2; const bool r = unary(); v = v && r; }
            else return v;
        }
    }
    bool expr() {
        bool v = conj();
        for (;;) {
            ws();
            if (p[0] == '|' && p[1] == '|') { p += 2; const bool r = conj(); v = v || r; }
            else return v;
        }
    }
};

}  // namespace

bool condition_holds(const char* cond) {
    Cond c{cond};
    return c.expr();
}

bool condition_holds_pc(const char* cond) {
    Cond c{cond};
    c.pc = true;
    return c.expr();
}

bool Strings::load(const uint8_t* data, size_t size) {
    if (!data || !size) return false;
    const bool utf16 = size >= 2 && ((data[0] == 0xFF && data[1] == 0xFE) || data[1] == 0);
    const std::string text = utf16 ? utf16le_to_utf8(data, size) : std::string(reinterpret_cast<const char*>(data), size);
    // Lines of the Tokens block: "key" "value" [cond]. Values never span lines in these files
    // except through \n escapes, which stay as written.
    const size_t before = map_.size();
    size_t i = 0;
    const size_t n = text.size();
    auto quoted = [&](size_t& k, std::string* out) -> bool {
        while (k < n && (text[k] == ' ' || text[k] == '\t')) ++k;
        if (k >= n || text[k] != '"') return false;
        const size_t s = ++k;
        while (k < n && text[k] != '"' && text[k] != '\n') {
            if (text[k] == '\\' && k + 1 < n) ++k;
            ++k;
        }
        if (k >= n || text[k] != '"') return false;
        *out = text.substr(s, k - s);
        ++k;
        return true;
    };
    while (i < n) {
        size_t e = text.find('\n', i);
        if (e == std::string::npos) e = n;
        size_t k = i;
        std::string key, value;
        if (quoted(k, &key) && quoted(k, &value) && k <= e) {
            bool ok = true, ok_pc = true;
            while (k < e && (text[k] == ' ' || text[k] == '\t')) ++k;
            if (k < e && text[k] == '[') {
                const size_t c = text.find(']', k);
                if (c != std::string::npos && c < e) {
                    const std::string cond = text.substr(k + 1, c - k - 1);
                    ok = condition_holds(cond.c_str());
                    ok_pc = condition_holds_pc(cond.c_str());
                }
            }
            // "\n" escapes in the text become line breaks.
            std::string v;
            for (size_t j = 0; j < value.size(); ++j) {
                if (value[j] == '\\' && j + 1 < value.size()) {
                    const char x = value[++j];
                    v += x == 'n' ? '\n' : x;
                } else {
                    v += value[j];
                }
            }
            if (ok) map_[lower(key.data(), key.size())] = v;
            if (ok_pc) pc_[lower(key.data(), key.size())] = v;
        }
        i = e + 1;
    }
    return map_.size() > before;
}

const char* Strings::get(const char* token) const {
    if (!token) return "";
    const char* t = token[0] == '#' ? token + 1 : token;
    auto it = map_.find(lower(t, strlen(t)));
    if (it != map_.end()) return it->second.c_str();
    miss_ = t;
    return miss_.c_str();
}

const char* Strings::get_pc(const char* token) const {
    if (!token) return "";
    const char* t = token[0] == '#' ? token + 1 : token;
    auto it = pc_.find(lower(t, strlen(t)));
    return it != pc_.end() ? it->second.c_str() : get(token);
}

bool Campaign::available() const {
    for (const Chapter& c : chapters)
        if (c.available) return true;
    return false;
}

const char* Menu::character_token(int i) const {
    if (i == kInfectedCharacter) return "#L4D360UI_Infected";  // v1.1.0
    const bool l4d1 = campaign_ >= 0 && static_cast<size_t>(campaign_) < campaigns.size() && campaigns[static_cast<size_t>(campaign_)].survivor_set == 1;
    return (l4d1 ? kCharactersL4D1 : kCharacters)[i];
}

std::string Menu::chosen_base() const {
    if (mode_ == kChallengeMode) return mutation_ >= 0 && mutation_ < static_cast<int>(mutations.size()) ? mutations[static_cast<size_t>(mutation_)].base : std::string();
    return base_[mode_].empty() ? std::string("coop") : base_[mode_];
}

bool Menu::has_difficulty() const {
    const std::string b = chosen_base();
    return b.empty() || b == "coop" || b == "realism";
}

bool Menu::two_sides() const {
    if (screen_ == Screen::Lobby) return lobby.sides;
    if (mode_ == kChallengeMode) return mutation_ >= 0 && mutation_ < static_cast<int>(mutations.size()) && mutations[static_cast<size_t>(mutation_)].sides;
    return sides_[mode_];
}

const char* Menu::character_portrait(int i) const {
    if (i == kInfectedCharacter) return "vgui/select_pz";  // v1.1.0 [Data]
    const bool l4d1 = campaign_ >= 0 && static_cast<size_t>(campaign_) < campaigns.size() && campaigns[static_cast<size_t>(campaign_)].survivor_set == 1;
    return (l4d1 ? kCharacterPortraitsL4D1 : kCharacterPortraits)[i];
}

std::vector<Campaign> parse_missions(const char* text, size_t size) {
    std::vector<Campaign> out;
    size_t i = 0;
    while (i < size) {
        size_t e = i;
        while (e < size && text[e] != '\n') ++e;
        std::vector<std::string> f;
        size_t s = i;
        for (size_t k = i; k <= e; ++k)
            if (k == e || text[k] == '\t') {
                std::string v(text + s, k - s);
                if (!v.empty() && v.back() == '\r') v.pop_back();
                f.push_back(v);
                s = k + 1;
            }
        if (f.size() >= 3 && f[0] == "campaign") {
            Campaign c;
            c.title = f[1];
            c.image = f[2];
            if (f.size() >= 4 && f[3] == "1") c.survivor_set = 1;
            if (f.size() >= 7) {
                c.poster = f[4];
                c.poster_wide = f[5];
                c.poster_fullscreen = f[6] == "1";
                if (f.size() >= 8) c.character_order = f[7];
                if (f.size() >= 9) c.outtro_image = f[8];
                if (f.size() >= 10) c.melee = f[9];
            }
            out.push_back(c);
        } else if (f.size() >= 4 && f[0] == "chapter" && !out.empty()) {
            Chapter c;
            c.map = f[1];
            c.name = f[2];
            c.image = f[3];
            if (f.size() >= 5) c.variants = f[4];
            out.back().chapters.push_back(c);
            out.back().coop_chapters.push_back(c);  // v0.57.1
        } else if (f.size() >= 5 && f[0] == "modechapter" && !out.empty()) {
            // v0.57.1: a chapter of another mode's list (hudconv: the missions' "modes").
            Chapter c;
            c.map = f[2];
            c.name = f[3];
            c.image = f[4];
            if (f.size() >= 6) c.variants = f[5];
            Campaign& cp = out.back();
            std::vector<Chapter>* l = nullptr;
            for (auto& ml : cp.mode_lists)
                if (ml.first == f[1]) l = &ml.second;
            if (!l) {
                cp.mode_lists.emplace_back(f[1], std::vector<Chapter>());
                l = &cp.mode_lists.back().second;
            }
            l->push_back(c);
        } else if (f.size() >= 3 && f[0] == "versuschapter" && !out.empty()) {  // v1.1.0, after its "modechapter"
            for (auto& ml : out.back().mode_lists)
                for (Chapter& c : ml.second)
                    if (ml.first == "versus" && c.map == f[1]) {
                        c.versus_points = atoi(f[2].c_str());
                        for (size_t k = 0; k < 5 && k + 3 < f.size(); ++k)
                            if (f[k + 3] != "-") c.boss[k] = static_cast<float>(atof(f[k + 3].c_str()));
                    }
        }
        i = e + 1;
    }
    return out;
}

std::string parse_default_poster(const char* text, size_t size) {
    static const char kKey[] = "default_poster\t";
    const size_t n = sizeof kKey - 1;
    for (size_t i = 0; i + n <= size; ++i) {
        if ((i == 0 || text[i - 1] == '\n') && memcmp(text + i, kKey, n) == 0) {
            size_t e = i + n;
            while (e < size && text[e] != '\n' && text[e] != '\r') ++e;
            return std::string(text + i + n, e - i - n);
        }
    }
    return {};
}

bool Campaign::has_list(const std::string& mode) const {
    if (mode == "coop") return !coop_chapters.empty();
    for (const auto& ml : mode_lists)
        if (ml.first == mode) return !ml.second.empty();
    return false;
}

const std::vector<Chapter>* Campaign::list(const std::string& mode) const {
    if (mode == "coop") return &coop_chapters;
    for (const auto& ml : mode_lists)
        if (ml.first == mode) return &ml.second;
    return nullptr;
}

std::string Menu::list_name() const {
    // [Data] a mission's "modes" section for the mode itself (mutation10's own list), else for
    // its base mode; realism plays the coop list.
    const std::string gm = game_mode();
    std::string base = mode_base(mode_);
    if (mode_ == kChallengeMode && mutation_ >= 0 && mutation_ < static_cast<int>(mutations.size()))
        base = mutations[static_cast<size_t>(mutation_)].base;
    if (base == "realism" || base.empty()) base = "coop";
    for (const Campaign& c : campaigns)
        if (c.has_list(gm) && gm != "coop") return gm;
    return base;
}

void Menu::use_mode_list() {
    const std::string name = list_name();
    for (Campaign& c : campaigns) {
        if (list_ == "coop") c.coop_chapters = c.chapters;  // the coop list as it stands (its availability)
        const std::vector<Chapter>* l = c.list(name);
        c.chapters = l ? *l : std::vector<Chapter>();
    }
    list_ = name;
    if (campaign_ >= static_cast<int>(campaigns.size()) || !campaigns[static_cast<size_t>(campaign_)].available()) {
        for (size_t c = 0; c < campaigns.size(); ++c)
            if (campaigns[c].available()) {
                campaign_ = static_cast<int>(c);
                break;
            }
    }
    pick_first_available_chapter();
}

const char* Menu::game_mode() const {
    if (mode_ == kChallengeMode)
        return mutation_ >= 0 && mutation_ < static_cast<int>(mutations.size()) ? mutations[static_cast<size_t>(mutation_)].name.c_str() : "coop";
    return kModes[mode_].gamemode ? kModes[mode_].gamemode : "coop";
}

void Menu::open(Screen s) {
    screen_ = s;
    focus_ = 0;
    flyout_ = -1;
    notice_ = 0;
    mode_fly_ = false;
    player_ = -1;
    kick_open_ = false;
    option_ = -1;
    if (s == Screen::Main || s == Screen::Solo || s == Screen::Browse) voice_open_ = false;  // away from the others
    edit_ = false;
    if (s == Screen::Lobby) ready_ = false;
    if (s == Screen::Main) said_no_ = false;
    if (s == Screen::Browse) {
        browse_on_ = kOnFirst;
        browse_age_ = 0;
    }
    // v0.56.1: the main menu stays on the mode last chosen (Single Player at first).
    if (s == Screen::Solo) {
        // Focus starts on the first dropdown ([Ours]: the file names no initial focus); its $X360
        // navigation wraps from it up to START GAME and back, as update() does.
        if (mode_ == kChallengeMode) focus_ = kRowMutation;
        settle();
    }
}

void Menu::settle() {
    use_mode_list();  // v0.57.1: the mode's own maps
    if (campaign_ < static_cast<int>(campaigns.size()) && campaigns[static_cast<size_t>(campaign_)].available()) return;
    for (size_t c = 0; c < campaigns.size(); ++c)
        if (campaigns[c].available()) {
            campaign_ = static_cast<int>(c);
            break;
        }
    pick_first_available_chapter();
}

// v0.67.0 what needs the internet waits until the player has said yes or no.
Action Menu::ask_first(Action a) {
    if (answered_) {
        answered_ = false;
        return a;
    }
    const bool net = a == Action::QuickMatch || a == Action::InviteType || a == Action::InviteFriend || (a == Action::Browse && browse_access_ == kAccessPublic) || ((a == Action::CreateLobby || a == Action::LobbyAccess) && access_ == kAccessPublic);
    if (!net || online_) return a;
    if (said_no_ && (a == Action::Browse || a == Action::CreateLobby)) return a;  // v1.0.3 that holds until the main menu
    ask_ = a;
    ask_yes_ = true;
    ask_age_ = 0;
    return Action::None;
}

void Menu::pick_first_available_chapter() {
    chapter_ = 0;
    if (campaign_ < 0 || campaign_ >= static_cast<int>(campaigns.size())) return;
    const Campaign& c = campaigns[static_cast<size_t>(campaign_)];
    for (size_t k = 0; k < c.chapters.size(); ++k)
        if (c.chapters[k].available) {
            chapter_ = static_cast<int>(k);
            return;
        }
}

// v1.0.3 The list changes while it is on the screen. The focus stays on the game or the button it was put on; until the
// player has moved it, it is on the first line. [Ours] When something else has come under it by itself, X waits a moment:
// it was meant for what was there before.
int64_t Menu::browse_at(int row) const {
    if (row < browse_create_row()) return games[static_cast<size_t>(row)].id;
    return row == browse_create_row() ? kOnCreate : kOnAddress;
}

void Menu::follow_list(float dt) {
    const int last = browse_rows() - 1;
    if (browse_on_ == kOnFirst) focus_ = 0;
    else if (browse_on_ == kOnCreate) focus_ = browse_create_row();
    else if (browse_on_ == kOnAddress) focus_ = last;
    else
        for (size_t i = games.size(); i-- > 0;)
            if (games[i].id == browse_on_) focus_ = static_cast<int>(i);
    if (focus_ > last) focus_ = last;
    const int64_t at = browse_at(focus_);
    const bool new_list = browse_age_ == 0;  // it has just been opened
    browse_age_ += dt;
    if (at == browse_seen_) return;
    browse_seen_ = at;
    if (browse_on_ != kOnFirst) browse_on_ = at;  // the game is gone
    browse_age_ = new_list ? 1.f : 0.001f;
}

const char* Menu::start_map() const {
    if (campaign_ < 0 || campaign_ >= static_cast<int>(campaigns.size())) return "";
    const Campaign& c = campaigns[static_cast<size_t>(campaign_)];
    if (chapter_ < 0 || chapter_ >= static_cast<int>(c.chapters.size())) return "";
    return c.chapters[static_cast<size_t>(chapter_)].map.c_str();
}

int Menu::flyout_count(int row) const {
    switch (row) {
        case kRowMission: return static_cast<int>(campaigns.size());
        case kRowChapter:
            return campaign_ >= 0 && campaign_ < static_cast<int>(campaigns.size())
                       ? static_cast<int>(campaigns[static_cast<size_t>(campaign_)].chapters.size())
                       : 0;
        case kRowDifficulty: return has_rounds() ? 3 : kDifficultyCount;
        case kRowCharacter: return character_count();
        case kRowMutation: return static_cast<int>(mutations.size());
        case kRowAccess: return kAccessCount;
        default: return 0;
    }
}

const char* ui_sound_wave(UISound s) {
    switch (s) {
        case UISound::Focus: return "UI/menu_focus.wav";
        case UISound::Accept: return "UI/menu_accept.wav";
        case UISound::Back: return "UI/menu_back.wav";
        case UISound::Invalid: return "UI/menu_invalid.wav";
        default: return nullptr;
    }
}

Action Menu::update(const Input& in, float dt) {
    // [Ours] which input made which sound: a move that changed the selection is a focus, a
    // confirm that did something an accept (a "Coming soon" notice: invalid), a back that left
    // a screen or dropdown a back.
    const Screen s0 = screen_;
    const int st0[] = {focus_, mode_, campaign_, chapter_, difficulty_, character_, flyout_, fly_item_, mutation_, rounds_,
                       mode_fly_, mode_fly_item_, access_, browse_access_, ready_, ask_yes_, player_, kick_open_,
                       kick_item_, option_, lock30_, voice_on_, voice_open_};
    const Action a = ask_first(update_inner(in, dt));
    const int st1[] = {focus_, mode_, campaign_, chapter_, difficulty_, character_, flyout_, fly_item_, mutation_, rounds_,
                       mode_fly_, mode_fly_item_, access_, browse_access_, ready_, ask_yes_, player_, kick_open_,
                       kick_item_, option_, lock30_, voice_on_, voice_open_};
    bool changed = screen_ != s0;
    for (size_t k = 0; k < sizeof st0 / sizeof st0[0]; ++k) changed |= st0[k] != st1[k];
    ui_sound_ = UISound::None;
    if (rings_) {  // v1.0.3 [Ours] an invite has come in
        rings_ = false;
        ui_sound_ = UISound::Accept;
        return a;
    }
    if (in.back && (changed || a != Action::None)) ui_sound_ = UISound::Back;
    else if (in.confirm && notice_ >= 2.f) ui_sound_ = UISound::Invalid;  // just set
    else if ((in.confirm || in.start) && (changed || a != Action::None)) ui_sound_ = UISound::Accept;
    else if ((in.up || in.down || in.left || in.right) && changed) ui_sound_ = UISound::Focus;
    return a;
}

// v1.0.6 The options' flyout: X changes the focused one.
Action Menu::options(const Input& in, int vert) {
    if (vert) option_ = (option_ + vert + kOptions) % kOptions;
    if (in.back || in.left) {
        option_ = -1;
    } else if (in.confirm && option_ == kOptFrameRate) {
        lock30_ = !lock30_;
        return Action::FrameRate;
    } else if (in.confirm && option_ == kOptMicrophone) {  // v1.0.7
        if (lobby_row_works(kLobbyVoice, lobby) && lobby.state == LobbyView::State::In) voice_open_ = !voice_open_;
        else notice_ = 2.f;
    } else if (in.confirm) {
        voice_on_ = !voice_on_;
        return Action::VoiceChat;
    }
    return Action::None;
}

Action Menu::update_inner(const Input& in, float dt) {
    if (notice_ > 0) notice_ -= dt;
    auto step = [](int v, int d, int n) { return n > 0 ? (v + d + n) % n : 0; };
    const int vert = (in.down ? 1 : 0) - (in.up ? 1 : 0);
    const int horiz = (in.right ? 1 : 0) - (in.left ? 1 : 0);
    if (vert || horiz) notice_ = 0;
    if (ask_ != Action::None) {  // v0.67.0 may it go online? Circle is no, as on the game's own question dialogs
        if (vert) ask_yes_ = !ask_yes_;
        ask_age_ += dt;
        // [Ours] not before it can have been read: a second press of the button that led here is no answer.
        if ((!in.confirm && !in.back) || ask_age_ < 0.6f) return Action::None;
        online_ = in.confirm && ask_yes_;
        answer_ = online_;
        said_no_ = !online_;
        const Action a = ask_;
        ask_ = Action::None;
        answered_ = true;
        return a;
    }
    if (invited()) {  // v1.0.3
        if (invite_seen_ != invite.id) {
            invite_seen_ = invite.id;
            ask_age_ = 0;
            ask_yes_ = !leaves();
            rings_ = true;
        }
        if (!invite.open()) ask_yes_ = false;
        else if (vert) ask_yes_ = !ask_yes_;
        ask_age_ += dt;
        if ((!in.confirm && !in.back) || ask_age_ < 0.6f) return Action::None;  // [Ours] as above
        invite.on = false;
        return in.confirm && ask_yes_ ? Action::InviteJoin : Action::InviteLater;
    }
    switch (screen_) {
        case Screen::None: return Action::None;
        case Screen::Main:
            // v0.59.0 [Data] a mode's flyout (CampaignFlyout.res ...): Quick Match, Single
            // Player, Play Online (v1.0.3 [Data] FoundPublicGames.res: the public games, and Create
            // Lobby below them), Play With Friends (the found games). It opens on Quick Match, the
            // file's first focus.
            if (mode_fly_) {
                if (vert) mode_fly_item_ = step(mode_fly_item_, vert, kFlyItems);
                if (in.back) {
                    mode_fly_ = false;
                } else if (in.confirm) {
                    switch (mode_fly_item_) {
                        case kFlySinglePlayer:
                            create_ = false;
                            open(Screen::Solo);
                            break;
                        case kFlyCustomMatch:
                            browse_access_ = kAccessPublic;
                            browse_all_ = true;
                            open(Screen::Browse);
                            return Action::Browse;
                        case kFlyFriends:
                            browse_all_ = false;
                            open(Screen::Browse);
                            return Action::Browse;
                        default:  // v0.67.0 Quick Match
                            create_ = true;
                            access_ = kAccessPublic;
                            settle();
                            if (!*start_map()) {
                                notice_ = 2.f;
                                break;
                            }
                            open(Screen::Lobby);
                            return Action::QuickMatch;
                    }
                }
                return Action::None;
            }
            if (option_ >= 0) return options(in, vert);  // v1.0.6
            if (vert) focus_ = step(focus_, vert, kMainRows);
            if (focus_ == kRowModes && horiz) mode_ = step(mode_, horiz, kModeCount);
            if (in.confirm) {
                if (focus_ == kRowModes) {
                    if (!mode_works(mode_)) notice_ = 2.f;
                    else if (mode_ == kSinglePlayerMode) {
                        create_ = false;
                        open(Screen::Solo);
                    } else {
                        mode_fly_ = true;
                        mode_fly_item_ = kFlyQuickMatch;
                    }
                } else if (focus_ == kRowQuit) {
                    return Action::Quit;
                } else if (focus_ == kRowOptions) {
                    option_ = 0;
                } else {
                    notice_ = 2.f;
                }
            }
            return Action::None;
        case Screen::Solo: {
            if (flyout_ >= 0) {
                const int n = flyout_count(flyout_);
                if (vert) fly_item_ = step(fly_item_, vert, n);
                if (in.back) flyout_ = -1;
                else if (in.confirm) {
                    switch (flyout_) {
                        case kRowMission:
                            if (fly_item_ != campaign_) {
                                campaign_ = fly_item_;
                                pick_first_available_chapter();
                            }
                            break;
                        case kRowChapter: chapter_ = fly_item_; break;
                        case kRowDifficulty: (has_rounds() ? rounds_ : difficulty_) = fly_item_; break;
                        case kRowCharacter: character_ = character_at(fly_item_); break;
                        case kRowAccess: access_ = fly_item_; break;
                        case kRowMutation:
                            if (fly_item_ != mutation_) {
                                mutation_ = fly_item_;
                                use_mode_list();
                            }
                            break;
                        default: break;
                    }
                    flyout_ = -1;
                }
                return Action::None;
            }
            if (vert) {
                // v0.57.1 [Ours] Mutation's row comes first on its settings screen. v0.59.0: Custom
                // Match's has Game Access where the character is (the lobby picks characters,
                // [Data] gamesettings_coopcreate.res DrpGameAccess).
                int order[6];
                int n = 0;
                if (mode_ == kChallengeMode) order[n++] = kRowMutation;
                order[n++] = kRowMission;
                order[n++] = kRowChapter;
                if (has_difficulty() || has_rounds()) order[n++] = kRowDifficulty;
                if (!edit_) order[n++] = create_ ? kRowAccess : kRowCharacter;
                order[n++] = kRowStart;
                int at = 0;
                for (int k = 0; k < n; ++k)
                    if (order[k] == focus_) at = k;
                focus_ = order[step(at, vert, n)];
            }
            if (horiz) {  // [Ours] left/right steps a dropdown's value without opening it
                switch (focus_) {
                    case kRowMutation:
                        mutation_ = step(mutation_, horiz, static_cast<int>(mutations.size()));
                        use_mode_list();
                        break;
                    case kRowMission:
                        campaign_ = step(campaign_, horiz, static_cast<int>(campaigns.size()));
                        pick_first_available_chapter();
                        break;
                    case kRowChapter: chapter_ = step(chapter_, horiz, flyout_count(kRowChapter)); break;
                    case kRowDifficulty:
                        if (has_rounds()) rounds_ = step(rounds_, horiz, 3);
                        else if (has_difficulty()) difficulty_ = step(difficulty_, horiz, kDifficultyCount);
                        break;
                    case kRowCharacter: character_ = character_at(step(character_line(character()), horiz, character_count())); break;
                    case kRowAccess: access_ = step(access_, horiz, kAccessCount); break;
                    default: break;
                }
            }
            const char* m = start_map();
            bool ok = false;
            if (campaign_ >= 0 && campaign_ < static_cast<int>(campaigns.size())) {
                const Campaign& c = campaigns[static_cast<size_t>(campaign_)];
                ok = *m && chapter_ < static_cast<int>(c.chapters.size()) && c.chapters[static_cast<size_t>(chapter_)].available;
            }
            if (edit_ && (in.back || (in.confirm && focus_ == kRowStart))) {  // v1.0.0 back to the lobby, with what was chosen
                if (!ok && in.confirm) {
                    notice_ = 2.f;  // that chapter is not on the memory card
                    return Action::None;
                }
                if (!ok) {  // [Ours] and left all the same: the lobby keeps what it had
                    if (mutation_ != kept_[3]) {
                        mutation_ = kept_[3];
                        use_mode_list();
                    }
                    campaign_ = kept_[0];
                    chapter_ = kept_[1];
                    difficulty_ = kept_[2];
                }
                edit_ = false;
                screen_ = Screen::Lobby;  // not open(): the lobby goes on
                focus_ = kLobbySettings;
                const bool changed = campaign_ != kept_[0] || chapter_ != kept_[1] || difficulty_ != kept_[2] || mutation_ != kept_[3];
                return changed ? Action::LobbySettings : Action::None;
            }
            if (in.back) {
                if (create_) {  // v1.0.3 to the list it was opened from
                    open(Screen::Browse);
                    return Action::Browse;
                }
                open(Screen::Main);
                return Action::None;
            }
            if (in.confirm) {
                if (focus_ == kRowStart) {
                    if (ok && create_) {  // v0.59.0: Custom Match's CREATE LOBBY
                        open(Screen::Lobby);
                        return Action::CreateLobby;
                    }
                    if (ok) {
                        screen_ = Screen::None;
                        return Action::StartMap;
                    }
                    notice_ = 2.f;  // that chapter is not on the memory card
                } else {
                    flyout_ = focus_;
                    fly_item_ = focus_ == kRowMission      ? campaign_
                                : focus_ == kRowChapter    ? chapter_
                                : focus_ == kRowDifficulty ? (has_rounds() ? rounds_ : difficulty_)
                                : focus_ == kRowMutation   ? mutation_
                                : focus_ == kRowAccess     ? access_
                                                           : character_line(character());
                }
            }
            return Action::None;
        }
        case Screen::Browse: {
            // v0.59.0: the found games, then (v0.59.2) Create New Lobby, then (Public: the
            // internet) Join by address [Ours]. Left/right changes where to look: the local
            // network (ad hoc) or Public (Wi-Fi).
            follow_list(dt);
            if (vert) {
                focus_ = step(focus_, vert, browse_rows());
                browse_on_ = browse_seen_ = browse_at(focus_);
                browse_age_ = 1.f;
            }
            if (in.back) {
                open(Screen::Main);
                return Action::LeaveLobby;  // the app stops looking
            }
            if (horiz) {
                browse_access_ = step(browse_access_, horiz, kBrowseCount);
                focus_ = 0;
                browse_on_ = kOnFirst;
                return Action::Browse;
            }
            if (in.confirm && browse_age_ >= 0.4f) {
                const int g = browse_game();
                if (g >= 0) {
                    const FoundGame& fg = games[static_cast<size_t>(g)];
                    if (fg.open()) {
                        open(Screen::Lobby);
                        return Action::Join;
                    }
                    notice_ = 2.f;
                } else if (focus_ == browse_create_row()) {
                    // [Data] DrpCreateGame "CreateGame": the mode's settings to make a lobby, on
                    // the network being looked at.
                    create_ = true;
                    access_ = browse_access_;
                    open(Screen::Solo);
                    return Action::LeaveLobby;  // the app stops looking
                } else if (browse_access_ == kAccessPublic && focus_ == browse_create_row() + 1) {
                    return Action::JoinByAddress;
                } else {
                    notice_ = 2.f;
                }
            }
            return Action::None;
        }
        case Screen::Lobby: {
            if (flyout_ == kRowAccess) {  // v1.0.0 the permissions
                if (vert) fly_item_ = step(fly_item_, vert, kLobbyAccesses);
                if (in.back) {
                    flyout_ = -1;
                } else if (in.confirm) {
                    flyout_ = -1;
                    const int to = lobby_access(fly_item_);
                    if (to == access_) return Action::None;
                    access_ = to;
                    return Action::LobbyAccess;
                }
                return Action::None;
            }
            if (flyout_ >= 0) {  // the character dropdown
                if (vert) fly_item_ = step(fly_item_, vert, character_count());
                if (in.back) flyout_ = -1;
                else if (in.confirm && lobby.taken(character_at(fly_item_))) {
                    notice_ = 2.f;  // v0.62.8 another player's
                } else if (in.confirm) {
                    const bool changed = character_at(fly_item_) != character_;
                    character_ = character_at(fly_item_);
                    flyout_ = -1;
                    if (changed) return Action::LobbyChanged;
                }
                return Action::None;
            }
            const bool in_lobby = lobby.state == LobbyView::State::In;
            if (player_ >= 0) {  // v0.67.0 among the players
                const LobbyView::Player* const ps = lobby.players;
                if (!in_lobby || !ps[player_].present || ps[player_].name != kick_name_) {
                    player_ = -1;  // they left
                    kick_open_ = false;
                } else if (kick_open_) {
                    if (vert) kick_item_ = step(kick_item_, vert, kick_items());
                    if (in.confirm) {
                        kick_open_ = false;
                        if (kick_item_ == 0) {  // v1.0.6
                            mute_name_ = kick_name_;
                            return Action::LobbyMute;
                        }
                        kick_slot_ = player_;
                        player_ = -1;
                        return Action::LobbyKick;
                    }
                    if (in.back || in.left) kick_open_ = false;
                } else if (in.back || in.left) {
                    player_ = -1;
                } else if (in.confirm) {
                    kick_open_ = true;
                    kick_item_ = 0;
                } else if (vert) {
                    do player_ = step(player_, vert, 4);
                    while (player_ == lobby.you || !ps[player_].present);  // ends at the one it came from
                    kick_name_ = ps[player_].name;
                }
                return Action::None;
            }
            if (in.right && focus_ != kLobbyCharacter && in_lobby) {  // v1.0.6 not only the leader: everybody can mute
                for (int i = 0; i < 4 && player_ < 0; ++i)
                    if (i != lobby.you && lobby.players[i].present) player_ = i;
                if (player_ >= 0) kick_name_ = lobby.players[player_].name;
                return Action::None;
            }
            if (vert) focus_ = step(focus_, vert, kLobbyRows);
            if (in.back) {
                open(Screen::Main);
                return Action::LeaveLobby;
            }
            if (in_lobby && lobby.taken(character_)) {  // v0.62.8 another player had it first
                const int mine = lobby.you >= 0 ? lobby.players[lobby.you].character : kAnyCharacter;
                character_ = lobby.taken(mine) ? kAnyCharacter : mine;
                return Action::LobbyChanged;
            }
            if (horiz && focus_ == kLobbyCharacter && in_lobby) {
                do character_ = character_at(step(character_line(character()), horiz, character_count()));
                while (lobby.taken(character_));  // v0.62.8 past the other players' (Random is free)
                return Action::LobbyChanged;
            }
            if (in.confirm) {
                if (!in_lobby || !lobby_row_works(focus_, lobby)) {
                    notice_ = 2.f;
                } else if (focus_ == kLobbyCharacter) {
                    flyout_ = kRowCharacter;
                    fly_item_ = character_line(character());
                } else if (focus_ == kLobbySettings) {  // v1.0.0 the lobby goes on while they are changed
                    edit_ = true;
                    kept_[0] = campaign_;
                    kept_[1] = chapter_;
                    kept_[2] = difficulty_;
                    kept_[3] = mutation_;
                    screen_ = Screen::Solo;
                    focus_ = mode_ == kChallengeMode ? kRowMutation : kRowMission;
                } else if (focus_ == kLobbyInvite) {  // v1.0.3 the lobby goes on
                    invite_from_ = Screen::Lobby;
                    screen_ = Screen::Invite;
                    focus_ = friends.empty() ? 0 : 1;
                } else if (focus_ == kLobbyAccess) {
                    flyout_ = kRowAccess;
                    fly_item_ = access_ == lobby_access(0) ? 0 : 1;
                } else if (focus_ == kLobbyVoice) {  // v1.0.6
                    voice_open_ = !voice_open_;
                } else if (lobby.host) {
                    return Action::LobbyStart;
                } else {
                    ready_ = !ready_;  // VOTE TO START
                    return Action::LobbyChanged;
                }
            }
            return Action::None;
        }
        case Screen::Invite: {  // v1.0.3 a name to type, then the friends
            if (in.back || lobby.state != LobbyView::State::In || !lobby.host) {
                screen_ = invite_from_;  // not open(): the lobby goes on
                focus_ = invite_from_ == Screen::Pause ? static_cast<int>(kRowPauseInvite) : static_cast<int>(kLobbyInvite);
                return Action::None;
            }
            const int n = 1 + static_cast<int>(friends.size());
            if (focus_ >= n) focus_ = n - 1;
            if (vert) focus_ = step(focus_, vert, n);
            if (!in.confirm && !(in.left && focus_ > 0)) return Action::None;
            if (focus_ > 0) friend_name_ = friends[static_cast<size_t>(focus_ - 1)].name;
            if (in.left) return Action::InviteForget;
            if (!lobby_row_works(kLobbyInvite, lobby) || (focus_ > 0 && friends[static_cast<size_t>(focus_ - 1)].word == Friend::Word::Here)) {
                notice_ = 2.f;
                return Action::None;
            }
            return focus_ == 0 ? Action::InviteType : Action::InviteFriend;
        }
        case Screen::Pause:
            if (option_ >= 0 && !in.start) return options(in, vert);
            if (vert) focus_ = step(focus_, vert, kPauseRows);
            if (in.back || in.start) {
                screen_ = Screen::None;
                return Action::Resume;
            }
            if (in.confirm) {
                if (focus_ == kRowReturn) {
                    screen_ = Screen::None;
                    return Action::Resume;
                }
                if (focus_ == kRowExit) {
                    open(Screen::Main);
                    return Action::ExitToMain;
                }
                if (focus_ == kRowPauseOptions) {
                    option_ = 0;
                    return Action::None;
                }
                if (focus_ == kRowPauseInvite && pause_row_works(focus_)) {  // v1.0.6 the game goes on
                    invite_from_ = Screen::Pause;
                    screen_ = Screen::Invite;
                    focus_ = friends.empty() ? 0 : 1;
                    return Action::None;
                }
                notice_ = 2.f;
            }
            return Action::None;
    }
    return Action::None;
}

}  // namespace menu
