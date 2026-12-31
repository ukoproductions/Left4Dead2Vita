// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "uncommon.h"
#include "../game/inferno.h"
#include "infected_crowd.h"

#include <math.h>
#include <psp2/io/dirent.h>
#include <psp2/io/stat.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <string>

#include "../game/blast.h"
#include "../game/damage.h"
#include "../game/entities.h"
#include "../game/inferno_ground.h"
#include "../game/navmesh.h"
#include "../game/uncommon.h"
#include "../platform/file.h"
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

// v0.63.3: 32 running commons posed and skinned with the NEON blends and products, then with the
// scalar code; times both and checks every skinning matrix is the same bits. Once, at the first
// map with models (after a warm-up pass, as animation data is read on first use).
void bench_simd(const anim::Rig& rig, const vchrfmt::VchrView& body) {
    constexpr int kN = 32, kReps = 4;
    static anim::Animator an[kN];
    uint32_t rng = 7;
    const anim::SeqRef s = anim::select_weighted(rig, "ACT_TERROR_RUN_INTENSE", &rng);
    if (!s.valid() || body.header->bones.count > anim::kMaxBones) return;
    for (int i = 0; i < kN; ++i) {
        an[i].reset(&rig);
        an[i].set_param("move_x", 1.f);
        an[i].set_param("move_y", 0.3f);
        an[i].play(s);
        an[i].advance(0.5f + 0.037f * i, nullptr);
    }
    static anim::Pose pose;
    // v0.63.4 on the heap for the bench only (384 KB): static memory comes out of vitaGL's RAM pool.
    auto* skin = static_cast<float(*)[kN][anim::kMaxBones * 12]>(malloc(2 * sizeof(float[kN][anim::kMaxBones * 12])));
    if (!skin) return;
    const float m[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
    const bool was = anim::simd_on();
    float pose_ms[2] = {}, skin_ms[2] = {};
    for (int i = 0; i < kN; ++i) an[i].pose(&pose);  // warm-up
    for (int pass = 0; pass < 2; ++pass) {  // 0 scalar, 1 NEON
        anim::set_simd(pass == 1);
        for (int r = 0; r < kReps; ++r)
            for (int i = 0; i < kN; ++i) {
                const uint64_t t0 = plat::now_us();
                an[i].pose(&pose);
                const uint64_t t1 = plat::now_us();
                anim::skin_matrices(body, pose, m, skin[pass][i]);
                pose_ms[pass] += (t1 - t0) / 1000.f / kReps;
                skin_ms[pass] += (plat::now_us() - t1) / 1000.f / kReps;
            }
    }
    anim::set_simd(was);
    int differ = 0;
    for (int i = 0; i < kN; ++i) differ += memcmp(skin[0][i], skin[1][i], body.header->bones.count * 12 * sizeof(float)) != 0;
    LOGI("anim: %d running commons, NEON %s: pose %.2f ms (scalar %.2f), skin %.2f ms (scalar %.2f); %d of %d differ from scalar%s", kN,
         was ? "in use" : "off", pose_ms[1], pose_ms[0], skin_ms[1], skin_ms[0], differ, kN, was ? "" : " (NEON not used)");
    if (differ && was) {  // the self-check passed but real poses do not match: use the scalar code
        anim::set_simd(false);
        LOGI("anim: NEON posing turned off (real poses differ)");
    }
    free(skin);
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
    // v0.63.4 on the heap for the bench only (192 KB): static memory comes out of vitaGL's RAM pool.
    auto* skin = static_cast<float(*)[anim::kMaxBones * 12]>(malloc(kN * sizeof(float[anim::kMaxBones * 12])));
    if (!skin) return;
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
    free(skin);
}

}  // namespace

namespace {

// 3x4 row-major rigid inverse and product.
void inv34(const float* m, float* o) {
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) o[r * 4 + c] = m[c * 4 + r];
    for (int r = 0; r < 3; ++r) o[r * 4 + 3] = -(o[r * 4] * m[3] + o[r * 4 + 1] * m[7] + o[r * 4 + 2] * m[11]);
}

void mul34(const float* a, const float* b, float* o) {
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 4; ++c)
            o[r * 4 + c] = a[r * 4] * b[c] + a[r * 4 + 1] * b[4 + c] + a[r * 4 + 2] * b[8 + c] + (c == 3 ? a[r * 4 + 3] : 0.f);
    }
}

}  // namespace

int InfectedCrowd::load_model(const char* name, int slot) {
    if (slot < 0 && model_count_ == kMaxCommonModels) return -1;
    const int mi = slot >= 0 ? slot : model_count_;
    render::CharacterModel& m = models_[mi];
    for (Part* p : parts_) p->rebind[mi].clear();  // v0.50.2: another model in this slot
    if (!m.load(data_dir_, name, filter_)) return -1;
    female_[mi] = strstr(name, "female") || strstr(name, "boomette");  // v1.0.6 [Data] BoomerZombie.* has a voice for each
    forward_[mi] = mouth_[mi] = hands_[mi] = -1;
    for (uint32_t k = 0; k < m.view.header->attachments.count; ++k) {
        if (m.view.attachments[k].bone < 0) continue;
        const char* an = m.view.str(m.view.attachments[k].name);
        if (strcasecmp(an, "forward") == 0) forward_[mi] = static_cast<int16_t>(k);
        if (strcasecmp(an, "smoker_mouth") == 0) mouth_[mi] = static_cast<int16_t>(k);
        if (strcasecmp(an, "debris") == 0) hands_[mi] = static_cast<int16_t>(k);
    }
    // v0.50.2: the common's wound list ([Ours] L4D1 models are the ones built on the L4D1
    // expression animations).
    {
        bool l4d1 = false;
        for (uint32_t k = 0; k < m.view.header->anim_libs.count; ++k) {
            const char* ln = m.view.str(m.view.anim_libs[k]);
            l4d1 = l4d1 || strstr(ln, "male_exp") != nullptr;
        }
        cut_list_[mi] = strncmp(name, "common_", 7) == 0 ? cutout::list_for_model(name, l4d1) : -1;
        if (cut_list_[mi] >= 0 && cut_lists_[cut_list_[mi]].empty()) cut_list_[mi] = -1;
    }
    const vchrfmt::VanmView* libs[anim::kMaxRigLibs];
    int nl = 0;
    for (uint32_t k = 0; k < m.view.header->anim_libs.count && nl < anim::kMaxRigLibs; ++k) {
        const int li = lib_index(m.view.str(m.view.anim_libs[k]));
        if (li >= 0) libs[nl++] = &libs_[li].view;
    }
    if (m.view.header->bones.count > render::kMaxSkinBones || !rigs_[mi].init(m.view, libs, nl)) {
        LOGI("infected %s: no usable animation library or too many bones; skipped", name);
        m.unload();
        return -1;
    }
    // Task 19b: the ragdoll's joint reference. v0.63.5 [SDK] RagdollAddConstraint measures the
    // limits from the bind pose (Studio_CalcBoneToBoneTransform of the bones' poseToBone); the
    // commons' "ragdoll" sequence, used before, is the same pose.
    rag_ok_[mi] = ragdoll::bind_reference(m.view, rag_ref_[mi]);
    LOGI("infected model %d: ragdoll %u bodies%s", mi, m.view.header->ragdoll.count, rag_ok_[mi] ? "" : " (none: reconvert with chrconv)");
    LOGI("infected model %d: %s, %u bones, %d libraries, idle %d walk %d alert %d sit %d lie %d", mi, name, m.view.header->bones.count,
         rigs_[mi].lib_count,
         anim::count_activity(rigs_[mi], "ACT_TERROR_IDLE_NEUTRAL") + anim::count_activity(rigs_[mi], "ACT_IDLE"),
         anim::count_activity(rigs_[mi], "ACT_TERROR_WALK_NEUTRAL") + anim::count_activity(rigs_[mi], "ACT_WALK"),
         anim::count_activity(rigs_[mi], "ACT_TERROR_IDLE_ALERT"), anim::count_activity(rigs_[mi], "ACT_TERROR_SIT_IDLE"),
         anim::count_activity(rigs_[mi], "ACT_TERROR_LIE_IDLE"));
    if (slot < 0) ++model_count_;
    return mi;
}

bool InfectedCrowd::init(const char* data_dir, render::TexFilter filter, bool core3) {
    data_dir_ = data_dir;
    filter_ = filter;
    if (!renderer_.init()) {
        LOGI("infected: skinning program unavailable");
        return false;
    }
    ready_ = true;
    const bool threads = jobs_.init(core3);
    LOGI("infected: posing on %d thread(s)%s; CPU3 worker: %s; workers seen on CPUs %d %d %d", jobs_.workers(),
         threads ? "" : " (worker threads unavailable)", jobs_.core3_note(), jobs_.worker_cpu(1), jobs_.worker_cpu(2), jobs_.worker_cpu(3));
    // v0.43: [Data] scripts/population.txt decides the models per map (set_map).
    {
        char path[192];
        snprintf(path, sizeof path, "%s/scripts/population.txt", data_dir);
        plat::FileData f;
        if (plat::read_file(path, &f)) {
            have_population_ = population_.load(reinterpret_cast<const char*>(f.data), f.size);
            f.release();
        }
        LOGI("infected: population %s (%u sets)", have_population_ ? "loaded" : "missing (reconvert the game text): every converted common",
             static_cast<unsigned>(population_.count()));
    }
    // v0.50.2: [Data] the wound lists (game/cutouts.h).
    for (int& l : cut_list_) l = -1;
    for (int l = 0; l < cutout::kListCount; ++l) {
        char path[192];
        snprintf(path, sizeof path, "%s/%s", data_dir, cutout::list_file(l));
        plat::FileData f;
        if (plat::read_file(path, &f)) {
            cutout::parse(reinterpret_cast<const char*>(f.data), f.size, &cut_lists_[l]);
            f.release();
        }
        LOGI("wounds: %s: %u", cutout::list_file(l), static_cast<unsigned>(cut_lists_[l].size()));
    }
    // v0.50: the special infected's models ([Data] models/infected/<class>.mdl, converted by chrconv),
    // in their own slots, kept across maps.
    for (int k = 1; k < special::kClassCount; ++k) {
        const char* nm = special::model_name(static_cast<special::Class>(k));
        char path[192];
        snprintf(path, sizeof path, "%s/characters/%s.vchr", data_dir, nm);
        SceIoStat st;
        if (sceIoGetstat(path, &st) < 0) {
            LOGI("specials: no %s (convert with chrconv); none of them", path);
            continue;
        }
        special_model_[k] = load_model(nm, special_slot(k));
        if (special_model_[k] >= 0) snprintf(special_name_[k], sizeof special_name_[k], "%s", nm);
    }
    if (have_population_) return true;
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
        // Only the common infected's bodies: the converter also writes the special infected
        // (hunter.vchr), which are not part of the common population. [Data] models/infected/common_*
        if (len > 5 && len - 5 < sizeof names[0] && strcmp(e.d_name + len - 5, ".vchr") == 0 && strncmp(e.d_name, "common_", 7) == 0) {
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
    for (int i = 0; i < n; ++i) load_model(names[i]);
    LOGI("infected: %d model(s), %d animation librar%s", model_count_, lib_count_, lib_count_ == 1 ? "y" : "ies");
    if (model_count_ > 1) bench_pose(rigs_[1], models_[1].view, jobs_, scratch_, pose_);
    return ready_;
}

void InfectedCrowd::set_map(const navm::NavMesh& nav) {
    if (!have_population_) return;
    agent_count_ = 0;
    for (int i = 0; i < model_count_; ++i) models_[i].unload();
    model_count_ = 0;
    next_model_ = 0;
    release_unused_libs();  // v0.51.2: the last map's commons' libraries
    // The sets this map can use, and each model's weight share summed over them.
    std::vector<int> sets;
    auto add_set = [&](int k) {
        if (k < 0) return;
        for (int s : sets)
            if (s == k) return;
        sets.push_back(k);
    };
    region_set_ = population_.pick_set("", nav.region(), false);
    add_set(region_set_);
    add_set(population_.pick_set("", nav.region(), true));
    for (uint32_t i = 0; i < nav.area_count(); ++i) {
        add_set(set_at(nav, static_cast<int>(i), false));
        add_set(set_at(nav, static_cast<int>(i), true));
    }
    for (const std::string& n : want_sets_) {  // v0.66.0 what its spawn points ask for
        const int k = population_.find(n.c_str());
        if (k >= 0) add_set(k);
        else LOGI("infected: the map asks for a population \"%s\" that does not exist", n.c_str());
    }
    std::vector<std::pair<float, std::string>> want;
    for (const std::string& m : want_models_) want.push_back({1.f, m});
    for (int k : sets) {
        const population::Set& st = population_.set(k);
        for (const population::Entry& e : st.entries) {
            if (strncmp(e.model.c_str(), "common_", 7) != 0) continue;  // v0.66.0 a special (c7m3's Tanks): it has its own slot
            const float share = e.weight / (st.total > 0 ? st.total : 1.f);
            bool found = false;
            for (auto& w : want)
                if (w.second == e.model) w.first += share, found = true;
            if (!found) want.push_back({share, e.model});
        }
    }
    std::sort(want.begin(), want.end(), [](const std::pair<float, std::string>& a, const std::pair<float, std::string>& b) { return a.first > b.first; });
    int missing = 0;
    for (const auto& w : want) {
        if (model_count_ == kMaxCommonModels) {
            LOGI("infected: model slots full; %s left out", w.second.c_str());
            continue;
        }
        if (load_model(w.second.c_str()) < 0) ++missing;
    }
    // v0.50.2: the wound and gib models of the lists these commons use.
    {
        bool used[cutout::kListCount] = {};
        for (int i = 0; i < model_count_; ++i)
            if (cut_list_[i] >= 0) used[cut_list_[i]] = true;
        int loaded = 0;
        for (int l = 0; l < cutout::kListCount; ++l) {
            if (!used[l]) continue;
            for (const cutout::Cutout& c : cut_lists_[l]) {
                loaded += part(c.model.c_str()) >= 0;
                for (const std::string& g : c.gibs) loaded += part(g.c_str()) >= 0;
            }
        }
        if (special_model_[static_cast<int>(special::Class::Boomer)] >= 0)  // v1.0.1 what he leaves when he bursts
            for (const char* p : {"exploded_boomer", "exploded_boomer_head", "exploded_boomer_rarm", "exploded_boomer_steak1", "exploded_boomer_steak2", "exploded_boomer_steak3"})
                loaded += part(p) >= 0;
        LOGI("wounds: %d wound and gib models ready (%u loaded in all)", loaded, static_cast<unsigned>(parts_.size()));
    }
    LOGI("infected: map region \"%s\", %u population set(s), %d model(s) loaded, %d missing (convert with chrconv)", nav.region(),
         static_cast<unsigned>(sets.size()), model_count_, missing);
    for (int i = 0; i < model_count_; ++i) read_ahead(i);  // v1.0.1
    // v0.49 (phase 10): a validated CPU3 worker is used only if the posing benchmark measures it
    // faster (bench_pose sets the active count). Run once, at the first map with models.
    if (jobs_.has_system_core() && !benched_ && model_count_ > 0) {
        benched_ = true;
        bench_pose(rigs_[0], models_[0].view, jobs_, scratch_, pose_);
    }
    if (!simd_benched_ && model_count_ > 0 && models_[0].ok) {
        simd_benched_ = true;
        bench_simd(rigs_[0], models_[0].view);
    }
}

int InfectedCrowd::set_at(const navm::NavMesh& nav, int area, bool mob) const {
    if (!have_population_) return -1;
    return population_.pick_set(area >= 0 ? nav.place(area) : "", nav.region(), mob);
}

int InfectedCrowd::model_for(int set) {
    if (model_count_ == 0) return -1;
    if (have_population_) {
        if (set < 0) set = region_set_ >= 0 ? region_set_ : population_.find("default");
        const std::string m = population_.pick_model(set, random01(), [&](const std::string& name) {
            for (int i = 0; i < model_count_; ++i)
                if (name == models_[i].name) return true;
            return false;
        });
        for (int i = 0; i < model_count_; ++i)
            if (m == models_[i].name) return i;
    }
    const int mi = next_model_;
    next_model_ = (next_model_ + 1) % model_count_;
    return mi;
}

void InfectedCrowd::set_special_variants(const char* list) {
    for (int k = 1; k < special::kClassCount; ++k) {
        const special::Class c = static_cast<special::Class>(k);
        char want[32];
        snprintf(want, sizeof want, "%s", special::model_name(c));
        // "Tank=hulk_l4d1,Witch=witch_bride": the class's display name as the missions key.
        static const char* const kKey[] = {"", "Smoker", "Boomer", "Hunter", "Spitter", "Jockey", "Charger", "Tank", "Witch"};
        static_assert(sizeof kKey / sizeof kKey[0] == special::kClassCount, "one key per class");
        if (list && *list) {
            char key[24];
            snprintf(key, sizeof key, "%s=", kKey[k]);
            const char* at = strstr(list, key);
            while (at && at != list && at[-1] != ',') at = strstr(at + 1, key);
            if (at) {
                at += strlen(key);
                size_t n = strcspn(at, ",");
                if (n >= sizeof want) n = sizeof want - 1;
                memcpy(want, at, n);
                want[n] = 0;
            }
        }
        if (strcmp(want, special_name_[k]) == 0) continue;
        char path[192];
        snprintf(path, sizeof path, "%s/characters/%s.vchr", data_dir_, want);
        SceIoStat st;
        if (sceIoGetstat(path, &st) < 0) {
            LOGI("specials: no %s for %s (convert it with chrconv); %s kept", path, kKey[k], special_name_[k]);
            continue;
        }
        int mi = load_model(want, special_slot(k));
        if (mi < 0) {  // back to its own
            snprintf(want, sizeof want, "%s", special::model_name(c));
            mi = load_model(want, special_slot(k));
        }
        special_model_[k] = mi;
        snprintf(special_name_[k], sizeof special_name_[k], "%s", mi >= 0 ? want : "");
        LOGI("specials: %s uses %s", kKey[k], mi >= 0 ? special_name_[k] : "nothing");
    }
    // v1.0.6 [Data] the missions without "no_female_boomers" ("Boomette=boomette").
    she_comes_ = list && strstr(list, "Boomette=");
    if (she_comes_ && she_boomer_ < 0) {
        char path[192];
        snprintf(path, sizeof path, "%s/characters/%s.vchr", data_dir_, kSheBoomer);
        SceIoStat st;
        if (sceIoGetstat(path, &st) >= 0) she_boomer_ = load_model(kSheBoomer, kSheBoomerSlot);
        if (she_boomer_ < 0) LOGI("specials: no %s (converted before 1.0.6?)", path);
    }
    release_unused_libs();  // v0.51.2: a replaced variant's libraries
}

void InfectedCrowd::read_ahead(int model) {
    int n = 0;
    const char* const* acts = infected::activities(&n);
    for (int k = 0; k < rigs_[model].lib_count; ++k)
        for (int i = 0; i < lib_count_; ++i)
            if (rigs_[model].lib[k] == &libs_[i].view) libs_[i].want(acts, n);
}

int InfectedCrowd::lib_index(const char* name) {
    int free_slot = -1;
    for (int i = 0; i < lib_count_; ++i) {
        if (libs_[i].name[0] == 0) {
            if (free_slot < 0) free_slot = i;
        } else if (strcmp(libs_[i].name, name) == 0) {
            return libs_[i].ok ? i : -1;
        }
    }
    if (free_slot < 0) {
        if (lib_count_ == kMaxLibs) {
            LOGI("infected: animation library %s: all %d slots in use", name, kMaxLibs);
            return -1;
        }
        free_slot = lib_count_++;
    }
    render::AnimLibrary& l = libs_[free_slot];
    l.load(data_dir_, name);
    snprintf(l.name, sizeof l.name, "%s", name);  // remembered even on failure
    return l.ok ? free_slot : -1;
}

void InfectedCrowd::release_unused_libs() {
    bool used[kMaxLibs] = {};
    auto mark = [&](const anim::Rig& r) {
        for (int k = 0; k < r.lib_count; ++k)
            for (int i = 0; i < lib_count_; ++i)
                if (r.lib[k] == &libs_[i].view) used[i] = true;
    };
    for (int i = 0; i < model_count_; ++i) mark(rigs_[i]);
    for (int c = 0; c < special::kClassCount; ++c)
        if (special_model_[c] >= 0) mark(rigs_[special_model_[c]]);
    if (she_boomer_ >= 0) mark(rigs_[she_boomer_]);
    int freed = 0;
    for (int i = 0; i < lib_count_; ++i)
        if (!used[i] && libs_[i].name[0]) {
            if (libs_[i].ok) libs_[i].unload();
            libs_[i].ok = false;
            libs_[i].name[0] = 0;
            ++freed;
        }
    if (freed) LOGI("infected: %d animation librar%s no longer used, freed", freed, freed == 1 ? "y" : "ies");
}

namespace {

// A sphere around an infected is at least partly inside the view frustum of `vp` (planes from
// the clip-space rows, Gribb-Hartmann). [SDK] the engine sets up bones only for models it draws.
inline bool in_view(const rmath::Mat4& vp, const float c[3], float r) { return rmath::sphere_in_view(vp, c, r); }

}  // namespace

bool InfectedCrowd::retire_corpse() {
    int oldest = -1;
    auto turn = [&](int i) { return body_left_[i] < 1.f ? 0 : agents_[i].burn_run > 0 ? 2 : 1; };  // v0.66.0 one that still runs on fire goes last
    for (int i = 0; i < agent_count_; ++i)
        if (!infected::alive(&agents_[i]) && (oldest < 0 || turn(i) < turn(oldest) || (turn(i) == turn(oldest) && died_at_[i] < died_at_[oldest]))) oldest = i;
    if (oldest < 0) return false;
    remove(oldest);
    return true;
}

// v0.67.0 [Bin] (game/body_limit.h) at most eight dead ones lie about, as on the console; one that goes fades out.
void InfectedCrowd::trim_bodies(float dt, const rmath::Mat4* vp) {
    body_rate_.frame(dt);
    bodies::Body b[kMaxAgents];
    int who[kMaxAgents], n = 0;
    for (int i = 0; i < agent_count_;) {
        if (body_left_[i] < 1.f && (body_left_[i] -= dt * bodies::kFadePerSecond) <= 0) {
            remove(i);
            continue;
        }
        if (rag_on_[i] && body_left_[i] >= 1.f) {
            float at[3];
            ragdoll::root_origin(rag_[i], at);
            b[n].kind = special::boss(agents_[i].cls) ? bodies::Boss : agents_[i].cls == special::Class::None ? bodies::Common : bodies::Special;
            b[n].in_view = !vp || in_view(*vp, at, 60.f);
            b[n].asleep = rag_[i].asleep;
            b[n].order = died_at_[i];
            who[n++] = i;
        }
        ++i;
    }
    const int k = bodies::pick(b, n, body_rate_);
    if (k >= 0) body_left_[who[k]] = 0.999f;
}

infected::Agent* InfectedCrowd::new_agent(int model, const float spot[3], float yaw_deg, uint32_t seed) {
    // [Bin] the ragdoll manager retires the oldest ragdoll when over its count; here the
    // count is our agent slots.
    if (agent_count_ == kMaxAgents && !retire_corpse()) return nullptr;
    const int i = agent_count_;
    infected::Agent& a = agents_[i];
    a = infected::Agent();
    rag_on_[i] = false;
    legs_[i] = -1;
    if (!infected::spawn(&a, &rigs_[model], spot, yaw_deg, seed, tuning_)) return nullptr;
    a.model = model;
    a.mind.traits = uncommon::traits_of(models_[model].name);
    visible_[i] = false;
    burn_left_[i] = biled_left_[i] = 0;
    mood_[i] = infected::Mood::Calm;
    sees_[i] = false;
    lured_[i] = lure_heard_[i] = false;
    died_at_[i] = 0;
    body_left_[i] = 1.f;
    stay_[i] = Stay();
    load_[i] = 0;
    uid_[i] = next_uid_++;
    ++agent_count_;
    return &a;
}

bool InfectedCrowd::add_agent(const float spot[3], int set) {
    int mi = model_for(set);
    if (jimmy_at_ >= 0 && clock_ >= jimmy_at_) {  // v1.0.6 [Bin] 0x103ffbdf: asked once
        jimmy_at_ = -1;
        if (random01() * 100.f <= uncommon::kJimmyChance)
            for (int i = 0; i < model_count_; ++i)
                if (!strcmp(models_[i].name, uncommon::kJimmy)) mi = i;
    }
    return mi >= 0 && add_model(spot, mi);
}

bool InfectedCrowd::add_model(const float spot[3], int mi) {
    const char* const name = models_[mi].name;
    const bool fallen = uncommon::traits_of(name) & uncommon::kFallen;
    if (fallen) {  // v1.0.6 [Bin] 0x10359b30
        int n = 0;
        for (int k = 0; k < agent_count_; ++k) n += infected::alive(&agents_[k]) && (agents_[k].mind.traits & uncommon::kFallen);
        if (n >= uncommon::kMostFallen || clock_ < fallen_from_) return false;
    }
    const float face = static_cast<float>(anim::next_random(&seed_) % 360);  // facing anywhere: some see the player, some not
    infected::Agent* made = new_agent(mi, spot, face, anim::next_random(&seed_));
    if (!made) return false;
    infected::Agent& a = *made;
    const int at = agent_count_ - 1;
    a.health *= uncommon::toughness(name, difficulty_ == 0);
    load_[at] = uncommon::load_of(name, odds_, [this] { return random01(); });
    stay_[at].reserved = fallen;
    a.variant = anim::next_random(&seed_) % (models_[mi].view.header->variant_count ? models_[mi].view.header->variant_count : 1);
    {
        // v0.50.2 [Obs] each common wears one of its model's heads and upper bodies ([Ours] each
        // equally likely).
        int subs[8] = {0, 0, 0, 0, 0, 0, 0, 0};
        const vchrfmt::VchrView& v = models_[mi].view;
        for (uint32_t k = 0; k < v.header->meshes.count; ++k) {
            const int part = vchrfmt::mesh_body_part(v.meshes[k]);
            if (part >= 0 && part < 8) subs[part] = std::max(subs[part], vchrfmt::mesh_submodel(v.meshes[k]) + 1);
        }
        a.body = 0;
        for (int part = 0; part < 8; ++part)
            if (subs[part] > 1) a.body |= (anim::next_random(&seed_) % static_cast<uint32_t>(std::min(subs[part], 16))) << (part * 4);
    }
    LOGI("infected spawn: %s V%u B%x at (%.0f %.0f %.0f) %s %s", name, a.variant, a.body, spot[0], spot[1], spot[2],
         infected::state_name(a.state), a.activity);
    if (load_[at]) LOGI("infected: it carries %x, health %.0f", load_[at], a.health);
    return true;
}

bool InfectedCrowd::fits(const coll::World& world, const float at[3], float half, float height) {
    const float lo[3] = {-half, -half, 0.f}, hi[3] = {half, half, height};
    const float a[3] = {at[0], at[1], at[2] + 0.03f};  // (the floor itself does not count)
    coll::Trace t;
    world.trace(a, a, lo, hi, infected::kMaskNpcSolid, &t);
    return !t.start_solid;
}

bool InfectedCrowd::place_common(const coll::World& world, const navm::NavMesh& nav, const float at[3], int area, bool mob) {
    float spot[3] = {at[0], at[1], at[2]};
    if (!fits(world, at, 15.f, 70.f)) {
        const float lo[3] = {-15.f, -15.f, 0.f}, hi[3] = {15.f, 15.f, 70.f}, up[3] = {at[0], at[1], at[2] + 18.f};
        coll::Trace t;
        world.trace(up, at, lo, hi, infected::kMaskNpcSolid, &t);
        if (t.start_solid) return false;
        memcpy(spot, t.end, sizeof spot);
    }
    if (!add_agent(spot, set_at(nav, area, mob))) return false;
    const int i = agent_count_ - 1;
    stay_[i].area = area;
    if (mob) {
        infected::rush(&agents_[i], tuning_);
        return true;
    }
    stay_[i].look_in = 0.2f * random01();
    int reserved = 0;
    for (int k = 0; k < i; ++k) reserved += stay_[k].reserved && infected::alive(&agents_[k]);
    stay_[i].reserved = stay_[i].reserved || reserved < reserve_;
    return true;
}

void InfectedCrowd::set_turned(const uint8_t zombie[9]) {
    // The game's numbers have the Witch before the Tank; she is none of the players, and stays what she is.
    static const uint8_t kOurs[9] = {0, 1, 2, 3, 4, 5, 6, 8, 7};
    for (int k = 1; k < 9; ++k) {
        const special::Class was = static_cast<special::Class>(kOurs[k]), is = static_cast<special::Class>(kOurs[zombie[k] < 9 ? zombie[k] : k]);
        turned_[kOurs[k]] = was == special::Class::Witch || is == special::Class::Witch || is == was ? special::Class::None : is;
        if (turned_[kOurs[k]] != special::Class::None) LOGI("specials: a %s comes as a %s", special::model_name(was), special::model_name(is));
    }
}

bool InfectedCrowd::place_special(special::Class c, const float at[3], float yaw_deg) {
    if (turned_[static_cast<int>(c)] != special::Class::None) c = turned_[static_cast<int>(c)];  // v1.0.6
    int mi = special_model_[static_cast<int>(c)];
    // v1.0.6 [Bin] 0x1031a7ae RandomInt(1, 100) at most z_female_boomer_spawn_chance
    if (c == special::Class::Boomer && she_comes_ && she_boomer_ >= 0 && 1 + static_cast<int>(random01() * 99.999f) <= tuning_.sp.female_boomers) mi = she_boomer_;
    if (mi < 0) return false;
    infected::Agent* a = new_agent(mi, at, yaw_deg, anim::next_random(&seed_));
    if (!a) return false;
    a->variant = 0;
    infected::make_special(a, c, tuning_);
    if (c == special::Class::Tank) rock_part(rock::Kind::Chunk), rock_part(rock::Kind::Trunk);  // v1.0.6 not at his first throw
    read_ahead(mi);  // v1.0.1 now that there is one (out of sight): not all nine kinds with the map
    if (c == special::Class::Witch) {
        a->wander = witch_wander_;
        a->wander_in = random01();  // [Bin] her first area 0-1 s in
    }
    return true;
}

int InfectedCrowd::discard(float dt, const navm::NavMesh& nav, areas::State* st, const areas::Team& team, const areas::Host& host,
                           const Removal& r, int* back) {
    ruled_ = true;
    *back = 0;
    // [Ours] four of them a frame have the nav area they stand in looked up (the game's do it as they move).
    for (int k = 0; k < 4 && agent_count_ > 0; ++k) {
        area_turn_ = (area_turn_ + 1) % agent_count_;
        if (!infected::alive(&agents_[area_turn_])) continue;
        const int a = nav.find_area(agents_[area_turn_].pos);
        if (a >= 0) stay_[area_turn_].area = a;
    }
    // The survivor furthest behind (NumReservedWanderers).
    float last = 1e30f;
    for (int k = 0; k < team.n; ++k)
        if (team.s[k].alive) last = std::min(last, team.s[k].area >= 0 ? nav.flow(team.s[k].area) : -1.f);
    // [Bin] (0x1028fcc0) seen: its middle, its feet or its head, in a survivor's view (`look` false: in the open before them).
    auto seen = [&](const infected::Agent& a, int area, bool look = true) {
        for (float up : {35.f, 0.f, 64.f}) {
            const float p[3] = {a.pos[0], a.pos[1], a.pos[2] + up};
            if (areas::seen(nav, team, host, p, area, look)) return true;
        }
        return false;
    };
    // v1.0.6 What the special infected know of it (game/lurk.h). [Ours] one of them is looked at a frame.
    for (int k = 0; k < agent_count_; ++k) {
        seen_turn_ = (seen_turn_ + 1) % agent_count_;
        infected::Agent& a = agents_[seen_turn_];
        if (!infected::alive(&a) || a.cls == special::Class::None || special::boss(a.cls)) continue;
        const int at = nav.find_area(a.pos);
        if (at >= 0) a.lurk.area = stay_[seen_turn_].area = at;
        a.lurk.in_open = seen(a, a.lurk.area, false);
        a.lurk.in_view = a.lurk.in_open && seen(a, a.lurk.area);
#ifdef L4D2VITA_TEST_DISPLAY
        if (stay_[seen_turn_].told != static_cast<uint8_t>(a.lurk.act)) {
            stay_[seen_turn_].told = static_cast<uint8_t>(a.lurk.act);
            LOGI("special %d (class %d) at (%.0f %.0f %.0f): %s, %s%s", seen_turn_, static_cast<int>(a.cls), a.pos[0], a.pos[1], a.pos[2],
                 lurk::act_name(a.lurk.act), a.lurk.why ? a.lurk.why : "", a.lurk.in_view ? "; in view" : a.lurk.in_open ? "; in the open" : "");
        }
#endif
        break;
    }
    int gone = 0;
    for (int i = agent_count_ - 1; i >= 0; --i) {
        const infected::Agent& a = agents_[i];
        Stay& s = stay_[i];
        if (!infected::alive(&a) || special::boss(a.cls) || a.driver) continue;
        s.alive += dt;
        if (s.area < 0) continue;
        const bool open = st->potentially_visible(s.area);
        s.open = open ? 0.f : s.open + dt;
        s.near = st->active(s.area) ? 0.f : s.near + dt;
        float d;
        const areas::Survivor* by = team.nearest(a.pos, &d);
        if (a.cls != special::Class::None) {
            bool left = false;
            if (by && s.alive >= 1.f && !open && burn_left_[i] <= 0) {
                const bool flows = by->area >= 0 && nav.has_flow(by->area) && nav.has_flow(s.area);
                left = d > r.range || (s.open > 5.f && d > 1000.f && flows && fabsf(nav.flow(s.area) - nav.flow(by->area)) > r.range);
                if (by->area >= 0 && nav.flow(s.area) > nav.flow(by->area)) left = false;  // it is ahead of them
            }
            s.behind = left ? s.behind + dt : 0.f;
            if (s.behind < 0.5f) continue;
            LOGI("infected: a %s left behind at (%.0f %.0f %.0f), %.0f from the nearest survivor", special::model_name(a.cls), a.pos[0],
                 a.pos[1], a.pos[2], d);
            remove(i);
            ++gone;
            continue;
        }
        if (s.reserved && last > nav.flow(s.area)) s.reserved = false;
        if ((s.look_in -= dt) > 0) continue;
        s.look_in = 0.2f;
        bool now = false;  // whatever the distance
        if (!infected::stands_around(a)) {
            // [SDK] the time it takes to count as stuck: 100 units at a tenth of its speed.
            const float so_long = 100.f / (0.1f * tuning_.run_speed * a.speed_scale + 0.1f);
            if (a.stuck && a.stuck_for > so_long + 3.f && !open && !seen(a, s.area)) {
                const int sl = plan_[i].who + 1;
                if (sl >= 0 && sl < kSurvivors && surv_bile_[sl] > 0) ++*back;
                LOGI("infected: one stuck at (%.0f %.0f %.0f) taken away", a.pos[0], a.pos[1], a.pos[2]);
                remove(i);
                ++gone;
                continue;
            }
            if (s.alive < 30.f) continue;
        } else {
            if (s.reserved) continue;
            now = !r.wanderers && !seen(a, s.area);
            if (!now && s.alive < 2.f) continue;
        }
        if (!now) {
            if (open || !by) continue;
            if (d < r.range && (s.open < 3.f || s.near < 1.f)) continue;
            if (seen(a, s.area)) continue;
            st->add_population(s.area, 1);
        }
        remove(i);
        ++gone;
    }
    return gone;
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
    for (int i = 0; i < agent_count_; ++i)  // v0.50: commons only (the specials have their own limits)
        if (infected::alive(&agents_[i]) && agents_[i].cls == special::Class::None) ++n;
    return n;
}

int InfectedCrowd::living_of(special::Class c) const {
    int n = 0;
    for (int i = 0; i < agent_count_; ++i) n += agents_[i].cls == c && infected::alive(&agents_[i]);
    return n;
}

constexpr float kMapBurn = 30.f;  // [Bin] z_burning_lifetime

int InfectedCrowd::bodies(ent::Body* out, int max) const {
    // [Bin] ZOMBIE_* of the game: 1 Smoker, 2 Boomer, 3 Hunter, 4 Spitter, 5 Jockey, 6 Charger, 7 Witch, 8 Tank.
    static const uint8_t kGame[special::kClassCount] = {0, 1, 2, 3, 4, 5, 6, 8, 7};
    int n = 0;
    for (int i = 0; i < agent_count_ && n < max; ++i) {
        const infected::Agent& a = agents_[i];
        if (!infected::alive(&a)) continue;
        ent::Body& b = out[n++];
        b = ent::Body();
        b.id = ent::infected_entity(uid_[i]);
        memcpy(b.feet, a.pos, sizeof b.feet);
        b.radius = tuning_.hull_radius;
        b.height = tuning_.hull_height;
        b.ground = a.on_ground ? a.ground_model : -1;
        b.team = 3;
        b.cls = kGame[static_cast<int>(a.cls)];
        b.player = a.cls != special::Class::None && a.cls != special::Class::Witch;
    }
    return n;
}

void InfectedCrowd::world_moved(float dt, const coll::World& world, const ent::System& ents, const ent::Body* all, int count, const ent::Effects& fx) {
    if (puppet_) return;  // they stand where the host says
    for (int i = 0; i < agent_count_; ++i) {
        infected::Agent& a = agents_[i];
        if (!a.on_ground || a.ground_model < 0) continue;
        float d[3];
        ents.model_carry(a.ground_model, a.pos, d);
        for (int k = 0; k < 3; ++k) a.pos[k] += d[k];
    }
    for (const ent::Effects::Other& o : fx.others) {
        if (o.who < 0 || o.who >= count || !ent::is_infected(all[o.who].id)) continue;
        for (int i = 0; i < agent_count_; ++i) {
            if (ent::infected_entity(uid_[i]) != all[o.who].id || !infected::alive(&agents_[i])) continue;
            infected::Agent& a = agents_[i];
            for (int k = 0; k < 3; ++k) a.pos[k] += o.carry[k];
            a.yaw_deg = remainderf(a.yaw_deg + o.turn[1], 360.f);
            const float p2 = o.push[0] * o.push[0] + o.push[1] * o.push[1] + o.push[2] * o.push[2];
            if (p2 > 0) infected::push(&a, o.push, dt, world, tuning_);
            if (o.impulse[0] != 0 || o.impulse[1] != 0 || o.impulse[2] != 0) infected::push(&a, o.impulse, dt, world, tuning_);  // [Ours] ours have no speed to keep it in
            if (o.damage > 0) {
                const int was = attacker_;
                attacker_ = -2;  // nobody's kill
                // [Bin] 0x103f533a: the first burn sets it alight, which is all it takes for a common.
                if ((o.damage_type & dmg::kBurn) && burn_left_[i] <= 0) set_alight(i, kMapBurn);
                damage(i, o.damage, false, a.pos, 0, false);
                attacker_ = was;
            }
            break;
        }
    }
}

void InfectedCrowd::map_input(int entity, const char* input, const char* param) {
    if (puppet_) return;
    for (int i = 0; i < agent_count_; ++i) {
        if (ent::infected_entity(uid_[i]) != entity) continue;
        if (strcasecmp(input, "Kill") == 0) {
            remove(i);
        } else if (strcasecmp(input, "SetHealth") == 0) {
            const float h = static_cast<float>(atof(param));
            const int was = attacker_;
            attacker_ = -2;
            if (h > 0) agents_[i].health = h;
            else if (infected::alive(&agents_[i])) damage(i, agents_[i].health + 1.f, false, agents_[i].pos, 0, false);
            attacker_ = was;
        } else if (strcasecmp(input, "Ignite") == 0 && infected::alive(&agents_[i]) && burn_left_[i] <= 0) {
            set_alight(i, kMapBurn);
        }
        return;
    }
}

namespace {
// True if the segment a-b is blocked by the world (sight: solid brushes only).
bool blocked(const coll::World& w, const float a[3], const float b[3]) {
    return !w.clear(a, b, vmapfmt::CONTENTS_SOLID, true);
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
        const int ai = nav.random_reachable(start, max_dist * 1.5f, &rng, navm::NavMesh::kInfected);
        if (ai < 0 || ai == start) continue;
        if (nav.spawn_attr(ai) & (navm::kNavEmpty | navm::kNavPlayerStart | navm::kNavCheckpoint)) continue;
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
        const int set = set_at(nav, ai, false);
        for (int k = 0; k < n; ++k) {
            float spot[3];
            bool ok = false;
            for (int t = 0; t < 6 && !ok; ++t) ok = infected::find_spot(world, c, random01() * 360.f, 64.f + 96.f * random01(), tuning_, spot);
            if (!ok) memcpy(spot, c, sizeof spot), ok = k == 0;  // the area's own point for the first
            if (ok && add_agent(spot, set)) ++made;
        }
        if (made) {
            LOGI("infected: group of %d at nav area %d, %.0f units away, out of sight", made, ai, d);
            return made;
        }
    }
    return 0;
}

int InfectedCrowd::take_deaths(Death* out, int max) {
    const int n = deaths_n_ < max ? deaths_n_ : max;
    for (int k = 0; k < n; ++k) out[k] = death_[k];
    deaths_n_ = 0;
    return n;
}

// How fast it was: over its last tenth of a second.
void InfectedCrowd::note_death(int i, bool shot) {
    const infected::Agent& a = agents_[i];
    if (a.cls == special::Class::None && (a.mind.traits & uncommon::kFallen)) fallen_from_ = clock_ + uncommon::kNoFallenFor;  // v1.0.6
    if (deaths_n_ == 32) return;
    Death& d = death_[deaths_n_++];
    memcpy(d.pos, a.pos, sizeof d.pos);
    d.cls = a.cls;
    d.speed = 0;
    d.load = load_[i];
    d.punctured = shot && a.cls == special::Class::None && strstr(models_[a.model].name, "ceda");
    load_[i] = 0;
    if (trail_uid_[i] != uid_[i]) return;
    for (int k = 0; k < trail_n_[i]; ++k) {
        const int slot = (trail_head_[i] + kTrail - 1 - k) % kTrail;
        const float age = static_cast<float>(clock_ - trail_t_[i][slot]);
        if (age <= 0) continue;
        const float* e = trail_[i][slot];
        const float dx = a.pos[0] - e[0], dy = a.pos[1] - e[1], dz = a.pos[2] - e[2];
        d.speed = sqrtf(dx * dx + dy * dy + dz * dz) / age;
        if (age >= 0.1f) break;
    }
}

int InfectedCrowd::tanks_awake() const {
    int n = 0;
    for (int i = 0; i < agent_count_; ++i) n += agents_[i].cls == special::Class::Tank && infected::alive(&agents_[i]) && !infected::is_calm(agents_[i].state);
    return n;
}

// [Bin] every living infected within 1500 of the victim hears of it and is counted.
void InfectedCrowd::cover(int slot) {
    if (surv_bile_[slot] <= 0 && vomited_ < kSurvivors) {
        float f[3];
        survivor_feet(slot, f);
        int n = 0;
        for (int i = 0; i < agent_count_; ++i) {
            const float* p = agents_[i].pos;
            const float dx = p[0] - f[0], dy = p[1] - f[1], dz = p[2] - f[2];
            n += infected::alive(&agents_[i]) && dx * dx + dy * dy + dz * dz < 1500.f * 1500.f;
        }
        told_[vomited_++] = n;
    }
    surv_bile_[slot] = tuning_.sp.bile_time;
    float at[3];
    survivor_feet(slot, at);
    for (int j = 0; j < agent_count_; ++j) {  // [Bin] z_notice_it_range
        infected::Agent& b = agents_[j];
        if (!infected::alive(&b) || b.cls != special::Class::None) continue;
        const float o[3] = {at[0] - b.pos[0], at[1] - b.pos[1], at[2] - b.pos[2]};
        if (o[0] * o[0] + o[1] * o[1] + o[2] * o[2] <= 1500.f * 1500.f) cmind::attack(&b, cmind::Prey::survivor(slot), tuning_);
    }
    last_biled_ = slot;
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

void InfectedCrowd::remove(int i) {
    --agent_count_;
    if (i != agent_count_) {
        agents_[i] = agents_[agent_count_];
        memcpy(skin_[i], skin_[agent_count_], sizeof skin_[i]);
        memcpy(cube_[i], cube_[agent_count_], sizeof cube_[i]);
        visible_[i] = visible_[agent_count_];
        stay_[i] = stay_[agent_count_];
        load_[i] = load_[agent_count_];
        burn_left_[i] = burn_left_[agent_count_];
        mood_[i] = mood_[agent_count_];
        sees_[i] = sees_[agent_count_];
        biled_left_[i] = biled_left_[agent_count_];
        lured_[i] = lured_[agent_count_];
        lure_heard_[i] = lure_heard_[agent_count_];
        uid_[i] = uid_[agent_count_];
        rag_on_[i] = rag_on_[agent_count_];
        died_at_[i] = died_at_[agent_count_];
        body_left_[i] = body_left_[agent_count_];
        memcpy(trail_[i], trail_[agent_count_], sizeof trail_[i]);  // v0.63.5
        memcpy(trail_t_[i], trail_t_[agent_count_], sizeof trail_t_[i]);
        trail_n_[i] = trail_n_[agent_count_], trail_head_[i] = trail_head_[agent_count_], trail_uid_[i] = trail_uid_[agent_count_];
        legs_[i] = legs_[agent_count_];
        if (rag_on_[i]) rag_[i] = rag_[agent_count_];
        if (swing_uid_[agent_count_] == uid_[i]) swing_[i] = swing_[agent_count_], swing_uid_[i] = uid_[i];  // v1.1.0
    }
}

void InfectedCrowd::clear() {
    agent_count_ = 0;
    snaps_.clear();  // v0.62.5
    gib_count_ = gib_next_ = 0;  // v0.50.2
    for (Piece& p : pieces_) p.part = -1;  // v1.0.1
    // v0.50: nothing holds anyone; no bile, spit or acid left.
    for (int k = 0; k < kSurvivors; ++k) surv_slot_pinned_[k] = 0, marked_[k] = false, spared_[k] = surv_bile_[k] = surv_damage_[k] = surv_acid_t_[k] = surv_acid_[k] = stagger_t_[k] = 0, knock_[k] = Knock();
    led_ = 0;  // v0.66.1
    spit_count_ = acid_count_ = bounce_count_ = dying_count_ = 0;
    vomited_ = special_kill_count_ = deaths_n_ = 0;
    fallen_from_ = 0, jimmy_at_ = -1;  // v1.0.6
    last_biled_ = -1;
    rock_count_ = 0;  // v0.51
}

void InfectedCrowd::pose_job(void* self, int index, int worker) {
    InfectedCrowd* c = static_cast<InfectedCrowd*>(self);
    const int i = c->posing_[index];
    const infected::Agent& a = c->agents_[i];
    const vchrfmt::VchrView& body = c->body_model(i).view;
    {  // v0.66.4 where the game takes its light (it was the body's middle, [Ours]: still where that is a wall).
        const float middle[3] = {a.pos[0], a.pos[1], a.pos[2] + 36.f};
        float lit[3];
        special::light_point(a.cls, a.yaw_deg, a.pos, lit);
        render::CharacterRenderer::light_cube(lit, a.cls != special::Class::None, middle, c->cube_[i]);
    }
    if (c->rag_on_[i]) {
        // The ragdoll's bones, then the skinning matrices.
        float* world = c->scratch_[worker].world;
        if (body.jiggle_count) {  // v1.1.0
            if (c->swing_uid_[i] != c->uid_[i]) c->swing_[i].reset(), c->swing_uid_[i] = c->uid_[i];
            c->swing_[i].now = c->clock_;
        }
        ragdoll::bones(c->rag_[i], body, world, body.jiggle_count ? &c->swing_[i] : nullptr);
        for (uint32_t b = 0; b < body.header->bones.count; ++b) anim::mul34(world + b * 12, body.bones[b].pose_to_bone, c->skin_[i] + b * 12);
        return;
    }
    float m[12];
    a.model_matrix(m);
    a.anim.pose(&c->pose_[worker], &c->scratch_[worker]);
    jiggle::Body* swing = body.jiggle_count ? &c->swing_[i] : nullptr;  // v1.1.0
    if (swing) {
        if (c->swing_uid_[i] != c->uid_[i]) swing->reset(), c->swing_uid_[i] = c->uid_[i];
        swing->now = c->clock_;
    }
    anim::skin_matrices(body, c->pose_[worker], m, c->skin_[i], &c->scratch_[worker], swing);
}

void InfectedCrowd::think_job(void* self, int i, int) {
    InfectedCrowd* c = static_cast<InfectedCrowd*>(self);
    infected::Agent& a = c->agents_[i];
    const Plan& pl = c->plan_[i];
    const uint64_t tr = plat::now_us();
    if (pl.mode == Plan::RagStep)
        ragdoll::step(&c->rag_[i], c->body_model(i).view, c->think_dt_, *c->think_world_, c->rag_params_);
    else if (pl.mode == Plan::Think && !pl.led) {
        a.burning = c->burn_left_[i] > 0;  // v0.51.3: on fire, for its behaviour
        if (a.driver) infected::drive(&a, c->think_dt_, c->drive_[(a.driver - 1) & 3], pl.ctx, c->tuning_);  // v1.1.0
        else infected::update(&a, c->think_dt_, pl.ctx, c->tuning_);
    }
    c->plan_ms_[i] = (plat::now_us() - tr) / 1000.f;
}

void InfectedCrowd::note_trail(int i, double t) {
    if (trail_uid_[i] != uid_[i]) trail_uid_[i] = uid_[i], trail_n_[i] = trail_head_[i] = 0;
    const infected::Agent& a = agents_[i];
    float* e = trail_[i][trail_head_[i]];
    e[0] = a.pos[0], e[1] = a.pos[1], e[2] = a.pos[2], e[3] = a.yaw_deg;
    trail_t_[i][trail_head_[i]] = t;
    trail_head_[i] = static_cast<uint8_t>((trail_head_[i] + 1) % kTrail);
    if (trail_n_[i] < kTrail) ++trail_n_[i];
}

void InfectedCrowd::start_ragdoll(int i) {
    infected::Agent& a = agents_[i];
    const vchrfmt::VchrView& body = models_[a.model].view;
    if (!rag_ok_[a.model]) return;
    // v0.63.5 [SDK] C_BaseAnimating::BecomeRagdollOnClient: the ragdoll starts moving as the
    // bones moved over the last boneDt 0.1 s (bones set up at curtime - 0.1 and at curtime, in
    // the world, so the entity's own movement counts). The pose then is this animation that much
    // earlier, where the agent stood and faced then. Before, the motion was the last frame's
    // alone, so one frame's jump in a clip became the body's speed.
    const float rate = a.anim.cycle_rate();
    anim::Animator then = a.anim;
    auto rewind = [&](float secs) {  // `then` = the animation `secs` earlier; the seconds it went back
        float c = a.anim.cycle() - secs * rate;
        if (a.anim.looping()) c -= floorf(c);
        else if (c < 0) secs = rate > 0 ? a.anim.cycle() / rate : 0.f, c = 0;
        then.set_cycle(c);
        return secs;
    };
    float back = rewind(0.1f);
    // Where the agent was then: between the frame starts around that time, newest first from now.
    float was[4] = {a.pos[0], a.pos[1], a.pos[2], a.yaw_deg}, newer[4];
    memcpy(newer, was, sizeof newer);
    float newer_age = 0;
    bool found = false;
    if (trail_uid_[i] != uid_[i]) trail_n_[i] = 0;
    for (int k = 0; k < trail_n_[i] && !found; ++k) {
        const int slot = (trail_head_[i] + kTrail - 1 - k) % kTrail;
        const float age = static_cast<float>(clock_ - trail_t_[i][slot]);
        const float* e = trail_[i][slot];
        if (age < back) {
            newer_age = age;
            memcpy(newer, e, sizeof newer);
            continue;
        }
        const float f = age > newer_age ? (back - newer_age) / (age - newer_age) : 1.f;
        float dy = e[3] - newer[3];
        dy -= 360.f * floorf((dy + 180.f) / 360.f);
        for (int q = 0; q < 3; ++q) was[q] = newer[q] + (e[q] - newer[q]) * f;
        was[3] = newer[3] + dy * f;
        found = true;
    }
    if (!found) {  // nothing kept from that long ago: from the oldest kept, over the time since
        back = rewind(newer_age);
        const float f = newer_age > 0 ? back / newer_age : 0.f;
        float dy = newer[3] - a.yaw_deg;
        dy -= 360.f * floorf((dy + 180.f) / 360.f);
        for (int q = 0; q < 3; ++q) was[q] = a.pos[q] + (newer[q] - a.pos[q]) * f;
        was[3] = a.yaw_deg + dy * f;
    }
    static float now[anim::kMaxBones * 12], prev[anim::kMaxBones * 12], tmp[render::kMaxSkinBones * 12];
    const uint32_t nb = body.header->bones.count;
    float m[12];
    a.model_matrix(m);
    a.anim.pose(&pose_[0], &scratch_[0]);
    anim::skin_matrices(body, pose_[0], m, tmp, &scratch_[0]);
    memcpy(now, scratch_[0].world, nb * 12 * sizeof(float));
    {
        const float yr = was[3] * 3.14159265f / 180.f, cy = cosf(yr), sy = sinf(yr);
        const float mp[12] = {cy, -sy, 0, was[0], sy, cy, 0, was[1], 0, 0, 1, was[2]};
        then.pose(&pose_[0], &scratch_[0]);
        anim::skin_matrices(body, pose_[0], mp, tmp, &scratch_[0]);
        memcpy(prev, scratch_[0].world, nb * 12 * sizeof(float));
    }
    if (a.cls == special::Class::Boomer && burst(i, body, prev, now, back)) return;
    rag_on_[i] = ragdoll::start(&rag_[i], body, prev, now, back, rag_ref_[a.model]);
    // v1.1.0 [SDK] BecomeRagdoll: the nearest phys_ragdollmagnet adds its force ([Data] the hospital's top floor: out of the window).
    const float middle[3] = {a.pos[0], a.pos[1], a.pos[2] + 36.f};
    float j[3];
    if (rag_on_[i] && magnet && magnet(middle, j)) ragdoll::push_all(&rag_[i], j);
}

// v1.1.0 [Bin] client.dll 0x100f8700, 0x1002d240: a bullet gives the fallen it meets a push of z_ragdoll_impact_strength 500
// where it hits, on the root body, unless more than one of them is moving.
void InfectedCrowd::shot_dead(const float from[3], const float to[3]) {
    int moving = 0;
    for (int i = 0; i < agent_count_; ++i) moving += rag_on_[i] && !rag_[i].asleep;
    if (moving > 1) return;
    const float d[3] = {to[0] - from[0], to[1] - from[1], to[2] - from[2]}, l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (l < 1.f) return;
    for (int i = 0; i < agent_count_; ++i) {
        if (!rag_on_[i]) continue;
        float t = 1.f;
        if (ragdoll::line(rag_[i], from, to, &t) < 0) continue;
        const float at[3] = {from[0] + d[0] * t, from[1] + d[1] * t, from[2] + d[2] * t}, j[3] = {d[0] / l * 500.f, d[1] / l * 500.f, d[2] / l * 500.f};
        ragdoll::push(&rag_[i], 0, j, at);
    }
}

// The bones (3x4 each) of a model that takes a body's place: those of the same names where the body's are, the
// others at their parents as in the bind pose.
static void take_bones(const vchrfmt::VchrView& to, const vchrfmt::VchrView& body, const float* from, float* out) {
    const uint32_t n = to.header->bones.count;
    static uint8_t known[anim::kMaxBones];
    float inv[12], rel[12];
    for (uint32_t b = 0; b < n; ++b) {
        known[b] = 0;
        for (uint32_t k = 0; k < body.header->bones.count && !known[b]; ++k)
            if (strcasecmp(to.str(to.bones[b].name), body.str(body.bones[k].name)) == 0) memcpy(out + b * 12, from + k * 12, 12 * sizeof(float)), known[b] = 1;
    }
    auto beside = [&](uint32_t b, uint32_t by) {  // b's place as the bind pose has it from by's
        inv34(to.bones[b].pose_to_bone, inv);
        anim::mul34(to.bones[by].pose_to_bone, inv, rel);
        anim::mul34(out + by * 12, rel, out + b * 12);
        known[b] = 1;
    };
    for (uint32_t b = n; b-- > 0;)  // (a root of its own above one that is known)
        if (known[b] && to.bones[b].parent >= 0 && !known[to.bones[b].parent]) beside(static_cast<uint32_t>(to.bones[b].parent), b);
    for (uint32_t b = 0; b < n; ++b) {
        if (known[b]) continue;
        if (to.bones[b].parent >= 0) beside(b, static_cast<uint32_t>(to.bones[b].parent));
        else memcpy(out + b * 12, from, 12 * sizeof(float));
    }
}

// v1.0.1 [Bin] server.dll 0x1032acce: a Boomer that dies falls as "exploded_boomer", what is left below his belly.
// client.dll 0x10224451: the head goes straight up, an arm and three chunks any way up; 0x10222800: each from where its
// bones are, as fast as they were, the first bone 5000 and the second 500 units a second faster (500 and 50 units
// within the 0.1 s a ragdoll's start motion is taken from; only the second has a body).
static const char* const kPieces[] = {"exploded_boomer_head", "exploded_boomer_rarm", "exploded_boomer_steak1", "exploded_boomer_steak2",
                                      "exploded_boomer_steak3"};
bool InfectedCrowd::burst(int i, const vchrfmt::VchrView& body, const float* prev, const float* now, float back) {
    static float at[anim::kMaxBones * 12], was[anim::kMaxBones * 12];
    const int legs = part(agents_[i].model == kSheBoomerSlot ? "exploded_boomette" : "exploded_boomer");  // v1.0.6 [Bin] 0x1032ad00
    if (legs < 0 || !parts_[static_cast<size_t>(legs)]->rag_ok) return false;  // (an older conversion)
    const Part& l = *parts_[static_cast<size_t>(legs)];
    take_bones(l.m.view, body, now, at);
    take_bones(l.m.view, body, prev, was);
    if (!ragdoll::start(&rag_[i], l.m.view, was, at, back, l.ref)) return false;
    rag_on_[i] = true;
    legs_[i] = static_cast<int16_t>(legs);
    auto rnd = [&](float lo, float hi) { return lo + (hi - lo) * static_cast<float>(anim::next_random(&cut_rng_) >> 8) / 16777216.f; };
    int thrown = 0;
    for (int k = 0; k < 5; ++k) {
        const int pi = part(kPieces[k]);
        if (pi < 0 || !parts_[static_cast<size_t>(pi)]->rag_ok) continue;
        const Part& p = *parts_[static_cast<size_t>(pi)];
        float dir[3] = {0, 0, 100.f};
        if (k > 0) dir[0] = rnd(-100.f, 100.f), dir[1] = rnd(-100.f, 100.f), dir[2] = rnd(25.f, 75.f);
        const float len = sqrtf(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
        take_bones(p.m.view, body, now, at);
        take_bones(p.m.view, body, prev, was);
        for (uint32_t b = 0; b < 2 && b < p.m.view.header->bones.count; ++b)
            for (int c = 0; c < 3; ++c) was[b * 12 + c * 4 + 3] -= dir[c] / len * (b == 0 ? 500.f : 50.f) * (back / 0.1f);
        Piece& q = pieces_[piece_next_];
        piece_next_ = (piece_next_ + 1) % kMaxPieces;
        q.part = ragdoll::start(&q.rag, p.m.view, was, at, back, p.ref) ? pi : -1;
        q.id = next_piece_++;
        thrown += q.part >= 0;
    }
    LOGI("burst: a Boomer at (%.0f %.0f %.0f): his legs and %d pieces", agents_[i].pos[0], agents_[i].pos[1], agents_[i].pos[2], thrown);
    return true;
}

// [Bin] client.dll 0x10224561, 0x102246ba: smoke from every piece but the head, and from the legs.
int InfectedCrowd::trailing(Trailing* out, int max) const {
    int n = 0;
    for (const Piece& p : pieces_) {
        if (p.part < 0 || n >= max || strcmp(parts_[static_cast<size_t>(p.part)]->name.c_str(), "exploded_boomer_head") == 0) continue;
        out[n].id = p.id;
        out[n].name = "boomer_chunk_smoke";
        ragdoll::root_origin(p.rag, out[n++].pos);
    }
    for (int i = 0; i < agent_count_ && n < max; ++i) {
        if (!rag_on_[i] || legs_[i] < 0) continue;
        out[n].id = uid_[i] | 0x80000000u;
        out[n].name = "boomer_leg_smoke";
        ragdoll::root_origin(rag_[i], out[n++].pos);
    }
    return n;
}

// The survivors as a Charger meets them: slot 0 the player.
void InfectedCrowd::line_up(infected::Context* ctx) {
    infected::Context::Body& me = team_[0];
    memcpy(me.feet, last_player_, sizeof me.feet);
    me.height = player_height_;
    me.up = !player_dead_ && !player_down_;
    me.character = player_character_;
    for (int k = 0; k < other_count_; ++k) {
        infected::Context::Body& b = team_[k + 1];
        memcpy(b.feet, others_[k].feet, sizeof b.feet);
        b.height = others_[k].height;
        b.up = !others_[k].dead && !others_[k].down;
        b.character = others_[k].character;
    }
    // v0.66.6 what the commons see and hear of them.
    me.alive = !player_dead_;
    me.held = surv_slot_pinned_[0] != 0;
    me.on_ladder = scene_.player_on_ladder;
    me.eye = player_eye_;
    me.flashlight = flashlight_;
    if (have_look_) memcpy(me.look, player_look_, sizeof me.look);
    memcpy(me.vel, player_vel_, sizeof me.vel);
    shot_ago_[0] = fminf(shot_ago_[0], fired_ago_);
    for (int k = 0; k < other_count_; ++k) {
        infected::Context::Body& b = team_[k + 1];
        const Other& o = others_[k];
        b.alive = !o.dead;
        b.held = surv_slot_pinned_[k + 1] != 0;
        b.on_ladder = o.on_ladder;
        b.eye = o.eye_height;
        b.flashlight = o.flashlight;
        memcpy(b.look, o.look, sizeof b.look);
        memcpy(b.vel, o.vel, sizeof b.vel);
    }
    for (int k = 0; k <= other_count_; ++k) {
        infected::Context::Body& b = team_[k];
        b.biled = surv_bile_[k] > 0 || marked_[k];
        b.fired_ago = shot_ago_[k];
        b.ran_for = ran_for_[k];
        b.hurt_ago = hurt_ago_[k];
        b.area = nav_now_ && nav_now_->ok() ? nav_now_->nearest_area(b.feet, 120.f) : -1;
        b.flow = b.area >= 0 && nav_now_->has_flow(b.area) ? nav_now_->flow(b.area) : -1e30f;
    }
    ctx->team = team_;
    ctx->team_n = 1 + other_count_;
}

void InfectedCrowd::lead(float dt, const coll::World& world, const navm::NavMesh* nav) {
    if (led_ || puppet_) return;
    for (Knock& k : knock_) k = Knock();  // they count for one frame
    if (!surv_slot_pinned_[0]) return;
    for (int i = 0; i < agent_count_; ++i) {
        infected::Agent& a = agents_[i];
        if (static_cast<int>(uid_[i]) != surv_slot_pinned_[0]) continue;
        if (a.cls != special::Class::Charger || a.state != infected::State::Ability || !infected::alive(&a) || rag_on_[i]) return;
        infected::Context ctx;
        ctx.world = &world;
        ctx.nav = nav;
        ctx.player = last_player_;
        ctx.player_eye_height = player_eye_;
        ctx.player_down = player_down_;
        ctx.obstacle = obstacle;
        line_up(&ctx);
        note_trail(i, clock_);
        a.burning = burn_left_[i] > 0;
        infected::update(&a, dt, ctx, tuning_);
        led_ = uid_[i];
        settle_charge(i);  // a slam is the survivor's in the same frame
        return;
    }
}

void InfectedCrowd::look_up_eyes(int i) {
    infected::Agent& a = agents_[i];
    const vchrfmt::VchrView& body = models_[a.model].view;
    if (forward_[a.model] < 0) {
        a.mind.eye_in = 1e9f;
        return;
    }
    const vchrfmt::VchrAttachment& at = body.attachments[forward_[a.model]];
    static float skin[render::kMaxSkinBones * 12];
    float m[12], w[12];
    a.model_matrix(m);
    a.anim.pose(&pose_[0], &scratch_[0]);
    anim::skin_matrices(body, pose_[0], m, skin, &scratch_[0]);
    anim::mul34(scratch_[0].world + at.bone * 12, at.local, w);
    const float eye[3] = {w[3] - a.pos[0], w[7] - a.pos[1], w[11] - a.pos[2]}, look[3] = {w[0], w[4], w[8]};
    cmind::set_eyes(&a, eye, look);
}

bool InfectedCrowd::eyes_of(uint32_t uid, float at[3]) const {
    const int i = by_uid(uid);
    if (i < 0 || !infected::alive(&agents_[i])) return false;
    const infected::Agent& a = agents_[i];
    memcpy(at, a.pos, 12);
    at[2] += a.cls == special::Class::None ? a.mind.eye[2] : tuning_.eye_height;
    return true;
}

int InfectedCrowd::by_uid(uint32_t uid) const {
    for (int j = 0; j < agent_count_; ++j)
        if (uid_[j] == uid) return j;
    return -1;
}

// v0.66.6 What is round the commons this frame (cmind::Around).
void InfectedCrowd::gather(const coll::World& world, const navm::NavMesh* nav, float dt, infected::Context* ctx) {
    way_.solid = &world;
    way_.nav = nav;
    if (thing && !way_.thing) way_.thing = thing;
    in_area_.assign(nav && nav->ok() ? nav->area_count() : 0u, 0);
    around_.other_n = 0;
    for (int i = 0; i < agent_count_; ++i) {
        const infected::Agent& a = agents_[i];
        if (!infected::alive(&a)) continue;
        const bool common = a.cls == special::Class::None;
        const cmind::Mind& m = a.mind;
        if (common && m.area >= 0 && static_cast<size_t>(m.area) < in_area_.size() && in_area_[static_cast<size_t>(m.area)] < 255) ++in_area_[static_cast<size_t>(m.area)];
        if (around_.other_n >= cmind::kMaxOthers) continue;
        cmind::Other& o = near_[around_.other_n++];
        o = cmind::Other();
        memcpy(o.feet, a.pos, sizeof o.feet);
        o.uid = uid_[i];
        o.half = common ? 0.5f * zloco::kWidth : 16.f;
        o.height = common ? m.legs.height() : 72.f;
        o.standing = !common || m.legs.posture == zloco::Posture::Stand;
        o.special = !common && a.cls != special::Class::Witch;
        o.witch = a.cls == special::Class::Witch;
        o.enraged = common ? m.arousal == 2 || burn_left_[i] > 0 : a.startled;
        o.biled = biled_left_[i] > 0;
        o.moving = a.anim.ground_speed() > 50.f;
    }
    around_.way = &way_;
    around_.crowd = in_area_.empty() ? nullptr : in_area_.data();
    around_.areas = scene_.areas;
    around_.others = near_;
    around_.panic = scene_.panic;
    around_.daylight = scene_.daylight;
    around_.ready = scene_.ready;
    around_.fog_end = scene_.fog_end;
    around_.specials = scene_.specials;
    around_.lure[cmind::kBeeping] = lure_on_;
    memcpy(around_.lure_at[cmind::kBeeping], lure_pos_, sizeof lure_pos_);
    // [Bin] the bile on the floor calls them from anywhere, twice a second (info_goal_infected_chase).
    puddle_left_ = fmaxf(puddle_left_ - dt, 0.f);
    around_.lure[cmind::kBile] = puddle_left_ > 0;
    memcpy(around_.lure_at[cmind::kBile], puddle_, sizeof puddle_);
    bool calls = false;
    if (puddle_left_ > 0 && (puddle_in_ -= dt) <= 0) puddle_in_ += 0.5f, calls = true;
    // [Bin] v5c4: who runs, standing, is heard. Our survivors walk at 100.
    for (int k = 0; k <= other_count_; ++k) {
        const infected::Context::Body& b = team_[k];
        const bool runs = b.up && !b.held && b.height > 60.f && b.vel[0] * b.vel[0] + b.vel[1] * b.vel[1] > 101.f * 101.f;
        ran_for_[k] = runs ? ran_for_[k] + dt : 0.f;
        hurt_ago_[k] = fminf(hurt_ago_[k] + dt, 1e9f);
        shot_ago_[k] += dt;
        if (runs) heard_ |= static_cast<uint8_t>(1u << k);
    }
    for (int i = 0; i < agent_count_; ++i) {
        infected::Agent& a = agents_[i];
        if (a.cls != special::Class::None) continue;
        a.mind.heard |= heard_;
        if (calls) a.mind.lured |= 1u << cmind::kBile;
        if (a.mind.eye_in <= 0 && a.mind.begun && infected::alive(&a) && !rag_on_[i]) look_up_eyes(i);
    }
    heard_ = 0;
    ctx->around = &around_;
}

// v0.66.6 Its blows on survivors and on its own kind, and whom it knocked aside.
void InfectedCrowd::hand_over(int i) {
    infected::Agent& a = agents_[i];
    cmind::Mind& m = a.mind;
    for (int k = 0; k < kSurvivors; ++k)
        for (; m.hits[k] > 0; --m.hits[k]) {
            if (k == 0) {
                ++a.hits_on_player;
            } else if (other_hit_count_ < 64) {
                other_hits_[other_hit_count_].who = k - 1;
                other_hits_[other_hit_count_].cls = special::Class::None;
                other_hits_[other_hit_count_].uid = uid_[i];
                memcpy(other_hits_[other_hit_count_++].from, a.pos, 12);
            }
        }
    if (m.hits_it) {
        const int j = by_uid(m.hit_uid);
        for (; m.hits_it > 0; --m.hits_it)
            if (j >= 0 && infected::alive(&agents_[j])) damage(j, 10.f, false, a.pos, 0, true, uid_[i]);  // [Bin] z_attack_infected_it_damage
    }
    if (m.push.slot >= 0 && m.push.slot < kSurvivors) run_aside_[m.push.slot] = m.push;
    m.push.slot = -1;
    for (; m.knock_told < m.knock_n; ++m.knock_told) {
        const int j = by_uid(m.knocks[m.knock_told]);
        if (j >= 0 && infected::alive(&agents_[j]) && agents_[j].cls == special::Class::None) cmind::shove(&agents_[j], a.pos, false, tuning_);
    }
}

void InfectedCrowd::begin_update(float dt, const coll::World& world, const navm::NavMesh* nav, const float player_feet[3],
                                 float player_eye_height, bool player_down, const rmath::Mat4* vp) {
    step_gibs(dt, world);  // v0.50.2
    step_rocks(dt, world);  // v0.51
    clock_ += dt;      // v0.63.5
    nav_now_ = nav;    // v0.66.2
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
    // v0.62.9 the others' too: an infected took every other survivor for standing still, and
    // stopped to punch one running past.
    for (int o = 0; o < other_count_; ++o) {
        float v[3] = {0, 0, 0}, v2 = 0;
        if (o < others_seen_ && dt > 0)
            for (int k = 0; k < 3; ++k) {
                v[k] = (others_[o].feet[k] - others_last_[o][k]) / dt;
                v2 += v[k] * v[k];
            }
        const bool ok = v2 < 1000.f * 1000.f;  // else a teleport
        for (int k = 0; k < 3; ++k) others_[o].vel[k] = ok ? v[k] : 0.f;
        if (dt > 0) memcpy(others_last_[o], others_[o].feet, 12);
    }
    if (dt > 0) others_seen_ = other_count_;
    ctx.player_vel = player_vel_;
    ctx.player_look = have_look_ ? player_look_ : nullptr;
    ctx.player_flashlight = flashlight_;
    ctx.player_fired_ago = fired_ago_;
    ctx.obstacle = obstacle;  // v0.65.0
    player_down_ = player_down;  // v0.66.1
    player_eye_ = player_eye_height;
    line_up(&ctx);
    gather(world, nav, dt, &ctx);
    const uint32_t led = led_;
    led_ = 0;
    step_ = CrowdStats();
    rag_awake_ = rag_count_ = 0;
    rag_params_.mask = vmapfmt::MASK_SOLID;
    const uint64_t t0 = plat::now_us();
    trim_bodies(dt, vp);  // v0.67.0
    // v0.49 (phase 10): three passes. 1, main thread: removals, burning, and each infected's
    // target, with the target's position copied (no worker reads another infected while it
    // moves). 2, every core (think_job): each infected's behaviour or ragdoll step; they share
    // only read-only data, and the collision world and nav mesh keep scratch per thread
    // (game/thread_slot.h). 3, main thread, in index order as before: hits, deaths, counts.
    for (int i = 0; i < agent_count_;) {
        infected::Agent& a = agents_[i];
        const float dx = a.pos[0] - player_feet[0], dy = a.pos[1] - player_feet[1];
        const bool dead = !infected::alive(&a);
        const float discard = tuning_.corpse_discard_range;
        // v0.51: a living Tank or Witch stays wherever the survivors go. v0.51.2 [Bin] a retreating
        // Witch is gone after z_witch_retreat_min_duration with no survivor within
        // z_witch_retreat_exit_range and unseen for z_witch_retreat_exit_hidden_duration (seen:
        // by the player; the bots' sight is not counted).
        const bool boss = !dead && (special::boss(a.cls) || a.driver) && !a.retreating;
        bool witch_gone = false;
        if (!dead && a.cls == special::Class::Witch && a.retreating) {
            float nearest = player_dead_ ? 1e30f : dx * dx + dy * dy;
            for (int k = 0; k < other_count_; ++k) {
                if (others_[k].dead) continue;
                const float ox = a.pos[0] - others_[k].feet[0], oy = a.pos[1] - others_[k].feet[1];
                if (ox * ox + oy * oy < nearest) nearest = ox * ox + oy * oy;
            }
            witch_gone = nearest < 1e29f && nearest > tuning_.sp.witch_retreat_exit * tuning_.sp.witch_retreat_exit &&
                         a.retreat_t > tuning_.sp.witch_retreat_min_time && a.unseen_t > tuning_.sp.witch_retreat_hidden_time;
        }
        if (witch_gone || (!ruled_ && !boss && !dead && dx * dx + dy * dy > 3000.f * 3000.f) ||  // [Ours] no director: far behind
            (!a.on_ground && a.fall_from - a.pos[2] > 2048.f) ||          // fell out of the world
            (dead && dx * dx + dy * dy > discard * discard) ||            // [Bin] z_ragdoll_discard_range
            (rag_on_[i] && rag_[i].b[0].x[2] < a.pos[2] - 4096.f)) {      // ragdoll fell out of the world
            remove(i);
            continue;
        }
        Plan& pl = plan_[i];
        pl = Plan();
        pl.ctx = ctx;
        pl.led = led && uid_[i] == led;
        if (!rag_on_[i] && !pl.led) note_trail(i, clock_ - dt);  // v0.63.5 where it starts this frame
        if (rag_on_[i]) {
            a.dead_for += dt;
            pl.mode = rag_[i].asleep ? Plan::RagAsleep : Plan::RagStep;
            ++i;
            continue;
        }
        pl.mode = Plan::Think;
        pl.dead = dead;
        pl.clip_done = dead && (!a.death_clip || a.anim.finished());
        // v0.44: fire and bile wear off; a burning common takes [Bin] inferno_damage a second
        // ([Ours] while it burns, not only inside the flames).
        if (!dead && burn_left_[i] > 0) {
            if (special::boss(a.cls)) {
                // v0.51 [Bin] a burning Tank burns to death in tank_burn_duration (by difficulty),
                // a Witch in z_witch_burn_time ([Ours] reading: their full health over that time);
                // the fire stays on them.
                const int c = static_cast<int>(a.cls);
                const float full = tuning_.sp.health[c] * (a.cls == special::Class::Tank ? tuning_.sp.tank_health_scale : 1.f);
                const float secs = a.cls == special::Class::Tank ? tuning_.sp.tank_burn_time[difficulty_] : tuning_.sp.witch_burn_time;
                burn_left_[i] = 1e9f;
                damage(i, full / secs * dt, false, a.pos, 0, false);
            } else {
                burn_left_[i] -= dt;
                damage(i, 40.f * dt, false, a.pos, 0, false);
            }
        }
        if (biled_left_[i] > 0) biled_left_[i] -= dt;
        // v0.44: a lure (pipe bomb) or a biled common: the target instead of the survivor.
        if (a.cls == special::Class::None) {  // v0.66.6 whom it goes for is its own affair (common_mind.h)
            if (!dead && a.mind.begone) {  // [Bin] stuck for over three seconds where no survivor could see it
                remove(i);
                continue;
            }
            const cmind::Prey v = cmind::prey(a.mind);
            pl.who = !dead && v.kind == cmind::Prey::Survivor ? v.slot - 1 : -1;
            pl.lured = !dead && v.kind != cmind::Prey::Survivor && v.kind != cmind::Prey::Nobody;
            pl.ctx.self = uid_[i];
            ++i;
            continue;
        }
        if (a.driver) {  // v1.1.0 whom it goes for is the player's affair (infected::drive)
            lured_[i] = false;
            pl.who = a.victim == -2 ? -1 : a.victim;
            pl.ctx.player = nullptr;
            pl.ctx.self = uid_[i];
            if (dead) a.driver = 0;
            ++i;
            continue;
        }
        bool target = false;
        // (v0.66.1 nor does a special that is at it turn away)
        if (!dead && biled_left_[i] <= 0 && !special::boss(a.cls) && !(a.cls != special::Class::None && a.victim != -2)) {  // v0.51: bosses ignore lures
            float best = 1e30f;
            if (lure_on_ && lure_heard_[i]) {
                memcpy(pl.target, lure_pos_, 12);
                target = true;
                best = 0;
            }
            if (!target)
                for (int j = 0; j < agent_count_; ++j) {
                    if (j == i || biled_left_[j] <= 0 || !infected::alive(&agents_[j])) continue;
                    const float bx = a.pos[0] - agents_[j].pos[0], by = a.pos[1] - agents_[j].pos[1];
                    const float d2 = bx * bx + by * by;
                    if (d2 <= bile_range_ * bile_range_ && d2 < best) {
                        best = d2;
                        pl.victim = j;
                    }
                }
            if (pl.victim >= 0) {
                memcpy(pl.target, agents_[pl.victim].pos, 12);
                target = true;
            }
        }
        if (target) {
            if (!lured_[i]) infected::rush(&a, tuning_);
            lured_[i] = true;
            pl.lured = true;
            pl.ctx.player = pl.target;
            pl.ctx.player_vel = nullptr;
            pl.ctx.player_down = false;
            pl.ctx.baited = true;  // v1.0.6
        } else if (!dead && a.cls != special::Class::None && a.victim != -2) {
            // v0.50: a special keeps the survivor it went for until its ability ends.
            lured_[i] = false;
            pl.who = a.victim;
            // (v0.66.1 a charge goes on without the one it was meant for)
            const bool charging = a.cls == special::Class::Charger && a.phase == infected::Phase::Fly && a.pin == infected::Pin::None;
            if (!survivor_alive(a.victim + 1) && !charging) {
                infected::release(&a, false, tuning_);
                pl.who = -1;
                if (a.cls == special::Class::Witch) {
                    a.retreating = true;  // v0.51: her victim is dead
                    a.victim = -2;
                }
            }
            if (pl.who >= 0) {
                pl.ctx.player = others_[pl.who].feet;
                pl.ctx.player_vel = others_[pl.who].vel;
                pl.ctx.player_look = nullptr;
                pl.ctx.player_flashlight = false;
                pl.ctx.player_fired_ago = 1e9f;
                pl.ctx.player_eye_height = others_[pl.who].eye_height;
                pl.ctx.player_down = others_[pl.who].down;
            }
        } else {
            lured_[i] = false;
            // v0.50 [Bin] a survivor covered in a Boomer's bile is "IT": infected within
            // z_notice_it_range go for them.
            int it = -2;
            float it_d = 1500.f * 1500.f;
            for (int sl = 0; sl < kSurvivors && a.cls == special::Class::None; ++sl) {
                if ((surv_bile_[sl] <= 0 && !marked_[sl]) || !survivor_alive(sl)) continue;
                float f[3];
                survivor_feet(sl, f);
                const float bx = a.pos[0] - f[0], by = a.pos[1] - f[1], bz = a.pos[2] - f[2];
                if (bx * bx + by * by + bz * bz < it_d) {
                    it_d = bx * bx + by * by + bz * bz;
                    it = sl - 1;
                }
            }
            if (it != -2) {
                pl.who = it;
                if (infected::is_calm(a.state)) infected::rush(&a, tuning_);
            }
            // v0.45: the nearest survivor, the player or a bot.
            if (it == -2 && other_count_ > 0) {
                const float px = a.pos[0] - player_feet[0], py = a.pos[1] - player_feet[1], pz = a.pos[2] - player_feet[2];
                float best = player_dead_ ? 1e30f : px * px + py * py + pz * pz;
                for (int k = 0; k < other_count_; ++k) {
                    if (others_[k].dead) continue;
                    const float ox = a.pos[0] - others_[k].feet[0], oy = a.pos[1] - others_[k].feet[1], oz = a.pos[2] - others_[k].feet[2];
                    const float d2 = ox * ox + oy * oy + oz * oz;
                    if (d2 < best) {
                        best = d2;
                        pl.who = k;
                    }
                }
            }
            if (pl.who >= 0) {
                pl.ctx.player = others_[pl.who].feet;
                pl.ctx.player_vel = others_[pl.who].vel;
                pl.ctx.player_look = nullptr;
                pl.ctx.player_flashlight = false;
                pl.ctx.player_fired_ago = 1e9f;
                pl.ctx.player_eye_height = others_[pl.who].eye_height;
                pl.ctx.player_down = others_[pl.who].down;
            }
        }
        if (a.cls != special::Class::None) {
            const int sl = pl.who + 1;
            pl.ctx.slot = sl;  // v0.66.1
            pl.ctx.player_pinned = surv_slot_pinned_[sl] != 0 && surv_slot_pinned_[sl] != static_cast<int>(uid_[i]);
            pl.ctx.player_spared = spared_[sl] > 0;  // v1.0.6
            if (pl.who == -1 && player_dead_) pl.ctx.player = nullptr;
            // [Ours] the Jockey steers its rider away from the other survivors.
            if (a.pin == infected::Pin::Ride) {
                float mx = 0, my = 0;
                int n = 0;
                for (int o = 0; o < kSurvivors; ++o) {
                    if (o == sl || !survivor_alive(o)) continue;
                    float f[3];
                    survivor_feet(o, f);
                    mx += f[0];
                    my += f[1];
                    ++n;
                }
                float f[3];
                survivor_feet(sl, f);
                if (n > 0) {
                    float dx = f[0] - mx / n, dy = f[1] - my / n;
                    const float l = sqrtf(dx * dx + dy * dy);
                    if (l > 1.f) {
                        a.ride_dir[0] = dx / l;
                        a.ride_dir[1] = dy / l;
                    }
                }
            }
        }
        ++i;
    }
    think_dt_ = dt;
    think_world_ = &world;
    think_seen_ = vp != nullptr;
    if (vp) think_vp_ = *vp;
    // v0.49 hardware: with the pass split among all three cores the caller waited 2-3 ms for the workers (they share
    // cores 1 and 2 with the audio threads). v1.0.6 It does not wait any more, it draws the world meanwhile; only what
    // is hardly any work is done here at once. [Ours]
    constexpr float kAsideAboveMs = 0.4f;
    aside_ = think_total_ms_ >= kAsideAboveMs;
    if (aside_) jobs_.start(agent_count_, think_job, this);
    else
        for (int k = 0; k < agent_count_; ++k) think_job(this, k, 0);
    begin_ms_ = (plat::now_us() - t0) / 1000.f;
}

void InfectedCrowd::end_update() {
    const uint64_t t0 = plat::now_us();
    if (aside_) jobs_.finish();
    aside_ = false;
    const float dt = think_dt_;
    const coll::World& world = *think_world_;
    CrowdStats& s = step_;
    think_total_ms_ = 0;
    for (int k = 0; k < agent_count_; ++k) think_total_ms_ += plan_ms_[k];
    for (int i = 0; i < agent_count_; ++i) {
        infected::Agent& a = agents_[i];
        const Plan& pl = plan_[i];
        if (pl.mode != Plan::Think) {
            if (pl.mode == Plan::RagStep) {
                s.ragdoll_ms += plan_ms_[i];
                ++rag_awake_;
            }
            ++rag_count_;
            ++s.by_state[static_cast<int>(a.state)];
            continue;
        }
        // v0.51: the Witch keeps the survivor she went for.
        if (a.cls == special::Class::Witch && a.startled && !a.retreating && a.victim == -2 && infected::alive(&a)) a.victim = static_cast<int8_t>(pl.who);
        if (a.shots & 16) let_go_of_rock(i, world);  // v1.0.6
        if (a.clip_fx_n) take_clip_fx(i);
        for (int k = 0; k < a.blow_count; ++k)  // v0.65.0
            if (blow) blow(a.blows[k].model, a.blows[k].who, a.blows[k].count, a.pos, uid_[i]);
        a.blow_count = 0;
        if (a.cls == special::Class::None) {
            if (!pl.dead) hand_over(i);
        } else if (pl.lured) {
            // Their swipes land on the lure, not the survivor; on a biled ("IT") common they hurt:
            // [Bin] z_attack_infected_it_damage 10 a hit.
            if (pl.victim >= 0)
                for (; a.hits_on_player > 0; --a.hits_on_player) damage(pl.victim, 10.f, false, a.pos, 0);
            a.hits_on_player = 0;
        } else if (a.driver ? a.claw_at >= 0 : pl.who >= 0) {
            for (; a.hits_on_player > 0; --a.hits_on_player)
                if (other_hit_count_ < 64) {
                    other_hits_[other_hit_count_].who = a.driver ? a.claw_at : pl.who;
                    other_hits_[other_hit_count_].cls = special::boss(a.cls) || a.driver ? a.cls : special::Class::None;
                    other_hits_[other_hit_count_].uid = uid_[i];
                    memcpy(other_hits_[other_hit_count_++].from, a.pos, 12);
                }
        }
        if (pl.dead) {
            // Task 19b: when the death clip ends the ragdoll takes over ([Data] the clips end
            // mid-fall: the game hands them to the ragdoll).
            if (!died_at_[i]) {
                died_at_[i] = ++deaths_;
                note_death(i);
            }
            if (!a.death_clip || a.anim.finished()) start_ragdoll(i);
        }
        ++s.by_state[static_cast<int>(a.state)];
        s.events += a.events;
        s.footsteps += a.footsteps;
    }
    specials_step(dt, world);
    infected::separate(agents_, agent_count_, world, tuning_);
    look_for_victims(dt, world);
    s.behaviour_ms = begin_ms_ + (plat::now_us() - t0) / 1000.f;
    s.think_ms = think_total_ms_;
    pose_visible(think_seen_ ? &think_vp_ : nullptr, s);
}

// v0.66.0 [Bin] an enraged common says one thing when it sees who it is after and another when it does
// not (game/infected_voice.h), and the music counts those that do. [Ours] each one looks every 0.3 s.
void InfectedCrowd::look_for_victims(float dt, const coll::World& world) {
    for (int i = 0; i < agent_count_; ++i) mood_[i] = infected::mood(agents_[i], tuning_);
    if (agent_count_ <= 0) return;
    look_owed_ += static_cast<float>(agent_count_) * dt / 0.3f;
    if (look_owed_ > static_cast<float>(agent_count_)) look_owed_ = static_cast<float>(agent_count_);
    for (; look_owed_ >= 1.f; look_owed_ -= 1.f) {
        const int i = look_next_ = (look_next_ + 1) % agent_count_;
        const infected::Agent& a = agents_[i];
        sees_[i] = false;
        if (a.cls != special::Class::None || !infected::alive(&a) || mood_[i] < infected::Mood::Enraged) continue;  // (a Witch's are not asked for)
        const int slot = plan_[i].who + 1;
        if (slot < 0 || slot >= kSurvivors || !survivor_alive(slot)) continue;
        float eye[3] = {a.pos[0], a.pos[1], a.pos[2] + 64.f}, at[3];
        survivor_feet(slot, at);
        at[2] += 48.f;
        const float d[3] = {at[0] - eye[0], at[1] - eye[1], at[2] - eye[2]};
        if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] > tuning_.vision_range_alert * tuning_.vision_range_alert) continue;
        sees_[i] = world.clear(eye, at, vmapfmt::CONTENTS_SOLID | vmapfmt::CONTENTS_MOVEABLE);
    }
}

void InfectedCrowd::pose_visible(const rmath::Mat4* vp, CrowdStats& s) {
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
        // v1.0.6 One whose outline shows through walls is posed for that all the same.
        if (visible_[i] && in_pvs_ && !shows_through(i)) {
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
    for (int i = 0; i < agent_count_; ++i) s.living += infected::alive(&agents_[i]);
    s.ragdolls = rag_count_;
    s.ragdolls_awake = rag_awake_;
    s.pose_ms = (plat::now_us() - t1) / 1000.f;
    stats_ = s;
}

// ---- v0.61.0 multiplayer ------------------------------------------------------------------

int InfectedCrowd::export_net(NetAgent* out, int max) {
    int n = 0;
    for (int i = 0; i < agent_count_ && n < max; ++i) {
        const infected::Agent& a = agents_[i];
        // v0.67.0 [Bin] a body belongs to each player's own game: a second after it fell the others are not told of it any more.
        if (rag_on_[i] && a.dead_for > 1.f) continue;
        NetAgent& o = out[n++];
        o.uid = uid_[i];
        memcpy(o.pos, a.pos, sizeof o.pos);
        if (rag_on_[i]) ragdoll::root_origin(rag_[i], o.pos);
        o.yaw = a.yaw_deg;
        o.cur = a.anim.current();
        o.cycle = a.anim.cycle();
        o.rate = a.anim.rate();
        o.gest = a.anim.gesture();
        o.gcycle = a.anim.gesture_cycle();
        o.dead = !infected::alive(&a);
        o.burning = burn_left_[i] > 0;
        o.mood = mood_[i];
        o.sees = sees_[i];
        o.fallen = rag_on_[i];
        o.head_shot = o.dead && a.head_shot;
        Tongue t;  // v1.0.1
        o.tongue = tongue_of(i, &t) ? t.who == -2 ? 1 : 2 : 0;
        if (o.tongue) memcpy(o.tip, t.to, sizeof o.tip);
    }
    return n;
}

// v1.0.3 by its number, not by its place in export_net's list: that leaves out the bodies, so with some lying about each
// infected got the look of another one, and the specials walked about as commons in the other players' games.
void InfectedCrowd::net_look(uint32_t uid, const char** model, uint8_t* cls, uint8_t* variant, uint32_t* body) const {
    const int i = by_uid(uid);
    if (i < 0) return;
    const infected::Agent& a = agents_[i];
    *model = models_[a.model].name;
    *cls = static_cast<uint8_t>(a.cls);
    *variant = static_cast<uint8_t>(a.variant);
    *body = a.body;
}

bool InfectedCrowd::puppet_spawn(uint32_t uid, const char* model, uint8_t cls, uint8_t variant, uint32_t body) {
    if (cls >= special::kClassCount) return false;
    // The model by its name among those this Vita has loaded (the same map's), else loaded now
    // from this Vita's own files: a common into a free slot, a special into its class's.
    int mi = -1;
    // v1.0.1 (its slot was one too far: the first Smoker the host told of was loaded over the Boomer, the Boomer over
    // the Hunter ..., a hitch each, and they stayed so in this player's next own game.)
    const bool she = cls == static_cast<uint8_t>(special::Class::Boomer) && strcmp(model, kSheBoomer) == 0;  // v1.0.6
    const int slot = cls == 0 ? -1 : she ? kSheBoomerSlot : special_slot(cls);
    if (slot >= 0) {
        if (models_[slot].name[0] && strcmp(models_[slot].name, model) == 0) mi = slot;
    } else {
        for (int k = 0; k < model_count_; ++k)
            if (strcmp(models_[k].name, model) == 0) mi = k;
    }
    if (mi < 0) mi = load_model(model, slot);
    if (mi < 0) return false;
    if (she) she_boomer_ = mi;
    if (cls) read_ahead(mi);
    for (PuppetSpawn& p : puppet_looks_)
        if (p.uid == uid) {
            p = {uid, mi, cls, variant, body};
            // v1.0.6 one that is here already with another look: the snapshot was here first.
            const int i = by_uid(uid);
            if (i >= 0 && !rag_on_[i] && (agents_[i].model != mi || agents_[i].cls != static_cast<special::Class>(cls))) remove(i);
            return true;
        }
    if (puppet_looks_.size() >= 256) puppet_looks_.erase(puppet_looks_.begin());  // [Ours] bounded
    puppet_looks_.push_back({uid, mi, cls, variant, body});
    return true;
}

void InfectedCrowd::puppet_apply(const NetAgent* in, int n) {
    // Gone from the host's list: gone here.
    for (int i = 0; i < agent_count_;) {
        bool kept = rag_on_[i];  // v0.67.0 a body here stays until trim_bodies takes it
        for (int k = 0; k < n && !kept; ++k) kept = in[k].uid == uid_[i];
        if (!kept) remove(i);
        else ++i;
    }
    for (int k = 0; k < n; ++k) {
        const NetAgent& na = in[k];
        int i = -1;
        for (int j = 0; j < agent_count_ && i < 0; ++j)
            if (uid_[j] == na.uid) i = j;
        if (i < 0) {
            // New: its appearance must have come first.
            const PuppetSpawn* look = nullptr;
            for (const PuppetSpawn& p : puppet_looks_)
                if (p.uid == na.uid) look = &p;
            if (!look || na.fallen) continue;  // v0.67.0 (a body gone here already)
            if (agent_count_ == kMaxAgents && !retire_corpse()) continue;
            i = agent_count_;
            infected::Agent& a = agents_[i];
            a = infected::Agent();
            if (!infected::spawn(&a, &rigs_[look->model], na.pos, na.yaw, na.uid | 1u, tuning_)) continue;
            a.model = look->model;
            a.cls = static_cast<special::Class>(look->cls);
            a.variant = look->variant;
            a.body = look->body;
            rag_on_[i] = false;
            legs_[i] = -1;
            visible_[i] = false;
            stay_[i] = Stay();
            burn_left_[i] = biled_left_[i] = 0;
            lured_[i] = lure_heard_[i] = false;
            died_at_[i] = 0;
            body_left_[i] = 1.f;
            uid_[i] = na.uid;
            ++agent_count_;
        }
        infected::Agent& a = agents_[i];
        if (rag_on_[i]) continue;  // fallen: the ragdoll here has it
        // v0.62.5 its place is set every frame (puppet_place). The animation: the host's
        // sequence; its cycle only when this one has drifted from the host's by more than 0.05
        // ([Ours]: setting it every snapshot made the limbs step back and forth).
        if (na.cur.valid() && a.anim.valid_ref(na.cur)) {
            if (!(a.anim.current() == na.cur)) {
                a.anim.play(na.cur);
                a.anim.set_cycle(na.cycle);
                if (infected::throwing(a)) {  // v1.0.6
                    a.rock_kind = 0;
                    if (na.cycle < 0.3f && a.sfx_n < 4) a.sfx[a.sfx_n++] = "HulkZombie.Throw.Pickup";
                }
            } else {
                float d = fabsf(a.anim.cycle() - na.cycle);
                if (d > 0.5f) d = 1.f - d;  // round the loop
                if (d > 0.05f) a.anim.set_cycle(na.cycle);
            }
        }
        a.anim.set_rate(na.rate);
        if (na.gest.valid() && a.anim.valid_ref(na.gest)) {
            if (!(a.anim.gesture() == na.gest)) a.anim.play_gesture(na.gest);
            a.anim.set_gesture_cycle(na.gcycle);
        } else if (a.anim.gesture_active()) {
            a.anim.stop_gesture();
        }
        burn_left_[i] = na.burning ? 1.f : 0.f;
        a.burning = na.burning;
        mood_[i] = na.mood;
        sees_[i] = na.sees;
        if (na.dead && infected::alive(&a)) {
            a.state = infected::State::Dead;
            a.death_clip = true;  // the host's death clip plays, then the ragdoll ([Data] as on the host)
            a.head_shot = na.head_shot;
        }
        if (na.dead && na.fallen) a.death_clip = false;  // v0.66.0 (one that ran on fire has no end of its own)
    }
}

void InfectedCrowd::puppet_push(double t, const NetAgent* in, int n) {
    if (snaps_.size() > 0 && t + 1.0 < snaps_.newest().t) snaps_.clear();  // the host started over
    PuppetSnap sn;
    sn.t = t;
    sn.n = n < kMaxAgents ? n : kMaxAgents;
    for (int k = 0; k < sn.n; ++k) sn.a[k] = in[k];
    snaps_.push(sn);  // a late or doubled one is dropped
}

void InfectedCrowd::puppet_place() {
    int a, z;
    float f;
    snaps_.around(puppet_show_, &a, &z, &f);
    if (a < 0) return;
    const PuppetSnap& A = snaps_.at(a);
    const PuppetSnap& B = snaps_.at(z);
    const PuppetSnap* P = a > 0 ? &snaps_.at(a - 1) : nullptr;  // before A: a velocity past the newest
    auto find = [](const PuppetSnap& s, uint32_t uid) -> const NetAgent* {
        for (int k = 0; k < s.n; ++k)
            if (s.a[k].uid == uid) return &s.a[k];
        return nullptr;
    };
    for (int i = 0; i < agent_count_; ++i) {
        if (rag_on_[i]) continue;
        const NetAgent* pa = find(A, uid_[i]);
        if (!pa) continue;
        infected::Agent& ag = agents_[i];
        const NetAgent* pb = a != z ? find(B, uid_[i]) : nullptr;
        if (pb) {
            for (int k = 0; k < 3; ++k) ag.pos[k] = pa->pos[k] + (pb->pos[k] - pa->pos[k]) * f;
            ag.yaw_deg = netinterp::lerp_angle(pa->yaw, pb->yaw, f);
            continue;
        }
        memcpy(ag.pos, pa->pos, sizeof ag.pos);
        ag.yaw_deg = pa->yaw;
        // Past the newest snapshot (one late): carried on at its last speed, 0.1 s at most [Ours].
        const NetAgent* pp = P ? find(*P, uid_[i]) : nullptr;
        if (a == snaps_.size() - 1 && pp && A.t > P->t && puppet_show_ > A.t) {
            const float span = static_cast<float>(A.t - P->t);
            const float ahead = static_cast<float>(puppet_show_ - A.t < 0.1 ? puppet_show_ - A.t : 0.1);
            for (int k = 0; k < 3; ++k) ag.pos[k] += (pa->pos[k] - pp->pos[k]) / span * ahead;
        }
    }
}

void InfectedCrowd::puppet_hold(int who, uint32_t uid, infected::Pin pin, float since, held::Pound pound, bool carried) {
    const int sl = who + 1;
    if (!puppet_ || sl < 0 || sl >= kSurvivors) return;
    const int was = surv_slot_pinned_[sl] ? by_uid(static_cast<uint32_t>(surv_slot_pinned_[sl])) : -1;
    const int i = pin == infected::Pin::None ? -1 : by_uid(uid);  // -1 also while this Vita does not show it yet
    if (was >= 0 && was != i) {
        agents_[was].pin = infected::Pin::None;
        agents_[was].victim = -2;
    }
    surv_slot_pinned_[sl] = i < 0 ? 0 : static_cast<int>(uid);
    if (i < 0) return;
    infected::Agent& a = agents_[i];
    a.pin = pin;
    a.pin_t = since;
    a.pound = pound;
    a.slam_carried = carried;
    a.victim = static_cast<int8_t>(who);
}

void InfectedCrowd::puppet_stumble(int who, const float dir[2], float left) {
    const int sl = who + 1;
    if (!puppet_ || sl < 0 || sl >= kSurvivors) return;
    stagger_dir_[sl][0] = dir[0];
    stagger_dir_[sl][1] = dir[1];
    stagger_t_[sl] = left;
}

void InfectedCrowd::update_puppets(float dt, const coll::World& world, const rmath::Mat4* vp) {
    clock_ += dt;  // v0.63.5
    for (float& t : stagger_t_)
        if (t > 0) t -= dt;  // v1.0.7
    // v0.62.5 the snapshots whose time has come, in order; then every puppet in its place.
    for (int k = 0; k < snaps_.size(); ++k) {
        PuppetSnap& sn = snaps_.at(k);
        if (sn.t > puppet_show_) break;
        if (!sn.applied) {
            puppet_apply(sn.a, sn.n);
            sn.applied = true;
        }
    }
    // v0.63.5 where each one stood at the start of this frame, before it is moved to this frame's
    // place (a ragdoll's start motion).
    for (int i = 0; i < agent_count_; ++i)
        if (!rag_on_[i]) note_trail(i, clock_ - dt);
    puppet_place();
    step_gibs(dt, world);
    step_spit(dt, world);  // v0.66.2
    step_rocks(dt, world);  // v1.0.6
    CrowdStats s;
    rag_awake_ = rag_count_ = 0;
    rag_params_.mask = vmapfmt::MASK_SOLID;
    trim_bodies(dt, vp);  // v0.67.0
    for (int i = 0; i < agent_count_; ++i) {
        infected::Agent& a = agents_[i];
        if (rag_on_[i]) {
            ragdoll::step(&rag_[i], body_model(i).view, dt, world, rag_params_);
            ++rag_count_;
            continue;
        }
        a.anim.advance(dt, &a);  // v1.0.6 its steps, sounds and effects are those of its clips here too
        a.pending_hits = 0;
        if (a.lets_go && infected::alive(&a) && a.sfx_n < 4) a.sfx[a.sfx_n++] = "HulkZombie.Throw";
        a.lets_go = 0;
        if (a.clip_fx_n) take_clip_fx(i);
        if (!infected::alive(&a) && (!a.death_clip || a.anim.finished())) {
            if (!died_at_[i]) died_at_[i] = ++deaths_;
            start_ragdoll(i);
        }
        ++s.by_state[static_cast<int>(a.state)];
    }
    s.agents = agent_count_;
    s.ragdolls = rag_count_;
    pose_visible(vp, s);
}

bool InfectedCrowd::damage_uid(uint32_t uid, float amount, bool headshot, const float from[3], int group) {
    for (int k = 0; k < rock_count_; ++k)  // v1.0.6 a joined player shot at a rock
        if (rock_[k].id == uid) return hurt_rock(uid, amount, from);
    for (int i = 0; i < agent_count_; ++i)
        if (uid_[i] == uid) return (infected::alive(&agents_[i]) || agents_[i].burn_run > 0) && damage(i, amount, headshot, from, group);
    return false;
}

const render::CharacterModel* InfectedCrowd::posed_body(int i, const float** skin) const {
    if (i < 0 || i >= agent_count_ || !visible_[i]) return nullptr;
    *skin = skin_[i];
    return legs_[i] >= 0 ? &parts_[static_cast<size_t>(legs_[i])]->m : &models_[agents_[i].model];
}

// v1.1.0 [Ours] each glides to where it was last said to be (the word comes fifteen times a second).
void InfectedCrowd::show_ghosts(float dt, const Ghost* g, int n, const rmath::Mat4* vp) {
    for (int k = 0; k < kGhosts; ++k) {
        Shade& s = shade_[k];
        const int model = k < n ? special_model_[static_cast<int>(g[k].cls)] : -1;
        if (model < 0) {
            s.on = s.seen = false;
            continue;
        }
        infected::Drive d = g[k].d;
        if (!s.on || s.slot != g[k].slot || s.model != model) {
            s.a = infected::Agent();
            if (!infected::spawn(&s.a, &rigs_[model], d.pos, d.yaw, anim::next_random(&seed_), tuning_)) {
                s.on = s.seen = false;
                continue;
            }
            s.a.cls = g[k].cls;
            s.a.model = model;
            s.on = true, s.slot = g[k].slot, s.model = model;
        } else {
            const float to[3] = {d.pos[0] - s.a.pos[0], d.pos[1] - s.a.pos[1], d.pos[2] - s.a.pos[2]};
            if (to[0] * to[0] + to[1] * to[1] + to[2] * to[2] < 200.f * 200.f) {
                const float part = 1.f - expf(-14.f * dt);
                for (int c = 0; c < 3; ++c) d.pos[c] = s.a.pos[c] + to[c] * part;
                d.yaw = s.a.yaw_deg + remainderf(d.yaw - s.a.yaw_deg, 360.f) * part;
            }
        }
        infected::show(&s.a, dt, d);
        const float centre[3] = {s.a.pos[0], s.a.pos[1], s.a.pos[2] + 36.f};
        s.seen = !vp || in_view(*vp, centre, 60.f);
        if (!s.seen) continue;
        float lit[3], m[12];
        special::light_point(s.a.cls, s.a.yaw_deg, s.a.pos, lit);
        render::CharacterRenderer::light_cube(lit, true, centre, s.cube);
        s.a.model_matrix(m);
        s.a.anim.pose(&pose_[0], &scratch_[0]);
        anim::skin_matrices(models_[model].view, pose_[0], m, s.skin, &scratch_[0]);
    }
}

const render::CharacterModel* InfectedCrowd::ghost_body(int k, const float** skin) const {
    if (k < 0 || k >= kGhosts || !shade_[k].on || !shade_[k].seen) return nullptr;
    *skin = shade_[k].skin;
    return &models_[shade_[k].model];
}

void InfectedCrowd::draw(const rmath::Mat4& vp, const float fog[3], const float fog_color[3], render::CharacterDrawStats* stats) {
    if (!shade_[0].on && agent_count_ == 0 && gib_count_ == 0 && spit_count_ == 0 && rock_count_ == 0 && pieces_[0].part < 0) return;
    renderer_.begin(vp, fog, fog_color);
    for (int k = 0; k < kGhosts; ++k) {
        if (!shade_[k].on || !shade_[k].seen) continue;
        renderer_.set_opacity(1.f);
        renderer_.set_light(shade_[k].cube);
        renderer_.draw(models_[shade_[k].model], shade_[k].skin, 0, stats, 0);
    }
    // v0.67.0 the bodies that fade out last, over the others.
    int order[kMaxAgents], shown = 0;
    for (const bool fading : {false, true})
        for (int i = 0; i < agent_count_; ++i)
            if (visible_[i] && (body_left_[i] < 1.f) == fading && (!unseen_ || uid_[i] != unseen_ || rag_on_[i])) order[shown++] = i;
    for (int k = 0; k < shown; ++k) {
            const int i = order[k];
            renderer_.set_opacity(fminf(body_left_[i], 1.f));
            const infected::Agent& ag = agents_[i];
            renderer_.set_light(cube_[i]);
            const int list = cut_list_[ag.model];
            if (list >= 0 && ag.wound[0] >= 0) {
                // v0.50.2: the wounds' ellipsoids cut the body away; each wound's model fills
                // its hole, posed with the body's bones.
                float rows[24];
                int n = 0;
                for (int w = 0; w < 2; ++w) {
                    if (ag.wound[w] < 0) continue;
                    const cutout::Cutout& cc = cut_lists_[list][static_cast<size_t>(ag.wound[w])];
                    for (int e = 0; e < cc.ell_count && n < 2; ++e) cutout::rows(cc.ell[e], rows + 12 * n++);
                }
                renderer_.set_cuts(rows, n);
                renderer_.draw(models_[ag.model], skin_[i], ag.variant, stats, ag.body);
                renderer_.set_cuts(nullptr, 0);
                static float wskin[render::kMaxSkinBones * 12];
                for (int w = 0; w < 2; ++w) {
                    if (ag.wound[w] < 0) continue;
                    const int pi = part(cut_lists_[list][static_cast<size_t>(ag.wound[w])].model.c_str());
                    if (pi < 0) continue;
                    part_skin(pi, ag.model, skin_[i], wskin);
                    renderer_.draw(parts_[static_cast<size_t>(pi)]->m, wskin, ag.variant, stats);
                }
                continue;
            }
            if (legs_[i] >= 0) renderer_.draw(body_model(i), skin_[i], 0, stats);
            else renderer_.draw(models_[ag.model], skin_[i], ag.variant, stats, ag.body);
            if (ag.cls == special::Class::Tank && infected::holds_rock(ag)) draw_held_rock(i, stats);  // v1.0.6
    }
    renderer_.set_opacity(1.f);
    draw_wounds_and_gibs(vp, stats);
    renderer_.end();
}

int InfectedCrowd::take_hits(float (*from)[3], int max, special::Class* cls, uint32_t* uids) {
    int n = 0;
    for (int i = 0; i < agent_count_; ++i) {
        infected::Agent& a = agents_[i];
        for (; a.hits_on_player > 0; --a.hits_on_player)
            if (n < max) {
                if (cls) cls[n] = special::boss(a.cls) || a.driver ? a.cls : special::Class::None;
                if (uids) uids[n] = uid_[i];
                memcpy(from[n], a.pos, 12);
                ++n;
            }
    }
    if (n) hurt_ago_[0] = 0;
    return n;
}

// [Ours] Survivors and common infected block each other (both are solid hulls in the game);
// the engine sweeps the player's box against theirs. Here the player is pushed out of each
// infected's upright cylinder after moving, which keeps them apart without sweeping.
bool InfectedCrowd::push_out(float feet[3], float r, float height) const {
    bool moved = false;
    // v0.66.1 a Charger's survivor is where the Charger is, and nothing pushes it from there; nor does any
    // other special push away the one it holds.
    PinInfo pin;
    const bool held = pin_of(-1, &pin);
    if (held && (pin.pin == infected::Pin::Carry || pin.pin == infected::Pin::Pound || pin.pin == infected::Pin::Slam)) return false;
    for (int i = 0; i < agent_count_; ++i) {
        const infected::Agent& a = agents_[i];
        if (!infected::alive(&a) || (held && i == pin.agent)) continue;  // corpses do not block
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

int InfectedCrowd::trace(const float a[3], const float b[3], float* frac, int* group, const int* skip, int nskip, int* hitbox) const {
    const float d[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
    const float len2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
    if (len2 <= 0) return -1;
    int best = -1;
    float best_t = 1.f;
    for (int i = 0; i < agent_count_; ++i) {
        const infected::Agent& ag = agents_[i];
        if (!visible_[i] || (!infected::alive(&ag) && ag.burn_run <= 0)) continue;  // v0.66.0 (one that runs on fire is still hit)
        bool skipped = false;
        for (int k = 0; k < nskip; ++k) skipped = skipped || skip[k] == i;
        if (skipped) continue;
        // Broad phase: the same 60-unit sphere the posing uses.
        const float c[3] = {ag.pos[0] - a[0], ag.pos[1] - a[1], ag.pos[2] + 36.f - a[2]};
        float t = (c[0] * d[0] + c[1] * d[1] + c[2] * d[2]) / len2;
        t = t < 0 ? 0 : t > 1 ? 1 : t;
        const float e[3] = {c[0] - d[0] * t, c[1] - d[1] * t, c[2] - d[2] * t};
        if (e[0] * e[0] + e[1] * e[1] + e[2] * e[2] > 60.f * 60.f) continue;
        int g = 0, hb = -1;
        const float th = infected::ray_hitboxes(models_[ag.model].view, skin_[i], a, d, best_t, &g, &hb);
        if (th >= 0 && th < best_t) {
            best_t = th;
            best = i;
            if (group) *group = g;
            if (hitbox) *hitbox = hb;
        }
    }
    if (frac) *frac = best_t;
    return best;
}

bool InfectedCrowd::damage(int i, float amount, bool headshot, const float from[3], int group, bool short_pain, uint32_t by_infected) {
    if (i < 0 || i >= agent_count_) return false;
    if (puppet_) {  // v0.61.0 a client: the host does the damage
        const bool runs = !infected::alive(&agents_[i]) && agents_[i].burning && !rag_on_[i];  // on fire, still on its feet
        if (net_damage && (infected::alive(&agents_[i]) || runs) && amount > 0) net_damage(uid_[i], amount, headshot, from, group, round_, blow_);
        if (blow_ && infected::alive(&agents_[i]) && amount > 0) struck(i, amount, headshot, group, false);  // v1.1.0 its blood shows at once
        if (on_hurt && infected::alive(&agents_[i]) && amount > 0) on_hurt(uid_[i], agents_[i].cls, -1, amount, group, false);
        return false;
    }
    // v1.0.6 [Bin] 0x10404f6f the mutation "Headshot!": a bullet or a club anywhere else only tells it who did it.
    // (Fire and blasts are no `short_pain`.)
    const bool nothing = headshots_only_ && !(agents_[i].mind.traits & uncommon::kFallen) && short_pain && !club_ && !alight_ && !by_infected && attacker_ >= -1 && !headshot && group != 1 &&
                         agents_[i].cls == special::Class::None && infected::alive(&agents_[i]);
    // v1.1.0 [Bin] 0x103331db: an explosive round, or the burst of one, is the end of any Boomer.
    if ((round_ & kBlastRound) && agents_[i].cls == special::Class::Boomer) amount += agents_[i].health;
    // v0.66.0 [Bin] 0x10405e80: a round that burns sets it alight (30 s) before it hits. v1.1.0 (0x103333c7) a special infected
    // burns incendiary_ammo_burn_time, 4 s.
    const bool plain = agents_[i].cls == special::Class::None || agents_[i].cls == special::Class::Witch;
    if ((round_ & kFireRound) && !alight_ && infected::alive(&agents_[i]) && set_alight(i, plain ? 30.f : 4.f) && !infected::alive(&agents_[i])) {
        infected::damage(&agents_[i], amount, headshot, from, tuning_, group, short_pain);  // the head ends its run
        if (blow_ && amount > 0) struck(i, amount, headshot, group, true);  // v1.1.0
        return true;
    }
    if (nothing) {
        cmind::hurt(&agents_[i], from, 0, tuning_);
        return false;
    }
    const bool attacking = agents_[i].state == infected::State::Attack && !plan_[i].lured;
    const int victim = plan_[i].who;  // the survivor it goes for (-1 the player)
    const float health_before = agents_[i].health;
    const bool was_alive = infected::alive(&agents_[i]);
    const bool died = alight_ ? infected::catch_fire(&agents_[i], tuning_) : infected::damage(&agents_[i], amount, headshot, from, tuning_, group, short_pain, by_infected);
    if (died && !by_infected && agents_[i].cls == special::Class::None)  // [Bin] the alert ones turn to where one was killed
        for (int j = 0; j < agent_count_; ++j)
            if (j != i && agents_[j].cls == special::Class::None && infected::alive(&agents_[j]) && plan_[j].ctx.world)
                cmind::other_killed(&agents_[j], agents_[i].pos, club_, plan_[j].ctx, tuning_);
    if (blow_ && was_alive && amount > 0) struck(i, amount, headshot, group, died);  // v1.1.0
    if (on_hurt && was_alive) on_hurt(uid_[i], agents_[i].cls, attacker_, amount, group, died);
    // v0.66.0 [Bin] 0x10414ff0: buckshot fired from less than 250 units away makes a common it leaves standing stagger;
    // v0.66.6 that is none of the shoves it can take.
    if ((round_ & kBuckshot) && was_alive && !died && agents_[i].cls == special::Class::None) {
        const float d[3] = {agents_[i].pos[0] - from[0], agents_[i].pos[1] - from[1], agents_[i].pos[2] + 64.f - from[2]};
        if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] < 62500.f) cmind::stagger(&agents_[i], from, tuning_);
    }
    if (attacker_ >= -1 && attacker_ + 1 < kTallies) {
        Tally& t = tally_[attacker_ + 1];
        if (!melee_) {
            ++t.hits;
            if (headshot) ++t.hit_headshots;
        }
        // v0.60.0 the damage done: the health it took away. [Est] capped at the health left.
        const float done = amount < health_before ? amount : health_before > 0 ? health_before : 0.f;
        if (agents_[i].cls == special::Class::Tank) t.tank_damage += done;
        if (agents_[i].cls == special::Class::Witch) t.witch_damage += done;
    }
    if (died && attacking && attacker_ != -2 && victim != attacker_ && protect_count_ < 8) protects_[protect_count_++] = {attacker_, victim};
    if (died) {
        ++kills_;
        // v0.50.1: the chapter report's counts, by who killed it.
        if (attacker_ >= -1 && attacker_ + 1 < kTallies) {
            Tally& t = tally_[attacker_ + 1];
            if (agents_[i].cls == special::Class::None) ++t.commons;
            else ++t.specials;
            if (headshot) ++t.headshots;
            ++t.killed[static_cast<int>(agents_[i].cls)];
            if (melee_) ++t.melee;
        }
        died_at_[i] = ++deaths_;
        note_death(i, short_pain && !club_ && !alight_ && !by_infected);
        rag_on_[i] = false;
        const infected::Agent& a = agents_[i];
        if (a.cls != special::Class::None && special_kill_count_ < 16) special_kills_[special_kill_count_++] = {a.cls, attacker_};
        // v0.50 [Bin] a Boomer bursts: survivors within z_exploding_splat_radius are covered.
        if (a.cls == special::Class::Boomer) {
            const float mid[3] = {a.pos[0], a.pos[1], a.pos[2] + 36.f};
            add_fx("boomer_explode", mid, a.yaw_deg);
        }
        if (a.cls == special::Class::Spitter && dying_count_ < 8) {  // v0.66.2 step_spit
            memcpy(dying_at_[dying_count_], a.pos, 12);
            dying_by_[dying_count_] = uid_[i];
            dying_at_[dying_count_++][2] += tuning_.hull_height * 0.5f;
        }
        if (a.cls == special::Class::Smoker) {  // [Data] smoker_fx: the cloud it leaves
            const float mid[3] = {a.pos[0], a.pos[1], a.pos[2] + 40.f};
            add_fx("smoker_smokecloud", mid, a.yaw_deg);
        }
        if (a.cls == special::Class::Boomer)
            for (int sl = 0; sl < kSurvivors; ++sl) {
                if (!survivor_alive(sl)) continue;
                float f[3];
                survivor_feet(sl, f);
                const float dx = f[0] - a.pos[0], dy = f[1] - a.pos[1], dz = f[2] - a.pos[2];
                if (dx * dx + dy * dy + dz * dz > tuning_.sp.splat_radius * tuning_.sp.splat_radius) continue;
                cover(sl);
                // [Bin] z_exploding_inner_radius 130: the ones that close stumble.
                if (dx * dx + dy * dy + dz * dz < 130.f * 130.f) stagger(sl, a.pos);
            }
    }
    return died;
}

int InfectedCrowd::take_protects(Protect* out, int max) {
    const int n = protect_count_ < max ? protect_count_ : max;
    for (int k = 0; k < n; ++k) out[k] = protects_[k];
    protect_count_ = 0;
    attacker_ = -2;
    return n;
}

int InfectedCrowd::hear_noise(const coll::World& world, const float src[3]) {
    int n = 0;
    for (int i = 0; i < agent_count_; ++i) n += infected::hear_noise(&agents_[i], src, world, tuning_) ? 1 : 0;
    return n;
}

float InfectedCrowd::round_takes(int i, float amount, bool head, const weapon::Script& gun, bool realism) const {
    if (i < 0 || i >= agent_count_ || agents_[i].cls != special::Class::None) return amount;
    const char* const name = models_[agents_[i].model].name;
    uncommon::Round r;
    r.heavy = gun.heavy_ammo, r.magnum = gun.magnum, r.sniper = gun.sniper_ammo;
    return uncommon::round_takes(amount, tuning_.health * uncommon::toughness(name, difficulty_ == 0), head, r, uncommon::traits_of(name) & uncommon::kFallen, realism);
}

// v1.0.6 [Bin] 0x1032c23f 250 as from a club: the end of a Boomer, a Smoker, a Hunter and a Spitter.
void InfectedCrowd::shoved_too_often(int i, const float from[3]) {
    const auto shot = round_;
    round_ = 0;
    club_ = true;
    LOGI("infected: a %s shoved once too often", special::model_name(agents_[i].cls));
    damage(i, tuning_.sp.shove_damage, false, from, 0);
    club_ = false;
    round_ = shot;
}

int InfectedCrowd::shove(const float eye[3], const float fwd[3], float range, float cone_cos) {
    int n = 0;
    if (puppet_ && net_shove) net_shove(eye, fwd);  // v0.61.0 the host shoves; counted here for the sound
    // v0.65.0 [Obs] a shove at the survivor a Smoker's tongue holds cuts it.
    for (int i = 0; i < agent_count_ && !puppet_; ++i) {
        infected::Agent& ag = agents_[i];
        if (!infected::alive(&ag) || ag.cls != special::Class::Smoker || ag.pin == infected::Pin::None || ag.victim < -1) continue;
        const float* f = ag.victim < 0 ? last_player_ : ag.victim < other_count_ ? others_[ag.victim].feet : nullptr;
        if (!f || ag.victim == attacker_) continue;
        float z = eye[2];
        if (z < f[2]) z = f[2];
        if (z > f[2] + 72.f) z = f[2] + 72.f;
        const float v[3] = {f[0] - eye[0], f[1] - eye[1], z - eye[2]};
        const float dist = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        if (dist > range + 16.f) continue;
        if (dist > 16.f && (v[0] * fwd[0] + v[1] * fwd[1] + v[2] * fwd[2]) / dist < cone_cos) continue;
        infected::release(&ag, true, tuning_);
        ++n;
    }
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
        if (!puppet_ && ag.cls == special::Class::None) {  // v0.66.6 [Bin] it may be the one that kills it
            if (cmind::shove(&ag, eye, !headshots_only_, tuning_) == cmind::Shove::Dies) {
                const auto shot = round_;
                round_ = 0;
                club_ = true;
                damage(i, ag.health + 1.f, false, eye, 0);
                club_ = false;
                round_ = shot;
            }
        } else if (!puppet_ && infected::shove(&ag, eye, tuning_)) {
            shoved_too_often(i, eye);
        }
        if (on_shove) on_shove(uid_[i], ag.cls, attacker_ < -1 ? -1 : attacker_);
        ++n;
    }
    return n;
}

int InfectedCrowd::melee(const float eye[3], const float fwd[3], float range, float cone_cos, float damage_amount, int max_hits,
                         int* hit_count) {
    int killed = 0, hits = 0;
    struct Melee {
        bool& f;
        explicit Melee(bool& m) : f(m) { f = true; }
        ~Melee() { f = false; }
    } in_melee(melee_);
    for (int i = 0; i < agent_count_ && hits < max_hits; ++i) {
        const infected::Agent& ag = agents_[i];
        if (!infected::alive(&ag)) continue;
        float z = eye[2];  // [Ours] as the shove: the nearest point of the body axis
        if (z < ag.pos[2]) z = ag.pos[2];
        if (z > ag.pos[2] + tuning_.hull_height) z = ag.pos[2] + tuning_.hull_height;
        const float v[3] = {ag.pos[0] - eye[0], ag.pos[1] - eye[1], z - eye[2]};
        const float dist = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        if (dist > range + tuning_.hull_radius) continue;
        if (dist > tuning_.hull_radius && (v[0] * fwd[0] + v[1] * fwd[1] + v[2] * fwd[2]) / dist < cone_cos) continue;
        ++hits;
        const float amount = ag.cls == special::Class::None ? 10000.f : damage_amount;  // v1.0.6 [Bin] 0x104061b4 it is the end of any common
        // v1.1.0 what of it the blade meets: along the view, but towards its body.
        const float flat = sqrtf(v[0] * v[0] + v[1] * v[1]), level = sqrtf(fmaxf(0.f, 1.f - fwd[2] * fwd[2]));
        const float d[3] = {flat > 1e-3f ? v[0] / flat * level : fwd[0], flat > 1e-3f ? v[1] / flat * level : fwd[1], fwd[2]};
        int group = 0;
        blow::Blow b;
        b.kind = blow::Kind::Saw;
        b.amount = amount;
        b.yaw = atan2f(fwd[1], fwd[0]) * 180.f / 3.14159265f;
        const float way = visible_[i] ? infected::sweep_hitboxes(models_[ag.model].view, skin_[i], eye, d, 4.f, range + tuning_.hull_radius * 2.f, &group, &b.hitbox) : -1.f;
        const float far = way >= 0 ? way : fmaxf(0.f, dist - tuning_.hull_radius);
        for (int k = 0; k < 3; ++k) b.at[k] = eye[k] + d[k] * far, b.dir[k] = d[k];
        b.push[2] = 1.f;
        const blow::Blow* const was = blow_;
        blow_ = &b;
        const bool died = damage(i, amount, false, eye, group);
        blow_ = was;
        if (died) ++killed;
    }
    if (hit_count) *hit_count = hits;
    return killed;
}

void InfectedCrowd::swing(swing::Swing* s, float dt, const float eye[3], float pitch, float yaw, uint8_t flags, const float force_dir[3],
                          const coll::World& world, Swung* out) {
    *out = Swung();
    float way[swing::kSweeps][3];
    const int n = s->step(dt, pitch, yaw, way);
    if (n == 0) return;
    struct Melee {
        bool& f;
        explicit Melee(bool& m) : f(m) { f = true; }
        ~Melee() { f = false; }
    } in_melee(melee_);
    const float k = 3.14159265f / 180.f, p = pitch * k, y = yaw * k, half = s->half();
    const float fwd[3] = {cosf(p) * cosf(y), cosf(p) * sinf(y), -sinf(p)}, right[3] = {sinf(y), -cosf(y), 0};
    const float up[3] = {sinf(p) * cosf(y), sinf(p) * sinf(y), cosf(p)};
    const float lo[3] = {-half, -half, -half}, hi[3] = {half, half, half};
    for (int j = 0; j < n; ++j) {
        const float reach = swing::kRange * (way[j][0] * fwd[0] + way[j][1] * fwd[1] + way[j][2] * fwd[2]);
        if (reach <= 1.f) continue;
        float d[3], end[3];
        for (int c = 0; c < 3; ++c) d[c] = way[j][c] * reach, end[c] = eye[c] + d[c];
        coll::Trace w;
        world.trace(eye, end, lo, hi, vmapfmt::MASK_SHOT | vmapfmt::CONTENTS_GRATE, &w);
        int hit = -1, group = 0;
        float t = w.start_solid ? 0.f : w.fraction;
        blow::Blow b;
        for (int i = 0; i < agent_count_; ++i) {
            const infected::Agent& ag = agents_[i];
            if (!infected::alive(&ag) && ag.burn_run <= 0) continue;
            const float dx = ag.pos[0] - eye[0], dy = ag.pos[1] - eye[1];
            if (dx * dx + dy * dy > 160.f * 160.f) continue;
            int g = 0, hb = -1;
            float th;
            if (visible_[i]) {
                th = infected::sweep_hitboxes(models_[ag.model].view, skin_[i], eye, d, half, t, &g, &hb);
            } else {  // [Ours] who nobody sees here has no pose: its hull, its head on top
                const float r = tuning_.hull_radius, bl[3] = {ag.pos[0] - r, ag.pos[1] - r, ag.pos[2]};
                const float bh[3] = {ag.pos[0] + r, ag.pos[1] + r, ag.pos[2] + tuning_.hull_height};
                th = swing::meets(eye, d, half, bl, bh);
                if (th > 1.f) th = -1.f;
                const float z = eye[2] + d[2] * fmaxf(th, 0.f) - ag.pos[2];
                g = z > tuning_.hull_height - 12.f ? 1 : 2, hb = g == 1 ? 14 : 9;
            }
            if (th < 0 || th >= t) continue;
            t = th, hit = i, group = g, b.hitbox = hb;
        }
        if (hit < 0) {
            if (t < 1.f && !out->world) {
                out->world = true;
                out->model = w.model;
                memcpy(out->at, w.end, sizeof out->at);
                memcpy(out->normal, w.normal, sizeof out->normal);
            }
            continue;
        }
        if (s->has(uid_[hit])) continue;
        s->meet(uid_[hit]);
        ++out->met;
        const infected::Agent& ag = agents_[hit];
        const float most = tuning_.sp.health[static_cast<int>(ag.cls)];
        b.kind = blow::Kind::Swing;
        b.flags = flags;
        b.from = s->from, b.to = s->to;
        b.yaw = yaw;
        b.amount = swing::damage_to(ag.cls, ag.health, most > 0 ? most : ag.health);
        float l = 0;
        for (int c = 0; c < 3; ++c) {
            b.at[c] = eye[c] + d[c] * t;
            b.dir[c] = force_dir[1] > 0 ? right[c] : force_dir[1] < 0 ? -right[c] : 0.f;
            b.push[c] = fwd[c] * force_dir[0] + right[c] * force_dir[1] + up[c] * force_dir[2];
            l += b.push[c] * b.push[c];
        }
        if ((flags & blow::kClub) && !(flags & blow::kSlash)) memset(b.dir, 0, sizeof b.dir);
        l = l > 1e-6f && ag.health <= swing::kHeavy ? 1.f / sqrtf(l) : 0.f;
        for (float& c : b.push) c *= l;
        const blow::Blow* const was = blow_;
        blow_ = &b;
        if (damage(hit, b.amount, false, eye, group)) ++out->killed;
        blow_ = was;
    }
}

// ---- v1.1.0 the players' own ---------------------------------------------------------------
bool InfectedCrowd::give(uint32_t uid, int slot) {
    if (slot < 0 || slot > 3) return false;
    take_back(slot);
    const int i = by_uid(uid);
    if (i < 0 || !infected::alive(&agents_[i]) || agents_[i].cls == special::Class::None || agents_[i].cls == special::Class::Witch) return false;
    infected::Agent& a = agents_[i];
    if (a.pin == infected::Pin::None) a.victim = -2;
    a.driver = static_cast<uint8_t>(slot + 1);
    lured_[i] = false;
    drive_[slot] = infected::Drive();
    memcpy(drive_[slot].pos, a.pos, sizeof a.pos);
    drive_[slot].yaw = a.yaw_deg;
    return true;
}

void InfectedCrowd::take_back(int slot) {
    for (int i = 0; i < agent_count_; ++i)
        if (agents_[i].driver == slot + 1) {
            agents_[i].driver = 0;
            if (agents_[i].state == infected::State::Idle && infected::alive(&agents_[i])) infected::rush(&agents_[i], tuning_);
        }
}

const infected::Agent* InfectedCrowd::driven(int slot, uint32_t* uid) const {
    for (int i = 0; i < agent_count_; ++i)
        if (agents_[i].driver == slot + 1 && infected::alive(&agents_[i])) {
            if (uid) *uid = uid_[i];
            return &agents_[i];
        }
    return nullptr;
}

float InfectedCrowd::claw_damage(special::Class c) {
    switch (c) {  // [Est] <class>_pz_claw_dmg: the names are server.dll's, their values could not be read there
        case special::Class::Hunter: return 6.f;
        case special::Class::Charger: return 10.f;
        case special::Class::None: return 2.f;
        default: return 4.f;
    }
}

void InfectedCrowd::set_others(const Other* o, int n, bool player_dead) {
    player_dead_ = player_dead;
    other_count_ = n < 0 ? 0 : n > kMaxOthers ? kMaxOthers : n;
    for (int k = 0; k < other_count_; ++k) others_[k] = o[k];
}

int InfectedCrowd::take_other_hits(int k, float (*from)[3], int max, special::Class* cls, uint32_t* uids) {
    int n = 0;
    for (int h = 0; h < other_hit_count_;) {
        if (other_hits_[h].who != k) {
            ++h;
            continue;
        }
        if (n < max) {
            if (cls) cls[n] = other_hits_[h].cls;
            if (uids) uids[n] = other_hits_[h].uid;
            memcpy(from[n++], other_hits_[h].from, 12);
        }
        other_hits_[h] = other_hits_[--other_hit_count_];
    }
    if (n && k >= 0 && k + 1 < kSurvivors) hurt_ago_[k + 1] = 0;
    return n;
}

void InfectedCrowd::set_lure(const float* pos) {
    lure_on_ = pos != nullptr;
    if (pos) memcpy(lure_pos_, pos, sizeof lure_pos_);
    else
        for (int i = 0; i < agent_count_; ++i) lure_heard_[i] = false;
}

int InfectedCrowd::hear_lure(const float pos[3], float range) {
    int n = 0;
    if (puppet_) return 0;  // v0.62.0 a client: the host does it to its infected
    for (int i = 0; i < agent_count_; ++i) {
        infected::Agent& a = agents_[i];
        if (!infected::alive(&a) || a.cls != special::Class::None) continue;  // [Bin] the commons, at every beep
        const float d[3] = {a.pos[0] - pos[0], a.pos[1] - pos[1], a.pos[2] - pos[2]};
        if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] > range * range) continue;
        a.mind.lured |= 1u << cmind::kBeeping;
        ++n;
    }
    return n;
}

int InfectedCrowd::alert_within(const float src[3], float range, int slot) {
    int n = 0;
    for (int i = 0; i < agent_count_; ++i) {
        infected::Agent& a = agents_[i];
        if (!infected::alive(&a) || (a.cls != special::Class::None && !infected::is_calm(a.state))) continue;
        const float d[3] = {a.pos[0] - src[0], a.pos[1] - src[1], a.pos[2] - src[2]};
        if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] > range * range) continue;
        if (a.cls == special::Class::None) cmind::attack(&a, cmind::Prey::survivor(slot), tuning_);
        else infected::rush(&a, tuning_);
        ++n;
    }
    return n;
}

int InfectedCrowd::bile(const float pos[3], float radius, float seconds, float range) {
    int n = 0;
    if (puppet_) return 0;  // v0.62.0 a client: the host does it to its infected
    bile_range_ = range;
    memcpy(puddle_, pos, sizeof puddle_);
    puddle_left_ = seconds;
    puddle_in_ = 0;
    for (int i = 0; i < agent_count_; ++i) {
        const infected::Agent& a = agents_[i];
        if (!infected::alive(&a)) continue;
        const float d[3] = {a.pos[0] - pos[0], a.pos[1] - pos[1], a.pos[2] + 36.f - pos[2]};
        if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] > radius * radius) continue;
        if (biled_left_[i] <= 0)  // [Bin] 0x10403150: whoever is near is told to go for it
            for (int j = 0; j < agent_count_; ++j) {
                infected::Agent& b = agents_[j];
                if (j == i || !infected::alive(&b) || b.cls != special::Class::None) continue;
                const float o[3] = {a.pos[0] - b.pos[0], a.pos[1] - b.pos[1], a.pos[2] - b.pos[2]};
                if (o[0] * o[0] + o[1] * o[1] + o[2] * o[2] <= 1500.f * 1500.f) cmind::attack(&b, cmind::Prey::infected(uid_[i]), tuning_);
            }
        biled_left_[i] = seconds;
        ++n;
    }
    return n;
}

// v0.66.0 [Bin] a common dies of it there and then, though it runs on for a while (infected::catch_fire); a
// special infected burns.
bool InfectedCrowd::set_alight(int i, float seconds) {
    infected::Agent& a = agents_[i];
    if (!infected::alive(&a)) {
        infected::catch_fire(&a, tuning_);
        return false;
    }
    if (burn_left_[i] > 0) return false;
    if (a.cls == special::Class::None && (a.mind.traits & uncommon::kFireproof)) return false;  // [Bin]
    burn_left_[i] = seconds;
    ++ignited_;
    // v0.51.3 [Bin] WitchBurn: set alight by a survivor, she goes straight for them
    // ("Attacking person who caught me on fire"; only with no living igniter does she run
    // in circles at ACT_TERROR_RUN_ON_FIRE, turning 40 degrees a second either way, which
    // cannot happen here: every fire is a survivor's).
    if (a.cls == special::Class::Witch) a.startled = true;
    if (a.cls == special::Class::None) {
        alight_ = true;
        damage(i, a.health + 1.f, false, a.pos, 0, false);
        alight_ = false;
    }
    return true;
}

int InfectedCrowd::ignite(const float pos[3], float radius, float seconds) {
    int n = 0;
    if (puppet_) return 0;  // v0.62.0 a client: the host does it to its infected
    for (int i = 0; i < agent_count_; ++i) {
        const infected::Agent& a = agents_[i];
        const float dx = a.pos[0] - pos[0], dy = a.pos[1] - pos[1], dz = a.pos[2] - pos[2];
        if (rag_on_[i] || dx * dx + dy * dy > radius * radius || dz > 48.f || dz < -48.f) continue;
        n += set_alight(i, seconds);
    }
    return n;
}

int InfectedCrowd::ignite_in(const fire::Inferno& f, float seconds) {
    int n = 0;
    if (puppet_) return 0;
    for (int i = 0; i < agent_count_; ++i) {
        const infected::Agent& a = agents_[i];
        if (rag_on_[i]) continue;
        const float r = tuning_.hull_radius;
        const float mn[3] = {a.pos[0] - r, a.pos[1] - r, a.pos[2]}, mx[3] = {a.pos[0] + r, a.pos[1] + r, a.pos[2] + tuning_.hull_height};
        if (f.touches(mn, mx)) n += set_alight(i, seconds);
    }
    return n;
}

int InfectedCrowd::explode(const Blast& b, const coll::World& world) {
    int killed = 0;
    if (puppet_) return 0;  // v0.62.0 a client: the host does it to its infected
    const float src[3] = {b.at[0], b.at[1], b.at[2] + 1.f}, zero[3] = {0, 0, 0};
    auto clear = [&](const float from[3], const float to[3]) {
        coll::Trace t;
        world.trace(from, to, zero, zero, vmapfmt::MASK_SHOT, &t);  // [Bin] 0x46004003
        return t.fraction >= 1.f;
    };
    // [Bin] v540's class numbers (game/entities.h, Body::cls).
    static const int kClassNumber[] = {0, 1, 2, 3, 4, 5, 6, 8, 7};
    static_assert(sizeof kClassNumber / sizeof kClassNumber[0] == special::kClassCount, "one number per class");
    for (int i = agent_count_ - 1; i >= 0; --i) {
        infected::Agent& a = agents_[i];
        if (!infected::alive(&a)) continue;
        const bool common = a.cls == special::Class::None || a.cls == special::Class::Witch;
        if (common ? b.spare_commons : b.spare_specials) continue;
        if (b.spare && uid_[i] == b.spare) continue;
        const float up = tuning_.hull_height * 0.5f;
        const float mid[3] = {a.pos[0], a.pos[1], a.pos[2] + up};
        float hurt = blast::arrives(b.amount, b.radius, src, mid);
        if (hurt <= 0) continue;
        hurt *= common ? (clear(src, mid) ? 1.f : 0.f) : blast::seen(src, a.pos, up, a.yaw_deg, clear);
        if (hurt <= 0) continue;
        const float share = hurt;
        if (a.cls == special::Class::None && (b.launcher || hurt * 4.f > b.amount)) hurt = 10000.f;
        if (a.cls == special::Class::Tank && b.launcher) hurt *= 3.f;  // [Bin] z_tank_grenade_launcher_dmg_scale
        const float health = a.health;
        const uint8_t round = round_;
        round_ = b.round ? kBlastRound : 0;  // v1.1.0
        const bool died = damage(i, hurt, false, b.at, 0, false);
        round_ = round;
        if (died) {
            ++killed;
            blast_wound(i, b.at);  // v0.50.2
            continue;
        }
        blast::Doer by;
        by.survivor = b.by_survivor;
        by.launcher = b.launcher;
        by.round = b.round;
        if (!common && blast::stumbles(share, b.amount, health, false, by, kClassNumber[static_cast<int>(a.cls)]))
            if (infected::shove(&a, b.at, tuning_, true)) shoved_too_often(i, b.at);
    }
    return killed;
}

// ---- v0.66.0 what the map's entities bring in and throw -----------------------------------

uint32_t InfectedCrowd::spawn_named(const char* model, const float at[3], float yaw_deg) {
    if (puppet_) return 0;
    // [Bin] by the beginning of the body's name; the others are commons.
    static const struct {
        const char* name;
        special::Class cls;
    } kSpecials[] = {{"hunter", special::Class::Hunter}, {"charger", special::Class::Charger}, {"smoker", special::Class::Smoker},
                     {"boomer", special::Class::Boomer}, {"spitter", special::Class::Spitter}, {"jockey", special::Class::Jockey},
                     {"witch", special::Class::Witch}, {"tank", special::Class::Tank}};
    for (const auto& k : kSpecials) {
        if (strncasecmp(model, k.name, strlen(k.name)) != 0) continue;
        if (k.cls == special::Class::Witch) return spawn_witch_at(at, yaw_deg);
        return place_special(k.cls, at, yaw_deg) ? uid_[agent_count_ - 1] : 0;
    }
    int mi = -1;
    for (int i = 0; i < model_count_ && mi < 0; ++i)
        if (strcasecmp(models_[i].name, model) == 0) mi = i;
    if (mi < 0) return 0;
    if (!add_model(at, mi)) return 0;
    agents_[agent_count_ - 1].yaw_deg = yaw_deg;
    infected::rush(&agents_[agent_count_ - 1], tuning_);
    return uid_[agent_count_ - 1];
}

uint32_t InfectedCrowd::spawn_from(const char* set, const float at[3], float yaw_deg) {
    const int k = population_.find(set);
    if (k < 0) return 0;
    const std::string model = population_.pick_model(k, random01(), [&](const std::string& name) {
        if (strncmp(name.c_str(), "common_", 7) != 0) return true;  // a special: whatever model its class has
        for (int i = 0; i < model_count_; ++i)
            if (name == models_[i].name) return true;
        return false;
    });
    return model.empty() ? 0 : spawn_named(model.c_str(), at, yaw_deg);
}

special::Class InfectedCrowd::class_of_uid(uint32_t uid) const {
    for (int i = 0; i < agent_count_; ++i)
        if (uid_[i] == uid) return agents_[i].cls;
    return special::Class::None;
}

bool InfectedCrowd::alive_uid(uint32_t uid) const {
    for (int i = 0; i < agent_count_; ++i)
        if (uid_[i] == uid) return infected::alive(&agents_[i]);
    return false;
}

int InfectedCrowd::clear_spit(const float mins[3], const float maxs[3]) {
    int n = 0;
    for (int k = acid_count_ - 1; k >= 0; --k) {
        float lo[3], hi[3];
        if (!acid_[k].pieces.box(lo, hi)) continue;
        bool apart = false;
        for (int c = 0; c < 3; ++c) apart = apart || lo[c] > maxs[c] || hi[c] < mins[c];
        if (apart) continue;
        acid_[k] = acid_[--acid_count_];
        ++n;
    }
    return n;
}

int InfectedCrowd::burning(float (*out)[3], int max, uint32_t* ids) const {
    int n = 0;
    for (int i = 0; i < agent_count_ && n < max; ++i)
        if (burn_left_[i] > 0 && !rag_on_[i] && (infected::alive(&agents_[i]) || agents_[i].burn_run > 0 || puppet_)) {
            if (ids) ids[n] = uid_[i];
            memcpy(out[n++], agents_[i].pos, 12);
        }
    return n;
}

int InfectedCrowd::biled(float (*out)[3], int max, uint32_t* ids) const {
    int n = 0;
    for (int i = 0; i < agent_count_ && n < max; ++i)
        if (biled_left_[i] > 0 && infected::alive(&agents_[i])) {
            if (ids) ids[n] = uid_[i];
            memcpy(out[n++], agents_[i].pos, 12);
        }
    return n;
}

// ---- v0.50 special infected -------------------------------------------------------------

void InfectedCrowd::survivor_feet(int slot, float out[3]) const {
    memcpy(out, slot == 0 ? last_player_ : others_[slot - 1].feet, 12);
}

bool InfectedCrowd::survivor_alive(int slot) const {
    if (slot == 0) return !player_dead_;
    return slot - 1 < other_count_ && !others_[slot - 1].dead;
}

void InfectedCrowd::specials_alive(int out[special::kClassCount]) const {
    for (int k = 0; k < special::kClassCount; ++k) out[k] = 0;
    for (int i = 0; i < agent_count_; ++i)
        if (agents_[i].cls != special::Class::None && infected::alive(&agents_[i])) ++out[static_cast<int>(agents_[i].cls)];
}

int InfectedCrowd::take_special_kills(SpecialKill* out, int max) {
    const int n = special_kill_count_ < max ? special_kill_count_ : max;
    for (int k = 0; k < n; ++k) out[k] = special_kills_[k];
    special_kill_count_ = 0;
    return n;
}

float InfectedCrowd::take_special_damage(int who) {
    const float d = surv_damage_[who + 1];
    surv_damage_[who + 1] = 0;
    return d;
}

bool InfectedCrowd::take_run_aside(int who, float push[3]) {
    if (who < -1 || who + 1 >= kSurvivors || run_aside_[who + 1].slot < 0) return false;
    memcpy(push, run_aside_[who + 1].dir, 12);
    run_aside_[who + 1].slot = -1;
    return true;
}

float InfectedCrowd::take_acid_damage(int who) {
    const float d = surv_acid_[who + 1];
    surv_acid_[who + 1] = 0;
    return d;
}

bool InfectedCrowd::pin_of(int who, PinInfo* out) const {
    const int sl = who + 1;
    if (sl < 0 || sl >= kSurvivors || !surv_slot_pinned_[sl]) return false;
    for (int i = 0; i < agent_count_; ++i) {
        const infected::Agent& a = agents_[i];
        if (static_cast<int>(uid_[i]) != surv_slot_pinned_[sl] || a.pin == infected::Pin::None || !infected::alive(&a)) continue;
        PinInfo p;
        p.cls = a.cls;
        p.pin = a.pin;
        p.agent = i;
        memcpy(p.at, a.pos, 12);
        float f[3];
        survivor_feet(sl, f);
        if (a.pin == infected::Pin::Tongue) {
            float dx = a.pos[0] - f[0], dy = a.pos[1] - f[1];
            const float l = sqrtf(dx * dx + dy * dy);
            p.dir[0] = l > 1e-3f ? dx / l : 0.f;
            p.dir[1] = l > 1e-3f ? dy / l : 0.f;
            p.speed = tuning_.sp.tongue_pull;  // [Bin] tongue_victim_max_speed
        } else if (a.pin == infected::Pin::Ride) {
            p.dir[0] = a.ride_dir[0];
            p.dir[1] = a.ride_dir[1];
            p.least = tuning_.sp.ride_speed;  // v0.65.0 [Bin] z_jockey_min_mounted_speed: player::ridden_speed
            p.speed = 220.f * p.least;
        }
        // v0.66.1 [Bin] both stand on one spot, face to face, a Jockey behind its victim's back (until now a
        // Charger's stood 40 units before it and faced as it looked).
        p.since = a.pin_t;
        p.yaw = a.yaw_deg + (a.pin == infected::Pin::Ride ? 0.f : 180.f);
        p.cycle = a.anim.cycle();
        p.rate = a.anim.cycle_rate();
        p.pound = a.pound;
        p.carried = a.slam_carried;
        if (out) *out = p;
        return true;
    }
    return false;
}

void InfectedCrowd::let_go_of(int who) {
    PinInfo pin;
    if (!pin_of(who, &pin)) return;
    infected::release(&agents_[pin.agent], false, tuning_);
    surv_slot_pinned_[who + 1] = 0;
}

void InfectedCrowd::mouth_of(int i, float out[3]) {
    const infected::Agent& a = agents_[i];
    const vchrfmt::VchrView& body = models_[a.model].view;
    if (mouth_[a.model] < 0) {  // [Ours] a model without the point
        const float yr = a.yaw_deg * 3.14159265f / 180.f;
        out[0] = a.pos[0] + cosf(yr) * 8.f;
        out[1] = a.pos[1] + sinf(yr) * 8.f;
        out[2] = a.pos[2] + 62.f;
        return;
    }
    const vchrfmt::VchrAttachment& at = body.attachments[mouth_[a.model]];
    static float skin[render::kMaxSkinBones * 12];
    float m[12], w[12];
    a.model_matrix(m);
    a.anim.pose(&pose_[0], &scratch_[0]);
    anim::skin_matrices(body, pose_[0], m, skin, &scratch_[0]);
    anim::mul34(scratch_[0].world + at.bone * 12, at.local, w);
    out[0] = w[3], out[1] = w[7], out[2] = w[11];
}

bool InfectedCrowd::tongue_of(int i, Tongue* out) {
    const infected::Agent& a = agents_[i];
    if (a.cls != special::Class::Smoker || a.state != infected::State::Ability || a.victim == -2 || !infected::alive(&a)) return false;
    if (a.phase != infected::Phase::Fly && a.phase != infected::Phase::Pin) return false;
    out->id = uid_[i];
    out->who = a.phase == infected::Phase::Pin ? a.victim : -2;
    mouth_of(i, out->from);
    survivor_feet(a.victim + 1, out->to);
    out->to[2] += 44.f;
    if (out->who != -2) return true;
    // On its way out, at tongue_fly_speed.
    const float d[3] = {out->to[0] - out->from[0], out->to[1] - out->from[1], out->to[2] - out->from[2]};
    const float len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    const float k = len > 1.f ? fminf(1.f, a.phase_t * tuning_.sp.tongue_speed / len) : 1.f;
    for (int c = 0; c < 3; ++c) out->to[c] = out->from[c] + d[c] * k;
    return true;
}

int InfectedCrowd::tongues(Tongue* out, int max) {
    int n = 0;
    if (!puppet_) {
        for (int i = 0; i < agent_count_ && n < max; ++i)
            if (tongue_of(i, &out[n])) ++n;
        return n;
    }
    // A client: as the host's snapshots have them. Whom it holds is the survivor its tip is at.
    int a, z;
    float f;
    snaps_.around(puppet_show_, &a, &z, &f);
    if (a < 0) return 0;
    for (int i = 0; i < agent_count_ && n < max; ++i) {
        if (agents_[i].cls != special::Class::Smoker || rag_on_[i] || !infected::alive(&agents_[i])) continue;
        const NetAgent *pa = nullptr, *pb = nullptr;
        for (int k = 0; k < snaps_.at(a).n && !pa; ++k)
            if (snaps_.at(a).a[k].uid == uid_[i]) pa = &snaps_.at(a).a[k];
        for (int k = 0; k < snaps_.at(z).n && !pb; ++k)
            if (snaps_.at(z).a[k].uid == uid_[i]) pb = &snaps_.at(z).a[k];
        if (!pa || !pa->tongue) continue;
        Tongue& t = out[n++];
        t.id = uid_[i];
        t.who = -2;
        mouth_of(i, t.from);
        for (int c = 0; c < 3; ++c) t.to[c] = pa->tip[c] + (pb && pb->tongue ? (pb->tip[c] - pa->tip[c]) * f : 0.f);
        float best = 100.f * 100.f;
        for (int sl = 0; pa->tongue == 2 && sl <= other_count_; ++sl) {
            float at[3];
            survivor_feet(sl, at);
            const float d[3] = {at[0] - t.to[0], at[1] - t.to[1], at[2] + 44.f - t.to[2]}, dd = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
            if (dd < best) best = dd, t.who = sl - 1;
        }
    }
    return n;
}

int InfectedCrowd::spit_blobs(float (*out)[3], int max, uint32_t* ids) const {
    int n = 0;
    for (int k = 0; k < spit_count_ && n < max; ++k) {
        if (ids) ids[n] = spit_[k].id;
        memcpy(out[n++], spit_[k].pos, 12);
    }
    return n;
}

int InfectedCrowd::take_bounces(float (*out)[3], int max) {
    const int n = bounce_count_ < max ? bounce_count_ : max;
    memcpy(out, bounce_, sizeof bounce_[0] * static_cast<size_t>(n));
    bounce_count_ = 0;
    return n;
}

int InfectedCrowd::take_fx(FxEvent* out, int max) {
    const int n = fx_count_ < max ? fx_count_ : max;
    for (int k = 0; k < n; ++k) out[k] = fx_[k];
    fx_count_ = 0;
    return n;
}

int InfectedCrowd::hitbox_on(int i, const float from[3], const float dir[3], float reach, float at[3]) const {
    if (i < 0 || i >= agent_count_ || !visible_[i]) return -1;
    int hb = -1;
    const float t = infected::ray_hitboxes(models_[agents_[i].model].view, skin_[i], from, dir, reach, nullptr, &hb);
    if (t < 0) return -1;
    for (int k = 0; k < 3; ++k) at[k] = from[k] + dir[k] * t;
    return hb;
}

void InfectedCrowd::add_bleed(const blow::Bleed& b) {
    if (bleed_n_ < kBleeds) bleeds_[bleed_n_++] = b;
}

int InfectedCrowd::take_bleeds(blow::Bleed* out, int max) {
    const int n = bleed_n_ < max ? bleed_n_ : max;
    for (int k = 0; k < n; ++k) out[k] = bleeds_[k];
    bleed_n_ = 0;
    return n;
}

bool InfectedCrowd::puppet_bleed(const blow::Bleed& b) {
    const int i = by_uid(b.uid);
    if (b.wound >= 0 && i >= 0) {
        infected::Agent& a = agents_[i];
        const int list = cut_list_[a.model];
        const int size = list >= 0 && a.cls == special::Class::None ? static_cast<int>(cut_lists_[list].size()) : 0;
        if (b.wound < size && b.wounds[0] < size && b.wounds[1] < size) {
            a.wound[0] = b.wounds[0];
            a.wound[1] = b.wounds[1];
            wound_flies(i, b.wound, b);
        }
    }
    add_bleed(b);
    return i >= 0;
}

int InfectedCrowd::acid_pools(float (*out)[3], int max, uint32_t* ids) const {
    int n = 0;
    for (int k = 0; k < acid_count_ && n < max; ++k) {
        if (ids) ids[n] = acid_[k].id;
        memcpy(out[n++], acid_[k].pieces.origin(), 12);
    }
    return n;
}

bool InfectedCrowd::near_acid(const float at[3], float pad) const {
    const float r = 16.f + pad;
    const float mn[3] = {at[0] - r, at[1] - r, at[2]}, mx[3] = {at[0] + r, at[1] + r, at[2] + 72.f};
    for (int k = 0; k < acid_count_; ++k)
        if (acid_[k].pieces.touches(mn, mx)) return true;
    return false;
}

// v0.66.1 [Bin] 0x1032cf90: it stumbles away from there, as long as it stands (held.h).
void InfectedCrowd::stagger(int sl, const float from[3]) {
    if (sl == 0 ? player_dead_ || player_down_ : sl > other_count_ || others_[sl - 1].dead || others_[sl - 1].down) return;
    float f[3];
    survivor_feet(sl, f);
    float dx = f[0] - from[0], dy = f[1] - from[1];
    const float d = sqrtf(dx * dx + dy * dy);
    if (d < 1.f) dx = 1.f, dy = 0.f;
    else dx /= d, dy /= d;
    stagger_dir_[sl][0] = dx;
    stagger_dir_[sl][1] = dy;
    stagger_t_[sl] = held::kStumbleTime;
}

bool InfectedCrowd::take_knock(int who, Knock* out) {
    const int sl = who + 1;
    if (sl < 0 || sl >= kSurvivors || knock_[sl].kind == Knock::None) return false;
    *out = knock_[sl];
    knock_[sl] = Knock();
    return true;
}

// v0.66.1 [Bin] what a charge did in this step (server.dll CCharge; infected::Agent::struck, crashed).
void InfectedCrowd::settle_charge(int i) {
    infected::Agent& a = agents_[i];
    if (a.struck_n || a.crashed) hit_by_charge(a, uid_[i]);
    a.struck_n = 0;
    a.crashed = false;
}

void InfectedCrowd::hit_by_charge(infected::Agent& a, uint32_t uid) {
    using K = infected::Agent::Struck;
    const infected::Tuning::Special& sp = tuning_.sp;
    bool wall = a.crashed;
    for (int k = 0; k < a.struck_n; ++k) {
        const K& s = a.struck[k];
        const int sl = s.slot;
        if (sl < 0 || sl >= kSurvivors) continue;
        stagger_t_[sl] = 0;
        if (s.kind != K::Flung) {  // it takes them from whatever else has them
            for (int o = 0; o < agent_count_; ++o)
                if (uid_[o] != uid && infected::alive(&agents_[o]) && agents_[o].pin != infected::Pin::None && agents_[o].victim == sl - 1)
                    infected::release(&agents_[o], false, tuning_);
        }
        if (s.kind == K::Grabbed) continue;
        Knock& n = knock_[sl];
        n = Knock();
        n.uid = uid;
        memcpy(n.from, a.pos, sizeof n.from);
        n.type = dmg::kClub;
        if (s.kind == K::Flung) {  // 0x10361990: the way it runs, and nearly as much up
            n.kind = Knock::Thrown;
            const float l = sqrtf(1.f + 0.9f * 0.9f);
            n.dir[0] = s.dir[0] / l, n.dir[1] = s.dir[1] / l, n.dir[2] = 0.9f / l;
            n.force = fmaxf(sp.charge_force[0], sp.charge_force[1] * s.share);
            n.damage = sp.charge_damage;
        } else {  // 0x10331690
            n.kind = Knock::Slammed;
            n.wall = a.wall_slam;
            n.carried = a.slam_carried;
            n.yaw = a.yaw_deg + 180.f;
            n.damage = sp.slam_damage;
            if (s.drop) n.type |= dmg::kDowns;
            wall = wall || a.wall_slam;
        }
    }
    if (!wall) return;
    if (a.crashed) {
        const float mid[3] = {a.pos[0], a.pos[1], a.pos[2] + 36.f};
        add_fx("charger_wall_impact", mid, a.yaw_deg);
    }
    // 0x10361400: whoever stands near and was not hit stumbles.
    for (int o = 0; o < kSurvivors; ++o) {
        if ((a.charge_met & (1u << o)) || o > other_count_ || !team_[o].up) continue;
        float f[3];
        survivor_feet(o, f);
        const float d[3] = {f[0] - a.pos[0], f[1] - a.pos[1], f[2] + team_[o].height * 0.5f - a.pos[2] - 36.f};
        if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] > sp.charge_impact_radius * sp.charge_impact_radius) continue;
        surv_damage_[o] += sp.charge_impact_damage;
        surv_damage_by_[o] = uid;
        stagger(o, a.pos);
    }
}

void InfectedCrowd::specials_step(float dt, const coll::World& world) {
    const infected::Tuning::Special& sp = tuning_.sp;
    for (int sl = 0; sl < kSurvivors; ++sl) {
        if (surv_bile_[sl] > 0) surv_bile_[sl] -= dt;
        if (spared_[sl] > 0) spared_[sl] -= dt;
        if (stagger_t_[sl] > 0) stagger_t_[sl] -= dt;
    }
    int pinned[kSurvivors] = {};
    for (int i = 0; i < agent_count_; ++i)
        settle_charge(i);  // v0.66.1
    for (int i = 0; i < agent_count_; ++i) {
        infected::Agent& a = agents_[i];
        if (a.cls == special::Class::None || !infected::alive(&a)) continue;
        const Plan& pl = plan_[i];
        if (a.state != infected::State::Ability) {
            a.victim = -2;
            continue;
        }
        if (a.victim == -2 && !a.driver) a.victim = static_cast<int8_t>(pl.who);  // locked on for the ability
        const int sl = a.victim + 1;
        if ((sl < 0 || sl >= kSurvivors) && !(a.driver && a.victim == -2)) continue;
        if (a.pin != infected::Pin::None && sl >= 0) {
            if (pinned[sl] && pinned[sl] != static_cast<int>(uid_[i])) {
                infected::release(&a, false, tuning_);  // [Ours] someone got there first
                continue;
            }
            pinned[sl] = static_cast<int>(uid_[i]);
            surv_damage_[sl] += a.pin_damage + a.pounce_extra;
            a.pounce_extra = 0;
            if (a.pin_damage > 0) hurt_ago_[sl] = 0;
            if (a.pin_damage > 0) surv_damage_by_[sl] = uid_[i];
        }
        if ((a.shots & 1) && spit_count_ < 8) {  // v0.66.2 the spit leaves her (game/spit.h)
            spit::Blob& s = spit_[spit_count_++];
            s.id = next_acid_++;
            const float eye[3] = {a.pos[0], a.pos[1], a.pos[2] + tuning_.eye_height}, rnd[2] = {random01(), random01()};
            spit::launch(&s, eye, a.aim, world, rnd, sp.spit_velocity);
            s.by = uid_[i];
        }
        if (a.shots & 2) {  // vomit: [Bin] survivors within z_vomit_range inside the hit cone, in sight
            const float eye[3] = {a.pos[0], a.pos[1], a.pos[2] + 56.f};
            if (a.phase_t - dt < sp.vomit_delay) add_fx("boomer_vomit", eye, a.yaw_deg);  // the spray's start
            for (int o = 0; o < kSurvivors; ++o) {
                if (!survivor_alive(o) || surv_bile_[o] > sp.bile_time - 0.5f) continue;
                float f[3];
                survivor_feet(o, f);
                const float c[3] = {f[0], f[1], f[2] + 48.f};
                const float dx = c[0] - eye[0], dy = c[1] - eye[1], dz = c[2] - eye[2];
                const float d = sqrtf(dx * dx + dy * dy + dz * dz);
                if (d > sp.vomit_range) continue;
                float yaw = atan2f(dy, dx) * 180.f / 3.14159265f - a.yaw_deg;
                while (yaw > 180.f) yaw -= 360.f;
                while (yaw < -180.f) yaw += 360.f;
                const float pitch = atan2f(dz, sqrtf(dx * dx + dy * dy)) * 180.f / 3.14159265f;
                // [Ours] the cone widened by the survivor's own width at that distance
                const float slack = d > 1.f ? atanf(16.f / d) * 180.f / 3.14159265f : 90.f;
                if (fabsf(yaw) > sp.vomit_yaw + slack || fabsf(pitch + (a.driver ? a.look_pitch : 0.f)) > sp.vomit_pitch + slack) continue;
                if (blocked(world, eye, c)) continue;
                cover(o);
            }
        }
    }
    for (int sl = 0; sl < kSurvivors; ++sl) surv_slot_pinned_[sl] = pinned[sl];
    step_spit(dt, world);
}

// ---- v0.66.2 the Spitter's spit and its acid -------------------------------------------------

// The nearest survivor whose box the spit's own meets from a to b.
float InfectedCrowd::body_in_way(void* self, const float a[3], const float b[3], float feet[3]) {
    const InfectedCrowd& c = *static_cast<const InfectedCrowd*>(self);
    float best = 2.f;
    for (int sl = 0; sl < kSurvivors; ++sl) {
        if (!c.survivor_alive(sl)) continue;
        float f[3];
        c.survivor_feet(sl, f);
        const float r = 16.f + spit::kHalf, h = sl == 0 ? c.player_height_ : c.others_[sl - 1].height;
        const float lo[3] = {f[0] - r, f[1] - r, f[2] - spit::kHalf}, hi[3] = {f[0] + r, f[1] + r, f[2] + h + spit::kHalf};
        float in = 0, out = 1;
        for (int k = 0; k < 3 && in <= out; ++k) {
            const float d = b[k] - a[k];
            if (fabsf(d) < 1e-6f) {
                if (a[k] < lo[k] || a[k] > hi[k]) in = 2.f;
                continue;
            }
            float t0 = (lo[k] - a[k]) / d, t1 = (hi[k] - a[k]) / d;
            if (t0 > t1) std::swap(t0, t1);
            if (t0 > in) in = t0;
            if (t1 < out) out = t1;
        }
        if (in <= out && in < best) {
            best = in;
            memcpy(feet, f, 12);
        }
    }
    return best;
}

void InfectedCrowd::pour(const float at[3], const float normal[3], int most, fire::MapGround* g, uint32_t by) {
    if (acid_count_ == 8) acid_[0] = acid_[--acid_count_];  // [Ours] 8 at once
    Acid& p = acid_[acid_count_];
    const uint32_t seed = static_cast<uint32_t>(random01() * 16777215.f) + 1;
    if (!p.pieces.start(fire::kAcid, at, normal, nullptr, seed, fire::ground(g), most)) return;
    p.id = next_acid_++;
    p.by = by;
    ++acid_count_;
}

void InfectedCrowd::puppet_spit(const spit::Blob& b) {
    int k = 0;
    while (k < spit_count_ && spit_[k].id != b.id) ++k;
    if (k == 8) return;
    if (k == spit_count_) ++spit_count_;
    spit_[k] = b;
}

void InfectedCrowd::puppet_spit_gone(uint32_t id) {
    for (int k = 0; k < spit_count_; ++k)
        if (spit_[k].id == id) {
            spit_[k] = spit_[--spit_count_];
            return;
        }
}

void InfectedCrowd::puppet_pool(uint32_t id, float age, const float (*at)[3], int n) {
    int k = 0;
    while (k < acid_count_ && acid_[k].id != id) ++k;
    if (k == 8) return;
    if (k == acid_count_) ++acid_count_;
    acid_[k].id = id;
    acid_[k].pieces.show(fire::kAcid, at, n, age);
}

void InfectedCrowd::step_spit(float dt, const coll::World& world) {
    fire::MapGround g{&world, nav_now_, small_acid_};
    for (int k = 0; k < spit_count_;) {
        spit::Event ev;
        spit::fly(&spit_[k], dt, tuning_.sp.gravity, world, puppet_ ? nullptr : body_in_way, this, &ev);
        if (ev.bounced && bounce_count_ < 8) memcpy(bounce_[bounce_count_++], spit_[k].pos, 12);
        if (!ev.burst) {
            ++k;
            continue;
        }
        const uint32_t by = spit_[k].by;
        spit_[k] = spit_[--spit_count_];
        if (puppet_) continue;  // its pool comes from the host
        // [Bin] two pieces on something that may move, or in a saferoom once somebody has left the start.
        const bool few = ev.model >= 0 || fire::map_saferoom(&g, ev.at);
        if (ev.pool) pour(ev.at, ev.normal, few ? fire::kFewPieces : 0, &g, by);
    }
    if (puppet_) dying_count_ = 0;
    // [Bin] 0x10338581: a Spitter that dies leaves a little under her.
    for (int k = 0; k < dying_count_; ++k) {
        const float zero[3] = {0, 0, 0}, up[3] = {0, 0, 1}, down[3] = {dying_at_[k][0], dying_at_[k][1], dying_at_[k][2] - 240.f};
        coll::Trace t;
        world.trace(dying_at_[k], down, zero, zero, vmapfmt::MASK_SOLID, &t);
        pour(t.all_solid ? dying_at_[k] : t.end, up, fire::kFewPieces, &g, dying_by_[k]);
    }
    dying_count_ = 0;
    bool in_acid[kSurvivors] = {};
    for (int k = 0; k < acid_count_;) {
        fire::Inferno& p = acid_[k].pieces;
        p.update(dt, fire::ground(&g));
        if (!p.active()) {
            acid_[k] = acid_[--acid_count_];
            continue;
        }
        for (int sl = 0; sl < kSurvivors; ++sl) {
            if (!survivor_alive(sl)) continue;
            float f[3];
            survivor_feet(sl, f);
            const float h = sl == 0 ? player_height_ : others_[sl - 1].height;
            const float mn[3] = {f[0] - 16.f, f[1] - 16.f, f[2]}, mx[3] = {f[0] + 16.f, f[1] + 16.f, f[2] + h};
            if (!p.touches(mn, mx, p.bites() ? fire::map_clear : nullptr, &g)) continue;
            in_acid[sl] = true;
            if (!p.bites()) continue;
            surv_acid_[sl] += tune::acid_dps(p.age(), static_cast<tune::Difficulty>(difficulty_)) * tune::kAcidTick;
            surv_acid_by_[sl] = acid_[k].by;
        }
        ++k;
    }
    for (int sl = 0; sl < kSurvivors; ++sl) surv_acid_t_[sl] = in_acid[sl] ? surv_acid_t_[sl] + dt : 0.f;
}

// ---- v0.50.2 wounds and gibs ------------------------------------------------------------

int InfectedCrowd::part(const char* name) {
    for (size_t k = 0; k < parts_.size(); ++k)
        if (strcasecmp(parts_[k]->name.c_str(), name) == 0) return parts_[k]->m.ok ? static_cast<int>(k) : -1;
    Part* p = new Part();
    p->name = name;
    char lower[96];
    size_t n = 0;
    for (; name[n] && n + 1 < sizeof lower; ++n) lower[n] = static_cast<char>(tolower(static_cast<unsigned char>(name[n])));
    lower[n] = 0;
    p->tried = true;
    if (!p->m.load(data_dir_, lower, filter_)) LOGI("wounds: no characters/%s.vchr (reconvert the infected)", lower);
    p->rag_ok = p->m.ok && ragdoll::bind_reference(p->m.view, p->ref);  // v1.0.1
    parts_.push_back(p);
    return p->m.ok ? static_cast<int>(parts_.size() - 1) : -1;
}

const std::vector<float>* InfectedCrowd::rebind(int pi, int bm) {
    Part& p = *parts_[static_cast<size_t>(pi)];
    std::vector<float>& r = p.rebind[bm];
    if (!r.empty()) return &r;
    // Each of the part's bones follows the body's bone of the same name (or its nearest named
    // parent's): skin = body skin * inverse(body pose_to_bone) * part pose_to_bone.
    const vchrfmt::VchrView& pv = p.m.view;
    const vchrfmt::VchrView& bv = models_[bm].view;
    r.assign(pv.header->bones.count * 12, 0.f);
    for (uint32_t b = 0; b < pv.header->bones.count; ++b) {
        int match = -1;
        for (int q = static_cast<int>(b); q >= 0 && match < 0; q = pv.bones[q].parent)
            for (uint32_t k = 0; k < bv.header->bones.count && match < 0; ++k)
                if (strcasecmp(pv.str(pv.bones[q].name), bv.str(bv.bones[k].name)) == 0) match = static_cast<int>(k);
        if (match < 0) match = 0;
        float inv[12];
        inv34(bv.bones[match].pose_to_bone, inv);
        mul34(inv, pv.bones[b].pose_to_bone, &r[b * 12]);
        r.push_back(0);  // keep the bone index alongside: stored after the matrices
        r.back() = static_cast<float>(match);
    }
    return &r;
}

void InfectedCrowd::part_skin(int pi, int bm, const float* body_skin, float* out) {
    const std::vector<float>& r = *rebind(pi, bm);
    const uint32_t nb = parts_[static_cast<size_t>(pi)]->m.view.header->bones.count;
    for (uint32_t b = 0; b < nb; ++b) {
        const int match = static_cast<int>(r[nb * 12 + b]);
        mul34(body_skin + match * 12, &r[b * 12], out + b * 12);
    }
}

// v1.1.0 [Bin] 0x10404ff0..0x10405e80, 0x103fee00: a hit has been dealt: the wound it leaves (only on a common), and its blood.
// On a joined Vita only the blood: the wound comes with the host's word.
void InfectedCrowd::struck(int i, float amount, bool head, int group, bool died) {
    const blow::Blow& h = *blow_;
    infected::Agent& a = agents_[i];
    blow::Bleed e;
    e.uid = uid_[i];
    e.by = attacker_;
    e.kind = h.kind;
    e.buckshot = (round_ & kBuckshot) != 0;
    e.stains = static_cast<uint8_t>(blow::stains(h.amount > 0 ? h.amount : amount));
    e.group = static_cast<uint8_t>(group);
    memcpy(e.at, h.at, sizeof e.at);
    memcpy(e.dir, h.dir, sizeof e.dir);
    memcpy(e.push, h.push, sizeof e.push);
    // [Bin] on a killing hit in the head, when a 0..10 roll is at most 4 (that it is the head's flag is our reading).
    if (h.kind == blow::Kind::Bullet && died && head) {
        cut_rng_ = cut_rng_ * 1664525u + 1013904223u;
        e.burst = (cut_rng_ >> 8) % 11u <= 4u;
    }
    const int list = cut_list_[a.model];
    if (!puppet_ && list >= 0 && a.cls == special::Class::None && h.kind != blow::Kind::None) {
        const std::vector<cutout::Cutout>& set = cut_lists_[list];
        cutout::Wounds w;
        w.w[0] = a.wound[0], w.w[1] = a.wound[1];
        int added = -1;
        if (h.kind == blow::Kind::Bullet) {
            // [Bin] only ammunition with the wound flag; a sniper's in the head or neck counts for all of the head.
            const int hb = (h.flags & blow::kSniper) && (h.hitbox == 15 || h.hitbox == 16) ? 14 : h.hitbox;
            if ((h.flags & blow::kWounds) && hb >= 0) added = cutout::gunshot(set, &w, hb, died, &cut_rng_);
        } else if (died && h.kind == blow::Kind::Saw) {
            added = cutout::by_type(set, &w, cutout::kChainsaw, -1, &cut_rng_);
        } else if (died && h.hitbox >= 0) {
            if (h.flags & blow::kHeads) added = cutout::by_type(set, &w, cutout::kDecapitate, h.hitbox, &cut_rng_);
            if (added < 0) {
                cutout::Blade b;
                b.slash = (h.flags & blow::kSlash) != 0, b.club = (h.flags & blow::kClub) != 0;
                b.from = h.from, b.to = h.to;
                b.back = cosf((a.yaw_deg - h.yaw) * 3.14159265f / 180.f) > 0;
                added = cutout::melee(set, &w, h.hitbox, b, &cut_rng_);
            }
        }
        if (added >= 0) {
            a.wound[0] = w.w[0], a.wound[1] = w.w[1];
            e.wound = added, e.wounds[0] = w.w[0], e.wounds[1] = w.w[1];
            // [Bin] what a head taken off is thrown with: a blade's flies up, a club's goes the way it was struck.
            if ((set[static_cast<size_t>(added)].type & cutout::kDecapitate) && (h.flags & blow::kSlash)) e.push[0] = e.push[1] = 0, e.push[2] = 1.f;
            wound_flies(i, added, e);
        }
    }
    add_bleed(e);
    if (on_bleed && !puppet_) on_bleed(e);
}

// The wound's own blood and the piece it throws: a head along `push`, any other along the hit.
void InfectedCrowd::wound_flies(int i, int w, const blow::Bleed& b) {
    const cutout::Cutout& c = cut_lists_[cut_list_[agents_[i].model]][static_cast<size_t>(w)];
    if (!(c.type & cutout::kDecapitate) || (b.push[0] == 0 && b.push[1] == 0 && b.push[2] == 0)) {
        apply_wound(i, w, b.at, b.dir);
        return;
    }
    cut_rng_ = cut_rng_ * 1664525u + 1013904223u;
    const float r = static_cast<float>(cut_rng_ >> 8) / 16777216.f;
    // [Bin] up 400 to 500; or ten times the blow and up 300, which z_infected_gib_max_speed 500 holds back.
    const bool blade = b.push[2] > 0.99f;
    const float v[3] = {b.push[0] * 500.f, b.push[1] * 500.f, blade ? 400.f + 100.f * r : b.push[2] * 500.f};
    apply_wound(i, w, b.at, b.dir, v);
}

void InfectedCrowd::blast_wound(int i, const float from[3]) {
    if (i < 0 || i >= agent_count_) return;
    infected::Agent& a = agents_[i];
    const int list = cut_list_[a.model];
    if (list < 0 || a.cls != special::Class::None) return;
    cutout::Wounds w;
    w.w[0] = a.wound[0], w.w[1] = a.wound[1];
    const int added = cutout::by_type(cut_lists_[list], &w, cutout::kExplosion, -1, &cut_rng_);
    if (added < 0) return;
    a.wound[0] = w.w[0], a.wound[1] = w.w[1];
    blow::Bleed e;  // v1.1.0 the other Vitas see it too
    e.uid = uid_[i];
    e.wound = added, e.wounds[0] = w.w[0], e.wounds[1] = w.w[1];
    e.at[0] = a.pos[0], e.at[1] = a.pos[1], e.at[2] = a.pos[2] + 36.f;
    float l = 0;
    for (int k = 0; k < 3; ++k) e.dir[k] = e.at[k] - from[k] + (k == 2 ? 20.f : 0.f), l += e.dir[k] * e.dir[k];
    l = l > 1e-6f ? 1.f / sqrtf(l) : 0.f;
    for (float& c : e.dir) c *= l;
    wound_flies(i, added, e);
    if (on_bleed) on_bleed(e);
}

void InfectedCrowd::apply_wound(int i, int w, const float at[3], const float dir[3], const float* gib) {
    const infected::Agent& a = agents_[i];
    const cutout::Cutout& c = cut_lists_[cut_list_[a.model]][static_cast<size_t>(w)];
    LOGI("wound: infected %d %s%s", i, c.model.c_str(), c.gibs.empty() ? "" : " (gibs)");
    // [Data] ParticleEffect: one of its effects by weight, at the hit.
    if (!c.particles.empty()) {
        float total = 0;
        for (float wt : c.particle_weights) total += wt;
        cut_rng_ = cut_rng_ * 1664525u + 1013904223u;
        float pick = static_cast<float>(cut_rng_ >> 8) / 16777216.f * total;
        size_t k = 0;
        for (; k + 1 < c.particles.size() && pick >= c.particle_weights[k]; ++k) pick -= c.particle_weights[k];
        add_fx(c.particles[k].c_str(), at, a.yaw_deg);
        // v1.1.0 [Data] "ParticleAttach": it stays with that point of the body.
        const vchrfmt::VchrView& body = models_[a.model].view;
        for (uint32_t p = 0; p < body.header->attachments.count && fx_count_ > 0 && !c.particle_attach.empty(); ++p)
            if (body.attachments[p].bone >= 0 && strcasecmp(body.str(body.attachments[p].name), c.particle_attach.c_str()) == 0) {
                FxEvent& e = fx_[fx_count_ - 1];
                e.uid = uid_[i], e.point = static_cast<int>(p), e.on_body = true;
                e.turned = point_on(e.uid, e.point, e.pos, e.axis, true);
                break;
            }
    }
    // [Bin] z_infected_gib_count 1 of the wound's gibs thrown at z_infected_gib_min_speed 300 to
    // z_infected_gib_max_speed 500 along the shot, z_gib_spread_randomize 0.1 off it ([Ours] the
    // spin, up to z_gib_spread_torque 150 degrees a second).
    if (c.gibs.empty()) return;
    cut_rng_ = cut_rng_ * 1664525u + 1013904223u;
    const int pi = part(c.gibs[(cut_rng_ >> 8) % c.gibs.size()].c_str());
    if (pi < 0 || parts_[static_cast<size_t>(pi)]->m.view.header->bones.count > 16) return;
    Gib& g = gibs_[gib_next_];
    gib_next_ = (gib_next_ + 1) % kMaxGibs;
    if (gib_count_ < kMaxGibs) ++gib_count_;
    g.part = pi;
    part_skin(pi, a.model, skin_[i], g.skin);
    memcpy(g.pivot, at, 12);
    memcpy(g.pos, at, 12);
    auto rnd = [&]() {
        cut_rng_ = cut_rng_ * 1664525u + 1013904223u;
        return static_cast<float>(cut_rng_ >> 8) / 16777216.f;
    };
    const float speed = 300.f + 200.f * rnd();
    for (int k = 0; k < 3; ++k) g.vel[k] = gib ? gib[k] : (dir[k] + 0.1f * (rnd() * 2.f - 1.f)) * speed;
    float ax[3] = {rnd() - 0.5f, rnd() - 0.5f, rnd() - 0.5f};
    const float al = sqrtf(ax[0] * ax[0] + ax[1] * ax[1] + ax[2] * ax[2]);
    for (int k = 0; k < 3; ++k) g.axis[k] = al > 1e-3f ? ax[k] / al : (k == 2 ? 1.f : 0.f);
    g.angle = 0;
    g.spin = 150.f * rnd() * 3.14159265f / 180.f;
    g.resting = false;
}

// v1.1.0 (a user's log: the first burst Boomer of a map held the picture for 0.09 s, the first Tank's rocks for 0.14 s)
// One of these models every quarter of a second, from when he comes, out of sight. [Ours]
void InfectedCrowd::ready_parts(float dt) {
    if ((ready_in_ -= dt) > 0) return;
    ready_in_ = 0.25f;
    bool boomer = false, she = false, tank = false;
    for (int i = 0; i < agent_count_; ++i) {
        if (!infected::alive(&agents_[i])) continue;
        boomer = boomer || agents_[i].cls == special::Class::Boomer;
        she = she || (she_boomer_ >= 0 && agents_[i].model == kSheBoomerSlot);
        tank = tank || agents_[i].cls == special::Class::Tank;
    }
    auto there = [&](const char* name) {
        for (const Part* p : parts_)
            if (strcasecmp(p->name.c_str(), name) == 0) return true;
        return false;
    };
    if (boomer) {
        if (!there(she ? "exploded_boomette" : "exploded_boomer")) {
            part(she ? "exploded_boomette" : "exploded_boomer");
            return;
        }
        for (const char* name : kPieces)
            if (!there(name)) {
                part(name);
                return;
            }
    }
    if (tank)
        for (rock::Kind k : {rock::Kind::Chunk, rock::Kind::Trunk})
            if (rock_part_[k == rock::Kind::Trunk] == -2) {
                rock_part(k);
                return;
            }
}

void InfectedCrowd::step_gibs(float dt, const coll::World& world) {
    ready_parts(dt);
    // [Bin] cl_ragdoll_gravity 386 (gibs are client ragdolls). [Ours] they come to rest where
    // they first touch the world.
    for (int k = 0; k < gib_count_; ++k) {
        Gib& g = gibs_[k];
        if (g.resting) continue;
        g.vel[2] -= 386.f * dt;
        const float to[3] = {g.pos[0] + g.vel[0] * dt, g.pos[1] + g.vel[1] * dt, g.pos[2] + g.vel[2] * dt};
        coll::Trace t;
        const float lo[3] = {-2, -2, -2}, hi[3] = {2, 2, 2};
        world.trace(g.pos, to, lo, hi, vmapfmt::MASK_SOLID, &t);
        for (int c = 0; c < 3; ++c) g.pos[c] = g.pos[c] + (to[c] - g.pos[c]) * t.fraction;
        g.angle += g.spin * dt;
        if (t.fraction < 1.f || t.start_solid) g.resting = true;
    }
    for (Piece& p : pieces_) {  // v1.0.1
        if (p.part < 0 || p.rag.asleep) continue;
        ragdoll::Params q = rag_params_;
        q.mask = vmapfmt::MASK_SOLID;
        ragdoll::step(&p.rag, parts_[static_cast<size_t>(p.part)]->m.view, dt, world, q);
        if (p.rag.age > 0.5f && p.rag.b[0].x[2] < -40000.f) p.part = -1;  // out of the world
    }
}

void InfectedCrowd::draw_wounds_and_gibs(const rmath::Mat4& vp, render::CharacterDrawStats* stats) {
    static float tmp[render::kMaxSkinBones * 12];
    static float bones[render::kMaxSkinBones * 12];
    for (const Piece& p : pieces_) {  // v1.0.1
        if (p.part < 0) continue;
        float at[3];
        ragdoll::root_origin(p.rag, at);
        if (!in_view(vp, at, 24.f)) continue;
        const render::CharacterModel& m = parts_[static_cast<size_t>(p.part)]->m;
        ragdoll::bones(p.rag, m.view, bones);
        for (uint32_t b = 0; b < m.view.header->bones.count; ++b) anim::mul34(bones + b * 12, m.view.bones[b].pose_to_bone, tmp + b * 12);
        renderer_.light_at(at);
        renderer_.draw(m, tmp, 0, stats);
    }
    // Gibs: their spawn skin turned about the pivot and moved with it.
    for (int k = 0; k < gib_count_; ++k) {
        const Gib& g = gibs_[k];
        if (g.part < 0 || !in_view(vp, g.pos, 40.f)) continue;
        const render::CharacterModel& m = parts_[static_cast<size_t>(g.part)]->m;
        const float c = cosf(g.angle), s = sinf(g.angle), t = 1.f - c;
        const float* u = g.axis;
        const float R[9] = {t * u[0] * u[0] + c,        t * u[0] * u[1] - s * u[2], t * u[0] * u[2] + s * u[1],
                            t * u[0] * u[1] + s * u[2], t * u[1] * u[1] + c,        t * u[1] * u[2] - s * u[0],
                            t * u[0] * u[2] - s * u[1], t * u[1] * u[2] + s * u[0], t * u[2] * u[2] + c};
        float M[12];
        for (int r = 0; r < 3; ++r) {
            for (int q = 0; q < 3; ++q) M[r * 4 + q] = R[r * 3 + q];
            M[r * 4 + 3] = g.pos[r] - (R[r * 3] * g.pivot[0] + R[r * 3 + 1] * g.pivot[1] + R[r * 3 + 2] * g.pivot[2]);
        }
        for (uint32_t b = 0; b < m.view.header->bones.count; ++b) mul34(M, g.skin + b * 12, tmp + b * 12);
        renderer_.light_at(g.pos);
        renderer_.draw(m, tmp, 0, stats);
    }
    // v0.66.2 [Bin] what the spit is made of: a chunk of a Boomer.
    if (spit_count_ > 0 && blob_part_ == -2) blob_part_ = part("exploded_boomer_steak1");
    for (int k = 0; k < spit_count_ && blob_part_ >= 0; ++k) {
        const spit::Blob& q = spit_[k];
        const render::CharacterModel& m = parts_[static_cast<size_t>(blob_part_)]->m;
        const float p = q.ang[0] * 0.01745329f, y = q.ang[1] * 0.01745329f, sp = sinf(p), cp = cosf(p), sy = sinf(y), cy = cosf(y);
        const float M[12] = {cp * cy, -sy, sp * cy, q.pos[0], cp * sy, cy, sp * sy, q.pos[1], -sp, 0, cp, q.pos[2]};
        for (uint32_t b = 0; b < m.view.header->bones.count && b < render::kMaxSkinBones; ++b)
            mul34(M, m.view.bones[b].pose_to_bone, tmp + b * 12);
        renderer_.light_at(q.pos);
        renderer_.draw(m, tmp, 0, stats);
    }
    draw_rocks(stats);
}

// v0.51 ----------------------------------------------------------------------------------------

void InfectedCrowd::set_difficulty(int d) {
    difficulty_ = d < 0 ? 0 : d > 3 ? 3 : d;
    // [Bin] ZombieTankHealth's factor; the Witch's anger rate halved on Easy.
    static const float tank[4] = {0.75f, 1.f, 2.f, 2.f};
    tuning_.sp.tank_health_scale = tank[difficulty_];
    tuning_.sp.tank_misses = difficulty_ == 0;  // v1.0.6
    tuning_.sp.tongue_aim = difficulty_ == 0 ? 3.f : 1.5f;
    tuning_.sp.witch_easy_factor = difficulty_ == 0 ? 0.5f : 1.f;
    // v0.66.1 [Bin] the Charger's: how soon it goes (0x1043aff0), throwing someone aside, a slam.
    static const float react[4][2] = {{0.2f, 0.66f}, {0.1f, 0.33f}, {0.1f, 0.1f}, {0.1f, 0.1f}};
    static const float aside[4] = {5.f, 10.f, 15.f, 20.f}, slam[4] = {10.f, 10.f, 15.f, 20.f};
    memcpy(tuning_.sp.charge_react, react[difficulty_], sizeof tuning_.sp.charge_react);
    tuning_.sp.charge_damage = aside[difficulty_];
    tuning_.sp.slam_damage = slam[difficulty_];
}

// v1.0.6 [Data] gamemodes.txt: what a mode changes of the infected's numbers, by the names of the game's convars.
void InfectedCrowd::set_numbers(const std::function<float(const char*, float)>& cv, float tank_health) {
    using S = infected::Tuning::Special;
    static const infected::Tuning usual;
    static const struct {
        const char* name;
        float S::*at;
    } kNumbers[] = {{"z_vomit_range", &S::vomit_range},
                    {"boomer_vomit_delay", &S::vomit_delay},
                    {"z_vomit_duration", &S::vomit_duration},
                    {"z_vomit_interval", &S::vomit_interval},
                    {"survivor_it_duration", &S::bile_time},
                    {"z_exploding_splat_radius", &S::splat_radius},
                    {"z_exploding_shove_interval", &S::shove_interval},
                    {"tongue_range", &S::tongue_range},
                    {"tongue_miss_delay", &S::tongue_miss_delay},
                    {"tongue_hit_delay", &S::tongue_hit_delay},
                    {"z_spitter_range", &S::spit_range},
                    {"z_spit_interval", &S::spit_interval},
                    {"z_charge_interval", &S::charge_interval},
                    {"z_tank_throw_force", &S::tank_throw_force},
                    {"z_tank_throw_health", &S::rock_health}};
    S& s = tuning_.sp;
    for (const auto& n : kNumbers) s.*n.at = cv(n.name, usual.sp.*n.at);
    static const char* const kHealths[] = {"",  "z_gas_health", "z_exploding_health", "z_hunter_health", "z_spitter_health", "z_jockey_health", "z_charger_health", "", "z_witch_health"};
    static const char* const kSpeeds[] = {"", "z_gas_speed", "z_exploding_speed", "z_hunter_speed", "z_spitter_speed", "z_jockey_speed", "", "z_tank_speed", "z_witch_speed"};
    static_assert(sizeof kHealths / sizeof kHealths[0] == special::kClassCount && sizeof kSpeeds / sizeof kSpeeds[0] == special::kClassCount, "one for each class");
    for (int k = 1; k < special::kClassCount; ++k) {
        if (*kHealths[k]) s.health[k] = cv(kHealths[k], usual.sp.health[k]);
        if (*kSpeeds[k]) s.speed[k] = cv(kSpeeds[k], usual.sp.speed[k]);
    }
    s.health[static_cast<int>(special::Class::Tank)] = tank_health;
    tuning_.health = cv("z_health", usual.health);
    s.shove_min = static_cast<int>(cv("z_exploding_shove_min", static_cast<float>(usual.sp.shove_min)));
    s.shove_max = static_cast<int>(cv("z_exploding_shove_max", static_cast<float>(usual.sp.shove_max)));
    s.female_boomers = static_cast<int>(cv("z_female_boomer_spawn_chance", static_cast<float>(usual.sp.female_boomers)));
    s.charger_shoved = cv("z_charger_allow_shove", 0.f) != 0.f;
}

uint32_t InfectedCrowd::spawn_witch_at(const float feet[3], float yaw_deg) {
    if (!place_special(special::Class::Witch, feet, yaw_deg)) return 0;
    LOGI("map: Witch at (%.0f %.0f %.0f), health %.0f", feet[0], feet[1], feet[2], agents_[agent_count_ - 1].health);
    return uid_[agent_count_ - 1];
}

int InfectedCrowd::mission_lost() {
    int n = 0;
    bool first_taken = false;
    for (int i = 0; i < agent_count_; ++i)
        if (agents_[i].cls == special::Class::Tank && agents_[i].victory == 1) first_taken = true;
    for (int i = 0; i < agent_count_; ++i) {
        infected::Agent& a = agents_[i];
        if (a.cls != special::Class::Tank || !infected::alive(&a) || !a.on_ground || a.victory) continue;
        a.victory = first_taken ? 2 : 1;
        first_taken = true;
        ++n;
    }
    return n;
}

void InfectedCrowd::clear_victory() {
    for (int i = 0; i < agent_count_; ++i) agents_[i].victory = 0;
}

void InfectedCrowd::startle(uint32_t uid) {
    for (int i = 0; i < agent_count_; ++i)
        if (uid_[i] == uid && infected::alive(&agents_[i])) agents_[i].startled = true;
}

bool InfectedCrowd::startled(uint32_t uid) const {
    for (int i = 0; i < agent_count_; ++i)
        if (uid_[i] == uid) return agents_[i].startled;
    return false;
}

}  // namespace demo
