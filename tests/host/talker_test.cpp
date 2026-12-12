// v0.43: the response system (source/game/talker.*) on the game's own talker files, read from
// the local install through the game file system.
#include <cstdio>
#include <cstring>
#include <string>

#include "gamefs.h"
#include "talker.h"
#include "test.h"

#ifndef L4D2_GAME_DIR
#error "L4D2_GAME_DIR must be defined"
#endif

namespace {
gamefs::GameFS* g_fs = nullptr;
bool read_game(const std::string& path, std::string* text) {
    std::vector<uint8_t> b;
    if (!g_fs || !g_fs->read(path, b)) return false;
    text->assign(b.begin(), b.end());
    return true;
}
bool load(talker::System& t) {
    static gamefs::GameFS fs;
    static bool mounted = false;
    if (!mounted) {
        std::string err;
        if (!fs.mount_gameinfo(L4D2_GAME_DIR, "left4dead2", &err)) return false;
        mounted = true;
    }
    g_fs = &fs;
    t.log = [](const char* l) { std::printf("  %s\n", l); };
    return t.load(read_game, {"scripts/talker/response_rules.txt", "scripts/talker/terror_player.txt"});
}
talker::Facts base(const char* cpt, const char* who) {
    return {{"concept", cpt}, {"Who", who}, {"name", who}, {"map", "c1m2_streets"}, {"gamemode", "coop"}};
}
}  // namespace

TEST(loads_the_game_talker_files) {
    talker::System t;
    if (!load(t)) { std::printf("  SKIP: no game install\n"); return; }
    std::printf("  %zu criteria, %zu rules, %zu responses\n", t.criteria(), t.rules(), t.responses());
    CHECK(t.rules() > 5000);
    CHECK(t.responses() > 10000);
}

TEST(c1m2_intercom_whitaker_answers_and_opens_the_door) {
    talker::System t;
    if (!load(t)) { std::printf("  SKIP: no game install\n"); return; }
    t.verbose = true;
    talker::Facts f = base("C1M2GunRoomDoor", "orator");
    f.push_back({"WhoDidIt", "Gambler"});
    talker::Line l;
    CHECK(t.speak("orator", f, &l));
    std::printf("  rule %s: %s; fire %s.%s at %.1f; then %s %s\n", l.rule.c_str(), l.what.c_str(), l.fire_target.c_str(), l.fire_input.c_str(),
                l.fire_delay, l.then_who.c_str(), l.then_concept.c_str());
    CHECK(l.scene);
    CHECK(l.what.find("Whitaker_ComeUpStairs") != std::string::npos);
    // The coop rule's lines open the door through relay_gunshop_door or chain to the longer talk.
    CHECK((l.has_fire && l.fire_target == "relay_gunshop_door") || (l.has_then && l.then_who == "orator"));
    // The rule's contexts: world _auto_Button1 = 1 for good: it does not answer twice.
    CHECK_EQ(t.context("", "_auto_Button1"), std::string("1"));
    talker::Line again;
    CHECK(!t.speak("orator", f, &again) || again.rule != l.rule);
}

TEST(talk_context_expires) {
    talker::System t;
    t.set_context("", "Talk", "1", 2.f);
    CHECK_EQ(t.context("", "Talk"), std::string("1"));
    t.advance(2.5f);
    CHECK_EQ(t.context("", "Talk"), std::string(""));
}

TEST(scene_table) {
    talker::Scenes s;
    const char* txt = "\"scenes/npcs/Whitaker_ComeUpStairs01.vcd\" 7772 Whitaker_ComeUpstairs01\n\"scenes/x.vcd\" 1000 a b\n";
    CHECK(s.load(txt, std::strlen(txt)));
    const talker::Scenes::Scene* sc = s.find("SCENES\\npcs\\whitaker_comeupstairs01.vcd");
    CHECK(sc != nullptr);
    if (sc) {
        CHECK(sc->seconds > 7.7f && sc->seconds < 7.8f);
        CHECK_EQ(sc->sounds.size(), size_t(1));
    }
}

TEST_MAIN()
