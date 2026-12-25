// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.63.0: builds the runtime's face files (source/shared/vface_format.h).
#pragma once

#include <cstdint>
#include <set>
#include <string>
#include <vector>

#include "gamefs.h"
#include "mdl.h"
#include "scenes.h"

namespace faces {

// A spoken wave's phonemes and emphasis ([SDK] CSentence, the wave's "VDAT" chunk).
struct Sentence {
    struct Phoneme {
        uint32_t code = 0;
        float start = 0, end = 0;
    };
    std::vector<Phoneme> phonemes;
    std::vector<scenes::Sample> emphasis;
    float length = 0;  // of the wave, seconds
};
bool sentence(const std::vector<uint8_t>& wav, Sentence* out);

struct SceneStats {
    size_t scenes = 0, missing = 0, events = 0, spoken = 0, with_phonemes = 0, bytes = 0;
};
// scenes/faces.vfsc and the scene table (scenes/lines.txt: `"<scene>" <ms>/<last speech ms>
// <sound>@<start ms>[@<actor>] ...`) of the scenes named; `sounds` gets every sound they play.
// v0.66.0 the scenes a map plays itself (`map_scenes`, lower case: logic_choreographed_scene) have
// more: every sound's actor, `=<actor>` for each one with a part, `!<n>@<ms>[@<actor>]` for each
// trigger event, and `"<scene>" -1` when the game's file has no such scene.
bool build_scenes(const gamefs::GameFS& fs, const std::vector<std::string>& names, const std::set<std::string>& map_scenes,
                  std::vector<uint8_t>* out, std::string* table, std::vector<std::string>* sounds, SceneStats* st,
                  std::vector<std::string>* warnings, std::string* err);

struct ModelStats {
    size_t controllers = 0, rules = 0, flexes = 0, deltas = 0, dropped = 0;
};
// faces/<model>.vface for a model whose .vchr has `m`'s vertices in their order. False with an
// empty *err: the model has no flexes.
bool build_model(const std::vector<uint8_t>& mdl_bytes, const mdl::Model& m, std::vector<uint8_t>* out, ModelStats* st, std::string* err);

}  // namespace faces
