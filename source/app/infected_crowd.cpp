#include "infected_crowd.h"

#include <math.h>
#include <psp2/io/dirent.h>
#include <psp2/io/stat.h>
#include <stdio.h>
#include <string.h>

#include <algorithm>
#include <string>

#include "../game/navmesh.h"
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

int InfectedCrowd::load_model(const char* name, int slot) {
    if (slot < 0 && model_count_ == kMaxCommonModels) return -1;
    const int mi = slot >= 0 ? slot : model_count_;
    render::CharacterModel& m = models_[mi];
    for (Part* p : parts_) p->rebind[mi].clear();  // v0.50.2: another model in this slot
    if (!m.load(data_dir_, name, filter_)) return -1;
    female_[mi] = strstr(name, "female") != nullptr;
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
    // Task 19b: the ragdoll's joint reference, [SDK] the model's "ragdoll" sequence pose
    // (the bind pose when it has none).
    {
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
        special_model_[k] = load_model(nm, kMaxCommonModels + k - 1);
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
    std::vector<std::pair<float, std::string>> want;
    for (int k : sets) {
        const population::Set& st = population_.set(k);
        for (const population::Entry& e : st.entries) {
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
        LOGI("wounds: %d wound and gib models ready (%u loaded in all)", loaded, static_cast<unsigned>(parts_.size()));
    }
    LOGI("infected: map region \"%s\", %u population set(s), %d model(s) loaded, %d missing (convert with chrconv)", nav.region(),
         static_cast<unsigned>(sets.size()), model_count_, missing);
    // v0.49 (phase 10): a validated CPU3 worker is used only if the posing benchmark measures it
    // faster (bench_pose sets the active count). Run once, at the first map with models.
    if (jobs_.has_system_core() && !benched_ && model_count_ > 0) {
        benched_ = true;
        bench_pose(rigs_[0], models_[0].view, jobs_, scratch_, pose_);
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
        int mi = load_model(want, kMaxCommonModels + k - 1);
        if (mi < 0) {  // back to its own
            snprintf(want, sizeof want, "%s", special::model_name(c));
            mi = load_model(want, kMaxCommonModels + k - 1);
        }
        special_model_[k] = mi;
        snprintf(special_name_[k], sizeof special_name_[k], "%s", mi >= 0 ? want : "");
        LOGI("specials: %s uses %s", kKey[k], mi >= 0 ? special_name_[k] : "nothing");
    }
    release_unused_libs();  // v0.51.2: a replaced variant's libraries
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

bool InfectedCrowd::retire_corpse() {
    int oldest = -1;
    for (int i = 0; i < agent_count_; ++i)
        if (!infected::alive(&agents_[i]) && (oldest < 0 || died_at_[i] < died_at_[oldest])) oldest = i;
    if (oldest < 0) return false;
    remove(oldest);
    return true;
}

bool InfectedCrowd::add_agent(const float spot[3], int set) {
    // [Bin] the ragdoll manager retires the oldest ragdoll when over its count; here the
    // count is our agent slots.
    if (agent_count_ == kMaxAgents && !retire_corpse()) return false;
    const int mi = model_for(set);
    if (mi < 0) return false;
    infected::Agent& a = agents_[agent_count_];
    a = infected::Agent();
    rag_on_[agent_count_] = false;
    const float face = static_cast<float>(anim::next_random(&seed_) % 360);  // facing anywhere: some see the player, some not
    if (!infected::spawn(&a, &rigs_[mi], spot, face, anim::next_random(&seed_), tuning_)) return false;
    a.model = mi;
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
    visible_[agent_count_] = false;
    home_[agent_count_] = -1;
    burn_left_[agent_count_] = biled_left_[agent_count_] = 0;
    lured_[agent_count_] = lure_heard_[agent_count_] = false;
    uid_[agent_count_] = next_uid_++;
    ++agent_count_;
    LOGI("infected spawn: %s V%u B%x at (%.0f %.0f %.0f) %s %s", models_[mi].name, a.variant, a.body, spot[0], spot[1], spot[2],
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
    for (int i = 0; i < agent_count_; ++i)  // v0.50: commons only (the specials have their own limits)
        if (infected::alive(&agents_[i]) && agents_[i].cls == special::Class::None) ++n;
    return n;
}

int InfectedCrowd::living_feet(float* out, int max) const {
    int n = 0;
    for (int i = 0; i < agent_count_ && n < max; ++i)
        if (infected::alive(&agents_[i])) {
            for (int a = 0; a < 3; ++a) out[n * 3 + a] = agents_[i].pos[a];
            ++n;
        }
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

void InfectedCrowd::populate_wanderers(const navm::NavMesh& nav, uint32_t seed) {
    wanderers_.populate(nav, wander::kDensity, seed);
    LOGI("infected: total wandering population = %d wanderers", wanderers_.total());
}

int InfectedCrowd::maintain_wanderers(const coll::World& world, const navm::NavMesh& nav, const float feet[3], float eye_height,
                                      int n, float min_dist, float max_dist, float cleared_flow) {
    if (model_count_ == 0 || !nav.ok() || n <= 0) return 0;
    // v0.62.4 around the survivor team: no nearer than min_dist to any, out of every one's sight.
    float tf[kMaxTeam][3], te[kMaxTeam][3];
    const int tn = team_or(feet, eye_height, tf, te);
    int areas[64];
    const int na = wanderers_.candidates(nav, tf, tn, min_dist, max_dist, cleared_flow, areas, 64);
    int made = 0, traced = 0;
    for (int k = 0; k < na && made < n && traced < 24; ++k) {  // [Ours] at most 24 areas tested per call
        const int ai = areas[k];
        const vnavfmt::VnavArea& a = nav.area(ai);
        const int want = wanderers_.count(ai);
        int placed = 0;
        for (int w = 0; w < want && made < n; ++w) {
            // A random point of the area, out of sight: neither the head nor the knees of a
            // standing infected seen from the eye.
            float c[3] = {0, 0, 0};
            bool ok = false;
            for (int t = 0; t < 3 && !ok; ++t) {
                c[0] = a.x0 + (a.x1 - a.x0) * random01();
                c[1] = a.y0 + (a.y1 - a.y0) * random01();
                c[2] = nav.height(ai, c[0], c[1]);
                bool near = false;
                for (int s = 0; s < tn && !near; ++s) {
                    const float dx = c[0] - tf[s][0], dy = c[1] - tf[s][1], dz = c[2] - tf[s][2];
                    near = dx * dx + dy * dy + dz * dz < min_dist * min_dist;
                }
                if (near) continue;
                ++traced;
                const float head[3] = {c[0], c[1], c[2] + 64.f}, knee[3] = {c[0], c[1], c[2] + 16.f};
                ok = true;
                for (int s = 0; s < tn && ok; ++s) ok = blocked(world, te[s], head) && blocked(world, te[s], knee);
            }
            if (!ok) break;  // in sight now: this area waits
            if (!add_agent(c, set_at(nav, ai, false))) return made;
            home_[agent_count_ - 1] = ai;
            ++placed;
            ++made;
        }
        if (placed) {
            wanderers_.take(ai, placed);
            LOGI("infected: %d wanderer(s) at nav area %d (flow %.0f), %d still to come on the map", placed, ai, nav.flow(ai),
                 wanderers_.left());
        }
    }
    return made;
}

int InfectedCrowd::spawn_mob(const coll::World& world, const navm::NavMesh& nav, const float feet[3], const float (*eyes)[3],
                             int eye_count, int n, bool behind, float min_dist, float max_dist, mobarea::Rule rule) {
    if (model_count_ == 0 || !nav.ok() || n <= 0) return 0;
    struct Ctx {
        InfectedCrowd* self;
        const coll::World* world;
        const navm::NavMesh* nav;
        const float (*eyes)[3];
        int eye_count;
        int set_area = -1, set = 0;
    } ctx{this, &world, &nav, eyes, eye_count};
    mobarea::Host host;
    host.ctx = &ctx;
    host.in_sight = [](void* c, const float p[3]) {
        const Ctx& x = *static_cast<Ctx*>(c);
        for (int e = 0; e < x.eye_count; ++e)
            if (!blocked(*x.world, x.eyes[e], p)) return true;
        return false;
    };
    host.place = [](void* c, const float p[3], int area) {
        Ctx& x = *static_cast<Ctx*>(c);
        if (area != x.set_area) {
            x.set_area = area;
            x.set = x.self->set_at(*x.nav, area, true);
        }
        if (!x.self->add_agent(p, x.set)) return false;
        infected::rush(&x.self->agents_[x.self->agent_count_ - 1], x.self->tuning_);
        return true;
    };
    uint32_t rng = anim::next_random(&seed_) | 1u;
    float tf[kMaxTeam][3], te[kMaxTeam][3];
    const int tn = team_or(feet, 0.f, tf, te);  // v0.62.4 every survivor's own areas
    const int made = mob_areas_.spawn(nav, rule, tf, tn, behind, min_dist, max_dist, n, mob_clock_, &rng, host);
    if (made) {
        LOGI("director: mob of %d in nav areas %d / %d (%s)", made, mob_areas_.chosen(0), mob_areas_.chosen(1),
             rule == mobarea::Rule::Normal ? (behind ? "behind" : "ahead")
             : rule == mobarea::Rule::Any  ? "any area"
                                            : "finale areas");
    }
    return made;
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

int InfectedCrowd::recruit(const float feet[3], int n, float range, int reserve) {
    using S = infected::State;
    auto wanderer = [](const infected::Agent& a) {
        return infected::alive(&a) && a.cls == special::Class::None && (a.state == S::Idle || a.state == S::Wander || a.state == S::Shamble || a.state == S::Sit ||
                                       a.state == S::Lie || a.state == S::Lost);
    };
    if (reserve > 0) {
        int free = -reserve;
        for (int i = 0; i < agent_count_; ++i) free += wanderer(agents_[i]);
        if (n > free) n = free;
    }
    // v0.62.4 the nearest to any survivor of the team.
    float tf[kMaxTeam][3], te[kMaxTeam][3];
    const int tn = team_or(feet, 0.f, tf, te);
    int made = 0;
    while (made < n) {
        int best = -1;
        float best_d = range * range;
        for (int i = 0; i < agent_count_; ++i) {
            const infected::Agent& a = agents_[i];
            if (!wanderer(a)) continue;
            for (int s = 0; s < tn; ++s) {
                const float dx = a.pos[0] - tf[s][0], dy = a.pos[1] - tf[s][1], dz = a.pos[2] - tf[s][2];
                const float d = dx * dx + dy * dy + dz * dz;
                if (d < best_d) { best_d = d; best = i; }
            }
        }
        if (best < 0) break;
        infected::rush(&agents_[best], tuning_);
        if (agents_[best].state != infected::State::Chase) break;  // could not be sent (should not happen)
        ++made;
    }
    return made;
}

void InfectedCrowd::set_team(const float (*feet)[3], const float* eye_height, int n) {
    team_n_ = n < 0 ? 0 : n > kMaxTeam ? kMaxTeam : n;
    for (int s = 0; s < team_n_; ++s) {
        memcpy(team_feet_[s], feet[s], sizeof team_feet_[s]);
        memcpy(team_eye_[s], feet[s], sizeof team_eye_[s]);
        team_eye_[s][2] += eye_height[s];
    }
}

int InfectedCrowd::team_or(const float feet[3], float eye_height, float (*f)[3], float (*e)[3]) const {
    if (team_n_ > 0) {
        memcpy(f, team_feet_, sizeof(float) * 3 * static_cast<size_t>(team_n_));
        memcpy(e, team_eye_, sizeof(float) * 3 * static_cast<size_t>(team_n_));
        return team_n_;
    }
    memcpy(f[0], feet, sizeof(float) * 3);
    memcpy(e[0], feet, sizeof(float) * 3);
    e[0][2] += eye_height;
    return 1;
}

int InfectedCrowd::cull_far(const float feet[3], float dist) {
    // v0.62.4 [Bin] z_discard_range "Discard Zombies farther away than this": from every
    // survivor (the team), not from one.
    float tf[kMaxTeam][3], te[kMaxTeam][3];
    const int tn = team_or(feet, 0.f, tf, te);
    int removed = 0;
    for (int i = agent_count_ - 1; i >= 0; --i) {
        const infected::Agent& a = agents_[i];
        if (visible_[i]) continue;
        bool near = false;
        for (int s = 0; s < tn && !near; ++s) {
            const float dx = a.pos[0] - tf[s][0], dy = a.pos[1] - tf[s][1], dz = a.pos[2] - tf[s][2];
            near = dx * dx + dy * dy + dz * dz < dist * dist;
        }
        if (near) continue;
        using S = infected::State;
        if (home_[i] >= 0 && infected::alive(&a) &&
            (a.state == S::Idle || a.state == S::Wander || a.state == S::Shamble || a.state == S::Sit || a.state == S::Lie))
            wanderers_.give_back(home_[i]);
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
        home_[i] = home_[agent_count_];
        burn_left_[i] = burn_left_[agent_count_];
        biled_left_[i] = biled_left_[agent_count_];
        lured_[i] = lured_[agent_count_];
        lure_heard_[i] = lure_heard_[agent_count_];
        uid_[i] = uid_[agent_count_];
        rag_on_[i] = rag_on_[agent_count_];
        died_at_[i] = died_at_[agent_count_];
        if (rag_on_[i]) rag_[i] = rag_[agent_count_];
    }
}

void InfectedCrowd::clear() {
    agent_count_ = 0;
    snaps_.clear();  // v0.62.5
    gib_count_ = gib_next_ = 0;  // v0.50.2
    // v0.50: nothing holds anyone; no bile, spit or acid left.
    for (int k = 0; k < kSurvivors; ++k) surv_slot_pinned_[k] = 0, surv_bile_[k] = surv_damage_[k] = surv_acid_t_[k] = stagger_t_[k] = 0;
    spit_count_ = acid_count_ = 0;
    vomited_ = special_kill_count_ = 0;
    rock_count_ = 0;  // v0.51
}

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

void InfectedCrowd::think_job(void* self, int i, int) {
    InfectedCrowd* c = static_cast<InfectedCrowd*>(self);
    infected::Agent& a = c->agents_[i];
    const Plan& pl = c->plan_[i];
    const uint64_t tr = plat::now_us();
    if (pl.mode == Plan::RagStep)
        ragdoll::step(&c->rag_[i], c->models_[a.model].view, c->think_dt_, *c->think_world_, c->rag_params_);
    else if (pl.mode == Plan::Think) {
        a.burning = c->burn_left_[i] > 0;  // v0.51.3: on fire, for its behaviour
        infected::update(&a, c->think_dt_, pl.ctx, c->tuning_);
    }
    c->plan_ms_[i] = (plat::now_us() - tr) / 1000.f;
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
    step_gibs(dt, world);  // v0.50.2
    step_rocks(dt, world);  // v0.51
    mob_clock_ += dt;  // v0.59.1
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
    ctx.player_look = have_look_ ? player_look_ : nullptr;
    ctx.player_flashlight = flashlight_;
    ctx.player_fired_ago = fired_ago_;
    ctx.is_door = is_door;  // v0.53.6
    CrowdStats s;
    rag_awake_ = rag_count_ = 0;
    rag_params_.mask = vmapfmt::MASK_SOLID;
    const uint64_t t0 = plat::now_us();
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
        const bool boss = !dead && special::boss(a.cls) && !a.retreating;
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
        if (witch_gone || (!boss && dx * dx + dy * dy > 3000.f * 3000.f) ||  // far behind: despawn
            (!a.on_ground && a.fall_from - a.pos[2] > 2048.f) ||          // fell out of the world
            (dead && dx * dx + dy * dy > discard * discard) ||            // [Bin] z_ragdoll_discard_range
            (rag_on_[i] && rag_[i].b[0].x[2] < a.pos[2] - 4096.f)) {      // ragdoll fell out of the world
            remove(i);
            continue;
        }
        Plan& pl = plan_[i];
        pl = Plan();
        pl.ctx = ctx;
        if (rag_on_[i]) {
            a.dead_for += dt;
            pl.mode = rag_[i].asleep ? Plan::RagAsleep : Plan::RagStep;
            ++i;
            continue;
        }
        pl.mode = Plan::Think;
        pl.dead = dead;
        pl.clip_done = dead && (!a.death_clip || a.anim.finished());
        if (dead && !pl.clip_done) before_[i] = a.anim;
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
        bool target = false;
        if (!dead && biled_left_[i] <= 0 && !special::boss(a.cls)) {  // v0.51: bosses ignore lures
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
        } else if (!dead && a.cls != special::Class::None && a.victim != -2) {
            // v0.50: a special keeps the survivor it went for until its ability ends.
            lured_[i] = false;
            pl.who = a.victim;
            if (!survivor_alive(a.victim + 1)) {
                infected::release(&a, false, tuning_);
                pl.who = -1;
                if (a.cls == special::Class::Witch) {
                    a.retreating = true;  // v0.51: her victim is dead
                    a.victim = -2;
                }
            }
            if (pl.who >= 0) {
                pl.ctx.player = others_[pl.who].feet;
                pl.ctx.player_vel = nullptr;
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
                if (surv_bile_[sl] <= 0 || !survivor_alive(sl)) continue;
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
                pl.ctx.player_vel = nullptr;
                pl.ctx.player_look = nullptr;
                pl.ctx.player_flashlight = false;
                pl.ctx.player_fired_ago = 1e9f;
                pl.ctx.player_eye_height = others_[pl.who].eye_height;
                pl.ctx.player_down = others_[pl.who].down;
            }
        }
        if (a.cls != special::Class::None) {
            const int sl = pl.who + 1;
            pl.ctx.player_pinned = surv_slot_pinned_[sl] != 0 && surv_slot_pinned_[sl] != static_cast<int>(uid_[i]);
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
    // v0.49 hardware fix: handing the pass to the workers costs about 2-3 ms of waiting on the
    // Vita (they share cores 1 and 2 with the audio threads), more than 20 calm infected cost
    // on one core (log56: ai 3.3-4.4 ms with all calm, log51 0.6 ms). So the pass is split
    // only when the last frame's work came to kParallelAboveMs or more. [Ours]
    constexpr float kParallelAboveMs = 2.f;
    if (think_total_ms_ >= kParallelAboveMs)
        jobs_.parallel_for(agent_count_, think_job, this);
    else
        for (int k = 0; k < agent_count_; ++k) think_job(this, k, 0);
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
        // v0.51: the Witch keeps the survivor she went for; the Tank's thrown rock.
        if (a.cls == special::Class::Witch && a.startled && !a.retreating && a.victim == -2 && infected::alive(&a)) a.victim = static_cast<int8_t>(pl.who);
        if ((a.shots & 16) && rock_count_ < 4) {
            Rock& r = rock_[rock_count_++];
            memcpy(r.pos, a.rock_from, 12);
            memcpy(r.vel, a.rock_vel, 12);
            r.age = 0;
            r.spin = 0;
            a.shots &= ~16;
        }
        if (a.door_hits) {  // v0.53.6
            if (door_hit && a.door_model >= 0) door_hit(a.door_model, a.door_hits, a.cls == special::Class::Tank);
            a.door_hits = 0;
        }
        if (pl.lured) {
            // Their swipes land on the lure, not the survivor; on a biled ("IT") common they hurt:
            // [Bin] z_attack_infected_it_damage 10 a hit.
            if (pl.victim >= 0)
                for (; a.hits_on_player > 0; --a.hits_on_player) damage(pl.victim, 10.f, false, a.pos, 0);
            a.hits_on_player = 0;
        } else if (pl.who >= 0) {
            for (; a.hits_on_player > 0; --a.hits_on_player)
                if (other_hit_count_ < 64) {
                    other_hits_[other_hit_count_].who = pl.who;
                    other_hits_[other_hit_count_].cls = special::boss(a.cls) ? a.cls : special::Class::None;
                    memcpy(other_hits_[other_hit_count_++].from, a.pos, 12);
                }
        }
        if (pl.dead) {
            // Task 19b: when the death clip ends the ragdoll takes over ([Data] the clips end
            // mid-fall: the game hands them to the ragdoll).
            if (!died_at_[i]) {
                died_at_[i] = ++deaths_;
                if (deaths_n_ < 32) memcpy(deaths_pos_[deaths_n_++], a.pos, 12);
            }
            if (!a.death_clip || a.anim.finished()) start_ragdoll(i, pl.clip_done ? a.anim : before_[i], dt);
        }
        ++s.by_state[static_cast<int>(a.state)];
        s.events += a.events;
        s.footsteps += a.footsteps;
    }
    specials_step(dt, world);
    infected::separate(agents_, agent_count_, world, tuning_);
    s.behaviour_ms = (plat::now_us() - t0) / 1000.f;
    pose_visible(vp, s);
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
    s.pose_ms = (plat::now_us() - t1) / 1000.f;
    stats_ = s;
}

// ---- v0.61.0 multiplayer ------------------------------------------------------------------

int InfectedCrowd::export_net(NetAgent* out, int max) const {
    int n = 0;
    for (int i = 0; i < agent_count_ && n < max; ++i) {
        const infected::Agent& a = agents_[i];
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
    }
    return n;
}

void InfectedCrowd::net_look(int i, const char** model, uint8_t* cls, uint8_t* variant, uint32_t* body) const {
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
    const int slot = cls == 0 ? -1 : kMaxCommonModels + cls;
    if (slot >= 0) {
        if (models_[slot].name[0] && strcmp(models_[slot].name, model) == 0) mi = slot;
    } else {
        for (int k = 0; k < model_count_; ++k)
            if (strcmp(models_[k].name, model) == 0) mi = k;
    }
    if (mi < 0) mi = load_model(model, slot);
    if (mi < 0) return false;
    for (PuppetSpawn& p : puppet_looks_)
        if (p.uid == uid) {
            p = {uid, mi, cls, variant, body};
            return true;
        }
    if (puppet_looks_.size() >= 256) puppet_looks_.erase(puppet_looks_.begin());  // [Ours] bounded
    puppet_looks_.push_back({uid, mi, cls, variant, body});
    return true;
}

void InfectedCrowd::puppet_apply(const NetAgent* in, int n) {
    // Gone from the host's list: gone here.
    for (int i = 0; i < agent_count_;) {
        bool kept = false;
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
            if (!look || agent_count_ == kMaxAgents) continue;
            i = agent_count_;
            infected::Agent& a = agents_[i];
            a = infected::Agent();
            if (!infected::spawn(&a, &rigs_[look->model], na.pos, na.yaw, na.uid | 1u, tuning_)) continue;
            a.model = look->model;
            a.cls = static_cast<special::Class>(look->cls);
            a.variant = look->variant;
            a.body = look->body;
            rag_on_[i] = false;
            visible_[i] = false;
            home_[i] = -1;
            burn_left_[i] = biled_left_[i] = 0;
            lured_[i] = lure_heard_[i] = false;
            died_at_[i] = 0;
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
        if (na.dead && infected::alive(&a)) {
            a.state = infected::State::Dead;
            a.death_clip = true;  // the host's death clip plays, then the ragdoll ([Data] as on the host)
        }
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

void InfectedCrowd::update_puppets(float dt, const coll::World& world, const rmath::Mat4* vp) {
    // v0.62.5 the snapshots whose time has come, in order; then every puppet in its place.
    for (int k = 0; k < snaps_.size(); ++k) {
        PuppetSnap& sn = snaps_.at(k);
        if (sn.t > puppet_show_) break;
        if (!sn.applied) {
            puppet_apply(sn.a, sn.n);
            sn.applied = true;
        }
    }
    puppet_place();
    step_gibs(dt, world);
    CrowdStats s;
    rag_awake_ = rag_count_ = 0;
    rag_params_.mask = vmapfmt::MASK_SOLID;
    for (int i = 0; i < agent_count_; ++i) {
        infected::Agent& a = agents_[i];
        if (rag_on_[i]) {
            ragdoll::step(&rag_[i], models_[a.model].view, dt, world, rag_params_);
            ++rag_count_;
            continue;
        }
        const anim::Animator before = a.anim;
        a.anim.advance(dt, nullptr);
        if (!infected::alive(&a) && (!a.death_clip || a.anim.finished())) start_ragdoll(i, before, dt);
        ++s.by_state[static_cast<int>(a.state)];
    }
    s.agents = agent_count_;
    s.ragdolls = rag_count_;
    pose_visible(vp, s);
}

bool InfectedCrowd::damage_uid(uint32_t uid, float amount, bool headshot, const float from[3], int group) {
    for (int i = 0; i < agent_count_; ++i)
        if (uid_[i] == uid) return infected::alive(&agents_[i]) && damage(i, amount, headshot, from, group, false);
    return false;
}

void InfectedCrowd::draw(const rmath::Mat4& vp, const float fog[3], const float fog_color[3], render::CharacterDrawStats* stats) {
    if (agent_count_ == 0 && gib_count_ == 0) return;
    renderer_.begin(vp, fog, fog_color);
    for (int i = 0; i < agent_count_; ++i)
        if (visible_[i]) {
            // v0.50 [Ours] lit at the middle of the body (half the 72-unit hull up).
            const float c[3] = {agents_[i].pos[0], agents_[i].pos[1], agents_[i].pos[2] + 36.f};
            renderer_.light_at(c);
            const infected::Agent& ag = agents_[i];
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
            renderer_.draw(models_[ag.model], skin_[i], ag.variant, stats, ag.body);
        }
    draw_wounds_and_gibs(stats);
    renderer_.end();
}

int InfectedCrowd::take_hits(float (*from)[3], int max, special::Class* cls) {
    int n = 0;
    for (int i = 0; i < agent_count_; ++i) {
        infected::Agent& a = agents_[i];
        for (; a.hits_on_player > 0; --a.hits_on_player)
            if (n < max) {
                if (cls) cls[n] = special::boss(a.cls) ? a.cls : special::Class::None;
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

int InfectedCrowd::trace(const float a[3], const float b[3], float* frac, int* group, const int* skip, int nskip, int* hitbox) const {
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

bool InfectedCrowd::damage(int i, float amount, bool headshot, const float from[3], int group, bool short_pain) {
    if (i < 0 || i >= agent_count_) return false;
    if (puppet_) {  // v0.61.0 a client: the host does the damage
        if (net_damage && infected::alive(&agents_[i]) && amount > 0) net_damage(uid_[i], amount, headshot, from, group);
        return false;
    }
    const bool attacking = agents_[i].state == infected::State::Attack && !plan_[i].lured;
    const int victim = plan_[i].who;  // the survivor it goes for (-1 the player)
    const float health_before = agents_[i].health;
    const bool died = infected::damage(&agents_[i], amount, headshot, from, tuning_, group, short_pain);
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
        rag_on_[i] = false;
        const infected::Agent& a = agents_[i];
        if (a.cls != special::Class::None && special_kill_count_ < 16) special_kills_[special_kill_count_++] = {a.cls, attacker_};
        // v0.50 [Bin] a Boomer bursts: survivors within z_exploding_splat_radius are covered.
        if (a.cls == special::Class::Boomer) {
            const float mid[3] = {a.pos[0], a.pos[1], a.pos[2] + 36.f};
            add_fx("boomer_explode", mid, a.yaw_deg);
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
                if (surv_bile_[sl] <= 0) ++vomited_;
                surv_bile_[sl] = tuning_.sp.bile_time;
                // [Bin] z_exploding_inner_radius 130: the ones that close are staggered; [Ours]
                // a push of 175 units/s fading over 1 s.
                if (dx * dx + dy * dy + dz * dz < 130.f * 130.f) stagger(sl, a.pos, 175.f, 1.f);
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

int InfectedCrowd::shove(const float eye[3], const float fwd[3], float range, float cone_cos) {
    int n = 0;
    if (puppet_ && net_shove) net_shove(eye, fwd);  // v0.61.0 the host shoves; counted here for the sound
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
        if (!puppet_) infected::shove(&ag, eye, tuning_);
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
        float amount = damage_amount;
        if (amount < 0) {
            // v0.50 [Bin] CTerrorMeleeWeapon's damage by victim: a common infected 175; a Smoker,
            // Boomer, Hunter, Spitter or Jockey its health left (one hit kills); a Charger 0.65 of
            // its max health (two hits); [Witch 0.25, Tank 0.05 of theirs: not in yet].
            amount = 175.f;
            if (ag.cls == special::Class::Charger) amount = tuning_.sp.health[static_cast<int>(ag.cls)] * 0.65f;
            else if (ag.cls != special::Class::None) amount = ag.health > 0 ? ag.health : 1.f;
        }
        if (damage(i, amount, false, eye, 0)) ++killed;
    }
    if (hit_count) *hit_count = hits;
    return killed;
}

void InfectedCrowd::set_others(const Other* o, int n, bool player_dead) {
    player_dead_ = player_dead;
    other_count_ = n < 0 ? 0 : n > kMaxOthers ? kMaxOthers : n;
    for (int k = 0; k < other_count_; ++k) others_[k] = o[k];
}

int InfectedCrowd::take_other_hits(int k, float (*from)[3], int max, special::Class* cls) {
    int n = 0;
    for (int h = 0; h < other_hit_count_;) {
        if (other_hits_[h].who != k) {
            ++h;
            continue;
        }
        if (n < max) {
            if (cls) cls[n] = other_hits_[h].cls;
            memcpy(from[n++], other_hits_[h].from, 12);
        }
        other_hits_[h] = other_hits_[--other_hit_count_];
    }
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
        const infected::Agent& a = agents_[i];
        if (!infected::alive(&a) || lure_heard_[i]) continue;
        const float d[3] = {a.pos[0] - pos[0], a.pos[1] - pos[1], a.pos[2] - pos[2]};
        if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] > range * range) continue;
        lure_heard_[i] = true;
        ++n;
    }
    return n;
}

int InfectedCrowd::alert_within(const float src[3], float range) {
    int n = 0;
    for (int i = 0; i < agent_count_; ++i) {
        infected::Agent& a = agents_[i];
        if (!infected::alive(&a) || !infected::is_calm(a.state)) continue;
        const float d[3] = {a.pos[0] - src[0], a.pos[1] - src[1], a.pos[2] - src[2]};
        if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] > range * range) continue;
        infected::rush(&a, tuning_);
        ++n;
    }
    return n;
}

int InfectedCrowd::bile(const float pos[3], float radius, float seconds, float range) {
    int n = 0;
    if (puppet_) return 0;  // v0.62.0 a client: the host does it to its infected
    bile_range_ = range;
    for (int i = 0; i < agent_count_; ++i) {
        const infected::Agent& a = agents_[i];
        if (!infected::alive(&a)) continue;
        const float d[3] = {a.pos[0] - pos[0], a.pos[1] - pos[1], a.pos[2] + 36.f - pos[2]};
        if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] > radius * radius) continue;
        biled_left_[i] = seconds;
        ++n;
    }
    return n;
}

int InfectedCrowd::ignite(const float pos[3], float radius, float seconds) {
    int n = 0;
    if (puppet_) return 0;  // v0.62.0 a client: the host does it to its infected
    for (int i = 0; i < agent_count_; ++i) {
        infected::Agent& a = agents_[i];
        if (!infected::alive(&a) || burn_left_[i] > 0) continue;
        const float dx = a.pos[0] - pos[0], dy = a.pos[1] - pos[1], dz = a.pos[2] - pos[2];
        if (dx * dx + dy * dy > radius * radius || dz > 48.f || dz < -48.f) continue;
        burn_left_[i] = seconds;
        // v0.51.3 [Bin] WitchBurn: set alight by a survivor, she goes straight for them
        // ("Attacking person who caught me on fire"; only with no living igniter does she run
        // in circles at ACT_TERROR_RUN_ON_FIRE, turning 40 degrees a second either way, which
        // cannot happen here: every fire is a survivor's).
        if (a.cls == special::Class::Witch) a.startled = true;
        ++n;
    }
    ignited_ += n;
    return n;
}

int InfectedCrowd::explode(const float pos[3], float kill_radius, float shove_radius, float amount, float tank_scale) {
    int killed = 0;
    if (puppet_) return 0;  // v0.62.0 a client: the host does it to its infected
    for (int i = 0; i < agent_count_; ++i) {
        infected::Agent& a = agents_[i];
        if (!infected::alive(&a)) continue;
        const float d[3] = {a.pos[0] - pos[0], a.pos[1] - pos[1], a.pos[2] + 36.f - pos[2]};
        const float d2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
        if (d2 <= kill_radius * kill_radius) {
            float hurt = 10000.f;
            if (amount >= 0) hurt = amount * (1.f - sqrtf(d2) / kill_radius) * (a.cls == special::Class::Tank ? tank_scale : 1.f);
            if (hurt > 0 && damage(i, hurt, false, pos, 0, false)) {
                ++killed;
                blast_wound(i, pos);  // v0.50.2
            } else if (amount >= 0 && infected::alive(&a)) {
                infected::shove(&a, pos, tuning_);
            }
        } else if (d2 <= shove_radius * shove_radius) {
            infected::shove(&a, pos, tuning_);
        }
    }
    return killed;
}

int InfectedCrowd::burning(float (*out)[3], int max, uint32_t* ids) const {
    int n = 0;
    for (int i = 0; i < agent_count_ && n < max; ++i)
        if (burn_left_[i] > 0 && infected::alive(&agents_[i])) {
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

bool InfectedCrowd::spawn_special(special::Class c, const coll::World& world, const navm::NavMesh& nav, const float feet[3],
                                  float eye_height, float min_dist, float max_dist) {
    const int mi = special_model_[static_cast<int>(c)];
    if (mi < 0 || !nav.ok()) return false;
    if (agent_count_ == kMaxAgents && !retire_corpse()) return false;
    // v0.62.4 around the survivor team (the game's spawn areas are collected around the
    // survivors): tries from each survivor in turn; no nearer than min_dist to any of them, within
    // max_dist of one, and out of every one's sight.
    float tf[kMaxTeam][3], te[kMaxTeam][3];
    const int tn = team_or(feet, eye_height, tf, te);
    int starts[kMaxTeam];
    int ns = 0;
    for (int s = 0; s < tn; ++s) {
        const int a = nav.find_area(tf[s]);
        if (a >= 0) starts[ns++] = a;
    }
    if (ns == 0) return false;
    uint32_t rng = anim::next_random(&seed_) | 1u;
    // [Ours] like a mob's place (out of sight, not in a start or checkpoint area), the nearest
    // (to the nearest survivor) of a few tries so it finds the survivors soon.
    int best = -1;
    float best_d = 1e30f, best_c[3] = {0, 0, 0};
    const int tries_n = 24 > 8 * ns ? 24 : 8 * ns;
    for (int tries = 0; tries < tries_n; ++tries) {
        const int from = starts[tries % ns];
        const int ai = nav.random_reachable(from, max_dist * 1.5f, &rng);
        if (ai < 0) continue;
        bool own = false;
        for (int s = 0; s < ns; ++s) own = own || ai == starts[s];
        if (own) continue;
        if (nav.spawn_attr(ai) & (navm::kNavPlayerStart | navm::kNavCheckpoint)) continue;
        const vnavfmt::VnavArea& ar = nav.area(ai);
        float cc[3] = {ar.x0 + (ar.x1 - ar.x0) * random01(), ar.y0 + (ar.y1 - ar.y0) * random01(), 0};
        cc[2] = nav.height(ai, cc[0], cc[1]);
        float d = 1e30f;
        for (int s = 0; s < tn; ++s) {
            const float dx = cc[0] - tf[s][0], dy = cc[1] - tf[s][1], dz = cc[2] - tf[s][2];
            const float ds = sqrtf(dx * dx + dy * dy + dz * dz);
            d = ds < d ? ds : d;
        }
        if (d < min_dist || d > max_dist || d >= best_d) continue;
        const float head[3] = {cc[0], cc[1], cc[2] + 64.f}, knee[3] = {cc[0], cc[1], cc[2] + 16.f};
        bool hidden = true;
        for (int s = 0; s < tn && hidden; ++s) hidden = blocked(world, te[s], head) && blocked(world, te[s], knee);
        if (!hidden) continue;
        best = ai;
        best_d = d;
        memcpy(best_c, cc, 12);
    }
    if (best < 0) return false;
    infected::Agent& a = agents_[agent_count_];
    a = infected::Agent();
    rag_on_[agent_count_] = false;
    if (!infected::spawn(&a, &rigs_[mi], best_c, random01() * 360.f, anim::next_random(&seed_), tuning_)) return false;
    a.model = mi;
    a.variant = 0;
    infected::make_special(&a, c, tuning_);
    if (c == special::Class::Witch) {
        a.wander = witch_wander_;
        a.wander_in = random01();  // [Bin] her first area 0-1 s in
    }
    visible_[agent_count_] = false;
    home_[agent_count_] = -1;
    burn_left_[agent_count_] = biled_left_[agent_count_] = 0;
    lured_[agent_count_] = lure_heard_[agent_count_] = false;
    uid_[agent_count_] = next_uid_++;
    ++agent_count_;
    LOGI("director: %s at nav area %d, %.0f units from the nearest of %d survivor(s)", special::model_name(c), best, best_d, tn);
    return true;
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
            p.speed = 210.f * tuning_.sp.ride_speed;  // [Bin] survivor_speed x z_jockey_min_mounted_speed
        } else if (a.pin == infected::Pin::Carry || a.pin == infected::Pin::Pound) {
            // [Ours] carried in front of the Charger's chest; pounded on the ground in front.
            const float yr = a.yaw_deg * 3.14159265f / 180.f;
            p.at[0] = a.pos[0] + cosf(yr) * 40.f;
            p.at[1] = a.pos[1] + sinf(yr) * 40.f;
            p.at[2] = a.pos[2];
        }
        *out = p;
        return true;
    }
    return false;
}

int InfectedCrowd::tongues(float (*from)[3], float (*to)[3], int max) const {
    int n = 0;
    for (int i = 0; i < agent_count_ && n < max; ++i) {
        const infected::Agent& a = agents_[i];
        if (a.cls != special::Class::Smoker || a.state != infected::State::Ability || a.victim == -2) continue;
        if (a.phase != infected::Phase::Fly && a.phase != infected::Phase::Pin) continue;
        float f[3];
        survivor_feet(a.victim + 1, f);
        const float yr = a.yaw_deg * 3.14159265f / 180.f;
        from[n][0] = a.pos[0] + cosf(yr) * 8.f;
        from[n][1] = a.pos[1] + sinf(yr) * 8.f;
        from[n][2] = a.pos[2] + 62.f;
        float tip[3] = {f[0], f[1], f[2] + 40.f};
        if (a.phase == infected::Phase::Fly) {  // the tongue on its way out
            const float d[3] = {tip[0] - from[n][0], tip[1] - from[n][1], tip[2] - from[n][2]};
            const float len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            const float k = len > 1.f ? fminf(1.f, a.phase_t * tuning_.sp.tongue_speed / len) : 1.f;
            for (int c = 0; c < 3; ++c) tip[c] = from[n][c] + d[c] * k;
        }
        memcpy(to[n], tip, 12);
        ++n;
    }
    return n;
}

int InfectedCrowd::spit_blobs(float (*out)[3], int max) const {
    int n = 0;
    for (int k = 0; k < spit_count_ && n < max; ++k) memcpy(out[n++], spit_[k].pos, 12);
    return n;
}

int InfectedCrowd::spit_ids(uint32_t* out, int max) const {
    int n = 0;
    for (int k = 0; k < spit_count_ && n < max; ++k) out[n++] = spit_[k].id;
    return n;
}

int InfectedCrowd::take_fx(FxEvent* out, int max) {
    const int n = fx_count_ < max ? fx_count_ : max;
    for (int k = 0; k < n; ++k) out[k] = fx_[k];
    fx_count_ = 0;
    return n;
}

int InfectedCrowd::acid_pools(float (*out)[3], int max, uint32_t* ids) const {
    int n = 0;
    for (int k = 0; k < acid_count_ && n < max; ++k) {
        if (ids) ids[n] = acid_[k].id;
        memcpy(out[n++], acid_[k].pos, 12);
    }
    return n;
}

namespace {
// [Ours] acid: a pool this wide lasts this long; standing in it hurts more the longer one stays.
constexpr float kAcidRadius = 100.f, kAcidLife = 7.f;
float acid_dps(float t_in) { return t_in < 1.5f ? 2.f + 4.f * t_in : 8.f; }
}  // namespace

void InfectedCrowd::stagger(int sl, const float from[3], float speed, float len) {
    float f[3];
    survivor_feet(sl, f);
    float dx = f[0] - from[0], dy = f[1] - from[1];
    const float d = sqrtf(dx * dx + dy * dy);
    if (d < 1.f) dx = 1.f, dy = 0.f;
    else dx /= d, dy /= d;
    stagger_vel_[sl][0] = dx * speed;
    stagger_vel_[sl][1] = dy * speed;
    stagger_t_[sl] = stagger_len_[sl] = len;
}

void InfectedCrowd::specials_step(float dt, const coll::World& world) {
    const infected::Tuning::Special& sp = tuning_.sp;
    for (int sl = 0; sl < kSurvivors; ++sl) {
        if (surv_bile_[sl] > 0) surv_bile_[sl] -= dt;
        if (stagger_t_[sl] > 0) stagger_t_[sl] -= dt;
    }
    int pinned[kSurvivors] = {};
    for (int i = 0; i < agent_count_; ++i) {
        infected::Agent& a = agents_[i];
        if (a.cls == special::Class::None || !infected::alive(&a)) continue;
        const Plan& pl = plan_[i];
        if (a.state != infected::State::Ability) {
            a.victim = -2;
            continue;
        }
        if (a.victim == -2) a.victim = static_cast<int8_t>(pl.who);  // locked on for the ability
        const int sl = a.victim + 1;
        if (sl < 0 || sl >= kSurvivors) continue;
        if (a.pin != infected::Pin::None) {
            if (pinned[sl] && pinned[sl] != static_cast<int>(uid_[i])) {
                infected::release(&a, false, tuning_);  // [Ours] someone got there first
                continue;
            }
            pinned[sl] = static_cast<int>(uid_[i]);
            surv_damage_[sl] += a.pin_damage;
        }
        float vf[3];
        survivor_feet(sl, vf);
        if (a.shots & 1) {  // spit: [Bin] z_spit_velocity, lofted to land at the survivor's feet
            if (spit_count_ < 8) {
                Spit& s = spit_[spit_count_++];
                s.pos[0] = a.pos[0];
                s.pos[1] = a.pos[1];
                s.pos[2] = a.pos[2] + 60.f;
                const float dx = a.aim[0] - s.pos[0], dy = a.aim[1] - s.pos[1], dz = a.aim[2] - s.pos[2];
                const float d = sqrtf(dx * dx + dy * dy);
                const float time = d > 1.f ? d / sp.spit_velocity : 0.1f;
                s.vel[0] = d > 1.f ? dx / d * sp.spit_velocity : 0.f;
                s.vel[1] = d > 1.f ? dy / d * sp.spit_velocity : 0.f;
                s.vel[2] = (dz + 0.5f * sp.gravity * time * time) / time;
                s.age = 0;
                s.id = next_acid_++;
            }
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
                if (fabsf(yaw) > sp.vomit_yaw + slack || fabsf(pitch) > sp.vomit_pitch + slack) continue;
                if (blocked(world, eye, c)) continue;
                if (surv_bile_[o] <= 0) ++vomited_;
                surv_bile_[o] = sp.bile_time;
            }
        }
        if (a.shots & 4) {  // the Charger grabbed someone: [Bin] the others within z_charge_impact_radius are hit
            for (int o = 0; o < kSurvivors; ++o) {
                if (o == sl || !survivor_alive(o)) continue;
                float f[3];
                survivor_feet(o, f);
                const float dx = f[0] - a.pos[0], dy = f[1] - a.pos[1], dz = f[2] - a.pos[2];
                if (dx * dx + dy * dy + dz * dz < sp.charge_impact_radius * sp.charge_impact_radius) {
                    surv_damage_[o] += sp.charge_impact_damage;
                    // [Bin] z_charge_min_force 550 knocks them aside; [Ours] as a push of that
                    // speed fading over 1.5 s, no control meanwhile (the game throws them to the
                    // ground and they get up).
                    stagger(o, a.pos, 550.f, 1.5f);
                }
            }
        }
    }
    for (int sl = 0; sl < kSurvivors; ++sl) surv_slot_pinned_[sl] = pinned[sl];
    // Spit in flight, then the acid it leaves.
    for (int k = 0; k < spit_count_;) {
        Spit& s = spit_[k];
        s.age += dt;
        s.vel[2] -= sp.gravity * dt;
        const float to[3] = {s.pos[0] + s.vel[0] * dt, s.pos[1] + s.vel[1] * dt, s.pos[2] + s.vel[2] * dt};
        coll::Trace tr;
        const float zero[3] = {0, 0, 0};
        world.trace(s.pos, to, zero, zero, vmapfmt::MASK_SOLID, &tr);
        if (tr.start_solid || tr.fraction < 1.f || s.age > 4.f) {
            float at[3];
            memcpy(at, tr.start_solid ? s.pos : tr.end, 12);
            const float down[3] = {at[0], at[1], at[2] - 256.f};
            coll::Trace g;
            world.trace(at, down, zero, zero, vmapfmt::MASK_SOLID, &g);
            if (!g.start_solid && g.fraction < 1.f) memcpy(at, g.end, 12);
            if (acid_count_ == 8) acid_[0] = acid_[--acid_count_];
            Acid& p = acid_[acid_count_++];
            memcpy(p.pos, at, 12);
            p.age = 0;
            p.id = next_acid_++;
            add_fx("spitter_projectile_explode", at, 0);
            spit_[k] = spit_[--spit_count_];
            continue;
        }
        memcpy(s.pos, to, 12);
        ++k;
    }
    bool in_acid[kSurvivors] = {};
    for (int k = 0; k < acid_count_;) {
        Acid& p = acid_[k];
        if ((p.age += dt) > kAcidLife) {
            acid_[k] = acid_[--acid_count_];
            continue;
        }
        for (int sl = 0; sl < kSurvivors; ++sl) {
            if (!survivor_alive(sl)) continue;
            float f[3];
            survivor_feet(sl, f);
            const float dx = f[0] - p.pos[0], dy = f[1] - p.pos[1];
            if (dx * dx + dy * dy < kAcidRadius * kAcidRadius && fabsf(f[2] - p.pos[2]) < 48.f) in_acid[sl] = true;
        }
        ++k;
    }
    for (int sl = 0; sl < kSurvivors; ++sl) {
        if (!in_acid[sl]) {
            surv_acid_t_[sl] = 0;
            continue;
        }
        surv_acid_t_[sl] += dt;
        surv_damage_[sl] += acid_dps(surv_acid_t_[sl]) * dt;
    }
}

// ---- v0.50.2 wounds and gibs ------------------------------------------------------------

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

void InfectedCrowd::bullet_wound(int i, int hitbox, const float at[3], const float dir[3], bool wound_ammo, bool sniper, bool died) {
    if (i < 0 || i >= agent_count_ || hitbox < 0) return;
    infected::Agent& a = agents_[i];
    const int list = cut_list_[a.model];
    if (list < 0 || a.cls != special::Class::None) return;
    // [Bin] only ammo with the wound flag ([Bin] z_head_damage_causes_wounds 0: no exception).
    if (!wound_ammo) return;
    int hb = hitbox;
    if (sniper && (hb == 15 || hb == 16)) hb = 14;  // [Bin] the whole head
    cutout::Wounds w;
    w.w[0] = a.wound[0];
    w.w[1] = a.wound[1];
    const int added = cutout::gunshot(cut_lists_[list], &w, hb, died, &cut_rng_);
    a.wound[0] = w.w[0];
    a.wound[1] = w.w[1];
    if (added >= 0) apply_wound(i, added, at, dir);
}

void InfectedCrowd::blast_wound(int i, const float from[3]) {
    if (i < 0 || i >= agent_count_) return;
    infected::Agent& a = agents_[i];
    const int list = cut_list_[a.model];
    if (list < 0 || a.cls != special::Class::None) return;
    cutout::Wounds w;
    w.w[0] = a.wound[0];
    w.w[1] = a.wound[1];
    const int added = cutout::by_type(cut_lists_[list], &w, cutout::kExplosion, -1, &cut_rng_);
    a.wound[0] = w.w[0];
    a.wound[1] = w.w[1];
    if (added < 0) return;
    const float mid[3] = {a.pos[0], a.pos[1], a.pos[2] + 36.f};
    float dir[3] = {mid[0] - from[0], mid[1] - from[1], mid[2] - from[2] + 20.f};
    const float l = sqrtf(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
    for (float& c : dir) c = l > 1e-3f ? c / l : 0.f;
    apply_wound(i, added, mid, dir);
}

void InfectedCrowd::apply_wound(int i, int w, const float at[3], const float dir[3]) {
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
    for (int k = 0; k < 3; ++k) g.vel[k] = (dir[k] + 0.1f * (rnd() * 2.f - 1.f)) * speed;
    float ax[3] = {rnd() - 0.5f, rnd() - 0.5f, rnd() - 0.5f};
    const float al = sqrtf(ax[0] * ax[0] + ax[1] * ax[1] + ax[2] * ax[2]);
    for (int k = 0; k < 3; ++k) g.axis[k] = al > 1e-3f ? ax[k] / al : (k == 2 ? 1.f : 0.f);
    g.angle = 0;
    g.spin = 150.f * rnd() * 3.14159265f / 180.f;
    g.resting = false;
}

void InfectedCrowd::step_gibs(float dt, const coll::World& world) {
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
}

void InfectedCrowd::draw_wounds_and_gibs(render::CharacterDrawStats* stats) {
    static float tmp[render::kMaxSkinBones * 12];
    // Gibs: their spawn skin turned about the pivot and moved with it.
    for (int k = 0; k < gib_count_; ++k) {
        const Gib& g = gibs_[k];
        if (g.part < 0) continue;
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
    // v0.51 the Tank's rocks, tumbling.
    if (rock_count_ > 0 && rock_part_ == -2) rock_part_ = part("concrete_chunk01a");
    for (int k = 0; k < rock_count_ && rock_part_ >= 0; ++k) {
        const Rock& r = rock_[k];
        const render::CharacterModel& m = parts_[static_cast<size_t>(rock_part_)]->m;
        const float c = cosf(r.spin), s = sinf(r.spin);
        const float M[12] = {c, 0, s, r.pos[0], 0, 1, 0, r.pos[1], -s, 0, c, r.pos[2]};
        for (uint32_t b = 0; b < m.view.header->bones.count && b < render::kMaxSkinBones; ++b)
            mul34(M, m.view.bones[b].pose_to_bone, tmp + b * 12);
        renderer_.light_at(r.pos);
        renderer_.draw(m, tmp, 0, stats);
    }
}


// v0.51 ----------------------------------------------------------------------------------------

void InfectedCrowd::set_difficulty(int d) {
    difficulty_ = d < 0 ? 0 : d > 3 ? 3 : d;
    // [Bin] ZombieTankHealth's factor; the Witch's anger rate halved on Easy.
    static const float tank[4] = {0.75f, 1.f, 2.f, 2.f};
    tuning_.sp.tank_health_scale = tank[difficulty_];
    tuning_.sp.witch_easy_factor = difficulty_ == 0 ? 0.5f : 1.f;
}

bool InfectedCrowd::spawn_boss(special::Class c, const coll::World& world, const navm::NavMesh& nav, float flow) {
    const int mi = special_model_[static_cast<int>(c)];
    if (mi < 0 || !nav.ok()) return false;
    if (agent_count_ == kMaxAgents && !retire_corpse()) return false;
    // [Bin] the area at that flow, then the areas within 120 units of it: the first that no
    // survivor sees (its centre 10 units up) takes the boss. [Ours] "at that flow": the area
    // whose flow is nearest it, outside start and checkpoint areas.
    const uint32_t n = nav.area_count();
    int at = -1;
    float best = 1e30f;
    for (uint32_t k = 0; k < n; ++k) {
        const float f = nav.flow(static_cast<int>(k));
        if (f < 0 || (nav.spawn_attr(static_cast<int>(k)) & (navm::kNavPlayerStart | navm::kNavCheckpoint))) continue;
        if (fabsf(f - flow) < best) {
            best = fabsf(f - flow);
            at = static_cast<int>(k);
        }
    }
    if (at < 0) return false;
    auto centre = [&](int k, float out[3]) {
        const vnavfmt::VnavArea& ar = nav.area(k);
        out[0] = (ar.x0 + ar.x1) * 0.5f;
        out[1] = (ar.y0 + ar.y1) * 0.5f;
        out[2] = nav.height(k, out[0], out[1]);
    };
    float c0[3];
    centre(at, c0);
    float eyes[kSurvivors][3];
    int ne = 0;
    for (int sl = 0; sl < kSurvivors; ++sl) {
        if (!survivor_alive(sl)) continue;
        survivor_feet(sl, eyes[ne]);
        eyes[ne++][2] += 64.f;
    }
    int pick = -1;
    float spot[3] = {0, 0, 0};
    for (uint32_t k = 0; k < n && pick < 0; ++k) {
        const int ai = static_cast<int>(k);
        if (nav.flow(ai) < 0 || (nav.spawn_attr(ai) & (navm::kNavPlayerStart | navm::kNavCheckpoint))) continue;
        float cc[3];
        centre(ai, cc);
        const float dx = cc[0] - c0[0], dy = cc[1] - c0[1], dz = cc[2] - c0[2];
        if (ai != at && dx * dx + dy * dy + dz * dz > 120.f * 120.f) continue;
        const float up[3] = {cc[0], cc[1], cc[2] + 10.f};
        bool seen = false;
        for (int e = 0; e < ne && !seen; ++e) seen = !blocked(world, eyes[e], up);
        if (seen) continue;
        pick = ai;
        memcpy(spot, cc, 12);
    }
    if (pick < 0) return false;
    infected::Agent& a = agents_[agent_count_];
    a = infected::Agent();
    rag_on_[agent_count_] = false;
    if (!infected::spawn(&a, &rigs_[mi], spot, random01() * 360.f, anim::next_random(&seed_), tuning_)) return false;  // [Bin] yaw 0..360
    a.model = mi;
    a.variant = 0;
    infected::make_special(&a, c, tuning_);
    if (c == special::Class::Witch) {
        a.wander = witch_wander_;
        a.wander_in = random01();  // [Bin] her first area 0-1 s in
    }
    visible_[agent_count_] = false;
    home_[agent_count_] = -1;
    burn_left_[agent_count_] = biled_left_[agent_count_] = 0;
    lured_[agent_count_] = lure_heard_[agent_count_] = false;
    uid_[agent_count_] = next_uid_++;
    ++agent_count_;
    LOGI("director: %s at nav area %d (flow %.0f, asked %.0f), health %.0f", c == special::Class::Tank ? "Tank" : "Witch", pick,
         nav.flow(pick), flow, a.health);
    return true;
}

uint32_t InfectedCrowd::spawn_witch_at(const float feet[3], float yaw_deg) {
    const int mi = special_model_[static_cast<int>(special::Class::Witch)];
    if (mi < 0) return 0;
    if (agent_count_ == kMaxAgents && !retire_corpse()) return 0;
    infected::Agent& a = agents_[agent_count_];
    a = infected::Agent();
    rag_on_[agent_count_] = false;
    if (!infected::spawn(&a, &rigs_[mi], feet, yaw_deg, anim::next_random(&seed_), tuning_)) return 0;
    a.model = mi;
    a.variant = 0;
    infected::make_special(&a, special::Class::Witch, tuning_);
    a.wander = witch_wander_;
    a.wander_in = random01();  // [Bin] her first area 0-1 s in
    visible_[agent_count_] = false;
    home_[agent_count_] = -1;
    burn_left_[agent_count_] = biled_left_[agent_count_] = 0;
    lured_[agent_count_] = lure_heard_[agent_count_] = false;
    const uint32_t id = next_uid_++;
    uid_[agent_count_] = id;
    ++agent_count_;
    LOGI("map: Witch at (%.0f %.0f %.0f), health %.0f", feet[0], feet[1], feet[2], a.health);
    return id;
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

void InfectedCrowd::step_rocks(float dt, const coll::World& world) {
    const infected::Tuning::Special& sp = tuning_.sp;
    for (int k = 0; k < rock_count_;) {
        Rock& r = rock_[k];
        r.age += dt;
        r.spin += dt * 6.f;  // [Ours] a tumble
        r.vel[2] -= sp.gravity * dt;
        const float next[3] = {r.pos[0] + r.vel[0] * dt, r.pos[1] + r.vel[1] * dt, r.pos[2] + r.vel[2] * dt};
        bool done = false;
        // [Bin] CTankRock's proximity think: it bursts on a survivor within z_tank_rock_radius.
        for (int sl = 0; sl < kSurvivors && !done; ++sl) {
            if (!survivor_alive(sl)) continue;
            float f[3];
            survivor_feet(sl, f);
            const float dx = next[0] - f[0], dy = next[1] - f[1], dz = next[2] - (f[2] + 36.f);
            if (dx * dx + dy * dy + dz * dz < sp.tank_rock_radius * sp.tank_rock_radius) {
                surv_damage_[sl] += tank_damage(difficulty_);
                done = true;
            }
        }
        if (!done) {
            coll::Trace tr;
            const float z[3] = {0, 0, 0};
            world.trace(r.pos, next, z, z, vmapfmt::MASK_SOLID, &tr);
            if (tr.start_solid || tr.fraction < 1.f) {
                memcpy(r.pos, tr.end, 12);
                done = true;
            }
        }
        if (done || r.age > 10.f) {
            add_fx("tank_rock_throw_impact", done ? next : r.pos, 0);  // [Bin] the rock's burst effect
            rock_[k] = rock_[--rock_count_];
            continue;
        }
        memcpy(r.pos, next, 12);
        ++k;
    }
}

}  // namespace demo
