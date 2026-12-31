// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "res_layout.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include <algorithm>

namespace res {

namespace {

struct Lexer {
    const char* p;
    const char* end;
    // 0 at the end, '{', '}', '[' (a condition, in tok) or 's'.
    int next(std::string* tok) {
        for (;;) {
            while (p < end && (isspace(static_cast<unsigned char>(*p)) || static_cast<unsigned char>(*p) >= 0x80)) ++p;
            if (p >= end) return 0;
            if (p + 1 < end && p[0] == '/' && p[1] == '/') {
                while (p < end && *p != '\n') ++p;
                continue;
            }
            break;
        }
        if (*p == '{' || *p == '}') return *p++;
        tok->clear();
        if (*p == '[') {
            while (p < end && *p != ']' && *p != '\n') *tok += *p++;
            if (p < end && *p == ']') ++p;
            return '[';
        }
        if (*p == '"') {
            ++p;
            while (p < end && *p != '"') *tok += *p++;
            if (p < end) ++p;
            return 's';
        }
        while (p < end && !isspace(static_cast<unsigned char>(*p)) && !strchr("\"{}[", *p)) *tok += *p++;
        return 's';
    }
};

struct Reader {
    Lexer lx;
    int ahead = -1;
    std::string word;
    int peek() {
        if (ahead < 0) ahead = lx.next(&word);
        return ahead;
    }
    int take(std::string* t) {
        const int k = peek();
        *t = word;
        ahead = -1;
        return k;
    }
    // A condition that follows, if any.
    bool holds() {
        bool ok = true;
        while (peek() == '[') {
            std::string c;
            take(&c);
            ok = ok && condition(c.c_str(), c.size());
        }
        return ok;
    }
};

float position(const char* s, float whole) {
    const char c = static_cast<char>(tolower(static_cast<unsigned char>(*s)));
    if (c == 'r') return whole - static_cast<float>(atof(s + 1));
    if (c == 'c') return whole * 0.5f + static_cast<float>(atof(s + 1));
    return static_cast<float>(atof(s));
}

float extent(const char* s, float whole) {
    if (*s == 'f' || *s == 'F') return whole - static_cast<float>(atof(s + 1));
    return static_cast<float>(atof(s));
}

Align alignment(const char* s) {
    static const struct {
        const char* name;
        Align a;
    } kNames[] = {{"north-west", Align::NorthWest}, {"north", Align::North}, {"north-east", Align::NorthEast},
                  {"west", Align::West},            {"center", Align::Center}, {"east", Align::East},
                  {"south-west", Align::SouthWest}, {"south", Align::South}, {"south-east", Align::SouthEast}};
    for (const auto& n : kNames)
        if (!strcasecmp(s, n.name)) return n.a;
    return Align::West;
}

struct Parser {
    Reader rd;
    Layout* out;

    // The block of control `at` (-1: the file's own), the '{' already read.
    void block(int at, float wide, float tall, int depth, bool keep) {
        std::string key, value;
        // The size first counts for what is inside, so a control's own values are read before its children in all the game's files.
        for (;;) {
            int t = rd.take(&key);
            if (t == 0 || t == '}') return;
            if (t != 's') continue;
            bool ok = rd.holds() && keep;
            t = rd.peek();
            if (t == '{') {
                rd.take(&value);
                const bool split = !strncasecmp(key.c_str(), "if_", 3);  // split screen, or something else in the way
                int child = at;
                if (ok && !split && depth < 8 && out->controls.size() < 256) {
                    Control c;
                    c.name = key;
                    c.parent = at;
                    out->controls.push_back(c);
                    child = static_cast<int>(out->controls.size()) - 1;
                }
                const float cw = child >= 0 && at >= 0 ? out->controls[static_cast<size_t>(at)].w : wide;
                const float ch = child >= 0 && at >= 0 ? out->controls[static_cast<size_t>(at)].h : tall;
                if (depth >= 32) return;  // not one of the game's files
                block(child, cw, ch, depth + 1, ok && !split && child != at);
                continue;
            }
            if (t != 's') continue;
            rd.take(&value);
            ok = rd.holds() && ok;
            if (ok && at >= 0) set(&out->controls[static_cast<size_t>(at)], key.c_str(), value, wide, tall);
        }
    }

    static void set(Control* c, const char* k, const std::string& v, float wide, float tall) {
        auto is = [&](const char* n) { return !strcasecmp(k, n); };
        const char* s = v.c_str();
        if (is("ControlName")) c->type = v;
        else if (is("xpos")) c->x = position(s, wide);
        else if (is("ypos")) c->y = position(s, tall);
        else if (is("wide")) c->w = extent(s, wide);
        else if (is("tall")) c->h = extent(s, tall);
        else if (is("zpos")) c->z = atoi(s);
        else if (is("visible")) c->visible = atoi(s) != 0;
        else if (is("wrap")) c->wrap = atoi(s) != 0;
        else if (is("alpha")) c->alpha = static_cast<float>(atof(s)) / 255.f;
        else if (is("labelText")) c->text = v;
        else if (is("font")) c->font = v;
        else if (is("textAlignment")) c->align = alignment(s);
        else if (is("image") || is("fg_image")) c->image = image_name(v);
        else if (is("bg_image")) c->bg_image = image_name(v);
        else if (is("icon")) c->icon = v;
        else if (is("src_corner_height")) c->src_corner = static_cast<float>(atof(s));
        else if (is("draw_corner_height")) c->draw_corner = static_cast<float>(atof(s));
        else if (is("pin_to_sibling")) c->sibling = v;
        else if (is("pin_corner_to_sibling")) c->pin = atoi(s);
        else if (is("pin_to_sibling_corner")) c->pin_sibling = atoi(s);
        else if (is("fgcolor_override") || is("drawcolor") || is("fillcolor")) c->has_color = color(v, &c->color) || c->has_color;
        else if (is("bgcolor_override")) color(v, &c->bg);
    }
};

}  // namespace

bool condition(const char* s, size_t n) {
    // ors of ands of names, as the game's files have them; brackets inside are read as they come.
    struct E {
        const char *p, *end;
        void skip() {
            while (p < end && (isspace(static_cast<unsigned char>(*p)) || *p == '[' || *p == ']')) ++p;
        }
        bool either() {
            bool v = both();
            for (skip(); p + 1 < end && p[0] == '|' && p[1] == '|'; skip()) {
                p += 2;
                v = both() || v;
            }
            return v;
        }
        bool both() {
            bool v = one();
            for (skip(); p + 1 < end && p[0] == '&' && p[1] == '&'; skip()) {
                p += 2;
                v = one() && v;
            }
            return v;
        }
        bool one() {
            skip();
            if (p < end && *p == '!') {
                ++p;
                return !one();
            }
            if (p < end && *p == '(') {
                ++p;
                const bool v = either();
                skip();
                if (p < end && *p == ')') ++p;
                return v;
            }
            if (p < end && *p == '$') ++p;
            const char* from = p;
            while (p < end && (isalnum(static_cast<unsigned char>(*p)) || *p == '_')) ++p;
            const size_t len = static_cast<size_t>(p - from);
            if (!len) {
                p = end;  // not a condition: nothing more is read
                return true;
            }
            for (const char* name : {"X360", "X360WIDE", "ENGLISH"})
                if (strlen(name) == len && !strncasecmp(from, name, len)) return true;
            return false;
        }
    } e{s, s + n};
    return e.either();
}

bool color(const std::string& s, uint32_t* rgba) {
    // [Data] resource/clientscheme.res "Colors": those the panels name.
    static const struct {
        const char* name;
        uint32_t c;
    } kNamed[] = {{"White", 0xFFFFFFFFu}, {"MediumGray", 0x919191FFu}, {"VersusBrown", 0x817259FFu},
                  {"VersusSelected", 0x8F3213FFu}, {"DarkGray", 0x404040FFu}, {"Orange", 0xFFB000FFu}};
    for (const auto& n : kNamed)
        if (!strcasecmp(n.name, s.c_str())) {
            *rgba = n.c;
            return true;
        }
    uint32_t c = 0;
    const char* p = s.c_str();
    for (int i = 0; i < 4; ++i) {
        char* e = nullptr;
        const long v = strtol(p, &e, 10);
        if (e == p) return false;
        c = c << 8 | static_cast<uint32_t>(v < 0 ? 0 : v > 255 ? 255 : v);
        p = e;
    }
    *rgba = c;
    return true;
}

std::string image_name(const std::string& image) {
    std::string s;
    for (char c : image) s += c == '\\' ? '/' : static_cast<char>(tolower(static_cast<unsigned char>(c)));
    if (s.empty()) return s;
    if (s.compare(0, 3, "../") == 0) return s.substr(3);  // [SDK] an image is under materials/vgui/
    return "vgui/" + s;
}

int Layout::find(const char* name) const {
    for (size_t i = 0; i < controls.size(); ++i)
        if (!strcasecmp(controls[i].name.c_str(), name)) return static_cast<int>(i);
    return -1;
}

void Layout::place(int i, float* x, float* y) const {
    *x = *y = 0;
    for (int hops = 0; i >= 0 && i < static_cast<int>(controls.size()) && hops < 16; ++hops) {
        const Control& c = controls[static_cast<size_t>(i)];
        *x += c.x;
        *y += c.y;
        int s = -1;
        if (!c.sibling.empty())
            for (size_t k = 0; k < controls.size(); ++k)
                if (static_cast<int>(k) != i && controls[k].parent == c.parent && !strcasecmp(controls[k].name.c_str(), c.sibling.c_str()))
                    s = static_cast<int>(k);
        if (s < 0) {
            i = c.parent;
            continue;
        }
        // [SDK] Panel::UpdateSiblingPin: its corner at the sibling's, and its own position from there.
        const Control& b = controls[static_cast<size_t>(s)];
        *x += (c.pin_sibling & 1 ? b.w : 0) - (c.pin & 1 ? c.w : 0);
        *y += (c.pin_sibling & 2 ? b.h : 0) - (c.pin & 2 ? c.h : 0);
        i = s;
    }
}

bool parse(const char* text, size_t size, float wide, float tall, Layout* out) {
    out->controls.clear();
    out->order.clear();
    out->w = wide;
    out->h = tall;
    Parser p{Reader{Lexer{text, text + size}, -1, {}}, out};
    std::string t;
    // "Resource/UI/X.res" { controls }
    if (p.rd.take(&t) != 's') return false;
    p.rd.holds();
    if (p.rd.take(&t) != '{') return false;
    p.block(-1, wide, tall, 0, true);
    for (size_t i = 0; i < out->controls.size(); ++i) out->order.push_back(static_cast<int>(i));
    // [SDK] a panel's children lie in the order of their zpos, those of one height as they were made; what is in a control lies
    // where the control does.
    auto key = [&](int i) {
        std::vector<std::pair<int, int>> k;
        for (; i >= 0; i = out->controls[static_cast<size_t>(i)].parent) k.insert(k.begin(), {out->controls[static_cast<size_t>(i)].z, i});
        return k;
    };
    std::stable_sort(out->order.begin(), out->order.end(), [&](int a, int b) { return key(a) < key(b); });
    return !out->controls.empty();
}

}  // namespace res
