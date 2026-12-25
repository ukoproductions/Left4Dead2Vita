// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "studio.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace studio {

namespace {

// Bounds-checked little-endian reader (same contract as mdl.cpp's).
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
    int16_t i16(size_t off) { return get<int16_t>(off); }
    uint8_t u8(size_t off) { return get<uint8_t>(off); }
    float f32(size_t off) { return get<float>(off); }
    mdl::Vec3 vec(size_t off) { return {f32(off), f32(off + 4), f32(off + 8)}; }
    bool has(size_t off, size_t n) const { return off <= b.size() && b.size() - off >= n; }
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
    // String at a struct-relative offset (0 = empty).
    std::string rstr(size_t base, int32_t off) {
        if (off == 0) return {};
        const long long p = static_cast<long long>(base) + off;
        if (p < 0 || static_cast<unsigned long long>(p) >= b.size()) {
            ok = false;
            return {};
        }
        return str(static_cast<size_t>(p));
    }
};

bool rel(size_t base, long long off, size_t size, size_t* out) {
    const long long p = static_cast<long long>(base) + off;
    if (p < 0 || static_cast<unsigned long long>(p) > size) return false;
    *out = static_cast<size_t>(p);
    return true;
}

// studiohdr_t
constexpr size_t kHdrNumLocalAnim = 180, kHdrLocalAnimIndex = 184, kHdrNumLocalSeq = 188, kHdrLocalSeqIndex = 192,
                 kHdrNumAttach = 240, kHdrAttachIndex = 244, kHdrNumPose = 300, kHdrPoseIndex = 304,
                 kHdrNumInclude = 336, kHdrIncludeIndex = 340, kHdrNumAnimBlocks = 352, kHdrAnimBlockIndex = 356;
constexpr size_t kAnimDescSize = 100, kSeqDescSize = 212, kEventSize = 80, kPoseSize = 20, kAttachSize = 92,
                 kIncludeSize = 8, kMovementSize = 44, kAutoLayerSize = 24;
// mstudioanim_t flags
constexpr uint8_t kRawPos = 0x01, kRawRot = 0x02, kAnimPos = 0x04, kAnimRot = 0x08, kDelta = 0x10, kRawRot2 = 0x20;
constexpr uint32_t kStudioDelta = 0x4, kStudioFrameAnim = 0x40;

// One of the two places animation bytes live: the .mdl itself or the .ani.
struct Source {
    const std::vector<uint8_t>* bytes = nullptr;
    size_t start = 0;  // mstudioanim_t list start
};

// ExtractAnimValue (bone_setup.cpp): run-length-encoded shorts. `p` is the stream start.
bool extract(Buf& f, size_t p, int frame, float scale, float* out) {
    int k = frame;
    for (int guard = 0; guard < 100000; ++guard) {
        if (!f.has(p, 2)) return false;
        const int valid = f.u8(p), total = f.u8(p + 1);
        if (total == 0) {  // ran off the end: the engine asserts and returns 0
            *out = 0;
            return true;
        }
        if (total > k) {
            const size_t v = p + 2 * static_cast<size_t>(valid > k ? k + 1 : valid);
            if (!f.has(v, 2)) return false;
            *out = static_cast<float>(f.i16(v)) * scale;
            return true;
        }
        k -= total;
        p += 2 * static_cast<size_t>(valid + 1);
    }
    return false;
}

// Value pointer: 3 shorts, each an offset from the pointer itself (0 = channel is zero).
bool extract3(Buf& f, size_t ptr, int frame, const mdl::Vec3& scale, float out[3]) {
    const float sc[3] = {static_cast<float>(scale.x), static_cast<float>(scale.y), static_cast<float>(scale.z)};
    for (int j = 0; j < 3; ++j) {
        const int16_t off = f.i16(ptr + 2 * static_cast<size_t>(j));
        if (!f.ok) return false;
        if (off == 0) {
            out[j] = 0;
            continue;
        }
        size_t p;
        if (!rel(ptr, off, f.b.size(), &p) || !extract(f, p, frame, sc[j], &out[j])) return false;
    }
    return true;
}

// Decodes frame `frame` of the mstudioanim_t list at `start` into rot/pos (prefilled with
// the defaults for bones the list does not mention).
bool decode_frame(const std::vector<uint8_t>& bytes, size_t start, int frame, const std::vector<mdl::Bone>& bones,
                  Quat* rot, mdl::Vec3* pos, std::string* err) {
    Buf f{bytes};
    size_t a = start;
    for (size_t guard = 0; guard <= bones.size() + 1; ++guard) {
        if (!f.has(a, 4)) return (*err = "anim data out of range", false);
        const int bone = f.u8(a), flags = f.u8(a + 1);
        const int16_t next = f.i16(a + 2);
        // [SDK] bone 255 matches no bone: an empty list (e.g. doormain01's handle idle).
        if (bone == 255) return true;
        if (static_cast<size_t>(bone) >= bones.size()) return (*err = "anim bone out of range", false);
        const mdl::Bone& B = bones[static_cast<size_t>(bone)];
        const bool delta = (flags & kDelta) != 0;
        const size_t d = a + 4;
        // Rotation.
        size_t rot_size = 0;
        if (flags & kRawRot) {
            if (!f.has(d, 6)) return (*err = "quat48 out of range", false);
            rot[bone] = quat48(bytes.data() + d);
            rot_size = 6;
        } else if (flags & kRawRot2) {
            if (!f.has(d, 8)) return (*err = "quat64 out of range", false);
            rot[bone] = quat64(bytes.data() + d);
            rot_size = 8;
        } else if (flags & kAnimRot) {
            float e[3];
            if (!extract3(f, d, frame, B.rot_scale, e)) return (*err = "rotation stream out of range", false);
            mdl::Vec3 ang{e[0], e[1], e[2]};
            if (!delta) ang = {ang.x + B.rot.x, ang.y + B.rot.y, ang.z + B.rot.z};
            rot[bone] = angle_quat(ang);
            rot_size = 6;
        } else {
            rot[bone] = delta ? Quat{0, 0, 0, 1} : Quat{B.quat[0], B.quat[1], B.quat[2], B.quat[3]};
        }
        // Position.
        const size_t pp = d + rot_size;
        if (flags & kRawPos) {
            if (!f.has(pp, 6)) return (*err = "vector48 out of range", false);
            pos[bone] = vector48(bytes.data() + pp);
        } else if (flags & kAnimPos) {
            float e[3];
            if (!extract3(f, pp, frame, B.pos_scale, e)) return (*err = "position stream out of range", false);
            pos[bone] = delta ? mdl::Vec3{e[0], e[1], e[2]} : mdl::Vec3{e[0] + B.pos.x, e[1] + B.pos.y, e[2] + B.pos.z};
        } else {
            pos[bone] = delta ? mdl::Vec3{0, 0, 0} : B.pos;
        }
        if (next == 0) return true;
        if (next < 0 || !rel(a, next, bytes.size(), &a)) return (*err = "anim next out of range", false);
    }
    *err = "anim bone list does not terminate";
    return false;
}

// mstudio_frame_anim_t (STUDIO_FRAMEANIM, used by every L4D2 infected animation): a header
// {constantsoffset, frameoffset, framelength, unused[3]}, one flag byte per bone, constants
// (per flagged bone: Quaternion48 then Vector48) and fixed-size frame records (per animated
// bone: Quaternion48, then Vector48 or a full float Vector).
constexpr uint8_t kFrameRawPos = 0x01, kFrameRawRot = 0x02, kFrameAnimPos = 0x04, kFrameAnimRot = 0x08,
                  kFrameFullAnimPos = 0x10, kFrameFullRawPos = 0x20, kFrameRawRot2 = 0x40, kFrameAnimRot2 = 0x80;

bool decode_frame_anim(const std::vector<uint8_t>& bytes, size_t start, int frame, const std::vector<mdl::Bone>& bones,
                       Quat* rot, mdl::Vec3* pos, std::string* err) {
    Buf f{bytes};
    const size_t nb = bones.size();
    const int32_t coff = f.i32(start), foff = f.i32(start + 4), flen = f.i32(start + 8);
    size_t c, fr;
    if (!f.ok || !f.has(start + 24, nb) || flen < 0 || !rel(start, coff, bytes.size(), &c) ||
        !rel(start, foff + static_cast<long long>(frame) * flen, bytes.size(), &fr) || !f.has(fr, static_cast<size_t>(flen)))
        return (*err = "frame animation header out of range", false);
    const size_t frame_end = fr + static_cast<size_t>(flen);
    for (size_t b = 0; b < nb; ++b) {
        const uint8_t fl = f.u8(start + 24 + b);
        // Each source (constants c, frame record fr) is consumed in the order rotation, position.
        auto take = [&](size_t* p, size_t n, bool frame_data) -> const uint8_t* {
            if (frame_data ? *p + n > frame_end : !f.has(*p, n)) return nullptr;
            const uint8_t* r = bytes.data() + *p;
            *p += n;
            return r;
        };
        const uint8_t* q = nullptr;
        if (fl & kFrameRawRot) {
            if (!(q = take(&c, 6, false))) return (*err = "frame constants out of range", false);
            rot[b] = quat48(q);
        } else if (fl & kFrameRawRot2) {
            if (!(q = take(&c, 6, false))) return (*err = "frame constants out of range", false);
            rot[b] = quat48s(q);
        } else if (fl & kFrameAnimRot) {
            if (!(q = take(&fr, 6, true))) return (*err = "frame record overrun", false);
            rot[b] = quat48(q);
        } else if (fl & kFrameAnimRot2) {
            if (!(q = take(&fr, 6, true))) return (*err = "frame record overrun", false);
            rot[b] = quat48s(q);
        }
        if (fl & kFrameRawPos) {
            if (!(q = take(&c, 6, false))) return (*err = "frame constants out of range", false);
            pos[b] = vector48(q);
        } else if (fl & kFrameFullRawPos) {
            if (!(q = take(&c, 12, false))) return (*err = "frame constants out of range", false);
            pos[b] = f.vec(static_cast<size_t>(q - bytes.data()));
        } else if (fl & kFrameAnimPos) {
            if (!(q = take(&fr, 6, true))) return (*err = "frame record overrun", false);
            pos[b] = vector48(q);
        } else if (fl & kFrameFullAnimPos) {
            if (!(q = take(&fr, 12, true))) return (*err = "frame record overrun", false);
            pos[b] = f.vec(static_cast<size_t>(q - bytes.data()));
        }
    }
    if (fr != frame_end) return (*err = "frame record length mismatch", false);
    return true;
}

}  // namespace

float half_to_float(uint16_t h) {
    const uint32_t sign = (h >> 15) & 1, exp = (h >> 10) & 0x1f, man = h & 0x3ff;
    float v;
    if (exp == 0)
        v = std::ldexp(static_cast<float>(man), -24);
    else if (exp == 31)
        v = man ? NAN : INFINITY;
    else
        v = std::ldexp(static_cast<float>(man | 0x400), static_cast<int>(exp) - 25);
    return sign ? -v : v;
}

mdl::Vec3 vector48(const uint8_t* p) {
    uint16_t c[3];
    std::memcpy(c, p, 6);
    return {half_to_float(c[0]), half_to_float(c[1]), half_to_float(c[2])};
}

static Quat finish(float x, float y, float z, bool wneg) {
    const float w = std::sqrt(std::max(0.0f, 1.0f - x * x - y * y - z * z));
    return {x, y, z, wneg ? -w : w};
}

Quat quat48(const uint8_t* p) {
    uint16_t c[3];
    std::memcpy(c, p, 6);
    const float x = (static_cast<int>(c[0]) - 32768) * (1.0f / 32768.0f);
    const float y = (static_cast<int>(c[1]) - 32768) * (1.0f / 32768.0f);
    const float z = (static_cast<int>(c[2] & 0x7fff) - 16384) * (1.0f / 16384.0f);
    return finish(x, y, z, (c[2] >> 15) != 0);
}

// Quaternion48S ("sorted", STUDIO_FRAME_ANIM_ROT2 / CONST_ROT2): the three smallest
// components a, b, c as 15-bit values (offset 16384, scale 1/23168 so +-sqrt(1/2) fits), stored
// consecutively (mod 4) from slot `offset`; the largest is rebuilt at slot offset+3. The spare
// top bits hold offset (word 0 = high bit, word 1 = low bit) and the largest's sign (word 2).
// Bit assignment confirmed on hulk/witch data: it is the only one of 96 candidates that makes
// every looping sequence close and every frame-to-frame step continuous.
Quat quat48s(const uint8_t* p) {
    uint16_t w[3];
    std::memcpy(w, p, 6);
    const int offset = ((w[0] >> 15) << 1) | (w[1] >> 15);
    const bool neg = (w[2] >> 15) != 0;
    const float k = 1.0f / 23168.0f;
    float q[4];
    float sum = 0;
    for (int i = 0; i < 3; ++i) {
        const float v = static_cast<float>(static_cast<int>(w[i] & 0x7fff) - 16384) * k;
        q[(offset + i) & 3] = v;
        sum += v * v;
    }
    const float l = std::sqrt(std::max(0.0f, 1.0f - sum));
    q[(offset + 3) & 3] = neg ? -l : l;
    return {q[0], q[1], q[2], q[3]};
}

void encode_quat48s(const Quat& q, uint8_t out[6]) {
    int L = 0;
    for (int i = 1; i < 4; ++i)
        if (std::fabs(q[i]) > std::fabs(q[L])) L = i;
    const int offset = (L + 1) & 3;
    uint16_t w[3];
    for (int i = 0; i < 3; ++i) {
        const long v = std::lround(q[(offset + i) & 3] * 23168.0f) + 16384;
        w[i] = static_cast<uint16_t>(std::clamp<long>(v, 0, 0x7fff));
    }
    w[0] = static_cast<uint16_t>(w[0] | ((offset >> 1) << 15));
    w[1] = static_cast<uint16_t>(w[1] | ((offset & 1) << 15));
    w[2] = static_cast<uint16_t>(w[2] | ((q[L] < 0 ? 1 : 0) << 15));
    std::memcpy(out, w, 6);
}

Quat quat64(const uint8_t* p) {
    uint64_t v;
    std::memcpy(&v, p, 8);
    const auto comp = [](uint64_t c) { return (static_cast<double>(c) - 1048576.0) * (1.0 / 1048576.5); };
    const float x = static_cast<float>(comp(v & 0x1fffff));
    const float y = static_cast<float>(comp((v >> 21) & 0x1fffff));
    const float z = static_cast<float>(comp((v >> 42) & 0x1fffff));
    return finish(x, y, z, (v >> 63) != 0);
}

// mathlib AngleQuaternion(RadianEuler): x = roll, y = pitch, z = yaw.
Quat angle_quat(const mdl::Vec3& a) {
    const float sr = std::sin(a.x * 0.5f), cr = std::cos(a.x * 0.5f);
    const float sp = std::sin(a.y * 0.5f), cp = std::cos(a.y * 0.5f);
    const float sy = std::sin(a.z * 0.5f), cy = std::cos(a.z * 0.5f);
    const float srXcp = sr * cp, crXsp = cr * sp, crXcp = cr * cp, srXsp = sr * sp;
    return {srXcp * cy - crXsp * sy, crXsp * cy + srXcp * sy, crXcp * sy - srXsp * cy, crXcp * cy + srXsp * sy};
}

Mat34 quat_matrix(const Quat& q, const mdl::Vec3& pos) {
    // mathlib QuaternionMatrix.
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    Mat34 r;
    r.m[0][0] = 1 - 2 * y * y - 2 * z * z;
    r.m[1][0] = 2 * x * y + 2 * w * z;
    r.m[2][0] = 2 * x * z - 2 * w * y;
    r.m[0][1] = 2 * x * y - 2 * w * z;
    r.m[1][1] = 1 - 2 * x * x - 2 * z * z;
    r.m[2][1] = 2 * y * z + 2 * w * x;
    r.m[0][2] = 2 * x * z + 2 * w * y;
    r.m[1][2] = 2 * y * z - 2 * w * x;
    r.m[2][2] = 1 - 2 * x * x - 2 * y * y;
    r.m[0][3] = static_cast<float>(pos.x);
    r.m[1][3] = static_cast<float>(pos.y);
    r.m[2][3] = static_cast<float>(pos.z);
    return r;
}

Mat34 concat(const Mat34& a, const Mat34& b) {
    Mat34 r;
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 4; ++j)
            r.m[i][j] = a.m[i][0] * b.m[0][j] + a.m[i][1] * b.m[1][j] + a.m[i][2] * b.m[2][j];
        r.m[i][3] += a.m[i][3];
    }
    return r;
}

mdl::Vec3 transform(const Mat34& m, const mdl::Vec3& p) {
    const float x = static_cast<float>(p.x), y = static_cast<float>(p.y), z = static_cast<float>(p.z);
    return {m.m[0][0] * x + m.m[0][1] * y + m.m[0][2] * z + m.m[0][3], m.m[1][0] * x + m.m[1][1] * y + m.m[1][2] * z + m.m[1][3],
            m.m[2][0] * x + m.m[2][1] * y + m.m[2][2] * z + m.m[2][3]};
}

void pose_to_model(const std::vector<mdl::Bone>& bones, const Quat* rot, const mdl::Vec3* pos, std::vector<Mat34>* out) {
    out->resize(bones.size());
    for (size_t b = 0; b < bones.size(); ++b) {
        const Mat34 local = quat_matrix(rot[b], pos[b]);
        const int p = bones[b].parent;
        (*out)[b] = p >= 0 ? concat((*out)[static_cast<size_t>(p)], local) : local;
    }
}

Mat34 skin_matrix(const Mat34& model_pose, const mdl::Bone& bone) {
    Mat34 inv;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 4; ++j) inv.m[i][j] = bone.pose_to_bone[i][j];
    return concat(model_pose, inv);
}

bool parse(const std::vector<uint8_t>& mdl_bytes, const std::vector<uint8_t>& ani, Library* out, std::string* err, bool decode) {
    std::string dummy;
    if (!err) err = &dummy;
    auto fail = [&](const std::string& why) {
        *err = why;
        return false;
    };
    const std::string keep_path = out->path;
    *out = Library();
    out->path = keep_path;
    out->ani_bytes = ani.size();
    if (!mdl::parse_bones(mdl_bytes, &out->bones, err)) return false;
    Buf h{mdl_bytes};
    const size_t size = mdl_bytes.size();

    // Include models.
    const int ninc = h.i32(kHdrNumInclude);
    if (ninc < 0 || ninc > 64) return fail("bad include count");
    for (int i = 0; i < ninc; ++i) {
        const size_t o = static_cast<size_t>(h.i32(kHdrIncludeIndex)) + static_cast<size_t>(i) * kIncludeSize;
        out->includes.push_back(h.rstr(o, h.i32(o + 4)));
    }
    // Pose parameters.
    const int npose = h.i32(kHdrNumPose);
    if (npose < 0 || npose > 64) return fail("bad pose parameter count");
    for (int i = 0; i < npose; ++i) {
        const size_t o = static_cast<size_t>(h.i32(kHdrPoseIndex)) + static_cast<size_t>(i) * kPoseSize;
        PoseParam p;
        p.name = h.rstr(o, h.i32(o));
        p.start = h.f32(o + 8);
        p.end = h.f32(o + 12);
        p.loop = h.f32(o + 16);
        out->pose_params.push_back(p);
    }
    // Attachments.
    const int natt = h.i32(kHdrNumAttach);
    if (natt < 0 || natt > 512) return fail("bad attachment count");
    for (int i = 0; i < natt; ++i) {
        const size_t o = static_cast<size_t>(h.i32(kHdrAttachIndex)) + static_cast<size_t>(i) * kAttachSize;
        Attachment a;
        a.name = h.rstr(o, h.i32(o));
        a.bone = h.i32(o + 8);
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 4; ++c) a.local[r][c] = h.f32(o + 12 + static_cast<size_t>(r * 4 + c) * 4);
        out->attachments.push_back(a);
    }
    // Hitboxes (set 0) [SDK]: studiohdr numhitboxsets 172, hitboxsetindex 176; a set is
    // {name, count, index} (12 bytes, index relative to the set); a box is 68 bytes.
    {
        const int nsets = h.i32(172);
        if (nsets > 0 && nsets < 64) {
            const size_t so = static_cast<size_t>(h.i32(176));
            const int nbox = h.i32(so + 4);
            if (nbox > 0 && nbox < 1024)
                for (int i = 0; i < nbox; ++i) {
                    const size_t o = so + static_cast<size_t>(h.i32(so + 8)) + static_cast<size_t>(i) * 68;
                    Hitbox b;
                    b.bone = h.i32(o);
                    b.group = h.i32(o + 4);
                    for (int k = 0; k < 3; ++k) {
                        b.mins[k] = h.f32(o + 8 + static_cast<size_t>(k) * 4);
                        b.maxs[k] = h.f32(o + 20 + static_cast<size_t>(k) * 4);
                    }
                    out->hitboxes.push_back(b);
                }
        }
    }
    if (!h.ok) return fail("header tables out of range");

    // Animation blocks (offsets into the .ani).
    const int nblocks = h.i32(kHdrNumAnimBlocks);
    if (nblocks < 0 || nblocks > 100000) return fail("bad animation block count");
    std::vector<std::pair<int32_t, int32_t>> blocks;
    for (int i = 0; i < nblocks; ++i) {
        const size_t o = static_cast<size_t>(h.i32(kHdrAnimBlockIndex)) + static_cast<size_t>(i) * 8;
        blocks.emplace_back(h.i32(o), h.i32(o + 4));
    }
    if (!h.ok) return fail("animation block table out of range");

    // Animation descriptions.
    const int nanim = h.i32(kHdrNumLocalAnim);
    if (nanim < 0 || nanim > 100000) return fail("bad animation count");
    const size_t nb = out->bones.size();
    for (int i = 0; i < nanim; ++i) {
        const size_t o = static_cast<size_t>(h.i32(kHdrLocalAnimIndex)) + static_cast<size_t>(i) * kAnimDescSize;
        Animation A;
        A.name = h.rstr(o, h.i32(o + 4));
        A.fps = h.f32(o + 8);
        A.flags = static_cast<uint32_t>(h.i32(o + 12));
        A.frames = h.i32(o + 16);
        const int nmove = h.i32(o + 20);
        const int32_t move_index = h.i32(o + 24);
        const int block = h.i32(o + 52);
        const int32_t index = h.i32(o + 56);
        const int32_t section_index = h.i32(o + 80);
        const int section_frames = h.i32(o + 84);
        if (!h.ok) return fail("animation description out of range");
        if (A.frames <= 0 || A.frames > 100000) return fail("bad frame count in " + A.name);
        if (nmove < 0 || nmove > 1024) return fail("bad movement count in " + A.name);
        for (int m = 0; m < nmove; ++m) {
            size_t mo;
            if (!rel(o, static_cast<long long>(move_index) + static_cast<long long>(m) * kMovementSize, size, &mo))
                return fail("movement out of range");
            Movement mv;
            mv.end_frame = h.i32(mo);
            mv.flags = static_cast<uint32_t>(h.i32(mo + 4));
            mv.v0 = h.f32(mo + 8);
            mv.v1 = h.f32(mo + 12);
            mv.angle = h.f32(mo + 16);
            mv.vector = h.vec(mo + 20);
            mv.position = h.vec(mo + 32);
            A.movements.push_back(mv);
        }
        if (!h.ok) return fail("movement out of range");

        if (decode) {
            // Locates the mstudioanim_t list for one (block, index) pair relative to the desc.
            auto locate = [&](int blk, int32_t idx, Source* s) -> bool {
                if (blk == 0) {
                    s->bytes = &mdl_bytes;
                    return rel(o, idx, size, &s->start);
                }
                if (blk < 0 || blk >= nblocks || ani.empty()) return false;
                const auto& bl = blocks[static_cast<size_t>(blk)];
                s->bytes = &ani;
                if (!rel(static_cast<size_t>(std::max(0, bl.first)), idx, ani.size(), &s->start)) return false;
                return s->start < static_cast<size_t>(bl.second);
            };
            A.rot.resize(static_cast<size_t>(A.frames) * nb);
            A.pos.resize(static_cast<size_t>(A.frames) * nb);
            const bool adelta = (A.flags & kStudioDelta) != 0;
            for (int fr = 0; fr < A.frames; ++fr) {
                Quat* R = &A.rot[static_cast<size_t>(fr) * nb];
                mdl::Vec3* P = &A.pos[static_cast<size_t>(fr) * nb];
                for (size_t b = 0; b < nb; ++b) {
                    R[b] = adelta ? Quat{0, 0, 0, 1} : Quat{out->bones[b].quat[0], out->bones[b].quat[1], out->bones[b].quat[2], out->bones[b].quat[3]};
                    P[b] = adelta ? mdl::Vec3{0, 0, 0} : out->bones[b].pos;
                }
                // mstudioanimdesc_t::pAnim: long animations are split into sections; the last
                // frame of a sectioned animation is stored on its own after the last section.
                int blk = block, local = fr;
                int32_t idx = index;
                if (section_frames > 0) {
                    int section;
                    if (A.frames > section_frames && fr == A.frames - 1) {
                        local = 0;
                        section = A.frames / section_frames + 1;
                    } else {
                        section = fr / section_frames;
                        local = fr - section * section_frames;
                    }
                    size_t so;
                    if (!rel(o, static_cast<long long>(section_index) + static_cast<long long>(section) * 8, size, &so) ||
                        !h.has(so, 8))
                        return fail("animation section out of range in " + A.name);
                    blk = h.i32(so);
                    idx = h.i32(so + 4);
                }
                Source src;
                if (!locate(blk, idx, &src)) return fail("animation data not found for " + A.name + (ani.empty() && blk ? " (no .ani)" : ""));
                const bool ok = (A.flags & kStudioFrameAnim) ? decode_frame_anim(*src.bytes, src.start, local, out->bones, R, P, err)
                                                             : decode_frame(*src.bytes, src.start, local, out->bones, R, P, err);
                if (!ok) return fail(*err + " in " + A.name);
            }
        }
        out->anims.push_back(std::move(A));
    }

    // Sequences.
    const int nseq = h.i32(kHdrNumLocalSeq);
    if (nseq < 0 || nseq > 100000) return fail("bad sequence count");
    for (int i = 0; i < nseq; ++i) {
        const size_t o = static_cast<size_t>(h.i32(kHdrLocalSeqIndex)) + static_cast<size_t>(i) * kSeqDescSize;
        Sequence S;
        S.label = h.rstr(o, h.i32(o + 4));
        S.activity = h.rstr(o, h.i32(o + 8));
        S.flags = static_cast<uint32_t>(h.i32(o + 12));
        S.activity_weight = h.i32(o + 20);
        const int nev = h.i32(o + 24);
        const int32_t ev_index = h.i32(o + 28);
        const int32_t anim_index = h.i32(o + 60);
        for (int k = 0; k < 2; ++k) {
            S.group[k] = h.i32(o + 68 + 4 * static_cast<size_t>(k));
            S.param[k] = h.i32(o + 76 + 4 * static_cast<size_t>(k));
            S.param_start[k] = h.f32(o + 84 + 4 * static_cast<size_t>(k));
            S.param_end[k] = h.f32(o + 92 + 4 * static_cast<size_t>(k));
        }
        S.fade_in = h.f32(o + 104);
        S.fade_out = h.f32(o + 108);
        const int nlayers = h.i32(o + 148);
        const int32_t layer_index = h.i32(o + 152);
        const int32_t weight_index = h.i32(o + 156);
        const int32_t posekey_index = h.i32(o + 160);
        S.cycle_pose = (S.flags & 0x80) ? h.i32(o + 180) : -1;
        if (!h.ok) return fail("sequence out of range");
        // v0.45: a sequence with an empty blend grid (0 x 0: Francis's InjuredIdlenoise, Louis's
        // Idlenoise) plays nothing. Kept so the sequence indices stay the same, as one cell of
        // animation 0 with every bone weight 0, which adds nothing to a pose.
        const bool empty_grid = S.group[0] == 0 && S.group[1] == 0;
        if (empty_grid) S.group[0] = S.group[1] = 1;
        if (S.group[0] < 1 || S.group[1] < 1 || S.group[0] * S.group[1] > 1024) return fail("bad blend grid in " + S.label + " (" + std::to_string(S.group[0]) + "x" + std::to_string(S.group[1]) + ")");
        for (int k = 0; k < S.group[0] * S.group[1] && !empty_grid; ++k) {
            size_t ao;
            if (!rel(o, static_cast<long long>(anim_index) + 2LL * k, size, &ao)) return fail("blend grid out of range");
            const int a = h.i16(ao);
            if (a < 0 || a >= nanim) return fail("blend grid animation out of range in " + S.label);
            S.anims.push_back(a);
        }
        if (nev < 0 || nev > 1024) return fail("bad event count in " + S.label);
        for (int k = 0; k < nev; ++k) {
            size_t eo;
            if (!rel(o, static_cast<long long>(ev_index) + static_cast<long long>(k) * kEventSize, size, &eo))
                return fail("event out of range");
            Event e;
            e.cycle = h.f32(eo);
            e.id = h.i32(eo + 4);
            if (h.has(eo + 12, 64)) {
                char opt[65] = {};
                std::memcpy(opt, mdl_bytes.data() + eo + 12, 64);
                e.options = opt;
            }
            e.name = h.rstr(eo, h.i32(eo + 76));
            S.events.push_back(e);
        }
        if (nlayers < 0 || nlayers > 64) return fail("bad layer count in " + S.label);
        for (int k = 0; k < nlayers; ++k) {
            size_t lo;
            if (!rel(o, static_cast<long long>(layer_index) + static_cast<long long>(k) * kAutoLayerSize, size, &lo))
                return fail("auto layer out of range");
            Sequence::Layer L;
            L.sequence = h.i16(lo);
            L.pose = h.i16(lo + 2);
            L.flags = static_cast<uint32_t>(h.i32(lo + 4));
            L.start = h.f32(lo + 8);
            L.peak = h.f32(lo + 12);
            L.tail = h.f32(lo + 16);
            L.end = h.f32(lo + 20);
            S.layers.push_back(L);
        }
        for (int k = 0; k < 2; ++k)
            for (int j = 0; j < S.group[k]; ++j) {
                float key = S.param_start[k];
                if (posekey_index != 0) {
                    size_t ko;
                    const long long at = posekey_index + 4LL * ((k ? S.group[0] : 0) + j);
                    if (!rel(o, at, size, &ko) || !h.has(ko, 4)) return fail("pose keys out of range in " + S.label);
                    key = h.f32(ko);
                } else if (S.group[k] > 1) {
                    key += (S.param_end[k] - S.param_start[k]) * float(j) / float(S.group[k] - 1);
                }
                S.pose_keys.push_back(key);
            }
        if (weight_index != 0) {
            size_t wo;
            if (!rel(o, weight_index, size, &wo) || !h.has(wo, 4 * nb)) return fail("bone weight list out of range");
            for (size_t b = 0; b < nb; ++b) S.bone_weights.push_back(h.f32(wo + 4 * b));
        }
        if (empty_grid) {
            if (nanim < 1) return fail("empty sequence " + S.label + " in a model without animations");
            S.anims.assign(1, 0);
            S.bone_weights.assign(nb, 0.f);
        }
        if (!h.ok) return fail("sequence data out of range");
        out->sequences.push_back(std::move(S));
    }
    return true;
}

bool load(const gamefs::GameFS& fs, const std::string& mdl_path, Library* out, std::string* err, bool decode) {
    std::string p = mdl_path;
    std::transform(p.begin(), p.end(), p.begin(), [](unsigned char c) { return static_cast<char>(c == '\\' ? '/' : std::tolower(c)); });
    if (p.size() < 4 || p.compare(p.size() - 4, 4, ".mdl") != 0) {
        if (err) *err = "not a .mdl path";
        return false;
    }
    std::vector<uint8_t> m, a;
    if (!fs.read(p, m)) {
        if (err) *err = "missing " + p;
        return false;
    }
    fs.read(p.substr(0, p.size() - 4) + ".ani", a);  // optional
    out->path = p;
    return parse(m, a, out, err, decode);
}

}  // namespace studio
