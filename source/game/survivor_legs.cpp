// v0.48: the survivor bots' legs. See survivor_legs.h and docs/SPEC_survivor_bots.md.
#include "survivor_legs.h"

#include <string.h>

namespace sbot {

namespace {

float frand(uint32_t* s) {  // 0..1, xorshift32
    uint32_t x = *s ? *s : 1u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *s = x;
    return static_cast<float>(x & 0xffffff) / 16777215.f;
}

// [Bin] a human counts as near enough to have caught up with once one was seen within this long.
constexpr float kSeenRecently = 0.5f;
// [Bin] CoverFriendInCombat: a friend farther than this is walked to.
constexpr float kCoverWalk = 75.f;
// [Bin] MoveOn: the regroup range is sb_separation_danger_max_range plus this; and a bot that
// has not seen a teammate for kLostSight seconds regroups.
constexpr float kMoveOnRegroupPad = 48.f;
constexpr float kLostSight = 3.f;
// [Bin] Retreat ends once the threat is this many times its danger range away, or has not been
// seen for this long.
constexpr float kRetreatSafe = 1.5f, kRetreatUnseen = 1.f;
// [Bin] a pipe bomb's danger range.
constexpr float kBombRange = 425.f;
constexpr int kBomb = -2;  // Retreat's subject
// [Bin] Wait with no duration waits this long.
constexpr float kWaitDefault = 10.f;
// [Bin] MoveOn looks for a battlefield every 3 to 5 s, and after BattleStations found no
// station, again after 5 to 10 s.
constexpr float kBattleCheckMin = 3.f, kBattleCheckMax = 5.f;
constexpr float kNoStationMin = 5.f, kNoStationMax = 10.f;
// [Ours] at the station: within this of its centre.
constexpr float kAtStation = 32.f;

}  // namespace

const char* legs_name(Legs l) {
    switch (l) {
    case Legs::StayClose: return "StayClose";
    case Legs::Wait: return "Wait";
    case Legs::MoveOn: return "MoveOn";
    case Legs::Regroup: return "Regroup";
    case Legs::Retreat: return "Retreat";
    case Legs::CoverFriendInCombat: return "CoverFriendInCombat";
    case Legs::BattleStations: return "BattleStations";
    case Legs::CoverOrphan: return "CoverOrphan";
    default: return "?";
    }
}

float regroup_range(int character, const Tuning& t) { return t.danger_min_range + 10.f * static_cast<float>(character); }

void LegsBrain::reset() { depth_ = 0; }

void LegsBrain::push(Legs k, float now, const LegsSense& s) {
    if (depth_ >= kDepth) return;
    Frame& f = stack_[depth_++];
    f = Frame();
    f.kind = k;
    f.start = now;
    if (k == Legs::StayClose) {  // [Bin] its first contained behaviour: Wait (MoveOn only on an all-bot team)
        f.child = Legs::Wait;
        f.until = now + kWaitDefault;
    }
    if (k == Legs::Retreat) f.subject_id = s.bomb && s.bomb_dist < kBombRange ? kBomb : s.threat_id;
    if (k == Legs::CoverOrphan) f.subject_id = s.orphan_id;
}

void LegsBrain::update(const LegsSense& s, const Tuning& t, uint32_t* rng, LegsOut* out) {
    *out = LegsOut();
    if (depth_ == 0) push(Legs::StayClose, s.now, s);
    if (s.down) return;  // [Bin] StayClose does nothing while its bot is incapacitated or pinned

    Frame& f = stack_[depth_ - 1];
    const bool near_human_seen = s.teammate_seen_ago < kSeenRecently;
    auto done = [&](const char* why) {
        out->reason = why;
        if (depth_ > 1) --depth_;
    };
    auto suspend_for = [&](Legs k, const char* why) {
        out->reason = why;
        push(k, s.now, s);
    };
    // StayClose: a human fighting while this bot is not.
    // [Bin] one test, "in position to support", decides both entering CoverFriendInCombat (from
    // StayClose) and leaving it: the friend within sb_neighbor_range, a threat in sight while the
    // friend fights, and the friend in sight. (v0.49: separate tests had the bots flip between
    // the two every frame, 530 times in one c1m1 log, spinning on the spot.)
    auto in_position = [&]() {
        return s.human && s.human_dist < t.neighbor_range && (!s.human_in_combat || (s.threat && s.threat_visible)) && near_human_seen;
    };
    auto wants_cover = [&]() {
        return s.human && s.human_alive && s.human_in_combat && !s.in_combat && !s.move_on && s.human_reachable && !in_position();
    };

    // [Bin] what a bot backs off from: a pipe bomb, then the most dangerous infected.
    auto wants_retreat = [&]() {
        return (s.bomb && s.bomb_dist < kBombRange) || (s.threat && s.threat_dangerous && s.threat_visible && s.threat_dist < s.danger_range);
    };

    switch (f.kind) {
    case Legs::StayClose:
        if (s.move_on) {  // ChangeTo: StayClose is replaced
            f = Frame();
            f.kind = Legs::MoveOn;
            f.start = s.now;
            out->reason = "Near the end saferoom: moving on";
            return;
        }
        if (wants_retreat()) {
            suspend_for(Legs::Retreat, "Retreating from dangerous threat!");
            return;
        }
        if (s.human && s.human_alive && s.human_dist > regroup_range(s.character, t) && s.human_reachable) {
            suspend_for(Legs::Regroup, "I'm too far away from the closest human survivor");
            out->speak = "SurvivorBotRegroupWithTeam";
            return;
        }
        if (wants_cover()) {
            suspend_for(Legs::CoverFriendInCombat, "Moving to assist human in combat");
            return;
        }
        if (f.child == Legs::Wait && s.now >= f.until) f.child = Legs::kCount;  // "Wait duration elapsed"
        return;  // standing

    case Legs::Wait:
        if (s.now >= f.until) done("Wait duration elapsed");
        return;

    case Legs::Regroup:
        if (!s.human || !s.human_alive) {
            done("No reachable teammates left alive");
            return;
        }
        if (s.human_dist < regroup_range(s.character, t) && near_human_seen) {
            out->speak = "SurvivorBotHasRegroupedWithTeam";
            done("Near our team again");
            return;
        }
        out->move = LegsOut::To;
        memcpy(out->to, s.human_pos, sizeof out->to);
        return;

    case Legs::CoverFriendInCombat:
        if (!s.human) {
            done("Friend is gone");
            return;
        }
        if (!s.human_alive) {
            out->speak = "SurvivorBotFriendDiedBeforeSupportArrived";
            done("Friend is dead");
            return;
        }
        if (!s.human_in_combat) {
            done("Friend is no longer in combat");
            return;
        }
        if (!s.human_reachable) {
            out->speak = "SurvivorBotCantSupportUnreachableFriend";
            done("Friend is not reachable");
            return;
        }
        if (!s.in_combat && in_position()) {
            done("In position to assist friend in combat");
            return;
        }
        if (s.human_dist > kCoverWalk) {
            out->move = LegsOut::To;
            memcpy(out->to, s.human_pos, sizeof out->to);
        }
        return;

    case Legs::Retreat: {
        if (f.subject_id == kBomb) {
            if (!s.bomb) {
                done("Threat is gone");
                return;
            }
            if (s.bomb_dist > kBombRange * kRetreatSafe) {
                done("Retreated a safe distance");
                return;
            }
            out->move = LegsOut::Away;
            memcpy(out->to, s.bomb_pos, sizeof out->to);
            out->range = kBombRange;
            return;
        }
        if (!s.threat) {
            done("Threat is gone");
            return;
        }
        if (s.threat_id != f.subject_id) {
            if (!s.threat_dangerous) {
                done("Threat is gone");
                return;
            }
            f.subject_id = s.threat_id;  // "Changing retreat threat to more dangerous threat"
        }
        if (s.threat_unseen > kRetreatUnseen) {
            out->speak = "SurvivorBotRetreatedOutOfSight";
            done("Retreated out of sight of threat");
            return;
        }
        if (s.threat_dist > s.danger_range * kRetreatSafe) {
            done("Retreated a safe distance");
            return;
        }
        out->move = LegsOut::Away;
        memcpy(out->to, s.threat_pos, sizeof out->to);
        out->range = s.danger_range;
        return;
    }

    case Legs::MoveOn: {
        // [Bin] in this order: a battlefield, a friend in combat, an orphan, too far from the
        // closest human, the team out of sight, then the pace.
        if (s.now >= f.next_check) {
            f.next_check = s.now + kBattleCheckMin + (kBattleCheckMax - kBattleCheckMin) * frand(rng);
            if (s.in_battlefield) {
                suspend_for(Legs::BattleStations, "I've entered a battlefield");
                out->speak = "SurvivorBotMovingToBattleStation";
                return;
            }
        }
        if (s.human && s.human_alive && s.human_in_combat && !s.in_combat && s.human_reachable && !in_position()) {
            suspend_for(Legs::CoverFriendInCombat, "A friend is in combat and I'm not - moving to assist");
            return;
        }
        if (s.orphan && s.orphan_alive && s.orphan_reachable) {
            suspend_for(Legs::CoverOrphan, "A friend is orphaned, and I'm the closest to him");
            return;
        }
        const bool too_far = s.human && s.human_alive && s.human_reachable && s.human_dist > t.danger_max_range + kMoveOnRegroupPad;
        const bool lost = s.human && s.human_alive && s.human_reachable && s.teammate_seen_ago > kLostSight;
        if (too_far || lost) {
            suspend_for(Legs::Regroup, too_far ? "I'm too far away from the closest human survivor" : "I've lost sight of the team");
            out->speak = "SurvivorBotRegroupWithTeam";
            return;
        }
        // [Bin] the pace: with sb_allow_leading 0 a bot ahead of the humans stops for 1 to 2 s.
        if (s.now < f.until) return;  // "Pace == STOP"
        if (!t.allow_leading && s.flow_self > kNoFlow && s.flow_lead > kNoFlow && s.flow_self > s.flow_lead) {
            f.until = s.now + 1.f + frand(rng);
            return;
        }
        if (s.goal) {
            out->move = LegsOut::To;
            memcpy(out->to, s.goal_pos, sizeof out->to);
        }
        return;
    }

    case Legs::BattleStations: {
        // [Ours] the battle ends for the bots when neither it nor the human is in the arena (the
        // game ends it on the finale's and the director's own states, not built yet).
        if (!s.in_battlefield && !s.human_in_battlefield) {
            done("The battle is over, move on");
            return;
        }
        auto give_up = [&](const char* why) {
            done(why);
            // MoveOn checks again after 5 to 10 s.
            if (depth_ > 0 && stack_[depth_ - 1].kind == Legs::MoveOn)
                stack_[depth_ - 1].next_check = s.now + kNoStationMin + (kNoStationMax - kNoStationMin) * frand(rng);
        };
        if (!s.station) {
            give_up("No practical battlestation found");
            return;
        }
        if (!s.station_reachable) {
            give_up("No path to battlestation");
            return;
        }
        float dx = s.station_pos[0] - s.self_pos[0], dy = s.station_pos[1] - s.self_pos[1];
        if (dx * dx + dy * dy > kAtStation * kAtStation) {
            out->move = LegsOut::To;
            memcpy(out->to, s.station_pos, sizeof out->to);
        }
        return;
    }

    case Legs::CoverOrphan:
        if (!s.orphan || s.orphan_id != f.subject_id) {
            done("Orphan is gone");
            return;
        }
        if (!s.orphan_alive) {
            out->speak = "SurvivorBotOrphanedFriendDiedBeforeReunite";
            done("Orphan is dead");
            return;
        }
        if (s.orphan_dist < t.neighbor_range && s.orphan_seen) {
            out->speak = "SurvivorBotReunitedWithOrphanedFriend";
            done("Reunited with orphaned friend");
            return;
        }
        if (!s.orphan_still) {
            done("The orphan is no longer an orphan");
            return;
        }
        if (!s.orphan_reachable) {
            out->speak = "SurvivorBotOrphanedFriendBecameUnreachable";
            done("The orphan is no longer reachable");
            return;
        }
        out->move = LegsOut::To;
        memcpy(out->to, s.orphan_pos, sizeof out->to);
        return;

    default:
        return;
    }
}

}  // namespace sbot
