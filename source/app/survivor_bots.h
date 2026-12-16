// v0.45: the survivor bots, the other three survivors. Their models and animations are the
// game's (chrconv --survivors); their decisions follow game/survivor_bot (the [Bin] sb_* rules).
// Each bot is a player::Player: the same hull, movement, health, incapacitation and death as
// the player's survivor.
#pragma once

#include <stdint.h>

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
        // v0.45: the world's items, for the bots to take.
        Pickups* pickups = nullptr;
        ent::System* ents = nullptr;
        const char* data_dir = "";
        render::TexFilter filter = render::TexFilter::Bilinear;
        bool hold = false;  // v0.47: held in place (a map's intro)
        items::Inventory* human_inv = nullptr;  // v0.49: for a bot to hand the player pills
        bool tank_alive = false;                // v0.49: [Bin] no healing while a Tank is up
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
    // Survivors are solid to each other ([SDK] player hulls): pushes `feet` (a hull of radius
    // `r`) sideways out of the bots' hulls, as far as the world lets it. True if it moved.
    bool push_out(float feet[3], float r, float height, const coll::World& w, const float mins[3], const float maxs[3], uint32_t mask,
                  float dt) const;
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
    enum Phase { kPhasePre, kPhaseReact, kPhaseTargets, kPhaseGoals, kPhaseSteer, kPhaseAct, kPhasePush, kPhaseAnimate, kPhasePose, kPhaseCount };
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
        float seen_mate_at = 0;     // clock_ when a teammate was last in sight
        bool reach = true;          // the human can be walked to (cached)
        float reach_at = -100.f;    // clock_ of that answer
        float legs_goal[3] = {0, 0, 0};
        float look_next = 0;        // v0.49: idle glances: clock_ of the next choice
        float look_yaw = 0;         // the glance's direction, when not at the player
        bool look_player = false;   // glancing at the player
        int station = -1;           // v0.48: its battle-station nav area, -1 none
        float station_next = 0;     // clock_ of the next station choice
        float lonely_since = -1;    // v0.48: clock_ since no other survivor was near, -1 when one is
        sbot::Legs legs_was = sbot::Legs::StayClose;
        navm::Path path;
        int path_next = 0;
        float repath_in = 0;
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
        // v0.54.3: the gun's bone-merge map (gun bone -> survivor bone of the same name, -1 none),
        // built when the gun or the body changes instead of matched by name every frame.
        int merge_gun = -1;
        const void* merge_body = nullptr;
        int16_t merge_map[render::kMaxSkinBones];
        float world_m[12];  // v0.54.4: the body's model matrix for pose_bot (set by advance_anim)
        char pin_act[48] = {};    // v0.51.1: held or flung: this activity instead (see held_activity)
    };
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
