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
    std::vector<std::string> warnings;

    std::string basetexture() const;   // normalized, or empty
    std::string basetexture2() const;  // WorldVertexTransition second layer
    bool flag(const std::string& key) const;  // "$translucent" etc.: non-zero number
    bool translucent() const { return flag("$translucent") || flag("$additive"); }
    bool alphatest() const { return flag("$alphatest"); }
};

// Parses VMT text. `include_loader` is used for patch materials (may be null).
// Exposed separately from load() so it can be tested without a game install.
struct Loader {
    const gamefs::GameFS* fs = nullptr;
    Material load(const std::string& material_name, int depth = 0) const;
    Material from_text(const std::string& name, const std::string& text, int depth = 0) const;
};

}  // namespace vmt
