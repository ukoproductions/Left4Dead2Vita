// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.61.0 the in-game messages (see game_msgs.h). [Ours]
#include "game_msgs.h"

#include <math.h>
#include <string.h>

namespace net {

namespace {

void vec(Writer& w, const float v[3]) {
    for (int k = 0; k < 3; ++k) w.f32(v[k]);
}
// A position: finite and within the map's extent.
void pos(Reader& r, float v[3]) {
    for (int k = 0; k < 3; ++k) {
        v[k] = r.f32();
        if (!(fabsf(v[k]) <= kMaxCoord)) r.fail();
    }
}
// A velocity: [Ours] at most 4096 units/s on each axis (a Tank's throw is far below it).
void velocity(Reader& r, float v[3]) {
    for (int k = 0; k < 3; ++k) {
        v[k] = r.f32();
        if (!(fabsf(v[k]) <= 4096.f)) r.fail();
    }
}
float pitch_of(Reader& r) {
    float p = r.angle16();
    if (p > 180.f) p -= 360.f;
    if (p < -90.5f || p > 90.5f) r.fail();
    return p;
}
void put_pitch(Writer& w, float p) { w.angle16(p < 0 ? p + 360.f : p); }
bool done(Reader& r) { return r.at_end(); }

}  // namespace

// ---- client -> host -----------------------------------------------------------------------

bool write(Writer& w, const CmdMsg& m) {
    w.u32(m.seq);
    w.u32(m.time_ms);
    vec(w, m.pos);
    vec(w, m.vel);
    w.angle16(m.yaw);
    put_pitch(w, m.pitch);
    w.u8(static_cast<uint8_t>((m.ducked ? 1 : 0) | (m.on_ground ? 2 : 0) | (m.laser ? 4 : 0)));
    w.str(m.weapon, kClsMax);
    w.u8(m.shots);
    w.u8(static_cast<uint8_t>(m.action));
    return w.ok();
}
bool read(Reader& r, CmdMsg* m) {
    m->seq = r.u32();
    m->time_ms = r.u32();
    pos(r, m->pos);
    velocity(r, m->vel);
    m->yaw = r.angle16();
    m->pitch = pitch_of(r);
    const uint8_t f = r.u8_max(7);
    m->ducked = f & 1;
    m->on_ground = (f & 2) != 0;
    m->laser = (f & 4) != 0;
    r.str(m->weapon, sizeof m->weapon, kClsMax);
    m->shots = r.u8();
    m->action = static_cast<BodyAction>(r.u8_max(static_cast<uint8_t>(BodyAction::kCount) - 1));
    return done(r);
}

bool write(Writer& w, const HitsMsg& m) {
    w.u8(m.count);
    for (int i = 0; i < m.count && i < kNetMaxHits; ++i) {
        const HitMsg& h = m.h[i];
        w.u32(h.uid);
        w.f32(h.amount);
        w.u8(static_cast<uint8_t>((h.headshot ? 1 : 0) | h.round << 1));
        w.u8(h.group);
        vec(w, h.from);
    }
    return w.ok();
}
bool read(Reader& r, HitsMsg* m) {
    m->count = r.u8_max(kNetMaxHits);
    if (m->count == 0) r.fail();
    for (int i = 0; i < m->count && r.ok(); ++i) {
        HitMsg& h = m->h[i];
        h.uid = r.u32();
        h.amount = r.f32();
        if (!(h.amount > 0.f && h.amount <= kMaxDamage)) r.fail();
        const uint8_t how = r.u8_max(15);
        h.headshot = how & 1;
        h.round = how >> 1;
        h.group = r.u8_max(15);
        pos(r, h.from);
    }
    return done(r);
}

bool write(Writer& w, const ShoveMsg& m) {
    vec(w, m.eye);
    vec(w, m.fwd);
    return w.ok();
}
bool read(Reader& r, ShoveMsg* m) {
    pos(r, m->eye);
    float l2 = 0;
    for (int k = 0; k < 3; ++k) {
        m->fwd[k] = r.f32();
        l2 += m->fwd[k] * m->fwd[k];
    }
    if (!(l2 > 0.81f && l2 < 1.21f)) r.fail();  // a unit direction
    return done(r);
}

bool write(Writer& w, const UseMsg& m) {
    w.u16(m.entity);
    return w.ok();
}
bool read(Reader& r, UseMsg* m) {
    m->entity = r.u16();
    return done(r);
}

bool write(Writer& w, const ItemMsg& m) {
    w.u8(static_cast<uint8_t>(m.item));
    return w.ok();
}
bool read(Reader& r, ItemMsg* m) {
    m->item = static_cast<ItemUse>(r.u8_max(static_cast<uint8_t>(ItemUse::kCount) - 1));
    return done(r);
}

bool write(Writer& w, const ReadyMsg& m) {
    w.str(m.map, kMapMax);
    w.u16(m.round);
    w.u8(m.caught_up ? 1 : 0);
    return w.ok();
}
bool read(Reader& r, ReadyMsg* m) {
    r.str(m->map, sizeof m->map, kMapMax);
    m->round = r.u16();
    m->caught_up = r.boolean();
    return done(r);
}

// ---- host -> client -----------------------------------------------------------------------

bool write(Writer& w, const SurvivorsMsg& m) {
    w.u32(m.tick);
    w.u32(m.time_ms);
    w.u8(m.count);
    for (int i = 0; i < m.count && i < kMaxPlayers; ++i) {
        const NetSurvivor& s = m.s[i];
        w.str(s.character, kCharMax);
        w.u8(s.owner);
        vec(w, s.pos);
        vec(w, s.vel);
        w.angle16(s.yaw);
        put_pitch(w, s.pitch);
        w.u8(s.life);
        w.u8(static_cast<uint8_t>((s.ducked ? 1 : 0) | (s.on_ground ? 2 : 0) | (s.pinned ? 4 : 0) | (s.laser ? 8 : 0) | (s.hanging ? 16 : 0) | (s.helped ? 32 : 0)));
        w.u16(s.health);
        w.u16(s.temp_health);
        w.u16(s.incap_health);
        w.u8(s.incap_count);
        w.u16(s.chapter_kills);
        w.str(s.weapon, kClsMax);
        w.u8(s.shots);
        w.u8(static_cast<uint8_t>(s.action));
        w.u8(static_cast<uint8_t>(s.held | (s.biled ? 8 : 0) | (s.burned ? 16 : 0) | (s.falling ? 32 : 0)));
    }
    return w.ok();
}
bool read(Reader& r, SurvivorsMsg* m) {
    m->tick = r.u32();
    m->time_ms = r.u32();
    m->count = r.u8_max(kMaxPlayers);
    for (int i = 0; i < m->count && r.ok(); ++i) {
        NetSurvivor& s = m->s[i];
        r.str(s.character, sizeof s.character, kCharMax);
        s.owner = r.u8();
        if (s.owner >= kMaxPlayers && s.owner != 255) r.fail();
        pos(r, s.pos);
        velocity(r, s.vel);
        s.yaw = r.angle16();
        s.pitch = pitch_of(r);
        s.life = r.u8_max(2);
        const uint8_t f = r.u8_max(63);
        s.laser = (f & 8) != 0;
        s.hanging = (f & 16) != 0;
        s.helped = (f & 32) != 0;
        s.ducked = f & 1;
        s.on_ground = (f & 2) != 0;
        s.pinned = (f & 4) != 0;
        s.health = r.u16_max(1000);
        s.temp_health = r.u16_max(1000);
        s.incap_health = r.u16_max(1000);
        s.incap_count = r.u8_max(10);
        s.chapter_kills = r.u16();
        r.str(s.weapon, sizeof s.weapon, kClsMax);
        s.shots = r.u8();
        s.action = static_cast<BodyAction>(r.u8_max(static_cast<uint8_t>(BodyAction::kCount) - 1));
        const uint8_t g = r.u8_max(63);
        s.held = g & 7;
        if (s.held > kMaxHeld) r.fail();
        s.biled = (g & 8) != 0;
        s.burned = (g & 16) != 0;
        s.falling = (g & 32) != 0;
    }
    return done(r);
}

bool write(Writer& w, const InfectedMsg& m) {
    w.u32(m.tick);
    w.u32(m.time_ms);
    w.u8(m.count);
    for (int i = 0; i < m.count && i < kNetMaxInfected; ++i) {
        const NetInfected& a = m.a[i];
        w.u32(a.uid);
        vec(w, a.pos);
        w.angle16(a.yaw);
        w.u8(static_cast<uint8_t>(a.lib));
        w.u16(static_cast<uint16_t>(a.seq));
        w.unorm16(a.cycle, 0.f, 1.f);
        w.u8(static_cast<uint8_t>(fminf(255.f, fmaxf(0.f, a.rate * 64.f + 0.5f))));
        w.u8(static_cast<uint8_t>(a.glib));
        w.u16(static_cast<uint16_t>(a.gseq));
        w.unorm16(a.gcycle, 0.f, 1.f);
        w.u8(static_cast<uint8_t>((a.dead ? 1 : 0) | (a.burning ? 2 : 0) | (a.mood & 7) << 2 | (a.sees ? 32 : 0) | (a.fallen ? 64 : 0) |
                                  (a.head_shot ? 128 : 0)));
    }
    // v1.0.1 the tongues that are out: whose, whether it holds somebody, its tip.
    uint8_t at[kNetMaxTongues], n = 0;
    for (int i = 0; i < m.count && i < kNetMaxInfected && n < kNetMaxTongues; ++i)
        if (m.a[i].tongue) at[n++] = static_cast<uint8_t>(i);
    w.u8(n);
    for (int k = 0; k < n; ++k) {
        w.u8(static_cast<uint8_t>(at[k] | (m.a[at[k]].tongue == 2 ? 128 : 0)));
        for (float c : m.a[at[k]].tip)  // to half a unit: with a full list there is no room for more
            w.u16(static_cast<uint16_t>(static_cast<int16_t>(fmaxf(-32768.f, fminf(32767.f, roundf(c * 2.f))))));
    }
    return w.ok();
}
bool read(Reader& r, InfectedMsg* m) {
    m->tick = r.u32();
    m->time_ms = r.u32();
    m->count = r.u8_max(kNetMaxInfected);
    for (int i = 0; i < m->count && r.ok(); ++i) {
        NetInfected& a = m->a[i];
        a.uid = r.u32();
        pos(r, a.pos);
        a.yaw = r.angle16();
        // A sequence: -1 (none) or a library 0..7 and a sequence 0..4095 (the receiver checks
        // them against its own rig before use).
        a.lib = static_cast<int8_t>(r.u8());
        a.seq = static_cast<int16_t>(r.u16());
        if (a.lib < -1 || a.lib > 7 || a.seq < -1 || a.seq > 4095) r.fail();
        a.cycle = r.unorm16(0.f, 1.f);
        a.rate = static_cast<float>(r.u8()) / 64.f;
        a.glib = static_cast<int8_t>(r.u8());
        a.gseq = static_cast<int16_t>(r.u16());
        if (a.glib < -1 || a.glib > 7 || a.gseq < -1 || a.gseq > 4095) r.fail();
        a.gcycle = r.unorm16(0.f, 1.f);
        const uint8_t f = r.u8();
        a.dead = f & 1;
        a.burning = (f & 2) != 0;
        a.mood = (f >> 2) & 7;
        a.sees = (f & 32) != 0;
        a.fallen = (f & 64) != 0;
        a.head_shot = (f & 128) != 0;
    }
    const int n = r.u8_max(kNetMaxTongues);
    for (int k = 0; k < n && r.ok(); ++k) {
        const uint8_t who = r.u8();
        float tip[3];
        for (float& c : tip) c = static_cast<float>(static_cast<int16_t>(r.u16())) * 0.5f;
        if ((who & 127) >= m->count) r.fail();
        if (!r.ok()) break;
        NetInfected& a = m->a[who & 127];
        a.tongue = who & 128 ? 2 : 1;
        for (int c = 0; c < 3; ++c) a.tip[c] = tip[c];
    }
    return done(r);
}

bool write(Writer& w, const SpawnMsg& m) {
    w.u8(m.count);
    for (int i = 0; i < m.count && i < kNetMaxSpawns; ++i) {
        const NetSpawn& s = m.s[i];
        w.u32(s.uid);
        w.u8(s.cls);
        w.str(s.model, kModelMax);
        w.u8(s.variant);
        w.u32(s.body);
    }
    return w.ok();
}
bool read(Reader& r, SpawnMsg* m) {
    m->count = r.u8_max(kNetMaxSpawns);
    for (int i = 0; i < m->count && r.ok(); ++i) {
        NetSpawn& s = m->s[i];
        s.uid = r.u32();
        s.cls = r.u8_max(8);  // special::Class::Witch
        r.str(s.model, sizeof s.model, kModelMax);
        s.variant = r.u8();
        s.body = r.u32();
    }
    return done(r);
}

size_t input_size(const NetInput& in) { return 2 + 1 + strlen(in.input) + 1 + strlen(in.param); }

bool write(Writer& w, const InputsMsg& m) {
    w.u8(m.count);
    for (int i = 0; i < m.count && i < kNetMaxInputs; ++i) {
        w.u16(m.in[i].entity);
        w.str(m.in[i].input, kInputMax);
        w.str(m.in[i].param, kParamMax);
    }
    return w.ok();
}
bool read(Reader& r, InputsMsg* m) {
    m->count = r.u8_max(kNetMaxInputs);
    for (int i = 0; i < m->count && r.ok(); ++i) {
        m->in[i].entity = r.u16();
        r.str(m->in[i].input, sizeof m->in[i].input, kInputMax);
        r.str(m->in[i].param, sizeof m->in[i].param, kParamMax);
        if (!m->in[i].input[0]) r.fail();
    }
    return done(r);
}

bool write(Writer& w, const MapMsg& m) {
    w.str(m.map, kMapMax);
    w.u8(m.next_chapter ? 1 : 0);
    w.u32(m.seed);
    w.u16(m.round);
    w.u8(m.late ? 1 : 0);
    w.u8(m.brought ? 1 : 0);
    return w.ok();
}
bool read(Reader& r, MapMsg* m) {
    r.str(m->map, sizeof m->map, kMapMax);
    m->next_chapter = r.boolean();
    m->seed = r.u32();
    m->round = r.u16();
    m->late = r.boolean();
    m->brought = r.boolean();
    if (!m->map[0]) r.fail();
    return done(r);
}

bool write(Writer& w, const StatsMsg& m) {
    w.f32(m.mission_time);
    w.u16(m.restarts);
    w.u8(m.count);
    for (int i = 0; i < m.count && i < kMaxPlayers; ++i) {
        w.str(m.row[i].character, kCharMax);
        for (int k = 0; k < kNetStatCount; ++k) w.i32(m.row[i].v[k]);
        for (int k = 0; k < kNetChapterStats; ++k) w.i32(m.row[i].chapter[k]);
    }
    return w.ok();
}
bool read(Reader& r, StatsMsg* m) {
    m->mission_time = r.f32();
    if (!(m->mission_time >= 0.f && m->mission_time < 1e7f)) r.fail();
    m->restarts = r.u16();
    m->count = r.u8_max(kMaxPlayers);
    for (int i = 0; i < m->count && r.ok(); ++i) {
        r.str(m->row[i].character, sizeof m->row[i].character, kCharMax);
        if (!m->row[i].character[0]) r.fail();
        for (int k = 0; k < kNetStatCount; ++k) {
            m->row[i].v[k] = r.i32();
            if (m->row[i].v[k] < 0) r.fail();
        }
        for (int k = 0; k < kNetChapterStats; ++k) {
            m->row[i].chapter[k] = r.i32();
            if (m->row[i].chapter[k] < 0) r.fail();
        }
    }
    return done(r);
}

// ---- v0.62.0 ------------------------------------------------------------------------------

namespace {

// A direction or a velocity: each axis within 4096 (a throw is under 1000 units/s).
void item_write(Writer& w, const NetItem& it) {
    w.u8(static_cast<uint8_t>(it.op));
    w.u16(it.index);
    w.i16(it.entity);
    w.str(it.cls, kClsMax);
    vec(w, it.pos);
    vec(w, it.vec);
    w.u8(it.flags);
    w.i16(it.clip);
    w.i16(it.reserve);
    w.u8(it.upgrade);
    w.u16(it.upgrade_left);
    w.u8(it.box);
    w.u16(it.count);
}
void item_read(Reader& r, NetItem* it) {
    it->op = static_cast<ItemOp>(r.u8_max(static_cast<uint8_t>(ItemOp::kCount) - 1));
    it->index = r.u16();
    it->entity = r.i16();
    if (it->entity < -1) r.fail();
    r.str(it->cls, sizeof it->cls, kClsMax);
    pos(r, it->pos);
    velocity(r, it->vec);
    it->flags = r.u8_max(255);
    if ((it->flags & NetItem::kLeft) && (it->op != ItemOp::Add || it->entity < 0 || it->entity > 15 || (it->flags & (NetItem::kFlying | NetItem::kLive)))) r.fail();
    it->clip = r.i16();
    if (it->clip < -1 || it->clip > 1000) r.fail();
    it->reserve = r.i16();
    if (it->reserve < -2 || it->reserve > 2000) r.fail();
    it->upgrade = r.u8_max(2);
    it->upgrade_left = r.u16_max(1000);
    it->box = r.u8_max(3);
    it->count = r.u16_max(1000);
}
bool host_op(ItemOp o) { return o <= ItemOp::GoOff; }

}  // namespace

bool write(Writer& w, const ItemOpsMsg& m) {
    w.u8(m.count);
    for (int i = 0; i < m.count && i < kNetMaxItemOps; ++i) item_write(w, m.op[i]);
    return w.ok();
}
bool read(Reader& r, ItemOpsMsg* m) {
    m->count = r.u8_max(kNetMaxItemOps);
    if (m->count == 0) r.fail();
    for (int i = 0; i < m->count && r.ok(); ++i) {
        item_read(r, &m->op[i]);
        if (!host_op(m->op[i].op)) r.fail();
    }
    return done(r);
}
bool write(Writer& w, const ItemReqMsg& m) {
    item_write(w, m.item);
    return w.ok();
}
bool read(Reader& r, ItemReqMsg* m) {
    item_read(r, &m->item);
    if (host_op(m->item.op)) r.fail();
    return done(r);
}
bool write(Writer& w, const TakeOkMsg& m) {
    item_write(w, m.item);
    return w.ok();
}
bool read(Reader& r, TakeOkMsg* m) {
    item_read(r, &m->item);
    if (m->item.op != ItemOp::Take) r.fail();
    return done(r);
}
bool write(Writer& w, const EntDamageMsg& m) {
    w.u16(m.entity);
    w.f32(m.amount);
    return w.ok();
}
bool read(Reader& r, EntDamageMsg* m) {
    m->entity = r.u16();
    m->amount = r.f32();
    if (!(m->amount > 0.f && m->amount <= kMaxDamage)) r.fail();
    return done(r);
}
bool write(Writer& w, const EntOutputMsg& m) {
    w.u16(m.entity);
    w.u8(static_cast<uint8_t>(m.output));
    return w.ok();
}
bool read(Reader& r, EntOutputMsg* m) {
    m->entity = r.u16();
    m->output = static_cast<EntOutputName>(r.u8_max(static_cast<uint8_t>(EntOutputName::kCount) - 1));
    return done(r);
}
bool write(Writer& w, const HelpMsg& m) {
    w.u8(static_cast<uint8_t>(m.kind));
    w.str(m.target, kCharMax);
    return w.ok();
}
bool read(Reader& r, HelpMsg* m) {
    m->kind = static_cast<HelpKind>(r.u8_max(static_cast<uint8_t>(HelpKind::kCount) - 1));
    r.str(m->target, sizeof m->target, kCharMax);
    if (!m->target[0]) r.fail();
    return done(r);
}
bool write(Writer& w, const VoteMsg& m) {
    w.u8(m.skip ? 1 : 0);
    return w.ok();
}
bool read(Reader& r, VoteMsg* m) {
    m->skip = r.boolean();
    return done(r);
}
bool write(Writer& w, const SkipMsg& m) {
    w.u8(m.skip ? 1 : 0);
    return w.ok();
}
bool read(Reader& r, SkipMsg* m) {
    m->skip = r.boolean();
    return done(r);
}
bool write(Writer& w, const EntSpawnMsg& m) {
    w.u16(m.entity);
    w.str(m.cls, kModelMax);
    w.u8(m.count);
    for (int i = 0; i < m.count && i < kNetMaxKeys; ++i) {
        w.str(m.key[i], kKeyMax);
        w.str(m.value[i], kValueMax);
    }
    return w.ok();
}
bool read(Reader& r, EntSpawnMsg* m) {
    m->entity = r.u16();
    r.str(m->cls, sizeof m->cls, kModelMax);
    if (!m->cls[0]) r.fail();
    m->count = r.u8_max(kNetMaxKeys);
    for (int i = 0; i < m->count && r.ok(); ++i) {
        r.str(m->key[i], sizeof m->key[i], kKeyMax);
        r.str(m->value[i], sizeof m->value[i], kValueMax);
        // A quote would end the key or value early in the entity text they are put back into.
        if (!m->key[i][0] || strchr(m->key[i], '"') || strchr(m->value[i], '"')) r.fail();
    }
    if (strchr(m->cls, '"')) r.fail();
    return done(r);
}
bool write(Writer& w, const SpeakMsg& m) {
    w.str(m.character, kCharMax);
    w.str(m.sound, kSoundMax);
    return w.ok();
}
bool read(Reader& r, SpeakMsg* m) {
    r.str(m->character, sizeof m->character, kCharMax);
    r.str(m->sound, sizeof m->sound, kSoundMax);
    if (!m->character[0] || !m->sound[0] || strstr(m->sound, "..")) r.fail();
    return done(r);
}
bool write(Writer& w, const FeedMsg& m) {
    w.u8(m.cls);
    w.str(m.by, kCharMax);
    return w.ok();
}
bool read(Reader& r, FeedMsg* m) {
    m->cls = r.u8_max(15);
    r.str(m->by, sizeof m->by, kCharMax);
    if (!m->by[0]) r.fail();
    return done(r);
}

bool write(Writer& w, const MusicMsg& m) {
    w.u8(static_cast<uint8_t>(m.cue));
    w.u32(m.piece);
    w.u8(static_cast<uint8_t>((m.finale ? 1 : 0) | (m.resting ? 2 : 0)));
    w.u8(m.spawn);
    w.u8(m.stop);
    w.u8(m.scan);
    return w.ok();
}
bool read(Reader& r, MusicMsg* m) {
    m->cue = static_cast<Cue>(r.u8_max(static_cast<uint8_t>(Cue::kCount) - 1));
    m->piece = r.u32();
    const uint8_t f = r.u8_max(3);
    m->finale = f & 1;
    m->resting = (f & 2) != 0;
    m->spawn = r.u8();
    m->stop = r.u8();
    m->scan = r.u8();
    return done(r);
}

bool write(Writer& w, const SpitMsg& m) {
    w.u8(static_cast<uint8_t>(m.what));
    w.u32(m.id);
    if (m.what == SpitWhat::Burst) return w.ok();
    w.f32(m.age);
    if (m.what == SpitWhat::Flies) {
        vec(w, m.pos);
        vec(w, m.vel);
        w.f32(m.turn[0]);
        w.f32(m.turn[1]);
        w.u8(static_cast<uint8_t>((m.falls ? 1 : 0) | (m.slowed ? 2 : 0)));
        return w.ok();
    }
    w.u8(m.count);
    for (int k = 0; k < m.count && k < kNetMaxPieces; ++k) vec(w, m.at[k]);
    return w.ok();
}
bool read(Reader& r, SpitMsg* m) {
    m->what = static_cast<SpitWhat>(r.u8_max(static_cast<uint8_t>(SpitWhat::kCount) - 1));
    m->id = r.u32();
    if (m->what == SpitWhat::Burst) return done(r);
    m->age = r.f32();
    if (!(m->age >= 0.f && m->age <= kMaxSpitAge)) r.fail();
    if (m->what == SpitWhat::Flies) {
        pos(r, m->pos);
        velocity(r, m->vel);
        for (float& t : m->turn) {
            t = r.f32();
            if (!(fabsf(t) <= 360.f)) r.fail();
        }
        const uint8_t f = r.u8_max(3);
        m->falls = f & 1;
        m->slowed = (f & 2) != 0;
        return done(r);
    }
    m->count = r.u8_max(kNetMaxPieces);
    if (m->count == 0) r.fail();
    for (int k = 0; k < m->count && r.ok(); ++k) pos(r, m->at[k]);
    return done(r);
}

bool write(Writer& w, const HurtMsg& m) {
    w.u8(m.amount);
    w.u8(m.kind);
    w.u32(m.id);
    return w.ok();
}
bool read(Reader& r, HurtMsg* m) {
    m->amount = r.u8_max(100);
    m->kind = r.u8_max(3);
    m->id = r.u32();
    if (m->amount == 0 || (m->kind == 3 ? m->id > 3 : m->kind != 2 && m->id != 0)) r.fail();
    return done(r);
}

bool write(Writer& w, const RockMsg& m) {
    w.u8(m.burst ? 1 : 0);
    w.u32(m.id);
    vec(w, m.pos);
    if (m.burst) return w.ok();
    w.u32(m.by);
    w.u8(m.kind);
    w.f32(m.age);
    vec(w, m.vel);
    vec(w, m.ang);
    w.f32(m.turn[0]);
    w.f32(m.turn[1]);
    return w.ok();
}
bool read(Reader& r, RockMsg* m) {
    m->burst = r.u8_max(1) != 0;
    m->id = r.u32();
    pos(r, m->pos);
    if (m->burst) return done(r);
    m->by = r.u32();
    m->kind = r.u8_max(1);
    m->age = r.f32();
    if (!(m->age >= 0.f && m->age <= kMaxRockAge)) r.fail();
    velocity(r, m->vel);
    auto degrees = [&](float* v) {
        *v = r.f32();
        if (!(fabsf(*v) <= 360.f)) r.fail();
    };
    for (float& v : m->ang) degrees(&v);
    for (float& v : m->turn) degrees(&v);
    return done(r);
}

// v1.0.7
bool write(Writer& w, const HoldsMsg& m) {
    w.u32(m.time_ms);
    w.u8(m.count);
    for (int i = 0; i < m.count && i < kMaxPlayers; ++i) {
        const NetHold& h = m.h[i];
        w.u8(h.who);
        w.u8(h.pin);
        w.u8(h.rise);
        w.u8(static_cast<uint8_t>((h.carried ? 1 : 0) | (h.flung ? 2 : 0) | (h.body_held ? 4 : 0)));
        if (h.pin) {
            w.u32(h.by);
            w.u8(h.pound);
            w.f32(h.since);
        }
        if (h.rise) {
            w.f32(h.getup);
            w.f32(h.rise_t);
            w.f32(h.body_yaw);
        }
        w.f32(h.outside);
        w.f32(h.stumble);
        w.f32(h.stumble_yaw);
    }
    return w.ok();
}
bool read(Reader& r, HoldsMsg* m) {
    auto seconds = [&](float* v) {
        *v = r.f32();
        if (!(*v >= 0.f && *v <= kMaxHoldTime)) r.fail();
    };
    auto degrees = [&](float* v) {
        *v = r.f32();
        if (!(fabsf(*v) <= 360.f)) r.fail();
    };
    m->time_ms = r.u32();
    m->count = r.u8_max(kMaxPlayers);
    int before = -1;
    for (int i = 0; i < m->count && r.ok(); ++i) {
        NetHold& h = m->h[i];
        h = NetHold();
        h.who = r.u8_max(kMaxPlayers - 1);
        if (static_cast<int>(h.who) <= before) r.fail();  // each one once
        before = h.who;
        h.pin = r.u8_max(kMaxPin);
        h.rise = r.u8_max(kMaxRise);
        const uint8_t f = r.u8_max(7);
        h.carried = (f & 1) != 0;
        h.flung = (f & 2) != 0;
        h.body_held = (f & 4) != 0;
        if ((h.carried && !h.pin) || ((h.flung || h.body_held) && !h.rise)) r.fail();
        if (h.pin) {
            h.by = r.u32();
            h.pound = r.u8_max(kMaxPound);
            seconds(&h.since);
        }
        if (h.rise) {
            seconds(&h.getup);
            seconds(&h.rise_t);
            degrees(&h.body_yaw);
        }
        seconds(&h.outside);
        seconds(&h.stumble);
        degrees(&h.stumble_yaw);
    }
    return done(r);
}

bool write(Writer& w, const ClosetMsg& m) {
    w.u8(static_cast<uint8_t>(m.what));
    w.str(m.who, kCharMax);
    if (m.what == ClosetWhat::Abandoned) return w.ok();
    if (m.what == ClosetWhat::Free) w.str(m.by, kCharMax);
    vec(w, m.pos);
    w.f32(m.yaw);
    w.u16(m.entity);
    return w.ok();
}
bool read(Reader& r, ClosetMsg* m) {
    m->what = static_cast<ClosetWhat>(r.u8_max(static_cast<uint8_t>(ClosetWhat::kCount) - 1));
    r.str(m->who, sizeof m->who, kCharMax);
    if (!m->who[0]) r.fail();
    m->by[0] = 0;
    if (m->what == ClosetWhat::Abandoned) return done(r);
    if (m->what == ClosetWhat::Free) r.str(m->by, sizeof m->by, kCharMax);
    pos(r, m->pos);
    m->yaw = r.f32();
    if (!(fabsf(m->yaw) <= 360.f)) r.fail();
    m->entity = r.u16();
    return done(r);
}

bool past_add(PastMsg* m, const PastEntry& e) {
    if (!e.size || kPastHead + e.size > kPastRoom - m->size) return false;
    Writer w(m->data + m->size, kPastRoom - m->size);
    w.u32(e.ms);
    w.u8(static_cast<uint8_t>(e.what));
    w.u16(static_cast<uint16_t>(e.size));
    w.bytes(e.body, e.size);
    if (!w.ok()) return false;
    m->size = static_cast<uint16_t>(m->size + w.size());
    return true;
}
bool past_next(const uint8_t* data, size_t size, size_t* at, PastEntry* out) {
    if (*at >= size) return false;
    Reader r(data + *at, size - *at);
    out->ms = r.u32();
    out->what = static_cast<GameMsg>(r.u8());
    out->size = r.u16();
    out->body = r.take(out->size);
    if (!r.ok()) return false;
    *at += r.pos();
    return true;
}
bool write(Writer& w, const PastMsg& m) {
    w.u8(static_cast<uint8_t>(m.step));
    w.u32(m.now);
    w.bytes(m.data, m.size);
    return w.ok();
}
bool read(Reader& r, PastMsg* m) {
    m->size = 0;
    m->step = static_cast<PastStep>(r.u8_max(static_cast<uint8_t>(PastStep::kCount) - 1));
    m->now = r.u32();
    const size_t n = r.left();
    if (m->now > kMaxMapTime || n > kPastRoom) r.fail();
    if (!r.ok()) return false;
    r.bytes(m->data, n);
    // Its entries: whole ones to the very end, in the order of their times. What is in them is read as it is used.
    size_t at = 0;
    uint32_t before = 0;
    PastEntry e;
    while (past_next(m->data, n, &at, &e)) {
        if (!e.size || e.ms < before || e.ms > m->now || (e.what != GameMsg::Inputs && e.what != GameMsg::EntSpawn)) r.fail();
        before = e.ms;
    }
    if (at != n) r.fail();
    if (!done(r)) return false;
    m->size = static_cast<uint16_t>(n);
    return true;
}

bool write(Writer& w, const CarryMsg& m) {
    w.str(m.who, kCharMax);
    w.u8(m.active);
    w.u8(m.count);
    for (int i = 0; i < m.count && i <= kNetSlots; ++i) {
        const NetItem& it = m.item[i];
        w.u8(static_cast<uint8_t>(it.index));
        w.str(it.cls, kClsMax);
        w.u8(it.flags);
        w.i16(it.entity);
        w.i16(it.clip);
        w.i16(it.reserve);
        w.u8(it.upgrade);
        w.u16(it.upgrade_left);
    }
    return w.ok();
}
bool read(Reader& r, CarryMsg* m) {
    r.str(m->who, sizeof m->who, kCharMax);
    if (!m->who[0]) r.fail();
    m->active = r.u8_max(kNetSlots - 1);
    m->count = r.u8_max(kNetSlots + 1);
    unsigned there = 0;
    for (int i = 0; i < m->count && r.ok(); ++i) {
        NetItem& it = m->item[i] = NetItem();
        it.index = r.u8_max(kNetSlots);
        if (there & (1u << it.index)) r.fail();
        there |= 1u << it.index;
        r.str(it.cls, sizeof it.cls, kClsMax);
        if (!it.cls[0]) r.fail();
        it.flags = r.u8();
        if (it.flags & ~(NetItem::kDual | NetItem::kLaser | NetItem::kGlows)) r.fail();
        it.entity = r.i16();
        if (it.entity < -1) r.fail();
        it.clip = r.i16();
        if (it.clip < -1 || it.clip > 1000) r.fail();
        it.reserve = r.i16();
        if (it.reserve < -2 || it.reserve > 2000) r.fail();
        it.upgrade = r.u8_max(2);
        it.upgrade_left = r.u16_max(1000);
    }
    return done(r);
}

}  // namespace net
