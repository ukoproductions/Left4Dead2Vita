// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
// v0.49 (phase 10): which of up to kSlots threads is running the current code, so shared query
// structures (coll::World trace stamps, navm::NavMesh search scratch) keep one scratch set per
// thread. 0 is the main thread and anything unregistered; plat::Jobs registers its workers as
// 1..3. Without a registered function (host tools and tests) everything is slot 0.

namespace par {

// v1.1.0 4: the thread of the physics (it asks the coll::World alone, never the ways: those have kWays sets).
constexpr int kWays = 4, kPhysics = 4, kSlots = 5;
using SlotFn = int (*)();
inline SlotFn g_slot_fn = nullptr;

inline void set_slot_fn(SlotFn f) { g_slot_fn = f; }
inline int slot() {
    const int s = g_slot_fn ? g_slot_fn() : 0;
    return s >= 0 && s < kSlots ? s : 0;
}

}  // namespace par
