// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// The game's Xbox 360 controls on the Vita. [Data] left4dead2/cfg/360controller.cfg:
//   A jump, B reload, X use, Y last weapon, RT fire, LT shove, LB crouch on or off, RB turn around, left stick pressed: speak
//   about what you look at, right stick pressed: zoom, D-pad up flashlight, left throwable, right first aid, down pills, START
//   menu, BACK scores.
// The Vita's face buttons lie where the 360's do. Its two shoulder buttons are the triggers. [Ours] it has no bumpers and its
// sticks can't be pressed. v1.0.3 the bumpers are the upper left and right of the rear touchpad (asked for by players), the
// pressed sticks the lower corners of the screen (plat::touch_button).
#pragma once

#include <stdint.h>

#include "../platform/input.h"

namespace demo::btn {

constexpr uint32_t kBack = 0x1, kStart = 0x8;                                  // SELECT, START (the values are SCE_CTRL_*'s)
constexpr uint32_t kFlashlight = 0x10, kFirstAid = 0x20, kPills = 0x40, kThrowable = 0x80;  // the D-pad: up, right, down, left
constexpr uint32_t kShove = 0x100, kFire = 0x200;                              // L, R
constexpr uint32_t kLastWeapon = 0x1000, kReload = 0x2000, kJump = 0x4000, kUse = 0x8000;  // TRIANGLE, CIRCLE, CROSS, SQUARE
constexpr uint32_t kCrouch = plat::kTouchLB, kTurnAround = plat::kTouchRB, kSpeak = plat::kTouchLS, kZoom = plat::kTouchRS;

}  // namespace demo::btn
