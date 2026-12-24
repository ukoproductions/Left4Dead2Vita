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

// v0.44: a fire on flat open ground spreads to its [Bin] limits and burns out.
TEST(a_fire_spreads_within_its_limits_and_burns_out) {
    fire::Inferno f;
    const float at[3] = {0, 0, 0};
    f.start(at, 7);
    auto flat = [](void*, const float*, const float to[3], float out[3]) -> bool {
        out[0] = to[0];
        out[1] = to[1];
        out[2] = 0;
        return true;
    };
    int most = 0;
    for (int i = 0; i < 600; ++i) {  // 6 s
        f.update(0.01f, flat, nullptr);
        if (f.live() > most) most = f.live();
    }
    std::printf("  %d flames after 6 s (most %d)\n", f.live(), most);
    CHECK(most > 8 && most <= fire::kMaxFlames);
    float far = 0;
    for (int i = 0; i < fire::kMaxFlames; ++i) {
        if (!f.flame(i).alive) continue;
        const float d = std::sqrt(f.flame(i).pos[0] * f.flame(i).pos[0] + f.flame(i).pos[1] * f.flame(i).pos[1]);
        if (d > far) far = d;
        for (int j = 0; j < i; ++j)
            if (f.flame(j).alive) {
                const float dx = f.flame(i).pos[0] - f.flame(j).pos[0], dy = f.flame(i).pos[1] - f.flame(j).pos[1];
                CHECK(dx * dx + dy * dy >= fire::kSpacing * fire::kSpacing * 0.94f);
            }
    }
    CHECK(far <= fire::kSpacing * fire::kMaxDepth + 1.f);
    // v0.65.0 [Bin] CInferno: it burns the boxes within 60 of a flame's middle (40 up) that reach
    // into its own box; a player only with a clear line.
    auto at_x = [&](const fire::Inferno& q, float x, float z, fire::Inferno::LineFn line = nullptr) {
        const float mn[3] = {x - 16.f, -16.f, z}, mx[3] = {x + 16.f, 16.f, z + 72.f};
        return q.touches(mn, mx, line, nullptr);
    };
    CHECK(at_x(f, 0, 0));
    CHECK(!at_x(f, 600, 0));
    // A wall: nothing spreads.
    fire::Inferno g;
    g.start(at, 7);
    auto wall = [](void*, const float*, const float*, float*) -> bool { return false; };
    for (int i = 0; i < 300; ++i) g.update(0.01f, wall, nullptr);
    CHECK_EQ(g.live(), 1);
    CHECK(at_x(g, 45, 0) && !at_x(g, 47, 0));         // one flame: its box is 30 wide each way
    CHECK(at_x(g, 0, 79) && !at_x(g, 0, 81));         // and 80 high
    CHECK(!at_x(g, 0, 0, [](void*, const float*, const float*) -> bool { return false; }));
    {
        fire::Inferno h;
        h.start(at, 7);
        float sum = 0, first = -1;
        int ticks = 0;
        for (int i = 0; i < 100; ++i) {  // ten seconds
            const float d = h.tick(0.1f);
            if (d <= 0) continue;
            if (first < 0) first = d;
            sum += d;
            ++ticks;
        }
        std::printf("  ten seconds of one fire: %d ticks, first %.2f, %.0f damage in all\n", ticks, first, sum);
        CHECK(ticks >= 49 && ticks <= 51);
        CHECK(first < 1.f);
        CHECK(sum > 355.f && sum < 370.f);  // 40 a second, growing over the first two
    }
    for (int i = 0; i < 2000; ++i) f.update(0.01f, flat, nullptr);  // 20 s more: past every lifetime
    CHECK(!f.active());
}

TEST_MAIN()
