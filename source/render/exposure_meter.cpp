// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "exposure_meter.h"

#include <math.h>
#include <psp2/kernel/processmgr.h>
#include <string.h>
#include <vitaGL.h>

#include <atomic>

#include "../game/auto_exposure.h"

namespace render {
namespace meter {

namespace {

constexpr int kW = 960, kH = 544;
// [SDK] mat_exposure_center_region_x .9, _y .85: the middle of the picture is what counts.
constexpr int kX0 = 48, kX1 = 912, kY0 = 41, kY1 = 503;
constexpr int kColumns = 96, kRows = 40;
constexpr int kTurns = 8;  // every point's turn comes once in so many frames

float g_light[256];                    // a display value's linear light
float g_edge[autoexp::kSteps + 1];
std::atomic<int> g_skip{0};            // frames still to be left out
std::atomic<uint32_t> g_front{0};      // which of g_out is whole
uint32_t g_out[2][autoexp::kSteps];
uint32_t g_part[kTurns][autoexp::kSteps];
uint32_t g_turn = 0;
uint64_t g_cover[3][kCoverH];          // the last three frames: that many may be under way
int g_cover_at = 0;
std::atomic<uint32_t> g_us{0}, g_frames{0};

void look(void* address) {
    if (g_skip.load(std::memory_order_relaxed) > 0) {
        g_skip.fetch_sub(1, std::memory_order_relaxed);
        memset(g_part, 0, sizeof g_part);
    }
    const uint64_t t0 = sceKernelGetProcessTimeWide();
    const volatile uint32_t* px = static_cast<const volatile uint32_t*>(address);
    const int turn = static_cast<int>(g_turn++ % kTurns);
    uint32_t* bins = g_part[turn];
    memset(bins, 0, sizeof g_part[0]);
    for (int r = 0; r < kRows; ++r) {
        const int y = kY0 + (2 * r + 1) * (kY1 - kY0) / (2 * kRows);
        const uint64_t over = g_cover[0][y >> 4] | g_cover[1][y >> 4] | g_cover[2][y >> 4];
        for (int c = (turn + 5 * r) % kTurns; c < kColumns; c += kTurns) {
            const int x = kX0 + (2 * c + 1) * (kX1 - kX0) / (2 * kColumns);
            if (over >> (x >> 4) & 1u) continue;
            const uint32_t p = px[y * kW + x];
            // [Bin] luminance_compare_ps20b: these weights, on linear light.
            const float l = .2125f * g_light[p & 255u] + .7154f * g_light[p >> 8 & 255u] + .0721f * g_light[p >> 16 & 255u];
            int lo = 0, hi = autoexp::kSteps;
            while (hi - lo > 1) {
                const int m = (lo + hi) / 2;
                if (l >= g_edge[m]) lo = m;
                else hi = m;
            }
            ++bins[lo];
        }
    }
    const uint32_t back = 1u - g_front.load(std::memory_order_relaxed);
    for (int i = 0; i < autoexp::kSteps; ++i) {
        uint32_t n = 0;
        for (int t = 0; t < kTurns; ++t) n += g_part[t][i];
        g_out[back][i] = n;
    }
    g_front.store(back, std::memory_order_release);
    g_us.fetch_add(static_cast<uint32_t>(sceKernelGetProcessTimeWide() - t0), std::memory_order_relaxed);
    g_frames.fetch_add(1, std::memory_order_relaxed);
}

}  // namespace

void install() {
    for (int i = 0; i < 256; ++i) g_light[i] = powf(static_cast<float>(i) / 255.f, 2.2f);
    for (int i = 0; i <= autoexp::kSteps; ++i) g_edge[i] = autoexp::edge(i);
    vglSetDisplayCallback(look);
}

void start() { g_skip.store(4, std::memory_order_relaxed); }

void covered(const uint64_t rows[kCoverH]) {
    g_cover_at = (g_cover_at + 1) % 3;
    memcpy(g_cover[g_cover_at], rows, sizeof g_cover[0]);
}

bool seen(uint32_t* bins) {
    if (g_skip.load(std::memory_order_relaxed) > 0) return false;
    memcpy(bins, g_out[g_front.load(std::memory_order_acquire)], sizeof g_out[0]);
    uint32_t n = 0;
    for (int i = 0; i < autoexp::kSteps; ++i) n += bins[i];
    return n > 0;
}

float cost() {
    const uint32_t n = g_frames.exchange(0, std::memory_order_relaxed), us = g_us.exchange(0, std::memory_order_relaxed);
    return n ? static_cast<float>(us) / static_cast<float>(n) : 0.f;
}

}  // namespace meter
}  // namespace render
