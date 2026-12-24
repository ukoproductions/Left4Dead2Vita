// v0.48: the survivor bots' legs (source/game/survivor_legs.*): which behaviour runs when, from
// the [Bin] structure in docs/SPEC_survivor_bots.md.
#include <cmath>
#include <cstring>

#include "survivor_legs.h"
#include "test.h"

namespace {

sbot::LegsSense near_human(float dist) {
    sbot::LegsSense s;
    s.human = true;
    s.human_dist = dist;
    s.human_pos[0] = dist;
    return s;
}

}  // namespace

TEST(legs_stand_still_until_the_human_strays_past_the_regroup_range) {
    sbot::Tuning t;
    sbot::LegsBrain b;
    uint32_t rng = 1;
    sbot::LegsOut o;
    // Character 2 (Coach): 200 + 20 = 220.
    CHECK_NEAR(sbot::regroup_range(2, t), 220.f, 1e-4f);
    sbot::LegsSense s = near_human(210.f);
    s.character = 2;
    b.update(s, t, &rng, &o);
    CHECK(b.current() == sbot::Legs::StayClose);
    CHECK(o.move == sbot::LegsOut::Stand);
    s.human_dist = 230.f;
    s.now = 1.f;
    b.update(s, t, &rng, &o);
    CHECK(b.current() == sbot::Legs::Regroup);
    CHECK(o.speak && strcmp(o.speak, "SurvivorBotRegroupWithTeam") == 0);
    // Regrouping: walks to the human until within range with a teammate seen.
    b.update(s, t, &rng, &o);
    CHECK(o.move == sbot::LegsOut::To);
    CHECK_NEAR(o.to[0], 210.f, 1e-4f);  // human_pos from near_human(210)
    s.human_dist = 150.f;
    s.teammate_seen_ago = 2.f;  // in range but not in sight: keeps going
    b.update(s, t, &rng, &o);
    CHECK(b.current() == sbot::Legs::Regroup);
    s.teammate_seen_ago = 0.1f;
    b.update(s, t, &rng, &o);
    CHECK(b.current() == sbot::Legs::StayClose);
    CHECK(o.reason && strcmp(o.reason, "Near our team again") == 0);
}

TEST(legs_unreachable_human_is_not_regrouped_with) {
    sbot::Tuning t;
    sbot::LegsBrain b;
    uint32_t rng = 1;
    sbot::LegsOut o;
    sbot::LegsSense s = near_human(900.f);
    s.human_reachable = false;
    b.update(s, t, &rng, &o);
    CHECK(b.current() == sbot::Legs::StayClose);
}

TEST(legs_cover_a_human_in_combat_then_stop_in_position) {
    sbot::Tuning t;
    sbot::LegsBrain b;
    uint32_t rng = 1;
    sbot::LegsOut o;
    sbot::LegsSense s = near_human(150.f);  // within the regroup range
    s.human_in_combat = true;
    b.update(s, t, &rng, &o);
    CHECK(b.current() == sbot::Legs::CoverFriendInCombat);
    // Not yet seen: walks over (farther than 75).
    s.teammate_seen_ago = 1.f;
    b.update(s, t, &rng, &o);
    CHECK(o.move == sbot::LegsOut::To);
    // In sight within sb_neighbor_range, but no threat in sight while the friend fights: not
    // yet in position. [Bin]
    s.teammate_seen_ago = 0;
    b.update(s, t, &rng, &o);
    CHECK(b.current() == sbot::Legs::CoverFriendInCombat);
    // With a threat in sight too: in position, and StayClose (the same test) stays put.
    s.threat = true;
    s.threat_visible = true;
    b.update(s, t, &rng, &o);
    CHECK(b.current() == sbot::Legs::StayClose);
    for (int k = 0; k < 5; ++k) {
        b.update(s, t, &rng, &o);
        CHECK(b.current() == sbot::Legs::StayClose);
    }
    // The bot fighting itself never sets off to cover.
    s.in_combat = true;
    b.update(s, t, &rng, &o);
    CHECK(b.current() == sbot::Legs::StayClose);
}

TEST(legs_retreat_from_a_dangerous_threat_until_safe_or_out_of_sight) {
    sbot::Tuning t;
    sbot::LegsBrain b;
    uint32_t rng = 1;
    sbot::LegsOut o;
    sbot::LegsSense s = near_human(100.f);
    s.threat = true;
    s.threat_id = 7;
    s.threat_dangerous = true;
    s.threat_visible = true;
    s.danger_range = 125.f;
    s.threat_dist = 30.f;
    s.threat_pos[1] = 30.f;
    b.update(s, t, &rng, &o);
    CHECK(b.current() == sbot::Legs::Retreat);
    b.update(s, t, &rng, &o);
    CHECK(o.move == sbot::LegsOut::Away);
    CHECK_NEAR(o.to[1], 30.f, 1e-4f);
    s.threat_dist = 125.f * 1.5f + 1.f;
    b.update(s, t, &rng, &o);
    CHECK(b.current() == sbot::Legs::StayClose);
    CHECK(o.reason && strcmp(o.reason, "Retreated a safe distance") == 0);
    // Not dangerous: no retreat.
    s.threat_dist = 30.f;
    s.threat_dangerous = false;
    b.update(s, t, &rng, &o);
    CHECK(b.current() == sbot::Legs::StayClose);
}

TEST(legs_retreat_from_a_pipe_bomb_and_give_up_on_a_threat_gone_from_view) {
    sbot::Tuning t;
    sbot::LegsBrain b;
    uint32_t rng = 1;
    sbot::LegsOut o;
    sbot::LegsSense s = near_human(100.f);
    s.bomb = true;
    s.bomb_pos[0] = 60.f;
    s.bomb_dist = 60.f;
    b.update(s, t, &rng, &o);
    CHECK(b.current() == sbot::Legs::Retreat);
    b.update(s, t, &rng, &o);
    CHECK(o.move == sbot::LegsOut::Away);
    CHECK_NEAR(o.to[0], 60.f, 1e-4f);
    // Gone off: back to the team.
    s.bomb = false;
    b.update(s, t, &rng, &o);
    CHECK(b.current() == sbot::Legs::StayClose);
    // A threat out of sight for more than a second: no longer backed off from.
    s.threat = s.threat_dangerous = s.threat_visible = true;
    s.threat_id = 3;
    s.danger_range = 450.f;
    s.threat_dist = 200.f;
    b.update(s, t, &rng, &o);
    CHECK(b.current() == sbot::Legs::Retreat);
    s.threat_visible = false;
    s.threat_unseen = 0.5f;
    b.update(s, t, &rng, &o);
    CHECK(b.current() == sbot::Legs::Retreat);
    s.threat_unseen = 1.1f;
    b.update(s, t, &rng, &o);
    CHECK(b.current() == sbot::Legs::StayClose);
}

TEST(legs_move_on_near_the_end_saferoom_but_never_lead_the_humans) {
    sbot::Tuning t;
    sbot::LegsBrain b;
    uint32_t rng = 1;
    sbot::LegsOut o;
    sbot::LegsSense s = near_human(100.f);
    s.move_on = true;
    s.goal = true;
    s.goal_pos[0] = 5000.f;
    s.flow_self = 900.f;
    s.flow_lead = 1000.f;
    b.update(s, t, &rng, &o);
    CHECK(b.current() == sbot::Legs::MoveOn);
    CHECK_EQ(b.depth(), 1);  // a change, not a suspension
    b.update(s, t, &rng, &o);
    CHECK(o.move == sbot::LegsOut::To);
    CHECK_NEAR(o.to[0], 5000.f, 1e-4f);
    // Ahead of the human: stops for 1 to 2 s.
    s.flow_self = 1100.f;
    s.now = 10.f;
    b.update(s, t, &rng, &o);
    CHECK(o.move == sbot::LegsOut::Stand);
    s.flow_self = 900.f;
    s.now = 10.9f;
    b.update(s, t, &rng, &o);
    CHECK(o.move == sbot::LegsOut::Stand);  // still holding
    s.now = 12.1f;
    b.update(s, t, &rng, &o);
    CHECK(o.move == sbot::LegsOut::To);
    // Too far from the human (past 600 + 48): regroups, then carries on moving on.
    s.human_dist = 700.f;
    b.update(s, t, &rng, &o);
    CHECK(b.current() == sbot::Legs::Regroup);
    s.human_dist = 100.f;
    b.update(s, t, &rng, &o);
    CHECK(b.current() == sbot::Legs::MoveOn);
}

TEST(legs_do_nothing_while_down) {
    sbot::Tuning t;
    sbot::LegsBrain b;
    uint32_t rng = 1;
    sbot::LegsOut o;
    sbot::LegsSense s = near_human(900.f);
    s.down = true;
    b.update(s, t, &rng, &o);
    CHECK(b.current() == sbot::Legs::StayClose);
    CHECK(o.move == sbot::LegsOut::Stand);
}

TEST(legs_battle_stations_from_move_on_in_an_arena) {
    sbot::Tuning t;
    sbot::LegsBrain b;
    uint32_t rng = 1;
    sbot::LegsOut o;
    sbot::LegsSense s = near_human(100.f);
    s.move_on = true;
    s.goal = true;
    b.update(s, t, &rng, &o);
    CHECK(b.current() == sbot::Legs::MoveOn);
    // In a BATTLEFIELD area: the first check (at once) suspends for BattleStations.
    s.in_battlefield = true;
    s.human_in_battlefield = true;
    s.station = true;
    s.station_pos[0] = 300.f;
    b.update(s, t, &rng, &o);
    CHECK(b.current() == sbot::Legs::BattleStations);
    CHECK(o.speak && strcmp(o.speak, "SurvivorBotMovingToBattleStation") == 0);
    b.update(s, t, &rng, &o);
    CHECK(o.move == sbot::LegsOut::To);
    CHECK_NEAR(o.to[0], 300.f, 1e-4f);
    // At the station: holds.
    s.self_pos[0] = 290.f;
    b.update(s, t, &rng, &o);
    CHECK(o.move == sbot::LegsOut::Stand);
    // Both out of the arena: the battle is over, back to MoveOn.
    s.in_battlefield = s.human_in_battlefield = false;
    b.update(s, t, &rng, &o);
    CHECK(b.current() == sbot::Legs::MoveOn);
    // No station: gives up, and MoveOn waits 5 to 10 s before trying again.
    s.now = 100.f;
    s.in_battlefield = true;
    s.station = false;
    b.update(s, t, &rng, &o);
    CHECK(b.current() == sbot::Legs::BattleStations);
    b.update(s, t, &rng, &o);
    CHECK(b.current() == sbot::Legs::MoveOn);
    s.now = 104.f;
    b.update(s, t, &rng, &o);
    CHECK(b.current() == sbot::Legs::MoveOn);
}

TEST(legs_cover_an_orphan_until_reunited) {
    sbot::Tuning t;
    sbot::LegsBrain b;
    uint32_t rng = 1;
    sbot::LegsOut o;
    sbot::LegsSense s = near_human(100.f);
    s.move_on = true;
    b.update(s, t, &rng, &o);
    CHECK(b.current() == sbot::Legs::MoveOn);
    s.orphan = true;
    s.orphan_id = 1;
    s.orphan_pos[0] = 900.f;
    s.orphan_dist = 800.f;
    b.update(s, t, &rng, &o);
    CHECK(b.current() == sbot::Legs::CoverOrphan);
    b.update(s, t, &rng, &o);
    CHECK(o.move == sbot::LegsOut::To);
    CHECK_NEAR(o.to[0], 900.f, 1e-4f);
    s.orphan_dist = 200.f;
    s.orphan_seen = true;
    b.update(s, t, &rng, &o);
    CHECK(b.current() == sbot::Legs::MoveOn);
    CHECK(o.speak && strcmp(o.speak, "SurvivorBotReunitedWithOrphanedFriend") == 0);
}
