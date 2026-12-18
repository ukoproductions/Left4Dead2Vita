// The game instructor (task 24b): the on-screen hints ("Open/close door", "Pry open the doors
// to escape..."). The lessons are the game's own scripts/instructor_lessons.txt and the
// captions its resource/left4dead2_english.txt, both copied byte for byte from the user's
// install (tools/l4d2conv gamefile). [Data]
//
// A lesson opens on a game event when its "open" rules pass, and holds variables (icon_target,
// integer1, float1, string1, caption, visible...). Its "update" rules run on a timer, and
// "close" and "success" rules on events. Each rule is a list of "<var> <op>" "<type> <value>"
// pairs run in order; a failed test stops that rule. The operators the lessons use are
// implemented; one that is not makes its rule fail and is logged once.
// Platform-independent; host-tested (tests/host/instructor_test.cpp).
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <string>
#include <vector>

#include "entities.h"

namespace instr {

// One hint to draw this frame.
struct Hint {
    std::string caption;   // localised, UTF-8
    std::string binding;   // e.g. "+use" (empty when the lesson shows none)
    std::string icon;      // onscreen_icon (a mod_textures.txt name, or "use_binding")
    std::string offscreen_icon;
    uint32_t color = 0xFFFFFFFFu;  // caption_color, RGBA
    int target = -1;       // entity, or ent::kPlayerEntity for the player
    float pos[3] = {0, 0, 0};
    int priority = 0;
    bool offscreen = true;  // may be drawn at the screen edge when the target is off screen
};

// What the instructor needs to know about the player this tick.
struct View {
    bool present = false;  // walking
    float eye[3] = {0, 0, 0};
    float fwd[3] = {1, 0, 0};
    float feet[3] = {0, 0, 0};
    float health = 100;
    int use_target = -1;   // ent::Effects::use_target
};

class Instructor {
public:
    // Parses both files (the captions file is UTF-16LE, as shipped). Returns false when the
    // lessons file has no lessons.
    bool load(const char* lessons, size_t lessons_size, const uint8_t* captions, size_t captions_size);
    bool loaded() const { return !lessons_.empty(); }
    // A new map (or respawn): closes every open lesson and remembers which entities can raise
    // entity_visible. Lesson counts (success_limit, display_limit) are kept for the session.
    void start(const ent::System& ents);
    // v0.56.0 [Bin] client.dll 0x10080a20: every lesson is enabled again, then those in group
    // "survivor_glows" are turned off while sv_disable_glow_survivors is set and those in
    // "item_glows" while sv_disable_glow_faritems is (realism sets both). An off lesson does
    // not open; open ones close.
    void set_disabled_groups(bool survivor_glows, bool item_glows);
    void event(const ent::GameEvent& ev, const ent::System& ents);
    void update(float dt, const View& v, const ent::System& ents);

    const std::vector<Hint>& hints() const { return hints_; }
    bool drawing() const { return draw_; }
    size_t lesson_count() const { return lessons_.size(); }
    size_t caption_count() const { return captions_.size(); }
    const char* caption(const char* token) const;  // "#Token" or "Token"; null if missing

    void (*log)(const char* line) = nullptr;
    bool verbose = false;  // log lessons opening and closing (as the game's gameinstructor_verbose)

private:
    struct Op {
        std::string var, op;   // "icon_target", "set"; "local_player", "use target is"
        bool negate = false;   // "!is"
        std::string type, value;
    };
    struct Rule {
        std::string name;      // event name ("open"/"close"/"success"), or the block's name ("update")
        std::vector<Op> ops;
    };
    struct Var {
        double n = 0;
        std::string s;
        bool is_str = false;
    };
    struct Lesson {
        std::string name;
        std::string group;  // v0.56.0 [Data] the lesson's "group"
        bool disabled = false;  // v0.56.0: its group is turned off (set_disabled_groups)
        int priority = 0, instance_type = 0, fixed_max = 1;
        int success_limit = 0, display_limit = 0;
        bool no_offscreen = false;
        std::vector<std::pair<std::string, Var>> init;  // the lesson's own keys, as variables
        std::vector<Rule> open, close, success, update;
        int successes = 0, displays = 0;
    };
    struct Instance {
        int lesson;
        std::vector<std::pair<std::string, Var>> vars;
        float opened_at = 0;
        bool counted = false;  // display counted
    };
    using Vars = std::vector<std::pair<std::string, Var>>;

    static Var* find_var(Vars& vs, const char* name);
    static const Var* find_var(const Vars& vs, const char* name);
    Var resolve(const Op& op, const Vars& vs, const ent::GameEvent* ev, const ent::System& ents) const;
    bool run(const Rule& r, Vars& vs, const ent::GameEvent* ev, const ent::System& ents) const;
    void open(int l, const ent::GameEvent* ev, const ent::System& ents);
    void say(const char* fmt, ...) const;

    std::vector<Lesson> lessons_;
    std::vector<Instance> open_;
    std::vector<std::pair<std::string, std::string>> captions_;  // token (lower case) -> text
    std::vector<std::string> visible_classes_;  // classnames entity_visible lessons test
    std::vector<int> watch_;                    // entities that can raise entity_visible
    std::vector<uint8_t> seen_;                 // per watch_: in view last time
    std::vector<Hint> hints_;
    View view_;
    float time_ = 0, next_update_ = 0;
    bool draw_ = true;
    mutable std::vector<std::string> unknown_ops_;
};

}  // namespace instr
