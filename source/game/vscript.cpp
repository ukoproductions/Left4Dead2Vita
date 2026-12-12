// v0.52: the script VM (vscript.h).
#include "vscript.h"

#include <squirrel.h>
#include <sqstdaux.h>
#include <sqstdmath.h>
#include <sqstdstring.h>

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "entities.h"

namespace vscript {

namespace {

Host* host_of(HSQUIRRELVM v) { return static_cast<Host*>(sq_getforeignptr(v)); }

void print_fn(HSQUIRRELVM v, const SQChar* fmt, ...) {
    char buf[1024];
    va_list a;
    va_start(a, fmt);
    vsnprintf(buf, sizeof buf, fmt, a);
    va_end(a);
    size_t n = strlen(buf);
    while (n && (buf[n - 1] == '\n' || buf[n - 1] == '\r')) buf[--n] = 0;
    if (n) host_of(v)->say("script: %s", buf);
}

void compile_error(HSQUIRRELVM v, const SQChar* desc, const SQChar* src, SQInteger line, SQInteger col) {
    host_of(v)->say("script: compile error %s:%d:%d: %s", src, static_cast<int>(line), static_cast<int>(col), desc);
}

const char* arg_str(HSQUIRRELVM v, SQInteger i, const char* def = "") {
    const SQChar* s = nullptr;
    if (sq_gettop(v) >= i && sq_gettype(v, i) == OT_STRING && SQ_SUCCEEDED(sq_getstring(v, i, &s))) return s;
    if (sq_gettop(v) >= i && sq_gettype(v, i) != OT_NULL) {
        sq_tostring(v, i);
        sq_getstring(v, -1, &s);
        sq_poptop(v);  // the string stays alive in the VM's string table for this call
        return s ? s : def;
    }
    return def;
}

float arg_float(HSQUIRRELVM v, SQInteger i, float def = 0) {
    SQFloat f;
    if (sq_gettop(v) >= i && SQ_SUCCEEDED(sq_getfloat(v, i, &f))) return f;
    return def;
}

SQInteger arg_int(HSQUIRRELVM v, SQInteger i, SQInteger def = 0) {
    SQInteger n;
    if (sq_gettop(v) >= i && SQ_SUCCEEDED(sq_getinteger(v, i, &n))) return n;
    return def;
}

// print(x) / printl(x) / Msg(x): to the log.
SQInteger nat_print(HSQUIRRELVM v) {
    host_of(v)->say("script: %s", arg_str(v, 2));
    return 0;
}

SQInteger nat_time(HSQUIRRELVM v) {
    sq_pushfloat(v, host_of(v)->time());
    return 1;
}

SQInteger nat_frame_time(HSQUIRRELVM v) {
    sq_pushfloat(v, host_of(v)->frame_time());
    return 1;
}

// [SDK] RandomInt(lo, hi) inclusive; RandomFloat(lo, hi).
SQInteger nat_random_int(HSQUIRRELVM v) {
    const SQInteger lo = arg_int(v, 2), hi = arg_int(v, 3);
    sq_pushinteger(v, hi <= lo ? lo : lo + static_cast<SQInteger>(rand() % static_cast<int>(hi - lo + 1)));
    return 1;
}

SQInteger nat_random_float(HSQUIRRELVM v) {
    const float lo = arg_float(v, 2), hi = arg_float(v, 3);
    sq_pushfloat(v, lo + (hi - lo) * (static_cast<float>(rand()) / static_cast<float>(RAND_MAX)));
    return 1;
}

// [SDK] EntFire(target, input, value = "", delay = 0, activator = null).
SQInteger nat_ent_fire(HSQUIRRELVM v) {
    Host* h = host_of(v);
    if (!h->ents()) return 0;
    h->ents()->post(arg_str(v, 2), arg_str(v, 3), arg_str(v, 4), arg_float(v, 5));
    return 0;
}

// The handle natives take the entity's index.
SQInteger nat_ent_find_name(HSQUIRRELVM v) {  // (start, name) -> index or -1
    Host* h = host_of(v);
    sq_pushinteger(v, h->ents() ? h->ents()->find_name_from(static_cast<int>(arg_int(v, 2)), arg_str(v, 3)) : -1);
    return 1;
}

SQInteger nat_ent_find_class(HSQUIRRELVM v) {
    Host* h = host_of(v);
    sq_pushinteger(v, h->ents() ? h->ents()->find_class_from(static_cast<int>(arg_int(v, 2)), arg_str(v, 3)) : -1);
    return 1;
}

SQInteger nat_ent_count(HSQUIRRELVM v) {
    Host* h = host_of(v);
    sq_pushinteger(v, h->ents() ? static_cast<SQInteger>(h->ents()->count()) : 0);
    return 1;
}

SQInteger nat_ent_valid(HSQUIRRELVM v) {
    Host* h = host_of(v);
    const SQInteger e = arg_int(v, 2, -1);
    sq_pushbool(v, h->ents() && e >= 0 && e < static_cast<SQInteger>(h->ents()->count()) && h->ents()->alive(static_cast<int>(e)));
    return 1;
}

SQInteger nat_ent_name(HSQUIRRELVM v) {
    Host* h = host_of(v);
    char b[128] = "";
    const SQInteger e = arg_int(v, 2, -1);
    if (h->ents() && e >= 0 && e < static_cast<SQInteger>(h->ents()->count())) h->ents()->targetname(static_cast<int>(e), b, sizeof b);
    sq_pushstring(v, b, -1);
    return 1;
}

SQInteger nat_ent_class(HSQUIRRELVM v) {
    Host* h = host_of(v);
    char b[128] = "";
    const SQInteger e = arg_int(v, 2, -1);
    if (h->ents() && e >= 0 && e < static_cast<SQInteger>(h->ents()->count())) h->ents()->classname(static_cast<int>(e), b, sizeof b);
    sq_pushstring(v, b, -1);
    return 1;
}

SQInteger nat_ent_origin(HSQUIRRELVM v) {  // -> [x, y, z]
    Host* h = host_of(v);
    float p[3] = {0, 0, 0};
    const SQInteger e = arg_int(v, 2, -1);
    if (h->ents() && e >= 0 && e < static_cast<SQInteger>(h->ents()->count())) h->ents()->position(static_cast<int>(e), p);
    sq_newarray(v, 0);
    for (float c : p) {
        sq_pushfloat(v, c);
        sq_arrayappend(v, -2);
    }
    return 1;
}

SQInteger nat_ent_key(HSQUIRRELVM v) {  // (index, key) -> the map's value or ""
    Host* h = host_of(v);
    const SQInteger e = arg_int(v, 2, -1);
    std::string s;
    if (h->ents() && e >= 0 && e < static_cast<SQInteger>(h->ents()->count())) s = h->ents()->value(static_cast<int>(e), arg_str(v, 3));
    sq_pushstring(v, s.c_str(), static_cast<SQInteger>(s.size()));
    return 1;
}

// IncludeScript(name, scope = root): runs the file into the table; true if it ran.
SQInteger nat_include(HSQUIRRELVM v) {
    Host* h = host_of(v);
    std::string name = arg_str(v, 2);
    if (name.size() < 4 || name.compare(name.size() - 4, 4, ".nut") != 0) name += ".nut";
    std::string src;
    if (!h->read_file || !h->read_file(name.c_str(), &src)) {
        h->say("script: IncludeScript %s: not found", name.c_str());
        sq_pushbool(v, SQFalse);
        return 1;
    }
    const SQInteger top = sq_gettop(v);
    if (SQ_FAILED(sq_compilebuffer(v, src.c_str(), static_cast<SQInteger>(src.size()), name.c_str(), SQTrue))) {
        sq_settop(v, top);
        sq_pushbool(v, SQFalse);
        return 1;
    }
    if (top >= 3 && sq_gettype(v, 3) == OT_TABLE) sq_push(v, 3);
    else sq_pushroottable(v);
    const bool ok = SQ_SUCCEEDED(sq_call(v, 1, SQFalse, SQTrue));
    sq_settop(v, top);
    sq_pushbool(v, ok ? SQTrue : SQFalse);
    return 1;
}

// __blocker(ox, oy, oz, mnx, mny, mnz, mxx, mxy, mxz, ax, ay, az, type, on)
SQInteger nat_blocker(HSQUIRRELVM v) {
    Host* h = host_of(v);
    float f[12];
    for (int i = 0; i < 12; ++i) f[i] = arg_float(v, 2 + i);
    if (h->spawn_blocker) h->spawn_blocker(f, f + 3, f + 6, f + 9, static_cast<int>(arg_int(v, 14)), arg_int(v, 15) != 0);
    return 0;
}

// __spawn_kv(cls, text): spawn_entity, or false when nobody takes it.
SQInteger nat_spawn_kv(HSQUIRRELVM v) {
    Host* h = host_of(v);
    if (!h->spawn_entity) {
        sq_pushbool(v, SQFalse);
        return 1;
    }
    h->spawn_entity(arg_str(v, 2), arg_str(v, 3));
    sq_pushbool(v, SQTrue);
    return 1;
}

// __pl(userid, what) -> number, or [x, y, z] for "origin".
SQInteger nat_pl(HSQUIRRELVM v) {
    Host* h = host_of(v);
    float o[3] = {0, 0, 0};
    const char* what = arg_str(v, 3);
    const float r = h->player_query ? h->player_query(static_cast<int>(arg_int(v, 2)), what, o) : 0.f;
    if (!strcmp(what, "origin")) {
        sq_newarray(v, 0);
        for (float c : o) {
            sq_pushfloat(v, c);
            sq_arrayappend(v, -2);
        }
    } else {
        sq_pushfloat(v, r);
    }
    return 1;
}

SQInteger nat_pl_name(HSQUIRRELVM v) {
    Host* h = host_of(v);
    const char* n = h->player_name ? h->player_name(static_cast<int>(arg_int(v, 2))) : nullptr;
    sq_pushstring(v, n ? n : "", -1);
    return 1;
}

// __director(name, arg = 0) -> number, or null if the game does not answer it yet.
SQInteger nat_director(HSQUIRRELVM v) {
    Host* h = host_of(v);
    bool known = false;
    const float r = h->director_call ? h->director_call(arg_str(v, 2), arg_float(v, 3), &known) : 0.f;
    if (known) sq_pushfloat(v, r);
    else sq_pushnull(v);
    return 1;
}

void bind(HSQUIRRELVM v, const char* name, SQFUNCTION f) {
    sq_pushstring(v, name, -1);
    sq_newclosure(v, f, 0);
    sq_setparamscheck(v, SQ_MATCHTYPEMASKSTRING, nullptr);
    sq_newslot(v, -3, SQFalse);
}

// The script side of the bindings: the entity handle class, Vector, and Entities, over the
// natives above. Handles are kept per index so the same entity is always the same object.
const char kPrelude[] = R"SQ(
class Vector {
    x = 0.0; y = 0.0; z = 0.0;
    constructor(a = 0.0, b = 0.0, c = 0.0) { x = a.tofloat(); y = b.tofloat(); z = c.tofloat(); }
    function Length() { return sqrt(x * x + y * y + z * z); }
    function LengthSqr() { return x * x + y * y + z * z; }
    function Length2D() { return sqrt(x * x + y * y); }
    function Length2DSqr() { return x * x + y * y; }
    function Dot(o) { return x * o.x + y * o.y + z * o.z; }
    function Cross(o) { return Vector(y * o.z - z * o.y, z * o.x - x * o.z, x * o.y - y * o.x); }
    function Norm() {
        local l = Length();
        if (l > 0) { x /= l; y /= l; z /= l; }
        return l;
    }
    function ToKVString() { return x + " " + y + " " + z; }
    function _add(o) { return Vector(x + o.x, y + o.y, z + o.z); }
    function _sub(o) { return Vector(x - o.x, y - o.y, z - o.z); }
    function _mul(k) { return Vector(x * k, y * k, z * k); }
    function _div(k) { return Vector(x / k, y / k, z / k); }
    function _unm() { return Vector(-x, -y, -z); }
    function _tostring() { return "(vector : (" + x + ", " + y + ", " + z + "))"; }
}

class CBaseEntity {
    _i = -1;
    constructor(i) { _i = i; }
    function GetEntityIndex() { return _i; }
    function IsValid() { return __ent_valid(_i); }
    function GetName() { return __ent_name(_i); }
    function GetClassname() { return __ent_class(_i); }
    function GetOrigin() { local o = __ent_origin(_i); return Vector(o[0], o[1], o[2]); }
    function GetScriptScope() { return __scope(_i); }
    function ValidateScriptScope() { __scope(_i); return true; }
    function GetPreTemplateName() { return __ent_name(_i); }
    function _tostring() { return "([" + _i + "] " + GetClassname() + ": " + GetName() + ")"; }
}

// v0.53.6 the survivors as players: userid 1 the player, 2.. the bots ([Obs] single player).
class CTerrorPlayer extends CBaseEntity {
    _uid = 0;
    constructor(uid) { _i = 100000 + uid; _uid = uid; }
    function IsValid() { return __pl(_uid, "valid") != 0; }
    function GetPlayerName() { return __pl_name(_uid); }
    function GetName() { return __pl_name(_uid); }
    function GetClassname() { return "player"; }
    function GetPlayerUserId() { return _uid; }
    function IsPlayer() { return true; }
    function IsSurvivor() { return true; }
    function GetZombieType() { return 9; }
    function IsDead() { return __pl(_uid, "dead") != 0; }
    function IsDying() { return false; }
    function IsIncapacitated() { return __pl(_uid, "incap") != 0; }
    function IsHangingFromLedge() { return false; }
    function GetHealth() { return __pl(_uid, "health").tointeger(); }
    function IsFakeClient() { return __pl(_uid, "bot") != 0; }
    function GetOrigin() { local o = __pl(_uid, "origin"); return Vector(o[0], o[1], o[2]); }
    function _tostring() { return "([" + _i + "] player: " + GetPlayerName() + ")"; }
}
::__players <- {};
function GetPlayerFromUserID(uid) {
    if (uid == null || __pl(uid, "valid") == 0) return null;
    if (!(uid in ::__players)) ::__players[uid] <- CTerrorPlayer(uid);
    return ::__players[uid];
}
function PlayerInstanceFromIndex(i) { return GetPlayerFromUserID(i); }
function GetListenServerHost() { return GetPlayerFromUserID(1); }

::__handles <- {};
function __handle(i) {
    if (i < 0) return null;
    if (!(i in ::__handles)) ::__handles[i] <- CBaseEntity(i);
    return ::__handles[i];
}

::__scopes <- {};
function __scope(i) {
    if (!(i in ::__scopes)) {
        local s = {};
        s.setdelegate(getroottable());
        s.self <- __handle(i);
        s.__vname <- "ent" + i;
        ::__scopes[i] <- s;
    }
    return ::__scopes[i];
}

class CEntities {
    function First() { return __handle(__ent_find_class(0, "*")); }
    function Next(prev) { return __handle(__ent_find_class(prev ? prev._i + 1 : 0, "*")); }
    function FindByName(prev, name) { return __handle(__ent_find_name(prev ? prev._i + 1 : 0, name)); }
    function FindByClassname(prev, cls) { return __handle(__ent_find_class(prev ? prev._i + 1 : 0, cls)); }
    function __by_key(prev, key, val) {
        local i = __ent_find_class(prev ? prev._i + 1 : 0, "*");
        while (i >= 0) {
            if (__ent_key(i, key).tolower() == val.tolower()) return __handle(i);
            i = __ent_find_class(i + 1, "*");
        }
        return null;
    }
    function FindByModel(prev, model) { return __by_key(prev, "model", model); }
    function FindByTarget(prev, target) { return __by_key(prev, "target", target); }
    function FindInSphere(prev, pos, radius) {
        local i = __ent_find_class(prev ? prev._i + 1 : 0, "*");
        while (i >= 0) {
            local h = __handle(i);
            if ((h.GetOrigin() - pos).LengthSqr() <= radius * radius) return h;
            i = __ent_find_class(i + 1, "*");
        }
        return null;
    }
    function FindByClassnameWithin(prev, cls, pos, radius) {
        local i = __ent_find_class(prev ? prev._i + 1 : 0, cls);
        while (i >= 0) {
            local h = __handle(i);
            if ((h.GetOrigin() - pos).LengthSqr() <= radius * radius) return h;
            i = __ent_find_class(i + 1, cls);
        }
        return null;
    }
    function FindByNameWithin(prev, name, pos, radius) {
        local i = __ent_find_name(prev ? prev._i + 1 : 0, name);
        while (i >= 0) {
            local h = __handle(i);
            if ((h.GetOrigin() - pos).LengthSqr() <= radius * radius) return h;
            i = __ent_find_name(i + 1, name);
        }
        return null;
    }
    function FindByNameNearest(name, pos, radius) {
        local best = null, bd = radius * radius, i = __ent_find_name(0, name);
        while (i >= 0) {
            local h = __handle(i), d = (h.GetOrigin() - pos).LengthSqr();
            if (d <= bd) { bd = d; best = h; }
            i = __ent_find_name(i + 1, name);
        }
        return best;
    }
    function FindByClassnameNearest(cls, pos, radius) {
        local best = null, bd = radius * radius, i = __ent_find_class(0, cls);
        while (i >= 0) {
            local h = __handle(i), d = (h.GetOrigin() - pos).LengthSqr();
            if (d <= bd) { bd = d; best = h; }
            i = __ent_find_class(i + 1, cls);
        }
        return best;
    }
}
::Entities <- CEntities();

// [Bin] the game's script constants (server.dll registers them by name with these values;
// a few the register held are the next in their list: 1, and INFECTED_FLAG_CANT_HEAR 16384).
::SPAWN_NO_PREFERENCE <- -1; ::SPAWN_ANYWHERE <- 0; ::SPAWN_BEHIND_SURVIVORS <- 1;
::SPAWN_NEAR_IT_VICTIM <- 2; ::SPAWN_SPECIALS_IN_FRONT_OF_SURVIVORS <- 3; ::SPAWN_SPECIALS_ANYWHERE <- 4;
::SPAWN_FAR_AWAY_FROM_SURVIVORS <- 5; ::SPAWN_ABOVE_SURVIVORS <- 6; ::SPAWN_IN_FRONT_OF_SURVIVORS <- 7;
::SPAWN_VERSUS_FINALE_DISTANCE <- 8; ::SPAWN_LARGE_VOLUME <- 9; ::SPAWN_NEAR_POSITION <- 10;
::ZOMBIE_WITCH <- 7; ::ZOMBIE_TANK <- 8; ::LADDER_UP <- 0; ::LADDER_DOWN <- 1; ::NAV_NORTH <- 0;
::NAV_EAST <- 1; ::NAV_SOUTH <- 2; ::NAV_WEST <- 3; ::SCRIPTED_SPAWN_FINALE <- 0;
::SCRIPTED_SPAWN_SURVIVORS <- 1; ::SCRIPTED_SPAWN_BATTLEFIELD <- 2; ::SCRIPTED_SPAWN_POSITIONAL <- 3;
::SCRIPT_SHUTDOWN_MANUAL <- 0; ::SCRIPT_SHUTDOWN_ROUND_RESTART <- 1; ::SCRIPT_SHUTDOWN_TEAM_SWAP <- 2;
::SCRIPT_SHUTDOWN_LEVEL_TRANSITION <- 3; ::SCRIPT_SHUTDOWN_EXIT_GAME <- 4; ::STAGE_NONE <- 9;
::STAGE_PANIC <- 0; ::STAGE_TANK <- 1; ::STAGE_CLEAROUT <- 4; ::STAGE_DELAY <- 2; ::STAGE_ESCAPE <- 7;
::STAGE_SETUP <- 5; ::STAGE_RESULTS <- 8; ::HUD_PRINTNOTIFY <- 1; ::HUD_PRINTCONSOLE <- 2;
::HUD_PRINTTALK <- 3; ::HUD_PRINTCENTER <- 4; ::HUD_RIGHT_TOP <- 4; ::HUD_RIGHT_BOT <- 5; ::HUD_MID_TOP <- 2;
::HUD_MID_BOT <- 3; ::SPAWN_BATTLEFIELD <- 2; ::SPAWN_POSITIONAL <- 3;
::INFECTED_FLAG_CANT_SEE_SURVIVORS <- 8192; ::INFECTED_FLAG_CANT_HEAR_SURVIVORS <- 16384;
::INFECTED_FLAG_CANT_FEEL_SURVIVORS <- 32768; ::DMG_HEADSHOT <- 1073741824; ::DMG_BULLET <- 2;
::DMG_BUCKSHOT <- 536870912; ::DMG_MELEE <- 2097152; ::DMG_STUMBLE <- 33554432; ::DMG_BLAST <- 64;
::DMG_BLAST_SURFACE <- 134217728; ::DMG_BURN <- 8; ::BOT_QUERY_NOTARGET <- 1; ::ZOMBIE_NORMAL <- 0;
::ZOMBIE_SMOKER <- 1; ::ZOMBIE_BOOMER <- 2; ::ZOMBIE_HUNTER <- 3; ::ZOMBIE_SPITTER <- 4;
::ZOMBIE_JOCKEY <- 1; ::ZOMBIE_CHARGER <- 6; ::ZSPAWN_MOB <- 10; ::ZSPAWN_WITCHBRIDE <- 11;
::ZSPAWN_MUDMEN <- 12; ::SPAWNDIR_N <- 1; ::SPAWNDIR_NE <- 2; ::SPAWNDIR_E <- 4; ::SPAWNDIR_SE <- 8;
::SPAWNDIR_S <- 16; ::SPAWNDIR_SW <- 32; ::SPAWNDIR_W <- 64; ::SPAWNDIR_NW <- 128; ::BOT_CMD_MOVE <- 1;
::BOT_CMD_ATTACK <- 0; ::BOT_CMD_RETREAT <- 2; ::BOT_CMD_RESET <- 3; ::TRACE_MASK_ALL <- -1;
::TRACE_MASK_VISION <- 33579073; ::TRACE_MASK_PLAYER_SOLID <- 33636363; ::TRACE_MASK_NPC_SOLID <- 33701899;
::TRACE_MASK_SHOT <- 1174421507; ::TRACE_MASK_VISIBLE_AND_NPCS <- 33579137; ::ALLOW_BASH_ALL <- 0;
::ALLOW_BASH_PUSHONLY <- 1; ::ALLOW_BASH_NONE <- 2; ::BOT_CANT_SEE <- 1; ::BOT_CANT_HEAR <- 2;
::BOT_CANT_FEEL <- 4; ::IN_ATTACK <- 1; ::IN_JUMP <- 2; ::IN_DUCK <- 4; ::IN_FORWARD <- 8; ::IN_BACK <- 16;
::IN_USE <- 32; ::IN_CANCEL <- 64; ::IN_LEFT <- 512; ::IN_RIGHT <- 1024; ::IN_ATTACK2 <- 2048;
::IN_RELOAD <- 8192; ::UPGRADE_INCENDIARY_AMMO <- 0; ::UPGRADE_EXPLOSIVE_AMMO <- 1;
::UPGRADE_LASER_SIGHT <- 2; ::FINALE_GAUNTLET_1 <- 0; ::FINALE_HORDE_ATTACK_1 <- 1;
::FINALE_HALFTIME_BOSS <- 2; ::FINALE_GAUNTLET_2 <- 3; ::FINALE_HORDE_ATTACK_2 <- 4;
::FINALE_FINAL_BOSS <- 5; ::FINALE_HORDE_ESCAPE <- 6; ::FINALE_CUSTOM_PANIC <- 7; ::FINALE_CUSTOM_TANK <- 8;
::FINALE_CUSTOM_SCRIPTED <- 9; ::FINALE_CUSTOM_DELAY <- 10; ::FINALE_CUSTOM_CLEAROUT <- 11;
::FINALE_GAUNTLET_START <- 12; ::FINALE_GAUNTLET_HORDE <- 13; ::FINALE_GAUNTLET_HORDE_BONUSTIME <- 14;
::FINALE_GAUNTLET_BOSS_INCOMING <- 15; ::FINALE_GAUNTLET_BOSS <- 16; ::FINALE_GAUNTLET_ESCAPE <- 17;

// [Bin]/[Data] the director's script scopes: DirectorScript (director_base), its MapScript
// (the map's script; g_MapScript) and that one's LocalScript (BeginScript's).
::DirectorScript <- {};
::MapScript <- { DirectorOptions = {} };  // the game makes it even for maps with no map script
::g_MapScript <- ::MapScript;
::DirectorScript.MapScript <- ::MapScript;
::g_RoundState <- {};
::g_MapName <- "";
::g_BaseMode <- "coop";
::__difficulty <- 1;
function GetDifficulty() { return ::__difficulty; }
function IsModelPrecached(m) { return true; }
function developer() { return 0; }  // the "developer" cvar: off in a release game

// Script APIs not bound yet: calling one logs it and returns 0, so the rest of the script
// (its DirectorOptions above all) still runs.
function __unbound(api) {
    local t = {};
    t.setdelegate({ _get = function(k) { return function(...) { ::printl(api + "." + k + "(): not bound yet"); return 0; } } });
    return t;
}
::Director <- __unbound("Director");
// [Obs] single player: one human survivor, no versus, no player infected.
::Director.IsSinglePlayerGame <- function() { return true; }
// v0.53.2: the calls the game answers (main.cpp's director_call); names as the game's.
function __dircall(name, asbool) {
    return function(arg = 0) {
        local r = ::__director(name, arg);
        if (r == null) { ::printl("Director." + name + "(): not bound yet"); return 0; }
        return asbool ? r != 0 : r;
    }
}
foreach (n in ["ResetMobTimer", "PlayMegaMobWarningSounds", "ForceNextStage", "GetCommonInfectedCount",
               "GetPendingMobCount", "GetFurthestSurvivorFlow", "GetAveragedSurvivorSpeed"])
    ::Director[n] <- __dircall(n, false);
foreach (n in ["IsTankInPlay", "IsAnySurvivorInCombat"])
    ::Director[n] <- __dircall(n, true);
::Director.GetMapName <- function() { return ::g_MapName; }
::Director.GetGameModeBase <- function() { return "coop"; }
::Director.IsSessionStartMap <- function() { return false; }
::Director.HasAnySurvivorLeftSafeArea <- function() { return ::__left_safe_area; }
::Director.GetGameMode <- function() { return "coop"; }
::Director.IsPlayingOnConsole <- function() { return false; }
::__left_safe_area <- false;
function HasPlayerControlledZombies() { return false; }
function IsMissionFinalMap() { return ::__final_map; }
::__final_map <- false;
::NavMesh <- __unbound("NavMesh");
::EntityGroup <- {};
// v0.53.3 Convars: the values scripts read and set. [Bin] defaults the campaign scripts read.
::__cvars <- { survivor_max_incapacitated_count = 2.0 };
::Convars <- {
    function GetFloat(n) { return (n in ::__cvars) ? ::__cvars[n].tofloat() : null; }
    function GetStr(n) { return (n in ::__cvars) ? ::__cvars[n].tostring() : null; }
    function SetValue(n, val) { ::__cvars[n] <- val; }
};
::NetProps <- __unbound("NetProps");
::StringToFile <- function(...) { return null; }
::FileToString <- function(...) { return null; }

// v0.53.4 game events: the game's __CollectEventCallbacks gathers a scope's OnGameEvent_<name>
// functions into GameEventCallbacks; the game then calls them with the event's fields.
::GameEventCallbacks <- {};
function RegisterScriptGameEventListener(name) {}
function __CollectEventCallbacks(scope, prefix, tname, reg) {
    if (!(tname in getroottable())) getroottable()[tname] <- {};
    local t = getroottable()[tname];
    foreach (k, v in scope) {
        if (typeof v != "function" || k.find(prefix) != 0) continue;
        local ev = k.slice(prefix.len());
        if (!(ev in t)) t[ev] <- [];
        t[ev].append(v.bindenv(scope));
        reg(ev);
    }
}
function __FireGameEvent(ev, params) {
    if (!(ev in ::GameEventCallbacks)) return;
    foreach (f in ::GameEventCallbacks[ev]) {
        try { f(params); } catch (e) { ::printl("OnGameEvent_" + ev + ": " + e); }
    }
}

// v0.53.4 SpawnEntityFromTable: env_physics_blocker becomes a collision box; other classes
// are not made at run time yet (logged).
function __v(x) {
    if (x == null) return Vector();
    if (typeof x == "string") { local p = split(x, " "); return Vector(p[0].tofloat(), p[1].tofloat(), p[2].tofloat()); }
    return x;
}
function SpawnEntityFromTable(cls, t) {
    if (cls == "env_physics_blocker") {
        local o = __v(("origin" in t) ? t.origin : null);
        local mn = __v(("mins" in t) ? t.mins : (("boxmins" in t) ? t.boxmins : null));
        local mx = __v(("maxs" in t) ? t.maxs : (("boxmaxs" in t) ? t.boxmaxs : null));
        local an = __v(("angles" in t) ? t.angles : null);
        local bt = ("BlockType" in t) ? t.BlockType.tointeger() : 0;
        local on = ("initialstate" in t) ? t.initialstate.tointeger() : 1;
        __blocker(o.x, o.y, o.z, mn.x, mn.y, mn.z, mx.x, mx.y, mx.z, an.x, an.y, an.z, bt, on);
        return null;
    }
    if (cls == "trigger_auto_crouch") {  // v0.53.5: a trigger volume (kind 1)
        local o = __v(("origin" in t) ? t.origin : null);
        local mn = __v(("mins" in t) ? t.mins : null);
        local mx = __v(("maxs" in t) ? t.maxs : null);
        __blocker(o.x, o.y, o.z, mn.x, mn.y, mn.z, mx.x, mx.y, mx.z, 0, 0, 0, -1, 1);
        return null;
    }
    // v0.53.6: the rest go to the converter, which writes them into the map entities.
    local kv = "";
    foreach (k, val in t) {
        local s = (typeof val == "instance" && val instanceof ::Vector) ? val.ToKVString() : val.tostring();
        kv += "\"" + k + "\" \"" + s + "\"\n";
    }
    if (__spawn_kv(cls, kv)) return null;
    // At run time: props and decals were written into the map by the converter.
    if (cls.find("prop_") == 0 || cls == "infodecal") return null;
    ::printl("SpawnEntityFromTable(" + cls + "): not made at run time yet");
    return null;
}

function DoEntFire(target, action, value, delay, activator, caller) { EntFire(target, action, value, delay); }
function DoIncludeScript(name, scope) { return IncludeScript(name, scope); }
)SQ";

}  // namespace

void Host::say(const char* fmt, ...) const {
    if (!log) return;
    char buf[1024];
    va_list a;
    va_start(a, fmt);
    vsnprintf(buf, sizeof buf, fmt, a);
    va_end(a);
    log(buf);
}

bool Host::init(ent::System* ents) {
    shutdown();
    ents_ = ents;
    HSQUIRRELVM v = sq_open(1024);
    if (!v) {
        say("script: the VM could not start");
        return false;
    }
    vm_ = v;
    sq_setforeignptr(v, this);
    sq_setprintfunc(v, print_fn, print_fn);
    sq_setcompilererrorhandler(v, compile_error);
    sqstd_seterrorhandlers(v);  // runtime errors with a call stack, through print_fn
    sq_pushroottable(v);
    sqstd_register_mathlib(v);
    sqstd_register_stringlib(v);
    bind(v, "print", nat_print);
    bind(v, "printl", nat_print);
    bind(v, "Msg", nat_print);
    bind(v, "Time", nat_time);
    bind(v, "FrameTime", nat_frame_time);
    bind(v, "RandomInt", nat_random_int);
    bind(v, "RandomFloat", nat_random_float);
    bind(v, "EntFire", nat_ent_fire);
    bind(v, "IncludeScript", nat_include);
    bind(v, "__ent_find_name", nat_ent_find_name);
    bind(v, "__ent_find_class", nat_ent_find_class);
    bind(v, "__ent_count", nat_ent_count);
    bind(v, "__ent_valid", nat_ent_valid);
    bind(v, "__ent_name", nat_ent_name);
    bind(v, "__ent_class", nat_ent_class);
    bind(v, "__ent_origin", nat_ent_origin);
    bind(v, "__ent_key", nat_ent_key);
    bind(v, "__director", nat_director);
    bind(v, "__blocker", nat_blocker);
    bind(v, "__spawn_kv", nat_spawn_kv);
    bind(v, "__pl", nat_pl);
    bind(v, "__pl_name", nat_pl_name);
    sq_pop(v, 1);
    if (!run_code(kPrelude)) {
        say("script: the bindings' prelude failed");
        shutdown();
        return false;
    }
    say("script: VM ready (%s)", SQUIRREL_VERSION);
    return true;
}

void Host::shutdown() {
    if (vm_) sq_close(static_cast<HSQUIRRELVM>(vm_));
    vm_ = nullptr;
}

bool Host::push_scope(int e) {
    HSQUIRRELVM v = static_cast<HSQUIRRELVM>(vm_);
    if (e < 0) {
        sq_pushroottable(v);
        return true;
    }
    // __scope(e) from the root.
    sq_pushroottable(v);
    sq_pushstring(v, "__scope", -1);
    if (SQ_FAILED(sq_get(v, -2))) {
        sq_pop(v, 1);
        return false;
    }
    sq_pushroottable(v);
    sq_pushinteger(v, e);
    if (SQ_FAILED(sq_call(v, 2, SQTrue, SQTrue))) {
        sq_pop(v, 2);
        return false;
    }
    sq_remove(v, -2);  // the closure
    sq_remove(v, -2);  // the root
    return true;
}

bool Host::run_code(const char* code, int e) {
    if (!vm_) return false;
    HSQUIRRELVM v = static_cast<HSQUIRRELVM>(vm_);
    const SQInteger top = sq_gettop(v);
    char where[32];
    snprintf(where, sizeof where, e < 0 ? "code" : "code (ent %d)", e);
    if (SQ_FAILED(sq_compilebuffer(v, code, static_cast<SQInteger>(strlen(code)), where, SQTrue))) {
        sq_settop(v, top);
        return false;
    }
    if (!push_scope(e)) {
        sq_settop(v, top);
        return false;
    }
    const bool ok = SQ_SUCCEEDED(sq_call(v, 1, SQFalse, SQTrue));
    sq_settop(v, top);
    return ok;
}

bool Host::run_file(const char* name, int e) {
    if (!vm_ || !read_file) return false;
    std::string rel = name;
    if (rel.size() < 4 || rel.compare(rel.size() - 4, 4, ".nut") != 0) rel += ".nut";
    std::string src;
    if (!read_file(rel.c_str(), &src)) {
        say("script: %s: not found", rel.c_str());
        return false;
    }
    HSQUIRRELVM v = static_cast<HSQUIRRELVM>(vm_);
    const SQInteger top = sq_gettop(v);
    if (SQ_FAILED(sq_compilebuffer(v, src.c_str(), static_cast<SQInteger>(src.size()), rel.c_str(), SQTrue)) || !push_scope(e)) {
        sq_settop(v, top);
        return false;
    }
    const bool ok = SQ_SUCCEEDED(sq_call(v, 1, SQFalse, SQTrue));
    sq_settop(v, top);
    if (ok) say("script: ran %s%s", rel.c_str(), e >= 0 ? " (entity scope)" : "");
    return ok;
}

bool Host::call(const char* fn, int e) {
    if (!vm_) return false;
    HSQUIRRELVM v = static_cast<HSQUIRRELVM>(vm_);
    const SQInteger top = sq_gettop(v);
    if (!push_scope(e)) return false;
    sq_pushstring(v, fn, -1);
    if (SQ_FAILED(sq_get(v, -2)) || sq_gettype(v, -1) != OT_CLOSURE) {
        sq_settop(v, top);
        return false;
    }
    sq_push(v, -2);  // "this": the scope
    const bool ok = SQ_SUCCEEDED(sq_call(v, 1, SQFalse, SQTrue));
    sq_settop(v, top);
    return ok;
}

bool Host::run_file_into(const char* name, const char* table) {
    if (!vm_ || !read_file) return false;
    std::string rel = name;
    if (rel.size() < 4 || rel.compare(rel.size() - 4, 4, ".nut") != 0) rel += ".nut";
    std::string src;
    if (!read_file(rel.c_str(), &src)) return false;
    HSQUIRRELVM v = static_cast<HSQUIRRELVM>(vm_);
    const SQInteger top = sq_gettop(v);
    sq_pushroottable(v);
    sq_pushstring(v, table, -1);
    sq_newtable(v);
    sq_pushroottable(v);
    sq_setdelegate(v, -2);
    sq_newslot(v, -3, SQFalse);  // root.<table> = {}
    sq_settop(v, top);
    if (!strcmp(table, "MapScript")) run_code("::g_MapScript <- ::MapScript; ::DirectorScript.MapScript <- ::MapScript;");
    if (!strcmp(table, "LocalScript"))
        run_code("if (\"MapScript\" in getroottable()) { ::LocalScript.setdelegate(::MapScript); ::MapScript.LocalScript <- ::LocalScript; }");
    if (SQ_FAILED(sq_compilebuffer(v, src.c_str(), static_cast<SQInteger>(src.size()), rel.c_str(), SQTrue))) {
        sq_settop(v, top);
        return false;
    }
    sq_pushroottable(v);
    sq_pushstring(v, table, -1);
    sq_get(v, -2);
    sq_remove(v, -2);  // closure, table
    const bool ok = SQ_SUCCEEDED(sq_call(v, 1, SQFalse, SQTrue));
    sq_settop(v, top);
    say("script: %s %s into %s", ok ? "ran" : "FAILED", rel.c_str(), table);
    return ok;
}

void Host::set_map(const char* map, int difficulty) {
    char b[192];
    snprintf(b, sizeof b, "::g_MapName <- \"%s\"; ::__difficulty <- %d;", map, difficulty);
    run_code(b);
}

std::string Host::read_string(const char* table, const char* key) {
    if (!vm_) return "";
    HSQUIRRELVM v = static_cast<HSQUIRRELVM>(vm_);
    const SQInteger top = sq_gettop(v);
    std::string r;
    sq_pushroottable(v);
    sq_pushstring(v, table, -1);
    if (SQ_SUCCEEDED(sq_rawget(v, -2)) && sq_gettype(v, -1) == OT_TABLE) {
        sq_pushstring(v, "DirectorOptions", -1);
        if (SQ_SUCCEEDED(sq_rawget(v, -2)) && sq_gettype(v, -1) == OT_TABLE) {
            sq_pushstring(v, key, -1);
            const SQChar* s = nullptr;
            if (SQ_SUCCEEDED(sq_get(v, -2)) && sq_gettype(v, -1) == OT_STRING && SQ_SUCCEEDED(sq_getstring(v, -1, &s)) && s) r = s;
        }
    }
    sq_settop(v, top);
    return r;
}

bool Host::call_in(const char* table, const char* fn, int nargs, int a, int b) {
    if (!vm_) return false;
    HSQUIRRELVM v = static_cast<HSQUIRRELVM>(vm_);
    const SQInteger top = sq_gettop(v);
    sq_pushroottable(v);
    sq_pushstring(v, table, -1);
    if (SQ_FAILED(sq_rawget(v, -2)) || sq_gettype(v, -1) != OT_TABLE) {
        sq_settop(v, top);
        return false;
    }
    sq_pushstring(v, fn, -1);
    if (SQ_FAILED(sq_rawget(v, -2)) || sq_gettype(v, -1) != OT_CLOSURE) {
        sq_settop(v, top);
        return false;
    }
    sq_push(v, -2);  // this: the table
    if (nargs > 0) sq_pushinteger(v, a);
    if (nargs > 1) sq_pushinteger(v, b);
    const bool ok = SQ_SUCCEEDED(sq_call(v, 1 + nargs, SQFalse, SQTrue));
    sq_settop(v, top);
    return ok;
}

void Host::fire_event(const char* name, const char* params) {
    std::string code = std::string("__FireGameEvent(\"") + name + "\", " + (params && *params ? params : "{}") + ");";
    run_code(code.c_str());
}

void Host::clear_table(const char* table) {
    if (!vm_) return;
    HSQUIRRELVM v = static_cast<HSQUIRRELVM>(vm_);
    const SQInteger top = sq_gettop(v);
    sq_pushroottable(v);
    sq_pushstring(v, table, -1);
    sq_deleteslot(v, -2, SQFalse);
    sq_settop(v, top);
}

bool Host::read_numbers(const char* table, const char* const* names, int n, float* out, bool* has) {
    for (int i = 0; i < n; ++i) has[i] = false;
    if (!vm_) return false;
    HSQUIRRELVM v = static_cast<HSQUIRRELVM>(vm_);
    const SQInteger top = sq_gettop(v);
    sq_pushroottable(v);
    sq_pushstring(v, table, -1);
    if (SQ_FAILED(sq_rawget(v, -2)) || sq_gettype(v, -1) != OT_TABLE) {
        sq_settop(v, top);
        return false;
    }
    sq_pushstring(v, "DirectorOptions", -1);
    if (SQ_FAILED(sq_rawget(v, -2)) || (sq_gettype(v, -1) != OT_TABLE && sq_gettype(v, -1) != OT_INSTANCE)) {
        sq_settop(v, top);
        return false;
    }
    for (int i = 0; i < n; ++i) {
        sq_pushstring(v, names[i], -1);
        // sq_get: values given by the table's delegate count too (the game's scripts set
        // some options through it).
        if (SQ_SUCCEEDED(sq_get(v, -2))) {
            SQFloat f;
            SQBool b;
            if (sq_gettype(v, -1) == OT_BOOL && SQ_SUCCEEDED(sq_getbool(v, -1, &b))) {
                out[i] = b ? 1.f : 0.f;
                has[i] = true;
            } else if (SQ_SUCCEEDED(sq_getfloat(v, -1, &f))) {
                out[i] = f;
                has[i] = true;
            }
            sq_poptop(v);
        }
    }
    sq_settop(v, top);
    return true;
}

void Host::spawn_entity_scripts() {
    if (!vm_ || !ents_) return;
    std::vector<int> spawned;
    for (uint32_t e = 0; e < ents_->count(); ++e) {
        if (!ents_->alive(static_cast<int>(e))) continue;
        const std::string files = ents_->value(static_cast<int>(e), "vscripts");
        if (files.empty()) continue;
        // [SDK] "vscripts": file names separated by spaces, run in order into the scope.
        size_t p = 0;
        while (p < files.size()) {
            while (p < files.size() && files[p] == ' ') ++p;
            size_t q = p;
            while (q < files.size() && files[q] != ' ') ++q;
            if (q > p) run_file(files.substr(p, q - p).c_str(), static_cast<int>(e));
            p = q;
        }
        spawned.push_back(static_cast<int>(e));
    }
    for (int e : spawned) call("OnPostSpawn", e);
}

void Host::run_entity_commands() {
    if (!vm_ || !ents_) return;
    std::vector<ent::ScriptCommand> cmds;
    cmds.swap(ents_->script_commands());
    for (const ent::ScriptCommand& c : cmds) {
        switch (c.kind) {
            case ent::ScriptCommand::Code: run_code(c.param.c_str(), c.entity); break;
            case ent::ScriptCommand::File: run_file(c.param.c_str(), c.entity); break;
            case ent::ScriptCommand::Call:
                if (!call(c.param.c_str(), c.entity)) say("script: CallScriptFunction %s: no such function", c.param.c_str());
                break;
        }
    }
}

}  // namespace vscript
