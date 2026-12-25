// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.43: the response system ("talker"): who says what, when a map or the game asks a character
// to speak a concept. Clean-room, from the public SDK's description of the response rules
// format and matching ([SDK] response_rules.txt's own header documents the grammar) and the
// game's data ([Data] scripts/talker/*.txt, copied by sndconv). No code copied.
//
// A query is a set of facts (concept, who, map, contexts, ...). Every rule whose required
// criteria all match is a candidate; the highest score (sum of the matched criteria's weights)
// wins, ties at random. Its response group picks one response (scene or sound), and the rule's
// ApplyContext entries are set on the speaker or the world. Responses may carry "fire <target>
// <input> <delay>" (entity I/O) and "then <who> <concept> <contexts> <delay>" (a follow-up line).
// Platform-independent; host-tested (tests/host/talker_test.cpp).
#pragma once

#include <stdint.h>

#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

#include "map_scene.h"

namespace talker {

struct Fact {
    std::string key, value;
};
using Facts = std::vector<Fact>;

// What a response asks the game to do.
struct Line {
    std::string speaker;           // the speaker's talker name (as asked)
    std::string rule, group;       // for the log
    bool scene = false;            // true: `what` is a scene file (.vcd); false: a sound script
    std::string what;              // empty: say nothing (a matched rule with nothing to say)
    float predelay = 0;            // seconds before speaking
    bool has_fire = false;
    std::string fire_target, fire_input, fire_param;
    float fire_delay = 0;          // seconds after the line starts
    bool has_then = false;
    std::string then_who, then_concept, then_contexts;
    float then_delay = 0;          // seconds after the line ends
    float score = 0;               // v0.63.0 the matched criteria's weights
    std::string apply;             // v0.63.0 the rule's contexts, set once the line is said
    bool to_world = false;
};

class System {
public:
    // Reads the talker files (read(path, &text) with paths like "scripts/talker/x.txt"); every
    // file named in `roots` and those they #include. Returns false if none could be read.
    bool load(const std::function<bool(const std::string& path, std::string* text)>& read, const std::vector<std::string>& roots);
    size_t rules() const { return rules_.size(); }
    size_t criteria() const { return crit_.size(); }
    size_t responses() const;

    // Picks the response for `speaker` (its talker name: "Gambler", "orator", ...) to the facts
    // (which must include "concept"). The speaker's and the world's contexts are added (the
    // world's with the "world" prefix). False when no rule matches or the odds say no.
    bool speak(const std::string& speaker, Facts facts, Line* out);
    // v0.63.0 the two halves of it: the answer alone (whoever would answer best is asked first),
    // and what saying it sets.
    bool find(const std::string& speaker, Facts facts, Line* out);
    void said(const std::string& speaker, const Line& line);

    // Contexts: "key:value:duration,..." (duration in seconds, 0 or absent = for good).
    void apply_contexts(const std::string& speaker, const std::string& spec, bool world);
    void set_context(const std::string& speaker, const std::string& key, const std::string& value, float duration);
    void advance(float dt) { time_ += dt; }
    void reset_contexts();  // a new map: the world's and the speakers' contexts are cleared [Ours]
    std::string context(const std::string& speaker, const std::string& key) const;  // "" if unset

    uint32_t rng = 0x12345679u;
    std::function<void(const char*)> log;
    bool verbose = false;  // log every query's winning rule
    // v0.63.3: tests only: score every rule, as before the concept index.
    void set_reference_scan(bool on) { reference_ = on; }

private:
    struct Matcher {
        // A string test, or up to two numeric bounds.
        bool numeric = false, negate = false;
        std::string text;
        int nb = 0;
        int op[2] = {0, 0};  // 1 <, 2 <=, 3 >, 4 >=, 5 ==
        float v[2] = {0, 0};
    };
    struct Criterion {
        std::string name, key;
        Matcher m;
        float weight = 1;
        bool required = false;
        std::vector<std::string> any_of;  // a { A B C } set: matches if any member does
        // v0.67.0 worked out once all files are read (index_rules).
        std::vector<int> any;     // any_of's criteria, those there are
        int fact = -1;            // key's number in fact_ids_
        bool is_num = false;      // m.text reads as a number
        float num = 0;
    };
    struct Response {
        bool scene = false, none = false;
        std::string what;
        float predelay_lo = 0, predelay_hi = 0, odds = 100, weight = 1;
        bool speakonce = false, used = false;
        bool has_fire = false, has_then = false;
        std::string fire_target, fire_input, fire_param, then_who, then_concept, then_contexts;
        float fire_delay = 0, then_delay = 0;
    };
    struct Group {
        std::string name;
        std::vector<Response> r;
        bool norepeat = false, sequential = false, permitrepeats = false, disabled = false;
        int next = 0;
    };
    struct Rule {
        std::string name;
        std::vector<int> crit;
        std::vector<std::string> groups;
        std::string apply;
        bool to_world = false, matchonce = false, disabled = false;
    };
    struct Ctx {
        std::string value;
        float until = -1;  // < 0: for good
    };

    bool parse(const std::string& text, const std::function<bool(const std::string&, std::string*)>& read, int depth);
    Matcher make_matcher(const std::string& s) const;
    bool test(const Matcher& m, const std::string& value) const;
    bool crit_matches(int c, const Facts& f, int depth) const;
    // v0.67.0 one query's facts by their key's number, each read as a number once, and what each criterion said.
    struct Known {
        const std::string* value = nullptr;
        uint32_t query = 0;                  // of an older query: no such fact in this one
        bool read = false, is_num = false;
        float num = 0, lead = 0;             // the value as a whole number text, and as atof() reads it
    };
    bool holds(int c, int depth);
    void look_up(const Facts& f);
    int find_crit(const std::string& name) const;
    int pick(Group& g);
    float frand();

    std::vector<Criterion> crit_;
    std::unordered_map<std::string, int> crit_index_;  // lower-case name
    std::vector<Group> groups_;
    std::unordered_map<std::string, int> group_index_;
    std::vector<Rule> rules_;
    // v0.63.3: the rules by the concept they require (lower case), and those requiring none, each
    // in rule order. A rule outside the query's concept fails its required concept criterion, so
    // find() leaves it out without scoring it.
    void index_rules();
    std::unordered_map<std::string, std::vector<int>> by_concept_;
    std::vector<int> any_concept_;
    std::unordered_map<std::string, int> fact_ids_;  // the keys the criteria ask for, lower case
    std::vector<Known> known_;
    std::vector<uint32_t> said_;  // by criterion: query_ * 2, and 1 more for yes; anything else: not asked yet
    uint32_t query_ = 0;
    bool reference_ = false;
    std::unordered_map<std::string, float> enums_;      // "enum::name" lower-case
    std::unordered_map<std::string, std::unordered_map<std::string, Ctx>> ctx_;  // speaker ("" = world) -> key -> value
    float time_ = 0;
};

// The scene table sndconv writes (scenes/lines.txt; before 0.63.0 scenes.txt): per scene file, its
// length and the sound scripts its speak events play ([SDK] the scene image's summary).
class Scenes {
public:
    bool load(const char* text, size_t size);
    struct Sound {  // v0.63.0 "<script>" or "<script>@<ms>@<actor>": when it comes and who speaks it
        std::string name, actor;
        float at = 0;
        bool timed = false;
    };
    struct Scene {
        float seconds = 0;
        float speech = 0;  // v0.63.0 to the end of its last sound ([SDK] lastspeech_msecs; 0 an older table)
        std::vector<Sound> sounds;
    };
    const Scene* find(const std::string& file) const;  // any case, either slash
    size_t count() const { return map_.size(); }
    // v0.66.0 what a scene that a map plays itself holds: who has a part, its sounds and the points that
    // set off the map's outputs ("=<actor>" and "!<output>@<ms>@<actor>" in the table), or that the game has
    // no such scene (length -1). False: the table does not know it (made before 0.66.0).
    bool map_scene(const std::string& file, mapscene::Info* out) const;

private:
    std::unordered_map<std::string, Scene> map_;
    std::unordered_map<std::string, mapscene::Info> of_maps_;
};

std::string normalize_scene(const std::string& file);  // lower case, forward slashes

}  // namespace talker
