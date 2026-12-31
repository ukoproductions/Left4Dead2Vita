// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.48: the survivor bots' legs. See survivor_legs.h and docs/SPEC_survivor_bots.md.
#include "survivor_legs.h"

#include <math.h>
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
// [Bin] StayClose covers a human farther than this; CoverFriendInCombat walks to one farther than that.
constexpr float kCoverFrom = 36.f, kCoverWalk = 75.f;
// [Bin] escorting, MoveOn lets the closest human get this much farther ahead than it follows them; and a bot that
// has not seen a teammate for kLostSight seconds regroups.
constexpr float kEscortSlack = 48.f;
constexpr float kLostSight = 3.f;
constexpr float kOrphanFor = 3.f;  // [Bin] MoveOn: a human on their own for longer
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
// [Bin] MoveOn's own way (0x1039cb30) is looked at every 1 to 2 s; the one to the rescue vehicle every 3.
constexpr float kWayMin = 1.f, kWayMax = 2.f, kVehicleWay = 3.f;
constexpr float kVehicleRange = 300.f;  // [Bin] sb_rescue_vehicle_loading_range

float between(uint32_t* s, float lo, float hi) { return lo + (hi - lo) * frand(s); }

float dist3(const float a[3], const float b[3]) {
    const float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return sqrtf(x * x + y * y + z * z);
}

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
    case Legs::ApproachElevator: return "ApproachElevator";
    case Legs::MeetRescueVehicle: return "MeetRescueVehicleArrival";
    case Legs::EnterRescueVehicle: return "EnterRescueVehicle";
    default: return "?";
    }
}

float regroup_range(int character, const Tuning& t) { return t.danger_min_range + 10.f * static_cast<float>(character); }

float escort_range(const LegsSense& s, const Tuning&) { return s.versus ? 180.f : s.scavenge ? 120.f : 150.f; }

void LegsBrain::reset() { depth_ = 0; }

void LegsBrain::push(Legs k, float now, int subject) {
    if (depth_ >= kDepth) return;
    Frame& f = stack_[depth_++];
    f = Frame();
    f.kind = k;
    f.start = now;
    f.subject_id = subject;
    if (k == Legs::StayClose) {  // [Bin] its first contained behaviour: Wait (MoveOn only on an all-bot team)
        f.child = Legs::Wait;
        f.until = now + kWaitDefault;
    }
}

// [SDK] ChangeTo: another behaviour in this one's place.
void LegsBrain::change(Legs k, float now, LegsOut* out, const char* why) {
    if (depth_) --depth_;
    push(k, now, -1);
    out->reason = why;
    if (k == Legs::MeetRescueVehicle) out->speak = "SurvivorBotMovingToRescueVehicle";
    if (k == Legs::EnterRescueVehicle) out->speak = "SurvivorBotEnteringRescueVehicle";
}

// [Bin] 0x103be0b0: on along the way out, or not yet? Near the end saferoom nothing holds a bot back; before
// that it does not run ahead of the humans, nor away from the team.
bool LegsBrain::walk_on(const LegsSense& s, const Tuning& t, uint32_t* rng, Frame* f) const {
    auto hold = [&]() {  // [Bin] 0x103be070
        if (!s.versus && !t.allow_leading) f->until = s.now + between(rng, 1.f, 2.f);
    };
    const LegsMate* lead = s.lead_human >= 0 ? &s.mate[s.lead_human] : nullptr;
    if ((lead && !s.left_start) || !s.begun) {
        hold();
        return false;
    }
    const LegsMate *closest = nullptr, *farthest = nullptr, *busy = nullptr;
    for (int k = 0; k < s.mates; ++k) {
        const LegsMate& m = s.mate[k];
        if (!closest || m.dist < closest->dist) closest = &m;
        if (!farthest || m.dist > farthest->dist) farthest = &m;
        if (m.strained && (!busy || m.dist < busy->dist)) busy = &m;
    }
    if (closest && closest->flow > s.flow && closest->dist > t.danger_max_range) return true;
    if (s.near_exit || s.escaping) return true;
    if (farthest && farthest->flow < s.flow && farthest->dist > t.danger_max_range && (!farthest->down || s.can_reach(farthest->id))) {
        hold();
        return false;
    }
    if (!s.versus && !s.hurries && s.now >= f->next_look) {
        const LegsMate* leader = s.leader >= 0 ? &s.mate[s.leader] : nullptr;
        if (s.fired_ago < 1.f && (!closest || (closest->dist < t.separation_range && (!leader || leader->dist < t.danger_max_range)))) hold();
        if (busy && busy->dist < t.separation_range) hold();
        f->next_look = s.now + between(rng, 0.25f, 1.f);
    }
    if (lead) {
        float rear = lead->flow;
        if (rear > s.flow && s.threat_calm_witch && s.threat_unseen < 3.f && s.threat_visible) return true;  // past her
        for (int k = 0; k < s.mates; ++k) {
            const LegsMate& m = s.mate[k];
            if (&m != lead && m.human && dist3(m.pos, lead->pos) < 150.f && m.flow < rear) rear = m.flow;
        }
        if (s.flow + 100.f >= rear) hold();
    }
    return s.now >= f->until;
}

void LegsBrain::update(const LegsSense& s, const Tuning& t, uint32_t* rng, LegsOut* out) {
    *out = LegsOut();
    if (depth_ == 0) push(Legs::StayClose, s.now, -1);
    if (s.down) return;  // [Bin] StayClose does nothing while its bot is incapacitated or pinned

    Frame& f = stack_[depth_ - 1];
    const LegsMate* human = s.closest_human();
    const bool seen_lately = s.teammate_seen_ago < kSeenRecently;
    auto done = [&](const char* why) {
        if (depth_ > 1) {
            --depth_;
            out->reason = why;
        } else {
            change(Legs::StayClose, s.now, out, why);  // [Ours] the bottom one ended: the bot is not left without legs
        }
    };
    auto suspend_for = [&](Legs k, int subject, const char* why) {
        out->reason = why;
        push(k, s.now, subject);
    };
    auto regroup = [&](int subject, const char* why) {
        suspend_for(Legs::Regroup, subject, why);
        out->speak = "SurvivorBotRegroupWithTeam";
    };
    auto go_to = [&](const LegsMate& m) {
        out->move = LegsOut::To;
        memcpy(out->to, m.pos, sizeof out->to);
        out->whom = m.id;
        out->area = m.area;
    };
    auto go_there = [&](const float to[3], int area) {
        out->move = LegsOut::To;
        memcpy(out->to, to, sizeof out->to);
        out->area = area;
    };
    // [Bin] one test, "in position to support" (0x1038ebc0), decides both entering CoverFriendInCombat (from
    // MoveOn) and leaving it: the friend within sb_neighbor_range, a threat in sight while the friend fights,
    // and the friend in sight. [Ours] StayClose asks it too, which the game does not: there the bot changes to
    // the cover and back ten times a second, standing still either way.
    auto in_position = [&](const LegsMate& m) {
        return m.dist < t.neighbor_range && (!m.in_combat || (s.threat && s.threat_visible)) && m.in_sight;
    };
    // [Bin] the rescue is coming, or here, and this bot may go (0x1038fc40): one that escorts humans waits for the
    // first of them to go there.
    const bool may_board = !s.escorting || s.humans_at_vehicle > 0;
    const LegsMate* leader = s.leader >= 0 ? &s.mate[s.leader] : nullptr;
    const bool join = leader && leader->platform >= 0 && leader->platform != s.platform;
    const bool bomb_near = s.bomb && s.bomb_dist < kBombRange * kRetreatSafe;

    auto move_on = [&]() {  // [Bin] 0x103c0790, in this order
        if (!s.vehicle_comes && !s.tank && s.now >= f.next_check) {
            f.next_check = s.now + between(rng, kBattleCheckMin, kBattleCheckMax);
            if (s.in_battlefield) {
                suspend_for(Legs::BattleStations, -1, "I've entered a battlefield");
                out->speak = "SurvivorBotMovingToBattleStation";
                return;
            }
        }
        if (s.mates && !s.on_ladder) {
            if (s.free) {
                if (!s.scavenge && !s.versus) {
                    const LegsMate* m = nullptr;  // [Ours] the closest in a straight line; the game goes by the way there
                    for (int k = 0; k < s.mates; ++k) {
                        const LegsMate& q = s.mate[k];
                        if (q.in_combat && !in_position(q) && (!m || q.dist < m->dist)) m = &q;
                    }
                    if (m && (m->human || !(s.near_exit || s.escaping)) && s.can_reach(m->id))
                        return suspend_for(Legs::CoverFriendInCombat, m->id, "A friend is in combat and I'm not - moving to assist");
                    if (s.orphan && s.orphan_alive && s.orphan_human && s.orphan_for > kOrphanFor && !s.escorting && s.orphan_reachable)
                        return suspend_for(Legs::CoverOrphan, s.orphan_id, "A friend is orphaned, and I'm the closest to him");
                }
                const float far = s.escorting ? escort_range(s, t) + kEscortSlack : t.danger_max_range;
                if (human && human->dist > far && s.can_reach(human->id)) return regroup(human->id, "I'm too far away from the closest human survivor");
            }
            if (s.teammate_seen_ago > kLostSight)
                for (int k = 0; k < s.mates; ++k)
                    if (s.can_reach(s.mate[k].id)) return regroup(LegsOut::kPlace, "I've lost sight of the team");
            if (join) return suspend_for(Legs::ApproachElevator, -1, "Joining team leader on a platform");
        }
        if ((!s.escorting || s.human_in_room) && s.goal && walk_on(s, t, rng, &f)) {
            go_there(s.goal_pos, s.goal_area);
            out->again_lo = kWayMin;
            out->again_hi = kWayMax;
            return;
        }
        out->paused = true;
    };

    switch (f.kind) {
    case Legs::StayClose:  // [Bin] 0x103c00d0, in this order
        if (s.near_exit) return change(Legs::MoveOn, s.now, out, "Near the end saferoom: moving on");
        if (bomb_near) return suspend_for(Legs::Retreat, kBomb, "Retreating from nearby pipe bomb!");
        if (s.vehicle_comes && may_board && s.rescue) return change(Legs::MeetRescueVehicle, s.now, out, "Moving to meet the incoming rescue vehicle");
        if (s.escaping && may_board && s.rescue) return change(Legs::EnterRescueVehicle, s.now, out, "The rescue vehicle is here!!!");
        if (join) return suspend_for(Legs::ApproachElevator, -1, "Joining team leader on a platform");
        if (s.threat && s.threat_dangerous && s.threat_visible && s.threat_dist < s.danger_range && !(s.threat_common && s.escaping))
            return suspend_for(Legs::Retreat, s.threat_id, "Retreating from dangerous threat!");
        if (human && human->dist > regroup_range(s.character, t) && s.can_reach(human->id))
            return regroup(human->id, "I'm too far away from the closest human survivor");
        if (!s.scavenge && s.free && human && human->dist > kCoverFrom && human->in_combat && !s.in_combat && !s.escaping && !in_position(*human) &&
            s.can_reach(human->id))
            return suspend_for(Legs::CoverFriendInCombat, human->id, "Moving to assist human in combat");
        if (s.bots_only) {  // v1.1.0 [Bin] what StayClose contains on a team of nothing but bots
            if (f.child == Legs::Wait) f.child = Legs::kCount, f.until = 0;
            return move_on();
        }
        if (f.child == Legs::Wait && s.now >= f.until) f.child = Legs::kCount;  // "Wait duration elapsed"
        return;  // standing

    case Legs::Wait:
        if (s.now >= f.until) done("Wait duration elapsed");
        return;

    case Legs::Regroup: {  // [Bin] 0x103be740
        const LegsMate* m = s.find(f.subject_id);
        if (!m) {  // whoever can be reached, the closest one
            for (int k = 0; k < s.mates; ++k)
                if ((!m || s.mate[k].dist < m->dist) && s.can_reach(s.mate[k].id)) m = &s.mate[k];
            if (!m) return done("No reachable teammates left alive");
            f.subject_id = m->id;
        }
        // The very distance that began it ends it (0x103c00d0), so at the edge of the range a bot changes to and
        // fro, in the game too.
        const float near = s.escorting ? escort_range(s, t) : regroup_range(s.character, t);
        if (!s.off_ground && m->dist < near && seen_lately) {
            if (!s.escorting) out->speak = "SurvivorBotHasRegroupedWithTeam";
            return done("Near our team again");
        }
        return go_to(*m);
    }

    case Legs::ApproachElevator:  // [Bin] 0x103bf440
        if (!leader) return done("No leader");
        if (leader->platform < 0) return done("Leader not on an elevator");
        if (leader->platform == s.platform) return done("I'm on the elevator with the team leader");
        return go_to(*leader);

    case Legs::CoverFriendInCombat: {
        const LegsMate* m = s.find(f.subject_id);
        if (!m) {
            out->speak = "SurvivorBotFriendDiedBeforeSupportArrived";
            return done("Friend is dead");
        }
        if (!m->in_combat) return done("Friend is no longer in combat");
        if (!s.can_reach(m->id)) {
            out->speak = "SurvivorBotCantSupportUnreachableFriend";
            return done("Friend is not reachable");
        }
        if (!s.in_combat && in_position(*m)) return done("In position to assist friend in combat");
        if (m->dist > kCoverWalk) go_to(*m);
        return;
    }

    case Legs::Retreat: {
        if (f.subject_id == kBomb) {
            if (!s.bomb) return done("Threat is gone");
            if (!bomb_near) return done("Retreated a safe distance");
            out->move = LegsOut::Away;
            memcpy(out->to, s.bomb_pos, sizeof out->to);
            out->range = kBombRange;
            return;
        }
        if (!s.threat) return done("Threat is gone");
        if (s.threat_id != f.subject_id) {
            if (!s.threat_dangerous) return done("Threat is gone");
            f.subject_id = s.threat_id;  // "Changing retreat threat to more dangerous threat"
        }
        if (s.threat_dist > s.danger_range * kRetreatSafe) return done("Retreated a safe distance");
        // v0.66.1 [Bin] (0x103bda30) a timer of its own, from the start of the retreat. The caller's
        // threat_unseen had often run out by then, and the bot flipped between this and StayClose.
        if (f.seen_at < 0 || s.threat_visible) f.seen_at = s.now;
        if (s.now - f.seen_at > kRetreatUnseen) {
            out->speak = "SurvivorBotRetreatedOutOfSight";
            return done("Retreated out of sight of threat");
        }
        out->move = LegsOut::Away;
        memcpy(out->to, s.threat_pos, sizeof out->to);
        out->range = s.danger_range;
        return;
    }

    case Legs::MoveOn: return move_on();

    case Legs::BattleStations: {  // [Bin] 0x103bb8f0
        if (s.vehicle_comes) {
            if (may_board && s.rescue) return change(Legs::MeetRescueVehicle, s.now, out, "Moving to meet the incoming rescue vehicle");
            return done("The battle is over, move on");
        }
        if (s.escaping && may_board && s.rescue) return change(Legs::EnterRescueVehicle, s.now, out, "The rescue vehicle is here!!!");
        if (s.tank) return done("A Tank is coming");
        if (s.off_mesh) return done("I'm off the mesh");
        auto give_up = [&](const char* why) {
            done(why);
            // MoveOn checks again after 5 to 10 s.
            if (depth_ > 0 && stack_[depth_ - 1].kind != Legs::BattleStations) stack_[depth_ - 1].next_check = s.now + between(rng, kNoStationMin, kNoStationMax);
        };
        if (!s.station) return give_up("No practical battlestation found");
        if (!s.station_reachable) return give_up("No path to battlestation");
        if (!s.at_station) go_there(s.station_pos, s.station_area);
        return;
    }

    case Legs::CoverOrphan:
        if (!s.orphan || s.orphan_id != f.subject_id) return done("Orphan is gone");
        if (!s.orphan_alive) {
            out->speak = "SurvivorBotOrphanedFriendDiedBeforeReunite";
            return done("Orphan is dead");
        }
        if (s.orphan_dist < t.neighbor_range && s.orphan_seen) {
            out->speak = "SurvivorBotReunitedWithOrphanedFriend";
            return done("Reunited with orphaned friend");
        }
        if (!s.orphan_still) return done("The orphan is no longer an orphan");
        if (!s.orphan_reachable) {
            out->speak = "SurvivorBotOrphanedFriendBecameUnreachable";
            return done("The orphan is no longer reachable");
        }
        go_there(s.orphan_pos, -1);
        out->whom = s.orphan_id;
        return;

    case Legs::MeetRescueVehicle: {  // [Bin] 0x103bbf20
        if (s.escaping) return change(Legs::EnterRescueVehicle, s.now, out, "The rescue vehicle is here!!!");
        if (!s.rescue) return done("No loading area for rescue vehicle found!");
        if (dist3(s.self_pos, s.meet_pos) < kVehicleRange) return;  // it waits there
        go_there(s.meet_pos, s.meet_area);
        out->again_lo = out->again_hi = kVehicleWay;
        return;
    }

    case Legs::EnterRescueVehicle:  // [Bin] 0x103bc0c0
        if (!s.rescue) return done("No loading area for rescue vehicle found!");
        if (s.in_rescue) {
            if (s.humans_at_vehicle > 0) return;
            return change(Legs::StayClose, s.now, out, "Leaving vehicle with humans");
        }
        go_there(s.rescue_pos, s.rescue_area);
        out->again_lo = out->again_hi = kVehicleWay;
        return;

    default:
        return;
    }
}

}  // namespace sbot
