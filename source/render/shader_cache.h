// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.0 every shader of the renderers is compiled here: from its Cg text by the console's
// compiler the first time, and from the program kept on the memory card after that
// (shared/shader_store.h). [Ours]
#pragma once

#include <stdint.h>

namespace render {

// Reads "<data_dir>/shaders.bin" (the programs of earlier runs). Before the first shader.
void shader_cache_open(const char* data_dir);
// A shader object ready to attach, or 0 (the reason is in the log). `stage`:
// GL_CG_VERTEX_SHADER_EXT or GL_CG_FRAGMENT_SHADER_EXT. (vitaGL takes the plain GL_*_SHADER for
// GLSL.)
unsigned compile_shader(unsigned stage, const char* text, const char* what);
// Writes the file again if a shader was compiled since the last call; does nothing otherwise.
void shader_cache_save();
#ifdef L4D2VITA_ONLINE_TEST
// v1.0.6 test programs: compiles every <data_dir>/lab/NN.cg there is (a pixel program each, NN from 01) and writes the
// machine code beside it, to see what the compiler makes of a text.
void shader_lab(const char* data_dir);
#endif

}  // namespace render
