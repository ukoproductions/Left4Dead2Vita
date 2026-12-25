// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// KeyValues text parser (Valve "KeyValues1" text syntax as used by VMF / VMT / gameinfo).
//
//   key "value"            key/value pair (keys and values may be quoted or bare)
//   name { ... }           block with ordered children (names and keys may repeat)
//   // comment             line comments
//   "k" "v" [$X360]        trailing platform conditionals are accepted and ignored
//
// The document owns the source text; every Node holds string_views into it, so a
// Document must outlive any Node/string_view taken from it. Escape sequences are NOT
// processed (Hammer never writes them and VMTs use raw backslashes in paths).
#pragma once

#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace kv {

bool iequals(std::string_view a, std::string_view b);

struct Node {
    std::string_view key;
    std::string_view value;      // empty for blocks
    std::vector<Node> children;  // only for blocks, in file order
    bool is_block = false;
    uint32_t line = 0;           // 1-based line of the key

    // First direct child (block or pair) whose key matches case-insensitively.
    const Node* find(std::string_view k) const;
    // Value of the first direct key/value child with this key, or `def`.
    std::string_view get(std::string_view k, std::string_view def = {}) const;
};

class ParseError : public std::runtime_error {
public:
    ParseError(const std::string& msg, uint32_t line);
    uint32_t line;
};

struct Document {
    std::unique_ptr<std::string> text;  // heap-stable storage backing every string_view
    Node root;                          // synthetic block holding the top-level entries
    size_t node_count = 0;
};

// Throws ParseError on malformed input.
Document parse(std::string text);
// Throws ParseError, or std::runtime_error if the file cannot be read.
Document parse_file(const std::string& path);

}  // namespace kv
