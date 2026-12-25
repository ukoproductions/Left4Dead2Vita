// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.4: what a material's own keys do to its picture beyond "picture times light", by the game's rules, for
// maps/<name>.vlamp (vlampfmt::Look) and the .vmap's material flags.
#pragma once

#include "vlamp_format.h"
#include "vmt.h"

namespace look {

// What the rules need of the base picture ([SDK] ITexture::IsTranslucent: the VTF's alpha flags).
struct Picture {
    bool alpha = false;
    int frames = 1;
};

// What the picture's alpha does.
enum class Alpha {
    Solid,  // nothing: drawn whole
    Test,   // cut out where it is under the reference
    Blend   // mixed with what is behind (or added to it)
};
Alpha alpha_use(const vmt::Material& m, const Picture& base);

// The material's record, all but `material` and the frames' textures. False: it needs none.
bool material_look(const vmt::Material& m, const Picture& base, vlampfmt::Look* out);

// The texture that goes into the material's second place for it: the glow's mask, or UnlitTwoTexture's
// second picture (normalized; empty: none).
std::string second_texture(const vmt::Material& m, const vlampfmt::Look& l);

}  // namespace look
