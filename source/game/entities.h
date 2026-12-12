// Map scripting (task 24, docs/DESIGN_entity_io.md): the map's own entity lump, parsed on the
// Vita, with Source's input/output model ([SDK] entity I/O: outputs post inputs to named
// targets through a timed event queue). Implements the logic, mover, trigger and toggle
// classes the campaign scripts need first; other inputs are accepted and counted, so the log
// shows what is not acted on yet. Platform-independent; host-tested (tests/entities_test.cpp).
#pragma once

#include <stdint.h>

#include <deque>
#include <string>
#include <vector>

#include "collision.h"
#include "vmap_reader.h"

namespace ent {

constexpr int kPlayerEntity = -2;  // the survivor, where an entity index is expected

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
};

// Per prop instance (VmapView::prop_instances). Static props never change.
struct PropState {
    Xf xf;
    bool visible = true;
    float alpha = 1.f;  // < 1: fading out (break pieces); drawn blended
    bool glow = false;  // StartGlowing (L4D2's outline highlight); also for undrawn props
};

// A game event for the game instructor ([SDK] IGameEvent: a name and fields). userid 1 is the
// player; entities are lump indices.
struct GameEvent {
    std::string name;
    int userid = 0, subject = -1, targetid = -1;
    std::string classname, entityname;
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
    int ground_model = -1;         // brush model the player stands on (move::State::ground_model)
    // v0.50.1: the rest of the team (living bots' feet, 3 floats each) and living infected
    // (feet, 3 floats each), for the end saferoom's rule. Owned by the app for the tick.
    const float* team = nullptr;
    int team_count = 0;
    const float* infected = nullptr;
    int infected_count = 0;
};

// What the entities did to the survivor this tick; the app applies it.
struct Effects {
    float carry[3] = {0, 0, 0};    // movement of the model the player stands on
    float damage = 0;              // trigger_hurt
    uint32_t damage_type = 0;      // dmg::Type bits
    float push[3] = {0, 0, 0};     // trigger_push velocity (units/s) for this tick
    int used = -1;                 // entity used this tick, or -1
    int use_target = -1;           // what use would pick now (for the instructor), or -1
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
    float fade = 0;                 // seconds (Play: fade in; Stop: fade out)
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
    };
    Kind kind = Panic;
    std::string param;   // the script name or code
    int value = 0;       // FinaleStart: the trigger_finale's "type"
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
    enum Kind : uint8_t { ParentAttachment, ViewControl, StartMovement, Fade };  // Fade: v0.52 env_fade
    Kind kind = ParentAttachment;
    int entity = -1;    // the camera (ParentAttachment, StartMovement) or the position (ViewControl)
    std::string param;  // the attachment's name, or the camera's targetname
};

struct Stats {
    uint32_t entities = 0, outputs = 0, unspawned = 0;
    uint32_t events_fired = 0;     // inputs delivered
    uint32_t inputs_ignored = 0;   // delivered but not acted on (class or input not implemented)
    uint32_t no_target = 0;        // outputs whose target matched nothing
};

class System {
public:
    // Parses the lump and links brush models, prop instances and the collision world (which
    // must be initialised from the same view). Returns false (and an empty system) if the map
    // has no entities.
    bool init(const vmapfmt::VmapView& v, coll::World* world);
    void clear();

    // One tick: use, touch, the event queue, movers; then pushes model offsets into the
    // collision world.
    void update(float dt, const PlayerView& pv, Effects* fx);

    const ModelState* model_states() const { return models_.empty() ? nullptr : models_.data(); }
    uint32_t model_count() const { return static_cast<uint32_t>(models_.size()); }
    // v0.50.1: how far the spot `p` on brush model `m` moved during the last update (zero if
    // it did not move). Moving platforms carry the bots with this, as the player is carried.
    void model_carry(int m, const float p[3], float out[3]) const;
    const PropState* prop_states() const { return props_.empty() ? nullptr : props_.data(); }
    uint32_t prop_count() const { return static_cast<uint32_t>(props_.size()); }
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
    void post(const char* target, const char* input, const char* param, float delay);
    const float* offset(int e) const;        // entity's current offset from its spawn origin
    bool alive(int e) const;                 // spawned and not killed
    bool locked(int e) const;
    // v0.52 [Bin] a bot whose path runs into a door (CBotDoorEnumerator, "Look at door to open
    // it"): the brush model `model` a trace hit, if it is a closed, unlocked rotating door,
    // is opened away from `from` as the player's use would. True if it was.
    bool bot_open_door(int model, const float from[3]);
    // v0.53.6: model `model` belongs to a closed prop_door_rotating with health left (from its
    // model's prop_data, [Data] Door.Standard 1000); checkpoint doors never break.
    bool breakable_door(int model) const;
    // Damage to that door; at 0 it breaks (pieces, OnBreak) and stops blocking. True if it broke.
    bool damage_door(int model, float amount);
    bool glowing(int e) const;               // StartGlowing / StopGlowing state
    float door_angle(int e) const;           // rotating doors: degrees from closed
    const char* classname(int e, char* buf, int size) const;
    std::string value(int e, const char* k) const;  // a key's value ("" if none)
    const char* targetname(int e, char* buf, int size) const;
    bool is_class(int e, const char* cls) const;
    // Where the entity is now: its brush or hull model's centre, else its moved origin.
    void position(int e, float out[3]) const;
    // Whether the world (or another model) hides the entity's position from this point.
    bool in_sight(const float from[3], int e) const;
    uint32_t count() const { return static_cast<uint32_t>(ents_.size()); }
    // Task 19: breakable entity props (prop_data health > 0, e.g. the hotel's window glass).
    // The nearest live one the segment a->b passes through (its turned model bounds), with the
    // fraction along the segment; -1 if none.
    int trace_breakable(const float a[3], const float b[3], float* frac) const;
    // Break pieces moving or shown now (for the overlay).
    uint32_t pieces_shown() const;
    // Damage to a breakable prop entity; at 0 health it breaks ([SDK] killed, OnBreak fired).
    // Returns true if it broke.
    bool damage(int e, float amount);
    // Task 19. [Bin] the shove's hit handler damages what it reaches that is not a player
    // (z_gun_damage, DMG_CLUB): breakable props whose bounds come within `range` of `eye` inside
    // the cone of `fwd`. Returns how many broke.
    int damage_breakables_near(const float eye[3], const float fwd[3], float range, float cone_cos, float amount);
    // [Bin] glass impact damage (server.dll's "glass" impact table): breakable props with
    // PROP_DAMAGE_GLASS touching the box [mins, maxs] take the table's damage for the impact
    // speed: `vel`'s part towards the pane across its thinnest axis. Returns how many broke.
    int impact_glass(const float mins[3], const float maxs[3], const float vel[3]);
    // The entity owning brush model m (coll::Trace::model), or -1.
    int model_entity(int m) const { return m >= 0 && static_cast<size_t>(m) < model_entity_.size() ? model_entity_[static_cast<size_t>(m)] : -1; }
    // Game events raised since the last call (info_game_event_proxy, player_use).
    std::vector<GameEvent>& events() { return events_; }
    // info_particle_system starts and stops since the last call.
    std::vector<ParticleCommand>& particle_commands() { return particle_cmds_; }
    // ambient_generic plays and stops since the last call.
    std::vector<SoundCommand>& sound_commands() { return sound_cmds_; }
    // info_director / trigger_finale requests since the last call.
    std::vector<DirectorCommand>& director_commands() { return director_cmds_; }
    std::vector<TalkCommand>& talk_commands() { return talk_cmds_; }
    std::vector<ScriptCommand>& script_commands() { return script_cmds_; }
    std::vector<AnimCommand>& anim_commands() { return anim_cmds_; }
    std::vector<ViewCommand>& view_commands() { return view_cmds_; }
    // v0.43: animated props. prop_dynamic entities with a "DefaultAnim" or named by a
    // SetAnimation / SetDefaultAnimation output (template ones included).
    std::vector<int> animated_props() const;
    // While the app draws an entity skinned, its baked prop instances are hidden.
    void set_anim_drawn(int e, bool on);
    bool drawn(int e) const;                 // spawned, not killed, not disabled
    const Xf& transform(int e) const;        // spawn space -> where it is now
    void animation_done(int e);              // [SDK] fires OnAnimationDone
    // v0.44: a carried prop (prop_physics with a carryable model) was picked up: removed, with
    // its baked instances and collision.
    void kill_entity(int e);
    // v0.44: fires output `output` of entity e with the survivor as activator (point_prop_use_target's
    // OnUseStarted / OnUseFinished / OnUseCancelled).
    void fire_output(int e, const char* output);
    // Fires an output of every info_director (OnPanicEventFinished, ...).
    void fire_director(const char* output);
    // Fires an output of the finale that has started (FinaleEscapeStarted, FinaleWon, ...).
    void fire_finale(const char* output);
    // The end of the chapter: the map an info_changelevel names, once the player stands in its
    // volume with the saferoom door beside it closed; "" otherwise. Reported once.
    std::string take_level_change() { std::string m; m.swap(level_change_); return m; }

private:
    enum class Cls : uint8_t {
        Other, LogicAuto, LogicRelay, LogicTimer, LogicCase, MathCounter, DirectorQuery, PointTemplate,
        Button, MoveLinear, Door, Elevator, Brush, WallToggle, Illusionary, Breakable, PropDoor, DoorRotating, EventProxy,
        TriggerOnce, TriggerMultiple, TriggerHurt, TriggerPush, PropDynamic, FilterTeam, ParticleSystem,
        AmbientGeneric, ChangeLevel, InfoDirector, TriggerFinale,
        InfoGamemode, InfoZombieSpawn,  // v0.51.3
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
        int model = -1;                  // brush model index
        uint32_t first_prop = 0, prop_count = 0;  // into prop_owner_ order
        uint32_t spawnflags = 0;
        bool spawned = true, killed = false;
        bool enabled = true;             // Enable/Disable, TurnOn/TurnOff
        bool locked = false;
        bool visible = true;             // drawn (when spawned)
        bool solid = true;
        bool touching = false;           // trigger: the player is inside
        bool team_touching = false;      // v0.51.5: trigger: every living survivor is inside
        // Movement: own offset from the spawn origin (before the parent's).
        float pos[3] = {0, 0, 0};
        float world[3] = {0, 0, 0};      // how far the origin has moved (parents included)
        Xf xf;                           // spawn -> now (parents included)
        // Rotating doors: angle (degrees) about axis through the origin.
        float axis[3] = {0, 0, 1};
        float angle = 0, target_angle = 0, distance = 90, return_delay = -1;
        int opendir = 0;
        bool glow = false;
        bool render_none = false;        // rendermode 10: not drawn (a glow can still show)
        bool anim_drawn = false;         // v0.43: drawn skinned by the app; baked instances hidden
        // Linear movers (movelinear, door): offset = pos1 + (pos2 - pos1) * frac.
        float pos1[3] = {0, 0, 0}, pos2[3] = {0, 0, 0};
        float frac = 0, target_frac = 0, speed = 0, travel = 0;
        bool moving = false;
        bool force_closed = false;       // doors: "forceclosed", not stopped by a blocker
        bool blocked = false;            // doors: blocked by the player last tick
        // Elevator.
        float top_extent = 0;            // car floor surface above its origin
        float top_z = 0, bottom_z = 0, accel = 0, vel = 0, dest_z = 0, start_at = 0;
        bool has_top = false, has_bottom = false;
        // Logic and timers.
        float wait = 0, next_time = 0, value = 0, minv = 0, maxv = 0;
        bool hit_min = false, hit_max = false;
        float t_lo = 0, t_hi = 0;        // logic_timer random bounds
        // Trigger damage / push.
        float damage = 0, damage_cap = 0, push[3] = {0, 0, 0};
        uint32_t damage_type = 0;
        int filter = -1;
        float health = 0;                // task 19: breakable props (prop_data health), 0 = not
        // trigger_finale.
        int uses = 0;
        bool finale_started = false;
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
    void ignored(int e, const Str& in);
    void particles(int e, ParticleCommand::Kind kind);
    void sound(int e, SoundCommand::Kind kind, float fade = 0);
    void emit(int e, const std::string& name);  // a script on entity e (movers, buttons)
    void move_sound(int e, bool start);

    void start_move(int e, float to_frac);
    void step_movers(float dt, const PlayerView& pv, Effects* fx);
    // A door about to move to (angle, frac): pushes the player out of its way, or reports it
    // blocked (then the door holds or turns back).
    bool door_blocked(int e, float angle, float frac, const PlayerView& pv, Effects* fx);
    Xf local_xf(const Entity& en) const;
    void update_world_offsets();
    bool passes_filter(int e) const;
    void touch(float dt, const PlayerView& pv, Effects* fx);
    void check_level_change(const PlayerView& pv);
    void use(const PlayerView& pv, Effects* fx);
    bool usable(int e) const;
    void press(int e, int activator);
    int find_use_target(const PlayerView& pv) const;
    void open_door(int e, bool toward_forward);
    void open_away(int e, const float from[3]);
    void start_finale(int e, int activator);
    void use_finale(int e, int activator);
    bool has_output(int e, const char* name) const;

    std::vector<Entity> ents_;
    std::vector<KV> keys_;
    std::vector<Output> outputs_;
    std::deque<std::string> owned_;
    std::vector<Event> queue_;
    uint32_t seq_ = 0;
    std::vector<int> order_;          // entities parents first (for world offsets)
    std::vector<int> prop_index_;     // prop instance indices grouped by owning entity
    std::vector<int> triggers_, movers_, usables_;
    std::vector<int> changelevels_;
    std::string level_change_;
    bool seen_player_ = false;  // check_level_change has seen the player once
    bool blocked_said_ = false;  // v0.50.1: "infected inside" logged once
    std::vector<ModelState> models_;
    std::vector<Xf> models_before_;  // v0.50.1: each model's transform at the start of update
    std::vector<PropState> props_;
    std::vector<int> model_entity_;   // brush model -> entity
    const vmapfmt::BrushModel* bm_ = nullptr;
    const vmapfmt::PropInstance* pinst_ = nullptr;
    const vmapfmt::PropModel* pmodels_ = nullptr;
    std::vector<int> breakables_;
    // v11 glass shatter: the pieces breakable props break into ([Data] .phy "break" blocks via
    // vmapfmt::PropBreak), each a hidden prop instance that is shown and moved after the break.
    struct BreakPiece {
        uint32_t inst = 0, parent = 0;   // prop instances
        float fade_time = 20, burst = 100, elasticity = 0.25f, friction = 0.8f;
        bool motion_disabled = false;
        const char* sound = "";          // the parent's break sound (into the .vmap)
        bool active = false, resting = false;
        float age = 0, alpha = 1, still = 0;
        float cm[3] = {0, 0, 0};         // model-space centre of its bounds
        float ext[3] = {0, 0, 0};        // model-space half extents
        float inv_i[3] = {0, 0, 0};      // inverse inertia per unit mass, model axes (a box)
        float pos[3] = {0, 0, 0};        // world centre
        float q[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};  // world rotation of model space (rows)
        float vel[3] = {0, 0, 0}, w[3] = {0, 0, 0};  // linear and angular (world) velocity
    };
    std::vector<BreakPiece> pieces_;
    void break_pieces(int e);
    void step_pieces(float dt);
    void piece_state(const BreakPiece& p);
    coll::World* world_ = nullptr;
    float time_ = 0;
    bool started_ = false;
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
    std::vector<ScriptCommand> script_cmds_;  // v0.52
    std::vector<AnimCommand> anim_cmds_;
    std::vector<ViewCommand> view_cmds_;
};

}  // namespace ent
