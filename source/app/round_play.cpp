// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "round_play.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../platform/log.h"

namespace demo {

using scavenge::Phase;

namespace {

constexpr uint32_t kBrightGreen = 0x00FF00FFu, kMediumGray = 0x919191FFu, kWhite = 0xFFFFFFFFu;  // [Data] clientscheme.res, and as the boards have them
constexpr float kWarnAt = 10.f;  // [Bin] hud_scavenge_timer_warning_range

Phase phase_of(const net::RoundMsg& m) { return static_cast<Phase>(m.phase); }
std::string number(int n) { return std::to_string(n); }
float toward(float t, float len) { return t <= 0 ? 0.f : t >= len ? 1.f : t / len; }

}  // namespace

void RoundPlay::init(const char* data_dir, const Hooks& h) {
    data_dir_ = data_dir;
    h_ = h;
}

// --- The host's rules ---

void RoundPlay::new_game(Kind k, bool versus_survival, int rounds, int points) {
    const net::RoundMsg was = v_;
    v_ = net::RoundMsg();
    v_.kind = k;
    memcpy(v_.team, was.team, sizeof v_.team);
    versus_survival_ = k == Kind::Survival && versus_survival;
    points_ = points > 0 ? points : 400;
    fresh_ = true;
    lost_ = false;
    restart_ = 0;
    goals_set_ = false;
    goals_ = survival::Clock();
    done_ = -1;
    sm_ = scavenge::Match();
    vm_ = versus::Match();
    if (k == Kind::Scavenge) sm_.begin(rounds);
    if (k == Kind::Versus) vm_.begin(points_);
    if (k != Kind::None) LOGI("round: a game of %s, %d rounds, %d points%s", k == Kind::Survival ? "survival" : k == Kind::Scavenge ? "scavenge" : "versus", rounds, points_,
                              versus_survival_ ? ", in teams" : "");
}

void RoundPlay::next_chapter(int points) {
    if (v_.kind != Kind::Versus) return;
    vm_.next_chapter(points_ = points > 0 ? points : 400);
    fresh_ = true;
    tell();
}

void RoundPlay::set_up(const std::string& own_mode, bool host) {
    key_ = own_mode;
    own_best_ = records_.best(key_);
    if (!host) {
        goals_set_ = false;
        done_ = -1;
        return;
    }
    if (!on()) return;
    if (self_ >= 0 && self_ < net::kMaxPlayers) v_.best[self_] = own_best_;
    std::vector<std::string> names;
    for (int s = 0; s < net::kMaxPlayers; ++s) {
        const std::string n = here_[s] && h_.name ? h_.name(s) : std::string();
        if (!n.empty()) names.push_back(n);
    }
    v_.team_best = names.size() > 1 ? records_.best(survival::Records::team_key(key_, names)) : 0.f;
    lost_ = false;
    restart_ = 0;
    goals_set_ = false;
    goals_ = survival::Clock();
    done_ = -1;
    memset(v_.kills, 0, sizeof v_.kills);
    v_.clock = 0;
    v_.wiped = false;
    v_.phase = static_cast<uint8_t>(Phase::Setup);
    if (v_.kind == Kind::Scavenge) sm_.set_up();
    fresh_ = false;
    tell();
}

void RoundPlay::seat(int slot, bool here) {
    if (slot < 0 || slot >= net::kMaxPlayers) return;
    here_[slot] = here;
    if (!here) v_.best[slot] = 0;
}

// Who comes in while the game is on: [Ours] to where fewer are, the survivors before the infected.
void RoundPlay::seat_late(int slot) {
    if (slot < 0 || slot >= net::kMaxPlayers) return;
    int in[2] = {0, 0};
    for (int s = 0; s < net::kMaxPlayers; ++s)
        if (s != slot && here_[s]) ++in[v_.team[s] == v_.survivors ? 0 : 1];
    here_[slot] = true;
    v_.best[slot] = 0;
    v_.team[slot] = static_cast<uint8_t>(halves() && in[1] < in[0] ? 1 - v_.survivors : v_.survivors);
    LOGI("round: slot %d comes in, in team %d (%s)", slot, v_.team[slot], infected(slot) ? "the infected" : "the survivors");
}

void RoundPlay::set_team(int slot, int team) {
    if (slot >= 0 && slot < net::kMaxPlayers) v_.team[slot] = team ? 1 : 0;
}

void RoundPlay::asked(int slot, const net::RoundAskMsg& m) {
    if (slot < 0 || slot >= net::kMaxPlayers) return;
    here_[slot] = true;
    v_.best[slot] = m.best;
    if (m.team < 2) v_.team[slot] = m.team;
}

void RoundPlay::can_poured(float bonus) {
    if (v_.kind == Kind::Scavenge) sm_.can(bonus);
}
void RoundPlay::defib_used() {
    if (v_.kind == Kind::Versus && !vm_.over) vm_.defib();
}
void RoundPlay::damage_done(int amount) {
    if (v_.kind == Kind::Versus && !vm_.over && amount > 0) vm_.hurt(amount);
}

void RoundPlay::lost(const int kills[net::kNetKillClasses]) {
    if (!on() || lost_ || board_up()) return;
    lost_ = true;
    for (int c = 0; c < net::kNetKillClasses; ++c) v_.kills[c] = static_cast<uint16_t>(kills && kills[c] > 0 ? (kills[c] > 65535 ? 65535 : kills[c]) : 0);
    v_.wiped = true;
    if (v_.kind == Kind::Survival) {
        v_.phase = static_cast<uint8_t>(versus_survival_ && !v_.second ? Phase::HalfOver : Phase::RoundOver);
        restart_ = survival::kRestartDelay;
        // The bests of who played the survivors; what the board shows.
        for (int s = 0; s < net::kMaxPlayers; ++s)
            if (here_[s] && !infected(s) && v_.clock > v_.best[s]) v_.best[s] = v_.clock;
    } else if (v_.kind == Kind::Scavenge) {
        sm_.lost();
        restart_ = sm_.restart_delay();
    } else if (v_.kind == Kind::Versus) {
        vm_.end(0, 0);
        restart_ = versus::kRestart;
    }
    tell();
}

void RoundPlay::won(const bool safe[4], const bool alive[4]) {
    if (v_.kind != Kind::Versus || vm_.over) return;
    int living = 0, there = 0;
    for (int i = 0; i < 4; ++i) {
        living += alive[i];
        there += alive[i] && safe[i];
        if (alive[i] && safe[i]) vm_.reach(i, 1.f, true);
    }
    vm_.end(living, there);
    restart_ = versus::kRestart;
    tell();
}

RoundPlay::Out RoundPlay::host_frame(float dt, const In& in) {
    Out out;
    if (!on()) return out;
    if (board_up()) {
        if (restart_ <= 0) return out;
        if ((restart_ -= dt) > 0) return out;
        // [Bin] 0x10270210 what follows on it.
        restart_ = 0;
        if (v_.kind == Kind::Scavenge) out.match_over = !sm_.next();
        else if (v_.kind == Kind::Versus) out.match_over = !vm_.next_half();  // the chapter is done: the app goes on to the next
        else if (versus_survival_) {
            if (!v_.second) v_.to_beat = v_.clock;
            else v_.to_beat = 0;
            v_.second = !v_.second;
            v_.survivors ^= 1;  // the sides change after each round
        }
        out.again = !out.match_over;
        if (out.again) tell();  // who plays which side from now on
        return out;
    }
    if (v_.kind == Kind::Survival) {
        if (in.survival_on) {
            if (phase_of(v_) == Phase::Setup) {
                v_.phase = static_cast<uint8_t>(Phase::Running);
                setup_ = -1;
                tell();
            }
            v_.clock = in.survival_time;
            if (versus_survival_ && v_.second && v_.to_beat > 0 && v_.clock > v_.to_beat) {  // they held out longer: that decides it
                lost(nullptr);
                v_.wiped = false;
                out.ended = true;
            }
        } else if (versus_survival_ && in.setup_time > 0) {  // [Data] mutation15.nut: 90 s, then it begins, wherever they are
            if (setup_ < 0) setup_ = in.setup_time;
            else if (setup_ > 0 && (setup_ -= dt) <= 0) setup_ = 0, out.start = true;
            v_.clock = setup_;
        }
    } else if (v_.kind == Kind::Scavenge) {
        const Phase was = sm_.phase;
        const scavenge::Match::Now n = sm_.update(dt, in.left_start, in.holding, in.cans_left, in.initial_time);
        out.start = n.started;
        out.overtime = n.overtime;
        out.extended = was == Phase::Overtime && sm_.phase == Phase::Running;
        out.tied = n.tied;
        if (n.level_changed) out.level = sm_.at_level;
        if (n.ended) {
            out.ended = true;
            restart_ = sm_.restart_delay();
        }
        v_.left = static_cast<uint8_t>(in.cans_left < 0 ? 0 : in.cans_left > 255 ? 255 : in.cans_left);
        if (sm_.phase != was) tell();
    } else if (v_.kind == Kind::Versus) {
        if (in.left_start) {
            if (phase_of(v_) == Phase::Setup) v_.phase = static_cast<uint8_t>(Phase::Running);
            for (int i = 0; i < 4; ++i)
                if (in.alive[i])
                    if (const int m = vm_.reach(i, in.way[i], in.safe[i])) out.marker = m;
        }
        v_.clock += dt;
    }
    tell();
    return out;
}

// What everybody is to see, from the rules' state.
void RoundPlay::tell() {
    net::RoundMsg m = v_;
    if (v_.kind == Kind::Scavenge) {
        m.phase = static_cast<uint8_t>(sm_.phase);
        m.second = sm_.second;
        m.survivors = static_cast<uint8_t>(sm_.survivors);
        m.clock = sm_.clock > 0 ? sm_.clock : 0.f;
        m.rounds = static_cast<uint8_t>(sm_.rounds);
        m.round = static_cast<uint8_t>(sm_.round);
        for (int r = 0; r < sm_.rounds; ++r) {
            for (int t = 0; t < 2; ++t) {
                m.half[r][t].cans = sm_.score[r][t].cans;
                m.half[r][t].time = sm_.score[r][t].time;
                m.half[r][t].played = sm_.score[r][t].played;
            }
            m.winner[r] = static_cast<uint8_t>(sm_.winner[r] < 0 ? 3 : sm_.winner[r]);
        }
    } else if (v_.kind == Kind::Versus) {
        if (vm_.over) m.phase = static_cast<uint8_t>(vm_.second ? Phase::RoundOver : Phase::HalfOver);
        else if (over(m.phase)) m.phase = static_cast<uint8_t>(Phase::Setup);
        m.second = vm_.second;
        m.survivors = static_cast<uint8_t>(vm_.survivors);
        m.tiebreak = vm_.tiebreak;
        for (int t = 0; t < 2; ++t) {
            m.campaign[t] = static_cast<uint32_t>(vm_.campaign[t]);
            m.chapter[t] = static_cast<uint32_t>(vm_.half[t].points);
            m.damage[t] = static_cast<uint16_t>(vm_.half[t].damage > 65535 ? 65535 : vm_.half[t].damage);
            m.bonus[t] = static_cast<uint16_t>(vm_.half[t].bonus);
            m.defibs[t] = static_cast<uint8_t>(vm_.half[t].defibs);
        }
        if (!vm_.over) m.chapter[vm_.survivors] = static_cast<uint32_t>(vm_.points(0, false));
        for (int i = 0; i < 4; ++i) m.way[i] = static_cast<uint8_t>((vm_.safe[i] ? 1.f : vm_.way[i]) * 100.f);
    }
    take(m, true);
}

// --- What every Vita does with it ---

void RoundPlay::heard(const net::RoundMsg& m) { take(m, false); }

void RoundPlay::take(const net::RoundMsg& m, bool own) {
    const net::RoundMsg was = v_;
    v_ = m;
    // Between two words the clock ran on by itself: a small difference is only the way the word took.
    if (!own && was.kind == m.kind && was.phase == m.phase && fabsf(was.clock - m.clock) < 0.15f) v_.clock = was.clock;
    if (was.kind != m.kind) return;
    if (over(m.phase) && !over(was.phase)) round_ended(was);
    if (phase_of(m) == Phase::Running && phase_of(was) == Phase::Setup) goals_set_ = false;
}

void RoundPlay::round_ended(const net::RoundMsg& was) {
    (void)was;
    board_ = 0;
    if (v_.kind == Kind::Survival && !infected(self_)) {
        // [Bin] 0x1028eb00 the records of who was there.
        if (!key_.empty()) records_changed_ |= records_.note(key_, v_.clock);
        std::vector<std::string> names;
        for (int s = 0; s < net::kMaxPlayers; ++s) {
            const std::string n = h_.name ? h_.name(s) : std::string();
            if (!n.empty() && !infected(s)) names.push_back(n);
        }
        if (names.size() > 1 && !key_.empty()) records_changed_ |= records_.note(survival::Records::team_key(key_, names), v_.clock);
        own_best_ = records_.best(key_);
        LOGI("survival: %.2f s, the best %.2f", static_cast<double>(v_.clock), static_cast<double>(own_best_));
    }
    if (v_.kind == Kind::Scavenge && h_.sound) h_.sound("ScavengeSB.DisplayChange");
}

void RoundPlay::goals() {
    float best[net::kMaxPlayers];
    int n = 0;
    for (int s = 0; s < net::kMaxPlayers; ++s)
        if ((s == self_ || (h_.name && !h_.name(s).empty())) && !infected(s)) best[n++] = v_.best[s];
    survival::Target t[survival::kMaxTargets];
    goals_.start(t, survival::targets(best, n, v_.team_best, versus_survival_ ? v_.to_beat : 0.f, t));
    goals_set_ = true;
    done_ = -1;
}

void RoundPlay::survival_frame(float dt) {
    if (phase_of(v_) != Phase::Running) return;
    if (!goals_set_) goals();
    flash_ += dt;
    moved_ += dt;
    if (done_ >= 0) done_ += dt;
    const survival::Clock::Now n = goals_.update(v_.clock);
    if (n.second) {
        flash_ = 0;
        if (h_.sound) h_.sound("Survival.countdown");
    }
    if (n.reached) {
        // [Bin] 0x102c4f60: a medal is news only for who had not come that far.
        const char* s = n.goal.kind == survival::Goal::Player ? "Survival.player_record"
                        : n.goal.kind == survival::Goal::Team ? "Survival.team_record"
                        : n.goal.kind == survival::Goal::Versus ? "Survival.versus_record"
                        : own_best_ < n.goal.time             ? "Survival.medal"
                                                              : nullptr;
        if (s && h_.sound) h_.sound(s);
        old_time_ = clock(n.goal.time);
        moved_ = 0;
        if (n.all) done_ = 0;
        LOGI("survival: goal %d of %.0f s reached", static_cast<int>(n.goal.kind), static_cast<double>(n.goal.time));
    }
}

void RoundPlay::frame(float dt) {
    if (!on()) return;
    const Phase p = phase_of(v_);
    if (v_.kind == Kind::Survival) {
        if (p == Phase::Running) v_.clock += dt;
        survival_frame(dt);
    } else if (v_.kind == Kind::Scavenge && (p == Phase::Setup || p == Phase::Running)) {
        const float was = v_.clock;
        v_.clock = v_.clock > dt ? v_.clock - dt : 0.f;
        // [Bin] 0x102bcb80, 0x102bc720: the last ten seconds flash, one by one.
        if (v_.clock < kWarnAt && ceilf(v_.clock) < ceilf(was)) {
            warn_ = 0;
            if (h_.sound) h_.sound(v_.clock > 0 ? "Survival.countdown" : "Scavenge.zero_time");
        }
    }
    warn_ += dt;
    board_ = board_up() ? board_ + dt : 0.f;
}

// --- What is drawn ---

ui::ResPanel& RoundPlay::panel(ui::ResPanel& p, const char* res, float wide, float tall) {
    if (!p.tried()) p.load(res, wide, tall);
    return p;
}

std::string RoundPlay::clock(float t) const {
    char b[16];
    survival::clock_text(t, b);
    return b;
}

void RoundPlay::draw(int w, int h) {
    if (!on()) return;
    if (v_.kind == Kind::Survival) {
        if (board_up()) draw_survival_board(w, h);
        else draw_survival(w, h);
    } else if (v_.kind == Kind::Scavenge) {
        draw_scavenge(w, h);
        if (board_up()) draw_scavenge_board(w, h);
    } else if (board_up()) {
        draw_versus_board(w, h);
    }
}

// [Data] scripts/hudlayout.res HudSurvivalTimer: c-220, -2, 440 x 100.
void RoundPlay::draw_survival(int w, int h) {
    ui::ResPanel& p = panel(timer_, "resource/ui/hud/hudsurvivaltimer.res", 440, 100);
    const float s = static_cast<float>(h) / 480.f, x = static_cast<float>(w) * 0.5f - 220.f * s;
    const std::string now = clock(v_.clock);
    if (!p.ok()) {  // data from before 1.1.0: the clock alone, as it was
        if (const render::HudFont* f = ui::panel_font("SurvivalNumbers")) render::hud_text(*f, roundf(x + 25.f * s), roundf(34.f * s), 0xD8D8D8FFu, now.c_str(), false);
        return;
    }
    const bool runs = phase_of(v_) == Phase::Running;
    const survival::Target* next = runs ? goals_.next() : nullptr;
    std::string icon, what, time;
    auto token = [&](const char* t, const char* a = nullptr) { return h_.text ? h_.text(t, a, nullptr) : std::string(t); };
    if (next) {
        static const char* const kMedal[3] = {"icon_bronze_medal_small", "icon_silver_medal_small", "icon_gold_medal_small"};
        static const char* const kStandard[3] = {"#L4D_SurvivalTimer_Description_Bronze", "#L4D_SurvivalTimer_Description_Silver", "#L4D_SurvivalTimer_Description_Gold"};
        time = clock(next->time);
        switch (next->kind) {
            case survival::Goal::Player: {
                icon = "icon_player_record_small";
                // Which of the players: they are counted as goals() did.
                int n = -1;
                std::string who;
                for (int k = 0; k < net::kMaxPlayers; ++k) {
                    const std::string nm = h_.name ? h_.name(k) : std::string();
                    if ((k == self_ || !nm.empty()) && !infected(k) && ++n == next->who) who = nm;
                }
                what = who.empty() ? token("#L4D_SurvivalTimer_YourBest") : token("#L4D_SurvivalTimer_DescriptionFmt", who.c_str());
                break;
            }
            case survival::Goal::Team: icon = "icon_team_record_small", what = token("#L4D_SurvivalTimer_Description_TeamRecord"); break;
            case survival::Goal::Medal: icon = kMedal[next->who], what = token(kStandard[next->who]); break;
            case survival::Goal::Versus: icon = "icon_team_record_small", what = token("#L4D360UI_VersusSurvival_TimeToBeat"); break;
        }
    } else if (!runs) {  // [Bin] 0x102c5980 before it begins: the best there is so far
        if (v_.team_best > 0) icon = "icon_team_record_small", what = token("#L4D_SurvivalTimer_TeamBest"), time = clock(v_.team_best);
        else if (own_best_ > 0) icon = "icon_player_record_small", what = token("#L4D_SurvivalTimer_YourBest"), time = clock(own_best_);
    }
    // [Data] hudanimations.txt: TargetTimeTransition, RecordTimeTransition, the flash of a counted second.
    const float gone = done_ >= 0 ? 1.f - toward(done_, 0.5f) : 1.f, move = done_ >= 0 ? toward(done_, 1.f) : 0.f;
    const float f = flash_ < 0.1f ? 0.f : toward(flash_ - 0.1f, 0.5f);
    const uint32_t c = static_cast<uint32_t>(255.f * f);
    p.text("CurrentTimeDigits", now).tint("CurrentTimeDigits", (c << 24) | 0x00FF0000u | (c << 8) | 0xFFu);
    p.at("CurrentTimeDigits", 25.f + (152.f - 25.f) * move, 36.f + (32.f - 36.f) * move);
    p.at("CurrentTimeBackground", 2.f + (130.f - 2.f) * move, 29.f + (25.f - 29.f) * move);
    p.icon("GoalImage", icon.c_str()).fade("GoalImage", gone).show("GoalImage", !icon.empty());
    p.text("TargetTimeDigits", time).fade("TargetTimeDigits", gone * (moved_ < 2.f && next ? toward(moved_, 2.f) : 1.f));
    p.text("NextGoalDescriptor", what).fade("NextGoalDescriptor", gone);
    p.text("TargetTransition", old_time_).fade("TargetTransition", done_ < 0 && moved_ < 0.75f ? 1.f - toward(moved_, 0.75f) : 0.f);
    p.at("TargetTransition", 250.f, 35.f + 150.f * toward(moved_, 1.f) * toward(moved_, 1.f));
    p.bar("Timer", next ? goals_.left(v_.clock) : runs ? 0.f : 1.f).fade("Timer", gone);
    p.fade("SurvivalTimerBackgroundImage", gone).fade("SurvivalTargetTimeBackgroundImage", gone).show("SurvivalTargetTimeBackgroundImage", !time.empty());
    p.fade("AwesomeLabel", done_ >= 0 && v_.to_beat <= 0 ? toward(done_, 1.f) : 0.f);
    p.draw(x, -2.f * s, h);
}

void RoundPlay::draw_survival_board(int w, int h) {
    const float s = static_cast<float>(h) / 480.f, wide = static_cast<float>(w) / s;
    ui::ResPanel& back = panel(board_back_, "resource/ui/fullscreensurvivalmodescoreboard.res", wide, 480);
    ui::ResPanel& p = panel(board_p_, "resource/ui/survivalmodescoreboard.res", 500, 260);
    const float x = static_cast<float>(w) * 0.5f - 250.f * s, y = 120.f * s;
    const std::string time = clock(v_.clock);
    if (!p.ok()) {
        if (const render::HudFont* f = ui::panel_font("SurvivalNumbers")) render::hud_text(*f, roundf(x), roundf(y), kWhite, time.c_str(), true);
        return;
    }
    back.show("fullscreen_survival_scoreboard", true).draw(0, 0, h);
    p.text("FinalTimeDigits", time).show("GamerCardButton", false).show("GamerCardLabel", false);
    if (versus_survival_) p.text("FinalTimeLabel", v_.second ? "#L4D360UI_VersusSurvival_SurvivorsDefeated" : "#L4D_Scavenge_TeamFlip");
    static const struct {
        const char* control;
        int cls;
    } kKills[] = {{"CommonKillsDigits", 0}, {"SmokerKillsDigits", 1}, {"BoomerKillsDigits", 2}, {"HunterKillsDigits", 3},
                  {"SpitterKillsDigits", 4}, {"JockeyKillsDigits", 5}, {"ChargerKillsDigits", 6}, {"TankKillsDigits", 7}};
    for (const auto& k : kKills) p.text(k.control, number(v_.kills[k.cls]));
    p.draw(x, y, h);
    int row = 0;
    for (int k = 0; k < net::kMaxPlayers; ++k) {
        std::string who = h_.name ? h_.name(k) : std::string();
        if (who.empty() && k != self_) continue;
        if (infected(k)) continue;
        ui::ResPanel& e = panel(entry_[row], "resource/ui/survivalmodescoreboardentry.res", 315, 20);
        const int medal = survival::medals(v_.best[k]);
        static const char* const kIcon[4] = {"", "icon_bronze_medal_small", "icon_silver_medal_small", "icon_gold_medal_small"};
        e.text("SurvivorName", who).text("SurvivorTime", v_.best[k] > 0 ? clock(v_.best[k]) : std::string("--:--.--")).icon("SurvivorMedal", kIcon[medal]).show("SurvivorMedal", medal > 0);
        e.draw(x + 5.f * s, y + (58.f + 23.f * static_cast<float>(row)) * s, h);
        ++row;
    }
}

// [Data] scripts/hudlayout.res HudScavengeTimer: c-220, 5, 440 x 100. [Bin] client.dll 0x102bcb80.
void RoundPlay::draw_scavenge(int w, int h) {
    ui::ResPanel& p = panel(scav_, "resource/ui/hud/hudscavengetimer.res", 440, 100);
    const float s = static_cast<float>(h) / 480.f, x = static_cast<float>(w) * 0.5f - 220.f * s;
    const net::RoundMsg::Half &mine = v_.half[v_.round][v_.survivors], &theirs = v_.half[v_.round][1 - v_.survivors];
    const std::string now = clock(v_.clock);
    if (!p.ok()) {
        const std::string all = now + "   " + number(mine.cans) + "/" + number(mine.cans + v_.left);
        if (const render::HudFont* f = ui::panel_font("SurvivalNumbers")) render::hud_text(*f, roundf(x + 60.f * s), roundf(20.f * s), kWhite, all.c_str(), true);
        return;
    }
    const Phase ph = phase_of(v_);
    const bool last = (ph == Phase::Running || ph == Phase::Setup) && v_.clock < kWarnAt;
    const float f = last ? (warn_ < 0.1f ? 0.f : toward(warn_ - 0.1f, 0.5f)) : 1.f;
    const uint32_t c = static_cast<uint32_t>(255.f * f);
    p.text("CurrentScavengeTimeDigits", now).tint("CurrentScavengeTimeDigits", 0xFF0000FFu | (c << 16) | (c << 8));
    p.text("CurrentScoreDigits", number(mine.cans)).text("ItemsRemainingDigits", number(mine.cans + v_.left));
    p.text("ScoreToBeatDigits", number(theirs.cans)).show("ScoreToBeatDigits", v_.second).show("ScoreToBeatLabel", v_.second);
    p.show("ScavengeTimeToBeatBackgroundImage", v_.second).show("ScavengeTimeToBeatBackgroundFill", v_.second).show("SplatterTopRight", v_.second);
    // Overtime: the clock's place pulses red.
    p.fade("CurrentTimeBackgroundOverlay", ph == Phase::Overtime ? 0.5f * (0.5f + 0.5f * sinf(warn_ * 6.2831853f)) : 0.f);
    p.draw(x, 5.f * s, h);
}

// [Bin] client.dll 0x102e0120.
void RoundPlay::draw_scavenge_board(int w, int h) {
    ui::ResPanel& p = panel(scav_board_, "resource/ui/scavengemodescoreboard.res", 354, 200);
    ui::ResPanel& r = panel(scav_round_, "resource/ui/scavengeroundpanel.res", 24, 44);
    const float s = static_cast<float>(h) / 480.f, x = static_cast<float>(w) * 0.5f - 177.f * s, y = 95.f * s;
    const int me = team_of(self_), them = 1 - me;
    const net::RoundMsg::Half &a = v_.half[v_.round][me], &b = v_.half[v_.round][them];
    const int win = v_.winner[v_.round];
    auto token = [&](const char* t, const std::string& v = std::string()) { return h_.text ? h_.text(t, v.empty() ? nullptr : v.c_str(), nullptr) : std::string(t); };
    int wins[2] = {0, 0};
    for (int k = 0; k < v_.rounds; ++k)
        for (int t = 0; t < 2; ++t) wins[t] += v_.winner[k] == t || v_.winner[k] == 2;
    std::string info, tip;
    if (!v_.second) {
        info = token(!v_.left ? "#L4D_Scavenge_Map_Cleared" : v_.wiped ? "#L4D_Scavenge_Survivors_Wiped" : "#L4D_Scavenge_Time_Expired");
        tip = token("#L4D_Scavenge_TeamFlip");
    } else {
        info = token(win == 2 ? "#L4D_Scavenge_Tie" : win == me ? "#L4D_Scavenge_RoundWon" : "#L4D_Scavenge_RoundLost");
        if (phase_of(v_) == Phase::MatchOver) {
            tip = token(wins[me] == wins[them] ? "#L4D_Scavenge_MatchTied" : wins[me] > wins[them] ? "#L4D_Scavenge_MatchWon" : "#L4D_Scavenge_MatchLost");
        } else {
            const int first = win == 2 ? 1 - v_.survivors : 1 - win;  // the loser begins
            tip = token(first == me ? "#L4D_Scavenge_YouFirst" : "#L4D_Scavenge_EnemyFirst", number(v_.round + 2));
        }
    }
    if (!p.ok() || !r.ok()) {
        if (const render::HudFont* f = ui::panel_font("SurvivalNumbers")) {
            render::hud_text(*f, roundf(x), roundf(y), kWhite, info.c_str(), true);
            render::hud_text(*f, roundf(x), roundf(y + 40.f * s), kWhite, (number(a.cans) + " : " + number(b.cans)).c_str(), true);
        }
        return;
    }
    p.text("RoundInfoMessage", info).text("RoundTipMessage", tip);
    p.text("RoundLabel", token("#L4D_Scavenge_Round_Current") + " " + number(v_.round + 1)).text("RoundLimitLabel", token("#L4D_Scavenge_RoundLimit", number(v_.rounds)));
    p.show("XboxIconYourTeam", false).show("XboxIconEnemyTeam", false);
    p.draw(x, y, h);
    auto box = [&](float bx, int mine, int theirs, int winner) {
        const uint32_t lit = kBrightGreen;
        r.text("RoundFirstTeamScore", mine < 0 ? std::string() : number(mine)).text("RoundSecondTeamScore", theirs < 0 ? std::string() : number(theirs));
        r.tint("RoundFirstTeamScore", winner == 3 ? kWhite : winner == me || winner == 2 ? lit : kMediumGray);
        r.tint("RoundSecondTeamScore", winner == 3 ? kWhite : winner == them || winner == 2 ? lit : kMediumGray);
        r.draw(x + bx * s, y + 80.f * s, h);
    };
    static const float kAt[scavenge::kMaxRounds] = {170, 192, 213, 234, 255};
    for (int k = 0; k < v_.rounds; ++k) {
        const net::RoundMsg::Half &m = v_.half[k][me], &t = v_.half[k][them];
        box(kAt[k], m.played ? m.cans : -1, t.played ? t.cans : -1, v_.winner[k]);
    }
    const bool done = phase_of(v_) == Phase::MatchOver;
    box(300.f, wins[me], wins[them], !done ? 3 : wins[me] == wins[them] ? 2 : wins[me] > wins[them] ? me : them);
    // As many cans each: the times decide, on a panel of their own ([Bin] it opens a moment later).
    if (v_.second && a.cans == b.cans && board_ > 1.f) {
        ui::ResPanel& q = panel(tie_, "resource/ui/scavengetiebreakerpanel.res", 320, 150);
        q.show("TieBreakerPanel", true).text("YourTeamTime", clock(a.time)).text("EnemyTeamTime", clock(b.time));
        q.tint("YourTeamTime", win == me || win == 2 ? kBrightGreen : kMediumGray).tint("EnemyTeamTime", win == them || win == 2 ? kBrightGreen : kMediumGray);
        q.text("TieBreakerMethodLabel", !a.cans ? token("#L4D_Scavenge_TieBreaker_Description_Zero")
                                        : a.cans == 1 ? token("#L4D_Scavenge_TieBreaker_Description_Singular")
                                                      : token("#L4D_Scavenge_TieBreaker_Description", number(a.cans)));
        q.draw(x, y + 90.f * s, h);
    }
}

// [Data] versusmodescoreboard.res: c-300, c-50, 600 x 220, a half for each team.
void RoundPlay::draw_versus_board(int w, int h) {
    ui::ResPanel& p = panel(vs_, "resource/ui/versusmodescoreboard.res", 600, 220);
    const float s = static_cast<float>(h) / 480.f, x = static_cast<float>(w) * 0.5f - 300.f * s, y = static_cast<float>(h) * 0.5f - 50.f * s;
    const int me = team_of(self_), them = 1 - me;
    auto sum = [&](int t) { return static_cast<int>(v_.campaign[t] + v_.chapter[t]); };
    if (!p.ok()) {
        if (const render::HudFont* f = ui::panel_font("SurvivalNumbers")) render::hud_text(*f, roundf(x + 60.f * s), roundf(y), kWhite, (number(sum(me)) + " : " + number(sum(them))).c_str(), true);
        return;
    }
    p.text("CampaignScore_Yours_Score", number(sum(me))).text("CampaignScore_Enemy_Score", number(sum(them)));
    p.draw(x, y, h);
    for (int side = 0; side < 2; ++side) {
        const int t = side ? them : me;
        ui::ResPanel& q = panel(side ? vs_right_ : vs_left_, "resource/ui/versusmodescoreboard_survivor.res", 235, 100);
        const bool played = v_.second || t == v_.survivors;
        const int bonus = v_.bonus[t], fine = v_.defibs[t] * versus::kDefibCost, all = static_cast<int>(v_.chapter[t]);
        const std::string none = h_.text ? h_.text("#L4D_VSScoreboard_Unplayed", nullptr, nullptr) : std::string("-");
        q.text("Category_Completion_Score", played ? number(all - bonus + fine > 0 ? all - bonus + fine : 0) : none);
        q.text("Category_SurvivalBonus_Score", number(bonus)).show("Category_SurvivalBonus_Score", played && bonus > 0).show("Category_SurvivalBonus", played && bonus > 0);
        q.text("Category_DefibPenalty_Score", "-" + number(fine)).show("Category_DefibPenalty_Score", played && fine > 0).show("Category_DefibPenalty", played && fine > 0);
        q.text("Category_Chapter_Score", played ? number(all) : none);
        const float px = x + (side ? 305.f : 73.f) * s, py = y + 47.f * s;
        q.draw(px, py, h);
        // CVersusModeLevelProgressBar: a bar for each survivor of who is or was playing them.
        for (int i = 0; i < 4 && t == v_.survivors; ++i) {
            const float bx = px + 60.f * s, by = py + (8.f + 7.f * static_cast<float>(i)) * s;
            render::hud_rect(bx, by, 158.f * s, 4.f * s, 0x000000A0u);
            render::hud_rect(bx, by, 158.f * s * static_cast<float>(v_.way[i]) * 0.01f, 4.f * s, t == me ? 0xFFC861FFu : 0x8C7349FFu);
        }
    }
    p.draw_label("TeamYours", x, y, h);  // [Data] their boxes reach into the pictures'
    p.draw_label("TeamEnemy", x, y, h);
    if (v_.tiebreak && board_ > 1.f) {
        ui::ResPanel& q = panel(vs_tie_, "resource/ui/versusmodescoreboard_tiebreak.res", 280, 150);
        const bool mine = v_.damage[me] > v_.damage[them];
        q.text("YourTeamDamage", number(v_.damage[me])).text("EnemyTeamDamage", number(v_.damage[them]));
        q.show("YourTeamBonus", mine).show("EnemyTeamBonus", !mine);
        q.draw(x + 160.f * s, y + 50.f * s, h);
    }
}

// v1.1.0 [Data] resource/ui/versusmodeembeddedscoreboard.res and scavengemodeembeddedscoreboard.res, where scoreboard.res has them.
void RoundPlay::draw_embedded(int h, float top) {
    const float s = static_cast<float>(h) / 480.f;
    const int me = team_of(self_), them = 1 - me;
    if (v_.kind == Kind::Versus) {
        ui::ResPanel& p = panel(in_table_, "resource/ui/versusmodeembeddedscoreboard.res", 354, 140);
        if (!p.ok()) return;
        const float x = 13.f * s, y = top + 20.f * s;
        const int t = v_.survivors;
        const int fine = v_.defibs[t] * versus::kDefibCost, way = static_cast<int>(v_.chapter[t]) - v_.bonus[t] + fine;
        p.text("TeamYourScoreSurvivors", number(static_cast<int>(v_.campaign[me] + v_.chapter[me])));
        p.text("TeamEnemyScoreSurvivors", number(static_cast<int>(v_.campaign[them] + v_.chapter[them])));
        p.text("CompletionAmountLabel", number(way > 0 ? way : 0));
        p.show("XboxIconYourTeam", false).show("XboxIconEnemyTeam", false);
        p.draw(x, y, h);
        for (int i = 0; i < 4; ++i) {  // [Data] bar_x 10, bar_y 10, bar_w 235, bar_h 4, bar_gap 3; bar_color VersusBrown
            const float bx = x + 65.f * s, by = y + (98.f + 7.f * static_cast<float>(i)) * s;
            render::hud_rect(bx, by, 235.f * s, 4.f * s, 0x000000A0u);
            render::hud_rect(bx, by, 235.f * s * static_cast<float>(v_.way[i]) * 0.01f, 4.f * s, 0x817259FFu);
        }
    } else if (v_.kind == Kind::Scavenge) {
        ui::ResPanel& p = panel(in_table_, "resource/ui/scavengemodeembeddedscoreboard.res", 354, 140);
        ui::ResPanel& r = panel(scav_round_, "resource/ui/scavengeroundpanel.res", 24, 44);
        if (!p.ok() || !r.ok()) return;
        const float x = 18.f * s, y = top + 25.f * s;
        auto token = [&](const char* t, const std::string& v = std::string()) { return h_.text ? h_.text(t, v.empty() ? nullptr : v.c_str(), nullptr) : std::string(t); };
        p.text("RoundLabel", token("#L4D_Scavenge_Round_Current") + " " + number(v_.round + 1)).text("RoundLimitLabel", token("#L4D_Scavenge_RoundLimit", number(v_.rounds)));
        p.show("XboxIconYourTeam", false).show("XboxIconEnemyTeam", false);
        p.draw(x, y, h);
        int wins[2] = {0, 0};
        auto box = [&](float bx, float by, int mine, int theirs, int winner) {
            r.text("RoundFirstTeamScore", mine < 0 ? std::string() : number(mine)).text("RoundSecondTeamScore", theirs < 0 ? std::string() : number(theirs));
            r.tint("RoundFirstTeamScore", winner == 3 ? kWhite : winner == me || winner == 2 ? kBrightGreen : kMediumGray);
            r.tint("RoundSecondTeamScore", winner == 3 ? kWhite : winner == them || winner == 2 ? kBrightGreen : kMediumGray);
            r.draw(x + bx * s, y + by * s, h);
        };
        static const float kAt[scavenge::kMaxRounds] = {140, 161, 182, 203, 224};
        for (int k = 0; k < v_.rounds && k < scavenge::kMaxRounds; ++k) {
            const net::RoundMsg::Half &a = v_.half[k][me], &b = v_.half[k][them];
            for (int t = 0; t < 2; ++t) wins[t] += v_.winner[k] == t || v_.winner[k] == 2;
            box(kAt[k], 79, a.played || (k == v_.round && v_.survivors == me) ? a.cans : -1, b.played || (k == v_.round && v_.survivors == them) ? b.cans : -1, v_.winner[k]);
        }
        box(275, 78, wins[me], wins[them], 3);
    }
}

}  // namespace demo
