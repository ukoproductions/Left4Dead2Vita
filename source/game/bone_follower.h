// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.67.0 Props whose collision hangs on a bone and moves with it ([SDK] CBoneFollowerManager; [Bin] server.dll 0x101969d0,
// 0x1013f710). Such a model's .phy is stored as that bone sees it, so placed by the prop's own origin it lies turned and beside
// what is seen: Hard Rain's lift gates lay across the car's floor. [Data] every model the maps use of which this holds
// ("bone_followers" in its .mdl) and whose collision is one solid; those with several have none in the converted maps yet.
#pragma once

#include <strings.h>

namespace follow {

struct Model {
    const char* stem;
    const char* bone;  // null: it names a bone the model has not got: the engine then leaves the prop without any collision
};

inline const Model* find(const char* stem) {
    static const Model kModels[] = {
        {"destruction_awning", nullptr},        {"destruction_tanker_rear", "joint26"},     {"apc_body", "APC_ROOT"},
        {"forklift_finale", "forklift_root"},   {"elevator01_cagedoor", "joint15"},         {"elevator01_cagedoor02", "joint15"},
        {"awning_mainstreet", "awning_root"},   {"bridgecollapse_traina", "train01_root"},  {"bridgecollapse_trainb", "train02_root"},
        {"helicopter_rescue", "main_root"},     {"racecar", "body_axisandRotation"},        {"trains_lever", "joint2"},
        {"van_interior", "root"},
    };
    for (const Model& m : kModels)
        if (strcasecmp(m.stem, stem) == 0) return &m;
    return nullptr;
}

constexpr float kEvery = 0.1f;  // [SDK] CDynamicProp::AnimThink

}  // namespace follow
