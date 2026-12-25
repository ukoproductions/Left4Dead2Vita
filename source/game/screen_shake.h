// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.0 the screen shake: env_shake, explosions, a Tank's steps, a Charger's blows. Our own code from
// [SDK] CViewEffects (AddShake, CalcShake, ApplyShake) and UTIL_ScreenShake / ComputeShakeAmplitude;
// [Bin] the game's own (client.dll 0x101c1560, 0x101c0ba0; server.dll 0x1020c4a0) work the same.
//
// Platform-independent and host-tested.
#pragma once

#include <math.h>
#include <stdint.h>

namespace shake {

enum class Command : uint8_t { Start, Stop, Amplitude, Frequency };

constexpr int kMost = 32;               // shakes at once
constexpr float kMostAmplitude = 16.f;  // no shake is stronger where it starts
constexpr float kWeaponShare = 0.1f;    // [SDK] the weapon in view moves with this much of it, over the view's own

// What a player whose middle is at `at` feels of a shake set off at `centre`: less with distance, below 0
// (nothing) outside `radius`; radius 0: the same everywhere.
inline float felt(const float centre[3], const float at[3], float amplitude, float radius) {
    if (amplitude > kMostAmplitude) amplitude = kMostAmplitude;
    if (radius <= 0) return amplitude;
    const float d[3] = {centre[0] - at[0], centre[1] - at[1], centre[2] - at[2]};
    const float far = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    return far <= radius ? amplitude * (1.f - far / radius) : -1.f;
}

class View {
public:
    void clear() { n_ = 0; offset_[0] = offset_[1] = offset_[2] = roll_ = 0; }

    // `amplitude` as felt() gives it. Stop ends all of them; Amplitude and Frequency change the one that
    // lasts longest.
    void command(Command c, float amplitude, float frequency, float duration) {
        if (c == Command::Stop) {
            n_ = 0;
            return;
        }
        if (c == Command::Start) {
            if (n_ >= kMost) return;
            Shake& s = list_[n_++];
            s = Shake();
            s.amplitude = amplitude;
            s.frequency = frequency;
            s.duration = duration;
            s.end = now_ + duration;
            return;
        }
        Shake* longest = nullptr;
        for (int i = 0; i < n_; ++i)
            if (!longest || list_[i].duration > longest->duration) longest = &list_[i];
        if (!longest) return;
        if (c == Command::Amplitude) longest->amplitude = amplitude;
        else longest->frequency = frequency;
    }

    // Once a frame: offset() and roll() for this one.
    void update(float dt) {
        now_ += dt;
        offset_[0] = offset_[1] = offset_[2] = roll_ = 0;
        for (int i = n_ - 1; i >= 0; --i) {
            Shake& s = list_[i];
            if (now_ > s.end || s.duration <= 0 || s.amplitude <= 0 || s.frequency <= 0) {
                s = list_[--n_];
                continue;
            }
            if (now_ > s.next) {  // a new place to swing to, `frequency` times a second
                s.next = now_ + 1.0 / static_cast<double>(s.frequency);
                for (float& o : s.offset) o = between(-s.amplitude, s.amplitude);
                s.roll = between(-s.amplitude * 0.25f, s.amplitude * 0.25f);
            }
            // A sine that dies away: the amplitude with the square of the time left, the frequency
            // rising as it goes.
            const float left = static_cast<float>((s.end - now_) / static_cast<double>(s.duration));
            const double freq = left > 0 ? static_cast<double>(s.frequency / left) : 0.0;
            double angle = now_ * freq;
            if (angle > 1e8) angle = 1e8;
            const float k = left * left * static_cast<float>(sin(angle));
            for (int a = 0; a < 3; ++a) offset_[a] += s.offset[a] * k;
            roll_ += s.roll * k;
            s.amplitude -= s.amplitude * (dt / (s.duration * s.frequency));
        }
    }

    const float* offset() const { return offset_; }  // units, world axes
    float roll() const { return roll_; }             // degrees
    int count() const { return n_; }

private:
    struct Shake {
        double end = 0, next = 0;
        float duration = 0, amplitude = 0, frequency = 0, offset[3] = {0, 0, 0}, roll = 0;
    };
    float between(float a, float b) {
        rng_ ^= rng_ << 13;
        rng_ ^= rng_ >> 17;
        rng_ ^= rng_ << 5;
        return a + (b - a) * (static_cast<float>(rng_ >> 8) / 16777216.f);
    }
    Shake list_[kMost];
    int n_ = 0;
    double now_ = 1.0;
    float offset_[3] = {0, 0, 0}, roll_ = 0;
    uint32_t rng_ = 0x2545F491u;
};

}  // namespace shake
