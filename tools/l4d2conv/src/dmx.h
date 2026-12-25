// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Binary DMX reader (task 25), enough for the game's .pcf particle files ("<!-- dmx encoding
// binary 2..5 format pcf N -->"). [SDK] layout (dmserializerbinary): the header line, a string
// dictionary (version 2+: element types and attribute names; 4+: element names and string
// values too; indices are 16-bit before version 5), the element headers (type, name, 16-byte
// id), then each element's attributes (name, a type byte, the value; array types follow the
// scalar ones at +14). Every read is bounds-checked.
#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace dmx {

enum Type : uint8_t {
    AT_ELEMENT = 1, AT_INT, AT_FLOAT, AT_BOOL, AT_STRING, AT_VOID, AT_TIME, AT_COLOR, AT_VECTOR2, AT_VECTOR3,
    AT_VECTOR4, AT_QANGLE, AT_QUATERNION, AT_VMATRIX,
};
constexpr uint8_t kArrayBase = 14;  // AT_ELEMENT_ARRAY = 15, ...

struct Value {
    uint8_t type = 0;               // scalar Type; array flag below
    bool array = false;
    std::vector<float> num;         // ints, floats, bools, colours (0..255), vectors: their components
    std::vector<int> elements;      // element indices (-1: none)
    std::vector<std::string> str;
};

struct Element {
    std::string type, name;
    std::map<std::string, Value> attr;
    const Value* get(const std::string& k) const {
        auto it = attr.find(k);
        return it == attr.end() ? nullptr : &it->second;
    }
};

struct Document {
    int version = 0;
    std::string format;             // e.g. "pcf"
    std::vector<Element> elements;
};

bool parse(const std::vector<uint8_t>& bytes, Document* out, std::string* err);

}  // namespace dmx
