// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.63.0: the game instructor (source/game/instructor.*, locator.*) on the game's own lessons.
#include <cmath>
#include <cstdio>
#include <string>

#include "hint_world.h"
#include "test.h"

namespace {
constexpr float kDt = 1.f / 30.f;
void run(instr::Instructor& ins, HintWorld& w, float seconds) {
    for (float t = 0; t < seconds; t += kDt) {
        ins.update(kDt, w);
        hint_layout(ins, w, kDt);
    }
}
int bot(HintWorld& w, int k, const char* name, float x, float y) {
    const int h = instr::kSurvivor + 1 + k;
    HintWorld::Thing& t = w.things[h];
    t.player = true;
    t.team = 2;
    t.cls = "class C_SurvivorBot";
    t.name = name;
    t.at[0] = x, t.at[1] = y, t.at[2] = 64;
    return h;
}
}  // namespace

#define LOAD(ins)                                                                 \
    instr::Instructor ins;                                                        \
    if (!load_instructor(ins)) { std::printf("  SKIP: no converted files\n"); return; } \
    ins.start()

TEST(pills_seen_show_a_hint_until_picked_up) {
    LOAD(ins);
    std::printf("  %zu lessons, %zu captions\n", ins.lesson_count(), ins.caption_count());
    CHECK(ins.lesson_count() > 150);
    HintWorld w;
    const int pills = instr::kItem + 3;
    w.things[pills].at[0] = 200;
    w.things[pills].cls = "weapon_pain_pills";
    instr::Event seen("weapon_spawn_visible");
    seen.set("userid", instr::kLocalPlayer).set("subject", pills).set("weaponname", "pain_pills").set("subtype", "");
    ins.event(seen, w);
    run(ins, w, 1.f);
    CHECK_EQ(ins.locators().targets().size(), size_t(1));
    if (ins.locators().targets().empty()) return;
    const std::string early = ins.locators().targets()[0].caption;
    // It is first shown in the middle of the screen, then goes to the pills.
    CHECK(loc::Panel::presenting(ins.locators().targets()[0], ins.now()) || ins.locators().targets()[0].lerp_at > 0);
    run(ins, w, 5.f);
    CHECK_EQ(ins.locators().targets()[0].on_icon, std::string("icon_interact"));
    std::printf("  \"%s\", then \"%s\"\n", early.c_str(), ins.locators().targets()[0].caption.c_str());
    w.use = pills;  // looked at: the button to press
    run(ins, w, 1.f);
    CHECK_EQ(ins.locators().targets()[0].on_icon, std::string("use_binding"));
    CHECK_EQ(ins.locators().targets()[0].binding, std::string("+use"));
    ins.event(instr::Event("item_pickup").set("userid", instr::kLocalPlayer).set("item", "pain_pills"), w);
    w.use = instr::kNull;
    run(ins, w, 1.f);
    CHECK(!has_hint(ins, "ain pills") && !has_hint(ins, "Pain Pills"));  // (another may come: how to select it)
    // Success limit 2: after a second pickup the hint is learned, and the counts say so.
    ins.event(seen, w);
    run(ins, w, 6.f);
    ins.event(instr::Event("item_pickup").set("userid", instr::kLocalPlayer).set("item", "pain_pills"), w);
    run(ins, w, 1.f);
    CHECK(ins.learned("Explain Pills"));
    CHECK(ins.counts_changed());
    ins.event(seen, w);
    run(ins, w, 1.f);
    CHECK(!has_hint(ins, "ain pills") && !has_hint(ins, "Pain Pills"));
    const std::string saved = ins.save();
    instr::Instructor again;
    CHECK(load_instructor(again));
    CHECK(!again.learned("Explain Pills"));
    again.restore(saved.data(), saved.size());
    CHECK(again.learned("Explain Pills"));
}

TEST(a_hint_for_someone_else_is_not_ours) {
    LOAD(ins);
    HintWorld w;
    const int b = bot(w, 0, "Nick", 300, 0), pills = instr::kItem;
    w.things[pills].at[0] = 200;
    ins.event(instr::Event("weapon_spawn_visible").set("userid", b).set("subject", pills).set("weaponname", "pain_pills"), w);
    w.things[instr::kLocalPlayer].has.insert("weapon_pain_pills");
    ins.event(instr::Event("weapon_spawn_visible").set("userid", instr::kLocalPlayer).set("subject", pills).set("weaponname", "pain_pills"), w);
    run(ins, w, 1.f);
    CHECK(ins.locators().targets().empty());
}

TEST(a_downed_friend_comes_before_lesser_hints) {
    LOAD(ins);
    HintWorld w;
    const int nick = bot(w, 0, "Nick", 300, 0), pills = instr::kItem;
    w.things[pills].at[0] = 200;
    ins.event(instr::Event("weapon_spawn_visible").set("userid", instr::kLocalPlayer).set("subject", pills).set("weaponname", "pain_pills"), w);
    run(ins, w, 4.f);
    CHECK_EQ(ins.locators().targets().size(), size_t(1));
    ins.event(instr::Event("player_incapacitated").set("userid", nick).set("attackerentid", instr::kNull), w);
    run(ins, w, 2.f);
    const loc::Target* t = nullptr;
    for (const loc::Target& x : ins.locators().targets())
        if (!x.released && x.visible) {
            CHECK(!t);  // the one alone
            t = &x;
        }
    CHECK(t != nullptr);
    if (!t) return;
    std::printf("  \"%s\"\n", t->caption.c_str());
    CHECK(t->caption.find("Nick") != std::string::npos);
    CHECK_EQ(t->on_icon, std::string("icon_alert_red"));
    w.use = nick;  // in reach
    run(ins, w, 0.7f);
    t = find_hint(ins, "Nick");
    CHECK(t && t->on_icon == "use_binding");
    ins.event(instr::Event("revive_begin").set("userid", instr::kLocalPlayer).set("subject", nick), w);
    ins.event(instr::Event("revive_success").set("userid", instr::kLocalPlayer).set("subject", nick).set("lastlife", 0), w);
    run(ins, w, 1.f);
    CHECK(!has_hint(ins, "Nick"));
}

TEST(an_unseen_place_is_pointed_at_from_the_edge) {
    LOAD(ins);
    HintWorld w;
    const int nick = bot(w, 0, "Nick", -300, 40);  // behind
    ins.event(instr::Event("player_incapacitated").set("userid", nick).set("attackerentid", instr::kNull), w);
    run(ins, w, 8.f);
    const loc::Target* t = find_hint(ins, "");
    CHECK(t != nullptr);
    if (!t) return;
    std::printf("  at %.0f %.0f, arrow %d\n", t->x, t->y, static_cast<int>(t->arrow));
    CHECK(!t->on_screen);
    CHECK(t->arrow != loc::Arrow::None);
    CHECK(t->x >= 0 && t->x + t->wide <= 960 && t->y >= 0 && t->y + t->tall <= 544);
}

TEST(hidden_while_the_scene_plays) {
    LOAD(ins);
    HintWorld w;
    const int nick = bot(w, 0, "Nick", 300, 0);
    ins.event(instr::Event("player_incapacitated").set("userid", nick).set("attackerentid", instr::kNull), w);
    for (int i = 0; i < 60; ++i) {
        ins.update(kDt, w, false);
        hint_layout(ins, w, kDt);
        for (const loc::Target& t : ins.locators().targets()) CHECK(!t.drawing);
    }
    run(ins, w, 1.f);
    CHECK(has_hint(ins, ""));
}

TEST_MAIN()
