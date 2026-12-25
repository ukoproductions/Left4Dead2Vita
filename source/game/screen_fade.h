// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.52: the screen fade of env_fade (and anything else that fades the view).
//
// [SDK] CEnvFade (spawnflags: 1 fade in, "from" the colour to clear; 2 modulate; 4 only the
// activator; 8 stay out) and the client's screen fade: a fade-in starts at the full alpha and
// falls to clear over the duration; a fade-out rises from clear to the alpha over the
// duration, holds it for the hold time, and then clears (or stays, with "stay out"). The newest
// fade replaces the one before. Modulate (a multiply instead of a blend) is drawn as a blend
// [Ours]; no map we play uses it.
#pragma once

namespace fade {

enum : int { kIn = 1, kModulate = 2, kOnlyOne = 4, kStayOut = 8 };

struct Fade {
    float rgb[3] = {0, 0, 0};
    float alpha = 0;     // 0..1, at its fullest
    float duration = 0;  // seconds to fade in or out
    float hold = 0;      // seconds a fade-out holds before clearing
    int flags = 0;
    float t = -1;        // seconds since it started; < 0: no fade
};

inline void start(Fade& f, const float rgb[3], float alpha, float duration, float hold, int flags) {
    for (int a = 0; a < 3; ++a) f.rgb[a] = rgb[a];
    f.alpha = alpha < 0 ? 0 : alpha > 1 ? 1 : alpha;
    f.duration = duration < 0 ? 0 : duration;
    f.hold = hold < 0 ? 0 : hold;
    f.flags = flags;
    f.t = 0;
}

inline void clear(Fade& f) { f.t = -1; }

// The fade's alpha now (0 = nothing drawn).
inline float alpha(const Fade& f) {
    if (f.t < 0) return 0;
    const float k = f.duration > 0 ? (f.t < f.duration ? f.t / f.duration : 1.f) : 1.f;
    if (f.flags & kIn) return f.alpha * (1.f - k);
    if (f.t < f.duration) return f.alpha * k;
    if ((f.flags & kStayOut) || f.t < f.duration + f.hold) return f.alpha;
    return 0;
}

inline void update(Fade& f, float dt) {
    if (f.t < 0) return;
    f.t += dt;
    const bool done = (f.flags & kIn) ? f.t >= f.duration : !(f.flags & kStayOut) && f.t >= f.duration + f.hold;
    if (done) f.t = -1;
}

}  // namespace fade
