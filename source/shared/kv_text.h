// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// KeyValues text ([SDK] KeyValues: "key" "value" or "key" { ... }, // comments, and
// [$PLATFORM] conditionals after a key or value, which are skipped). A small tree reader for
// the game's own script files on the Vita (instructor lessons, captions, mod_textures).
// Header-only, platform-independent.
#pragma once

#include <string>
#include <utility>
#include <vector>

namespace kvt {

struct Node {
    std::string key, value;
    std::vector<Node> kids;
    bool block = false;
};

class KvLexer {
public:
    KvLexer(const char* p, const char* end) : p_(p), end_(end) {}
    // Returns 0 at the end, '{', '}', or 's' with the token in tok.
    int next(std::string& tok) {
        for (;;) {
            while (p_ < end_ && (*p_ == ' ' || *p_ == '\t' || *p_ == '\r' || *p_ == '\n' || static_cast<unsigned char>(*p_) == 0xEF ||
                                 static_cast<unsigned char>(*p_) == 0xBB || static_cast<unsigned char>(*p_) == 0xBF))
                ++p_;
            if (p_ >= end_) return 0;
            if (p_ + 1 < end_ && p_[0] == '/' && p_[1] == '/') {
                while (p_ < end_ && *p_ != '\n') ++p_;
                continue;
            }
            if (*p_ == '[') {  // conditional
                while (p_ < end_ && *p_ != ']' && *p_ != '\n') ++p_;
                if (p_ < end_ && *p_ == ']') ++p_;
                continue;
            }
            break;
        }
        if (*p_ == '{' || *p_ == '}') return *p_++;
        tok.clear();
        if (*p_ == '"') {
            ++p_;
            while (p_ < end_ && *p_ != '"') {
                if (*p_ == '\\' && p_ + 1 < end_) {
                    const char c = p_[1];
                    tok += c == 'n' ? '\n' : c == 't' ? '\t' : c;
                    p_ += 2;
                    continue;
                }
                tok += *p_++;
            }
            if (p_ < end_) ++p_;
            return 's';
        }
        while (p_ < end_ && *p_ != ' ' && *p_ != '\t' && *p_ != '\r' && *p_ != '\n' && *p_ != '"' && *p_ != '{' && *p_ != '}') tok += *p_++;
        return 's';
    }

private:
    const char* p_;
    const char* end_;
};

inline void parse_block(KvLexer& lx, std::vector<Node>& out, int depth) {
    std::string tok;
    for (;;) {
        const int t = lx.next(tok);
        if (t == 0 || t == '}') return;
        if (t == '{') {  // a block without a key: skip it
            std::vector<Node> junk;
            if (depth < 32) parse_block(lx, junk, depth + 1);
            continue;
        }
        Node n;
        n.key = tok;
        std::string v;
        const int t2 = lx.next(v);
        if (t2 == '{') {
            n.block = true;
            if (depth < 32) parse_block(lx, n.kids, depth + 1);
        } else if (t2 == 's') {
            n.value = v;
        } else {
            out.push_back(n);
            return;
        }
        out.push_back(std::move(n));
    }
}

}  // namespace kvt
