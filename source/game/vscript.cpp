// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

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

#include "convars.h"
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

// v1.0.6 GetFrameCount()
SQInteger nat_frame_count(HSQUIRRELVM v) {
    sq_pushinteger(v, host_of(v)->frame());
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

// v0.56.1 __ent_fire_from(target, input, value, delay, caller index): "!self" is the caller.
SQInteger nat_ent_fire_from(HSQUIRRELVM v) {
    Host* h = host_of(v);
    if (!h->ents()) return 0;
    h->ents()->post(arg_str(v, 2), arg_str(v, 3), arg_str(v, 4), arg_float(v, 5), static_cast<int>(arg_int(v, 6)));
    return 0;
}

// v0.56.1 __ent_spawn(cls, keyvalue text) -> index, or -1 (no entities: the converter's VM).
SQInteger nat_has_ents(HSQUIRRELVM v) {
    sq_pushbool(v, host_of(v)->ents() ? SQTrue : SQFalse);
    return 1;
}
SQInteger nat_ent_spawn(HSQUIRRELVM v) {
    Host* h = host_of(v);
    sq_pushinteger(v, h->ents() ? h->ents()->spawn(arg_str(v, 2), arg_str(v, 3)) : -1);
    return 1;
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

// v1.0.6 __pl_set(userid, what, value)
SQInteger nat_pl_set(HSQUIRRELVM v) {
    Host* h = host_of(v);
    if (h->player_set) h->player_set(static_cast<int>(arg_int(v, 2)), arg_str(v, 3), arg_float(v, 4));
    return 0;
}

// v1.0.6 __pl_sound(userid, sound, on)
SQInteger nat_pl_sound(HSQUIRRELVM v) {
    Host* h = host_of(v);
    if (h->player_sound) h->player_sound(static_cast<int>(arg_int(v, 2)), arg_str(v, 3), arg_int(v, 4) != 0);
    return 0;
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

// v0.56.0: __cvar_get(name) -> the value as a string, or null if nothing set it (cvar::get);
// __cvar_set(name, value string).
SQInteger nat_cvar_get(HSQUIRRELVM v) {
    const char* r = cvar::get(arg_str(v, 2));
    if (r) sq_pushstring(v, r, -1);
    else sq_pushnull(v);
    return 1;
}
SQInteger nat_cvar_set(HSQUIRRELVM v) {
    cvar::set(arg_str(v, 2), arg_str(v, 3));
    return 0;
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
    // v0.56.1 [SDK] the entity's "angles" (pitch yaw roll) and its Kill input.
    function GetAngles() {
        local p = split(__ent_key(_i, "angles"), " ");
        return p.len() == 3 ? Vector(p[0].tofloat(), p[1].tofloat(), p[2].tofloat()) : Vector();
    }
    function Kill() { __ent_fire_from("!self", "Kill", "", 0, _i); }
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
    function IsHangingFromLedge() { return __pl(_uid, "ledge") != 0; }
    function GetHealth() { return __pl(_uid, "health").tointeger(); }
    // v1.0.6
    function GetMaxHealth() { return 100; }
    function SetHealth(h) { __pl_set(_uid, "health", h); }
    function GetHealthBuffer() { return __pl(_uid, "temp"); }
    function SetHealthBuffer(h) { __pl_set(_uid, "temp", h); }
    function SetReviveCount(n) { __pl_set(_uid, "revived", n); }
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
function IsPlayerABot(p) { return p.IsFakeClient(); }  // v1.0.6
function EmitSoundOnClient(sound, p) { __pl_sound(p._uid, sound, 1); }  // v1.0.6
function StopSoundOn(sound, p) { if (p instanceof CTerrorPlayer) __pl_sound(p._uid, sound, 0); }  // v1.0.6
function AddToScriptHelp(scope) {}  // v1.0.6 (the console's)
// v1.0.6 the survivors are in the world: before, as the map starts, a script finds none ([Obs] player_spawn comes after round_start).
::__players_in <- false;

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
        s.self <- i > 100000 ? GetPlayerFromUserID(i - 100000) : __handle(i);  // v1.0.6 a player's
        s.__vname <- "ent" + i;
        ::__scopes[i] <- s;
    }
    return ::__scopes[i];
}

// v0.56.1 [Bin] a logic_script's group (server.dll's CLogicScript, keys Group00..Group15): its
// scope gets EntityGroup, an array with one slot per key (the first entity of that name, or
// null when the key is empty or names nothing), MyEntityGroup (name -> entity) and
// MyEntityGroupArray (the same array); every member's own scope gets EntityGroup too.
function __make_entity_group(i) {
    local s = __scope(i), arr = [], byname = {};
    for (local g = 0; g < 16; ++g) {
        local name = __ent_key(i, format("Group%02d", g));
        local h = name.len() ? __handle(__ent_find_name(0, name)) : null;
        arr.append(h);
        if (h != null) {
            byname[name] <- h;
            __scope(h._i).EntityGroup <- arr;
        }
    }
    s.EntityGroup <- arr;
    s.MyEntityGroup <- byname;
    s.MyEntityGroupArray <- arr;
}

class CEntities {
    function First() { return __handle(__ent_find_class(0, "*")); }
    function Next(prev) { return __handle(__ent_find_class(prev ? prev._i + 1 : 0, "*")); }
    function FindByName(prev, name) { return __handle(__ent_find_name(prev ? prev._i + 1 : 0, name)); }
    function FindByClassname(prev, cls) {
        if (cls == "player") {  // v1.0.6
            for (local u = prev ? prev._uid + 1 : 1; ::__players_in && u <= 8; ++u)
                if (__pl(u, "valid") != 0) return GetPlayerFromUserID(u);
            return null;
        }
        return __handle(__ent_find_class(prev ? prev._i + 1 : 0, cls));
    }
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

// [Bin] the game's script constants (server.dll registers them by name with these values,
// 0x10276daa..0x10278a63; the ones set from a register: ecx 0, ebx 1, edi 5, esi as last set).
// v0.56.1: ZOMBIE_JOCKEY is 5 (edi), not 1; the HUD_*, TIMER_*, SPAWN_FINALE / SPAWN_SURVIVORS
// constants added (scriptedmode.nut's BaseScriptedDOTable needs SPAWN_SURVIVORS).
::HUD_LEFT_TOP <- 0; ::HUD_LEFT_BOT <- 1; ::HUD_TICKER <- 6; ::HUD_MID_BOX <- 9; ::HUD_FAR_LEFT <- 7;
::HUD_FAR_RIGHT <- 8; ::HUD_SCORE_TITLE <- 10; ::HUD_SCORE_1 <- 11; ::HUD_SCORE_2 <- 12; ::HUD_SCORE_3 <- 13;
::HUD_SCORE_4 <- 14; ::HUD_SPECIAL_TIMER0 <- 0; ::HUD_SPECIAL_TIMER1 <- 1; ::HUD_SPECIAL_TIMER2 <- 2;
::HUD_SPECIAL_TIMER3 <- 3; ::HUD_SPECIAL_COOLDOWN <- 4; ::HUD_SPECIAL_ROUNDTIME <- 5; ::HUD_SPECIAL_MAPNAME <- 6;
::HUD_SPECIAL_MODENAME <- 7; ::HUD_FLAG_PRESTR <- 1; ::HUD_FLAG_POSTSTR <- 2; ::HUD_FLAG_BEEP <- 4;
::HUD_FLAG_BLINK <- 8; ::HUD_FLAG_AS_TIME <- 16; ::HUD_FLAG_COUNTDOWN_WARN <- 32; ::HUD_FLAG_NOBG <- 64;
::HUD_FLAG_ALLOWNEGTIMER <- 128; ::HUD_FLAG_ALIGN_LEFT <- 256; ::HUD_FLAG_ALIGN_CENTER <- 512;
::HUD_FLAG_ALIGN_RIGHT <- 768; ::HUD_FLAG_TEAM_MASK <- 3072; ::HUD_FLAG_TEAM_SURVIVORS <- 1024;
::HUD_FLAG_TEAM_INFECTED <- 2048; ::HUD_FLAG_NOTVISIBLE <- 16384; ::TIMER_DISABLE <- 0; ::TIMER_COUNTUP <- 1;
::TIMER_COUNTDOWN <- 2; ::TIMER_STOP <- 3; ::TIMER_SET <- 4; ::SPAWN_FINALE <- 0; ::SPAWN_SURVIVORS <- 1;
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
::ZOMBIE_JOCKEY <- 5; ::ZOMBIE_CHARGER <- 6; ::ZSPAWN_MOB <- 10; ::ZSPAWN_WITCHBRIDE <- 11;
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
// (the map's script, and a finale's: <map>_finale), and that one's LocalScript (BeginScript's,
// a scripted stage's) and ChallengeScript (a mode's). v0.56.1 [Bin] server.dll keeps them as
// scopes whose parent is the one above (DirectorScript's is the root): a name not found in
// LocalScript is looked for in MapScript, and so on. LocalScript is emptied, not removed, when
// a script begins or ends (0x10266a90). [Ours] root slots of the same names point at them too.
function __reset_director_scopes() {
    ::DirectorScript <- {};
    ::DirectorScript.setdelegate(getroottable());
    local m = { DirectorOptions = {} };  // the game makes it even for maps with no map script
    m.setdelegate(::DirectorScript);
    ::DirectorScript.MapScript <- m;
    ::MapScript <- m;
    ::g_MapScript <- m;
    local c = {};
    c.setdelegate(m);
    m.ChallengeScript <- c;
    ::ChallengeScript <- c;
    __reset_local_script();
}
function __reset_local_script() {
    local l = {};
    l.setdelegate(::MapScript);
    ::MapScript.LocalScript <- l;
    ::LocalScript <- l;
}
__reset_director_scopes();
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
               "GetPendingMobCount", "GetFurthestSurvivorFlow", "GetAveragedSurvivorSpeed",
               "UserDefinedEvent1", "UserDefinedEvent2", "UserDefinedEvent3", "UserDefinedEvent4",
               "L4D1SurvivorGiveItem", "ForceSurvivalStart"])
    ::Director[n] <- __dircall(n, false);
foreach (n in ["IsTankInPlay", "IsAnySurvivorInCombat"])
    ::Director[n] <- __dircall(n, true);
::Director.GetMapName <- function() { return ::g_MapName; }
// v0.56.0 [Bin] the current mode (mp_gamemode) and its base from the mode table (set_mode).
::__game_mode <- "coop";
::__base_mode <- "coop";
::__pcz <- false;
::Director.GetGameModeBase <- function() { return ::__base_mode; }
::__session_begins <- false;  // v1.0.6
::Director.IsSessionStartMap <- function() { return ::__session_begins; }
::Director.HasAnySurvivorLeftSafeArea <- function() { return ::__left_safe_area; }
::Director.GetGameMode <- function() { return ::__game_mode; }
::Director.IsPlayingOnConsole <- function() { return false; }
::__left_safe_area <- false;
function HasPlayerControlledZombies() { return ::__pcz; }
function IsMissionFinalMap() { return ::__final_map; }
::__final_map <- false;
::NavMesh <- __unbound("NavMesh");
// v0.56.1 [Ours] our nav never blocks the rescue vehicle's areas, so there is nothing to unblock.
::NavMesh.UnblockRescueVehicleNav <- function() {}
::EntityGroup <- {};
// v0.53.3 Convars: the values scripts read and set. [Bin] defaults the campaign scripts read.
// v0.56.0: values come from the engine's store first (the game mode's convars, SetValue).
::__cvars <- { survivor_max_incapacitated_count = 2.0 };
::Convars <- {
    function GetFloat(n) {
        local s = ::__cvar_get(n);
        if (s != null) return s.tofloat();
        return (n in ::__cvars) ? ::__cvars[n].tofloat() : null;
    }
    function GetStr(n) {
        local s = ::__cvar_get(n);
        if (s != null) return s;
        return (n in ::__cvars) ? ::__cvars[n].tostring() : null;
    }
    function SetValue(n, val) {
        if (typeof val == "bool") val = val ? 1 : 0;
        ::__cvar_set(n, val.tostring());
    }
};
::NetProps <- __unbound("NetProps");
// v1.0.6 [SDK] of the players' networked fields those that the mutations' scripts read and set.
::__props <- { m_iHealth = "health", m_healthBuffer = "temp", m_currentReviveCount = "revived", m_bIsOnThirdStrike = "third",
               m_isGoingToDie = "fading", m_isIncapacitated = "incap", m_lifeState = "life" };
// ... and of the map's entities, by the key that sets them.
::__ent_props <- { m_szPopulation = "population", m_itemCount = "count", m_spawnflags = "spawnflags", m_bAllowIncapTouch = "allowincap" };
::NetProps.GetPropInt <- function(e, prop, ...) {
    if (e instanceof ::CTerrorPlayer) {
        if (prop in ::__props) return ::__pl(e._uid, ::__props[prop]).tointeger();
        if (prop == "m_iTeamNum") return 2;
    } else if (e != null && prop in ::__ent_props) {
        local s = ::__ent_key(e._i, ::__ent_props[prop]);
        return s.len() ? s.tointeger() : 0;
    }
    ::printl("NetProps.GetPropInt(" + prop + "): not bound yet");
    return 0;
}
::NetProps.GetPropString <- function(e, prop, ...) {
    if (e != null && !(e instanceof ::CTerrorPlayer) && prop in ::__ent_props) return ::__ent_key(e._i, ::__ent_props[prop]);
    ::printl("NetProps.GetPropString(" + prop + "): not bound yet");
    return "";
}
::NetProps.SetPropInt <- function(e, prop, val, ...) {
    if (e instanceof ::CTerrorPlayer && prop in ::__props) ::__pl_set(e._uid, ::__props[prop], val.tointeger());
    else ::printl("NetProps.SetPropInt(" + prop + "): not bound yet");
}
::StringToFile <- function(...) { return null; }
::FileToString <- function(...) { return null; }

// v0.53.4 game events: the game's __CollectEventCallbacks gathers a scope's OnGameEvent_<name>
// functions into GameEventCallbacks; the game then calls them with the event's fields.
// v1.0.6 [SDK] what it keeps is the scope, once for each event: the function is looked up when the event comes, the
// scope that came last is asked first, and one that has gone is forgotten.
::GameEventCallbacks <- {};
::ScriptEventCallbacks <- {};
// v0.56.1 [Bin] server.dll's built-in script: both callback tables start afresh
// (scriptedmode.nut's ScriptMode_Init calls it).
function ClearGameEventCallbacks() {
    ::GameEventCallbacks <- {};
    ::ScriptEventCallbacks <- {};
}
function RegisterScriptGameEventListener(name) {}
function __CollectEventCallbacks(scope, prefix, tname, reg) {
    if (!(tname in getroottable())) getroottable()[tname] <- {};
    local t = getroottable()[tname];
    foreach (k, v in scope) {
        if (typeof v != "function" || typeof k != "string" || k.find(prefix) != 0 || k.len() == prefix.len()) continue;
        local ev = k.slice(prefix.len());
        if (!(ev in t)) {
            t[ev] <- [];
            reg(ev);
        }
        local known = false;
        foreach (s in t[ev]) known = known || s == scope;  // (a weak reference read from an array is what it stands for)
        if (!known) t[ev].append(scope.weakref());
    }
}
// v1.0.6 [Bin] (0x10220e30) what the game calls it with: a scope whose script has just run.
function __CollectGameEventCallbacks(scope) {
    __CollectEventCallbacks(scope, "OnGameEvent_", "GameEventCallbacks", RegisterScriptGameEventListener);
    __CollectEventCallbacks(scope, "OnScriptEvent_", "ScriptEventCallbacks", RegisterScriptGameEventListener);
}
// v1.0.6 [Bin] (0x10266950) after each script of the director's: all four of its scopes. (Until now a mode's own functions
// were never collected.)
function __collect_director() {
    foreach (s in [::DirectorScript, ::MapScript, ::LocalScript, ::ChallengeScript]) __CollectGameEventCallbacks(s);
}
// v1.0.6 [Bin] a function of the options in force, asked by the game.
::__scripted_mode <- false;
function __ask_options(fn, arg) {
    if (!::__scripted_mode && fn != "AllowFallenSurvivorItem") return null;
    local f = null, o = null;
    try {
        o = ::DirectorScript.GetDirectorOptions();
        f = o[fn];
    } catch (e) { return null; }
    return typeof f == "function" ? f.call(o, arg) : null;
}
function __FireGameEvent(ev, params) {
    if (!(ev in ::GameEventCallbacks)) return;
    local l = ::GameEventCallbacks[ev];
    for (local i = l.len() - 1; i >= 0; --i) {
        if (i >= l.len()) continue;
        local s = l[i];
        if (s == null) {
            l.remove(i);
            continue;
        }
        try { s["OnGameEvent_" + ev](params); } catch (e) { ::printl("OnGameEvent_" + ev + ": " + e); }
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
    if (cls == "env_physics_blocker" && !__has_ents()) {  // (tests without a map's entities)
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
        if (k == "connections" && typeof val == "table") {
            // [SDK] connections = { Output = { cmd1 = "target<ESC>input<ESC>param<ESC>delay<ESC>times" } }
            foreach (out, cmds in val)
                foreach (c, line in cmds) kv += "\"" + out + "\" \"" + line + "\"\n";
            continue;
        }
        local s = (typeof val == "instance" && val instanceof ::Vector) ? val.ToKVString() : val.tostring();
        kv += "\"" + k + "\" \"" + s + "\"\n";
    }
    if (__spawn_kv(cls, kv)) return null;
    // v0.56.1: weapon spawns are made at run time (c14m2's finale spawns its gas cans).
    // v0.67.0 and the clips of the map fixes, which they name, switch and hang on things.
    if ((cls.len() > 7 && cls.slice(0, 7) == "weapon_") || cls == "env_physics_blocker" || cls == "env_player_blocker") {
        local i = __ent_spawn(cls, kv);
        if (i >= 0) return __handle(i);
    }
    // At run time: props and decals were written into the map by the converter.
    if (cls.find("prop_") == 0 || cls == "infodecal") return null;
    ::printl("SpawnEntityFromTable(" + cls + "): not made at run time yet");
    return null;
}

function DoEntFire(target, action, value, delay, activator, caller) {
    __ent_fire_from(target, action, value == null ? "" : value.tostring(), delay == null ? 0 : delay, caller == null ? -1 : caller._i);
}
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
    bind(v, "GetFrameCount", nat_frame_count);
    bind(v, "RandomInt", nat_random_int);
    bind(v, "RandomFloat", nat_random_float);
    bind(v, "EntFire", nat_ent_fire);
    bind(v, "__ent_fire_from", nat_ent_fire_from);
    bind(v, "__ent_spawn", nat_ent_spawn);
    bind(v, "__has_ents", nat_has_ents);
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
    bind(v, "__cvar_get", nat_cvar_get);
    bind(v, "__cvar_set", nat_cvar_set);
    bind(v, "__blocker", nat_blocker);
    bind(v, "__spawn_kv", nat_spawn_kv);
    bind(v, "__pl", nat_pl);
    bind(v, "__pl_name", nat_pl_name);
    bind(v, "__pl_set", nat_pl_set);
    bind(v, "__pl_sound", nat_pl_sound);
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
    if (e >= 0) run_code("__CollectGameEventCallbacks(this);", e);  // v1.0.6 [Bin] 0x10064591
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

void Host::reset_director_scopes() { run_code("__reset_director_scopes();"); }

std::string Host::read_root_string(const char* name) {
    if (!vm_) return "";
    HSQUIRRELVM v = static_cast<HSQUIRRELVM>(vm_);
    const SQInteger top = sq_gettop(v);
    std::string r;
    sq_pushroottable(v);
    sq_pushstring(v, name, -1);
    const SQChar* s = nullptr;
    if (SQ_SUCCEEDED(sq_rawget(v, -2)) && sq_gettype(v, -1) == OT_STRING && SQ_SUCCEEDED(sq_getstring(v, -1, &s)) && s) r = s;
    sq_settop(v, top);
    return r;
}

// v1.0.1 the options of a map's own script have director_base.nut's as their parent (GetDirectorOptions), and "in" does not
// look there: until now a finale's Tank had no music, and no finale its first.
std::string Host::finale_music(int number, int from, int to) {
    char code[640];
    snprintf(code, sizeof code,
             "::__finale_music <- \"\"; { local o = \"GetDirectorOptions\" in DirectorScript ? DirectorScript.GetDirectorOptions() : null, m = null;"
             " if (%d > 0) { try { m = o[\"A_CustomFinaleMusic%d\"]; } catch (e) {}; };"
             " if (m == null) { try { o.OnChangeFinaleStage(%d, %d); m = o.OnChangeFinaleMusic; } catch (e) {}; };"
             " if (m != null) ::__finale_music <- m.tostring(); }",
             number, number, from, to);
    return run_code(code) ? read_root_string("__finale_music") : std::string();
}

// v1.0.6 [Bin] (0x102799c0) scriptedmode.nut into MapScript, whose ScriptMode_Init loads the mode's own script and says
// whether there is one; the callbacks it clears are collected again.
void Host::begin_mode(const char* mode, const char* map) {
    run_file_into("scriptedmode", "MapScript");
    char b[320];
    snprintf(b, sizeof b,
             "::__scripted_mode <- (\"ScriptMode_Init\" in ::MapScript) && ::MapScript.ScriptMode_Init(\"%s\", \"%s\"); __collect_director();"
             " printl(\"scriptedmode: %s \" + (::__scripted_mode ? \"is\" : \"is not\") + \" a scripted mode\");",
             mode, map, mode);
    run_code(b);
}

bool Host::run_file_into(const char* name, const char* table) {
    if (!vm_ || !read_file) return false;
    // v0.56.1 [Bin] LocalScript is emptied first (a script beginning); the other scopes keep
    // what they have and the file runs into them (MapScript: the map's script, then a finale's).
    if (!strcmp(table, "LocalScript")) run_code("__reset_local_script();");
    std::string rel = name;
    if (rel.size() < 4 || rel.compare(rel.size() - 4, 4, ".nut") != 0) rel += ".nut";
    std::string src;
    if (!read_file(rel.c_str(), &src)) return false;
    HSQUIRRELVM v = static_cast<HSQUIRRELVM>(vm_);
    const SQInteger top = sq_gettop(v);
    sq_pushroottable(v);
    sq_pushstring(v, table, -1);
    if (SQ_FAILED(sq_rawget(v, -2)) || sq_gettype(v, -1) != OT_TABLE) {
        sq_settop(v, top);
        return false;
    }
    sq_settop(v, top);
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
    run_code("__collect_director();");  // v1.0.6
    return ok;
}

void Host::set_mode(const char* mode, const char* base, bool player_controlled_zombies) {
    char b[256];
    snprintf(b, sizeof b, "::__game_mode <- \"%s\"; ::__base_mode <- \"%s\"; ::g_BaseMode <- \"%s\"; ::__pcz <- %s;", mode, base, base,
             player_controlled_zombies ? "true" : "false");
    run_code(b);
}

void Host::set_map(const char* map, int difficulty, bool begins) {
    char b[224];
    snprintf(b, sizeof b, "::g_MapName <- \"%s\"; ::__difficulty <- %d; ::__session_begins <- %s;", map, difficulty, begins ? "true" : "false");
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

bool Host::call_in(const char* table, const char* fn, int nargs, int a, int b, bool parents) {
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
    if (SQ_FAILED(parents ? sq_get(v, -2) : sq_rawget(v, -2)) || sq_gettype(v, -1) != OT_CLOSURE) {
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

Host::Answer Host::ask(const char* fn, const char* about, int number, float* value, std::string* text) {
    if (!vm_) return Answer::None;
    HSQUIRRELVM v = static_cast<HSQUIRRELVM>(vm_);
    const SQInteger top = sq_gettop(v);
    Answer r = Answer::None;
    sq_pushroottable(v);
    sq_pushstring(v, "__ask_options", -1);
    if (SQ_SUCCEEDED(sq_rawget(v, -2))) {
        sq_pushroottable(v);
        sq_pushstring(v, fn, -1);
        if (about) sq_pushstring(v, about, -1);
        else sq_pushinteger(v, number);
        if (SQ_SUCCEEDED(sq_call(v, 3, SQTrue, SQTrue))) {
            const SQChar* s = nullptr;
            SQFloat f = 0;
            SQBool b = SQFalse;
            if (sq_gettype(v, -1) == OT_STRING && SQ_SUCCEEDED(sq_getstring(v, -1, &s)) && s) {
                r = Answer::Text;
                if (text) *text = s;
            } else if (sq_gettype(v, -1) == OT_BOOL && SQ_SUCCEEDED(sq_getbool(v, -1, &b))) {
                r = Answer::Number;
                if (value) *value = b ? 1.f : 0.f;
            } else if (SQ_SUCCEEDED(sq_getfloat(v, -1, &f))) {
                r = Answer::Number;
                if (value) *value = f;
            }
        }
    }
    sq_settop(v, top);
    return r;
}

bool Host::hears(const char* event) {
    if (!vm_) return false;
    HSQUIRRELVM v = static_cast<HSQUIRRELVM>(vm_);
    const SQInteger top = sq_gettop(v);
    sq_pushroottable(v);
    sq_pushstring(v, "GameEventCallbacks", -1);
    bool r = false;
    if (SQ_SUCCEEDED(sq_rawget(v, -2)) && sq_gettype(v, -1) == OT_TABLE) {
        sq_pushstring(v, event, -1);
        r = SQ_SUCCEEDED(sq_rawget(v, -2));
    }
    sq_settop(v, top);
    return r;
}

void Host::fire_event(const char* name, const char* params) {
    if (!hears(name)) return;  // v1.0.6 (nothing to compile then)
    std::string code = std::string("__FireGameEvent(\"") + name + "\", " + (params && *params ? params : "{}") + ");";
    run_code(code.c_str());
}

void Host::clear_table(const char* table) {
    if (!vm_) return;
    if (!strcmp(table, "LocalScript")) {  // v0.56.1 [Bin] emptied, not removed
        run_code("__reset_local_script();");
        return;
    }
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
        if (ents_->is_class(static_cast<int>(e), "logic_script")) {  // v0.56.1: its group first
            char code[64];
            snprintf(code, sizeof code, "__make_entity_group(%u);", e);
            run_code(code);
        }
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
