// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Zero-copy validating readers for .vchr / .vanm buffers (vchr_format.h). Header-only, no
// allocation, no STL, no exceptions: used by the Vita runtime and by host round-trip tests.
// The buffer must be 4-byte aligned; views point into it.
#pragma once

#include <string.h>

#include <initializer_list>
#include <type_traits>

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
    const VchrJiggle* jiggles = nullptr;  // v1.1.0 jiggle_count, by bone
    uint32_t jiggle_count = 0;
    const char* strings = nullptr;
    uint32_t strings_size = 0;
    const char* str(uint32_t off) const { return off < strings_size ? strings + off : ""; }
};

// A name's key, the same whatever its case.
inline uint32_t name_key(const char* s) {
    uint32_t h = 2166136261u;
    for (; *s; ++s) h = (h ^ static_cast<uint8_t>(*s >= 'A' && *s <= 'Z' ? *s + 32 : *s)) * 16777619u;
    return h;
}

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
    uint32_t blob_size = 0;  // the whole blob, as in the file (blob offsets are checked against it)
    const char* strings = nullptr;
    uint32_t strings_size = 0;
    // v0.54.7 (diagnostics, optional): one byte per animation, set to 1 when it is sampled.
    uint8_t* used = nullptr;
    // v0.65.0 (optional) name_key() of each sequence's activity, to find one without comparing text.
    uint32_t* act_keys = nullptr;
    // v0.55 on-demand animation data (see VanmSplit). Whole: every animation's data is in
    // `blob`. Split: the blob bytes from `hole_from` to `hole_from + hole_len` (every
    // animation's data) are not in memory; the blob's later bytes are `hole_len` nearer, and an
    // animation's data is anim_data[k], filled by `fetch` (any thread) the first time it is
    // needed, null if it could not be read.
    uint32_t hole_from = 0xFFFFFFFFu, hole_len = 0;
    const uint8_t** anim_data = nullptr;
    const uint8_t* (*fetch)(void* ctx, uint32_t anim) = nullptr;
    void* fetch_ctx = nullptr;
    const char* str(uint32_t off) const { return off < strings_size ? strings + off : ""; }
    uint32_t bone_count() const { return header ? header->bones.count : 0; }
    // A blob offset outside the animation data (sequences' grids, pose keys, bone weights).
    const uint8_t* at(uint32_t off) const { return blob + (off >= hole_from ? off - hole_len : off); }
    // One animation's data, from its channel flags: constants at +(a.constants - a.channel_flags),
    // frame f at +(a.frame_data - a.channel_flags + f * a.frame_stride). Null: unreadable.
    const uint8_t* anim_base(const VanmAnim& a) const {
        if (!anim_data) return blob + a.channel_flags;
        const uint32_t k = static_cast<uint32_t>(&a - anims);
        const uint8_t* p = __atomic_load_n(&anim_data[k], __ATOMIC_ACQUIRE);
        return p ? p : (fetch ? fetch(fetch_ctx, k) : nullptr);
    }
    const uint16_t* grid(const VanmSequence& s) const { return reinterpret_cast<const uint16_t*>(at(s.grid)); }
    const float* pose_keys(const VanmSequence& s) const { return reinterpret_cast<const float*>(at(s.pose_keys)); }
    const float* bone_weights(const VanmSequence& s) const {
        return s.bone_weights == kNone ? nullptr : reinterpret_cast<const float*>(at(s.bone_weights));
    }
};

// v0.55: a library split around its animation data, so it can load without it and read each
// animation when first needed (as the engine reads animation blocks from a model's .ani when an
// animation needs them [SDK: studiohdr_t animblocks; the model cache's GetAnimBlock]). The file
// bytes [hole_at, hole_at + hole_len) hold every animation's data (channel flags, constants,
// frames) and nothing else; the rest of the file is what stays in memory.
struct VanmSplit {
    uint32_t hole_at = 0, hole_len = 0;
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
// v0.55: a section of a file with the bytes [cut_at, cut_at + cut) taken out (split): wholly
// before them it is where it was; wholly after, `cut` bytes nearer; across them, invalid.
template <typename T>
inline bool cut_section(const uint8_t* base, size_t size, const Section& s, const T** out, bool split, uint32_t cut_at, uint32_t cut,
                        const char** err, const char* what) {
    if (s.count == 0) {
        *out = nullptr;
        return true;
    }
    const uint64_t bytes = uint64_t(s.count) * sizeof(T);
    const bool after = split && s.offset >= cut_at;
    const uint64_t at = uint64_t(s.offset) - (after ? cut : 0);
    if (s.offset % 4 != 0 || (split && !after && uint64_t(s.offset) + bytes > cut_at) || at + bytes > size) {
        *err = what;
        return false;
    }
    *out = reinterpret_cast<const T*>(base + at);
    return true;
}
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
    v->jiggles = nullptr, v->jiggle_count = 0;
    if (h->jiggles) {  // v1.1.0
        if ((h->jiggles & 3u) || uint64_t(h->jiggles) + 4 > size) return (*err = "vchr: jiggles out of range", false);
        const VchrJiggles* j = reinterpret_cast<const VchrJiggles*>(base + h->jiggles);
        if (!j->count || j->count > nb || uint64_t(h->jiggles) + 4 + uint64_t(j->count) * sizeof(VchrJiggle) > size) return (*err = "vchr: bad jiggles", false);
        for (uint32_t k = 0; k < j->count; ++k) {
            const VchrJiggle& g = j->bones[k];
            if (g.bone < 0 || g.bone >= int32_t(nb) || (k && g.bone <= j->bones[k - 1].bone)) return (*err = "vchr: bad jiggle bone", false);
            for (const float* f = &g.length; f <= &g.base_forward_friction; ++f)
                if (!(*f > -1e9f && *f < 1e9f)) return (*err = "vchr: bad jiggle", false);
        }
        v->jiggles = j->bones, v->jiggle_count = j->count;
    }
    return true;
}

// v1.0.1 A model without its vertices and indices: once the GPU has its copy nobody reads them, and they are nearly the whole
// file. How many bytes of it can go, from *at on; 0: it is not laid out as chrconv writes it and stays whole.
inline uint32_t vchr_mesh_hole(const VchrView& v, uint32_t* at) {
    const VchrHeader& h = *v.header;
    if (!v.vertices || !v.indices || h.vertices.offset < sizeof(VchrHeader)) return 0;
    const uint32_t from = h.vertices.offset;
    uint32_t to = h.file_size;
    bool apart = true;
    auto other = [&](const Section& s, size_t elem) {
        if (s.count == 0) return;
        if (s.offset >= from) to = s.offset < to ? s.offset : to;
        else if (uint64_t(s.offset) + uint64_t(s.count) * elem > from) apart = false;
    };
    other(h.strings, 1);
    other(h.bones, sizeof(VchrBone));
    other(h.meshes, sizeof(VchrMesh));
    other(h.materials, sizeof(VchrMaterial));
    other(h.attachments, sizeof(VchrAttachment));
    other(h.anim_libs, sizeof(uint32_t));
    other(h.hitboxes, sizeof(VchrHitbox));
    other(h.ragdoll, sizeof(VchrRagdollBody));
    if (h.jiggles && h.jiggles < from) apart = false;  // v1.1.0 (it comes after the geometry)
    if (h.jiggles) to = h.jiggles < to ? h.jiggles : to;
    if (!apart || h.indices.offset < from || uint64_t(from) + uint64_t(h.vertices.count) * sizeof(VchrVertex) > to ||
        uint64_t(h.indices.offset) + uint64_t(h.indices.count) * sizeof(uint16_t) > to)
        return 0;
    *at = from;
    return (to - from) & ~15u;  // what comes after keeps its alignment
}
// The file without those bytes into `to` (file_size - len, 16-byte aligned), and *v the view of that: it has no vertices and
// indices, its header still says how many there were.
inline void vchr_without_mesh(VchrView* v, uint32_t at, uint32_t len, uint8_t* to) {
    const uint8_t* base = reinterpret_cast<const uint8_t*>(v->header);
    memcpy(to, base, at);
    memcpy(to + at, base + at + len, v->header->file_size - at - len);
    auto move = [&](auto*& p) {
        if (!p) return;
        const size_t off = static_cast<size_t>(reinterpret_cast<const uint8_t*>(p) - base);
        p = reinterpret_cast<std::remove_reference_t<decltype(p)>>(to + (off >= at + len ? off - len : off));
    };
    move(v->strings);
    move(v->bones);
    move(v->meshes);
    move(v->materials);
    move(v->attachments);
    move(v->anim_libs);
    move(v->hitboxes);
    move(v->ragdoll);
    move(v->jiggles);
    v->vertices = nullptr;
    v->indices = nullptr;
    VchrHeader* h = reinterpret_cast<VchrHeader*>(to);
    h->file_size -= len;
    for (Section* s : {&h->strings, &h->bones, &h->meshes, &h->materials, &h->attachments, &h->anim_libs, &h->hitboxes, &h->ragdoll})
        if (s->count && s->offset >= at + len) s->offset -= len;
    if (h->jiggles) h->jiggles -= len;  // v1.1.0
    v->header = h;
}

// v0.55: where a library's animation data lies. `head` is the file from its start up to (at
// least) its blob. True and *out set when every animation's data (channel flags, then
// constants, then frames, in that order) lies in one blob range that holds nothing else: no
// sequence grid, pose keys or bone weights, and no other section. Else false: load it whole.
inline bool vanm_split(const uint8_t* head, size_t head_size, VanmSplit* out) {
    if (head_size < sizeof(VanmHeader)) return false;
    const VanmHeader* h = reinterpret_cast<const VanmHeader*>(head);
    if (memcmp(h->magic, kVanmMagic, 4) != 0 || h->version != kVanmVersion || h->anims.count == 0) return false;
    if (h->blob.offset > head_size) return false;
    auto in_head = [&](const Section& s, size_t elem) {
        return s.offset % 4 == 0 && uint64_t(s.offset) + uint64_t(s.count) * elem <= h->blob.offset;
    };
    if (!in_head(h->anims, sizeof(VanmAnim)) || !in_head(h->sequences, sizeof(VanmSequence)) || !in_head(h->bones, sizeof(VanmBone)))
        return false;
    const VanmAnim* an = reinterpret_cast<const VanmAnim*>(head + h->anims.offset);
    const VanmSequence* sq = reinterpret_cast<const VanmSequence*>(head + h->sequences.offset);
    const uint32_t nb = h->bones.count;
    uint64_t lo = ~uint64_t(0), hi = 0;
    for (uint32_t i = 0; i < h->anims.count; ++i) {
        const VanmAnim& a = an[i];
        if (!(a.channel_flags <= a.constants && a.constants <= a.frame_data && uint64_t(a.channel_flags) + nb <= a.frame_data))
            return false;
        const uint64_t end = uint64_t(a.frame_data) + uint64_t(a.frames) * a.frame_stride;
        if (end > h->blob.count) return false;
        lo = a.channel_flags < lo ? a.channel_flags : lo;
        hi = end > hi ? end : hi;
    }
    // Whole 4-byte units: what stays keeps its alignment (frame strides are only multiples of
    // 2, and the floats after the cut are read with word loads: v0.55.0 cut 2 bytes short and
    // the pose keys faulted on the Vita). The padding taken with it must hold nothing (checked
    // below like the rest).
    lo &= ~uint64_t(3);
    hi = (hi + 3) & ~uint64_t(3);
    if (h->blob.offset % 4 != 0 || hi > h->blob.count) return false;
    auto outside = [&](uint64_t off, uint64_t bytes) { return off + bytes <= lo || off >= hi; };
    for (uint32_t i = 0; i < h->sequences.count; ++i) {
        const VanmSequence& s = sq[i];
        if (!outside(s.grid, uint64_t(s.group[0]) * s.group[1] * 2) || !outside(s.pose_keys, uint64_t(s.group[0] + s.group[1]) * 4) ||
            (s.bone_weights != kNone && !outside(s.bone_weights, uint64_t(nb) * 4)))
            return false;
    }
    // Every other section lies wholly before or after the hole in the file.
    const uint64_t at = uint64_t(h->blob.offset) + lo, end = uint64_t(h->blob.offset) + hi;
    const Section* secs[] = {&h->strings, &h->bones, &h->anims, &h->sequences, &h->pose_params, &h->events, &h->movements, &h->layers};
    const size_t sizes[] = {1, sizeof(VanmBone), sizeof(VanmAnim), sizeof(VanmSequence), sizeof(VanmPoseParam), sizeof(VanmEvent),
                            sizeof(VanmMovement), sizeof(VanmLayer)};
    for (size_t k = 0; k < 8; ++k) {
        const uint64_t o = secs[k]->offset, b = uint64_t(secs[k]->count) * sizes[k];
        if (b && !(o + b <= at || o >= end)) return false;
    }
    out->hole_at = static_cast<uint32_t>(at);
    out->hole_len = static_cast<uint32_t>(end - at);
    return out->hole_len > 0;
}

// Parses a whole .vanm (split null), or one without the bytes `split` names (data then holds
// the file with them cut out: size is the file's size less split->hole_len). A split view's
// animation data checks (channel flags against the frame stride) happen when each is fetched.
inline bool parse_vanm(const void* data, size_t size, VanmView* v, const char** err, const VanmSplit* split = nullptr) {
    static const char* dummy;
    if (!err) err = &dummy;
    *v = VanmView();
    const uint8_t* base = static_cast<const uint8_t*>(data);
    if (size < sizeof(VanmHeader)) return (*err = "vanm: too small", false);
    const VanmHeader* h = reinterpret_cast<const VanmHeader*>(base);
    if (memcmp(h->magic, kVanmMagic, 4) != 0) return (*err = "vanm: bad magic", false);
    if (h->version != kVanmVersion) return (*err = "vanm: unsupported version (reconvert with chrconv)", false);
    const uint32_t cut_at = split ? split->hole_at : 0xFFFFFFFFu, cut = split ? split->hole_len : 0;
    if (h->file_size != uint64_t(size) + cut || (split && uint64_t(cut_at) + cut > h->file_size)) return (*err = "vanm: size mismatch", false);
    if (split && (cut_at % 4 != 0 || cut % 4 != 0)) return (*err = "vanm: split not on 4-byte boundaries", false);
    // A section of the file: before the cut as it is, after it `cut` bytes nearer.
    auto sect = [&](const Section& sec, auto** out, const char* what) {
        return detail::cut_section(base, size, sec, out, split != nullptr, cut_at, cut, err, what);
    };
    const char* sp = nullptr;
    if (!sect(h->strings, &sp, "vanm: strings out of range") || !sect(h->bones, &v->bones, "vanm: bones out of range") ||
        !sect(h->anims, &v->anims, "vanm: anims out of range") || !sect(h->sequences, &v->sequences, "vanm: sequences out of range") ||
        !sect(h->pose_params, &v->pose_params, "vanm: pose params out of range") ||
        !sect(h->events, &v->events, "vanm: events out of range") || !sect(h->movements, &v->movements, "vanm: movements out of range") ||
        !sect(h->layers, &v->layers, "vanm: layers out of range"))
        return false;
    if (split) {
        // The blob holds the cut: its bytes before it, then (cut bytes nearer) the ones after.
        if (h->blob.offset % 4 != 0 || cut_at < h->blob.offset || uint64_t(cut_at) + cut > uint64_t(h->blob.offset) + h->blob.count ||
            uint64_t(h->blob.offset) + h->blob.count - cut > size)
            return (*err = "vanm: blob out of range", false);
        v->blob = base + h->blob.offset;
        v->hole_from = cut_at - h->blob.offset;
        v->hole_len = cut;
    } else if (!detail::section(base, size, h->blob, &v->blob, err, "vanm: blob out of range")) {
        return false;
    }
    v->header = h;
    v->strings = sp;
    v->strings_size = h->strings.count;
    v->blob_size = h->blob.count;
    const uint32_t ss = v->strings_size, bs = v->blob_size, nb = h->bones.count;
    // Split: blob data other than animations must lie outside the cut.
    auto kept = [&](uint32_t off, uint64_t bytes) { return !split || uint64_t(off) + bytes <= v->hole_from || off >= v->hole_from + cut; };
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
        if (split) {
            // Inside the cut, in order; the flags' own checks wait for the fetch.
            if (!(a.channel_flags >= v->hole_from && a.channel_flags <= a.constants && a.constants <= a.frame_data &&
                  uint64_t(a.frame_data) + uint64_t(a.frames) * a.frame_stride <= uint64_t(v->hole_from) + cut) ||
                a.frame_data % 4 != 0)
                return (*err = "vanm: animation data out of range", false);
        } else {
            uint32_t cb, stride;
            vanm_anim_sizes(v->blob + a.channel_flags, nb, &cb, &stride);
            if (stride != a.frame_stride || !detail::blob_ok(a.constants, cb, bs) ||
                !detail::blob_ok(a.frame_data, uint64_t(a.frames) * a.frame_stride, bs) || a.frame_data % 4 != 0)
                return (*err = "vanm: animation data out of range", false);
        }
        if (!detail::range(a.movement_first, a.movement_count, h->movements.count)) return (*err = "vanm: bad movement range", false);
    }
    for (uint32_t i = 0; i < h->sequences.count; ++i) {
        const VanmSequence& s = v->sequences[i];
        if (!detail::str_ok(s.label, ss, sp) || !detail::str_ok(s.activity, ss, sp)) return (*err = "vanm: bad sequence name", false);
        if (s.group[0] < 1 || s.group[1] < 1 || s.group[0] * s.group[1] > 1024) return (*err = "vanm: bad blend grid", false);
        const uint32_t n = s.group[0] * s.group[1];
        if (s.grid % 2 != 0 || !detail::blob_ok(s.grid, uint64_t(n) * 2, bs) || !kept(s.grid, uint64_t(n) * 2))
            return (*err = "vanm: grid out of range", false);
        for (uint32_t k = 0; k < n; ++k)
            if (v->grid(s)[k] >= h->anims.count) return (*err = "vanm: grid animation out of range", false);
        for (int k = 0; k < 2; ++k)
            if (s.param[k] < -1 || s.param[k] >= int32_t(h->pose_params.count)) return (*err = "vanm: bad pose parameter", false);
        if (!detail::range(s.event_first, s.event_count, h->events.count) || !detail::range(s.layer_first, s.layer_count, h->layers.count))
            return (*err = "vanm: bad event/layer range", false);
        if (s.bone_weights != kNone &&
            (s.bone_weights % 4 != 0 || !detail::blob_ok(s.bone_weights, uint64_t(nb) * 4, bs) || !kept(s.bone_weights, uint64_t(nb) * 4)))
            return (*err = "vanm: bone weights out of range", false);
        if (s.pose_keys % 4 != 0 || !detail::blob_ok(s.pose_keys, uint64_t(s.group[0] + s.group[1]) * 4, bs) ||
            !kept(s.pose_keys, uint64_t(s.group[0] + s.group[1]) * 4))
            return (*err = "vanm: pose keys out of range", false);
        if (s.cycle_pose < -1 || s.cycle_pose >= int32_t(h->pose_params.count)) return (*err = "vanm: bad cycle pose parameter", false);
    }
    for (uint32_t i = 0; i < h->events.count; ++i)
        if (!detail::str_ok(v->events[i].name, ss, sp) || !detail::str_ok(v->events[i].options, ss, sp))
            return (*err = "vanm: bad event", false);
    for (uint32_t i = 0; i < h->layers.count; ++i)
        // v0.66.6 a layer that is ramped by the cycle has any number for its pose parameter (the rescue vehicles', 0 with
        // none in the model): only what is used counts.
        if (v->layers[i].sequence < -1 || v->layers[i].sequence >= int32_t(h->sequences.count) ||
            ((v->layers[i].flags & VANML_POSE) && (v->layers[i].pose < -1 || v->layers[i].pose >= int32_t(h->pose_params.count))))
            return (*err = "vanm: bad layer", false);
    for (uint32_t i = 0; i < h->pose_params.count; ++i)
        if (!detail::str_ok(v->pose_params[i].name, ss, sp)) return (*err = "vanm: bad pose parameter name", false);
    return true;
}

}  // namespace vchrfmt
