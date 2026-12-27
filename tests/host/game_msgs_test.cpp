// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.61.0 the in-game messages (source/net/game_msgs.h): each round-trips; a body cut short,
// grown by a byte, or random never decodes into anything out of range.
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "connection.h"
#include "game_msgs.h"
#include "test.h"

using namespace net;

namespace {

template <class M>
size_t encode(const M& m, uint8_t* buf, size_t cap) {
    Writer w(buf, cap);
    if (!write(w, m)) return 0;
    return w.size();
}

template <class M>
bool decode(const uint8_t* buf, size_t n, M* out) {
    Reader r(buf, n);
    return read(r, out);
}

// Every shorter body fails, and one byte more fails.
template <class M>
bool strict(const M& m) {
    uint8_t buf[kMaxMessage + 1];
    const size_t n = encode(m, buf, kMaxMessage);
    if (!n) return false;
    M out;
    for (size_t k = 0; k < n; ++k)
        if (decode(buf, k, &out)) return false;
    buf[n] = 0;
    return !decode(buf, n + 1, &out);
}

uint32_t rng = 12345;
uint32_t next() {
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng;
}

}  // namespace

TEST(cmd_round_trip) {
    CmdMsg c;
    c.seq = 7;
    c.time_ms = 0xFFFFFFF0u;  // v0.62.5 the sender's clock
    c.pos[0] = 100.5f, c.pos[1] = -2000.f, c.pos[2] = 64.f;
    c.vel[0] = 220.f;
    c.yaw = 90.f;
    c.pitch = -30.f;
    c.ducked = true;
    strcpy(c.weapon, "weapon_rifle_ak47");
    c.action = BodyAction::PourGas;
    uint8_t buf[kMaxMessage];
    const size_t n = encode(c, buf, sizeof buf);
    CHECK(n > 0);
    CmdMsg o;
    CHECK(decode(buf, n, &o));
    CHECK_EQ(o.seq, 7u);
    CHECK_EQ(o.time_ms, 0xFFFFFFF0u);
    CHECK_NEAR(o.pos[1], -2000.f, 0.01f);
    CHECK_NEAR(o.pitch, -30.f, 0.1f);
    CHECK(o.ducked);
    CHECK(strcmp(o.weapon, "weapon_rifle_ak47") == 0);
    CHECK(o.action == BodyAction::PourGas);
    CHECK(strict(c));
    c.action = BodyAction::kCount;  // not an action: refused
    CHECK(!decode(buf, encode(c, buf, sizeof buf), &o));
}

TEST(hits_bounds) {
    HitsMsg h;
    h.count = 2;
    h.h[0].uid = 5, h.h[0].amount = 20.f, h.h[0].headshot = true, h.h[0].round = 5;
    h.h[1].uid = 9, h.h[1].amount = 4000.f;
    uint8_t buf[kMaxMessage];
    size_t n = encode(h, buf, sizeof buf);
    HitsMsg o;
    CHECK(decode(buf, n, &o));
    CHECK_EQ(o.count, 2);
    CHECK(o.h[0].headshot && o.h[0].round == 5 && !o.h[1].headshot && o.h[1].round == 0);
    CHECK(strict(h));
    // Damage out of range, none at all, and an empty batch are refused.
    h.h[1].amount = 1e9f;
    n = encode(h, buf, sizeof buf);
    CHECK(!decode(buf, n, &o));
    h.h[1].amount = NAN;
    n = encode(h, buf, sizeof buf);
    CHECK(!decode(buf, n, &o));
    h.count = 0;
    n = encode(h, buf, sizeof buf);
    CHECK(!decode(buf, n, &o));
}

TEST(infected_full_fits) {
    InfectedMsg m;
    m.time_ms = 123456u;
    m.count = kNetMaxInfected;
    for (int i = 0; i < m.count; ++i) {
        m.a[i].uid = static_cast<uint32_t>(i + 1);
        m.a[i].pos[0] = static_cast<float>(i) * 10.f;
        m.a[i].lib = 1;
        m.a[i].seq = static_cast<int16_t>(i);
        m.a[i].cycle = 0.5f;
        m.a[i].rate = 1.f;
        m.a[i].dead = i & 1;
        m.a[i].mood = static_cast<uint8_t>(i % (kMaxMood + 1));
        m.a[i].sees = (i & 2) != 0;
        m.a[i].fallen = (i & 4) != 0;
        m.a[i].head_shot = (i & 8) != 0;
        m.a[i].tongue = i == 3 || i == 20 ? 1 : i == 0 || i == 31 ? 2 : 0;
        for (int k = 0; k < 3; ++k) m.a[i].tip[k] = static_cast<float>(i * 7 + k);
    }
    uint8_t buf[kMaxMessage];
    const size_t n = encode(m, buf, sizeof buf);
    CHECK(n > 0 && n <= kMaxMessage);
    InfectedMsg o;
    CHECK(decode(buf, n, &o));
    CHECK_EQ(o.count, kNetMaxInfected);
    CHECK_EQ(o.time_ms, 123456u);
    std::printf("  a full infected snapshot: %u bytes\n", static_cast<unsigned>(n));
    CHECK_NEAR(o.a[31].cycle, 0.5f, 0.001f);
    CHECK(o.a[31].dead);
    for (int i = 0; i < o.count; ++i)
        CHECK(o.a[i].mood == m.a[i].mood && o.a[i].sees == m.a[i].sees && o.a[i].fallen == m.a[i].fallen && o.a[i].head_shot == m.a[i].head_shot);
    for (int i = 0; i < o.count; ++i) {
        CHECK_EQ(o.a[i].tongue, m.a[i].tongue);
        for (int k = 0; k < 3; ++k) CHECK_NEAR(o.a[i].tip[k], m.a[i].tongue ? m.a[i].tip[k] : 0.f, 0.1f);
    }
    CHECK(strict(m));
}

TEST(survivors_and_stats) {
    SurvivorsMsg s;
    s.count = 4;
    for (int i = 0; i < 4; ++i) {
        strcpy(s.s[i].character, "Gambler");
        s.s[i].owner = i == 0 ? 0 : 255;
        s.s[i].health = 100;
        s.s[i].life = 1;
        strcpy(s.s[i].weapon, "weapon_pistol");
    }
    CHECK(strict(s));
    StatsMsg st;
    st.count = 2;
    strcpy(st.row[0].character, "Coach");
    strcpy(st.row[1].character, "Mechanic");
    st.row[1].v[3] = 12;
    uint8_t buf[kMaxMessage];
    const size_t n = encode(st, buf, sizeof buf);
    StatsMsg o;
    CHECK(decode(buf, n, &o));
    CHECK_EQ(o.row[1].v[3], 12);
    CHECK(strict(st));
}

TEST(inputs_map_spawn) {
    InputsMsg in;
    in.count = 3;
    for (int i = 0; i < 3; ++i) {
        in.in[i].entity = static_cast<uint16_t>(100 + i);
        strcpy(in.in[i].input, "Open");
        strcpy(in.in[i].param, i == 1 ? "0.5" : "");
    }
    CHECK(strict(in));
    MapMsg m;
    strcpy(m.map, "c1m2_streets");
    m.next_chapter = true;
    CHECK(strict(m));
    SpawnMsg sp;
    sp.count = 1;
    sp.s[0].uid = 44;
    strcpy(sp.s[0].model, "common_male_tshirt_cargos");
    CHECK(strict(sp));
    ShoveMsg sh;
    sh.fwd[0] = 1.f;
    CHECK(strict(sh));
    UseMsg u;
    u.entity = 900;
    CHECK(strict(u));
    ItemMsg it;
    it.item = ItemUse::KitSelf;
    CHECK(strict(it));
    ReadyMsg r;
    strcpy(r.map, "c1m1_hotel");
    CHECK(strict(r));
}

// Random bodies: whatever decodes stays inside the fixed limits.
TEST(fuzz) {
    uint8_t buf[kMaxMessage];
    for (int round = 0; round < 20000; ++round) {
        const size_t n = next() % sizeof buf;
        for (size_t k = 0; k < n; ++k) buf[k] = static_cast<uint8_t>(next());
        // Small counts make the decoders reach their bodies.
        if (n > 0 && (round & 1)) buf[0] = static_cast<uint8_t>(next() % 4);
        CmdMsg c;
        if (decode(buf, n, &c)) CHECK(isfinite(c.pos[0]) && fabsf(c.pos[0]) <= kMaxCoord);
        HitsMsg h;
        if (decode(buf, n, &h)) CHECK(h.count <= kNetMaxHits);
        InfectedMsg im;
        if (decode(buf, n, &im)) CHECK(im.count <= kNetMaxInfected);
        SurvivorsMsg sm;
        if (decode(buf, n, &sm)) CHECK(sm.count <= kMaxPlayers);
        InputsMsg in;
        if (decode(buf, n, &in)) {
            CHECK(in.count <= kNetMaxInputs);
            for (int k = 0; k < in.count; ++k) CHECK(strlen(in.in[k].input) <= kInputMax);
        }
        SpawnMsg sp;
        if (decode(buf, n, &sp)) CHECK(sp.count <= kNetMaxSpawns);
        StatsMsg st;
        if (decode(buf, n, &st)) CHECK(st.count <= kMaxPlayers);
        MapMsg m;
        if (decode(buf, n, &m)) CHECK(m.map[0] != 0);
        ShoveMsg sh;
        if (decode(buf, n, &sh)) CHECK(isfinite(sh.fwd[0]));
        ItemMsg it;
        if (decode(buf, n, &it)) CHECK(static_cast<int>(it.item) < static_cast<int>(ItemUse::kCount));
        MusicMsg mu;
        if (decode(buf, n, &mu)) CHECK(static_cast<int>(mu.cue) < static_cast<int>(Cue::kCount));
        HurtMsg hurt;
        if (decode(buf, n, &hurt)) CHECK(hurt.amount >= 1 && hurt.amount <= 100 && hurt.kind <= 3 && (hurt.kind != 3 || hurt.id <= 3));
        SpitMsg blob;
        if (decode(buf, n, &blob)) {
            CHECK(blob.count <= kNetMaxPieces && blob.age >= 0.f && blob.age <= kMaxSpitAge);
            for (int k = 0; k < 3; ++k) CHECK(fabsf(blob.pos[k]) <= kMaxCoord && fabsf(blob.vel[k]) <= 4096.f);
            for (int p = 0; p < blob.count; ++p) CHECK(isfinite(blob.at[p][0]) && isfinite(blob.at[p][1]) && isfinite(blob.at[p][2]));
        }
    }
}

TEST(v062_messages) {
    ItemOpsMsg ops;
    ops.count = 2;
    ops.op[0].op = ItemOp::Add;
    strcpy(ops.op[0].cls, "weapon_pipe_bomb");
    ops.op[0].flags = NetItem::kFlying | NetItem::kLive;
    ops.op[0].vec[0] = 600.f;
    ops.op[1].op = ItemOp::Gone;
    ops.op[1].index = 40;
    CHECK(strict(ops));
    uint8_t buf[kMaxMessage];
    // A client's operation in the host's list is refused, and the other way round.
    ops.op[1].op = ItemOp::Take;
    size_t n = encode(ops, buf, sizeof buf);
    ItemOpsMsg o;
    CHECK(!decode(buf, n, &o));
    ItemReqMsg rq;
    rq.item.op = ItemOp::Throw;
    strcpy(rq.item.cls, "weapon_molotov");
    CHECK(strict(rq));
    rq.item.op = ItemOp::Add;
    n = encode(rq, buf, sizeof buf);
    ItemReqMsg ro;
    CHECK(!decode(buf, n, &ro));
    TakeOkMsg tk;
    tk.item.op = ItemOp::Take;
    tk.item.clip = 30, tk.item.reserve = 360;
    CHECK(strict(tk));
    EntDamageMsg ed;
    ed.entity = 12, ed.amount = 50.f;
    CHECK(strict(ed));
    EntOutputMsg eo;
    eo.output = EntOutputName::UseFinished;
    CHECK(strict(eo));
    HelpMsg hm;
    hm.kind = HelpKind::Revive;
    strcpy(hm.target, "Coach");
    CHECK(strict(hm));
    VoteMsg vm;
    CHECK(strict(vm));
    SkipMsg sk;
    CHECK(strict(sk));
    SpeakMsg sp;
    strcpy(sp.character, "Gambler");
    strcpy(sp.sound, "player/survivor/voice/gambler/reloading01.wav");
    CHECK(strict(sp));
    strcpy(sp.sound, "../../etc");
    n = encode(sp, buf, sizeof buf);
    SpeakMsg so;
    CHECK(!decode(buf, n, &so));
    FeedMsg fm;
    fm.cls = 3;
    strcpy(fm.by, "Producer");
    CHECK(strict(fm));
    MusicMsg mm;  // v0.66.0
    mm.cue = Cue::Stage;
    mm.piece = 0xDEADBEEFu;
    mm.finale = mm.resting = true;
    mm.spawn = 8;
    mm.stop = 2;
    mm.scan = 1;
    CHECK(strict(mm));
    MusicMsg mo;
    n = encode(mm, buf, sizeof buf);
    CHECK(decode(buf, n, &mo) && mo.cue == Cue::Stage && mo.piece == 0xDEADBEEFu && mo.finale && mo.resting && mo.spawn == 8 && mo.stop == 2 && mo.scan == 1);
    buf[0] = static_cast<uint8_t>(Cue::kCount);
    CHECK(!decode(buf, n, &mo));
    EntSpawnMsg es;
    es.entity = 2000;
    strcpy(es.cls, "info_target");
    es.count = 2;
    strcpy(es.key[0], "targetname");
    strcpy(es.value[0], "gascan_1");
    strcpy(es.key[1], "origin");
    strcpy(es.value[1], "1 2 3");
    CHECK(strict(es));
    strcpy(es.value[1], "1 \" 2");  // a quote: refused
    n = encode(es, buf, sizeof buf);
    EntSpawnMsg eso;
    CHECK(!decode(buf, n, &eso));
}

TEST(who_hurt_a_player) {  // v1.0.3
    uint8_t buf[kMaxMessage];
    HurtMsg m, o;
    m.amount = 5, m.kind = 2, m.id = 0x80000001u;
    CHECK(strict(m));
    size_t n = encode(m, buf, sizeof buf);
    CHECK(decode(buf, n, &o) && o.amount == 5 && o.kind == 2 && o.id == 0x80000001u);
    auto bad = [&](int amount, int kind, uint32_t id) {
        m.amount = static_cast<uint8_t>(amount), m.kind = static_cast<uint8_t>(kind), m.id = id;
        const size_t k = encode(m, buf, sizeof buf);
        return !decode(buf, k, &o);
    };
    CHECK(bad(0, 2, 1) && bad(101, 2, 1) && bad(5, 4, 0) && bad(5, 3, 4) && bad(5, 1, 7) && bad(5, 0, 7));
    CHECK(!bad(100, 3, 3) && !bad(1, 0, 0) && !bad(1, 1, 0));
}

TEST(a_spit_and_its_pool) {  // v0.66.2
    uint8_t buf[kMaxMessage];
    SpitMsg m, o;
    m.id = 77;
    m.age = 0.25f;
    m.pos[0] = -100.f, m.vel[1] = 900.f;
    m.turn[0] = -10.f, m.turn[1] = 7.5f;
    m.falls = true;
    CHECK(strict(m));
    size_t n = encode(m, buf, sizeof buf);
    CHECK(decode(buf, n, &o) && o.what == SpitWhat::Flies && o.id == 77 && o.age == 0.25f && o.pos[0] == -100.f && o.vel[1] == 900.f);
    CHECK(o.turn[0] == -10.f && o.turn[1] == 7.5f && o.falls && !o.slowed);
    m.vel[1] = 5000.f;  // too fast
    n = encode(m, buf, sizeof buf);
    CHECK(!decode(buf, n, &o));
    m.vel[1] = NAN;
    n = encode(m, buf, sizeof buf);
    CHECK(!decode(buf, n, &o));
    SpitMsg b;
    b.what = SpitWhat::Burst;
    b.id = 77;
    CHECK(strict(b));
    SpitMsg p;
    p.what = SpitWhat::Pool;
    p.id = 78;
    p.age = 0.9f;
    p.count = kNetMaxPieces;
    for (int k = 0; k < p.count; ++k) p.at[k][0] = 60.f * static_cast<float>(k), p.at[k][2] = -8.f;
    CHECK(strict(p));
    n = encode(p, buf, sizeof buf);
    CHECK(decode(buf, n, &o) && o.what == SpitWhat::Pool && o.count == kNetMaxPieces && o.at[9][0] == 540.f && o.at[9][2] == -8.f);
    p.count = 0;  // a pool of nothing
    n = encode(p, buf, sizeof buf);
    CHECK(!decode(buf, n, &o));
    p.count = 1;
    p.age = -1.f;
    n = encode(p, buf, sizeof buf);
    CHECK(!decode(buf, n, &o));
    p.age = 1.f;
    p.at[0][1] = 1e9f;  // off the map
    n = encode(p, buf, sizeof buf);
    CHECK(!decode(buf, n, &o));
}

TEST(v062_fuzz) {
    uint8_t buf[kMaxMessage];
    for (int round = 0; round < 20000; ++round) {
        const size_t n = next() % sizeof buf;
        for (size_t k = 0; k < n; ++k) buf[k] = static_cast<uint8_t>(next());
        if (n > 0 && (round & 1)) buf[0] = static_cast<uint8_t>(next() % 4);
        ItemOpsMsg ops;
        if (decode(buf, n, &ops)) CHECK(ops.count <= kNetMaxItemOps);
        ItemReqMsg rq;
        if (decode(buf, n, &rq)) CHECK(static_cast<int>(rq.item.op) < static_cast<int>(ItemOp::kCount));
        EntSpawnMsg es;
        if (decode(buf, n, &es)) CHECK(es.count <= kNetMaxKeys);
        SpeakMsg sp;
        if (decode(buf, n, &sp)) CHECK(strstr(sp.sound, "..") == nullptr);
        HelpMsg hm;
        if (decode(buf, n, &hm)) CHECK(static_cast<int>(hm.kind) < static_cast<int>(HelpKind::kCount));
        EntDamageMsg ed;
        if (decode(buf, n, &ed)) CHECK(ed.amount > 0.f && ed.amount <= kMaxDamage);
    }
}

TEST_MAIN()
