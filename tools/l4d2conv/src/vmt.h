// VMT (Valve material) resolution: reads "materials/<name>.vmt" through a GameFS, follows
// "patch" materials (include + insert/replace), and extracts the parameters the viewer
// needs. Shader-specific semantics beyond that are not interpreted.
#pragma once

#include <map>
#include <string>
#include <vector>

#include "gamefs.h"
#include "kv.h"

namespace vmt {

// "Metal\DrTrimC.vtf" / "materials/metal/drtrimc" -> "metal/drtrimc"
std::string normalize_texture(std::string_view t);
// "TOOLS/ToolsNodraw" -> "tools/toolsnodraw"
std::string normalize_material(std::string_view m);

struct Material {
    std::string name;                         // normalized material name
    bool found = false;
    std::string source;                       // where the (top-level) VMT came from
    std::string shader;                       // lower-cased, e.g. "lightmappedgeneric"
    std::map<std::string, std::string> params;  // lower-cased "$key" -> raw value (top-level only)
    // 0.55.13: the "Proxies" block, in order: each proxy's lower-cased name and keys.
    struct Proxy {
        std::string name;
        std::map<std::string, std::string> keys;
    };
    std::vector<Proxy> proxies;
    std::vector<std::string> warnings;

    std::string basetexture() const;   // normalized, or empty
    std::string basetexture2() const;  // WorldVertexTransition second layer
    bool flag(const std::string& key) const;  // "$translucent" etc.: non-zero number
    bool translucent() const { return flag("$translucent") || flag("$additive"); }
    bool alphatest() const { return flag("$alphatest"); }
    // 0.55.13: [SDK] whether VertexLitGeneric/UnlitGeneric leave the base texture's alpha out of
    // the output alpha (it is a mask: envmap, self-illumination, tint blend or phong).
    bool base_alpha_is_mask() const;
    // 0.55.13: $alpha after the proxies run for a local player on `team`, when it depends on
    // nothing else (NaN when it does). Evaluated: PlayerTeam ([Bin] client 0x10293270: 1 when
    // the local player's team is `team`, else 0) and the SDK's Add, Subtract, Multiply, Equals.
    float proxy_alpha(int team) const;
    // 0.55.13: never seen by a local player on `team`: $no_draw ([SDK] MATERIAL_VAR_NO_DRAW), or
    // proxies that make $alpha 0 (the infected-only climb and wrong-way materials for survivors).
    bool hidden_from(int team) const;
};

// Parses VMT text. `include_loader` is used for patch materials (may be null).
// Exposed separately from load() so it can be tested without a game install.
struct Loader {
    const gamefs::GameFS* fs = nullptr;
    Material load(const std::string& material_name, int depth = 0) const;
    Material from_text(const std::string& name, const std::string& text, int depth = 0) const;
};

}  // namespace vmt
