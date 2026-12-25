// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.0 the music (source/game/music.h): the tracks over a make-believe mixer whose clock the test
// turns, a survivor's music over made-up surroundings, and the table over the install's own scripts.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "gamefs.h"
#include "music.h"
#include "sound_convert.h"
#include "test.h"

namespace {

#ifndef L4D2_GAME_DIR
#define L4D2_GAME_DIR ""
#endif

// Plays nothing, but knows how long everything takes.
struct Mixer : music::Output {
    struct Voice {
        std::string name;
        bool on = true, held = true, placed = false;
        double from = 0, length = 5, until = 1e18;
        bool loops = false;
        float volume = 1, fade = -1;
    };
    double now = 0;
    std::vector<Voice> voices;
    std::map<std::string, double> length;  // 5 s unless it is here; < 0: a loop of that length
    std::set<std::string> missing;

    int prepare(const char* script, const float* at) override {
        if (missing.count(script)) return 0;
        Voice v;
        v.name = script;
        v.placed = at != nullptr;
        auto l = length.find(script);
        if (l != length.end()) v.length = std::fabs(l->second), v.loops = l->second < 0;
        voices.push_back(v);
        return static_cast<int>(voices.size());
    }
    void go(int id) override {
        Voice& v = voices[static_cast<size_t>(id - 1)];
        v.held = false;
        v.from = now;
    }
    void stop(int id, float fade) override {
        Voice& v = voices[static_cast<size_t>(id - 1)];
        v.fade = fade;
        v.until = std::min(v.until, now + fade);
        if (fade <= 0) v.on = false;
    }
    void volume(int id, float x) override { voices[static_cast<size_t>(id - 1)].volume = x; }
    Clock clock(int id) override {
        Clock c;
        if (id <= 0 || id > static_cast<int>(voices.size())) return c;
        const Voice& v = voices[static_cast<size_t>(id - 1)];
        c.length = v.length;
        c.loops = v.loops;
        c.playing = sounds(v);
        c.played = v.held ? -1 : now - v.from;
        return c;
    }
    bool sounds(const Voice& v) const {
        return v.on && now < v.until && (v.held || v.loops || now - v.from < v.length - 1e-9);
    }
    // The newest voice of that name; null: never asked for.
    const Voice* of(const char* name) const {
        for (size_t k = voices.size(); k-- > 0;)
            if (voices[k].name == name) return &voices[k];
        return nullptr;
    }
    bool hear(const char* name) const {
        for (const Voice& v : voices)
            if (v.name == name && !v.held && sounds(v)) return true;
        return false;
    }
};

struct Stage {
    music::Table table;
    Mixer mixer;
    music::Deck deck;
    explicit Stage(const char* text) {
        table.load(text, std::strlen(text));
        deck.open(&table, &mixer);
        deck.update(0);
    }
    void run(double seconds, double step = 0.01) {
        const double to = mixer.now + seconds;
        while (mixer.now + step < to + 1e-9) {
            mixer.now += step;
            deck.update(mixer.now);
        }
    }
};

const char kPieces[] =
    "# a remark\n"
    "one\ttrack=a\tpriority=MEDIUM\tqueue=two\ttags=1.0,2.5,4.0\n"
    "two\ttrack=b\ttagtrack=a\tindex=1\tpriority=MEDIUM\r\n"
    "three\ttrack=b\ttagtrack=a\n"
    "loop\ttrack=a\tdiv=8\n"
    "beat\ttrack=c\ttagtrack=a\n"
    "bar\ttrack=c\ttagtrack=a\ttagdelay=1\ttagmult=8\n"
    "late\ttrack=d\tdelay=2\n"
    "low\ttrack=e\tpriority=LOW\n"
    "high\ttrack=e\tpriority=HIGH\n"
    "wall\ttrack=f\tblock=e, d\n"
    "hush\ttrack=g\tduck=all\n"
    "over\ttrack=h\tduck=e\tstop=a, b\n"
    "whole\ttrack=e\tis=to_end\tfade=1.5\n"
    "soft\ttrack=e\tfade=1.5\n"
    "ghost\ttrack=i\tis=after_death\n"
    "last\ttrack=i\tis=after_death,after_end\n"
    "nothing\ttrack=i\tis=silent\n";

}  // namespace

TEST(the_table_reads_every_field) {
    music::Table t;
    CHECK(t.load(kPieces, sizeof kPieces - 1));
    CHECK_EQ(t.size(), size_t(17));
    const music::Piece* p = t.find("ONE");
    CHECK(p != nullptr);
    if (!p) return;
    CHECK(!std::strcmp(p->track, "a") && !std::strcmp(p->queue, "two"));
    CHECK_EQ(int(p->priority), int(music::kMedium));
    CHECK_EQ(int(p->tag_count), 3);
    CHECK_NEAR(p->tags[1], 2.5f, 1e-6f);
    p = t.find("bar");
    CHECK(p && p->tag_delay[0] == 1.f && p->tag_delay[1] == 1.f && p->tag_mult == 8.f && p->tag_index == -1);
    p = t.find("last");
    CHECK(p && p->after_death && p->after_end && !p->to_end && !p->silent);
    CHECK(t.find("two") && t.find("two")->tag_index == 1);
    CHECK(t.find("nobody") == nullptr);
    CHECK(music::lists("a, b ,cd", "cd"));
    CHECK(music::lists("a, B", "b"));
    CHECK(!music::lists("ab, c", "a"));
    CHECK(!music::lists("", "a"));
    CHECK(music::lists("all", "whatever"));
}

// What a piece queues waits for its beat on the track it names.
TEST(a_queued_piece_starts_on_the_beat) {
    Stage s(kPieces);
    s.deck.play("one");
    s.run(0.5);
    CHECK(s.mixer.hear("one"));
    CHECK(!std::strcmp(s.deck.queued("b"), "two"));
    s.run(1.9);  // 2.4 s
    CHECK(!s.mixer.hear("two"));
    s.run(0.15);  // 2.55 s: the second beat is at 2.5
    CHECK(s.mixer.hear("two"));
    CHECK(s.mixer.hear("one"));
    CHECK_NEAR(s.mixer.of("two")->from, 2.5, 0.021);
}

// Without beats a piece follows at the end of what plays; without anything there it waits.
TEST(a_piece_without_beats_waits_for_the_end) {
    Stage s(kPieces);
    s.deck.play("three");
    s.run(3);
    CHECK(!s.mixer.hear("three"));  // nothing on its tag track yet
    s.mixer.length["loop"] = -8.0;
    s.deck.play("loop");
    s.run(0.5);
    s.deck.play("beat");  // eight beats of a second each: the next one
    s.deck.play("bar");
    s.run(0.6);
    CHECK_NEAR(s.mixer.of("beat")->from - s.mixer.of("loop")->from, 1.0, 0.021);
    s.run(12);
    // "bar" came while "beat" waited on the same track: eight beats after the one that was next.
    CHECK(s.mixer.of("bar") != nullptr);
    if (s.mixer.of("bar")) CHECK_NEAR(s.mixer.of("bar")->from - s.mixer.of("loop")->from, 10.0, 0.021);
}

TEST(tracks_quieten_stop_and_block_each_other) {
    Stage s(kPieces);
    s.mixer.length["low"] = s.mixer.length["loop"] = -5;
    s.deck.play("low");
    s.deck.play("loop");
    s.run(0.1);
    CHECK(s.mixer.hear("low") && s.mixer.hear("loop"));
    s.deck.play("over");
    s.run(0.1);
    CHECK(s.mixer.hear("over") && !s.mixer.hear("loop"));
    CHECK_NEAR(s.mixer.of("low")->volume, 0.05f, 1e-6f);
    s.run(6);  // it is over: loud again
    CHECK_NEAR(s.mixer.of("low")->volume, 1.f, 1e-6f);
    s.deck.track_volume("e", 0.5f);
    s.run(0.1);
    CHECK_NEAR(s.mixer.of("low")->volume, 0.5f, 1e-6f);
    // One that quietens everything is not quietened itself.
    s.deck.play("hush");
    s.run(0.1);
    CHECK_NEAR(s.mixer.of("hush")->volume, 1.f, 1e-6f);
    CHECK_NEAR(s.mixer.of("low")->volume, 0.025f, 1e-6f);
    // Nothing starts on a track that something blocks.
    Stage b(kPieces);
    b.deck.play("wall");
    b.deck.play("low");
    b.deck.play("late");
    b.run(4.5);
    CHECK(!b.mixer.hear("low") && !b.mixer.hear("late"));
    b.run(1);
    b.deck.play("low");
    b.run(0.1);
    CHECK(b.mixer.hear("low"));
}

TEST(priorities_delays_and_what_plays_on) {
    Stage s(kPieces);
    s.deck.play("high");
    s.run(0.1);
    s.deck.play("low");  // less important than what plays there
    s.run(0.1);
    CHECK(s.mixer.of("low") == nullptr);
    s.run(5);
    s.deck.play("low");
    s.run(0.1);
    CHECK(s.mixer.hear("low"));
    s.deck.play("high");
    s.run(0.1);
    CHECK(s.mixer.hear("high") && !s.mixer.hear("low"));
    s.deck.play("high");  // it plays already
    s.run(0.1);
    int n = 0;
    for (const Mixer::Voice& v : s.mixer.voices) n += v.name == "high";
    CHECK_EQ(n, 2);
    s.deck.play("late");
    s.run(1.9);
    CHECK(!s.mixer.hear("late"));
    s.run(0.2);
    CHECK(s.mixer.hear("late"));
    // One that plays to its end is not cut by the next, only by a stop with a time.
    s.run(6);
    s.deck.play("whole");
    s.run(1);
    s.deck.play("soft");
    s.run(0.1);
    CHECK(s.mixer.hear("whole") && s.mixer.hear("soft"));
    s.deck.stop("soft", -1);  // its own fade
    s.run(1.3);
    CHECK(s.mixer.hear("soft"));
    s.run(0.3);
    CHECK(!s.mixer.hear("soft"));
    s.run(3);
    s.deck.play("whole");
    s.run(1);
    s.deck.stop_track("e", 2.f);
    s.run(1.9);
    CHECK(s.mixer.hear("whole"));
    s.run(0.2);
    CHECK(!s.mixer.hear("whole"));
    // A wave that is nothing never starts.
    s.deck.play("nothing");
    s.run(0.1);
    CHECK(s.mixer.of("nothing") == nullptr);
}

TEST(the_dead_and_the_end_of_the_game) {
    Stage s(kPieces);
    s.deck.set_dead(true);
    s.deck.play("low");
    s.deck.play("ghost");
    s.run(0.1);
    CHECK(!s.mixer.hear("low") && s.mixer.hear("ghost"));
    s.deck.set_game_over();
    s.deck.play("last");
    s.run(0.1);
    CHECK(s.mixer.hear("last"));
    s.run(6);
    s.deck.play("ghost");
    s.run(0.1);
    CHECK(!s.mixer.hear("ghost"));
    s.deck.reset();
    s.deck.play("low");
    s.run(0.1);
    CHECK(s.mixer.hear("low"));
    // A sound that cannot be played leaves its track free.
    s.mixer.missing.insert("high");
    s.deck.play("high");
    s.run(0.1);
    CHECK(!std::strcmp(s.deck.playing("e"), ""));
}

namespace {

// The pieces a survivor's music names, on the tracks the game's scripts give them.
const char kGame[] =
    "Event.CheckPointIntro_Mall\ttrack=checkpoint\tpriority=MEDIUM\tis=to_end\n"
    "Event.LeavingSafety_Mall\ttrack=overdub\tpriority=LOW\n"
    "Event.StartAtmosphere_Mall\ttrack=safeAmbient\tpriority=LOW\n"
    "Event.SafeAtmosphere_Mall\ttrack=ambient\tpriority=LOW\n"
    "Event.DangerAtmosphere_Mall\ttrack=ambient\tpriority=LOW\n"
    "Event.Zombat_Intro_1\ttrack=zombat\tpriority=CRITICAL\tstop=ambient\n"
    "Event.Zombat2_Intro_Mall\ttrack=zombat2\tpriority=CRITICAL\n"
    "Event.Zombat3_Intro_Mall\ttrack=zombat3\tpriority=CRITICAL\n"
    "Event.Mobbed\ttrack=mobRules\tpriority=HIGH\n"
    "Event.Tank\ttrack=tank\tpriority=CRITICAL\tstop=zombat, zombat2, zombat3, ambient\n"
    "Event.WitchRage\ttrack=witch\tpriority=CRITICAL\n"
    "Event.WitchAttack\ttrack=witch\tpriority=CRITICAL\n"
    "Event.WitchBurning\ttrack=witch\tpriority=CRITICAL\n"
    "Event.WanderingAngryWitch\ttrack=witchChoir\n"
    "Event.WanderingAngryWitch3\ttrack=witchChoir\n"
    "Event.ZombieChoir\ttrack=zombiechoir\tpriority=CRITICAL\n"
    "Event.HunterAlertClose\ttrack=HunterAlert\tpriority=CRITICAL\n"
    "Event.HunterAlert\ttrack=HunterAlert\tpriority=CRITICAL\n"
    "Event.JockeyAlertFar\ttrack=JockeyAlert\tpriority=CRITICAL\n"
    "Event.Down\ttrack=down\tpriority=CRITICAL\n"
    "Event.DownHit\ttrack=downHits\tpriority=CRITICAL\n"
    "Event.SurvivorDeath\ttrack=default\tpriority=CRITICAL\tis=after_death\n";

struct Scene : Stage {
    music::Player player;
    music::World w;
    std::vector<music::Common> commons;
    std::vector<music::Near> specials;
    std::vector<music::Witch> witches;
    int thinks = 0;
    std::vector<std::string> started;

    Scene() : Stage(kGame) {
        player.set_map("Mall", 1);
        // The horde's drums go on for as long as they are wanted.
        for (const char* n : {"Event.Zombat2_Intro_Mall", "Event.Zombat3_Intro_Mall", "Event.Tank"}) mixer.length[n] = -5;
        for (int k = 1; k <= 11; ++k) mixer.length["Event.Zombat_Intro_" + std::to_string(k)] = -5;
        w.left_start = true;
        w.noticed = [](void*, int) { return true; };
    }
    void pass(double seconds, double step = 0.02) {
        const double to = mixer.now + seconds;
        while (mixer.now + step < to + 1e-9) {
            mixer.now += step;
            deck.update(mixer.now);
            w.now = mixer.now;
            w.commons = commons.data();
            w.common_count = static_cast<int>(commons.size());
            w.specials = specials.data();
            w.special_count = static_cast<int>(specials.size());
            w.witches = witches.data();
            w.witch_count = static_cast<int>(witches.size());
            thinks += player.think(deck, w);
            for (std::string& n : deck.take_started()) started.push_back(std::move(n));
        }
    }
    int count(const char* from) const {
        int n = 0;
        for (const std::string& s : started) n += s.compare(0, std::strlen(from), from) == 0;
        return n;
    }
    void horde(int n, float distance) {
        commons.clear();
        for (int k = 0; k < n; ++k) {
            music::Common c;
            c.distance = distance + static_cast<float>(k);
            c.intense = c.sees = true;
            commons.push_back(c);
        }
        w.living = n;
    }
};

}  // namespace

TEST(leaving_the_saferoom_starts_the_campaigns_own_music) {
    Scene s;
    s.w.left_start = false;
    s.player.enter(s.deck, 2, 0);
    s.pass(1);
    CHECK(s.mixer.hear("Event.CheckPointIntro_Mall"));
    CHECK_NEAR(s.thinks, 10, 1);
    s.player.leave(s.deck, false, s.w);
    s.w.left_start = true;
    s.pass(1);
    CHECK(s.mixer.hear("Event.CheckPointIntro_Mall"));  // it fades out over what is left of it
    CHECK(s.mixer.hear("Event.LeavingSafety_Mall"));
    CHECK(s.mixer.hear("Event.StartAtmosphere_Mall"));
    s.pass(3.2);
    CHECK(!s.mixer.hear("Event.CheckPointIntro_Mall"));
}

// The quiet after 45 and 55 seconds: the calm piece when nothing threatens; the other needs the
// quiet and something about.
TEST(the_music_between_fights) {
    Scene s;
    s.player.enter(s.deck, 2, 0);
    s.pass(1);
    s.player.leave(s.deck, false, s.w);
    s.pass(30);
    CHECK_NEAR(s.player.ambient_volume(), 1.f, 1e-3f);
    CHECK_EQ(s.count("Event.SafeAtmosphere"), 0);
    // Without a threat its level still flickers between 0 and a little, think by think (music.h), so
    // both can come: the uneasy one from 45 s on, the calm one from 55 s.
    s.w.resting = true;
    s.pass(30);
    CHECK_EQ(s.count("Event.SafeAtmosphere_Mall"), 1);
    CHECK(s.mixer.of("Event.SafeAtmosphere_Mall")->from > 55.9);
    s.pass(56);
    CHECK_EQ(s.count("Event.SafeAtmosphere_Mall"), 2);
    // Shooting ends the quiet; the track is only as loud as it is quiet.
    for (int k = 0; k < 20; ++k) {
        s.player.fired(1.f);
        s.pass(0.1);
    }
    s.pass(8);
    CHECK_NEAR(s.player.ambient_volume(), 0.f, 1e-3f);
    s.pass(30);
    CHECK(s.player.ambient_volume() > 0.9f);
}

TEST(the_hordes_music) {
    Scene s;
    // Enough of them near, but too few alive in all: nothing.
    s.horde(20, 500);
    s.pass(3);
    CHECK(!s.player.horde());
    s.horde(30, 500);
    s.pass(0.5);
    CHECK(s.player.horde());
    CHECK_EQ(s.count("Event.Zombat_Intro_"), s.mixer.of("Event.Zombat_Intro_1") ? 1 : s.count("Event.Zombat_Intro_"));
    CHECK(s.mixer.hear("Event.Zombat2_Intro_Mall") && s.mixer.hear("Event.Zombat3_Intro_Mall"));
    // The strings are as loud as the attackers are near, the second track as the player deals damage.
    music::Levels l = s.player.levels();
    CHECK_NEAR(l.zombat2, 1.f, 1e-3f);
    const float far_away = l.zombat3;
    s.horde(30, 60);
    s.player.dealt(10);
    s.pass(0.12);
    l = s.player.levels();
    CHECK(l.zombat3 < far_away - 0.5f);
    CHECK(l.zombat2 < 0.7f);
    // Fewer than nine left and at most three that see anybody: it is over.
    s.horde(8, 300);
    for (size_t k = 3; k < s.commons.size(); ++k) s.commons[k].sees = false;
    s.pass(0.2);
    CHECK(!s.player.horde());
    CHECK(s.mixer.hear("Event.Zombat2_Intro_Mall"));  // over two seconds
    s.pass(2.1);
    CHECK(!s.mixer.hear("Event.Zombat2_Intro_Mall"));
}

TEST(a_tank_takes_over) {
    Scene s;
    s.horde(30, 500);
    s.pass(1);
    CHECK(s.player.horde());
    s.w.tanks = 1;
    s.pass(0.2);
    CHECK(!s.player.horde());
    CHECK(s.mixer.hear("Event.Tank") && !s.mixer.hear("Event.Zombat2_Intro_Mall"));
    CHECK_EQ(s.count("Event.Tank"), 1);
    s.pass(5);
    CHECK(!s.player.horde());
    s.w.tanks = 0;
    s.pass(1);
    CHECK(s.mixer.hear("Event.Tank"));
    s.pass(1.3);
    CHECK(!s.mixer.hear("Event.Tank"));
    CHECK(s.player.horde());
    // Not where the map's script says no.
    Scene q;
    q.w.tanks = 1;
    q.w.boss_music = false;
    q.pass(1);
    CHECK_EQ(q.count("Event.Tank"), 0);
}

// Each special infected's notes: nearer ones oftener, and the kinds one after the other.
TEST(the_special_infecteds_notes) {
    Scene s;
    s.pass(25);  // the quiet has to be there
    music::Near h;
    h.kind = music::Special::Hunter;
    h.distance = 1000;
    s.specials = {h};
    s.started.clear();
    s.pass(60);
    const int close = s.count("Event.HunterAlertClose");
    CHECK(close >= 2 && close <= 4);  // every 18.75 to 26.25 seconds
    s.specials[0].distance = 1500;
    s.pass(60);
    CHECK(s.count("Event.HunterAlert") - close >= 1);
    CHECK_EQ(s.count("Event.HunterAlertClose"), close);
    s.specials[0].kind = music::Special::Jockey;
    s.specials[0].distance = 2000;
    s.pass(60);
    CHECK(s.count("Event.JockeyAlertFar") >= 1);
    CHECK(s.count("Event.JockeyAlertFar") <= 2);
    const int far = s.count("Event.JockeyAlertFar");
    s.specials[0].distance = 2500;
    s.pass(60);
    CHECK_EQ(s.count("Event.JockeyAlertFar"), far);
}

TEST(the_witch) {
    Scene s;
    s.pass(1);
    music::Witch x;
    x.walk = 1080;
    s.witches = {x};
    s.pass(0.3);
    CHECK(s.mixer.hear("Event.WitchRage"));
    CHECK(s.mixer.of("Event.WitchRage")->placed);
    CHECK_NEAR(s.player.levels().witch, 0.5f, 1e-3f);
    s.witches[0].walk = 300;
    s.pass(0.2);
    CHECK_NEAR(s.player.levels().witch, 0.f, 1e-3f);
    s.witches[0].attacking = true;
    s.pass(0.2);
    CHECK(s.mixer.hear("Event.WitchAttack"));
    s.witches[0].burning = true;
    s.pass(0.2);
    CHECK(s.mixer.hear("Event.WitchBurning"));
    s.witches.clear();
    s.pass(2.4);
    CHECK(!s.mixer.hear("Event.WitchBurning"));
    CHECK_NEAR(s.player.levels().witch, 1.f, 1e-3f);
    // By day she walks about: a warning every 2.5 s while somebody is too close.
    Scene d;
    d.w.day = true;
    x.attacking = x.burning = false;
    x.patience = 0.9f;
    d.witches = {x};
    d.pass(5.2);
    CHECK_EQ(d.count("Event.WitchRage"), 0);
    CHECK(d.count("Event.WanderingAngryWitch") >= 1);
    d.witches[0].patience = 0.4f;
    d.pass(5.2);
    CHECK(d.count("Event.WanderingAngryWitch3") >= 1);
}

// What befalls the survivors, told from one frame's look at them to the next.
TEST(what_befalls_the_team) {
    using F = music::Fate;
    Scene s;
    for (const char* n : {"Event.Down", "Event.BleedingOut", "Event.LedgeHangTwoHands", "Event.LedgeHangOneHand", "Event.LedgeHangFingers",
                          "Event.LedgeHangAboutToFall", "Event.HunterPounce", "Event.SmokerDrag", "Event.SmokerChoke", "Event.SurvivorDeath"})
        s.mixer.length[n] = 60;
    s.pass(0.1);
    F me, mate;
    me.here = mate.here = true;
    mate.pos[0] = 500;
    auto now = [&](F& who, const F& f, bool self) {
        music::befall(s.deck, s.player, who, f, self);
        who = f;
        s.pass(0.1);
    };
    // Somebody who was there before the music began is no news.
    F lies = mate;
    lies.down = true;
    now(mate, lies, false);
    F nobody;
    CHECK(s.mixer.hear("Event.DownHit"));
    CHECK(s.mixer.of("Event.DownHit")->placed);
    CHECK(!s.mixer.hear("Event.Down"));
    const int hits = s.count("Event.DownHit");
    F other;
    now(other, lies, false);
    CHECK_EQ(s.count("Event.DownHit"), hits);
    // This player: down, bleeding out, up again.
    F f = me;
    f.down = true;
    now(me, f, true);
    CHECK(s.mixer.hear("Event.Down") && !s.mixer.of("Event.Down")->placed);
    CHECK_EQ(s.count("Event.DownHit"), hits);
    f.fading = true;
    f.grip = 0.09f;
    now(me, f, true);
    CHECK(s.mixer.hear("Event.BleedingOut"));
    f = F();
    f.here = true;
    now(me, f, true);
    s.pass(2.1);
    CHECK(!s.mixer.hear("Event.Down") && !s.mixer.hear("Event.BleedingOut"));
    // Held, dragged and choked by the same tongue, freed; then under a Hunter.
    f.held = F::Dragged;
    now(me, f, true);
    CHECK(s.mixer.hear("Event.SmokerDrag"));
    f.held = F::Choked;
    now(me, f, true);
    CHECK(s.mixer.hear("Event.SmokerChoke"));
    f.held = F::Pounced;
    now(me, f, true);
    CHECK(!s.mixer.hear("Event.SmokerChoke") && s.mixer.hear("Event.HunterPounce"));
    f.held = F::Free;
    now(me, f, true);
    CHECK(!s.mixer.hear("Event.HunterPounce"));
    // An edge: the grip slips from two hands to the fingers; then the fall, and the ground.
    f.down = f.hanging = true;
    now(me, f, true);
    CHECK(s.mixer.hear("Event.LedgeHangTwoHands") && s.count("Event.Down") == s.count("Event.DownHit") + 1);
    f.grip = 0.5f;
    now(me, f, true);
    CHECK_EQ(s.count("Event.LedgeHangOneHand"), 1);
    f.grip = 0.2f;
    now(me, f, true);
    now(me, f, true);
    CHECK_EQ(s.count("Event.LedgeHangFingers"), 1);
    f = F();
    f.here = f.falling = true;
    now(me, f, true);
    CHECK_EQ(s.count("Event.LedgeHangFalling"), 1);
    // Dead: only its own piece is left, until the survivor is back.
    f.falling = false;
    f.dead = true;
    now(me, f, true);
    CHECK(s.mixer.hear("Event.SurvivorDeath"));
    s.deck.play("Event.Down");
    s.pass(0.1);
    CHECK_EQ(s.count("Event.Down") - s.count("Event.DownHit"), 1);
    f.dead = false;
    now(me, f, true);
    s.pass(1.1);
    CHECK(!s.mixer.hear("Event.SurvivorDeath"));
    s.deck.play("Event.Down");
    s.pass(0.1);
    CHECK_EQ(s.count("Event.Down") - s.count("Event.DownHit"), 2);
}

// Being beaten: everything else gets quieter, and "Mobbed" plays while it lasts.
TEST(being_mobbed) {
    Scene s;
    s.horde(30, 20);
    s.pass(3);
    CHECK_NEAR(s.player.levels().beating, 0.f, 1e-3f);
    CHECK_EQ(s.count("Event.Mobbed"), 0);
    for (int k = 0; k < 6; ++k) {
        s.w.health -= 5;
        s.pass(0.12);
    }
    s.pass(0.3);  // (a think at which the record stands still at its top quietens nothing)
    CHECK(s.player.levels().beating > 0.3f);
    CHECK(s.mixer.hear("Event.Mobbed"));
    CHECK(!s.player.horde() || s.player.levels().rules < 0.5f);
    // Going down ends it.
    s.w.down = true;
    s.player.down(s.deck, nullptr);
    s.pass(0.2);
    CHECK(!s.mixer.hear("Event.Mobbed") && s.mixer.hear("Event.Down"));
    CHECK(!s.player.horde());
    const float at[3] = {100, 0, 0};
    s.player.down(s.deck, at);  // somebody else
    s.pass(0.1);
    CHECK(s.mixer.hear("Event.DownHit") && s.mixer.of("Event.DownHit")->placed);
    s.player.killed(s.deck, nullptr, false);
    s.pass(0.1);
    CHECK(s.mixer.hear("Event.SurvivorDeath"));
    s.pass(2);
    CHECK(!s.mixer.hear("Event.Down"));
}

// [Bin] the choir sings in the quiet, from one of the calm ones, every 10.7 to 32 seconds.
TEST(the_choir) {
    Scene s;
    s.horde(4, 700);
    for (music::Common& c : s.commons) c.calm = true, c.intense = c.sees = false;
    s.pass(120);
    CHECK(s.count("Event.ZombieChoir") >= 3);
    CHECK(s.count("Event.ZombieChoir") <= 11);
    CHECK(s.mixer.of("Event.ZombieChoir")->placed);
}

TEST(ahead_as_the_game_tests_it) {
    const float eye[3] = {1000, 0, 0}, along[3] = {1, 0, 0};
    const float near_one[3] = {1100, 0, 0}, far_one[3] = {2500, 0, 0}, behind[3] = {500, 0, 0};
    CHECK(!music::ahead(eye, along, near_one));  // 100 - 1000 < 0, though it stands right in front
    CHECK(music::ahead(eye, along, far_one));
    CHECK(!music::ahead(eye, along, behind));
    const float back[3] = {-1, 0, 0};
    CHECK(music::ahead(eye, back, near_one));
}

// [Data] the install's own table: every piece the code names is there, and what a piece queues exists.
TEST(the_games_own_pieces) {
    std::string dir = L4D2_GAME_DIR, err, text;
    if (const char* e = std::getenv("L4D2_GAME_DIR")) dir = e;
    gamefs::GameFS fs;
    if (!fs.mount_gameinfo(dir, "left4dead2", &err)) {
        std::printf("  (no game install: %s)\n", err.c_str());
        return;
    }
    std::vector<std::string> names;
    CHECK(sndc::music_table(fs, &text, &names, &err));
    music::Table t;
    CHECK(t.load(text.data(), text.size()));
    std::printf("  %zu pieces, %zu bytes\n", t.size(), text.size());
    CHECK(t.size() > 380);
    int lost = 0;
    for (size_t k = 0; k < t.size(); ++k) {
        const music::Piece& p = t.at(k);
        if (*p.queue && !t.find(p.queue)) std::printf("  %s queues %s, which is no piece\n", p.name, p.queue), ++lost;
    }
    CHECK(lost <= 2);
    for (const char* n : {"Event.Zombat_Intro_1", "Event.Zombat_Intro_11", "Event.Zombat2_Intro_Mall", "Event.Zombat3_Intro_Waterfront", "Event.Mobbed",
                          "Event.Tank", "Event.WitchRageBride", "Event.WitchAttack", "Event.WanderingAngryWitch4", "Event.ZombieChoir_L4D1", "Event.SafeRoom",
                          "Event.SafeAtmosphere_Mall", "Event.DangerAtmosphere_Lighthouse", "Event.LedgeHangAboutToFallHit", "Event.BleedingOutEnd",
                          "Event.SurvivorDeathHit", "Event.MissionStart_Survival", "Event.ChargerSlamHit", "Event.SpitterAlertFar", "Event.MobSignal2_BigEasy"}) {
        if (!t.find(n)) std::printf("  %s is not there\n", n);
        CHECK(t.find(n) != nullptr);
    }
    const music::Piece* p = t.find("Event.Zombat_Intro_1");
    CHECK(p && p->priority == music::kCritical && *p->queue);
    // A whole horde's music for a minute, each wave five seconds long: the drums follow each other.
    Mixer mixer;
    music::Deck deck;
    deck.open(&t, &mixer);
    music::Player player;
    player.set_map("Mall", 1);
    music::World w;
    w.left_start = true;
    w.living = 30;
    w.noticed = [](void*, int) { return true; };
    std::vector<music::Common> c(30);
    for (music::Common& x : c) x.distance = 400, x.intense = x.sees = true;
    w.commons = c.data();
    w.common_count = 30;
    double quiet = 0;
    std::map<std::string, int> tracks;
    for (; mixer.now < 60; mixer.now += 0.02) {
        deck.update(mixer.now);
        w.now = mixer.now;
        player.fired(0.35f);
        player.dealt(1);
        player.think(deck, w);
        if (mixer.now > 1 && !*deck.playing("zombat") && !*deck.playing("zombatIntro")) quiet += 0.02;
        for (const char* n : {"zombat", "zombatIntro", "zombat2c", "zombat3"})
            if (*deck.playing(n)) ++tracks[n];
    }
    std::printf("  a minute of horde music: %zu waves, %.2f s without the drums, zombat %d, intro %d, zombat2c %d, zombat3 %d\n", mixer.voices.size(), quiet,
                tracks["zombat"], tracks["zombatIntro"], tracks["zombat2c"], tracks["zombat3"]);
    CHECK(quiet < 0.5);
    CHECK(tracks["zombat2c"] > 200 && tracks["zombat3"] > 2500);  // (the slayers' wave is a loop, here five seconds)
}

TEST_MAIN()
