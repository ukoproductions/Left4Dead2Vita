// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "locator.h"

#include <math.h>
#include <stdlib.h>

namespace loc {
namespace {
constexpr float kPi = 3.14159265f;
constexpr float kFade = 0.3f, kRest = 2.25f, kLerp = 1.75f, kSpeed = 5.f, kPulse = 1.f;
constexpr float kMinScale = 1.f, kMaxScale = 1.75f, kIcon = 0.04f, kGap = 5.f, kTooFar = 60.f * 12.f;

float toward(float target, float value, float speed) {  // [SDK] Approach
    const float d = target - value;
    return d > speed ? value + speed : d < -speed ? value - speed : target;
}

void animate_size(const Target& t, double now, float* wide, float* tall) {
    float s = kMinScale;
    const float d = kMaxScale - kMinScale;
    if ((t.flags & kPulseSlow) || now - t.pulse_at < kPulse) s += d * fabsf(sinf(static_cast<float>(now - t.pulse_at) * kPi));
    else if (t.flags & kPulseFast) s += d * static_cast<float>(fabs(sin(now * 2 * kPi)));
    else if (t.flags & kPulseUrgent) s += d * static_cast<float>(fabs(sin(now * 4 * kPi)));
    if (*wide > *tall) s = (*wide + floorf(*tall * s - *tall)) / *wide;
    *wide *= s;
    *tall *= s;
}

void animate_alpha(Target* t, double now) {
    float s = 0.5f;
    if (t->flags & kAlphaSlow) s += 0.5f * static_cast<float>(fabs(sin(now * 3)));
    else if (t->flags & kAlphaFast) s += 0.5f * static_cast<float>(fabs(sin(now * 7)));
    else if (t->flags & kAlphaUrgent) s += 0.5f * static_cast<float>(fabs(sin(now * 10)));
    else s = 1.f;
    const float left = fmaxf(0.f, (kFade - static_cast<float>(now - t->fade_at)) / kFade);
    if (t->flags & kFadeOut) s *= left;
    else if (t->flags & kFadeIn) s *= 1.f - left;
    t->alpha = s;
}

void start_lerp(Target* t, double now) {
    if (now - t->lerp_at > kRest) t->lerp_at = now - kRest;
}
}  // namespace

int Panel::add(double now) {
    if (t_.size() >= static_cast<size_t>(kMax)) {
        // A fading one gives its place up ([Ours]: the game's ten include the fading ones too).
        for (size_t i = 0; i < t_.size(); ++i)
            if (t_[i].released) {
                t_.erase(t_.begin() + static_cast<long>(i));
                break;
            }
        if (t_.size() >= static_cast<size_t>(kMax)) return -1;
    }
    Target t;
    t.id = next_++;
    t.fade_at = t.lerp_at = t.pulse_at = now;
    t.last_x = frame.w / 2;
    t.last_y = frame.h / 4;
    t.flags = kFadeIn;
    t_.push_back(t);
    return t.id;
}

Target* Panel::get(int id) {
    for (Target& t : t_)
        if (t.id == id && !t.released) return &t;
    return nullptr;
}

void Panel::remove(int id, double now) {
    for (size_t i = 0; i < t_.size(); ++i) {
        Target& t = t_[i];
        if (t.id != id || t.released) continue;
        if (t.alpha <= 0 || (t.occluded && !(t.flags & kForceCaption)) || (!t.on_screen && (t.flags & kNoOffscreen))) {
            t_.erase(t_.begin() + static_cast<long>(i));
        } else {
            t.released = true;
            if (!(t.flags & kFadeOut)) {
                t.fade_at = now - static_cast<double>((1.f - t.alpha) * kFade);
                t.flags = (t.flags | kFadeOut) & ~static_cast<uint32_t>(kFadeIn);
            }
        }
        return;
    }
}

void Panel::set_visible(Target* t, bool on, double now) {
    if (t->visible == on) return;
    t->visible = on;
    if (on) {
        t->fade_at = now - static_cast<double>(t->alpha * kFade);
        t->flags = (t->flags | kFadeIn) & ~static_cast<uint32_t>(kFadeOut);
    } else {
        t->fade_at = now - static_cast<double>((1.f - t->alpha) * kFade);
        t->flags = (t->flags | kFadeOut) & ~static_cast<uint32_t>(kFadeIn);
    }
}

bool Panel::presenting(const Target& t, double now) { return now - t.lerp_at < kRest; }

void Panel::present_end(Target* t, double now) {
    if (now - t->lerp_at < kRest) t->lerp_at = now - kRest;
}

void Panel::end_update(double now) {
    for (size_t i = t_.size(); i-- > 0;)
        if (!t_[i].released && !t_[i].touched) remove(t_[i].id, now);
}

void Panel::place(Target* t, const Frame& f, double now, bool set) {
    float d[3];
    for (int k = 0; k < 3; ++k) d[k] = t->at[k] - f.eye[k];
    t->dist = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    float x = -1, y = -1;
    if (f.project) f.project(f.ctx, t->at, &x, &y);
    t->arrow = Arrow::None;
    const float inset = f.w * 0.075f;
    const bool off_x = x < inset || x > f.w - inset, off_y = y < inset || y > f.h - inset;
    if (off_x || off_y) {
        if (t->on_screen && !(t->flags & kNoOffscreen)) {
            start_lerp(t, now);
            t->pulse_at = now;
        }
        if (set) t->on_screen = false;
        // On an oval around the middle, towards it (GetTargetPosition).
        const float yaw = f.yaw * kPi / 180.f;
        const float front = d[0] * cosf(yaw) + d[1] * sinf(yaw), side = -d[0] * sinf(yaw) + d[1] * cosf(yaw);
        const float radius = 100.f * f.h / 480.f, a = -(atan2f(-side, -front) + kPi);
        x = floorf(f.w / 2 + radius * sinf(a));
        y = floorf(f.h / 2 - radius * 0.6f * cosf(a));
        const float* axis = off_x ? f.right : f.up;
        const bool pos = d[0] * axis[0] + d[1] * axis[1] + d[2] * axis[2] > 0;
        t->arrow = off_x ? (pos ? Arrow::Right : Arrow::Left) : (pos ? Arrow::Up : Arrow::Down);
    } else {
        if (!t->on_screen && !(t->flags & kNoOffscreen)) {
            start_lerp(t, now);
            t->pulse_at = now;
        }
        t->on_screen = true;
    }
    if (!set) return;
    float tall = f.w * kIcon;
    float wide = tall * (f.icon_aspect ? f.icon_aspect(f.ctx, t->on_icon.c_str()) : 1.f);
    animate_size(*t, now, &wide, &tall);
    if (t->flags & (kShakeNarrow | kShakeWide)) {
        const int r = t->flags & kShakeNarrow ? 2 : 5;
        auto shake = [&] {
            rng_ = rng_ * 1664525u + 1013904223u;
            return static_cast<float>(static_cast<int>((rng_ >> 16) % static_cast<uint32_t>(2 * r + 1)) - r);
        };
        x += shake();
        y += shake();
    }
    animate_alpha(t, now);
    if (t->dist > kTooFar) {
        wide = floorf(wide / 2);
        tall = floorf(tall / 2);
    }
    t->cx = x;
    t->cy = y;
    t->x = x - floorf(wide / 2);
    t->y = y - floorf(tall / 2);
    t->wide = wide;
    t->tall = tall;
}

void Panel::layout(const Frame& f, double now, float dt) {
    frame = f;
    static_y_ = f.h / 6;
    const float icon = f.w * kIcon;
    for (size_t i = t_.size(); i-- > 0;)
        if (t_[i].released && t_[i].alpha <= 0) t_.erase(t_.begin() + static_cast<long>(i));
    std::vector<Target*> v;
    for (Target& t : t_) {
        t.drawing = false;
        if (now >= t.bind_at) {  // several keys: each in turn
            ++t.bind_tick;
            t.bind_at = now + 0.75;
        }
        if (!t.visible && t.alpha <= 0) continue;
        v.push_back(&t);
        if (t.flags & kStatic) continue;
        place(&t, f, now, !presenting(t, now));
        t.last_declutter = t.declutter;
        t.declutter = 0;
    }
    auto width = [&](Target& t) {
        float w = f.text_width && !t.caption.empty() ? f.text_width(f.ctx, t.caption.c_str()) : 0.f;
        // [Data] locator.res WrapStaticLocators for the 360 (LODEF and HIDEF): over 80 % of the
        // screen goes on two lines (locator_split_len 0.5).
        t.two_lines = w > f.w * 0.8f;
        return t.two_lines ? w * 0.5f : w;
    };
    // Icons too close are lifted above each other.
    const float tol = 1.25f * icon;
    bool again = true;
    for (int it = 0; it < 10 && again; ++it) {
        again = false;
        for (size_t i = 0; i < v.size(); ++i)
            for (size_t j = i + 1; j < v.size(); ++j) {
                Target &a = *v[i], &b = *v[j];
                if ((a.flags | b.flags) & kFadeOut) continue;
                if (a.on_screen != b.on_screen || is_static(a, now) || is_static(b, now)) continue;
                if (fabsf(a.y - b.y) >= tol || fabsf(a.x - b.x) >= tol + (a.row + b.row) / 2) continue;  // their captions too
                Target &up = a.y < b.y ? a : b, &down = a.y < b.y ? b : a;
                up.y = down.y - tol;
                up.cy = down.cy - tol;
                up.declutter -= 1;
                again = true;
            }
    }
    for (Target* t : v) {
        if (t->last_declutter != t->declutter) start_lerp(t, now);
        const float lt = static_cast<float>(now - t->lerp_at);
        if (lt >= kRest && lt < kRest + kLerp && !(t->flags & kStatic)) {
            const float in = (lt - kRest) / kLerp;
            const float nx = floorf(toward(t->x, t->last_x, fabsf(t->x - t->last_x) * in));
            const float ny = floorf(toward(t->y, t->last_y, fabsf(t->y - t->last_y) * in));
            t->cx += nx - t->x;
            t->cy += ny - t->y;
            t->x = nx;
            t->y = ny;
        }
        if (is_static(*t, now)) {
            float tall = icon, wide = icon * (f.icon_aspect ? f.icon_aspect(f.ctx, t->on_icon.c_str()) : 1.f);
            animate_size(*t, now, &wide, &tall);
            animate_alpha(t, now);
            t->row = width(*t);
            const float cy = f.h / 2 + static_y_, total = wide + kGap + t->row;
            t->x = floorf(f.w / 2 - total * 0.5f);
            const float y = cy - floorf(tall / 2);
            t->y = floorf(toward(y, t->last_y, fmaxf(3.f, dt * kSpeed * fabsf(y - t->last_y))));
            t->cx = t->x + wide / 2;
            t->cy = cy + (t->y - y);
            t->wide = wide;
            t->tall = tall;
            t->last_x = t->x;
            t->last_y = t->y;
            t->drawing = t->on_screen = t->show_caption = true;
            if (t->flags & kStatic) t->arrow = Arrow::None;
            static_y_ += floorf(tall) + floorf(tall / 4) + (t->two_lines ? floorf(tall / 4) : 0.f);
            continue;
        }
        if (!t->on_screen && (t->flags & kNoOffscreen)) {  // fades in again when it comes back
            t->fade_at = now;
            t->alpha = 0;
            continue;
        }
        t->last_x = t->x;
        t->last_y = t->y;
        if (t->occluded && !(t->flags & kForceCaption)) continue;
        t->drawing = true;
        t->row = width(*t);
        t->two_lines = false;
        t->show_caption = t->on_screen && ((t->flags & kForceCaption) || (!t->occluded && t->dist <= kTooFar));
        if (!t->on_screen) t->wide = t->tall;  // the edge icons are square
    }
}

}  // namespace loc
