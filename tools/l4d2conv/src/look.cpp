// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "look.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "vmf.h"

namespace look {

namespace {

bool generic(const std::string& s) {
    return s == "lightmappedgeneric" || s == "worldvertextransition" || s == "vertexlitgeneric" || s == "unlitgeneric" || s == "unlittwotexture";
}

// [Bin] stdshader 0x1004a540, [SDK] CBaseShader::TextureIsTranslucent for a base texture: the picture's
// alpha counts only for a material that says $translucent or $alphatest, and not where that alpha is a
// mask (the reflection's; the glow's, unless that has a picture of its own).
bool see_through(const vmt::Material& m, bool alpha) {
    if (m.flag("$opaquetexture") || m.flag("$basealphaenvmapmask")) return false;
    if (m.flag("$selfillum") && !m.params.count("$selfillummask")) return false;
    return alpha && (m.flag("$translucent") || m.flag("$alphatest"));
}

// The index of "$name[1]" and its name; -1 without one.
int component(const std::string& key, std::string* name) {
    const size_t b = key.find('[');
    *name = vmf::to_lower(b == std::string::npos ? key : key.substr(0, b));
    return b == std::string::npos ? -1 : std::atoi(key.c_str() + b + 1);
}

std::string key(const vmt::Material::Proxy& p, const char* k) {
    const auto it = p.keys.find(k);
    return it == p.keys.end() ? std::string() : it->second;
}
float value(const vmt::Material::Proxy& p, const char* k, float otherwise) {
    const std::string v = key(p, k);
    return v.empty() ? otherwise : static_cast<float>(std::atof(v.c_str()));
}

// [SDK] CSineProxy: a sine between sineMin and sineMax over sinePeriod seconds of the map's time. The game's
// one use for a glow (an alarm car's glass) reckons the three channels apart and clamps each into
// $selfillumtint.
void pulse(const vmt::Material& m, vlampfmt::Look* l) {
    struct Wave { std::string name; int at; float low, high, period; };
    std::vector<Wave> waves;
    for (const vmt::Material::Proxy& p : m.proxies) {
        if (p.name == "sine") {
            Wave w;
            w.at = component(key(p, "resultvar"), &w.name);
            w.low = value(p, "sinemin", 0.f);
            w.high = value(p, "sinemax", 1.f);
            w.period = value(p, "sineperiod", 1.f);
            if (w.period > 0.f) waves.push_back(w);
        } else if (p.name == "clamp" || p.name == "equals") {  // its wave goes on under the result's name
            std::string from, to;
            component(key(p, "srcvar1"), &from);
            const int at = component(key(p, "resultvar"), &to);
            for (Wave& w : waves)
                if (w.name == from) w.name = to, w.at = at;
        }
    }
    for (const Wave& w : waves) {
        if (w.name != "$selfillumtint") continue;
        for (int k = 0; k < 3; ++k) {
            if (w.at >= 0 && w.at != k) continue;
            l->glow[k] = w.high;
            l->glow_low[k] = w.low;
        }
        l->pulse_period = w.period;
        l->flags |= vlampfmt::kPulse;
    }
}

// The base picture sliding. [SDK] CTextureScrollMaterialProxy: rate x time along an angle. CLinearRampProxy: rate x time
// + initialValue. CTextureTransformProxy: turned about, scaled around (0.5, 0.5), then moved.
void motion(const vmt::Material& m, vlampfmt::Look* l) {
    float ramp[2] = {0.f, 0.f}, from[2] = {0.f, 0.f};
    std::string ramps;
    for (const vmt::Material::Proxy& p : m.proxies) {
        if (p.name == "texturescroll" && vmf::to_lower(key(p, "texturescrollvar")) == "$basetexturetransform") {
            const float rate = value(p, "texturescrollrate", 1.f), a = value(p, "texturescrollangle", 0.f) * 3.14159265f / 180.f;
            l->uv_rate[0] = rate * std::cos(a);
            l->uv_rate[1] = rate * std::sin(a);
            l->flags |= vlampfmt::kMoves;
        } else if (p.name == "linearramp") {
            std::string name;
            const int at = component(key(p, "resultvar"), &name);
            if (at < 0 || at > 1) continue;
            ramps = name;
            ramp[at] = value(p, "rate", 1.f);
            from[at] = value(p, "initialvalue", 0.f);
        } else if (p.name == "texturetransform" && vmf::to_lower(key(p, "resultvar")) == "$basetexturetransform") {
            float centre[2] = {.5f, .5f}, scale[2] = {1.f, 1.f}, by[2] = {0.f, 0.f};
            const std::string c = vmf::to_lower(key(p, "centervar")), s = vmf::to_lower(key(p, "scalevar")), t = vmf::to_lower(key(p, "translatevar"));
            if (!c.empty()) m.vector(c, centre, 2);
            if (!s.empty()) m.vector(s, scale, 2);
            if (!t.empty() && t != ramps) m.vector(t, by, 2);
            for (int k = 0; k < 2; ++k) {
                l->uv_scale[k] = scale[k];
                l->uv_start[k] = centre[k] - centre[k] * scale[k] + (t == ramps ? from[k] : by[k]);
                l->uv_rate[k] = t == ramps ? ramp[k] : 0.f;
            }
            l->flags |= vlampfmt::kMoves;
        }
    }
}

}  // namespace

Alpha alpha_use(const vmt::Material& m, const Picture& base) {
    if (!generic(m.shader)) return m.translucent() ? Alpha::Blend : m.alphatest() ? Alpha::Test : Alpha::Solid;
    // [Bin] 0x1004a6a0, 0x1004a720, [SDK] SetNormalBlendingShadowState: a cut-out picture is not blended as well.
    if (m.flag("$additive")) return Alpha::Blend;
    // [SDK] vertexlit_and_unlit_generic_ps2x.fxc, skin_ps20b.fxc, lightmappedgeneric_ps2_3_x.h: an alpha that is a
    // mask is not what the shader puts out; that is 1. (An alarm car's glass: $translucent, and drawn solid.)
    if (m.base_alpha_is_mask() || (m.shader == "lightmappedgeneric" && (m.flag("$selfillum") || m.flag("$basealphaenvmapmask")))) return Alpha::Solid;
    if (m.alphatest()) return Alpha::Test;
    return m.flag("$vertexalpha") || see_through(m, base.alpha) ? Alpha::Blend : Alpha::Solid;
}

bool material_look(const vmt::Material& m, const Picture& base, vlampfmt::Look* out) {
    vlampfmt::Look l{};
    l.color[0] = l.color[1] = l.color[2] = 1.f;
    l.uv_scale[0] = l.uv_scale[1] = 1.f;
    if (!m.found || !generic(m.shader)) return false;
    float a[3] = {1.f, 1.f, 1.f}, b[3] = {1.f, 1.f, 1.f};
    m.vector("$color", a, 3);
    m.vector("$color2", b, 3);
    for (int k = 0; k < 3; ++k) l.color[k] = a[k] * b[k];
    // [SDK] vertexlitgeneric_dx9_helper.cpp, lightmappedgeneric_dx9_helper.cpp: no light of its own without a
    // picture, nor when neither that picture has an alpha nor there is a mask.
    const bool vertex_lit = m.shader == "vertexlitgeneric", lit = vertex_lit || m.shader == "lightmappedgeneric" || m.shader == "worldvertextransition";
    const auto has = [&](const char* k) {
        const auto it = m.params.find(k);
        return it != m.params.end() && !it->second.empty();
    };
    const bool mask = vertex_lit && has("$selfillummask");
    if (lit && m.flag("$selfillum") && !m.basetexture().empty() && (base.alpha || mask) && !m.flag("$selfillum_envmapmask_alpha")) {
        l.flags |= vlampfmt::kSelfLit | (mask ? vlampfmt::kGlowMask : 0u);
        l.glow[0] = l.glow[1] = l.glow[2] = 1.f;
        m.vector("$selfillumtint", l.glow, 3);
        pulse(m, &l);
    }
    if (vertex_lit && m.flag("$blendtintbybasealpha") && !m.flag("$selfillum")) l.flags |= vlampfmt::kPaintByAlpha;
    if (has("$allowdiffusemodulation") && !m.flag("$allowdiffusemodulation")) l.flags |= vlampfmt::kNeverPainted;
    if (m.flag("$additive")) l.flags |= vlampfmt::kAdds;
    if (m.flag("$nofog")) l.flags |= vlampfmt::kUnfogged;
    if (m.shader == "unlittwotexture" && has("$texture2")) l.flags |= vlampfmt::kTwoPictures;
    motion(m, &l);
    if (base.frames > 1)
        for (const vmt::Material::Proxy& p : m.proxies)
            if (p.name == "animatedtexture" && vmf::to_lower(key(p, "animatedtexturevar")) == "$basetexture" && value(p, "animatedtextureframerate", 0.f) > 0.f) {
                l.flags |= vlampfmt::kFrames;
                l.frame_rate = value(p, "animatedtextureframerate", 0.f);
                l.frame_count = static_cast<uint32_t>(base.frames);
            }
    if (alpha_use(m, base) == Alpha::Test) l.alpha_ref = std::max(0.f, m.number("$alphatestreference", 0.f));
    *out = l;
    return l.flags || l.alpha_ref > 0.f || l.color[0] != 1.f || l.color[1] != 1.f || l.color[2] != 1.f;
}

std::string second_texture(const vmt::Material& m, const vlampfmt::Look& l) {
    const char* k = l.flags & vlampfmt::kGlowMask ? "$selfillummask" : l.flags & vlampfmt::kTwoPictures ? "$texture2" : nullptr;
    const auto it = k ? m.params.find(k) : m.params.end();
    return it == m.params.end() ? std::string() : vmt::normalize_texture(it->second);
}

}  // namespace look
