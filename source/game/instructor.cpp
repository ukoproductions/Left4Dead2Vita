// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "instructor.h"

#include "kv_text.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

namespace instr {

namespace {

using kvt::Node;
using kvt::KvLexer;
using kvt::parse_block;

// [SDK] c_baselesson.cpp's constants; [Bin] gameinstructor_start_sound_cooldown 4.
constexpr double kMinOnScreen = 1.5, kMinBeforeLock = 0.1, kDistanceRate = 0.25, kSoundCooldown = 4.0;

bool ieq(const std::string& a, const char* b) { return strcasecmp(a.c_str(), b) == 0; }

std::string lower(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return s;
}

// UTF-16LE (with or without BOM) to UTF-8.
std::string utf16le_to_utf8(const uint8_t* p, size_t n) {
    std::string out;
    out.reserve(n / 2);
    size_t i = (n >= 2 && p[0] == 0xFF && p[1] == 0xFE) ? 2 : 0;
    for (; i + 1 < n; i += 2) {
        uint32_t c = p[i] | (p[i + 1] << 8);
        if (c >= 0xD800 && c < 0xDC00 && i + 3 < n) {
            const uint32_t lo = p[i + 2] | (p[i + 3] << 8);
            if (lo >= 0xDC00 && lo < 0xE000) {
                c = 0x10000 + ((c - 0xD800) << 10) + (lo - 0xDC00);
                i += 2;
            }
        }
        if (c < 0x80) {
            out += static_cast<char>(c);
        } else if (c < 0x800) {
            out += static_cast<char>(0xC0 | (c >> 6));
            out += static_cast<char>(0x80 | (c & 0x3F));
        } else if (c < 0x10000) {
            out += static_cast<char>(0xE0 | (c >> 12));
            out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (c & 0x3F));
        } else {
            out += static_cast<char>(0xF0 | (c >> 18));
            out += static_cast<char>(0x80 | ((c >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (c & 0x3F));
        }
    }
    return out;
}

bool numeric(const std::string& s) {
    if (s.empty()) return false;
    char* end = nullptr;
    strtod(s.c_str(), &end);
    return end != s.c_str() && (*end == 0 || ((*end == 'f' || *end == 'F') && end[1] == 0));
}

// [SDK] the KeyValues conditionals: this is the PC's file read as the PC does, so the lines
// marked [$X360] and the like go and those marked [$WIN32] stay.
std::string for_win32(const char* p, size_t n) {
    std::string out;
    out.reserve(n);
    const char* end = p + n;
    while (p < end) {
        const char* nl = static_cast<const char*>(memchr(p, '\n', static_cast<size_t>(end - p)));
        const char* e = nl ? nl + 1 : end;
        const std::string line(p, static_cast<size_t>(e - p));
        const size_t b = line.find("[$"), nb = line.find("[!$"), c = line.find("//");
        bool keep = true;
        if (b != std::string::npos && (c == std::string::npos || b < c)) keep = line.compare(b, 7, "[$WIN32") == 0;
        else if (nb != std::string::npos && (c == std::string::npos || nb < c)) keep = line.compare(nb, 8, "[!$WIN32") != 0;
        if (keep) out += line;
        p = e;
    }
    return out;
}

struct VarName {
    const char* name;
    Instructor::VarId id;
};
const VarName kNames[] = {
    {"local_player", Instructor::kLocal}, {"entity1", Instructor::kEntity1}, {"entity2", Instructor::kEntity2},
    {"icon_target", Instructor::kIconTarget}, {"priority", Instructor::kPriority}, {"instance_type", Instructor::kInstanceType},
    {"fixed_instances_max", Instructor::kFixedMax}, {"display_limit", Instructor::kDisplayLimit},
    {"success_limit", Instructor::kSuccessLimit}, {"flags", Instructor::kFlags}, {"integer1", Instructor::kInteger1},
    {"integer2", Instructor::kInteger2}, {"visible", Instructor::kVisible}, {"show_when_occluded", Instructor::kShowOccluded},
    {"no_offscreen", Instructor::kNoOffscreen}, {"force_caption", Instructor::kForceCaption},
    {"suppress_rest", Instructor::kSuppressRest}, {"no_icon_target", Instructor::kNoIconTarget},
    {"allow_nodraw_target", Instructor::kAllowNodraw}, {"bump_with_timeout_when_learned", Instructor::kBumpLearned},
    {"can_timeout_while_inactive", Instructor::kTimeoutInactive}, {"can_open_when_dead", Instructor::kOpenWhenDead},
    {"range", Instructor::kRange}, {"timeout", Instructor::kTimeout}, {"update_interval", Instructor::kUpdateInterval},
    {"lock_duration", Instructor::kLockDuration}, {"icon_offset", Instructor::kIconOffset}, {"distance", Instructor::kDistance},
    {"float1", Instructor::kFloat1}, {"float2", Instructor::kFloat2}, {"caption", Instructor::kCaption},
    {"caption_color", Instructor::kCaptionColor}, {"caption_param", Instructor::kCaptionParam}, {"group", Instructor::kGroup},
    {"binding", Instructor::kBinding}, {"gamepad_binding", Instructor::kGamepadBinding}, {"start_sound", Instructor::kStartSound},
    {"string1", Instructor::kString1}, {"string2", Instructor::kString2}, {"onscreen_icon", Instructor::kOnIcon},
    {"offscreen_icon", Instructor::kOffIcon}, {"void", Instructor::kVoid}};

Instructor::VarId var_id(const std::string& n) {
    for (const VarName& v : kNames)
        if (ieq(n, v.name)) return v.id;
    return Instructor::kNoVar;
}

}  // namespace

void Instructor::say(const char* fmt, ...) const {
    if (!log) return;
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    log(buf);
}

bool Instructor::parse_op(const std::string& key, const std::string& value, Op* op) {
    static const struct {
        const char* name;
        Act act;
    } kActs[] = {{"set", aSet}, {"is", aIs}, {"less than", aLess}, {"add", aAdd}, {"subtract", aSubtract}, {"multiply", aMultiply},
                 {"has bit", aHasBit}, {"close", aClose}, {"success", aSuccess}, {"lock", aLock}, {"present complete", aPresentComplete},
                 {"present start", aPresentStart}, {"present end", aPresentEnd}, {"get distance", aDistance},
                 {"get angular distance", aAngular}, {"get player display name", aDisplayName}, {"classname is", aClassIs},
                 {"modelname is", aModelIs}, {"team is", aTeamIs}, {"health less than", aHealthLess}, {"weapon is", aWeaponIs},
                 {"weapon has", aWeaponHas}, {"get active weapon", aActiveWeapon}, {"clip percentage less than", aClipLess},
                 {"weapon ammo low", aAmmoLow}, {"weapon ammo full", aAmmoFull}, {"weapon ammo empty", aAmmoEmpty},
                 {"has weapon in slot", aSlot}, {"use target is", aUseTargetIs}, {"get use target", aGetUseTarget},
                 {"get potential use target", aGetPotentialUse}};
    const size_t sp = key.find(' ');
    op->var = var_id(key.substr(0, sp));
    std::string act = sp == std::string::npos ? std::string() : lower(key.substr(sp + 1));
    if (!act.empty() && act[0] == '!') {
        op->negate = true;
        act.erase(0, 1);
    }
    for (const auto& a : kActs)
        if (act == a.name) op->act = a.act;
    const size_t vs = value.find(' ');
    const std::string type = lower(value.substr(0, vs));
    std::string v = vs == std::string::npos ? std::string() : value.substr(vs + 1);
    while (!v.empty() && (v.back() == ' ' || v.back() == '\t')) v.pop_back();
    op->s = v;
    op->from = var_id(v);
    if (type == "float" || type == "int" || type == "integer" || type == "bool" || type == "short" || type == "long") {
        op->type = tNumber;
        op->literal = numeric(v) || v == "true" || v == "false";
        op->n = v == "true" ? 1 : atof(v.c_str());
    } else if (type == "string") {
        op->type = tString;
    } else if (type == "player") {
        op->type = tPlayer;
    } else if (type == "entity") {
        op->type = tEntity;
        if (ieq(v, "null")) op->literal = true, op->n = kNull;
        else if (ieq(v, "world")) op->literal = true, op->n = kWorldspawn;
    } else if (type == "convar") {
        op->type = tConvar;
    } else if (type != "void") {
        return false;
    }
    return op->var != kNoVar && op->act != aNone;
}

bool Instructor::load(const char* lessons, size_t lessons_size, const uint8_t* captions, size_t captions_size) {
    lessons_.clear();
    captions_.clear();
    uses_.clear();
    open_.clear();
    panel_.clear();
    std::vector<Node> root;
    {
        const std::string text = for_win32(lessons, lessons_size);
        KvLexer lx(text.data(), text.data() + text.size());
        parse_block(lx, root, 0);
    }
    const Node* top = nullptr;
    for (const Node& n : root)
        if (n.block && ieq(n.key, "instructor_lessons")) top = &n;
    if (!top) return false;
    std::vector<std::string>& tokens = tokens_;  // captions outside the "instructor" names
    tokens.clear();
    auto token = [&](const std::string& s) {
        if (!s.empty() && s[0] == '#' && lower(s).find("instructor") == std::string::npos) tokens.push_back(lower(s.substr(1)));
    };
    int unknown = 0;
    auto parse_rules = [&](const Node& n, std::vector<Rule>& out) {
        for (const Node& r : n.kids) {
            if (!r.block) continue;
            Rule rule;
            rule.name = r.key;
            for (const Node& o : r.kids) {
                if (o.block) continue;
                Op op;
                if (!parse_op(o.key, o.value, &op)) {
                    ++unknown;
                    say("instructor: \"%s\" \"%s\" is not understood", o.key.c_str(), o.value.c_str());
                }
                token(op.s);
                rule.ops.push_back(op);
            }
            out.push_back(std::move(rule));
        }
    };
    for (const Node& n : top->kids) {
        if (!n.block) continue;
        Lesson L;
        L.name = n.key;
        double* d = L.init.n;
        for (int h = 0; h < kHandleVars; ++h) d[h] = kNull;
        d[kInstanceType] = 0;
        d[kFixedMax] = 1;
        d[kVisible] = d[kShowOccluded] = 1;
        d[kUpdateInterval] = 0.5;
        auto str = [&](VarId v) -> std::string& { return L.init.s[v - kNumVars]; };
        str(kStartSound) = "Instructor.LessonStart";
        str(kCaptionColor) = "255,255,255";
        for (const Node& k : n.kids) {
            if (k.block) {
                if (ieq(k.key, "open")) parse_rules(k, L.open);
                else if (ieq(k.key, "close")) parse_rules(k, L.close);
                else if (ieq(k.key, "success")) parse_rules(k, L.success);
                else if (ieq(k.key, "update")) parse_rules(k, L.update);
                else if (ieq(k.key, "onopen")) parse_rules(k, L.onopen);
                continue;
            }
            const VarId id = var_id(k.key);
            if (ieq(k.key, "team")) L.team = atoi(k.value.c_str());
            else if (ieq(k.key, "prereq")) L.prereq_names.push_back(k.value);
            else if (id < kNumVars) d[id] = atof(k.value.c_str());
            else if (id < kVarCount) str(id) = k.value;
            token(k.value);
        }
        lessons_.push_back(std::move(L));
    }
    for (size_t i = 0; i < lessons_.size(); ++i) {
        Lesson& L = lessons_[i];
        for (const std::string& p : L.prereq_names)
            for (size_t k = 0; k < lessons_.size(); ++k)
                if (ieq(lessons_[k].name, p.c_str())) L.prereq.push_back(static_cast<int>(k));
        const std::vector<Rule>* sets[3] = {&L.open, &L.close, &L.success};
        for (int s = 0; s < 3; ++s)
            for (size_t r = 0; r < sets[s]->size(); ++r)
                uses_[(*sets[s])[r].name].push_back({static_cast<int>(i), static_cast<uint8_t>(s), static_cast<int>(r)});
    }
    add_captions(captions, captions_size);
    // [SDK] the "version number" lesson only guards the saved counts; a new game has it learned.
    for (Lesson& L : lessons_)
        if (ieq(L.name, "version number")) L.successes = static_cast<int>(L.init.n[kSuccessLimit]);
    say("instructor: %u lessons, %u captions, %u events, %d lines not understood", static_cast<unsigned>(lessons_.size()),
        static_cast<unsigned>(captions_.size()), static_cast<unsigned>(uses_.size()), unknown);
    return !lessons_.empty();
}

// Captions: lang { Tokens { "key" "text" } }. Only the instructor's are kept.
int Instructor::add_captions(const uint8_t* captions, size_t size) {
    if (!captions || !size) return 0;
    const std::string text = utf16le_to_utf8(captions, size);
    std::vector<Node> root;
    KvLexer lx(text.data(), text.data() + text.size());
    parse_block(lx, root, 0);
    int n = 0;
    for (const Node& lang : root)
        for (const Node& t : lang.kids)
            if (t.block && ieq(t.key, "Tokens"))
                for (const Node& c : t.kids) {
                    if (c.block) continue;
                    const std::string k = lower(c.key);
                    bool want = k.find("instructor") != std::string::npos;
                    for (size_t i = 0; i < tokens_.size() && !want; ++i) want = tokens_[i] == k;
                    if (want) captions_[k] = c.value, ++n;
                }
    return n;
}

const char* Instructor::caption(const char* token) const {
    if (!token) return nullptr;
    if (*token == '#') ++token;
    const auto it = captions_.find(lower(token));
    return it == captions_.end() ? nullptr : it->second.c_str();
}

std::string Instructor::save() const {
    std::string out = "\"Game Instructor Counts\"\n{\n";
    char b[96];
    for (const Lesson& L : lessons_) {
        if (!L.displays && !L.successes) continue;
        out += "\t\"" + L.name + "\"\n\t{\n";
        if (L.displays) snprintf(b, sizeof b, "\t\t\"display\"\t\t\"%d\"\n", L.displays), out += b;
        if (L.successes) snprintf(b, sizeof b, "\t\t\"success\"\t\t\"%d\"\n", L.successes), out += b;
        out += "\t}\n";
    }
    return out + "}\n";
}

void Instructor::restore(const char* text, size_t size) {
    std::vector<Node> root;
    KvLexer lx(text, text + size);
    parse_block(lx, root, 0);
    if (root.empty()) return;
    Lesson* version = nullptr;
    for (Lesson& L : lessons_) {
        L.displays = L.successes = 0;
        if (ieq(L.name, "version number")) version = &L;
    }
    for (const Node& n : root[0].kids)
        for (Lesson& L : lessons_) {
            if (!n.block || !ieq(L.name, n.key.c_str())) continue;
            for (const Node& k : n.kids) {
                if (ieq(k.key, "display")) L.displays = atoi(k.value.c_str());
                else if (ieq(k.key, "success")) L.successes = atoi(k.value.c_str());
            }
        }
    if (version && !is_learned(*version)) {  // counts of an older lesson file
        for (Lesson& L : lessons_) L.displays = L.successes = 0;
        version->successes = static_cast<int>(version->init.n[kSuccessLimit]);
        changed_ = true;
    }
}

bool Instructor::is_learned(const Lesson& L) const {
    const int d = static_cast<int>(L.init.n[kDisplayLimit]), s = static_cast<int>(L.init.n[kSuccessLimit]);
    return (d && L.displays >= d) || (s && L.successes >= s);
}

bool Instructor::learned(const char* lesson) const {
    for (const Lesson& L : lessons_)
        if (ieq(L.name, lesson)) return is_learned(L);
    return false;
}

bool Instructor::prereqs_met(const Lesson& L) const {
    for (int p : L.prereq)
        if (!is_learned(lessons_[static_cast<size_t>(p)])) return false;
    return true;
}

void Instructor::start() {
    while (!open_.empty()) close(open_.size() - 1);
    draw_ = true;
    priority_ = 0;
}

void Instructor::set_disabled_groups(bool survivor_glows, bool item_glows) {
    for (Lesson& L : lessons_) {
        const std::string& g = L.init.s[kGroup - kNumVars];
        L.disabled = (survivor_glows && ieq(g, "survivor_glows")) || (item_glows && ieq(g, "item_glows"));
    }
    for (size_t i = open_.size(); i-- > 0;)
        if (lessons_[static_cast<size_t>(open_[i].lesson)].disabled) close(i);
}

// ---- rules ------------------------------------------------------------------------------------

// An entity or player value: a variable, else the event's field, else "null" / "world". False
// when there is none ([SDK] "Player param returned NULL": the line fails either way round).
bool Instructor::value_handle(const Op& op, const Vars& v, const Event* ev, int* out) const {
    if (op.from < kHandleVars) {
        *out = static_cast<int>(v.n[op.from]);
        return *out != kNull;
    }
    if (op.literal) {
        *out = static_cast<int>(op.n);
        return true;
    }
    const Event::Field* f = ev ? ev->find(op.s) : nullptr;
    if (!f || f->str) return false;
    *out = static_cast<int>(f->n);
    return *out != kNull;
}

bool Instructor::step(const Op& op, Vars& v, Instance* in, const Event* ev, World& w) {
    auto result = [&](bool b) { return op.negate ? !b : b; };
    switch (op.act) {
        case aNone: return false;
        case aClose: if (in) in->is_open = false; return true;
        case aSuccess: if (in) succeed(*in); return true;
        case aLock: if (in) in->lock_at = now_; return true;
        case aPresentComplete: {
            loc::Target* t = in ? panel_.get(in->locator) : nullptr;
            return result(t && !loc::Panel::presenting(*t, now_));
        }
        case aPresentStart:
        case aPresentEnd:
            if (loc::Target* t = in ? panel_.get(in->locator) : nullptr) {
                if (op.act == aPresentStart) loc::Panel::present_start(t, now_);
                else loc::Panel::present_end(t, now_);
            }
            return true;
        default: break;
    }
    if (op.var >= kVarCount) return false;
    // The value.
    double n = op.n;
    int h = kNull;
    const std::string* s = &op.s;
    std::string tmp;
    if (op.type == tNumber) {
        const Event::Field* f;
        if (op.from < kNumVars) n = v.n[op.from];
        else if (ev && (f = ev->find(op.s))) n = f->str ? atof(f->s.c_str()) : f->n;
        else if (!op.literal) return false;
    } else if (op.type == tString) {
        const Event::Field* f;
        if (op.from >= kNumVars && op.from < kVarCount) s = &v.s[op.from - kNumVars];
        else if (ev && (f = ev->find(op.s))) {
            if (f->str) s = &f->s;
            else {
                char b[32];
                snprintf(b, sizeof b, "%d", static_cast<int>(f->n));
                tmp = b;
                s = &tmp;
            }
        }
    } else if (op.type == tConvar) {
        tmp = w.convar(op.s);
        s = &tmp;
        n = atof(tmp.c_str());
    } else if (!value_handle(op, v, ev, &h)) {
        return false;
    }
    // A string variable.
    if (op.var >= kNumVars) {
        std::string& x = v.s[op.var - kNumVars];
        if (op.type != tString && op.type != tConvar) return false;
        if (op.act == aSet) {
            x = *s;
            return true;
        }
        return op.act == aIs && result(x == *s);
    }
    // A number.
    if (op.var >= kHandleVars) {
        double& x = v.n[op.var];
        if (op.type != tNumber && op.type != tConvar) return false;
        switch (op.act) {
            case aSet: x = n; return true;
            case aAdd: x += n; return true;
            case aSubtract: x -= n; return true;
            case aMultiply: x *= n; return true;
            case aIs: return result(x == n);
            case aLess: return result(x < n);
            case aHasBit: return result((static_cast<unsigned>(static_cast<long long>(x)) & (1u << static_cast<unsigned>(n))) != 0);  // [SDK] 1 << value
            default: return false;
        }
    }
    // A player or an entity.
    const bool by_handle = op.type == tEntity || op.type == tPlayer;
    if (op.act == aSet) {
        if (!by_handle) return false;
        v.n[op.var] = h;
        return true;
    }
    const int me = static_cast<int>(v.n[op.var]);
    if (op.act == aIs) return by_handle && result(me == h);
    if (me == kNull) return false;
    switch (op.act) {
        case aDistance:
        case aAngular: {
            if (!by_handle || h == kNull) return false;
            float a[3], b[3], d[3], f[3];
            w.eye(me, a);
            w.center(h, b);
            for (int k = 0; k < 3; ++k) d[k] = b[k] - a[k];
            const float len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            if (op.act == aDistance) {
                v.n[kDistance] = static_cast<double>(len);
                return true;
            }
            w.forward(me, f);
            const float dot = len > 1e-4f ? (d[0] * f[0] + d[1] * f[1] + d[2] * f[2]) / len : 1.f;
            v.n[kDistance] = static_cast<double>(-90.f * (dot - 1.f));  // [SDK] "0 is dead on, 180 behind"
            return true;
        }
        case aDisplayName: {
            const int k = static_cast<int>(n);
            if (!w.is_player(me) || k < 1 || k > 2) return false;
            v.s[(k == 1 ? kString1 : kString2) - kNumVars] = w.player_name(me);
            return true;
        }
        case aClassIs: return result(strcasecmp(w.classname(me).c_str(), s->c_str()) == 0);
        case aModelIs: return result(strcasecmp(w.model(me).c_str(), s->c_str()) == 0);
        case aTeamIs: return result(w.team(me) == static_cast<int>(n));
        case aHealthLess: return result(w.health(me) < static_cast<float>(n));
        case aWeaponIs: return result(w.active_weapon(me) == *s);
        case aWeaponHas: return result(w.has_weapon(me, *s));
        case aActiveWeapon:
            if (n == 1) v.n[kEntity1] = w.weapon_handle(me);
            else if (n == 2) v.n[kEntity2] = w.weapon_handle(me);
            else return false;
            return true;
        case aClipLess: return result(w.clip_percent(me) < static_cast<float>(n));
        // [Bin] client.dll: "AmmoPercentage() < 30", AmmoFull, AmmoEmpty; no gun there fails.
        case aAmmoLow:
        case aAmmoFull:
        case aAmmoEmpty: {
            const float p = w.ammo_percent(me, static_cast<int>(n));
            if (p < 0) return op.negate && op.act != aAmmoLow;
            return result(op.act == aAmmoLow ? p < 30.f : op.act == aAmmoFull ? p >= 100.f : p <= 0.f);
        }
        case aSlot: return result(w.slot_filled(me, static_cast<int>(n)));
        case aUseTargetIs: return by_handle && result(w.use_target(me) == h);
        case aGetUseTarget:
        case aGetPotentialUse: {
            const int t = op.act == aGetUseTarget ? w.use_target(me) : w.potential_use_target(me);
            if (n == 1) v.n[kEntity1] = t;
            else if (n == 2) v.n[kEntity2] = t;
            else return false;
            return true;
        }
        default: return false;
    }
}

bool Instructor::run(const Rule& r, Vars& v, Instance* in, const Event* ev, World& w) {
    v.n[kLocal] = kLocalPlayer;
    for (int h = kEntity1; h < kHandleVars; ++h)  // a handle whose entity is gone reads null
        if (v.n[h] != kNull && !w.exists(static_cast<int>(v.n[h]))) v.n[h] = kNull;
    for (const Op& op : r.ops)
        if (!step(op, v, in, ev, w)) return false;
    return true;
}

// ---- events -----------------------------------------------------------------------------------

void Instructor::event(const Event& ev, World& w) {
    if (ev.name == "gameinstructor_draw") {
        draw_ = true;
        return;
    }
    if (ev.name == "gameinstructor_nodraw") {
        draw_ = false;
        for (Instance& in : open_) stop(in);
        return;
    }
    if (ev.name == "round_start" || ev.name == "round_end") {
        while (!open_.empty()) close(open_.size() - 1);
    } else if (ev.name == "player_death") {
        const Event::Field* f = ev.find("userid");
        if (f && static_cast<int>(f->n) == kLocalPlayer)
            for (size_t i = open_.size(); i-- > 0;)
                if (!lessons_[static_cast<size_t>(open_[i].lesson)].init.n[kOpenWhenDead]) close(i);
    }
    const auto it = uses_.find(ev.name);
    if (it == uses_.end()) return;
    const int team = w.team(kLocalPlayer);
    int skip = -1;  // a single-open lesson this event has opened
    for (const Use& u : it->second) {
        const Lesson& L = lessons_[static_cast<size_t>(u.lesson)];
        if (u.kind != 0 || L.disabled || u.lesson == skip || (L.team && L.team != team)) continue;
        const bool single = L.init.n[kInstanceType] == 1;
        if (single) {
            bool have = false;
            for (const Instance& in : open_) have = have || in.lesson == u.lesson;
            if (have) continue;
        }
        scratch_ = L.init;
        if (!run(L.open[static_cast<size_t>(u.rule)], scratch_, nullptr, &ev, w)) continue;
        if (open(u.lesson, scratch_, w) && single) skip = u.lesson;
    }
    for (size_t i = open_.size(); i-- > 0;)
        for (int kind = 1; kind <= 2; ++kind)
            for (const Use& u : it->second) {
                Instance& in = open_[i];
                if (u.kind != kind || u.lesson != in.lesson || (kind == 1 && !in.is_open)) continue;
                const Lesson& L = lessons_[static_cast<size_t>(u.lesson)];
                if (!run((kind == 1 ? L.close : L.success)[static_cast<size_t>(u.rule)], in.v, &in, &ev, w)) continue;
                if (kind == 1) in.is_open = false;
                else succeed(in);
            }
}

bool Instructor::open(int lesson, const Vars& v, World& w) {
    const Lesson& L = lessons_[static_cast<size_t>(lesson)];
    if (!L.init.n[kOpenWhenDead] && !w.alive(kLocalPlayer)) return false;
    if (!prereqs_met(L)) return false;
    Instance in;
    in.lesson = lesson;
    in.v = v;
    in.init_at = now_;
    if (L.init.n[kInstanceType] == 2) {
        int n = 0;
        const int max = static_cast<int>(L.init.n[kFixedMax]);
        for (size_t i = open_.size(); i-- > 0;) {
            Instance& o = open_[i];
            if (o.lesson != lesson || ++n < max) continue;
            in.was_displayed = o.was_displayed;
            in.locator = o.locator;
            in.on_screen_at = o.on_screen_at;
            o.was_displayed = false;
            o.locator = -1;
            close(i);
            break;
        }
    }
    if (verbose) say("instructor: opened \"%s\" (target %d)", L.name.c_str(), static_cast<int>(v.n[kIconTarget]));
    open_.push_back(std::move(in));
    Instance& o = open_.back();
    for (const Rule& r : L.onopen) run(r, o.v, &o, nullptr, w);
    measure(o, w);
    return true;
}

void Instructor::succeed(Instance& in) {
    if (in.success_counted) return;
    in.success_counted = true;
    Lesson& L = lessons_[static_cast<size_t>(in.lesson)];
    if (L.successes < static_cast<int>(L.init.n[kSuccessLimit])) {
        ++L.successes;
        changed_ = true;
    }
}

void Instructor::stop(Instance& in) {
    if (in.locator != -1) panel_.remove(in.locator, now_);
    in.locator = -1;
    in.instructing = false;
    in.start_at = in.on_screen_at = 0;
}

void Instructor::close(size_t i) {
    Instance& in = open_[i];
    stop(in);
    Lesson& L = lessons_[static_cast<size_t>(in.lesson)];
    if (in.was_displayed && L.displays < static_cast<int>(L.init.n[kDisplayLimit])) {
        ++L.displays;
        changed_ = true;
    }
    if (verbose) say("instructor: closed \"%s\"", L.name.c_str());
    open_.erase(open_.begin() + static_cast<long>(i));
}

// ---- each frame -------------------------------------------------------------------------------

bool Instructor::timed_out(const Instance& in) const {
    const double timeout = in.v.n[kTimeout];
    if (timeout == 0) return false;
    double t = in.start_at;
    if (is_learned(lessons_[static_cast<size_t>(in.lesson)])) {
        if (!in.v.n[kBumpLearned]) return true;
        t = in.init_at;
    }
    if (t == 0) {
        if (!in.v.n[kTimeoutInactive]) return false;
        t = in.init_at;
    }
    return t + timeout < now_;
}

bool Instructor::should_display(const Instance& in) const {
    if (in.v.n[kRange] > 0 && static_cast<double>(in.distance) > in.v.n[kRange]) return false;
    if (!in.v.n[kShowOccluded] && in.locator != -1)
        for (const loc::Target& t : const_cast<Instructor*>(this)->panel_.targets())
            if (t.id == in.locator && t.occluded) return false;
    return true;
}

bool Instructor::visible(const Instance& in) const {
    const loc::Target* t = const_cast<Instructor*>(this)->panel_.get(in.locator);
    return t ? t->visible : in.locator == -1 && in.v.n[kNoIconTarget] != 0;
}

bool Instructor::locked(const Instance& in) const {
    const double d = in.v.n[kLockDuration];
    if (d == 0 || !in.instructing || !visible(in)) return false;
    return now_ > in.start_at + kMinBeforeLock && now_ < (in.lock_at != 0 ? in.lock_at : in.start_at) + d;
}

// The target still there and drawn; closes the lesson when not.
bool Instructor::target_ok(Instance& in, World& w) {
    double& t = in.v.n[kIconTarget];
    if (t != kNull && !w.exists(static_cast<int>(t))) t = kNull;
    if (t == kNull) {
        if (!in.v.n[kNoIconTarget]) in.is_open = false;
        return false;
    }
    if (!in.v.n[kAllowNodraw] && !w.drawn(static_cast<int>(t))) {
        in.is_open = false;
        return false;
    }
    return true;
}

void Instructor::measure(Instance& in, World& w) {
    if (in.distance_at >= now_) return;
    const int t = static_cast<int>(in.v.n[kIconTarget]);
    in.distance = 0;
    if (t != kNull && t != kLocalPlayer && t != kWorldspawn) {
        float a[3], b[3];
        w.eye(kLocalPlayer, a);
        w.center(t, b);
        in.distance = sqrtf((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
    }
    in.distance_at = now_ + kDistanceRate;
}

void Instructor::play(const std::string& name) {
    if (name.empty()) return;
    if (last_sound_ != name) {
        last_sound_ = name;
        sound_at_ = 0;
    }
    if (now_ < sound_at_) return;
    if (sound) sound(name.c_str());
    sound_at_ = now_ + kSoundCooldown;
}

// The lesson's hint as its variables have it now.
void Instructor::show(Instance& in, World& w) {
    loc::Target* t = panel_.get(in.locator);
    if (!t) return;
    const int target = static_cast<int>(in.v.n[kIconTarget]);
    auto str = [&](VarId v) -> const std::string& { return in.v.s[v - kNumVars]; };
    w.eye(target == kWorldspawn ? kLocalPlayer : target, t->at);
    t->at[2] += static_cast<float>(in.v.n[kIconOffset]);
    t->what = target;
    t->touched = true;
    // The caption, with its %s1 ([SDK] "use_name": the target's player name).
    const std::string& cap = str(kCaption);
    const char* text = !cap.empty() && cap[0] == '#' ? caption(cap.c_str()) : nullptr;
    std::string c = text ? text : cap;
    std::string p = str(kCaptionParam);
    if (ieq(p, "use_name")) p = w.is_player(target) ? w.player_name(target) : std::string();
    if (!p.empty()) {
        if (p[0] == '#')
            if (const char* l = caption(p.c_str())) p = l;
        for (size_t at = c.find("%s1"); at != std::string::npos; at = c.find("%s1", at + p.size())) c.replace(at, 3, p);
    }
    t->caption.swap(c);
    int r = 255, g = 255, b = 255;
    sscanf(str(kCaptionColor).c_str(), "%d,%d,%d", &r, &g, &b);
    t->color = (static_cast<uint32_t>(r & 255) << 24) | (static_cast<uint32_t>(g & 255) << 16) | (static_cast<uint32_t>(b & 255) << 8) | 0xFFu;
    // [SDK] with a controller the gamepad's binding goes first.
    const std::string& bind = str(kGamepadBinding).empty() ? str(kBinding) : str(kGamepadBinding);
    if (t->binding != bind) {
        t->binding = bind;
        t->bind_tick = 0;
        t->pulse_at = now_;
    }
    if (t->on_icon != str(kOnIcon)) {
        t->on_icon = str(kOnIcon);
        t->pulse_at = now_;
    }
    if (t->off_icon != str(kOffIcon)) {
        t->off_icon = str(kOffIcon);
        t->pulse_at = now_;
    }
    loc::Panel::set_visible(t, in.v.n[kVisible] != 0, now_);
    if (target == kLocalPlayer || target == kWorldspawn) t->flags |= loc::kStatic;
    auto flag = [&](uint32_t f, bool on) { t->flags = on ? t->flags | f : t->flags & ~f; };
    flag(loc::kNoOffscreen, in.v.n[kNoOffscreen] != 0);
    flag(loc::kForceCaption, in.v.n[kForceCaption] != 0 || locked(in));
    if (t->drawing && !in.played) {
        in.played = true;
        play(str(kStartSound));
    }
}

bool Instructor::update_active(Instance& in, World& w) {
    const Lesson& L = lessons_[static_cast<size_t>(in.lesson)];
    if (!in.instructing && !is_learned(L)) {
        in.start_at = now_;
        in.instructing = true;
        if (target_ok(in, w)) {
            if (!panel_.get(in.locator)) in.locator = panel_.add(now_);
            if (loc::Target* t = panel_.get(in.locator)) {
                t->flags |= static_cast<uint32_t>(in.v.n[kFlags]);
                show(in, w);
                panel_.place(t, panel_.frame, now_, !loc::Panel::presenting(*t, now_));
                t->occluded = !(t->flags & loc::kStatic) && w.occluded(panel_.frame.eye, t->at, t->what);
            } else {
                in.is_open = false;  // "Too many targets in use!"
            }
        }
        if (!in.is_open || !should_display(in)) stop(in);
    }
    if (!in.instructing) {
        update_inactive(in, w);
        return false;
    }
    if (now_ >= in.update_at) {
        for (const Rule& r : L.update) run(r, in.v, &in, nullptr, w);
        in.update_at = now_ + in.v.n[kUpdateInterval];
    }
    if (!target_ok(in, w)) return true;
    loc::Target* t = panel_.get(in.locator);
    if (!t) {
        in.is_open = false;
        return true;
    }
    show(in, w);
    if (in.on_screen_at == 0) {
        if (t->on_screen && (!loc::Panel::presenting(*t, now_) || (t->flags & loc::kStatic))) in.on_screen_at = now_;
    } else if (!t->on_screen) {
        in.on_screen_at = 0;
    } else if (now_ - in.on_screen_at >= kMinOnScreen) {
        in.was_displayed = true;
    }
    measure(in, w);
    return true;
}

void Instructor::update_inactive(Instance& in, World& w) {
    if (in.distance_at >= now_) return;
    target_ok(in, w);
    measure(in, w);
}

void Instructor::update(float dt, World& w, bool show_now) {
    now_ += static_cast<double>(dt);
    for (loc::Target& t : panel_.targets()) {
        t.touched = false;
        // [SDK] LOCATOR_OCCLUSION_TEST_RATE
        if (!t.released && now_ >= t.sight_at && !(t.flags & loc::kStatic)) {
            t.sight_at = now_ + 0.25;
            t.occluded = w.occluded(panel_.frame.eye, t.at, t.what);
        }
    }
    if (draw_ && show_now) {
        for (const Instance& in : open_) lessons_[static_cast<size_t>(in.lesson)].active = false;
        int top = 0;
        for (size_t i = open_.size(); i-- > 0;) {
            Instance& in = open_[i];
            if (!in.is_open || timed_out(in)) {
                close(i);
                continue;
            }
            Lesson& L = lessons_[static_cast<size_t>(in.lesson)];
            const bool lock = locked(in);
            const int prio = static_cast<int>(in.v.n[kPriority]);
            if ((should_display(in) || lock) && (prio >= priority_ || prio == 0 || lock) && !(L.init.n[kInstanceType] == 3 && L.active)) {
                const bool known = is_learned(L);
                if ((update_active(in, w) || known) && (visible(in) || known)) {
                    L.active = true;
                    if (prio > top) top = prio;
                }
            } else {
                if (in.instructing) stop(in);
                update_inactive(in, w);
            }
        }
        priority_ = top;
    }
    panel_.end_update(now_);
}

}  // namespace instr
