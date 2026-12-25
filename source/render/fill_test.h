// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// 0.55.3: the per-pixel fill test. A diagnostic, run once at start-up when
// "ux0:data/l4d2vita/filltest.txt" exists. It measures what one alpha-blended pixel costs the GPU
// for several fragment program variants, before any shader is changed for speed. [Ours]
//
// Why: 0.55.2 halved the particle program's texture reads and GPU time didn't move (28.31 vs
// 28.28 ms at the c1m1 spawn; docs/AUDIT_perf_baseline.md 1h). So the cost of a pixel is in
// something else: the interpolated inputs, the 32-bit arithmetic, the conversion to the 8-bit
// output, or the blend. This test separates those.
//
// How: each frame clears the back buffer and draws N full-screen quads, blended and depth tested
// like particles, with one variant. The GPU is drained before the frame and waited for after it
// (as the perf report's GPU samples are), then swapped with vsync off (0.55.9; 0.55.4 didn't
// swap, which leaked memory: fill_test.cpp). The variants take turns, frame by frame, for several
// rounds; the median of each is logged, less the clear-only frame, per pixel shaded.
#pragma once

namespace render {

// data_dir: where textures/ is (the test draws the smoke texture the c1m1 smoke uses, or a
// generated one if it's missing). Draws into the back buffer; only the last frame is shown.
void run_fill_test(const char* data_dir, int screen_w, int screen_h);

}  // namespace render
