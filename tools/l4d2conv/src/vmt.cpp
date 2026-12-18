#include "vmt.h"

#include <cmath>
#include <cstdlib>

#include "vmf.h"
#include "vpk.h"

namespace vmt {

namespace {

std::string strip_prefix_suffix(std::string s, const char* prefix, const char* suffix) {
    const std::string p(prefix), x(suffix);
    if (s.rfind(p, 0) == 0) s.erase(0, p.size());
    if (s.size() >= x.size() && s.compare(s.size() - x.size(), x.size(), x) == 0) s.resize(s.size() - x.size());
    return s;
}

}  // namespace

std::string normalize_texture(std::string_view t) {
    return strip_prefix_suffix(vpk::normalize_path(t), "materials/", ".vtf");
}

std::string normalize_material(std::string_view m) {
    return strip_prefix_suffix(vpk::normalize_path(m), "materials/", ".vmt");
}

std::string Material::basetexture() const {
    auto it = params.find("$basetexture");
    return it == params.end() ? std::string() : normalize_texture(it->second);
}

std::string Material::basetexture2() const {
    auto it = params.find("$basetexture2");
    return it == params.end() ? std::string() : normalize_texture(it->second);
}

namespace {
// The block's "Proxies" child, if any, replaces m.proxies.
void read_proxies(const kv::Node& block, Material& m) {
    for (const kv::Node& c : block.children) {
        if (!c.is_block || vmf::to_lower(c.key) != "proxies") continue;
        m.proxies.clear();
        for (const kv::Node& px : c.children) {
            if (!px.is_block) continue;
            Material::Proxy p;
            p.name = vmf::to_lower(px.key);
            for (const kv::Node& k : px.children)
                if (!k.is_block) p.keys.emplace(vmf::to_lower(k.key), std::string(k.value));
            m.proxies.push_back(std::move(p));
        }
    }
}
}  // namespace

bool Material::flag(const std::string& key) const {
    auto it = params.find(key);
    if (it == params.end()) return false;
    return std::atof(it->second.c_str()) != 0.0;
}

bool Material::base_alpha_is_mask() const {
    // [SDK] vertexlitgeneric_dx9_helper.cpp and its pixel shaders: the output alpha is the
    // modulation alpha times the base texture's alpha, except:
    // - the phong ("skin") shader, used when $phong is on and there is a $diffusewarptexture, a
    //   $bumpmap, or $basemapalphaphongmask 1 (WantsSkinShader): not with $selfillum or
    //   $blendtintbybasealpha, and lerp(base alpha, 1, $basemapalphaphongmask) otherwise
    //   (skin_ps20b.fxc);
    // - with a $bumpmap: not with $selfillum or $blendtintbybasealpha
    //   (vertexlit_and_unlit_generic_bump_ps2x.fxc);
    // - otherwise: not with $basealphaenvmapmask, $selfillum or $blendtintbybasealpha
    //   (vertexlit_and_unlit_generic_ps2x.fxc).
    if (shader != "vertexlitgeneric" && shader != "unlitgeneric") return false;
    auto has = [&](const char* k) {
        const auto it = params.find(k);
        return it != params.end() && !it->second.empty();
    };
    const bool vlg = shader == "vertexlitgeneric";  // UnlitGeneric has no phong or bump path
    if (flag("$selfillum") || flag("$blendtintbybasealpha")) return true;
    const bool skin = vlg && flag("$phong") &&
                      (has("$diffusewarptexture") || has("$bumpmap") || std::atoi(params.count("$basemapalphaphongmask") ? params.at("$basemapalphaphongmask").c_str() : "0") == 1);
    if (skin) return flag("$basemapalphaphongmask");
    if (vlg && has("$bumpmap")) return false;
    return flag("$basealphaenvmapmask");
}

float Material::proxy_alpha(int team) const {
    const float kUnknown = std::nanf("");
    std::map<std::string, float> vars;
    auto value = [&](const std::string& k) -> float {
        const auto v = vars.find(k);
        if (v != vars.end()) return v->second;
        const auto p = params.find(k);
        if (p != params.end()) {
            char* end = nullptr;
            const float f = std::strtof(p->second.c_str(), &end);
            return end && end != p->second.c_str() ? f : kUnknown;
        }
        if (k == "$alpha") return 1.f;  // [SDK] the default
        return k.find('[') == std::string::npos ? 0.f : kUnknown;  // [SDK] an undefined variable reads 0
    };
    for (const Proxy& px : proxies) {
        auto key = [&](const char* k) {
            const auto it = px.keys.find(k);
            return it == px.keys.end() ? std::string() : vmf::to_lower(it->second);
        };
        const std::string result = key("resultvar");
        if (result.empty()) continue;  // e.g. TextureScroll writes its own variable
        float r = kUnknown;
        const float a = value(key("srcvar1")), b = value(key("srcvar2"));
        if (px.name == "playerteam") {
            r = std::atoi(key("team").c_str()) == team ? 1.f : 0.f;
        } else if (px.name == "subtract") {
            r = a - b;
        } else if (px.name == "add") {
            r = a + b;
        } else if (px.name == "multiply") {
            r = (a == 0.f || b == 0.f) ? 0.f : a * b;  // zero times anything finite
        } else if (px.name == "equals") {
            r = a;
        }
        vars[result] = r;
    }
    return value("$alpha");
}

bool Material::hidden_from(int team) const {
    if (flag("$no_draw")) return true;
    return proxy_alpha(team) == 0.f;
}

Material Loader::from_text(const std::string& name, const std::string& text, int depth) const {
    Material m;
    m.name = name;
    kv::Document doc;
    try {
        doc = kv::parse(text);
    } catch (const std::exception& e) {
        m.warnings.push_back(std::string("parse error: ") + e.what());
        return m;
    }
    const kv::Node* root = nullptr;
    for (const kv::Node& c : doc.root.children)
        if (c.is_block) { root = &c; break; }
    if (!root) {
        m.warnings.push_back("no shader block");
        return m;
    }
    m.found = true;
    m.shader = vmf::to_lower(root->key);

    if (m.shader == "patch") {
        const std::string inc(root->get("include"));
        if (inc.empty()) {
            m.warnings.push_back("patch without include");
            return m;
        }
        if (depth >= 4 || !fs) {
            m.warnings.push_back("patch include not followed: " + inc);
            return m;
        }
        Material base = load(normalize_material(inc), depth + 1);
        if (!base.found) {
            m.warnings.push_back("patch include missing: " + inc);
            m.found = false;
            return m;
        }
        m.shader = base.shader;
        m.params = base.params;
        m.proxies = base.proxies;
        for (auto& w : base.warnings) m.warnings.push_back(w);
        for (const char* blk : {"insert", "replace"}) {
            if (const kv::Node* b = root->find(blk)) {
                for (const kv::Node& c : b->children)
                    if (!c.is_block) m.params[vmf::to_lower(c.key)] = std::string(c.value);
                read_proxies(*b, m);  // a patch's own Proxies block replaces the base's
            }
        }
        return m;
    }
    for (const kv::Node& c : root->children)
        if (!c.is_block) m.params.emplace(vmf::to_lower(c.key), std::string(c.value));  // first wins
    read_proxies(*root, m);
    return m;
}

Material Loader::load(const std::string& material_name, int depth) const {
    const std::string name = normalize_material(material_name);
    Material m;
    m.name = name;
    if (!fs) { m.warnings.push_back("no filesystem"); return m; }
    std::vector<uint8_t> bytes;
    std::string source;
    if (!fs->read("materials/" + name + ".vmt", bytes, &source)) return m;  // not found
    std::string text(bytes.begin(), bytes.end());
    Material r = from_text(name, text, depth);
    r.source = source;
    return r;
}

}  // namespace vmt
