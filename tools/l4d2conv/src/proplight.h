// Lighting for props (task 12c, lightmaps stage 3).
//
// Static props compiled with per-vertex lighting have it in the map's pakfile as
// sp_hdr_N.vhv (N = index in the BSP static prop lump): per mesh (LOD 0) one colour per mesh
// vertex, linear colour bytes in B G R A order, 0..255 (same range as the lightmaps; checked on
// three regions).
//
// Every other prop (static props without a .vhv, physics, dynamic and door props) is lit as the
// engine lights models ([SDK]): the leaf ambient cube (indirect and sky light, in lightmap
// units) plus the compiled world lights (LUMP_WORLDLIGHTS) that the prop's cluster can see,
// with their own falloff, cone and cosine. Lit once at the prop's place (task 24b; before, the
// ambient cube alone was scaled per region, which made door props far too bright).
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

    // v0.50: the light cube a model at p gets ([SDK] the leaf ambient cube with the world lights
    // it sees folded in, each adding to a face by the cosine to the face's axis), linear, with
    // the same neighbour scale as engine-lit props. False when p's leaf has no samples.
    bool light_cube(const vmf::Vec3& p, float cube[6][3]);

    // Scale applied to .vhv colours (see calibrate_baked) and the props it was measured on.
    double baked_scale() const { return baked_scale_; }
    size_t baked_calibration_props() const { return baked_calibration_props_; }
    size_t baked = 0, ambient = 0, unlit = 0;  // props lit each way
    // Check of the engine-style lighting (ambient cube + world lights) against the baked .vhv
    // of static props that have both: median of baked / computed, and over how many props.
    double engine_check_ratio = 0;
    size_t engine_check_props = 0;
    size_t lights_used = 0;  // world lights summed, over all ambient-lit props
    size_t matched_local = 0;  // engine-lit props scaled by their neighbours' ratio (else the map's)

private:
    bool vhv(int index, const mdl::Model& md, std::vector<std::vector<std::array<float, 3>>>& out) const;
    void calibrate_baked(const std::optional<vmf::Bounds>& region);
    int static_index(const std::string& model, const vmf::Vec3& origin) const;
    // Engine-style light for model vertices: the leaf ambient cube plus the world lights the
    // point's cluster can see ([SDK] model lighting: ambient cube + local lights).
    void engine_light(const vmf::Vec3& centre, const std::vector<vmf::Vec3>& pos, const std::vector<vmf::Vec3>& nrm,
                      std::vector<std::array<float, 3>>& out);
    void check_engine_light(const std::optional<vmf::Bounds>& region);
    std::map<int, std::vector<uint8_t>> pvs_;
    struct CheckSample {
        vmf::Vec3 centre;
        double ratio;
    };
    std::vector<CheckSample> check_;
    double match_scale(const vmf::Vec3& centre);

    const bsp::Map& bm_;
    const gamefs::GameFS& fs_;
    std::map<std::tuple<std::string, long, long, long>, int> statics_;  // (model, origin rounded) -> index
    double baked_scale_ = 1.0;
    size_t baked_calibration_props_ = 0;
};

// Average of a light cube's six colours (luminance-like mean of RGB).
double cube_mean(const float cube[6][3]);
// Light cube evaluated for a unit normal (Source's ambient cube weighting: squared components).
std::array<float, 3> cube_light(const float cube[6][3], const vmf::Vec3& n);

}  // namespace proplight
