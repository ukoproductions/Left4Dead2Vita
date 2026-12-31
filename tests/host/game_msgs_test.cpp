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

// v1.1.0 what struck, and the blood of it.
TEST(blow_and_gore) {
    HitsMsg h;
    h.count = 2;
    h.h[0].uid = 5, h.h[0].amount = 50.f, h.h[0].group = 1;
    blow::Blow& b = h.h[0].blow;
    b.kind = blow::Kind::Swing, b.flags = blow::kSlash | blow::kHeads, b.hitbox = 14;
    b.from = swing::Side::E, b.to = swing::Side::W, b.yaw = -30.f, b.amount = 50.f;
    b.at[0] = 100.f, b.at[1] = -20.f, b.at[2] = 64.f;
    b.dir[0] = 0.6f, b.dir[1] = -0.8f;
    b.push[2] = -1.f;
    h.h[1].uid = 6, h.h[1].amount = 1.f;
    uint8_t buf[kMaxMessage];
    HitsMsg o;
    CHECK(decode(buf, encode(h, buf, sizeof buf), &o));
    const blow::Blow& r = o.h[0].blow;
    CHECK(r.kind == b.kind && r.flags == b.flags && r.hitbox == 14 && r.from == b.from && r.to == b.to && blow::stains(r.amount) == 4);
    CHECK_NEAR(r.yaw, 330.f, 0.02f);
    CHECK_NEAR(r.dir[0], 0.6f, 1e-3f);
    CHECK_NEAR(r.dir[1], -0.8f, 1e-3f);
    CHECK_NEAR(r.push[2], -1.f, 1e-3f);
    CHECK(r.at[1] == -20.f && o.h[1].blow.kind == blow::Kind::None);
    CHECK(strict(h));
    auto bad = [&](void (*spoil)(blow::Blow&)) {
        HitsMsg x = h;
        spoil(x.h[0].blow);
        return !decode(buf, encode(x, buf, sizeof buf), &o);
    };
    CHECK(bad([](blow::Blow& x) { x.kind = blow::Kind::kCount; }) && bad([](blow::Blow& x) { x.flags = 32; }));
    CHECK(bad([](blow::Blow& x) { x.hitbox = 63; }) && bad([](blow::Blow& x) { x.from = static_cast<swing::Side>(9); }));
    CHECK(bad([](blow::Blow& x) { x.at[2] = NAN; }) && bad([](blow::Blow& x) { x.at[0] = 1e6f; }));
    // The most of them fit in a message.
    h.count = kNetMaxHits;
    for (HitMsg& m : h.h) m = h.h[0];
    CHECK(encode(h, buf, sizeof buf) > 0);
    CHECK(decode(buf, encode(h, buf, sizeof buf), &o) && o.count == kNetMaxHits);

    GoreMsg g, q;
    g.count = 2;
    g.b[0].uid = 9, g.b[0].by = 2, g.b[0].kind = blow::Kind::Bullet, g.b[0].buckshot = true, g.b[0].burst = true;
    g.b[0].stains = 4, g.b[0].group = 7, g.b[0].at[0] = 5.f, g.b[0].dir[0] = 1.f;
    g.b[1].uid = 10, g.b[1].by = -2, g.b[1].wound = 34, g.b[1].wounds[0] = 3, g.b[1].wounds[1] = 34, g.b[1].push[2] = 1.f;
    CHECK(decode(buf, encode(g, buf, sizeof buf), &q));
    CHECK(q.b[0].by == 2 && q.b[0].buckshot && q.b[0].burst && q.b[0].stains == 4 && q.b[0].group == 7 && q.b[0].wound == -1);
    CHECK(q.b[1].by == -2 && q.b[1].wound == 34 && q.b[1].wounds[0] == 3 && q.b[1].wounds[1] == 34 && q.b[1].kind == blow::Kind::None);
    CHECK(strict(g));
    auto wrong = [&](void (*spoil)(GoreMsg&)) {
        GoreMsg x = g;
        spoil(x);
        return !decode(buf, encode(x, buf, sizeof buf), &q);
    };
    CHECK(wrong([](GoreMsg& x) { x.b[1].wound = 5; }) && wrong([](GoreMsg& x) { x.b[1].wound = 200; }) && wrong([](GoreMsg& x) { x.b[0].by = 4; }));
    CHECK(wrong([](GoreMsg& x) { x.b[0].by = -1; }) && wrong([](GoreMsg& x) { x.b[0].at[1] = INFINITY; }) && wrong([](GoreMsg& x) { x.b[0].stains = 5; }));
    g.count = kNetMaxBleeds;
    for (blow::Bleed& x : g.b) x = g.b[1];
    CHECK(decode(buf, encode(g, buf, sizeof buf), &q) && q.count == kNetMaxBleeds);
}

TEST(hits_bounds) {
    HitsMsg h;
    h.count = 2;
    h.h[0].uid = 5, h.h[0].amount = 20.f, h.h[0].headshot = true, h.h[0].round = 13;
    h.h[1].uid = 9, h.h[1].amount = 4000.f;
    uint8_t buf[kMaxMessage];
    size_t n = encode(h, buf, sizeof buf);
    HitsMsg o;
    CHECK(decode(buf, n, &o));
    CHECK_EQ(o.count, 2);
    CHECK(o.h[0].headshot && o.h[0].round == 13 && !o.h[1].headshot && o.h[1].round == 0);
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
    r.round = 513;
    r.caught_up = true;
    CHECK(strict(r));
    uint8_t buf[kMaxMessage];
    size_t n = encode(r, buf, sizeof buf);
    ReadyMsg r2;
    CHECK(decode(buf, n, &r2) && r2.round == 513 && r2.caught_up);
    m.round = 65535;
    m.late = m.brought = true;
    CHECK(strict(m));
    n = encode(m, buf, sizeof buf);
    MapMsg m2;
    CHECK(decode(buf, n, &m2) && m2.round == 65535 && m2.late && m2.next_chapter && m2.brought && !m2.infected);
    m.infected = 10;
    CHECK(strict(m));
    n = encode(m, buf, sizeof buf);
    CHECK(decode(buf, n, &m2) && m2.infected == 10);
    m.infected = 16;  // there are four places
    n = encode(m, buf, sizeof buf);
    CHECK(!decode(buf, n, &m2));
}

// v1.0.6 what the map has been through, for one who comes in late.
TEST(the_past_of_a_map) {
    uint8_t body[kMaxMessage], buf[kMaxMessage + 1];
    InputsMsg in;
    in.count = 1;
    in.in[0].entity = 300;
    strcpy(in.in[0].input, "Open");
    const size_t small = encode(in, body, sizeof body);
    PastMsg p;
    p.now = 95000;
    p.step = PastStep::Answer;
    CHECK(strict(PastMsg()));  // nothing has happened yet: also one
    int put = 0;
    PastEntry e;
    e.body = body;
    e.size = small;
    for (e.ms = 0; past_add(&p, e); e.ms += 500) ++put;
    CHECK_EQ(put, static_cast<int>(kPastRoom / (kPastHead + small)));
    CHECK(p.size + kPastHead + small > kPastRoom);
    // A full one still fits one message, and comes out as it went in.
    const size_t n = encode(p, buf, kMaxMessage);
    PastMsg q;
    CHECK(n && decode(buf, n, &q) && q.size == p.size && q.now == 95000 && q.step == PastStep::Answer);
    size_t at = 0;
    int got = 0;
    PastEntry o;
    while (past_next(q.data, q.size, &at, &o)) {
        InputsMsg back;
        CHECK(o.ms == static_cast<uint32_t>(got) * 500 && o.what == GameMsg::Inputs && o.size == small);
        CHECK(decode(o.body, o.size, &back) && back.count == 1 && back.in[0].entity == 300 && !strcmp(back.in[0].input, "Open"));
        ++got;
    }
    CHECK(got == put && at == q.size);
    // Cut anywhere but between two entries it is refused, and with a byte too many.
    for (size_t k = 0; k < n; ++k) CHECK(decode(buf, k, &q) == (k >= 5 && (k - 5) % (kPastHead + small) == 0));
    buf[n] = 0;
    CHECK(!decode(buf, n + 1, &q));
    // The largest there is fits alone; one byte more does not.
    PastMsg one;
    one.now = 1;
    e.ms = 1;
    e.size = kPastRoom - kPastHead;
    CHECK(past_add(&one, e) && one.size == kPastRoom && encode(one, buf, kMaxMessage) == kMaxMessage);
    PastMsg none;
    ++e.size;
    CHECK(!past_add(&none, e) && none.size == 0);
    // Not: another kind of message, an empty one, one after the end or before the one in front of it, a clock from nowhere.
    for (int bad = 0; bad < 6; ++bad) {
        PastMsg b;
        b.now = 1000;
        PastEntry x;
        x.body = body;
        x.size = small;
        x.ms = 400;
        CHECK(past_add(&b, x));
        x.ms = bad == 1 ? 1001 : bad == 2 ? 399 : 400;
        x.what = bad == 0 ? GameMsg::Map : bad == 5 ? GameMsg::EntSpawn : GameMsg::Inputs;
        CHECK(past_add(&b, x));
        if (bad == 3) b.now = kMaxMapTime + 1;
        if (bad == 4) {
            b.data[5] = b.data[6] = 0;  // the first one's size
        }
        const size_t len = encode(b, buf, kMaxMessage);
        CHECK(len && decode(buf, len, &q) == (bad == 5));
    }
}

// v1.0.6 what a survivor carries.
TEST(what_a_survivor_carries) {
    CarryMsg m;
    strcpy(m.who, "Mechanic");
    m.active = 1;
    m.count = 3;
    m.item[0].index = 0;
    strcpy(m.item[0].cls, "weapon_rifle_ak47");
    m.item[0].clip = 31, m.item[0].reserve = 120, m.item[0].upgrade = 1, m.item[0].upgrade_left = 12;
    m.item[0].flags = NetItem::kLaser;
    m.item[1].index = 1;
    strcpy(m.item[1].cls, "fireaxe");
    m.item[1].clip = -1;
    m.item[2].index = kNetSlots;
    strcpy(m.item[2].cls, "weapon_smg");
    m.item[2].reserve = 400;
    CHECK(strict(m));
    uint8_t buf[kMaxMessage];
    size_t n = encode(m, buf, sizeof buf);
    CarryMsg o;
    CHECK(decode(buf, n, &o) && !strcmp(o.who, "Mechanic") && o.active == 1 && o.count == 3);
    CHECK(!strcmp(o.item[0].cls, "weapon_rifle_ak47") && o.item[0].clip == 31 && o.item[0].reserve == 120 && o.item[0].upgrade_left == 12 && o.item[0].flags == NetItem::kLaser);
    CHECK(o.item[1].index == 1 && o.item[1].clip == -1 && o.item[2].index == kNetSlots && o.item[2].reserve == 400);
    CarryMsg nothing;
    strcpy(nothing.who, "Coach");
    CHECK(strict(nothing));
    CarryMsg full;
    strcpy(full.who, "Gambler");
    full.count = kNetSlots + 1;
    for (int i = 0; i <= kNetSlots; ++i) {
        full.item[i].index = static_cast<uint16_t>(i);
        memset(full.item[i].cls, 'x', kClsMax);
    }
    CHECK(strict(full));
    for (int bad = 0; bad < 8; ++bad) {
        CarryMsg b = m;
        if (bad == 0) b.item[1].index = 0;  // two in one slot
        if (bad == 1) b.item[1].index = kNetSlots + 1;
        if (bad == 2) b.item[1].cls[0] = 0;
        if (bad == 3) b.item[1].flags = NetItem::kFlying;
        if (bad == 4) b.item[1].reserve = 2001;
        if (bad == 5) b.item[1].entity = -2;
        if (bad == 6) b.active = kNetSlots;
        if (bad == 7) b.who[0] = 0;
        n = encode(b, buf, sizeof buf);
        CHECK(n && !decode(buf, n, &o));
    }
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
        if (decode(buf, n, &h)) {
            CHECK(h.count <= kNetMaxHits);
            for (int k = 0; k < h.count; ++k) CHECK(h.h[k].blow.hitbox <= blow::kMaxHitbox && isfinite(h.h[k].blow.at[0]) && isfinite(h.h[k].blow.dir[1]));
        }
        GoreMsg go;
        if (decode(buf, n, &go)) {
            CHECK(go.count <= kNetMaxBleeds);
            for (int k = 0; k < go.count; ++k) CHECK(go.b[k].wound <= kMaxWound && go.b[k].wounds[0] <= kMaxWound && go.b[k].stains <= 4 && fabsf(go.b[k].at[2]) <= kMaxCoord);
        }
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
        RockMsg stone;
        if (decode(buf, n, &stone)) {
            CHECK(stone.kind <= 1 && stone.age >= 0.f && stone.age <= kMaxRockAge);
            for (int k = 0; k < 3; ++k) CHECK(fabsf(stone.pos[k]) <= kMaxCoord && fabsf(stone.vel[k]) <= 4096.f && fabsf(stone.ang[k]) <= 360.f);
            for (float v : stone.turn) CHECK(fabsf(v) <= 360.f);
        }
        HoldsMsg hold;
        if (decode(buf, n, &hold)) {
            CHECK(hold.count <= kMaxPlayers);
            for (int k = 0; k < hold.count; ++k) {
                const NetHold& h = hold.h[k];
                CHECK(h.who < kMaxPlayers && (k == 0 || h.who > hold.h[k - 1].who) && h.pin <= kMaxPin && h.pound <= kMaxPound && h.rise <= kMaxRise);
                for (float v : {h.since, h.getup, h.rise_t, h.outside, h.stumble}) CHECK(v >= 0.f && v <= kMaxHoldTime);
                CHECK(fabsf(h.body_yaw) <= 360.f && fabsf(h.stumble_yaw) <= 360.f);
            }
        }
        ClosetMsg closet;
        if (decode(buf, n, &closet)) {
            CHECK(closet.what < ClosetWhat::kCount && closet.who[0] && strlen(closet.who) <= kCharMax && strlen(closet.by) <= kCharMax);
            for (int k = 0; k < 3; ++k) CHECK(fabsf(closet.pos[k]) <= kMaxCoord);
            CHECK(fabsf(closet.yaw) <= 360.f);
        }
        CarryMsg carry;
        if (decode(buf, n, &carry)) {
            CHECK(carry.who[0] && carry.active < kNetSlots && carry.count <= kNetSlots + 1);
            for (int k = 0; k < carry.count; ++k) CHECK(carry.item[k].index <= kNetSlots && carry.item[k].cls[0]);
        }
        PastMsg past;
        if (decode(buf, n, &past)) CHECK(past.size <= kPastRoom && past.now <= kMaxMapTime);
        SpitMsg blob;
        if (decode(buf, n, &blob)) {
            CHECK(blob.count <= kNetMaxPieces && blob.age >= 0.f && blob.age <= kMaxSpitAge);
            for (int k = 0; k < 3; ++k) CHECK(fabsf(blob.pos[k]) <= kMaxCoord && fabsf(blob.vel[k]) <= 4096.f);
            for (int p = 0; p < blob.count; ++p) CHECK(isfinite(blob.at[p][0]) && isfinite(blob.at[p][1]) && isfinite(blob.at[p][2]));
        }
    }
}

// v1.0.6 good ones with a few bytes changed come further than noise does: what is read stays inside its limits.
TEST(fuzz_of_what_nearly_fits) {
    uint8_t body[kMaxMessage], good[2][kMaxMessage], buf[kMaxMessage];
    size_t n[2];
    InputsMsg in;
    in.count = 2;
    strcpy(in.in[0].input, "Unlock");
    strcpy(in.in[1].input, "Open");
    strcpy(in.in[1].param, "1");
    PastEntry e;
    e.body = body;
    e.size = encode(in, body, sizeof body);
    PastMsg p;
    p.now = 60000;
    for (int i = 0; i < 12; ++i) {
        e.ms = static_cast<uint32_t>(i) * 1000;
        CHECK(past_add(&p, e));
    }
    n[0] = encode(p, good[0], kMaxMessage);
    CarryMsg c;
    strcpy(c.who, "Producer");
    c.count = 5;
    for (int i = 0; i < 5; ++i) {
        c.item[i].index = static_cast<uint16_t>(i);
        strcpy(c.item[i].cls, "weapon_pain_pills");
    }
    n[1] = encode(c, good[1], kMaxMessage);
    int read_past = 0, read_carry = 0, entries = 0;
    for (int round = 0; round < 100000; ++round) {
        const int which = round & 1;
        memcpy(buf, good[which], n[which]);
        const int changes = 1 + static_cast<int>(next() % 3);
        for (int k = 0; k < changes; ++k) buf[next() % n[which]] = static_cast<uint8_t>(next());
        const size_t len = next() % 4 ? n[which] : next() % n[which];
        PastMsg past;
        if (decode(buf, len, &past)) {
            ++read_past;
            size_t at = 0;
            uint32_t before = 0;
            PastEntry x;
            while (past_next(past.data, past.size, &at, &x)) {
                CHECK(x.body >= past.data && x.body + x.size <= past.data + past.size && x.ms >= before && x.ms <= past.now);
                before = x.ms;
                InputsMsg inside;
                if (x.what == GameMsg::Inputs && decode(x.body, x.size, &inside)) CHECK(inside.count <= kNetMaxInputs);
                EntSpawnMsg made;
                if (x.what == GameMsg::EntSpawn && decode(x.body, x.size, &made)) CHECK(made.count <= kNetMaxKeys);
                ++entries;
            }
            CHECK(at == past.size);
        }
        CarryMsg carry;
        if (decode(buf, len, &carry)) {
            ++read_carry;
            unsigned there = 0;
            for (int k = 0; k < carry.count; ++k) {
                CHECK(carry.item[k].index <= kNetSlots && !(there & (1u << carry.item[k].index)) && strlen(carry.item[k].cls) <= kClsMax);
                there |= 1u << carry.item[k].index;
            }
        }
    }
    CHECK(read_past > 1000 && read_carry > 1000 && entries > 10000);
}

TEST(v062_messages) {
    ItemOpsMsg ops;
    ops.count = 2;
    ops.op[0].op = ItemOp::Add;
    strcpy(ops.op[0].cls, "weapon_pipe_bomb");
    ops.op[0].flags = NetItem::kFlying | NetItem::kLive;
    ops.op[0].vec[0] = 600.f;
    ops.op[1].op = ItemOp::Turn;
    ops.op[1].index = 41;
    strcpy(ops.op[1].cls, "weapon_first_aid_kit");
    CHECK(strict(ops));
    ops.op[1] = NetItem();
    ops.op[1].op = ItemOp::Gone;
    ops.op[1].index = 40;
    CHECK(strict(ops));
    uint8_t buf[kMaxMessage];
    {   // v1.0.6 what the last chapter left: its spawnflags travel in `entity`, and it neither flies nor burns.
        ItemOpsMsg left;
        left.count = 1;
        left.op[0].op = ItemOp::Add;
        left.op[0].flags = NetItem::kLeft;
        left.op[0].entity = 10;
        left.op[0].count = 5;
        left.op[0].vec[1] = -270.f;
        CHECK(strict(left));
        ItemOpsMsg got;
        for (int bad = 0; bad < 4; ++bad) {
            ItemOpsMsg b = left;
            if (bad == 0) b.op[0].entity = -1;
            if (bad == 1) b.op[0].entity = 16;
            if (bad == 2) b.op[0].flags |= NetItem::kFlying;
            if (bad == 3) b.op[0].op = ItemOp::Count;
            const size_t len = encode(b, buf, sizeof buf);
            CHECK(len && !decode(buf, len, &got));
        }
    }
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
    {   // v1.1.0 the physics props
        PropsMsg p, q;
        p.time_ms = 77, p.count = kNetMaxProps;
        for (int i = 0; i < p.count; ++i) p.p[i].entity = static_cast<uint16_t>(i * 7), p.p[i].pos[1] = static_cast<float>(i) * -31.5f, p.p[i].rests = i & 1;
        p.p[3].q[0] = 0.6f, p.p[3].q[1] = -0.8f, p.p[3].q[3] = 0;
        CHECK(strict(p));
        CHECK((n = encode(p, buf, sizeof buf)) > 0 && n <= kMaxMessage && decode(buf, n, &q));
        CHECK(q.count == p.count && q.time_ms == 77 && q.p[3].entity == 21 && q.p[3].rests && !q.p[2].rests);
        CHECK_NEAR(q.p[3].q[1], -0.8, 1e-4);
        CHECK_NEAR(q.p[31].pos[1], 31 * -31.5, 1e-3);
        auto wrong = [&](void (*spoil)(PropsMsg&)) {
            PropsMsg x = p;
            spoil(x);
            const size_t k = encode(x, buf, sizeof buf);
            return k == 0 || !decode(buf, k, &q);
        };
        CHECK(wrong([](PropsMsg& x) { x.p[0].pos[2] = NAN; }) && wrong([](PropsMsg& x) { x.p[4].q[3] = 0; }) && wrong([](PropsMsg& x) { x.count = 0; }));
        CHECK(wrong([](PropsMsg& x) { x.p[1].pos[0] = 1e6f; }) && wrong([](PropsMsg& x) { x.p[1].q[0] = x.p[1].q[1] = 1; }));
        PropPushMsg u, v;
        u.entity = 9, u.impulse[0] = 2400, u.at[2] = -12;
        CHECK(strict(u));
        u.middle = true, u.at[2] = 0;
        CHECK(strict(u));
        u.impulse[1] = kMaxPush * 2;
        CHECK((n = encode(u, buf, sizeof buf)) == 0 || !decode(buf, n, &v));
        u.impulse[1] = NAN;
        CHECK((n = encode(u, buf, sizeof buf)) == 0 || !decode(buf, n, &v));
    }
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

TEST(who_waits_in_a_closet) {  // v1.0.6
    uint8_t buf[kMaxMessage];
    ClosetMsg m, o;
    strcpy(m.who, "Producer");
    strcpy(m.by, "Coach");
    m.pos[0] = -1200.f, m.yaw = 270.f, m.entity = 812;
    for (ClosetWhat w : {ClosetWhat::Waits, ClosetWhat::Calls, ClosetWhat::Free, ClosetWhat::Abandoned}) {
        m.what = w;
        CHECK(strict(m));
        const size_t n = encode(m, buf, sizeof buf);
        CHECK(decode(buf, n, &o) && o.what == w && !strcmp(o.who, "Producer"));
        CHECK(!strcmp(o.by, w == ClosetWhat::Free ? "Coach" : ""));  // only a rescue has somebody who did it
        if (w != ClosetWhat::Abandoned) CHECK(o.pos[0] == -1200.f && o.yaw == 270.f && o.entity == 812);
    }
    auto bad = [&](auto spoil) {
        ClosetMsg x = m;
        x.what = ClosetWhat::Free;
        spoil(x);
        const size_t k = encode(x, buf, sizeof buf);
        return !decode(buf, k, &o);
    };
    CHECK(!bad([](ClosetMsg& x) { x.by[0] = 0; }));  // nobody freed them: an event began
    CHECK(bad([](ClosetMsg& x) { x.who[0] = 0; }) && bad([](ClosetMsg& x) { x.what = ClosetWhat::kCount; }));
    CHECK(bad([](ClosetMsg& x) { x.pos[1] = NAN; }) && bad([](ClosetMsg& x) { x.yaw = 400.f; }) && bad([](ClosetMsg& x) { x.pos[2] = 1e6f; }));
}

TEST(who_is_held_and_who_gets_up) {  // v1.0.7
    uint8_t buf[kMaxMessage];
    HoldsMsg m, o;
    m.time_ms = 123456;
    CHECK(strict(m));  // nobody any more
    CHECK_EQ(encode(m, buf, sizeof buf), static_cast<size_t>(5));
    m.count = 3;
    m.h[0].who = 0, m.h[0].pin = 1, m.h[0].by = 77, m.h[0].since = 2.5f;                         // under a Hunter
    m.h[1].who = 1, m.h[1].rise = 4, m.h[1].getup = 1.25f, m.h[1].rise_t = 0.5f, m.h[1].body_held = true, m.h[1].body_yaw = -90.f, m.h[1].outside = 2.f;
    m.h[2].who = 3, m.h[2].stumble = 1.4f, m.h[2].stumble_yaw = 180.f;
    CHECK(strict(m));
    const size_t n = encode(m, buf, sizeof buf);
    CHECK(decode(buf, n, &o) && o.time_ms == 123456 && o.count == 3);
    CHECK(o.h[0].who == 0 && o.h[0].pin == 1 && o.h[0].by == 77 && o.h[0].since == 2.5f && !o.h[0].rise);
    CHECK(o.h[1].who == 1 && !o.h[1].pin && o.h[1].rise == 4 && o.h[1].getup == 1.25f && o.h[1].rise_t == 0.5f && o.h[1].body_held && o.h[1].body_yaw == -90.f && o.h[1].outside == 2.f);
    CHECK(o.h[2].who == 3 && o.h[2].stumble == 1.4f && o.h[2].stumble_yaw == 180.f && !o.h[2].flung);
    auto bad = [&](auto spoil) {
        HoldsMsg x = m;
        spoil(x);
        const size_t k = encode(x, buf, sizeof buf);
        return !decode(buf, k, &o);
    };
    CHECK(!bad([](HoldsMsg& x) { x.h[0].pin = kMaxPin; }) && bad([](HoldsMsg& x) { x.h[0].pin = kMaxPin + 1; }));
    CHECK(bad([](HoldsMsg& x) { x.h[0].pound = kMaxPound + 1; }) && bad([](HoldsMsg& x) { x.h[1].rise = kMaxRise + 1; }));
    CHECK(bad([](HoldsMsg& x) { x.h[1].who = 0; }) && bad([](HoldsMsg& x) { x.h[2].who = 4; }));     // one twice; nobody
    CHECK(bad([](HoldsMsg& x) { x.h[2].flung = true; }) && bad([](HoldsMsg& x) { x.h[2].carried = true; }));
    CHECK(bad([](HoldsMsg& x) { x.h[0].since = -1.f; }) && bad([](HoldsMsg& x) { x.h[1].getup = NAN; }) && bad([](HoldsMsg& x) { x.h[2].stumble = INFINITY; }));
    CHECK(bad([](HoldsMsg& x) { x.h[1].body_yaw = 361.f; }) && bad([](HoldsMsg& x) { x.h[2].stumble_yaw = NAN; }));
}

// v1.0.7 a good message with one to three bytes changed or its end cut off: what is still read keeps to every bound, for the numbers
// choose animations and survivors on the Vita that reads them.
TEST(fuzz_of_who_is_held) {
    uint8_t good[kMaxMessage], buf[kMaxMessage];
    HoldsMsg m;
    m.time_ms = 5000;
    m.count = 4;
    for (int i = 0; i < 4; ++i) m.h[i].who = static_cast<uint8_t>(i);
    m.h[0].pin = 6, m.h[0].by = 9, m.h[0].pound = 1, m.h[0].carried = true, m.h[0].since = 3.f;
    m.h[1].rise = 2, m.h[1].flung = true, m.h[1].getup = 2.f, m.h[1].rise_t = 0.1f, m.h[1].body_held = true, m.h[1].body_yaw = 45.f;
    m.h[2].stumble = 1.f, m.h[2].stumble_yaw = -170.f;
    m.h[3].outside = 1.5f;
    const size_t n = encode(m, good, sizeof good);
    CHECK(n > 0);
    int read = 0;
    for (int round = 0; round < 200000; ++round) {
        memcpy(buf, good, n);
        const int changes = 1 + static_cast<int>(next() % 3);
        for (int k = 0; k < changes; ++k) buf[next() % n] = static_cast<uint8_t>(next());
        HoldsMsg o;
        if (!decode(buf, next() % 4 ? n : next() % n, &o)) continue;
        ++read;
        CHECK(o.count >= 0 && o.count <= 4);
        for (int i = 0; i < o.count; ++i) {
            const NetHold& h = o.h[i];
            CHECK(h.who < 4 && (!i || h.who > o.h[i - 1].who));
            CHECK(h.pin <= kMaxPin && h.pound <= kMaxPound && h.rise <= kMaxRise);
            for (const float t : {h.since, h.getup, h.rise_t, h.outside, h.stumble}) CHECK(t >= 0.f && t <= kMaxHoldTime);
            CHECK(fabsf(h.body_yaw) <= 360.f && fabsf(h.stumble_yaw) <= 360.f);
        }
    }
    CHECK(read > 1000);  // the changes do reach the numbers
}

// v1.1.0 the modes' rounds and the players' infected: read back as they were, and nothing out of bounds gets through.
static net::RoundMsg a_round(RoundKind kind) {
    RoundMsg m;
    m.kind = kind;
    m.phase = 2, m.second = true, m.survivors = 1, m.team[1] = 1, m.team[3] = 1, m.clock = 61.5f;
    if (kind == RoundKind::Survival) m.best[0] = 240.f, m.team_best = 500.f, m.to_beat = 12.f, m.kills[0] = 900, m.kills[7] = 3;
    if (kind == RoundKind::Scavenge) m.rounds = 3, m.round = 1, m.half[0][0].cans = 7, m.half[0][0].time = 99.f, m.half[0][0].played = true, m.winner[0] = 2, m.half[1][1].cans = 1, m.left = 12, m.wiped = true;
    if (kind == RoundKind::Versus) m.campaign[0] = 1200, m.chapter[1] = 340, m.way[2] = 100, m.tiebreak = true, m.bonus[1] = 75, m.damage[0] = 300, m.defibs[1] = 2;
    return m;
}
static bool in_bounds(const RoundMsg& m) {
    bool ok = m.kind < RoundKind::kCount && m.phase < kNetRoundPhases && m.survivors <= 1 && m.rounds >= 1 && m.rounds <= kNetRounds && m.round < m.rounds;
    auto time = [&](float t) { ok &= t >= 0.f && t <= kMaxRoundTime; };
    time(m.clock), time(m.team_best), time(m.to_beat);
    for (const float b : m.best) time(b);
    for (const uint8_t t : m.team) ok &= t <= 1;
    for (int r = 0; r < kNetRounds; ++r) ok &= m.winner[r] <= 3, time(m.half[r][0].time), time(m.half[r][1].time);
    for (int t = 0; t < 2; ++t) ok &= m.campaign[t] <= kMaxPoints && m.chapter[t] <= kMaxPoints;
    for (const uint8_t v : m.way) ok &= v <= 100;
    return ok;
}

TEST(the_rounds_of_the_modes) {
    uint8_t buf[kMaxMessage];
    for (int k = 0; k < static_cast<int>(RoundKind::kCount); ++k) {
        const RoundMsg m = a_round(static_cast<RoundKind>(k));
        CHECK(strict(m));
        RoundMsg o;
        const size_t n = encode(m, buf, sizeof buf);
        CHECK(n > 0 && n < 200 && decode(buf, n, &o));
        CHECK(o.kind == m.kind && o.phase == 2 && o.second && o.survivors == 1 && o.team[1] == 1 && !o.team[2] && o.clock == 61.5f);
        CHECK(o.best[0] == m.best[0] && o.team_best == m.team_best && o.to_beat == m.to_beat && o.kills[0] == m.kills[0] && o.kills[7] == m.kills[7]);
        CHECK(o.rounds == m.rounds && o.round == m.round && o.half[0][0].cans == m.half[0][0].cans && o.half[0][0].time == m.half[0][0].time && o.winner[0] == m.winner[0]);
        CHECK(o.campaign[0] == m.campaign[0] && o.chapter[1] == m.chapter[1] && o.way[2] == m.way[2] && o.tiebreak == m.tiebreak);
        CHECK(o.left == m.left && o.wiped == m.wiped && o.bonus[1] == m.bonus[1] && o.damage[0] == m.damage[0] && o.defibs[1] == m.defibs[1]);
    }
    auto bad = [&](RoundKind kind, auto spoil) {
        RoundMsg x = a_round(kind), o;
        spoil(x);
        return !decode(buf, encode(x, buf, sizeof buf), &o);
    };
    CHECK(bad(RoundKind::None, [](RoundMsg& x) { x.phase = kNetRoundPhases; }) && bad(RoundKind::None, [](RoundMsg& x) { x.team[0] = 2; }));
    CHECK(bad(RoundKind::None, [](RoundMsg& x) { x.clock = -1.f; }) && bad(RoundKind::Survival, [](RoundMsg& x) { x.best[2] = NAN; }));
    CHECK(bad(RoundKind::Scavenge, [](RoundMsg& x) { x.rounds = 0; }) && bad(RoundKind::Scavenge, [](RoundMsg& x) { x.round = 3; }));
    CHECK(bad(RoundKind::Scavenge, [](RoundMsg& x) { x.winner[1] = 4; }) && bad(RoundKind::Scavenge, [](RoundMsg& x) { x.half[2][0].time = 1e9f; }));
    CHECK(bad(RoundKind::Versus, [](RoundMsg& x) { x.way[0] = 101; }) && bad(RoundKind::Versus, [](RoundMsg& x) { x.campaign[1] = kMaxPoints + 1; }));
    RoundAskMsg a, ao;
    a.best = 300.f, a.team = 1;
    CHECK(strict(a) && decode(buf, encode(a, buf, sizeof buf), &ao) && ao.best == 300.f && ao.team == 1);
    a.team = 3;
    CHECK(!decode(buf, encode(a, buf, sizeof buf), &ao));
    a.team = 0, a.best = INFINITY;
    CHECK(!decode(buf, encode(a, buf, sizeof buf), &ao));
}

TEST(a_player_who_is_infected) {
    uint8_t buf[kMaxMessage];
    PzActMsg a, ao;
    a.what = PzDo::Claw, a.yaw = -170.f, a.pitch = 30.f;
    CHECK(strict(a) && decode(buf, encode(a, buf, sizeof buf), &ao) && ao.what == PzDo::Claw && ao.yaw == -170.f && ao.pitch == 30.f);
    a.pitch = 91.f;
    CHECK(!decode(buf, encode(a, buf, sizeof buf), &ao));
    a.pitch = 0, a.what = PzDo::kCount;
    CHECK(!decode(buf, encode(a, buf, sizeof buf), &ao));
    PzSelfMsg s, so;
    CHECK(strict(s) && encode(s, buf, sizeof buf) == 1);
    s.state = PzState::Ghost, s.cls = 6, s.blocks = 0x401, s.placed = 7, s.pos[1] = -500.f, s.yaw = 90.f, s.wait = 3.f, s.health = 600, s.max_health = 600;
    s.uid = 44, s.control = 20, s.ready = 12.f, s.busy = PzSelfMsg::kMoves | PzSelfMsg::kOutside;
    CHECK(strict(s) && decode(buf, encode(s, buf, sizeof buf), &so) && so.state == PzState::Ghost && so.cls == 6 && so.blocks == 0x401 && so.placed == 7);
    CHECK(so.pos[1] == -500.f && so.yaw == 90.f && so.wait == 3.f && so.health == 600 && so.max_health == 600 && so.uid == 44 && so.control == 20 && so.ready == 12.f && so.busy == 5);
    auto bad = [&](auto spoil) {
        PzSelfMsg x = s;
        spoil(x);
        return !decode(buf, encode(x, buf, sizeof buf), &so);
    };
    CHECK(bad([](PzSelfMsg& x) { x.cls = 8; }) && bad([](PzSelfMsg& x) { x.blocks = 0x800; }) && bad([](PzSelfMsg& x) { x.control = 101; }));
    CHECK(bad([](PzSelfMsg& x) { x.wait = -1.f; }) && bad([](PzSelfMsg& x) { x.pos[0] = NAN; }) && bad([](PzSelfMsg& x) { x.yaw = 400.f; }) && bad([](PzSelfMsg& x) { x.state = PzState::kCount; }));
}

TEST(ghosts_and_the_score_table) {  // v1.1.0
    uint8_t buf[kMaxMessage];
    GhostsMsg g, o;
    CHECK(strict(g) && encode(g, buf, sizeof buf) == 1);
    g.n = 2;
    g.who[0].slot = 3, g.who[0].cls = 7, g.who[0].low = true, g.who[0].on_ground = false, g.who[0].pos[2] = -70.f, g.who[0].vel[0] = 450.f, g.who[0].yaw = -170.f;
    g.who[1].slot = 1, g.who[1].cls = 1;
    CHECK(strict(g) && decode(buf, encode(g, buf, sizeof buf), &o) && o.n == 2 && o.who[0].slot == 3 && o.who[0].cls == 7 && o.who[0].low && !o.who[0].on_ground);
    CHECK(o.who[0].pos[2] == -70.f && o.who[0].vel[0] == 450.f && o.who[0].yaw == -170.f && o.who[1].slot == 1 && o.who[1].on_ground && !o.who[1].low);
    auto bad = [&](auto spoil) {
        GhostsMsg x = g;
        spoil(x);
        return !decode(buf, encode(x, buf, sizeof buf), &o);
    };
    CHECK(bad([](GhostsMsg& x) { x.who[1].slot = 3; }) && bad([](GhostsMsg& x) { x.who[0].slot = 4; }));  // twice the same; no such place
    CHECK(bad([](GhostsMsg& x) { x.who[0].cls = 0; }) && bad([](GhostsMsg& x) { x.who[0].cls = 8; }));
    CHECK(bad([](GhostsMsg& x) { x.who[0].pos[0] = NAN; }) && bad([](GhostsMsg& x) { x.who[0].vel[1] = 5000.f; }) && bad([](GhostsMsg& x) { x.who[0].yaw = 361.f; }));
    BoardMsg b, bo;
    b.who[2].state = PzState::Alive, b.who[2].cls = 5, b.who[2].score = 1234, b.who[2].ping = 88;
    CHECK(strict(b) && decode(buf, encode(b, buf, sizeof buf), &bo) && bo.who[2].state == PzState::Alive && bo.who[2].cls == 5 && bo.who[2].score == 1234 && bo.who[2].ping == 88);
    b.who[2].cls = 8;
    CHECK(!decode(buf, encode(b, buf, sizeof buf), &bo));
    b.who[2].cls = 0, b.who[0].state = PzState::kCount;
    CHECK(!decode(buf, encode(b, buf, sizeof buf), &bo));
    // Whatever comes in: within bounds or refused.
    b = BoardMsg();
    uint8_t good[2][kMaxMessage];
    const size_t n[2] = {encode(g, good[0], sizeof good[0]), encode(b, good[1], sizeof good[1])};
    int got = 0;
    for (int round = 0; round < 100000; ++round) {
        const int k = static_cast<int>(next() % 2);
        memcpy(buf, good[k], n[k]);
        for (int c = 1 + static_cast<int>(next() % 3); c > 0; --c) buf[next() % n[k]] = static_cast<uint8_t>(next());
        const size_t size = next() % 4 ? n[k] : next() % n[k];
        if (k == 0 && decode(buf, size, &o)) {
            ++got;
            CHECK(o.n < kMaxPlayers);
            for (int i = 0; i < o.n; ++i) CHECK(o.who[i].slot < kMaxPlayers && o.who[i].cls >= 1 && o.who[i].cls <= 7 && fabsf(o.who[i].pos[1]) <= kMaxCoord && fabsf(o.who[i].yaw) <= 360.f);
        }
        if (k == 1 && decode(buf, size, &bo)) {
            ++got;
            for (const BoardMsg::One& i : bo.who) CHECK(i.state < PzState::kCount && i.cls <= 7);
        }
    }
    CHECK(got > 500);
}

TEST(fuzz_of_rounds_and_infected_players) {
    uint8_t good[4][kMaxMessage], buf[kMaxMessage];
    size_t n[4];
    for (int k = 0; k < 3; ++k) n[k] = encode(a_round(static_cast<RoundKind>(k + 1)), good[k], sizeof good[k]);
    PzSelfMsg s;
    s.state = PzState::Alive, s.cls = 7, s.health = 6000, s.max_health = 6000;
    n[3] = encode(s, good[3], sizeof good[3]);
    int got = 0;
    for (int round = 0; round < 200000; ++round) {
        const int k = static_cast<int>(next() % 4);
        memcpy(buf, good[k], n[k]);
        for (int c = 1 + static_cast<int>(next() % 3); c > 0; --c) buf[next() % n[k]] = static_cast<uint8_t>(next());
        const size_t size = next() % 4 ? n[k] : next() % n[k];
        RoundMsg r;
        if (k < 3 && decode(buf, size, &r)) {
            ++got;
            CHECK(in_bounds(r));
        }
        PzSelfMsg p;
        if (k == 3 && decode(buf, size, &p)) {
            ++got;
            CHECK(p.state < PzState::kCount && p.cls <= 7 && p.control <= 100 && p.wait >= 0.f && p.ready >= 0.f && !(p.blocks & ~kNetPzBlocks));
            CHECK(fabsf(p.pos[0]) <= kMaxCoord && fabsf(p.yaw) <= 360.f);
        }
    }
    CHECK(got > 1000);
}

TEST(a_rock_and_where_it_burst) {  // v1.0.6
    uint8_t buf[kMaxMessage];
    RockMsg m, o;
    m.id = 9, m.by = 4, m.kind = 1;
    m.age = 0.5f;
    m.pos[2] = 120.f, m.vel[0] = -800.f;
    m.ang[1] = -179.f, m.turn[0] = 60.f, m.turn[1] = -120.f;
    CHECK(strict(m));
    size_t n = encode(m, buf, sizeof buf);
    CHECK(decode(buf, n, &o) && !o.burst && o.id == 9 && o.by == 4 && o.kind == 1 && o.age == 0.5f && o.pos[2] == 120.f && o.vel[0] == -800.f);
    CHECK(o.ang[1] == -179.f && o.turn[0] == 60.f && o.turn[1] == -120.f);
    auto bad = [&](auto spoil) {
        RockMsg x = m;
        spoil(x);
        const size_t k = encode(x, buf, sizeof buf);
        return !decode(buf, k, &o);
    };
    CHECK(bad([](RockMsg& x) { x.kind = 2; }) && bad([](RockMsg& x) { x.age = -1.f; }) && bad([](RockMsg& x) { x.age = 21.f; }));
    CHECK(bad([](RockMsg& x) { x.vel[1] = 5000.f; }) && bad([](RockMsg& x) { x.ang[2] = NAN; }) && bad([](RockMsg& x) { x.turn[1] = 361.f; }));
    CHECK(bad([](RockMsg& x) { x.pos[0] = INFINITY; }));
    m.burst = true;
    CHECK(strict(m));
    n = encode(m, buf, sizeof buf);
    CHECK_EQ(n, static_cast<size_t>(17));
    CHECK(decode(buf, n, &o) && o.burst && o.id == 9 && o.pos[2] == 120.f);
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
        PropsMsg pr;
        if (decode(buf, n, &pr)) {
            CHECK(pr.count > 0 && pr.count <= kNetMaxProps);
            for (int k = 0; k < pr.count; ++k) CHECK(fabsf(pr.p[k].pos[0]) <= kMaxCoord && fabsf(pr.p[k].q[0]) <= 1.01f);
        }
        PropPushMsg pu;
        if (decode(buf, n, &pu)) CHECK(fabsf(pu.impulse[0]) <= kMaxPush && fabsf(pu.impulse[2]) <= kMaxPush);
    }
}

TEST_MAIN()
