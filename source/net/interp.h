// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.62.5: showing another Vita's survivors and infected smoothly. [SDK, from memory] Source
// draws other players a short time in the past (cl_interp), between two snapshots it already
// has, so every frame lands between real positions instead of chasing the newest one. This is
// our own version of that idea:
//
// - Clock: follows the sender's clock from the timestamps its packets carry. The packet that
//   arrived soonest sets the offset (a late one is late, not a new clock), drifting back by 2 ms a
//   second so a link that has become slower is followed. The delay shown behind is one send
//   interval, plus twice the usual lateness, plus 8 ms ([Ours]), between 40 and 200 ms: as little
//   as keeps the next snapshot in hand. The time shown runs on with the frames and is eased
//   (at most 10% faster or slower) toward where it should be, so it never jumps or goes back.
// - History: a sender's samples in time order; the two around a moment and how far between.
#pragma once

#include <math.h>
#include <stdint.h>

namespace netinterp {

class Clock {
public:
    void reset() { *this = Clock(); }
    bool ready() const { return have_; }

    // The sender's clock in seconds from a packet's wrapping millisecond stamp: continuous across
    // the wrap.
    double unwrap(uint32_t ms) {
        if (!have_raw_) {
            have_raw_ = true;
            raw_ = ms;
            base_ = ms / 1000.0;
            return base_;
        }
        base_ += static_cast<int32_t>(ms - raw_) / 1000.0;
        raw_ = ms;
        return base_;
    }

    // A packet stamped `sent` (the sender's seconds) arrived at `now` (ours).
    void sample(double sent, double now) {
        const double s = sent - now;
        if (!have_) {
            have_ = true;
            offset_ = s;
            last_now_ = now;
            last_sent_ = sent;
            shown_ = sent - kMaxDelay;
            return;
        }
        offset_ -= (now - last_now_) * kDrift;
        if (offset_ < s) offset_ = s;
        last_now_ = now;
        const float late = static_cast<float>(offset_ - s);
        late_ += (late - late_) * 0.1f;
        if (sent > last_sent_) {
            const float iv = static_cast<float>(sent - last_sent_);
            if (iv < 0.5f) interval_ += (iv - interval_) * 0.1f;
            last_sent_ = sent;
        }
    }

    float delay() const {
        float d = interval_ + 2.f * late_ + 0.008f;
        return d < kMinDelay ? kMinDelay : d > kMaxDelay ? kMaxDelay : d;
    }

    // The sender's time to show this frame (`now` ours): steady, never back. The frame's length
    // is the time since the last call.
    double advance(double now) {
        if (!have_) return 0;
        double fd = last_adv_ > 0 ? now - last_adv_ : 0;
        last_adv_ = now;
        fd = fd < 0 ? 0 : fd > 0.25 ? 0.25 : fd;
        const float dt = static_cast<float>(fd);
        const double target = now + offset_ - delay();
        double next = shown_ + dt;
        const double err = target - next;
        if (err > 0.25 || err < -0.25) {
            next = target;  // far off (the start, a stall): there at once
        } else {
            // The gap closed over about a quarter second, at most a tenth of the frame.
            double c = err * dt * 4.0;
            const double most = 0.1 * dt;
            c = c > most ? most : c < -most ? -most : c;
            next += c;
        }
        if (next > shown_) shown_ = next;
        return shown_;
    }
    double shown() const { return shown_; }

    static constexpr float kMinDelay = 0.04f, kMaxDelay = 0.2f;
    static constexpr double kDrift = 0.002;

private:
    bool have_ = false, have_raw_ = false;
    uint32_t raw_ = 0;
    double base_ = 0;
    double offset_ = 0, last_now_ = 0, last_sent_ = 0, shown_ = 0, last_adv_ = 0;
    float late_ = 0, interval_ = 1.f / 30.f;
};

// Samples of type S (with a `double t`) in time order, the last N.
template <class S, int N>
class History {
public:
    void clear() { n_ = head_ = 0; }
    int size() const { return n_; }
    const S& at(int k) const { return buf_[(head_ + k) % N]; }
    S& at(int k) { return buf_[(head_ + k) % N]; }
    const S& newest() const { return at(n_ - 1); }
    void drop_oldest() {
        if (n_ == 0) return;
        head_ = (head_ + 1) % N;
        --n_;
    }

    // False (and nothing kept) for a sample no newer than the newest: a late or doubled packet.
    bool push(const S& s) {
        if (n_ > 0 && !(s.t > newest().t)) return false;
        if (n_ == N) {
            head_ = (head_ + 1) % N;
            --n_;
        }
        buf_[(head_ + n_) % N] = s;
        ++n_;
        return true;
    }

    // The samples around `t`: a <= b, and how far from a to b (0..1). Before the first, both the
    // first; after the newest, both the newest (the caller may carry it on). -1 when empty.
    void around(double t, int* a, int* b, float* frac) const {
        *frac = 0;
        if (n_ == 0) {
            *a = *b = -1;
            return;
        }
        if (t <= at(0).t) {
            *a = *b = 0;
            return;
        }
        if (t >= newest().t) {
            *a = *b = n_ - 1;
            return;
        }
        for (int k = 0; k + 1 < n_; ++k) {
            const double t0 = at(k).t, t1 = at(k + 1).t;
            if (t >= t0 && t < t1) {
                *a = k;
                *b = k + 1;
                *frac = static_cast<float>((t - t0) / (t1 - t0));
                return;
            }
        }
        *a = *b = n_ - 1;
    }

private:
    S buf_[N];
    int n_ = 0, head_ = 0;
};

// v0.62.6 a remote player's place, checked once as it comes, from the last place checked
// (`first`: from where its body is). [Ours] It may go no further than 1000 units/s for the time
// between them (`span`, seconds, at most 1) plus 64 units (above any survivor's speed, with room
// for jitter). Where the hull fits there, there; else as far as a sweep from the last place goes
// (left as claimed if even that starts stuck). `fits(pos)` and `sweep(from, to, end)` are the
// world's (sweep returns false when it starts stuck). `to` is changed in place.
template <class Fits, class Sweep>
void check_place(const float from[3], float to[3], double span, bool first, Fits fits, Sweep sweep) {
    const float dx = to[0] - from[0], dy = to[1] - from[1], dz = to[2] - from[2];
    const float d = sqrtf(dx * dx + dy * dy + dz * dz);
    const double s = first ? 0.0 : span < 0.0 ? 0.0 : span > 1.0 ? 1.0 : span;
    const float most = 1000.f * static_cast<float>(s) + 64.f;
    if (d > most)
        for (int k = 0; k < 3; ++k) to[k] = from[k] + (to[k] - from[k]) * (most / d);
    if (fits(to)) return;
    float end[3];
    if (sweep(from, to, end))
        for (int k = 0; k < 3; ++k) to[k] = end[k];
}

// The shorter way from one angle (degrees) to another, `f` of the way.
inline float lerp_angle(float from, float to, float f) {
    float d = fmodf(to - from, 360.f);  // (-360, 360), and no loop for a strange value
    if (d > 180.f) d -= 360.f;
    if (d < -180.f) d += 360.f;
    return from + d * f;
}

}  // namespace netinterp
