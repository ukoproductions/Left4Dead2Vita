#include "vmt.h"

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

bool Material::flag(const std::string& key) const {
    auto it = params.find(key);
    if (it == params.end()) return false;
    return std::atof(it->second.c_str()) != 0.0;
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
        for (auto& w : base.warnings) m.warnings.push_back(w);
        for (const char* blk : {"insert", "replace"}) {
            if (const kv::Node* b = root->find(blk))
                for (const kv::Node& c : b->children)
                    if (!c.is_block) m.params[vmf::to_lower(c.key)] = std::string(c.value);
        }
        return m;
    }
    for (const kv::Node& c : root->children)
        if (!c.is_block) m.params.emplace(vmf::to_lower(c.key), std::string(c.value));  // first wins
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
