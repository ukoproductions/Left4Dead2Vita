// v0.50: the special infected classes ([Data] models/infected/<name>.mdl; [Bin] the z_<name>_limit
// cvars and the director scripts' <Name>Limit keys). v0.51: the two bosses, Tank and Witch, follow
// them; they are not specials (the director places them by flow, not by slots).
#pragma once

#include <stdint.h>

namespace special {

enum class Class : uint8_t { None, Smoker, Boomer, Hunter, Spitter, Jockey, Charger, Tank, Witch, kCount };
constexpr int kClassCount = static_cast<int>(Class::kCount);
// The specials proper (1 .. kSpecialEnd - 1): the director's special slots and limits.
constexpr int kSpecialEnd = static_cast<int>(Class::Tank);
inline bool boss(Class c) { return c == Class::Tank || c == Class::Witch; }

// The model's name ("hunter"), or "" for None.
inline const char* model_name(Class c) {
    switch (c) {
        case Class::Smoker: return "smoker";
        case Class::Boomer: return "boomer";
        case Class::Hunter: return "hunter";
        case Class::Spitter: return "spitter";
        case Class::Jockey: return "jockey";
        case Class::Charger: return "charger";
        case Class::Tank: return "hulk";    // [Data] models/infected/hulk.mdl
        case Class::Witch: return "witch";  // [Data] models/infected/witch.mdl
        default: return "";
    }
}

// The game's display name token ([Data] left4dead2_english.txt "#L4D_KILLED_HUNTER" etc.; the file
// has none for the bosses: "").
inline const char* killed_token(Class c) {
    switch (c) {
        case Class::Smoker: return "#L4D_KILLED_SMOKER";
        case Class::Boomer: return "#L4D_KILLED_BOOMER";
        case Class::Hunter: return "#L4D_KILLED_HUNTER";
        case Class::Spitter: return "#L4D_KILLED_SPITTER";
        case Class::Jockey: return "#L4D_KILLED_JOCKEY";
        case Class::Charger: return "#L4D_KILLED_CHARGER";
        default: return "";
    }
}

// The four that pin a survivor so that only a teammate can free them.
inline bool dominator(Class c) { return c == Class::Smoker || c == Class::Hunter || c == Class::Jockey || c == Class::Charger; }

}  // namespace special
