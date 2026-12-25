// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// A small world for the instructor's tests: survivors, map entities and things put in by hand.
#pragma once

#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "entities.h"
#include "instructor.h"

struct HintWorld : instr::World {
    struct Thing {
        float at[3] = {0, 0, 0};
        bool player = false, alive = true, drawn = true;
        float health = 100;
        int team = 0;
        std::string cls, model, name, weapon;
        std::set<std::string> has;
        std::set<int> slots;
        float ammo = 100, clip = 100;
    };
    std::map<int, Thing> things;
    ent::System* ents = nullptr;
    float eye_at[3] = {0, 0, 64}, fwd[3] = {1, 0, 0};
    int use = instr::kNull, potential = instr::kNull;
    bool hidden = false;  // everything occluded
    std::string mode = "coop";
    HintWorld() {
        Thing& me = things[instr::kLocalPlayer];
        me.player = true;
        me.team = 2;
        me.cls = "player";
        me.name = "Coach";
    }
    Thing* get(int h) {
        auto it = things.find(h);
        return it == things.end() ? nullptr : &it->second;
    }
    bool exists(int h) override {
        return get(h) || h == instr::kWorldspawn || (instr::is_map_entity(h) && ents && static_cast<uint32_t>(h) < ents->count() && ents->alive(h));
    }
    bool drawn(int h) override { const Thing* t = get(h); return t ? t->drawn : true; }
    bool is_player(int h) override { const Thing* t = get(h); return t && t->player; }
    bool alive(int h) override { const Thing* t = get(h); return t ? t->alive : exists(h); }
    float health(int h) override { const Thing* t = get(h); return t ? t->health : 0; }
    int team(int h) override { const Thing* t = get(h); return t ? t->team : 0; }
    void eye(int h, float out[3]) override {
        if (h == instr::kLocalPlayer) std::memcpy(out, eye_at, 12);
        else if (const Thing* t = get(h)) std::memcpy(out, t->at, 12);
        else if (ents && instr::is_map_entity(h)) ents->position(h, out);
        else out[0] = out[1] = out[2] = 0;
    }
    void center(int h, float out[3]) override { eye(h, out); }
    void forward(int, float out[3]) override { std::memcpy(out, fwd, 12); }
    std::string classname(int h) override {
        if (const Thing* t = get(h)) return t->cls;
        char b[96];
        return ents && instr::is_map_entity(h) ? ents->classname(h, b, sizeof b) : "";
    }
    std::string model(int h) override { const Thing* t = get(h); return t ? t->model : ""; }
    std::string player_name(int h) override { const Thing* t = get(h); return t ? t->name : ""; }
    bool has_weapon(int h, const std::string& c) override { const Thing* t = get(h); return t && t->has.count(c); }
    std::string active_weapon(int h) override { const Thing* t = get(h); return t ? t->weapon : ""; }
    bool slot_filled(int h, int s) override { const Thing* t = get(h); return t && t->slots.count(s); }
    float ammo_percent(int h, int) override { const Thing* t = get(h); return t ? t->ammo : -1; }
    float clip_percent(int h) override { const Thing* t = get(h); return t ? t->clip : 100; }
    int use_target(int) override { return use; }
    int potential_use_target(int) override { return potential != instr::kNull ? potential : use; }
    std::string convar(const std::string& n) override { return n == "mp_gamemode" ? mode : ""; }
    bool occluded(const float*, const float*, int) override { return hidden; }
};

// The game's lessons and captions as copied by tools/convert_test_maps.sh (gamefile).
inline bool load_instructor(instr::Instructor& ins) {
    auto slurp = [](const std::string& p, std::vector<uint8_t>& out) {
        FILE* f = std::fopen(p.c_str(), "rb");
        if (!f) return false;
        std::fseek(f, 0, SEEK_END);
        out.resize(static_cast<size_t>(std::ftell(f)));
        std::fseek(f, 0, SEEK_SET);
        const bool ok = std::fread(out.data(), 1, out.size(), f) == out.size();
        std::fclose(f);
        return ok;
    };
    std::vector<uint8_t> les, cap;
    const std::string root = std::string(L4D2VITA_ROOT) + "/assets/converted/";
    if (!slurp(root + "scripts/instructor_lessons.txt", les) || !slurp(root + "resource/left4dead2_english.txt", cap)) return false;
    return ins.load(reinterpret_cast<const char*>(les.data()), les.size(), cap.data(), cap.size());
}

// A 960x544 view from the world's eye along its forward (level), 90 degrees wide.
inline void hint_layout(instr::Instructor& ins, HintWorld& w, float dt) {
    loc::Frame f;
    f.ctx = &w;
    f.project = [](void* c, const float at[3], float* x, float* y) {
        const HintWorld& h = *static_cast<HintWorld*>(c);
        const float d[3] = {at[0] - h.eye_at[0], at[1] - h.eye_at[1], at[2] - h.eye_at[2]};
        const float z = d[0] * h.fwd[0] + d[1] * h.fwd[1], r = d[0] * h.fwd[1] - d[1] * h.fwd[0];
        const float k = z > 1.f ? 480.f / z : 100000.f;
        *x = 480.f + r * k;
        *y = 272.f - d[2] * k;
        return z > 1.f;
    };
    f.text_width = [](void*, const char* s) { return static_cast<float>(std::strlen(s)) * 10.f; };
    f.icon_aspect = [](void*, const char*) { return 1.f; };
    std::memcpy(f.eye, w.eye_at, 12);
    f.right[0] = w.fwd[1];
    f.right[1] = -w.fwd[0];
    ins.locators().layout(f, ins.now(), dt);
}

inline const loc::Target* find_hint(instr::Instructor& ins, const char* text) {
    for (const loc::Target& t : ins.locators().targets())
        if (!t.released && t.visible && t.caption.find(text) != std::string::npos) return &t;
    return nullptr;
}
inline bool has_hint(instr::Instructor& ins, const char* text) { return find_hint(ins, text) != nullptr; }

// What the map did this frame, as the app passes it on.
inline void map_events(instr::Instructor& ins, HintWorld& w) {
    for (const ent::GameEvent& ev : w.ents->events()) {
        if (ev.hint) continue;
        ins.event(instr::Event(ev.name.c_str()).set("userid", ev.userid == 1 ? instr::kLocalPlayer : instr::kNull).set("subject", ev.subject)
                      .set("targetid", ev.targetid).set("classname", ev.classname).set("entityname", ev.entityname), w);
    }
}
