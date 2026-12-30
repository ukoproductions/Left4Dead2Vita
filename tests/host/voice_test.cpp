// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.0.6 net/voice.h: the voice's way from one Vita's microphone to the others' ears.
#include "test.h"

#include <math.h>
#include <string.h>

#include <vector>

#include "../../source/net/voice.h"

using namespace voice;

namespace {

uint32_t g_seed = 1;
float noise() { return static_cast<float>((g_seed = g_seed * 1664525u + 1013904223u) >> 8) / 8388607.5f - 1.f; }

// Something like speech: a voice's pulses through two resonances that move, then a hiss, then a pause.
std::vector<int16_t> speech(double seconds) {
    const int n = static_cast<int>(seconds * kRate) / kBlock * kBlock;
    std::vector<int16_t> s(static_cast<size_t>(n));
    float a1 = 0, a2 = 0, b1 = 0, b2 = 0, phase = 0, last = 0;
    for (int i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / kRate, in = fmodf(t, 0.5f);
        float x = 0;
        if (in < 0.3f) {
            phase += (110.f + 30.f * sinf(t * 7.f)) / kRate;
            x = phase >= 1.f ? 1.f : 0.f;
            if (phase >= 1.f) phase -= 1.f;
        }
        const auto ring = [](float in_, float hz, float wide, float* p, float* q) {
            const float r = expf(-3.14159265f * wide / kRate), y = in_ + 2.f * r * cosf(6.2831853f * hz / kRate) * *p - r * r * *q;
            *q = *p;
            *p = y;
            return y;
        };
        const float v = ring(x, 500.f + 250.f * sinf(t * 5.f), 80.f, &a1, &a2) + 0.6f * ring(x, 1500.f + 600.f * sinf(t * 3.f), 120.f, &b1, &b2);
        float h = 0;
        if (in >= 0.3f && in < 0.42f) {
            const float w = noise();
            h = 0.12f * (w - last);
            last = w;
        }
        s[static_cast<size_t>(i)] = static_cast<int16_t>(6000.f * (v * 0.5f + h) + 4.f * noise());
    }
    return s;
}

// The noise against the signal in dB; `late` is how many samples the second comes after the first.
double clean(const std::vector<int16_t>& a, const std::vector<int16_t>& b, int late) {
    double s = 0, e = 0;
    for (size_t i = 0; i + static_cast<size_t>(late) < b.size() && i < a.size(); ++i) {
        const double d = static_cast<double>(b[i + static_cast<size_t>(late)]) - a[i];
        s += static_cast<double>(a[i]) * a[i];
        e += d * d;
    }
    return 10 * log10(s / (e + 1e-9));
}

constexpr int kDelay = 22;  // the two filters'

}  // namespace

TEST(speech_comes_through) {
    const std::vector<int16_t> in = speech(4);
    std::vector<int16_t> out(in.size());
    Coder c;
    Decoder d;
    for (size_t i = 0; i < in.size(); i += kBlock) {
        uint8_t b[kBytes];
        c.code(&in[i], b);
        d.decode(b, &out[i]);
    }
    const double db = clean(in, out, kDelay);
    printf("speech: %.1f dB over the coder's noise\n", db);
    CHECK(db > 15);
}

TEST(tones_keep_their_loudness) {
    for (const float hz : {200.f, 1000.f, 3000.f, 5000.f, 7000.f}) {
        Coder c;
        Decoder d;
        double in2 = 0, out2 = 0;
        for (int b = 0; b < 40; ++b) {
            int16_t in[kBlock], out[kBlock];
            uint8_t w[kBytes];
            for (int i = 0; i < kBlock; ++i) in[i] = static_cast<int16_t>(8000.f * sinf(6.2831853f * hz * static_cast<float>(b * kBlock + i) / kRate));
            c.code(in, w);
            d.decode(w, out);
            if (b < 4) continue;
            for (int i = 0; i < kBlock; ++i) in2 += in[i] * static_cast<double>(in[i]), out2 += out[i] * static_cast<double>(out[i]);
        }
        const double db = 10 * log10(out2 / in2);
        if (fabs(db) > 2.5) printf("%.0f Hz: %.1f dB\n", static_cast<double>(hz), db);
        CHECK(fabs(db) < 2.5);
    }
}

TEST(a_lost_block_is_a_short_gap) {
    const std::vector<int16_t> in = speech(2);
    std::vector<int16_t> whole(in.size()), holed(in.size());
    Coder c;
    Decoder d, e;
    const size_t lost = 30 * kBlock;
    for (size_t i = 0; i < in.size(); i += kBlock) {
        uint8_t b[kBytes];
        c.code(&in[i], b);
        d.decode(b, &whole[i]);
        if (i == lost) e.gap(&holed[i]);
        else e.decode(b, &holed[i]);
    }
    for (size_t i = 0; i < in.size(); ++i)
        if (whole[i] != holed[i]) {
            CHECK(i >= lost && i < lost + 2 * kBlock);  // the block itself, and the filters' memory in the next
            if (!(i >= lost && i < lost + 2 * kBlock)) break;
        }
}

TEST(the_gain_brings_all_to_one_loudness) {
    // [Bin] engine.dll 0x10045aa0: 32767 / (mean + half of what the loudest is above it), at most 10, times 0.7.
    for (const float loud : {300.f, 3000.f, 30000.f}) {
        Gain g;
        int16_t s[128];
        int top = 0;
        for (int b = 0; b < 8; ++b) {
            for (int i = 0; i < 128; ++i) s[i] = static_cast<int16_t>(loud * sinf(6.2831853f * static_cast<float>(i) / 32.f));
            g.apply(s, 128);
            top = 0;
            for (int i = 0; i < 128; ++i) top = s[i] > top ? s[i] : top;
        }
        const float mean = loud * 0.6366f, l = mean + (loud - mean) * 0.5f, want = fminf(10.f, 32767.f / l) * 0.7f;
        CHECK_NEAR(g.now(), want, want * 0.01f);
        CHECK_NEAR(static_cast<float>(top), fminf(loud * want, 32767.f), 300.f);
    }
}

TEST(messages_are_read_to_the_byte) {
    Packet p;
    uint8_t buf[kMostBody + 8];
    CHECK(write(p, buf, sizeof buf) == 1);
    Packet q;
    CHECK(read(buf, 1, &q) && q.what == Packet::Hello);
    CHECK(!read(buf, 2, &q));
    p.what = Packet::Speech;
    p.speaker = 2;
    p.first = 65534;
    p.count = 3;
    for (int b = 0; b < 3; ++b)
        for (int i = 0; i < kBytes; ++i) p.blocks[b][i] = static_cast<uint8_t>(b * 7 + i);
    const size_t n = write(p, buf, sizeof buf);
    CHECK(n == 5 + 3 * static_cast<size_t>(kBytes));
    CHECK(write(p, buf, n - 1) == 0);
    write(p, buf, sizeof buf);
    CHECK(read(buf, n, &q) && q.speaker == 2 && q.first == 65534 && q.count == 3 && !memcmp(q.blocks, p.blocks, 3 * kBytes));
    for (size_t k = 0; k < sizeof buf; ++k)
        if (k != n) CHECK(!read(buf, k, &q));
    buf[1] = 4;
    CHECK(!read(buf, n, &q));
    buf[1] = 0, buf[4] = 0;
    CHECK(!read(buf, 5, &q));
    buf[4] = kMostBlocks + 1;
    CHECK(!read(buf, 5 + (kMostBlocks + 1) * static_cast<size_t>(kBytes) <= sizeof buf ? 5 + (kMostBlocks + 1) * static_cast<size_t>(kBytes) : sizeof buf, &q));
    p.count = kMostBlocks + 1;
    CHECK(write(p, buf, sizeof buf) == 0);
}

TEST(whatever_comes_is_sound) {
    // Any 103 bytes: the numbers stay in their ranges (this test runs under the address and undefined behaviour checks too).
    Line l;
    float out[512];
    for (int r = 0; r < 20000; ++r) {
        uint8_t b[kBytes];
        for (uint8_t& x : b) x = static_cast<uint8_t>((g_seed = g_seed * 1664525u + 1013904223u) >> 13);
        const uint16_t n = static_cast<uint16_t>(r % 7 == 0 ? g_seed >> 9 : static_cast<uint32_t>(r));
        l.put(n, b, r * 0.004);
        memset(out, 0, sizeof out);
        const float top = l.take(out, 1 + static_cast<int>(g_seed >> 24) * 2, 1.f);
        CHECK(top >= 0 && top <= 3.f && l.waiting() >= 0 && l.waiting() <= 32);
        if (!(l.waiting() >= 0 && l.waiting() <= 32)) break;
        uint8_t junk[kMostBody];
        for (uint8_t& x : junk) x = static_cast<uint8_t>((g_seed = g_seed * 1664525u + 1013904223u) >> 13);
        Packet p;
        if (r & 1) junk[0] = 2, junk[1] &= 3, junk[4] = static_cast<uint8_t>(1 + (junk[4] & 3));
        if (read(junk, r & 1 ? 5 + size_t{junk[4]} * kBytes : g_seed % sizeof junk, &p)) CHECK(p.what == Packet::Hello || (p.count >= 1 && p.count <= kMostBlocks && p.speaker < 4));
    }
}

namespace {
// `blocks` of a 400 Hz tone, sent as they are made, each packet late by up to `jitter` seconds, some of them lost. Returns the
// share of the time after the first sound in which there was silence.
double hear(double jitter, double loss, float* loudest, Line* line, int blocks = 250) {
    Coder c;
    struct On {
        double at;
        uint16_t n;
        uint8_t b[kBytes];
    };
    std::vector<On> way;
    for (int k = 0; k < blocks; ++k) {
        int16_t in[kBlock];
        for (int i = 0; i < kBlock; ++i) in[i] = static_cast<int16_t>(12000.f * sinf(6.2831853f * 400.f * static_cast<float>(k * kBlock + i) / kRate));
        On o;
        c.code(in, o.b);
        o.n = static_cast<uint16_t>(65500 + k);  // over the end of its numbers
        o.at = (k + 1) * kBlockSeconds + 0.03 + jitter * (0.5 + 0.5 * static_cast<double>(noise()));
        if (0.5 + 0.5 * static_cast<double>(noise()) >= loss) way.push_back(o);
    }
    double now = 0, silent = 0, heard = 0;
    size_t next = 0;
    const double end = blocks * kBlockSeconds;
    *loudest = 0;
    while (now < end) {
        // the packets that are there by now, in the order they come (a later one can overtake)
        for (size_t i = next; i < way.size() && way[i].at < now + 0.3; ++i)
            if (way[i].at <= now && way[i].at >= 0) {
                line->put(way[i].n, way[i].b, now);
                way[i].at = -1;
            }
        while (next < way.size() && way[next].at < 0) ++next;
        float out[512] = {};
        const float top = line->take(out, 512, 1.f);
        *loudest = fmaxf(*loudest, top);
        if (top > 0.05f) heard += 512.0 / 48000;
        else if (heard > 0) silent += 512.0 / 48000;
        now += 512.0 / 48000;
    }
    return silent / (heard + silent);
}
}  // namespace

TEST(late_packets_are_no_gaps) {
    Line a, b, c;
    float top;
    const double even = hear(0, 0, &top, &a);
    CHECK(even < 0.001);
    CHECK_NEAR(top, 12000.f / 32768.f, 0.04f);
    const double late = hear(0.05, 0, &top, &b);
    printf("50 ms of jitter: %.2f%% silence, %u late, %u missing\n", late * 100, b.late(), b.missing());
    CHECK(late < 0.02);
    const double holes = hear(0.02, 0.05, &top, &c);
    printf("5%% lost: %.2f%% silence, %u missing\n", holes * 100, c.missing());
    CHECK(holes < 0.045 && c.missing() > 4);
}

TEST(a_short_word_is_heard_and_a_line_never_falls_far_behind) {
    Line l;
    Coder c;
    uint8_t b[kBytes];
    int16_t in[kBlock];
    for (int i = 0; i < kBlock; ++i) in[i] = static_cast<int16_t>(12000.f * sinf(6.2831853f * 400.f * static_cast<float>(i) / kRate));
    c.code(in, b);
    l.put(1, b, 0.0);
    CHECK(l.speaking(0.1) && !l.speaking(0.4));
    float top = 0, out[480];
    for (int i = 0; i < 40; ++i) {
        memset(out, 0, sizeof out);
        top = fmaxf(top, l.take(out, 480, 1.f));
    }
    CHECK(top > 0.2f && l.waiting() == 0);
    // Half a second at once (the network stood still): it goes on with the newest, under a tenth of a second behind.
    for (int k = 0; k < 31; ++k) l.put(static_cast<uint16_t>(2 + k), b, 1.0);
    memset(out, 0, sizeof out);
    l.take(out, 480, 1.f);
    CHECK(l.waiting() <= 6);
    // Nobody listens for a while: no more than the ring holds.
    for (int k = 0; k < 500; ++k) l.put(static_cast<uint16_t>(33 + k), b, 1.0 + k * kBlockSeconds);
    CHECK(l.waiting() <= 32);
}

// The lobby's open microphone: a room's noise is not sent, a sentence is, whole and with its pauses.
TEST(an_open_microphone_sends_only_speech) {
    for (const float room : {4.f, 40.f, 300.f}) {
        voice::Gate g;
        uint32_t r = 77;
        double t = 0;
        auto block = [&](float speech, int16_t* s) {
            for (int i = 0; i < voice::kBlock; ++i, t += 1.0 / voice::kRate) {
                r = r * 1664525u + 1013904223u;
                const float noise = (static_cast<float>(r >> 16) / 32768.f - 1.f) * room * 2.f;
                s[i] = static_cast<int16_t>(150.f + noise + speech * static_cast<float>(sin(6.2831853 * 190. * t) + 0.5 * sin(6.2831853 * 1300. * t)));
            }
        };
        int16_t s[voice::kBlock];
        int open = 0;
        for (int i = 0; i < 625; ++i) block(0, s), open += g.open(s, voice::kBlock);
        CHECK_EQ(open, 0);  // ten seconds of nobody
        const float loud = room * 12.f + 400.f;
        int first = -1, shut = 0;
        for (int i = 0; i < 625; ++i) {  // ten seconds of speech: words of 0.4 s, pauses of 0.2 s
            block(i % 37 < 25 ? loud : 0.f, s);
            const bool o = g.open(s, voice::kBlock);
            if (o && first < 0) first = i;
            shut += first >= 0 && !o;
        }
        CHECK(first == 1 && shut == 0);
        int after = 0;
        for (int i = 0; i < 625; ++i) block(0, s), after += g.open(s, voice::kBlock);
        CHECK(after >= 27 && after <= 41);  // 0.64 s after the last word at the latest
        // A fan is switched on: soon a part of the room.
        int fan = 0, last = 0;
        const float keep = room;
        for (int i = 0; i < 62 * 40; ++i) {
            for (int k = 0; k < 1; ++k) block(0, s);
            r += 1;
            for (int16_t& v : s) v = static_cast<int16_t>(150 + (v - 150) * 3);
            const bool o = g.open(s, voice::kBlock);
            fan += o;
            if (o) last = i;
        }
        CHECK(keep < 40.f || last < 62 * 30);
        (void)fan;
    }
    // A click is no speech.
    voice::Gate g;
    int16_t s[voice::kBlock] = {};
    for (int i = 0; i < 100; ++i) g.open(s, voice::kBlock);
    for (int i = 0; i < 40; ++i) s[i] = 9000;
    CHECK(!g.open(s, voice::kBlock));
    memset(s, 0, sizeof s);
    CHECK(!g.open(s, voice::kBlock));
}

// v1.0.7 In the game the speakers are never silent, and the microphone sits beside them: what they play is not sent back, a
// voice above it is; with headphones on nothing comes back, and a quiet voice is enough.
TEST(an_open_microphone_does_not_send_the_game) {
    for (const float back : {0.02f, 0.1f, 0.2f, 0.f}) {
        voice::Gate g;
        uint32_t r = 5;
        auto noise = [&]() { return static_cast<float>((r = r * 1664525u + 1013904223u) >> 16) / 32768.f - 1.f; };
        // Shots: loud at once, gone in a third of a second, two to five a second; behind them a level that goes up and down.
        float shot = 0, held = 0, ring[8] = {};
        int at = 0, next = 0, said = 0, echoed = 0, cut = 0;
        double t = 0;
        for (int b = 0; b < 62 * 60; ++b) {
            if (--next <= 0) shot = 9000.f, next = 12 + static_cast<int>(static_cast<float>(r >> 24) * 0.08f);
            const float level = shot + 700.f + 500.f * static_cast<float>(sin(b * 0.02));
            shot *= 0.82f;
            held = level * 0.5f > held * 0.938f ? level * 0.5f : held * 0.938f;  // as VoiceChat::over, the mean of noise is half its size
            ring[at++ & 7] = level;
            const float heard = ring[(at + 3) & 7] * back;  // 64 ms later
            const bool speaks = b > 62 * 20 && b % 310 < 124;  // from second 20 on: two seconds of every five
            const float voice = speaks ? (back > 0.f ? 6000.f * back + 700.f : 350.f) : 0.f;
            int16_t s[voice::kBlock];
            for (int i = 0; i < voice::kBlock; ++i, t += 1.0 / voice::kRate)
                s[i] = static_cast<int16_t>(20.f * noise() + heard * noise() + voice * static_cast<float>(sin(6.2831853 * 210. * t) + 0.5 * sin(6.2831853 * 900. * t)));
            const bool open = g.open(s, voice::kBlock, level * 0.5f, held);
            if (speaks && b % 310 >= 6) ++said, cut += !open;
            if (!speaks && b % 310 >= 170 && b > 62) echoed += open;
        }
        CHECK(said > 800 && cut * 20 < said);  // all but a little of what is said
        CHECK(echoed < 62);                    // and in a minute less than a second of the game
        CHECK(g.echo() > back * 0.4f && g.echo() < back * 1.5f + 0.01f);
    }
}

// v1.0.7 somebody tells a long story from the first second on, with no more than short breaths in between, while the game plays. The
// guard must not learn that the voice is what the speakers send back.
TEST(a_long_story_is_not_cut) {
    for (const float back : {0.f, 0.05f, 0.15f}) {
        voice::Gate g;
        uint32_t r = 9;
        auto noise = [&]() { return static_cast<float>((r = r * 1664525u + 1013904223u) >> 16) / 32768.f - 1.f; };
        int cut = 0, said = 0;
        double t = 0;
        for (int b = 0; b < 62 * 90; ++b) {
            const float level = 1500.f + 700.f * static_cast<float>(sin(b * 0.05));  // the game: music and a fight
            const bool breath = b % 186 >= 168;                                      // 0.3 s in every 3
            const float voice = breath ? 0.f : 2600.f + 1200.f * static_cast<float>(sin(b * 0.35));  // syllables
            int16_t s[voice::kBlock];
            for (int i = 0; i < voice::kBlock; ++i, t += 1.0 / voice::kRate)
                s[i] = static_cast<int16_t>(20.f * noise() + level * back * noise() + voice * static_cast<float>(sin(6.2831853 * 180. * t) + 0.5 * sin(6.2831853 * 760. * t)));
            const bool open = g.open(s, voice::kBlock, level * 0.5f, 1100.f);
            if (!breath && b >= 186) ++said, cut += !open;  // from the first breath on (Gate)
        }
        CHECK(said > 4500 && cut < 10);
    }
}

TEST(other_sounds_make_room_for_a_voice) {
    Ducker d;
    for (int i = 0; i < 30; ++i) d.step(0.5f, 1.f / 60);
    CHECK_NEAR(d.now(), 0.55f, 0.01f);  // half a second down
    for (int i = 0; i < 75; ++i) d.step(0.1f, 1.f / 60);
    CHECK_NEAR(d.now(), 0.775f, 0.01f);  // and two and a half back
    for (int i = 0; i < 75; ++i) d.step(0.f, 1.f / 60);
    CHECK_NEAR(d.now(), 1.f, 0.01f);
}

TEST_MAIN()
