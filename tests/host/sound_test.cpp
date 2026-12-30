// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Task 26: the sound bank (tools/l4d2conv sound_convert) and the mixer (source/game/sound.cpp),
// on the install's own scripts and waves.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <sstream>
#include <vector>

#include "gamefs.h"
#include "music_out.h"
#include "sound.h"
#include "soundmix.h"
#include "soundscape.h"
#include "sound_convert.h"
#include "test.h"

namespace {

#ifndef L4D2_GAME_DIR
#define L4D2_GAME_DIR ""
#endif

struct Fixture {
    std::string path;
    bool ok = false;
};

Fixture& fixture() {
    static Fixture f;
    static bool tried = false;
    if (tried) return f;
    tried = true;
    std::string dir = L4D2_GAME_DIR, err;
    if (const char* e = std::getenv("L4D2_GAME_DIR")) dir = e;
    gamefs::GameFS fs;
    if (!fs.mount_gameinfo(dir, "left4dead2", &err)) {
        std::printf("  (no game install: %s)\n", err.c_str());
        return f;
    }
    sndc::Result r;
    if (!sndc::convert(fs, {"Pistol.Fire", "Zombie.Rage", "Zombie.Die", "c1m1.Fireloop02", "Event.MissionStart_Mall",
                                  "(ambient/fire/Interior_Fire02_stereo.wav", "ambient/Random_Amb_sounds/ThinWindGust_01.wav", "ambient/creatures/housefly_loop_01.wav"}, &r, &err)) {
        std::printf("  convert: %s\n", err.c_str());
        return f;
    }
    for (const std::string& w : r.warnings) std::printf("  warning: %s\n", w.c_str());
    f.path = (std::filesystem::temp_directory_path() / "l4d2vita_sound_test.vsnd").string();
    FILE* o = std::fopen(f.path.c_str(), "wb");
    if (!o) return f;
    std::fwrite(r.vsnd.data(), 1, r.vsnd.size(), o);
    std::fwrite(r.samples.data(), 2, r.samples.size(), o);
    std::fclose(o);
    std::printf("  bank: %d scripts, %d waves, %zu KB of samples\n", r.scripts, r.waves, r.sample_bytes / 1024);
    f.ok = true;
    return f;
}

snd::PlayParams music_voice() {
    snd::PlayParams p;
    p.music = true;
    return p;
}

// Mixes `frames` stereo frames, servicing the loader before each block; returns the peak of
// each side.
void run(snd::Sounds& s, int frames, float* peak_l = nullptr, float* peak_r = nullptr) {
    static int16_t buf[2 * 1024];
    float pl = 0, pr = 0;
    for (int done = 0; done < frames; done += 1024) {
        while (s.service()) {
        }
        s.mix(buf, 1024);
        for (int i = 0; i < 1024; ++i) {
            pl = std::fmax(pl, std::fabs(float(buf[2 * i])));
            pr = std::fmax(pr, std::fabs(float(buf[2 * i + 1])));
        }
    }
    if (peak_l) *peak_l = pl;
    if (peak_r) *peak_r = pr;
}

}  // namespace

TEST(attenuation_follows_the_sound_level) {
    CHECK(snd::distance_gain(0, 100000) == 1.f);          // everywhere
    // v0.65.0 [Bin engine.dll] compressed near full volume, an extra 4 dB lost per 1200 units,
    // never under 0.001. 75 dB: 1 / (dist x 0.0049397 x 10^(dist / 6000)) under 0.5.
    CHECK(snd::distance_gain(75, 10) > 0.999f && snd::distance_gain(75, 10) < 1.f);
    const float a = snd::distance_gain(75, 1000), b = snd::distance_gain(75, 2000);
    CHECK_NEAR(a, 1.0 / (1000 * 0.0049397 * std::pow(10.0, 1.0 / 6)), 1e-4);
    CHECK_NEAR(b, 1.0 / (2000 * 0.0049397 * std::pow(10.0, 2.0 / 6)), 1e-4);
    // Compressed: at 1 / distance 0.8, 1 - 1 / (y 0.8^2.5), y = 1 / (0.5^2.5 x 0.5).
    float d = 0;
    for (d = 1; d < 5000; d += 0.5f)
        if (1.f / (d * 0.0049397f * std::pow(10.f, d / 6000.f)) <= 0.8f) break;
    CHECK_NEAR(snd::distance_gain(75, d), 1.0 - 1.0 / (std::pow(0.8, 2.5) / (std::pow(0.5, 2.5) * 0.5)), 5e-3);
    CHECK(snd::distance_gain(90, 1000) > a);              // louder levels carry further
    CHECK(snd::distance_gain(60, 100000) >= 0.001f);
}

// v0.65.0 [Bin engine.dll] the solo column, the layers and their triggers (soundmix.h).
TEST(solo_layers_and_triggers_combine_as_the_engine) {
    const char text[] =
        "\"MixGroups\" {\n"
        "\"VO\" \"vo/\" \"\" \"\" \"\" \"\"\n"
        "\"Safe\" \"music/safe\" \"\" \"\" \"\" \"\"\n"
        "\"Music\" \"music/\" \"\" \"\" \"\" \"\"\n"
        "\"All\" \"\" \"\" \"\" \"\" \"\"\n}\n"
        "\"SoundMixers\" { \"Default_Mix\" {\n"
        "\"VO\" \"1.2\" \"1.35\" \"0.45\" \"0.35\"\n"
        "\"Safe\" \"1.0\"\n"
        "\"Music\" \"0.5\"\n"
        "\"All\" \"0.8\"\n } }\n"
        "\"MixLayers\" { \"safeRoomLayer\" {\n"
        "\"Safe\" \"1.0\" \"1.0\" \"1.0\" \"1.0\" \"0.0\"\n"
        "\"VO\" \"1.0\" \"1.0\" \"1.0\" \"1.0\" \"0.0\"\n } }\n"
        "\"LayerTriggers\" { \"safeRoomLayer\" \"Safe\" \"0.0\" \"1.0\" \"2.0\" \"0.0\" }\n";
    snd::SoundMixers m;
    CHECK(m.load(text, sizeof text - 1));
    auto match = [&](const char* wave) {
        snd::MixSource s;
        s.wave = wave;
        s.soundlevel = 75;
        return m.match(s);
    };
    const snd::MixMatch vo = match("vo/x.wav"), safe = match("music/safe/a.wav"), music = match("music/b.wav"), other = match("npc/z.wav");
    CHECK(safe.count == 3);  // Safe, Music and All
    // Solo 0.35 on the voices: everything else at 65%.
    CHECK_NEAR(m.factor(vo.mix), 1.2, 1e-5);
    CHECK_NEAR(m.level(vo.mix), 1.35, 1e-5);
    CHECK_NEAR(m.factor(music.mix), 0.5 * 0.65, 1e-5);
    CHECK_NEAR(m.factor(other.mix), 0.8 * 0.65, 1e-5);
    // The safe music plays: the layer comes in over 2 s (0.05 each 0.1 s), and then only the
    // soloed groups are heard.
    std::vector<float> on(m.group_count(), 0.f), off(m.group_count(), 0.f);
    for (int k = 0; k < safe.count; ++k) on[size_t(safe.groups[k])] = 0.5f;
    for (int k = 0; k < 10; ++k) m.update(on.data(), k * 0.11);  // (0.1 s apart exactly rounds under)
    CHECK_NEAR(m.layer("safeRoomLayer"), 0.5, 1e-4);
    CHECK_NEAR(m.factor(music.mix), 0.5 * 0.5, 1e-4);     // solo total 0.5
    CHECK_NEAR(m.factor(vo.mix), 1.2, 1e-4);
    for (int k = 10; k < 30; ++k) m.update(on.data(), k * 0.11);
    CHECK_NEAR(m.layer("safeRoomLayer"), 1.0, 1e-5);
    CHECK_NEAR(m.factor(music.mix), 0.0, 1e-5);
    CHECK_NEAR(m.factor(safe.mix), 1.0, 1e-5);
    CHECK_NEAR(m.factor(vo.mix), 1.2, 1e-5);
    m.update(off.data(), 29 * 0.11 + 0.05);  // not 0.1 s on: nothing
    CHECK_NEAR(m.layer("safeRoomLayer"), 1.0, 1e-5);
    m.update(off.data(), 29 * 0.11 + 0.2);   // released at once (release 0)
    CHECK_NEAR(m.layer("safeRoomLayer"), 0.0, 1e-5);
    CHECK_NEAR(m.factor(music.mix), 0.5 * 0.65, 1e-5);
    // A layer the game drives.
    m.set_layer("saferoomlayer", 1.f);
    CHECK_NEAR(m.factor(other.mix), 0.0, 1e-5);
}

TEST(bank_opens_and_finds_gender_scripts) {
    Fixture& f = fixture();
    if (!f.ok) return;
    snd::Sounds s;
    const char* err = nullptr;
    CHECK(s.open(f.path.c_str(), &err));
    if (!s.ready()) return;
    CHECK(s.view().find("pistol.FIRE") >= 0);
    CHECK(s.view().find("Zombie.Rage@female") >= 0);
    CHECK(s.view().find("Zombie.Rage@male") >= 0);
    CHECK(s.view().find("no.such.sound") < 0);
    // Nothing is preloaded until a map precaches ([SDK] per-map precache).
    CHECK(s.stats().resident_bytes == 0);
    // Pistol.Fire is a preload_file script: precaching it keeps it in memory; unknown names
    // and scripts that are not preload_file are skipped.
    const char* names[] = {"Pistol.Fire", "no.such.sound", "Zombie.Rage"};
    const uint32_t kept = s.precache(names, 3);
    std::printf("  precached %u KB\n", kept / 1024u);
    CHECK(kept > 0 && kept == s.stats().resident_bytes);
    // A precache without it frees it again.
    CHECK(s.precache(nullptr, 0) == 0);
    CHECK(s.stats().resident_bytes == 0);
    // The game's own sounds alone stay well under the heap (they are always precached).
    const uint32_t game = s.precache(vsnd::kGameSounds, sizeof vsnd::kGameSounds / sizeof vsnd::kGameSounds[0]);
    std::printf("  the game's own sounds: %u KB\n", game / 1024u);
    CHECK(game < 8u * 1024u * 1024u);
}

// v0.66.6 when memory is short, what nobody plays goes, and is read again when it is played.
TEST(sounds_give_memory_back) {
    Fixture& f = fixture();
    if (!f.ok) return;
    snd::Sounds s;
    CHECK(s.open(f.path.c_str(), nullptr));
    const char* names[] = {"Pistol.Fire"};
    const uint32_t kept = s.precache(names, 1);
    CHECK(kept > 0);
    bool busy = true;
    snd::PlayParams p;
    const int id = s.play("Pistol.Fire", p);
    run(s, 256);
    // The one being heard stays; every other wave of the script goes.
    const size_t got = s.give_back(64u * 1024u * 1024u, &busy);
    CHECK(!busy && got < kept);
    CHECK_EQ(s.stats().resident_bytes, kept - static_cast<uint32_t>(got));
    CHECK(s.stats().resident_bytes > 0 && s.playing(id));
    float l = 0, r = 0;
    run(s, 2048, &l, &r);
    CHECK(l > 1000);
    run(s, snd::kRate * 2);
    CHECK(!s.playing(id));
    CHECK(s.give_back(1, &busy) > 0);
    CHECK_EQ(s.stats().resident_bytes, 0u);
    CHECK_EQ(s.give_back(1, &busy), size_t(0));
    // It is read from the file again.
    CHECK(s.play("Pistol.Fire", p) > 0);
    run(s, 4096, &l, &r);
    CHECK(l > 1000);
    // Between maps nothing stays that is not being played.
    run(s, snd::kRate * 2);
    CHECK(s.stats().cache_bytes > 0);
    s.precache(nullptr, 0);
    CHECK_EQ(s.stats().cache_bytes, 0u);
}

TEST(a_shot_is_heard_and_ends) {
    Fixture& f = fixture();
    if (!f.ok) return;
    snd::Sounds s;
    CHECK(s.open(f.path.c_str(), nullptr));
    snd::PlayParams p;
    const int id = s.play("Pistol.Fire", p);
    CHECK(id > 0);
    float l = 0, r = 0;
    run(s, 4096, &l, &r);
    std::printf("  pistol peak %.0f / %.0f\n", l, r);
    CHECK(l > 1000 && r > 1000);
    CHECK(std::fabs(l - r) < 1.f);  // at the listener: centred
    run(s, snd::kRate * 2);
    CHECK(!s.playing(id));
}

TEST(placed_sounds_pan_and_fade_with_distance) {
    Fixture& f = fixture();
    if (!f.ok) return;
    snd::Sounds s;
    CHECK(s.open(f.path.c_str(), nullptr));
    const float lp[3] = {0, 0, 0}, right[3] = {0, -1, 0};
    s.set_listener(lp, right);
    const float near_right[3] = {0, -100, 0}, far_right[3] = {0, -3000, 0};
    // Pistol.Fire has one wave, so the two plays differ only in where they are.
    snd::PlayParams p;
    p.pos = near_right;
    CHECK(s.play("Pistol.Fire", p) > 0);
    float l1 = 0, r1 = 0;
    run(s, 8192, &l1, &r1);
    std::printf("  near: %.0f / %.0f\n", l1, r1);
    CHECK(r1 > l1 * 4.f);  // to the right
    run(s, snd::kRate * 2);
    p.pos = far_right;
    CHECK(s.play("Pistol.Fire", p) > 0);
    float l2 = 0, r2 = 0;
    run(s, 8192, &l2, &r2);
    std::printf("  far: %.0f / %.0f\n", l2, r2);
    CHECK(r2 < r1 * 0.2f && r2 > 0);  // 80 dB at 3000 units: about 0.12
}

TEST(a_channel_takes_one_sound_per_owner) {
    Fixture& f = fixture();
    if (!f.ok) return;
    snd::Sounds s;
    CHECK(s.open(f.path.c_str(), nullptr));
    snd::PlayParams p;
    p.entity = 7;
    p.gender = "female";
    const int a = s.play("Zombie.Rage", p);
    const int b = s.play("Zombie.Die", p);  // CHAN_VOICE too: replaces it
    CHECK(a > 0 && b > 0);
    CHECK(!s.playing(a));
    CHECK(s.playing(b));
}

// v0.65.0 [Bin engine.dll] at most 4 voices of one wave (3 on the weapon channel).
TEST(a_wave_plays_on_a_few_voices_at_most) {
    Fixture& f = fixture();
    if (!f.ok) return;
    snd::Sounds s;
    CHECK(s.open(f.path.c_str(), nullptr));
    const int si = s.view().find("Pistol.Fire");
    CHECK(si >= 0);
    if (si < 0) return;
    const vsnd::Script& sc = s.view().scripts[si];
    const float at[3] = {100, 0, 0};
    for (int k = 0; k < 40; ++k) {
        snd::PlayParams p;
        p.entity = 100 + k;
        p.pos = at;
        s.play("Pistol.Fire", p);
    }
    static int16_t buf[2 * 256];
    s.mix(buf, 256);
    const int limit = (sc.channel == vsnd::CHAN_WEAPON ? 3 : 4) * int(sc.wave_count);
    std::printf("  40 shots of %u waves: %d voices\n", sc.wave_count, s.stats().voices);
    CHECK(s.stats().voices <= limit && s.stats().voices >= 1);
}

TEST(looped_waves_keep_playing) {
    Fixture& f = fixture();
    if (!f.ok) return;
    snd::Sounds s;
    CHECK(s.open(f.path.c_str(), nullptr));
    const int id = s.play("c1m1.Fireloop02", snd::PlayParams());
    CHECK(id > 0);
    float l = 0;
    run(s, snd::kRate * 10, nullptr, nullptr);  // longer than the wave
    CHECK(s.playing(id));
    run(s, 4096, &l);
    CHECK(l > 0);
    s.stop(id, 0.5f);  // fades out
    CHECK(s.playing(id));
    run(s, snd::kRate);
    CHECK(!s.playing(id));
}

// v0.66.0 a voice made ready ahead of its time: silent and at its start until it is let go.
TEST(held_voices_wait_for_their_moment) {
    Fixture& f = fixture();
    if (!f.ok) return;
    snd::Sounds s;
    CHECK(s.open(f.path.c_str(), nullptr));
    snd::PlayParams p;
    p.held = p.music = true;
    const int id = s.play("Event.MissionStart_Mall", p);
    CHECK(id > 0);
    float l = 0;
    run(s, snd::kRate, &l);
    snd::Sounds::Clock c;
    CHECK(l == 0.f);
    CHECK(s.clock(id, &c));
    CHECK(c.played < 0 && c.length > 100 && !c.loops);
    s.go(id);
    run(s, snd::kRate * 2, &l);
    CHECK(l > 0);
    CHECK(s.clock(id, &c));
    CHECK_NEAR(c.played, 2.0, 1024.0 / snd::kRate + 1e-3);
    // Its share of the volume it was played with, not of whatever it had last.
    s.set_share(id, 0.5f);
    float half = 0, whole = 0;
    run(s, 4096);
    run(s, 8192, &half);
    s.set_share(id, 0.25f);
    s.set_share(id, 0.f);
    run(s, 8192);
    run(s, 8192, &whole);
    CHECK(half > 0 && whole == 0.f);
    s.set_share(id, 1.f);
    run(s, 4096);
    run(s, 8192, &whole);
    CHECK(whole > half);
    s.stop(id, 0.f);
    run(s, 8192);
    CHECK(!s.playing(id) && !s.clock(id, &c));
    // One that is never let go ends at once.
    const int never = s.play("Event.MissionStart_Mall", p);
    s.stop(never, 2.f);
    run(s, 1024);
    CHECK(!s.playing(never));
}

// v0.66.0 [Data] a mission start and the loop that follows it, on one track (game/music.h): the loop
// comes in on the start's tag, and the start plays to its end beside it.
TEST(the_music_plays_through_the_mixer) {
    Fixture& f = fixture();
    if (!f.ok) return;
    snd::Sounds s;
    CHECK(s.open(f.path.c_str(), nullptr));
    static const char kTable[] =
        "Event.MissionStart_Mall\ttrack=checkpoint\tqueue=Event.MissionStart_BaseLoop_Mall\tpriority=MEDIUM\ttags=108.197\tis=to_end,after_death\n"
        "Event.MissionStart_BaseLoop_Mall\ttrack=checkpoint\ttagtrack=checkpoint\tpriority=MEDIUM\tfade=5.0\n";
    music::Table table;
    CHECK(table.load(kTable, sizeof kTable - 1));
    music::MixerOutput out;
    out.open(&s);
    music::Deck deck;
    deck.open(&table, &out);
    deck.update(0);
    deck.play("Event.MissionStart_Mall");
    double now = 0, both = -1;
    float l = 0;
    int most = 0;
    const int step = 1024;
    for (; now < 125.0; now += static_cast<double>(step) / snd::kRate) {
        deck.update(now);
        run(s, step, now > 1 && now < 2 ? &l : nullptr);
        const int voices = s.stats().voices;
        most = std::max(most, voices);
        if (both < 0 && !std::strcmp(deck.playing("checkpoint"), "Event.MissionStart_BaseLoop_Mall")) both = now;
        if (now < 1) CHECK(voices == 1);
    }
    const snd::Stats st = s.stats();
    std::printf("  the loop came in at %.2f s; %d voices at most, %d in the end, %d streams, %u underruns\n", both, most, st.voices, st.streams, st.underruns);
    CHECK(l > 0);
    CHECK_NEAR(both, 108.197, 0.1);
    CHECK_EQ(most, 2);
    CHECK_EQ(st.voices, 1);  // the base loop
    CHECK_EQ(st.underruns, 0u);
    run(s, 8192, &l);
    CHECK(l > 0);
}

// v1.0.1 the converter writes a bank's samples as it decodes them: the same bank as when it is put
// together in memory, but for a few unused bytes before the samples where a wave is there and can't be used.
TEST(a_bank_written_wave_by_wave_is_the_same) {
    std::string dir = L4D2_GAME_DIR, err;
    if (const char* e = std::getenv("L4D2_GAME_DIR")) dir = e;
    gamefs::GameFS fs;
    if (!fs.mount_gameinfo(dir, "left4dead2", &err)) return;
    const std::vector<std::string> names = {"Zombie.Rage", "Pistol.Fire", "Player.Fall", "Event.MissionStart_Mall", "No.SuchSound", "ambient/no_such_wave.wav",
                                            "(ambient/fire/Interior_Fire02_stereo.wav", ")ambient/fire/interior_fire02_stereo.wav", "pistol.fire"};
    sndc::Result whole, piece;
    CHECK(sndc::convert(fs, names, &whole, &err));
    std::stringstream kept, file;
    CHECK(whole.write(kept));
    int told = 0;
    piece.to = &file;
    piece.progress = [&](int, size_t) { ++told; };
    CHECK(sndc::convert(fs, names, &piece, &err));
    CHECK(piece.samples.empty());
    CHECK(static_cast<bool>(piece.progress));
    const std::string a = kept.str(), b = file.str();
    vsnd::View va, vb;
    const char* why = "";
    CHECK(vsnd::parse(a.data(), a.size(), &va, &why));
    CHECK(vsnd::parse(b.data(), b.size(), &vb, &why));
    CHECK_EQ(piece.scripts, whole.scripts);
    CHECK_EQ(piece.waves, whole.waves);
    CHECK_EQ(piece.sample_bytes, whole.sample_bytes);
    CHECK_EQ(piece.warnings.size(), whole.warnings.size());
    CHECK_EQ(vb.header->samples.count, va.header->samples.count);
    CHECK_EQ(b.size() - vb.header->samples.offset, a.size() - va.header->samples.offset);
    CHECK(vb.header->samples.offset >= va.header->samples.offset && vb.header->samples.offset < va.header->samples.offset + 256);
    CHECK(!std::memcmp(b.data() + vb.header->samples.offset, a.data() + va.header->samples.offset, a.size() - va.header->samples.offset));
    CHECK(!std::memcmp(b.data() + sizeof(vsnd::Header), a.data() + sizeof(vsnd::Header), va.header->samples.offset - sizeof(vsnd::Header)));
    std::printf("  %d scripts, %d waves, %zu KB; samples from byte %u (in memory: %u)\n", piece.scripts, piece.waves, b.size() / 1024,
                vb.header->samples.offset, va.header->samples.offset);
    // A drive that is full: it says so, and does not decode on.
    struct Full : std::streambuf {
        size_t left = 3000000;
        std::streamsize xsputn(const char*, std::streamsize n) override {
            if (static_cast<size_t>(n) > left) return 0;
            left -= static_cast<size_t>(n);
            return n;
        }
        int overflow(int) override { return -1; }
    } full;
    std::ostream drive(&full);
    sndc::Result none;
    none.to = &drive;
    CHECK(!sndc::convert(fs, names, &none, &err));
    std::printf("  a full drive: \"%s\"\n", err.c_str());
}

// [Data] scripts/soundmixers.txt "unaliveLayer": while the theme of a won finale plays (it does until the
// credits are over), nothing of the level is heard: its ambience, the shots and the infected fade within 1 s.
TEST(the_credits_music_silences_the_level) {
    std::string dir = L4D2_GAME_DIR, err;
    if (const char* e = std::getenv("L4D2_GAME_DIR")) dir = e;
    gamefs::GameFS fs;
    if (!fs.mount_gameinfo(dir, "left4dead2", &err)) return;
    std::vector<uint8_t> text;
    CHECK(fs.read("scripts/soundmixers.txt", text));
    snd::SoundMixers m;
    CHECK(m.load(reinterpret_cast<const char*>(text.data()), text.size()));
    auto source = [](const char* wave, bool local = false, const char* cls = "") {
        snd::MixSource ms;
        ms.wave = wave;
        ms.local_player = local;
        ms.classname = cls;
        ms.soundlevel = 75;
        return ms;
    };
    const snd::MixSource theme = source("music/unalive/themonsterswithin.wav");
    const snd::MixSource level[] = {source("npc/infected/action/rage/female/rage_64.wav"), source("npc/infected/idle/breathing/breathing01.wav"),
                                    source("ambient/ambience/tunnel_tone_loop.wav"),
                                    source("weapons/pistol/gunfire/pistol_fire.wav", true, "player"), source("weapons/rifle/gunfire/rifle_fire_1.wav"),
                                    source("ambient/fire/interior_fire02_stereo.wav"), source("animation/plane_c1_outro.wav"), source("vehicles/c130/c130_idle.wav"),
                                    source("physics/glass/glass_impact_hard1.wav"), source("doors/checkpoint_door_open.wav"), source("music/mob/mallgermm1a.wav")};
    for (const snd::MixSource& s : level) CHECK(m.volume(s) > 0.05f);
    CHECK(m.volume(theme) > 0.05f);
    std::vector<float> sums(m.group_count(), 0.f);
    const snd::MixMatch hit = m.match(theme);
    for (int i = 0; i < hit.count; ++i) sums[static_cast<size_t>(hit.groups[i])] = 0.7f;
    double t = 100;
    for (int i = 0; i < 11; ++i) m.update(sums.data(), t += 0.101);  // (it moves every 0.1 s)
    for (const snd::MixSource& s : level) {
        if (m.volume(s) > 1e-4f) std::printf("  %s: %.3f\n", s.wave, m.volume(s));
        CHECK_NEAR(m.volume(s), 0.f, 1e-4);
    }
    CHECK_NEAR(m.volume(theme), 1.f, 1e-4);
    // [Data] Default_Mix gives the survivors' voices a solo of their own (0.35): what they still say stays audible.
    CHECK_NEAR(m.volume(source("player/survivor/voice/gambler/reloading01.wav")), 1.2f * 0.35f, 1e-4);
    std::fill(sums.begin(), sums.end(), 0.f);
    m.update(sums.data(), t += 0.101);
    for (const snd::MixSource& s : level) CHECK(m.volume(s) > 0.05f);  // the theme is over
}

// [Data] scripts/soundmixers.txt: the first group (top to bottom) that includes a sound and that
// Default_Mix sets gives its volume; music plays below full volume.
TEST(mix_groups_set_the_volumes) {
    std::string dir = L4D2_GAME_DIR, err;
    if (const char* e = std::getenv("L4D2_GAME_DIR")) dir = e;
    gamefs::GameFS fs;
    if (!fs.mount_gameinfo(dir, "left4dead2", &err)) return;
    std::vector<uint8_t> text;
    CHECK(fs.read("scripts/soundmixers.txt", text));
    snd::SoundMixers m;
    CHECK(m.load(reinterpret_cast<const char*>(text.data()), text.size()));
    std::printf("  %zu group rules\n", m.group_count());
    auto vol = [&](const char* wave, bool local = false, const char* cls = "", float lvl = 75) {
        snd::MixSource ms;
        ms.wave = wave;
        ms.local_player = local;
        ms.classname = cls;
        ms.soundlevel = lvl;
        return m.volume(ms);
    };
    // v0.65.0: the voices' solo (0.35) leaves every other group at 65%.
    CHECK_NEAR(m.solo_total(), 0.35, 1e-5);
    CHECK_NEAR(vol("player/survivor/voice/gambler/reloading01.wav"), 1.2, 1e-5);        // globalSurvivorVO
    CHECK_NEAR(vol("player/survivor/voice/gambler/reloading01.wav", true), 0.87 * 0.75, 1e-5);  // localSurvivorVO, solo 0.1
    const float duck = 0.65f;
    CHECK(std::fabs(vol("music/stmusic/southofhuman.wav") - 0.4f * duck) < 1e-5f);      // stMusic
    CHECK(std::fabs(vol("music/mob/mallgermm1a.wav") - 0.98f * duck) < 1e-5f);          // mobMusic
    CHECK(std::fabs(vol("music/cpmusic/prayfordeath.wav") - 0.35f * duck) < 1e-5f);     // cpMusic
    CHECK(std::fabs(vol("music/something_else.wav") - 0.7f * duck) < 1e-5f);            // Music
    CHECK(std::fabs(vol("ambient/ambience/tunnel_tone_loop.wav") - 0.55f * duck) < 1e-5f);  // Ambient
    CHECK(std::fabs(vol("weapons/pistol/gunfire/pistol_fire.wav", true, "player") - 0.6f * duck) < 1e-5f);  // localSurvivorGunFire
    CHECK(std::fabs(vol("npc/infected/action/rageat/rage_at_victim01.wav", false, "infected") - 0.98f * duck) < 1e-5f);  // InfectedRageAt
    CHECK(std::fabs(vol("doors/door_squeek1.wav") - 0.7f * duck) < 1e-5f);              // Doors
    CHECK(std::fabs(vol("nothing/known.wav") - 0.7f * duck) < 1e-5f);                   // All
    // [Bin engine.dll] the level column: a teammate's voice (globalSurvivorVO, 1.35) and the
    // player's own (localSurvivorVO, 1.7) carry farther; other groups keep their level (1.0).
    auto level = [&](const char* wave, bool local) {
        snd::MixSource ms;
        ms.wave = wave;
        ms.local_player = local;
        ms.soundlevel = 75;
        float lv = 0;
        m.volume(ms, &lv);
        return lv;
    };
    CHECK(std::fabs(level("player/survivor/voice/gambler/reloading01.wav", false) - 1.35f) < 1e-5f);
    CHECK(std::fabs(level("player/survivor/voice/gambler/reloading01.wav", true) - 1.7f) < 1e-5f);
    CHECK(std::fabs(level("ambient/ambience/tunnel_tone_loop.wav", false) - 1.f) < 1e-5f);

    // In the mixer: the same music voice peaks lower with the mixers set.
    Fixture& f = fixture();
    if (!f.ok) return;
    float full = 0, mixed = 0;
    {
        snd::Sounds s;
        CHECK(s.open(f.path.c_str(), nullptr));
        s.play("Event.MissionStart_Mall", music_voice());
        run(s, 48000, &full);
    }
    {
        snd::Sounds s;
        CHECK(s.open(f.path.c_str(), nullptr));
        s.set_mixers(&m);
        s.play("Event.MissionStart_Mall", music_voice());
        run(s, 48000, &mixed);
    }
    std::printf("  music peak: %.0f at full volume, %.0f mixed\n", full, mixed);
    CHECK(full > 0 && mixed > 0 && mixed < full);
}

// v1.0.6 A wave's rules are looked up once and kept by its number: the same groups come out as when they are looked for
// each time, whoever makes the sound, wherever it was first made.
TEST(rules_kept_by_a_waves_number_are_the_same) {
    std::string dir = L4D2_GAME_DIR, err;
    if (const char* e = std::getenv("L4D2_GAME_DIR")) dir = e;
    gamefs::GameFS fs;
    if (!fs.mount_gameinfo(dir, "left4dead2", &err)) return;
    std::vector<uint8_t> text;
    CHECK(fs.read("scripts/soundmixers.txt", text));
    snd::SoundMixers m;
    CHECK(m.load(reinterpret_cast<const char*>(text.data()), text.size()));
    const char* const waves[] = {
        "player/survivor/voice/gambler/reloading01.wav", "player/survivor/voice/coach/hurrah01.wav", "music/stmusic/southofhuman.wav", "music/mob/mallgermm1a.wav",
        "music/cpmusic/prayfordeath.wav", "music/something_else.wav", "ambient/ambience/tunnel_tone_loop.wav", "weapons/pistol/gunfire/pistol_fire.wav",
        "npc/infected/action/rageat/rage_at_victim01.wav", "npc/infected/idle/mumbling01.wav", "doors/door_squeek1.wav", "nothing/known.wav", "player/footsteps/survivor/walk/concrete1.wav",
        "player/tank/voice/yell/tank_yell_01.wav", "player/boomer/explode/explo_medium_09.wav", "physics/glass/glass_sheet_break1.wav", "weapons/hegrenade/explode3.wav", "ui/menu_accept.wav", ""};
    const char* const classes[] = {"", "player", "infected", "witch", "ambient_generic", "prop_door_rotating", "weapon_pistol"};
    int looks = 0, differ = 0;
    for (int round = 0; round < 2; ++round)
        for (size_t w = 0; w < sizeof waves / sizeof waves[0]; ++w)
            for (const char* c : classes)
                for (int channel : {-1, 0, 1, 2, 6})
                    for (float level : {0.f, 60.f, 75.f, 90.f, 140.f})
                        for (bool own : {false, true}) {
                            snd::MixSource s;
                            s.wave = waves[w];
                            s.classname = c;
                            s.channel = channel;
                            s.soundlevel = level;
                            s.local_player = own;
                            const snd::MixMatch plain = m.match(s);
                            s.wave_id = static_cast<int>(w * 700);  // (far apart: the list of numbers grows)
                            const snd::MixMatch kept = m.match(s);
                            ++looks;
                            bool same = plain.mix == kept.mix && plain.count == kept.count;
                            for (int k = 0; same && k < plain.count; ++k) same = plain.groups[k] == kept.groups[k];
                            differ += !same;
                        }
    std::printf("  %d looks, %d differ\n", looks, differ);
    CHECK(looks > 10000 && differ == 0);
}

// Soundscapes: the nearest visible env_soundscape in range picks the soundscape; its loop fades
// in over the fadetime; its random sound plays within its time range; leaving for another
// soundscape fades the loop out.
TEST(soundscapes_fade_loops_and_play_randoms) {
    Fixture& f = fixture();
    if (!f.ok) return;
    snd::Sounds s;
    CHECK(s.open(f.path.c_str(), nullptr));
    const char* text =
        "\"a\" { \"fadetime\" \"1\" \"playlooping\" { \"volume\" \".5\" \"wave\" \"(ambient\\fire\\Interior_Fire02_stereo.wav\" \"position\" \"random\" }\n"  // v1.0.6 [Data] some are written with backslashes
        "  \"playsoundscape\" { \"name\" \"gusts\" \"volume\" \".5\" } }\n"
        "\"gusts\" { \"playrandom\" { \"time\" \"1,2\" \"volume\" \"1\" \"position\" \"random\" \"rndwave\" { \"none.wav\" \"ambient/Random_Amb_sounds/ThinWindGust_01.wav\" } } }\n"  // v1.0.6 and two in a line
        "\"b\" { \"fadetime\" \"1\" }\n";
    snd::Soundscapes ss;
    CHECK(ss.load(text, std::strlen(text)));
    std::vector<snd::Soundscapes::Emitter> ems(2);
    ems[0].radius = 100;
    ems[0].soundscape = "a";
    ems[1].pos[0] = 1000;
    ems[1].radius = 100;
    ems[1].soundscape = "b";
    ss.set_emitters(ems);
    auto see = [](const float*, const float*) { return true; };
    const float at_a[3] = {10, 0, 0}, at_b[3] = {990, 0, 0}, nowhere[3] = {500, 0, 0};
    ss.update(0.1f, s, at_a, see);
    CHECK(ss.current() == "a");
    run(s, 2048);
    CHECK_EQ(s.stats().voices, 1);  // the loop, still silent
    float l = 0;
    for (int i = 0; i < 25; ++i) {  // 2.5 s: faded in, and a gust or two
        ss.update(0.1f, s, at_a, see);
        run(s, snd::kRate / 10, &l);
    }
    CHECK(l > 0);
    CHECK(s.stats().loads >= 2);  // the loop's and the gust's waves were loaded
    ss.update(0.3f, s, nowhere, see);  // out of every radius: stays
    CHECK(ss.current() == "a");
    ss.update(0.3f, s, at_b, see);
    CHECK(ss.current() == "b");
    for (int i = 0; i < 20; ++i) {
        ss.update(0.1f, s, at_b, see);
        run(s, snd::kRate / 10);
    }
    run(s, snd::kRate * 12);  // gusts in flight end (the wave is 10.6 s)
    CHECK_EQ(s.stats().voices, 0);
}

// [Bin client.dll] "positionoverride" on a playsoundscape places its sub-soundscape's
// position-less sounds at that position (c1m2's store: "urban.flies" at position 0), so a loop
// far from the listener is quiet where an unplaced one would play everywhere.
TEST(position_override_places_the_ambient_sounds) {
    Fixture& f = fixture();
    if (!f.ok) return;
    const char* text =
        "\"store\" { \"fadetime\" \"0.1\" \"playsoundscape\" { \"positionoverride\" \"0\" \"name\" \"flies\" } }\n"
        "\"flies\" { \"playlooping\" { \"volume\" \"0.7\" \"soundlevel\" \"SNDLVL_50dB\" \"wave\" \"ambient/creatures/housefly_loop_01.wav\" } }\n";
    auto peak = [&](bool placed) {
        snd::Sounds s;
        CHECK(s.open(f.path.c_str(), nullptr));
        snd::Soundscapes ss;
        CHECK(ss.load(text, std::strlen(text)));
        std::vector<snd::Soundscapes::Emitter> ems(1);
        ems[0].radius = -1;
        ems[0].soundscape = "store";
        ems[0].has_position[0] = placed;
        ems[0].positions[0][0] = 1500;  // far: a 50 dB sound is gone by then
        ss.set_emitters(ems);
        auto see = [](const float*, const float*) { return true; };
        const float at[3] = {0, 0, 0};
        float l = 0;
        for (int i = 0; i < 10; ++i) {
            ss.update(0.1f, s, at, see);
            run(s, snd::kRate / 10, &l);
        }
        return l;
    };
    const float everywhere = peak(false), placed = peak(true);
    std::printf("  flies peak: %.0f unplaced, %.0f at position 0\n", everywhere, placed);
    CHECK(everywhere > 0);
    CHECK(placed < everywhere * 0.1f);
}

TEST_MAIN()
