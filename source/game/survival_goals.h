// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.1.0 Survival's goals and records.
//
// [Bin] client.dll 0x102d7530: a medal for 4, 7 and 10 minutes. 0x102c5510: what the clock counts towards, by time: each player's own
// best (bots have none), the medals that lie above the lowest of those bests (all of them when somebody has none), and the team's
// record. 0x102c5980: the next one is shown; within hud_survival_target_time_range (5 s) of it each second is counted; when it is
// reached (0x102c4f60) it is told: "player_record", "team_record", or "medal" to who had not come that far before ("nomedal" to who
// had). After the last one the clock stands alone: "New Team Record!".
#pragma once

#include <stdint.h>

#include <string>
#include <vector>

namespace survival {

constexpr float kMedalTimes[3] = {240.f, 420.f, 600.f};  // bronze, silver, gold
constexpr float kCountFrom = 5.f;                        // [Bin] hud_survival_target_time_range
constexpr float kRestartDelay = 15.f;                    // [Bin] survival_round_restart_delay

int medals(float time);  // 0 none, 1 bronze, 2 silver, 3 gold

enum class Goal : uint8_t { Player, Team, Medal, Versus };
struct Target {
    Goal kind;
    float time;
    int who;  // Player: whose; Medal: 0 bronze, 1 silver, 2 gold
};
constexpr int kMaxTargets = 9;
// `best`: each player's own (0: none yet); `team`: 0: none. In versus survival (`versus` > 0) there is only the other team's time.
int targets(const float* best, int players, float team, float versus, Target out[kMaxTargets]);

struct Clock {
    // What there is to tell of this frame.
    struct Now {
        bool second = false;           // another second of the last five
        bool reached = false;          // `goal` was reached
        bool all = false;              // ...and it was the last
        Target goal{Goal::Medal, 0, 0};
    };
    void start(const Target* t, int n);
    Now update(float time);
    bool running = false, beaten = false;  // beaten: past them all
    const Target* next() const { return at_ < n_ ? &t_[at_] : nullptr; }
    float previous() const { return at_ > 0 ? t_[at_ - 1].time : 0.f; }
    float left(float time) const;  // of the way from the last goal to the next, 1 to 0

private:
    Target t_[kMaxTargets];
    int n_ = 0, at_ = 0, told_ = -1;
};

// "%02d:%02d.%02d" minutes, seconds, hundredths ([Bin] 0x102c44e0).
void clock_text(float time, char out[16]);

// This player's best times, by map and mode, and those of the teams they played in; a text file on the memory card.
class Records {
public:
    void read(const char* text, size_t size);
    std::string write() const;
    float best(const std::string& key) const;
    // True when `time` is a new best (longer).
    bool note(const std::string& key, float time);
    // The key of a team: who they are, in any order.
    static std::string team_key(const std::string& map, std::vector<std::string> names);

private:
    std::vector<std::pair<std::string, float>> v_;
};

}  // namespace survival
