// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Task 26: the game's sound scripts and wave files to one .vsnd bank (source/shared/vsnd_format.h).
#pragma once

#include <cstdint>
#include <string>
#include <functional>
#include <ostream>
#include <vector>

#include "gamefs.h"

namespace sndc {

// A wave file decoded to signed 16-bit PCM.
struct Pcm {
    uint32_t rate = 0, channels = 0;
    int32_t loop_start = -1;   // [SDK] the first cue point (or sampler loop): loops from there
    std::vector<int16_t> samples;  // interleaved
};
// RIFF WAVE: PCM 8/16-bit and Microsoft ADPCM. False (and *err) for anything else (MP3 in a
// WAVE container included).
bool decode_wav(const std::vector<uint8_t>& bytes, Pcm* out, std::string* err);

struct Result {
    // v0.43: the bank in two parts so it is never held twice (with every voice line it passes
    // 2 GB): `vsnd` is the header and tables (its samples section points just past them),
    // `samples` follows it in the file. write() puts both in a stream.
    std::vector<uint8_t> vsnd;
    std::vector<int16_t> samples;
    bool write(std::ostream& o) const;
    // v1.0.1 set before convert(): an empty stream that can go back to its start. The bank goes into it, each
    // wave as soon as it is decoded, so that only the tables are ever in memory; `samples` stays empty and
    // write() is not needed. The samples begin where the tables would end if every wave could be used, so
    // the tables' last bytes may be zeros.
    std::ostream* to = nullptr;
    // Called every few hundred waves read (count, sample bytes so far); may be empty.
    std::function<void(int, size_t)> progress;
    int scripts = 0, waves = 0;
    size_t sample_bytes = 0;
    std::vector<std::string> warnings;
};

// The named script entries (any case) and bare wave paths (ending in .wav), with every wave
// they use. Unknown names are warnings; fails only if the manifest cannot be read.
bool convert(const gamefs::GameFS& fs, const std::vector<std::string>& names, Result* out, std::string* err);

// v0.66.0 sound/music.txt (source/game/music.h, Table): every entry of the manifest's files whose
// "GameData" says how it behaves as a piece of music, a line each: its name, then key=value fields
// with tabs between them. `names` gets the pieces' names as the scripts spell them.
bool music_table(const gamefs::GameFS& fs, std::string* text, std::vector<std::string>* names, std::string* err);

}  // namespace sndc
