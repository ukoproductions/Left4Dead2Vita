// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.45: the survivor bots, the other three survivors. Their models and animations are the
// game's (chrconv --survivors); their decisions follow game/survivor_bot (the [Bin] sb_* rules).
// Each bot is a player::Player: the same hull, movement, health, incapacitation and death as
// the player's survivor.
#pragma once

#include "infected_crowd.h"  // v0.66.1 PinInfo
#include "../game/entities.h"  // v0.65.0 ent::Runner
#include "../game/bot_feet.h"  // v0.66.3
#include "../game/face.h"
#include "../net/interp.h"  // v0.62.5
#include "../net/game_msgs.h"
#include <stdint.h>
#include <string.h>

#include <vector>

#include "../anim/animator.h"
#include "../anim/jiggle.h"
#include "../game/infected.h"
#include "../game/items.h"
#include "../game/mutation.h"
#include "../game/navmesh.h"
#include "../game/player.h"
#include "../game/survivor_bot.h"
#include "../game/survivor_brain.h"
#include "../game/survivor_legs.h"
#include "../game/weapon.h"
#include "../platform/jobs.h"
#include "../render/character_renderer.h"

namespace demo {
class InfectedCrowd;
}
namespace ent {
class System;
}
namespace areas {
class State;
}
class Pickups;

class SurvivorBots {
public:
    static constexpr int kMax = 4;  // v1.1.0 four when this Vita's player plays the infected (theirs isn't there then), else three

    struct Event {
        enum Type : uint8_t { Shot, Reload, Shove, Revived, Defibbed, Incapacitated, Died, ReviveStart, Took, Healed, Pills, Speak, GavePills, Sound, CloseDoor,
                              LedgeGrab, LedgeRelease, LedgeFall,  // v0.65.0 it caught hold of an edge, stepped down from it, let go of it
                              Swing,                               // v1.0.6 its melee weapon
                              Spent };                             // v1.0.6 its M60 is empty and thrown away
        Type type = Shot;
        int bot = 0;      // the bot it happened to (Revived: the reviver; -1 when the player did it)
        int target = -1;  // Revived / ReviveStart / Healed: -1 the player, else the bot helped; CloseDoor: the entity
        float pos[3] = {0, 0, 0};
        const items::Kind* kind = nullptr;  // Shot: the gun; Took: what was taken
        const char* speech = nullptr;       // v0.48 Speak: a response-rule concept
        int subject = sbot::kNobody;        // v1.0.6 ... about this survivor
        const char* sound = nullptr;        // v0.49 Sound: a sound script from an animation event (valid this frame)
    };

    struct Context {
        const coll::World* world = nullptr;
        bool bots_only = false;  // v1.1.0 nobody plays a survivor (LegsSense::bots_only)
        uint8_t (*material)(void*, int) = nullptr;  // v0.62.9 a plane's game material (game/penetration.h)
        void* material_ctx = nullptr;
        const navm::NavMesh* nav = nullptr;
        demo::InfectedCrowd* crowd = nullptr;
        player::Player* human = nullptr;
        const float* human_eye = nullptr;       // the player's eye
        const float* human_fwd = nullptr;       // the player's view direction
        const move::Ladder* ladders = nullptr;
        int ladder_count = 0;
        tune::Difficulty difficulty = tune::Difficulty::Normal;
        bool witch_always_kills = false;  // v0.56.0 [Bin] z_witch_always_kills
        // v0.56.0 [Bin] the non-head damage factor's convars (tune::non_head_damage_factor).
        bool next_difficulty_damage = false;
        float non_head_multiplier = 1.f;
        bool witch_shotgun_bonus = true;  // v0.56.1 [Bin] tune::shotgun_bonus on the Witch
        bool realism = false;             // v1.0.6 a mode based on it (uncommon::round_takes)
        // v1.0.6 what the mode changes (game/mutation.h).
        float claw = 1.f;           // what a common's claw takes before the difficulty
        bool hurry = false;         // the bots hurry all the time
        bool fades = false;         // there is only temporary health: pills make them forget how often they were down
        bool endless_fuel = false;  // a chainsaw burns nothing
        bool saws = false;          // [Bin] 0x103a4bac they take chainsaws (Chainsaw Massacre)
        bool approach = false;      // [Bin] sb_melee_approach_victim: with a melee weapon they walk up to what they fight
        float blind = 5.f;          // [Bin] sb_vomit_blind_time: how long they see nothing in a Boomer's bile
        bool endless_ammo = false;  // [Bin] sv_infinite_primary_ammo: the first weapon's reserve does not run out
        int blades = 0;             // [Bin] sb_max_team_melee_weapons: so many of the team may have one before a bot takes one
        const mutation::Things* words = nullptr;  // the things they leave alone
        struct ModeWords {
            bool saws = false, fades = false;
            int blades = 0;
            const mutation::Things* words = nullptr;
        };
        // v0.45: the world's items, for the bots to take.
        Pickups* pickups = nullptr;
        ent::System* ents = nullptr;
        const char* data_dir = "";
        render::TexFilter filter = render::TexFilter::Bilinear;
        bool hold = false;  // v0.47: held in place (a map's intro)
        items::Inventory* human_inv = nullptr;  // v0.49: for a bot to hand the player pills
        bool tank_alive = false;                // v0.49: [Bin] no healing while a Tank is up
        // v0.56.1: what burns, for a bot standing in fire to walk out.
        const fire::Inferno* fires = nullptr;
        int fire_count = 0;
        // v0.57.1 [Bin] L4D1SurvivorBehavior / L4D1SurvivorLegsBattleStations: a team that holds
        // where it was put and fights from there (the L4D1 survivors of The Passing). No
        // revives, items, following or bringing back; the crowd's claws and pins (indexed by
        // the player's team) and the kill feed leave it out.
        bool stationed = false;
        // v0.65.0 what the bots judge the human by ([Bin] in combat, healing, lifting), and the round.
        float human_fired_ago = 1e9f;   // seconds since the player last fired
        const float* intensity = nullptr;  // each survivor's own ([0] the player, [k + 1] bot k), from the director; null: 0
        bool human_flashlight = false;  // the player's flashlight is on (the bots' follow it)
        int human_reviving = -2;        // the bot the player is lifting, negative none
        bool human_healing = false;     // the player is using a kit on themselves
        bool left_safe = true;          // someone has left the starting safe area
        const float* pipe_bomb = nullptr;  // a live pipe bomb, to back off from
        bool gauntlet = false;          // v0.66.1 a gauntlet finale is on
        // v0.66.3 what a way over the nav mesh costs them (bpath::Cost), and where the round stands.
        const uint8_t* area_light = nullptr;   // each area's brightness, 255 = 1 (null: not known)
        const areas::State* areas = nullptr;   // which areas each survivor sees (null: not known)
        int human_character = 0;        // character_number of the player's survivor
        bool event = false;             // [Bin] the director's event is not "none": a finale, a scripted panic
        bool panic = false;             // a panic event runs
        bool vehicle_comes = false;     // [Bin] 0x103bad80: the finale's stage is its last horde
        bool escaping = false;          // [Bin] 0x10261da0: the rescue is there and has not left
        bool versus = false, scavenge = false, survival = false;  // what the mode is based on
        // v1.0.6 who waits in a rescue closet (game/rescue.h): their place and its nav area.
        struct Trapped {
            int who = -1;  // -1 the player, 0.. a bot
            float at[3] = {0, 0, 0};
            int area = -1;
        };
        const Trapped* trapped = nullptr;
        int trapped_count = 0;
    };

    bool init();  // the skinning program; false (logged) on error
    // Loads the survivor models `models` (e.g. "survivor_producer", characters/) and places the
    // bots at `feet` facing `yaw`, each with the round's starting pistol (`cat`).
    void set_back_cans(bool on);  // v1.1.0 everybody has a can on the back (GasCansOnBacks)
    int spawn(int n, const char* const* models, const char* const* names, const float (*feet)[3], const float* yaw,
              const coll::World& w, const char* data_dir, render::TexFilter filter, const items::Catalog& cat);
    void clear();
    // v0.47: what a bot takes into the next chapter ([Obs] the survivors keep their weapons,
    // items and health through the saferoom).
    struct Carried {
        char name[16] = {};
        items::Inventory inv;
        float health = 100, temp_health = 0;
        int incap_count = 0;
        bool third = false;                          // v1.0.6 [Bin] 0x102b726a
        bool alive = false;                          // or down
        bool down = false, ducked = false;           // v1.0.6
        float pos[3] = {0, 0, 0}, yaw = 0, pitch = 0;
    };
    // v1.0.6 [Bin] what a survivor takes along, and what it is given back (game/handover.h); the player's too.
    static void carry(const char* name, const player::Player& p, const items::Inventory& inv, Carried* out);
    static void give(const Carried& c, player::Player* p, items::Inventory* inv);
    int carry(Carried* out, int max) const;
    void restore(const Carried* in, int n);
    int count() const { return count_; }
    // v0.66.0 the map's end was worked out again.
    void new_way() { goal_nav_ = nullptr; }
    // v0.66.3 how many ways over the nav mesh they have worked out, and how often one was put on because it was
    // stuck, since the last call; for the log.
    struct WayCount { int ways = 0, put_on = 0; };
    WayCount take_ways() { const WayCount w = ways_; ways_ = WayCount(); return w; }
    // v0.66.0 [Bin] is a survivor of the team in combat ([0] the player, 1 + k bot k)?
    bool fighting(int slot) const { return slot >= 0 && slot <= count_ && team_[slot].here && team_[slot].fighting(clock_); }
    // v0.57.1: a bot in the world or not; put at `feet` facing `yaw` (a survivor position),
    // its gun hidden or not. Its index by character number, or -1.
    // v0.61.0 multiplayer. A survivor played on another Vita: on the host its body follows
    // that player's commands (Remote) instead of the bot's brain, and still takes the
    // infected's hits, pins and the rest; on a client every other survivor is a Puppet, shown
    // where the host's snapshot puts it.
    enum class Control : uint8_t { Brain, Remote, Puppet };
    struct NetState {
        double t = 0;  // v0.62.5 the sender's clock (seconds) when it was so
        float pos[3] = {}, vel[3] = {};
        float yaw = 0, pitch = 0;
        bool ducked = false, on_ground = true;
        const items::Kind* weapon = nullptr;
        net::BodyAction action = net::BodyAction::None;  // v0.62.8
        bool laser = false;  // v0.62.8 its gun has a laser sight
        uint8_t upgrade = 0;  // v1.1.0 1 incendiary, 2 explosive rounds in it
        // Puppets only: the host's word on its health.
        bool hanging = false, helped = false;  // v0.65.0 from an edge (`yaw`: at the wall); being lifted
        player::Life life = player::Life::Alive;
        float health = 100.f, temp_health = 0, incap_health = 0;
        int incap_count = 0;
    };
    // v0.66.1 a body that does not move by itself: `act` empty when it does.
    struct Hold {
        char act[48] = {};
        bool faces = false;   // the body faces `yaw`, whichever way it looks
        float yaw = 0;
        float cycle = -1;     // where the clip of what holds it is, which its own keeps step with (-1: its own time)
        bool armed = false;   // what it has in hand stays there
    };
    // v0.62.8 what bot i's body is doing (healing, reviving, pouring), and the activity for it.
    net::BodyAction action(int i) const;
    // v0.62.8 survivor i's gun has a laser sight; and where its beam leaves the gun drawn ([Bin]
    // the gun's "flashlight" attachment) and which way it points. i -1: the player's own body in
    // third person. False when the gun is not drawn.
    bool has_laser(int i) { return i >= 0 && i < count_ && gun(bots_[i]).state.laser; }
    bool laser_from(int i, float pos[3], float fwd[3]) const;
    // v1.1.0 where the shots, or the casings, leave the gun drawn (its "muzzle_flash", "shell"), as laser_from.
    enum class GunPoint : uint8_t { Muzzle, Shell };
    bool gun_point(int i, GunPoint which, float pos[3], float axis[3][3]) const;
    int rounds_of(int i) { return i >= 0 && i < count_ && gun(bots_[i]).state.upgrade_left > 0 ? gun(bots_[i]).state.upgrade : 0; }  // special ones
    // v1.1.0 what the bots' bullets did in the last update(), for what is seen of it.
    struct Flight {
        int bot = 0;
        uint8_t rounds = 0;  // 0 plain, 1 incendiary, 2 explosive
        enum Met : uint8_t { Nothing, World, Body } met = Nothing;
        float to[3] = {0, 0, 0}, normal[3] = {0, 0, 1};
        float burst = 0;     // an explosive one: the damage it did ...
        uint32_t uid = 0;    // ... to this infected
        bool buckshot = false;
    };
    const std::vector<Flight>& flights() const { return flights_; }
    // v1.0.1 where a Smoker's tongue has hold of survivor i ([Bin] client.dll 0x1028efee: the "medkit"
    // attachment, on the back), as last drawn. i -1: the player's own body. False: it has not been drawn.
    bool back_of(int i, const float feet[3], float pos[3]) const;
    // v0.63.0 whom bot i is healing or reviving: -1 the player, 0.. a bot (itself when i), -2 nobody.
    int helping(int i) const {
        if (i < 0 || i >= count_) return -2;
        const Bot& b = bots_[i];
        if (b.heal_left >= 0) return b.heal_who == -3 ? i : b.heal_who;
        return b.help_for > 0 ? b.help_who : -2;
    }
    static const char* action_activity(net::BodyAction a);
    // v0.65.0 helping up, for every survivor by id (-1 the player, 0.. a bot). [Bin] (server.dll
    // 0x1034e8b0) whom somebody looking along `fwd` from `eye` would lift: of those down or hanging
    // within 96, the one closest to the middle of the view, within cosine 0.85, in the open; sbot::kNobody.
    int down_in_use(const float eye[3], const float fwd[3], int self, const coll::World& w, const player::Player* human) const;
    // [Bin] (0x1031f2a0) the lift goes on while the helper is within 125 of this point.
    static void lift_point(const player::Player& p, float out[3]);
    bool lifted(int who) const { return who + 1 >= 0 && who < kMax && (team_[who + 1].lifted_by != sbot::kNobody || net_lifted_[who + 1]); }
    // A client: `p` hangs (or not) where and as the host says, `yaw` its body's, at the wall.
    static void hang_as_told(player::Player& p, bool on, const float at[3], float yaw);
    void set_net_lifted(int who, bool on) { if (who + 1 >= 0 && who < kMax) net_lifted_[who + 1] = on; }  // a client: the host's word
    // Bot i on its feet again (player::revive), wherever it is put.
    void revive(int i, const coll::World& w, const navm::NavMesh* nav);
    // While it is pulled up over an edge: how far its clip has carried it, null when it is not.
    const float* climb(int who) const { const Bot& b = bots_[who < 0 ? kSelf : who]; return b.climbs ? b.climb : nullptr; }
    int standing() const { return standing_; }  // the team's survivors on their feet
    static int character_number(const char* name);  // [Bin] Gambler 0 ... Manager 7; 0 for any other
    // [Bin] a blow makes a survivor flinch (0x1032ab61), a Tank's does not.
    void flinch(int who);
    void set_control(int i, Control c) { if (i >= 0 && i < count_) bots_[i].control = c; }
    uint32_t shots_of(int i) const { return i >= 0 && i < count_ ? bots_[i].fired : 0; }  // v1.0.5 so far, for who looks through its eyes
    const items::Kind* weapon(int i) { return i >= 0 && i < count_ ? gun(bots_[i]).kind : nullptr; }
    // v0.61.0 held by a special or flung: its body is not its player's to move.
    // v0.65.0 the map's way out (its end saferoom, a finale's rescue), once the bots know it.
    const float* way_out() const { return goal_area_ >= 0 ? goal_pos_ : nullptr; }
    void log_state() const;  // a line for each bot: what it does, how it stands (app/play_script.h)
    bool held(int i) const { return i >= 0 && i < count_ && bots_[i].held_as.act[0] != 0; }
    Control control(int i) const { return i >= 0 && i < count_ ? bots_[i].control : Control::Brain; }
    // v0.62.4 a survivor played on another Vita fired: its body plays the gun's firing gesture
    // (ACT_PRIMARYATTACK_<gun>, the same one a bot's own shot plays).
    void play_shot(int i);
    // v0.62.5 each state is kept (net::interp's History) and the body shown where the sender
    // had it at the time given by set_net_time: between the two states around that time.
    void set_net_state(int i, const NetState& n) {
        if (i < 0 || i >= count_) return;
        Bot& b = bots_[i];
        if (b.hist.size() > 0 && n.t + 1.0 < b.hist.newest().t) {  // the sender started over
            b.hist.clear();
            b.net_checked = false;
        }
        if (!b.hist.push(n)) return;  // late or doubled
        b.net = n;
        b.net_held.kind = n.weapon;
        b.net_held.state.clip = 1;
        b.net_held.state.laser = n.laser;
        b.net_held.state.upgrade = n.upgrade;
        b.net_held.state.upgrade_left = n.upgrade ? 1 : 0;
        b.has_net = true;
    }
    void set_net_time(int i, double t) { if (i >= 0 && i < count_) bots_[i].net_show = t; }
    void clear_net() {  // v1.0.4 every slot's: between two maps there are none in use
        for (Bot& b : bots_) b.forget_net();
    }
    // v0.62.6 how the other players' survivors moved on screen since the last call: frames
    // where one stepped back against its own motion (more than 1 unit), the worst such step,
    // frames whose step across the ground was more than 4 units off what its velocity gives,
    // and how often its animation's activity changed. For the log.
    struct NetMotion {
        unsigned frames = 0, back_steps = 0, act_changes = 0, uneven = 0;
        float worst_back = 0;
        // v0.62.7 reversals frame to frame (more than 0.25 units up then down, or 0.5 degrees
        // one way then the other), the main sequence's cycle stepping back without a new
        // sequence, and gestures started.
        unsigned z_flips = 0, yaw_flips = 0, cycle_back = 0, gestures = 0;
        float worst_z = 0, worst_yaw = 0;
        // The last activity changes: who, when (seconds), from and to.
        struct Change {
            int bot = -1;
            float t = 0;
            char from[48] = {}, to[48] = {};
        };
        static constexpr int kChanges = 6;
        Change change[kChanges];
        int changes = 0;  // kept (the newest last)
    };
    NetMotion take_net_motion() {
        const NetMotion m = motion_;
        motion_ = NetMotion();
        return m;
    }
    void set_shown(int i, bool on) { if (i >= 0 && i < count_) bots_[i].shown = on; }
    // v0.66.0 what a volume of the map makes bot i do (ent::Effects::Hold); a laser sight for its gun.
    void set_hold(int i, uint8_t hold) { if (i >= 0 && i < count_) bots_[i].hold = hold; }
    void give_laser(int i) { if (i >= 0 && i < count_ && gun(bots_[i]).kind) gun(bots_[i]).state.laser = true; }
    void set_hide_gun(int i, bool on) { if (i >= 0 && i < count_) bots_[i].hide_gun = on; }
    bool shown(int i) const { return i >= 0 && i < count_ && bots_[i].ok && bots_[i].shown; }
    // v1.0.6 what is drawn of survivor i (-1: the player's own body, when it is seen), for its outline: the body and
    // what it has in hand (null: nothing). False: it is not drawn at all.
    struct Drawn {
        const render::CharacterModel *body = nullptr, *gun = nullptr;
        const float *skin = nullptr, *gun_skin = nullptr;
    };
    bool drawn(int i, Drawn* out) const;
    // v1.0.6 One of the dead (-1: the player) waits in a rescue closet and stands there for everybody to see, while the
    // body lies where it fell ([Bin] client.dll 0x10258c50, 0x102541e0: the place draws that survivor's own model, with
    // ACT_CALL_FOR_RESCUE again and again).
    // They are put into the closet, and out of it again when they are free (or somewhere else).
    void wait_at(int who, const float feet[3], float yaw);
    void wait_over(int who);
    bool waits(int who, float feet[3] = nullptr, float* yaw = nullptr) const;
    bool drawn_waiting(int who, Drawn* out) const;
    // v1.0.6 One of the bots or, on the host, of the other players' survivors is dead: what it had (items::Inventory::die).
    void lose(int i, std::vector<items::Held>* fall);
    // ... is out of a rescue closet, with what that leaves it (items::Inventory::rescued). Its health is the caller's.
    void rescued(int i, const float feet[3], float yaw, bool bare, const coll::World& w);
    // v1.0.6 A player takes survivor i over, or leaves it to a bot: what it was in the middle of ends; where and how it is,
    // and what it has, stay ([Bin] server.dll 0x1032b1a0, 0x1032b6f0).
    void changes_hands(int i);
    // ... what a survivor has, by the word of whoever plays it (on a joined Vita: the host's).
    void set_things(int i, const items::Inventory::Whole& w);
    // ... what it carries in its arms, out of them: a bot carries nothing. False: nothing.
    bool put_down(int i, items::Held* out);
    // v1.0.6 as InfectedCrowd::set_visibility.
    void set_visibility(bool (*in_pvs)(void* ctx, const float mn[3], const float mx[3]), void* ctx) {
        in_pvs_ = in_pvs;
        pvs_ctx_ = ctx;
    }
    void place(int i, const float feet[3], float yaw, bool hide_gun, const coll::World& w);
    // v0.57.1: bot i looks at `at` when it has no threat ([Bin] SurvivorAttractForItemGive
    // "Looking at who I might give an item to"); null = its own glances again.
    void set_look(int i, const float* at) {
        if (i < 0 || i >= count_) return;
        bots_[i].look_set = at != nullptr;
        if (at) memcpy(bots_[i].look_at, at, sizeof bots_[i].look_at);
    }
    // Bot i's eye (as think() aims from it) and its view direction.
    void eye(int i, float out[3]) const;
    void forward(int i, float out[3]) const;
    int by_character(int character) const {
        for (int i = 0; i < count_; ++i)
            if (bots_[i].ok && bots_[i].character == character) return i;
        return -1;
    }
    // Where bot i's hand is about ([Ours] its chest, for a throw).
    void chest(int i, float out[3]) const {
        const float* f = bots_[i].p.mv.pos;
        out[0] = f[0];
        out[1] = f[1];
        out[2] = f[2] + 48.f;
    }
    const char* name(int i) const { return bots_[i].name; }
    player::Player& body(int i) { return bots_[i].p; }
    const player::Player& body(int i) const { return bots_[i].p; }
    const items::Inventory& inventory(int i) const { return bots_[i].inv; }  // v0.48: the HUD's teammate panels

    // v0.65.0 an infected (InfectedCrowd::uid) made a sound at `at`: the bots may notice it.
    void hear(uint32_t uid, const float at[3]);

    // The bots' decisions, movement and animation, then their bones. Claw hits come from the crowd.
    void update(float dt, const Context& c, std::vector<Event>* events);
    int unseen = -1;  // v1.0.5 the one whose eyes the view goes through: not drawn
    void draw(const rmath::Mat4& vp, const float fog[3], const float fog_color[3], render::CharacterDrawStats* stats);

    // The player helping: the bot in reach (from `eye` along `fwd`, within `range`) in `life`, or -1.
    int in_reach(const float eye[3], const float fwd[3], float range, player::Life life) const;
    // v0.50: the bot healing the player with a kit (-1 none) and how far along (0..1).
    int healing_player(float* frac) const {
        for (int i = 0; i < count_; ++i)
            if (bots_[i].ok && bots_[i].heal_left >= 0 && bots_[i].heal_who == -1) {
                if (frac) *frac = 1.f - bots_[i].heal_left / 5.f;  // [Bin] first_aid_kit_use_duration
                return i;
            }
        return -1;
    }
    // The first living or downed bot whose hull (a 16-unit capsule, feet to eye) the segment
    // a->b crosses: its index and `frac` along the segment; -1 if none.
    int trace(const float a[3], const float b[3], float* frac) const;
    // v0.62.8 the survivors other than bot `self` (-1: the player), for player::avoid_teammates.
    int mates(int self, const player::Player* human, player::Mate* out, int max) const;
    // A bot reviving the player: its progress 0..1, or -1 when none is.
    int reviving_player(float* frac) const;  // who lifts the player (0..1 done), -1 nobody

    // v0.51.1 the player's own survivor, seen in third person (held by a special): loaded
    // after spawn() (kept while the model stays the same), posed from the player each frame it
    // is shown with `act` (nullptr: what the bots would play), drawn by draw() while shown.
    bool load_self(const char* model);
    void read_ahead();  // v1.0.1 the animations of the survivors with what they hold (after a map's load)
    void pose_self(const player::Player& p, const items::Inventory& inv, const Hold& hold, float dt);
    void hide_self() { self_shown_ = false; }
    // v0.65.0 in first person: the player's own survivor's animation runs on (not drawn), for
    // its footstep events.
    void step_self(const player::Player& p, const items::Inventory& inv, float dt);
    // v0.65.0 the footstep events of every body's animation since clear_feet(); body kSelf is
    // the player.
    struct Foot { int body; bool left; };
    const std::vector<Foot>& feet() const { return feet_; }
    void clear_feet() { feet_.clear(); }
    static constexpr int kPlayerBody = kMax;
    // The length (s) of a clip for `act` on the player's survivor (else a bot's), 0 if none.
    float act_length(const char* act);
    // v0.66.1 how one who is held (`by`, else null), thrown or getting up looks ([Bin] game/held.h; [Ours] the choice
    // among a tongue's clips: dragged while pulled, choked standing once there, hanging when off the ground).
    static void hold_of(const player::Player& p, const demo::InfectedCrowd::PinInfo* by, Hold* h);
    // Before its step, once: what a hold that has just ended leaves, two seconds of protection and getting up.
    void let_go(player::Player& p, const demo::InfectedCrowd::PinInfo* by);
    // What a Charger did to it besides holding it: thrown aside or slammed.
    player::Result take_knock(player::Player& p, const demo::InfectedCrowd::Knock& k, const coll::World& w);
    // Survivor `i` (kPlayerBody: the player's own) stumbles, pushed along `push` with `in_hand` (null: it does not):
    // its velocity over this step and its clip. [Bin] The clip moves it, and its body stays turned as it was.
    bool stumble(int i, player::Player& p, const items::Kind* in_hand, const float* push, float dt, float vel[2], Hold* h);

    // v0.54.2: where update()'s time goes, by phase: summed since the last take_phase_ms (ms),
    // which hands the sums over and clears them.
    // v0.54.4: pose is the main thread's time for posing, skinning and the gun merge of every
    // bot, across the job workers; take_pose_work_ms() is the work itself, summed over workers.
    enum Phase { kPhasePre, kPhaseReact, kPhaseTargets, kPhaseGoals, kPhaseSteer, kPhaseAct, kPhaseAnimate, kPhasePose, kPhaseCount };
    static const char* phase_name(int k);
    void take_phase_ms(double out[kPhaseCount]);
    double take_pose_work_ms();
    // v0.63.0: bot `i` (-1 the player's own body) plays its part of a spoken scene from `at`
    // seconds in; stops; and every face moves on (each frame, before the poses).
    void set_scenes(const face::SceneFile* scenes) { face_scenes_ = scenes; }
    void act_scene(int i, const face::Scene& scene, int actor, float at);
    void stop_scene(int i);
    void update_faces(float dt);
    // v0.54.4: the job workers the bots are posed on (the infected's); null: the main thread.
    void set_jobs(plat::Jobs* jobs) {
        settle();
        jobs_ = jobs;
    }
private:
    const face::SceneFile* face_scenes_ = nullptr;
    double phase_ms_[kPhaseCount] = {};
    int phase_ = kPhaseCount;
    uint64_t phase_t_ = 0;
    void phase(int k);  // closes the running phase and starts `k` (kPhaseCount: none)
    struct Bot;
    void load_face(Bot& b, const char* model);
    static void drop_face(Bot& b);

    // ---- v0.65.0 the minds (app/survivor_minds.cpp, docs/SPEC_survivor_bots.md sections 3 to 10) ----
    // An infected as one bot has it.
    static constexpr int kKnown = 32;  // the crowd's own most (demo::kMaxAgents)
    struct Known {
        uint32_t uid = 0;
        int index = -1;            // in the crowd, this frame
        float from = 1e9f;         // known once clock_ is past this (1e9: not known)
        float last = -1000.f;      // when it was last seen, heard or felt
        float seen = -1000.f;      // when it was last in view
        float looked_at = -1000.f; // when a line of sight to it was last traced
        bool clear = false;        // that line was clear
        bool in_view = false;      // ... and it was in the field of view
        bool now = false, worth = false;  // sbot::dangerous_now / worth_firing, for the bot itself
        int crowd = 0;
        uint8_t spot = 0;          // which part of it was seen (middle, eyes, feet)
        float pos[3] = {0, 0, 0};  // its feet when last known
        float dist = 0;            // from the bot's feet
    };
    // What a bot is doing other than fighting (the names in act_name).
    enum class Act : uint8_t { None, Help, HealFriend, GivePills, HealSelf, Ambush, Fetch, Flames, Spit, Closet, Press };
    static const char* act_name(Act a);
    struct Mind {
        Known known[kKnown];
        int n = 0;
        int primary = -1, target = -1;  // in `known`: the most dangerous, and the one it fights
        bool worth = false;             // the target is worth a shot (for it or for a teammate)
        int near = 0, enemies = 0;      // known ones in sight within 500; all known
        float look_in = -100.f;         // to the next look over the infected
        sbot::Head head;
        Act act = Act::None;
        sbot::Save save = sbot::Save::None;
        int who = sbot::kNobody;  // whom it helps
        bool there = false;       // it has reached them
        float act_at = 0;
        float calm_next = 0;      // the calmer check, every 1 to 2 s
        float shove_free = 0, roll_next = 0, cry_next = 0;
        bool pistol = false;      // the pistol in hand though the primary has ammo
        uint32_t prey = 0;        // the Boomer it ambushes
        uint32_t aim_uid = 0;     // the one its aim follows, and where it was last frame
        float aim_was[3] = {0, 0, 0};
        int flee = 0;             // 1 leaving a fire, 2 leaving spit
        float flee_next = 0, flee_until = 0;
        bool flee_ok = false;
        float flee_to[3] = {0, 0, 0};
        float reach_until[kMax + 1] = {0, 0, 0, 0};
        bool reach[kMax + 1] = {true, true, true, true, true};
        float way_check = 0;      // v1.0.6 Closet: the next look whether there is still a way
        Known* find(uint32_t uid);
    };
    // What the mind wants of the body until the next thought.
    struct Order {
        bpath::Errand way;            // v0.66.3 where to go; nowhere: it stands
        // [Bin] what it does when it gets stuck: nothing, give up what it is doing, or be put on (0x1038cdb0).
        enum Stuck : uint8_t { Ignore, GiveUp, PutOn } stuck = Ignore;
        void go_to(const float at[3], int whom = 0, int area = -1) {
            way = bpath::Errand();
            way.go = true;
            memcpy(way.to, at, sizeof way.to);
            way.whom = whom;
            way.area = area;
        }
        void pause() { way.paused = way.paused || way.go, way.go = false; }  // it stands, and goes on that way later
        bool walk = false, crouch = false;
        bool busy = false;     // both hands taken: no firing, no moving
        bool shove = false;    // now
        bool trigger = false;  // the fire button
    };
    // v0.65.0 [Bin] SurvivorBehavior::OnContact: what it does once it looks at what it ran into.
    enum class Reply : uint8_t { None, Use, Shove };
    // The team as every bot sees it, gathered once a frame: [0] the player, [k + 1] bot k.
    struct Survivor {
        bool here = false, human = false, down = false, biled = false, trouble = false;
        bool hanging = false;  // v0.65.0 from an edge (down too); `feet` is then where it will stand
        float feet[3] = {0, 0, 0}, eye[3] = {0, 0, 0}, fwd[3] = {1, 0, 0};
        int area = -1;
        int platform = -1;     // v0.66.3 the lift or train it stands on (ent::System::platform)
        float flow = navm::NavMesh::kNoFlow, area_at[3] = {0, 0, 0};
        special::Class by = special::Class::None;  // what holds it
        int by_agent = -1;
        float held_since = 0;
        sbot::Combat combat;
        float sight_next = 0;
        float intensity = 0;           // its own, from the director
        float hp_was = 0, hp_lost = -1000.f;  // a client's only word of a wound: health lost
        float rescuer_until = -1000.f;
        int lifted_by = sbot::kNobody;
        float alone_since = -1;        // v0.66.3 since when no teammate was in sight within sb_neighbor_range, -1: one is
        bool fighting(float now) const { return by == special::Class::Jockey || combat.in(now); }
    };
    // v0.66.3 whom somebody's way leads to, by a number (bpath::Errand): a survivor (-1 the player), an infected.
    static int whom(int survivor) { return survivor + 2; }
    static int whom_infected(uint32_t uid) { return static_cast<int>((uid & 0x3FFFFFFFu) | 0x40000000u); }
    Survivor team_[kMax + 1];
    int standing_ = 1;
    int blades_ = 0;                          // v1.0.6 melee weapons the team has
    Context::ModeWords mode_;                 // ... and what the mode has the bots take
    bool net_lifted_[kMax + 1] = {};
    sbot::Situation sit_;
    bool near_exit_ = false;  // a living teammate within 1500 flow of the end saferoom

    // What the network has said of a survivor played on another Vita (or, on a client, of the host's), and
    // what was worked out from it. v1.0.4 all of it goes when the survivor is placed anew (place): before, the
    // host kept a joined player's last place in the old map and put its survivor there in the next one, outside
    // that map, where the player fell and died; and a fall that was still going on counted at the new start.
    struct NetBody {
        // v0.65.0 a client's survivor put somewhere by the host: it stays until the client has it there too.
        float net_put[3] = {0, 0, 0}, net_put_until = 0;
        bool net_air = false;     // ... falling, how fast and where, by its last word; and a landing
        float net_down = 0, net_z = 0, landed = 0;
        NetState net;  // the newest
        bool has_net = false;
        netinterp::History<NetState, 16> hist;  // v0.62.5
        double net_show = 0;                    // the sender's time shown now
        // v0.62.6 a remote player's samples are checked once, as they come (follow_net): the
        // newest checked one's time and where it was put.
        bool net_checked = false;
        double net_checked_t = 0;
        float net_checked_pos[3] = {};
        float shown_pos[3] = {};  // where it was drawn last frame (NetMotion)
        bool shown_once = false;
        float shown_dz = 0, shown_yaw = 0, shown_dyaw = 0, shown_cycle = 0;  // v0.62.7
        anim::SeqRef shown_seq;
        items::Held net_held;
    };
    struct Bot : NetBody {
        uint32_t fired = 0;  // v1.0.5
        char name[16] = {};
        // v0.63.0 the face: its flexes (faces/<model>.vface), what it is saying, its gesture.
        plat::FileData face_file;
        face::Model face_model;
        face::Face face;
        std::string gesture_name;
        anim::SeqRef gesture_seq;
        player::Player p;
        uint8_t hold = 0;  // v0.66.0 set_hold
        render::CharacterModel model;
        render::AnimLibrary libs[anim::kMaxRigLibs];
        int lib_count = 0;
        struct Ahead {
            const items::Kind* kind;
            bool dual;
        } ahead[6] = {};  // v1.0.1 read_ahead: done with these in hand
        int ahead_n = 0;
        int far_end = -1;          // v1.1.0 as_far_as: the area found, looked for again at
        float far_end_look = 0;
        uint16_t foreseen = 0;  // v1.1.0 foresee: the topics asked for
        anim::Rig rig;
        anim::Animator anim;
        char act[48] = {};
        bool ok = false;
        // Decisions.
        bool moving = false;
        // v0.48: the legs (game/survivor_legs) and what they read.
        sbot::LegsBrain legs;
        int character = 0;          // [Bin] survivor character number (regroup range)
        bool shown = true;          // v0.57.1: in the world (the L4D1 survivors wait for SpawnSurvivor)
        bool hide_gun = false;      // v0.57.1 [Data] info_survivor_position "HideWeapons": no gun, no firing
        float seen_mate_at = 0;     // clock_ when a teammate was last in sight
        // v0.65.0 the mind and what it last asked for, 10 times a second ([Bin] nb_update_frequency 0.1).
        Mind mind;
        Order order;
        float think_in = -1;        // to the next thought (< 0: not started)
        Reply reply = Reply::None;
        int reply_model = -1;
        float use_next = 0;
        ent::Runner runner;         // what its own movement breaks
        float step = 0;             // seconds since the last one
        // v0.66.3 how it gets there (game/bot_feet), when it was last burnt ([Bin] for what lies one step ahead of it),
        // and the platform it rides ([Bin] SurvivorElevatorRide): its legs wait meanwhile.
        bpath::Feet feet;
        float burnt_at = -1000.f;
        bool riding = false;
        // Saferooms and doors (SPEC section 10).
        uint8_t leaving = 0;        // the start room: 0 not begun, 1 in it, 2 done
        float calm_from = 0;        // ... and nothing before this
        float room_next = 0;        // the next time it looks for somewhere to stand
        bool room_walk = false, room_turn = false;  // walking to room_goal; turning to it first
        float room_goal[3] = {0, 0, 0};
        float door_next = 0;        // the end room's door: the next look at it
        int behind = -1;            // a door it came through, shut at behind_at
        float behind_at = 0;
        int last_area = -1;
        int closing = -1;           // the door it is going to shut, and until when
        bool closing_room = false;  // ... the end room's
        float closing_until = 0;
        float look_next = 0;        // the next idle look
        float stare_next = 0, stare_since = 0;  // the next look for someone looking at it; since when
        int stare_who = sbot::kNobody;
        bool look_set = false;      // v0.57.1: looking at look_at (set_look) when not fighting
        float look_at[3] = {};
        float mate_look = 0;        // the next look for teammates in sight; those that were (a bit by team_'s index)
        uint8_t mates_seen = 0;
        int station = -1;           // v0.48: its battle-station nav area, -1 none
        float station_next = 0;     // clock_ of the next station choice
        sbot::Legs legs_was = sbot::Legs::StayClose;
        bool backing = false;           // v0.65.0 a retreat (sbot::retreat_path): from what, and where to
        float backed_from[3] = {0, 0, 0}, back_to[3] = {0, 0, 0};
        int back_area = -1;
        int target = -1;          // infected index it fights (mind.target), -1 none
        float aim_yaw = 0, aim_pitch = 0;
        float next_shot = 0, next_shove = 0, reload_left = -1;
        // v0.65.0 the fire button ([Bin] pulled for 0.1 to 0.15 s at a time for a gun that fires on,
        // else every other thought).
        float trigger_until = 0;
        bool trigger_down = false, trigger_flip = false, press_spent = false;
        int burst_left = 0;       // a burst gun's shots still to come, and when the next may start
        float burst_next = 0;
        uint8_t shells = 0;       // a shotgun's reload: 1 beginning, 2 loading shells, 3 ending
        bool shells_stop = false; // ... cut short after this shell, to fire
        float spread = 0;
        weapon::Stance stance;  // v1.0.6
        // v1.0.6 its melee weapon: which swing, when it began, when it strikes (0: none is under way); a chainsaw's part of
        // a second not paid for yet.
        unsigned combo = 0;
        float swung_at = -1000.f, strike_at = 0, sawed = 0;
        swing::Swing swing;          // v1.1.0 its melee weapon's, that is on
        unsigned swing_of = 0;       // ... which of the weapon's
        bool broke = false;          // ... it has struck what can break
        // v0.65.0 the body under the aim, and what its clips go by.
        sbot::Body body;
        const items::Kind* in_hand = nullptr;
        float drawn_at = 0;       // since when
        float air_for = 0, fidget_at = 0;
        bool on_ladder = false, left_gun = false;
        items::Inventory inv;     // the same slots as the player's
        int fetch = -1;           // pickup being walked to
        float fetch_for = 0;
        int button = -1;  // v1.1.0 Act::Press: the entity, where it is, since when the bot stands there, and USE is down on it
        float button_at[3] = {0, 0, 0}, button_for = 0;
        bool button_held = false;
        // v0.50 [Ours] pickups given up on (out of reach for the proximity timeout) and when they
        // may be tried again; the next look for something to fetch.
        int given_up[4] = {-1, -1, -1, -1};
        float given_up_until[4] = {0, 0, 0, 0};
        float fetch_look = 0;
        float heal_left = -1;     // >= 0 while using a kit (on itself or `heal_who`)
        int heal_who = -2;        // -1 the player, -3 itself, 0.. a bot (v0.65.0)
        float help_for = 0;       // reviving / defibrillating: seconds so far
        int help_who = -2;        // -1 the player, 0.. a bot, -2 none
        float unseen_far_for = 0;
        player::Life was = player::Life::Alive;
        uint32_t rng = 1;
        jiggle::Body loose;  // v1.1.0 what swings by itself
        float skin[render::kMaxSkinBones * 12];
        float gun_skin[render::kMaxSkinBones * 12];
        int laser_att = -1;       // v0.62.8 the gun's "flashlight" attachment, -1 none
        bool laser_ok = false;    // laser_m holds its place this frame
        float laser_m[12];
        int point_att[2] = {-1, -1};  // v1.1.0 gun_point
        bool point_ok[2] = {false, false};
        float point_m[2][12];
        float cube[6][3] = {};    // v1.0.6 the light on it, worked out with its pose
        const void* back_body = nullptr;  // v1.0.1 back_of: the body its attachment was looked up for
        int back_att = -1;
        bool back_ok = false;
        float can_skin[4 * 12];  // v1.1.0 set_back_cans
        float back[3] = {0, 0, 0};  // from its feet
        // v0.54.3: the gun's bone-merge map (gun bone -> survivor bone of the same name, -1 none),
        // built when the gun or the body changes instead of matched by name every frame.
        int merge_gun = -1;
        const void* merge_body = nullptr;
        int16_t merge_map[render::kMaxSkinBones];
        float world_m[12];  // v0.54.4: the body's model matrix for pose_bot (set by advance_anim)
        Hold held_as;             // v0.51.1: held, thrown, stumbling: this instead (hold_of, stumble)
        anim::SeqRef stumbles;    // v0.66.1 the clip of its stumble, its name and for how long it runs
        char stumble_act[48] = {};
        float stumble_t = 0;
        // v0.65.0 pulled up over an edge: how far the clip has moved it.
        bool climbs = false;
        float climb[3] = {0, 0, 0};
        Control control = Control::Brain;  // v0.61.0
        void forget_net() { static_cast<NetBody&>(*this) = NetBody(); }
    };
    void follow_net(Bot& b, const Context& c, float dt);
    void put_by_host(Bot& b);
    const char* ledge_act(int i);  // v0.65.0 hanging, being pulled up, falling after it; null: none of these
    bool net_at(const Bot& b, NetState* out) const;  // v0.62.5 the state at b.net_show  // v0.61.0 Remote: the client's movement, checked
    void place(Bot& b, const float feet[3], float yaw, const coll::World& w);
    static void light_body(const render::CharacterModel& m, const float world[12], float yaw, float cube[6][3]);
    items::Held& gun(Bot& b);  // the gun in hand: the primary while it has ammo, else the pistol
    int model_named(const char* world);  // v1.1.0 pickups/<world>.vchr: its place in guns_, -1 none
    int gun_model(const items::Kind* k);  // index in guns_ (loaded on first use), -1 if none
public:
    // v1.0.1 [Ours] what lies near the start is loaded with the map: a bot that took a gun nobody had held before froze the
    // picture for about 75 ms (its model, and how long its reload takes).
    void know(const items::Kind* k) {
        gun_model(k);
        reload_len(k, false);
    }
    // v1.1.0 The same for what somebody carries or walks to, wherever it lies: its files are read beside the game first
    // (platform/aside.h). True: there was something to do for it, that is enough for now.
    bool learn(const items::Kind* k, bool dual);
private:
    float seq_time(Bot& b, anim::SeqRef s);  // the sequence's length (s), 0 if none
    anim::SeqRef find_act(Bot& b, const char* act);
    const char* fire_act(Bot& b, const items::Held& g);
    bool calm(int i) const;  // v0.65.0 its gun held low (ACT_IDLE_CALM_...)
    struct ReloadLen {
        const items::Kind* kind = nullptr;
        bool dual = false;
        float whole = 0, empty = 0, end = 0;  // seconds; a shotgun's `whole` is its start
    };
    const ReloadLen* reload_len(const items::Kind* k, bool dual);
    void think(int i, float dt, const Context& c, std::vector<Event>* ev);
    // v0.65.0 the minds. Survivors by id: -1 the player, 0.. the bots.
    bool clear_line(const Context& c, const float from[3], const float to[3]) const;
    const player::Player& who_is(int id, const Context& c) const;
    sbot::Subject subject(int id) const;
    int closest_human(const float at[3]) const;
    void watch_team(const Context& c, float dt);
    void hurt_by(int i, const float at[3]);
    void notice(int i, const Context& c, float dt);
    bool able_to_act(int i) const;
    bool free_to_help(int i) const;
    bool can_reach(int i, int who, const Context& c);
    void say(int i, const char* concept_name, std::vector<Event>* ev);
    void begin(int i, Act a, int who, const char* why);
    void finish(int i, const char* why);
    bool wants(const Bot& b, const items::Kind* kd, bool ammo) const;
    bool wants_box(int i, const Context& c, int item) const;  // v1.1.0 a box of special rounds
    std::vector<Flight> flights_;
    void scavenge(int i, const Context& c);
    void decide(int i, const Context& c, std::vector<Event>* ev, bool collects = true);
    bool healing_whom(int who) const;
    void take_pills(int i, std::vector<Event>* ev);
    bool use_at(int i, const float at[3], float range, Order* o, int whom = 0, int area = -1);
    void act_help(int i, float dt, const Context& c, std::vector<Event>* ev, Order* o);
    void act_heal(int i, float dt, const Context& c, std::vector<Event>* ev, Order* o);
    void act_give(int i, const Context& c, std::vector<Event>* ev, Order* o);
    void act_fetch(int i, float dt, const Context& c, std::vector<Event>* ev, Order* o);
    // v1.1.0 [Ours] a team of nothing but bots, which the game does not let play: where it gets no further for
    // kNoWayFor seconds, one of it goes to the button of the map nearest to how far they are, waits there for the others and
    // presses it (a lift's, an alarm's, the finale's radio). With a player among them that is the player's business, as ever.
    int as_far_as(int i, const Context& c);  // v1.1.0
    void press_on(int i, const Context& c);
    void act_press(int i, const Context& c, Order* o);
    struct Tried {
        int entity = -1;
        float at = 0;
    };
    Tried tried_[12];
    float far_flow_ = navm::NavMesh::kNoFlow, far_at_ = 0, press_look_ = 0;
    void act_ambush(int i, const Context& c, Order* o);
    bool gets_to(int s, const Context::Trapped& t, const Context& c);  // v1.0.6 survivor `s` of team_
    bool to_closet(int i, const Context& c, std::vector<Event>* ev);
    void act_closet(int i, const Context& c, Order* o);
    bool escape(int i, const Context& c, Order* o);
    void look_around(int i, const Context& c);
    void aim(int i, const Context& c);
    void fight(int i, const Context& c, std::vector<Event>* ev, Order* o);
    void stared_at(int i, const Context& c, std::vector<Event>* ev);
    void move_legs(int i, const Context& c, std::vector<Event>* ev, Order* o);
    void start_room(int i, const Context& c, Order* o);
    bool end_room(int i, const Context& c, std::vector<Event>* ev, Order* o);
    bool close_door(int i, const Context& c, std::vector<Event>* ev, Order* o);
    void decide_all(int i, float dt, const Context& c, std::vector<Event>* ev);
    bool in_end_room(const Context& c, int area) const;
    void animate(int i, float dt, std::vector<Event>* events);  // advance_anim then pose_bot, on this thread
    // v0.54.4: animate() in two parts. advance_anim: the activity, pose parameters, the clock and
    // its events, the model matrix and the gun model (may load it), main thread only. pose_bot:
    // the pose, the skin and the gun's bone merge, touching only bot `i` and worker `worker`'s
    // buffers, so bots can be posed on the job workers at once.
    void advance_anim(int i, float dt, std::vector<Event>* events, bool drawn = true);
    std::vector<Foot> feet_;
    void pose_bot(int i, int worker);
    static void pose_job(void* self, int index, int worker);
    // v1.0.6 who waits in a closet: a second figure of the same model, with a clock of its own.
    struct Waiting {
        bool on = false;
        float feet[3] = {0, 0, 0}, yaw = 0;
        anim::Animator anim;
        jiggle::Body loose;
        float world_m[12];
        float skin[render::kMaxSkinBones * 12];
        float cube[6][3];
    };
    Waiting waiting_[kMax + 1];
    void advance_waiting(int k, float dt);
    void pose_waiting(int k, int worker);
    // v0.66.3 the way over the nav mesh.
    void walk_thought(int i, const Context& c, float dt);
    const bpath::Cost& cost_of(int i) {
        way_cost_.who = i + 2;
        way_cost_.taste = static_cast<size_t>(i) < taste_.size() ? taste_[static_cast<size_t>(i)].data() : nullptr;
        return way_cost_;
    }
    std::vector<std::vector<float>> taste_;    // v0.67.0 by bot, by area: how it likes going there
    float fire_lo_[3] = {0, 0, 0}, fire_hi_[3] = {0, 0, 0};  // round all that burns
    void put_on(int i, const Context& c);
    void give_up_on(Bot& b, int pickup);
    bool burns(int area) const;
    void look_ahead(Bot& b, const Context& c);
    void ways_of_the_map(const Context& c);
    bpath::World way_world_;
    bpath::Shape way_shape_;
    bpath::Cost way_cost_;
    std::vector<uint8_t> wet_;  // each area's water depth, units (empty: no water)
    bool wet_known_ = false;
    uint8_t humans_ = 0;        // the living humans, a bit by team_'s index
    WayCount ways_;
    const Context* now_ = nullptr;  // (while update() runs)
    void ran_into(Bot& b, const Context& c);  // v0.65.0
    void track(int i, const Context& c, float dt);  // v0.65.0 the head follows what it looks at
    void forget(Bot& b, float yaw);                 // v0.65.0 a fresh mind, facing `yaw`
    void idle(Bot& b, float yaw);                   // ... and nothing begun or on its way any more, on the network neither
    void work_gun(int i, float dt, const Context& c, std::vector<Event>* ev);
    void swing(int i, float dt, const Context& c, items::Held& g, std::vector<Event>* ev);  // v1.0.6  // reloads, spread, shots
    void fire(int i, const Context& c, items::Held& g, std::vector<Event>* ev);
    void start_reload(int i, items::Held& g, std::vector<Event>* ev);

    render::CharacterRenderer renderer_;
    bool (*in_pvs_)(void*, const float*, const float*) = nullptr;
    void* pvs_ctx_ = nullptr;
    bool in_picture(const rmath::Mat4& vp, const float feet[3]) const;  // v1.0.6
    static constexpr int kMaxGuns = 48;  // v1.0.1 16 before: from the 17th kind of thing on, a survivor's hands were drawn empty
    render::CharacterModel guns_[kMaxGuns];
    int back_can_ = -1;  // v1.1.0 which of guns_ everybody has on the back
    int gun_count_ = 0;
    ReloadLen reloads_[kMaxGuns];
    int reload_count_ = 0;
    float lit_at_ = -1000.f;  // clock_ when the player's flashlight was last on (the bots' follow it)
    const items::Catalog* cat_ = nullptr;
    const char* data_dir_ = "";
    render::TexFilter filter_ = render::TexFilter::Bilinear;
    static constexpr int kSelf = kMax;  // v0.51.1 bots_[kSelf]: the player's survivor
    int drawn_gun_[kMax + 1] = {-1, -1, -1, -1, -1};
    bool self_shown_ = false;
    NetMotion motion_;  // v0.62.6
    sbot::Tuning tune_;
    weapon::ShoveTuning shove_;
    Bot bots_[kMax + 1];
    bool load_body(Bot& b, const char* model);
    // v1.0.1 what the survivor can show with this in hand, read before it is needed (once for each thing).
    void read_ahead(Bot& b, const items::Kind* k, bool dual);
    void ask_topic(Bot& b, uint16_t topics);  // v1.1.0 the first of them this body has not asked for yet
    void foresee(const Context& c);  // v1.1.0 what the bodies may have to show soon
    float foresee_at_ = 0;
    uint16_t soon_ = 0;
    int count_ = 0;
    float clock_ = 0;
    // v0.48: the end saferoom (MoveOn's destination): [Bin] the largest of its nav areas, here the
    // largest CHECKPOINT area that is not the start; found once per mesh.
    const navm::NavMesh* goal_nav_ = nullptr;
    int goal_area_ = -1;
    float goal_pos_[3] = {0, 0, 0};
    int exit_area_ = -1;  // v0.67.0 the end saferoom's largest area (NavMesh::exit), -1: a finale
    float exit_pos_[3] = {0, 0, 0};
    // v0.48: the human held in place (battle stations) and cut off from the team (orphans).
    float human_still_since_ = 0;
    float human_anchor_[3] = {0, 0, 0};
    float alone_look_ = 0;      // v0.66.3 the next look at who is on their own
    // v0.66.3 the finale's rescue: where it is boarded and where it is waited for ([Bin] navm::rescue_area).
    int rescue_area_ = -1, meet_area_ = -1;
    float rescue_pos_[3] = {0, 0, 0}, meet_pos_[3] = {0, 0, 0};
    int orphan_of_[kMax] = {-2, -2, -2, -2};  // per bot: the orphan it is closest to (-1 the human, 0.. a bot, -2 none)
    void pick_station(int i, const navm::NavMesh& nav, const float human[3]);
    void find_goal(const navm::NavMesh& nav);
    // v0.54.4: per job worker (0 is the calling thread): pose, scratch and the gun's bone
    // matrices (was one shared set, used one bot at a time).
    plat::Jobs* jobs_ = nullptr;
    anim::Pose wpose_[plat::Jobs::kMaxWorkers];
    anim::PoseScratch wscratch_[plat::Jobs::kMaxWorkers];
    float wgun_[plat::Jobs::kMaxWorkers][render::kMaxSkinBones * 12];
    double pose_work_ms_[plat::Jobs::kMaxWorkers] = {};
    int posing_[2 * (kMax + 1)] = {};  // from kMax + 1 on: waiting_
    // v1.0.6 update() leaves the poses to the workers. Whatever reads them, or changes what they are made of (an
    // animator, a face, a loaded model), calls this first.
    mutable bool posing_now_ = false;
    void settle() const {
        if (!posing_now_) return;
        posing_now_ = false;
        jobs_->finish();
    }
    // v0.54.4: the first frames posed on the workers are posed again on the calling thread and
    // compared byte for byte (skin and gun skin); the result is logged once.
    int pose_check_left_ = 120;
    uint32_t pose_check_poses_ = 0, pose_check_same_ = 0;
};
