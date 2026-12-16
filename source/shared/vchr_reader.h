// Zero-copy validating readers for .vchr / .vanm buffers (vchr_format.h). Header-only, no
// allocation, no STL, no exceptions: used by the Vita runtime and by host round-trip tests.
// The buffer must be 4-byte aligned; views point into it.
#pragma once

#include <string.h>

#include "vchr_format.h"
#include "vmap_reader.h"  // vmapfmt::detail::section / str_ok

namespace vchrfmt {

struct VchrView {
    const VchrHeader* header = nullptr;
    const VchrBone* bones = nullptr;
    const VchrVertex* vertices = nullptr;
    const uint16_t* indices = nullptr;
    const VchrMesh* meshes = nullptr;
    const VchrMaterial* materials = nullptr;
    const VchrAttachment* attachments = nullptr;
    const uint32_t* anim_libs = nullptr;
    const VchrHitbox* hitboxes = nullptr;  // header->hitboxes.count
    const VchrRagdollBody* ragdoll = nullptr;  // header->ragdoll.count
    const char* strings = nullptr;
    uint32_t strings_size = 0;
    const char* str(uint32_t off) const { return off < strings_size ? strings + off : ""; }
};

struct VanmView {
    const VanmHeader* header = nullptr;
    const VanmBone* bones = nullptr;
    const VanmAnim* anims = nullptr;
    const VanmSequence* sequences = nullptr;
    const VanmPoseParam* pose_params = nullptr;
    const VanmEvent* events = nullptr;
    const VanmMovement* movements = nullptr;
    const VanmLayer* layers = nullptr;
    const uint8_t* blob = nullptr;
    uint32_t blob_size = 0;
    const char* strings = nullptr;
    uint32_t strings_size = 0;
    // v0.54.7 (diagnostics, optional): one byte per animation, set to 1 when it is sampled.
    uint8_t* used = nullptr;
    const char* str(uint32_t off) const { return off < strings_size ? strings + off : ""; }
    uint32_t bone_count() const { return header ? header->bones.count : 0; }
    // Blob pointers of one animation (validated at parse time).
    const uint8_t* channel_flags(const VanmAnim& a) const { return blob + a.channel_flags; }
    const uint8_t* constants(const VanmAnim& a) const { return blob + a.constants; }
    const uint8_t* frame(const VanmAnim& a, uint32_t f) const { return blob + a.frame_data + f * a.frame_stride; }
    const uint16_t* grid(const VanmSequence& s) const { return reinterpret_cast<const uint16_t*>(blob + s.grid); }
    const float* pose_keys(const VanmSequence& s) const { return reinterpret_cast<const float*>(blob + s.pose_keys); }
    const float* bone_weights(const VanmSequence& s) const {
        return s.bone_weights == kNone ? nullptr : reinterpret_cast<const float*>(blob + s.bone_weights);
    }
};

// Sizes of an animation's constant block and frame record for given channel flags.
inline void vanm_anim_sizes(const uint8_t* flags, uint32_t bones, uint32_t* const_bytes, uint32_t* stride) {
    uint32_t c = 0, s = 0;
    for (uint32_t b = 0; b < bones; ++b) {
        c += (flags[b] & VANM_POS_ANIMATED) ? 0 : 12;
        s += (flags[b] & VANM_POS_ANIMATED) ? 12 : 0;
    }
    for (uint32_t b = 0; b < bones; ++b) {
        c += (flags[b] & VANM_ROT_ANIMATED) ? 0 : 6;
        s += (flags[b] & VANM_ROT_ANIMATED) ? 6 : 0;
    }
    *const_bytes = (c + 3) & ~3u;
    *stride = s;
}

namespace detail {
using vmapfmt::detail::section;
using vmapfmt::detail::str_ok;
inline bool range(uint32_t first, uint32_t count, uint32_t total) { return first <= total && count <= total - first; }
inline bool blob_ok(uint32_t off, uint64_t bytes, uint32_t size) { return off <= size && bytes <= size - off; }
}  // namespace detail

inline bool parse_vchr(const void* data, size_t size, VchrView* v, const char** err) {
    static const char* dummy;
    if (!err) err = &dummy;
    *v = VchrView();
    const uint8_t* base = static_cast<const uint8_t*>(data);
    if (size < sizeof(VchrHeader)) return (*err = "vchr: too small", false);
    const VchrHeader* h = reinterpret_cast<const VchrHeader*>(base);
    if (memcmp(h->magic, kVchrMagic, 4) != 0) return (*err = "vchr: bad magic", false);
    if (h->version != kVchrVersion) return (*err = "vchr: unsupported version (reconvert with chrconv)", false);
    if (h->file_size != size) return (*err = "vchr: size mismatch", false);
    if (h->variant_count == 0) return (*err = "vchr: no variants", false);
    const char* sp = nullptr;
    if (!detail::section(base, size, h->strings, &sp, err, "vchr: strings out of range") ||
        !detail::section(base, size, h->bones, &v->bones, err, "vchr: bones out of range") ||
        !detail::section(base, size, h->vertices, &v->vertices, err, "vchr: vertices out of range") ||
        !detail::section(base, size, h->indices, &v->indices, err, "vchr: indices out of range") ||
        !detail::section(base, size, h->meshes, &v->meshes, err, "vchr: meshes out of range") ||
        !detail::section(base, size, h->materials, &v->materials, err, "vchr: materials out of range") ||
        !detail::section(base, size, h->attachments, &v->attachments, err, "vchr: attachments out of range") ||
        !detail::section(base, size, h->anim_libs, &v->anim_libs, err, "vchr: anim libs out of range") ||
        !detail::section(base, size, h->hitboxes, &v->hitboxes, err, "vchr: hitboxes out of range") ||
        !detail::section(base, size, h->ragdoll, &v->ragdoll, err, "vchr: ragdoll out of range"))
        return false;
    v->header = h;
    v->strings = sp;
    v->strings_size = h->strings.count;
    const uint32_t ss = v->strings_size;
    if (ss == 0 || sp[ss - 1] != 0) return (*err = "vchr: string table not terminated", false);
    if (!detail::str_ok(h->name, ss, sp)) return (*err = "vchr: bad name", false);
    const uint32_t nb = h->bones.count, nv = h->vertices.count;
    if (nb == 0 || nb > 255) return (*err = "vchr: bad bone count", false);
    for (uint32_t b = 0; b < nb; ++b) {
        if (!detail::str_ok(v->bones[b].name, ss, sp)) return (*err = "vchr: bad bone name", false);
        if (v->bones[b].parent < -1 || v->bones[b].parent >= int32_t(b)) return (*err = "vchr: bad bone parent", false);
    }
    if (nv > 65536) return (*err = "vchr: too many vertices", false);
    for (uint32_t i = 0; i < nv; ++i)
        for (uint32_t k = 0; k < kMaxWeights; ++k)
            if (v->vertices[i].weight[k] && v->vertices[i].bone[k] >= nb) return (*err = "vchr: vertex bone out of range", false);
    for (uint32_t i = 0; i < h->indices.count; ++i)
        if (v->indices[i] >= nv) return (*err = "vchr: index out of range", false);
    for (uint32_t m = 0; m < h->meshes.count; ++m) {
        const VchrMesh& me = v->meshes[m];
        if (!detail::range(me.index_start, me.index_count, h->indices.count) || me.index_count % 3 != 0 ||
            me.material >= h->materials.count || mesh_bones(me) > kMaxWeights)
            return (*err = "vchr: bad mesh", false);
        // A mesh drawn with fewer bones must not have vertices that need more.
        if (mesh_bones(me))
            for (uint32_t i = me.index_start; i < me.index_start + me.index_count; ++i)
                for (uint32_t k = mesh_bones(me); k < kMaxWeights; ++k)
                    if (v->vertices[v->indices[i]].weight[k]) return (*err = "vchr: mesh vertex needs more bones", false);
    }
    for (uint32_t m = 0; m < h->materials.count; ++m)
        if (!detail::str_ok(v->materials[m].name, ss, sp) || !detail::str_ok(v->materials[m].texture, ss, sp))
            return (*err = "vchr: bad material", false);
    for (uint32_t a = 0; a < h->attachments.count; ++a)
        if (!detail::str_ok(v->attachments[a].name, ss, sp) || v->attachments[a].bone < -1 || v->attachments[a].bone >= int32_t(nb))
            return (*err = "vchr: bad attachment", false);
    for (uint32_t b = 0; b < h->hitboxes.count; ++b)
        if (v->hitboxes[b].bone < 0 || v->hitboxes[b].bone >= int32_t(nb)) return (*err = "vchr: bad hitbox bone", false);
    for (uint32_t l = 0; l < h->anim_libs.count; ++l)
        if (!detail::str_ok(v->anim_libs[l], ss, sp)) return (*err = "vchr: bad anim lib name", false);
    if (h->ragdoll.count > 32) return (*err = "vchr: too many ragdoll bodies", false);
    for (uint32_t r = 0; r < h->ragdoll.count; ++r) {
        const VchrRagdollBody& rb = v->ragdoll[r];
        if (rb.bone < 0 || rb.bone >= int32_t(nb) || rb.parent < -1 || rb.parent >= int32_t(r) || rb.point_count > kRagdollMaxPoints ||
            !(rb.mass > 0))
            return (*err = "vchr: bad ragdoll body", false);
    }
    return true;
}

inline bool parse_vanm(const void* data, size_t size, VanmView* v, const char** err) {
    static const char* dummy;
    if (!err) err = &dummy;
    *v = VanmView();
    const uint8_t* base = static_cast<const uint8_t*>(data);
    if (size < sizeof(VanmHeader)) return (*err = "vanm: too small", false);
    const VanmHeader* h = reinterpret_cast<const VanmHeader*>(base);
    if (memcmp(h->magic, kVanmMagic, 4) != 0) return (*err = "vanm: bad magic", false);
    if (h->version != kVanmVersion) return (*err = "vanm: unsupported version (reconvert with chrconv)", false);
    if (h->file_size != size) return (*err = "vanm: size mismatch", false);
    const char* sp = nullptr;
    if (!detail::section(base, size, h->strings, &sp, err, "vanm: strings out of range") ||
        !detail::section(base, size, h->bones, &v->bones, err, "vanm: bones out of range") ||
        !detail::section(base, size, h->anims, &v->anims, err, "vanm: anims out of range") ||
        !detail::section(base, size, h->sequences, &v->sequences, err, "vanm: sequences out of range") ||
        !detail::section(base, size, h->pose_params, &v->pose_params, err, "vanm: pose params out of range") ||
        !detail::section(base, size, h->events, &v->events, err, "vanm: events out of range") ||
        !detail::section(base, size, h->movements, &v->movements, err, "vanm: movements out of range") ||
        !detail::section(base, size, h->layers, &v->layers, err, "vanm: layers out of range") ||
        !detail::section(base, size, h->blob, &v->blob, err, "vanm: blob out of range"))
        return false;
    v->header = h;
    v->strings = sp;
    v->strings_size = h->strings.count;
    v->blob_size = h->blob.count;
    const uint32_t ss = v->strings_size, bs = v->blob_size, nb = h->bones.count;
    if (ss == 0 || sp[ss - 1] != 0) return (*err = "vanm: string table not terminated", false);
    if (!detail::str_ok(h->name, ss, sp)) return (*err = "vanm: bad name", false);
    if (nb == 0 || nb > 255) return (*err = "vanm: bad bone count", false);
    for (uint32_t b = 0; b < nb; ++b)
        if (!detail::str_ok(v->bones[b].name, ss, sp) || v->bones[b].parent < -1 || v->bones[b].parent >= int32_t(b))
            return (*err = "vanm: bad bone", false);
    for (uint32_t i = 0; i < h->anims.count; ++i) {
        const VanmAnim& a = v->anims[i];
        if (!detail::str_ok(a.name, ss, sp) || a.frames == 0 || !(a.fps > 0)) return (*err = "vanm: bad animation", false);
        if (!detail::blob_ok(a.channel_flags, nb, bs)) return (*err = "vanm: channel flags out of range", false);
        uint32_t cb, stride;
        vanm_anim_sizes(v->blob + a.channel_flags, nb, &cb, &stride);
        if (stride != a.frame_stride || !detail::blob_ok(a.constants, cb, bs) ||
            !detail::blob_ok(a.frame_data, uint64_t(a.frames) * a.frame_stride, bs) || a.frame_data % 4 != 0)
            return (*err = "vanm: animation data out of range", false);
        if (!detail::range(a.movement_first, a.movement_count, h->movements.count)) return (*err = "vanm: bad movement range", false);
    }
    for (uint32_t i = 0; i < h->sequences.count; ++i) {
        const VanmSequence& s = v->sequences[i];
        if (!detail::str_ok(s.label, ss, sp) || !detail::str_ok(s.activity, ss, sp)) return (*err = "vanm: bad sequence name", false);
        if (s.group[0] < 1 || s.group[1] < 1 || s.group[0] * s.group[1] > 1024) return (*err = "vanm: bad blend grid", false);
        const uint32_t n = s.group[0] * s.group[1];
        if (s.grid % 2 != 0 || !detail::blob_ok(s.grid, uint64_t(n) * 2, bs)) return (*err = "vanm: grid out of range", false);
        for (uint32_t k = 0; k < n; ++k)
            if (v->grid(s)[k] >= h->anims.count) return (*err = "vanm: grid animation out of range", false);
        for (int k = 0; k < 2; ++k)
            if (s.param[k] < -1 || s.param[k] >= int32_t(h->pose_params.count)) return (*err = "vanm: bad pose parameter", false);
        if (!detail::range(s.event_first, s.event_count, h->events.count) || !detail::range(s.layer_first, s.layer_count, h->layers.count))
            return (*err = "vanm: bad event/layer range", false);
        if (s.bone_weights != kNone && (s.bone_weights % 4 != 0 || !detail::blob_ok(s.bone_weights, uint64_t(nb) * 4, bs)))
            return (*err = "vanm: bone weights out of range", false);
        if (s.pose_keys % 4 != 0 || !detail::blob_ok(s.pose_keys, uint64_t(s.group[0] + s.group[1]) * 4, bs))
            return (*err = "vanm: pose keys out of range", false);
        if (s.cycle_pose < -1 || s.cycle_pose >= int32_t(h->pose_params.count)) return (*err = "vanm: bad cycle pose parameter", false);
    }
    for (uint32_t i = 0; i < h->events.count; ++i)
        if (!detail::str_ok(v->events[i].name, ss, sp) || !detail::str_ok(v->events[i].options, ss, sp))
            return (*err = "vanm: bad event", false);
    for (uint32_t i = 0; i < h->layers.count; ++i)
        if (v->layers[i].sequence < -1 || v->layers[i].sequence >= int32_t(h->sequences.count) || v->layers[i].pose < -1 ||
            v->layers[i].pose >= int32_t(h->pose_params.count))
            return (*err = "vanm: bad layer", false);
    for (uint32_t i = 0; i < h->pose_params.count; ++i)
        if (!detail::str_ok(v->pose_params[i].name, ss, sp)) return (*err = "vanm: bad pose parameter name", false);
    return true;
}

}  // namespace vchrfmt
