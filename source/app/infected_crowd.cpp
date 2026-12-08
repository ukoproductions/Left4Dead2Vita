#include "infected_crowd.h"

#include <math.h>
#include <psp2/io/dirent.h>
#include <stdio.h>
#include <string.h>

#include "../game/navmesh.h"
#include "../platform/log.h"
#include "../platform/timer.h"
#include "vanm_sample.h"

namespace demo {

namespace {

// Task 14d: a one-off timing of the posing stages on this CPU, logged at start-up.
uint32_t fpscr_get() {
    uint32_t v;
    asm volatile("vmrs %0, fpscr" : "=r"(v));
    return v;
}
void fpscr_set(uint32_t v) { asm volatile("vmsr fpscr, %0" : : "r"(v)); }

volatile float g_sink;

struct BenchJob {
    anim::Animator* an;
    const vchrfmt::VchrView* body;
    anim::PoseScratch* scratch;
    anim::Pose* pose;
    float (*skin)[anim::kMaxBones * 12];
};

void bench_job(void* ctx, int i, int w) {
    BenchJob* b = static_cast<BenchJob*>(ctx);
    const float m[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
    b->an[i].pose(&b->pose[w], &b->scratch[w]);
    anim::skin_matrices(*b->body, b->pose[w], m, b->skin[i], &b->scratch[w]);
}

void bench_pose(const anim::Rig& rig, const vchrfmt::VchrView& body, plat::Jobs& jobs, anim::PoseScratch* scratch, anim::Pose* tpose) {
    constexpr int kN = 32, kReps = 10;
    static anim::Animator an[kN];
    uint32_t rng = 7;
    const anim::SeqRef s = anim::select_weighted(rig, "ACT_TERROR_RUN_INTENSE", &rng);
    if (!s.valid()) {
        LOGI("posebench: no run sequence");
        return;
    }
    for (int i = 0; i < kN; ++i) {
        an[i].reset(&rig);
        an[i].set_param("move_x", 1.f);
        an[i].set_param("move_y", 0.3f);
        an[i].play(s);
        an[i].advance(0.5f + 0.037f * i, nullptr);  // past the fade, spread over the cycle
    }
    static anim::Pose pose;
    static float skin[kN][anim::kMaxBones * 12];
    float m[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
    auto pose_all = [&]() {
        for (int r = 0; r < kReps; ++r)
            for (int i = 0; i < kN; ++i) an[i].pose(&pose);
    };
    // Full pose.
    anim::default_scratch().counters = anim::PoseCounters();
    uint64_t t0 = plat::now_us();
    pose_all();
    const float pose_ms = (plat::now_us() - t0) / 1000.f / kReps;
    const anim::PoseCounters pc = anim::default_scratch().counters;
    // Same with flush-to-zero (denormals read as 0).
    const uint32_t fp = fpscr_get();
    fpscr_set(fp | (1u << 24));
    t0 = plat::now_us();
    pose_all();
    const float pose_fz_ms = (plat::now_us() - t0) / 1000.f / kReps;
    fpscr_set(fp);
    // Frame decoding alone, as many as the poses did.
    const vchrfmt::VanmView& lib = *rig.lib[s.lib];
    static float rot[anim::kMaxBones * 4], pos[anim::kMaxBones * 3];
    const uint32_t decodes = pc.frames_decoded / kReps;
    const vchrfmt::VanmAnim& a0 = lib.anims[lib.grid(lib.sequences[s.seq])[0]];
    t0 = plat::now_us();
    for (uint32_t k = 0; k < decodes; ++k) vchrfmt::sample_frame(lib, a0, k % (a0.frames ? a0.frames : 1), rot, pos);
    const float decode_ms = (plat::now_us() - t0) / 1000.f;
    // The additive bones' trigonometry (asinf + sinf each), as many as the poses did.
    const uint32_t deltas = pc.bone_deltas / kReps;
    t0 = plat::now_us();
    float acc = 0;
    for (uint32_t k = 0; k < deltas; ++k) acc += sinf(asinf(0.001f * (k & 511)) * 0.37f);
    g_sink = acc;
    const float trig_ms = (plat::now_us() - t0) / 1000.f;
    // Skinning matrices.
    t0 = plat::now_us();
    for (int r = 0; r < kReps; ++r)
        for (int i = 0; i < kN; ++i) anim::skin_matrices(body, pose, m, skin[i]);
    const float skin_ms = (plat::now_us() - t0) / 1000.f / kReps;
    // Pose and skin together, on one core and then on every core through the job system.
    t0 = plat::now_us();
    for (int r = 0; r < kReps; ++r)
        for (int i = 0; i < kN; ++i) {
            an[i].pose(&pose);
            anim::skin_matrices(body, pose, m, skin[i]);
        }
    const float one_ms = (plat::now_us() - t0) / 1000.f / kReps;
    BenchJob bj = {an, &body, scratch, tpose, skin};
    // Every thread count from 2 to all, average and worst of kParReps runs each (task 14d: does
    // the core-3 worker help, and does it ever hold a frame up?).
    constexpr int kParReps = 60;
    float avg[plat::Jobs::kMaxWorkers + 1] = {}, worst[plat::Jobs::kMaxWorkers + 1] = {};
    for (int w = 2; w <= jobs.workers(); ++w) {
        jobs.set_active(w);
        jobs.parallel_for(kN, bench_job, &bj);  // warm up
        for (int r = 0; r < kParReps; ++r) {
            const uint64_t tr = plat::now_us();
            jobs.parallel_for(kN, bench_job, &bj);
            const float ms = (plat::now_us() - tr) / 1000.f;
            avg[w] += ms / kParReps;
            if (ms > worst[w]) worst[w] = ms;
        }
        LOGI("posebench: pose + skin for %d on %d threads%s: %.2f ms average, %.2f ms worst of %d", kN, w,
             w == 4 && jobs.has_system_core() ? " (incl. core 3)" : "", avg[w], worst[w], kParReps);
    }
    // Use the core-3 worker only if it is clearly faster on average and no worse at its worst. [Ours]
    int use = jobs.workers();
    if (jobs.has_system_core() && jobs.workers() == 4 && !(avg[4] < avg[3] * 0.95f && worst[4] <= worst[3] * 1.1f)) use = 3;
    jobs.set_active(use);
    const float all_ms = avg[use];
    LOGI("posebench: pose + skin for %d: %.2f ms on one core, %.2f ms on %d threads (used in play)", kN, one_ms, all_ms, use);
    LOGI("posebench: %d running commons (%s, %u library bones): pose %.2f ms, with flush-to-zero %.2f ms, skin %.2f ms | "
         "per frame: %u sequences, %u frame decodes (%.2f ms alone), %u copied, %u slerped, %u additive bones (trig alone %.2f ms) | fpscr %08x",
         kN, lib.str(lib.sequences[s.seq].label), lib.bone_count(), pose_ms, pose_fz_ms, skin_ms, pc.sequences / kReps, decodes, decode_ms,
         pc.bone_copies / kReps, pc.bone_slerps / kReps, deltas, trig_ms, fp);
}

}  // namespace

bool InfectedCrowd::init(const char* data_dir, render::TexFilter filter) {
    data_dir_ = data_dir;
    if (!renderer_.init()) {
        LOGI("infected: skinning program unavailable");
        return false;
    }
    char dir[160];
    snprintf(dir, sizeof dir, "%s/characters", data_dir);
    const SceUID d = sceIoDopen(dir);
    if (d < 0) {
        LOGI("infected: no %s (run chrconv)", dir);
        return false;
    }
    char names[16][64];
    int n = 0;
    SceIoDirent e;
    while (n < 16 && sceIoDread(d, &e) > 0) {
        const size_t len = strlen(e.d_name);
        if (len > 5 && len - 5 < sizeof names[0] && strcmp(e.d_name + len - 5, ".vchr") == 0) {
            memcpy(names[n], e.d_name, len - 5);
            names[n][len - 5] = 0;
            ++n;
        }
    }
    sceIoDclose(d);
    for (int i = 0; i < n; ++i)  // stable order
        for (int j = i + 1; j < n; ++j)
            if (strcmp(names[j], names[i]) < 0) {
                char t[64];
                memcpy(t, names[i], 64);
                memcpy(names[i], names[j], 64);
                memcpy(names[j], t, 64);
            }
    for (int i = 0; i < n && model_count_ < kMaxModels; ++i) {
        render::CharacterModel& m = models_[model_count_];
        if (!m.load(data_dir, names[i], filter)) continue;
        female_[model_count_] = strstr(names[i], "female") != nullptr;
        const vchrfmt::VanmView* libs[anim::kMaxRigLibs];
        int nl = 0;
        for (uint32_t k = 0; k < m.view.header->anim_libs.count && nl < anim::kMaxRigLibs; ++k) {
            const int li = lib_index(m.view.str(m.view.anim_libs[k]));
            if (li >= 0) libs[nl++] = &libs_[li].view;
        }
        if (m.view.header->bones.count > render::kMaxSkinBones || !rigs_[model_count_].init(m.view, libs, nl)) {
            LOGI("infected %s: no usable animation library or too many bones; skipped", names[i]);
            m.unload();
            continue;
        }
        // Task 19b: the ragdoll's joint reference, [SDK] the model's "ragdoll" sequence pose
        // (the bind pose when it has none).
        {
            const int mi = model_count_;
            anim::Animator ra;
            ra.reset(&rigs_[mi]);
            const anim::SeqRef rs = anim::find_sequence(rigs_[mi], "ragdoll");
            if (rs.valid()) ra.play(rs);
            if (rs.valid()) ra.pose(&pose_[0], &scratch_[0]);
            else anim::bind_pose(m.view, &pose_[0]);
            static float tmp[render::kMaxSkinBones * 12];
            const float id[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
            anim::skin_matrices(m.view, pose_[0], id, tmp, &scratch_[0]);
            rag_ok_[mi] = ragdoll::reference(m.view, scratch_[0].world, rag_ref_[mi]);
            LOGI("infected model %d: ragdoll %u bodies%s", mi, m.view.header->ragdoll.count,
                 rag_ok_[mi] ? (rs.valid() ? " (reference: ragdoll pose)" : " (reference: bind pose)") : " (none: reconvert with chrconv)");
        }
        LOGI("infected model %d: %s, %u bones, %d libraries, idle %d walk %d alert %d sit %d lie %d", model_count_, names[i],
             m.view.header->bones.count, rigs_[model_count_].lib_count,
             anim::count_activity(rigs_[model_count_], "ACT_TERROR_IDLE_NEUTRAL") + anim::count_activity(rigs_[model_count_], "ACT_IDLE"),
             anim::count_activity(rigs_[model_count_], "ACT_TERROR_WALK_NEUTRAL") + anim::count_activity(rigs_[model_count_], "ACT_WALK"),
             anim::count_activity(rigs_[model_count_], "ACT_TERROR_IDLE_ALERT"),
             anim::count_activity(rigs_[model_count_], "ACT_TERROR_SIT_IDLE"), anim::count_activity(rigs_[model_count_], "ACT_TERROR_LIE_IDLE"));
        ++model_count_;
    }
    LOGI("infected: %d model(s), %d animation librar%s", model_count_, lib_count_, lib_count_ == 1 ? "y" : "ies");
    const bool threads = jobs_.init();
    LOGI("infected: posing on %d thread(s)%s", jobs_.workers(), threads ? "" : " (worker threads unavailable)");
    if (model_count_ > 1) bench_pose(rigs_[1], models_[1].view, jobs_, scratch_, pose_);
    return model_count_ > 0;
}

int InfectedCrowd::lib_index(const char* name) {
    for (int i = 0; i < lib_count_; ++i)
        if (strcmp(libs_[i].name, name) == 0) return libs_[i].ok ? i : -1;
    if (lib_count_ == kMaxLibs) return -1;
    render::AnimLibrary& l = libs_[lib_count_++];
    l.load(data_dir_, name);
    snprintf(l.name, sizeof l.name, "%s", name);  // remembered even on failure
    return l.ok ? lib_count_ - 1 : -1;
}

bool InfectedCrowd::retire_corpse() {
    int oldest = -1;
    for (int i = 0; i < agent_count_; ++i)
        if (!infected::alive(&agents_[i]) && (oldest < 0 || died_at_[i] < died_at_[oldest])) oldest = i;
    if (oldest < 0) return false;
    remove(oldest);
    return true;
}

bool InfectedCrowd::add_agent(const float spot[3]) {
    // [Bin] the ragdoll manager retires the oldest ragdoll when over its count; here the
    // count is our agent slots.
    if (agent_count_ == kMaxAgents && !retire_corpse()) return false;
    const int mi = next_model_;
    next_model_ = (next_model_ + 1) % model_count_;
    infected::Agent& a = agents_[agent_count_];
    a = infected::Agent();
    rag_on_[agent_count_] = false;
    const float face = static_cast<float>(anim::next_random(&seed_) % 360);  // facing anywhere: some see the player, some not
    if (!infected::spawn(&a, &rigs_[mi], spot, face, anim::next_random(&seed_), tuning_)) return false;
    a.model = mi;
    a.variant = anim::next_random(&seed_) % (models_[mi].view.header->variant_count ? models_[mi].view.header->variant_count : 1);
    visible_[agent_count_] = false;
    ++agent_count_;
    LOGI("infected spawn: %s V%u at (%.0f %.0f %.0f) %s %s", models_[mi].name, a.variant, spot[0], spot[1], spot[2],
         infected::state_name(a.state), a.activity);
    return true;
}

float InfectedCrowd::random01() { return static_cast<float>(anim::next_random(&seed_) >> 8) / 16777216.f; }

int InfectedCrowd::spawn_group(const coll::World& world, const float feet[3], float yaw_deg, int n) {
    int made = 0;
    for (int k = 0; k < n && model_count_ > 0; ++k) {
        if (agent_count_ == kMaxAgents && !retire_corpse()) break;
        float spot[3];
        bool ok = false;
        for (int tries = 0; tries < 8 && !ok; ++tries) {
            const float r1 = random01(), r2 = random01();
            ok = infected::find_spot(world, feet, yaw_deg + (r1 - 0.5f) * 100.f, 150.f + 300.f * r2, tuning_, spot);
        }
        if (ok && add_agent(spot)) ++made;
    }
    return made;
}

int InfectedCrowd::living() const {
    int n = 0;
    for (int i = 0; i < agent_count_; ++i)
        if (infected::alive(&agents_[i])) ++n;
    return n;
}

namespace {
// True if the segment a-b is blocked by the world (sight: solid brushes only).
bool blocked(const coll::World& w, const float a[3], const float b[3]) {
    const float zero[3] = {0, 0, 0};
    coll::Trace t;
    w.trace(a, b, zero, zero, vmapfmt::CONTENTS_SOLID, &t);
    return t.start_solid || t.fraction < 1.f;
}
}  // namespace

int InfectedCrowd::spawn_away(const coll::World& world, const navm::NavMesh& nav, const float feet[3], float eye_height, int n,
                              float min_dist, float max_dist) {
    if (model_count_ == 0 || !nav.ok() || n <= 0) return 0;
    const int start = nav.find_area(feet);
    if (start < 0) return 0;
    uint32_t rng = anim::next_random(&seed_) | 1u;
    const float eye[3] = {feet[0], feet[1], feet[2] + eye_height};
    for (int tries = 0; tries < 12; ++tries) {
        // A walk along the mesh from the player's area: somewhere the infected could reach
        // the player from.
        const int ai = nav.random_reachable(start, max_dist * 1.5f, &rng);
        if (ai < 0 || ai == start) continue;
        const vnavfmt::VnavArea& a = nav.area(ai);
        float c[3] = {a.x0 + (a.x1 - a.x0) * random01(), a.y0 + (a.y1 - a.y0) * random01(), 0};
        c[2] = nav.height(ai, c[0], c[1]);
        const float dx = c[0] - feet[0], dy = c[1] - feet[1], dz = c[2] - feet[2];
        const float d = sqrtf(dx * dx + dy * dy + dz * dz);
        if (d < min_dist || d > max_dist) continue;
        // Out of sight: neither the head nor the feet of a standing infected seen from the eye.
        const float head[3] = {c[0], c[1], c[2] + 64.f}, knee[3] = {c[0], c[1], c[2] + 16.f};
        if (!blocked(world, eye, head) || !blocked(world, eye, knee)) continue;
        int made = 0;
        for (int k = 0; k < n; ++k) {
            float spot[3];
            bool ok = false;
            for (int t = 0; t < 6 && !ok; ++t) ok = infected::find_spot(world, c, random01() * 360.f, 64.f + 96.f * random01(), tuning_, spot);
            if (!ok) memcpy(spot, c, sizeof spot), ok = k == 0;  // the area's own point for the first
            if (ok && add_agent(spot)) ++made;
        }
        if (made) {
            LOGI("infected: group of %d at nav area %d, %.0f units away, out of sight", made, ai, d);
            return made;
        }
    }
    return 0;
}

int InfectedCrowd::spawn_mob(const coll::World& world, const navm::NavMesh& nav, const float feet[3], float eye_height, int n,
                             bool behind, float min_dist, float max_dist) {
    if (model_count_ == 0 || !nav.ok() || n <= 0) return 0;
    const int start = nav.find_area(feet);
    if (start < 0) return 0;
    const float here = nav.flow(start);
    uint32_t rng = anim::next_random(&seed_) | 1u;
    const float eye[3] = {feet[0], feet[1], feet[2] + eye_height};
    // Side: 0 the wanted one, 1 the other, 2 any.
    for (int side = 0; side < 3; ++side) {
        for (int tries = 0; tries < 24; ++tries) {
            const int ai = nav.random_reachable(start, max_dist * 1.5f, &rng);
            if (ai < 0 || ai == start) continue;
            const float f = nav.flow(ai);
            if (side < 2 && here >= 0 && f >= 0) {
                const bool is_behind = f < here;
                if (is_behind != (side == 0 ? behind : !behind)) continue;
            }
            const vnavfmt::VnavArea& a = nav.area(ai);
            float c[3] = {a.x0 + (a.x1 - a.x0) * random01(), a.y0 + (a.y1 - a.y0) * random01(), 0};
            c[2] = nav.height(ai, c[0], c[1]);
            const float dx = c[0] - feet[0], dy = c[1] - feet[1], dz = c[2] - feet[2];
            const float d = sqrtf(dx * dx + dy * dy + dz * dz);
            if (d < min_dist || d > max_dist) continue;
            const float head[3] = {c[0], c[1], c[2] + 64.f}, knee[3] = {c[0], c[1], c[2] + 16.f};
            if (!blocked(world, eye, head) || !blocked(world, eye, knee)) continue;
            int made = 0;
            for (int k = 0; k < n; ++k) {
                float spot[3];
                bool ok = false;
                for (int t = 0; t < 6 && !ok; ++t)
                    ok = infected::find_spot(world, c, random01() * 360.f, 48.f + 160.f * random01(), tuning_, spot);
                if (!ok) memcpy(spot, c, sizeof spot), ok = k == 0;
                if (ok && add_agent(spot)) {
                    infected::rush(&agents_[agent_count_ - 1], tuning_);
                    ++made;
                }
            }
            if (made) {
                LOGI("director: mob of %d at nav area %d (flow %.0f, player %.0f, %s), %.0f units away", made, ai, f, here,
                     side == 2 ? "any side" : (f < here) ? "behind" : "ahead", d);
                return made;
            }
        }
    }
    return 0;
}

int InfectedCrowd::take_deaths(float (*pos)[3], int max) {
    const int n = deaths_n_ < max ? deaths_n_ : max;
    memcpy(pos, deaths_pos_, sizeof(float) * 3 * static_cast<size_t>(n));
    deaths_n_ = 0;
    return n;
}

bool InfectedCrowd::threat_near(const float feet[3], float range) const {
    for (int i = 0; i < agent_count_; ++i) {
        const infected::Agent& a = agents_[i];
        if (!infected::alive(&a)) continue;
        if (a.state != infected::State::Chase && a.state != infected::State::Attack && a.state != infected::State::React) continue;
        const float dx = a.pos[0] - feet[0], dy = a.pos[1] - feet[1], dz = a.pos[2] - feet[2];
        if (dx * dx + dy * dy + dz * dz < range * range) return true;
    }
    return false;
}

int InfectedCrowd::cull_far(const float feet[3], float dist) {
    int removed = 0;
    for (int i = agent_count_ - 1; i >= 0; --i) {
        const infected::Agent& a = agents_[i];
        if (visible_[i] || (infected::alive(&a) && a.state == infected::State::Chase)) continue;
        const float dx = a.pos[0] - feet[0], dy = a.pos[1] - feet[1], dz = a.pos[2] - feet[2];
        if (dx * dx + dy * dy + dz * dz < dist * dist) continue;
        remove(i);
        ++removed;
    }
    return removed;
}

void InfectedCrowd::remove(int i) {
    --agent_count_;
    if (i != agent_count_) {
        agents_[i] = agents_[agent_count_];
        memcpy(skin_[i], skin_[agent_count_], sizeof skin_[i]);
        visible_[i] = visible_[agent_count_];
        rag_on_[i] = rag_on_[agent_count_];
        died_at_[i] = died_at_[agent_count_];
        if (rag_on_[i]) rag_[i] = rag_[agent_count_];
    }
}

void InfectedCrowd::clear() { agent_count_ = 0; }

namespace {

// A sphere around an infected is at least partly inside the view frustum of `vp` (planes from
// the clip-space rows, Gribb-Hartmann). [SDK] the engine sets up bones only for models it draws.
bool in_view(const rmath::Mat4& vp, const float c[3], float r) {
    for (int k = 0; k < 6; ++k) {
        const int row = k / 2;
        const float sg = (k & 1) ? -1.f : 1.f;
        const float a = vp.at(3, 0) + sg * vp.at(row, 0), b = vp.at(3, 1) + sg * vp.at(row, 1), cc = vp.at(3, 2) + sg * vp.at(row, 2),
                    d = vp.at(3, 3) + sg * vp.at(row, 3);
        if (a * c[0] + b * c[1] + cc * c[2] + d < -r * sqrtf(a * a + b * b + cc * cc)) return false;
    }
    return true;
}

}  // namespace

void InfectedCrowd::pose_job(void* self, int index, int worker) {
    InfectedCrowd* c = static_cast<InfectedCrowd*>(self);
    const int i = c->posing_[index];
    const infected::Agent& a = c->agents_[i];
    const vchrfmt::VchrView& body = c->models_[a.model].view;
    if (c->rag_on_[i]) {
        // The ragdoll's bones, then the skinning matrices.
        float* world = c->scratch_[worker].world;
        ragdoll::bones(c->rag_[i], body, world);
        for (uint32_t b = 0; b < body.header->bones.count; ++b) anim::mul34(world + b * 12, body.bones[b].pose_to_bone, c->skin_[i] + b * 12);
        return;
    }
    float m[12];
    a.model_matrix(m);
    a.anim.pose(&c->pose_[worker], &c->scratch_[worker]);
    anim::skin_matrices(body, c->pose_[worker], m, c->skin_[i], &c->scratch_[worker]);
}

void InfectedCrowd::start_ragdoll(int i, const anim::Animator& before, float dt) {
    infected::Agent& a = agents_[i];
    const vchrfmt::VchrView& body = models_[a.model].view;
    if (!rag_ok_[a.model]) return;
    // The bones as the clip left them and a frame before: the ragdoll starts with that motion.
    static float now[anim::kMaxBones * 12], prev[anim::kMaxBones * 12], tmp[render::kMaxSkinBones * 12];
    float m[12];
    a.model_matrix(m);
    before.pose(&pose_[0], &scratch_[0]);
    anim::skin_matrices(body, pose_[0], m, tmp, &scratch_[0]);
    memcpy(prev, scratch_[0].world, body.header->bones.count * 12 * sizeof(float));
    a.anim.pose(&pose_[0], &scratch_[0]);
    anim::skin_matrices(body, pose_[0], m, tmp, &scratch_[0]);
    memcpy(now, scratch_[0].world, body.header->bones.count * 12 * sizeof(float));
    // The velocity over the last frame, given as now -> now + dt.
    static float next[anim::kMaxBones * 12];
    for (uint32_t b = 0; b < body.header->bones.count * 12; ++b) next[b] = now[b] + (now[b] - prev[b]);
    rag_on_[i] = ragdoll::start(&rag_[i], body, now, next, dt, rag_ref_[a.model]);
}

void InfectedCrowd::update(float dt, const coll::World& world, const navm::NavMesh* nav, const float player_feet[3],
                           float player_eye_height, bool player_down, const rmath::Mat4* vp) {
    infected::Context ctx;
    ctx.world = &world;
    ctx.nav = nav;
    ctx.player = player_feet;
    ctx.player_eye_height = player_eye_height;
    ctx.player_down = player_down;
    // The player's velocity from its movement between frames (teleports read as standing).
    for (int k = 0; k < 3; ++k) player_vel_[k] = 0;
    if (have_last_player_ && dt > 0) {
        float v[3], v2 = 0;
        for (int k = 0; k < 3; ++k) {
            v[k] = (player_feet[k] - last_player_[k]) / dt;
            v2 += v[k] * v[k];
        }
        if (v2 < 1000.f * 1000.f)
            for (int k = 0; k < 3; ++k) player_vel_[k] = v[k];
    }
    for (int k = 0; k < 3; ++k) last_player_[k] = player_feet[k];
    have_last_player_ = true;
    ctx.player_vel = player_vel_;
    CrowdStats s;
    rag_awake_ = rag_count_ = 0;
    rag_params_.mask = vmapfmt::MASK_SOLID;
    const uint64_t t0 = plat::now_us();
    for (int i = 0; i < agent_count_;) {
        infected::Agent& a = agents_[i];
        const float dx = a.pos[0] - player_feet[0], dy = a.pos[1] - player_feet[1];
        const bool dead = !infected::alive(&a);
        const float discard = tuning_.corpse_discard_range;
        if (dx * dx + dy * dy > 3000.f * 3000.f ||                       // far behind: despawn
            (!a.on_ground && a.fall_from - a.pos[2] > 2048.f) ||          // fell out of the world
            (dead && dx * dx + dy * dy > discard * discard) ||            // [Bin] z_ragdoll_discard_range
            (rag_on_[i] && rag_[i].b[0].x[2] < a.pos[2] - 4096.f)) {      // ragdoll fell out of the world
            remove(i);
            continue;
        }
        if (rag_on_[i]) {
            a.dead_for += dt;
            if (!rag_[i].asleep) {
                const uint64_t tr = plat::now_us();
                ragdoll::step(&rag_[i], models_[a.model].view, dt, world, rag_params_);
                s.ragdoll_ms += (plat::now_us() - tr) / 1000.f;
                ++rag_awake_;
            }
            ++rag_count_;
            ++s.by_state[static_cast<int>(a.state)];
            ++i;
            continue;
        }
        const bool clip_done = dead && (!a.death_clip || a.anim.finished());
        anim::Animator before;
        if (dead && !clip_done) before = a.anim;
        infected::update(&a, dt, ctx, tuning_);
        if (dead) {
            // Task 19b: when the death clip ends the ragdoll takes over ([Data] the clips end
            // mid-fall: the game hands them to the ragdoll).
            if (!died_at_[i]) {
                died_at_[i] = ++deaths_;
                if (deaths_n_ < 32) memcpy(deaths_pos_[deaths_n_++], a.pos, 12);
            }
            if (!a.death_clip || a.anim.finished()) start_ragdoll(i, clip_done ? a.anim : before, dt);
        }
        ++s.by_state[static_cast<int>(a.state)];
        s.events += a.events;
        s.footsteps += a.footsteps;
        ++i;
    }
    infected::separate(agents_, agent_count_, world, tuning_);
    const uint64_t t1 = plat::now_us();
    int n = 0;
    for (int i = 0; i < agent_count_; ++i) {
        const infected::Agent& a = agents_[i];
        // [Ours] sphere: centre at mid height, radius covering a standing, climbing or
        // reaching infected (72 units tall, arms out).
        float centre[3] = {a.pos[0], a.pos[1], a.pos[2] + 36.f};
        if (rag_on_[i]) ragdoll::root_origin(rag_[i], centre);
        visible_[i] = !vp || in_view(*vp, centre, 60.f);
        // [SDK] and outside the camera's PVS: not drawn, so not posed (the same 60-unit box).
        if (visible_[i] && in_pvs_) {
            const float mn[3] = {centre[0] - 60.f, centre[1] - 60.f, centre[2] - 60.f};
            const float mx[3] = {centre[0] + 60.f, centre[1] + 60.f, centre[2] + 60.f};
            if (!in_pvs_(pvs_ctx_, mn, mx)) {
                visible_[i] = false;
                ++s.pvs_culled;
            }
        }
        if (visible_[i]) posing_[n++] = i;
    }
    jobs_.parallel_for(n, pose_job, this);
    s.posed = n;
    s.pose_threads = jobs_.active();
    s.agents = agent_count_;
    s.ragdolls = rag_count_;
    s.ragdolls_awake = rag_awake_;
    s.behaviour_ms = (t1 - t0) / 1000.f;
    s.pose_ms = (plat::now_us() - t1) / 1000.f;
    stats_ = s;
}

void InfectedCrowd::draw(const rmath::Mat4& vp, const float fog[3], const float fog_color[3], render::CharacterDrawStats* stats) {
    if (agent_count_ == 0) return;
    renderer_.begin(vp, fog, fog_color);
    for (int i = 0; i < agent_count_; ++i)
        if (visible_[i]) renderer_.draw(models_[agents_[i].model], skin_[i], agents_[i].variant, stats);
    renderer_.end();
}

int InfectedCrowd::take_hits(float (*from)[3], int max) {
    int n = 0;
    for (int i = 0; i < agent_count_; ++i) {
        infected::Agent& a = agents_[i];
        for (; a.hits_on_player > 0; --a.hits_on_player)
            if (n < max) {
                memcpy(from[n], a.pos, 12);
                ++n;
            }
    }
    return n;
}

// [Ours] Survivors and common infected block each other (both are solid hulls in the game);
// the engine sweeps the player's box against theirs. Here the player is pushed out of each
// infected's upright cylinder after moving, which keeps them apart without sweeping.
bool InfectedCrowd::push_out(float feet[3], float r, float height) const {
    bool moved = false;
    for (int i = 0; i < agent_count_; ++i) {
        const infected::Agent& a = agents_[i];
        if (!infected::alive(&a)) continue;  // corpses do not block
        if (a.pos[2] > feet[2] + height || a.pos[2] + tuning_.hull_height < feet[2]) continue;
        const float dx = feet[0] - a.pos[0], dy = feet[1] - a.pos[1], min = r + tuning_.hull_radius;
        const float d2 = dx * dx + dy * dy;
        if (d2 >= min * min) continue;
        const float d = sqrtf(d2);
        const float nx = d > 1e-3f ? dx / d : 1.f, ny = d > 1e-3f ? dy / d : 0.f;
        feet[0] = a.pos[0] + nx * min;
        feet[1] = a.pos[1] + ny * min;
        moved = true;
    }
    return moved;
}

int InfectedCrowd::trace(const float a[3], const float b[3], float* frac, int* group, const int* skip, int nskip) const {
    const float d[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
    const float len2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
    if (len2 <= 0) return -1;
    int best = -1;
    float best_t = 1.f;
    for (int i = 0; i < agent_count_; ++i) {
        const infected::Agent& ag = agents_[i];
        if (!visible_[i] || !infected::alive(&ag)) continue;
        bool skipped = false;
        for (int k = 0; k < nskip; ++k) skipped = skipped || skip[k] == i;
        if (skipped) continue;
        // Broad phase: the same 60-unit sphere the posing uses.
        const float c[3] = {ag.pos[0] - a[0], ag.pos[1] - a[1], ag.pos[2] + 36.f - a[2]};
        float t = (c[0] * d[0] + c[1] * d[1] + c[2] * d[2]) / len2;
        t = t < 0 ? 0 : t > 1 ? 1 : t;
        const float e[3] = {c[0] - d[0] * t, c[1] - d[1] * t, c[2] - d[2] * t};
        if (e[0] * e[0] + e[1] * e[1] + e[2] * e[2] > 60.f * 60.f) continue;
        int g = 0;
        const float th = infected::ray_hitboxes(models_[ag.model].view, skin_[i], a, d, best_t, &g);
        if (th >= 0 && th < best_t) {
            best_t = th;
            best = i;
            if (group) *group = g;
        }
    }
    if (frac) *frac = best_t;
    return best;
}

bool InfectedCrowd::damage(int i, float amount, bool headshot, const float from[3], int group) {
    if (i < 0 || i >= agent_count_) return false;
    const bool died = infected::damage(&agents_[i], amount, headshot, from, tuning_, group);
    if (died) {
        ++kills_;
        died_at_[i] = ++deaths_;
        rag_on_[i] = false;
    }
    return died;
}

int InfectedCrowd::shove(const float eye[3], const float fwd[3], float range, float cone_cos) {
    int n = 0;
    for (int i = 0; i < agent_count_; ++i) {
        infected::Agent& ag = agents_[i];
        if (!infected::alive(&ag)) continue;
        // [Ours] to the nearest point of the infected's body axis (feet to head).
        float z = eye[2];
        if (z < ag.pos[2]) z = ag.pos[2];
        if (z > ag.pos[2] + tuning_.hull_height) z = ag.pos[2] + tuning_.hull_height;
        const float v[3] = {ag.pos[0] - eye[0], ag.pos[1] - eye[1], z - eye[2]};
        const float dist = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        if (dist > range + tuning_.hull_radius) continue;
        if (dist > tuning_.hull_radius && (v[0] * fwd[0] + v[1] * fwd[1] + v[2] * fwd[2]) / dist < cone_cos) continue;
        infected::shove(&ag, eye, tuning_);
        ++n;
    }
    return n;
}

}  // namespace demo
