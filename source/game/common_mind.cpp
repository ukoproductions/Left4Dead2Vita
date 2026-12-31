// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "common_mind.h"

#include <math.h>
#include <string.h>

#include "infected.h"
#include "infected_way.h"
#include "uncommon.h"

namespace cmind {

namespace {

using infected::Agent;
using infected::Context;
using infected::Tuning;
using zloco::kStep;
using zloco::Posture;

constexpr float kRad = 0.017453293f;

// [Bin] the server's settings (their defaults) that infected::Tuning does not have.
constexpr float kSeeObscured = 500.f, kSeeObscuredAlert = 750.f, kSeeDaylight = 2400.f;  // z_vision_range_obscured(_alert), _daylight
constexpr float kChangeTarget = 100.f;      // z_attack_change_target_range
constexpr float kAvoidNear = 30.f, kAvoidFar = 100.f, kAvoidPower = 10.f;  // z_avoid_min_range, _max_range, _power
constexpr float kNeighbours = 200.f;        // z_max_neighbor_range
constexpr float kShoveFriend = 130.f;       // z_shove_friend_speed
constexpr float kBrawlChance = 2.f;         // z_brawl_chance, of a hundred
constexpr float kLeanTurn = 300.f;          // z_lean_wall_align_speed
constexpr float kStaggerTurn = 10.f, kStaggerCurve = 5.f;  // z_stumble_max_curve_rate, _accel
constexpr float kPushAway = 100.f;          // z_pushaway_force
constexpr uint32_t kSightMask = infected::kMaskSight | 0x40u;  // [Bin] 0x2006041: solid, moving, and what blocks sight alone
constexpr uint32_t kBlowMask = vmapfmt::MASK_SOLID;            // [Bin] 0x200400b

const char* const kActivity[] = {
    "",
    "ACT_TERROR_IDLE_NEUTRAL", "ACT_TERROR_IDLE_ALERT", "ACT_TERROR_IDLE_ACQUIRE",
    "ACT_TERROR_IDLE_ALERT_AHEAD", "ACT_TERROR_IDLE_ALERT_INJURED_AHEAD", "ACT_TERROR_IDLE_ALERT_BEHIND",
    "ACT_TERROR_IDLE_ALERT_INJURED_BEHIND", "ACT_TERROR_IDLE_ALERT_LEFT", "ACT_TERROR_IDLE_ALERT_INJURED_LEFT",
    "ACT_TERROR_IDLE_ALERT_RIGHT", "ACT_TERROR_IDLE_ALERT_INJURED_RIGHT",
    "ACT_TERROR_LEAN_FORWARD_IDLE", "ACT_TERROR_LEAN_BACKWARD_IDLE", "ACT_TERROR_LEAN_LEFTWARD_IDLE", "ACT_TERROR_LEAN_RIGHTWARD_IDLE",
    "ACT_TERROR_ALERT_TO_NEUTRAL", "ACT_TERROR_FACE_LEFT_NEUTRAL", "ACT_TERROR_FACE_RIGHT_NEUTRAL", "ACT_TERROR_ABOUT_FACE_NEUTRAL",
    "ACT_TERROR_WALK_NEUTRAL", "ACT_TERROR_RUN_INTENSE", "ACT_TERROR_RUN_INTENSE_TO_STAND_ALERT", "ACT_TERROR_CROUCH_RUN_INTENSE",
    "ACT_TERROR_CRAWL_RUN",
    "ACT_TERROR_ATTACK_CONTINUOUSLY", "ACT_TERROR_ATTACK_LOW_CONTINUOUSLY", "ACT_TERROR_ATTACK_DOOR_CONTINUOUSLY",
    "ACT_TERROR_REACH_THROUGH_DOOR", "ACT_TERROR_UNABLE_TO_REACH_TARGET",
    "ACT_TERROR_SHOVED_FORWARD", "ACT_TERROR_SHOVED_BACKWARD", "ACT_TERROR_SHOVED_LEFTWARD", "ACT_TERROR_SHOVED_RIGHTWARD",
    "ACT_TERROR_SHOVED_FORWARD_INTO_WALL", "ACT_TERROR_SHOVED_BACKWARD_INTO_WALL", "ACT_TERROR_SHOVED_LEFTWARD_INTO_WALL",
    "ACT_TERROR_SHOVED_RIGHTWARD_INTO_WALL",
    "ACT_TERROR_SHOVED_BACKWARD_FROM_SIT", "ACT_TERROR_SHOVED_RIGHTWARD_FROM_SIT", "ACT_TERROR_SHOVED_LEFTWARD_FROM_SIT",
    "ACT_TERROR_SIT_IDLE", "ACT_TERROR_SIT_FROM_STAND", "ACT_TERROR_SIT_TO_STAND", "ACT_TERROR_SIT_TO_STAND_ALERT", "ACT_TERROR_SIT_TO_LIE",
    "ACT_TERROR_LIE_IDLE", "ACT_TERROR_LIE_FROM_STAND", "ACT_TERROR_LIE_TO_STAND", "ACT_TERROR_LIE_TO_STAND_ALERT", "ACT_TERROR_LIE_TO_SIT",
    "ACT_TERROR_JUMP_OVER_GAP", "ACT_TERROR_JUMP_LANDING_HARD", "ACT_TERROR_JUMP_LANDING_HARD_NEUTRAL", "ACT_TERROR_FALL",
    "ACT_CLIMB_UP", "ACT_CLIMB_DOWN", "ACT_TERROR_LADDER_DISMOUNT",
    "ACT_TERROR_CLIMB_24_FROM_STAND", "ACT_TERROR_CLIMB_36_FROM_STAND", "ACT_TERROR_CLIMB_48_FROM_STAND", "ACT_TERROR_CLIMB_60_FROM_STAND",
    "ACT_TERROR_CLIMB_72_FROM_STAND", "ACT_TERROR_CLIMB_84_FROM_STAND", "ACT_TERROR_CLIMB_96_FROM_STAND", "ACT_TERROR_CLIMB_108_FROM_STAND",
    "ACT_TERROR_CLIMB_120_FROM_STAND", "ACT_TERROR_CLIMB_132_FROM_STAND", "ACT_TERROR_CLIMB_144_FROM_STAND",
    "ACT_TERROR_CLIMB_156_FROM_STAND", "ACT_TERROR_CLIMB_168_FROM_STAND",
};
static_assert(sizeof kActivity / sizeof *kActivity == static_cast<size_t>(Clip::kCount), "a name for every clip");
const char* const kSwipe = "ACT_TERROR_ATTACK";  // the gesture of a blow on the run

Clip climbing(int height) { return static_cast<Clip>(static_cast<int>(Clip::Climb24) + (height - 24) / 12); }

float wrap180(float a) {
    a = fmodf(a + 180.f, 360.f);
    return a < 0 ? a + 180.f : a - 180.f;
}
float yaw_of(float x, float y) { return x == 0 && y == 0 ? 0.f : atan2f(y, x) / kRad; }
float dot2(const float a[2], const float b[2]) { return a[0] * b[0] + a[1] * b[1]; }
float unit(float* v, int n) {
    float l = 0;
    for (int i = 0; i < n; ++i) l += v[i] * v[i];
    l = sqrtf(l);
    for (int i = 0; i < n; ++i) v[i] = l > 1e-6f ? v[i] / l : 0.f;
    return l;
}
float len2(const float v[3]) { return v[0] * v[0] + v[1] * v[1] + v[2] * v[2]; }
float apart2(const float a[3], const float b[3]) {
    const float d[3] = {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
    return len2(d);
}

bool acts(Do d) { return d == Do::Change || d == Do::Suspend || d == Do::Done; }

// An event ([SDK] INextBotEventResponder).
struct Event {
    enum What : uint8_t { Contact, Ended, Cut, Sound, Lure, Shoved, Hurt, Told, OthersDeath, Strikes, Stuck } what;
    enum With : uint8_t { World, Thing, Survivor, Another } with = World;  // Contact
    int slot = -1;                 // the survivor
    int model = -1;                // the thing
    const Other* other = nullptr;  // the other infected
    uint32_t uid = 0;              // Hurt, Told: by or to attack this one (0: nobody)
    float normal[3] = {0, 0, 0};
    bool start_solid = false;
    Clip clip = Clip::None;        // Ended, Cut
    float at[3] = {0, 0, 0};       // Shoved, Hurt, OthersDeath: where whoever did it stands, or where it died
    bool club = false, by_survivor = false;
    Prey prey = Prey();                     // Told, Lure
};

// Somebody or something it is after, as it stands now.
struct Target {
    bool player = false, down = false, biled = false, solid = true;
    float feet[3] = {0, 0, 0}, mid[3] = {0, 0, 0}, eye[3] = {0, 0, 0}, vel[3] = {0, 0, 0};
    float mn[3] = {0, 0, 0}, mx[3] = {0, 0, 0};
    bool standing = true;
    obst::Obstacle thing;
};

// Is the straight line between two places all over the nav mesh ([Bin] 0x104a2680)? It is followed from area
// to area, each time over a link whose border holds the point where it leaves the last one.
bool straight_on_nav(const navm::NavMesh& nav, const float a[3], const float b[3]) {
    int at = nav.nearest_area(a, 0.f);
    const int goal = nav.nearest_area(b, 0.f);
    if (at < 0 || goal < 0) return false;
    int been[48], n = 0;
    const float d[2] = {b[0] - a[0], b[1] - a[1]};
    while (at != goal) {
        if (n >= 48) return false;
        been[n++] = at;
        const vnavfmt::VnavArea& r = nav.area(at);
        const float tx = d[0] > 0 ? (r.x1 - a[0]) / d[0] : d[0] < 0 ? (r.x0 - a[0]) / d[0] : 1e9f;
        const float ty = d[1] > 0 ? (r.y1 - a[1]) / d[1] : d[1] < 0 ? (r.y0 - a[1]) / d[1] : 1e9f;
        const bool x = tx < ty;
        const uint32_t dir = x ? (d[0] > 0 ? vnavfmt::NAV_EAST : vnavfmt::NAV_WEST) : (d[1] > 0 ? vnavfmt::NAV_SOUTH : vnavfmt::NAV_NORTH);
        const float cross = x ? a[1] + d[1] * tx : a[0] + d[0] * ty;
        int next = -1;
        const vnavfmt::VnavConnection* l = nav.links(at);
        for (uint32_t k = 0; k < r.conn_count && next < 0; ++k) {
            if (l[k].dir != dir) continue;
            const vnavfmt::VnavArea& o = nav.area(static_cast<int>(l[k].area));
            const float lo = x ? fmaxf(r.y0, o.y0) : fmaxf(r.x0, o.x0), hi = x ? fminf(r.y1, o.y1) : fminf(r.x1, o.x1);
            if (cross < lo || cross > hi) continue;
            next = static_cast<int>(l[k].area);
            for (int i = 0; i < n; ++i)
                if (been[i] == next) next = -1;
        }
        if (next < 0) return false;
        at = next;
    }
    return true;
}

// The timers of the behaviours (Action::t).
enum { kNotice = 0, kBrawl = 1 };                             // Wander
enum { kNewPlace = 0, kDeaf = 1, kGiveUp = 2, kAcquire = 3 };  // Alert
enum { kSwipeAgain = 0 };                                     // Chase
enum { kVictimLives = 0, kLongEnough = 1 };                   // Punch
enum { kOver = 0 };                                           // Standing, Lean, Sit, Lie, Lost

// ---- One infected and all it goes by, for one update ----------------------------------------------------------
struct Run {
    Agent& a;
    Mind& m;
    const Context* c;       // null between the updates, when something happens to it from outside
    const Around* w;
    const Tuning& t;
    bpath::World way;       // the map, with whose way it is
    bpath::Shape shape;
    zloco::Body bodies[kTeam];
    float near[kMaxOthers][3];
    const Other* near_who[kMaxOthers];
    int near_n = 0;
    zloco::Scene scene;
    bool dies = false, staggers = false;  // what a shove did

    Run(Agent* agent, const Context* ctx, const Tuning& tuning);

    float rnd(float lo, float hi) { return lo + (hi - lo) * (static_cast<float>(anim::next_random(&a.rng) >> 8) / 16777216.f); }
    int rint(int lo, int hi) { return lo + static_cast<int>(anim::next_random(&a.rng) % static_cast<uint32_t>(hi - lo + 1)); }

    // How its behaviours go on ([SDK] Action, as L4D2 has it).
    int make(const Start& s, int parent);
    void drop(int i);
    int apply(int i, const Result& r);
    Result begin_action(int i, int prior, int under);
    void end_action(int i);
    int suspend(int i);
    Result resume(int i);
    Result think(int i);
    void tell(const Event& e);
    void keep(int i, const Result& r);

    // What each of them does.
    Result on_start(int i);
    Result on_update(int i);
    void on_suspend(int i);
    Result on_resume(int i);
    bool contains(int i, Start* first);
    Result on_event(int i, const Event& e);
    Result calm_contact(int i, const Event& e);
    Result calm_sound(int i, const Event& e);
    void notice(int i, const float at[3]);
    Result what_next(int i);
    bool turn_to(int i);
    Result alert(int i);
    Result attack_update(int i);
    Result chase(int i);
    Result chase_contact(int i, const Event& e);
    Result punch(int i);
    Result flee(int i);
    bool runs_away() const { return m.traits & uncommon::kFallen; }
    Result after_shove(const Action& s, uint8_t prio) {
        return s.s.away ? to(a_(Act::Flee), prio) : s.flag ? to(alerted(s.s.then, false), prio) : done(prio);
    }
    bool shoved(const float from[3]);
    void blow(const Prey& p);
    Prey& victim(int i) { return m.act[m.act[i].parent].s.prey; }

    static Result go(uint8_t prio = 0) { Result r; r.prio = prio; return r; }
    static Result sustain() { Result r; r.what = Do::Sustain, r.prio = 1; return r; }
    static Result done(uint8_t prio = 0) { Result r; r.what = Do::Done, r.prio = prio; return r; }
    static Result to(const Start& s, uint8_t prio = 0) { Result r; r.what = Do::Change, r.prio = prio, r.next = s; return r; }
    static Result first_do(const Start& s, uint8_t prio = 0) { Result r; r.what = Do::Suspend, r.prio = prio, r.next = s; return r; }
    static Start a_(Act k) { Start s; s.act = k; return s; }
    static Start after(const Prey& p) { Start s = a_(Act::Attack); s.prey = p, s.flag = p.kind == Prey::Survivor; return s; }
    static Start alerted(const float at[3], bool hurt) { Start s = a_(Act::Alert); memcpy(s.at, at, sizeof s.at); s.flag = hurt; return s; }
    static Start pose(Posture p) { Start s = a_(Act::Posture); s.pose = p; return s; }
    static Start standing(Clip k, float secs = -1.f) { Start s = a_(Act::Standing); s.clip = k, s.secs = secs; return s; }
    static Start pushed(const float from[3]) { Start s = a_(Act::Shoved); memcpy(s.at, from, sizeof s.at); return s; }

    // Its body ([Bin] ZombieBotBody).
    bool play(Clip k, uint8_t flags);
    void posture(Posture want);
    bool is(Posture p) const { return m.legs.posture == p; }
    void facing(float out[2]) const { out[0] = cosf(m.legs.yaw * kRad), out[1] = sinf(m.legs.yaw * kRad); }
    void eyes(float out[3]) const { for (int k = 0; k < 3; ++k) out[k] = m.legs.feet[k] + m.eye[k]; }
    void aim(const float at[3]);
    void end_clip();
    void pace();
    void after_landing();

    // What it knows.
    bool find(const Prey& p, Target* o) const;
    float range(const float mn[3], const float mx[3]) const;
    float range(const Target& o) const { return range(o.mn, o.mx); }  // [SDK] GetRangeTo
    void box_of(const Context::Body& b, float mn[3], float mx[3]) const;
    bool alive(int slot) const { return c && slot >= 0 && slot < c->team_n && c->team[slot].alive; }
    int anybody();                          // a living survivor, any of them
    int biled_survivor() const;
    void look();
    bool sees(const Context::Body& b, float far) const;
    bool notices(const Context::Body& b, float far) const;
    bool in_front(const float p[3]) const;
    bool clear(const float x[3], const float y[3], uint32_t mask, int but = -1) const;
    bool outdoors() const;
    bool room(float half) const;
    bool in_water() const;

    // Its way ([Bin] InfectedChasePath).
    bpath::Here here() const;
    void predict(const Target& o, float out[3]) const;
    void go_after(const Prey& p, const Target& o);
    void refresh(const Prey& p, const Target& o);
    void follow();
    bool tight_ahead() const;
    void avoid(float far);

    void neighbours();
    void hear();
    void touched();
    void immobile();
    void mob();
    void step();
};

Run::Run(Agent* agent, const Context* ctx, const Tuning& tuning)
    : a(*agent), m(agent->mind), c(ctx), w(ctx ? ctx->around : nullptr), t(tuning), shape(zloco::shape(agent->mind.legs.run)) {
    if (!c) return;
    if (w && w->way) way = *w->way;
    if (!way.solid) way.solid = c->world;
    if (!way.nav) way.nav = c->nav;
    way.mask = vmapfmt::MASK_NPCSOLID;
    way.team = navm::NavMesh::kInfected;
    way.cross = bpath::Cross::Spread;
    way.who = c ? static_cast<int>(c->self % 2048u) + 1 : 1;
    scene.way = &way;
    scene.bodies = bodies;
    scene.calm = m.arousal == 0;  // v1.0.6
    for (int i = 0; i < c->team_n && i < kTeam; ++i) {
        const Context::Body& b = c->team[i];
        if (!b.alive) continue;
        zloco::Body& o = bodies[scene.body_n++];
        box_of(b, o.mins, o.maxs);
        o.who = i;
        o.on_ladder = b.on_ladder;
    }
}

// ---- How behaviours follow each other -------------------------------------------------------------------------

int Run::make(const Start& s, int parent) {
    for (int i = 0; i < kActions; ++i) {
        if (m.act[i].act != Act::None) continue;
        m.act[i] = Action();
        m.act[i].act = s.act;
        m.act[i].parent = static_cast<int8_t>(parent);
        m.act[i].s = s;
        m.act[i].flag = s.flag;
        return i;
    }
    return -1;
}

// It is gone, with all it contains and whatever covers it.
void Run::drop(int i) {
    const int over = m.act[i].over, under = m.act[i].under;
    int child = m.act[i].child;
    m.act[i] = Action();
    while (child >= 0) {
        const int next = m.act[child].under;
        m.act[child].over = m.act[child].under = -1;
        drop(child);
        child = next;
    }
    if (under >= 0 && m.act[under].over == i) m.act[under].over = -1;
    if (over >= 0) {
        m.act[over].under = -1;
        drop(over);
    }
}

// [Bin] 0x103f77b0. The answer: what is on top of that stack now, -1 nothing.
int Run::apply(int i, const Result& r) {
    if (r.what == Do::Change) {
        if (r.itself) return apply(i, begin_action(i, i, m.act[i].under));
        const int n = r.next.act == Act::None ? -1 : make(r.next, m.act[i].parent);
        if (n < 0) return i;
        end_action(i);
        const Result began = begin_action(n, i, m.act[i].under);
        m.act[i].over = -1;
        drop(i);
        return apply(n, began);
    }
    if (r.what == Do::Suspend) {
        int top = i;
        while (m.act[top].over >= 0) top = m.act[top].over;
        const int n = make(r.next, m.act[i].parent);
        if (n < 0) return top;
        const int under = suspend(top);
        return apply(n, begin_action(n, under, under));
    }
    if (r.what == Do::Done) {
        const int under = m.act[i].under;
        if (under < 0) {
            drop(i);
            return -1;
        }
        end_action(i);
        const Result back = resume(under);
        m.act[i].over = -1;
        drop(i);
        return apply(under, back);
    }
    return i;
}

// [Bin] 0x103f6c10: its own beginning first, then that of what it contains.
Result Run::begin_action(int i, int prior, int under) {
    Action& s = m.act[i];
    s.started = true;
    s.suspended = false;
    if (prior >= 0) s.parent = m.act[prior].parent;
    if (s.parent >= 0) m.act[s.parent].child = static_cast<int8_t>(i);
    s.under = static_cast<int8_t>(under);
    if (under >= 0) m.act[under].over = static_cast<int8_t>(i);
    s.over = -1;
    const Result r = on_start(i);
    if (r.what == Do::Suspend) m.act[i].wish = Result();  // [Bin] what is asked for now replaces an earlier wish
    Start first;
    if (contains(i, &first)) {
        const int n = make(first, i);
        if (n >= 0) {
            Result begin;
            begin.what = Do::Change;
            begin.itself = true;
            s.child = static_cast<int8_t>(apply(n, begin));
        }
    }
    return r;
}

// [Bin] 0x103f6d70 (none of them does anything at its end).
void Run::end_action(int i) {
    if (!m.act[i].started) return;
    m.act[i].started = false;
    for (int k = m.act[i].child; k >= 0; k = m.act[k].under) end_action(k);
    if (m.act[i].over >= 0) end_action(m.act[i].over);
}

// [Bin] 0x103f6eb0.
int Run::suspend(int i) {
    m.act[i].suspended = true;
    on_suspend(i);
    if (m.act[i].child >= 0) m.act[i].child = static_cast<int8_t>(suspend(m.act[i].child));
    return i;
}

// [Bin] 0x103f7e30.
Result Run::resume(int i) {
    Action& s = m.act[i];
    if (!s.suspended || acts(s.wish.what)) return go();
    s.suspended = false;
    s.over = -1;
    if (s.parent >= 0) m.act[s.parent].child = static_cast<int8_t>(i);
    const Result r = on_resume(i);
    if (r.what == Do::Suspend) m.act[i].wish = Result();  // [Bin] what is asked for now replaces an earlier wish
    if (!acts(r.what) && s.child >= 0) {
        const int k = s.child;
        s.child = static_cast<int8_t>(apply(k, resume(k)));
    }
    return r;
}

// [Bin] 0x103f7d10: first what an event asked for, then its own update, then that of what it contains.
Result Run::think(int i) {
    Action& s = m.act[i];
    for (int k = s.under; k >= 0; k = m.act[k].under)
        if (m.act[k].wish.what == Do::Change || m.act[k].wish.what == Do::Done) return done();
    if (!s.started) {
        Result r;
        r.what = Do::Change;
        r.itself = true;
        return r;
    }
    if (acts(s.wish.what)) {
        const Result r = s.wish;
        s.wish = Result();
        return r;
    }
    for (int k = s.under; k >= 0; k = m.act[k].under)
        if (m.act[k].wish.what == Do::Suspend) {
            const Result r = m.act[k].wish;
            m.act[k].wish = Result();
            return r;
        }
    const Result r = on_update(i);
    if (r.what == Do::Suspend) m.act[i].wish = Result();  // [Bin] what is asked for now replaces an earlier wish
    if (!acts(r.what) && s.child >= 0) {
        const int k = s.child;
        s.child = static_cast<int8_t>(apply(k, think(k)));
    }
    return r;
}

// To the topmost of a stack first, then to those under it until one answers; then into what the topmost one
// contains.
void Run::tell(const Event& e) {
    for (int i = m.top; i >= 0 && m.act[i].started; i = m.act[i].child)
        for (int k = i; k >= 0; k = m.act[k].under) {
            const Result r = on_event(k, e);
            if (r.what == Do::Go) continue;
            keep(k, r);
            break;
        }
}

// [Bin] 0x104070f0: a wish gives way to a stronger one; of two alike the first stays, unless it was only that
// all is to stay as it is.
void Run::keep(int i, const Result& r) {
    Result& was = m.act[i].wish;
    if (r.prio > was.prio || (r.prio == was.prio && was.what == Do::Sustain)) was = r;
}

// ---- Its body -------------------------------------------------------------------------------------------------

// [Bin] 0x103f4970: clips it does not go back to.
bool passing(Clip k) {
    return k == Clip::FaceLeft || k == Clip::FaceRight || k == Clip::AboutFace || k == Clip::LandHard || k == Clip::LandNeutral || k == Clip::Fall;
}
bool changes_posture(Clip k) {
    return (k >= Clip::SitFromStand && k <= Clip::SitToLie) || (k >= Clip::LieFromStand && k <= Clip::LieToSit);
}

// [Bin] StartActivity (0x103f5a30).
bool Run::play(Clip k, uint8_t flags) {
    if (m.clip != Clip::None && (m.clip_flags & kNoInterrupt)) return false;
    if (m.clip == Clip::Fall && !m.legs.on_ground && m.legs.ladder < 0) return false;
    anim::SeqRef s;
    if (k == Clip::ShovedBackward && (m.traits & uncommon::kArmoured) && rint(1, 100) <= 50)  // the riot police
        s = anim::find_sequence(*a.rig, rint(0, 1) ? "shoved_backward_04j" : "shoved_backward_04g");
    if (!s.valid()) s = anim::select_weighted(*a.rig, clip_activity(k), &a.rng);
    if (!s.valid()) return false;
    // [Bin] 0x10407b90: one that is alert goes back to standing alert afterwards.
    if (m.clip != Clip::None && m.top >= 0 && m.act[m.top].act == Act::Behavior) {
        const int in = m.act[m.top].child;
        if (in >= 0 && m.act[in].act == Act::Alert && m.act[in].started) m.base = Clip::IdleAlert, m.base_flags = kMovesLevel;
    }
    a.anim.play(s);
    a.anim.set_rate(1.f);
    a.activity = clip_activity(k);
    m.clip = m.last = k;
    m.clip_flags = flags;
    if (!(flags & kPassing) && !passing(k)) m.base = k, m.base_flags = flags;
    m.changing = changes_posture(k);
    return true;
}

// [Bin] SetDesiredPosture (0x103f5930, its clips 0x103f4780): it is in the posture when the clip has ended.
void Run::posture(Posture want) {
    const Posture now = m.legs.posture;
    const bool calm = m.arousal == 0;
    Clip k = Clip::None;
    if (want == Posture::Sit) k = now == Posture::Sit ? Clip::None : now == Posture::Lie ? Clip::LieToSit : Clip::SitFromStand;
    else if (want == Posture::Lie) k = now == Posture::Sit ? Clip::SitToLie : now == Posture::Lie ? Clip::None : Clip::LieFromStand;
    else if (now == Posture::Sit) k = calm ? Clip::SitToStand : Clip::SitToStandAlert;
    else if (now == Posture::Lie) k = calm ? Clip::LieToStand : Clip::LieToStandAlert;
    m.legs.wanted = want;
    if (k == Clip::None) {
        m.legs.posture = want;
        return;
    }
    play(k, kMovesLevel);
    a.anim.set_rate(1.f);
}

// [Bin] 0x103f50d0: its head turns there at once, and stays.
void Run::aim(const float at[3]) {
    float e[3];
    eyes(e);
    const float d[3] = {at[0] - e[0], at[1] - e[1], at[2] - e[2]};
    m.param[Mind::kBodyYaw] = wrap180(yaw_of(d[0], d[1]) - m.legs.yaw);
    m.param[Mind::kBodyPitch] = -atan2f(d[2], sqrtf(d[0] * d[0] + d[1] * d[1])) / kRad;
}

// [Bin] in ZombieBotBody::Update (0x103f5d00): what comes after a clip that has ended.
void Run::end_clip() {
    if (!a.anim.finished()) return;
    const Clip k = m.clip != Clip::None ? m.clip : m.last;
    if (k == Clip::None) return;
    m.clip = Clip::None;
    m.clip_flags = 0;
    if (k == Clip::LandHard || k == Clip::LandNeutral || k == Clip::Fall) {
        play(m.base, m.base_flags);
    } else {
        if (k == Clip::Dismount && m.legs.ladder >= 0) {
            m.legs.leave_ladder();
            m.walker.climbed();
        }
        Event e{Event::Ended};
        e.clip = k;
        tell(e);
    }
    if (!m.changing) return;
    m.changing = false;
    m.legs.posture = m.legs.wanted;
    play(is(Posture::Sit) ? Clip::SitIdle : is(Posture::Lie) ? Clip::LieIdle : Clip::IdleNeutral, kMovesLevel);
}

// [Bin] the same: how it leans and steps, and how fast its clip runs.
void Run::pace() {
    if (m.clip_flags & kOwnRate) a.anim.set_rate(m.own_rate);
    if (m.changing || is(Posture::Sit) || is(Posture::Lie) || (m.clip_flags & kMovesLevel)) return;
    const zloco::Legs& l = m.legs;
    float f[2];
    facing(f);
    m.param[Mind::kMoveX] = (f[0] * l.vel[0] + f[1] * l.vel[1]) / l.run;
    m.param[Mind::kMoveY] = (f[1] * l.vel[0] - f[0] * l.vel[1]) / l.run;
    m.param[Mind::kLean] = l.lean;
    a.anim.set_param("move_x", m.param[Mind::kMoveX]);
    a.anim.set_param("move_y", m.param[Mind::kMoveY]);
    float rate = 1.f;
    if (l.on_ground && !(m.clip_flags & kOwnRate)) {
        const float own = a.anim.ground_speed(), going = sqrtf(l.vel[0] * l.vel[0] + l.vel[1] * l.vel[1]);
        if (own > 0 && going > own) rate = fminf(going / own, 12.f);
    }
    a.anim.set_rate(rate);
}

// [Bin] OnLandOnGround (0x103f49d0).
void Run::after_landing() {
    if (m.clip_flags & kMovesUp) return;
    const bool hard = m.legs.fell < -t.land_speed;
    if (hard) play(m.legs.ran > t.land_speed ? Clip::LandHard : Clip::LandNeutral, kMovesLevel | kNoInterrupt);
    else if (m.base != Clip::None) play(m.base, m.base_flags);
}

// ---- What it knows --------------------------------------------------------------------------------------------

void Run::box_of(const Context::Body& b, float mn[3], float mx[3]) const {
    for (int k = 0; k < 2; ++k) mn[k] = b.feet[k] - t.player_hull_radius, mx[k] = b.feet[k] + t.player_hull_radius;
    mn[2] = b.feet[2];
    mx[2] = b.feet[2] + b.height;
}

// [SDK] INextBot::GetRangeTo: from the point of its own box that is nearest to the other's middle, to its box.
float Run::range(const float mn[3], const float mx[3]) const {
    const float half = 0.5f * zloco::kWidth;
    const float lo[3] = {m.legs.feet[0] - half, m.legs.feet[1] - half, m.legs.feet[2]};
    const float hi[3] = {m.legs.feet[0] + half, m.legs.feet[1] + half, m.legs.feet[2] + m.legs.height()};
    float d2 = 0;
    for (int k = 0; k < 3; ++k) {
        const float p = fminf(fmaxf(0.5f * (mn[k] + mx[k]), lo[k]), hi[k]);
        const float d = p < mn[k] ? mn[k] - p : p > mx[k] ? p - mx[k] : 0.f;
        d2 += d * d;
    }
    return sqrtf(d2);
}

bool Run::find(const Prey& p, Target* o) const {
    *o = Target();
    auto box = [&](const float at[3], float half, float height) {
        memcpy(o->feet, at, sizeof o->feet);
        for (int k = 0; k < 2; ++k) o->mn[k] = at[k] - half, o->mx[k] = at[k] + half;
        o->mn[2] = at[2];
        o->mx[2] = at[2] + height;
        for (int k = 0; k < 3; ++k) o->mid[k] = o->eye[k] = 0.5f * (o->mn[k] + o->mx[k]);
    };
    if (!c) return false;
    switch (p.kind) {
        case Prey::Nobody: return false;
        case Prey::Survivor: {
            if (!alive(p.slot)) return false;
            const Context::Body& b = c->team[p.slot];
            box(b.feet, t.player_hull_radius, b.height);
            o->eye[2] = b.feet[2] + b.eye;
            memcpy(o->vel, b.vel, sizeof o->vel);
            o->player = true;
            o->down = !b.up;
            o->biled = b.biled;
            return true;
        }
        case Prey::Lure:
            if (!w || p.slot < 0 || p.slot >= kLures || !w->lure[p.slot]) return false;
            box(w->lure_at[p.slot], p.slot == kBeeping ? 4.f : 0.f, p.slot == kBeeping ? 8.f : 0.f);
            o->solid = p.slot == kBeeping;
            return true;
        case Prey::Infected:
            for (int i = 0; w && i < w->other_n; ++i) {
                const Other& n = w->others[i];
                if (n.uid != p.uid) continue;
                box(n.feet, n.half, n.height);
                o->standing = n.standing;
                return true;
            }
            return false;
        case Prey::Thing:
            if (!c->obstacle || !c->obstacle(p.model, obst::By::Infected, &o->thing)) return false;
            memcpy(o->mn, o->thing.mins, sizeof o->mn);
            memcpy(o->mx, o->thing.maxs, sizeof o->mx);
            o->thing.centre(o->mid);
            memcpy(o->eye, o->mid, sizeof o->eye);
            memcpy(o->feet, o->mid, sizeof o->feet);
            o->solid = c->world && c->world->model_solid(static_cast<uint32_t>(p.model));
            return true;
    }
    return false;
}

int Run::anybody() {
    int who[kTeam], n = 0;
    for (int i = 0; c && i < c->team_n && n < kTeam; ++i)
        if (alive(i)) who[n++] = i;
    return n ? who[rint(0, n - 1)] : -1;
}

// [Bin] 0x10290230: the nearest survivor covered in a Boomer's bile.
int Run::biled_survivor() const {
    int best = -1;
    float near2 = 10000.f * 10000.f;
    for (int i = 0; c && i < c->team_n; ++i) {
        if (!alive(i) || !c->team[i].biled) continue;
        const float d2 = apart2(c->team[i].feet, m.legs.feet);
        if (d2 < near2) near2 = d2, best = i;
    }
    return best;
}

bool Run::in_front(const float p[3]) const {
    float e[3];
    eyes(e);
    return m.gaze[0] * (p[0] - e[0]) + m.gaze[1] * (p[1] - e[1]) + m.gaze[2] * (p[2] - e[2]) > 0;
}

bool Run::clear(const float x[3], const float y[3], uint32_t mask, int but) const {
    if (!way.solid) return true;
    const float z[3] = {0, 0, 0};
    coll::Trace tr;
    if (but >= 0) way.solid->skip(&but, 1);
    way.solid->trace(x, y, z, z, mask, &tr);
    if (but >= 0) way.solid->skip(nullptr, 0);
    return tr.fraction >= 1.f && !tr.start_solid;
}

// [Bin] ZombieBotVision::IsNoticed (0x103fd0a0): one that is calm takes no notice of everybody it could see.
bool Run::notices(const Context::Body& b, float far) const {
    if (m.arousal || b.biled) return true;
    const float s2 = len2(b.vel);
    if (s2 > 150.f * 150.f) return true;
    bool lit = false;
    if (b.flashlight) {
        float e[3], d[3];
        eyes(e);
        for (int k = 0; k < 3; ++k) d[k] = e[k] - b.feet[k];
        d[2] -= b.eye;
        unit(d, 3);
        lit = d[0] * b.look[0] + d[1] * b.look[1] + d[2] * b.look[2] > 0.9396f;
    }
    if (!lit && (s2 <= 30.f * 30.f || !b.up || b.held)) return false;
    float mn[3], mx[3];
    box_of(b, mn, mx);
    return range(mn, mx) < far;
}

// [SDK] IVision::IsAbleToSee, [Bin] 0x104b02d0.
bool Run::sees(const Context::Body& b, float far) const {
    float mn[3], mx[3], e[3];
    box_of(b, mn, mx);
    if (range(mn, mx) > far) return false;
    eyes(e);
    const float mid[3] = {b.feet[0], b.feet[1], b.feet[2] + 0.5f * b.height}, eye[3] = {b.feet[0], b.feet[1], b.feet[2] + b.eye};
    if (w && w->fog_end > 0 && apart2(e, mid) >= w->fog_end * w->fog_end) return false;
    if (!in_front(mid) && !in_front(eye)) return false;
    return notices(b, w && w->daylight ? kSeeDaylight : t.notice_near_range) && clear(e, mid, kSightMask);
}

// [Bin] ZombieBotVision's look (0x103fd5f0): the nearest survivor it sees; nobody while it sits, lies or ducks.
void Run::look() {
    if (m.now < m.look_at) return;
    m.look_at = m.now + (m.arousal ? rnd(1.f, 2.f) : m.look_calm);
    m.sees = -1;
    if (!is(Posture::Stand) || (w && !w->ready)) return;
    const bool dim = way.nav && m.area >= 0 && (way.nav->spawn_attr(m.area) & navm::kNavObscured);
    const float far = dim ? (m.arousal ? kSeeObscuredAlert : kSeeObscured) : w && w->daylight ? kSeeDaylight : m.arousal ? t.vision_range_alert : t.vision_range;
    float best = 1e30f;
    for (int i = 0; i < c->team_n; ++i) {
        if (!alive(i)) continue;
        float mn[3], mx[3];
        box_of(c->team[i], mn, mx);
        const float d = range(mn, mx);
        if (d < best && sees(c->team[i], far)) best = d, m.sees = static_cast<int8_t>(i);
    }
}

// [Bin] 0x10400610: the first thing above it is the sky. [Ours] the map's data does not say which brushes are the
// sky's: under one that has nothing above it, it is outdoors.
bool Run::outdoors() const {
    if (!way.solid) return true;
    const float z[3] = {0, 0, 0};
    float from[3] = {m.legs.feet[0], m.legs.feet[1], m.legs.feet[2] + 1.f};
    for (int k = 0; k < 2; ++k) {
        const float to[3] = {from[0], from[1], from[2] + 32768.f};
        coll::Trace tr;
        way.solid->trace(from, to, z, z, kBlowMask, &tr);
        if (tr.fraction >= 1.f && !tr.start_solid) return true;
        if (k || tr.brush < 0) return false;
        float mn[3], mx[3];
        way.solid->brush_bounds(static_cast<uint32_t>(tr.brush), mn, mx);
        from[2] = mx[2] + 1.f;
    }
    return false;
}

// [Bin] 0x1020a1a0: level floor all round, `half` to each side.
bool Run::room(float half) const {
    if (!way.solid) return true;
    const float side = half / 3.f, lo[3] = {-side, -side, 0.f}, hi[3] = {side, side, 10.f};
    float low = 1e30f, high = -1e30f;
    for (int i = 0; i < 9; ++i) {
        const float x = m.legs.feet[0] + static_cast<float>(i % 3 - 1) * 2.f * side, y = m.legs.feet[1] + static_cast<float>(i / 3 - 1) * 2.f * side;
        const float from[3] = {x, y, m.legs.feet[2] + zloco::kCrouch}, to[3] = {x, y, m.legs.feet[2] - 100.f};
        coll::Trace tr;
        way.solid->trace(from, to, lo, hi, way.mask, &tr);
        if (tr.start_solid) return false;
        if (tr.fraction >= 1.f) continue;
        if (tr.normal[2] < 0.9f) return false;
        low = fminf(low, tr.end[2]);
        high = fmaxf(high, tr.end[2]);
        if (high - low > 10.f) return false;
    }
    return true;
}

bool Run::in_water() const {
    if (!way.solid) return false;
    const float z[3] = {0, 0, 0};
    coll::Trace tr;
    way.solid->trace(m.legs.feet, m.legs.feet, z, z, vmapfmt::CONTENTS_WATER | 0x10u, &tr);
    return tr.start_solid;
}

// ---- Its way --------------------------------------------------------------------------------------------------

bpath::Here Run::here() const {
    const zloco::Legs& l = m.legs;
    bpath::Here h;
    h.dt = kStep;
    memcpy(h.feet, l.feet, sizeof h.feet);
    memcpy(h.vel, l.vel, sizeof h.vel);
    memcpy(h.floor, l.normal, sizeof h.floor);
    h.on_ground = l.on_ground;
    h.ducked = l.posture == Posture::Crouch;
    h.on_ladder = l.ladder >= 0;
    h.area = m.area;
    h.busy = l.busy;
    h.motion = l.motion;
    return h;
}

// [Bin] 0x104b1bd0: where its victim will be by the time it is there.
void Run::predict(const Target& o, float out[3]) const {
    memcpy(out, o.feet, 3 * sizeof(float));
    if (!way.nav || !way.nav->ok()) return;
    float d[2] = {o.feet[0] - m.legs.feet[0], o.feet[1] - m.legs.feet[1]};
    const float r = unit(d, 2);
    if (r > 500.f) return;
    const float secs = 0.5f + r / (m.legs.run + 0.0001f);
    float lead[2] = {o.vel[0] * secs, o.vel[1] * secs};
    const float along = dot2(lead, d);
    if (along < 0) lead[0] -= d[0] * along, lead[1] -= d[1] * along;  // it comes this way: only what goes aside
    if (lead[0] * lead[0] + lead[1] * lead[1] > 6.f * 6.f) {
        const float to[3] = {o.feet[0] + lead[0], o.feet[1] + lead[1], o.feet[2]};
        float part = 1.f;
        if (!bpath::passable(way, shape, o.feet, to, false, &part)) lead[0] *= part, lead[1] *= part;
    }
    const float at[3] = {o.feet[0] + lead[0], o.feet[1] + lead[1], o.feet[2]};
    const int area = way.nav->nearest_area(at, 10000.f);
    if (area < 0 || at[2] - way.nav->height(area, at[0], at[1]) > zloco::kClimb) return;
    memcpy(out, at, sizeof at);
}

// [Bin] DirectChasePath's update (0x103bab10): straight at it if that is free, else by a way over the mesh.
void Run::go_after(const Prey& p, const Target& o) {
    zloco::Legs& l = m.legs;
    const bool scrambles = !l.on_ground || l.busy || l.ladder >= 0;
    if (m.still_since < 0 && !scrambles && !m.walker.ahead(bpath::Kind::ClimbUp) && !m.walker.ahead(bpath::Kind::Gap)) {
        float at[3];
        predict(o, at);
        if (bpath::passable(way, shape, l.feet, at, false) && (!way.nav || !way.nav->ok() || straight_on_nav(*way.nav, l.feet, at))) {
            l.face(at);
            l.approach(at);
            m.walker.drop();
            m.walker.rest(here());
            m.walker.pace(l.want);
            m.has_way = true;
            return;
        }
    }
    refresh(p, o);
    follow();
    m.has_way = m.walker.has_route();
}

// [SDK] ChasePath::RefreshPath, with what server.dll's own does besides (0x103ba280).
void Run::refresh(const Prey& p, const Target& o) {
    bpath::Walker& k = m.walker;
    if (!way.nav || !way.nav->ok()) return;
    if (m.legs.ladder >= 0 && k.has_route()) {
        m.way_lives.start(m.now, 1.f);
        return;
    }
    if (!m.way_fails.over(m.now)) return;
    if (!(m.way_to == p)) {
        k.drop();
        m.way_fails.stop();
    }
    if (k.has_route()) {
        if (!m.way_lives.over(m.now)) return;
        const float far = 0.33f * sqrtf(apart2(o.feet, m.legs.feet));
        if (apart2(o.feet, k.route.end()) <= far * far && k.stuck_for() <= 2.f) return;
    }
    iway::Cost toll;
    toll.nav = way.nav;
    toll.climb = shape.jump;
    toll.bold = m.bold;
    toll.enraged = m.arousal == 2;
    toll.crowd = w ? w->crowd : nullptr;
    float at[3];
    predict(o, at);
    bpath::Route r;
    bool found = bpath::plan(way, shape, toll, m.legs.feet, m.area, at, -1, &r, false);
    if (!found && apart2(at, o.feet) > 1.f) found = bpath::plan(way, shape, toll, m.legs.feet, m.area, o.feet, -1, &r, false);
    ++m.ways;
    if (found) {
        k.set(std::move(r));
        m.way_to = p;
        m.way_lives.start(m.now, 0.5f);
    } else {
        m.way_fails.start(m.now, 0.005f * range(o));
        k.drop();
    }
}

// [Bin] PathFollower::Update (0x104b9180) for legs that climb.
void Run::follow() {
    zloco::Legs& l = m.legs;
    if (!m.walker.has_route()) {
        m.walker.rest(here());
        m.walker.pace(l.want);
        return;
    }
    bpath::Want want;
    m.walker.step(way, shape, here(), &a.rng, &want);
    if (want.climb && !l.climbing) {
        const int h = l.climb_up(scene, want.spot, want.up);
        if (h && play(climbing(h), kMovesLevel | kMovesUp | kPassing)) {
            l.climbs(want.spot);
            ++m.climbs;
        }
    }
    if (want.leap && l.on_ground && play(Clip::JumpGap, 0)) l.jump_gap(want.spot);
    if (want.ladder >= 0) {
        const bpath::Segment& g = m.walker.route.seg[static_cast<size_t>(want.ladder)];
        if (g.link >= 0) l.take_ladder(scene, g.link, g.kind == bpath::Kind::LadderUp);
    }
    if (want.look && l.on_ground) l.face(want.at);
    if (want.ask) l.approach(want.to);
    l.want = want.speed;
}

// [Bin] in 0x10400930: a ladder or a narrow place is near on its way: they queue there.
bool Run::tight_ahead() const {
    const bpath::Walker& k = m.walker;
    if (!k.has_route()) return false;
    float sum = 0;
    for (int i = k.goal; i < k.route.size() && sum < 750.f; ++i) {
        const bpath::Segment& s = k.route.seg[static_cast<size_t>(i)];
        float at[3];
        if (s.kind == bpath::Kind::LadderUp || s.kind == bpath::Kind::LadderDown) {
            if (s.link < 0) return false;
            const navm::NavMesh::LadderLink& l = way.nav->ladder_links()[static_cast<size_t>(s.link)];
            at[0] = l.middle[0], at[1] = l.middle[1];
            at[2] = fminf(fmaxf(m.legs.feet[2], l.top_z - l.length), l.top_z);
        } else if (s.area >= 0 && way.nav->lane(s.area)) {
            const vnavfmt::VnavArea& r = way.nav->area(s.area);
            at[0] = fminf(fmaxf(m.legs.feet[0], r.x0), r.x1), at[1] = fminf(fmaxf(m.legs.feet[1], r.y0), r.y1);
            at[2] = way.nav->height(s.area, at[0], at[1]);
        } else {
            sum += s.length;
            continue;
        }
        const float d = sqrtf(apart2(at, m.legs.feet));
        return d > 0 && d < 300.f;
    }
    return false;
}

// [Bin] 0x10400930: chasers keep apart.
void Run::avoid(float far) {
    const zloco::Legs& l = m.legs;
    if (l.busy || !l.on_ground || far <= 250.f || tight_ahead()) return;
    float sum[3] = {0, 0, 0};
    for (int i = 0; i < near_n; ++i) {
        float d[3] = {near[i][0] - l.feet[0], near[i][1] - l.feet[1], near[i][2] - l.feet[2]};
        const float r = unit(d, 3) + 0.001f;
        if (r >= kAvoidFar) continue;
        const float k = r <= kAvoidNear ? 1.f : (kAvoidFar - r) / (kAvoidFar - kAvoidNear);
        for (int q = 0; q < 3; ++q) sum[q] -= d[q] * k;
    }
    if (len2(sum) > 1.f) unit(sum, 3);
    if (len2(sum) <= 0) return;
    const float at[3] = {l.feet[0] + sum[0] * kAvoidPower, l.feet[1] + sum[1] * kAvoidPower, l.feet[2] + sum[2] * kAvoidPower};
    m.legs.approach(at);
}

// ---- The calm ones --------------------------------------------------------------------------------------------

bool Run::contains(int i, Start* first) {
    const Action& s = m.act[i];
    if (s.act == Act::Behavior) return *first = a_(Act::Wander), true;
    if (s.act == Act::Attack) return *first = a_(Act::Chase), true;
    if (s.act != Act::Wander || s.flag) return false;
    // [Bin] 0x1041ad80: how it is when it comes into being, or has lost interest.
    const int r = rint(0, 100);
    if (way.nav && m.area >= 0 && (way.nav->spawn_attr(m.area) & navm::kNavLyingDown) && r < 50) return *first = a_(Act::Lie), true;
    if (w && w->daylight) return *first = a_(Act::Dazed), true;
    const bool out = outdoors();
    *first = a_(r < (out ? 5 : 15) ? Act::Lie : r < (out ? 10 : 30) ? Act::Sit : Act::Dazed);
    return true;
}

// [Bin] 0x10419b90: it takes notice of a place, and turns there a moment later.
void Run::notice(int i, const float at[3]) {
    Action& s = m.act[i];
    if (s.t[kNotice].on()) return;
    memcpy(s.s.at, at, sizeof s.s.at);
    const float slow = is(Posture::Lie) ? 3.f : is(Posture::Sit) ? 2.f : w && w->daylight ? 0.5f : 1.f;
    s.t[kNotice].start(m.now, rnd(0.3f, 1.f) * slow);
}

// [Bin] InfectedStandDazed when a clip has ended (0x10419700).
Result Run::what_next(int i) {
    if ((w && w->daylight) || !m.act[i].flag) return to(a_(Act::Stagger), 1);
    const int r = rint(0, 100);
    const bool out = outdoors();
    return to(a_(r < (out ? 5 : 15) ? Act::Lie : r < (out ? 10 : 30) ? Act::Sit : Act::Stagger), 1);
}

// [Bin] InfectedWander::OnContact (0x1041a310), InfectedAlert::OnContact (0x1040f410).
Result Run::calm_contact(int i, const Event& e) {
    Action& s = m.act[i];
    if (e.with == Event::Survivor) return to(runs_away() ? a_(Act::Flee) : after(Prey::survivor(e.slot)), 1);
    if (e.with != Event::Another || !e.other) return go(1);
    if (e.other->special) return first_do(pushed(e.other->feet), 1);
    if (s.act == Act::Alert) return go(1);
    if (e.other->enraged) return first_do(pushed(e.other->feet), 1);
    if (!s.t[kBrawl].over(m.now)) return go(1);
    if (static_cast<float>(rint(0, 100)) < kBrawlChance && !e.other->witch) return to(after(Prey::infected(e.other->uid)), 1);
    s.t[kBrawl].start(m.now, 3.f);
    return go(1);
}

// [Bin] InfectedWander::OnSound (0x1041a8a0): it hears shots close by, and who runs.
Result Run::calm_sound(int i, const Event& e) {
    Target o;
    if (!find(Prey::survivor(e.slot), &o)) return go(1);
    const Context::Body& b = c->team[e.slot];
    const float r = range(o);
    bool heard = false;
    if (b.fired_ago < 1.f) {
        const float dull = is(Posture::Lie) ? t.attention_lying : is(Posture::Stand) ? 1.f : t.attention_sitting;
        heard = r < t.hear_gunfire_range * dull;
    }
    if (!heard && b.ran_for > 2.f) {
        heard = r < t.hear_runner_near;
        if (!heard && r < t.hear_runner_far) {
            float d[3], v[3] = {b.vel[0], b.vel[1], b.vel[2]};
            for (int k = 0; k < 3; ++k) d[k] = b.feet[k] - m.legs.feet[k];
            unit(d, 3);
            unit(v, 3);
            heard = d[0] * v[0] + d[1] * v[1] + d[2] * v[2] < t.hear_toward_dot;  // straight at it
        }
    }
    if (heard) notice(i, o.mid);
    return go(1);
}

// ---- Alert ----------------------------------------------------------------------------------------------------

// [Bin] 0x104071e0: round to the place, with the clip for that side.
bool Run::turn_to(int i) {
    Action& s = m.act[i];
    float d[2] = {s.s.at[0] - m.legs.feet[0], s.s.at[1] - m.legs.feet[1]}, f[2];
    unit(d, 2);
    facing(f);
    const float ahead = dot2(f, d), left = f[0] * d[1] - f[1] * d[0];
    const bool hurt = s.flag;
    const Clip k = ahead > 0.7071f    ? hurt ? Clip::AheadHurt : Clip::Ahead
                   : ahead < -0.7071f ? hurt ? Clip::BehindHurt : Clip::Behind
                   : left > 0.7071f   ? hurt ? Clip::LeftHurt : Clip::Left
                                      : hurt ? Clip::RightHurt : Clip::Right;
    if (!play(k, kMovesLevel | kOwnRate)) return false;
    s.t[kDeaf].start(m.now, rnd(1.f, 2.f));
    s.t[kGiveUp].start(m.now, rnd(5.f, 15.f));
    return true;
}

// [Bin] InfectedAlert::Update (0x10407450).
Result Run::alert(int i) {
    Action& s = m.act[i];
    if (w && w->panic) {
        const int k = anybody();
        if (k >= 0) return to(after(Prey::survivor(k)));
    }
    if (s.t[kNewPlace].on() && s.t[kNewPlace].over(m.now)) {
        turn_to(i);
        s.t[kNewPlace].stop();
    }
    Target o;
    if (m.sees >= 0 && find(Prey::survivor(m.sees), &o)) {
        if (s.t[kAcquire].on()) {
            aim(o.eye);
            if (s.t[kAcquire].over(m.now)) return to(after(Prey::survivor(m.sees)));
        } else {
            const float far = fminf(fmaxf((range(o) - t.acquire_near_range) / (t.acquire_far_range - t.acquire_near_range), 0.f), 1.f);
            const float secs = t.acquire_near_time + far * (t.acquire_far_time - t.acquire_near_time);
            s.t[kAcquire].start(m.now, secs * rnd(1.f - t.acquire_variance, 1.f + t.acquire_variance));
            if (m.clip != Clip::IdleAcquire) play(Clip::IdleAcquire, kMovesLevel);
        }
    } else if (s.t[kAcquire].on()) {
        s.t[kAcquire].stop();
        play(Clip::IdleAlert, kMovesLevel);
    }
    if (s.t[kGiveUp].over(m.now) && m.clip != Clip::AlertToNeutral) play(Clip::AlertToNeutral, kMovesLevel);
    return go();
}

// ---- After somebody -------------------------------------------------------------------------------------------

// [Bin] InfectedAttack::Update (0x10411200): when there is nothing left to do.
Result Run::attack_update(int i) {
    const Action& s = m.act[i];
    if (s.child >= 0) return go();
    if (!s.flag) {
        m.sees = -1;
        return to(a_(Act::Wander));
    }
    float at[3];
    for (int k = 0; k < 3; ++k) at[k] = m.legs.feet[k] + 100.f * m.legs.motion[k];
    return to(alerted(at, false));
}

// [Bin] ChaseVictim::Update (0x104129c0), in its order.
Result Run::chase(int i) {
    Action& s = m.act[i];
    zloco::Legs& l = m.legs;
    Prey& v = victim(i);
    if (!(v.kind == Prey::Lure && v.slot == kBeeping)) {
        const int k = biled_survivor();
        if (k >= 0) v = Prey::survivor(k);
    }
    Target o;
    if (!find(v, &o)) return to(a_(Act::Lost));
    if (m.still_since >= 0 && m.now - m.still_since > 3.f) {
        if (!w || !w->areas || m.area < 0 || w->areas->potentially_visible(m.area)) return done();
        m.begone = true;
    }
    aim(o.eye);
    float e[3];
    eyes(e);
    if (l.on_ground && l.ladder < 0 && o.feet[2] <= e[2]) {
        const float r = range(o);
        if (len2(o.vel) < t.victim_still_speed * t.victim_still_speed && r < t.attack_min_range) {
            l.halt();
            Start p = a_(Act::Punch);
            p.prey = v;
            return first_do(p);
        }
        if (r < t.attack_on_the_run_range && !(o.player && o.down) && s.t[kSwipeAgain].over(m.now) && !a.anim.gesture_active() &&
            (in_front(o.mid) || in_front(o.eye))) {
            const anim::SeqRef g = anim::select_weighted(*a.rig, kSwipe, &a.rng);
            if (g.valid()) a.anim.play_gesture(g);
            s.t[kSwipeAgain].start(m.now, t.attack_interval);
        }
    }
    if (o.player && !o.biled && m.sees >= 0 && m.sees != v.slot) {
        Target n;
        const Prey nearer = Prey::survivor(m.sees);
        if (find(nearer, &n) && range(n) < range(o) && range(n) < kChangeTarget) v = nearer, o = n;
    }
    l.want = l.run;
    go_after(v, o);
    avoid(range(o));
    if (l.busy || l.ladder >= 0 || !l.on_ground) return go();
    if (m.has_way) {
        const Clip k = (m.traits & uncommon::kMudman) ? Clip::CrawlRun : is(Posture::Stand) ? Clip::Run : Clip::CrouchRun;
        if (m.clip != k) play(k, 0);
    } else {
        if (m.clip != Clip::Unable) play(Clip::Unable, kMovesLevel);
        l.face_now(yaw_of(o.feet[0] - l.feet[0], o.feet[1] - l.feet[1]));
    }
    return go();
}

// [Bin] ChaseVictim::OnContact (0x10411bf0).
Result Run::chase_contact(int i, const Event& e) {
    Prey& v = victim(i);
    if (e.with == Event::Survivor) {
        Target o;
        const Context::Body& b = c->team[e.slot];
        if (v.kind == Prey::Survivor && v.slot != e.slot && find(v, &o) && o.biled && b.up && !b.held) {
            float d[3];
            for (int k = 0; k < 3; ++k) d[k] = b.feet[k] - m.legs.feet[k];
            unit(d, 3);
            d[2] += 0.33f;
            m.push.slot = static_cast<int8_t>(e.slot);
            for (int k = 0; k < 3; ++k) m.push.dir[k] = d[k] * kPushAway;
            return go(1);  // it stays after the one covered in bile
        }
        if (alive(e.slot)) v = Prey::survivor(e.slot);
        return go(1);
    }
    if (e.with != Event::Thing || !c || !c->obstacle) return go(1);
    obst::Obstacle o;
    if (!c->obstacle(e.model, obst::By::Infected, &o)) return go(1);
    Start beat = a_(Act::Punch);
    beat.prey = Prey::thing(e.model);
    const bool stuck = m.walker.stuck();
    float f[2];
    facing(f);
    const float runs = -(m.legs.motion[0] * e.normal[0] + m.legs.motion[1] * e.normal[1] + m.legs.motion[2] * e.normal[2]);
    const float faces = -(f[0] * e.normal[0] + f[1] * e.normal[1]);
    switch (o.kind) {
        case obst::Kind::PropDoor:
            if (o.door == obst::Door::Closed) return first_do(beat, 1);
            if (o.door == obst::Door::Open && stuck) infected::strike(&a, e.model, obst::Striker::StuckOn, 1);
            break;
        case obst::Kind::FuncDoor:
            if (o.locked) return first_do(beat, 1);
            if (m.now >= m.use_in) {
                m.use_in = m.now + 1.f;
                infected::strike(&a, e.model, obst::Striker::Use, 1);
            }
            break;
        case obst::Kind::Wall:
            if (runs > 0.99f || e.start_solid) return first_do(beat, 1);
            break;
        case obst::Kind::Smashable:
            if (!stuck && o.walkable) break;
            if (faces > (stuck ? 0.f : 0.9f) || e.start_solid) return first_do(beat, 1);
            break;
        case obst::Kind::Loose:
        case obst::Kind::None: break;
    }
    return go(1);
}

// [Bin] PunchVictim::Update (0x10413530), in its order.
Result Run::punch(int i) {
    Action& s = m.act[i];
    zloco::Legs& l = m.legs;
    const Prey& p = s.s.prey;
    Target o;
    if (!find(p, &o)) return p.kind == Prey::Survivor && !s.t[kVictimLives].over(m.now) ? go() : done();
    aim(o.eye);
    if (o.player) s.t[kVictimLives].start(m.now, rnd(1.f, 2.f));
    else if (!o.solid) return done();
    if (range(o) > t.attack_max_range) return done();
    Clip k = Clip::Punch;
    float at[2] = {o.mid[0], o.mid[1]};
    if (o.player) {
        if (o.down) k = Clip::PunchLow;
        if (a.anim.gesture_active()) k = m.clip;
    } else if (o.thing.is_door()) {
        k = o.thing.checkpoint ? Clip::ReachDoor : Clip::PunchDoor;
        const float dx = o.mx[0] - o.mn[0], dy = o.mx[1] - o.mn[1];
        at[0] = l.feet[0], at[1] = l.feet[1];
        if (dx <= dy) at[0] += o.mid[0] > l.feet[0] ? 1000.f : -1000.f;
        else at[1] += o.mid[1] > l.feet[1] ? 1000.f : -1000.f;
    } else {
        if (p.kind == Prey::Infected ? !o.standing : l.feet[2] > o.mid[2]) k = Clip::PunchLow;
        if (s.t[kLongEnough].over(m.now)) return done();
    }
    if (m.clip != k && k != Clip::None && !play(k, kMovesLevel) && m.clip != Clip::Punch) play(Clip::Punch, kMovesLevel);
    l.face(at);
    return go();
}

// [Bin] 0x10413cd0: the clip's blow lands.
void Run::blow(const Prey& p) {
    Target o;
    if (!find(p, &o) || range(o) >= t.attack_max_range) return;
    float e[3];
    eyes(e);
    if (!clear(e, o.mid, kBlowMask, p.kind == Prey::Thing ? p.model : -1)) return;
    if (p.kind == Prey::Thing) {
        infected::strike(&a, p.model, obst::Striker::Common, 1);
    } else if (p.kind == Prey::Survivor && p.slot < kTeam) {
        ++m.hits[p.slot];
    } else if (p.kind == Prey::Infected) {
        if (m.hit_uid != p.uid) m.hits_it = 0;
        m.hit_uid = p.uid;
        ++m.hits_it;
    }
}

// v1.0.6 [Bin] InfectedFlee::Update (0x10417920): along the map's main route, 1500 to 3000 further on, or back when a
// survivor is ahead of it or the end is near; a new place as soon as it is within 500 of the last.
Result Run::flee(int i) {
    Action& s = m.act[i];
    zloco::Legs& l = m.legs;
    const navm::NavMesh* nav = way.nav;
    if (nav && nav->ok() && !nav->route().empty() && s.t[kOver].over(m.now) && (!s.flag || apart2(l.feet, s.s.at) < 500.f * 500.f)) {
        const float here = nav->flow(m.area), all = nav->route_length();
        float first = -1e30f;
        for (int k = 0; c && k < c->team_n; ++k)
            if (alive(k) && c->team[k].up) first = fmaxf(first, c->team[k].flow);
        const float share = all > 0 ? here / all : 0.f, on = rnd(1500.f, 3000.f);
        const float want = share > 0.1f && (share > 0.9f || first > here) ? here - on : here + on;
        int to_area = nav->route().back();
        for (const int k : nav->route())
            if (nav->flow(k) >= want) {
                to_area = k;
                break;
            }
        iway::Away toll;
        toll.nav = nav;
        toll.areas = w ? w->areas : nullptr;
        toll.climb = shape.jump;
        nav->middle(to_area, s.s.at);
        bpath::Route r;
        ++m.ways;
        s.flag = bpath::plan(way, shape, toll, l.feet, m.area, s.s.at, to_area, &r, false);
        if (s.flag) m.walker.set(std::move(r));
        else m.walker.drop(), s.t[kOver].start(m.now, 1.f);  // [Ours] the game would stand there for good
    }
    l.want = l.run;
    follow();
    m.has_way = m.walker.has_route();
    avoid(1e9f);
    if (l.busy || l.ladder >= 0 || !l.on_ground) return go();
    const Clip k = !m.has_way ? Clip::IdleAlert : is(Posture::Stand) ? Clip::Run : Clip::CrouchRun;
    if (m.clip != k) play(k, k == Clip::IdleAlert ? kMovesLevel : 0);
    return go();
}

// [Bin] 0x1040e4f0: staggered by somebody at `from`. False: it is not in a state to.
bool Run::shoved(const float from[3]) {
    zloco::Legs& l = m.legs;
    const bool sat = is(Posture::Sit);
    if (!sat && !is(Posture::Stand)) return false;
    float d[2] = {from[0] - l.feet[0], from[1] - l.feet[1]}, f[2];
    unit(d, 2);
    facing(f);
    const float ahead = dot2(f, d), left = f[0] * d[1] - f[1] * d[0];
    auto stagger = [&](Clip up, Clip down) {
        if (sat && play(down, kMovesLevel)) return posture(Posture::Sit), true;  // it stays on the floor for now
        if (!play(up, kMovesLevel)) return false;
        posture(Posture::Stand);
        if (sat) posture(Posture::Sit);
        return true;
    };
    if (ahead > 0.7071f) {
        if (!stagger(Clip::ShovedBackward, Clip::SitShovedBackward)) return false;
        l.face_now(yaw_of(d[0], d[1]));
    } else if (ahead < -0.7071f) {
        if (!play(Clip::ShovedForward, kMovesLevel)) return false;
        posture(Posture::Stand);
        l.face_now(yaw_of(-d[0], -d[1]));
    } else if (left > 0.7071f) {
        if (!stagger(Clip::ShovedRight, Clip::SitShovedRight)) return false;
        l.face_now(yaw_of(d[1], -d[0]));
    } else {
        if (!stagger(Clip::ShovedLeft, Clip::SitShovedLeft)) return false;
        l.face_now(yaw_of(-d[1], d[0]));
    }
    return true;
}

// ---- Beginning, going on, waiting, going on again -------------------------------------------------------------

Result Run::on_start(int i) {
    Action& s = m.act[i];
    zloco::Legs& l = m.legs;
    const bool low = is(Posture::Sit) || is(Posture::Lie);
    switch (s.act) {
        case Act::None:
        case Act::Behavior: return go();
        case Act::Wander: m.arousal = 0; return go();
        case Act::Alert:  // [Bin] 0x1040ef30
            m.arousal = 1;
            if (low) return first_do(pose(Posture::Stand));
            return turn_to(i) ? go() : to(a_(Act::Wander));
        case Act::Attack:  // [Bin] 0x10412470
            m.arousal = 2;
            return low ? first_do(pose(Posture::Stand)) : go();
        case Act::Dazed: {  // [Bin] 0x104194d0
            s.flag = !low;
            if (low) return first_do(pose(Posture::Stand));
            if (rnd(0, 100.f) < 50.f) {
                const int r = rint(0, 100);
                return first_do(standing(r < 33 ? Clip::FaceLeft : r < 66 ? Clip::FaceRight : Clip::AboutFace, rnd(3.f, 15.f)));
            }
            play(Clip::IdleNeutral, kMovesLevel);
            return go();
        }
        case Act::Stagger:  // [Bin] 0x10418670: the clip walks it, round in a wide curve
            play(Clip::Walk, kMovesLevel);
            s.v[0] = rnd(-kStaggerTurn, kStaggerTurn);
            s.v[1] = 0;
            return go();
        case Act::Standing:
            s.clip = s.s.clip;
            if (s.s.secs > 0) s.t[kOver].start(m.now, s.s.secs);
            s.flag = !play(s.clip, kMovesLevel);  // [Ours] a model without that clip is done with it
            return go();
        case Act::Lean: {  // [Bin] 0x10418bf0
            const float* n = s.s.at;
            float f[2];
            facing(f);
            const float fn = f[0] * n[0] + f[1] * n[1], rn = f[1] * n[0] - f[0] * n[1];
            if (fn < -0.7071f) s.clip = Clip::LeanForward, s.v[0] = yaw_of(-n[0], -n[1]);
            else if (fn > 0.7071f) s.clip = Clip::LeanBackward, s.v[0] = yaw_of(n[0], n[1]);
            else if (rn > 0) s.clip = Clip::LeanLeft, s.v[0] = yaw_of(-n[1], n[0]);
            else s.clip = Clip::LeanRight, s.v[0] = yaw_of(n[1], -n[0]);
            const bool back = s.clip == Clip::LeanBackward;
            const float q = 0.25f * zloco::kWidth, half = 0.5f * zloco::kWidth;
            const float lo[3] = {-q, -q, zloco::kStand * (back ? 0.4f : 0.75f)}, hi[3] = {q, q, zloco::kStand * (back ? 0.6f : 1.f)};
            const float at[3] = {l.feet[0] - n[0] * half, l.feet[1] - n[1] * half, l.feet[2] - n[2] * half};
            coll::Trace tr;
            bpath::sweep(way, l.feet, at, lo, hi, false, &tr);
            if (tr.fraction >= 1.f && !tr.start_solid) return to(standing(Clip::AboutFace));  // nothing to lean on
            play(s.clip, kMovesLevel);
            s.t[kOver].start(m.now, rnd(5.f, 20.f));
            return go();
        }
        case Act::Sit:  // [Bin] 0x10418280
            if (in_water() || !room(30.f)) return to(a_(Act::Dazed));
            s.t[kOver].start(m.now, rnd(10.f, 30.f));
            return is(Posture::Sit) ? go() : first_do(pose(Posture::Sit));
        case Act::Lie:  // [Bin] 0x10418020
            if (in_water()) return to(a_(Act::Dazed));
            if (!room(50.f)) return to(a_(Act::Sit));
            s.t[kOver].start(m.now, rnd(15.f, 30.f));
            return is(Posture::Lie) ? go() : first_do(pose(Posture::Lie));
        case Act::Posture: posture(s.s.pose); return go();
        case Act::Chase:  // [Bin] 0x10412910
            m.still_since = -1.f;
            memcpy(m.anchor, l.feet, sizeof m.anchor);
            return go();
        case Act::Punch: s.t[kLongEnough].start(m.now, 3.f); return go();
        case Act::Lost:  // [Bin] 0x10410e30: it runs out
            if (l.ground_speed <= 0.9f * l.run || !play(Clip::RunToStand, kMovesLevel)) return done();
            s.t[kOver].start(m.now, 5.f);
            return go();
        case Act::Shoved:  // [Bin] 0x1040ebd0
            m.knock_n = m.knock_told = 0;
            if (l.ladder >= 0 || !shoved(s.s.at)) return after_shove(s, 0);
            return go();
        case Act::Flee:  // [Bin] 0x10416bf0
            m.walker.drop();
            m.way_to = Prey();
            s.flag = false;
            return low ? first_do(pose(Posture::Stand)) : go();
    }
    return go();
}

Result Run::on_update(int i) {
    Action& s = m.act[i];
    zloco::Legs& l = m.legs;
    switch (s.act) {
        case Act::None:
        case Act::Behavior:
        case Act::Dazed:
        case Act::Shoved: return go();
        case Act::Wander:  // [Bin] 0x10419e90
            if (s.t[kNotice].on()) return s.t[kNotice].over(m.now) ? to(alerted(s.s.at, false)) : go();
            for (const int k : {w && w->panic ? anybody() : -1, static_cast<int>(m.sees)}) {
                Target o;
                if (k >= 0 && find(Prey::survivor(k), &o)) notice(i, k == m.sees ? o.eye : o.mid);
            }
            return go();
        case Act::Alert: return alert(i);
        case Act::Attack: return attack_update(i);
        case Act::Stagger:  // [Bin] 0x104186f0
            s.v[1] = fminf(s.v[1] + kStaggerCurve * kStep, s.v[0]);
            l.face_now(l.yaw + s.v[1] * kStep);
            return go();
        case Act::Standing:  // [Bin] 0x10418a30
            if (s.t[kOver].on() && s.t[kOver].over(m.now)) s.flag = true;
            return s.flag ? done() : go();
        case Act::Lean: {  // [Bin] 0x10419100
            if (s.t[kOver].over(m.now)) return s.clip == Clip::LeanBackward ? done() : to(standing(Clip::AboutFace));
            const float d = wrap180(s.v[0] - l.yaw), most = kLeanTurn * kStep;
            l.face_now(l.yaw + (d > most ? most : d < -most ? -most : d));
            return go();
        }
        case Act::Sit:  // [Bin] 0x10418400
        case Act::Lie: {  // [Bin] 0x10417db0
            if (!s.t[kOver].over(m.now)) return go();
            const int r = rint(0, 100);
            const bool out = outdoors(), sit = s.act == Act::Sit;
            if (r < (out ? 25 : sit ? 50 : 75)) return to(a_(sit ? Act::Lie : Act::Sit));
            return to(a_(Act::Dazed));
        }
        case Act::Posture:  // [Bin] 0x1040e220
            if (l.posture == l.wanted) return done();
            if (!m.changing) posture(s.s.pose);
            return go();
        case Act::Chase: return chase(i);
        case Act::Flee: return flee(i);
        case Act::Punch: return punch(i);
        case Act::Lost: return m.clip != Clip::RunToStand || s.t[kOver].over(m.now) ? done() : go();
    }
    return go();
}

void Run::on_suspend(int i) {
    if (m.act[i].act == Act::Attack) a.anim.stop_gesture();
    if (m.act[i].act == Act::Chase) m.legs.halt();
}

Result Run::on_resume(int i) {
    Action& s = m.act[i];
    switch (s.act) {
        case Act::Wander: return to(a_(Act::Wander));
        case Act::Alert:  // [Bin] 0x104079b0
            if (!turn_to(i)) return to(a_(Act::Wander));
            s.t[kGiveUp].start(m.now, rnd(8.f, 12.f));
            return go();
        case Act::Dazed: play(Clip::IdleNeutral, kMovesLevel); return go();
        case Act::Stagger: return on_start(i);
        case Act::Lean:
        case Act::Lost: return done();
        case Act::Chase:
            m.still_since = -1.f;
            memcpy(m.anchor, m.legs.feet, sizeof m.anchor);
            return go();
        default: return go();
    }
}

Result Run::on_event(int i, const Event& e) {
    Action& s = m.act[i];
    zloco::Legs& l = m.legs;
    const bool calm = s.act == Act::Wander || s.act == Act::Alert;
    switch (e.what) {
        case Event::Contact:
            if (calm) return calm_contact(i, e);
            if (s.act == Act::Attack || s.act == Act::Punch) return sustain();
            if (s.act == Act::Chase) return chase_contact(i, e);
            if (s.act == Act::Lost) return done(1);
            if (s.act == Act::Flee)  // [Bin] 0x10416c30: who stands in its way is attacked
                return e.with == Event::Survivor && m.has_way && alive(e.slot) ? to(after(Prey::survivor(e.slot)), 1) : sustain();
            if (s.act == Act::Stagger) {  // [Bin] 0x10419230
                if (e.start_solid) return go(1);
                if (e.with == Event::Survivor) {
                    Target o;
                    if (find(Prey::survivor(e.slot), &o)) return to(alerted(o.mid, false), 1);
                }
                if (s.suspended) return go(1);
                if (e.with != Event::World || e.normal[2] >= 0.1f) return first_do(standing(Clip::AboutFace), 1);
                Start n = a_(Act::Lean);
                memcpy(n.at, e.normal, sizeof n.at);
                return first_do(n, 1);
            }
            if (s.act == Act::Shoved) {  // [Bin] 0x1040ea10: it takes others with it, and runs into walls
                const float v = sqrtf(len2(l.vel));
                if (v > kShoveFriend && e.with == Event::Another && e.other && !e.other->special) {
                    bool told = m.knock_n >= 4;
                    for (int k = 0; k < m.knock_n; ++k) told = told || m.knocks[k] == e.other->uid;
                    if (!told) m.knocks[m.knock_n++] = e.other->uid;
                }
                if (v > 50.f && (e.with == Event::World || e.with == Event::Thing) && !e.start_solid && e.normal[2] < 0.5f) {
                    const Clip k = m.clip;
                    if (k == Clip::ShovedBackward) play(Clip::WallBackward, kMovesLevel);
                    else if (k == Clip::ShovedForward) play(Clip::WallForward, kMovesLevel);
                    else if (k == Clip::ShovedLeft) play(Clip::WallLeft, kMovesLevel);
                    else if (k == Clip::ShovedRight) play(Clip::WallRight, kMovesLevel);
                }
                return sustain();
            }
            return go(1);
        case Event::Ended:
            if (s.act == Act::Alert) {  // [Bin] 0x10407a90
                if (e.clip == Clip::Ahead || e.clip == Clip::Behind || e.clip == Clip::Left || e.clip == Clip::Right) play(Clip::AlertToNeutral, kMovesLevel);
                if (e.clip == Clip::AlertToNeutral) return to(a_(Act::Wander), 1);
            } else if (s.act == Act::Dazed) {
                return what_next(i);
            } else if (s.act == Act::Stagger) {
                if (e.clip == Clip::Walk) return to(a_(Act::Dazed), 1);
            } else if (s.act == Act::Standing) {
                if (e.clip == s.clip) s.flag = true;
            } else if (s.act == Act::Lost) {
                if (e.clip == Clip::RunToStand) return done(1);
            } else if (s.act == Act::Shoved) {  // [Bin] 0x1040e900. [Ours] any other clip's end ends it too.
                if (e.clip >= Clip::SitShovedBackward && e.clip <= Clip::SitShovedLeft) posture(Posture::Stand);
                return after_shove(s, 1);
            }
            return go(1);
        case Event::Sound:
            if (s.act == Act::Wander) return calm_sound(i, e);
            if (s.act == Act::Attack) return sustain();
            if (s.act == Act::Alert) {  // [Bin] 0x10407d60
                const float* at = c->team[e.slot].feet;
                if (!s.t[kAcquire].on() && s.t[kNewPlace].over(m.now) && s.t[kDeaf].over(m.now) && apart2(s.s.at, at) > 50.f * 50.f) {
                    memcpy(s.s.at, at, sizeof s.s.at);
                    s.t[kNewPlace].start(m.now, rnd(0.3f, 2.f));
                }
                return sustain();
            }
            return go(1);
        case Event::Lure:
            if (calm) return to(after(e.prey), 2);
            if (s.act != Act::Attack) return go(1);
            s.s.prey = e.prey;
            return sustain();
        case Event::Shoved:
            if (s.act == Act::Shoved) {
                staggers = shoved(e.at);
                return sustain();
            }
            if (s.act == Act::Attack || s.act == Act::Flee) {
                staggers = true;
                Start n = pushed(e.at);
                n.away = e.by_survivor && runs_away();  // v1.0.6 [Bin] 0x1040ebd7
                return first_do(n, 2);
            }
            if (calm) {
                float d[2] = {e.at[0] - l.feet[0], e.at[1] - l.feet[1]}, f[2];
                unit(d, 2);
                facing(f);
                const float ahead = dot2(f, d);
                const bool lies = s.act == Act::Wander && is(Posture::Lie);
                if (e.by_survivor && (lies || ahead < (s.act == Act::Wander ? -0.7071f : -0.3f))) {  // [Bin] 0x104006d0
                    dies = !runs_away();  // v1.0.6 it leaves him cold
                    return go(1);
                }
                if (lies) return go(1);
                Start n = pushed(e.at);
                n.away = e.by_survivor && runs_away();
                n.flag = s.act == Act::Wander;
                memcpy(n.then, e.at, sizeof n.then);
                staggers = true;
                return first_do(n, 1);
            }
            return go(1);
        case Event::Hurt:
            if (s.act == Act::Attack && runs_away()) return to(a_(Act::Flee), 1);  // v1.0.6 [Bin] 0x10412606
            if (s.act == Act::Attack || s.act == Act::Shoved) return sustain();
            if (calm && e.uid) return to(after(Prey::infected(e.uid)), 1);
            if (calm && runs_away()) return to(a_(Act::Flee), 1);  // [Bin] 0x1040f389, 0x1041a20d
            if (s.act == Act::Wander) return to(alerted(e.at, true), 1);
            return go(1);
        case Event::Told: {
            Target o;
            if (e.prey.kind == Prey::Nobody || (c && !find(e.prey, &o))) return go(1);
            if (calm) return to(after(e.prey), 1);
            if (s.act == Act::Chase) victim(i) = e.prey;
            if (s.act == Act::Punch && !(e.prey == s.s.prey)) {
                victim(i) = e.prey;
                return done(1);
            }
            return go(1);
        }
        case Event::OthersDeath:
            if (s.act != Act::Alert) return go(1);
            if (!s.t[kAcquire].on() && s.t[kNewPlace].over(m.now) && s.t[kDeaf].over(m.now)) {  // [Bin] 0x10407bf0
                float x[3];
                eyes(x);
                const bool hidden = w && w->fog_end > 0 && apart2(x, e.at) >= w->fog_end * w->fog_end;
                if (!(e.club && apart2(e.at, l.feet) > 300.f * 300.f) && !hidden && clear(x, e.at, kSightMask)) {
                    memcpy(s.s.at, e.at, sizeof s.s.at);
                    s.t[kNewPlace].start(m.now, rnd(0.3f, 2.f));
                }
            }
            return sustain();
        case Event::Strikes:
            if (s.act == Act::Chase) blow(victim(i));
            if (s.act != Act::Punch) return go(1);
            blow(s.s.prey);
            return sustain();
        case Event::Cut: return go(1);
        case Event::Stuck:  // [Bin] 0x10416cf0
            if (s.act != Act::Flee) return go(1);
            s.flag = false;
            return sustain();
    }
    return go(1);
}

// ---- A step ---------------------------------------------------------------------------------------------------

void Run::neighbours() {
    near_n = 0;
    for (int i = 0; w && i < w->other_n && near_n < kMaxOthers; ++i) {
        const Other& o = w->others[i];
        if (o.uid == c->self || o.special || apart2(o.feet, m.legs.feet) > kNeighbours * kNeighbours) continue;
        memcpy(near[near_n], o.feet, sizeof near[0]);
        near_who[near_n++] = &o;
    }
    scene.near = near;
    scene.near_n = near_n;
}

// [SDK] INextBot::UpdateImmobileStatus.
void Run::immobile() {
    if (m.now < m.anchor_in) return;
    m.anchor_in = m.now + 1.f;
    if (apart2(m.anchor, m.legs.feet) > 30.f * 30.f) {
        memcpy(m.anchor, m.legs.feet, sizeof m.anchor);
        m.still_since = -1.f;
    } else if (m.still_since < 0) {
        m.still_since = m.now;
    }
}

// What was heard since the last step.
void Run::hear() {
    for (int k = 0; k < kLures; ++k) {
        if (!(m.lured & (1u << k)) || (m.traits & uncommon::kDeaf)) continue;
        Event e{Event::Lure};
        e.prey = Prey::lure(k);
        Target o;
        if (find(e.prey, &o) && (k == kBile || range(o) < t.force_attack_sound_range)) tell(e);
    }
    for (int k = 0; k < c->team_n; ++k) {
        if (!(m.heard & (1u << k)) || !alive(k)) continue;
        Event e{Event::Sound};
        e.slot = k;
        tell(e);
    }
    m.heard = m.lured = 0;
}

// [Bin] in Infected::Update (0x104059e0): one of a mob is sent on again until it runs.
void Run::mob() {
    if (!m.mob || m.arousal == 2) return;
    int who = biled_survivor();
    if (who < 0 && w && w->panic) who = anybody();
    if (who < 0) {
        float far = -1e30f;
        for (int k = 0; k < c->team_n; ++k)
            if (alive(k) && c->team[k].flow > far) far = c->team[k].flow, who = k;
        if (who < 0) who = anybody();  // nobody stands where that is known
    }
    if (who < 0) return;
    Event e{Event::Told};
    e.prey = Prey::survivor(who);
    tell(e);
}

// What it ran into, and what ran into it.
void Run::touched() {
    const zloco::Legs& l = m.legs;
    for (int k = 0; k < l.burst_n; ++k) infected::strike(&a, l.burst[k], obst::Striker::Burst, 1);
    for (int k = 0; k < l.met_n; ++k) {
        Event e{Event::Contact};
        e.with = Event::Another;
        e.other = near_who[l.met[k]];
        tell(e);
    }
    uint32_t met = 0;
    for (int k = 0; k < l.touch_n; ++k) {
        const zloco::Touch& h = l.touch[k];
        Event e{Event::Contact};
        e.with = h.who >= 0 ? Event::Survivor : h.model >= 0 ? Event::Thing : Event::World;
        e.slot = h.who;
        e.model = h.model;
        memcpy(e.normal, h.normal, sizeof e.normal);
        e.start_solid = h.start_solid;
        if (h.who >= 0) met |= 1u << h.who;
        tell(e);
    }
    const float half = 0.5f * zloco::kWidth;
    auto against = [&](const float feet[3], float wide, float high) {
        return fabsf(feet[0] - l.feet[0]) < half + wide + 1.f && fabsf(feet[1] - l.feet[1]) < half + wide + 1.f &&
               feet[2] < l.feet[2] + l.height() + 1.f && l.feet[2] < feet[2] + high + 1.f;
    };
    for (int k = 0; k < c->team_n; ++k) {
        const Context::Body& b = c->team[k];
        if (!b.alive || (met & (1u << k)) || !against(b.feet, t.player_hull_radius, b.height)) continue;
        Event e{Event::Contact};
        e.with = Event::Survivor;
        e.slot = k;
        tell(e);
    }
    for (int k = 0; w && k < w->other_n; ++k) {
        const Other& o = w->others[k];
        if (!o.special || !o.moving || !against(o.feet, o.half, o.height)) continue;
        Event e{Event::Contact};
        e.with = Event::Another;
        e.other = &o;
        tell(e);
    }
}

// [Bin] nb_update_frequency: the eyes, the behaviours, the body, the legs, in this order.
void Run::step() {
    zloco::Legs& l = m.legs;
    m.now += kStep;
    memcpy(m.from, l.feet, sizeof m.from);
    m.from_yaw = l.yaw;
    memcpy(m.was, m.param, sizeof m.was);
    l.begin();
    if (!m.eyes_known) facing(m.gaze);  // nobody looked where its head is
    neighbours();
    if (way.nav && way.nav->ok()) {
        const int at = way.nav->nearest_area(l.feet, 50.f);
        if (at >= 0) m.area = static_cast<int16_t>(at);
    }
    immobile();
    look();
    hear();
    if (m.top < 0) m.top = static_cast<int8_t>(make(a_(Act::Behavior), -1));
    m.top = static_cast<int8_t>(apply(m.top, think(m.top)));
    mob();

    zloco::Clip k;
    k.xy = m.clip_flags & kMovesLevel;
    k.z = m.clip_flags & kMovesUp;
    if (k.xy || k.z) a.anim.movement(kStep, k.delta, &k.turn);
    if (!l.on_ground && l.ladder < 0 && (k.z ? k.delta[2] / kStep : l.vel[2]) < -5.f) play(Clip::Fall, 0);
    end_clip();
    pace();
    k.then_xy = m.clip_flags & kMovesLevel;
    k.then_z = m.clip_flags & kMovesUp;

    const bool mobile = !m.changing && (is(Posture::Stand) || is(Posture::Crouch)), climbs = l.ladder >= 0;
    bool stuck = false;
    const zloco::Legs::Rung r = l.step(scene, k, mobile, &m.walker, &stuck);
    m.stucks = static_cast<uint16_t>(m.stucks + stuck);
    if (stuck) tell(Event{Event::Stuck});
    if (r == zloco::Legs::Rung::Climb) {
        const Clip rung = l.ladder_up ? Clip::ClimbUp : Clip::ClimbDown;
        if (m.clip != rung) play(rung, kMovesUp);
    } else if (r == zloco::Legs::Rung::Dismount) {
        if (!play(Clip::Dismount, kMovesLevel | kMovesUp)) l.leave_ladder();
    }
    if (climbs && l.ladder < 0) m.walker.climbed();
    if (l.left_ground && m.act[m.top].act == Act::Behavior && m.arousal == 2) a.anim.stop_gesture();
    if (l.landed) after_landing();
    touched();
}

infected::State state_of(const Mind& m) {
    using S = infected::State;
    int i = m.top;
    while (i >= 0 && m.act[i].child >= 0) i = m.act[i].child;
    if (i < 0) return S::Idle;
    switch (m.act[i].act) {
        case Act::Stagger: return S::Wander;
        case Act::Sit: return S::Sit;
        case Act::Lie: return S::Lie;
        case Act::Alert: return S::React;
        case Act::Attack:
        case Act::Chase:
        case Act::Flee: return S::Chase;
        case Act::Punch: return m.act[i].s.prey.kind == Prey::Thing ? S::Smash : S::Attack;
        case Act::Lost: return S::Lost;
        case Act::Shoved: return S::Shoved;
        case Act::Posture:
            if (m.arousal == 2) return S::Chase;
            if (m.arousal == 1) return S::React;
            return m.act[i].s.pose == Posture::Sit ? S::Sit : m.act[i].s.pose == Posture::Lie ? S::Lie : S::Idle;
        default: return S::Idle;
    }
}

// Where it is between this step and the last one ([SDK] what the game's clients draw).
void draw(Agent* a) {
    Mind& m = a->mind;
    const float f = fminf(m.since / kStep, 1.f);
    for (int k = 0; k < 3; ++k) a->pos[k] = m.drawn[k] = m.from[k] + (m.legs.feet[k] - m.from[k]) * f;
    a->yaw_deg = m.drawn_yaw = wrap180(m.from_yaw + wrap180(m.legs.yaw - m.from_yaw) * f);
    static const char* const names[Mind::kParams] = {"move_x", "move_y", "lean_yaw", "body_yaw", "body_pitch"};
    for (int k = 0; k < Mind::kParams; ++k) a->anim.set_param(names[k], m.was[k] + (m.param[k] - m.was[k]) * f);
    a->state = state_of(m);
    a->on_ground = m.legs.on_ground;
    a->ground_model = m.legs.ground;
    a->vz = m.legs.vel[2];
    if (a->on_ground) a->fall_from = a->pos[2];
}

}  // namespace

const char* clip_activity(Clip k) { return k < Clip::kCount ? kActivity[static_cast<size_t>(k)] : ""; }

const char* act_name(Act a) {
    static const char* const names[] = {"none",     "behavior", "wander", "alert",   "attack", "dazed", "stagger", "standing",
                                        "lean",     "sit",      "lie",    "posture", "chase",  "punch", "lost",    "shoved",  "flee"};
    return names[static_cast<size_t>(a)];
}

void begin(Agent* a, const Tuning& t) {
    Mind& m = a->mind;
    const bool mob = m.mob;
    const uint8_t traits = m.traits;
    m = Mind();
    m.mob = mob;
    m.traits = traits;
    m.legs.reset(a->pos, a->yaw_deg, t.run_speed * a->speed_scale);
    m.walker.reset(a->pos);
    Run r(a, nullptr, t);
    m.shoves = static_cast<int8_t>(r.rint(2, 5));  // [Bin] 0x104149c0
    m.bold = r.rnd(0, 1.f);
    m.own_rate = r.rnd(0.9f, 1.1f);
    m.look_calm = 0.5f * r.rnd(0.4f, 0.6f);
    memcpy(m.from, a->pos, sizeof m.from);
    memcpy(m.drawn, a->pos, sizeof m.drawn);
    memcpy(m.anchor, a->pos, sizeof m.anchor);
    m.from_yaw = m.drawn_yaw = a->yaw_deg;
    m.since = kStep;  // the first step comes with the first update
    m.top = static_cast<int8_t>(r.make(Run::a_(Act::Behavior), -1));
    r.play(Clip::IdleNeutral, kMovesLevel);
    m.begun = m.fresh = true;
}

void update(Agent* a, float dt, const Context& c, const Tuning& t) {
    Mind& m = a->mind;
    if (!m.begun) begin(a, t);
    // Moved from outside since: a lift, a push.
    float by[3] = {a->pos[0] - m.drawn[0], a->pos[1] - m.drawn[1], a->pos[2] - m.drawn[2]};
    const float turned = wrap180(a->yaw_deg - m.drawn_yaw);
    if (len2(by) > 1e-6f) {
        m.legs.shift(by);
        for (int k = 0; k < 3; ++k) m.from[k] += by[k];
    }
    if (fabsf(turned) > 1e-3f) {
        m.legs.face_now(m.legs.yaw + turned);
        m.from_yaw = wrap180(m.from_yaw + turned);
    }
    int steps = 0;
    for (float left = dt; left > 1e-6f;) {
        if (m.since >= kStep - 1e-4f) {
            if (++steps > 5) break;  // a very long frame: the rest of it is lost
            Run r(a, &c, t);
            r.step();
            m.since = 0;
            if (m.fresh) m.fresh = false, m.since = r.rnd(0, 0.9f * kStep);  // so that not all of them step in the same frame
        }
        const float part = fminf(left, kStep - m.since);
        a->anim.advance(part, a);
        m.since += part;
        left -= part;
        if (!a->pending_hits) continue;
        Run r(a, &c, t);
        for (; a->pending_hits; --a->pending_hits) r.tell(Event{Event::Strikes});
    }
    m.eye_in -= dt;
    draw(a);
}

void set_eyes(Agent* a, const float eye[3], const float look[3]) {
    Mind& m = a->mind;
    memcpy(m.eye, eye, sizeof m.eye);
    memcpy(m.gaze, look, sizeof m.gaze);
    m.eyes_known = true;
    m.eye_in = 1.f + static_cast<float>(anim::next_random(&a->rng) >> 8) / 16777216.f;  // [Bin] 0x103fe110: 1 to 2 s
}

void attack(Agent* a, const Prey& who, const Tuning& t) {
    if (a->mind.top < 0) return;
    Event e{Event::Told};
    e.prey = who;
    Run(a, nullptr, t).tell(e);
}

// [Bin] InfectedBehavior::OnShoved (0x10414540): it takes two to five shoves; one more by a survivor kills it.
Shove shove(Agent* a, const float from[3], bool survivor, const Tuning& t) {
    Mind& m = a->mind;
    if (m.top < 0) return Shove::Nothing;
    if (m.shoves >= 0) --m.shoves;
    // v1.0.6 nor Jimmy Gibbs Jr. (0x1041456c), and a fallen survivor never dies of a shove (0x104006f6).
    if (m.shoves < 0 && survivor && !(m.traits & (uncommon::kArmoured | uncommon::kJimmyGibbs | uncommon::kFallen))) return Shove::Dies;
    Run r(a, nullptr, t);
    Event e{Event::Shoved};
    memcpy(e.at, from, sizeof e.at);
    e.by_survivor = survivor;
    r.tell(e);
    return r.dies ? Shove::Dies : r.staggers ? Shove::Staggers : Shove::Nothing;
}

bool dies_by_the_head(const Mind& m) {
    if (m.traits & uncommon::kJimmyGibbs) return false;
    if (!(m.traits & uncommon::kFallen)) return true;
    // ACT_TERROR_IDLE_NEUTRAL, _IDLE_ALERT_AHEAD, _WALK_NEUTRAL, _CROUCH_IDLE_NEUTRAL, _SIT_IDLE
    return m.clip == Clip::IdleNeutral || m.clip == Clip::Ahead || m.clip == Clip::Walk || m.clip == Clip::SitIdle;
}

// [Bin] InfectedBehavior::OnInjured (0x10414ff0).
void stagger(Agent* a, const float from[3], const Tuning& t) {
    Run r(a, nullptr, t);
    for (int i = 0; i < kActions; ++i)
        if (a->mind.act[i].act == Act::Behavior) r.keep(i, Run::first_do(Run::pushed(from), 1));
}

void hurt(Agent* a, const float from[3], uint32_t by_infected, const Tuning& t) {
    if (a->mind.top < 0) return;
    Event e{Event::Hurt};
    memcpy(e.at, from, sizeof e.at);
    e.uid = by_infected;
    Run(a, nullptr, t).tell(e);
}

void other_killed(Agent* a, const float at[3], bool club, const Context& c, const Tuning& t) {
    if (a->mind.top < 0 || a->mind.arousal != 1) return;
    Event e{Event::OthersDeath};
    memcpy(e.at, at, sizeof e.at);
    e.club = club;
    Run(a, &c, t).tell(e);
}

Act doing(const Mind& m) {
    int i = m.top;
    while (i >= 0 && m.act[i].child >= 0) i = m.act[i].child;
    return i < 0 ? Act::None : m.act[i].act;
}

Prey prey(const Mind& m) {
    for (const Action& s : m.act)
        if (s.act == Act::Attack && s.started) return s.s.prey;
    return Prey();
}

}  // namespace cmind
