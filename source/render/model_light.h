// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.50: model lighting from the map's own compiled light (maps/<name>.vlgt, see
// source/shared/vlgt_format.h). Characters, animated props, pickups and the viewmodel ask it for
// the light cube at their position; without a .vlgt (older conversions) every model gets the
// old fixed light as a cube.
#pragma once

#include "../platform/file.h"
#include "collision.h"
#include "vlgt_format.h"
#include "vmap_reader.h"

namespace render {

class ModelLight {
public:
    // Reads <data_dir>/maps/<map>.vlgt; `vmap` (its BSP tree) must outlive this. False (logged)
    // when there is none or it does not match the map: the fixed light is used.
    bool load(const char* data_dir, const char* map, const vmapfmt::VmapView* vmap);
    void unload();
    bool ok() const { return view_.header != nullptr; }
    // The cube (+x -x +y -y +z -z, RGB, shader units) for a model lit at p. A point in a leaf
    // without samples (inside a wall or the floor) tries a little higher, then the fixed light.
    // v0.66.4 `boosted`: for a model that asks for it (vlgtfmt::Sample). With the lamps that change as they are now.
    // `other`: where else to look before the fixed light.
    void cube_at(const float p[3], float out[6][3], bool boosted = false, const float* other = nullptr) const;
    void set_world(const coll::World* world) { world_ = world; }  // v0.66.4 what stands between a lamp and a model
    // The fixed light (0.45 ambient + 0.55 half-Lambert towards the old light direction).
    static void fallback(float out[6][3]);

private:
    plat::FileData file_;
    vlgtfmt::View view_;
    const vmapfmt::VmapView* vmap_ = nullptr;
    const coll::World* world_ = nullptr;
};

// The map's lighting every CharacterRenderer uses (null: the fixed light).
extern const ModelLight* g_model_light;

}  // namespace render
