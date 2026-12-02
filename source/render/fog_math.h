// Distance fog maths shared by the Vita shaders' uniforms and the host tests (task 13a).
#pragma once

namespace rmath {

// Shader uniform uFog = (start, 1 / (end - start), max density); max density 0 turns fog off.
inline void fog_params(bool enabled, float start, float end, float max_density, float out[3]) {
    const bool on = enabled && end > start && max_density > 0.f;
    out[0] = start;
    out[1] = on ? 1.f / (end - start) : 0.f;
    out[2] = on ? max_density : 0.f;
}

// Fog amount at radial distance d, as the vertex programs compute it.
inline float fog_amount(const float p[3], float d) {
    float f = (d - p[0]) * p[1];
    f = f < 0.f ? 0.f : (f > 1.f ? 1.f : f);
    return f * p[2];
}

}  // namespace rmath
