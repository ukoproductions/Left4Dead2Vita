// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "pixel_vis.h"
#include "shader_cache.h"

#include <math.h>
#include <string.h>
#include <vitaGL.h>

#include "../platform/log.h"
#include "../platform/timer.h"

namespace render {

namespace {

// [Data] materials/engine/occlusionproxy.vmt: the Occlusion shader, black, $writez 0, $nofog;
// nothing reaches the screen (colour writes off here), only the query counts.
const char* kVs =
    "void main(float3 aPosition, uniform float4x4 uVP, float4 out gl_Position : POSITION)\n"
    "{\n"
    "    gl_Position = mul(float4(aPosition, 1.0), uVP);\n"
    "}\n";
const char* kFs =
    "float4 main() : COLOR\n"
    "{\n"
    "    return float4(0.0, 0.0, 0.0, 0.0);\n"
    "}\n";

// The proxy's four triangles from its centre (pixel_vis_math.h Proxy).
const uint16_t kIdx[12] = {0, 1, 2, 0, 2, 3, 0, 3, 4, 0, 4, 1};

}  // namespace

bool PixelVis::init() {
    GLuint vs = compile_shader(GL_CG_VERTEX_SHADER_EXT, kVs, "pixel visibility vertex");
    GLuint fs = compile_shader(GL_CG_FRAGMENT_SHADER_EXT, kFs, "pixel visibility fragment");
    if (!vs || !fs) return false;
    prog_ = glCreateProgram();
    glAttachShader(prog_, vs);
    glAttachShader(prog_, fs);
    glBindAttribLocation(prog_, 0, "aPosition");
    glLinkProgram(prog_);
    GLint ok = 0;
    glGetProgramiv(prog_, GL_LINK_STATUS, &ok);
    if (!ok) {
        LOGI("pixel visibility program link failed");
        return false;
    }
    u_vp_ = glGetUniformLocation(prog_, "uVP");
    ready_ = true;
#ifdef L4D2VITA_ONLINE_TEST
    counts_nothing_ = true;  // as on a Vita: the emulator counts, and what a Vita does would never be tried
#endif
    return true;
}

void PixelVis::begin_frame(float frametime, const float eye[3]) {
    ++frame_;
    frametime_ = frametime;
    memcpy(eye_, eye, sizeof eye_);
    if (!parallel_ || !sight_) return;
    ask_.clear();
    for (size_t i = 0; i < sets_.size(); ++i)
        if (sets_[i].last_used == frame_ - 1 && (sets_[i].pair < 0 || counts_nothing_)) ask_.push_back(static_cast<int>(i));
    if (ask_.size() < 2) return;
    parallel_(jobs_, static_cast<int>(ask_.size()), [](void* me, int k, int) {
        PixelVis& v = *static_cast<PixelVis*>(me);
        Set& s = v.sets_[static_cast<size_t>(v.ask_[static_cast<size_t>(k)])];
        s.clear = v.sight_to(s.pos);
        s.seen_in = v.frame_;
    }, this);
}

// [SDK] PixelVisibility_FractionVisible without hardware queries: GlowSightDistance with a trace from the view origin,
// stopped 4 units short; 1 when clear, else 0.
float PixelVis::sight_to(const float at[3]) const {
    const float d[3] = {at[0] - eye_[0], at[1] - eye_[1], at[2] - eye_[2]};
    const float len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (!(len > 0.f)) return 0.f;
    float end[3] = {at[0], at[1], at[2]};
    if (len > 4.f)
        for (int k = 0; k < 3; ++k) end[k] -= d[k] / len * 4.f;
    return !sight_ || sight_(eye_, end, sight_user_) ? 1.f : 0.f;
}

int PixelVis::find(uint32_t key) const {
    for (size_t i = 0; i < sets_.size(); ++i)
        if (sets_[i].key == key) return static_cast<int>(i);
    return -1;
}

bool PixelVis::pair_ready(const Pair& p) const {
    GLuint a = 0, b = 0;
    glGetQueryObjectuiv(p.vis, GL_QUERY_RESULT_AVAILABLE, &a);
    glGetQueryObjectuiv(p.count, GL_QUERY_RESULT_AVAILABLE, &b);
    return a && b;
}

int PixelVis::take_pair() {
    // A freed pair is reused once the GPU is done with its last test (vitaGL clears a query's
    // count on the CPU when it begins, so one still being counted must not begin again). [Ours]
    for (size_t i = 0; i < pairs_.size(); ++i)
        if (!pairs_[i].used && pair_ready(pairs_[i])) {
            pairs_[i].used = true;
            return static_cast<int>(i);
        }
    if (pool_full_ || !ready_) return -1;
    GLuint ids[2] = {0, 0};
    glGenQueries(2, ids);
    if (!ids[0] || !ids[1]) {
        // vitaGL keeps 128 query records ([vitaGL source] MAX_QUERIES_NUM); the engine has no
        // such limit. Beyond it, its own answer without hardware queries.
        if (ids[0]) glDeleteQueries(1, &ids[0]);
        if (ids[1]) glDeleteQueries(1, &ids[1]);
        pool_full_ = true;
        LOGI("pixel visibility: no more query records (%u pairs); further points use the sight trace",
             static_cast<unsigned>(pairs_.size()));
        return -1;
    }
    Pair p;
    p.vis = ids[0];
    p.count = ids[1];
    p.used = true;
    pairs_.push_back(p);
    return static_cast<int>(pairs_.size() - 1);
}

float PixelVis::fraction(uint32_t key, const float origin[3], float size) {
    int i = find(key);
    if (i < 0) {
        Set s;
        s.key = key;
        s.size = size;
        s.rate = pixelvis::fade_rate(pixelvis::kFadeTime);
        s.pair = take_pair();
        sets_.push_back(s);
        i = static_cast<int>(sets_.size() - 1);
        if (sets_.size() > stats_.sets_peak) stats_.sets_peak = static_cast<uint32_t>(sets_.size());
    }
    Set& s = sets_[static_cast<size_t>(i)];
    s.last_used = frame_;
    const bool seen = s.seen_in == frame_ && memcmp(s.pos, origin, sizeof s.pos) == 0;
    memcpy(s.pos, origin, sizeof s.pos);
    if (s.pair < 0 || counts_nothing_) {
        ++stats_.no_query;
#ifdef L4D2VITA_ONLINE_TEST
        if (seen) {
            static uint32_t looks = 0, differ = 0;
            differ += s.clear != sight_to(origin);
            if (++looks % 5000 == 0) LOGI("sight check: %u looks, %u differ", static_cast<unsigned>(looks), static_cast<unsigned>(differ));
        }
#endif
        return seen ? s.clear : sight_to(origin);
    }
    int pixels = -1, possible = -1;
    if (!(s.q.flags & pixelvis::kRead) && s.q.frame_issued != -1) {
        const Pair& p = pairs_[static_cast<size_t>(s.pair)];
        if (pair_ready(p)) {
            GLuint v = 0, c = 0;
            glGetQueryObjectuiv(p.vis, GL_QUERY_RESULT, &v);  // ready: no wait
            glGetQueryObjectuiv(p.count, GL_QUERY_RESULT, &c);
            counted_ = counted_ || c != 0;
            if (pixelvis::unwritten(s.q, static_cast<int>(c))) {
                ++stats_.not_ready;
            } else {
                if (!counted_ && s.q.clip >= pixelvis::kSurelyDrawn && ++blank_ == pixelvis::kBlankSquares) {
                    counts_nothing_ = true;
                    LOGI("pixel visibility: this GPU counts no pixels; glows use the engine's sight trace");
                }
                pixels = static_cast<int>(v);
                possible = static_cast<int>(c);
            }
        } else {
            ++stats_.not_ready;
        }
    }
    const float f = pixelvis::read(s.q, pixels, possible, frametime_, s.rate);
    return f > 0.f ? f : 0.f;  // [Bin] 0x1015e3b0: at least 0
}

void PixelVis::end_view(const rmath::Mat4& vp, const float eye[3], const float right[3], const float up[3], int viewport_h) {
    if (!ready_ || sets_.empty() || counts_nothing_) return;
    const uint64_t t0 = plat::now_us();
    // The sets to test: used this frame or the last, with a query pair. One whose last test
    // the GPU has not finished is left for a later frame (see take_pair). [Ours]
    struct Item {
        size_t set;
        float share;
        bool skip;  // its last read failed: not drawn ([Bin] both passes)
    };
    static std::vector<Item> items;
    items.clear();
    verts_.clear();
    for (size_t i = 0; i < sets_.size(); ++i) {
        const Set& s = sets_[i];
        if (s.pair < 0 || frame_ - s.last_used > 1) continue;
        if (!(s.q.flags & pixelvis::kFailed) && !pair_ready(pairs_[static_cast<size_t>(s.pair)])) continue;
        Item it;
        it.set = i;
        it.skip = (s.q.flags & pixelvis::kFailed) != 0;
        pixelvis::Proxy px{};
        it.share = it.skip ? 0.f : pixelvis::proxy(vp, static_cast<float>(viewport_h), eye, right, up, s.pos, s.size, pixelvis::kAspect, &px);
        for (int v = 0; v < 5; ++v)
            for (int k = 0; k < 3; ++k) verts_.push_back(px.pt[v][k]);
        items.push_back(it);
    }
    if (items.empty()) return;

    glUseProgram(prog_);
    glUniformMatrix4fv(u_vp_, 1, GL_FALSE, vp.m);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    glEnableVertexAttribArray(0);
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glDepthMask(GL_FALSE);  // [Data] $writez 0
    glEnable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    // [Bin] 0x10088ae2: the counting pass with depth range 0..0.01 (in front of everything), then
    // the visible pass at the normal range; a proxy behind the camera is drawn in neither.
    for (int pass = 0; pass < 2; ++pass) {
        glDepthRangef(0.f, pass == 0 ? pixelvis::kCountDepthFar : 1.f);
        for (size_t n = 0; n < items.size(); ++n) {
            const Item& it = items[n];
            if (it.skip || it.share < 0.f) continue;
            const Pair& p = pairs_[static_cast<size_t>(sets_[it.set].pair)];
            const GLuint q = pass == 0 ? p.count : p.vis;
            glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), verts_.data() + n * 15);
            glBeginQuery(GL_SAMPLES_PASSED, q);
            glDrawElements(GL_TRIANGLES, 12, GL_UNSIGNED_SHORT, kIdx);
            glEndQuery(GL_SAMPLES_PASSED);
            ++stats_.issued;
        }
    }
    for (const Item& it : items) pixelvis::issued(sets_[it.set].q, frame_, it.skip, it.share);
    glDisableVertexAttribArray(0);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDepthMask(GL_TRUE);
    const float ms = static_cast<float>(plat::now_us() - t0) / 1000.f;
    stats_.end_view_ms += ms;
    if (ms > stats_.end_view_ms_max) stats_.end_view_ms_max = ms;
}

void PixelVis::end_scene() {
    for (size_t i = 0; i < sets_.size();) {
        if (frame_ - sets_[i].last_used > 1) {
            if (sets_[i].pair >= 0) pairs_[static_cast<size_t>(sets_[i].pair)].used = false;
            sets_[i] = sets_.back();
            sets_.pop_back();
        } else {
            ++i;
        }
    }
    stats_.sets = static_cast<uint32_t>(sets_.size());
}

PixelVis::Stats PixelVis::take_stats() {
    Stats s = stats_;
    s.counts = counted_ ? "the GPU counts" : counts_nothing_ ? "the GPU counts nothing" : "nothing counted yet";
    stats_.issued = stats_.no_query = stats_.not_ready = 0;
    stats_.end_view_ms = 0;
    stats_.end_view_ms_max = 0;
    stats_.sets_peak = static_cast<uint32_t>(sets_.size());
    return s;
}

}  // namespace render
