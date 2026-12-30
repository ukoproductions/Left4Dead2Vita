// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.56.1: a diagnostic (not a ctest case): runs every converted map's game scripts in the order
// the Vita runtime does (main.cpp) and lists the script errors and the script APIs not bound yet.
//
//   script_audit <converted data dir> [map ...]
//
// <data dir> holds maps/<map>.vmap and scripts/vscripts/*.nut (the converter's output). Per map:
// the director's scopes, scriptedmode.nut + ScriptMode_Init, director_base, mapspawn, the
// entities' own scripts, the map's script into MapScript, round_start / round_start_post_nav /
// player_connect_full; then every script the map's entity I/O names (BeginScript,
// ScriptedPanicEvent, RunScriptFile, RunScriptCode, CallScriptFunction) and, for a finale map,
// <map>_finale into MapScript with each custom stage begun (its script into LocalScript, then
// OnBeginCustomFinaleStage) and the scopes' Update() called.
#include "game/collision.h"
#include "game/convars.h"
#include "game/entities.h"
#include "game/mutation.h"
#include "game/vscript.h"
#include "shared/vmap_reader.h"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

static std::string g_dir;
static std::vector<std::string> g_lines;
static std::string g_phase;

static void log_line(const char* l) {
    g_lines.push_back(g_phase + ": " + l);
}

static bool read_file(const char* rel, std::string* out) {
    std::string lr = rel;
    for (char& c : lr) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
    std::ifstream f(g_dir + "/scripts/vscripts/" + lr, std::ios::binary);
    if (!f) return false;
    std::stringstream ss;
    ss << f.rdbuf();
    *out = ss.str();
    return true;
}

// The Director calls main.cpp answers, with harmless values.
static float dcall(const char* n, float, bool* known) {
    static const char* const kKnown[] = {"ResetMobTimer", "PlayMegaMobWarningSounds", "ForceNextStage", "GetCommonInfectedCount",
                                         "GetPendingMobCount", "GetFurthestSurvivorFlow", "GetAveragedSurvivorSpeed",
                                         "IsTankInPlay", "IsAnySurvivorInCombat", "UserDefinedEvent1",
                                         "UserDefinedEvent2", "UserDefinedEvent3", "UserDefinedEvent4"};
    *known = false;
    for (const char* k : kKnown)
        if (!strcmp(n, k)) *known = true;
    return 0;
}
static float pq(int uid, const char* what, float out[3]) {
    if (uid < 1 || uid > 4) return 0;
    if (!strcmp(what, "valid")) return 1;
    if (!strcmp(what, "health")) return 100;
    if (!strcmp(what, "bot")) return uid > 1 ? 1.f : 0.f;
    if (!strcmp(what, "origin")) out[0] = out[1] = out[2] = 0;
    return 0;
}
static const char* pn(int uid) {
    static const char* const k[] = {"", "Coach", "Nick", "Ellis", "Rochelle"};
    return uid >= 1 && uid <= 4 ? k[uid] : "";
}
static void blk(const float*, const float*, const float*, const float*, int, bool) {}

// Every "key" "value" pair of the entity lump: the I/O parameters worth running.
struct Io {
    std::string target, input, param;
};
static std::vector<Io> lump_io(const char* text) {
    std::vector<Io> r;
    std::istringstream in(text ? text : "");
    std::string line;
    while (std::getline(in, line)) {
        // "OnSomething" "target,Input,param,delay,times" (or the 0x1b separator)
        size_t q1 = line.find('"'), q2 = line.find('"', q1 + 1), q3 = line.find('"', q2 + 1), q4 = line.rfind('"');
        if (q1 == std::string::npos || q2 == std::string::npos || q3 == std::string::npos || q4 <= q3) continue;
        const std::string key = line.substr(q1 + 1, q2 - q1 - 1);
        std::string val = line.substr(q3 + 1, q4 - q3 - 1);
        if (key.size() < 3 || key.compare(0, 2, "On") != 0) continue;
        std::vector<std::string> parts;
        std::string cur;
        for (char c : val) {
            if (c == ',' || c == '\x1b') {
                parts.push_back(cur);
                cur.clear();
            } else {
                cur += c;
            }
        }
        parts.push_back(cur);
        if (parts.size() < 3) continue;
        // RunScriptCode params may contain commas: everything between the input and the last two.
        std::string param = parts[2];
        if (parts.size() > 5)
            for (size_t i = 3; i + 2 < parts.size(); ++i) param += "," + parts[i];
        r.push_back({parts[0], parts[1], param});
    }
    return r;
}

static bool run_map(const std::string& map) {
    std::ifstream f(g_dir + "/maps/" + map + ".vmap", std::ios::binary);
    if (!f) {
        std::printf("%s: no map file\n", map.c_str());
        return false;
    }
    std::vector<char> bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    vmapfmt::VmapView v;
    const char* err = nullptr;
    if (!vmapfmt::parse_vmap(bytes.data(), bytes.size(), &v, &err)) {
        std::printf("%s: %s\n", map.c_str(), err ? err : "bad map");
        return false;
    }
    coll::World world;
    world.init(v);
    ent::System ents;
    ents.init(v, &world);
    g_lines.clear();
    cvar::reset();
    vscript::Host h;
    h.log = log_line;
    h.read_file = read_file;
    h.director_call = dcall;
    h.player_query = pq;
    h.player_name = pn;
    h.spawn_blocker = blk;
    g_phase = "init";
    if (!h.init(&ents)) return false;
    // v1.0.6 AUDIT_MODE: another game mode's script, and what it changes (game/mutation.h).
    const std::string mode = getenv("AUDIT_MODE") ? getenv("AUDIT_MODE") : "coop";
    h.set_mode(mode.c_str(), "coop", false);
    h.set_map(map.c_str(), 1);
    h.reset_director_scopes();
    g_phase = "scriptedmode";
    h.begin_mode(mode.c_str(), map.c_str());
    h.run_code("printl(\"sm_utilities in MapScript: \" + MapScript.rawin(\"TeleportPlayersToStartPoints\") + \", scripted mode: \" + ::__scripted_mode);");
    g_phase = "director_base";
    h.run_file_into("director_base", "DirectorScript");
    g_phase = "mapspawn";
    h.run_file("mapspawn", 0);
    g_phase = "entity scripts";
    h.spawn_entity_scripts();
    g_phase = "map script";
    h.run_file_into(map.c_str(), "MapScript");
    g_phase = "events";
    h.fire_event("round_start");
    h.fire_event("round_start_post_nav");
    h.fire_event("player_connect_full", "{ userid = 1 }");
    h.call_in("MapScript", "Update");
    if (mode != "coop") {
        h.call_in("ChallengeScript", "Update");
        std::printf("%s:", mode.c_str());
        for (const char* scope : {"ChallengeScript", "LocalScript", "MapScript", "DirectorScript"}) {
            float o[mutation::kOptions];
            bool there[mutation::kOptions];
            if (!h.read_numbers(scope, mutation::names(), mutation::kOptions, o, there)) continue;
            for (int k = 0; k < mutation::kOptions; ++k)
                if (there[k]) std::printf(" %s.%s=%g", scope, mutation::names()[k], static_cast<double>(o[k]));
        }
        std::printf("\n");
        h.run_code("::__players_in <- true;");
        {  // what its functions say of the things that lie about, and what everybody starts with
            static const char* const kThings[] = {"weapon_pistol", "weapon_pistol_magnum", "weapon_smg", "weapon_smg_silenced", "weapon_smg_mp5", "weapon_pumpshotgun", "weapon_shotgun_chrome",
                                                  "weapon_autoshotgun", "weapon_shotgun_spas", "weapon_rifle", "weapon_rifle_ak47", "weapon_rifle_desert", "weapon_rifle_sg552", "weapon_rifle_m60",
                                                  "weapon_hunting_rifle", "weapon_sniper_military", "weapon_sniper_awp", "weapon_sniper_scout", "weapon_grenade_launcher", "weapon_chainsaw", "weapon_melee",
                                                  "weapon_first_aid_kit", "weapon_defibrillator", "weapon_upgradepack_incendiary", "weapon_upgradepack_explosive", "weapon_pain_pills", "weapon_adrenaline",
                                                  "weapon_molotov", "weapon_pipe_bomb", "weapon_vomitjar", "weapon_gascan", "weapon_propanetank", "weapon_oxygentank", "weapon_fireworkcrate", "ammo", "upgrade_item"};
            float n = 0;
            std::string t;
            for (const char* w : kThings) {
                if (h.ask("AllowWeaponSpawn", w, 0, &n, &t) == vscript::Host::Answer::Number && n == 0) std::printf(" -%s", w);
                if (h.ask("ConvertWeaponSpawn", w, 0, &n, &t) == vscript::Host::Answer::Text) std::printf(" %s>%s", w, t.c_str());
                if (h.ask("ShouldAvoidItem", w, 0, &n, &t) == vscript::Host::Answer::Number && n != 0) std::printf(" !%s", w);
                if (h.ask("AllowFallenSurvivorItem", w, 0, &n, &t) == vscript::Host::Answer::Number && n == 0) std::printf(" f%s", w);
            }
            for (int i = 0; i < 10 && h.ask("GetDefaultItem", nullptr, i, &n, &t) == vscript::Host::Answer::Text; ++i) std::printf(" [%s]", t.c_str());
            for (int z = 1; z <= 8; ++z)
                if (h.ask("ConvertZombieClass", nullptr, z, &n, &t) == vscript::Host::Answer::Number && static_cast<int>(n) != z) std::printf(" %d>%g", z, static_cast<double>(n));
            std::printf("\n");
        }
        std::printf("  mode waits for:");
        for (const char* e : {"round_start", "player_spawn", "player_transitioned", "player_hurt", "defibrillator_used", "revive_success", "heal_success", "player_death", "player_left_safe_area", "player_bot_replace"})
            if (h.hears(e)) std::printf(" %s", e);
        std::printf("\n");
        for (const char* e : {"player_spawn", "player_transitioned", "player_hurt", "defibrillator_used", "revive_success", "heal_success", "player_death", "player_left_safe_area"})
            h.fire_event(e, "{ userid = 1, subject = 1, ledge_hang = 1 }");
        h.call_in("ChallengeScript", "Update");
    }

    // A finale map: its finale script and stages first, as the finale's I/O runs during it.
    bool finale = false;
    for (const Io& io : lump_io(v.entities))
        if (!strcasecmp(io.input.c_str(), "ForceFinaleStart")) finale = true;
    for (uint32_t e = 0; e < ents.count(); ++e)
        if (ents.is_class(static_cast<int>(e), "trigger_finale")) finale = true;
    if (finale) {
        g_phase = "finale";
        h.clear_table("LocalScript");
        const std::string fn = map + "_finale";
        if (h.run_file_into(fn.c_str(), "MapScript")) {
            for (int i = 1; i <= 32; ++i) {
                char tn[40], vn[40];
                snprintf(tn, sizeof tn, "A_CustomFinale%d", i);
                snprintf(vn, sizeof vn, "A_CustomFinaleValue%d", i);
                const char* names[2] = {tn, vn};
                float val[2];
                bool has[2];
                h.read_numbers("MapScript", names, 2, val, has);
                if (!has[0]) break;
                g_phase = "finale stage " + std::to_string(i);
                if (static_cast<int>(val[0]) == 3) {
                    const std::string s = h.read_string("MapScript", vn);
                    if (!s.empty() && !h.run_file_into(s.c_str(), "LocalScript")) log_line(("missing stage script " + s).c_str());
                    if (s.empty()) h.clear_table("LocalScript");
                }
                h.call_in("LocalScript", "OnBeginCustomFinaleStage", 2, i, static_cast<int>(val[0]), true);
                h.call_in("MapScript", "Update");
                h.call_in("LocalScript", "Update");
            }
        }
    }
    // The entities' I/O.
    std::set<std::string> done;
    for (const Io& io : lump_io(v.entities)) {
        const std::string key = io.target + "|" + io.input + "|" + io.param;
        if (!done.insert(key).second) continue;
        g_phase = io.input + " " + io.param;
        if (!strcasecmp(io.input.c_str(), "BeginScript") || !strcasecmp(io.input.c_str(), "ScriptedPanicEvent")) {
            if (!h.run_file_into(io.param.c_str(), "LocalScript")) log_line(("missing script " + io.param).c_str());
            h.call_in("LocalScript", "Update");
        } else if (!strcasecmp(io.input.c_str(), "RunScriptFile")) {
            if (!h.run_file(io.param.c_str(), -1)) log_line(("missing or failing script " + io.param).c_str());
        } else if (!strcasecmp(io.input.c_str(), "RunScriptCode")) {
            std::string code = io.param;
            for (char& c : code)
                if (c == '`') c = '"';  // [Data] the lump's quote stand-in
            // In the target's scope (the runtime runs the input on each entity of that name).
            const int t = ents.find(io.target.c_str());
            h.run_code(code.c_str(), t);
        }
    }
    if (getenv("AUDIT_VERBOSE"))
        for (const std::string& l : g_lines) std::printf("  | %s\n", l.c_str());
    int errors = 0;
    std::map<std::string, int> unbound;
    for (const std::string& l : g_lines) {
        const size_t nb = l.find("(): not bound yet");
        if (nb != std::string::npos) {
            size_t s = l.rfind(' ', nb);
            s = s == std::string::npos ? 0 : s + 1;
            ++unbound[l.substr(s, nb - s)];
            continue;
        }
        if (l.find("rror") != std::string::npos || l.find("missing") != std::string::npos || l.find("CALLSTACK") != std::string::npos ||
            l.find("failed") != std::string::npos) {
            ++errors;
            std::printf("%s: %s\n", map.c_str(), l.c_str());
        }
    }
    for (const auto& u : unbound) std::printf("%s: unbound %s x%d\n", map.c_str(), u.first.c_str(), u.second);
    std::printf("%s: %d error lines, %zu unbound APIs\n", map.c_str(), errors, unbound.size());
    return true;
}

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: script_audit <converted data dir> [map ...]\n");
        return 2;
    }
    g_dir = argv[1];
    std::vector<std::string> maps;
    for (int i = 2; i < argc; ++i) maps.push_back(argv[i]);
    if (maps.empty()) {
        std::string line;
        std::FILE* p = popen(("ls '" + g_dir + "/maps' 2>/dev/null").c_str(), "r");
        char buf[256];
        while (p && std::fgets(buf, sizeof buf, p)) {
            line = buf;
            while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) line.pop_back();
            if (line.size() > 5 && line.compare(line.size() - 5, 5, ".vmap") == 0) maps.push_back(line.substr(0, line.size() - 5));
        }
        if (p) pclose(p);
    }
    for (const std::string& m : maps) run_map(m);
    return 0;
}
