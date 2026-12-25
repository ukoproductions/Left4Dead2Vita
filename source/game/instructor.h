// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// The game instructor (task 24b; rewritten in v0.63.0): the on-screen hints ("Open/close door",
// "Shove to help Nick"). The lessons are the game's own scripts/instructor_lessons.txt and the
// captions its resource/left4dead2_english.txt, both copied byte for byte from the user's
// install (tools/l4d2conv gamefile). [Data]
//
// The rules are the published instructor's ([SDK] Alien Swarm SDK c_baselesson / c_gameinstructor /
// hud_locator_target; its constants and operator names checked against L4D2's client.dll [Bin]):
//   - a lesson opens when an event passes one of its "open" rules, each opening a copy of the
//     lesson with its own variables; "close" and "success" rules run on the open copies' events,
//     "update" rules on a timer while it shows. A rule is a list of "<variable> <action>"
//     "<type> <value>" lines run in order until one fails; what was set before stays set.
//   - the highest priority shows; zero-priority lessons always may; a locked one stays.
//   - a lesson shown (1.5 s on screen) or done often enough (display_limit, success_limit) is
//     learned: never shown again. The counts are kept between games (save / restore).
// Rules are compiled when loaded: events reach only the lessons that name them.
// Where a hint is drawn is game/locator.h. Platform-independent; host-tested (instructor_test.cpp).
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <string>
#include <unordered_map>
#include <vector>

#include "locator.h"

namespace instr {

// What a rule's entity or player variable holds. Map entities are their lump index.
constexpr int kNull = -1;
constexpr int kSurvivor = 1 << 20;   // + 0 this Vita's survivor, + k + 1 bot k (userid - 1)
constexpr int kItem = 1 << 21;       // + the index of an item lying in the world (app/pickups.h)
constexpr int kWorldspawn = 1 << 22;
constexpr int kPool = (1 << 22) + 1;  // + a spit pool's number
constexpr int kWeapon = 1 << 23;     // + a held weapon's own number
constexpr int kInfected = 1 << 24;   // + the infected's uid
constexpr int kLocalPlayer = kSurvivor;
inline bool is_survivor(int h) { return h >= kSurvivor && h < kItem; }
inline bool is_item(int h) { return h >= kItem && h < kWorldspawn; }
inline bool is_pool(int h) { return h >= kPool && h < kWeapon; }
inline bool is_weapon(int h) { return h >= kWeapon && h < kInfected; }
inline bool is_infected(int h) { return h >= kInfected; }
inline bool is_map_entity(int h) { return h >= 0 && h < kSurvivor; }

// [SDK] IGameEvent: a name and fields. Players and entities are the handles above.
struct Event {
    struct Field {
        std::string key, s;
        double n = 0;
        bool str = false;
    };
    std::string name;
    std::vector<Field> fields;
    explicit Event(const char* n) : name(n) {}
    Event& set(const char* k, double v) {
        fields.push_back(Field{k, {}, v, false});
        return *this;
    }
    Event& set(const char* k, int v) { return set(k, static_cast<double>(v)); }
    Event& set(const char* k, const std::string& v) {
        fields.push_back(Field{k, v, 0, true});
        return *this;
    }
    Event& set(const char* k, const char* v) { return set(k, std::string(v ? v : "")); }
    const Field* find(const std::string& k) const {
        for (const Field& f : fields)
            if (f.key == k) return &f;
        return nullptr;
    }
};

// What the lessons ask about the world. The app's part (tests have their own).
class World {
public:
    virtual ~World() {}
    virtual bool exists(int h) = 0;                  // still there (a dead player too)
    virtual bool drawn(int h) = 0;                   // not EF_NODRAW
    virtual bool is_player(int h) = 0;
    virtual bool alive(int h) = 0;
    virtual float health(int h) = 0;
    virtual int team(int h) = 0;                     // 2 survivors, 3 infected, 0 none
    virtual void eye(int h, float out[3]) = 0;       // where its icon goes
    virtual void center(int h, float out[3]) = 0;
    virtual void forward(int h, float out[3]) = 0;
    virtual std::string classname(int h) = 0;        // as the client names it ("class C_Infected")
    virtual std::string model(int h) = 0;
    virtual std::string player_name(int h) = 0;
    virtual bool has_weapon(int h, const std::string& cls) = 0;
    virtual std::string active_weapon(int h) = 0;
    virtual int weapon_handle(int) { return kNull; }  // the weapon in hand, as an entity
    virtual bool slot_filled(int h, int slot) = 0;
    // The gun in that slot's ammo, 0..100 of what it can carry; < 0 when there is none.
    virtual float ammo_percent(int h, int slot) = 0;
    virtual float clip_percent(int h) = 0;           // the gun in hand's clip, 0..100
    virtual int use_target(int h) = 0;               // what +use would act on now
    virtual int potential_use_target(int h) = 0;     // the same at any distance seen (500 units)
    virtual std::string convar(const std::string& name) = 0;
    virtual bool occluded(const float eye[3], const float at[3], int h) = 0;
};

class Instructor {
public:
    // Parses both files (the captions file is UTF-16LE, as shipped). Returns false when the
    // lessons file has no lessons.
    bool load(const char* lessons, size_t lessons_size, const uint8_t* captions, size_t captions_size);
    // v0.66.0 another file with words for them ([Data] the update's lessons have theirs in
    // l4d360ui_tu_english.txt), after load(). How many it had.
    int add_captions(const uint8_t* captions, size_t size);
    bool loaded() const { return !lessons_.empty(); }
    // A new map or round: every open lesson closes.
    void start();
    // v0.56.0 [Bin] client.dll 0x10080a20: every lesson is enabled again, then those in group
    // "survivor_glows" are turned off while sv_disable_glow_survivors is set and those in
    // "item_glows" while sv_disable_glow_faritems is (realism sets both). An off lesson does
    // not open; open ones close.
    void set_disabled_groups(bool survivor_glows, bool item_glows);
    void event(const Event& ev, World& w);
    // Once a frame. `show` false: hidden (the menu, a map's intro).
    void update(float dt, World& w, bool show = true);

    loc::Panel& locators() { return panel_; }
    double now() const { return now_; }  // its clock (the locators' times)
    size_t lesson_count() const { return lessons_.size(); }
    size_t caption_count() const { return captions_.size(); }
    size_t open_count() const { return open_.size(); }
    const char* caption(const char* token) const;  // "#Token" or "Token"; null if missing
    // [SDK] save/game_instructor_counts.txt: each lesson's "display" and "success" counts.
    std::string save() const;
    void restore(const char* text, size_t size);
    bool counts_changed() { const bool c = changed_; changed_ = false; return c; }
    bool learned(const char* lesson) const;

    void (*log)(const char* line) = nullptr;
    void (*sound)(const char* name) = nullptr;  // a sound script to play ("Instructor.LessonStart")
    bool verbose = false;  // log lessons opening and closing (as the game's gameinstructor_verbose)

    // A lesson's variables ([SDK] lesson_variables.h, as L4D2's client names them).
    enum VarId : uint8_t {
        kLocal, kEntity1, kEntity2, kIconTarget, kHandleVars,
        kPriority = kHandleVars, kInstanceType, kFixedMax, kDisplayLimit, kSuccessLimit, kFlags, kInteger1, kInteger2,
        kVisible, kShowOccluded, kNoOffscreen, kForceCaption, kSuppressRest, kNoIconTarget, kAllowNodraw, kBumpLearned,
        kTimeoutInactive, kOpenWhenDead,
        kRange, kTimeout, kUpdateInterval, kLockDuration, kIconOffset, kDistance, kFloat1, kFloat2, kNumVars,
        kCaption = kNumVars, kCaptionColor, kCaptionParam, kGroup, kBinding, kGamepadBinding, kStartSound, kString1, kString2,
        kOnIcon, kOffIcon, kVarCount,
        kVoid = kVarCount, kNoVar
    };

private:
    enum Act : uint8_t {
        aNone, aSet, aIs, aLess, aAdd, aSubtract, aMultiply, aHasBit, aClose, aSuccess, aLock, aPresentComplete, aPresentStart,
        aPresentEnd, aDistance, aAngular, aDisplayName, aClassIs, aModelIs, aTeamIs, aHealthLess, aWeaponIs, aWeaponHas,
        aActiveWeapon, aClipLess, aAmmoLow, aAmmoFull, aAmmoEmpty, aSlot, aUseTargetIs, aGetUseTarget, aGetPotentialUse
    };
    enum Type : uint8_t { tVoid, tNumber, tString, tPlayer, tEntity, tConvar };
    struct Op {
        uint8_t var = kNoVar, act = aNone, type = tVoid, from = kNoVar;  // from: the variable the value names
        bool negate = false, literal = false;
        double n = 0;
        std::string s;
    };
    struct Rule {
        std::string name;
        std::vector<Op> ops;
    };
    struct Vars {
        double n[kNumVars] = {};
        std::string s[kVarCount - kNumVars];
    };
    struct Lesson {
        std::string name;
        Vars init;
        int team = 0, disabled = 0;
        std::vector<int> prereq;
        std::vector<std::string> prereq_names;
        std::vector<Rule> open, close, success, update, onopen;
        int displays = 0, successes = 0;
        bool active = false;  // single-active: one copy is showing this frame
    };
    struct Instance {
        int lesson = 0;
        Vars v;
        bool is_open = true, instructing = false, was_displayed = false, success_counted = false, sounded = false, played = false;
        double init_at = 0, start_at = 0, lock_at = 0, distance_at = 0, update_at = 0, on_screen_at = 0;
        float distance = 0;
        int locator = -1;
    };
    struct Use {  // a rule that listens to an event
        int lesson;
        uint8_t kind;  // 0 open, 1 close, 2 success
        int rule;
    };
    bool run(const Rule& r, Vars& v, Instance* in, const Event* ev, World& w);
    bool step(const Op& op, Vars& v, Instance* in, const Event* ev, World& w);
    bool value_handle(const Op& op, const Vars& v, const Event* ev, int* out) const;
    bool parse_op(const std::string& key, const std::string& value, Op* op);
    bool is_learned(const Lesson& L) const;
    bool prereqs_met(const Lesson& L) const;
    bool open(int lesson, const Vars& v, World& w);
    void close(size_t i);
    void succeed(Instance& in);
    bool timed_out(const Instance& in) const;
    bool should_display(const Instance& in) const;
    bool locked(const Instance& in) const;
    bool visible(const Instance& in) const;
    bool target_ok(Instance& in, World& w);
    void measure(Instance& in, World& w);
    void show(Instance& in, World& w);
    void stop(Instance& in);
    bool update_active(Instance& in, World& w);
    void update_inactive(Instance& in, World& w);
    void play(const std::string& name);
    void say(const char* fmt, ...) const;

    std::vector<Lesson> lessons_;
    std::unordered_map<std::string, std::vector<Use>> uses_;
    std::unordered_map<std::string, std::string> captions_;
    std::vector<std::string> tokens_;  // the lessons' other tokens (no "instructor" in the name)
    std::vector<Instance> open_;
    loc::Panel panel_;
    Vars scratch_;
    double now_ = 1;
    int priority_ = 0;
    bool draw_ = true, changed_ = false;
    std::string last_sound_;
    double sound_at_ = -100;
};

}  // namespace instr
