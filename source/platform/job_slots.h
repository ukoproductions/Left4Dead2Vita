// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.1.0 How the job workers (jobs.h) share out work, apart from the Vita's threads so that the tests can run it:
// two batches at a time. What the main thread waits for (kNow) goes first; what was begun to run beside it (kAside) is
// left after each item when something urgent has come. Items are handed out one at a time by an atomic counter; nothing here
// holds a lock, as a worker that the sound threads interrupt must not hold up the main thread.
#pragma once

#include <stdint.h>

namespace plat {

class JobSlots {
public:
    using Fn = void (*)(void* ctx, int index, int worker);
    enum Lane { kNow, kAside, kLanes };

    // The caller's side (one thread only): opens a batch in a lane that is closed.
    void open(Lane l, int n, Fn fn, void* ctx) {
        Slot& s = slot_[l];
        s.fn = fn;
        s.ctx = ctx;
        s.n = n;
        __atomic_store_n(&s.next, 0, __ATOMIC_SEQ_CST);
        __atomic_store_n(&s.closing, 0, __ATOMIC_SEQ_CST);
        __atomic_store_n(&s.is_open, 1, __ATOMIC_SEQ_CST);
    }
    bool is_open(Lane l) const { return __atomic_load_n(&slot_[l].is_open, __ATOMIC_SEQ_CST) != 0; }

    // The caller does what is left; returns how many items it did.
    int help(Lane l) {
        Slot& s = slot_[l];
        int done = 0;
        for (int i; (i = __atomic_fetch_add(&s.next, 1, __ATOMIC_SEQ_CST)) < s.n; ++done) s.fn(s.ctx, i, 0);
        return done;
    }
    // The same, then waits for the workers still at an item. `sys.wait(lane)` sleeps until signal() was called for that lane
    // (or a little: it is asked again).
    template <class Sys>
    int close(Lane l, Sys& sys) {
        Slot& s = slot_[l];
        const int done = help(l);
        __atomic_store_n(&s.is_open, 0, __ATOMIC_SEQ_CST);
        __atomic_store_n(&s.closing, 1, __ATOMIC_SEQ_CST);
        while (__atomic_load_n(&s.inside, __ATOMIC_SEQ_CST) != 0) sys.wait(l);
        return done;
    }

    // A worker's side: works until neither lane has an item left. Returns the items it did.
    template <class Sys>
    int work(int worker, Sys& sys) {
        int done = 0;
        for (bool any = true; any;) {
            any = false;
            for (int l = 0; l < kLanes && !any; ++l) {
                if (!is_open(static_cast<Lane>(l))) continue;
                Slot& s = slot_[l];
                __atomic_fetch_add(&s.inside, 1, __ATOMIC_SEQ_CST);
                // (Closed meanwhile: nothing of it is read. Closed and opened anew: it is the new one's, wholly written.)
                if (__atomic_load_n(&s.is_open, __ATOMIC_SEQ_CST)) {
                    for (int i; (i = __atomic_fetch_add(&s.next, 1, __ATOMIC_SEQ_CST)) < s.n;) {
                        s.fn(s.ctx, i, worker);
                        ++done;
                        any = true;
                        if (l != kNow && is_open(kNow)) break;
                    }
                }
                if (__atomic_sub_fetch(&s.inside, 1, __ATOMIC_SEQ_CST) == 0 && __atomic_load_n(&s.closing, __ATOMIC_SEQ_CST)) sys.signal(static_cast<Lane>(l));
            }
        }
        return done;
    }

private:
    struct Slot {
        Fn fn = nullptr;
        void* ctx = nullptr;
        int n = 0;
        int next = 0;     // the next item to hand out
        int inside = 0;   // workers that may be using this slot
        int is_open = 0;
        int closing = 0;  // the caller waits, or has gone on: a worker that leaves last says so
    };
    Slot slot_[kLanes];
};

}  // namespace plat
