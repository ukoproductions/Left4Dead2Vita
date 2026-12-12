// See menu.h.
#include "menu.h"

#include <ctype.h>
#include <string.h>

namespace menu {

const Mode kModes[kModeCount] = {
    {"#L4D360UI_ModeCaps_COOP", "vgui/menu_mode_campaign", "#L4D360UI_MainMenu_CoOp", "#L4D360UI_MainMenu_CoOp_Tip", false},
    {"#L4D360UI_ModeCaps_CHALLENGE", "vgui/menu_mode_mutation", "#L4D360UI_MainMenu_PlayChallenge", " ", false},
    {"#L4D360UI_ModeCaps_REALISM", "vgui/menu_mode_realism", "#L4D360UI_MainMenu_Realism", "#L4D360UI_MainMenu_Realism_Tip", false},
    {"#L4D360UI_ModeCaps_VERSUS", "vgui/menu_mode_versus", "#L4D360UI_MainMenu_Versus", "#L4D360UI_MainMenu_Versus_Tip", false},
    {"#L4D360UI_ModeCaps_mutation12_short", "vgui/menu_mode_realismversus", "#L4D360UI_ModeCaps_mutation12",
     "#L4D360UI_MainMenu_PlayChallenge_Tip_mutation12", false},
    {"#L4D360UI_ModeCaps_SURVIVAL", "vgui/menu_mode_survival", "#L4D360UI_MainMenu_Survival", "#L4D360UI_MainMenu_Survival_Tip", false},
    {"#L4D360UI_ModeCaps_mutation15_short", "vgui/menu_mode_versussurvival", "#L4D360UI_ModeCaps_mutation15",
     "#L4D360UI_MainMenu_PlayChallenge_Tip_mutation15", false},
    {"#L4D360UI_ModeCaps_SCAVENGE", "vgui/menu_mode_scavenge", "#L4D360UI_MainMenu_Scavenge", "#L4D360UI_MainMenu_Scavenge_Tip", false},
    {"#L4D360UI_ModeCaps_offline_SP", "vgui/menu_mode_singleplayer", "#L4D360UI_MainMenu_PlaySolo", "#L4D360UI_MainMenu_PlaySolo_Tip", true},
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
        return name == "x360" || name == "english";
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
            bool ok = true;
            while (k < e && (text[k] == ' ' || text[k] == '\t')) ++k;
            if (k < e && text[k] == '[') {
                const size_t c = text.find(']', k);
                if (c != std::string::npos && c < e) ok = condition_holds(text.substr(k + 1, c - k - 1).c_str());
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

bool Campaign::available() const {
    for (const Chapter& c : chapters)
        if (c.available) return true;
    return false;
}

const char* Menu::character_token(int i) const {
    const bool l4d1 = campaign_ >= 0 && static_cast<size_t>(campaign_) < campaigns.size() && campaigns[static_cast<size_t>(campaign_)].survivor_set == 1;
    return (l4d1 ? kCharactersL4D1 : kCharacters)[i];
}

const char* Menu::character_portrait(int i) const {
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
            }
            out.push_back(c);
        } else if (f.size() >= 4 && f[0] == "chapter" && !out.empty()) {
            Chapter c;
            c.map = f[1];
            c.name = f[2];
            c.image = f[3];
            if (f.size() >= 5) c.variants = f[4];
            out.back().chapters.push_back(c);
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

void Menu::open(Screen s) {
    screen_ = s;
    focus_ = 0;
    flyout_ = -1;
    notice_ = 0;
    if (s == Screen::Main) mode_ = kSinglePlayerMode;
    if (s == Screen::Solo) {
        // Focus starts on the first dropdown ([Ours]: the file names no initial focus); its $X360
        // navigation wraps from it up to START GAME and back, as update() does.
        if (campaign_ >= static_cast<int>(campaigns.size()) || !campaigns[static_cast<size_t>(campaign_)].available()) {
            for (size_t c = 0; c < campaigns.size(); ++c)
                if (campaigns[c].available()) {
                    campaign_ = static_cast<int>(c);
                    break;
                }
            pick_first_available_chapter();
        }
    }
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
        case kRowDifficulty: return kDifficultyCount;
        case kRowCharacter: return kCharacterCount;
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
    const int st0[] = {focus_, mode_, campaign_, chapter_, difficulty_, character_, flyout_, fly_item_};
    const Action a = update_inner(in, dt);
    const int st1[] = {focus_, mode_, campaign_, chapter_, difficulty_, character_, flyout_, fly_item_};
    bool changed = screen_ != s0;
    for (size_t k = 0; k < sizeof st0 / sizeof st0[0]; ++k) changed |= st0[k] != st1[k];
    ui_sound_ = UISound::None;
    if (in.back && (changed || a != Action::None)) ui_sound_ = UISound::Back;
    else if (in.confirm && notice_ >= 2.f) ui_sound_ = UISound::Invalid;  // just set
    else if ((in.confirm || in.start) && (changed || a != Action::None)) ui_sound_ = UISound::Accept;
    else if ((in.up || in.down || in.left || in.right) && changed) ui_sound_ = UISound::Focus;
    return a;
}

Action Menu::update_inner(const Input& in, float dt) {
    if (notice_ > 0) notice_ -= dt;
    auto step = [](int v, int d, int n) { return n > 0 ? (v + d + n) % n : 0; };
    const int vert = (in.down ? 1 : 0) - (in.up ? 1 : 0);
    const int horiz = (in.right ? 1 : 0) - (in.left ? 1 : 0);
    if (vert || horiz) notice_ = 0;
    switch (screen_) {
        case Screen::None: return Action::None;
        case Screen::Main:
            if (vert) focus_ = step(focus_, vert, kMainRows);
            if (focus_ == kRowModes && horiz) mode_ = step(mode_, horiz, kModeCount);
            if (in.confirm) {
                if (focus_ == kRowModes) {
                    if (kModes[mode_].works) open(Screen::Solo);
                    else notice_ = 2.f;
                } else if (focus_ == kRowQuit) {
                    return Action::Quit;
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
                        case kRowDifficulty: difficulty_ = fly_item_; break;
                        case kRowCharacter: character_ = fly_item_; break;
                        default: break;
                    }
                    flyout_ = -1;
                }
                return Action::None;
            }
            if (vert) focus_ = step(focus_, vert, kSoloRows);
            if (horiz) {  // [Ours] left/right steps a dropdown's value without opening it
                switch (focus_) {
                    case kRowMission:
                        campaign_ = step(campaign_, horiz, static_cast<int>(campaigns.size()));
                        pick_first_available_chapter();
                        break;
                    case kRowChapter: chapter_ = step(chapter_, horiz, flyout_count(kRowChapter)); break;
                    case kRowDifficulty: difficulty_ = step(difficulty_, horiz, kDifficultyCount); break;
                    case kRowCharacter: character_ = step(character_, horiz, kCharacterCount); break;
                    default: break;
                }
            }
            if (in.back) {
                open(Screen::Main);
                return Action::None;
            }
            if (in.confirm) {
                if (focus_ == kRowStart) {
                    const char* m = start_map();
                    bool ok = false;
                    if (campaign_ >= 0 && campaign_ < static_cast<int>(campaigns.size())) {
                        const Campaign& c = campaigns[static_cast<size_t>(campaign_)];
                        ok = *m && chapter_ < static_cast<int>(c.chapters.size()) && c.chapters[static_cast<size_t>(chapter_)].available;
                    }
                    if (ok) {
                        screen_ = Screen::None;
                        return Action::StartMap;
                    }
                    notice_ = 2.f;  // that chapter is not on the memory card
                } else {
                    flyout_ = focus_;
                    fly_item_ = focus_ == kRowMission ? campaign_ : focus_ == kRowChapter ? chapter_ : focus_ == kRowDifficulty ? difficulty_ : character_;
                }
            }
            return Action::None;
        }
        case Screen::Pause:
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
                notice_ = 2.f;
            }
            return Action::None;
    }
    return Action::None;
}

}  // namespace menu
