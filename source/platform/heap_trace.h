// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.54.5: newlib heap diagnostics. v0.66.6: and what happens when the heap is full (heap_reclaim).
//
// The heap is one 128 MB memory block reserved at startup (VitaSDK's default
// _newlib_heap_size_user, 0x8000000). malloc takes space from its free lists and grows into the
// rest of the block with _sbrk_r only when no free chunk fits, and never gives it back except at
// the very top. The logs showed it growing to 119-127 MB with 66-79 MB in use, so something
// either peaks high for a moment or leaves the free space in pieces.
//
// The link wraps the allocation entry points (malloc, calloc, realloc, memalign, operator new
// and new[]: -Wl,--wrap=...). Each wrapper notes the caller's address and the size, then calls
// the real one. _sbrk_r is wrapped too: every time the heap grows, the growth is recorded with
// the request that caused it. Allocations of 256 KB or more are recorded as well. The records
// go into a fixed ring (no allocation, no logging inside malloc) and heap_trace_report() logs
// them from the main thread.
//
// Caller addresses are run-time code addresses. heap_trace_init() logs its own run-time address,
// so they can be mapped to functions with the build's ELF (arm-vita-eabi-addr2line -f -e
// build/vita/l4d2vita, after subtracting the difference between that and nm's address of
// plat::heap_trace_init).
#pragma once

#include <stddef.h>

namespace plat {

// Logs heap_trace_init's own run-time address (the reference for the caller addresses).
void heap_trace_init();
// The file being read (its path), credited to the allocations made until it is cleared (null).
void heap_trace_tag(const char* tag);
// Logs this window's heap: in use, the grown size and how much it grew, the largest requests and
// the growth by caller. Main thread, once per perf report.
void heap_trace_report();
// v0.66.6 [Ours] who gives memory back when the heap has none for a request: called by the thread that
// asked, in the middle of whatever it was doing, so it may only try its locks. Returns the bytes it freed;
// the request is then tried again, until it fits or nothing more comes back.
void heap_reclaim(size_t (*give)(void* who, size_t need), void* who);
// Logs the heap in use now and the change since the last mark: "heap: +N KB for <step>".
// Called between the map load's steps.
void heap_mark(const char* step);
// v1.0.1 bytes of the heap's block that nothing has now (the free pieces and what it has not grown into yet).
size_t heap_room();

}  // namespace plat
