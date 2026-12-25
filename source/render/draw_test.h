// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// 0.55.8: the per-draw CPU cost test. A diagnostic, run once at start-up when
// "ux0:data/l4d2vita/drawtest.txt" exists. It measures what one glDrawElements costs the CPU
// through vitaGL, and what each kind of state change adds to it, before any draw path is changed
// for speed. [Ours]
//
// Why: the world takes about 14 us of CPU per draw (docs/AUDIT_perf_baseline.md 1b, 1c), which
// is 5-8 ms a frame, and every renderer pays the same per-draw cost. Our own per-draw code is a
// few lookups and comparisons. vitaGL's draw path [vitaGL source, draw.c, custom_shaders.c]
// re-sets on every draw the fragment program, each texture unit the program samples, the
// vertex program (through its patched-program cache) and each vertex stream, and re-uploads the
// whole uniform buffer after any glUniform* or glUseProgram. This test separates those costs.
//
// How: each round draws N one-triangle draws from a vertex and an index buffer, with world-like
// programs (the lit world program's three attributes from the map's own vertex layout, and 1, 2
// or 4 textures), changing one kind of state before every draw. Only the CPU time of the N
// calls is timed; the scene is started before it, and the GPU drained and the frame swapped
// after it (untimed; vsync off while the test runs, so the frames flash by). The variants take
// turns for several rounds; the median CPU time per draw is logged, with each variant's cost
// over the one that changes nothing, and free memory before and after (it must come back: see
// draw_test.cpp on 0.55.8's leak).
#pragma once

namespace render {

// Draws into the back buffer with generated textures; nothing from the game's data.
void run_draw_test(int screen_w, int screen_h);

}  // namespace render
