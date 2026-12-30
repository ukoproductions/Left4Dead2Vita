// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.52: the script VM, running the game's own VScripts (Squirrel 3, third_party/squirrel3)
// as the game does. The converter writes the user's scripts/vscripts/*.nuc as plain .nut.
//
// [SDK] / [Bin] (vscript.dll, server.dll's script bindings), clean-room:
// - One root table holds the game's globals; each entity that runs script gets its own scope
//   table (delegating to the root) with "self" set to its handle. An entity's "vscripts" key
//   lists files run into its scope when it spawns; then its scope's OnPostSpawn() is called.
// - RunScriptCode runs a line in the entity's scope; RunScriptFile runs a file there;
//   CallScriptFunction calls a function from it.
// - IncludeScript(name, scope = root) runs scripts/vscripts/<name>.nut into a table.
//
// Bindings so far (the rest are logged when a script calls them and fails):
//   print, printl, Msg, Time, FrameTime, RandomInt, RandomFloat, IncludeScript,
//   DoIncludeScript, EntFire, DoEntFire, Entities.FindByName/FindByClassname/First/Next/
//   FindByNameNearest, the entity handle (GetName, GetClassname, GetEntityIndex, IsValid,
//   GetOrigin, GetScriptScope, ValidateScriptScope), Vector, and the math and string libs.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace ent {
class System;
}

namespace vscript {

class Host {
public:
    // Reads scripts/vscripts/<rel> (rel already has ".nut"); false if missing.
    bool (*read_file)(const char* rel, std::string* out) = nullptr;
    void (*log)(const char* line) = nullptr;
    // v0.53.2: the game scripts' Director.<name>(args) calls the game answers (main.cpp): the
    // result as a number (bools 0/1). `known` false: not one the game answers yet.
    float (*director_call)(const char* name, float arg, bool* known) = nullptr;
    // v0.53.4: SpawnEntityFromTable("env_physics_blocker", ...): world-space box (origin +
    // mins/maxs, turned by angles), BlockType, initialstate.
    void (*spawn_blocker)(const float origin[3], const float mins[3], const float maxs[3], const float angles[3], int type,
                          bool on) = nullptr;
    // v0.53.6: the survivors as script players. userid 1 is the player, 2.. the bots. `what`:
    // "valid", "health", "dead", "incap", "bot", "origin" (in out[3]); `name` gets the name.
    float (*player_query)(int userid, const char* what, float out[3]) = nullptr;
    const char* (*player_name)(int userid) = nullptr;
    // v1.0.6 ... and what they change of them: "health", "temp", "revived" (how often), "third" (the last life), "fading".
    void (*player_set)(int userid, const char* what, float value) = nullptr;
    // v1.0.6 EmitSoundOnClient / StopSoundOn: a sound only that player hears, on or off.
    void (*player_sound)(int userid, const char* sound, bool on) = nullptr;
    // v0.53.6: SpawnEntityFromTable for every other class: its keyvalues as entity-lump text
    // ("key" "value" lines). The converter bakes props and decals into the map with it; null
    // at run time, where those classes are already in the map.
    void (*spawn_entity)(const char* cls, const char* keyvalues) = nullptr;
    // v0.53.4: a game event to the scripts' OnGameEvent_<name>(params) handlers; `params` is
    // Squirrel table text such as "{ userid = 1 }" ("" none).
    void fire_event(const char* name, const char* params = "");
    bool hears(const char* event);  // v1.0.6 does a script wait for it?
    void begin_mode(const char* mode, const char* map);  // v1.0.6 the mode's own script; after reset_director_scopes

    bool init(ent::System* ents);  // a fresh VM with the bindings; false on error (logged)
    void shutdown();
    bool ready() const { return vm_ != nullptr; }
    ~Host() { shutdown(); }

    // The map's entities with a "vscripts" key: their files run into their scopes, then
    // OnPostSpawn. Call once after the entities spawn.
    void spawn_entity_scripts();
    // Script work queued by the entities' inputs (ent::System::script_commands()).
    void run_entity_commands();

    // A line of code in entity `e`'s scope (e < 0: the root table). False on error (logged).
    bool run_code(const char* code, int e = -1);
    // scripts/vscripts/<name>[.nut] into entity `e`'s scope (e < 0: root). False if missing or failing.
    bool run_file(const char* name, int e = -1);
    // v0.53: scripts/vscripts/<name> into the director scope `table` (DirectorScript,
    // MapScript, LocalScript, ChallengeScript). v0.56.1 [Bin]: LocalScript is emptied first;
    // the others keep what they have. False if missing or failing.
    bool run_file_into(const char* name, const char* table);
    void clear_table(const char* table);  // LocalScript: emptied; others: the slot is removed
    // v0.56.1 [Bin] fresh DirectorScript / MapScript / LocalScript / ChallengeScript scopes.
    void reset_director_scopes();
    // v0.56.1: the root table's string slot `name` ("" if absent or not a string).
    std::string read_root_string(const char* name);
    // v0.56.1 [Bin] the music of a finale that goes from state `from` to `to` (server.dll 0x1028a3b0): a custom stage's
    // (`number`, 1-based; 0: none) own A_CustomFinaleMusic<number>, else what the options' OnChangeFinaleStage(from, to)
    // puts into OnChangeFinaleMusic (director_base.nut picks it from a list). "" for none.
    std::string finale_music(int number, int from, int to);
    // Reads root.<table>.DirectorOptions.<names[i]> (numbers, bools); has[i] false if absent.
    // False if the table or its DirectorOptions does not exist.
    bool read_numbers(const char* table, const char* const* names, int n, float* out, bool* has);
    // v0.53.3: root.<table>.DirectorOptions.<key> as a string ("" if absent or not a string).
    std::string read_string(const char* table, const char* key);
    // root.<table>.<fn>(args...) with `this` the table; false if it has no such function.
    // v0.56.1 `parents`: the function may come from the scope's parents too (LocalScript ->
    // MapScript -> DirectorScript), as the game looks up OnBeginCustomFinaleStage.
    bool call_in(const char* table, const char* fn, int nargs = 0, int a = 0, int b = 0, bool parents = false);
    // v1.0.6 [Bin] server.dll 0x10279e40 to 0x1027a370: what a function of the options in force (all four scopes', as
    // GetDirectorOptions() stacks them) says about a class of things, or of the special infected, or to a number: true or a
    // number, a text, or nothing. Only a scripted mode is asked (ScriptMode_Init said so), but for AllowFallenSurvivorItem.
    enum class Answer { None, Number, Text };
    Answer ask(const char* fn, const char* about, int number, float* value, std::string* text);
    // Calls function `fn` of entity `e`'s scope (or the root), with no arguments.
    bool call(const char* fn, int e = -1);

    // v0.56.0: Director.GetGameMode() / GetGameModeBase() and HasPlayerControlledZombies()
    // (mapspawn.nut sets g_BaseMode from GetGameModeBase()).
    void set_mode(const char* mode, const char* base, bool player_controlled_zombies);
    // v0.53: g_MapName and GetDifficulty() (0 easy .. 3 expert).
    // v1.0.6 `begins`: the campaign starts here (Director.IsSessionStartMap()).
    void set_map(const char* map, int difficulty, bool begins = false);
    void set_time(float t) { time_ = t; ++frame_; }
    void set_frame_time(float dt) { frame_time_ = dt; }

    // For the natives.
    ent::System* ents() const { return ents_; }
    float time() const { return time_; }
    float frame_time() const { return frame_time_; }
    int frame() const { return frame_; }  // v1.0.6
    void say(const char* fmt, ...) const;

private:
    void* vm_ = nullptr;  // HSQUIRRELVM
    ent::System* ents_ = nullptr;
    float time_ = 0, frame_time_ = 0;
    int frame_ = 0;
    bool push_scope(int e);  // pushes entity e's scope (made if needed) or the root
};

}  // namespace vscript
