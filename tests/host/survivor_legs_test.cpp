// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.48: the survivor bots' legs (source/game/survivor_legs.*): which behaviour runs when, from
// the [Bin] structure in docs/SPEC_survivor_bots.md. v0.66.3: the team as a list; platforms, the rescue
// vehicle, the walk to the end saferoom.
#include <cmath>
#include <cstring>

#include "survivor_legs.h"
#include "test.h"

namespace {

using sbot::Legs;
using sbot::LegsOut;

sbot::LegsMate& add(sbot::LegsSense* s, int id, bool human, float dist, float flow) {
    sbot::LegsMate& m = s->mate[s->mates++];
    m.id = id;
    m.human = human;
    m.dist = m.pos[0] = dist;
    m.flow = flow;
    m.in_sight = true;
    m.area = 100 + id;
    return m;
}

// A bot (flow 1000) and a human, `dist` away and 500 farther on.
sbot::LegsSense near_human(float dist) {
    sbot::LegsSense s;
    s.flow = 1000.f;
    add(&s, 0, true, dist, 1500.f);
    s.human = s.lead_human = s.leader = 0;
    return s;
}

// ... on the way out: near the end saferoom.
sbot::LegsSense near_exit(float dist) {
    sbot::LegsSense s = near_human(dist);
    s.near_exit = true;
    s.goal = true;
    s.goal_pos[0] = 5000.f;
    s.goal_area = 77;
    return s;
}

struct Bot {
    sbot::Tuning t;
    sbot::LegsBrain b;
    uint32_t rng = 1;
    LegsOut o;
    Legs run(const sbot::LegsSense& s) {
        b.update(s, t, &rng, &o);
        return b.current();
    }
    bool said(const char* what) const { return o.speak && strcmp(o.speak, what) == 0; }
    bool because(const char* why) const { return o.reason && strcmp(o.reason, why) == 0; }
};

bool never(void*, int) { return false; }

}  // namespace

TEST(legs_stand_still_until_the_human_strays_past_the_regroup_range) {
    Bot k;
    // Character 2 (Coach): 200 + 20 = 220.
    CHECK_NEAR(sbot::regroup_range(2, k.t), 220.f, 1e-4f);
    sbot::LegsSense s = near_human(210.f);
    s.character = 2;
    CHECK(k.run(s) == Legs::StayClose);
    CHECK(k.o.move == LegsOut::Stand);
    s.mate[0].dist = 230.f;
    s.now = 1.f;
    CHECK(k.run(s) == Legs::Regroup);
    CHECK(k.said("SurvivorBotRegroupWithTeam"));
    // Regrouping: walks to the human until within range with a teammate seen.
    k.run(s);
    CHECK(k.o.move == LegsOut::To);
    CHECK_EQ(k.o.whom, 0);
    CHECK_EQ(k.o.area, 100);
    CHECK_NEAR(k.o.to[0], 210.f, 1e-4f);  // where near_human(210) put them
    s.mate[0].dist = 150.f;
    s.teammate_seen_ago = 2.f;  // in range but not in sight: keeps going
    CHECK(k.run(s) == Legs::Regroup);
    s.teammate_seen_ago = 0.1f;
    s.off_ground = true;  // on a ladder: it goes on
    CHECK(k.run(s) == Legs::Regroup);
    s.off_ground = false;
    CHECK(k.run(s) == Legs::StayClose);
    CHECK(k.because("Near our team again"));
}

TEST(legs_unreachable_human_is_not_regrouped_with) {
    Bot k;
    sbot::LegsSense s = near_human(900.f);
    s.reach = never;
    CHECK(k.run(s) == Legs::StayClose);
}

// v0.66.3 it goes to whom it set off for, also when somebody else is closer now.
TEST(legs_regroup_with_the_one_they_set_off_for) {
    Bot k;
    sbot::LegsSense s = near_human(900.f);
    add(&s, 3, true, 1500.f, 0.f);
    CHECK(k.run(s) == Legs::Regroup);
    s.mate[1].dist = 100.f;
    s.human = 1;
    CHECK(k.run(s) == Legs::Regroup);
    CHECK_EQ(k.o.whom, 0);
    // They are gone: the closest who can be reached.
    s.mate[0] = s.mate[1];
    s.mate[0].dist = 700.f;
    s.mates = 1;
    s.human = s.lead_human = s.leader = 0;
    CHECK(k.run(s) == Legs::Regroup);
    CHECK_EQ(k.o.whom, 3);
    s.mates = 0;
    s.human = s.lead_human = s.leader = -1;
    CHECK(k.run(s) == Legs::StayClose);
    CHECK(k.because("No reachable teammates left alive"));
}

TEST(legs_cover_a_human_in_combat_then_stop_in_position) {
    Bot k;
    sbot::LegsSense s = near_human(150.f);  // within the regroup range
    s.mate[0].in_combat = true;
    CHECK(k.run(s) == Legs::CoverFriendInCombat);
    // Not seen: walks over (farther than 75).
    s.mate[0].in_sight = false;
    k.run(s);
    CHECK(k.o.move == LegsOut::To);
    // In sight within sb_neighbor_range, but no threat in sight while the friend fights: not
    // yet in position. [Bin]
    s.mate[0].in_sight = true;
    CHECK(k.run(s) == Legs::CoverFriendInCombat);
    // With a threat in sight too: in position, and StayClose (the same test) stays put.
    s.threat = true;
    s.threat_visible = true;
    CHECK(k.run(s) == Legs::StayClose);
    for (int i = 0; i < 5; ++i) CHECK(k.run(s) == Legs::StayClose);
    // The bot fighting itself never sets off to cover.
    s.in_combat = true;
    CHECK(k.run(s) == Legs::StayClose);
}

TEST(legs_retreat_from_a_dangerous_threat_until_safe_or_out_of_sight) {
    Bot k;
    sbot::LegsSense s = near_human(100.f);
    s.threat = true;
    s.threat_id = 7;
    s.threat_dangerous = true;
    s.threat_visible = true;
    s.danger_range = 125.f;
    s.threat_dist = 30.f;
    s.threat_pos[1] = 30.f;
    CHECK(k.run(s) == Legs::Retreat);
    k.run(s);
    CHECK(k.o.move == LegsOut::Away);
    CHECK_NEAR(k.o.to[1], 30.f, 1e-4f);
    s.threat_dist = 125.f * 1.5f + 1.f;
    CHECK(k.run(s) == Legs::StayClose);
    CHECK(k.because("Retreated a safe distance"));
    // Not dangerous: no retreat.
    s.threat_dist = 30.f;
    s.threat_dangerous = false;
    CHECK(k.run(s) == Legs::StayClose);
}

TEST(legs_retreat_from_a_pipe_bomb_and_give_up_on_a_threat_gone_from_view) {
    Bot k;
    sbot::LegsSense s = near_human(100.f);
    s.bomb = true;
    s.bomb_pos[0] = 60.f;
    s.bomb_dist = 60.f;
    CHECK(k.run(s) == Legs::Retreat);
    k.run(s);
    CHECK(k.o.move == LegsOut::Away);
    CHECK_NEAR(k.o.to[0], 60.f, 1e-4f);
    // Gone off: back to the team.
    s.bomb = false;
    CHECK(k.run(s) == Legs::StayClose);
    // A threat out of sight for more than a second: no longer backed off from.
    s.threat = s.threat_dangerous = s.threat_visible = true;
    s.threat_id = 3;
    s.danger_range = 450.f;
    s.threat_dist = 200.f;
    CHECK(k.run(s) == Legs::Retreat);
    s.now = 10.f;
    k.run(s);
    s.threat_visible = false;
    s.now = 10.5f;
    CHECK(k.run(s) == Legs::Retreat);
    s.now = 11.1f;
    CHECK(k.run(s) == Legs::StayClose);
    CHECK(k.said("SurvivorBotRetreatedOutOfSight"));
    // v0.66.3 [Bin] one it does not see does not start a retreat.
    CHECK(k.run(s) == Legs::StayClose);
}

// v0.66.1 the second out of sight is counted from the start of the retreat: a threat lost from view at once made
// a bot turn round and back again with every thought.
TEST(legs_retreat_lasts_at_least_a_second_from_a_threat_it_loses_sight_of) {
    Bot k;
    sbot::LegsSense s = near_human(100.f);
    s.threat = s.threat_dangerous = s.threat_visible = true;
    s.threat_id = 3;
    s.danger_range = 450.f;
    s.threat_dist = 200.f;
    s.now = 3.f;
    CHECK(k.run(s) == Legs::Retreat);
    s.threat_visible = false;
    s.threat_unseen = 5.f;
    float left = -1;
    for (int i = 1; i < 20; ++i) {
        s.now = 3.f + 0.1f * static_cast<float>(i);
        if (k.run(s) != Legs::Retreat && left < 0) left = s.now;
    }
    CHECK(left >= 4.f);
}

TEST(legs_move_on_near_the_end_saferoom_and_nothing_holds_them_back) {
    Bot k;
    sbot::LegsSense s = near_exit(100.f);
    CHECK(k.run(s) == Legs::MoveOn);
    CHECK_EQ(k.b.depth(), 1);  // a change, not a suspension
    k.run(s);
    CHECK(k.o.move == LegsOut::To);
    CHECK_NEAR(k.o.to[0], 5000.f, 1e-4f);
    CHECK_EQ(k.o.area, 77);
    CHECK_EQ(k.o.whom, static_cast<int>(LegsOut::kPlace));
    // v0.66.3 [Bin] ahead of the human it goes on all the same: into the room, however long they take.
    s.flow = 2600.f;
    for (int i = 0; i < 50; ++i) {
        s.now = 10.f + 0.1f * static_cast<float>(i);
        CHECK(k.run(s) == Legs::MoveOn);
        CHECK(k.o.move == LegsOut::To);
    }
    // Too far from the human (past 600, [Bin]): regroups, then carries on moving on.
    s.mate[0].dist = 610.f;
    CHECK(k.run(s) == Legs::Regroup);
    s.mate[0].dist = 100.f;
    CHECK(k.run(s) == Legs::MoveOn);
    // A human still in the starting saferoom, or a round that has not begun: it stands, its way kept.
    s.left_start = false;
    k.run(s);
    CHECK(k.o.move == LegsOut::Stand && k.o.paused);
    s.left_start = true;
    s.begun = false;
    k.run(s);
    CHECK(k.o.move == LegsOut::Stand && k.o.paused);
}

// v0.66.3 the same behaviour before the end saferoom is near ([Bin] 0x103be0b0; a bot gets there once it has
// been close to the exit and went back).
TEST(legs_moving_on_far_from_the_exit_do_not_run_ahead) {
    Bot k;
    sbot::LegsSense s = near_exit(100.f);
    CHECK(k.run(s) == Legs::MoveOn);
    s.near_exit = false;
    s.flow = 1300.f;  // 200 behind them: on
    s.now = 10.f;
    k.run(s);
    CHECK(k.o.move == LegsOut::To);
    s.flow = 1410.f;  // within 100 of them: it stands for 1 to 2 s
    s.now = 11.f;
    k.run(s);
    CHECK(k.o.move == LegsOut::Stand && k.o.paused);
    s.flow = 1300.f;
    s.now = 11.9f;
    k.run(s);
    CHECK(k.o.move == LegsOut::Stand);
    s.now = 13.1f;
    k.run(s);
    CHECK(k.o.move == LegsOut::To);
    // Another human close behind the first counts as well.
    add(&s, 3, true, 120.f, 1350.f);
    s.now = 20.f;
    k.run(s);
    CHECK(k.o.move == LegsOut::Stand);
    s.mate[1].pos[0] = 400.f;  // too far from the first
    s.now = 23.f;
    k.run(s);
    CHECK(k.o.move == LegsOut::To);
    // A teammate left far behind is waited for, one far ahead is run after.
    s.mate[1].human = false;
    s.mate[1].dist = 650.f;
    s.mate[1].flow = 400.f;
    s.now = 24.f;
    k.run(s);
    CHECK(k.o.move == LegsOut::Stand);
    s.mate[1].flow = 1900.f;
    s.mate[0].dist = 660.f;
    s.human = -1;  // (nobody to regroup with)
    s.now = 24.1f;
    k.run(s);
    CHECK(k.o.move == LegsOut::To);
    // Somebody close by is fighting: it waits.
    sbot::LegsSense q = near_exit(100.f);
    q.near_exit = false;
    q.now = 40.f;
    q.mate[0].strained = true;
    k.run(q);
    CHECK(k.o.move == LegsOut::Stand && k.o.paused);
}

// v0.66.3 the team leader stands on a lift or a ferry: they join them there ([Bin] 0x103bf440).
// v1.1.0 [Bin] on a team of nothing but bots (everybody plays the infected) StayClose contains MoveOn: they set off by
// themselves once the round is on, wait for one that is left behind, and still back away from what is dangerous.
TEST(legs_of_a_team_of_bots_alone_go_on_by_themselves) {
    Bot k;
    sbot::LegsSense s;
    s.flow = 1000.f;
    s.versus = true;
    s.goal = true;
    s.goal_pos[0] = 5000.f;
    s.goal_area = 77;
    add(&s, 1, false, 90.f, 1050.f);
    s.leader = 0;
    s.now = 1.f;
    CHECK(k.run(s) == Legs::StayClose);
    CHECK(k.o.move == LegsOut::Stand);  // with a person among them it would wait for that one
    s.bots_only = true;
    s.begun = false;
    k.run(s);
    CHECK(k.o.move == LegsOut::Stand && k.o.paused);
    s.begun = true;
    CHECK(k.run(s) == Legs::StayClose);
    CHECK(k.o.move == LegsOut::To && k.o.area == 77);
    s.mate[0].dist = 650.f, s.mate[0].flow = 300.f;
    k.run(s);
    CHECK(k.o.move == LegsOut::Stand && k.o.paused);
    s.mate[0].dist = 90.f, s.mate[0].flow = 1050.f;
    s.threat = s.threat_dangerous = s.threat_visible = true;
    s.threat_id = 5;
    s.threat_dist = 100.f;
    s.danger_range = 300.f;
    CHECK(k.run(s) == Legs::Retreat);
}

TEST(legs_join_the_leader_on_a_platform) {
    Bot k;
    sbot::LegsSense s = near_human(150.f);
    s.mate[0].platform = 40;
    CHECK(k.run(s) == Legs::ApproachElevator);
    CHECK(k.because("Joining team leader on a platform"));
    k.run(s);
    CHECK(k.o.move == LegsOut::To);
    CHECK_EQ(k.o.whom, 0);
    s.platform = 41;  // on another one
    CHECK(k.run(s) == Legs::ApproachElevator);
    s.platform = 40;
    CHECK(k.run(s) == Legs::StayClose);
    CHECK(k.because("I'm on the elevator with the team leader"));
    CHECK(k.run(s) == Legs::StayClose);
    // The leader is itself, or stands on firm ground: nothing to join.
    s.platform = -1;
    s.leader = -1;
    CHECK(k.run(s) == Legs::StayClose);
    s.leader = 0;
    s.mate[0].platform = -1;
    CHECK(k.run(s) == Legs::StayClose);
    // Moving on, they join them as well; the leader gets off: back to it.
    Bot n;
    sbot::LegsSense q = near_exit(150.f);
    CHECK(n.run(q) == Legs::MoveOn);
    q.mate[0].platform = 40;
    CHECK(n.run(q) == Legs::ApproachElevator);
    q.mate[0].platform = -1;
    CHECK(n.run(q) == Legs::MoveOn);
    CHECK(n.because("Leader not on an elevator"));
}

// v0.66.3 a finale's end ([Bin] 0x103bbf20, 0x103bc0c0).
TEST(legs_meet_the_rescue_vehicle_and_get_in) {
    Bot k;
    sbot::LegsSense s = near_human(100.f);
    s.escorting = true;
    s.rescue = true;
    s.rescue_pos[0] = 4000.f;
    s.meet_pos[0] = 3000.f;
    s.rescue_area = 8;
    s.meet_area = 9;
    s.vehicle_comes = true;
    CHECK(k.run(s) == Legs::StayClose);  // it waits for the first human to go there
    s.humans_at_vehicle = 1;
    CHECK(k.run(s) == Legs::MeetRescueVehicle);
    CHECK(k.said("SurvivorBotMovingToRescueVehicle"));
    k.run(s);
    CHECK(k.o.move == LegsOut::To);
    CHECK_NEAR(k.o.to[0], 3000.f, 1e-4f);
    CHECK_EQ(k.o.area, 9);
    s.self_pos[0] = 2750.f;  // close enough: it waits there
    k.run(s);
    CHECK(k.o.move == LegsOut::Stand);
    s.vehicle_comes = false;
    s.escaping = true;
    CHECK(k.run(s) == Legs::EnterRescueVehicle);
    CHECK(k.said("SurvivorBotEnteringRescueVehicle"));
    k.run(s);
    CHECK_NEAR(k.o.to[0], 4000.f, 1e-4f);
    s.in_rescue = true;
    CHECK(k.run(s) == Legs::EnterRescueVehicle);
    CHECK(k.o.move == LegsOut::Stand);
    s.humans_at_vehicle = 0;  // the humans went off again: so does it
    CHECK(k.run(s) == Legs::StayClose);
    CHECK(k.because("Leaving vehicle with humans"));
    // A team of bots waits for nobody.
    Bot n;
    s.in_rescue = false;
    s.escorting = false;
    s.mate[0].human = false;
    s.human = s.lead_human = -1;
    CHECK(n.run(s) == Legs::EnterRescueVehicle);
}

TEST(legs_do_nothing_while_down) {
    Bot k;
    sbot::LegsSense s = near_human(900.f);
    s.down = true;
    CHECK(k.run(s) == Legs::StayClose);
    CHECK(k.o.move == LegsOut::Stand);
}

TEST(legs_battle_stations_from_move_on_in_an_arena) {
    Bot k;
    sbot::LegsSense s = near_exit(100.f);
    CHECK(k.run(s) == Legs::MoveOn);
    // In a BATTLEFIELD area: the first check (at once) suspends for BattleStations.
    s.in_battlefield = true;
    s.station = true;
    s.station_pos[0] = 300.f;
    s.station_area = 5;
    CHECK(k.run(s) == Legs::BattleStations);
    CHECK(k.said("SurvivorBotMovingToBattleStation"));
    k.run(s);
    CHECK(k.o.move == LegsOut::To);
    CHECK_NEAR(k.o.to[0], 300.f, 1e-4f);
    // At the station: holds.
    s.at_station = true;
    k.run(s);
    CHECK(k.o.move == LegsOut::Stand);
    // v0.66.3 [Bin] a Tank ends it, and MoveOn does not start it while one is about.
    s.tank = true;
    CHECK(k.run(s) == Legs::MoveOn);
    CHECK(k.because("A Tank is coming"));
    s.now = 50.f;
    CHECK(k.run(s) == Legs::MoveOn);
    s.tank = false;
    // No station: gives up, and MoveOn waits 5 to 10 s before trying again.
    s.now = 100.f;
    s.station = false;
    CHECK(k.run(s) == Legs::BattleStations);
    CHECK(k.run(s) == Legs::MoveOn);
    s.now = 104.f;
    CHECK(k.run(s) == Legs::MoveOn);
}

TEST(legs_cover_an_orphan_until_reunited) {
    Bot k;
    sbot::LegsSense s = near_exit(100.f);
    CHECK(k.run(s) == Legs::MoveOn);
    s.orphan = true;
    s.orphan_id = 1;
    s.orphan_pos[0] = 900.f;
    s.orphan_dist = 800.f;
    // v0.66.3 [Bin] a bot on its own is left alone, and so is a human for the first three seconds.
    s.orphan_human = false;
    CHECK(k.run(s) == Legs::MoveOn);
    s.orphan_human = true;
    s.orphan_for = 2.5f;
    CHECK(k.run(s) == Legs::MoveOn);
    s.orphan_for = 3.1f;
    CHECK(k.run(s) == Legs::CoverOrphan);
    k.run(s);
    CHECK(k.o.move == LegsOut::To);
    CHECK_EQ(k.o.whom, 1);
    CHECK_NEAR(k.o.to[0], 900.f, 1e-4f);
    s.orphan_dist = 200.f;
    s.orphan_seen = true;
    CHECK(k.run(s) == Legs::MoveOn);
    CHECK(k.said("SurvivorBotReunitedWithOrphanedFriend"));
}
