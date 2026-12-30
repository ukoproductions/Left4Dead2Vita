// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.44: the weapon and item catalog (source/game/items.*) on the game's own weapon and melee
// scripts, read from the local install through the game file system.
#include <cstdio>
#include <cstring>
#include <cmath>
#include <string>

#include "gamefs.h"
#include "inferno.h"
#include "items.h"
#include "test.h"

#ifndef L4D2_GAME_DIR
#error "L4D2_GAME_DIR must be defined"
#endif

namespace {
items::Catalog& catalog() {
    static items::Catalog cat;
    static bool loaded = false;
    if (loaded) return cat;
    loaded = true;
    gamefs::GameFS fs;
    std::string err;
    if (!fs.mount_gameinfo(L4D2_GAME_DIR, "left4dead2", &err)) return cat;
    for (size_t mi = 0; mi < fs.mounts().size(); ++mi) {
        std::vector<std::string> paths;
        fs.list(mi, &paths);
        for (std::string p : paths) {
            for (char& c : p) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
            const bool weapon = p.rfind("scripts/weapon_", 0) == 0 && p.find('/', 8) == std::string::npos;
            const bool melee = p.rfind("scripts/melee/", 0) == 0;
            if (!(weapon || melee) || p.size() < 5 || p.compare(p.size() - 4, 4, ".txt") != 0) continue;
            std::vector<uint8_t> b;
            if (!fs.read(p, b)) continue;
            cat.add(p.substr(8, p.size() - 12), reinterpret_cast<const char*>(b.data()), b.size());
        }
    }
    return cat;
}
}  // namespace

TEST(the_catalog_reads_every_weapon_script) {
    const items::Catalog& cat = catalog();
    std::printf("  %zu weapons and items\n", cat.size());
    CHECK(cat.size() > 40);
    const items::Kind* rifle = cat.find("weapon_rifle");
    CHECK(rifle != nullptr);
    if (!rifle) return;
    CHECK_EQ(rifle->slot, items::kPrimary);
    CHECK(rifle->view == "v_rifle");
    CHECK(rifle->world == "w_rifle_m16a2");
    CHECK_EQ(rifle->gun.clip_size, 50);
    CHECK(!rifle->gun.semi_auto);
    CHECK_EQ(items::ammo_max(rifle->ammo), 360);
    const items::Kind* cola = cat.carryable_by_model("models/w_models/weapons/w_cola.mdl");
    CHECK(cola && cola->cls == "weapon_cola_bottles" && cola->slot == items::kCarried && cola->view == "v_cola");
    const items::Kind* axe = cat.find("weapon_melee", "fireaxe");
    CHECK(axe && axe->slot == items::kSecondary && axe->view == "v_fireaxe" && !axe->arms.empty());
    const items::Kind* kit = cat.find("weapon_first_aid_kit");
    CHECK(kit && kit->slot == items::kKit);
    const items::Kind* pills = cat.find("weapon_pain_pills");
    CHECK(pills && pills->slot == items::kPills);
    bool gambler = false;
    for (const auto& a : rifle->arms) gambler = gambler || (a.first == "Gambler" && a.second == "v_arms_gambler_new");
    CHECK(gambler);
    CHECK(std::strcmp(items::weapon_by_id(5), "weapon_rifle") == 0);
    CHECK(std::strcmp(items::weapon_by_id(16), "weapon_gascan") == 0);
    CHECK_EQ(cat.selection("tier1_any").size(), 4u);
    CHECK_EQ(cat.selection("any_rifle").size(), 3u);
    CHECK(!cat.melee_all().empty());
    CHECK(rifle->icon == "vgui/hud/icon_rifle" && rifle->icon_w == 256 && rifle->icon_h == 64);
    CHECK(axe && axe->icon == "vgui/hud/icon_fireaxe");
    CHECK(rifle->snd_shot == "Rifle.Fire");
}

// v1.0.6 [Bin] 0x102fb010, 0x1027a120.
TEST(what_a_survivor_comes_to_life_with) {
    items::Catalog cat = catalog();
    items::Inventory inv;
    auto has = [&](int slot, const char* cls) { return inv.slot(slot).kind && inv.slot(slot).kind->cls == cls; };
    inv.reset(cat);
    CHECK(has(items::kSecondary, "weapon_pistol") && !inv.slot(items::kSecondary).state.dual && inv.active() == items::kSecondary);
    CHECK(!inv.slot(items::kPrimary).kind && !inv.slot(items::kKit).kind && !inv.slot(items::kPills).kind);
    cat.rich = true;  // Survival, Scavenge
    inv.reset(cat);
    CHECK(has(items::kSecondary, "weapon_pistol") && inv.slot(items::kSecondary).state.dual && inv.active() == items::kSecondary);
    CHECK(has(items::kKit, "weapon_first_aid_kit") && has(items::kPills, "weapon_pain_pills"));
    cat.first = {"katana"};  // Four Swordsmen: nothing else
    inv.reset(cat);
    CHECK(has(items::kSecondary, "weapon_melee") && inv.slot(items::kSecondary).kind->melee == "katana" && !inv.slot(items::kKit).kind);
    cat.rich = false;
    cat.first = {"weapon_chainsaw", "weapon_pistol"};  // Chainsaw Massacre
    inv.reset(cat);
    CHECK(has(items::kSecondary, "weapon_chainsaw"));
    cat.first = {"weapon_rifle_m60", "weapon_pistol_magnum"};  // Gib Fest
    inv.reset(cat);
    CHECK(has(items::kPrimary, "weapon_rifle_m60") && has(items::kSecondary, "weapon_pistol_magnum") && inv.active() == items::kSecondary);
    cat.first = {"weapon_pistol", "weapon_pistol"};  // Death's Door
    inv.reset(cat);
    CHECK(has(items::kSecondary, "weapon_pistol") && inv.slot(items::kSecondary).state.dual);
}

// v0.65.0: what a survivor's body plays with each item ([Bin] the weapon classes' own tables).
TEST(each_weapon_has_its_own_stance) {
    using S = items::Kind::Stance;
    const items::Catalog& cat = catalog();
    auto is = [&](const char* cls, S st, bool dual, const char* want) {
        const items::Kind* k = cat.find(cls);
        CHECK(k != nullptr);
        if (!k) return;
        char act[48];
        k->stance(st, dual, act, sizeof act);
        if (std::strcmp(act, want) != 0) std::printf("  %s: %s, wanted %s\n", cls, act, want);
        CHECK(std::strcmp(act, want) == 0);
    };
    is("weapon_rifle", S::Idle, false, "ACT_IDLE_RIFLE");
    is("weapon_rifle_ak47", S::WalkCalm, false, "ACT_WALK_CALM_RIFLE");
    is("weapon_smg_mp5", S::Run, false, "ACT_RUN_RIFLE");
    is("weapon_smg", S::RunInjured, false, "ACT_RUN_INJURED_SMG");
    is("weapon_pumpshotgun", S::IdleCalm, false, "ACT_IDLE_CALM_PUMPSHOTGUN");
    is("weapon_autoshotgun", S::Idle, false, "ACT_IDLE_SHOTGUN");
    is("weapon_autoshotgun", S::IdleInjured, false, "ACT_IDLE_INJURED_PUMPSHOTGUN");
    is("weapon_shotgun_spas", S::RunCalm, false, "ACT_RUN_CALM_PUMPSHOTGUN");
    is("weapon_pumpshotgun", S::Jump, false, "ACT_JUMP_SHOTGUN");
    is("weapon_hunting_rifle", S::Idle, false, "ACT_IDLE_SNIPER");
    is("weapon_sniper_military", S::RunCrouch, false, "ACT_RUN_CROUCH_SNIPER_MILITARY");
    is("weapon_rifle_m60", S::Jump, false, "ACT_JUMP_RIFLE");
    is("weapon_pistol", S::Idle, false, "ACT_IDLE_PISTOL");
    is("weapon_pistol", S::Idle, true, "ACT_IDLE_ELITES");
    is("weapon_pistol", S::Jump, true, "ACT_JUMP_DUAL_PISTOL");
    is("weapon_first_aid_kit", S::WalkCalm, false, "ACT_WALK_FIRSTAIDKIT");
    is("weapon_gascan", S::WalkInjured, false, "ACT_WALK_GASCAN");
    is("weapon_gascan", S::IdleCalm, false, "ACT_IDLE_CALM_GASCAN");
    is("weapon_pain_pills", S::Jump, false, "ACT_JUMP_ITEM");
    // [Data] a melee weapon's are its script's.
    const items::Kind* axe = cat.find("weapon_melee", "fireaxe");
    CHECK(axe != nullptr);
    if (axe) {
        char act[48];
        axe->stance(S::Idle, false, act, sizeof act);
        CHECK(std::strcmp(act, "ACT_IDLE_AXE") == 0);
        axe->stance(S::IdleCalm, false, act, sizeof act);
        CHECK(std::strcmp(act, "ACT_IDLE_CALM_AXE") == 0);
        axe->stance(S::WalkCalm, false, act, sizeof act);
        CHECK(std::strcmp(act, "ACT_WALK_AXE") == 0);
    }
    auto fire = [&](const char* cls, bool dual, bool left) { return std::string(cat.find(cls)->fire_act(dual, left)); };
    auto load = [&](const char* cls, bool dual) { return std::string(cat.find(cls)->reload_act(dual)); };
    CHECK(fire("weapon_smg_mp5", false, false) == "ACT_PRIMARYATTACK_SMG");
    CHECK(fire("weapon_autoshotgun", false, false) == "ACT_PRIMARYATTACK_XM1014");
    CHECK(fire("weapon_shotgun_chrome", false, false) == "ACT_PRIMARYATTACK_PUMPSHOTGUN");
    CHECK(fire("weapon_rifle_m60", false, false) == "ACT_PRIMARYATTACK_RIFLE");
    CHECK(fire("weapon_pistol", true, true) == "ACT_PRIMARYATTACK_ELITES_L");
    CHECK(fire("weapon_pistol", true, false) == "ACT_PRIMARYATTACK_ELITES_R");
    CHECK(fire("weapon_pistol_magnum", false, false) == "ACT_PRIMARYATTACK_PISTOL");
    CHECK(load("weapon_rifle_m60", false) == "ACT_RELOAD_M4");
    // v0.66.1 [Bin] the stumble that goes with what is in hand; [Data] a melee weapon's script names it.
    auto reel = [&](const char* cls) { return std::string(cat.find(cls)->stumble_set()); };
    CHECK(reel("weapon_rifle") == "" && reel("weapon_first_aid_kit") == "" && reel("weapon_chainsaw") == "_CHAINSAW");
    CHECK(reel("weapon_pistol") == "_MELEE" && reel("weapon_pistol_magnum") == "_MELEE");
    if (axe) CHECK(std::string(axe->stumble_set()) == "_BAT");
    CHECK(load("weapon_rifle_sg552", false) == "ACT_RELOAD_RIFLE");
    CHECK(load("weapon_smg_mp5", false) == "ACT_RELOAD_RIFLE");
    CHECK(load("weapon_smg_silenced", false) == "ACT_RELOAD_SMG");
    CHECK(load("weapon_shotgun_spas", false) == "ACT_RELOAD_SHOTGUN");
    CHECK(load("weapon_pumpshotgun", false) == "ACT_RELOAD_PUMPSHOTGUN");
    CHECK(load("weapon_grenade_launcher", false) == "ACT_RELOAD_GRENADE_LAUNCHER");
    CHECK(load("weapon_pistol", true) == "ACT_RELOAD_ELITES");
}

TEST(the_inventory_takes_swaps_and_refills) {
    const items::Catalog& cat = catalog();
    if (cat.size() == 0) return;
    items::Inventory inv;
    inv.reset(cat);
    CHECK(inv.slot(items::kSecondary).kind == cat.find("weapon_pistol"));
    CHECK_EQ(inv.active(), items::kSecondary);
    items::Held dropped;
    // A second pistol: dual, a 30-round clip.
    CHECK(inv.take(cat.find("weapon_pistol"), &dropped));
    CHECK(inv.slot(items::kSecondary).state.dual);
    CHECK_EQ(inv.slot(items::kSecondary).state.clip, 30);
    // A rifle into the empty primary slot: heavier than the pistol, so it goes in hand.
    CHECK(inv.take(cat.find("weapon_rifle"), &dropped));
    CHECK_EQ(inv.active(), items::kPrimary);
    // v0.62.8 the same rifle: nothing with full ammo, else its reserve only.
    CHECK(!inv.can_take(cat.find("weapon_rifle")));
    CHECK(!inv.take(cat.find("weapon_rifle"), &dropped));
    inv.slot(items::kPrimary).state.reserve = 100;
    inv.slot(items::kPrimary).state.clip = 7;
    CHECK(inv.take(cat.find("weapon_rifle"), &dropped));
    CHECK(dropped.kind == nullptr);
    CHECK_EQ(inv.slot(items::kPrimary).state.clip, 7);
    CHECK(dropped.kind == nullptr);
    CHECK_EQ(inv.slot(items::kPrimary).state.reserve, 360);
    // Another primary swaps: the rifle comes back as dropped.
    CHECK(inv.take(cat.find("weapon_pumpshotgun"), &dropped));
    CHECK(dropped.kind == cat.find("weapon_rifle"));
    CHECK_EQ(inv.slot(items::kPrimary).state.reserve, 72);
    inv.slot(items::kPrimary).state.reserve = 10;
    CHECK(inv.refill());
    CHECK_EQ(inv.slot(items::kPrimary).state.reserve, 72);
    CHECK(!inv.refill());
    // Picking up the cola carries it; choosing a weapon puts it down.
    const items::Kind* cola = cat.find("weapon_cola_bottles");
    CHECK(inv.take(cola, &dropped));
    CHECK_EQ(inv.active(), items::kCarried);
    CHECK(inv.select(items::kPrimary, &dropped));
    CHECK(dropped.kind == cola);
    CHECK(inv.slot(items::kCarried).kind == nullptr);
    // Carried then used up (delivered): back to the last weapon.
    CHECK(inv.take(cola, &dropped));
    inv.consume();
    CHECK_EQ(inv.active(), items::kPrimary);
    // Pills: taken once; a second is refused.
    CHECK(inv.take(cat.find("weapon_pain_pills"), &dropped));
    CHECK(!inv.take(cat.find("weapon_pain_pills"), &dropped));
    CHECK_EQ(inv.active(), items::kPrimary);  // v0.62.8 an item never takes a gun's place in hand
    CHECK(inv.take(cat.find("weapon_melee", "fireaxe"), &dropped));
    CHECK_EQ(inv.active(), items::kPrimary);  // nor a melee weapon (weight 5)
    CHECK(inv.select(items::kSecondary, &dropped));
    CHECK(inv.take(cat.find("weapon_pistol_magnum"), &dropped));  // replaces what is in hand
    CHECK_EQ(inv.active(), items::kSecondary);
}

// v0.66.2 a flat floor at 0 without end, and a wall at x = `wall` that is as high as `high`.
struct Yard {
    float wall = 1e9f, high = 1e9f, water = -1e9f;
    int traces = 0;
    static float line(void* c, const float a[3], const float b[3], float n[3]) {
        Yard& y = *static_cast<Yard*>(c);
        ++y.traces;
        float best = 1.f;
        if (a[2] >= 0 && b[2] < 0) best = a[2] / (a[2] - b[2]), n[0] = n[1] = 0, n[2] = 1;
        if (a[0] < y.wall && b[0] >= y.wall) {
            const float f = (y.wall - a[0]) / (b[0] - a[0]);
            if (f < best && a[2] + (b[2] - a[2]) * f < y.high) best = f, n[0] = -1, n[1] = n[2] = 0;
        }
        return best;
    }
    static int wet(void* c, const float at[3], float deep, float* top) {
        const Yard& y = *static_cast<Yard*>(c);
        if (at[2] >= y.water) return 0;
        if (at[2] + deep <= y.water) return 2;
        *top = y.water;
        return 1;
    }
    fire::Ground ground() { return {this, line, wet, nullptr}; }
};

float farthest(const fire::Inferno& f) {
    float d = 0;
    for (int i = 0; i < f.count(); ++i) d = std::max(d, std::hypot(f.flame(i).pos[0], f.flame(i).pos[1]));
    return d;
}

// No two pieces nearer than the game lets them: 60 from the later one's spot to the earlier one's middle.
void check_apart(const fire::Inferno& f) {
    for (int i = 0; i < f.count(); ++i)
        for (int j = 0; j < i; ++j) {
            const float *p = f.flame(i).pos, *q = f.flame(j).pos;
            const float d = std::sqrt((p[0] - q[0]) * (p[0] - q[0]) + (p[1] - q[1]) * (p[1] - q[1]) + (p[2] - q[2] - 40.f) * (p[2] - q[2] - 40.f));
            CHECK(d >= 59.99f);
        }
}

TEST(a_fire_spreads_within_its_limits_and_burns_out) {
    const float at[3] = {0, 0, 0}, up[3] = {0, 0, 1};
    Yard yard;
    fire::Inferno f;
    CHECK(f.start(fire::kFire, at, up, nullptr, 7, yard.ground()));
    float full_at = -1;
    float t = 0;
    for (; t < 14.8f; t += 0.02f) {
        yard.traces = 0;
        f.update(0.02f, yard.ground());
        CHECK(yard.traces <= fire::kTraces + 7);  // the count is looked at before each piece
        if (full_at < 0 && f.count() == fire::kMaxFlames) full_at = t;
    }
    std::printf("  %d flames, the last after %.1f s, the farthest %.0f away\n", f.count(), full_at, farthest(f));
    CHECK_EQ(f.count(), fire::kMaxFlames);
    CHECK(full_at > 0 && full_at < 5.f);
    CHECK(farthest(f) <= 3 * fire::kFarthest + 1.f);  // three generations after the first
    check_apart(f);
    // v0.65.0 [Bin] CInferno: it burns the boxes within 60 of a flame's middle (40 up) that reach
    // into its own box; a player only with a clear line.
    auto at_x = [&](const fire::Inferno& q, float x, float z, fire::Inferno::LineFn line = nullptr) {
        const float mn[3] = {x - 16.f, -16.f, z}, mx[3] = {x + 16.f, 16.f, z + 72.f};
        return q.touches(mn, mx, line, nullptr);
    };
    CHECK(at_x(f, 0, 0));
    CHECK(!at_x(f, 600, 0));
    for (; t < 15.3f; t += 0.02f) f.update(0.02f, yard.ground());
    CHECK(!f.active());  // all of it at once, 15 s after it began
    // Nothing but walls: nothing spreads.
    fire::Inferno g;
    fire::Ground shut{nullptr, [](void*, const float*, const float*, float*) { return 0.f; }, nullptr, nullptr};
    CHECK(g.start(fire::kFire, at, up, nullptr, 7, shut));
    for (int i = 0; i < 300; ++i) g.update(0.01f, shut);
    CHECK_EQ(g.count(), 1);
    CHECK(at_x(g, 45, 0) && !at_x(g, 47, 0));         // one flame: its box is 30 wide each way
    CHECK(at_x(g, 0, 79) && !at_x(g, 0, 81));         // and 80 high
    CHECK(!at_x(g, 0, 0, [](void*, const float*, const float*) -> bool { return false; }));
    fire::Inferno h;
    CHECK(h.start(fire::kFire, at, up, nullptr, 7, shut));
    float sum = 0, first = -1;
    int ticks = 0;
    for (int i = 0; i < 100; ++i) {  // ten seconds
        h.update(0.1f, shut);
        const float d = h.burn();
        if (!h.bites()) continue;
        if (first < 0) first = d;
        sum += d;
        ++ticks;
    }
    std::printf("  ten seconds of one fire: %d ticks, first %.2f, %.0f damage in all\n", ticks, first, sum);
    CHECK(ticks >= 48 && ticks <= 51);
    CHECK(first < 1.f);
    CHECK(sum > 345.f && sum < 370.f);  // 40 a second, growing over the first two
}

// v0.66.2 [Bin] CInferno's own: what is thrown carries on along the floor; a wall keeps the first piece off.
TEST(a_molotov_burns_along_its_throw_and_not_through_walls) {
    const float at[3] = {0, 0, 0}, up[3] = {0, 0, 1};
    float ahead = 0;
    for (uint32_t seed = 1; seed <= 20; ++seed) {
        Yard yard;
        fire::Inferno f;
        const float push[3] = {700.f, 0, -400.f};
        CHECK(f.start(fire::kFire, at, up, push, seed, yard.ground()));
        for (int i = 0; i < 100; ++i) f.update(0.05f, yard.ground());
        float x = 0;
        for (int i = 0; i < f.count(); ++i) x += f.flame(i).pos[0];
        ahead += x / static_cast<float>(f.count()) / 20.f;
        check_apart(f);
        CHECK(farthest(f) <= fire::kMaxRange + 1.f);
    }
    std::printf("  thrown along x: its middle lies %.0f ahead\n", ahead);
    CHECK(ahead > 40.f);
    Yard yard;
    yard.wall = 60.f;
    const float on_wall[3] = {58.f, 0, 90.f}, away[3] = {-1, 0, 0};
    fire::Inferno f;
    CHECK(f.start(fire::kFire, on_wall, away, nullptr, 3, yard.ground()));
    CHECK_NEAR(f.origin()[0], 38.f, 1e-3f);  // inferno_surface_offset
    CHECK_NEAR(f.origin()[2], 90.f, 1e-3f);
    for (int i = 0; i < 100; ++i) f.update(0.05f, yard.ground());
    std::printf("  against a wall, 90 up: %d flames\n", f.count());
    CHECK(f.count() >= 2);
    for (int i = 0; i < f.count(); ++i) CHECK(f.flame(i).pos[0] < 60.f);
}

// v0.66.2 [Bin] CInsectSwarm: the Spitter's acid.
TEST(acid_spreads_piece_by_piece_and_lies_low) {
    const float at[3] = {0, 0, 0}, up[3] = {0, 0, 1};
    int least = 99, most = 0;
    float near_full = 0, wide = 0;
    for (uint32_t seed = 1; seed <= 40; ++seed) {
        Yard yard;
        fire::Inferno f;
        CHECK(f.start(fire::kAcid, at, up, nullptr, seed, yard.ground()));
        float t = 0, full = -1;
        for (; t < 6.8f; t += 1.f / 30.f) {
            f.update(1.f / 30.f, yard.ground());
            if (t < 0.15f) CHECK_EQ(f.count(), 1);  // it starts to spread 0.2 s after it landed
            if (full < 0 && f.count() == 10) full = t;
        }
        least = std::min(least, f.count());
        most = std::max(most, f.count());
        near_full += full / 40.f;
        wide += farthest(f) / 40.f;
        check_apart(f);
        for (; t < 7.2f; t += 1.f / 30.f) f.update(1.f / 30.f, yard.ground());
        CHECK(!f.active());
    }
    std::printf("  40 pools: %d to %d pieces, all there after %.1f s, the farthest %.0f away (mean)\n", least, most, near_full, wide);
    CHECK_EQ(least, 10);
    CHECK_EQ(most, 10);
    CHECK(near_full < 2.5f);
    // A survivor on a crate more than 20 above it is out of reach; a fire would burn them.
    fire::Ground shut{nullptr, [](void*, const float*, const float*, float*) { return 0.f; }, nullptr, nullptr};
    fire::Inferno f, g;
    CHECK(f.start(fire::kAcid, at, up, nullptr, 1, shut));
    CHECK(g.start(fire::kFire, at, up, nullptr, 1, shut));
    for (const float z : {0.f, 19.f, 21.f, 70.f}) {
        const float mn[3] = {-16, -16, z}, mx[3] = {16, 16, z + 72.f};
        CHECK(f.touches(mn, mx) == (z <= 20.f));
        CHECK(g.touches(mn, mx));
    }
    // On what moves, in a saferoom left behind, under a dead Spitter: two pieces.
    Yard yard;
    CHECK(f.start(fire::kAcid, at, up, nullptr, 5, yard.ground(), fire::kFewPieces));
    for (int i = 0; i < 150; ++i) f.update(0.04f, yard.ground());
    CHECK_EQ(f.count(), 2);
    // It lies on shallow water; in deep water there is none.
    yard.water = 40.f;
    CHECK(f.start(fire::kAcid, at, up, nullptr, 5, yard.ground()));
    CHECK_NEAR(f.origin()[2], 40.f, 1e-3f);
    yard.water = 70.f;
    CHECK(!f.start(fire::kAcid, at, up, nullptr, 5, yard.ground()));
    yard.water = 40.f;
    CHECK(!f.start(fire::kFire, at, up, nullptr, 5, yard.ground()));  // a fire: no more than 30 deep
}

// v0.66.2 a pool as a joined player's Vita has it: the host's pieces, nothing of its own, gone in time.
TEST(a_pool_shown_only) {
    const float at[3][3] = {{0, 0, 0}, {60, 0, 0}, {60, 60, 0}};
    fire::Inferno f;
    f.show(fire::kAcid, at, 2, 0.5f);
    const fire::Ground none;
    float t = 0.5f;
    bool bit = false;
    for (int k = 0; k < 20; ++k, t += 0.05f) f.update(0.05f, none), bit |= f.bites();
    CHECK_EQ(f.count(), 2);
    f.show(fire::kAcid, at, 3, t);  // the host's has one more
    CHECK_EQ(f.count(), 3);
    CHECK_NEAR(f.flame(2).pos[1], 60.f, 1e-6f);
    CHECK_NEAR(f.age(), 1.5f, 1e-4f);
    const float mn[3] = {-16, -16, 0}, mx[3] = {16, 16, 72};
    CHECK(f.touches(mn, mx));
    while (f.active() && t < 20.f) f.update(0.05f, none), bit |= f.bites(), t += 0.05f;
    CHECK(!bit);
    CHECK_NEAR(t, 7.f, 0.051f);
}

// v1.0.1 the 360's Y button ("lastinv") swaps the main weapon and the sidearm, whatever else was in hand in between.
TEST(down_on_the_ground_only_a_pistol_is_in_hand) {
    const items::Catalog& cat = catalog();
    if (cat.size() == 0) return;
    items::Inventory inv;
    items::Held dropped;
    // With a pistol: it comes in hand, nothing else can be chosen, and it stays in hand afterwards.
    inv.reset(cat);
    CHECK(!inv.go_down(cat, &dropped));  // it was in hand already
    CHECK(!inv.go_down(cat, &dropped));  // (asked every frame)
    CHECK(!inv.get_up());
    CHECK(inv.take(cat.find("weapon_rifle"), &dropped));
    CHECK(inv.take(cat.find("weapon_first_aid_kit"), &dropped));
    CHECK(inv.select(items::kKit, &dropped));
    CHECK(inv.go_down(cat, &dropped));
    CHECK(inv.down());
    CHECK(inv.current().kind == cat.find("weapon_pistol"));
    for (int s = 0; s < items::kSlots; ++s) CHECK(!inv.select(s, &dropped));
    CHECK(!inv.can_take(cat.find("weapon_pistol")));  // a second one can't be picked up now
    CHECK(inv.take(cat.find("weapon_pain_pills"), &dropped));  // handed to them: it goes into its place
    CHECK_EQ(inv.active(), items::kSecondary);
    CHECK(!inv.get_up());
    CHECK(!inv.down());
    CHECK(inv.current().kind == cat.find("weapon_pistol"));
    CHECK_EQ(inv.last(), items::kPrimary);
    // The Magnum counts as a pistol.
    CHECK(inv.take(cat.find("weapon_pistol_magnum"), &dropped));
    CHECK(inv.select(items::kPrimary, &dropped));
    inv.slot(items::kSecondary).state.clip = 3;
    CHECK(inv.go_down(cat, &dropped));
    CHECK(inv.current().kind == cat.find("weapon_pistol_magnum"));
    CHECK_EQ(inv.current().state.clip, 3);
    CHECK(!inv.get_up());
    // A melee weapon or the chainsaw is hidden: a full pistol is lent, and gone again afterwards.
    for (const items::Kind* k : {cat.find("weapon_melee", "fireaxe"), cat.find("weapon_chainsaw")}) {
        CHECK(k != nullptr);
        if (!k) continue;
        CHECK(inv.take(k, &dropped));
        if (k->cls == "weapon_chainsaw") inv.slot(items::kSecondary).state.clip = 7;
        for (int from : {items::kPrimary, items::kSecondary}) {
            if (inv.active() != from) CHECK(inv.select(from, &dropped));
            CHECK(inv.go_down(cat, &dropped));
            CHECK(inv.current().kind == cat.find("weapon_pistol"));
            CHECK_EQ(inv.current().state.clip, 15);
            CHECK(!inv.current().state.dual);
            CHECK(inv.get_up());
            CHECK(inv.current().kind == k);
            if (k->cls == "weapon_chainsaw") CHECK_EQ(inv.current().state.clip, 7);
        }
    }
    // A carried prop falls.
    CHECK(inv.take(cat.find("weapon_gascan"), &dropped));
    CHECK_EQ(inv.active(), items::kCarried);
    CHECK(inv.go_down(cat, &dropped));
    CHECK(dropped.kind == cat.find("weapon_gascan"));
    CHECK(inv.slot(items::kCarried).kind == nullptr);
    // A new round starts with nothing hidden.
    inv.reset(cat);
    CHECK(!inv.down());
    CHECK(!inv.get_up());
    CHECK(inv.current().kind == cat.find("weapon_pistol"));
}

// v1.0.6 what falls when they die, what a defibrillator leaves them, what they have after a rescue closet.
TEST(what_the_dead_leave_and_what_comes_back) {
    const items::Catalog& cat = catalog();
    if (cat.size() == 0) return;
    items::Inventory inv;
    items::Held dropped;
    std::vector<items::Held> fall;
    auto k = [&](const char* cls) { return cat.find(cls); };
    inv.reset(cat);
    for (const char* cls : {"weapon_rifle", "weapon_pistol", "weapon_pipe_bomb", "weapon_first_aid_kit", "weapon_pain_pills", "weapon_gascan"})
        CHECK(inv.take(k(cls), &dropped));
    inv.slot(items::kPrimary).state.clip = 20;
    inv.slot(items::kPrimary).state.reserve = 100;
    inv.slot(items::kPrimary).state.laser = true;
    CHECK(inv.slot(items::kSecondary).state.dual);
    inv.die(cat, &fall);
    CHECK_EQ(fall.size(), static_cast<size_t>(5));
    if (fall.size() == 5) {
        CHECK(fall[0].kind == k("weapon_rifle") && fall[0].state.clip == 20 && fall[0].state.reserve == 100 && fall[0].state.laser);
        CHECK(fall[1].kind == k("weapon_pipe_bomb") && fall[2].kind == k("weapon_first_aid_kit"));
        CHECK(fall[3].kind == k("weapon_pain_pills") && fall[4].kind == k("weapon_gascan"));
    }
    // A defibrillator: one pistol, full, and nothing else.
    CHECK(inv.current().kind == k("weapon_pistol") && !inv.current().state.dual && inv.current().state.clip == 15);
    for (int s = 0; s < items::kSlots; ++s) CHECK(s == items::kSecondary || !inv.slot(s).kind);
    // A rescue: the submachine gun for the rifle.
    inv.rescued(cat, false);
    CHECK(inv.slot(items::kPrimary).kind == k("weapon_smg") && inv.active() == items::kPrimary);
    CHECK(inv.slot(items::kPrimary).state.clip == 50 && inv.slot(items::kPrimary).state.reserve == 650 && !inv.slot(items::kPrimary).state.laser);
    CHECK(inv.slot(items::kSecondary).kind == k("weapon_pistol") && !inv.slot(items::kSecondary).state.dual);
    CHECK(!inv.slot(items::kKit).kind && !inv.slot(items::kPills).kind && !inv.slot(items::kThrowable).kind);

    // Down with a melee weapon hidden: it is theirs again after a defibrillator, but not after a rescue.
    const items::Kind* axe = cat.find("weapon_melee", "fireaxe");
    CHECK(axe != nullptr);
    inv.reset(cat);
    CHECK(inv.take(axe, &dropped));
    inv.go_down(cat, &dropped);
    CHECK(inv.current().kind == k("weapon_pistol"));
    fall.clear();
    inv.die(cat, &fall);
    CHECK(fall.empty() && !inv.down());
    CHECK(inv.current().kind == axe);
    inv.rescued(cat, false);  // no first weapon before, none now
    CHECK(inv.current().kind == k("weapon_pistol") && !inv.slot(items::kPrimary).kind);
    // The Magnum stays, a throwable that has left the hand does not fall.
    CHECK(inv.take(k("weapon_pistol_magnum"), &dropped) && inv.take(k("weapon_molotov"), &dropped));
    CHECK(inv.select(items::kThrowable, &dropped));
    inv.consume();
    inv.die(cat, &fall);
    CHECK(fall.empty() && inv.current().kind == k("weapon_pistol_magnum") && !inv.slot(items::kThrowable).kind);

    // What each first weapon becomes, and how much there is for it.
    struct Case { const char* had; int clip, reserve; const char* after; int rounds; };
    static const Case kCases[] = {
        {"weapon_rifle_ak47", 1, 0, "weapon_smg", 650},          {"weapon_rifle_desert", 1, 0, "weapon_smg", 650},
        {"weapon_hunting_rifle", 1, 0, "weapon_smg", 650},       {"weapon_sniper_military", 1, 0, "weapon_smg", 650},
        {"weapon_autoshotgun", 1, 0, "weapon_pumpshotgun", 72},  {"weapon_shotgun_spas", 1, 0, "weapon_pumpshotgun", 72},
        {"weapon_grenade_launcher", 1, 2, "weapon_pumpshotgun", 72},
        {"weapon_smg", 10, 200, "weapon_smg", 210},              {"weapon_smg_silenced", 0, 0, "weapon_smg_silenced", 0},
        {"weapon_smg", 50, 640, "weapon_smg", 650},              {"weapon_shotgun_chrome", 3, 9, "weapon_shotgun_chrome", 12},
        {"weapon_rifle_m60", 70, 0, "weapon_rifle_m60", 0},
    };
    for (const Case& c : kCases) {
        CHECK(k(c.had) != nullptr);
        if (!k(c.had)) continue;
        for (bool bare : {false, true}) {
            inv.reset(cat);
            CHECK(inv.take(k(c.had), &dropped));
            inv.slot(items::kPrimary).state.clip = c.clip;
            inv.slot(items::kPrimary).state.reserve = c.reserve;
            inv.die(cat, &fall);
            inv.rescued(cat, bare);
            const items::Held& h = inv.slot(items::kPrimary);
            if (bare) {
                CHECK(!h.kind && inv.current().kind == k("weapon_pistol"));
                continue;
            }
            CHECK(h.kind == k(c.after));
            CHECK_EQ(h.state.reserve, c.rounds);
            if (h.kind) CHECK_EQ(h.state.clip, h.kind->gun.clip_size);
        }
    }
    inv.reset(cat);  // a new round knows nothing of it
    inv.rescued(cat, false);
    CHECK(!inv.slot(items::kPrimary).kind);
}

// v1.0.6 a player takes a bot's place, or a bot a player's: all that is theirs goes along.
TEST(what_is_theirs_goes_along) {
    const items::Catalog& cat = catalog();
    if (cat.size() == 0) return;
    auto k = [&](const char* cls) { return cat.find(cls); };
    items::Inventory a, b;
    items::Held dropped;
    a.reset(cat);
    b.reset(cat);
    for (const char* cls : {"weapon_rifle", "weapon_pistol", "weapon_pipe_bomb", "weapon_first_aid_kit", "weapon_pain_pills"}) CHECK(a.take(k(cls), &dropped));
    a.slot(items::kPrimary).state.clip = 20;
    a.slot(items::kPrimary).state.reserve = 100;
    a.slot(items::kPrimary).state.laser = true;
    if (a.active() != items::kPrimary) CHECK(a.select(items::kPrimary, &dropped));
    b.set_whole(a.whole());
    CHECK_EQ(b.active(), items::kPrimary);
    for (int s = 0; s < items::kSlots; ++s) CHECK(b.slot(s).kind == a.slot(s).kind);
    CHECK(b.current().state.clip == 20 && b.current().state.reserve == 100 && b.current().state.laser);
    CHECK(b.slot(items::kSecondary).state.dual);
    // With a gas can in the arms.
    CHECK(a.take(k("weapon_gascan"), &dropped));
    b.set_whole(a.whole());
    CHECK(b.active() == items::kCarried && b.current().kind == k("weapon_gascan"));
    // Down, with a pistol lent: their own weapon goes along, and they are down again by themselves.
    const items::Kind* axe = cat.find("weapon_melee", "fireaxe");
    CHECK(axe != nullptr);
    a.reset(cat);
    CHECK(a.take(axe, &dropped));
    a.go_down(cat, &dropped);
    CHECK(a.current().kind == k("weapon_pistol"));
    const items::Inventory::Whole w = a.whole();
    CHECK(w.slot[items::kSecondary].kind == axe);
    b.set_whole(w);
    CHECK(!b.down() && b.current().kind == axe);
    CHECK(b.go_down(cat, &dropped) && b.current().kind == k("weapon_pistol"));
    CHECK(b.get_up() && b.current().kind == axe);
    // Dead: what the rescue will give them is known to whoever has them then.
    std::vector<items::Held> fall;
    a.reset(cat);
    CHECK(a.take(k("weapon_smg"), &dropped));
    a.slot(items::kPrimary).state.reserve = 200;
    a.slot(items::kPrimary).state.clip = 10;
    a.die(cat, &fall);
    b.set_whole(a.whole());
    b.rescued(cat, false);
    CHECK(b.slot(items::kPrimary).kind == k("weapon_smg") && b.slot(items::kPrimary).state.reserve == 210);
    // Nothing that is there is in hand: what there is.
    items::Inventory::Whole odd;
    odd.slot[items::kPrimary] = b.slot(items::kPrimary);
    odd.active = items::kPills;
    b.set_whole(odd);
    CHECK(b.active() == items::kPrimary && b.current().kind == k("weapon_smg"));
    odd.active = 77;
    b.set_whole(odd);
    CHECK_EQ(b.active(), items::kPrimary);
}

TEST(the_last_weapon_button_swaps_the_two_weapons) {
    const items::Catalog& cat = catalog();
    if (cat.size() == 0) return;
    items::Inventory inv;
    inv.reset(cat);
    items::Held dropped;
    CHECK_EQ(inv.last(), items::kSecondary);  // only the pistol: nothing to change to
    CHECK(inv.take(cat.find("weapon_rifle"), &dropped));
    CHECK_EQ(inv.active(), items::kPrimary);
    for (int want : {items::kSecondary, items::kPrimary, items::kSecondary, items::kPrimary}) {  // to and fro
        CHECK_EQ(inv.last(), want);
        CHECK(inv.select(inv.last(), &dropped));
    }
    CHECK(inv.take(cat.find("weapon_pain_pills"), &dropped));
    CHECK(inv.take(cat.find("weapon_molotov"), &dropped));
    CHECK(inv.take(cat.find("weapon_first_aid_kit"), &dropped));
    CHECK_EQ(inv.active(), items::kPrimary);
    // From a throwable, the kit or the pills it goes to the sidearm, then to and fro between the two weapons again. (In 1.0.0 it went
    // to and fro between the item and one weapon, and the other could not be reached any more.)
    for (int item : {items::kThrowable, items::kKit, items::kPills}) {
        for (int from : {items::kPrimary, items::kSecondary}) {
            if (inv.active() != from) CHECK(inv.select(from, &dropped));
            CHECK(inv.select(item, &dropped));
            for (int want : {items::kSecondary, items::kPrimary, items::kSecondary}) {
                CHECK_EQ(inv.last(), want);
                CHECK(inv.select(inv.last(), &dropped));
            }
        }
    }
    // Taken out one after the other, too.
    CHECK(inv.select(items::kPrimary, &dropped));
    CHECK(inv.select(items::kKit, &dropped));
    CHECK(inv.select(items::kThrowable, &dropped));
    CHECK_EQ(inv.last(), items::kSecondary);
    // Used up: the main weapon comes in hand, not the kit that was there before the molotov, nor the pistol.
    inv.consume();
    CHECK_EQ(inv.active(), items::kPrimary);
    CHECK_EQ(inv.last(), items::kSecondary);
    CHECK(inv.select(items::kSecondary, &dropped));
    CHECK(inv.select(items::kKit, &dropped));
    inv.consume();
    CHECK_EQ(inv.active(), items::kPrimary);
    CHECK_EQ(inv.last(), items::kSecondary);
    // A main weapon without any ammunition is passed over: after the pills it is the pistol, and the button finds nothing else.
    inv.slot(items::kPrimary).state.clip = 0;
    inv.slot(items::kPrimary).state.reserve = 0;
    CHECK(inv.select(items::kPills, &dropped));
    inv.consume();
    CHECK_EQ(inv.active(), items::kSecondary);
    CHECK_EQ(inv.last(), items::kSecondary);
    inv.slot(items::kPrimary).state.reserve = 30;  // ammunition found
    CHECK_EQ(inv.last(), items::kPrimary);
    // A carried prop is put down for the sidearm; one that is delivered leaves what was in hand before.
    CHECK(inv.take(cat.find("weapon_cola_bottles"), &dropped));
    CHECK_EQ(inv.active(), items::kCarried);
    CHECK_EQ(inv.last(), items::kSecondary);
    CHECK(inv.select(inv.last(), &dropped));
    CHECK(dropped.kind == cat.find("weapon_cola_bottles"));
    for (int from : {items::kPrimary, items::kSecondary}) {
        if (inv.active() != from) CHECK(inv.select(from, &dropped));
        CHECK(inv.take(cat.find("weapon_cola_bottles"), &dropped));
        inv.consume();
        CHECK_EQ(inv.active(), from);
    }
    // A blade or an axe never runs out.
    CHECK_EQ(inv.active(), items::kSecondary);
    CHECK(inv.take(cat.find("weapon_melee", "fireaxe"), &dropped));
    CHECK_EQ(inv.last(), items::kPrimary);
    CHECK(inv.select(items::kPrimary, &dropped));
    CHECK_EQ(inv.last(), items::kSecondary);
}

TEST_MAIN()
