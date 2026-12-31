// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.0.1 Animations read before they are needed (source/anim/read_ahead.h): the common infected's own library,
// split as the Vita keeps it, with its reads counted; the queue with a thread of its own while others take what
// they need and libraries go; and the list of what the infected can show against their code.
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "animator.h"
#include "chr_writer.h"
#include "infected.h"
#include "read_ahead.h"
#include "gamefs.h"
#include "studio.h"
#include "test.h"
#include "vchr_reader.h"

namespace {

// A library as render::AnimLibrary has it: all but the animations' data in memory, that in a "file".
struct Split {
    std::vector<uint8_t> file;
    uint8_t* kept = nullptr;
    vchrfmt::VanmView whole, view;
    std::vector<const uint8_t*> data;
    std::mutex mu;
    std::atomic<int> reads{0}, taken{0}, late{0};
    std::atomic<uint64_t> bytes{0};
    std::atomic<bool> gone{false}, after{false};
    uint32_t biggest = 0;
    int nap_us = 0;
    bool broken = false;

    bool make(const std::vector<uint8_t>& vanm) {
        const char* err = nullptr;
        file = vanm;
        if (!vchrfmt::parse_vanm(file.data(), file.size(), &whole, &err)) return false;
        vchrfmt::VanmSplit sp;
        const uint32_t head = whole.header->blob.offset;
        if (!vchrfmt::vanm_split(file.data(), head, &sp)) return false;
        const size_t n = file.size() - sp.hole_len;
        kept = static_cast<uint8_t*>(aligned_alloc(16, (n + 16) & ~size_t(15)));
        memcpy(kept, file.data(), sp.hole_at);
        memcpy(kept + sp.hole_at, file.data() + sp.hole_at + sp.hole_len, n - sp.hole_at);
        if (!vchrfmt::parse_vanm(kept, n, &view, &err, &sp)) return false;
        data.assign(view.header->anims.count, nullptr);
        view.anim_data = data.data();
        return true;
    }
    anim::ReadAhead::Source source() {
        anim::ReadAhead::Source s;
        s.who = this;
        s.lib = &view;
        s.read = [](void* who, void* to, uint32_t n, uint32_t at) {
            Split* l = static_cast<Split*>(who);
            if (l->gone) l->after = true;
            ++l->reads;
            l->bytes += n;
            l->biggest = std::max(l->biggest, n);
            if (l->nap_us) std::this_thread::sleep_for(std::chrono::microseconds(l->nap_us));
            if (l->broken) return false;
            memcpy(to, l->file.data() + l->whole.header->blob.offset + at, n);
            return true;
        };
        s.take = [](void* who, uint32_t k, uint8_t* d) { return static_cast<Split*>(who)->take(k, d); };
        return s;
    }
    bool take(uint32_t k, uint8_t* d) {
        if (gone) after = true;
        std::lock_guard<std::mutex> lock(mu);
        if (data[k]) {
            ++late;
            return false;
        }
        __atomic_store_n(&data[k], d, __ATOMIC_RELEASE);
        ++taken;
        return true;
    }
    // Somebody needs it now: as AnimLibrary::fetch.
    const uint8_t* need(uint32_t k) {
        if (const uint8_t* p = __atomic_load_n(&data[k], __ATOMIC_ACQUIRE)) return p;
        std::lock_guard<std::mutex> lock(mu);
        if (data[k]) return data[k];
        const uint32_t n = anim::data_bytes(view.anims[k]);
        uint8_t* p = static_cast<uint8_t*>(malloc(n));
        memcpy(p, file.data() + whole.header->blob.offset + view.anims[k].channel_flags, n);
        __atomic_store_n(&data[k], p, __ATOMIC_RELEASE);
        return p;
    }
    // Every animation in memory is what the file has there.
    int wrong() const {
        int n = 0;
        for (uint32_t k = 0; k < data.size(); ++k)
            if (data[k] && memcmp(data[k], whole.blob + whole.anims[k].channel_flags, anim::data_bytes(whole.anims[k])) != 0) ++n;
        return n;
    }
    void drop() {
        for (const uint8_t*& p : data) {
            free(const_cast<uint8_t*>(p));
            p = nullptr;
        }
    }
    ~Split() {
        drop();
        free(kept);
    }
};

const std::vector<uint8_t>& library(const char* path) {
    static std::vector<std::pair<std::string, std::vector<uint8_t>>> made;
    for (const auto& m : made)
        if (m.first == path) return m.second;
    static gamefs::GameFS fs;
    std::string err;
    static const bool mounted = fs.mount_gameinfo(L4D2_GAME_DIR, "left4dead2", &err);
    (void)mounted;
    studio::Library l;
    std::vector<uint8_t> b;
    if (!studio::load(fs, path, &l, &err) || !chrw::build_vanm(l, b, &err)) std::printf("  %s: %s\n", path, err.c_str());
    made.push_back({path, std::move(b)});
    return made.back().second;
}
constexpr const char* kCommon = "models/infected/anim_common.mdl";

}  // namespace

TEST(the_common_infecteds_animations_with_a_few_reads) {
    Split l;
    CHECK(l.make(library(kCommon)));
    if (!l.view.header) return;
    int n = 0;
    const char* const* acts = infected::activities(&n);
    std::vector<uint8_t> want;
    anim::reach(l.view, acts, n, &want);
    const uint32_t marked = static_cast<uint32_t>(std::count(want.begin(), want.end(), 1));
    uint64_t bytes = 0;
    for (uint32_t k = 0; k < want.size(); ++k)
        if (want[k]) bytes += anim::data_bytes(l.view.anims[k]);
    anim::ReadAhead r;
    CHECK(r.idle());
    CHECK(r.want(l.source(), want) == marked);
    CHECK(!r.idle());
    while (r.step()) {}
    CHECK(r.idle());
    std::printf("  %u of %u animations, %llu KB, with %d reads of %llu KB, the biggest %u KB\n", marked, l.view.header->anims.count,
                static_cast<unsigned long long>(bytes >> 10), l.reads.load(), static_cast<unsigned long long>(l.bytes.load() >> 10), l.biggest >> 10);
    CHECK(marked > 200 && marked < l.view.header->anims.count);
    CHECK(l.taken == static_cast<int>(marked));
    CHECK(l.reads <= static_cast<int>(marked) / 5);
    CHECK(l.wrong() == 0);
    for (uint32_t k = 0; k < want.size(); ++k) CHECK((l.data[k] != nullptr) == (want[k] != 0));
    const anim::ReadAhead::Stats s = r.take_stats();
    CHECK(s.animations == marked && s.bytes == bytes && s.failed == 0);
    CHECK(r.want(l.source(), want) == 0);  // all there
    CHECK(r.idle());
}

// v1.1.0 a scene's gestures by their names: their own animations, not the ones that always play; a name nobody has: none.
TEST(gestures_by_their_names) {
    Split l;
    CHECK(l.make(library("models/survivors/gestures_coach.mdl")));
    if (!l.view.header) return;
    const char* name = nullptr;
    uint32_t seq = 0;
    for (uint32_t s = 0; s < l.view.header->sequences.count && !name; ++s)
        if (strstr(l.view.str(l.view.sequences[s].label), "gesture") && !(l.view.sequences[s].flags & vchrfmt::VANMS_AUTOPLAY)) name = l.view.str(l.view.sequences[seq = s].label);
    CHECK(name != nullptr);
    if (!name) return;
    std::vector<uint8_t> want, none;
    anim::reach_labels(l.view, &name, 1, &want);
    const vchrfmt::VanmSequence& q = l.view.sequences[seq];
    const uint32_t marked = static_cast<uint32_t>(std::count(want.begin(), want.end(), 1));
    CHECK(marked > 0 && marked <= (q.group[0] * q.group[1]) + 8u * q.layer_count);
    CHECK(want[l.view.grid(q)[0]] == 1);
    const char* const nobody = "no_such_gesture";
    anim::reach_labels(l.view, &nobody, 1, &none);
    CHECK(none.size() == want.size() && std::count(none.begin(), none.end(), 1) == 0);
    std::printf("  %s: %u animations\n", name, marked);
}

TEST(a_thread_reads_while_others_take_and_libraries_go) {
    anim::ReadAhead r;
    std::atomic<bool> stop{false};
    std::thread reader([&] {
        while (!stop)
            if (!r.step()) std::this_thread::sleep_for(std::chrono::microseconds(50));
    });
    int n = 0;
    const char* const* acts = infected::activities(&n);
    std::vector<uint8_t> want;
    const auto t0 = std::chrono::steady_clock::now();
    int rounds = 0, wrong = 0, cut_short = 0;
    uint32_t rng = 1;
    uint64_t late = 0;
    while (std::chrono::steady_clock::now() - t0 < std::chrono::seconds(4)) {
        Split a, b;
        CHECK(a.make(library(kCommon)) && b.make(library(kCommon)));
        if (!a.view.header) break;
        a.nap_us = b.nap_us = 20 + static_cast<int>(anim::next_random(&rng) % 200);
        want.clear();
        anim::reach(a.view, acts, n, &want);
        r.want(a.source(), want);
        r.want(b.source(), want);
        std::thread needs([&] {  // two of the posing threads at once with the reader
            uint32_t q = 99;
            for (int k = 0; k < 400; ++k) a.need(anim::next_random(&q) % static_cast<uint32_t>(a.data.size()));
        });
        for (int k = 0; k < 400; ++k) b.need(anim::next_random(&rng) % static_cast<uint32_t>(b.data.size()));
        needs.join();
        if (rounds % 2) std::this_thread::sleep_for(std::chrono::microseconds(anim::next_random(&rng) % 9000));
        else while (!r.idle()) std::this_thread::sleep_for(std::chrono::microseconds(200));
        r.forget(&a);  // the library goes: from here on nobody may touch it
        a.gone = true;
        cut_short += !r.idle();
        wrong += a.wrong();
        r.forget(&b);
        b.gone = true;
        wrong += b.wrong();
        late += static_cast<uint64_t>(a.late + b.late);
        CHECK(!a.after && !b.after);
        ++rounds;
    }
    stop = true;
    reader.join();
    std::printf("  %d rounds, %d with a library gone while it was read, %llu animations both had read, %d wrong\n", rounds, cut_short,
                static_cast<unsigned long long>(late), wrong);
    CHECK(rounds > 10);
    CHECK(cut_short > 0);
    CHECK(wrong == 0);
}

TEST(a_file_that_cannot_be_read_leaves_the_rest_to_who_needs_it) {
    Split l;
    CHECK(l.make(library(kCommon)));
    if (!l.view.header) return;
    l.broken = true;
    std::vector<uint8_t> want(l.view.header->anims.count, 1);
    anim::ReadAhead r;
    CHECK(r.want(l.source(), want) == l.view.header->anims.count);
    while (r.step()) {}
    CHECK(r.idle());
    CHECK(l.taken == 0);
    CHECK(r.take_stats().failed == static_cast<uint32_t>(l.reads.load()));
    CHECK(l.need(5) != nullptr);
}

TEST(the_list_has_every_activity_the_infecteds_code_spells) {
    int n = 0;
    const char* const* acts = infected::activities(&n);
    std::set<std::string> spelled;
    for (const char* f : {"/game/infected.cpp", "/game/common_mind.cpp", "/app/infected_crowd.cpp"}) {
        std::ifstream in(std::string(L4D2VITA_SOURCE_DIR) + f);
        const std::string t((std::istreambuf_iterator<char>(in)), {});
        CHECK(t.size() > 1000);
        const size_t from = t.find("kActivities[] = {"), to = from == std::string::npos ? 0 : t.find("};", from);
        for (size_t at = 0; (at = t.find("\"ACT_", at)) != std::string::npos;) {
            const size_t end = t.find('"', at + 1);
            if (from == std::string::npos || at < from || at > to) spelled.insert(t.substr(at + 1, end - at - 1));
            at = end + 1;
        }
    }
    CHECK(spelled.size() > 90);
    for (std::string s : spelled) {
        s = s.substr(0, s.find('%'));  // "ACT_TERROR_CLIMB_%d_FROM_STAND"
        bool found = false;
        for (int i = 0; i < n; ++i) {
            const std::string a = acts[i];
            found = found || (a.back() == '*' ? s.compare(0, a.size() - 1, a, 0, a.size() - 1) == 0 : s == a);
        }
        if (!found) std::printf("  %s is not in infected::activities()\n", s.c_str());
        CHECK(found);
    }
}
TEST_MAIN()
