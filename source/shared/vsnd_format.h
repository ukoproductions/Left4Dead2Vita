// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Task 26: sounds. The game's sound scripts ([Data] scripts/game_sounds_manifest.txt and the
// files it lists) and their wave files, converted by tools/l4d2conv sndconv into one bank,
// sound/sounds.vsnd: each script entry's channel, volume, pitch and sound level ranges and its
// waves; each wave as signed 16-bit PCM at its own rate, with its loop start (a wave with a cue
// point loops from it, [SDK]). Same conventions as vmap_format.h.
//
// No STL, no exceptions: this header must compile with arm-vita-eabi-g++ as well.
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "vmap_format.h"  // Section, kNone

namespace vsnd {

using vmapfmt::Section;
constexpr uint32_t kNone = vmapfmt::kNone;
constexpr char kMagic[4] = {'V', 'S', 'N', 'D'};

// The sounds the game itself plays, whatever the map: [Data] weapon_pistol.txt SoundData
// single_shot; [Bin] client.dll plays Weapon.Swing for the shove; the common infected's sound
// scripts (game_sounds_infected_common.txt); [Data] anim_gambler.mdl: the pistol reload
// gesture's and the unholster's sound events; game_sounds_player.txt: landing. sndconv always
// converts them and the game always precaches them.
constexpr const char* kGameSounds[] = {
    "Pistol.Fire", "Weapon.Swing", "Zombie.Sleeping", "Zombie.Wander", "Zombie.BecomeAlert", "Zombie.Alert",
    "Zombie.BecomeEnraged", "Zombie.Rage", "Zombie.RageAtVictim", "Zombie.Shoved", "Zombie.Shot", "Zombie.Die",
    "Zombie.IgniteScream", "Zombie.HeadlessCough", "Zombie.AttackMiss", "Zombie.BulletImpact", "Zombie.ClawScrape",
    "Zombie.Punch", "Pistol.ClipOut", "Pistol.ClipIn", "Pistol.ClipLocked", "Pistol.Slideback", "Pistol.SlideForward",
    "Survivor.Unholster_Pistol", "Player.JumpLand",
    // v0.44 ([Data] the sound scripts): pickups, pills, melee, carried props blowing up, bile.
    // sndconv also converts every sound in scripts/game_sounds_weapons.txt.
    "Player.PickupWeapon", "BaseCombatCharacter.AmmoPickup", "PainPills.Use", "Melee.Hit", "Melee.HitWorld", "Melee.Miss",
    "PropaneTank.Burst", "OxygenTank.Whine", "FireworksCrate.Start", "Defibrillator.Use", "Defibrillator.UseStart", "Weapon.HitInfected",
    // v0.51.6 ([Data] game_sounds_player.txt) pouring and delivering carried props; ([Bin]
    // gameui.dll) the menu's interface sounds; ([Bin] engine.dll) the main menu music, the
    // console .wav of each of the five tracks ("*" streams, "#" is music).
    "Player.UsingGasCan", "Player.UsingGasCanStop", "Player.UsingColaBottles", "UI/menu_focus.wav", "UI/menu_accept.wav",
    "UI/menu_back.wav", "UI/menu_invalid.wav", "*#music/l4d2/l4d2_c1.wav", "*#music/l4d2/l4d2_c2.wav", "*#music/l4d2/l4d2_c3.wav",
    "*#music/l4d2/l4d2_c4.wav", "*#music/l4d2/l4d2_c5.wav"};
constexpr uint32_t kVersion = 1;

struct Header {
    char magic[4];
    uint32_t version;
    uint32_t file_size;
    uint32_t reserved;
    Section strings;   // bytes
    Section scripts;   // Script, sorted by name (lower case) for binary search
    Section waves;     // Wave
    Section samples;   // int16_t
};

// [SDK] soundflags.h channels.
enum Channel : uint8_t {
    CHAN_AUTO = 0, CHAN_WEAPON = 1, CHAN_VOICE = 2, CHAN_ITEM = 3, CHAN_BODY = 4,
    CHAN_STREAM = 5, CHAN_STATIC = 6, CHAN_VOICE2 = 7,
};

enum ScriptFlags : uint8_t {
    SCRIPT_PRELOAD = 1u << 0,  // [Data] from a manifest "preload_file": its waves stay in memory
};

struct Script {
    uint32_t name;          // string, lower case: the script name, or a wave path for a bare wave
    uint8_t  channel;       // Channel
    uint8_t  flags;         // ScriptFlags
    uint8_t  reserved[2];
    uint32_t auto_queue;    // [Data] GameData "MusicAutoQueue": script index played after it, or kNone
    float    fade_out;      // [Data] GameData "MusicFadeOut" (seconds, 0 = none)
    float    volume[2];     // min, max (VOL_NORM = 1)
    float    pitch[2];      // min, max (PITCH_NORM = 100)
    float    soundlevel[2]; // min, max in dB (SNDLVL_NORM = 75; 0 = heard everywhere)
    uint32_t wave_first, wave_count;  // into waves: one is picked at random (rndwave)
};

enum WaveFlags : uint32_t {
    WAVE_SPATIAL_STEREO = 1u << 0,  // [SDK] ")" prefix: a stereo wave placed in the world
    WAVE_MUSIC = 1u << 1,           // "#" prefix: no DSP
};

struct Wave {
    uint32_t name;          // string: the path under sound/
    uint32_t rate;          // samples per second
    uint32_t channels;      // 1 or 2
    uint32_t frames;        // samples per channel
    int32_t  loop_start;    // frame, -1 = plays once
    uint32_t first;         // into samples (interleaved)
    uint32_t flags;         // WaveFlags
};

struct View {
    const Header* header = nullptr;
    const Script* scripts = nullptr;
    const Wave* waves = nullptr;
    const int16_t* samples = nullptr;
    const char* strings = nullptr;
    uint32_t strings_size = 0;
    const char* str(uint32_t o) const { return o < strings_size ? strings + o : ""; }
    // Script by name (any case), or -1.
    int find(const char* name) const {
        if (!header) return -1;
        char low[160];
        size_t n = 0;
        for (; name[n] && n + 1 < sizeof low; ++n) {
            char c = name[n];
            low[n] = (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : (c == '\\' ? '/' : c);
        }
        low[n] = 0;
        int lo = 0, hi = static_cast<int>(header->scripts.count) - 1;
        while (lo <= hi) {
            const int mid = (lo + hi) / 2;
            const int c = strcmp(str(scripts[mid].name), low);
            if (c == 0) return mid;
            if (c < 0) lo = mid + 1;
            else hi = mid - 1;
        }
        return -1;
    }
};

namespace detail {
template <class T>
inline bool sec(const uint8_t* base, size_t size, const Section& s, const T** out) {
    if (s.count == 0) {
        *out = nullptr;
        return true;
    }
    if (s.offset > size || s.count > (size - s.offset) / sizeof(T)) return false;
    *out = reinterpret_cast<const T*>(base + s.offset);
    return true;
}
}  // namespace detail

inline bool parse(const void* data, size_t size, View* v, const char** err) {
    static const char* dummy;
    if (!err) err = &dummy;
    *v = View();
    const uint8_t* b = static_cast<const uint8_t*>(data);
    if (size < sizeof(Header)) return (*err = "vsnd: too small", false);
    const Header* h = reinterpret_cast<const Header*>(b);
    if (memcmp(h->magic, kMagic, 4) != 0) return (*err = "vsnd: bad magic", false);
    if (h->version != kVersion) return (*err = "vsnd: unsupported version (reconvert with sndconv)", false);
    if (h->file_size != size) return (*err = "vsnd: size mismatch", false);
    if (!detail::sec(b, size, h->strings, &v->strings) || !detail::sec(b, size, h->scripts, &v->scripts) ||
        !detail::sec(b, size, h->waves, &v->waves) || !detail::sec(b, size, h->samples, &v->samples))
        return (*err = "vsnd: section out of range", false);
    if (h->strings.count == 0 || v->strings[h->strings.count - 1] != 0) return (*err = "vsnd: strings not terminated", false);
    v->strings_size = h->strings.count;
    for (uint32_t i = 0; i < h->scripts.count; ++i) {
        const Script& s = v->scripts[i];
        if (s.name >= v->strings_size || s.wave_first > h->waves.count || s.wave_count > h->waves.count - s.wave_first)
            return (*err = "vsnd: bad script", false);
    }
    for (uint32_t i = 0; i < h->waves.count; ++i) {
        const Wave& w = v->waves[i];
        if (w.channels < 1 || w.channels > 2 || w.rate == 0 || w.first > h->samples.count ||
            uint64_t(w.frames) * w.channels > h->samples.count - w.first || w.loop_start >= int32_t(w.frames))
            return (*err = "vsnd: bad wave", false);
    }
    v->header = h;
    return true;
}

}  // namespace vsnd
