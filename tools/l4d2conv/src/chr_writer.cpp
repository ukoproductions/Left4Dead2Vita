// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "chr_writer.h"

#include "vertex_cache.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <map>

#include "kv.h"
#include "vchr_format.h"
#include "vchr_reader.h"
#include "vmap_format.h"

namespace chrw {

using namespace vchrfmt;

namespace {

struct Strings {
    std::vector<char> data{'\0'};  // offset 0 = ""
    std::map<std::string, uint32_t> index{{"", 0}};
    uint32_t add(const std::string& s) {
        auto it = index.find(s);
        if (it != index.end()) return it->second;
        const uint32_t off = static_cast<uint32_t>(data.size());
        data.insert(data.end(), s.begin(), s.end());
        data.push_back('\0');
        index[s] = off;
        return off;
    }
};

struct Out {
    std::vector<uint8_t> b;
    void align() {
        while (b.size() % vmapfmt::kSectionAlign) b.push_back(0);
    }
    template <class T>
    Section put(const std::vector<T>& v) {
        align();
        Section s{v.empty() ? 0u : static_cast<uint32_t>(b.size()), static_cast<uint32_t>(v.size())};
        if (!v.empty()) {
            const uint8_t* p = reinterpret_cast<const uint8_t*>(v.data());
            b.insert(b.end(), p, p + v.size() * sizeof(T));
        }
        return s;
    }
};

void mat_to_12(const float m[3][4], float out[12]) {
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 4; ++c) out[r * 4 + c] = m[r][c];
}

uint16_t to565(int r, int g, int b) {
    return static_cast<uint16_t>(((r * 31 + 127) / 255) << 11 | ((g * 63 + 127) / 255) << 5 | ((b * 31 + 127) / 255));
}
void from565(uint16_t c, int out[3]) {
    const int r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
    out[0] = (r << 3) | (r >> 2);
    out[1] = (g << 2) | (g >> 4);
    out[2] = (b << 3) | (b >> 2);
}

}  // namespace

bool build_vchr(const CharacterInput& in, std::vector<uint8_t>& out, std::string* err, VchrStats* stats) {
    auto fail = [&](const std::string& why) {
        if (err) *err = why;
        return false;
    };
    const mdl::Model& m = *in.model;
    if (m.bones.empty() || m.bones.size() > 255) return fail("bad bone count");
    if (m.verts.size() > 65536) return fail("too many vertices for 16-bit indices");
    if (in.mesh_material.size() != m.meshes.size()) return fail("mesh/material count mismatch");
    if (in.variant_count == 0) return fail("variant_count must be >= 1");
    Strings str;
    VchrHeader h{};
    std::memcpy(h.magic, kVchrMagic, 4);
    h.version = kVchrVersion;
    h.name = str.add(in.name);
    h.variant_count = in.variant_count;

    std::vector<VchrBone> bones;
    for (const mdl::Bone& b : m.bones) {
        VchrBone o{};
        o.name = str.add(b.name);
        o.parent = b.parent;
        o.pos[0] = static_cast<float>(b.pos.x);
        o.pos[1] = static_cast<float>(b.pos.y);
        o.pos[2] = static_cast<float>(b.pos.z);
        for (int k = 0; k < 4; ++k) o.quat[k] = b.quat[k];
        mat_to_12(b.pose_to_bone, o.pose_to_bone);
        bones.push_back(o);
    }

    std::vector<VchrVertex> verts;
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    for (const mdl::Vertex& v : m.verts) {
        VchrVertex o{};
        const double p[3] = {v.pos.x, v.pos.y, v.pos.z}, n[3] = {v.normal.x, v.normal.y, v.normal.z};
        for (int k = 0; k < 3; ++k) {
            o.pos[k] = static_cast<float>(p[k]);
            o.normal[k] = static_cast<float>(n[k]);
            lo[k] = std::min(lo[k], o.pos[k]);
            hi[k] = std::max(hi[k], o.pos[k]);
        }
        o.uv[0] = v.u;
        o.uv[1] = v.v;
        // Quantise weights to bytes summing to exactly 255 (remainder onto the largest).
        const int nw = std::clamp<int>(v.bones, 1, static_cast<int>(kMaxWeights));
        int sum = 0, largest = 0;
        for (int k = 0; k < nw; ++k) {
            if (v.bone[k] >= m.bones.size()) return fail("vertex bone out of range");
            o.bone[k] = v.bone[k];
            o.weight[k] = static_cast<uint8_t>(std::lround(std::clamp(v.weight[k], 0.0f, 1.0f) * 255.0f));
            sum += o.weight[k];
            if (o.weight[k] > o.weight[largest]) largest = k;
        }
        o.weight[largest] = static_cast<uint8_t>(std::clamp(o.weight[largest] + 255 - sum, 0, 255));
        verts.push_back(o);
    }
    for (int k = 0; k < 3; ++k) {
        h.bounds_min[k] = lo[k];
        h.bounds_max[k] = hi[k];
    }

    // Meshes: one draw per model mesh, its triangles in vertex-cache order (task 14d:
    // source/shared/vertex_cache.h; same triangles and winding, about 2.5 ms less GPU time for
    // 30 infected on hardware). Splitting meshes by bone count was measured too and saved
    // nothing, so every mesh is drawn with the three-bone program (`bones` = 3).
    std::vector<uint16_t> idx;
    std::vector<VchrMesh> meshes;
    size_t tris = 0;
    for (size_t i = 0; i < m.meshes.size(); ++i) {
        const mdl::Mesh& me = m.meshes[i];
        if (me.tris.empty()) continue;
        const int mat = in.mesh_material[i];
        if (mat < 0 || static_cast<size_t>(mat) >= in.materials.size()) return fail("mesh material out of range");
        const std::vector<uint16_t> g(me.tris.begin(), me.tris.end());
        VchrMesh o{};
        o.index_start = static_cast<uint32_t>(idx.size());
        o.index_count = static_cast<uint32_t>(g.size());
        o.material = static_cast<uint32_t>(mat);
        o.bones = kMaxWeights;
        if (me.body_part >= 0 && me.body_part < 255 && me.submodel >= 0 && me.submodel < 256)
            o.bones |= static_cast<uint32_t>(me.body_part + 1) << 8 | static_cast<uint32_t>(me.submodel) << 16;
        idx.resize(idx.size() + g.size());
        if (!vcache::optimize(g.data(), o.index_count, static_cast<uint32_t>(verts.size()), idx.data() + o.index_start))
            return fail("out of memory reordering triangles");
        tris += g.size() / 3;
        meshes.push_back(o);
    }
    std::vector<VchrMaterial> mats;
    for (const CharacterInput::Material& mt : in.materials) {
        VchrMaterial o{};
        o.name = str.add(mt.name);
        o.texture = str.add(mt.texture);
        o.flags = mt.flags;
        if (!mt.palette.empty()) o.reserved = str.add(mt.palette);  // v0.49: VCHRM_TINTED
        mats.push_back(o);
    }
    std::vector<VchrAttachment> atts;
    for (const studio::Attachment& a : in.attachments) {
        VchrAttachment o{};
        o.name = str.add(a.name);
        o.bone = a.bone;
        mat_to_12(a.local, o.local);
        atts.push_back(o);
    }
    std::vector<uint32_t> libs;
    for (const std::string& l : in.anim_libs) libs.push_back(str.add(l));
    std::vector<VchrHitbox> hbs;
    for (const studio::Hitbox& b : in.hitboxes) {
        VchrHitbox o{};
        o.bone = b.bone;
        o.group = b.group;
        for (int k = 0; k < 3; ++k) { o.mins[k] = b.mins[k]; o.maxs[k] = b.maxs[k]; }
        hbs.push_back(o);
    }

    Out o;
    o.b.resize(sizeof(VchrHeader));
    h.bones = o.put(bones);
    h.vertices = o.put(verts);
    h.indices = o.put(idx);
    h.meshes = o.put(meshes);
    h.materials = o.put(mats);
    h.attachments = o.put(atts);
    h.anim_libs = o.put(libs);
    h.hitboxes = o.put(hbs);
    h.ragdoll = o.put(in.ragdoll);
    std::vector<uint32_t> jig;  // v1.1.0 VchrJiggles
    for (size_t b = 0; b < m.bones.size(); ++b) {
        if (m.bones[b].jiggle.size() != 30) continue;
        if (jig.empty()) jig.push_back(0);
        ++jig[0];
        jig.push_back(static_cast<uint32_t>(b));
        jig.insert(jig.end(), m.bones[b].jiggle.begin(), m.bones[b].jiggle.end());
    }
    if (!jig.empty()) h.jiggles = o.put(jig).offset;
    h.strings = o.put(str.data);
    o.align();
    h.file_size = static_cast<uint32_t>(o.b.size());
    std::memcpy(o.b.data(), &h, sizeof h);
    out.swap(o.b);
    if (stats) *stats = {bones.size(), verts.size(), tris, meshes.size(), out.size()};
    return true;
}

bool build_vanm(const studio::Library& lib, std::vector<uint8_t>& out, std::string* err, VanmStats* stats) {
    auto fail = [&](const std::string& why) {
        if (err) *err = why;
        return false;
    };
    const size_t nb = lib.bones.size();
    if (nb == 0 || nb > 255) return fail("bad bone count");
    VanmStats st;
    Strings str;
    VanmHeader h{};
    std::memcpy(h.magic, kVanmMagic, 4);
    h.version = kVanmVersion;
    h.name = str.add(lib.path);

    std::vector<VanmBone> bones;
    for (const mdl::Bone& b : lib.bones) {
        VanmBone o{};
        o.name = str.add(b.name);
        o.parent = b.parent;
        o.pos[0] = static_cast<float>(b.pos.x);
        o.pos[1] = static_cast<float>(b.pos.y);
        o.pos[2] = static_cast<float>(b.pos.z);
        for (int k = 0; k < 4; ++k) o.quat[k] = b.quat[k];
        bones.push_back(o);
    }

    std::vector<uint8_t> blob;
    auto blob_align = [&](size_t a) {
        while (blob.size() % a) blob.push_back(0);
    };
    auto blob_put = [&](const void* p, size_t n) {
        const uint8_t* c = static_cast<const uint8_t*>(p);
        blob.insert(blob.end(), c, c + n);
    };

    std::vector<VanmAnim> anims;
    std::vector<VanmMovement> moves;
    for (const studio::Animation& a : lib.anims) {
        if (a.frames <= 0 || a.rot.size() != static_cast<size_t>(a.frames) * nb || a.pos.size() != a.rot.size())
            return fail("animation " + a.name + " not decoded");
        VanmAnim o{};
        o.name = str.add(a.name);
        o.fps = a.fps > 0 ? a.fps : 30.0f;
        o.flags = a.flags;
        o.frames = static_cast<uint32_t>(a.frames);
        // Channel flags: animated when any frame's encoded value differs from frame 0's.
        std::vector<uint8_t> flags(nb, 0);
        std::vector<std::array<uint8_t, 6>> enc(a.rot.size());
        for (size_t i = 0; i < a.rot.size(); ++i) studio::encode_quat48s(a.rot[i], enc[i].data());
        for (size_t b = 0; b < nb; ++b)
            for (int f = 1; f < a.frames; ++f) {
                const size_t i = static_cast<size_t>(f) * nb + b;
                if (enc[i] != enc[b]) flags[b] |= VANM_ROT_ANIMATED;
                const mdl::Vec3 &p = a.pos[i], &q = a.pos[b];
                if (std::fabs(p.x - q.x) > 1e-4 || std::fabs(p.y - q.y) > 1e-4 || std::fabs(p.z - q.z) > 1e-4) flags[b] |= VANM_POS_ANIMATED;
            }
        blob_align(4);
        o.channel_flags = static_cast<uint32_t>(blob.size());
        blob_put(flags.data(), nb);
        blob_align(4);
        o.constants = static_cast<uint32_t>(blob.size());
        for (size_t b = 0; b < nb; ++b)
            if (!(flags[b] & VANM_POS_ANIMATED)) {
                const float p[3] = {static_cast<float>(a.pos[b].x), static_cast<float>(a.pos[b].y), static_cast<float>(a.pos[b].z)};
                blob_put(p, 12);
            }
        for (size_t b = 0; b < nb; ++b)
            if (!(flags[b] & VANM_ROT_ANIMATED)) blob_put(enc[b].data(), 6);
        blob_align(4);
        o.frame_data = static_cast<uint32_t>(blob.size());
        uint32_t cb = 0, stride = 0;
        vanm_anim_sizes(flags.data(), static_cast<uint32_t>(nb), &cb, &stride);
        o.frame_stride = stride;
        for (int f = 0; f < a.frames; ++f) {
            for (size_t b = 0; b < nb; ++b)
                if (flags[b] & VANM_POS_ANIMATED) {
                    const mdl::Vec3& v = a.pos[static_cast<size_t>(f) * nb + b];
                    const float p[3] = {static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z)};
                    blob_put(p, 12);
                }
            for (size_t b = 0; b < nb; ++b)
                if (flags[b] & VANM_ROT_ANIMATED) blob_put(enc[static_cast<size_t>(f) * nb + b].data(), 6);
        }
        for (size_t b = 0; b < nb; ++b) {
            st.animated_rot += (flags[b] & VANM_ROT_ANIMATED) != 0;
            st.animated_pos += (flags[b] & VANM_POS_ANIMATED) != 0;
        }
        st.channels += nb;
        o.movement_first = static_cast<uint32_t>(moves.size());
        o.movement_count = static_cast<uint32_t>(a.movements.size());
        for (const studio::Movement& mv : a.movements) {
            VanmMovement m{};
            m.end_frame = mv.end_frame;
            m.flags = mv.flags;
            m.v0 = mv.v0;
            m.v1 = mv.v1;
            m.angle = mv.angle;
            m.vector[0] = static_cast<float>(mv.vector.x);
            m.vector[1] = static_cast<float>(mv.vector.y);
            m.vector[2] = static_cast<float>(mv.vector.z);
            m.position[0] = static_cast<float>(mv.position.x);
            m.position[1] = static_cast<float>(mv.position.y);
            m.position[2] = static_cast<float>(mv.position.z);
            moves.push_back(m);
        }
        st.frames += static_cast<size_t>(a.frames);
        anims.push_back(o);
    }

    std::vector<VanmSequence> seqs;
    std::vector<VanmEvent> events;
    std::vector<VanmLayer> layers;
    for (const studio::Sequence& s : lib.sequences) {
        VanmSequence o{};
        o.label = str.add(s.label);
        o.activity = str.add(s.activity);
        o.activity_weight = s.activity_weight;
        o.flags = s.flags;
        o.fade_in = s.fade_in;
        o.fade_out = s.fade_out;
        o.cycle_pose = s.cycle_pose;
        if (s.pose_keys.size() != static_cast<size_t>(s.group[0] + s.group[1])) return fail("pose key count mismatch in " + s.label);
        blob_align(4);
        o.pose_keys = static_cast<uint32_t>(blob.size());
        blob_put(s.pose_keys.data(), s.pose_keys.size() * 4);
        for (int k = 0; k < 2; ++k) {
            o.group[k] = static_cast<uint32_t>(s.group[k]);
            o.param[k] = s.param[k];
            o.param_start[k] = s.param_start[k];
            o.param_end[k] = s.param_end[k];
        }
        if (s.anims.size() != static_cast<size_t>(s.group[0]) * static_cast<size_t>(s.group[1])) return fail("blend grid size mismatch in " + s.label);
        blob_align(4);
        o.grid = static_cast<uint32_t>(blob.size());
        for (int ai : s.anims) {
            const uint16_t v = static_cast<uint16_t>(ai);
            blob_put(&v, 2);
        }
        o.event_first = static_cast<uint32_t>(events.size());
        o.event_count = static_cast<uint32_t>(s.events.size());
        for (const studio::Event& e : s.events) events.push_back({e.cycle, e.id, str.add(e.name), str.add(e.options)});
        o.layer_first = static_cast<uint32_t>(layers.size());
        o.layer_count = static_cast<uint32_t>(s.layers.size());
        for (const studio::Sequence::Layer& l : s.layers) layers.push_back({l.sequence, l.pose, l.flags, l.start, l.peak, l.tail, l.end, 0});
        if (s.bone_weights.empty()) {
            o.bone_weights = kNone;
        } else {
            if (s.bone_weights.size() != nb) return fail("bone weight list size mismatch in " + s.label);
            blob_align(4);
            o.bone_weights = static_cast<uint32_t>(blob.size());
            blob_put(s.bone_weights.data(), nb * 4);
        }
        seqs.push_back(o);
    }
    std::vector<VanmPoseParam> poses;
    for (const studio::PoseParam& p : lib.pose_params) poses.push_back({str.add(p.name), p.start, p.end, p.loop});
    blob_align(4);

    Out o;
    o.b.resize(sizeof(VanmHeader));
    h.bones = o.put(bones);
    h.anims = o.put(anims);
    h.sequences = o.put(seqs);
    h.pose_params = o.put(poses);
    h.events = o.put(events);
    h.movements = o.put(moves);
    h.layers = o.put(layers);
    h.blob = o.put(blob);
    h.strings = o.put(str.data);
    o.align();
    h.file_size = static_cast<uint32_t>(o.b.size());
    std::memcpy(o.b.data(), &h, sizeof h);
    out.swap(o.b);
    st.anims = anims.size();
    st.sequences = seqs.size();
    st.events = events.size();
    st.blob_bytes = blob.size();
    st.file_size = out.size();
    if (stats) *stats = st;
    return true;
}

void encode_dxt1_block(const uint8_t rgba[64], uint8_t out[8], bool inset_box) {
    // Endpoints: the block's colour bounding box, inset by 1/16 of its extent (reduces the
    // error of the box corners), quantised to RGB565; indices by projection on the segment.
    int lo[3] = {255, 255, 255}, hi[3] = {0, 0, 0};
    for (int i = 0; i < 16; ++i)
        for (int c = 0; c < 3; ++c) {
            lo[c] = std::min<int>(lo[c], rgba[i * 4 + c]);
            hi[c] = std::max<int>(hi[c], rgba[i * 4 + c]);
        }
    for (int c = 0; c < 3 && inset_box; ++c) {
        const int inset = (hi[c] - lo[c]) / 16;
        lo[c] += inset;
        hi[c] -= inset;
    }
    uint16_t c0 = to565(hi[0], hi[1], hi[2]), c1 = to565(lo[0], lo[1], lo[2]);
    uint32_t bits = 0;
    if (c0 < c1) std::swap(c0, c1);
    if (c0 != c1) {
        int e0[3], e1[3];
        from565(c0, e0);
        from565(c1, e1);
        int pal[4][3];
        for (int c = 0; c < 3; ++c) {
            pal[0][c] = e0[c];
            pal[1][c] = e1[c];
            pal[2][c] = (2 * e0[c] + e1[c]) / 3;
            pal[3][c] = (e0[c] + 2 * e1[c]) / 3;
        }
        for (int i = 0; i < 16; ++i) {
            int best = 0, bd = 1 << 30;
            for (int k = 0; k < 4; ++k) {
                int d = 0;
                for (int c = 0; c < 3; ++c) {
                    const int e = rgba[i * 4 + c] - pal[k][c];
                    d += e * e;
                }
                if (d < bd) {
                    bd = d;
                    best = k;
                }
            }
            bits |= static_cast<uint32_t>(best) << (2 * i);
        }
    }
    std::memcpy(out, &c0, 2);
    std::memcpy(out + 2, &c1, 2);
    std::memcpy(out + 4, &bits, 4);
}

void encode_dxt5_block(const uint8_t rgba[64], uint8_t out[16]) {
    int lo = 255, hi = 0;
    for (int i = 0; i < 16; ++i) {
        lo = std::min<int>(lo, rgba[i * 4 + 3]);
        hi = std::max<int>(hi, rgba[i * 4 + 3]);
    }
    // Eight-level mode (alpha0 > alpha1): 0 = hi, 1 = lo, 2..7 = ((7 - k) hi + k lo) / 7 for k 1..6.
    int pal[8] = {hi, lo, 0, 0, 0, 0, 0, 0};
    for (int k = 1; k < 7; ++k) pal[k + 1] = ((7 - k) * hi + k * lo) / 7;
    uint64_t bits = 0;
    if (hi != lo)
        for (int i = 0; i < 16; ++i) {
            int best = 0, bd = 1 << 30;
            for (int k = 0; k < 8; ++k) {
                const int d = (rgba[i * 4 + 3] - pal[k]) * (rgba[i * 4 + 3] - pal[k]);
                if (d < bd) {
                    bd = d;
                    best = k;
                }
            }
            bits |= static_cast<uint64_t>(best) << (3 * i);
        }
    out[0] = static_cast<uint8_t>(hi);
    out[1] = static_cast<uint8_t>(lo);
    for (int i = 0; i < 6; ++i) out[2 + i] = static_cast<uint8_t>(bits >> (8 * i));
    // The tint base's colour is the skin mask, mostly pure 0 or 255: no inset, or skin and
    // clothing bleed into each other.
    encode_dxt1_block(rgba, out + 8, false);
}

namespace {
bool build_vtex_bc(const std::vector<infmat::Image>& mips, bool dxt5, std::vector<uint8_t>& out, std::string* err);
}

bool build_vtex_dxt5(const std::vector<infmat::Image>& mips, std::vector<uint8_t>& out, std::string* err) {
    return build_vtex_bc(mips, true, out, err);
}

bool build_vtex_dxt1(const std::vector<infmat::Image>& mips, std::vector<uint8_t>& out, std::string* err) {
    return build_vtex_bc(mips, false, out, err);
}

namespace {
bool build_vtex_bc(const std::vector<infmat::Image>& mips, bool dxt5, std::vector<uint8_t>& out, std::string* err) {
    using namespace vmapfmt;
    if (mips.empty() || mips[0].w < 4 || mips[0].h < 4 || (mips[0].w % 4) || (mips[0].h % 4)) {
        if (err) *err = "DXT1 texture needs a multiple-of-4 size";
        return false;
    }
    std::vector<uint8_t> data;
    uint32_t count = 0;
    for (const infmat::Image& im : mips) {
        if (im.w < 4 || im.h < 4) break;  // same rule as build_vtex: stop below one block
        uint8_t block[64], enc[8];
        for (int by = 0; by < im.h; by += 4)
            for (int bx = 0; bx < im.w; bx += 4) {
                for (int y = 0; y < 4; ++y)
                    std::memcpy(block + y * 16, &im.rgba[(static_cast<size_t>(by + y) * im.w + bx) * 4], 16);
                uint8_t enc5[16];
                if (dxt5) {
                    encode_dxt5_block(block, enc5);
                    data.insert(data.end(), enc5, enc5 + 16);
                } else {
                    encode_dxt1_block(block, enc);
                    data.insert(data.end(), enc, enc + 8);
                }
            }
        ++count;
    }
    VtexHeader hd{};
    std::memcpy(hd.magic, kVtexMagic, 4);
    hd.version = kVtexVersion;
    hd.format = dxt5 ? TEX_DXT5 : TEX_DXT1;
    hd.width = hd.full_width = static_cast<uint16_t>(mips[0].w);
    hd.height = hd.full_height = static_cast<uint16_t>(mips[0].h);
    hd.mip_count = count;
    hd.data_offset = sizeof(VtexHeader);
    hd.data_size = static_cast<uint32_t>(data.size());
    hd.file_size = static_cast<uint32_t>(sizeof(VtexHeader) + data.size());
    out.resize(sizeof hd);
    std::memcpy(out.data(), &hd, sizeof hd);
    out.insert(out.end(), data.begin(), data.end());
    return true;
}
}  // namespace

}  // namespace chrw

namespace chrw {

bool build_ragdoll(const PhyInput& phy, const mdl::Model& model, std::vector<vchrfmt::VchrRagdollBody>& out, std::string* err) {
    out.clear();
    auto fail = [&](const std::string& why) {
        if (err) *err = why;
        out.clear();
        return false;
    };
    kv::Document doc;
    try {
        doc = kv::parse(phy.text);
    } catch (const std::exception& e) {
        return fail(std::string("phy text: ") + e.what());
    }
    auto bone_of = [&](std::string_view name) {
        for (size_t b = 0; b < model.bones.size(); ++b)
            if (kv::iequals(model.bones[b].name, name)) return static_cast<int>(b);
        return -1;
    };
    auto num = [](std::string_view v, float def) {
        if (v.empty()) return def;
        return std::strtof(std::string(v).c_str(), nullptr);
    };
    std::vector<std::string> names;
    for (const kv::Node& n : doc.root.children) {
        if (!n.is_block || !kv::iequals(n.key, "solid")) continue;
        const int index = static_cast<int>(num(n.get("index"), -1));
        if (index != static_cast<int>(out.size())) return fail("phy: solids out of order");
        vchrfmt::VchrRagdollBody b{};
        const std::string_view name = n.get("name");
        b.bone = bone_of(name);
        if (b.bone < 0) return fail("phy: no bone " + std::string(name));
        b.parent = -1;
        const std::string_view parent = n.get("parent");
        if (!parent.empty() && !kv::iequals(parent, name)) {  // v0.66.0 [Data] dead_police_male01's root names itself
            for (size_t k = 0; k < names.size(); ++k)
                if (kv::iequals(names[k], parent)) b.parent = static_cast<int32_t>(k);
            if (b.parent < 0) return fail("phy: parent " + std::string(parent) + " not before " + std::string(name));
        }
        b.mass = num(n.get("mass"), 1.f);
        b.damping = num(n.get("damping"), 0.f);
        b.rotdamping = num(n.get("rotdamping"), 0.f);
        b.inertia = num(n.get("inertia"), 1.f);
        if (static_cast<size_t>(index) >= phy.solid_points.size()) return fail("phy: solid without a hull");
        // Up to kRagdollMaxPoints hull points: the farthest-first subset (all of them for the
        // game's ragdolls, whose hulls have 8 or 9).
        const auto& pts = phy.solid_points[static_cast<size_t>(index)];
        std::vector<bool> used(pts.size(), false);
        for (uint32_t k = 0; k < vchrfmt::kRagdollMaxPoints && k < pts.size(); ++k) {
            size_t best = 0;
            double best_d = -1;
            for (size_t i = 0; i < pts.size(); ++i) {
                if (used[i]) continue;
                double d = 1e30;
                for (uint32_t j = 0; j < k; ++j) {
                    double e = 0;
                    for (int a = 0; a < 3; ++a) e += (pts[i][a] - b.points[j][a]) * (pts[i][a] - b.points[j][a]);
                    d = std::min(d, e);
                }
                if (k == 0) d = pts[i][0] * pts[i][0] + pts[i][1] * pts[i][1] + pts[i][2] * pts[i][2];
                if (d > best_d) best_d = d, best = i;
            }
            used[best] = true;
            for (int a = 0; a < 3; ++a) b.points[k][a] = static_cast<float>(pts[best][a]);
            b.point_count = k + 1;
        }
        names.emplace_back(name);
        out.push_back(b);
    }
    if (out.empty()) return fail("phy: no solids");
    if (out.size() > 32) return fail("phy: more than 32 solids");
    for (const kv::Node& n : doc.root.children) {
        if (!n.is_block || !kv::iequals(n.key, "ragdollconstraint")) continue;
        const int p = static_cast<int>(num(n.get("parent"), -1)), c = static_cast<int>(num(n.get("child"), -1));
        if (c < 0 || static_cast<size_t>(c) >= out.size() || out[static_cast<size_t>(c)].parent != p) return fail("phy: constraint does not match the solids' parents");
        vchrfmt::VchrRagdollBody& b = out[static_cast<size_t>(c)];
        const char* ax[3] = {"x", "y", "z"};
        for (int a = 0; a < 3; ++a) {
            b.limit_min[a] = num(n.get(std::string(ax[a]) + "min"), 0.f);
            b.limit_max[a] = num(n.get(std::string(ax[a]) + "max"), 0.f);
            b.friction[a] = num(n.get(std::string(ax[a]) + "friction"), 0.f);
        }
    }
    // [SDK] collisionrules: "selfcollisions" "0" turns self-collision off; otherwise the listed
    // pairs collide, or every pair but parent and child when none are listed.
    const kv::Node* rules = doc.root.find("collisionrules");
    bool pairs = false, self = true;
    if (rules) {
        if (num(rules->get("selfcollisions"), 1.f) == 0.f) self = false;
        for (const kv::Node& r : rules->children) {
            if (!kv::iequals(r.key, "collisionpair")) continue;
            const std::string v(r.value);
            int a = -1, c = -1;
            if (std::sscanf(v.c_str(), "%d,%d", &a, &c) != 2 || a < 0 || c < 0 || static_cast<size_t>(a) >= out.size() ||
                static_cast<size_t>(c) >= out.size())
                return fail("phy: bad collisionpair " + v);
            out[static_cast<size_t>(a)].collide |= 1u << c;
            out[static_cast<size_t>(c)].collide |= 1u << a;
            pairs = true;
        }
    }
    if (!pairs && self)
        for (size_t a = 0; a < out.size(); ++a)
            for (size_t c = 0; c < out.size(); ++c)
                if (a != c && out[a].parent != static_cast<int32_t>(c) && out[c].parent != static_cast<int32_t>(a)) out[a].collide |= 1u << c;
    return true;
}

}  // namespace chrw
