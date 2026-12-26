// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.4 The entity system's lamps (entities.h): the ones that change (`light` and `light_spot` with a
// name: their light styles), what is drawn over lamps (env_sprite's glows, the spotlights' beams), and the
// limits the map sets for the picture's exposure. Drawn by app/lamp_glows and render/lamp_light.
#include <algorithm>

#include "entity_util.h"

namespace ent {

using namespace eu;

namespace {
float limit(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
void colour(const char* text, uint8_t rgb[3]) {  // [SDK] variant_t color32: "r g b", whole numbers
    int v[3] = {0, 0, 0};
    sscanf(text, "%d %d %d", &v[0], &v[1], &v[2]);
    for (int k = 0; k < 3; ++k) rgb[k] = static_cast<uint8_t>(v[k]);
}
}  // namespace

void System::reset_lamps() {
    glows_.clear();
    fades_.clear();
    for (int i = 0; i < lightstyle::kStyles; ++i) {
        style_text_[i] = lightstyle::standard(i);
        style_now_[i] = lightstyle::strength(style_text_[i].data(), style_text_[i].size(), 0.f);
    }
    // [Bin] what the game allows until the map's env_tonemap_controller says otherwise. [Ours] one for everybody
    // (the game's follow each player through trigger_tonemap).
    tone_ = autoexp::Rule();
}

void System::set_up_lamp(int e) {
    Entity& en = ents_[static_cast<size_t>(e)];
    if (en.cls == Cls::Light) {
        // [Bin] CLight::Spawn 0x1010fad0: one without a name is removed (its light is in the map's).
        const int style = keyi(e, "style", 0), other = keyi(e, "defaultstyle", 0);
        if (en.targetname.empty() || style < lightstyle::kSwitchable || style >= lightstyle::kStyles) return;
        en.lamp = style;
        en.detect = key(e, "pattern");
        if (en.detect.empty() && other > 0) {
            en.detect.p = lightstyle::standard(other);
            en.detect.n = static_cast<uint32_t>(strlen(en.detect.p));
        }
        en.enabled = !(en.spawnflags & 1);
        if (en.spawned) lamp_spawned(e);
        return;
    }
    if (en.cls != Cls::Sprite && en.cls != Cls::Spotlight) return;
    Glow g;
    g.entity = e;
    g.beam = en.cls == Cls::Spotlight;
    g.mode = static_cast<uint8_t>(keyi(e, "rendermode", 0));
    g.fx = static_cast<uint8_t>(keyi(e, "renderfx", 0));
    const Str rgb = key(e, "rendercolor");
    if (!rgb.empty()) colour(str(rgb).c_str(), g.rgb);
    g.alpha = g.brightness = static_cast<uint8_t>(limit(static_cast<float>(keyi(e, "renderamt", 255)), 0, 255));
    g.hdr = keyf(e, "HDRColorScale", 1.f);
    g.fade_min = keyf(e, "fademindist", 0);
    g.fade_max = keyf(e, "fademaxdist", 0);
    g.fade_scale = keyf(e, "fadescale", 1.f);
    if (!g.beam) {
        // [Bin] CSprite::Spawn 0x101e02d0: one with a name and without spawnflag 1 starts hidden; sizes up to 64,
        // 0 counts as 1.
        g.model = str(key(e, "model"));
        g.on = en.targetname.empty() || (en.spawnflags & 1);
        g.scale = limit(keyf(e, "scale", 1.f), 0.f, 64.f);
        g.proxy = fminf(keyf(e, "GlowProxySize", 2.f), 64.f);
    } else {
        // [Bin] CBeamSpotlight::Spawn 0x100829d0, CPointSpotlight::Spawn 0x1018f880.
        const bool turns = ieq(en.classname, "beam_spotlight");
        g.on = (en.spawnflags & 1) != 0;
        g.length = keyf(e, "SpotlightLength", 500.f);
        if (g.length <= 0) g.length = 500.f;
        g.width = keyf(e, "SpotlightWidth", 50.f);
        if (g.width <= 0) g.width = 10.f;
        g.width = fminf(g.width, 102.3f);
        g.halo = turns ? 60.f : keyf(e, "HaloScale", 60.f);
        if (turns) {
            g.axis = en.spawnflags & 16 ? 2 : en.spawnflags & 32 ? 0 : 1;  // roll, pitch, else yaw
            g.top_spin = keyf(e, "maxspeed", 100.f);
            g.backwards = (en.spawnflags & 8) != 0;
            g.turning = (en.spawnflags & 4) != 0;
            g.fog = !(en.spawnflags & 64);
        }
    }
    if (g.on) g.lit = 1;
    g.home = spawn_place(en);
    tovec(key(e, "angles"), g.angles);
    en.lamp = static_cast<int>(glows_.size());
    glows_.push_back(std::move(g));
}

// It is there now: with the map, or out of a template.
void System::lamp_spawned(int e) {
    const Entity& en = ents_[static_cast<size_t>(e)];
    if (en.cls != Cls::Light || en.lamp < 0) return;
    // [Bin] CLight::Spawn: spawnflag 1 starts dark; else its pattern, else the plain light.
    set_style(en.lamp, !en.enabled ? "a" : en.detect.empty() ? "m" : str(en.detect));
}

void System::set_style(int style, const std::string& pattern) {
    if (style < 0 || style >= lightstyle::kStyles) return;
    style_text_[style] = pattern;
    style_now_[style] = lightstyle::strength(pattern.data(), pattern.size(), time_);
}

bool System::lamp_input(int e, const Str& in, const char* param) {
    Entity& en = ents_[static_cast<size_t>(e)];
    const char* p = param ? param : "";
    switch (en.cls) {
        case Cls::Light: {
            // [SDK] CLight ([Bin] vtable 0x10612744).
            if (en.lamp < 0) return false;
            const bool toggle = ieq(in, "Toggle");
            if (ieq(in, "TurnOn") || (toggle && !en.enabled)) {
                en.enabled = true;
                set_style(en.lamp, en.detect.empty() ? "m" : str(en.detect));
                return true;
            }
            if (ieq(in, "TurnOff") || toggle) {
                en.enabled = false;
                set_style(en.lamp, "a");
                return true;
            }
            const bool fade = ieq(in, "FadeToPattern");
            if (!fade && !ieq(in, "SetPattern")) return false;
            // [Bin] 0x1010fb90: from the first letter of the old pattern to the first of the new, one letter each
            // tenth of a second, then the new pattern.
            const char at = en.detect.empty() ? static_cast<char>(0) : en.detect.p[0];
            en.detect = own(p);
            en.enabled = true;
            fades_.erase(std::remove_if(fades_.begin(), fades_.end(), [&](const Fade& f) { return f.entity == e; }), fades_.end());
            if (fade) fades_.push_back({e, at, p[0], time_});
            else set_style(en.lamp, p);
            return true;
        }
        case Cls::Sprite:
        case Cls::Spotlight: {
            if (en.lamp < 0) return false;
            Glow& g = glows_[static_cast<size_t>(en.lamp)];
            const bool was = g.on;
            if (ieq(in, g.beam ? "LightOn" : "ShowSprite")) g.on = true;
            else if (ieq(in, g.beam ? "LightOff" : "HideSprite")) g.on = false;
            else if (!g.beam && ieq(in, "ToggleSprite")) g.on = !g.on;
            else if (!g.beam && ieq(in, "SetScale")) g.scale = limit(static_cast<float>(atof(p)), 0.f, 64.f);
            // [SDK] CBeamSpotlight's turning.
            else if (g.beam && ieq(in, "Start")) g.turning = true;
            else if (g.beam && ieq(in, "Stop")) g.turning = false;
            else if (g.beam && ieq(in, "Reverse")) g.backwards = !g.backwards;
            // [SDK] CBaseEntity: its render colour and alpha.
            else if (ieq(in, "Color")) colour(p, g.rgb);
            else if (ieq(in, "Alpha")) g.alpha = static_cast<uint8_t>(limit(static_cast<float>(atoi(p)), 0, 255));
            else return false;
            if (g.on && !was) ++g.lit;
            return true;
        }
        case Cls::ToneMap:
            // [Bin] CEnvTonemapController, server.dll 0x100c1b00 to 0x100c1d60. What else it sets is the bloom's.
            for (const auto& s : {std::pair<const char*, float*>{"SetAutoExposureMin", &tone_.lo}, {"SetAutoExposureMax", &tone_.hi},
                                  {"SetTonemapPercentTarget", &tone_.target}, {"SetTonemapPercentBrightPixels", &tone_.bright},
                                  {"SetTonemapMinAvgLum", &tone_.middle}, {"SetTonemapRate", &tone_.rate}})
                if (ieq(in, s.first)) { *s.second = static_cast<float>(atof(p)); return true; }
            return false;
        default: return false;
    }
}

void System::glow_at(const Glow& g, float pos[3]) const {
    const float home[3] = {g.home.m[3], g.home.m[7], g.home.m[11]};
    ents_[static_cast<size_t>(g.entity)].xf.apply(home, pos);
}

void System::glow_axes(const Glow& g, float axis[3][3]) const {
    const float *now = ents_[static_cast<size_t>(g.entity)].xf.m, *h = g.home.m;
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) axis[c][r] = now[r * 4] * h[c] + now[r * 4 + 1] * h[4 + c] + now[r * 4 + 2] * h[8 + c];
}

void System::glow_points(const Glow& g, float turn, float dir[3]) const {
    float f[3] = {g.home.m[0], g.home.m[4], g.home.m[8]};  // its forward
    if (turn != 0) {
        float a[3] = {g.angles[0], g.angles[1], g.angles[2]};
        a[g.axis] += turn;
        angle_forward(a, f);
    }
    const float* now = ents_[static_cast<size_t>(g.entity)].xf.m;
    for (int r = 0; r < 3; ++r) dir[r] = now[r * 4] * f[0] + now[r * 4 + 1] * f[1] + now[r * 4 + 2] * f[2];
}

void System::step_lamps() {
    for (size_t i = 0; i < fades_.size();) {
        Fade& f = fades_[i];
        const Entity& en = ents_[static_cast<size_t>(f.entity)];
        bool done = en.killed;
        while (!done && time_ >= f.next) {
            f.at = static_cast<char>(f.at + (f.at < f.to ? 1 : f.at > f.to ? -1 : 0));
            f.next += 0.1f;
            done = f.at == f.to;
            set_style(en.lamp, done ? str(en.detect) : std::string(1, f.at));
        }
        if (done) fades_.erase(fades_.begin() + static_cast<long>(i));
        else ++i;
    }
    for (int i = 0; i < lightstyle::kStyles; ++i) style_now_[i] = lightstyle::strength(style_text_[i].data(), style_text_[i].size(), time_);
}

}  // namespace ent
