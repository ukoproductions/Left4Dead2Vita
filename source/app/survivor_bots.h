// v0.45: the survivor bots, the other three survivors. Their models and animations are the
// game's (chrconv --survivors); their decisions follow game/survivor_bot (the [Bin] sb_* rules).
// Each bot is a player::Player: the same hull, movement, health, incapacitation and death as
// the player's survivor.
#pragma once

#include "../net/interp.h"  // v0.62.5
#include "../net/game_msgs.h"
#include <stdint.h>
#include <string.h>

#include <vector>

#include "../anim/animator.h"
#include "../game/infected.h"
#include "../game/items.h"
#include "../game/navmesh.h"
#include "../game/player.h"
#include "../game/survivor_bot.h"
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
class Pickups;

class SurvivorBots {
public:
    static constexpr int kMax = 3;

    struct Event {
        enum Type : uint8_t { Shot, Reload, Shove, Revived, Defibbed, Incapacitated, Died, ReviveStart, Took, Healed, Pills, Speak, GavePills, Sound };
        Type type = Shot;
        int bot = 0;      // the bot it happened to (Revived: the reviver; -1 when the player did it)
        int target = -1;  // Revived / ReviveStart / Healed: -1 the player, else the bot helped
        float pos[3] = {0, 0, 0};
        const items::Kind* kind = nullptr;  // Shot: the gun; Took: what was taken
        const char* speech = nullptr;       // v0.48 Speak: a response-rule concept
        const char* sound = nullptr;        // v0.49 Sound: a sound script from an animation event (valid this frame)
    };

    struct Context {
        const coll::World* world = nullptr;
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
        // v0.45: the world's items, for the bots to take.
        Pickups* pickups = nullptr;
        ent::System* ents = nullptr;
        const char* data_dir = "";
        render::TexFilter filter = render::TexFilter::Bilinear;
        bool hold = false;  // v0.47: held in place (a map's intro)
        items::Inventory* human_inv = nullptr;  // v0.49: for a bot to hand the player pills
        bool tank_alive = false;                // v0.49: [Bin] no healing while a Tank is up
        // v0.56.1: burning flames (fire::Inferno), for a bot standing in fire to walk out.
        const float (*flames)[3] = nullptr;
        int flame_count = 0;
        // v0.57.1 [Bin] L4D1SurvivorBehavior / L4D1SurvivorLegsBattleStations: a team that holds
        // where it was put and fights from there (the L4D1 survivors of The Passing). No
        // revives, items, following or bringing back; the crowd's claws and pins (indexed by
        // the player's team) and the kill feed leave it out.
        bool stationed = false;
    };

    bool init();  // the skinning program; false (logged) on error
    // Loads the survivor models `models` (e.g. "survivor_producer", characters/) and places the
    // bots at `feet` facing `yaw`, each with the round's starting pistol (`cat`).
    int spawn(int n, const char* const* models, const char* const* names, const float (*feet)[3], const float* yaw,
              const coll::World& w, const char* data_dir, render::TexFilter filter, const items::Catalog& cat);
    void clear();
    // v0.47: what a bot takes into the next chapter ([Obs] the survivors keep their weapons,
    // items and health through the saferoom).
    struct Carried {
        char name[16] = {};
        items::Inventory inv;
        float health = 100;
        int incap_count = 0;
        bool alive = false;
    };
    int carry(Carried* out, int max) const;
    void restore(const Carried* in, int n);
    int count() const { return count_; }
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
        // Puppets only: the host's word on its health.
        player::Life life = player::Life::Alive;
        float health = 100.f, temp_health = 0, incap_health = 0;
        int incap_count = 0;
    };
    // v0.62.8 what bot i's body is doing (healing, reviving, pouring), and the activity for it.
    net::BodyAction action(int i) const;
    // v0.62.8 survivor i's gun has a laser sight; and where its beam leaves the gun drawn ([Bin]
    // the gun's "flashlight" attachment) and which way it points. i -1: the player's own body in
    // third person. False when the gun is not drawn.
    bool has_laser(int i) { return i >= 0 && i < count_ && gun(bots_[i]).state.laser; }
    bool laser_from(int i, float pos[3], float fwd[3]) const;
    static const char* action_activity(net::BodyAction a);
    void set_control(int i, Control c) { if (i >= 0 && i < count_) bots_[i].control = c; }
    const items::Kind* weapon(int i) { return i >= 0 && i < count_ ? gun(bots_[i]).kind : nullptr; }
    // v0.61.0 held by a special or flung: its body is not its player's to move.
    bool held(int i) const { return i >= 0 && i < count_ && bots_[i].pin_act[0] != 0; }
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
        b.has_net = true;
    }
    void set_net_time(int i, double t) { if (i >= 0 && i < count_) bots_[i].net_show = t; }
    void clear_net() {
        for (int i = 0; i < count_; ++i) {
            bots_[i].hist.clear();
            bots_[i].has_net = false;
            bots_[i].net_checked = false;
        }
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
    void set_hide_gun(int i, bool on) { if (i >= 0 && i < count_) bots_[i].hide_gun = on; }
    bool shown(int i) const { return i >= 0 && i < count_ && bots_[i].ok && bots_[i].shown; }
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

    // The bots' decisions, movement and animation, then their bones. Claw hits come from the crowd.
    void update(float dt, const Context& c, std::vector<Event>* events);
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
    float reviving_player() const;

    // v0.51.1 the player's own survivor, seen in third person (held by a special): loaded
    // after spawn() (kept while the model stays the same), posed from the player each frame it
    // is shown with `act` (nullptr: what the bots would play), drawn by draw() while shown.
    bool load_self(const char* model);
    void pose_self(const player::Player& p, const items::Inventory& inv, const char* act, float dt);
    void hide_self() { self_shown_ = false; }
    // The length (s) of a clip for `act` on the player's survivor (else a bot's), 0 if none.
    float act_length(const char* act);
    // v0.51.1 [Data] the survivor's activity while held ([Ours] the choice among a pin's clips:
    // the Smoker's victim is dragged while pulled, choked standing once there, hanging when off
    // the ground); `act` empty when not held.
    static void held_activity(infected::Pin pin, bool moving, bool on_ground, char* act, size_t n);
    // v0.51.1 a Tank's punch flight and landing ([Data] the survivor clips), or empty.
    static void flung_activity(const player::Player& p, char* act, size_t n);

    // v0.54.2: where update()'s time goes, by phase: summed since the last take_phase_ms (ms),
    // which hands the sums over and clears them.
    // v0.54.4: pose is the main thread's time for posing, skinning and the gun merge of every
    // bot, across the job workers; take_pose_work_ms() is the work itself, summed over workers.
    enum Phase { kPhasePre, kPhaseReact, kPhaseTargets, kPhaseGoals, kPhaseSteer, kPhaseAct, kPhaseAnimate, kPhasePose, kPhaseCount };
    static const char* phase_name(int k);
    void take_phase_ms(double out[kPhaseCount]);
    double take_pose_work_ms();
    // v0.54.4: the job workers the bots are posed on (the infected's); null: the main thread.
    void set_jobs(plat::Jobs* jobs) { jobs_ = jobs; }
private:
    double phase_ms_[kPhaseCount] = {};
    int phase_ = kPhaseCount;
    uint64_t phase_t_ = 0;
    void phase(int k);  // closes the running phase and starts `k` (kPhaseCount: none)
    struct Bot {
        char name[16] = {};
        player::Player p;
        render::CharacterModel model;
        render::AnimLibrary libs[anim::kMaxRigLibs];
        int lib_count = 0;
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
        bool reach = true;          // the human can be walked to (cached)
        float reach_at = -100.f;    // clock_ of that answer
        float legs_goal[3] = {0, 0, 0};
        float room_goal[3] = {0, 0, 0};  // v0.62.8 where it walks to inside the end saferoom
        float room_next = 0;
        bool room_walk = false;
        float look_next = 0;        // v0.49: idle glances: clock_ of the next choice
        float look_yaw = 0;         // the glance's direction, when not at the player
        bool look_player = false;   // glancing at the player
        bool look_set = false;      // v0.57.1: looking at look_at (set_look) when not fighting
        float look_at[3] = {};
        int station = -1;           // v0.48: its battle-station nav area, -1 none
        float station_next = 0;     // clock_ of the next station choice
        float lonely_since = -1;    // v0.48: clock_ since no other survivor was near, -1 when one is
        sbot::Legs legs_was = sbot::Legs::StayClose;
        navm::Path path;
        int path_next = 0;
        float repath_in = 0;
        bool climbing = false;          // v0.62.8 on (or getting onto) a ladder: it looks along it
        float climb_yaw = 0, climb_pitch = 0;
        float climb_for = 0;
        int target = -1;          // infected index being shot
        float noticed_for = 0;    // seconds the current target has been in sight
        uint32_t target_uid = 0;  // v0.49: the target's stable id (InfectedCrowd::uid)
        float scan_in = -1;       // v0.49: seconds to the next threat scan (< 0: not started)
        float aim_yaw = 0, aim_pitch = 0;
        float next_shot = 0, next_shove = 0, reload_left = -1;
        float spread = 0;
        items::Inventory inv;     // the same slots as the player's
        int fetch = -1;           // pickup being walked to
        float fetch_for = 0;
        // v0.50 [Ours] pickups given up on (out of reach for the proximity timeout) and when they
        // may be tried again; the next look for something to fetch.
        int given_up[4] = {-1, -1, -1, -1};
        float given_up_until[4] = {0, 0, 0, 0};
        float fetch_look = 0;
        float heal_left = -1;     // >= 0 while using a kit (on itself or `heal_who`)
        int heal_who = -2;        // -1 the player, -3 itself
        float help_for = 0;       // reviving / defibrillating: seconds so far
        int help_who = -2;        // -1 the player, 0.. a bot, -2 none
        float stuck_for = 0, unseen_far_for = 0;
        int elev_state = 0;  // v0.51.6: 0 none, 1 approaching the leader's elevator, 2 on it (for the log)
        float blocked_for = 0, progress_t = 0, progress_d = 1e30f;  // v0.47: headway toward the goal
        float last_pos[3] = {0, 0, 0};
        player::Life was = player::Life::Alive;
        uint32_t rng = 1;
        float skin[render::kMaxSkinBones * 12];
        float gun_skin[render::kMaxSkinBones * 12];
        int laser_att = -1;       // v0.62.8 the gun's "flashlight" attachment, -1 none
        bool laser_ok = false;    // laser_m holds its place this frame
        float laser_m[12];
        // v0.54.3: the gun's bone-merge map (gun bone -> survivor bone of the same name, -1 none),
        // built when the gun or the body changes instead of matched by name every frame.
        int merge_gun = -1;
        const void* merge_body = nullptr;
        int16_t merge_map[render::kMaxSkinBones];
        float world_m[12];  // v0.54.4: the body's model matrix for pose_bot (set by advance_anim)
        char pin_act[48] = {};    // v0.51.1: held or flung: this activity instead (see held_activity)
        Control control = Control::Brain;  // v0.61.0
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
    void follow_net(Bot& b, const Context& c, float dt);
    bool net_at(const Bot& b, NetState* out) const;  // v0.62.5 the state at b.net_show  // v0.61.0 Remote: the client's movement, checked
    void place(Bot& b, const float feet[3], float yaw, const coll::World& w);
    items::Held& gun(Bot& b);  // the gun in hand: the primary while it has ammo, else the pistol
    int gun_model(const items::Kind* k);  // index in guns_ (loaded on first use), -1 if none
    float seq_time(Bot& b, anim::SeqRef s);  // the sequence's length (s), 0 if none
    anim::SeqRef find_act(Bot& b, const char* prefix, const char* suf);
    void use_items(int i, float dt, const Context& c, bool threat, std::vector<Event>* ev, const float** goal);
    void think(int i, float dt, const Context& c, std::vector<Event>* ev);
    void animate(int i, float dt, std::vector<Event>* events);  // advance_anim then pose_bot, on this thread
    // v0.54.4: animate() in two parts. advance_anim: the activity, pose parameters, the clock and
    // its events, the model matrix and the gun model (may load it), main thread only. pose_bot:
    // the pose, the skin and the gun's bone merge, touching only bot `i` and worker `worker`'s
    // buffers, so bots can be posed on the job workers at once.
    void advance_anim(int i, float dt, std::vector<Event>* events);
    void pose_bot(int i, int worker);
    static void pose_job(void* self, int index, int worker);
    bool sees(const Context& c, const float eye[3], const float to[3]) const;
    void steer(Bot& b, const Context& c, const float goal[3], float dt, player::Input* in);

    render::CharacterRenderer renderer_;
    static constexpr int kMaxGuns = 16;
    render::CharacterModel guns_[kMaxGuns];
    int gun_count_ = 0;
    const items::Catalog* cat_ = nullptr;
    const char* data_dir_ = "";
    render::TexFilter filter_ = render::TexFilter::Bilinear;
    static constexpr int kSelf = kMax;  // v0.51.1 bots_[kSelf]: the player's survivor
    int drawn_gun_[kMax + 1] = {-1, -1, -1, -1};
    bool self_shown_ = false;
    NetMotion motion_;  // v0.62.6
    sbot::Tuning tune_;
    weapon::ShoveTuning shove_;
    Bot bots_[kMax + 1];
    bool load_body(Bot& b, const char* model);
    int count_ = 0;
    float clock_ = 0;
    // v0.48: the end saferoom (MoveOn's destination): [Bin] the largest of its nav areas, here the
    // largest CHECKPOINT area that is not the start; found once per mesh.
    const navm::NavMesh* goal_nav_ = nullptr;
    int goal_area_ = -1;
    float goal_pos_[3] = {0, 0, 0};
    bool human_in_combat_ = false;
    // v0.48: the human held in place (battle stations) and cut off from the team (orphans).
    float human_still_since_ = 0;
    float human_anchor_[3] = {0, 0, 0};
    float human_lonely_since_ = -1;
    int orphan_of_[kMax] = {-2, -2, -2};  // per bot: the orphan it is closest to (-1 the human, 0.. a bot, -2 none)
    void pick_station(int i, const navm::NavMesh& nav, const float human[3]);
    void find_goal(const navm::NavMesh& nav);
    // v0.54.4: per job worker (0 is the calling thread): pose, scratch and the gun's bone
    // matrices (was one shared set, used one bot at a time).
    plat::Jobs* jobs_ = nullptr;
    anim::Pose wpose_[plat::Jobs::kMaxWorkers];
    anim::PoseScratch wscratch_[plat::Jobs::kMaxWorkers];
    float wgun_[plat::Jobs::kMaxWorkers][render::kMaxSkinBones * 12];
    double pose_work_ms_[plat::Jobs::kMaxWorkers] = {};
    int posing_[kMax + 1] = {};
    // v0.54.4: the first frames posed on the workers are posed again on the calling thread and
    // compared byte for byte (skin and gun skin); the result is logged once.
    int pose_check_left_ = 120;
    uint32_t pose_check_poses_ = 0, pose_check_same_ = 0;
};
