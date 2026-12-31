// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "mdl.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "vmt.h"

namespace mdl {

namespace {

// Bounds-checked little-endian reader over one file.
struct Buf {
    const std::vector<uint8_t>& b;
    bool ok = true;
    template <class T>
    T get(size_t off) {
        T v{};
        if (off > b.size() || b.size() - off < sizeof(T)) {
            ok = false;
            return v;
        }
        std::memcpy(&v, b.data() + off, sizeof(T));
        return v;
    }
    int32_t i32(size_t off) { return get<int32_t>(off); }
    uint16_t u16(size_t off) { return get<uint16_t>(off); }
    float f32(size_t off) { return get<float>(off); }
    Vec3 vec(size_t off) { return {f32(off), f32(off + 4), f32(off + 8)}; }
    std::string str(size_t off) {
        if (off >= b.size()) {
            ok = false;
            return {};
        }
        const char* s = reinterpret_cast<const char*>(b.data() + off);
        const size_t n = strnlen(s, b.size() - off);
        if (n == b.size() - off) {
            ok = false;
            return {};
        }
        return std::string(s, n);
    }
};

// Offsets are signed and relative to a structure; reject anything outside the file.
bool rel(size_t base, int32_t off, size_t size, size_t* out) {
    const long long p = static_cast<long long>(base) + off;
    if (p < 0 || static_cast<unsigned long long>(p) > size) return false;
    *out = static_cast<size_t>(p);
    return true;
}

// studiohdr_t field offsets (studio.h).
constexpr size_t kHdrVersion = 4, kHdrName = 12, kHdrHullMin = 104, kHdrHullMax = 116, kHdrViewMin = 128,
                 kHdrViewMax = 140, kHdrFlags = 152, kHdrNumTextures = 204, kHdrTextureIndex = 208,
                 kHdrNumCd = 212, kHdrCdIndex = 216, kHdrNumSkinRef = 220, kHdrNumSkinFam = 224, kHdrSkinIndex = 228,
                 kHdrNumBodyParts = 232, kHdrBodyPartIndex = 236, kHdrNumBones = 156, kHdrBoneIndex = 160;
constexpr size_t kBoneSize = 216;
constexpr size_t kTextureSize = 64, kBodyPartSize = 16, kModelSize = 148, kMeshSize = 116;
constexpr size_t kVvdVertexSize = 48;  // mstudiovertex_t

// VTX (optimize.h, packed). Strip groups and strips grew two ints (topology) in later
// versions of the format; the size is detected per file.
constexpr size_t kVtxBodyPart = 8, kVtxModel = 8, kVtxLod = 12, kVtxMesh = 9, kVtxVertex = 9;

struct VtxLayout {
    size_t strip_group = 25, strip = 27;
};

// Checks every strip group of the file under one layout guess.
bool vtx_layout_fits(Buf& x, size_t body_off, int nbody, const VtxLayout& L) {
    const size_t size = x.b.size();
    for (int bp = 0; bp < nbody; ++bp) {
        const size_t b = body_off + static_cast<size_t>(bp) * kVtxBodyPart;
        const int nmodels = x.i32(b);
        size_t moff = 0;
        if (!x.ok || nmodels < 0 || nmodels > 256 || !rel(b, x.i32(b + 4), size, &moff)) return false;
        for (int mi = 0; mi < nmodels; ++mi) {
            const size_t mo = moff + static_cast<size_t>(mi) * kVtxModel;
            const int nlods = x.i32(mo);
            size_t loff = 0;
            if (!x.ok || nlods < 0 || nlods > 8 || !rel(mo, x.i32(mo + 4), size, &loff)) return false;
            for (int li = 0; li < nlods; ++li) {  // every level of detail
            const size_t lh = loff + static_cast<size_t>(li) * kVtxLod;
            const int nmeshes = x.i32(lh);
            size_t meoff = 0;
            if (!x.ok || nmeshes < 0 || nmeshes > 4096 || !rel(lh, x.i32(lh + 4), size, &meoff)) return false;
            for (int me = 0; me < nmeshes; ++me) {
                const size_t mh = meoff + static_cast<size_t>(me) * kVtxMesh;
                const int ngroups = x.i32(mh);
                size_t goff = 0;
                if (!x.ok || ngroups < 0 || ngroups > 64 || !rel(mh, x.i32(mh + 4), size, &goff)) return false;
                for (int g = 0; g < ngroups; ++g) {
                    const size_t gh = goff + static_cast<size_t>(g) * L.strip_group;
                    const int nverts = x.i32(gh), nidx = x.i32(gh + 8), nstrips = x.i32(gh + 16);
                    size_t vo = 0, io = 0, so = 0;
                    if (!x.ok || nverts < 0 || nidx < 0 || nstrips < 0 || nstrips > 4096) return false;
                    if (!rel(gh, x.i32(gh + 4), size, &vo) || !rel(gh, x.i32(gh + 12), size, &io) ||
                        !rel(gh, x.i32(gh + 20), size, &so))
                        return false;
                    if (vo + static_cast<size_t>(nverts) * kVtxVertex > size || io + static_cast<size_t>(nidx) * 2 > size ||
                        so + static_cast<size_t>(nstrips) * L.strip > size)
                        return false;
                    for (int s = 0; s < nstrips; ++s) {
                        const size_t sh = so + static_cast<size_t>(s) * L.strip;
                        const int sn = x.i32(sh), si = x.i32(sh + 4);
                        if (!x.ok || sn < 0 || si < 0 || static_cast<long long>(si) + sn > nidx) return false;
                    }
                }
            }
            }
        }
    }
    return x.ok;
}

}  // namespace

size_t Model::triangle_count() const {
    size_t n = 0;
    for (const Mesh& m : meshes) n += m.tris.size() / 3;
    return n;
}

int Model::texture_for(int skin, int ref) const {
    if (skins.empty()) return ref;
    const std::vector<int16_t>& fam = skins[skin >= 0 && static_cast<size_t>(skin) < skins.size() ? skin : 0];
    return ref >= 0 && static_cast<size_t>(ref) < fam.size() ? fam[static_cast<size_t>(ref)] : 0;
}

bool parse_bones(const std::vector<uint8_t>& mdl_bytes, std::vector<Bone>* out, std::string* err) {
    auto fail = [&](const char* why) {
        if (err) *err = why;
        return false;
    };
    out->clear();
    Buf h{mdl_bytes};
    if (mdl_bytes.size() < 408 || std::memcmp(mdl_bytes.data(), "IDST", 4) != 0) return fail("not an IDST model");
    // Skeleton (mstudiobone_t, 216 bytes).
    const int nbones = h.i32(kHdrNumBones);
    if (nbones < 0 || nbones > 256) return fail("bad bone count");
    for (int i = 0; i < nbones; ++i) {
        const size_t o = static_cast<size_t>(h.i32(kHdrBoneIndex)) + static_cast<size_t>(i) * kBoneSize;
        Bone bn;
        size_t s;
        if (!rel(o, h.i32(o), mdl_bytes.size(), &s)) return fail("bone name out of range");
        bn.name = h.str(s);
        bn.parent = h.i32(o + 4);
        if (bn.parent < -1 || bn.parent >= i) return fail("bad bone parent");
        bn.pos = h.vec(o + 32);
        for (int k = 0; k < 4; ++k) bn.quat[k] = h.f32(o + 44 + static_cast<size_t>(k) * 4);
        bn.rot = h.vec(o + 60);
        bn.pos_scale = h.vec(o + 72);
        bn.rot_scale = h.vec(o + 84);
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 4; ++c) bn.pose_to_bone[r][c] = h.f32(o + 96 + static_cast<size_t>(r * 4 + c) * 4);
        bn.flags = static_cast<uint32_t>(h.i32(o + 160));
        bn.proc_type = h.i32(o + 164);
        size_t jo = 0;  // v1.1.0 [SDK] studio.h: STUDIO_PROC_JIGGLE 5, on a bone that is BONE_ALWAYS_PROCEDURAL (4)
        if (bn.proc_type == 5 && (bn.flags & 4u) && rel(o, h.i32(o + 168), mdl_bytes.size(), &jo) && jo + 120 <= mdl_bytes.size())
            for (size_t k = 0; k < 30; ++k) bn.jiggle.push_back(static_cast<uint32_t>(h.i32(jo + k * 4)));
        out->push_back(std::move(bn));
    }
    if (!h.ok) return fail("bone data out of range");
    return true;
}

bool parse(const std::vector<uint8_t>& mdl_bytes, const std::vector<uint8_t>& vvd_bytes, const std::vector<uint8_t>& vtx_bytes,
           Model* out, std::string* err, int want_lod, const std::vector<int>* body) {
    auto fail = [&](const char* why) {
        if (err) *err = why;
        return false;
    };
    *out = Model();
    Buf h{mdl_bytes};
    if (mdl_bytes.size() < 408 || std::memcmp(mdl_bytes.data(), "IDST", 4) != 0) return fail("not an IDST model");
    out->version = h.i32(kHdrVersion);
    if (out->version < 44 || out->version > 49) return fail("unsupported MDL version");
    {
        char name[65] = {};
        std::memcpy(name, mdl_bytes.data() + kHdrName, 64);
        out->name = name;
    }
    out->illum = h.vec(kHdrHullMin - 12);
    out->hull_min = h.vec(kHdrHullMin);
    out->hull_max = h.vec(kHdrHullMax);
    out->view_min = h.vec(kHdrViewMin);
    out->view_max = h.vec(kHdrViewMax);
    out->flags = static_cast<uint32_t>(h.i32(kHdrFlags));

    // Textures and search directories.
    const int ntex = h.i32(kHdrNumTextures), ncd = h.i32(kHdrNumCd);
    if (ntex < 0 || ntex > 1024 || ncd < 0 || ncd > 256) return fail("bad texture counts");
    for (int i = 0; i < ntex; ++i) {
        const size_t t = static_cast<size_t>(h.i32(kHdrTextureIndex)) + static_cast<size_t>(i) * kTextureSize;
        size_t s;
        if (!rel(t, h.i32(t), mdl_bytes.size(), &s)) return fail("texture name out of range");
        out->textures.push_back(h.str(s));
    }
    for (int i = 0; i < ncd; ++i) {
        const int off = h.i32(static_cast<size_t>(h.i32(kHdrCdIndex)) + static_cast<size_t>(i) * 4);
        if (off < 0) return fail("cdtexture out of range");
        out->cdtextures.push_back(h.str(static_cast<size_t>(off)));
    }
    const int nref = h.i32(kHdrNumSkinRef), nfam = h.i32(kHdrNumSkinFam);
    if (nref < 0 || nref > 1024 || nfam < 0 || nfam > 4096) return fail("bad skin table");
    for (int f = 0; f < nfam; ++f) {
        std::vector<int16_t> fam;
        for (int r = 0; r < nref; ++r)
            fam.push_back(static_cast<int16_t>(h.u16(static_cast<size_t>(h.i32(kHdrSkinIndex)) + (static_cast<size_t>(f) * nref + r) * 2)));
        out->skins.push_back(std::move(fam));
    }
    if (!h.ok) return fail("MDL header data out of range");

    if (!parse_bones(mdl_bytes, &out->bones, err)) return false;

    // VVD: LOD0 vertex list (fixups applied). Every level of detail draws from this list: the
    // VTX index data of LOD n refers to the same mesh vertices (fixups only matter when an
    // engine trims vertex memory for a higher root LOD).
    Buf d{vvd_bytes};
    if (vvd_bytes.size() < 64 || std::memcmp(vvd_bytes.data(), "IDSV", 4) != 0) return fail("not an IDSV vertex file");
    if (d.i32(4) != 4) return fail("unsupported VVD version");
    const int lod0_verts = d.i32(16), nfix = d.i32(48), fix_start = d.i32(52), vdata = d.i32(56);
    if (lod0_verts < 0 || nfix < 0 || nfix > 65536 || vdata < 0) return fail("bad VVD header");
    // (each vertex read below is bounds-checked individually)
    std::vector<int> lod0;  // LOD0 vertex -> raw vertex index
    if (nfix == 0) {
        for (int i = 0; i < lod0_verts; ++i) lod0.push_back(i);
    } else {
        for (int i = 0; i < nfix; ++i) {
            const size_t fx = static_cast<size_t>(fix_start) + static_cast<size_t>(i) * 12;
            const int lod = d.i32(fx), src = d.i32(fx + 4), n = d.i32(fx + 8);
            if (!d.ok || src < 0 || n < 0) return fail("bad VVD fixup");
            if (lod >= 0)  // fixups with lod >= 0 belong to LOD0
                for (int k = 0; k < n; ++k) lod0.push_back(src + k);
        }
    }
    auto vvd_vertex = [&](int raw, Vertex* v) {
        const size_t o = static_cast<size_t>(vdata) + static_cast<size_t>(raw) * kVvdVertexSize;
        v->pos = d.vec(o + 16);
        v->normal = d.vec(o + 28);
        v->u = d.f32(o + 40);
        v->v = d.f32(o + 44);
        for (int k = 0; k < 3; ++k) {
            v->weight[k] = d.f32(o + static_cast<size_t>(k) * 4);
            v->bone[k] = d.get<uint8_t>(o + 12 + static_cast<size_t>(k));
        }
        v->bones = d.get<uint8_t>(o + 15);
        if (v->bones < 1 || v->bones > 3) v->bones = 1;
        return d.ok;
    };

    // VTX: detect the strip layout, then walk LOD0 of each body part's first sub-model.
    Buf x{vtx_bytes};
    if (vtx_bytes.size() < 36 || x.i32(0) != 7) return fail("unsupported VTX version");
    const int nbody_vtx = x.i32(28);
    size_t vtx_body;
    if (nbody_vtx < 0 || !rel(0, x.i32(32), vtx_bytes.size(), &vtx_body)) return fail("bad VTX body parts");
    VtxLayout layout;
    bool fits = false;
    for (const VtxLayout& L : {VtxLayout{25, 27}, VtxLayout{33, 35}}) {
        Buf probe{vtx_bytes};
        if (vtx_layout_fits(probe, vtx_body, nbody_vtx, L)) {
            layout = L;
            fits = true;
            break;
        }
    }
    if (!fits) return fail("VTX strip layout not recognised");

    const int nbody = h.i32(kHdrNumBodyParts);
    const size_t body_index = static_cast<size_t>(h.i32(kHdrBodyPartIndex));
    if (nbody < 0 || nbody != nbody_vtx) return fail("MDL/VTX body part count mismatch");
    std::vector<int> remap(lod0.size(), -1);  // LOD0 vertex -> out->verts index
    int mesh_ordinal_base = 0;
    for (int bp = 0; bp < nbody; ++bp) {
        const size_t b = body_index + static_cast<size_t>(bp) * kBodyPartSize;
        const int nmodels = h.i32(b + 4);
        size_t models;
        Model::BodyPart part;
        {
            size_t s;
            if (rel(b, h.i32(b), mdl_bytes.size(), &s)) part.name = h.str(s);
        }
        if (!h.ok || nmodels <= 0 || !rel(b, h.i32(b + 12), mdl_bytes.size(), &models)) {
            out->body_parts.push_back(part);
            continue;
        }
        for (int k = 0; k < nmodels && k < 64; ++k) {
            char nm[65] = {};
            const size_t mo = models + static_cast<size_t>(k) * kModelSize;
            if (mo + 64 <= mdl_bytes.size()) std::memcpy(nm, mdl_bytes.data() + mo, 64);
            part.submodels.push_back(nm);
        }
        out->body_parts.push_back(part);
        int want_sub = body && static_cast<size_t>(bp) < body->size() ? (*body)[static_cast<size_t>(bp)] : 0;
        // v0.50.2: -1 takes every sub-model, each mesh tagged with its part and sub-model (a
        // common infected picks one per part when it spawns).
        const bool every = want_sub == -1;
        if (want_sub < 0 || want_sub >= nmodels) want_sub = 0;
        for (int sub = every ? 0 : want_sub; sub < (every ? nmodels : want_sub + 1); ++sub) {
        const size_t m = models + static_cast<size_t>(sub) * kModelSize;  // the chosen sub-model
        const int nmeshes = h.i32(m + 72), model_vert_bytes = h.i32(m + 84);
        size_t meshes;
        if (!h.ok || nmeshes < 0 || model_vert_bytes < 0 || !rel(m, h.i32(m + 76), mdl_bytes.size(), &meshes))
            return fail("bad MDL sub-model");
        const int model_first = model_vert_bytes / static_cast<int>(kVvdVertexSize);
        // Eyeballs (mstudiomodel numeyeballs at 100, index at 104; mstudioeyeball_t 172 bytes).
        const int eye_base = static_cast<int>(out->eyeballs.size());
        {
            const int neyes = h.i32(m + 100);
            size_t eyes = 0;
            if (h.ok && neyes > 0 && neyes < 16 && rel(m, h.i32(m + 104), mdl_bytes.size(), &eyes) && eyes + static_cast<size_t>(neyes) * 172 <= mdl_bytes.size())
                for (int e = 0; e < neyes; ++e) {
                    const size_t eo = eyes + static_cast<size_t>(e) * 172;
                    Eyeball eb;
                    eb.bone = h.i32(eo + 4);
                    eb.org = {h.f32(eo + 8), h.f32(eo + 12), h.f32(eo + 16)};
                    eb.zoffset = h.f32(eo + 20);
                    eb.radius = h.f32(eo + 24);
                    eb.up = {h.f32(eo + 28), h.f32(eo + 32), h.f32(eo + 36)};
                    eb.forward = {h.f32(eo + 40), h.f32(eo + 44), h.f32(eo + 48)};
                    eb.iris_scale = h.f32(eo + 60);
                    out->eyeballs.push_back(eb);
                }
        }

        // Matching VTX nodes.
        const size_t vb = vtx_body + static_cast<size_t>(bp) * kVtxBodyPart;
        size_t vmods = 0, vlods = 0, vmeshes = 0;
        rel(vb, x.i32(vb + 4), vtx_bytes.size(), &vmods);
        if (sub >= x.i32(vb)) return fail("MDL/VTX sub-model count mismatch");
        vmods += static_cast<size_t>(sub) * kVtxModel;
        if (x.i32(vmods) <= 0) continue;  // no LODs for this sub-model
        const int nlods = x.i32(vmods);
        rel(vmods, x.i32(vmods + 4), vtx_bytes.size(), &vlods);
        const int lod = std::max(0, std::min(want_lod, nlods - 1));
        if (bp == 0 && out->lod_switch.empty()) {
            out->lod_count = nlods;
            out->lod = lod;
            for (int li = 0; li < nlods; ++li) out->lod_switch.push_back(x.f32(vlods + static_cast<size_t>(li) * kVtxLod + 8));
        }
        vlods += static_cast<size_t>(lod) * kVtxLod;
        const int vtx_nmeshes = x.i32(vlods);
        rel(vlods, x.i32(vlods + 4), vtx_bytes.size(), &vmeshes);
        if (vtx_nmeshes != nmeshes) return fail("MDL/VTX mesh count mismatch");

        for (int me = 0; me < nmeshes; ++me) {
            const size_t mm = meshes + static_cast<size_t>(me) * kMeshSize;
            Mesh mesh;
            mesh.material = h.i32(mm);
            if (h.i32(mm + 24) == 1) {  // materialtype 1: an eyeball, materialparam its index
                const int e = eye_base + h.i32(mm + 28);
                if (e >= eye_base && e < static_cast<int>(out->eyeballs.size())) mesh.eyeball = e;
            }
            const int ordinal = mesh_ordinal_base + me;
            if (static_cast<int>(out->mesh_vertex_counts.size()) <= ordinal) out->mesh_vertex_counts.resize(static_cast<size_t>(ordinal) + 1, 0);
            out->mesh_vertex_counts[static_cast<size_t>(ordinal)] = h.i32(mm + 8);
            const int mesh_vert_off = h.i32(mm + 12);
            const size_t mh = vmeshes + static_cast<size_t>(me) * kVtxMesh;
            const int ngroups = x.i32(mh);
            size_t goff = 0;
            rel(mh, x.i32(mh + 4), vtx_bytes.size(), &goff);
            uint32_t group_base = 0;  // hardware vertex index of this strip group's first vertex
            for (int g = 0; g < ngroups; ++g) {
                const size_t gh = goff + static_cast<size_t>(g) * layout.strip_group;
                const int nidx = x.i32(gh + 8), nstrips = x.i32(gh + 16);
                const uint32_t group_verts = static_cast<uint32_t>(std::max(0, x.i32(gh)));
                size_t vo = 0, io = 0, so = 0;
                rel(gh, x.i32(gh + 4), vtx_bytes.size(), &vo);
                rel(gh, x.i32(gh + 12), vtx_bytes.size(), &io);
                rel(gh, x.i32(gh + 20), vtx_bytes.size(), &so);
                uint32_t hw[3] = {0, 0, 0};
                auto out_vertex = [&](int group_index, uint32_t* oi, uint32_t* hwi) {
                    const uint16_t vtx_vert = x.u16(io + static_cast<size_t>(group_index) * 2);
                    *hwi = group_base + vtx_vert;
                    const uint16_t orig = x.u16(vo + static_cast<size_t>(vtx_vert) * kVtxVertex + 4);
                    const long long l0 = static_cast<long long>(model_first) + mesh_vert_off + orig;
                    if (!x.ok || l0 < 0 || static_cast<size_t>(l0) >= lod0.size()) return false;
                    int& r = remap[static_cast<size_t>(l0)];
                    if (r < 0) {
                        Vertex v;
                        if (!vvd_vertex(lod0[static_cast<size_t>(l0)], &v)) return false;
                        v.mesh_ordinal = ordinal;
                        v.mesh_vertex = orig;
                        v.lod0_index = static_cast<int>(l0);
                        v.raw_index = lod0[static_cast<size_t>(l0)];
                        r = static_cast<int>(out->verts.size());
                        out->verts.push_back(v);
                    }
                    *oi = static_cast<uint32_t>(r);
                    return true;
                };
                for (int s = 0; s < nstrips; ++s) {
                    const size_t sh = so + static_cast<size_t>(s) * layout.strip;
                    const int sn = x.i32(sh), si = x.i32(sh + 4);
                    const uint8_t flags = x.get<uint8_t>(sh + 18);
                    if (sn < 0 || si < 0 || si + sn > nidx) return fail("bad VTX strip");
                    if (flags & 2) {  // triangle strip
                        for (int k = 0; k + 2 < sn; ++k) {
                            uint32_t a, bb, c;
                            if (!out_vertex(si + k, &a, &hw[0]) || !out_vertex(si + k + 1, &bb, &hw[1]) || !out_vertex(si + k + 2, &c, &hw[2]))
                                return fail("VTX index out of range");
                            if (a == bb || bb == c || a == c) continue;
                            // Strips alternate winding; Source front faces are clockwise.
                            if (k & 1) { mesh.tris.insert(mesh.tris.end(), {a, bb, c}); mesh.tri_hw.insert(mesh.tri_hw.end(), {hw[0], hw[1], hw[2]}); }
                            else { mesh.tris.insert(mesh.tris.end(), {a, c, bb}); mesh.tri_hw.insert(mesh.tri_hw.end(), {hw[0], hw[2], hw[1]}); }
                        }
                    } else {  // triangle list
                        for (int k = 0; k + 2 < sn; k += 3) {
                            uint32_t a, bb, c;
                            if (!out_vertex(si + k, &a, &hw[0]) || !out_vertex(si + k + 1, &bb, &hw[1]) || !out_vertex(si + k + 2, &c, &hw[2]))
                                return fail("VTX index out of range");
                            mesh.tris.insert(mesh.tris.end(), {a, c, bb});  // clockwise -> CCW
                            mesh.tri_hw.insert(mesh.tri_hw.end(), {hw[0], hw[2], hw[1]});
                        }
                    }
                }
                group_base += group_verts;
            }
            mesh.ordinal = ordinal;
            if (every && nmodels > 1) {
                mesh.body_part = bp;
                mesh.submodel = sub;
            }
            if (!mesh.tris.empty()) out->meshes.push_back(std::move(mesh));
        }
        mesh_ordinal_base += nmeshes;
        }  // sub-models
    }
    if (!h.ok || !x.ok || !d.ok) return fail("model data out of range");
    return true;
}

bool load(const gamefs::GameFS& fs, const std::string& mdl_path, Model* out, std::string* err, int lod, const std::vector<int>* body) {
    std::string p = mdl_path;
    std::transform(p.begin(), p.end(), p.begin(), [](unsigned char c) { return static_cast<char>(c == '\\' ? '/' : std::tolower(c)); });
    if (p.size() < 4 || p.compare(p.size() - 4, 4, ".mdl") != 0) {
        if (err) *err = "not a .mdl path";
        return false;
    }
    const std::string base = p.substr(0, p.size() - 4);
    std::vector<uint8_t> a, b, c;
    if (!fs.read(p, a)) { if (err) *err = "missing " + p; return false; }
    if (!fs.read(base + ".vvd", b)) { if (err) *err = "missing " + base + ".vvd"; return false; }
    if (!fs.read(base + ".dx90.vtx", c)) { if (err) *err = "missing " + base + ".dx90.vtx"; return false; }
    return parse(a, b, c, out, err, lod, body);
}

std::string resolve_material(const gamefs::GameFS& fs, const Model& m, int tex) {
    if (tex < 0 || static_cast<size_t>(tex) >= m.textures.size()) return {};
    const std::string& name = m.textures[static_cast<size_t>(tex)];
    std::vector<std::string> dirs = m.cdtextures;
    if (dirs.empty()) dirs.push_back("");
    for (const std::string& dir : dirs) {
        std::string d = dir;
        if (!d.empty() && d.back() != '/' && d.back() != '\\') d += '/';
        const std::string cand = vmt::normalize_material(d + name);
        if (fs.exists("materials/" + cand + ".vmt")) return cand;
    }
    return {};
}

int eyeball_uvs(Model* m) {
    auto sub = [](const Vec3& a, const Vec3& b) { return Vec3{a.x - b.x, a.y - b.y, a.z - b.z}; };
    auto dot = [](const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; };
    auto cross = [](const Vec3& a, const Vec3& b) { return Vec3{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; };
    auto unit = [&](Vec3 a) {
        const double l = std::sqrt(dot(a, a));
        return l > 1e-9 ? Vec3{a.x / l, a.y / l, a.z / l} : a;
    };
    struct Planes {
        Vec3 org, right, up;
        double scale = 0;
    };
    std::vector<Planes> planes;
    for (const Eyeball& e : m->eyeballs) {
        // Bone space -> model space: the inverse of the bone's pose_to_bone (rotation | shift).
        double r[3][3] = {}, t[3] = {};
        if (e.bone >= 0 && static_cast<size_t>(e.bone) < m->bones.size()) {
            const Bone& b = m->bones[static_cast<size_t>(e.bone)];
            for (int i = 0; i < 3; ++i) {
                for (int j = 0; j < 3; ++j) r[i][j] = b.pose_to_bone[j][i];
                t[i] = -(r[i][0] * b.pose_to_bone[0][3] + r[i][1] * b.pose_to_bone[1][3] + r[i][2] * b.pose_to_bone[2][3]);
            }
        } else {
            r[0][0] = r[1][1] = r[2][2] = 1;
        }
        auto rot = [&](const Vec3& v) { return Vec3{r[0][0] * v.x + r[0][1] * v.y + r[0][2] * v.z, r[1][0] * v.x + r[1][1] * v.y + r[1][2] * v.z, r[2][0] * v.x + r[2][1] * v.y + r[2][2] * v.z}; };
        Planes p;
        const Vec3 o = rot(e.org);
        p.org = {o.x + t[0], o.y + t[1], o.z + t[2]};
        Vec3 fwd = unit(rot(e.forward));
        const Vec3 up0 = unit(rot(e.up));
        Vec3 right = unit(cross(fwd, up0));
        fwd = unit(Vec3{fwd.x + right.x * e.zoffset, fwd.y + right.y * e.zoffset, fwd.z + right.z * e.zoffset});
        p.right = unit(cross(fwd, up0));
        p.up = unit(cross(p.right, fwd));
        p.scale = e.iris_scale * 0.5;
        planes.push_back(p);
    }
    std::vector<int> eye_of_ordinal;
    for (const Mesh& me : m->meshes) {
        if (me.ordinal < 0) continue;
        if (eye_of_ordinal.size() <= static_cast<size_t>(me.ordinal)) eye_of_ordinal.resize(static_cast<size_t>(me.ordinal) + 1, -1);
        eye_of_ordinal[static_cast<size_t>(me.ordinal)] = me.eyeball;
    }
    int n = 0;
    for (Vertex& v : m->verts) {
        if (v.mesh_ordinal < 0 || static_cast<size_t>(v.mesh_ordinal) >= eye_of_ordinal.size()) continue;
        const int e = eye_of_ordinal[static_cast<size_t>(v.mesh_ordinal)];
        if (e < 0 || static_cast<size_t>(e) >= planes.size()) continue;
        const Planes& p = planes[static_cast<size_t>(e)];
        const Vec3 d = sub(v.pos, p.org);
        // [Ours] held within the texture: its edge is the white of the eye, and our textures
        // repeat (a few stray vertices, e.g. six of Zoey's left-eye mesh at her right eye, would
        // otherwise show the iris again).
        v.u = static_cast<float>(std::clamp(0.5 + dot(d, p.right) * p.scale, 0.0, 1.0));
        v.v = static_cast<float>(std::clamp(0.5 - dot(d, p.up) * p.scale, 0.0, 1.0));  // texture rows run downward
        ++n;
    }
    return n;
}

}  // namespace mdl
