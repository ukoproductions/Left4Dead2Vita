#include "infected_crowd.h"

#include <math.h>
#include <psp2/io/dirent.h>
#include <stdio.h>
#include <string.h>

#include "../platform/log.h"
#include "../platform/timer.h"

namespace demo {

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
        LOGI("infected model %d: %s, %u bones, %d libraries, idle %d walk %d alert %d sit %d lie %d", model_count_, names[i],
             m.view.header->bones.count, rigs_[model_count_].lib_count,
             anim::count_activity(rigs_[model_count_], "ACT_TERROR_IDLE_NEUTRAL") + anim::count_activity(rigs_[model_count_], "ACT_IDLE"),
             anim::count_activity(rigs_[model_count_], "ACT_TERROR_WALK_NEUTRAL") + anim::count_activity(rigs_[model_count_], "ACT_WALK"),
             anim::count_activity(rigs_[model_count_], "ACT_TERROR_IDLE_ALERT"),
             anim::count_activity(rigs_[model_count_], "ACT_TERROR_SIT_IDLE"), anim::count_activity(rigs_[model_count_], "ACT_TERROR_LIE_IDLE"));
        ++model_count_;
    }
    LOGI("infected: %d model(s), %d animation librar%s", model_count_, lib_count_, lib_count_ == 1 ? "y" : "ies");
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

int InfectedCrowd::spawn_group(const coll::World& world, const float feet[3], float yaw_deg, int n) {
    int made = 0;
    for (int k = 0; k < n && agent_count_ < kMaxAgents && model_count_ > 0; ++k) {
        float spot[3];
        bool ok = false;
        for (int tries = 0; tries < 8 && !ok; ++tries) {
            const float r1 = static_cast<float>(anim::next_random(&seed_) >> 8) / 16777216.f;
            const float r2 = static_cast<float>(anim::next_random(&seed_) >> 8) / 16777216.f;
            ok = infected::find_spot(world, feet, yaw_deg + (r1 - 0.5f) * 100.f, 150.f + 300.f * r2, tuning_, spot);
        }
        if (!ok) continue;
        const int mi = next_model_;
        next_model_ = (next_model_ + 1) % model_count_;
        infected::Agent& a = agents_[agent_count_];
        a = infected::Agent();
        const float face = static_cast<float>(anim::next_random(&seed_) % 360);  // facing anywhere: some see the player, some not
        if (!infected::spawn(&a, &rigs_[mi], spot, face, anim::next_random(&seed_), tuning_)) continue;
        a.model = mi;
        a.variant = anim::next_random(&seed_) % (models_[mi].view.header->variant_count ? models_[mi].view.header->variant_count : 1);
        ++agent_count_;
        ++made;
        LOGI("infected spawn: %s V%u at (%.0f %.0f %.0f) %s %s", models_[mi].name, a.variant, spot[0], spot[1], spot[2],
             infected::state_name(a.state), a.activity);
    }
    return made;
}

void InfectedCrowd::remove(int i) {
    --agent_count_;
    if (i != agent_count_) {
        agents_[i] = agents_[agent_count_];
        memcpy(skin_[i], skin_[agent_count_], sizeof skin_[i]);
    }
}

void InfectedCrowd::clear() { agent_count_ = 0; }

void InfectedCrowd::update(float dt, const coll::World& world, const navm::NavMesh* nav, const float player_feet[3],
                           float player_eye_height, bool player_down) {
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
    const uint64_t t0 = plat::now_us();
    for (int i = 0; i < agent_count_;) {
        infected::Agent& a = agents_[i];
        const float dx = a.pos[0] - player_feet[0], dy = a.pos[1] - player_feet[1];
        if (dx * dx + dy * dy > 3000.f * 3000.f ||                  // far behind: despawn
            (!a.on_ground && a.fall_from - a.pos[2] > 2048.f)) {     // fell out of the world
            remove(i);
            continue;
        }
        infected::update(&a, dt, ctx, tuning_);
        ++s.by_state[static_cast<int>(a.state)];
        s.events += a.events;
        s.footsteps += a.footsteps;
        ++i;
    }
    infected::separate(agents_, agent_count_, world, tuning_);
    const uint64_t t1 = plat::now_us();
    static anim::Pose pose;
    for (int i = 0; i < agent_count_; ++i) {
        const infected::Agent& a = agents_[i];
        float m[12];
        a.model_matrix(m);
        a.anim.pose(&pose);
        anim::skin_matrices(models_[a.model].view, pose, m, skin_[i]);
    }
    s.agents = agent_count_;
    s.behaviour_ms = (t1 - t0) / 1000.f;
    s.pose_ms = (plat::now_us() - t1) / 1000.f;
    stats_ = s;
}

void InfectedCrowd::draw(const rmath::Mat4& vp, const float fog[3], const float fog_color[3], render::CharacterDrawStats* stats) {
    if (agent_count_ == 0) return;
    renderer_.begin(vp, fog, fog_color);
    for (int i = 0; i < agent_count_; ++i) renderer_.draw(models_[agents_[i].model], skin_[i], agents_[i].variant, stats);
    renderer_.end();
}

}  // namespace demo
