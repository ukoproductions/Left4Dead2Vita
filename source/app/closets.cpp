// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "closets.h"

#include <string.h>

#include "../platform/log.h"

namespace demo {

namespace {

constexpr uint32_t kMaskBetween = 0x2006041;  // [Bin] 0x102ccf70: what stands between a survivor and the place
constexpr float kNeverLived = 1e9f;

rescue::Door state(const ent::System& ents, int door) {
    switch (ents.leaf(door)) {
        case ent::System::Leaf::Shut: return rescue::Door::Shut;
        case ent::System::Leaf::Open: return rescue::Door::Open;
        default: return rescue::Door::Gone;
    }
}

}  // namespace

void RescueClosets::clear() {
    closets_.clear();
    for (float& t : dead_for_) t = kNeverLived;
}

void RescueClosets::start(ent::System& ents, navm::NavMesh& nav, bool allowed) {
    clear();
    ents.rescue_opened().clear();
    if (!allowed || !nav.ok()) return;
    std::vector<ent::System::RescueSpot> places;
    ents.rescue_spots(&places);
    int doors = 0, closed_off = 0;
    for (const ent::System::RescueSpot& p : places) {
        closets_.add(p.entity, p.pos, p.yaw, &nav, [&](const float lo[3], const float hi[3]) { return ents.prop_door(lo, hi); },
                     [&](int d) { return state(ents, d); });
        const rescue::Spot& s = closets_.spots().back();
        for (int d : s.doors) ents.set_rescue_door(d);
        doors += static_cast<int>(s.doors.size());
        closed_off += !s.doors.empty();
    }
    LOGI("closets: %u places, %d of them behind %d shut doors", static_cast<unsigned>(places.size()), closed_off, doors);
}

void RescueClosets::hurry() {
    for (float& t : dead_for_) t = t > rescue::kMinDead ? t : rescue::kMinDead;
    closets_.look_in(0);
}

void RescueClosets::update(float dt, const Frame& f, std::vector<rescue::Event>* out) {
    rescue::Mate team[1 + SurvivorBots::kMax];
    const int n = 1 + f.bots->count();
    const areas::Team& stand = f.spawning->team();
    for (int k = 0; k < n; ++k) {
        rescue::Mate& m = team[k];
        const player::Player& p = k == 0 ? *f.self : f.bots->body(k - 1);
        m.here = k == 0 || f.bots->shown(k - 1);
        m.human = k == 0 || f.bots->control(k - 1) == SurvivorBots::Control::Remote;
        m.alive = m.here && p.life != player::Life::Dead;
        InfectedCrowd::PinInfo pin;
        m.able = m.alive && p.life == player::Life::Alive && !p.hang.on && !f.scene->crowd->pin_of(k - 1, &pin);
        dead_for_[k] = m.alive ? 0.f : dead_for_[k] + dt;
        m.dead_for = dead_for_[k];
        m.area = k < areas::kMaxSlots ? stand.s[k].area : -1;
        memcpy(m.pos, p.mv.pos, sizeof m.pos);
        memcpy(m.middle, p.mv.pos, sizeof m.middle);
        m.middle[2] += 0.5f * move::hull_height(p.mv, p.mp);
    }
    ent::System& ents = *f.scene->ents;
    for (const ent::System::RescueOpened& o : ents.rescue_opened())
        closets_.opened(o.door, o.who == ent::kPlayerEntity ? 0 : ent::is_mate(o.who) ? 1 + ent::mate_index(o.who) : rescue::kNobody, out);
    ents.rescue_opened().clear();

    rescue::Scene s;
    s.nav = f.scene->nav;
    s.team = team;
    s.count = n;
    s.allowed = f.allowed;
    s.left_start = f.left_start;
    s.event = f.scene->dir->event() != director::Event::None;
    s.arena = f.scene->dir->arena_panic();
    s.arena_done = f.scene->dir->arena_done();
    s.door = [&](int d) { return state(ents, d); };
    s.clear = [&](const float a[3], const float b[3]) { return f.scene->world->clear(a, b, kMaskBetween); };
    s.watched = [&](const float at[3], int area) { return f.spawning->watched(*f.scene, at, area); };
    closets_.update(dt, s, out);
}

int RescueClosets::trapped(SurvivorBots::Context::Trapped* out, int most) const {
    int n = 0;
    for (const rescue::Spot& s : closets_.spots()) {
        if (s.who == rescue::kNobody || n >= most) continue;
        out[n].who = who(s.who);
        memcpy(out[n].at, s.pos, sizeof out[n].at);
        out[n++].area = s.area;
    }
    return n;
}

}  // namespace demo
