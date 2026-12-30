// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "spawning.h"

#include <math.h>
#include <string.h>

#include <algorithm>

#include "../platform/log.h"
#include "../platform/timer.h"
#include "vmap_format.h"

namespace demo {

static_assert(static_cast<int>(director::MobAreas::Any) == static_cast<int>(mobarea::Rule::Any), "the same order");

namespace {

// [Bin] 0x2006041 without the monsters: what hides one from the other.
constexpr uint32_t kMaskSight = vmapfmt::CONTENTS_SOLID | vmapfmt::CONTENTS_MOVEABLE | 0x40u;
// Areas a threat does not come from: EMPTY, the start, saferooms, rescue closets. They keep their mark.
constexpr uint32_t kNoThreat = navm::kNavEmpty | navm::kNavPlayerStart | navm::kNavCheckpoint | navm::kNavRescueCloset;
constexpr float kDeg = 3.14159265f / 180.f;
constexpr int kSpecialTries = 5, kTankTries = 10;

bool sight(const coll::World& w, const float a[3], const float b[3]) {
    return w.clear(a, b, kMaskSight, true);
}

}  // namespace

void Spawning::unload() {
    sights_.close();
    file_.release();
    on_card_.close();
    visible_file_ = false;
    seen_from_ = -1;
    state_.reset(nullptr, nullptr);
    nav_ = nullptr;
}

int Spawning::in_sight(int from, int to) {
    if (!visible_file_) return -1;
    if (from < 0 || to < 0) return 0;
    if (from == to) return 1;
    if (from != seen_from_) {
        seen_from_ = from;
        seen_.assign(seen_.size(), 0);
        sights_.each(from, [&](int a, uint32_t) {
            const size_t w = static_cast<size_t>(a) / 32;
            if (w >= seen_.size()) seen_.resize(w + 1, 0);
            seen_[w] |= 1u << (a % 32);
        });
    }
    const size_t w = static_cast<size_t>(to) / 32;
    return w < seen_.size() && (seen_[w] >> (to % 32) & 1u) ? 1 : 0;
}

void Spawning::load(const char* vvis_path, uint32_t nav_size, const navm::NavMesh& nav) {
    unload();
    if (!nav.ok()) return;
    if (!on_card_.open(vvis_path)) {
        LOGI("spawning: no visibility file (convert the map again for the game's own); line tests instead");
        return;
    }
    const size_t size = on_card_.size;
    const bool whole = size <= kKeepWhole && plat::read_file(vvis_path, &file_);
    if (whole) {
        on_card_.close();
        visible_file_ = sights_.open(
            [](void* ctx, uint32_t offset, void* out, uint32_t n) {
                const plat::FileData& f = *static_cast<plat::FileData*>(ctx);
                if (offset > f.size || n > f.size - offset) return false;
                memcpy(out, f.data + offset, n);
                return true;
            },
            &file_, static_cast<uint32_t>(size), nav_size, nav.area_count());
    } else {
        visible_file_ = sights_.open([](void* ctx, uint32_t offset, void* out, uint32_t n) { return static_cast<plat::FileAt*>(ctx)->read(offset, out, n); },
                                     &on_card_, static_cast<uint32_t>(size), nav_size, nav.area_count());
    }
    if (visible_file_) {
        LOGI("spawning: what each of the %u areas sees: %u KB%s", nav.area_count(), static_cast<unsigned>(size / 1024), whole ? "" : ", read from the card");
    } else {
        LOGI("spawning: the visibility file is broken or another map's; line tests instead");
        file_.release();
        on_card_.close();
    }
}

void Spawning::apply_regions(navm::NavMesh* nav, ent::System& ents, const coll::World& world) {
    std::vector<ent::System::NavRegion> regions;
    ents.take_nav_regions(&regions);
    int areas = 0;
    for (const ent::System::NavRegion& r : regions)
        areas += nav->apply_region(r.mins, r.maxs, r.spawn, r.mesh, r.remove, [&](const float lo[3], const float hi[3]) {
            const float zero[3] = {0, 0, 0};
            return world.box_in_model(static_cast<uint32_t>(r.model), zero, lo, hi);
        });
    if (!regions.empty()) LOGI("nav: %d volumes of the map mark %d areas", static_cast<int>(regions.size()), areas);
}

void Spawning::prepare(navm::NavMesh* nav, ent::System& ents, const coll::World& world, const char* map, const float feet[3]) {
    if (!nav->ok()) return;
    const uint64_t t0 = plat::now_us();
    nav->reset_attributes();
    apply_regions(nav, ents, world);
    // [Bin] (0x102f2b48) rescue closets are what the map's info_survivor_rescues say: the areas up to 300
    // around the nearest area's middle, not on from one with a door in it.
    for (uint32_t a = 0; a < nav->area_count(); ++a) nav->set_spawn_attr(static_cast<int>(a), navm::kNavRescueCloset, false);
    std::vector<ent::System::RescueSpot> spots;
    ents.rescue_spots(&spots);
    for (const ent::System::RescueSpot& s : spots) {
        const int at = nav->nearest_area(s.pos, 350.f);
        if (at < 0) continue;
        float mid[3];
        nav->middle(at, mid);
        nav->search_around(at, mid, 300.f, false, [&](int a) {
            nav->set_spawn_attr(a, navm::kNavRescueCloset, true);
            const vnavfmt::VnavArea& v = nav->area(a);
            const float lo[3] = {v.x0, v.y0, std::min(std::min(v.z_nw, v.z_ne), std::min(v.z_se, v.z_sw))};
            const float hi[3] = {v.x1, v.y1, std::max(std::max(v.z_nw, v.z_ne), std::max(v.z_se, v.z_sw)) + 71.f};
            return ents.prop_door(lo, hi) < 0;
        });
    }
    navm::NavMesh::GoalHints h;
    float target[3], cordon[3];
    int e = ents.find("nav_flow_target");
    // v0.67.0 [Bin] by the entities' own origins (0x104a1e20). Until now a finale was where the middle of its brushes is:
    // in six maps the way ended somewhere else, in C1M4 on a car's roof nobody can walk to.
    if (e >= 0) ents.own_origin(e, target), h.target = target;
    e = ents.find("nav_cordon_flow_target");
    if (e >= 0) ents.own_origin(e, cordon), h.cordon = cordon;
    ents.level_changes(&h.exits);
    for (const char* cls : {"trigger_finale", "prop_health_cabinet"})
        for (e = ents.find_class(cls); e >= 0; e = ents.find_class(cls, e)) {
            float p[3];
            ents.own_origin(e, p);
            std::vector<float>& to = *cls == 't' ? h.finales : h.cabinets;
            to.insert(to.end(), p, p + 3);
        }
    h.c4m4 = strcmp(map, "c4m4_milltown_b") == 0;
    const int start = nav->find_area(feet), goal = nav->goal_area(h);
    nav->compute_flow(start, goal);
    nav->compute_route(sights_.light());
    nav->find_exit(h);
    remeasure_in_ = -1.f;
    float mid[3] = {0, 0, 0};
    if (goal >= 0) nav->middle(goal, mid);
    LOGI("nav: the way to the end at (%.0f %.0f %.0f)%s: flow %.0f, main route %.0f over %d areas (%.0f ms)", mid[0], mid[1], mid[2],
         nav->goal() < 0 ? ", NOT REACHED: measured from the start" : "", nav->max_flow(), nav->route_length(),
         static_cast<int>(nav->route().size()), static_cast<float>(plat::now_us() - t0) / 1000.f);
}

void Spawning::set_blockers(navm::NavMesh* nav, const std::vector<float>& boxes) {
    if (nav->set_blockers(boxes) && remeasure_in_ < 0) remeasure_in_ = navm::NavMesh::kRemeasure;
}

bool Spawning::remeasure(navm::NavMesh* nav, float dt) {
    if (remeasure_in_ < 0 || (remeasure_in_ -= dt) > 0) return false;
    remeasure_in_ = -1.f;
    const uint64_t t0 = plat::now_us();
    nav->remeasure(sights_.light());
    LOGI("nav: the way to the end measured anew%s: flow %.0f, main route %.0f over %d areas (%.1f ms)", nav->goal() < 0 ? ", NOT REACHED" : "", nav->max_flow(),
         nav->route_length(), static_cast<int>(nav->route().size()), static_cast<float>(plat::now_us() - t0) / 1000.f);
    return true;
}

void Spawning::start(const Scene& s, bool coop, bool threats, uint32_t seed) {
    rng_ = seed ? seed : 1u;
    now_ = 0;
    first_ = true;
    threats_ = threats;
    nav_ = s.nav;
    world_ = s.world;
    team_ = areas::Team();
    for (float& t : look_in_) t = 0;
    places_.reset();
    state_.reset(s.nav, visible_file_ ? &sights_ : nullptr);
    if (!s.nav->ok()) return;
    // [Ours] without the map's lists: in sight when a survivor's eyes reach a man's height over its middle.
    if (!visible_file_)
        state_.set_line_test(
            [](void* ctx, int area) {
                const Spawning& me = *static_cast<Spawning*>(ctx);
                float p[3];
                me.nav_->middle(area, p);
                p[2] += 60.f;
                for (int k = 0; k < me.team_.n; ++k)
                    if (me.team_.s[k].alive && sight(*me.world_, me.team_.s[k].eye, p)) return true;
                return false;
            },
            this);
    std::vector<float> borders;
    if (s.ents->take_zombie_borders(&borders)) state_.set_borders(borders);
    const float range = 1500.f;
    const int marked = threats ? wander::mark_threats(s.nav, coop, range, &rng_) : 0;
    const int dealt = population_.place(*s.nav, &state_, s.dir->wander_density(), &rng_);
    LOGI("spawning: %d wanderers dealt out along the way, %d places for a threat", dealt, marked);
}

void Spawning::set_survivor(int slot, const player::Player* p, const navm::NavMesh& nav) {
    if (slot < 0 || slot >= areas::kMaxSlots) return;
    areas::Survivor& s = team_.s[slot];
    const bool was = s.alive;
    s.alive = p && p->life != player::Life::Dead;
    if (!s.alive) return;
    memcpy(s.pos, p->mv.pos, sizeof s.pos);
    memcpy(s.eye, s.pos, sizeof s.eye);
    s.eye[2] += player::eye_height(*p);
    const float cp = cosf(p->pitch * kDeg);
    s.look[0] = cp * cosf(p->yaw * kDeg);
    s.look[1] = cp * sinf(p->yaw * kDeg);
    s.look[2] = -sinf(p->pitch * kDeg);
    // The area it stands in, or stood in last. [Ours] one survivor's is looked up a frame.
    if (!nav.ok() || (was && s.area >= 0 && area_turn_ % std::max(team_.n, 1) != slot)) return;
    const int a = nav.find_area(s.pos);
    if (a >= 0) s.area = a;
}

void Spawning::look_out(int slot, player::Player* p, const Scene& s, float dt) {
    if (slot < 0 || slot >= areas::kMaxSlots || !p || p->life == player::Life::Dead) return;
    if ((look_in_[slot] -= dt) > 0) return;
    look_in_[slot] = stress::kLookEvery;
    const areas::Survivor& me = team_.s[slot];
    const InfectedCrowd& c = *s.crowd;
    for (int i = 0; i < c.count(); ++i) {
        const infected::Agent& a = c.agent(i);
        if (!infected::alive(&a) || infected::is_calm(a.state)) continue;
        const float eye[3] = {a.pos[0], a.pos[1], a.pos[2] + c.tuning().eye_height};
        const float d[3] = {eye[0] - me.eye[0], eye[1] - me.eye[1], eye[2] - me.eye[2]};
        const float dd = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
        if (dd > stress::kThreatRange * stress::kThreatRange) continue;
        // [Bin] the game asks whether the survivor looks towards the infected (cosine 0), but hands the
        // way from one to the other to a test that wants a point of the map: so it counts when the
        // survivor looks towards that point, near the map's origin. Kept as it is.
        if ((d[0] - me.eye[0]) * me.look[0] + (d[1] - me.eye[1]) * me.look[1] + (d[2] - me.eye[2]) * me.look[2] <= 0) continue;
        if (team_.fog_end > 0 && dd > team_.fog_end * team_.fog_end) continue;
        const int area = c.area_of(i);
        if (area >= 0 && (s.nav->spawn_attr(area) & navm::kNavObscured) && dd > areas::kObscureRange * areas::kObscureRange) continue;
        if (!sight(*s.world, me.eye, eye)) continue;
        p->felt.keep(stress::kThreatHold);
        p->enemy_seen_ago = 0;
        return;
    }
}

int Spawning::tell(director::Events* ev, const navm::NavMesh& nav) const {
    if (!nav.ok()) return -1;
    int alive = 0, arena = 0, finale = 0, lead = -1;
    for (int k = 0; k < team_.n; ++k) {
        const areas::Survivor& s = team_.s[k];
        if (!s.alive) continue;
        ++alive;
        if (s.area < 0) continue;
        const uint32_t f = nav.spawn_attr(s.area);
        ev->in_checkpoint = ev->in_checkpoint || (f & navm::kNavCheckpoint);
        arena += (f & (navm::kNavFinale | navm::kNavBattlefield)) != 0;
        finale += (f & navm::kNavFinale) != 0;
        if (nav.has_flow(s.area) && (lead < 0 || nav.flow(s.area) > ev->flow)) ev->flow = nav.flow(s.area), lead = k;
    }
    ev->one_in_arena = arena > 0;
    ev->all_in_arena = alive > 0 && arena == alive;
    ev->all_in_finale = alive > 0 && finale == alive;
    return lead;
}

areas::Host Spawning::host(Ctx* c) const {
    areas::Host h;
    h.ctx = c;
    h.clear = [](void* ctx, const float eye[3], const float p[3]) { return sight(*static_cast<Ctx*>(ctx)->s->world, eye, p); };
    h.place = [](void* ctx, const float p[3], int area) {
        const Ctx& x = *static_cast<Ctx*>(ctx);
        return x.s->crowd->place_common(*x.s->world, *x.s->nav, p, area, x.mob);
    };
    h.fits = [](void* ctx, const float p[3], float half, float height) {
        return InfectedCrowd::fits(*static_cast<Ctx*>(ctx)->s->world, p, half, height);
    };
    return h;
}

bool Spawning::watched(const Scene& s, const float p[3], int area, float most) const {
    Ctx ctx{&s, false};
    return area >= 0 && areas::seen(*s.nav, team_, host(&ctx), p, area, true, most);
}

// [Bin] versus: the area nearest to that flow and those within 120 of its middle, the first where nobody
// sees a point 10 over the middle.
bool Spawning::at_flow(const Scene& s, const areas::Host& h, float flow, float at[3], int* area) const {
    const navm::NavMesh& nav = *s.nav;
    int best = -1;
    for (uint32_t a = 0; a < nav.area_count(); ++a) {
        const int k = static_cast<int>(a);
        if (!nav.has_flow(k) || !wander::valid(nav, k)) continue;
        if (best < 0 || fabsf(nav.flow(k) - flow) < fabsf(nav.flow(best) - flow)) best = k;
    }
    if (best < 0) return false;
    float mid[3];
    nav.middle(best, mid);
    bool found = false;
    nav.search_around(best, mid, 120.f, false, [&](int a) {
        if (found) return false;
        float p[3];
        nav.middle(a, p);
        const float up[3] = {p[0], p[1], p[2] + 10.f};
        if (!areas::seen(nav, team_, h, up, a, false)) {
            memcpy(at, p, sizeof(float) * 3);
            *area = a;
            found = true;
        }
        return !found;
    });
    return found;
}

Spawning::Did Spawning::step(const Scene& s, const director::Orders& o, float fog_end, bool left_start, float dt) {
    Did did;
    const navm::NavMesh& nav = *s.nav;
    now_ += dt;
    ++area_turn_;
    if (!nav.ok()) {
        s.dir->mob_placed(o.mob);
        if (o.special != special::Class::None) s.dir->special_placed(o.special, false);
        if (o.boss != special::Class::None) s.dir->boss_placed(o.boss, false, true);
        return did;
    }
    team_.fog_end = fog_end;
    team_.biled = s.crowd->last_biled();
    std::vector<float> borders;
    if (s.ents->take_zombie_borders(&borders)) state_.set_borders(borders);
    state_.set_clearing(!o.dont_clear);
    if (!visible_file_ && (lines_in_ -= dt) <= 0) {
        lines_in_ = 1.f;
        state_.age_line_tests();
    }
    state_.update(team_, o.spawn_range, first_);

    mobarea::Ask ask;
    ask.rule = static_cast<mobarea::Rule>(o.mob_areas);
    ask.direction = o.mob_direction;
    ask.special_direction = o.special_direction;
    ask.event = o.event;
    ask.gauntlet = o.gauntlet;
    ask.gauntlet_escape = o.gauntlet_escape;
    ask.ignore_clear = o.ignore_clear;
    ask.constrain_large = o.constrain_large;
    ask.in_fog = o.in_fog;
    ask.behind = o.behind;
    ask.left_start = left_start;
    Ctx ctx{&s, false};
    const areas::Host h = host(&ctx);
    auto boss = [&](special::Class c, const float at[3]) {
        const int most = c == special::Class::Tank ? s.dir->tank_limit() : s.dir->witch_limit();
        const int now = c == special::Class::Tank ? s.crowd->tanks_awake() : s.crowd->living_of(c);
        if (most >= 0 && now >= most) return false;
        if (!s.crowd->place_special(c, at, areas::random_range(&rng_, 0.f, 360.f))) return false;
        did.tank = did.tank || c == special::Class::Tank;
        return true;
    };

    // The threats the survivors came near.
    for (int a : state_.threats()) {
        const uint32_t f = nav.spawn_attr(a);
        if (f & kNoThreat) continue;
        const director::Director::Threat t = threats_ ? s.dir->threat_card((f & navm::kNavFinale) != 0) : director::Director::Threat::Refused;
        if (t == director::Director::Threat::Refused) continue;
        bool ok = true;
        if (t != director::Director::Threat::Nothing) {
            const special::Class c = t == director::Director::Threat::Tank ? special::Class::Tank : special::Class::Witch;
            float at[3];
            int area = -1;
            ok = s.crowd->has_special(c) && wander::threat_place(nav, &state_, team_, ask, &places_, c, a, now_, &rng_, h, at, &area) && boss(c, at);
            if (ok && c == special::Class::Witch) wander::clear_around(nav, &state_, area, at);
            if (ok) {
                float near = 0;
                team_.nearest(at, &near);
                LOGI("spawning: a %s waits at (%.0f %.0f %.0f), %.0f away", special::model_name(c), at[0], at[1], at[2], near);
            } else {
                LOGI("spawning: no place for a %s", special::model_name(c));
            }
        } else {
            LOGI("spawning: a threat's place was left empty");
        }
        s.dir->threat_placed(t, ok);
        s.nav->set_spawn_attr(a, navm::kNavThreat, false);
    }
    state_.threats().clear();

    // The wandering infected, then the mob's.
    int room = o.common_limit - s.crowd->living();
    did.wanderers = population_.step(nav, &state_, team_, o.wanderers, room, o.in_fog, now_, &rng_, h, first_);
    first_ = false;
    room -= did.wanderers;
    if (o.mob_afresh) places_.choose_again();
    if (o.mob > 0) {
        ctx.mob = true;
        did.mob = places_.mob(nav, state_, team_, ask, o.mob, room, now_, &rng_, h);
        ctx.mob = false;
        s.dir->mob_placed(did.mob);
    }
    if (o.special != special::Class::None) {
        float at[3];
        int area;
        const bool ok = s.crowd->has_special(o.special) &&
                        places_.special(nav, &state_, team_, ask, o.special, kSpecialTries, now_, &rng_, h, at, &area) &&
                        s.crowd->place_special(o.special, at, areas::random_range(&rng_, 0.f, 360.f));
        if (ok) LOGI("spawning: a %s at (%.0f %.0f %.0f)", special::model_name(o.special), at[0], at[1], at[2]);
        s.dir->special_placed(o.special, ok);
    }
    if (o.boss != special::Class::None) {
        const bool have = s.crowd->has_special(o.boss);
        float at[3];
        int area;
        const bool ok = have &&
                        (o.boss_flow >= 0 ? at_flow(s, h, o.boss_flow, at, &area)
                                          : places_.special(nav, &state_, team_, ask, o.boss, kTankTries, now_, &rng_, h, at, &area)) &&
                        boss(o.boss, at);
        if (ok) LOGI("spawning: a %s at (%.0f %.0f %.0f)", special::model_name(o.boss), at[0], at[1], at[2]);
        if (!have) LOGI("spawning: no %s model (convert it with chrconv); skipped", special::model_name(o.boss));
        s.dir->boss_placed(o.boss, ok, !have);
    }

    // Those that may go again.
    InfectedCrowd::Removal r;
    r.range = o.discard_range;
    r.wanderers = o.wanderers_allowed;
    s.crowd->set_reserve(o.reserved_wanderers);
    int back = 0;
    did.gone = s.crowd->discard(dt, nav, &state_, team_, h, r, &back);
    if (back > 0) s.dir->mob_back(back);
    return did;
}

}  // namespace demo
