// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "read_ahead.h"

#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include <algorithm>
#include <mutex>

namespace anim {

using vchrfmt::VanmAnim;
using vchrfmt::VanmSequence;
using vchrfmt::VanmView;

namespace {
// The sequences to show, each once, and then the animations of their grids and of the layers on top of them.
struct Shown {
    const VanmView& lib;
    std::vector<uint8_t> seen;
    std::vector<uint32_t> todo;
    explicit Shown(const VanmView& l) : lib(l), seen(l.header->sequences.count, 0) {}
    void add(int64_t s) {
        if (s < 0 || s >= static_cast<int64_t>(seen.size()) || seen[static_cast<size_t>(s)]) return;
        seen[static_cast<size_t>(s)] = 1;
        todo.push_back(static_cast<uint32_t>(s));
    }
    void mark(std::vector<uint8_t>* wanted) {
        const uint32_t anims = lib.header->anims.count;
        wanted->resize(anims, 0);
        for (size_t t = 0; t < todo.size(); ++t) {
            const VanmSequence& q = lib.sequences[todo[t]];
            const uint16_t* grid = lib.grid(q);
            for (uint32_t k = 0; k < q.group[0] * q.group[1]; ++k)
                if (grid[k] < anims) (*wanted)[grid[k]] = 1;
            for (uint32_t k = 0; k < q.layer_count; ++k) add(lib.layers[q.layer_first + k].sequence);
        }
    }
};
}  // namespace

void reach_labels(const VanmView& lib, const char* const* labels, int count, std::vector<uint8_t>* wanted) {
    if (!lib.header) return;
    Shown shown(lib);
    for (uint32_t s = 0; s < lib.header->sequences.count; ++s)
        for (int i = 0; i < count; ++i)
            if (strcasecmp(lib.str(lib.sequences[s].label), labels[i]) == 0) shown.add(s);
    shown.mark(wanted);
}

void reach(const VanmView& lib, const char* const* acts, int count, std::vector<uint8_t>* wanted) {
    if (!lib.header) return;
    const uint32_t seqs = lib.header->sequences.count;
    Shown shown(lib);
    std::vector<uint32_t> keys(static_cast<size_t>(count > 0 ? count : 0));
    for (int i = 0; i < count; ++i) keys[static_cast<size_t>(i)] = vchrfmt::name_key(acts[i]);
    for (uint32_t s = 0; s < seqs; ++s) {
        const VanmSequence& q = lib.sequences[s];
        if (q.flags & vchrfmt::VANMS_AUTOPLAY) shown.add(s);
        const char* act = lib.str(q.activity);
        if (!act[0]) continue;
        const uint32_t key = lib.act_keys ? lib.act_keys[s] : vchrfmt::name_key(act);
        for (int i = 0; i < count; ++i) {
            const size_t n = strlen(acts[i]);
            const bool all = n > 0 && acts[i][n - 1] == '*';
            if (all ? strncasecmp(act, acts[i], n - 1) != 0 : key != keys[static_cast<size_t>(i)] || strcasecmp(act, acts[i]) != 0) continue;
            shown.add(s);
            break;
        }
    }
    shown.mark(wanted);
}

uint32_t ReadAhead::want(const Source& s, const std::vector<uint8_t>& wanted) {
    if (!s.lib || !s.lib->header || !s.lib->anim_data) return 0;  // whole in memory
    std::vector<uint32_t> list;
    for (uint32_t k = 0; k < s.lib->header->anims.count && k < wanted.size(); ++k)
        if (wanted[k] && !__atomic_load_n(&s.lib->anim_data[k], __ATOMIC_ACQUIRE)) list.push_back(k);
    std::sort(list.begin(), list.end(), [&](uint32_t a, uint32_t b) { return s.lib->anims[a].channel_flags < s.lib->anims[b].channel_flags; });
    std::lock_guard<plat::Mutex> lock(mu_);
    Piece p;
    p.src = s;
    for (uint32_t k : list) {
        const VanmAnim& a = s.lib->anims[k];
        const uint32_t end = a.channel_flags + data_bytes(a);
        if (!p.anims.empty() && (a.channel_flags > p.at + p.bytes + kGap || end - p.at > kPiece)) {
            queue_.push_back(std::move(p));
            p = Piece();
            p.src = s;
        }
        if (p.anims.empty()) p.at = a.channel_flags;
        p.bytes = std::max(p.bytes, end - p.at);
        p.anims.push_back(k);
    }
    if (!p.anims.empty()) queue_.push_back(std::move(p));
    return static_cast<uint32_t>(list.size());
}

void ReadAhead::forget(void* who) {
    for (;;) {
        {
            std::lock_guard<plat::Mutex> lock(mu_);
            queue_.erase(std::remove_if(queue_.begin(), queue_.end(), [&](const Piece& p) { return p.src.who == who; }), queue_.end());
            if (busy_ != who) return;
        }
        plat::nap(500);
    }
}

bool ReadAhead::idle() {
    std::lock_guard<plat::Mutex> lock(mu_);
    return queue_.empty() && !busy_;
}

ReadAhead::Stats ReadAhead::take_stats() {
    std::lock_guard<plat::Mutex> lock(mu_);
    const Stats s = stats_;
    stats_ = Stats();
    return s;
}

bool ReadAhead::step() {
    Piece p;
    {
        std::lock_guard<plat::Mutex> lock(mu_);
        if (queue_.empty()) return false;
        p = std::move(queue_.front());
        queue_.pop_front();
        busy_ = p.src.who;
    }
    // Without the lock: whoever needs an animation meanwhile reads it itself. What cannot be read here is tried
    // again then, and told of there.
    Stats did;
    if (buf_.size() < p.bytes) buf_.resize(p.bytes);
    if (p.src.read(p.src.who, buf_.data(), p.bytes, p.at)) {
        did.reads = 1;
        for (uint32_t k : p.anims) {
            const VanmAnim& a = p.src.lib->anims[k];
            const uint32_t n = data_bytes(a);
            if (__atomic_load_n(&p.src.lib->anim_data[k], __ATOMIC_ACQUIRE)) continue;
            uint8_t* d = static_cast<uint8_t*>(malloc(n ? n : 1));
            if (!d) {
                ++did.failed;
                break;
            }
            memcpy(d, buf_.data() + (a.channel_flags - p.at), n);
            if (p.src.take(p.src.who, k, d)) {
                ++did.animations;
                did.bytes += n;
            } else {
                free(d);
            }
        }
    } else {
        ++did.failed;
    }
    std::lock_guard<plat::Mutex> lock(mu_);
    if (queue_.empty()) std::vector<uint8_t>().swap(buf_);
    busy_ = nullptr;
    stats_.reads += did.reads;
    stats_.animations += did.animations;
    stats_.bytes += did.bytes;
    stats_.failed += did.failed;
    return true;
}

}  // namespace anim
