// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.63.0: who speaks when. The response rules (talker.h) say what a character would answer; this
// says whether they may, what it cuts off and who answers next. [SDK] ai_speech.cpp (CAI_Expresser),
// ai_expresserfollowup.cpp and ai_speechqueue.cpp (the Alien Swarm SDK), re-implemented:
//
// - a speaker says one line at a time: a line that starts stops the speaker's last one, and what
//   was queued for them is dropped;
// - the rules are told whether they are speaking (most ask "IsNotSpeaking"); a speaker is
//   speaking until the scene ends, and for the rest of the frame a line was accepted in;
// - [Bin] CTerrorPlayer::SpeakIfAllowed (server.dll 0x10344860): while a line plays, a concept of
//   a lower priority than that line's is refused;
// - "then any": of those alive within 1800 units (rr_followup_maxdist) the one whose rule scores
//   best speaks, a tie at random; "then all": everyone near with an answer; else the one named;
// - a follow-up comes its delay after the line's last sound; a negative delay is counted from
//   the line's start (people talking over each other on purpose).
// Platform-independent; host-tested (tests/host/talker_test.cpp).
#pragma once

#include <string>
#include <unordered_map>
#include <vector>

#include "talker.h"

namespace talker {

constexpr int kNobody = -100;

// [Bin] what each concept's SpeakIfAllowed call passes: 1 but for these.
int priority(const std::string& concept);

// The speakers, as the app knows them (by its own ids).
class Cast {
public:
    virtual ~Cast() {}
    virtual void speakers(std::vector<int>* ids) = 0;           // who hears "any" and "all"
    virtual int find(const std::string& name) = 0;              // kNobody if there is none
    virtual std::string name(int id) = 0;
    virtual bool alive(int id) = 0;
    virtual bool position(int id, float out[3]) = 0;
    virtual void facts(int id, Facts* out) = 0;                 // the state of the speaker and the world
    // Seconds: the whole scene, and to the end of its last sound. False: no such scene.
    virtual bool length(const Line& line, float* scene, float* speech) = 0;
    virtual void start(int id, const Line& line) = 0;           // after line.predelay
    virtual void stop(int id) = 0;                              // its line, mid-word
    virtual void fire(const Line& line) = 0;                    // the line's entity input
};

class Speech {
public:
    Speech(System& rules, Cast& cast) : rules_(rules), cast_(cast) {}
    // [Bin] SpeakIfAllowed. False: refused, or nothing to say.
    bool say(int id, const std::string& concept, const Facts& extra, int prio = 1);
    // [SDK] Speak: the same without the priority (the map's SpeakResponseConcept, follow-ups).
    bool speak(int id, const std::string& concept, const Facts& extra, int prio = 1);
    // [Bin] an event everyone saw, `issuer` in the middle of it (QueueSpeak, "any"): the best answer.
    void any(const std::string& concept, const Facts& extra, int issuer, float delay = 0);
    // v1.0.6 [Bin] the same queue for one speaker (0x1031f6bb: "RevivedByDefibrillatorDelayed" a second later).
    void after(int id, const std::string& concept, const Facts& extra, float delay);
    void update(double now);
    void clear();
    bool speaking(int id) const;
    // [Bin] the line of one who is dying: said before they count as dead, and not cut off by it.
    void last_words(int id, const std::string& concept, const Facts& extra);
    // It died, or left: silent at once.
    void hush(int id);
    // v0.66.0 it plays a part in a scene of the map for so long: nothing of its own meanwhile.
    void busy(int id, float seconds);

    uint32_t rng = 0x2545F491u;
    void (*log)(const char* line) = nullptr;

private:
    struct Voice {
        double until = 0, accepted = -1;
        int prio = 0;
        bool playing = false, last = false;
    };
    enum class To { One, Any, All };
    struct Later {
        std::string concept;
        Facts extra;
        double at = 0;
        To to = To::One;
        int target = kNobody, issuer = kNobody;
    };
    Facts gather(int id, const std::string& concept, const Facts& extra, int issuer);
    void dispatch(int id, const std::string& concept, const Line& line, const Facts& extra, int prio);
    void follow(int id, const Line& line, const Facts& extra, double at);
    void deliver(const Later& l);
    void say_log(const char* fmt, ...);

    System& rules_;
    Cast& cast_;
    std::unordered_map<int, Voice> voices_;
    std::vector<Later> queue_;
    double now_ = 0;
    int dying_ = kNobody;
};

// "key:value" items, space or comma separated.
void split_facts(const std::string& spec, Facts* out);

}  // namespace talker
