// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "map_notes.h"

#include <stdlib.h>
#include <strings.h>

namespace mapnotes {

namespace {

struct Reader {
    const char* p;
    const char* end;
    // The next piece: '"' with the text in *s, '{', '}' or 0 at the end. // comments are passed over.
    char next(std::string* s) {
        for (;;) {
            while (p < end && static_cast<unsigned char>(*p) <= ' ') ++p;
            if (p + 1 < end && p[0] == '/' && p[1] == '/') {
                while (p < end && *p != '\n') ++p;
                continue;
            }
            break;
        }
        if (p >= end) return 0;
        if (*p == '{' || *p == '}') return *p++;
        const bool quoted = *p == '"';
        if (quoted) ++p;
        const char* from = p;
        while (p < end && (quoted ? *p != '"' : static_cast<unsigned char>(*p) > ' ' && *p != '{' && *p != '}' && *p != '"')) ++p;
        s->assign(from, static_cast<size_t>(p - from));
        if (quoted && p < end) ++p;
        return '"';
    }
    void skip_block() {
        std::string s;
        for (int depth = 1; depth > 0;) {
            const char c = next(&s);
            if (!c) return;
            depth += c == '{' ? 1 : c == '}' ? -1 : 0;
        }
    }
};

}  // namespace

int read(const char* text, size_t size, const std::function<void(const std::string& cls, const std::string& keys)>& make) {
    Reader r{text, text + size};
    std::string s;
    // The file's one block ("Entities", or "Commentary").
    char c;
    while ((c = r.next(&s)) != '{')
        if (!c) return 0;
    int made = 0;
    for (;;) {
        std::string kind;
        c = r.next(&kind);
        if (!c || c == '}') break;
        if (c != '"' || r.next(&s) != '{') break;  // not a block: the file is not one of these
        std::string cls, keys;
        bool update = false;
        for (;;) {
            std::string k, v;
            c = r.next(&k);
            if (!c || c == '}') break;
            if (c == '{') {  // (a block with no name)
                r.skip_block();
                continue;
            }
            c = r.next(&v);
            if (c == '{') {
                // Its outputs stand in a block of their own; what the map editor kept beside them is left out.
                if (strcasecmp(k.c_str(), "connections") == 0) {
                    std::string out, to;
                    while ((c = r.next(&out)) == '"' && r.next(&to) == '"') keys += "\"" + out + "\" \"" + to + "\"\n";
                } else {
                    r.skip_block();
                }
                continue;
            }
            if (c != '"') break;
            if (strcasecmp(k.c_str(), "classname") == 0) {
                cls = v;
                continue;
            }
            if (strcasecmp(k.c_str(), "mapupdate") == 0) update = atoi(v.c_str()) != 0;
            keys += "\"" + k + "\" \"" + v + "\"\n";
        }
        if (strcasecmp(kind.c_str(), "trackinfo") == 0 || strcasecmp(kind.c_str(), "modify_entity") == 0 || cls.empty()) continue;
        if (!update && strcasecmp(cls.c_str(), "info_remarkable") != 0 && strcasecmp(cls.c_str(), "info_item_position") != 0) continue;
        ++made;
        make(cls, keys);
    }
    return made;
}

std::string value(const std::string& keys, const char* key) {
    Reader r{keys.data(), keys.data() + keys.size()};
    std::string k, v;
    while (r.next(&k) == '"' && r.next(&v) == '"')
        if (strcasecmp(k.c_str(), key) == 0) return v;
    return std::string();
}

}  // namespace mapnotes
