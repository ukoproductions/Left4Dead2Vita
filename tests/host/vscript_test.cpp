// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.52: the script VM (game/vscript.h) without a map: printing, the math, Vector,
// IncludeScript and a scope.
#include "game/convars.h"
#include "game/vscript.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

static int failed = 0;
static std::vector<std::string> lines;
static void check(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        ++failed;
    }
}
static void log_line(const char* l) {
    lines.push_back(l);
    std::printf("  %s\n", l);
}
static bool said(const char* s) {
    for (const std::string& l : lines)
        if (l.find(s) != std::string::npos) return true;
    return false;
}
static bool read_file(const char* rel, std::string* out) {
    if (!strcmp(rel, "event.nut")) {
        *out = "Msg(\"event\\n\");\nDirectorOptions <- { CommonLimit = 15, MobMaxPending = 3, ZombieSpawnInFog = true }\nDirector.ResetMobTimer();\nDirectorOptions.MegaMobSize <- 50;\n";
        return true;
    }
    if (!strcmp(rel, "fin.nut")) {
        *out = "Count <- 0;\nDirectorOptions <- { A_CustomFinale1 = 3, A_CustomFinaleValue1 = \"stage\" }\n"
               "function Bump() { Count++; Local++; }\nfunction OnBeginCustomFinaleStage(n, t) { printl(\"stage \" + n + \" \" + t); }\n";
        return true;
    }
    if (!strcmp(rel, "stage.nut")) {
        *out = "Local <- 10;\nDirectorOptions <- { MinimumStageTime = 15 }\n";
        return true;
    }
    // As the game's: the usual picks in a list, the map's options with those as their parent.
    if (!strcmp(rel, "base.nut")) {
        *out = "DirectorOptions <- { Picks = [\"\", \"start\", \"tank\"], OnChangeFinaleMusic = \"\"\n"
               "function OnChangeFinaleStage(from, to) { if (to > 0 && to < Picks.len()) OnChangeFinaleMusic = Picks[to]; } }\n"
               "function GetDirectorOptions() { local r = DirectorScript.DirectorOptions; if (DirectorScript.MapScript.rawin(\"DirectorOptions\")) {\n"
               "DirectorScript.MapScript.DirectorOptions.setdelegate(r); r = DirectorScript.MapScript.DirectorOptions; }\nreturn r; }\n";
        return true;
    }
    if (!strcmp(rel, "music.nut")) {
        *out = "DirectorOptions <- { A_CustomFinale1 = 1, A_CustomFinaleMusic2 = \"own\", A_CustomFinaleMusic3 = \"\" }\n";
        return true;
    }
    if (!strcmp(rel, "lib.nut")) {
        *out = "function Twice(x) { return x * 2; }\nLibLoaded <- true;\n";
        return true;
    }
    return false;
}

static float pq(int uid, const char* what, float out[3]) {
    if (uid != 1 && uid != 2) return 0;
    if (!strcmp(what, "valid")) return 1;
    if (!strcmp(what, "health")) return uid == 1 ? 80.f : 40.f;
    if (!strcmp(what, "bot")) return uid == 2 ? 1.f : 0.f;
    if (!strcmp(what, "origin")) { out[0] = 1; out[1] = 2; out[2] = 3; }
    return 0;
}
static const char* pn(int uid) { return uid == 1 ? "Coach" : "Nick"; }
static int resets = 0, blockers = 0, blocker_type = -1;
static void blk(const float o[3], const float mn[3], const float mx[3], const float[3], int type, bool on) {
    if (o[0] == 10 && mn[0] == -5 && mx[2] == 64 && on) ++blockers;
    blocker_type = type;
}
static float dcall(const char* n, float, bool* known) {
    *known = true;
    if (!strcmp(n, "ResetMobTimer")) { ++resets; return 0; }
    if (!strcmp(n, "IsTankInPlay")) return 1;
    if (!strcmp(n, "GetCommonInfectedCount")) return 17;
    *known = false;
    return 0;
}

int main() {
    vscript::Host h;
    h.log = log_line;
    h.read_file = read_file;
    check(h.init(nullptr), "the VM starts with the bindings");
    check(h.run_code("printl(\"hello \" + (1 + 2));"), "a line runs");
    check(said("script: hello 3"), "printl reaches the log");
    check(h.run_code("local v = Vector(3, 4, 0); printl(\"len \" + v.Length() + \" \" + (v + Vector(1,1,1)).x);"), "Vector");
    check(said("len 5 4"), "Vector maths");
    check(h.run_code("IncludeScript(\"lib\"); printl(\"twice \" + Twice(21) + \" \" + LibLoaded);"), "IncludeScript into the root");
    check(said("twice 42 true"), "included functions are callable");
    check(!h.run_code("this is not squirrel"), "a compile error fails");
    check(h.run_code("function Hook() { printl(\"hooked\"); }"), "define a function");
    check(h.call("Hook"), "call a root function");
    check(said("hooked"), "the call ran");
    check(h.run_code("printl(\"rand \" + (RandomInt(5, 5) == 5));"), "RandomInt");
    check(said("rand true"), "RandomInt in range");
    check(h.run_file_into("event", "LocalScript"), "a script into LocalScript");
    {
        const char* names[] = {"CommonLimit", "MobMaxPending", "ZombieSpawnInFog", "MegaMobSize", "TankLimit"};
        float v[5];
        bool has[5];
        check(h.read_numbers("LocalScript", names, 5, v, has), "its DirectorOptions are read");
        check(has[0] && v[0] == 15 && has[1] && v[1] == 3 && has[2] && v[2] == 1, "numbers and bools");
        check(has[3] && v[3] == 50, "an unbound Director call does not stop the script");
        check(!has[4], "absent options are absent");
        h.clear_table("LocalScript");
        check(!h.read_numbers("LocalScript", names, 5, v, has), "EndScript clears it");
    }
    // v0.56.1 [Bin] the director scopes: LocalScript's parent is MapScript; a finale script runs
    // into MapScript beside the map's; LocalScript is emptied, not removed.
    h.reset_director_scopes();
    check(h.run_file_into("fin", "MapScript") && h.run_file_into("stage", "LocalScript"), "finale into MapScript, stage into LocalScript");
    check(h.run_code("DirectorScript.MapScript.LocalScript.Bump();"), "a MapScript function through LocalScript");
    check(h.run_code("printl(\"scopes \" + MapScript.Count + \" \" + LocalScript.Local + \" \" + LocalScript.rawin(\"Count\"));"), "read back");
    check(said("scopes 1 11 false"), "the count is MapScript's, the stage's own value LocalScript's");
    check(h.call_in("LocalScript", "OnBeginCustomFinaleStage", 2, 1, 3, true) && said("stage 1 3"), "OnBeginCustomFinaleStage found from LocalScript");
    check(!h.call_in("LocalScript", "OnBeginCustomFinaleStage", 2, 1, 3, false), "the own-scope call does not look in the parents");
    check(h.read_string("MapScript", "A_CustomFinaleValue1") == "stage", "the finale's stage script name");
    h.clear_table("LocalScript");
    check(h.run_code("printl(\"after \" + LocalScript.rawin(\"Local\") + \" \" + (DirectorScript.MapScript.LocalScript == LocalScript) + \" \" + MapScript.Count);"), "after the reset");
    check(said("after false true 1"), "LocalScript emptied, MapScript kept");
    // v1.0.1 the finale's music.
    h.reset_director_scopes();
    check(h.finale_music(1, 0, 2).empty(), "no options, no music");
    check(h.run_file_into("base", "DirectorScript") && h.finale_music(0, 0, 1) == "start", "a finale without a script of its own");
    check(h.run_file_into("music", "MapScript"), "the map's finale script");
    check(h.finale_music(1, 0, 2) == "tank", "a stage without its own music: the usual pick, from the parent");
    check(h.finale_music(2, 2, 2) == "own", "a stage's own music");
    check(h.finale_music(3, 2, 2).empty(), "a stage that wants none");
    check(h.finale_music(4, 2, 1) == "start", "and the usual again");
    h.reset_director_scopes();
    h.director_call = dcall;
    check(h.run_code("Director.ResetMobTimer(); printl(\"dir \" + Director.IsTankInPlay() + \" \" + Director.GetCommonInfectedCount() + \" \" + Director.IsSinglePlayerGame());"),
          "Director calls");
    check(resets == 1 && said("dir true 17 true"), "Director calls reach the game and answer");
    // v0.56.0: the game mode and the convar store.
    cvar::reset();
    cvar::set("z_non_head_damage_factor_multiplier", "0.5");
    h.set_mode("realism", "realism", false);
    check(h.run_code("Convars.SetValue(\"z_witch_always_kills\", 1);"
                     "printl(\"mode \" + Director.GetGameMode() + \" \" + g_BaseMode + \" \" + HasPlayerControlledZombies() + \" \""
                     " + Convars.GetFloat(\"z_non_head_damage_factor_multiplier\") + \" \" + Convars.GetFloat(\"survivor_max_incapacitated_count\"));"),
          "mode and convars");
    check(said("mode realism realism false 0.5 2") && cvar::get_bool("z_witch_always_kills", false), "scripts see the mode and share the convars");
    cvar::reset();
    h.spawn_blocker = blk;
    check(h.run_code("function OnGameEvent_round_start(p) { printl(\"round \" + p.x); SpawnEntityFromTable(\"env_physics_blocker\", "
                     "{ BlockType = 1, initialstate = 1, mins = Vector(-5, -5, 0), maxs = Vector(5, 5, 64), origin = Vector(10, 0, 0) }); }\n"
                     "__CollectEventCallbacks(this, \"OnGameEvent_\", \"GameEventCallbacks\", RegisterScriptGameEventListener);"),
          "a game event handler registers");
    h.fire_event("round_start", "{ x = 7 }");
    check(said("round 7"), "the event reaches the handler with its fields");
    check(blockers == 1 && blocker_type == 1, "env_physics_blocker becomes a box");
    h.player_query = pq;
    h.player_name = pn;
    check(h.run_code("function OnGameEvent_revive_success(p) { local a = GetPlayerFromUserID(p.userid), b = GetPlayerFromUserID(p.subject); "
                     "printl(\"rev \" + a.GetPlayerName() + \" \" + b.GetPlayerName() + \" \" + b.GetHealth() + \" \" + b.IsFakeClient() + \" \" + a.GetOrigin().z); }\n"
                     "__CollectEventCallbacks(this, \"OnGameEvent_\", \"GameEventCallbacks\", RegisterScriptGameEventListener);"),
          "a player event handler registers");
    h.fire_event("revive_success", "{ userid = 1, subject = 2 }");
    check(said("rev Coach Nick 40 true 3"), "player handles from user ids");
    // v1.0.6 what a mutation's script changes of a player.
    static std::string set;
    set.clear();
    h.player_set = [](int uid, const char* what, float v) {
        char b[64];
        std::snprintf(b, sizeof b, "%d.%s=%g ", uid, what, static_cast<double>(v));
        set += b;
    };
    check(h.run_code("local p = GetPlayerFromUserID(2); p.SetHealth(24); p.SetHealthBuffer(26); p.SetReviveCount(0); "
                     "NetProps.SetPropInt(p, \"m_isGoingToDie\", 1); NetProps.SetPropInt(p, \"m_nothing\", 1); "
                     "printl(\"props \" + NetProps.GetPropInt(p, \"m_iHealth\") + \" \" + IsPlayerABot(p) + \" \" + p.GetMaxHealth());"),
          "a player's fields");
    check(set == "2.health=24 2.temp=26 2.revived=0 2.fading=1 " && said("props 40 true 100"), "they reach the game");
    // v1.0.6 no event is compiled for nobody; the survivors are found once they are in; the functions of a mode's options.
    check(h.hears("round_start") && !h.hears("player_hurt"), "which events a script waits for");
    check(h.run_code("local n = 0; for (local p; p = Entities.FindByClassname(p, \"player\");) ++n; ::__players_in <- true; "
                     "local m = 0; for (local p; p = Entities.FindByClassname(p, \"player\");) ++m; "
                     "GetPlayerFromUserID(2).GetScriptScope().own <- 5; printl(\"players \" + n + \" \" + (m > 0) + \" \" + GetPlayerFromUserID(2).GetScriptScope().own);"),
          "a script counts the players");
    check(said("players 0 true 5"), "none before they are in");
    h.reset_director_scopes();
    check(h.run_code("::DirectorScript.GetDirectorOptions <- function() { return ::ChallengeScript.DirectorOptions; }\n"
                     "::ChallengeScript.DirectorOptions <- { function AllowWeaponSpawn(c) { return c != \"weapon_smg\"; } "
                     "function GetDefaultItem(i) { return i < 1 ? \"katana\" : 0; } function AllowFallenSurvivorItem(c) { return false; } }\n"
                     "local up = { function ConvertZombieClass(z) { return 5; } }; ::ChallengeScript.DirectorOptions.setdelegate(up);"),
          "a mode's functions");
    using Answer = vscript::Host::Answer;
    float n = -1;
    std::string w;
    check(h.ask("AllowWeaponSpawn", "weapon_smg", 0, &n, &w) == Answer::None, "nobody asks a mode that is not a scripted one");
    check(h.ask("AllowFallenSurvivorItem", "weapon_molotov", 0, &n, &w) == Answer::Number && n == 0, "but for what a fallen survivor has");
    h.run_code("::__scripted_mode <- true;");
    n = -1;
    check(h.ask("AllowWeaponSpawn", "weapon_smg", 0, &n, &w) == Answer::Number && n == 0, "no submachine gun");
    check(h.ask("AllowWeaponSpawn", "weapon_rifle", 0, &n, &w) == Answer::Number && n == 1, "but rifles");
    check(h.ask("GetDefaultItem", nullptr, 0, &n, &w) == Answer::Text && w == "katana", "what everybody starts with");
    check(h.ask("GetDefaultItem", nullptr, 1, &n, &w) == Answer::Number && n == 0, "and nothing else");
    check(h.ask("ConvertZombieClass", nullptr, 1, &n, &w) == Answer::Number && n == 5, "a function of the table behind it");
    check(h.ask("ShouldAvoidItem", "ammo", 0, &n, &w) == Answer::None, "a function it does not have");
    // v1.0.6 a mode's own functions hear the events, each once, though every script of the director's has them collected again.
    h.read_file = [](const char* name, std::string* out) {
        const std::string f = name;
        if (f == "scriptedmode.nut") *out = "function ScriptMode_Init(mode, map) { ClearGameEventCallbacks(); return IncludeScript(mode, ::ChallengeScript); }";
        else if (f == "some_mode.nut") *out = "hits <- 0;\nfunction OnGameEvent_player_hurt(p) { ++hits; printl(\"hurt \" + p.userid + \" \" + hits); }";
        else if (f == "some_base.nut") *out = "x <- 1;";
        else if (f == "some_local.nut") *out = "function OnGameEvent_player_hurt(p) { printl(\"local too\"); }";
        else return false;
        return true;
    };
    h.reset_director_scopes();
    h.begin_mode("some_mode", "here");
    check(said("scriptedmode: some_mode is a scripted mode"), "a mode's script begins");
    h.run_file_into("some_base", "DirectorScript");
    h.fire_event("player_hurt", "{ userid = 3 }");
    check(said("hurt 3 1") && !said("hurt 3 2"), "its function hears an event once");
    h.run_file_into("some_local", "LocalScript");
    h.fire_event("player_hurt", "{ userid = 4 }");
    check(said("local too") && said("hurt 4 2"), "a script that was begun hears it too");
    lines.clear();
    h.clear_table("LocalScript");
    h.fire_event("player_hurt", "{ userid = 5 }");
    check(!said("local too") && said("hurt 5 3"), "and no more once it has ended");
    h.reset_director_scopes();
    h.begin_mode("no_such_mode", "here");
    check(said("scriptedmode: no_such_mode is not a scripted mode") && !h.hears("player_hurt"), "a mode without a script");
    std::printf("%d failed\n", failed);
    return failed ? 1 : 0;
}
