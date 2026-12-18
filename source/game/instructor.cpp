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
    return end && *end == 0;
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

bool Instructor::load(const char* lessons, size_t lessons_size, const uint8_t* captions, size_t captions_size) {
    lessons_.clear();
    captions_.clear();
    visible_classes_.clear();
    std::vector<Node> root;
    {
        KvLexer lx(lessons, lessons + lessons_size);
        parse_block(lx, root, 0);
    }
    const Node* top = nullptr;
    for (const Node& n : root)
        if (n.block && ieq(n.key, "instructor_lessons")) top = &n;
    if (!top) return false;
    auto parse_rules = [](const Node& n, std::vector<Rule>& out) {
        for (const Node& r : n.kids) {
            if (!r.block) continue;
            Rule rule;
            rule.name = r.key;
            for (const Node& o : r.kids) {
                if (o.block) continue;
                Op op;
                const size_t sp = o.key.find(' ');
                op.var = o.key.substr(0, sp);
                op.op = sp == std::string::npos ? std::string() : o.key.substr(sp + 1);
                if (!op.op.empty() && op.op[0] == '!') {
                    op.negate = true;
                    op.op.erase(0, 1);
                }
                const size_t vs = o.value.find(' ');
                op.type = o.value.substr(0, vs);
                op.value = vs == std::string::npos ? std::string() : o.value.substr(vs + 1);
                rule.ops.push_back(op);
            }
            out.push_back(std::move(rule));
        }
    };
    for (const Node& n : top->kids) {
        if (!n.block || ieq(n.key, "version number")) continue;
        Lesson L;
        L.name = n.key;
        for (const Node& k : n.kids) {
            if (k.block) {
                if (ieq(k.key, "open")) parse_rules(k, L.open);
                else if (ieq(k.key, "close")) parse_rules(k, L.close);
                else if (ieq(k.key, "success")) parse_rules(k, L.success);
                else if (ieq(k.key, "update")) parse_rules(k, L.update);
                continue;
            }
            Var v;
            v.s = k.value;
            v.is_str = !numeric(k.value);
            v.n = v.is_str ? 0 : atof(k.value.c_str());
            L.init.emplace_back(lower(k.key), v);
            if (ieq(k.key, "group")) L.group = k.value;
            else if (ieq(k.key, "priority")) L.priority = atoi(k.value.c_str());
            else if (ieq(k.key, "instance_type")) L.instance_type = atoi(k.value.c_str());
            else if (ieq(k.key, "fixed_instances_max")) L.fixed_max = atoi(k.value.c_str());
            else if (ieq(k.key, "success_limit")) L.success_limit = atoi(k.value.c_str());
            else if (ieq(k.key, "display_limit")) L.display_limit = atoi(k.value.c_str());
            else if (ieq(k.key, "no_offscreen")) L.no_offscreen = atoi(k.value.c_str()) != 0;
        }
        // Classnames that entity_visible lessons look for (so only those entities are watched).
        for (const Rule& r : L.open) {
            if (!ieq(r.name, "entity_visible")) continue;
            for (const Op& op : r.ops)
                if (op.op == "is" && op.type == "string" && !op.value.empty()) {
                    const std::string c = lower(op.value);
                    bool have = false;
                    for (const std::string& x : visible_classes_) have = have || x == c;
                    if (!have) visible_classes_.push_back(c);
                }
        }
        lessons_.push_back(std::move(L));
    }
    // Captions: lang { Tokens { "key" "text" } }. Only the instructor's are kept.
    if (captions && captions_size) {
        const std::string text = utf16le_to_utf8(captions, captions_size);
        std::vector<Node> croot;
        KvLexer lx(text.data(), text.data() + text.size());
        parse_block(lx, croot, 0);
        for (const Node& lang : croot)
            for (const Node& t : lang.kids)
                if (t.block && ieq(t.key, "Tokens"))
                    for (const Node& c : t.kids)
                        if (!c.block && lower(c.key).find("instructor") != std::string::npos) captions_.emplace_back(lower(c.key), c.value);
    }
    say("instructor: %u lessons, %u captions, %u entity_visible classes", static_cast<unsigned>(lessons_.size()), static_cast<unsigned>(captions_.size()), static_cast<unsigned>(visible_classes_.size()));
    return !lessons_.empty();
}

const char* Instructor::caption(const char* token) const {
    if (!token) return nullptr;
    if (*token == '#') ++token;
    const std::string k = lower(token);
    for (const auto& c : captions_)
        if (c.first == k) return c.second.c_str();
    return nullptr;
}

void Instructor::start(const ent::System& ents) {
    open_.clear();
    hints_.clear();
    watch_.clear();
    seen_.clear();
    draw_ = true;
    next_update_ = time_;
    char buf[96];
    for (uint32_t e = 0; e < ents.count(); ++e) {
        const std::string c = lower(ents.classname(static_cast<int>(e), buf, sizeof buf));
        for (const std::string& x : visible_classes_)
            if (x == c) {
                watch_.push_back(static_cast<int>(e));
                break;
            }
    }
    seen_.assign(watch_.size(), 0);
}

Instructor::Var* Instructor::find_var(Vars& vs, const char* name) {
    for (auto& v : vs)
        if (strcasecmp(v.first.c_str(), name) == 0) return &v.second;
    return nullptr;
}

const Instructor::Var* Instructor::find_var(const Vars& vs, const char* name) {
    for (const auto& v : vs)
        if (strcasecmp(v.first.c_str(), name) == 0) return &v.second;
    return nullptr;
}

// An operand "<type> <value>": an event field, else a variable, else a literal.
Instructor::Var Instructor::resolve(const Op& op, const Vars& vs, const ent::GameEvent* ev, const ent::System&) const {
    Var r;
    r.is_str = op.type == "string";
    const std::string& v = op.value;
    if (ev) {
        if (v == "userid") { r.n = ev->userid == 1 ? ent::kPlayerEntity : -1; return r; }
        if (v == "subject") { r.n = ev->subject; return r; }
        if (v == "targetid") { r.n = ev->targetid; return r; }
        if (v == "classname") { r.s = ev->classname; r.is_str = true; return r; }
        if (v == "entityname") { r.s = ev->entityname; r.is_str = true; return r; }
    }
    if (v == "local_player") { r.n = ent::kPlayerEntity; return r; }
    if (const Var* x = find_var(vs, v.c_str())) {
        if (op.type != "string" || x->is_str) {
            r = *x;
            r.is_str = op.type == "string";
            return r;
        }
    }
    if (r.is_str) r.s = v;
    else r.n = atof(v.c_str());
    return r;
}

bool Instructor::run(const Rule& rule, Vars& vs, const ent::GameEvent* ev, const ent::System& ents) const {
    for (const Op& op : rule.ops) {
        const Var a = resolve(op, vs, ev, ents);
        const bool player_var = op.var == "local_player";
        Var cur;
        if (player_var) cur.n = ent::kPlayerEntity;
        else if (const Var* x = find_var(vs, op.var.c_str())) cur = *x;
        const int ent_id = static_cast<int>(cur.n);
        bool ok = true;
        if (op.op == "set") {
            if (player_var) continue;
            Var* x = find_var(vs, op.var.c_str());
            if (!x) {
                vs.emplace_back(op.var, Var());
                x = &vs.back().second;
            }
            *x = a;
            continue;
        } else if (op.op == "add" || op.op == "subtract" || op.op == "multiply") {
            Var* x = find_var(vs, op.var.c_str());
            if (!x) {
                vs.emplace_back(op.var, Var());
                x = &vs.back().second;
            }
            x->is_str = false;
            x->n = op.op == "add" ? x->n + a.n : op.op == "subtract" ? x->n - a.n : x->n * a.n;
            continue;
        } else if (op.op == "is") {
            ok = a.is_str ? strcasecmp(cur.s.c_str(), a.s.c_str()) == 0 : fabs(cur.n - a.n) < 1e-4;
        } else if (op.op == "less than") {
            ok = cur.n < a.n;
        } else if (op.op == "greater than") {
            ok = cur.n > a.n;
        } else if (op.op == "has bit") {
            ok = (static_cast<int>(cur.n) & static_cast<int>(a.n)) != 0;
        } else if (op.op == "use target is") {
            ok = player_var && a.n >= 0 && view_.use_target == static_cast<int>(a.n);
        } else if (op.op == "health less than") {
            ok = ent_id == ent::kPlayerEntity && view_.health < a.n;  // infected health: later
        } else if (op.op == "team is") {
            ok = ent_id == ent::kPlayerEntity && static_cast<int>(a.n) == 2;  // [SDK] survivors are team 2
        } else if (op.op == "classname is") {
            char buf[96];
            ok = ent_id == ent::kPlayerEntity ? strcasecmp(a.s.c_str(), "player") == 0
                 : ent_id >= 0 && static_cast<uint32_t>(ent_id) < ents.count() && strcasecmp(ents.classname(ent_id, buf, sizeof buf), a.s.c_str()) == 0;
        } else if (op.op == "weapon is" || op.op == "weapon has") {
            ok = false;  // no weapons yet [Ours]
        } else {
            bool known = false;
            const std::string what = op.var + " " + op.op;
            for (const std::string& u : unknown_ops_) known = known || u == what;
            if (!known) {
                unknown_ops_.push_back(what);
                say("instructor: operator not implemented: \"%s\"", what.c_str());
            }
            return false;
        }
        if (ok == op.negate) return false;
    }
    return true;
}

void Instructor::set_disabled_groups(bool survivor_glows, bool item_glows) {
    for (Lesson& L : lessons_)
        L.disabled = (survivor_glows && ieq(L.group, "survivor_glows")) || (item_glows && ieq(L.group, "item_glows"));
    for (size_t i = open_.size(); i-- > 0;)
        if (lessons_[static_cast<size_t>(open_[i].lesson)].disabled) open_.erase(open_.begin() + static_cast<long>(i));
}

void Instructor::open(int l, const ent::GameEvent* ev, const ent::System& ents) {
    Lesson& L = lessons_[static_cast<size_t>(l)];
    if (L.disabled) return;  // v0.56.0
    if (L.success_limit > 0 && L.successes >= L.success_limit) return;
    if (L.display_limit > 0 && L.displays >= L.display_limit) return;
    for (const Rule& r : L.open) {
        if (!ev || strcasecmp(r.name.c_str(), ev->name.c_str()) != 0) continue;
        Vars vs = L.init;
        if (!find_var(vs, "visible")) vs.emplace_back("visible", Var{1, {}, false});
        if (!find_var(vs, "icon_target")) vs.emplace_back("icon_target", Var{-1, {}, false});
        if (!run(r, vs, ev, ents)) continue;
        const int target = static_cast<int>(find_var(vs, "icon_target")->n);
        int same = 0;
        size_t oldest = open_.size();
        for (size_t i = 0; i < open_.size(); ++i) {
            if (open_[i].lesson != l) continue;
            if (static_cast<int>(find_var(open_[i].vars, "icon_target")->n) == target) return;  // already open for it
            ++same;
            if (oldest == open_.size()) oldest = i;
        }
        // [SDK] instance types: 0 multiple, 1 single open (a new one is not opened), 2 a fixed
        // number (the oldest is replaced), 3 single active (several open, one shown).
        if (L.instance_type == 1 && same > 0) return;
        if (L.instance_type == 2 && same >= (L.fixed_max > 0 ? L.fixed_max : 1) && oldest < open_.size()) open_.erase(open_.begin() + static_cast<long>(oldest));
        Instance in;
        in.lesson = l;
        in.vars = std::move(vs);
        in.opened_at = time_;
        open_.push_back(std::move(in));
        if (verbose) say("instructor: opened \"%s\" (target %d)", L.name.c_str(), target);
        return;
    }
}

void Instructor::event(const ent::GameEvent& ev, const ent::System& ents) {
    if (lessons_.empty()) return;
    if (ev.name == "gameinstructor_draw") draw_ = true;
    if (ev.name == "gameinstructor_nodraw") draw_ = false;
    for (size_t i = open_.size(); i-- > 0;) {
        Lesson& L = lessons_[static_cast<size_t>(open_[i].lesson)];
        bool closed = false;
        for (const Rule& r : L.success) {
            if (strcasecmp(r.name.c_str(), ev.name.c_str()) != 0) continue;
            Vars vs = open_[i].vars;
            if (run(r, vs, &ev, ents)) {
                ++L.successes;
                closed = true;
                break;
            }
        }
        for (const Rule& r : L.close) {
            if (closed) break;
            if (strcasecmp(r.name.c_str(), ev.name.c_str()) != 0) continue;
            Vars vs = open_[i].vars;
            closed = run(r, vs, &ev, ents);
        }
        if (closed) {
            if (verbose) say("instructor: closed \"%s\" on %s", L.name.c_str(), ev.name.c_str());
            open_.erase(open_.begin() + static_cast<long>(i));
        }
    }
    for (size_t l = 0; l < lessons_.size(); ++l)
        for (const Rule& r : lessons_[l].open)
            if (strcasecmp(r.name.c_str(), ev.name.c_str()) == 0) {
                open(static_cast<int>(l), &ev, ents);
                break;
            }
}

void Instructor::update(float dt, const View& v, const ent::System& ents) {
    hints_.clear();
    if (lessons_.empty()) return;
    time_ += dt;
    view_ = v;
    const bool tick = time_ >= next_update_;
    if (tick) {
        next_update_ = time_ + 0.25f;  // [Ours] how often entity_visible is checked
        // entity_visible: raised when a watched entity comes into view (in front, near, not
        // hidden by the world). The game's own test is not known [Ours]. The nearest is raised
        // last, so lessons with a fixed number of instances keep it.
        std::vector<std::pair<float, int>> fresh;
        for (size_t k = 0; k < watch_.size(); ++k) {
            const int e = watch_[k];
            bool in_view = false;
            float len = 0;
            if (v.present && ents.alive(e)) {
                float p[3], d[3];
                ents.position(e, p);
                for (int a = 0; a < 3; ++a) d[a] = p[a] - v.eye[a];
                len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                in_view = len < 1000.f && (len < 1.f || (d[0] * v.fwd[0] + d[1] * v.fwd[1] + d[2] * v.fwd[2]) / len > 0.5f) &&
                          ents.in_sight(v.eye, e);
            }
            if (in_view && !seen_[k]) fresh.emplace_back(len, e);
            seen_[k] = in_view;
        }
        for (size_t i = 1; i < fresh.size(); ++i)  // far to near (few)
            for (size_t j = i; j > 0 && fresh[j - 1].first < fresh[j].first; --j) std::swap(fresh[j - 1], fresh[j]);
        for (const auto& f : fresh) {
            ent::GameEvent ge;
            ge.name = "entity_visible";
            ge.userid = 1;
            ge.subject = f.second;
            char buf[96];
            ge.classname = ents.classname(f.second, buf, sizeof buf);
            ge.entityname = ents.targetname(f.second, buf, sizeof buf);
            event(ge, ents);
        }
    }
    for (size_t i = open_.size(); i-- > 0;) {
        Instance& in = open_[i];
        Lesson& L = lessons_[static_cast<size_t>(in.lesson)];
        const int target = static_cast<int>(find_var(in.vars, "icon_target")->n);
        const Var* to = find_var(in.vars, "timeout");
        const bool timed_out = to && to->n > 0 && time_ - in.opened_at > to->n;
        if (timed_out || (target >= 0 && !ents.alive(target))) {  // [SDK] a lost target closes it
            open_.erase(open_.begin() + static_cast<long>(i));
            continue;
        }
        // [Ours] lessons may give "update_interval" (0.25 in some); the default is not in the
        // files, so 0.5 s is used for lessons without it.
        const Var* ui = find_var(in.vars, "update_interval");
        const float interval = ui && ui->n > 0 ? static_cast<float>(ui->n) : 0.5f;
        Var* nu = find_var(in.vars, "_next_update");
        if (!nu) {
            in.vars.emplace_back("_next_update", Var{time_, {}, false});
            nu = &in.vars.back().second;
        }
        if (time_ >= nu->n) {
            nu->n = time_ + interval;
            for (const Rule& r : L.update) {
                Vars vs = in.vars;
                if (run(r, vs, nullptr, ents)) in.vars = std::move(vs);
            }
        }
    }
    // What is shown: visible instances in range, the highest priority (zero-priority lessons
    // always show and do not hide others). [Data] lesson file notes
    int top = 0;
    std::vector<Hint> cand;
    std::vector<int> cand_lesson;
    for (Instance& in : open_) {
        const Lesson& L = lessons_[static_cast<size_t>(in.lesson)];
        const Var* vis = find_var(in.vars, "visible");
        if (vis && vis->n == 0) continue;
        Hint h;
        h.target = static_cast<int>(find_var(in.vars, "icon_target")->n);
        if (h.target == ent::kPlayerEntity) {
            for (int a = 0; a < 3; ++a) h.pos[a] = v.eye[a];
        } else if (h.target >= 0) {
            ents.position(h.target, h.pos);
        } else {
            continue;
        }
        if (const Var* rg = find_var(in.vars, "range"); rg && rg->n > 0 && h.target != ent::kPlayerEntity) {
            float d2 = 0;
            for (int a = 0; a < 3; ++a) d2 += (h.pos[a] - v.eye[a]) * (h.pos[a] - v.eye[a]);
            if (d2 > rg->n * rg->n) continue;
        }
        if (const Var* io = find_var(in.vars, "icon_offset")) h.pos[2] += static_cast<float>(io->n);
        const Var* c = find_var(in.vars, "caption");
        const char* text = c ? caption(c->s.c_str()) : nullptr;
        h.caption = text ? text : (c ? c->s : std::string());
        if (const Var* b = find_var(in.vars, "binding")) h.binding = b->s;
        if (const Var* ic = find_var(in.vars, "onscreen_icon")) h.icon = ic->s;
        if (const Var* ic = find_var(in.vars, "offscreen_icon")) h.offscreen_icon = ic->s;
        if (const Var* cc = find_var(in.vars, "caption_color")) {
            int r = 255, g = 255, b = 255;
            if (sscanf(cc->s.c_str(), "%d,%d,%d", &r, &g, &b) == 3)
                h.color = (static_cast<uint32_t>(r & 255) << 24) | (static_cast<uint32_t>(g & 255) << 16) | (static_cast<uint32_t>(b & 255) << 8) | 0xFFu;
        }
        h.priority = L.priority;
        h.offscreen = !L.no_offscreen;
        if (L.instance_type == 3) {
            bool dup = false;
            for (int cl : cand_lesson) dup = dup || cl == in.lesson;
            if (dup) continue;
        }
        if (h.priority > top) top = h.priority;
        cand.push_back(h);
        cand_lesson.push_back(in.lesson);
        if (!in.counted) {
            in.counted = true;
            ++lessons_[static_cast<size_t>(in.lesson)].displays;
        }
    }
    for (const Hint& h : cand)
        if (h.priority == 0 || h.priority >= top) hints_.push_back(h);
}

}  // namespace instr
