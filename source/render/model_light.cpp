#include "model_light.h"

#include <math.h>
#include <stdio.h>

#include "../platform/log.h"

namespace render {

const ModelLight* g_model_light = nullptr;

bool ModelLight::load(const char* data_dir, const char* map, const vmapfmt::VmapView* vmap) {
    unload();
    char path[192];
    snprintf(path, sizeof path, "%s/maps/%s.vlgt", data_dir, map);
    int code = 0;
    if (!plat::read_file(path, &file_, &code)) {
        LOGI("model lighting: no %s (0x%08X); fixed light", path, static_cast<unsigned>(code));
        return false;
    }
    const char* err = nullptr;
    if (!vlgtfmt::parse(file_.data, file_.size, &view_, &err)) {
        LOGI("model lighting: %s invalid: %s", path, err);
        unload();
        return false;
    }
    if (!vmap || !vmap->vis_nodes || vmap->header->vis_leaves.count != view_.header->leaf_count) {
        LOGI("model lighting: %s does not match the map's leaves; fixed light", path);
        unload();
        return false;
    }
    vmap_ = vmap;
    LOGI("model lighting: %u samples in %u leaves", view_.header->sample_count, view_.header->leaf_count);
    return true;
}

void ModelLight::unload() {
    file_.release();
    view_ = vlgtfmt::View();
    vmap_ = nullptr;
}

void ModelLight::fallback(float out[6][3]) {
    const float l[3] = {0.35f, 0.55f, 0.75f};
    const float len = sqrtf(l[0] * l[0] + l[1] * l[1] + l[2] * l[2]);
    for (int f = 0; f < 6; ++f) {
        const float d = (f & 1 ? -1.f : 1.f) * l[f / 2] / len;
        const float lit = 0.45f + 0.55f * (0.5f + 0.5f * d);
        out[f][0] = out[f][1] = out[f][2] = lit;
    }
}

void ModelLight::cube_at(const float p[3], float out[6][3]) const {
    if (view_.header) {
        for (int k = 0; k < 3; ++k) {
            const float q[3] = {p[0], p[1], p[2] + 16.f * static_cast<float>(k)};
            if (vlgtfmt::cube_at(view_, vmapfmt::vis_find_leaf(*vmap_, q), q, out)) return;
        }
    }
    fallback(out);
}

}  // namespace render
