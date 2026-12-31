// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.63.0: the survivors' faces: the converter's files (tools/l4d2conv/src/faces.*) from the
// game's own models and scenes, and how source/game/face.* moves them.
#include <cmath>
#include <cstdio>
#include <cstring>

#include "face.h"
#include "faces.h"
#include "gamefs.h"
#include "test.h"

#ifndef L4D2_GAME_DIR
#error "L4D2_GAME_DIR must be defined"
#endif

namespace {
gamefs::GameFS* game() {
    static gamefs::GameFS fs;
    static int state = 0;
    if (!state) {
        std::string err;
        state = fs.mount_gameinfo(L4D2_GAME_DIR, "left4dead2", &err) ? 1 : 2;
    }
    return state == 1 ? &fs : nullptr;
}
bool near(float a, float b, float e = 1e-4f) { return std::fabs(a - b) < e; }

struct Coach {
    mdl::Model m;
    std::vector<uint8_t> face, scenes;
    std::string table;
    std::vector<std::string> sounds;
    face::Model model;
    face::SceneFile file;
    bool ok = false;
};
Coach& coach() {
    static Coach c;
    static bool tried = false;
    if (tried || !game()) return c;
    tried = true;
    std::string err;
    std::vector<uint8_t> mb;
    faces::ModelStats ms;
    faces::SceneStats ss;
    std::vector<std::string> warnings;
    const std::string path = "models/survivors/survivor_coach.mdl";
    if (!mdl::load(*game(), path, &c.m, &err) || !game()->read(path, mb) || !faces::build_model(mb, c.m, &c.face, &ms, &err) ||
        !faces::build_scenes(*game(), {"scenes/Coach/BattleCryTank01.vcd", "scenes/coach/no_such_scene.vcd"}, {}, &c.scenes, &c.table, &c.sounds, &ss, &warnings, &err)) {
        std::printf("  %s\n", err.c_str());
        return c;
    }
    for (const std::string& w : warnings) std::printf("  %s\n", w.c_str());
    std::printf("  %zu flexes, %zu moves, %zu dropped; %s", ms.flexes, ms.deltas, ms.dropped, c.table.c_str());
    c.ok = c.model.open(c.face.data(), c.face.size(), static_cast<uint32_t>(c.m.verts.size())) && c.file.open(c.scenes.data(), c.scenes.size()) && ss.missing == 1;
    return c;
}
face::Scene scene(Coach& c, const char* name) {
    uint32_t at = 0, n = 0;
    face::Scene s;
    if (c.file.scene(name, &at, &n)) c.file.parse(c.scenes.data() + at, n, &s);
    return s;
}
float desc(Coach& c, const face::Face& f, const char* from_rule_of) {
    // A descriptor by the controller whose rule it is alone ("biter = bite").
    const int ctl = c.model.controller(from_rule_of);
    for (uint32_t k = 0; k < c.model.h->rules.count; ++k) {
        const vfacefmt::FaceRule& r = c.model.rules[k];
        if (r.op_count == 1 && c.model.ops[r.op_first].op == vfacefmt::OP_FETCH1 && c.model.ops[r.op_first].index == ctl) return f.weights()[r.desc];
    }
    return -1;
}
}  // namespace

TEST(curves) {
    using face::Sample;
    CHECK(near(face::ramp({}, 0.5f, 1.f), 1.f));
    const std::vector<Sample> r = {{0.2f, 1.f}, {0.8f, 1.f}};
    CHECK(near(face::ramp(r, 0.f, 1.f), 0.f));
    CHECK(near(face::ramp(r, 0.2f, 1.f), 1.f));
    CHECK(near(face::ramp(r, 0.5f, 1.f), 1.f));
    CHECK(near(face::ramp(r, 1.f, 1.f), 0.f));
    CHECK(face::ramp(r, 0.1f, 1.f) > 0.4f && face::ramp(r, 0.1f, 1.f) < 0.7f);
    CHECK(near(face::emphasis({}, 0.3f, 1.f), 0.5f));
    CHECK(near(face::emphasis({{0.5f, 0.9f}}, 0.5f, 1.f), 0.9f));
    CHECK(near(face::gesture_cycle({}, 0.3f), 0.3f));
    CHECK(near(face::gesture_cycle({{0.5f, 0.25f}}, 0.5f), 0.25f));
    CHECK(near(face::gesture_cycle({{0.5f, 0.25f}}, 1.f), 1.f));
    const float t[4] = {-11.f, -10.f, -0.174f, 0.110f};
    CHECK(near(face::target_ramp(0.110f, t), 0.f) && near(face::target_ramp(-0.174f, t), 1.f) && near(face::target_ramp(-5.f, t), 1.f));
}

TEST(a_still_face_is_the_bind_pose) {
    if (!game()) return;
    Coach& c = coach();
    CHECK(c.ok);
    if (!c.ok) return;
    face::Face f;
    f.attach(&c.file, &c.model);
    f.update(0.033f);
    CHECK(!f.moved());
}

// v1.1.0 the weights kept from an earlier frame are those the rules give for this frame's controllers, to the bit.
static bool fresh_weights(const Coach& c, const face::Face& f) {
    std::vector<float> w(f.weights().size(), -1.f);
    c.model.run(f.controls().data(), w.data());
    return w.size() == c.model.h->desc_count && std::memcmp(w.data(), f.weights().data(), w.size() * sizeof(float)) == 0;
}

TEST(eyes_blink) {
    if (!game() || !coach().ok) return;
    Coach& c = coach();
    face::Face f;
    f.attach(&c.file, &c.model);
    int blinks = 0, frames = 0;
    bool was = false;
    for (int k = 0; k < 30 * 60; ++k) {
        f.update(1.f / 30.f);
        CHECK(fresh_weights(c, f));
        if (f.moved() && !was) ++blinks;
        was = f.moved();
        frames += was;
    }
    std::printf("  %d blinks in a minute, %d frames moved\n", blinks, frames);
    CHECK(blinks >= 60 / 4 && blinks <= 41);
}

TEST(a_spoken_line_moves_the_mouth) {
    if (!game() || !coach().ok) return;
    Coach& c = coach();
    CHECK(c.sounds.size() == 1);
    CHECK(c.table.find("@111") != std::string::npos || c.table.find("@") != std::string::npos);
    face::Scene s = scene(c, "scenes\\coach\\battlecrytank01.VCD");
    CHECK(!s.empty());
    size_t phonemes = 0, expressions = 0;
    float speak_at = 0;
    for (const face::Event& e : s.events) {
        if (e.kind == vfacefmt::EV_SPEAK) {
            phonemes += e.phonemes.size();
            speak_at = e.start;
            CHECK(e.length > 1.2f && e.length < 2.f);
        }
        expressions += e.kind == vfacefmt::EV_EXPRESSION;
    }
    std::printf("  %zu phonemes, %zu expressions, speaks at %.3f\n", phonemes, expressions, static_cast<double>(speak_at));
    CHECK(phonemes == 13);  // [Data] sh uw t / dh ae t / b ih g / m ah dh er
    face::Face f;
    f.attach(&c.file, &c.model);
    // Without the expressions: the mouth alone.
    face::Scene mouth = s;
    for (size_t k = mouth.events.size(); k-- > 0;)
        if (mouth.events[k].kind != vfacefmt::EV_SPEAK) mouth.events.erase(mouth.events.begin() + static_cast<long>(k));
    f.play(mouth, 0, 0.f);
    const int jaw = c.model.controller("jaw_drop"), press = c.model.controller("presser");
    CHECK(jaw >= 0 && press >= 0);
    float jaw_ae = 0, press_b = 0, press_ae = 0;
    for (float t = 1.f / 60.f; t < 1.8f; t += 1.f / 60.f) {
        f.update(1.f / 60.f);
        CHECK(fresh_weights(c, f));
        const float w = t - speak_at;
        if (w > 0.48f && w < 0.56f) {  // "that"
            jaw_ae = std::fmax(jaw_ae, f.controls()[static_cast<size_t>(jaw)]);
            press_ae = std::fmax(press_ae, f.controls()[static_cast<size_t>(press)]);
        }
        if (w > 0.62f && w < 0.66f) press_b = std::fmax(press_b, f.controls()[static_cast<size_t>(press)]);
    }
    std::printf("  jaw %.2f in \"that\"; lips pressed %.2f in \"big\"'s b, %.2f in \"that\"\n", static_cast<double>(jaw_ae), static_cast<double>(press_b),
                static_cast<double>(press_ae));
    CHECK(jaw_ae > 0.2f);
    CHECK(press_b > press_ae + 0.2f);
    for (int k = 0; k < 90; ++k) f.update(1.f / 30.f);
    CHECK(!f.playing());
    CHECK(desc(c, f, "bite") < 0.01f);
}

TEST(moved_vertices_stay_a_face) {
    if (!game() || !coach().ok) return;
    Coach& c = coach();
    face::Face f;
    f.attach(&c.file, &c.model);
    f.play(scene(c, "scenes/coach/battlecrytank01.vcd"), 0, 0.f);
    std::vector<int16_t> to(c.m.verts.size());
    for (size_t k = 0; k < to.size(); ++k) to[k] = static_cast<int16_t>(k);
    float most = 0;
    size_t moved = 0;
    double left = 0, right = 0;
    for (int k = 0; k < 20; ++k) f.update(1.f / 30.f);
    std::vector<float> v(c.m.verts.size() * 6, 0.f);
    f.apply(reinterpret_cast<uint8_t*>(v.data()), 24, 0, 12, to.data());
    for (size_t k = 0; k < c.m.verts.size(); ++k) {
        const float d = std::sqrt(v[k * 6] * v[k * 6] + v[k * 6 + 1] * v[k * 6 + 1] + v[k * 6 + 2] * v[k * 6 + 2]);
        most = std::fmax(most, d);
        if (d > 0.01f) {
            ++moved;
            CHECK(c.m.verts[k].pos.z > 55.f);  // on the head
        }
        (c.m.verts[k].pos.x > 0 ? left : right) += static_cast<double>(d);
    }
    std::printf("  %zu vertices moved, %.2f units at most; left %.1f, right %.1f\n", moved, static_cast<double>(most), left, right);
    CHECK(moved > 200 && most > 0.05f && most < 2.5f);
    CHECK(left > 0.4 * right && right > 0.4 * left);
}

TEST(sides_go_to_their_own_controllers) {
    if (!game() || !coach().ok) return;
    Coach& c = coach();
    // Every paired flex: side 255 is the pair's (the "R" descriptors') half. The model says which
    // side that is: its first eyeball is the one the "right" lids belong to.
    double right255 = 0, left0 = 0, right_eye = 0;
    int nr = 0, nl = 0, ne = 0;
    for (uint32_t k = 0; k < c.model.h->flexes.count; ++k) {
        const vfacefmt::FaceFlex& f = c.model.flexes[k];
        if (f.pair < 0) continue;
        for (uint32_t j = 0; j < f.count; ++j) {
            const vfacefmt::FaceDelta& d = c.model.deltas[f.first + j];
            const double x = c.m.verts[d.vertex].pos.x;
            if (d.side == 255) right255 += x, ++nr;
            if (d.side == 0) left0 += x, ++nl;
        }
    }
    for (const mdl::Mesh& me : c.m.meshes)
        if (me.eyeball == 0)
            for (const uint32_t t : me.tris) right_eye += c.m.verts[t].pos.x, ++ne;
    std::printf("  side 255: mean x %.2f (%d); side 0: %.2f (%d); the right eye %.2f\n", right255 / nr, nr, left0 / nl, nl, right_eye / ne);
    CHECK(nr > 100 && nl > 100 && ne > 0);
    CHECK((right255 / nr) * (left0 / nl) < 0 && right255 * right_eye > 0);
}

TEST_MAIN()
