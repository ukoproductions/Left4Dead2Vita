// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "voice.h"

#include <math.h>
#include <string.h>

namespace voice {
namespace {

inline int16_t whole(float v) { return static_cast<int16_t>(v > 32767.f ? 32767.f : v < -32768.f ? -32768.f : v); }
inline int kept(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

// [ITU-T G.722] the band filter: 24 coefficients, the same from both ends.
constexpr float kHalf[12] = {3.f / 8192, -11.f / 8192, -11.f / 8192, 53.f / 8192, 12.f / 8192, -156.f / 8192,
                             32.f / 8192, 362.f / 8192, -210.f / 8192, -805.f / 8192, 951.f / 8192, 3876.f / 8192};
constexpr float tap(int i) { return kHalf[i < 12 ? i : 23 - i]; }
struct Taps {
    float even[12], odd[12];
};
constexpr Taps taps() {
    Taps t{};
    for (int i = 0; i < 12; ++i) {
        t.even[i] = tap(2 * i);
        t.odd[i] = tap(2 * i + 1);
    }
    return t;
}
constexpr Taps kTaps = taps();

// [IMA] "Recommended Practices for Enhancing Digital Audio Compatibility", 1992: the steps, and how a 4-bit code moves them.
constexpr int kSteps = 89;
constexpr int16_t kStep[kSteps] = {7,    8,    9,    10,   11,   12,   13,    14,    16,    17,    19,    21,    23,    25,    28,    31,    34,    37,
                                   41,   45,   50,   55,   60,   66,   73,    80,    88,    97,    107,   118,   130,   143,   157,   173,   190,   209,
                                   230,  253,  279,  307,  337,  371,  408,   449,   494,   544,   598,   658,   724,   796,   876,   963,   1060,  1166,
                                   1282, 1411, 1552, 1707, 1878, 2066, 2272,  2499,  2749,  3024,  3327,  3660,  4026,  4428,  4871,  5358,  5894,  6484,
                                   7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767};
constexpr int8_t kMove[8] = {-1, -1, -1, -1, 2, 4, 6, 8};

// [Ours] What the two samples before let one expect, in 64ths: four pairs, found by measuring 90 lines of speech.
constexpr int kExpect[4][2] = {{68, -39}, {93, -31}, {38, 25}, {-38, -8}};
constexpr int kPart = 32;  // samples that share one of them
// Where the lower half stands: its last two samples and the step.
struct Low {
    int a, b, step;
};
// One step of the lower half: what `code` adds to what was expected.
inline int walk(int code, const int* expect, Low* l) {
    const int s = kStep[l->step];
    int d = s >> 3;
    if (code & 4) d += s;
    if (code & 2) d += s >> 1;
    if (code & 1) d += s >> 2;
    const int e = (expect[0] * l->a + expect[1] * l->b) / 64;
    l->b = l->a;
    l->a = kept(e + (code & 8 ? -d : d), -32768, 32767);
    l->step = kept(l->step + kMove[code & 7], 0, kSteps - 1);
    return l->a;
}
// The code whose step comes nearest to `want`.
inline int nearest(int want, const int* expect, const Low& l) {
    int d = want - (expect[0] * l.a + expect[1] * l.b) / 64, c = 0;
    if (d < 0) c = 8, d = -d;
    const int s = kStep[l.step];
    if (d >= s) c |= 4, d -= s;
    if (d >= s >> 1) c |= 2, d -= s >> 1;
    if (d >= s >> 2) c |= 1;
    return c;
}

// The upper half is close to noise: a sample says nothing about the next, so its 2 bits are a sign and one of two levels.
// [Ours] levels and moves near those that fit noise best (Max; Jayant), tried on the survivors' own lines.
constexpr int kLoud = 7, kQuiet = -4;
inline float level(int code, int* step) {
    const float s = kStep[*step];
    const float v = code & 1 ? 3.3f * s : s;
    *step = kept(*step + (code & 1 ? kLoud : kQuiet), 0, kSteps - 1);
    return code & 2 ? -v : v;
}

}  // namespace

void Gain::apply(int16_t* s, int n) {
    for (int i = 0; i < n; ++i) {
        const int a = s[i] < 0 ? -s[i] : s[i];
        sum_ += a;
        if (a > top_) top_ = a;
        s[i] = whole(static_cast<float>(s[i]) * (from_ + (to_ - from_) * static_cast<float>(at_) / (kStep - 1)));
        if (++at_ < kStep) continue;
        const float mean = static_cast<float>(sum_ / kStep);
        const float loud = mean + (static_cast<float>(top_) - mean) * kPeak;
        from_ = to_;
        to_ = (loud * kMost <= 32767.f ? kMost : 32767.f / loud) * kScale;
        at_ = sum_ = top_ = 0;
    }
}

void Coder::code(const int16_t in[kBlock], uint8_t out[kBytes]) {
    memset(out, 0, kBytes);
    for (int i = 0; i < 2; ++i) {
        out[2 * i] = static_cast<uint8_t>(low_[i]);
        out[2 * i + 1] = static_cast<uint8_t>(low_[i] >> 8);
    }
    out[4] = static_cast<uint8_t>(low_step_);
    out[5] = static_cast<uint8_t>(high_step_);
    uint8_t* const lows = out + 7;
    uint8_t* const highs = lows + kBlock / 4;
    float x[24 + kBlock];
    memcpy(x, past_, sizeof past_);
    for (int i = 0; i < kBlock; ++i) x[24 + i] = in[i];
    memcpy(past_, x + kBlock, sizeof past_);
    int low[kBlock / 2];
    for (int k = 0; k < kBlock / 2; ++k) {
        const float* newest = x + 24 + 2 * k + 1;
        float a = 0, b = 0;
        for (int i = 0; i < 12; ++i) {
            a += kTaps.even[i] * newest[-2 * i];
            b += kTaps.odd[i] * newest[-2 * i - 1];
        }
        low[k] = whole(a + b);
        const float h = a - b;
        const int c = (h < 0 ? 2 : 0) | (fabsf(h) > 2.15f * kStep[high_step_] ? 1 : 0);
        level(c, &high_step_);
        highs[k >> 2] = static_cast<uint8_t>(highs[k >> 2] | c << 2 * (k & 3));
    }
    Low now{low_[0], low_[1], low_step_};
    for (int p = 0; p < kBlock / 2; p += kPart) {
        Low best_end = now;
        float best = -1;
        int which = 0;
        uint8_t codes[4][kPart];
        for (int e = 0; e < 4; ++e) {  // each way, to the end; the one with the least noise it is
            Low l = now;
            float off = 0;
            for (int k = 0; k < kPart; ++k) {
                codes[e][k] = static_cast<uint8_t>(nearest(low[p + k], kExpect[e], l));
                const float d = static_cast<float>(walk(codes[e][k], kExpect[e], &l) - low[p + k]);
                off += d * d;
            }
            if (best >= 0 && off >= best) continue;
            best = off;
            best_end = l;
            which = e;
        }
        now = best_end;
        out[6] = static_cast<uint8_t>(out[6] | which << 2 * (p / kPart));
        for (int k = 0; k < kPart; ++k) lows[(p + k) >> 1] = static_cast<uint8_t>(lows[(p + k) >> 1] | codes[which][k] << (k & 1 ? 4 : 0));
    }
    low_[0] = now.a, low_[1] = now.b;
    low_step_ = now.step;
}

void Decoder::join(const float* low, const float* high, int16_t* out) {
    float s[12 + kBlock / 2], d[12 + kBlock / 2];
    memcpy(s, sum_, sizeof sum_);
    memcpy(d, diff_, sizeof diff_);
    for (int k = 0; k < kBlock / 2; ++k) {
        s[12 + k] = low[k] + high[k];
        d[12 + k] = low[k] - high[k];
    }
    memcpy(sum_, s + kBlock / 2, sizeof sum_);
    memcpy(diff_, d + kBlock / 2, sizeof diff_);
    for (int k = 0; k < kBlock / 2; ++k) {
        float a = 0, b = 0;
        for (int i = 0; i < 12; ++i) {
            a += kTaps.even[i] * d[12 + k - i];
            b += kTaps.odd[i] * s[12 + k - i];
        }
        out[2 * k] = whole(2.f * a);
        out[2 * k + 1] = whole(2.f * b);
    }
}

void Decoder::decode(const uint8_t in[kBytes], int16_t out[kBlock]) {
    const auto sample = [&](int i) { return static_cast<int>(static_cast<int16_t>(static_cast<uint16_t>(in[i] | in[i + 1] << 8))); };
    Low l{sample(0), sample(2), kept(in[4], 0, kSteps - 1)};
    int high_step = kept(in[5], 0, kSteps - 1);
    const uint8_t* const lows = in + 7;
    const uint8_t* const highs = lows + kBlock / 4;
    float low[kBlock / 2], high[kBlock / 2];
    for (int k = 0; k < kBlock / 2; ++k) {
        low[k] = static_cast<float>(walk(lows[k >> 1] >> (k & 1 ? 4 : 0) & 15, kExpect[in[6] >> 2 * (k / kPart) & 3], &l));
        high[k] = level(highs[k >> 2] >> 2 * (k & 3) & 3, &high_step);
    }
    join(low, high, out);
}

void Decoder::gap(int16_t out[kBlock]) {
    const float none[kBlock / 2] = {};
    join(none, none, out);
}

size_t write(const Packet& p, uint8_t* out, size_t cap) {
    if (p.what == Packet::Hello) {
        if (cap < 1) return 0;
        out[0] = Packet::Hello;
        return 1;
    }
    const size_t n = 5 + static_cast<size_t>(p.count) * kBytes;
    if (p.what != Packet::Speech || p.count < 1 || p.count > kMostBlocks || p.speaker > 3 || cap < n) return 0;
    out[0] = Packet::Speech;
    out[1] = p.speaker;
    out[2] = static_cast<uint8_t>(p.first);
    out[3] = static_cast<uint8_t>(p.first >> 8);
    out[4] = p.count;
    memcpy(out + 5, p.blocks, n - 5);
    return n;
}

bool read(const uint8_t* body, size_t n, Packet* out) {
    if (n == 1 && body[0] == Packet::Hello) {
        out->what = Packet::Hello;
        out->count = 0;
        return true;
    }
    if (n < 5 || body[0] != Packet::Speech || body[1] > 3 || body[4] < 1 || body[4] > kMostBlocks || n != 5 + static_cast<size_t>(body[4]) * kBytes) return false;
    out->what = Packet::Speech;
    out->speaker = body[1];
    out->first = static_cast<uint16_t>(body[2] | body[3] << 8);
    out->count = body[4];
    memcpy(out->blocks, body + 5, n - 5);
    return true;
}

void Line::put(uint16_t n, const uint8_t block[kBytes], double now) {
    const bool fresh = !any_ || !speaking(now);  // the first of all, or of a new sentence
    heard_ = now;
    int ahead = static_cast<int16_t>(static_cast<uint16_t>(n - next_));
    if (any_ && ahead < 0 && !(fresh && !running_ && waiting() <= 0)) {
        if (ahead > -2 * kPlaces) {
            ++late_;
            return;
        }
        ahead = kPlaces;  // far off: he began to count anew
    }
    if (!any_ || ahead >= kPlaces || (fresh && !running_ && waiting() <= 0)) {
        for (Place& p : places_) p.here = false;
        next_ = n;
        newest_ = static_cast<uint16_t>(n - 1);
        running_ = false;
        age_ = 0;
        any_ = true;
    }
    Place& p = places_[n & (kPlaces - 1)];
    p.here = true;
    memcpy(p.block, block, kBytes);
    if (static_cast<int16_t>(static_cast<uint16_t>(n - newest_)) > 0) newest_ = n;
}

// The next 16 ms into pcm_. False: nothing is there, nor anything after it.
bool Line::next_block() {
    if (waiting() <= 0) return false;
    memmove(pcm_, pcm_ + kBlock, 8 * sizeof pcm_[0]);
    Place& p = places_[next_ & (kPlaces - 1)];
    if (p.here) {
        dec_.decode(p.block, pcm_ + 8);
    } else {
        ++missing_;
        dec_.gap(pcm_ + 8);
    }
    p.here = false;
    ++next_;
    at_ = 0;
    return true;
}

float Line::take(float* out, int frames, float volume) {
    // [Ours] up from 16,000 to 48,000: for each of the three places a sample is needed at, 8 samples around it, weighted by a
    // low pass at 7.4 kHz (a sine over its own width, under a cosine window), or the voice's mirror image would hiss above it.
    static float w[3][8];
    static bool made = false;
    if (!made) {
        for (int p = 0; p < 3; ++p) {
            float total = 0;
            for (int i = 0; i < 8; ++i) {
                const float x = static_cast<float>(i) - 3.f - static_cast<float>(p) / 3.f;  // in samples, from the place
                const float a = 3.14159265f * x * 0.925f;
                w[p][i] = (fabsf(a) < 1e-4f ? 1.f : sinf(a) / a) * (0.5f + 0.5f * cosf(3.14159265f * x / 4.4f));
                total += w[p][i];
            }
            for (int i = 0; i < 8; ++i) w[p][i] /= total;
        }
        made = true;
    }
    if (!running_) {
        if (waiting() <= 0) return 0;
        age_ += static_cast<float>(frames) / (3 * kRate);
        if (waiting() < kStart && age_ < kStartAnyway) return 0;
        running_ = true;
    }
    if (waiting() > kTooMuch) next_ = static_cast<uint16_t>(newest_ + 1 - kKeep);
    float top = 0;
    for (int i = 0; i < frames; ++i) {
        if (at_ == kBlock && !next_block()) {
            running_ = false;  // run dry: the next ones wait again
            age_ = 0;
            third_ = 0;
            break;
        }
        float v = 0;
        for (int k = 0; k < 8; ++k) v += w[third_][k] * static_cast<float>(pcm_[at_ + 1 + k]);
        v *= volume;
        out[i] += v;
        top = fabsf(v) > top ? fabsf(v) : top;
        if (++third_ == 3) third_ = 0, ++at_;
    }
    return top / 32768.f;
}

bool Gate::open(const int16_t* s, int n, float played, float held) {
    int64_t total = 0;
    for (int i = 0; i < n; ++i) total += s[i];
    const int mean = static_cast<int>(total / n);  // a microphone's zero is not always 0
    int64_t size = 0;
    for (int i = 0; i < n; ++i) size += s[i] > mean ? s[i] - mean : mean - s[i];
    const float now = static_cast<float>(size) / static_cast<float>(n);
    // The room: at once down to what is quieter, up by a tenth a second, so the pauses between words keep it where it is.
    room_ = room_ < 0 || now < room_ ? now : room_ * 1.0015f + 0.01f;
    float need = room_ * kAbove > kLeast ? room_ * kAbove : kLeast;
    mic_sum_ += now;
    played_sum_ += played;
    if (++blocks_ == kSecond) {
        if (played_sum_ > kPlays * kSecond) {
            const float back = mic_sum_ - room_ * kSecond;
            shares_[share_n_++ % kSeconds] = back > 0 ? back / played_sum_ : 0.f;
            echo_ = kMostEcho;
            for (int i = 0; i < kSeconds && i < share_n_; ++i)
                if (shares_[i] < echo_) echo_ = shares_[i];
        }
        mic_sum_ = played_sum_ = 0;
        blocks_ = 0;
    }
    if (held > kPlays && echo_ * held * kOver > need) need = echo_ * held * kOver;
    loud_ = now > need ? loud_ + 1 : 0;
    if (loud_ >= kSure) left_ = kHold;
    else if (left_ > 0) --left_;
    return left_ > 0;
}

float Ducker::step(float loudest, float dt) {
    constexpr float kTo = 0.55f, kAttack = 0.5f, kRelease = 2.5f, kThreshold = 0.15f;
    const float to = loudest > kThreshold ? kTo : 1.f;
    const float rate = (1.f - kTo) / (to < at_ ? kAttack : kRelease) * dt;
    at_ = at_ - to > rate ? at_ - rate : to - at_ > rate ? at_ + rate : to;
    return at_;
}

}  // namespace voice
