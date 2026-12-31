// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "pcf_convert.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <type_traits>

#include "dmx.h"
#include "kv.h"
#include "vmap_reader.h"
#include "vmt.h"
#include "vpcf_format.h"
#include "vtf.h"

namespace pcfc {

namespace {

using namespace vpcf;

// An attribute: its name, how many components, and the default for each.
struct Param {
    const char* name;
    int n;
    float def[4];
};
struct OpDef {
    const char* function;
    Kind kind;
    OpType type;
    std::vector<Param> params;  // laid out in order from slot 0
};

// [Bin] client.dll's unpack table for the sprite and trail renderers: the visibility attributes
// and their defaults (the strings the table gives), in vpcf::VisParam order.
std::vector<Param> with_vis(std::vector<Param> p, const std::vector<Param>& more = {}) {
    static const Param vis[VIS_COUNT] = {
        {"Visibility input minimum", 1, {0}},           {"Visibility input maximum", 1, {1}},
        {"Visibility Alpha Scale minimum", 1, {0}},     {"Visibility Alpha Scale maximum", 1, {1}},
        {"Visibility Radius Scale minimum", 1, {1}},    {"Visibility Radius Scale maximum", 1, {1}},
        {"Visibility Proxy Radius", 1, {1}},            {"Visibility input distance minimum", 1, {0}},
        {"Visibility input distance maximum", 1, {0}},  {"Visibility input dot minimum", 1, {0}},
        {"Visibility input dot maximum", 1, {0}},       {"Visibility Proxy Input Control Point Number", 1, {-1}},
    };
    if (p.size() != static_cast<size_t>(kVisFirst)) throw std::logic_error("pcf: renderer params before the visibility inputs");
    for (const Param& v : vis) p.push_back(v);
    p.insert(p.end(), more.begin(), more.end());
    return p;
}

// [SDK] the operators' attribute names and declared defaults. Colours are 0..255.
const std::vector<OpDef>& op_defs() {
    static const std::vector<OpDef> defs = {
        {"emit_instantaneously", KIND_EMITTER, EMIT_INSTANT, {{"num_to_emit", 1, {100}}, {"emission_start_time", 1, {0}}}},
        {"emit_continuously", KIND_EMITTER, EMIT_CONTINUOUS,
         {{"emission_rate", 1, {100}}, {"emission_duration", 1, {0}}, {"emission_start_time", 1, {0}},
          {"scale emission to used control points", 1, {0}},
          // v0.66.2, as everything marked so: read only from version 6 on (vpcf::View::v6).
          {"use parent particles for emission scaling", 1, {0}}, {"emission count scale control point", 1, {-1}},
          {"emission count scale control point field", 1, {0}}}},
        {"Position Within Sphere Random", KIND_INIT, INIT_SPHERE,
         {{"distance_min", 1, {0}}, {"distance_max", 1, {0}}, {"distance_bias", 3, {1, 1, 1}},
          {"distance_bias_absolute_value", 3, {0, 0, 0}}, {"bias in local system", 1, {0}}, {"speed_min", 1, {0}},
          {"speed_max", 1, {0}}, {"speed_random_exponent", 1, {1}}, {"speed_in_local_coordinate_system_min", 3, {0, 0, 0}},
          {"speed_in_local_coordinate_system_max", 3, {0, 0, 0}}, {"control_point_number", 1, {0}},
          {"randomly distribute to highest supplied Control Point", 1, {0}}, {"randomly distribution growth time", 1, {0}}}},
        {"Lifetime Random", KIND_INIT, INIT_LIFETIME,
         {{"lifetime_min", 1, {0}}, {"lifetime_max", 1, {0}}, {"lifetime_random_exponent", 1, {1}}}},
        {"Color Random", KIND_INIT, INIT_COLOR,
         {{"color1", 4, {255, 255, 255, 255}}, {"color2", 4, {255, 255, 255, 255}}, {"output field", 1, {6}}}},  // v0.66.2 22: the outline's
        {"Alpha Random", KIND_INIT, INIT_ALPHA, {{"alpha_min", 1, {255}}, {"alpha_max", 1, {255}}, {"alpha_random_exponent", 1, {1}}}},
        {"Radius Random", KIND_INIT, INIT_RADIUS, {{"radius_min", 1, {1}}, {"radius_max", 1, {1}}, {"radius_random_exponent", 1, {1}}}},
        {"Rotation Random", KIND_INIT, INIT_ROTATION,
         {{"rotation_initial", 1, {0}}, {"rotation_offset_min", 1, {0}}, {"rotation_offset_max", 1, {360}},
          {"rotation_random_exponent", 1, {1}}}},
        {"Sequence Random", KIND_INIT, INIT_SEQUENCE, {{"sequence_min", 1, {0}}, {"sequence_max", 1, {0}}}},
        {"Sequence Two Random", KIND_INIT, INIT_SEQUENCE2, {{"sequence_min", 1, {0}}, {"sequence_max", 1, {0}}}},
        {"Trail Length Random", KIND_INIT, INIT_TRAIL_LENGTH,
         {{"length_min", 1, {0.1f}}, {"length_max", 1, {0.1f}}, {"length_random_exponent", 1, {1}}}},
        {"Velocity Noise", KIND_INIT, INIT_VELOCITY_NOISE,
         {{"output minimum", 3, {0, 0, 0}}, {"output maximum", 3, {1, 1, 1}}, {"Apply Velocity in Local Space (0/1)", 1, {0}}}},
        {"Lifetime Pre-Age Noise", KIND_INIT, INIT_PREAGE, {{"start age minimum", 1, {0}}, {"start age maximum", 1, {1}}}},
        {"Position Modify Offset Random", KIND_INIT, INIT_OFFSET,
         {{"offset min", 3, {0, 0, 0}}, {"offset max", 3, {0, 0, 0}}, {"offset in local space 0/1", 1, {0}},
          {"offset proportional to radius 0/1", 1, {0}}}},
        {"Position Modify Warp Random", KIND_INIT, INIT_WARP,
         {{"warp min", 3, {1, 1, 1}}, {"warp max", 3, {1, 1, 1}}, {"warp transition time (treats min/max as start/end sizes)", 1, {0}},
          {"control_point_number", 1, {0}}, {"warp transition start time", 1, {0}}, {"reverse warp (0/1)", 1, {0}}}},  // v0.66.2 the last two
        {"Remap Noise to Scalar", KIND_INIT, INIT_NOISE_SCALAR,
         {{"output minimum", 1, {0}}, {"output maximum", 1, {1}}, {"output field", 1, {3}}}},
        {"remap initial scalar", KIND_INIT, INIT_REMAP_SCALAR,
         {{"input field", 1, {8}}, {"output field", 1, {3}}, {"input minimum", 1, {0}}, {"input maximum", 1, {1}},
          {"output minimum", 1, {0}}, {"output maximum", 1, {1}}, {"emitter lifetime start time (seconds)", 1, {-1}},
          {"emitter lifetime end time (seconds)", 1, {-1}}, {"output is scalar of initial random range", 1, {0}},
          {"only active within specified input range", 1, {0}}}},
        {"remap scalar to vector", KIND_INIT, INIT_REMAP_VECTOR,
         {{"input field", 1, {8}}, {"output field", 1, {0}}, {"input minimum", 1, {0}}, {"input maximum", 1, {1}},
          {"output minimum", 3, {0, 0, 0}}, {"output maximum", 3, {1, 1, 1}}, {"emitter lifetime start time (seconds)", 1, {-1}},
          {"emitter lifetime end time (seconds)", 1, {-1}}, {"use local system", 1, {1}}, {"control_point_number", 1, {0}},
          {"output is scalar of initial random range", 1, {0}}}},  // v0.66.2
        {"Velocity Set from Control Point", KIND_INIT, INIT_VELOCITY_CP,
         {{"control point number", 1, {1}}, {"velocity scale", 1, {1}}, {"local space control point number", 1, {-1}}}},
        {"lifetime from sequence", KIND_INIT, INIT_LIFETIME_SEQUENCE, {{"Frames Per Second", 1, {30}}}},
        {"Rotation Yaw Flip Random", KIND_INIT, INIT_YAW_FLIP, {{"Flip Percentage", 1, {0.5f}}}},
        {"Velocity Random", KIND_INIT, INIT_VELOCITY_RANDOM,
         {{"control_point_number", 1, {0}}, {"random_speed_min", 1, {0}}, {"random_speed_max", 1, {0}},
          {"speed_in_local_coordinate_system_min", 3, {0, 0, 0}}, {"speed_in_local_coordinate_system_max", 3, {0, 0, 0}}}},
        {"Position Within Box Random", KIND_INIT, INIT_BOX, {{"min", 3, {0, 0, 0}}, {"max", 3, {0, 0, 0}}, {"control point number", 1, {0}}}},
        {"Remap Distance to Control Point to Scalar", KIND_INIT, INIT_REMAP_DISTANCE,
         {{"distance minimum", 1, {0}}, {"distance maximum", 1, {128}}, {"output field", 1, {3}}, {"output minimum", 1, {0}},
          {"output maximum", 1, {1}}, {"control point", 1, {0}}, {"output is scalar of initial random range", 1, {0}},
          {"only active within specified distance", 1, {0}}}},
        // v1.1.0 [Bin] client.dll 0x106578c0: the name the files have for it.
        {"Remap Initial Distance to Control Point to Scalar", KIND_INIT, INIT_REMAP_DISTANCE,
         {{"distance minimum", 1, {0}}, {"distance maximum", 1, {128}}, {"output field", 1, {3}}, {"output minimum", 1, {0}},
          {"output maximum", 1, {1}}, {"control point", 1, {0}}, {"output is scalar of initial random range", 1, {0}},
          {"only active within specified distance", 1, {0}}}},
        // v0.62.8 the laser sights' beam: points along the line between two control points.
        {"Position Along Path Sequential", KIND_INIT, INIT_PATH,
         {{"start control point number", 1, {0}}, {"end control point number", 1, {0}}, {"particles to map from start to end", 1, {100}}}},
        {"Position Along Path Random", KIND_INIT, INIT_PATH_RANDOM,
         {{"start control point number", 1, {0}}, {"end control point number", 1, {0}}, {"maximum distance", 1, {0}}}},
        {"Movement Maintain Position Along Path", KIND_OP, OP_PATH,
         {{"start control point number", 1, {0}}, {"end control point number", 1, {0}}, {"particles to map from start to end", 1, {100}},
          {"maximum distance", 1, {0}}, {"cohesion strength", 1, {1}}}},  // v1.0.1 the last two
        // v1.0.1 the Smoker's tongue, and where it lies when it has come loose.
        {"Movement Dampen Relative to Control Point", KIND_OP, OP_DAMPEN,
         {{"control_point_number", 1, {0}}, {"falloff range", 1, {0}}, {"dampen scale", 1, {1}}}},
        {"Collision via traces", KIND_CONSTRAINT, CONSTRAINT_TRACE,
         {{"radius scale", 1, {1}}, {"amount of bounce", 1, {0}}, {"amount of slide", 1, {0}}, {"kill particle on collision", 1, {0}}}},  // v1.1.0 the last three
        {"Noise Scalar", KIND_OP, OP_NOISE_SCALAR,
         {{"output minimum", 1, {0}}, {"output maximum", 1, {1}}, {"output field", 1, {3}}, {"Noise Coordinate Scale", 1, {0.1f}}}},
        {"Remap Distance to Control Point to Scalar", KIND_OP, OP_REMAP_DISTANCE,
         {{"distance minimum", 1, {0}}, {"distance maximum", 1, {128}}, {"output field", 1, {3}}, {"output minimum", 1, {0}},
          {"output maximum", 1, {1}}, {"control point", 1, {0}}, {"output is scalar of initial random range", 1, {0}},
          {"only active within specified distance", 1, {0}}}},
        {"Remap Distance Between Two Control Points to Scalar", KIND_OP, OP_REMAP_CP_DISTANCE,
         {{"distance minimum", 1, {0}}, {"distance maximum", 1, {128}}, {"output field", 1, {3}}, {"output minimum", 1, {0}},
          {"output maximum", 1, {1}}, {"starting control point", 1, {0}}, {"ending control point", 1, {1}},
          {"output is scalar of initial random range", 1, {0}}}},
        // v0.66.2 [Bin] client.dll's own defaults.
        {"Position From Parent Particles", KIND_INIT, INIT_PARENT,
         {{"Inherited Velocity Scale", 1, {0}}, {"Random Parent Particle Distribution", 1, {0}}}},
        {"Position Modify Place On Ground", KIND_INIT, INIT_GROUND,
         {{"offset", 1, {0}}, {"max trace length", 1, {128}}, {"kill on no collision", 1, {0}}, {"include water", 1, {0}}}},
        {"Remap Speed to Scalar", KIND_OP, OP_REMAP_SPEED,
         {{"output field", 1, {3}}, {"input minimum", 1, {0}}, {"input maximum", 1, {128}}, {"output minimum", 1, {0}},
          {"output maximum", 1, {1}}, {"output is scalar of initial random range", 1, {0}}}},
        {"Movement Match Particle Velocities", KIND_OP, OP_MATCH_VELOCITY,
         {{"Direction Matching Strength", 1, {0.25f}}, {"Speed Matching Strength", 1, {0.25f}},
          {"Control Point to Broadcast Speed and Direction To", 1, {-1}}}},
        {"Movement Max Velocity", KIND_OP, OP_MAX_VELOCITY, {{"Maximum Velocity", 1, {0}}}},
        {"random force", KIND_FORCE, FORCE_RANDOM, {{"min force", 3, {0, 0, 0}}, {"max force", 3, {0, 0, 0}}}},
        {"Pull towards control point", KIND_FORCE, FORCE_PULL,
         {{"amount of force", 1, {0}}, {"falloff power", 1, {2}}, {"control point number", 1, {0}}}},
        // v1.1.0
        {"twist around axis", KIND_FORCE, FORCE_TWIST,
         {{"amount of force", 1, {0}}, {"twist axis", 3, {0, 0, 1}}, {"object local space axis 0/1", 1, {0}}}},
        {"Set child control points from particle positions", KIND_OP, OP_CHILD_CPS,
         {{"# of control points to set", 1, {1}}, {"First control point to set", 1, {0}}}},
        // [Bin] client.dll's own defaults, as those before.
        {"Velocity Repulse from World", KIND_INIT, INIT_REPULSE,
         {{"minimum velocity", 3, {0, 0, 0}}, {"maximum velocity", 3, {1, 1, 1}}, {"control_point_number", 1, {0}},
          {"Per Particle World Collision Tests", 1, {0}}, {"Use radius for Per Particle Trace Length", 1, {0}},
          {"Offset instead of accelerate", 1, {0}}, {"Offset proportional to radius 0/1", 1, {0}}, {"Trace Length", 1, {64}},
          {"Inherit from Parent", 1, {0}}, {"control points to broadcast to children (n + 1)", 1, {-1}}, {"Child Group ID to affect", 1, {0}}}},
        {"Rotation Speed Random", KIND_INIT, INIT_ROTATION_SPEED,
         {{"rotation_speed_constant", 1, {0}}, {"rotation_speed_random_min", 1, {0}}, {"rotation_speed_random_max", 1, {360}},
          {"rotation_speed_random_exponent", 1, {1}}, {"randomly_flip_direction", 1, {1}}}},
        {"Rotation Yaw Random", KIND_INIT, INIT_YAW,
         {{"yaw_initial", 1, {0}}, {"yaw_offset_min", 1, {0}}, {"yaw_offset_max", 1, {360}}, {"yaw_random_exponent", 1, {1}}}},
        {"Velocity Inherit from Control Point", KIND_INIT, INIT_INHERIT, {{"control point number", 1, {0}}, {"velocity scale", 1, {1}}}},
        {"Rotation Basic", KIND_OP, OP_ROTATE, {}},
        {"Set Control Point Positions", KIND_OP, OP_SET_CPS,
         {{"Set positions in world space", 1, {0}}, {"Control Point to offset positions from", 1, {0}},
          {"First Control Point Number", 1, {1}}, {"First Control Point Location", 3, {128, 0, 0}},
          {"Second Control Point Number", 1, {2}}, {"Second Control Point Location", 3, {0, 128, 0}},
          {"Third Control Point Number", 1, {3}}, {"Third Control Point Location", 3, {-128, 0, 0}},
          {"Fourth Control Point Number", 1, {4}}, {"Fourth Control Point Location", 3, {0, -128, 0}}}},
        {"Set Control Point To Player", KIND_OP, OP_CP_PLAYER, {{"Control Point Number", 1, {1}}, {"Control Point Offset", 3, {0, 0, 0}}}},
        {"Set Control Point To Particles' Center", KIND_OP, OP_CP_CENTER,
         {{"Control Point Number to Set", 1, {1}}, {"Center Offset", 3, {0, 0, 0}}}},
        {"move particles between 2 control points", KIND_INIT, INIT_BETWEEN,
         {{"minimum speed", 1, {1}}, {"maximum speed", 1, {1}}, {"end spread", 1, {0}}, {"start offset", 1, {0}}, {"end control point", 1, {1}}}},
        {"Constrain distance to control point", KIND_CONSTRAINT, CONSTRAINT_DISTANCE,
         {{"minimum distance", 1, {0}}, {"maximum distance", 1, {100}}, {"control point number", 1, {0}}, {"offset of center", 3, {0, 0, 0}},
          {"global center point", 1, {0}}}},
        {"Prevent passing through a plane", KIND_CONSTRAINT, CONSTRAINT_PLANE,
         {{"plane point", 3, {0, 0, 0}}, {"plane normal", 3, {0, 0, 1}}, {"control point number", 1, {0}}, {"global origin", 1, {0}},
          {"global normal", 1, {0}}}},
        {"Movement Basic", KIND_OP, OP_MOVE, {{"gravity", 3, {0, 0, 0}}, {"drag", 1, {0}}, {"max constraint passes", 1, {3}}}},
        {"Lifespan Decay", KIND_OP, OP_DECAY, {}},
        {"Alpha Fade and Decay", KIND_OP, OP_ALPHA_FADE_DECAY,
         {{"start_alpha", 1, {1}}, {"end_alpha", 1, {0}}, {"start_fade_in_time", 1, {0}}, {"end_fade_in_time", 1, {0.5f}},
          {"start_fade_out_time", 1, {0.5f}}, {"end_fade_out_time", 1, {1}}}},
        {"Alpha Fade Out Random", KIND_OP, OP_ALPHA_FADE_OUT,
         {{"fade out time min", 1, {0.25f}}, {"fade out time max", 1, {0.25f}}, {"fade out time exponent", 1, {1}},
          {"proportional 0/1", 1, {1}}, {"ease in and out", 1, {1}}, {"fade bias", 1, {0.5f}}}},
        {"Alpha Fade In Random", KIND_OP, OP_FADE_IN,
         {{"fade in time min", 1, {0.25f}}, {"fade in time max", 1, {0.25f}}, {"fade in time exponent", 1, {1}},
          {"proportional 0/1", 1, {1}}}},
        {"Color Fade", KIND_OP, OP_COLOR_FADE,
         {{"color_fade", 4, {255, 255, 255, 255}}, {"fade_start_time", 1, {0}}, {"fade_end_time", 1, {1}}, {"ease_in_and_out", 1, {1}},
          {"output field", 1, {6}}}},  // v0.66.2 the last two
        {"Radius Scale", KIND_OP, OP_RADIUS_SCALE,
         {{"start_time", 1, {0}}, {"end_time", 1, {1}}, {"radius_start_scale", 1, {1}}, {"radius_end_scale", 1, {1}},
          {"scale_bias", 1, {0.5f}}, {"ease_in_and_out", 1, {0}}}},
        {"Cull Random", KIND_OP, OP_CULL_RANDOM, {{"Cull Start Time", 1, {0}}, {"Cull End Time", 1, {1}}, {"Cull Percentage", 1, {0.5f}}}},
        {"Movement Lock to Control Point", KIND_OP, OP_LOCK_CP,
         {{"control_point_number", 1, {0}}, {"lock rotation", 1, {0}}, {"start_fadeout_min", 1, {1}}, {"start_fadeout_max", 1, {1}},
          {"start_fadeout_exponent", 1, {1}}, {"end_fadeout_min", 1, {1}}, {"end_fadeout_max", 1, {1}}, {"end_fadeout_exponent", 1, {1}}}},
        {"Rotation Spin Roll", KIND_OP, OP_SPIN, {{"spin_rate_degrees", 1, {0}}, {"spin_stop_time", 1, {0}}, {"spin_rate_min", 1, {0}}}},
        {"Oscillate Scalar", KIND_OP, OP_OSCILLATE,
         {{"oscillation field", 1, {7}}, {"oscillation rate min", 1, {0}}, {"oscillation rate max", 1, {0}},
          {"oscillation frequency min", 1, {1}}, {"oscillation frequency max", 1, {1}}, {"proportional 0/1", 1, {1}},
          {"start time min", 1, {0}}, {"start time max", 1, {0}}, {"end time min", 1, {1}}, {"end time max", 1, {1}},
          {"start/end proportional", 1, {1}}, {"oscillation multiplier", 1, {2}}, {"oscillation start phase", 1, {0.5f}}}},
        {"Oscillate Vector", KIND_OP, OP_OSCILLATE_VECTOR,
         {{"oscillation field", 1, {0}}, {"oscillation rate min", 3, {0, 0, 0}}, {"oscillation rate max", 3, {0, 0, 0}},
          {"oscillation frequency min", 3, {1, 1, 1}}, {"oscillation frequency max", 3, {1, 1, 1}}, {"proportional 0/1", 1, {1}},
          {"start time min", 1, {0}}, {"start time max", 1, {0}}, {"end time min", 1, {1}}, {"end time max", 1, {1}},
          {"start/end proportional", 1, {1}}, {"oscillation multiplier", 1, {2}}, {"oscillation start phase", 1, {0.5f}}}},
        // Both renderers' visibility inputs follow their own four (vpcf::kVisFirst, VisParam).
        // v0.66.2 the control point a sprite lying flat turns with (-1: the world) comes after them.
        {"render_animated_sprites", KIND_RENDER, RENDER_SPRITES,
         with_vis({{"animation rate", 1, {0.1f}}, {"use animation rate as FPS", 1, {0}}, {"orientation_type", 1, {0}},
                   {"animation_fit_lifetime", 1, {0}}}, {{"orientation control point", 1, {-1}}, {"second sequence animation rate", 1, {0}}})},
        {"render_sprite_trail", KIND_RENDER, RENDER_TRAIL,
         with_vis({{"animation rate", 1, {0.1f}}, {"length fade in time", 1, {0}}, {"min length", 1, {0}}, {"max length", 1, {2000}}})},
        {"render_rope", KIND_RENDER, RENDER_ROPE,
         {{"subdivision_count", 1, {3}}, {"texel_size", 1, {4}}, {"texture_scroll_rate", 1, {0}}}},
        {"render_screen_velocity_rotate", KIND_RENDER, RENDER_SCREEN_VEL_ROTATE, {{"rotate_rate(dps)", 1, {0}}, {"forward_angle", 1, {-90}}}},
    };
    return defs;
}

// Attributes every operator has that change nothing for the systems converted so far.
bool common_attr(const std::string& k) {
    static const std::set<std::string> s = {"functionName", "operator start fadein", "operator end fadein", "operator start fadeout",
                                            "operator end fadeout", "operator fade oscillate", "operator strength random scale min",
                                            "operator strength random scale max", "operator time offset min",
                                            "operator time offset max", "operator time scale min", "operator time scale max",
                                            "operator time strength random scale max",
                                            // [Bin] not attributes of L4D2's client.dll (no such
                                            // string in it): its renderers never read them.
                                            "Visibility Camera Depth Bias", "Visibility Use Bounding Box for Proxy",
                                            "Visibility Bounding Box Scale", "random seed", "maximum emission per frame",
                                            "tint_perc", "tint clamp min", "tint clamp max", "tint update movement threshold",
                                            "tint control point", "light amount scalar", "tint blend mode",
                                            "operator time offset seed", "operator time scale seed", "operator strength scale seed"};
    return s.count(k) != 0;
}

struct StrTab {
    std::vector<char> data{'\0'};
    std::map<std::string, uint32_t> at;
    uint32_t add(const std::string& s) {
        auto it = at.find(s);
        if (it != at.end()) return it->second;
        const uint32_t o = static_cast<uint32_t>(data.size());
        data.insert(data.end(), s.begin(), s.end());
        data.push_back('\0');
        at[s] = o;
        return o;
    }
};

struct Out {
    std::vector<uint8_t> b;
    void align() {
        while (b.size() % vmapfmt::kSectionAlign) b.push_back(0);
    }
    template <class T>
    Section put(const std::vector<T>& v) {
        align();
        Section s{v.empty() ? 0u : static_cast<uint32_t>(b.size()), static_cast<uint32_t>(v.size())};
        if (!v.empty()) {
            const uint8_t* p = reinterpret_cast<const uint8_t*>(v.data());
            b.insert(b.end(), p, p + v.size() * sizeof(T));
        }
        return s;
    }
};

float num(const dmx::Element& e, const char* k, float def) {
    const dmx::Value* v = e.get(k);
    return v && !v->num.empty() ? v->num[0] : def;
}

}  // namespace

bool convert(const gamefs::GameFS& fs, const std::vector<std::string>& names, Result* out, std::string* err) {
    auto fail = [&](const std::string& why) {
        if (err) *err = why;
        return false;
    };
    *out = Result();
    // [Data] the manifest's files, in order; the first definition of a name wins.
    std::vector<uint8_t> mb;
    if (!fs.read("particles/particles_manifest.txt", mb)) return fail("no particles/particles_manifest.txt");
    std::vector<std::unique_ptr<dmx::Document>> docs;
    std::map<std::string, std::pair<const dmx::Document*, int>> defs;
    try {
        kv::Document m = kv::parse(std::string(mb.begin(), mb.end()));
        const kv::Node* root = m.root.children.empty() ? nullptr : &m.root.children[0];
        if (!root) return fail("empty manifest");
        for (const kv::Node& f : root->children) {
            if (!kv::iequals(f.key, "file")) continue;
            std::string path(f.value);
            if (!path.empty() && path[0] == '!') path.erase(0, 1);
            std::vector<uint8_t> pb;
            if (!fs.read(path, pb)) {
                out->warnings.push_back("manifest lists " + path + ", not found");
                continue;
            }
            auto d = std::make_unique<dmx::Document>();
            std::string e;
            if (!dmx::parse(pb, d.get(), &e)) {
                out->warnings.push_back(path + ": " + e);
                continue;
            }
            for (size_t i = 0; i < d->elements.size(); ++i)
                if (d->elements[i].type == "DmeParticleSystemDefinition" && !defs.count(d->elements[i].name))
                    defs[d->elements[i].name] = {d.get(), static_cast<int>(i)};
            docs.push_back(std::move(d));
        }
    } catch (const std::exception& e) {
        return fail(std::string("manifest: ") + e.what());
    }

    StrTab st;
    std::vector<System> systems;
    std::vector<Child> children;
    std::vector<Op> ops;
    std::vector<Material> mats;
    std::vector<MaterialLook> looks;  // v0.66.2 one a material
    std::vector<MaterialMore> mores;  // v1.0.6 the same
    std::vector<Sequence> seqs;
    std::vector<Frame> frames;
    std::map<std::string, uint32_t> sys_index, mat_index;
    std::set<std::string> warned;
    auto warn = [&](const std::string& w) {
        if (warned.insert(w).second) out->warnings.push_back(w);
    };

    auto material = [&](const std::string& vmt_name) -> uint32_t {
        std::string n = vmt::normalize_material(vmt_name);
        if (n.size() > 4 && n.compare(n.size() - 4, 4, ".vmt") == 0) n.resize(n.size() - 4);
        auto it = mat_index.find(n);
        if (it != mat_index.end()) return it->second;
        vmt::Loader ld{&fs};
        const vmt::Material vm = ld.load(n);
        // v0.66.2 the goo of the Spitter's acid: a Refract material has a normal map, no base texture. [Ours]
        // the others of that shader (heat haze, rain) are still left out.
        const auto noise = vm.params.find("$spitternoisetexture");
        const bool refract = vm.found && vm.shader == "refract" && noise != vm.params.end() && vm.params.count("$normalmap");
        if (!vm.found || (!refract && vm.basetexture().empty())) {
            warn("material " + n + " not found or without a base texture");
            return mat_index[n] = kNone;
        }
        Material m{};
        m.name = st.add(n);
        auto plain = [](std::string t) {
            t = vmt::normalize_material(t);
            if (t.size() > 4 && t.compare(t.size() - 4, 4, ".vtf") == 0) t.resize(t.size() - 4);
            return t;
        };
        const std::string tex = refract ? plain(vm.params.at("$normalmap")) : plain(vm.basetexture());
        m.texture = st.add(tex);
        auto pf = [&](const char* k, float d) {
            auto i = vm.params.find(k);
            return i == vm.params.end() ? d : std::strtof(i->second.c_str(), nullptr);
        };
        // [SDK] SpriteCard: alpha blended unless $additive; $addself adds the texture scaled by it; [Bin]
        // stdshader_dx9.dll 0x10034281: $mod2x before either.
        m.addself = pf("$addself", 0.f);
        m.blend = vm.flag("$mod2x") ? BLEND_MOD2X : m.addself > 0 ? BLEND_ADDSELF : vm.flag("$additive") ? BLEND_ADDITIVE : BLEND_ALPHA;
        m.overbright = pf("$overbrightfactor", 1.f);
        m.maxsize = pf("$maxsize", 20.f);
        m.startfadesize = pf("$startfadesize", 10.f);
        m.endfadesize = pf("$endfadesize", 20.f);
        m.minsize = pf("$minsize", 0.f);
        // [SDK] spritecard $cropfactor "[x y]" (default [1 1]).
        m.crop[0] = m.crop[1] = 1.f;
        if (auto i = vm.params.find("$cropfactor"); i != vm.params.end()) {
            std::string cv = i->second;
            for (char& ch : cv) if (ch == '[' || ch == ']' || ch == '{' || ch == '}') ch = ' ';
            float x = 1.f, y = 1.f;
            if (std::sscanf(cv.c_str(), "%f %f", &x, &y) == 2) { m.crop[0] = x; m.crop[1] = y; }
        }
        m.blendframes = pf("$blendframes", 1.f) != 0.f ? 1u : 0u;
        MaterialLook look{};
        if (refract) {
            look.look = LOOK_REFRACT;
            look.refract = pf("$refractamount", 2.f);
            const std::string nt = plain(noise->second);
            look.noise = st.add(nt);
            out->textures.push_back(nt);
            m.blendframes = 0;
            m.maxsize = m.startfadesize = 1e6f;  // [Bin] 0x103c3e10, 0x103c2ca0: no size rules but the card's
            m.endfadesize = 2e6f;
        } else if (vm.shader == "cable") {
            // v1.0.1 [Bin] cable_ps20b (particles.cpp's renderer has the rule); a rope repeats the
            // texture by its height as the .vtf gives it ([Bin] client.dll 0x103c1c82).
            look.look = LOOK_CABLE;
        } else if (vm.flag("$distancealpha")) {
            // [Bin] spritecard_ps20b static 6144 n: the texture's alpha is a distance: cut at a half,
            // with an outline round it. These variants don't blend frames. ($softedges: none has it.)
            look.look = LOOK_CUT;
            look.outline = vm.flag("$outline") ? 1u : 0u;
            look.outline_own = vm.flag("$perparticleoutline") ? 1u : 0u;
            for (float& c : look.outline_color) c = 1.f;
            if (auto i = vm.params.find("$outlinecolor"); i != vm.params.end()) {
                std::string cv = i->second;
                for (char& ch : cv) if (ch == '[' || ch == ']' || ch == '{' || ch == '}') ch = ' ';
                std::sscanf(cv.c_str(), "%f %f %f", &look.outline_color[0], &look.outline_color[1], &look.outline_color[2]);
            }
            look.outline_color[3] = pf("$outlinealpha", 0.f);
            const char* at[4] = {"$outlinestart0", "$outlinestart1", "$outlineend0", "$outlineend1"};
            for (int k = 0; k < 4; ++k) look.outline_at[k] = pf(at[k], 0.f);
            if (vm.flag("$softedges")) warn("material " + n + ": $softedges (the sprite is cut at a half instead)");
            m.blendframes = 0;
        }
        looks.push_back(look);
        // v1.0.6 the second sequence. (All of the game's blend it in by mode 1. $maxlumframeblend1 is 0 in
        // all of them, and $maxlumframeblend2 without effect: [Bin] stdshader_dx9.dll 0x10034938.)
        MaterialMore more{};
        more.zoom = 1.f;
        if (vm.shader == "spritecard") {
            if (vm.flag("$dualsequence")) {
                more.dual = 1u + static_cast<uint32_t>(pf("$sequence_blend_mode", 0.f));
                more.zoom = std::max(1.f, pf("$zoomanimateseq2", 1.f));
                if (more.dual != 2) warn("material " + n + ": $sequence_blend_mode " + std::to_string(more.dual - 1) + " (the second sequence is not drawn)");
            }
            more.fog = pf("$vertexfogamount", 0.f);
        }
        more.noz = vm.flag("$ignorez") ? 1u : 0u;
        mores.push_back(more);
        m.seq_first = static_cast<uint32_t>(seqs.size());
        m.seq_count = 0;
        // The sheet ([SDK] sheet.cpp: version, sequence count; per sequence: number, clamp,
        // frame count, total time; per frame: duration and 1 (version 0) or 4 uv rectangles).
        std::vector<uint8_t> vb;
        vtf::Texture t;
        std::string e;
        const bool have = fs.read("materials/" + tex + ".vtf", vb) && vtf::parse(std::move(vb), t, &e);
        if (have && looks.back().look == LOOK_CABLE) looks.back().tall = static_cast<uint32_t>(t.height);
        if (have && t.sheet_size >= 8) {
            const uint8_t* p = t.bytes.data() + t.sheet_offset;
            const uint8_t* end = p + t.sheet_size;
            auto i32 = [&](int32_t* v) { if (p + 4 > end) return false; std::memcpy(v, p, 4); p += 4; return true; };
            auto f32 = [&](float* v) { if (p + 4 > end) return false; std::memcpy(v, p, 4); p += 4; return true; };
            int32_t ver = 0, ns = 0;
            bool ok = i32(&ver) && i32(&ns) && ns >= 0 && ns < 1024;
            const int per = ver ? 4 : 1;
            std::map<int, Sequence> by_num;
            for (int s = 0; ok && s < ns; ++s) {
                int32_t number = 0, clamp = 0, nf = 0;
                float total = 0;
                ok = i32(&number) && i32(&clamp) && i32(&nf) && f32(&total) && nf > 0 && nf < 4096 && number >= 0 && number < 1024;
                Sequence q{static_cast<uint32_t>(frames.size()), static_cast<uint32_t>(nf), clamp ? 1u : 0u, total};
                for (int f = 0; ok && f < nf; ++f) {
                    Frame fr{};
                    ok = f32(&fr.duration);
                    for (int k = 0; ok && k < per; ++k) {
                        float uv[4] = {};
                        ok = f32(&uv[0]) && f32(&uv[1]) && f32(&uv[2]) && f32(&uv[3]);
                        if (k == 0) std::memcpy(fr.uv, uv, sizeof uv);
                    }
                    frames.push_back(fr);
                }
                if (ok) by_num[number] = q;
            }
            if (!ok) warn("texture " + tex + ": bad sheet");
            // Sequences by number (a gap repeats the previous one).
            int last = -1;
            for (auto& kvp : by_num) last = std::max(last, kvp.first);
            Sequence prev{};
            for (int s = 0; ok && s <= last; ++s) {
                auto f = by_num.find(s);
                if (f != by_num.end()) prev = f->second;
                seqs.push_back(prev);
                ++m.seq_count;
            }
        }
        out->textures.push_back(tex);
        const uint32_t idx = static_cast<uint32_t>(mats.size());
        mats.push_back(m);
        return mat_index[n] = idx;
    };

    // Systems, depth first; a child gets its index before its operators are written.
    std::function<int(const std::string&)> add_system = [&](const std::string& name) -> int {
        auto have = sys_index.find(name);
        if (have != sys_index.end()) return static_cast<int>(have->second);
        auto d = defs.find(name);
        if (d == defs.end()) {
            // [Obs] maps name effects in another case than the .pcf (c3m*: "Fireflies_Cornfield"
            // for Fireflies_cornfield), and the game finds them: match without case.
            for (auto it = defs.begin(); it != defs.end(); ++it)
                if (kv::iequals(it->first, name)) { d = it; break; }
        }
        if (d == defs.end()) {
            warn("system " + name + " not found");
            return -1;
        }
        const dmx::Document& doc = *d->second.first;
        const dmx::Element& e = doc.elements[static_cast<size_t>(d->second.second)];
        const uint32_t si = static_cast<uint32_t>(systems.size());
        sys_index[name] = si;
        systems.push_back(System{});
        System s{};
        s.name = st.add(name);
        s.max_particles = static_cast<uint32_t>(num(e, "max_particles", 1000));
        if (s.max_particles > 4096) s.max_particles = 4096;
        s.radius = num(e, "radius", 5.f);
        const dmx::Value* col = e.get("color");
        for (int k = 0; k < 3; ++k) s.color[k] = col && col->num.size() == 4 ? col->num[static_cast<size_t>(k)] / 255.f : 1.f;
        s.alpha = col && col->num.size() == 4 ? col->num[3] / 255.f : 1.f;
        if (num(e, "view model effect", 0) != 0) s.flags |= SYS_VIEW_MODEL;
        if (num(e, "Sort particles", 1) != 0) s.flags |= SYS_SORT;
        s.flags |= static_cast<uint32_t>(std::min(65535.f, std::max(0.f, num(e, "initial_particles", 0.f)))) << 16;  // v0.66.2
        s.max_dt = num(e, "maximum sim tick rate", 0.f);
        s.min_frames = static_cast<uint32_t>(std::max(0.f, num(e, "minimum rendered frames", 0.f)));
        // [Data] the systems' own level of detail ([SDK] defaults).
        s.draw_dist = num(e, "maximum draw distance", 100000.f);
        s.sleep_time = num(e, "time to sleep when not drawn", 8.f);
        s.min_step = num(e, "minimum simulation time step", 0.f);
        const dmx::Value* mv = e.get("material");
        s.material = mv && !mv->str.empty() && !mv->str[0].empty() ? material(mv->str[0]) : kNone;
        // Operators: emitters, initializers, operators, renderers, and since v0.66.2 forces and constraints.
        s.op_first = static_cast<uint32_t>(ops.size());
        const std::pair<const char*, int> lists[] = {{"emitters", KIND_EMITTER}, {"initializers", KIND_INIT},     {"operators", KIND_OP},
                                                     {"renderers", KIND_RENDER}, {"forces", KIND_FORCE}, {"constraints", KIND_CONSTRAINT}};
        for (const auto& [list, want] : lists) {
            const dmx::Value* lv = e.get(list);
            if (!lv) continue;
            for (int oi : lv->elements) {
                if (oi < 0 || static_cast<size_t>(oi) >= doc.elements.size()) continue;
                const dmx::Element& oe = doc.elements[static_cast<size_t>(oi)];
                const dmx::Value* fn = oe.get("functionName");
                const std::string f = fn && !fn->str.empty() ? fn->str[0] : oe.name;
                // v0.62.8: an initializer and an operator can share a name (the remaps): the one
                // of the list's own kind.
                const OpDef* def = nullptr;
                for (const OpDef& od : op_defs())
                    if (static_cast<int>(od.kind) == want && kv::iequals(f, od.function)) def = &od;  // the files differ in case
                if (!def) {
                    warn("operator \"" + f + "\" (" + name + ") not supported; skipped");
                    continue;
                }
                Op op{};
                op.kind = def->kind;
                op.type = def->type;
                // [Bin] the strength window and its random time offset, time scale and strength.
                const char* fade_keys[5] = {"operator start fadein", "operator end fadein", "operator start fadeout",
                                            "operator end fadeout", "operator fade oscillate"};
                for (int k = 0; k < 5; ++k) op.fade[k] = num(oe, fade_keys[k], 0.f);
                op.time_offset[0] = num(oe, "operator time offset min", 0.f);
                op.time_offset[1] = num(oe, "operator time offset max", 0.f);
                op.time_scale[0] = num(oe, "operator time scale min", 1.f);
                op.time_scale[1] = num(oe, "operator time scale max", 1.f);
                op.strength[0] = num(oe, "operator strength random scale min", 1.f);
                op.strength[1] = num(oe, "operator strength random scale max", 1.f);
                op.seed[0] = static_cast<uint32_t>(num(oe, "operator time offset seed", 0.f));
                op.seed[1] = static_cast<uint32_t>(num(oe, "operator time scale seed", 0.f));
                op.seed[2] = static_cast<uint32_t>(num(oe, "operator strength scale seed", 0.f));
                int slot = 0;
                std::set<std::string> known;
                for (const Param& pa : def->params) {
                    known.insert(pa.name);
                    const dmx::Value* v = oe.get(pa.name);
                    for (int k = 0; k < pa.n; ++k)
                        op.p[slot + k] = v && v->num.size() > static_cast<size_t>(k) ? v->num[static_cast<size_t>(k)] : pa.def[k];
                    slot += pa.n;
                }
                for (const auto& a : oe.attr)
                    if (!known.count(a.first) && !common_attr(a.first)) warn("\"" + f + "\": attribute \"" + a.first + "\" not used (" + name + ")");
                ops.push_back(op);
            }
        }
        s.op_count = static_cast<uint32_t>(ops.size()) - s.op_first;
        // Children (their own systems are added after ours, so collect first).
        std::vector<Child> mine;
        if (const dmx::Value* cv = e.get("children"))
            for (int ci : cv->elements) {
                if (ci < 0 || static_cast<size_t>(ci) >= doc.elements.size()) continue;
                const dmx::Element& ce = doc.elements[static_cast<size_t>(ci)];
                const dmx::Value* ref = ce.get("child");
                if (!ref || ref->elements.empty() || ref->elements[0] < 0) continue;
                const int k = add_system(doc.elements[static_cast<size_t>(ref->elements[0])].name);
                if (k >= 0) mine.push_back(Child{static_cast<uint32_t>(k), num(ce, "delay", 0)});
            }
        s.child_first = static_cast<uint32_t>(children.size());
        s.child_count = static_cast<uint32_t>(mine.size());
        children.insert(children.end(), mine.begin(), mine.end());
        systems[si] = s;
        return static_cast<int>(si);
    };
    // A missing system is left out with a warning (the game draws nothing for it either).
    for (const std::string& n : names) add_system(n);
    if (systems.empty()) return fail("none of the requested systems found in the manifest's files");

    Header h{};
    std::memcpy(h.magic, kMagic, 4);
    h.version = kVersion;
    Out o;
    o.b.resize(sizeof h);
    h.systems = o.put(systems);
    h.children = o.put(children);
    h.ops = o.put(ops);
    h.materials = o.put(mats);
    h.sequences = o.put(seqs);
    h.frames = o.put(frames);
    // One block: the looks, then the rest of what a material needs (vpcf_format.h).
    std::vector<uint8_t> block;
    auto add = [&](const void* data, size_t bytes) {
        const uint8_t* b = static_cast<const uint8_t*>(data);
        block.insert(block.end(), b, b + bytes);
    };
    sprite::Shape whole;
    std::copy(sprite::kWhole, sprite::kWhole + sprite::kSides, whole.close);
    std::copy(sprite::kWhole, sprite::kWhole + sprite::kSides, whole.far);
    const std::vector<sprite::Shape> shapes(frames.size() + mats.size(), whole);
    const std::vector<sprite::Solid> solids(mats.size(), sprite::Solid{});
    add(looks.data(), looks.size() * sizeof(MaterialLook));
    add(mores.data(), mores.size() * sizeof(MaterialMore));
    add(shapes.data(), shapes.size() * sizeof(sprite::Shape));
    add(solids.data(), solids.size() * sizeof(sprite::Solid));
    h.looks = o.put(block).offset;
    h.strings = o.put(st.data);
    o.align();
    h.file_size = static_cast<uint32_t>(o.b.size());
    std::memcpy(o.b.data(), &h, sizeof h);
    out->vpcf.swap(o.b);
    out->systems = static_cast<int>(systems.size());
    out->ops = static_cast<int>(ops.size());
    out->materials = static_cast<int>(mats.size());
    out->sequences = static_cast<int>(seqs.size());
    return true;
}

void measure_pictures(std::vector<uint8_t>* vpcf, const std::string& texture, const std::vector<uint8_t>& vtex) {
    View v;
    vmapfmt::VtexView t;
    const char* e = nullptr;
    if (!parse(vpcf->data(), vpcf->size(), &v, &e) || !v.shapes || !vmapfmt::parse_vtex(vtex.data(), vtex.size(), &t, &e)) return;
    // Each level's alpha and brightest colour.
    std::vector<std::vector<uint8_t>> planes;
    std::vector<sprite::Level> levels;
    bool grey = true;  // (565 colours: a grey one's green can lie a step or two away from its red)
    const int count = static_cast<int>(std::min<uint32_t>(t.header->mip_count, sprite::kFarMip + 1));
    planes.reserve(static_cast<size_t>(count) * 2);
    for (int m = 0; m < count; ++m) {
        uint32_t off, sz, w, hh;
        if (!t.mip(static_cast<uint32_t>(m), &off, &sz, &w, &hh)) break;
        planes.emplace_back(static_cast<size_t>(w) * hh);
        planes.emplace_back(static_cast<size_t>(w) * hh);
        uint8_t *alpha = planes[planes.size() - 2].data(), *light = planes.back().data();
        const uint8_t* src = t.data + off;
        auto texel = [&](uint32_t x, uint32_t y, const uint8_t* c) {
            if (x >= w || y >= hh) return;
            alpha[y * w + x] = c[3];
            light[y * w + x] = std::max(c[0], std::max(c[1], c[2]));
            if (c[3] && light[y * w + x] - std::min(c[0], std::min(c[1], c[2])) > 8) grey = false;
        };
        if (t.header->format == vmapfmt::TEX_RGBA8) {
            for (uint32_t i = 0; i < w * hh; ++i) texel(i % w, i / w, src + i * 4);
        } else {
            const uint32_t bw = (w + 3) / 4, bh = (hh + 3) / 4, each = t.header->format == vmapfmt::TEX_DXT1 ? 8 : 16;
            for (uint32_t b = 0; b < bw * bh; ++b) {
                uint8_t px[64];
                if (t.header->format == vmapfmt::TEX_DXT1) vtf::decode_dxt1_block(src + b * each, px, true);
                else if (t.header->format == vmapfmt::TEX_DXT3) vtf::decode_dxt3_block(src + b * each, px);
                else vtf::decode_dxt5_block(src + b * each, px);
                for (uint32_t i = 0; i < 16; ++i) texel(b % bw * 4 + i % 4, b / bw * 4 + i / 4, px + i * 4);
            }
        }
        levels.push_back({static_cast<int>(w), static_cast<int>(hh), alpha, light});
    }
    if (levels.empty()) return;
    // The view reads the file's own bytes: it is written through the same places.
    auto own = [&](const auto* at) { return reinterpret_cast<std::remove_const_t<std::remove_pointer_t<decltype(at)>>*>(vpcf->data() + (reinterpret_cast<const uint8_t*>(at) - vpcf->data())); };
    const int n = static_cast<int>(levels.size());
    for (uint32_t i = 0; i < v.header->materials.count; ++i) {
        const Material& m = v.materials[i];
        if (texture != v.str(m.texture)) continue;
        MaterialMore* more = own(&v.more[i]);
        more->size[0] = static_cast<uint16_t>(levels[0].w);
        more->size[1] = static_cast<uint16_t>(levels[0].h);
        more->grey = grey ? 1u : 0u;
        const bool adds = m.blend == BLEND_ADDITIVE && v.looks[i].look == LOOK_CARD && more->dual != 2;
        const float all[4] = {0.f, 0.f, 1.f, 1.f};
        sprite::measure(levels.data(), n, all, adds, own(&v.shapes[v.header->frames.count + i]));
        for (uint32_t s = 0; s < m.seq_count; ++s) {
            const Sequence& q = v.sequences[m.seq_first + s];
            for (uint32_t k = 0; k < q.frame_count; ++k) sprite::measure(levels.data(), n, v.frames[q.frame_first + k].uv, adds, own(&v.shapes[q.frame_first + k]));
        }
        if (v.looks[i].look == LOOK_REFRACT) sprite::measure_solid(levels.data(), n, own(&v.solids[i]));
    }
}

}  // namespace pcfc
