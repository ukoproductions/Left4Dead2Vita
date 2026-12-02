// Lighting for props (task 12c, lightmaps stage 3).
//
// Static props compiled with per-vertex lighting have it in the map's pakfile as
// sp_hdr_N.vhv (N = index in the BSP static prop lump): per mesh (LOD 0) one colour per mesh
// vertex, linear colour bytes in B G R A order, 0..255 (same range as the lightmaps; checked on
// three regions).
//
// Every other prop (static props without a .vhv, physics, dynamic and door props) is lit by
// the game at runtime from the leaf ambient cube plus nearby light entities. We have only the
// ambient cube, which holds indirect and sky light, so it is scaled by a per-region factor:
// the median ratio between .vhv brightness and ambient brightness over the region's props that
// have both (clamped 1..30; 3 if fewer than 5 such props). An approximation, documented in
// KNOWN_ISSUES.
#pragma once

#include <array>
#include <map>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

#include "bsp.h"
#include "gamefs.h"
#include "mdl.h"
#include "vmf_stats.h"

namespace proplight {

class Lighting {
public:
    Lighting(const bsp::Map& bm, const gamefs::GameFS& fs, const std::optional<vmf::Bounds>& region);

    // Linear RGB per triangle corner: out[m][k] for md.meshes[m].tris[k], for a prop of
    // `classname` at `origin` with rotation `rot` (columns = forward, left, up). `centre` is the
    // prop's world bounds centre (ambient sample point).
    bool vertex_light(const std::string& classname, const std::string& model, const vmf::Vec3& origin, const double rot[3][3],
                      const vmf::Vec3& centre, const mdl::Model& md, std::vector<std::vector<std::array<float, 3>>>& out);

    double ambient_scale() const { return ambient_scale_; }
    size_t calibration_props() const { return calibration_props_; }
    // Scale applied to .vhv colours (see calibrate_baked) and the props it was measured on.
    double baked_scale() const { return baked_scale_; }
    size_t baked_calibration_props() const { return baked_calibration_props_; }
    size_t baked = 0, ambient = 0, unlit = 0;  // props lit each way

private:
    bool vhv(int index, const mdl::Model& md, std::vector<std::vector<std::array<float, 3>>>& out) const;
    void calibrate_baked(const std::optional<vmf::Bounds>& region);
    int static_index(const std::string& model, const vmf::Vec3& origin) const;

    const bsp::Map& bm_;
    const gamefs::GameFS& fs_;
    std::map<std::tuple<std::string, long, long, long>, int> statics_;  // (model, origin rounded) -> index
    double ambient_scale_ = 3.0;
    double baked_scale_ = 1.0;
    size_t baked_calibration_props_ = 0;
    size_t calibration_props_ = 0;
};

// Average of a light cube's six colours (luminance-like mean of RGB).
double cube_mean(const float cube[6][3]);
// Light cube evaluated for a unit normal (Source's ambient cube weighting: squared components).
std::array<float, 3> cube_light(const float cube[6][3], const vmf::Vec3& n);

}  // namespace proplight
