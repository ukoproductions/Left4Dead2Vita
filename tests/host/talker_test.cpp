// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.43: the response system (source/game/talker.*) on the game's own talker files, read from
// the local install through the game file system.
#include <cstdio>
#include <cstring>
#include <map>
#include <string>

#include "asks.h"
#include "expresser.h"
#include "gamefs.h"
#include "map_notes.h"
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

// v0.63.3: queries look only at the rules of their concept (and those with none). Against the
// full scan, on the game's files: the same line, rule and group, and the same random state after.
TEST(concept_index_answers_like_the_full_scan) {
    talker::System a, b;
    if (!load(a) || !load(b)) { std::printf("  SKIP: no game install\n"); return; }
    a.log = b.log = nullptr;
    b.set_reference_scan(true);
    const char* concepts[] = {"PlayerHealing", "PlayerReviveFriend", "RevivedByFriend", "SurvivorWasPounced", "PlayerGrabbedByTongue",
                              "PlayerChoke", "HealedByFriend", "RelaxedSigh", "PlayerIncapacitated", "PlayerReloading", "PlayerWarnBoomer",
                              "PlayerWarnHunter", "PlayerSpotPills", "PlayerLaugh", "PlayerNiceShot", "PlayerHurrah", "Idle", "NoSuchConcept",
                              "playerhealing", "C1M2FirstOutside", "PlayerAlsoWarnTank", "PlayerKillThanks"};
    const char* who[] = {"Gambler", "Producer", "Coach", "Mechanic", "NamVet", "TeenGirl", "Biker", "Manager"};
    uint32_t r = 99;
    auto rnd = [&]() {
        r ^= r << 13;
        r ^= r >> 17;
        r ^= r << 5;
        return r;
    };
    int answered = 0, differ = 0;
    for (int i = 0; i < 3000; ++i) {
        const char* w = who[rnd() % 8];
        talker::Facts f = base(concepts[rnd() % (sizeof concepts / sizeof *concepts)], w);
        for (const char* k : {"InCombat", "InSafeSpot", "Incapacitated", "HasFirstAidKit", "TankActive", "InStartArea"}) f.push_back({k, rnd() % 3 ? "0" : "1"});
        f.push_back({"health", std::to_string(rnd() % 100)});
        f.push_back({"DistToClosestSurvivor", std::to_string(rnd() % 1000)});
        talker::Line la, lb;
        const bool ra = a.speak(w, f, &la), rb = b.speak(w, f, &lb);
        answered += ra;
        if (ra != rb || la.rule != lb.rule || la.what != lb.what || la.group != lb.group || a.rng != b.rng) ++differ;
        a.advance(0.4f);
        b.advance(0.4f);
    }
    std::printf("  3000 queries, %d answered, %d differ\n", answered, differ);
    CHECK(answered > 300);
    CHECK_EQ(differ, 0);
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

// v0.66.0 the scenes that maps play themselves.
TEST(scene_table_of_the_maps) {
    talker::Scenes s;
    const char* txt = "// sndconv\n\"scenes/plain.vcd\" 1000/900 a@0@Coach\n\"scenes/intro.vcd\" 2000/0 =orator !1@2000@orator\n\"scenes/none.vcd\" -1\n"
                      "\"scenes/chat.vcd\" 5000/4000 =Biker =Manager LineB@1500@Manager !3@700 LineA@200@Biker\n";
    CHECK(s.load(txt, std::strlen(txt)));
    mapscene::Info i;
    CHECK(!s.map_scene("scenes/plain.vcd", &i));  // nobody's map plays it
    CHECK(s.map_scene("scenes\\Intro.vcd", &i));
    CHECK(!i.missing && i.seconds == 2.f && i.cast.size() == 1 && i.events.size() == 1 && i.events[0].output == 1 && i.events[0].at == 2.f && i.events[0].actor == "orator");
    CHECK(s.map_scene("scenes/none.vcd", &i) && i.missing);
    CHECK(s.find("scenes/none.vcd") == nullptr);
    CHECK(s.map_scene("scenes/chat.vcd", &i));
    CHECK(!i.missing && i.cast.size() == 2 && i.events.size() == 3);
    if (i.events.size() == 3) {
        CHECK(i.events[0].sound == "LineA" && i.events[0].actor == "Biker" && i.events[0].output == 0);
        CHECK(i.events[1].output == 3 && i.events[1].actor.empty());
        CHECK(i.events[2].sound == "LineB");
    }
    const talker::Scenes::Scene* sc = s.find("scenes/chat.vcd");
    CHECK(sc && sc->sounds.size() == 2 && sc->speech == 4.f);
}

// v0.63.0: who may speak (source/game/expresser.*), on small rules of this test's own.
namespace {
const char* kRules = R"(
criterion "IsA" "Who" "a" "required"
criterion "IsB" "Who" "b" "required"
criterion "IsC" "Who" "c" "required"
criterion "ConTalk" "Concept" "Talk" "required"
criterion "ConHurt" "Concept" "Hurt" "required"
criterion "ConAsk" "Concept" "Ask" "required"
criterion "ConReply" "Concept" "Reply" "required"
criterion "ConOver" "Concept" "Over" "required"
criterion "IsNotSpeaking" "speaking" "0" "required"
criterion "Near" "dist_from_issuer" "<500" weight 5
response TalkA { scene "a_talk.vcd" }
response HurtA { scene "a_hurt.vcd" }
response AskA { scene "a_ask.vcd" then any Reply told:yes 0.5 }
response OverA { scene "a_ask.vcd" then b Reply told:yes -0.4 }
response ReplyB { scene "b_reply.vcd" }
response ReplyC { scene "c_reply.vcd" }
rule TalkA
{
 criteria ConTalk IsA IsNotSpeaking
 Response TalkA
}
rule HurtA
{
 criteria ConHurt IsA
 Response HurtA
}
rule AskA
{
 criteria ConAsk IsA
 Response AskA
}
rule OverA
{
 criteria ConOver IsA
 Response OverA
}
rule ReplyB
{
 criteria ConReply IsB Near
 Response ReplyB
}
rule ReplyC
{
 criteria ConReply IsC Near
 Response ReplyC
}
)";
struct Stage : talker::Cast {
    struct One { std::string name; float x; bool alive = true; };
    std::vector<One> all{{"a", 0}, {"b", 1000}, {"c", 300}};
    std::vector<std::string> said;
    std::vector<int> cut;
    void speakers(std::vector<int>* ids) override { for (size_t i = 0; i < all.size(); ++i) ids->push_back(static_cast<int>(i)); }
    int find(const std::string& n) override { for (size_t i = 0; i < all.size(); ++i) if (all[i].name == n) return static_cast<int>(i); return talker::kNobody; }
    std::string name(int id) override { return all[static_cast<size_t>(id)].name; }
    bool alive(int id) override { return all[static_cast<size_t>(id)].alive; }
    bool position(int id, float o[3]) override { o[0] = all[static_cast<size_t>(id)].x; o[1] = o[2] = 0; return true; }
    void facts(int id, talker::Facts* f) override { f->push_back({"Who", name(id)}); }
    bool length(const talker::Line&, float* scene, float* speech) override { *scene = 3; *speech = 2; return true; }
    void start(int, const talker::Line& l) override { said.push_back(l.what); }
    void stop(int id) override { cut.push_back(id); }
    void fire(const talker::Line&) override {}
};
bool small(talker::System& t) {
    return t.load([](const std::string&, std::string* text) { *text = kRules; return true; }, {"rules.txt"});
}
}  // namespace

TEST(a_speaker_says_one_line_at_a_time) {
    talker::System t;
    CHECK(small(t));
    Stage st;
    talker::Speech sp(t, st);
    sp.update(10);
    CHECK(sp.say(0, "Talk", {}));
    CHECK(!sp.say(0, "Talk", {}));  // its rule asks IsNotSpeaking
    sp.update(11);
    CHECK(!sp.say(0, "Talk", {}));
    CHECK(!sp.say(0, "Hurt", {}, 0));  // a lower priority does not cut a line off
    CHECK_EQ(st.said.size(), size_t(1));
    CHECK(st.cut.empty());
    CHECK(sp.say(0, "Hurt", {}, 1));  // an equal one does, and the old line stops
    CHECK_EQ(st.cut.size(), size_t(1));
    sp.update(13.5);
    CHECK(sp.speaking(0));  // to the end of the scene, past its last sound
    sp.update(14.5);
    CHECK(sp.say(0, "Talk", {}));
    st.all[0].alive = false;
    sp.update(14.6);
    CHECK_EQ(st.cut.size(), size_t(2));
    CHECK(!sp.say(0, "Hurt", {}));
}

TEST(one_best_survivor_answers_after_the_line) {
    talker::System t;
    CHECK(small(t));
    Stage st;
    talker::Speech sp(t, st);
    sp.update(1);
    CHECK(sp.say(0, "Ask", {}));
    sp.update(3.4);  // 2 s of speech and 0.5 after it
    CHECK_EQ(st.said.size(), size_t(1));
    sp.update(3.6);
    CHECK_EQ(st.said.size(), size_t(2));
    CHECK(st.said.back() == "c_reply.vcd");  // c stands near, and scores best
    sp.update(10);
    st.all[1].x = st.all[2].x = 5000;  // nobody within 1800 units
    CHECK(sp.say(0, "Ask", {}));
    sp.update(13);
    CHECK_EQ(st.said.size(), size_t(3));
    sp.update(20);
    CHECK(sp.say(0, "Over", {}));  // a negative delay counts from the line's start, to one by name
    sp.update(20.5);
    CHECK_EQ(st.said.size(), size_t(5));
    CHECK(st.said.back() == "b_reply.vcd");
}

TEST(a_cut_off_speaker_loses_their_queued_lines) {
    talker::System t;
    CHECK(small(t));
    Stage st;
    talker::Speech sp(t, st);
    sp.update(1);
    CHECK(sp.say(1, "Reply", {}));
    CHECK(sp.say(0, "Over", {}));  // queues a Reply of b's at 1.4
    sp.update(1.2);
    CHECK(sp.say(1, "Reply", {}));  // b cuts in with another line: the queued one goes
    sp.update(2);
    CHECK_EQ(st.said.size(), size_t(3));
}

// v1.0.6 maps/<map>_commentary.txt: what the game makes of it without the commentary.
TEST(map_notes_give_remarks_and_updates_only) {
    const char* txt = R"("commentary"
{
	"trackinfo"
	{
		"title"	"x"
	}
	"entity"
	{
		"classname"	"point_commentary_node"
		"origin"	"1 2 3"
	}
	"entity"
	{
		"classname"	"info_remarkable"
		"origin"	"-10 20.5 30"
		"contextsubject"	"WorldC1M2Test"
	}
	"entity"
	{
		"classname"	"env_player_blocker"
		"origin"	"4 5 6"
		"mapupdate"	"1"
		"BlockType"	"0"
		"connections"
		{
			"OnUser1"	"!self,Kill,,0,-1"
		}
		"editor"
		{
			"color"	"1 1 1"
		}
	}
	"entity"
	{
		"classname"	"env_player_blocker"
		"origin"	"7 8 9"
		"mapupdate"	"0"
	}
}
)";
    std::vector<std::pair<std::string, std::string>> got;
    CHECK_EQ(mapnotes::read(txt, strlen(txt), [&](const std::string& c, const std::string& k) { got.push_back({c, k}); }), 2);
    CHECK_EQ(got.size(), size_t(2));
    if (got.size() == 2) {
        CHECK_EQ(got[0].first, std::string("info_remarkable"));
        CHECK_EQ(mapnotes::value(got[0].second, "contextsubject"), std::string("WorldC1M2Test"));
        CHECK_EQ(mapnotes::value(got[0].second, "origin"), std::string("-10 20.5 30"));
        CHECK_EQ(got[1].first, std::string("env_player_blocker"));
        CHECK_EQ(mapnotes::value(got[1].second, "OnUser1"), std::string("!self,Kill,,0,-1"));
        CHECK_EQ(mapnotes::value(got[1].second, "color"), std::string());
        CHECK_EQ(mapnotes::value(got[1].second, "nothing"), std::string());
    }
    // Cut off anywhere, or no such text at all: no crash, and never more than there is.
    for (size_t n = 0; n < strlen(txt); ++n) CHECK(mapnotes::read(txt, n, [](const std::string&, const std::string&) {}) <= 2);
    const char bad[] = "\"\"\"{{{}}}\\\\\"entity\"{\"classname\"";
    CHECK_EQ(mapnotes::read(bad, sizeof bad - 1, [](const std::string&, const std::string&) {}), 0);
}

TEST(map_notes_of_the_game) {
    talker::System t;
    if (!load(t)) { std::printf("  SKIP: no game install\n"); return; }
    int remarks = 0, updates = 0, maps = 0, answered = 0;
    t.log = nullptr;
    for (const std::string& m : g_fs->map_names()) {
        std::string text;
        if (!read_game("maps/" + m + "_commentary.txt", &text)) continue;
        ++maps;
        mapnotes::read(text.data(), text.size(), [&](const std::string& c, const std::string& k) {
            if (c != "info_remarkable") {
                ++updates;
                return;
            }
            ++remarks;
            // Somebody has a line for it: the original survivors or the others.
            bool any = false;
            for (const char* who : {"Gambler", "Producer", "Coach", "Mechanic", "NamVet", "TeenGirl", "Biker", "Manager"}) {
                // As the game asks it (source/app/talk_feed.cpp): four well survivors on the way, no fight.
                talker::Facts f = base("TLK_REMARK", who);
                f[3].value = m;
                f.push_back({"Subject", mapnotes::value(k, "contextsubject")});
                f.push_back({"Distance", "99"});
                for (const auto& x : std::vector<std::pair<const char*, const char*>>{
                         {"classname", "player"}, {"Team", "Survivor"}, {"Incapacitated", "0"}, {"IsIncapacitated", "0"}, {"HangingFromLedge", "0"},
                         {"PounceVictim", "0"}, {"HangingFromTongue", "0"}, {"BeingJockeyed", "0"}, {"BeingHealed", "0"}, {"Coughing", "0"}, {"InCombat", "0"},
                         {"InCombatMusic", "0"}, {"InStartArea", "0"}, {"InCheckpoint", "0"}, {"InSafeSpot", "0"}, {"InBattlefield", "0"}, {"TankActive", "0"},
                         {"NumberOfTeamAlive", "4"}, {"NumberOfTeamIncapacitated", "0"}, {"DistToClosestSurvivor", "100"}, {"TimeSinceGroupInCombat", "60"},
                         {"TimeSinceCombat", "60"}, {"health", "100"}, {"HealthFrac", "1"}, {"speaking", "0"}})
                    f.push_back({x.first, x.second});
                for (const char* o : {"Gambler", "Producer", "Coach", "Mechanic", "NamVet", "TeenGirl", "Biker", "Manager"}) {
                    f.push_back({std::string("Is") + o + "Alive", "1"});
                    f.push_back({std::string("DistTo") + o, "100"});
                }
                talker::Line l;
                any = any || t.speak(who, f, &l);
            }
            answered += any;
            t.advance(120.f);  // whoever speaks holds the others back for a while (the rules' "WorldTalk")
        });
    }
    std::printf("  %d maps, %d remarks (%d with a line), %d updates\n", maps, remarks, answered, updates);
    CHECK_EQ(maps, 56);
    CHECK_EQ(remarks, 730);
    CHECK_EQ(updates, 231);
    CHECK(answered > 300);
}

// v1.0.6 what a joined player's survivor asks for: every kind there and back, and nothing else gets through.
TEST(asks_there_and_back) {
    std::string c;
    talker::Facts f;
    for (const asks::Kind& k : asks::kKinds) {
        talker::Facts in = {{"other", "1"}};
        if (k.fact) in.push_back({k.fact, "FirstAidKit"});
        if (k.look) in.push_back({"smartlooktype", "auto"});
        const std::string w = asks::write(k.concept, in);
        CHECK(!w.empty() && w.size() < 96);
        CHECK(asks::read(w.c_str(), &c, &f));
        CHECK_EQ(c, std::string(k.concept));
        CHECK_EQ(f.size(), size_t((k.fact ? 1 : 0) + (k.look ? 1 : 0)));
        for (const talker::Fact& x : f) CHECK(x.key == "smartlooktype" ? x.value == "auto" : k.fact && x.key == k.fact && x.value == "FirstAidKit");
        CHECK(asks::read(k.concept, &c, &f) && f.empty());  // as a player on 1.0.5 asks
    }
    CHECK(asks::write("PlayerHurrah", {}).empty());
    for (const char* bad : {"", ":", "PlayerHurrah", "PlayerLook2", "playerlook", "EatPills:x", "EatPills::auto", "PlayerLook:x", "PlayerLook::never", "PlayerLook::auto:x",
                            "PlayerSpotWeapon:a b", "PlayerSpotWeapon:../x:auto", "PlayerSpotWeapon:%s", "PlayerSpotWeapon:abcdefghijklmnopqrstuvwxyz0123456789"})
        CHECK(!asks::read(bad, &c, &f));
}

TEST_MAIN()
