// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Map scripting (task 24, docs/DESIGN_entity_io.md): the map's own entity lump, parsed on the
// Vita, with Source's input/output model ([SDK] entity I/O: outputs post inputs to named
// targets through a timed event queue). Implements the logic, mover, trigger and toggle
// classes the campaign scripts need first; other inputs are accepted and counted, so the log
// shows what is not acted on yet. Platform-independent; host-tested (tests/entities_test.cpp).
#pragma once

#include <stdint.h>

#include <deque>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

#include "auto_exposure.h"
#include "obstacle.h"
#include "collision.h"
#include "light_style.h"
#include "map_scene.h"
#include "rotating.h"
#include "track_train.h"
#include "use_search.h"
#include "vmap_reader.h"

namespace bpath {
struct Thing;
}

namespace ent {

constexpr int kPlayerEntity = -2;  // the survivor, where an entity index is expected
// v0.66.0 the others there: a teammate by its number in the app (TalkFeed's ids), an infected by its uid.
constexpr int kMateEntity = -1000, kLooseEntity = -50000, kInfectedEntity = -100000;
inline int mate_entity(int i) { return kMateEntity - i; }
inline int loose_entity(int i) { return kLooseEntity - i; }  // v1.0.6 (Loose)
inline int infected_entity(uint32_t uid) { return kInfectedEntity - static_cast<int>(uid & 0xFFFFFFu); }
inline bool is_mate(int e) { return e <= kMateEntity && e > kLooseEntity; }
inline int mate_index(int e) { return kMateEntity - e; }  // v1.0.6 of is_mate()
inline bool is_loose(int e) { return e <= kLooseEntity && e > kInfectedEntity; }
inline bool is_infected(int e) { return e <= kInfectedEntity; }

// A piece of text: into the map's entity lump (which must outlive the System) or into the
// System's own storage.
struct Str {
    const char* p = nullptr;
    uint32_t n = 0;
    bool empty() const { return n == 0; }
};

// A rigid transform from an entity's spawn placement to where it is now, rows {R | t}:
// world point = R * spawn point + t (task 24b: doors turn).
struct Xf {
    float m[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
    bool identity() const {
        static const float id[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
        for (int i = 0; i < 12; ++i)
            if (m[i] != id[i]) return false;
        return true;
    }
    void apply(const float p[3], float out[3]) const {
        for (int r = 0; r < 3; ++r) out[r] = m[r * 4] * p[0] + m[r * 4 + 1] * p[1] + m[r * 4 + 2] * p[2] + m[r * 4 + 3];
    }
    void apply_inverse(const float p[3], float out[3]) const {  // R^T (p - t)
        const float d[3] = {p[0] - m[3], p[1] - m[7], p[2] - m[11]};
        for (int c = 0; c < 3; ++c) out[c] = m[c] * d[0] + m[4 + c] * d[1] + m[8 + c] * d[2];
    }
};

// Per brush model (VmapView::brush_models): where it is drawn and traced, and whether.
struct ModelState {
    Xf xf;
    bool visible = true;
    bool solid = true;
    // v0.62.8 drawn by a func_areaportalwindow ([SDK] C_FuncAreaPortalWindow::DrawModel): blended
    // by RemapValClamped(distance from the eye to box, fade_start, fade_end, fade_limit, 1). The
    // box is the window's collision box: the model's bounds where it spawned.
    bool window = false;
    float fade_start = 0, fade_end = 0, fade_limit = 0;
    float box_mn[3] = {0, 0, 0}, box_mx[3] = {0, 0, 0};
};

// Per prop instance (VmapView::prop_instances). Static props never change.
struct PropState {
    Xf xf;
    bool visible = true;
    float alpha = 1.f;  // < 1: fading out (break pieces); drawn blended
    uint32_t glow = 0;  // StartGlowing (L4D2's outline highlight), its colour 0xBBGGRR; also for undrawn props
    static constexpr uint32_t kPainted = 1u << 24;
    uint32_t paint = 0;  // v0.66.4 a colour given to it since (the input Color): kPainted | 0xBBGGRR; 0: as it was placed
};

// A game event for the game instructor ([SDK] IGameEvent: a name and fields). userid 1 is the
// player; entities are lump indices.
struct GameEvent {
    std::string name;
    int userid = 0, subject = -1, targetid = -1;
    std::string classname, entityname;
    bool hint = false;  // v0.63.0 env_instructor_hint `subject` shows (or, name "..._stop", ends) its hint
};

// v0.66.0 [Bin] the outline of a prop without a "glowcolor" (client.dll cl_glow_item_far_r/g/b 0.3 0.4
// 1.0), and of what the button lit up that USE would press (cl_glow_item_r/g/b 0.7 0.7 1.0).
constexpr uint32_t kGlowFar = 77u | 102u << 8 | 255u << 16, kGlowUse = 179u | 179u << 8 | 255u << 16;

// v0.66.0 somebody else in the world, alive: what moves carries and pushes them, triggers notice them.
struct Body {
    int id = kMateEntity;            // mate_entity or infected_entity
    float feet[3] = {0, 0, 0};
    float radius = 16, height = 71;  // the hull
    int ground = -1;                 // the brush model it stands on
    uint8_t team = 2;                // 2 a survivor, 3 an infected
    uint8_t cls = 0;                 // an infected's class by the game's numbers: 1 Smoker, 2 Boomer, 3 Hunter, 4 Spitter, 5 Jockey, 6 Charger, 7 Witch, 8 Tank; 0 a common
    bool player = true;              // to the game: the survivors and the special infected, not the commons and the Witch
    bool down = false;               // incapacitated
    const char* model = "";          // "models/survivors/..." (filter_activator_model)
    // The survivors' own: where they look from and to, their health, whether somebody plays them, and
    // whether they hold a timed button (a player of another Vita).
    float eye[3] = {0, 0, 0}, fwd[3] = {1, 0, 0};
    float health = 100;
    bool adrenaline = false, human = false, holding = false;
    bool gnome = false;              // v1.0.6 has it in the hands (System::set_rescue)
};

// v1.0.6 a thing a survivor carried and let go: a physics object to the game, which the map's triggers may
// wait for (c1m2 puts a new cola out when one lands on the shop's roof; c14m1 and c14m2 bring a can back that
// fell where nobody gets it).
struct Loose {
    int id = kLooseEntity;                                   // loose_entity
    float at[3] = {0, 0, 0};
    float mins[3] = {-4, -4, 0}, maxs[3] = {4, 4, 8};        // round `at`
    const char* model = "";                                  // "models/w_models/weapons/w_cola.mdl"
    const char* classname = "prop_physics";
};

// What the entities need to know about the survivor this tick.
struct PlayerView {
    bool present = false;          // walking (not free flight)
    bool alive = true;             // not dead (incapacitated counts as alive)
    bool incapacitated = false;
    float feet[3] = {0, 0, 0};     // bottom centre of the hull
    float mins[3] = {-16, -16, 0}, maxs[3] = {16, 16, 71};
    float eye[3] = {0, 0, 0};
    float fwd[3] = {1, 0, 0};      // view direction, unit
    bool use = false;              // the use button was pressed this tick
    bool use_held = false;         // v0.66.0 it is down
    bool hands_free = true;        // v0.66.0 nothing holds the survivor, and they are doing nothing else
    float health = 100;            // v0.66.0
    bool adrenaline = false;
    int ground_model = -1;         // brush model the player stands on (move::State::ground_model)
    // Everybody else who lives: the team, then the infected. Owned by the app for the tick.
    const Body* others = nullptr;
    int other_count = 0;
    const Loose* loose = nullptr;  // v1.0.6
    int loose_count = 0;
    const char* model = "";        // v0.66.0 the survivor's own model
    const char* weapon = "";       // v0.62.9 the class of the weapon in hand
    // v0.66.0 the entity USE would act on now (the app looks among items and entities at once,
    // use_search.h): -1 none; kLookSelf: this system looks for it itself, among its own.
    static constexpr int kLookSelf = -2;
    int target = kLookSelf;
};

// What the entities did to the survivor this tick; the app applies it.
struct Effects {
    float carry[3] = {0, 0, 0};    // movement of the model the player stands on
    float damage = 0;              // trigger_hurt
    uint32_t damage_type = 0;      // dmg::Type bits
    float push[3] = {0, 0, 0};     // trigger_push velocity (units/s) for this tick
    int used = -1;                 // entity used this tick, or -1
    int use_target = -1;           // what use would pick now (for the instructor), or -1
    bool strip = false;            // v0.62.9 the weapon in hand is taken away (player_weaponstrip)
    // v0.66.0 the same for the others, by their number in PlayerView::others; the movement comes on top
    // of that of what they stand on (System::model_carry).
    struct Other {
        int who = 0;
        float carry[3] = {0, 0, 0}, push[3] = {0, 0, 0}, impulse[3] = {0, 0, 0}, turn[2] = {0, 0};
        float damage = 0;
        uint32_t damage_type = 0;
        uint8_t hold = 0;
        bool laser = false;
    };
    std::vector<Other> others;
    // v1.0.6 what a trigger_hurt did to things that lie about (Loose::id).
    struct Hit {
        int id = 0;
        float damage = 0;
        uint32_t damage_type = 0;
    };
    std::vector<Hit> loose_hurt;
    // v0.66.0 what a trigger_playermovement or trigger_auto_crouch makes of whoever is inside.
    enum Hold : uint8_t { kDuck = 1, kWalk = 2, kNoJump = 4, kAutoDuck = 8 };  // v0.66.3 the last: move::Input::auto_duck
    uint8_t hold = 0;
    bool laser = false;      // a trigger_upgrade_laser_sight: the weapon in hand gets one
    float turn[2] = {0, 0};  // the view goes round with a turning floor: pitch, yaw (degrees)
    float impulse[3] = {0, 0, 0};  // a trigger_push that pushes once: onto the velocity
};

// Task 25: what info_particle_system entities ask of the app's particle system ([SDK]
// CParticleSystem: Start, Stop, DestroyImmediately; start_active starts it with the map).
struct ParticleCommand {
    static constexpr int kMaxPoints = 16;  // = vpcf::kMaxControlPoints
    enum Kind : uint8_t { Start, Stop, Destroy };
    Kind kind = Start;
    int entity = -1;                // the info_particle_system
    std::string effect;             // effect_name (Start only)
    float angles[3] = {0, 0, 0};    // control point 0's orientation: pitch yaw roll (degrees)
    int cp_count = 1;               // control points: 0 the entity, N its cpointN target
    float cp[kMaxPoints][3] = {};
    int cp_entity[kMaxPoints];      // v0.62.9 the entity each point is (they may ride an attachment), -1 none
    ParticleCommand() { for (int& e : cp_entity) e = -1; }
};

// Task 26: what ambient_generic entities ask of the app's sounds ([SDK] CAmbientGeneric:
// PlaySound, StopSound, ToggleSound, Volume, FadeIn, FadeOut; a looped sound without "start
// silent" plays from the map's start).
struct SoundCommand {
    enum Kind : uint8_t { Play, Stop, Volume };
    Kind kind = Play;
    int entity = -1;                // the ambient_generic
    std::string name;               // message: a sound script or a wave path (Play only)
    float pos[3] = {0, 0, 0};       // where (its SourceEntityName's position if it has one)
    bool everywhere = false;        // spawnflags 1: heard everywhere (no attenuation)
    float volume = 1;               // 0..1 (health / 10)
    float soundlevel = -1;          // dB for a bare wave (from radius); < 0: the script's
    float pitch = -1;               // percent for a bare wave; < 0: the script's
    bool over = false;              // v0.62.8 Play: beside the entity's own sound, which goes on
    bool music = false;             // v0.66.0 ambient_music: a piece of the game's music, on its own track
    bool exact = false;             // v0.66.0 Play: `volume` and `pitch` in place of the script's ([SDK] SND_CHANGE_VOL, _PITCH)
    float fade = 0;                 // seconds (Play: fade in; Stop: fade out)
};

// v0.66.0 what env_shake asks of the screen (game/screen_shake.h).
struct ShakeCommand {
    enum Kind : uint8_t { Start, Stop, Amplitude, Frequency };
    Kind kind = Start;
    float at[3] = {0, 0, 0}, amplitude = 0, frequency = 0, duration = 0, radius = 0;  // radius 0: everywhere
    bool in_air = false;    // felt by those in the air too
    bool seen = true;       // false: only a controller's rumble
};

// What info_director and trigger_finale ask of the AI Director (game/director.h); the app
// applies them and reports back with fire_director / fire_finale.
struct DirectorCommand {
    enum Kind : uint8_t {
        Panic, ForcePanic, ScriptedPanic, BeginScript, EndScript, RunScript, EndCustomStage,  // info_director
        FinaleStart, GauntletStopPanic, EscapeFinished, AdvanceFinale,                        // trigger_finale
        // v0.47: info_director's intro inputs ([Data] c1m1 relay_intro_start / _finished).
        ForceSurvivorPositions, ReleaseSurvivorPositions, StartIntro, FinishIntro,
        // v0.51.3: info_zombie_spawn's SpawnZombie / StartleZombie (value: the entity).
        SpawnZombie, StartleZombie,
        // v0.60.0: trigger_finale FinaleEscapeForceSurvivorPositions (the escape's hold).
        EscapeForcePositions,
        // v0.66.0 info_director FireConceptToAny: whichever survivor has the best answer to
        // "concept [key:value ...]" says it; `activator` brought it up.
        FireConcept,
        // v0.66.0 trigger_finale: the run for the generator began, saved the others, or failed (The
        // Sacrifice, c7m3); a gauntlet's Tank (c5m5); the escape is under way (c6m3); the rescue is there.
        SacrificeRun, SacrificeSucceeded, SacrificeFailed, ForceTank, EscapeStarted, VehicleReady,
    };
    Kind kind = Panic;
    std::string param;   // the script name or code; FinaleStart: "sacrifice" if it is one ("IsSacrificeFinale")
    int value = 0;       // FinaleStart: the trigger_finale's "type"
    int activator = -1;
};

// v0.66.0 what a scene of the map (logic_choreographed_scene, game/map_scene.h) asks of the app: its
// faces from Start on, each of its sounds as it comes, and an end to all of it.
struct SceneCommand {
    enum Kind : uint8_t { Start, Say, Stop, Pause, Resume };
    Kind kind = Start;
    int scene = -1;      // the entity
    int actor = -1;      // Say: who (an entity, kPlayerEntity, mate_entity)
    std::string name;    // Start: the scene's file; Say: the sound script
};

// v0.66.0 what the map's smaller entities do to the world around them.
struct WorldCommand {
    enum Kind : uint8_t {
        Explode,     // env_explosion: `amount` of blast within `radius` for all but `spares`, its picture at `spot`; `flags`: its spawnflags
        Hurt,        // point_hurt: the same with its own damage type, no effect of its own
        PutOut,      // func_extinguisher: fires (flags 1), spit (2), fireworks (4) that touch lo..hi go out
        Rock,        // env_rock_launcher: a Tank's rock from `at`, at the `spot` (`flags` 1) or that way (0); `amount` 0: a rock's own damage
        SpawnZombie  // commentary_zombie_spawner: `what` ("tank", "common_male_...") at `at` facing `yaw`
    };
    Kind kind = Explode;
    int entity = -1;
    float at[3] = {0, 0, 0}, spot[3] = {0, 0, 0}, lo[3] = {0, 0, 0}, hi[3] = {0, 0, 0};
    float radius = 0, amount = 0, yaw = 0;
    uint32_t type = 0, flags = 0;
    int spares = 0;      // [Bin] the game's class numbers: 1 a survivor or a special infected, 4 a common or the Witch
    int activator = -1;  // Hurt: who set it off, whose damage it is
    std::string what;
};

// v0.66.4 what is drawn over a lamp: a glow sprite (env_sprite), or a spotlight's beam with a halo where it
// starts (beam_spotlight, point_spotlight). Where it is: System::glow_at.
struct Glow {
    int entity = -1;
    // v1.0.1 its origin and axes, and its "angles", as the map has them: kept, because every lamp of the map is asked for its
    // place in every frame (reading the text each time took 1.3 to 1.9 ms a frame).
    Xf home;
    float angles[3] = {0, 0, 0};
    bool beam = false, on = false;
    uint8_t mode = 0, fx = 0;         // [SDK] RenderMode_t, RenderFx_t
    uint8_t rgb[3] = {255, 255, 255};
    uint8_t alpha = 255, brightness = 255;  // the render alpha now, and the one it spawned with ([SDK] CSprite::m_nBrightness)
    float hdr = 1;                    // "HDRColorScale"
    float fade_min = 0, fade_max = 0, fade_scale = 1;  // as a prop's (render/prop_fade.h)
    std::string model;                // a sprite's material as the map names it
    float scale = 1, proxy = 2;       // "GlowProxySize": the size of what must be seen of it
    // A spotlight's.
    float length = 500, width = 50, halo = 60;
    int axis = 1;                     // it turns about: 0 pitch, 1 yaw, 2 roll
    float top_spin = 0;               // degrees a second
    bool turning = false, backwards = false, fog = true;
    uint32_t lit = 0;                 // how often it was switched on: a beam takes its colour then
};

// v0.43: SpeakResponseConcept: an entity (or the player, entity kPlayer) is asked to speak a
// concept through the response system (game/talker.h); the app answers.
// v0.52: script work asked of an entity (RunScriptCode, RunScriptFile, CallScriptFunction);
// game/vscript.h runs it in the entity's scope.
struct ScriptCommand {
    enum Kind : uint8_t { Code, File, Call };
    Kind kind = Code;
    int entity = -1;
    std::string param;
    int activator = -1;
};

struct TalkCommand {
    int speaker = -1;       // entity index, or kPlayerEntity
    std::string param;      // "<concept> [key:value ...]" as the map wrote it
    int activator = -1;     // who caused it (kPlayerEntity for the survivor)
};

// v0.43: prop_dynamic animation inputs, for the app's animated props (app/prop_anims.h).
struct AnimCommand {
    enum Kind : uint8_t { Set, SetDefault, Rate };
    Kind kind = Set;
    int entity = -1;
    std::string param;  // the sequence name, or the rate
};

// v0.47: the intro cameras ([Data] c1m1's relay_intro_*): point_viewcontrol_survivor
// SetParentAttachment / StartMovement and info_survivor_position SetViewControl, for the app.
struct ViewCommand {
    // Fade: v0.52 env_fade. v0.60.0: point_viewcontrol_multiplayer Enable / Disable (every
    // player's view through that camera), func_timescale Start / Stop / Reset (param "start",
    // "stop", "reset"), env_outtro_stats RollStatsCrawl and env_outtro_stats / env_credits
    // RollCredits.
    enum Kind : uint8_t { ParentAttachment, ViewControl, StartMovement, Fade, CameraEnable, CameraDisable, TimeScale, StatsCrawl, Credits };
    Kind kind = ParentAttachment;
    int entity = -1;    // the camera (ParentAttachment, StartMovement) or the position (ViewControl)
    std::string param;  // the attachment's name, or the camera's targetname
};

// v0.57.1 [SDK] inputs to a survivor by its "!name" (!francis, !nick, ...: the game's
// survivor names) and info_l4d1_survivor_spawn's SpawnSurvivor (entity set, who empty), for
// the app: SpawnSurvivor, TeleportToSurvivorPosition, ReleaseFromSurvivorPosition, Kill,
// SpeakResponseConcept, SetGlowEnabled, ...
struct SurvivorCommand {
    std::string who;    // the name without "!", lower case
    std::string input;
    std::string param;
    int entity = -1;
};

struct Stats {
    uint32_t entities = 0, outputs = 0, unspawned = 0;
    uint32_t events_fired = 0;     // inputs delivered
    uint32_t inputs_ignored = 0;   // delivered but not acted on (class or input not implemented)
    uint32_t no_target = 0;        // outputs whose target matched nothing
};

// v1.1.0 what moves the physics props (prop_physics.h). Without it they stay where the map has them, and the pieces of what
// breaks fall by System's own small rule.
struct Physics {
    enum class What : uint8_t { EnableMotion, DisableMotion, Wake, Sleep };
    virtual ~Physics() = default;
    virtual void input(int e, What what) = 0;
    virtual void damaged(int e, float amount) = 0;                               // "damagetoenablemotion"
    virtual void gone(int e, const float lo[3], const float hi[3]) = 0;          // it left the world, from that box
    virtual void back(int e) = 0;                                                // it came into it (a template)
    virtual void tied(int e) = 0;                                                // it was given to something, or let go (SetParent, ClearParent)
    virtual void mover(const float lo[3], const float hi[3]) = 0;                // something moved there
    virtual void speed(int e, float v[3], float w[3]) const = 0;                 // how fast it is, or was when it left
    virtual bool piece(uint32_t inst, const float xf[12], const float v[3], const float w[3], bool still) = 0;  // false: it has no body
    virtual bool piece_now(uint32_t inst, float xf[12]) = 0;
    virtual void piece_gone(uint32_t inst) = 0;
    // What pushes it. Impulses in kg in/s; `at` null: at its middle; `by` an activator.
    virtual float loose(int e) const = 0;                                        // its mass if it can be moved, else 0
    virtual void struck(int e, const float impulse[3], const float* at, int by) = 0;
    virtual void swing(const float eye[3], const float fwd[3], float range, float cone_cos, float damage, bool shove, int by) = 0;
    virtual void blast(const float at[3], float radius, float amount, int by) = 0;
    virtual void explosion(const float at[3], float radius, float magnitude, uint32_t flags, int only) = 0;  // env_physexplosion; only: an entity, -1 all
    virtual void impact(const float a[3], const float b[3], float magnitude, uint32_t flags) = 0;  // env_physimpact: along a line
};

class System {
public:
    // v1.1.0 ---- the physics ----
    Physics* physics = nullptr;
    static bool physics_class(const char* classname, size_t n);  // [Bin] CPhysicsProp and what is made of it
    uint32_t spawnflags(int e) const { return ents_[static_cast<size_t>(e)].spawnflags; }
    float number(int e, const char* k, float def) const { return keyf(e, k, def); }
    // Where its model stands now, given where the map has it (`placed`: its instance's xform; {R | t} rows), and the reverse.
    void body_place(int e, const float placed[12], float out[12]) const;
    void set_body(int e, const float now[12], const float placed[12]);
    void set_pusher(int by) { pusher_ = by; }  // whose a blow() is, for what it sends flying (an activator)
    void crash(int e, float amount, int by);  // [SDK] it hit something: DMG_CRUSH

    // Parses the lump and links brush models, prop instances and the collision world (which
    // must be initialised from the same view). Returns false (and an empty system) if the map
    // has no entities.
    // v0.66.0 `map`: its name; the level changes back into the map itself go by it.
    bool init(const vmapfmt::VmapView& v, coll::World* world, const char* map = "");
    void clear();
    // v0.56.0 [Bin] which of info_gamemode's outputs the current game mode fires
    // (CInfoGameMode, server.dll 0x1029a2d0 / 0x1029a340): the first that holds of survival,
    // versus, co-op (base coop or realism), scavenge.
    enum class ModeOutputs : uint8_t { None, Coop, Versus, Survival, Scavenge };
    void set_mode_outputs(ModeOutputs m) { mode_outputs_ = m; }
    // v1.1.0 [Bin] 0x10262c00, 0x10285820: right after OnGameplayStart, in the first half of the first round of a match of
    // Scavenge, every info_gamemode's OnScavengeMatchStart ([Data] the maps' flight over the place, while one gets ready).
    void set_match_begins(bool on) { match_begins_ = on; }

    // One tick: use, touch, the event queue, movers; then pushes model offsets into the
    // collision world.
    void update(float dt, const PlayerView& pv, Effects* fx);
    void (*lap)(const char* part) = nullptr;  // v0.63.3 times update()'s parts

    const ModelState* model_states() const { return models_.empty() ? nullptr : models_.data(); }
    uint32_t model_count() const { return static_cast<uint32_t>(models_.size()); }
    // v0.50.1: how far the spot `p` on brush model `m` moved during the last update (zero if
    // it did not move). Moving platforms carry the bots with this, as the player is carried.
    void model_carry(int m, const float p[3], float out[3]) const;
    const PropState* prop_states() const { return props_.empty() ? nullptr : props_.data(); }
    uint32_t prop_count() const { return static_cast<uint32_t>(props_.size()); }
    // v0.63.4 the prop states as bits (instance i: bit i % 32 of word i / 32), kept with
    // prop_states() by every change: shown (visible) and moved (xf not the identity); and how
    // many glow. The renderer's prop cull and glow pass read these instead of every 60-byte
    // state each frame.
    const uint32_t* prop_shown_bits() const { return prop_shown_.empty() ? nullptr : prop_shown_.data(); }
    const uint32_t* prop_moved_bits() const { return prop_moved_.empty() ? nullptr : prop_moved_.data(); }
    const uint32_t* prop_glow_count() const { return &prop_glows_; }
    const Stats& stats() const { return stats_; }
    float now() const { return time_; }

    // Log sink (one line, no newline); may be null.
    void (*log)(const char* line) = nullptr;
    // Also log every input as it is delivered (verbose).
    bool trace_io = false;
    // Logs the inputs and classes that were delivered but not acted on, with counts.
    void log_ignored() const;

    // For tests and the overlay.
    int find(const char* targetname) const;  // first live entity of that name, or -1
    // v0.52 (scripts' Entities.*): the first live entity from index `start` on whose name
    // (wildcards as in I/O) or class matches, or -1.
    int find_name_from(int start, const char* name) const;
    int find_class_from(int start, const char* cls) const;
    // v0.56.1 `caller`: the entity "!self" / "!caller" name (DoEntFire's caller); -1 none.
    void post(const char* target, const char* input, const char* param, float delay, int caller = -1);
    // v0.56.1 [SDK] SpawnEntityFromTable at run time (the game scripts' weapon spawns): a point
    // entity of class `cls` from "key" "value" lines, outputs included; returns its index.
    int spawn(const char* cls, const char* kv_text);
    int blockers() const { return static_cast<int>(blockers_.size()); }  // v0.67.0 the clips of the map and its fixes
    // The entities spawn() made since the last call (for the pickups), taken.
    std::vector<int> take_runtime_spawned() {
        std::vector<int> r;
        r.swap(runtime_spawned_);
        return r;
    }
    const float* offset(int e) const;        // entity's current offset from its spawn origin
    // v0.66.4 how bright each light style is now (lightstyle::kStyles of them, 1: as compiled); what is drawn
    // over lamps; and what the map sets for the exposure.
    const float* light_styles() const { return style_now_; }
    const std::vector<Glow>& glows() const { return glows_; }
    const autoexp::Rule& tone_rule() const { return tone_; }
    // Where a spotlight is and points once it has turned by `turn` degrees about one of its angles.
    // v1.0.1 a glow's origin now; its axes (forward, left, up); and which way a spotlight points, turned by `turn` degrees.
    void glow_at(const Glow& g, float pos[3]) const;
    void glow_axes(const Glow& g, float axis[3][3]) const;
    void glow_points(const Glow& g, float turn, float dir[3]) const;
    bool alive(int e) const;                 // spawned and not killed
    bool locked(int e) const;
    // v0.52 [Bin] a bot whose path runs into a door (CBotDoorEnumerator, "Look at door to open
    // it"): the brush model `model` a trace hit, if it is a closed, unlocked rotating door,
    // is opened away from `from` as the player's use would. True if it was.
    // `who`: who opens it (an activator; -1 nobody in particular).
    bool bot_open_door(int model, const float from[3], int who = -1);
    // v0.65.0 [Bin] SurvivorBehavior::OnContact: a bot presses use on the door it ran into, locked
    // or not.
    void bot_use_door(int model, const float from[3], int who = -1);
    // v0.65.0 what the rules of hanging from ledges ask (game/ledge.h). [Bin] nobody holds on to a
    // door (func_door*, prop_door*) nor to a prop_dynamic*; [Data] four maps have triggers that
    // send "!activator DisableLedgeHang" to whoever is inside.
    bool can_hang_from(int model) const;
    bool no_ledges_here(const float feet[3], const float mins[3], const float maxs[3]) const;
    // v0.65.0 what brush or prop model `model` (a trace's Trace::model) is to an infected or a
    // survivor bot that ran into it (game/obstacle.h); false when it is nothing to them. Only
    // reads, so the infected ask it from the job workers.
    bool obstacle(int model, obst::By by, obst::Obstacle* out) const;
    bool usable_model(int model) const;  // v0.66.3 [SDK] IsUseableEntity: USE does something with it
    // v0.66.3 what brush or prop model `model` is to a survivor bot that looks for a way past it (game/bot_path.h).
    void way_thing(int model, bpath::Thing* out) const;
    // v0.66.3 [Bin] 0x102fc0b0: the lift or train somebody whose ground is `model` rides on, -1 for anything else;
    // 0x102fc100: is it under way?
    int platform(int model) const;
    bool under_way(int e) const;
    // [Bin] 0x1012a600: something with 1 to 200 health that a blow can break: not a door, not only
    // broken by its map. `type`: the blow's damage bits when it has a damage filter to pass (0: a
    // blow that is only being thought of).
    bool smashable(int e, obst::By by, uint32_t type = 0) const;
    // A blow of `who` at it from `from`: the damage of obst's table, a door's pound sound, a
    // func_door opened. `sound` gets the script sound the blow itself makes ("" none). True if it
    // broke.
    bool blow(int model, obst::Striker who, const float from[3], const char** sound);
    // [Bin] 0x102d5a20, [SDK] CBreakable::BreakTouch: a player (a survivor, or a special infected)
    // going `speed` runs into it: something thin gives way above 120 units a second, a func_breakable
    // with spawnflag 2 when a hundredth of the speed is its health (the player takes a quarter of
    // that, `hurt`). [Bin] the physics hurt a glass prop by the speed `into` it. True
    // when it is out of the way now.
    bool run_into(int model, float speed, float into, float* hurt);
    // [SDK] a func_breakable with spawnflag 4 breaks under a player who stands on it, "PressureDelay"
    // later.
    void stand_on(int model);
    // [Bin] CInferno, five times a second: whatever breaks and comes within `reach` of one of the
    // `n` burning points takes `amount` of fire damage. Returns how many broke.
    int burn(const float (*points)[3], int n, float reach, const float mins[3], const float maxs[3], float amount);
    // The app looks after this one's health itself (a gas can or tank, app/pickups.h).
    void not_breakable(int e);
    // [Bin] the game rules' radius damage (server.dll 0x1023d490): what breaks and has its middle
    // within `radius` of `at`, a clear line between, takes `amount` less the distance's share of it.
    // Returns how many broke.
    // v0.66.0 `type`: every grenade's has DMG_BLAST_SURFACE too, a fuel barrel's does not.
    // `spare`: not this entity (v1.1.0 what an explosive round hit itself).
    int blast(const float at[3], float radius, float amount, uint32_t type = kDmgBlast | kDmgBlastSurface, int spare = -1);
    // The box around entity e where it is now (false: it has no shape).
    bool bounds(int e, float lo[3], float hi[3]) const { return e >= 0 && static_cast<size_t>(e) < ents_.size() && world_box(ents_[static_cast<size_t>(e)], lo, hi); }
    void door_sound(int e, const char* key);  // v0.62.8 [Data] one of its door_options sounds ("_snd_open", ...)
    int door_stage(int e) const { return ents_[static_cast<size_t>(e)].stage; }  // v0.62.8 damaged this far (0 whole)
    bool glowing(int e) const;               // by its own state, or lit up by the button USE would press
    // v0.66.0 [Bin] CPropHealthCabinet (server.dll 0x102c1740): shut until a survivor uses it, then
    // open for good. What is in it: Pickups::fill_cabinet.
    std::vector<int> cabinets() const;
    // v1.0.6 [Bin] 0x102c18fb: in the saferoom a chapter begins in it stands open, without a sound, and what was in it is
    // what the last chapter left (handover.h).
    void cabinet_used(int e);
    bool cabinet_open(int e) const { return e >= 0 && static_cast<size_t>(e) < ents_.size() && ents_[static_cast<size_t>(e)].opened; }
    int model_of(int e) const { return e >= 0 && static_cast<size_t>(e) < ents_.size() ? ents_[static_cast<size_t>(e)].model : -1; }  // v0.63.0 its brush model, -1 none
    float door_angle(int e) const;           // rotating doors: degrees from closed
    const char* classname(int e, char* buf, int size) const;
    std::string value(int e, const char* k) const;  // a key's value ("" if none)
    const char* targetname(int e, char* buf, int size) const;
    bool is_class(int e, const char* cls) const;
    // v0.62.8 whether an open saferoom door stands within `range` of `p`.
    bool open_checkpoint_door_near(const float p[3], float range) const;
    // v1.0.6 the brush model of the nearest shut prop_door* whose origin is within `range`; -1 none.
    int shut_door_near(const float p[3], float range) const;
    // v0.65.0 the nearest open saferoom door within `range` of `p` and where it stands, or -1.
    int open_checkpoint_door(const float p[3], float range, float at[3]) const;
    // v0.65.0 a prop door whose doorway lies in this rectangle, at about the height `z` (a nav area:
    // [Bin] the area's own door), or -1; and whether a door stands fully open.
    int door_in(float x0, float y0, float x1, float y1, float z) const;
    bool door_open(int e) const;
    // Where the entity is now: its brush or hull model's centre, else its moved origin.
    void position(int e, float out[3]) const;
    // v0.67.0 [SDK] GetAbsOrigin: the point its brush model turns about, wherever its brushes lie.
    void own_origin(int e, float out[3]) const;
    // Whether the world (or another model) hides the entity's position from this point.
    bool in_sight(const float from[3], int e) const;
    uint32_t count() const { return static_cast<uint32_t>(ents_.size()); }
    // v0.63.3 tests: every entity's transform, model and prop state worked out each tick (as
    // before), instead of only those of the entities that changed.
    void set_reference_offsets(bool on) { offsets_reference_ = on; }
    // v0.63.3 how far an entity's origin has moved (parents included).
    const float* moved_by(int e) const { return ents_[static_cast<size_t>(e)].world; }
    // v0.63.3 entities brought up to date in the last tick, and whether every one was.
    uint32_t offsets_done() const { return offsets_done_; }
    bool offsets_all_each_tick() const { return offsets_always_ || offsets_loop_ || offsets_reference_; }
    // Task 19: breakable entity props (prop_data health > 0, e.g. the hotel's window glass).
    // The nearest live one the segment a->b passes through (its turned model bounds), with the
    // fraction along the segment; -1 if none.
    int trace_breakable(const float a[3], const float b[3], float* frac) const;
    // Break pieces moving or shown now (for the overlay).
    uint32_t pieces_shown() const;
    // Damage to a breakable prop entity; at 0 health it breaks ([SDK] killed, OnBreak fired).
    // Returns true if it broke.
    // v0.62.8 `type`: the damage's DMG_ bits ([SDK] shareddefs.h), which a "damagefilter" looks at;
    // damage under its "minhealthdmg" does nothing. kDmgAny passes every filter (the network's,
    // filtered where it was done).
    static constexpr uint32_t kDmgCrush = 1u << 0, kDmgBullet = 1u << 1, kDmgSlash = 1u << 2, kDmgBurn = 1u << 3, kDmgBlast = 1u << 6, kDmgBlastSurface = 1u << 27,
                              kDmgClub = 1u << 7, kDmgMelee = 1u << 21, kDmgBuckshot = 1u << 29, kDmgAny = ~0u;
    // v0.66.0 kDmgBarrel: a fuel barrel's blast. `from`: where who shot it stands, if a survivor did.
    static constexpr uint32_t kDmgBarrel = 1u << 31;
    bool damage(int e, float amount, uint32_t type = 0, const float* from = nullptr);
    bool damage_by_tank(int e, float amount, uint32_t type, const float* from);  // v1.0.6 its rock (obst::Only)
    // v0.66.0 whose damage it is from here on (an activator; -1 nobody's): the player's unless told.
    void set_attacker(int who) { attacker_ = who; }
    // v0.66.0 [Bin] CFuelBarrelProp (server.dll 0x102c00b0): only bullets, blasts and fire hurt it, and no
    // other barrel's blast; a survivor's buckshot from 600 units away less and less, nothing from 1000;
    // bullets from 1000 to 1800. `from`: where the shooter stands.
    static float barrel_share(uint32_t type, float distance);
    // Fuel barrels that blew up since the last call: the middle of each.
    struct Blown {
        int entity;
        float at[3];
        int by;  // who did it (an activator)
    };
    std::vector<Blown>& blown() { return blown_; }
    // The pieces of them in the air, by number; false when there is no such piece.
    bool flying_piece(int i, bool* up, float pos[3]) const;
    std::vector<ShakeCommand>& shake_commands() { return shake_cmds_; }
    // v0.62.8 [Bin] prop_car_alarm. Gunfire within 350 units makes an armed car chirp; a survivor's
    // shot or melee hit (the car or its prop_car_glass), or a player standing on it, sets its alarm
    // off: 15 s, a panic event, and only once. Every output on the way is the map's.
    void note_gunfire(const float at[3]);
    // v0.65.0 a car whose alarm can still go off within `range` of `eye` and within cosine `cone` of
    // `fwd`: where it is, false if none (the bots do not shoot that way).
    bool alarm_car_ahead(const float eye[3], const float fwd[3], float range, float cone, float at[3]) const;
    // v0.62.8 the map's mounted guns (game/mounted_gun.h), by entity.
    std::vector<int> mounted_guns() const;
    // The bodies' triggers: melee reach to a car (the swing's line a..b). True if one was hit.
    bool melee_car(const float a[3], const float b[3]);
    // v0.62.8 [Bin] logic_director_query's HowAngry asks how well the team does: the health of the
    // survivors on their feet, summed.
    void set_team_health(float sum) { team_health_ = sum; }
    // v0.62.8 the boxes of the func_nav_blockers that are shut, 8 floats each: v0.66.0 "teamToBlock" (-1 everybody,
    // 2 the survivors, 3 the infected), v0.67.0 "affectsFlow" (1: the way to the map's end does not lead through it
    // either). True if they changed since the last call. They all start open.
    bool take_nav_blockers(std::vector<float>* boxes);
    // v0.66.0 [Bin] func_nav_attribute_region (server.dll 0x102e6e40): the nav areas reaching into
    // brush model `model` get these spawn and mesh attributes (navmesh.h), or lose them. Every one is
    // applied as the map starts, and again on its ApplyNavAttributes. False: none since the last call.
    struct NavRegion {
        int model;
        float mins[3], maxs[3];
        uint32_t spawn, mesh;
        bool remove;
    };
    bool take_nav_regions(std::vector<NavRegion>* out);
    // v0.66.0 [Bin] the info_zombie_borders that are on (their Enable and Disable): origin and the way
    // they face, 6 floats each; infected do not come from behind one. True if they changed since the
    // last call.
    bool take_zombie_borders(std::vector<float>* out);
    // v0.66.0 the map's info_survivor_rescues.
    struct RescueSpot {
        int entity;
        float pos[3], yaw;
    };
    void rescue_spots(std::vector<RescueSpot>* out) const;
    // v0.66.0 the first prop door that reaches into this box as the map has it, shut; -1 none.
    int prop_door(const float lo[3], const float hi[3]) const;
    // v1.0.6 the doors of the rescue closets (game/rescue.h; [Bin] server.dll 0x101a2410, 0x101aaf10). Nothing can hurt one
    // until somebody opens it or a finale starts; from then on it is a door like any other. Who opened one is told once.
    enum class Leaf : uint8_t { Gone, Shut, Open };  // Open: anything but shut and still
    Leaf leaf(int door) const;
    void set_rescue_door(int door);
    void end_rescue_doors();
    struct RescueOpened {
        int door, who;  // who: as the activators
    };
    std::vector<RescueOpened>& rescue_opened() { return rescue_opened_; }  // the app empties it
    void shut_door(int door);  // the input Close
    // v0.66.0 the middles of the level changes that lead out of the map (3 floats each).
    void level_changes(std::vector<float>* middles) const;
    // The next live entity of a class after `after`; -1 none.
    int find_class(const char* cls, int after = -1) const;
    // Task 19. [Bin] the shove's hit handler damages what it reaches that is not a player
    // (z_gun_damage, DMG_CLUB): breakable props whose bounds come within `range` of `eye` inside
    // the cone of `fwd`. Returns how many broke.
    int damage_breakables_near(const float eye[3], const float fwd[3], float range, float cone_cos, float amount, uint32_t type);
    // The entity owning brush model m (coll::Trace::model), or -1.
    int model_entity(int m) const { return m >= 0 && static_cast<size_t>(m) < model_entity_.size() ? model_entity_[static_cast<size_t>(m)] : -1; }
    // What +use would act on from here, within `reach` (v0.63.0: the hints also ask for what is
    // looked at farther off); -1 nothing.
    int find_use_target(const PlayerView& pv, float reach = 96.f) const;
    // v0.66.0 what is usable now, for use::Search (doors, buttons, cabinets, the finale's radio); with
    // `about`: what may come within `within` units of it.
    void list_usable(std::vector<use::Thing>* out, const float* about = nullptr, float within = 0) const;
    // v1.1.0 the map's buttons, and what starts its finale, that USE does something with now: where each one's middle is.
    struct Press {
        int entity = -1;
        float at[3] = {0, 0, 0};
        bool timed = false;  // USE is held down on it
    };
    void list_presses(std::vector<Press>* out) const;
    // v0.66.0 the box of entity e's model (or volume) as a thing, false if it has none.
    bool thing(int e, use::Thing* out) const;
    // v0.66.0 the one thing outlined for being looked at (-1 none), 0xBBGGRR; its own glow goes before it.
    // For a button that is the prop it names ("glow"). [Bin] client.dll 0x1006a720.
    void look_at(int e, uint32_t colour);
    // v0.66.0 [Bin] what TurnGlowsOn / TurnGlowsOff and "glowstate" make of a weapon_scavenge_item_spawn's can.
    bool spawn_glows(int e) const { return e >= 0 && static_cast<size_t>(e) < ents_.size() && ents_[static_cast<size_t>(e)].glow_type == 3; }
    // Game events raised since the last call (info_game_event_proxy, player_use).
    std::vector<GameEvent>& events() { return events_; }
    // info_particle_system starts and stops since the last call.
    std::vector<ParticleCommand>& particle_commands() { return particle_cmds_; }
    // ambient_generic plays and stops since the last call.
    std::vector<SoundCommand>& sound_commands() { return sound_cmds_; }
    // v0.66.0 where the sound entity `e` started is now. False: it does not move ([SDK] an
    // ambient_generic sounds from its "SourceEntityName", which the client follows if it knows of it).
    bool sound_place(int e, float out[3]) const;
    // v0.66.0 the map's scenes. The app tells what a scene file holds (false: it does not know, the
    // sounds were converted before 0.66.0) and where a survivor is: its id by its talker name, -1 not
    // there; `alive`: not dead.
    std::function<bool(const std::string& file, mapscene::Info* out)> scene_info;
    std::function<int(const char* survivor, bool* alive)> survivor;
    // v0.66.0 the place of the attachment `name` of the animated prop `prop` (app/prop_anims.h): its origin and
    // axes (forward, left, up). False: it has none, or the app does not animate that prop.
    std::function<bool(int prop, const char* name, float pos[3], float axis[3][3])> attachment;
    std::vector<SceneCommand>& scene_commands() { return scene_cmds_; }
    int scene_actor(int scene, const std::string& name);  // who plays that part; -1 nobody
    std::vector<WorldCommand>& world_commands() { return world_cmds_; }
    // One that a commentary_zombie_spawner brought in has died.
    void zombie_died(int spawner) { fire(spawner, "OnSpawnedZombieDeath", -1); }
    // v0.66.0 [Bin] func_button_timed: what `who` holds USE on (-1 nothing) and how far it is, 0 to 1.
    int held_button(int who, float* done = nullptr) const;
    // The progress bar's two texts for it ("use_string", "use_sub_string").
    void button_texts(int e, std::string* title, std::string* line) const;
    // info_director / trigger_finale requests since the last call.
    std::vector<DirectorCommand>& director_commands() { return director_cmds_; }
    std::vector<TalkCommand>& talk_commands() { return talk_cmds_; }
    // v0.66.0 inputs of the map to whoever set it off ("!activator"): the survivor, a teammate, an infected.
    struct ActorCommand {
        int who;
        std::string input, param;
    };
    std::vector<ActorCommand>& actor_commands() { return actor_cmds_; }
    std::vector<SurvivorCommand>& survivor_commands() { return survivor_cmds_; }  // v0.57.1
    // v0.67.0 [Bin] game_scavenge_progress_display and the gas cans poured: the counter on the screen is shown while
    // it is on; the goal is its "max" until SetTotalItems; the director's OnTeamScored counts a can.
    struct Scavenge {
        bool on = false;
        int goal = 0, score = 0;
        int to_win() const { return goal > score ? goal - score : 0; }
    };
    const Scavenge& scavenge() const { return scavenge_; }
    std::vector<ScriptCommand>& script_commands() { return script_cmds_; }
    std::vector<AnimCommand>& anim_commands() { return anim_cmds_; }
    std::vector<ViewCommand>& view_commands() { return view_cmds_; }
    // v0.43: animated props. prop_dynamic entities with a "DefaultAnim" or named by a
    // SetAnimation / SetDefaultAnimation output (template ones included).
    std::vector<int> animated_props() const;
    // v0.67.0 its collision hangs on a bone (bone_follower.h): how far that has taken it, in spawn space; null: it has none.
    void set_follower(int e, const float* xf);
    // While the app draws an entity skinned, its baked prop instances are hidden.
    void set_anim_drawn(int e, bool on);
    uint32_t paint(int e) const;             // v0.66.4 its render colour, as PropState::paint; 0 white
    bool drawn(int e) const;                 // spawned, not killed, not disabled
    const Xf& transform(int e) const;        // spawn space -> where it is now
    bool rope_cut(int e) const { return e >= 0 && static_cast<size_t>(e) < ents_.size() && ents_[static_cast<size_t>(e)].cut; }  // v1.1.0
    void animation_done(int e);              // [SDK] fires OnAnimationDone
    // v0.44: a carried prop (prop_physics with a carryable model) was picked up: removed, with
    // its baked instances and collision.
    void kill_entity(int e);
    // v0.44: fires output `output` of entity e with the survivor as activator (point_prop_use_target's
    // OnUseStarted / OnUseFinished / OnUseCancelled).
    void fire_output(int e, const char* output);
    // v0.62.9 a func_elevator's box and its floors' heights (top, bottom, info_elevator_floor),
    // for the nav mesh (NavMesh::set_lifts).
    bool lift(int e, float mn[3], float mx[3], std::vector<float>* floors) const;
    // v0.66.0 whether it hangs on something it was given to at run time (SetParent, SetParentAttachment).
    bool hangs(int e) const { return e >= 0 && static_cast<size_t>(e) < ents_.size() && ents_[static_cast<size_t>(e)].hang >= 0; }
    // ... or belongs to something that may take it along: its place is `placement` from now on.
    bool rides(int e) const { return hangs(e) || (e >= 0 && static_cast<size_t>(e) < ents_.size() && ents_[static_cast<size_t>(e)].parent >= 0); }
    // v1.1.0 [SDK] CRagdollMagnet: the force of the nearest phys_ragdollmagnet that reaches `mid`; false: none does.
    bool ragdoll_magnet(const float mid[3], float force[3]) const;
    // v1.1.0 what it moves with, if anything: a parent of the map's or one given at run time. -1: nothing, it is on its own.
    int carrier(int e) const {
        const Entity& en = ents_[static_cast<size_t>(e)];
        return en.hang >= 0 ? hangs_[static_cast<size_t>(en.hang)].on : en.parent;
    }
    // v0.66.0 what the map's outputs pass on to an input of this name, each value once.
    void asked_of(const char* input, std::vector<std::string>* params) const;
    // Its origin and its axes (forward, left, up) as it stands now.
    void placement(int e, float pos[3], float axis[3][3]) const;
    // v0.62.9 the entity the SetParent input gave `e` (-1 none).
    int given_parent(int e) const { return e >= 0 && static_cast<size_t>(e) < ents_.size() ? ents_[static_cast<size_t>(e)].new_parent : -1; }
    // Fires an output of every info_director (OnPanicEventFinished, ...).
    void fire_director(const char* output, const char* value = nullptr);
    void fire_gamemode(const char* output);  // v1.1.0 every info_gamemode's
    // Fires an output of the finale that has started (FinaleEscapeStarted, FinaleWon, ...).
    void fire_finale(const char* output);
    // v0.61.0 multiplayer. The host records each input it delivers to a map entity, and the
    // door, button and breakable changes made outside inputs ("_open", "_openback", "_close",
    // "_move", "_press", "_damage"); a client follows: its own outputs, timers, uses and
    // chapter ends do nothing, and it applies the host's records instead.
    struct NetRecord {
        int entity = 0;
        std::string input, param;
    };
    void set_record(bool on) { record_ = on; }
    std::vector<NetRecord>& recorded() { return recorded_; }
    void set_follower(bool on) { follower_ = on; }
    bool follower() const { return follower_; }
    // A follower's +use target, for the host (-1 none); taken once.
    int take_follower_use() { const int e = follower_use_; follower_use_ = -1; return e; }
    // A host's record, applied (false: no such entity, or an input it does not know).
    bool apply_net(int e, const char* input, const char* param);
    // The host: someone else's +use of e from `feet` (a client's player), as the player's own.
    // v0.66.0 `who`: that survivor (mate_entity), the activator.
    bool use_entity(int e, const float feet[3], int who = kPlayerEntity);
    int entity_count() const { return static_cast<int>(ents_.size()); }
    // v0.62.0 a follower's damage to its map entities and the outputs the app fires (pours,
    // a gas can's score) go to the host instead; taken once a frame.
    struct NetDamage {
        int entity;
        float amount;
    };
    struct NetOutput {
        int entity;
        std::string output;
    };
    std::vector<NetDamage>& follower_damage() { return follower_damage_; }
    std::vector<NetOutput>& follower_outputs() { return follower_outputs_; }
    // An entity's keys, in order (the classname included), for the host to send a run-time spawn.
    void keys_of(int e, std::vector<std::pair<std::string, std::string>>* out) const;
    // The end of the chapter: the map an info_changelevel names, once the player stands in its
    // volume with the saferoom door beside it closed; "" otherwise. Reported once.
    std::string take_level_change() { std::string m; m.swap(level_change_); return m; }
    // v1.0.6 (handover.h) the landmark the level change to `map` names ("": none), and where one stands.
    // v1.0.6 (mutation.h) `gnome`: no chapter ends and no rescue leaves unless a survivor there has the gnome in the hands;
    // `first`: the rescue leaves with the first one in it. `at`: the middle of the nav area where it is boarded (null: none).
    // Call once a round, before the first update().
    void set_rescue(bool gnome, bool first, const float* at);
    bool take_gnome_wanted() { const bool w = gnome_wanted_; gnome_wanted_ = false; return w; }  // a chapter would have ended
    std::string landmark_to(const char* map) const;
    bool landmark(const char* name, float out[3]) const;

private:
    enum class Cls : uint8_t {
        Other, LogicAuto, LogicRelay, LogicTimer, LogicCase, VersusRandom, MathCounter, DirectorQuery, PointTemplate,
        Button, MoveLinear, Door, Elevator, Brush, WallToggle, Illusionary, Breakable, PropDoor, DoorRotating, EventProxy, InstructorHint,
        TriggerOnce, TriggerMultiple, TriggerHurt, TriggerPush, PropDynamic, FilterTeam, ParticleSystem,
        AmbientGeneric, AmbientMusic, ChangeLevel, InfoDirector, TriggerFinale,
        InfoGamemode, InfoZombieSpawn,  // v0.51.3
        AreaPortalWindow, LogicCompare, LogicBranch, BranchListener, MathRemap, NavBlocker,  // v0.62.8
        CarAlarm, CarGlass, MountedGun,  // v0.62.8
        PropWall,  // v0.65.0 prop_wall_breakable: a door's damage, stages and data, and never opens
        Cabinet,   // v0.66.0 prop_health_cabinet
        FuelBarrel, Shake,  // v0.66.0 prop_fuel_barrel, env_shake
        NavRegion,          // v0.66.0 func_nav_attribute_region
        ZombieBorder,       // v0.66.0 info_zombie_border
        Train, PathTrack, Rotating,  // v0.66.0 func_tracktrain, path_track, func_rotating
        // v0.66.0 entities_small.cpp
        Scene, ButtonTimed, PropPhysics, TriggerLook, TriggerEscape, TriggerLaser, TriggerMove, Extinguisher,
        PointHurt, Explosion, PhysExplosion, PhysImpact, RockLauncher, ZombieMaker, EntityMaker, EventMaker, Filter, Blocker, Plat,
        Light, Sprite, Spotlight, ToneMap,  // v0.66.4 entities_lamps.cpp
    };
    struct KV {
        Str key, value;
    };
    struct Output {
        Str name, target, input, param;
        float delay = 0;
        int times = -1;  // -1 = always
        int owner = 0;
    };
    struct Event {
        float time;
        uint32_t seq;
        int only = -1;   // deliver to this entity only (when posted to an entity, not a name)
        Str target, input;
        std::string param;
        int activator, caller;
    };
    struct Entity {
        Cls cls = Cls::Other;
        Str classname, targetname, parentname;
        uint32_t first_key = 0, key_count = 0;
        float origin[3] = {0, 0, 0};
        int parent = -1;
        int new_parent = -1;             // v0.62.9 by the SetParent input (its attachments only)
        bool cut = false;                // v1.1.0 a rope that got "Break"
        Str detect;                      // v0.62.9 trigger_active_weapon_detect "weaponclassname"
        int model = -1;                  // brush model index
        uint32_t first_prop = 0, prop_count = 0;  // into prop_owner_ order
        uint32_t spawnflags = 0;
        bool spawned = true, killed = false;
        bool enabled = true;             // Enable/Disable, TurnOn/TurnOff
        bool locked = false;
        bool visible = true;             // drawn (when spawned)
        bool solid = true;
        bool touching = false;           // trigger: somebody it is for is inside
        // Movement: own offset from the spawn origin (before the parent's).
        float pos[3] = {0, 0, 0};
        float world[3] = {0, 0, 0};      // how far the origin has moved (parents included)
        Xf xf;                           // spawn -> now (parents included)
        // Rotating doors: angle (degrees) about axis through the origin.
        float axis[3] = {0, 0, 1};
        float angle = 0, target_angle = 0, distance = 90, return_delay = -1;
        int opendir = 0;
        bool glow = false;
        // v0.62.8 [Data] "glowstate": 1 on use, 2 on look at (both within "glowrange", 0 = any
        // distance, and in sight), 3 constant (also StartGlowing). `glow` is whether it shows now.
        int glow_type = 0;
        float glow_range = 0, glow_min = 0;  // v0.66.0 [Bin] not nearer than "glowrangemin" either
        uint32_t glow_rgb = 0;               // v0.66.0 "glowcolor", 0 none
        int lights = -1;                     // v0.66.0 a button's "glow": what is outlined when one looks at the button
        uint32_t looked = 0;                 // v0.66.0 the colour it is outlined in for being looked at (look_at)
        bool plain = false;                  // v0.66.0 a door that never is
        uint8_t button = 0;                  // v0.66.0 [SDK] a button: 0 out, 1 going in, 2 in, 3 coming out
        int presser = -1;                    // who pressed it last
        float locked_next = 0;               // when it says again that it is locked
        bool has_children = false;           // v0.66.0 something has it for a parent, or was given to it
        int hang = -1;                       // v0.66.0 what it was given to at run time (hangs_)
        int body = -1;                       // v1.1.0 the physics moved it: where to (bodies_)
        int rest = -1;                       // v0.66.4 its parent came to rest away from its place (rests_)
        int box = -1;                        // v0.66.0 its volume, if it is a box and no brush model (boxes_)
        int lamp = -1;                       // v0.66.4 a light's style, or which of glows_ it is
        bool render_none = false;        // rendermode 10: not drawn (a glow can still show)
        bool anim_drawn = false;         // v0.43: drawn skinned by the app; baked instances hidden
        uint32_t paint = 0;              // v0.66.4 PropState::paint
        bool opened = false;             // v0.66.0 a health cabinet
        // Linear movers (movelinear, door): offset = pos1 + (pos2 - pos1) * frac.
        float pos1[3] = {0, 0, 0}, pos2[3] = {0, 0, 0};
        float frac = 0, target_frac = 0, speed = 0, travel = 0;
        bool moving = false;
        bool force_closed = false;       // doors: "forceclosed"
        // v0.67.0 doors that somebody holds up: who (kNoBody: nobody), when a prop door turns back, how often it tried
        // to shut, and whether it now shuts through everybody (not solid until it has got there).
        int held_by = kNoBody;
        float retry_at = 0;
        int close_tries = 0;
        bool forcing = false;
        // Elevator.
        float top_z = 0, bottom_z = 0, accel = 0, vel = 0, dest_z = 0, start_at = 0;
        float from_z = 0, from_vel = 0, there_at = -1.f;  // v0.67.0 where a lift set out from, how fast it was, when it got there
        int floor = -1;                                   // the info_elevator_floor it goes to
        bool has_top = false, has_bottom = false;
        // Logic and timers.
        float wait = 0, next_time = 0, value = 0, minv = 0, maxv = 0;
        bool hit_min = false, hit_max = false;
        // v0.62.8 prop_car_alarm: gone off (once); chirping; when a chirp starts, when it or the
        // alarm ends, and when it may chirp again (0: no such time).
        bool alarmed = false, chirping = false;
        float chirp_at = 0, chirp_end = 0, chirp_next = 0, alarm_end = 0;
        float t_lo = 0, t_hi = 0;        // logic_timer random bounds
        // Trigger damage / push.
        float damage = 0, damage_cap = 0, push[3] = {0, 0, 0};
        float damage_first = 0, damage_until = 0;  // v0.66.0 "damagemodel" 1: what it starts from, and when again
        bool doubles = false;
        uint32_t damage_type = 0;
        int filter = -1;
        int damage_filter = -1;          // v0.62.8 "damagefilter" / SetDamageFilter
        // v0.62.8 a door: its damaged models (door_stages_), which one it is now (0 whole).
        uint32_t first_stage = 0, stage_count = 0;
        int stage = 0;
        bool unbreakable = false;
        bool rescue = false;                   // v1.0.6 a rescue closet's door that nobody has opened yet
        obst::Only only = obst::Only::Anyone;  // v1.0.6 who can do it any harm
        float max_health = 0;
        float health = 0;                // task 19: breakable props (prop_data health), 0 = not
        // trigger_finale.
        int uses = 0;
        bool finale_started = false;
        // v0.62.8 func_areaportalwindow: its fade, and the model it draws (its target's;
        // -2 = not looked up yet, -1 = none) and its background model.
        float fade_start = 0, fade_end = 0, fade_limit = 0;
        int window_model = -2, window_background = -1;
    };

    Str key(int e, const char* k) const;
    float keyf(int e, const char* k, float def) const;
    int keyi(int e, const char* k, int def) const;
    Str own(const std::string& s);
    void say(const char* fmt, ...) const;

    void match(const Str& target, int activator, int caller, std::vector<int>& out) const;
    void fire(int e, const char* output, int activator, const char* value = nullptr);
    void deliver(int e, const Event& ev);
    bool input(int e, const Str& in, const char* param, int activator, int caller);
    void add_output(int e, const char* spec);
    void car_alarm(int e, int activator);
    void update_cars(const PlayerView& pv);
    std::vector<int> cars_;                  // v0.62.8 prop_car_alarm entities
    bool on_car_ = false;                    // the player stood on one last tick
    void ignored(int e, const Str& in);
    void particles(int e, ParticleCommand::Kind kind);
    void sound(int e, SoundCommand::Kind kind, float fade = 0);
    void emit(int e, const std::string& name);  // a script on entity e (movers, buttons)
    void move_sound(int e, bool start);
    void send_lift(int e, float z);  // v0.67.0 its origin to that height

    void start_move(int e, float to_frac);
    void take_along(int car, float by, const PlayerView& pv, Effects* fx);  // v1.0.6
    void step_movers(float dt, const PlayerView& pv, Effects* fx);
    // v0.67.0 A door about to move to (angle, frac): whoever is in the way goes along with it, or holds it up (true: it
    // does not move this time; what it does about it is done here).
    static constexpr int kNoBody = INT32_MIN;  // (no activator's number: the player's is -2)
    bool door_blocked(int e, float angle, float frac, const PlayerView& pv, Effects* fx);
    void turn_back(int e);
    void close_door(int e, int activator);
    bool swing_clear(int e, bool forward, const float opener[3]) const;
    std::vector<std::pair<int, std::vector<int>>> door_parts_;  // a door and every solid thing that hangs on it
    std::vector<int> only_part_;
    const std::vector<int>& door_parts(int e);
    struct Hull {
        float lo[3], hi[3], feet[3];
    };
    std::vector<Hull> about_;  // the survivors and infected, as of this update
    // v0.66.0 the trains (track_train.h) and what turns on the spot (rotating.h): the rules, and every
    // brush model that hangs on them.
    struct Ride {
        int entity;
        track::Train run;
        std::vector<int> parts;
    };
    struct Turn {
        int entity;
        spin::Rotator run;
        std::vector<int> parts;
        float starts_at = 0;  // 0: when the map says
        float hurts = 0;      // "dmg": who holds it up
    };
    struct TrackEvents;
    track::Path path_;
    std::vector<Ride> rides_;
    std::vector<Turn> turns_;
    void set_up_rides();
    void step_rides(float dt, const PlayerView& pv, Effects* fx);
    void step_turns(float dt, const PlayerView& pv, Effects* fx);
    bool train_input(int e, const Str& in, const char* param);
    bool turn_input(int e, const Str& in, const char* param);
    void turn_sound(const Turn& t, bool was_turning);
    bool clear_way(int mover, const std::vector<int>& parts, const Xf& by, const float* turned, bool unblockable, float hurt, float crush,
                   const PlayerView& pv, Effects* fx, int* holds = nullptr);
    void hurt_and_push(int e, const std::vector<int>& in, const PlayerView& pv, Effects* fx);
    void hurt_one(int e, int who, const PlayerView& pv, Effects* fx);  // v0.66.0
    Xf local_xf(const Entity& en) const;
    void update_world_offsets();
    // v0.63.3 [SDK] as the engine's EFL_DIRTY_ABSTRANSFORM: an entity's transform, its brush
    // models' and its props' states are worked out again only after something changed it (its
    // movement, an input, a kill, damage, a glow); `changed` marks it, its children follow.
    // A few entities a tick are checked against the full sum; a miss turns this off for the map.
    void changed(int e);
    ModelState want_model(size_t m) const;
    void set_model_state(size_t m);
    void set_prop_states(const Entity& en);
    void note_prop(size_t i);  // v0.63.4 props_[i] changed: its bits
    bool offsets_right(size_t e) const;
    std::vector<uint8_t> changed_flag_;
    std::vector<int> changed_list_;
    struct Follower { int model; bool none; Xf xf; };
    std::vector<Follower> followers_;         // v0.67.0 set_follower
    std::vector<uint32_t> ent_models_first_;  // entity -> its range in ent_models_ (size + 1)
    std::vector<int> ent_models_;             // the brush models whose state an entity decides
    bool offsets_full_ = true;       // the next tick does every entity
    bool offsets_always_ = false;    // a check failed: every entity, every tick, on this map
    bool offsets_loop_ = false;      // a parent loop: every entity, every tick (order decides)
    bool offsets_reference_ = false;
    uint32_t offsets_done_ = 0, offsets_check_at_ = 0;
    // v0.62.8 the physics props that are awake fall onto what is under them when they spawn.
    // [SDK] props.cpp: all but SF_PHYSPROP_START_ASLEEP (1) and SF_PHYSPROP_MOTIONDISABLED (8);
    // one with a parent or held by a constraint (attach1 / attach2) stays. [Ours] no rigid-body
    // physics: straight down, turned as the map has it.
    void settle_props();
    bool settle_prop(int e);  // true if it moved
    // v0.66.0 whoever may set off a trigger.
    struct Toucher {
        int id;
        const float *feet, *mins, *maxs;
        uint8_t team, cls;
        bool player, down;
        const char* model;
        const float *eye = nullptr, *fwd = nullptr;
        float health = 0;
        bool adrenaline = false, human = false;
        const char* classname = nullptr;  // v1.0.6 a thing's (Loose)
        bool gnome = false;               // ... in a survivor's hands
    };
    bool passes_filter(int filter, const Toucher& t, int depth = 0) const;
    bool lets_touch(const Entity& en, const Toucher& t) const;
    bool whole_team(const std::vector<int>& inside, int team, bool with_down) const;
    std::vector<Toucher> touchers_;         // this tick's
    std::vector<std::vector<int>> inside_;  // by trigger (triggers_): whose touch it has
    std::vector<int> inside_now_;
    std::unordered_map<int, std::vector<int>> hurt_last_;  // v0.66.0 by trigger_hurt: whom it hurt the last time
    bool passes_damage(int filter, uint32_t type, int depth = 0) const;  // v0.62.8 [SDK] PassesDamageFilter
    void branch_test(int e, int activator);      // logic_branch: OnTrue / OnFalse
    void branch_changed(int e, int activator);   // its listeners
    float team_health_ = 400;
    bool nav_blocks_changed_ = false;
    std::vector<int> nav_regions_;  // v0.66.0 to be applied
public:
    // v1.1.0 [Bin] 0x10118860, 0x10118940 a logic_versus_random picks in the first half as it comes, and in the second
    // the same again in the same order. Kept outside: a half begins with the map's entities as new.
    struct VersusPicks {
        struct Of { int entity = -1; std::vector<uint8_t> picked; size_t at = 0; };
        std::vector<Of> of;
        bool second = false;
        void half(bool is_second) {
            second = is_second;
            if (!second) of.clear();
            for (Of& o : of) o.at = 0;
        }
    };
    void set_versus_picks(VersusPicks* p) { versus_picks_ = p; }
    // v1.1.0 [Bin] 0x103335cc nothing hurts a ghost but a trigger_hurt_ghost: does it stand in one?
    bool hurts_ghost(const float feet[3], const float mins[3], const float maxs[3]) const;

private:
    VersusPicks* versus_picks_ = nullptr;
    struct Shuffle {  // v0.67.0 a logic_case's PickRandomShuffle: the cases it has not picked yet
        int entity = -1;
        uint8_t left[16] = {};
        int n = 0;
        uint8_t last = 0;
    };
    std::vector<Shuffle> shuffles_;
    std::vector<int> borders_;      // v0.66.0 info_zombie_border
    bool borders_changed_ = false;
    std::string map_name_;
    void update_glows(const PlayerView& pv);  // v0.62.8
    std::vector<int> glowers_;                // entities with a glow that comes and goes
    std::vector<int> timers_;                 // v0.63.3 the logic_timers, in entity order
    void touch(float dt, const PlayerView& pv, Effects* fx);
    void check_level_change(const PlayerView& pv, float dt);
    void use(const PlayerView& pv, Effects* fx);
    bool usable(int e) const;
    void press(int e, int activator);
    void button_sound(int e, const char* key);
    void locked_press(int e, int activator);
    void button_goes(int e, bool in, bool by_itself = false);
    void button_there(int e);
    void hit_button(int e, int activator);
    void force_spawn(int e, int activator);
    void open_door(int e, bool toward_forward);
    void open_away(int e, const float from[3], bool by_a_player = true);
    void start_finale(int e, int activator);
    void use_finale(int e, int activator);
    bool has_output(int e, const char* name) const;

    std::vector<Entity> ents_;
    std::vector<KV> keys_;
    std::vector<Output> outputs_;
    std::vector<int> no_ledges_;  // v0.65.0 the triggers that switch hanging from ledges off
    std::deque<std::string> owned_;
    std::vector<int> runtime_spawned_;  // v0.56.1
    void add_outputs(int e);
    std::vector<Event> queue_;
    uint32_t seq_ = 0;
    std::vector<int> order_;          // entities parents first (for world offsets)
    std::vector<int> prop_index_;     // prop instance indices grouped by owning entity
    std::vector<int> triggers_, movers_, usables_;
    std::vector<int> changelevels_;
    std::string level_change_;
    bool blocked_said_ = false;  // v0.50.1: "infected inside" logged once
    float changelevel_think_ = 0;  // v0.60.0: time to the next ChangelevelThink
    bool needs_gnome_ = false, gnome_wanted_ = false, gnome_in_ = false;  // v1.0.6
    int rescue_trigger_ = -1;
    // v0.61.0 multiplayer (see set_record / set_follower).
    void record(int e, const char* input, const std::string& param) {
        if (record_ && e >= 0) recorded_.push_back({e, input, param});
    }
    void use_on(int e, const float feet[3], int activator);
    int opener_ = -1;                          // v1.0.6 who opens a door just now
    std::vector<RescueOpened> rescue_opened_;
    void open_cabinet(int e);  // v0.66.0
    bool record_ = false, follower_ = false, net_applying_ = false;
    std::vector<NetDamage> follower_damage_;
    std::vector<NetOutput> follower_outputs_;
    int follower_use_ = -1;
    std::vector<NetRecord> recorded_;
    std::vector<std::pair<std::string, Str>> net_names_;  // interned input names (capped)
    std::vector<ModelState> models_;
    std::vector<Xf> models_before_;  // v0.50.1: each model's transform at the start of update
    std::vector<PropState> props_;
    std::vector<uint32_t> prop_shown_, prop_moved_, prop_glow_;  // v0.63.4
    uint32_t prop_glows_ = 0;
    std::vector<int> model_entity_;   // brush model -> entity
    std::vector<int> window_of_, window_bg_;  // v0.62.8 brush model -> the areaportal window drawing it (-1)
    const vmapfmt::BrushModel* bm_ = nullptr;
    const vmapfmt::PropInstance* pinst_ = nullptr;
    vmapfmt::VmapView vis_;               // v0.66.6 the map, for its visibility
    float viewer_[3] = {0, 0, 0};         // v0.66.6 where this player's eyes are, if they walk about
    bool viewer_on_ = false;
    coll::World::Near near_;              // v0.66.6 what stands round the piece that moves
    bool viewer_hears(const float at[3]) const;
    const vmapfmt::PropModel* pmodels_ = nullptr;
    std::vector<int> breakables_;
    // v0.65.0 the squared distance from `p` to part `part` of an entity's box, the nearest point of it and `p`, both in
    // the entity's own placing; and what an entity multiplies each kind of damage by.
    float box_near(const Entity& en, uint32_t part, const float p[3], float near[3], float local[3]) const;
    bool world_box(const Entity& en, float lo[3], float hi[3]) const;
    void scales(int e, float k[4]) const;
    // v11 glass shatter: the pieces breakable props break into ([Data] .phy "break" blocks via
    // vmapfmt::PropBreak), each a hidden prop instance that is shown and moved after the break.
    struct BreakPiece {
        uint32_t inst = 0, parent = 0;   // prop instances
        float fade_time = 20, burst = 100, elasticity = 0.25f, friction = 0.8f;
        bool motion_disabled = false;
        uint8_t fuel = 0;                // v0.66.0 a fuel barrel's: 1 its base, 2 one that flies up
        const char* sound = "";          // the parent's break sound (into the .vmap)
        bool active = false, resting = false;
        bool body = false;               // v1.1.0 the physics has it
        float age = 0, alpha = 1, still = 0;
        float cm[3] = {0, 0, 0};         // model-space centre of its bounds
        float ext[3] = {0, 0, 0};        // model-space half extents
        float inv_i[3] = {0, 0, 0};      // inverse inertia per unit mass, model axes (a box)
        float pos[3] = {0, 0, 0};        // world centre
        float q[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};  // world rotation of model space (rows)
        float vel[3] = {0, 0, 0}, w[3] = {0, 0, 0};  // linear and angular (world) velocity
    };
    std::vector<BreakPiece> pieces_;
    std::vector<Xf> bodies_;               // v1.1.0 Entity::body
    std::vector<Blown> blown_;             // v0.66.0
    std::vector<ShakeCommand> shake_cmds_;  // v0.66.0
    void break_pieces(int e);
    // v0.62.8 a door's damaged models ([Data] its "damageN"): which one it is now is Entity::stage.
    struct DoorStage {
        int door = -1;
        uint32_t inst = 0;     // prop instance
        int model = -1;        // its hulls (a brush model), -1 none
        float bullets = 1, club = 1.25f, blast = 1.5f;  // its prop_data's damage scales
    };
    std::vector<DoorStage> door_stages_;  // by door, in order
    std::vector<int> model_stage_;        // per brush model: the door stage it is for (0 none)
    void door_damaged(int e);
    void step_pieces(float dt);
    void piece_state(const BreakPiece& p);
    // ---- entities_lamps.cpp (v0.66.4) ----
    void reset_lamps();
    void set_up_lamp(int e);
    void lamp_spawned(int e);
    bool lamp_input(int e, const Str& in, const char* param);
    void step_lamps();
    void set_style(int style, const std::string& pattern);
    std::string style_text_[lightstyle::kStyles];
    float style_now_[lightstyle::kStyles] = {};
    struct Fade {
        int entity;
        char at, to;
        float next;
    };
    std::vector<Fade> fades_;
    std::vector<Glow> glows_;
    autoexp::Rule tone_;
    // ---- entities_small.cpp (v0.66.0) ----
    void set_up_small(int e);
    bool small_input(int e, const Str& in, const char* param, int activator);
    void step_small(float dt);
    void removed(int e, int depth = 0);       // it is gone, and what hangs on it
    void hurt_around(int e, int activator);
    // The scenes that play.
    struct Scene {
        int entity;
        mapscene::Run run;
    };
    std::vector<Scene> scenes_;
    bool scene_input(int e, const Str& in, int activator);
    void start_scene(int e, int activator);
    void stop_scene(int e, const char* output);
    // USE held on a timed button.
    struct Hold {
        int entity, who;
        float since;
        bool seen;  // a player of another Vita: they said so once
    };
    std::vector<Hold> holds_;
    void start_hold(int e, int who);
    void end_hold(size_t i, bool done);
    void step_holds(const PlayerView& pv);
    // [Bin] the update's own classes ("script_trigger_multiple" and its like): a box, `half` to each side
    // of the origin, turned by "angles".
    struct Box {
        float half[3], axes[9];  // rows: the box's own axes in the world
    };
    std::vector<Box> boxes_;
    void set_up_box(int e);
    void volume_bounds(const Entity& en, float lo[3], float hi[3]) const;
    bool in_volume(const Entity& en, const float feet[3], const float mins[3], const float maxs[3]) const;
    bool ray_in_volume(const Entity& en, const float a[3], const float b[3], float* frac) const;  // boxes only
    bool within_reach(const Entity& en, const float p[3], float range) const;  // its box, by the sphere around it
    int looked_ = -1;                         // v0.66.0 look_at
    void look_trigger(int e, const std::vector<int>& in);
    void break_prop(int e, int activator);
    const Toucher* toucher(int id) const;
    std::vector<int> small_;                  // those that do something every tick
    struct Blocks {  // env_player_blocker, env_physics_blocker: its box in the collision world
        int entity, box;
        bool on;
        float lo[3], hi[3];
        Xf at;  // where the entity was when the box was put there
    };
    std::vector<Blocks> blockers_;
    void step_blockers();
    // What was given to something at run time. [SDK] SetParentAttachment puts it at the attachment point,
    // SetParentAttachmentMaintainOffset and SetParent leave it where it is; from then on it goes along.
    struct Hang {
        int entity, on;
        std::string point;  // "": the thing itself
        Xf from;            // the point's placement to that of what stands in for its parent
        Xf now;             // which is here
    };
    std::vector<Hang> hangs_;
    std::vector<Xf> rests_;  // v0.66.4 from the map's place to the one the converter let a prop come to rest at
    void set_up_rests();
    Xf spawn_place(const Entity& en) const;             // origin and angles as the map has them
    bool point_place(int e, const std::string& point, Xf* out) const;
    void hang(int e, int on, const std::string& point, bool snap);
    bool step_hangs();                                  // true if something moved
    Xf placed(const Entity& en, const Xf& own) const;   // with its parent's, or what it hangs on
    bool carries(int model) const;                      // [SDK] what hangs carries nobody
    // [Bin] the director's journal (server.dll 0x10264510, 0x10271140, 0x10264690): what a chapter writes
    // down for a later one of its campaign to do again (c4m1's barricaded houses, in c4m4). It outlives the map.
    struct Entry {
        std::string page, target, input;
    };
    std::vector<Entry> journal_;
    std::string journal_page_;
    bool escaping_ = false;  // [Bin] 0x10261da0: the rescue waits for the survivors (trigger_escape)
    std::vector<SceneCommand> scene_cmds_;
    std::vector<WorldCommand> world_cmds_;
    int attacker_ = kPlayerEntity;
    int pusher_ = -1;                       // v1.1.0
    obst::By by_ = obst::By::Survivor;  // v1.0.6 whose blow damage() is dealing out (blow())
    void set_only(int e);
    coll::World* world_ = nullptr;
    float time_ = 0;
    bool started_ = false;
    ModeOutputs mode_outputs_ = ModeOutputs::Coop;
    bool match_begins_ = false;
    Stats stats_;
    struct Count {
        std::string what;
        uint32_t n;
    };
    std::vector<Count> ignored_;
    std::vector<GameEvent> events_;
    std::vector<ParticleCommand> particle_cmds_;
    std::vector<SoundCommand> sound_cmds_;
    std::vector<DirectorCommand> director_cmds_;
    std::vector<TalkCommand> talk_cmds_;
    std::vector<ActorCommand> actor_cmds_;
    std::vector<SurvivorCommand> survivor_cmds_;
    Scavenge scavenge_;  // v0.67.0
    void note_scavenge(int e);
    std::vector<ScriptCommand> script_cmds_;  // v0.52
    std::vector<AnimCommand> anim_cmds_;
    std::vector<ViewCommand> view_cmds_;
};

// v0.65.0 what a player's movement asks of the map (move::Params::gives_way; `who` is one of these).
struct Runner {
    System* ents = nullptr;
    float hurt = 0;  // [SDK] what running through something cost, for the caller to deal out

    static bool gives_way(void* who, int model, float speed, float into) {
        Runner& r = *static_cast<Runner*>(who);
        float h = 0;
        const bool gone = r.ents && r.ents->run_into(model, speed, into, &h);
        r.hurt += h;
        return gone;
    }
    // v0.66.3 move::Params::usable.
    static bool usable(void* who, int model) {
        const Runner& r = *static_cast<const Runner*>(who);
        return r.ents && r.ents->usable_model(model);
    }
};

}  // namespace ent
