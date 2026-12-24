// A damage event, in the spirit of Source's CTakeDamageInfo ([SDK]): who did how much of what
// kind, from where. The victim applies its own rules (player.h). Platform-independent.
#pragma once

#include <stdint.h>

namespace dmg {

// Damage type bits, the values Source uses ([SDK] DMG_*).
enum Type : uint32_t {
    kGeneric = 0,
    kCrush = 1u << 0,
    kBullet = 1u << 1,
    kSlash = 1u << 2,
    kBurn = 1u << 3,
    kFall = 1u << 5,
    kBlast = 1u << 6,
    kClub = 1u << 7,
    kShock = 1u << 8,
};

enum class Attacker : uint8_t { World, Infected, Survivor, Debug };

struct Info {
    float amount = 0;
    uint32_t type = kGeneric;
    Attacker attacker = Attacker::World;
    bool from_witch = false; // v0.56.0: the Witch's slash (player::take_damage's witch rule)
    bool has_from = false;   // from[] is valid: the attacker's position (direction of the hit)
    float from[3] = {0, 0, 0};
};

}  // namespace dmg
