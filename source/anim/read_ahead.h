// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.0.1 Animation data read before it is needed. A big library keeps its animations in its file and reads each
// one when it is first shown (render::AnimLibrary): on the memory card that is 3 to 10 ms apiece, and in a user's
// log the first horde needed 105 of them, 175 ms in one frame. What a body can show follows from the activities
// its code asks for, so those are read beforehand: by a thread of their own, in the order they lie in the file and
// many with one read (the common infected's 284 with about 40). What nobody asked for is read when it is needed,
// as before.
#pragma once

#include <stdint.h>

#include <deque>
#include <vector>

#include "../platform/mutex.h"
#include "vchr_reader.h"

namespace anim {

// Marks (a byte for each animation of `lib`) what these activities can show: the animations of their sequences'
// blend grids, of the layers those play on top, and of the sequences that always play. A name that ends in '*'
// takes every activity that begins so. What is marked already stays marked.
void reach(const vchrfmt::VanmView& lib, const char* const* acts, int count, std::vector<uint8_t>* wanted);
// v1.1.0 The same for sequences by their own names (a scene's gestures), without the ones that always play.
void reach_labels(const vchrfmt::VanmView& lib, const char* const* labels, int count, std::vector<uint8_t>* wanted);

// Bytes of one animation's data, from its channel flags on.
inline uint32_t data_bytes(const vchrfmt::VanmAnim& a) { return a.frame_data + a.frames * a.frame_stride - a.channel_flags; }

class ReadAhead {
public:
    struct Source {
        void* who = nullptr;  // the library
        const vchrfmt::VanmView* lib = nullptr;
        // `bytes` of the blob from `at` on, as they are in the file; false unless all of them were read.
        bool (*read)(void* who, void* to, uint32_t bytes, uint32_t at) = nullptr;
        // An animation's data in memory from malloc, now the library's; false: it did not take it.
        bool (*take)(void* who, uint32_t anim, uint8_t* data) = nullptr;
    };
    static constexpr uint32_t kPiece = 128u << 10;  // [Ours] one read, so that a sound's never waits long for its turn
    static constexpr uint32_t kGap = 16u << 10;     // read along rather than read twice

    // Puts the marked animations that are not in memory yet into the queue. How many.
    uint32_t want(const Source& s, const std::vector<uint8_t>& wanted);
    // `who` goes: when this returns, nothing of its is in the queue or being read.
    void forget(void* who);
    bool idle();
    // The thread's work: one piece. False: nothing to do.
    bool step();

    struct Stats {
        uint32_t reads = 0, animations = 0, bytes = 0, failed = 0;
    };
    Stats take_stats();

private:
    struct Piece {
        Source src;
        uint32_t at = 0, bytes = 0;
        std::vector<uint32_t> anims;
    };
    plat::Mutex mu_;  // all but buf_
    std::deque<Piece> queue_;
    void* busy_ = nullptr;  // whose piece is being read
    Stats stats_;
    std::vector<uint8_t> buf_;  // the thread's own
};

}  // namespace anim
