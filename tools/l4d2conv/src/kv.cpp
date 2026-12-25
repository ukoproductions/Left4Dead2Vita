// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "kv.h"

#include <cctype>
#include <fstream>

namespace kv {

bool iequals(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i])))
            return false;
    }
    return true;
}

const Node* Node::find(std::string_view k) const {
    for (const Node& c : children)
        if (iequals(c.key, k)) return &c;
    return nullptr;
}

std::string_view Node::get(std::string_view k, std::string_view def) const {
    for (const Node& c : children)
        if (!c.is_block && iequals(c.key, k)) return c.value;
    return def;
}

ParseError::ParseError(const std::string& msg, uint32_t l)
    : std::runtime_error("line " + std::to_string(l) + ": " + msg), line(l) {}

namespace {

enum class Tok { String, Open, Close, End };

struct Token {
    Tok type = Tok::End;
    std::string_view text;
    uint32_t line = 0;
    bool quoted = false;
};

class Lexer {
public:
    Lexer(const char* begin, const char* end) : p_(begin), end_(end) {}

    Token next() {
        skip_space_and_comments();
        Token t;
        t.line = line_;
        if (p_ >= end_) return t;
        char c = *p_;
        if (c == '{') { ++p_; t.type = Tok::Open; return t; }
        if (c == '}') { ++p_; t.type = Tok::Close; return t; }
        t.type = Tok::String;
        if (c == '"') {
            const char* start = ++p_;
            while (p_ < end_ && *p_ != '"') {
                if (*p_ == '\n') ++line_;
                ++p_;
            }
            if (p_ >= end_) throw ParseError("unterminated quoted string", t.line);
            t.text = std::string_view(start, static_cast<size_t>(p_ - start));
            t.quoted = true;
            ++p_;  // closing quote
            return t;
        }
        const char* start = p_;
        while (p_ < end_ && !is_space(*p_) && *p_ != '{' && *p_ != '}' && *p_ != '"') ++p_;
        t.text = std::string_view(start, static_cast<size_t>(p_ - start));
        return t;
    }

    Token peek() const {
        Lexer copy = *this;
        return copy.next();
    }

private:
    static bool is_space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v'; }

    void skip_space_and_comments() {
        while (p_ < end_) {
            if (*p_ == '\n') { ++line_; ++p_; }
            else if (is_space(*p_)) { ++p_; }
            else if (*p_ == '/' && p_ + 1 < end_ && p_[1] == '/') {
                while (p_ < end_ && *p_ != '\n') ++p_;
            } else break;
        }
    }

    const char* p_;
    const char* end_;
    uint32_t line_ = 1;
};

bool is_conditional(const Token& t) {
    return t.type == Tok::String && !t.quoted && !t.text.empty() && t.text.front() == '[';
}

class Parser {
public:
    explicit Parser(Lexer lx) : lx_(lx) {}

    // Parses entries until '}' (when !top_level) or end of input (when top_level).
    void parse_block(Node& block, bool top_level, uint32_t open_line) {
        for (;;) {
            Token t = lx_.next();
            if (t.type == Tok::End) {
                if (!top_level) throw ParseError("unexpected end of file: block opened here is missing '}'", open_line);
                return;
            }
            if (t.type == Tok::Close) {
                if (top_level) throw ParseError("unexpected '}'", t.line);
                return;
            }
            if (t.type == Tok::Open) throw ParseError("unexpected '{' (block without a name)", t.line);

            Node n;
            n.key = t.text;
            n.line = t.line;
            ++count_;

            if (is_conditional(lx_.peek())) lx_.next();  // "name" [$COND] { ... }

            Token v = lx_.next();
            if (v.type == Tok::Open) {
                n.is_block = true;
                parse_block(n, false, v.line);
            } else if (v.type == Tok::String) {
                n.value = v.text;
                if (is_conditional(lx_.peek())) lx_.next();  // "k" "v" [$COND]
            } else {
                throw ParseError("key \"" + std::string(t.text) + "\" has no value", t.line);
            }
            block.children.push_back(std::move(n));
        }
    }

    size_t count() const { return count_; }

private:
    Lexer lx_;
    size_t count_ = 0;
};

}  // namespace

Document parse(std::string text) {
    Document doc;
    doc.text = std::make_unique<std::string>(std::move(text));
    const std::string& s = *doc.text;
    size_t start = 0;
    if (s.size() >= 3 && static_cast<unsigned char>(s[0]) == 0xEF &&
        static_cast<unsigned char>(s[1]) == 0xBB && static_cast<unsigned char>(s[2]) == 0xBF)
        start = 3;  // UTF-8 BOM
    Parser p(Lexer(s.data() + start, s.data() + s.size()));
    doc.root.is_block = true;
    p.parse_block(doc.root, true, 0);
    doc.node_count = p.count();
    return doc;
}

Document parse_file(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) throw std::runtime_error("cannot open " + path);
    f.seekg(0, std::ios::end);
    const std::streamoff size = f.tellg();
    f.seekg(0, std::ios::beg);
    std::string text(static_cast<size_t>(size < 0 ? 0 : size), '\0');
    if (!text.empty() && !f.read(&text[0], static_cast<std::streamsize>(text.size())))
        throw std::runtime_error("cannot read " + path);
    return parse(std::move(text));
}

}  // namespace kv
