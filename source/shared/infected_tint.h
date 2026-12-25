// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.49: Infected-shader colouring done by the GPU, shared by the converter and the runtime.
//
// [Data] An Infected-shader base texture is not a colour texture: its alpha is a greyscale
// luminance and its blue a skin mask (255 skin, 0 clothes). The game colours each texel from
// the material's $gradienttexture (a palette, e.g. 256x16: the top half skin-tone ramps, the
// bottom half clothing ramps), indexed by the luminance:
//   colour = lerp(palette[cloth_row][lum], palette[skin_row][lum], mask)
// The converter used to bake every (skin, cloth) pair into its own colour texture. It now
// writes each base once as "<base>_tintbase" (DXT5: the mask in RGB, the luminance in alpha)
// plus the palette (RGBA8, one level), and the shaders apply the formula above.
// Measured on the converter's own encoders (six commons materials, 24 variants): against the
// exact bake, the old baked DXT1 textures scored 38.6 dB PSNR and the DXT5 base 44.0 dB.
#pragma once

namespace tintfmt {

// The converter's (and so the runtime's) colour variants: variant k of a character takes skin
// row skin and clothing row cloth (0-based within each half of the palette). [Ours] co-prime
// strides so every pair differs in both; the same table the old baked variants used.
inline void variant_rows(int k, int skin_rows, int cloth_rows, int* skin, int* cloth) {
    const int ns = skin_rows > 0 ? skin_rows : 1, nc = cloth_rows > 0 ? cloth_rows : 1;
    *skin = (k * 3) % ns;
    *cloth = (k * 5 + 1) % nc;
}

// Shader constants for one (skin, cloth) pair on a palette w x h (rows top first, cloth rows
// start at h / 2): out = (v of the skin row, v of the cloth row, u scale, u offset), the
// texel centres, with u = luminance * scale + offset.
inline void shader_tint(int skin, int cloth, int w, int h, float out[4]) {
    const int half = h / 2;
    const float fh = static_cast<float>(h > 0 ? h : 1), fw = static_cast<float>(w > 1 ? w : 1);
    out[0] = (static_cast<float>(skin) + 0.5f) / fh;
    out[1] = (static_cast<float>(half + cloth) + 0.5f) / fh;
    out[2] = (fw - 1.f) / fw;
    out[3] = 0.5f / fw;
}

}  // namespace tintfmt
