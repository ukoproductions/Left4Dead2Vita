// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "heap_trace.h"

#include <malloc.h>
#include <reent.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "log.h"
#include "timer.h"

// The real allocation entry points (-Wl,--wrap=<name> sends every other object's calls to
// __wrap_<name>, and __real_<name> reaches the original).
extern "C" {
void* __real_malloc(size_t n);
void* __real_calloc(size_t n, size_t size);
void* __real_realloc(void* p, size_t n);
void* __real_memalign(size_t align, size_t n);
void* __real__Znwj(size_t n);
void* __real__Znaj(size_t n);
void* __real__sbrk_r(struct _reent* r, ptrdiff_t incr);
}

namespace {

constexpr size_t kBig = 256 * 1024;  // [Ours] requests this large are listed
constexpr uint32_t kRing = 1024;

// A heap growth (grew > 0: the bytes _sbrk_r added for this request) or a big request (grew 0).
struct Rec {
    uint32_t ms, pc, size, grew;
    char tag[40];  // the file being read, if any (its path's tail)
};
Rec g_ring[kRing];
uint32_t g_head = 0;  // records written (atomic)
uint32_t g_read = 0;  // records reported (main thread)

// The request being served: the last caller seen by a wrapper. Written by any thread, so a
// growth made for another thread's request may be credited to the wrong caller (rare: the main
// thread does nearly all allocation).
volatile uint32_t g_pc = 0, g_size = 0;
// Set while operator new / new[] runs: libstdc++'s operator new calls malloc, and the inner call
// must not replace the outer caller (the code that said new).
volatile int g_in_new = 0;
const char* volatile g_tag = nullptr;
uint32_t g_grew_total = 0;  // bytes, since startup (atomic)

inline void push(uint32_t pc, uint32_t size, uint32_t grew) {
    const uint32_t i = __atomic_fetch_add(&g_head, 1u, __ATOMIC_RELAXED) % kRing;
    Rec& r = g_ring[i];
    r.ms = static_cast<uint32_t>(plat::now_us() / 1000);
    r.pc = pc;
    r.size = size;
    r.grew = grew;
    const char* t = g_tag;
    if (t) {
        const size_t n = strlen(t);
        const char* tail = n >= sizeof r.tag ? t + n - (sizeof r.tag - 1) : t;
        memcpy(r.tag, tail, strlen(tail) + 1);
    } else {
        r.tag[0] = 0;
    }
}

inline uint32_t caller(void* ra) { return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(ra)) & ~1u; }

// v0.66.6 the one who can give memory back, and what came of it (told by heap_trace_report).
size_t (*g_give)(void*, size_t) = nullptr;
void* g_giver = nullptr;
uint32_t g_short = 0, g_lost = 0, g_given = 0;  // requests that found no room; those that never got any; bytes (atomic)

// The request again after memory came back; null when none does.
template <class Try>
void* again(size_t n, Try&& ask) {
    if (!n || !g_give) return nullptr;
    __atomic_fetch_add(&g_short, 1u, __ATOMIC_RELAXED);
    for (;;) {
        const size_t got = g_give(g_giver, n);
        if (!got) break;
        __atomic_fetch_add(&g_given, static_cast<uint32_t>(got), __ATOMIC_RELAXED);
        if (void* p = ask()) return p;
    }
    __atomic_fetch_add(&g_lost, 1u, __ATOMIC_RELAXED);
    return nullptr;
}

}  // namespace

extern "C" {

void* __wrap_malloc(size_t n) {
    const uint32_t pc = caller(__builtin_return_address(0));
    if (g_in_new) {  // operator new's own call: recorded by its wrapper
        void* p = __real_malloc(n);
        return p ? p : again(n, [&] { return __real_malloc(n); });
    }
    g_pc = pc;
    g_size = n;
    void* p = __real_malloc(n);
    if (!p) p = again(n, [&] { return __real_malloc(n); });
    if (n >= kBig) push(pc, n, 0);
    return p;
}

void* __wrap_calloc(size_t n, size_t size) {
    const uint32_t pc = caller(__builtin_return_address(0));
    g_pc = pc;
    g_size = n * size;
    void* p = __real_calloc(n, size);
    if (!p) p = again(n * size, [&] { return __real_calloc(n, size); });
    if (n * size >= kBig) push(pc, n * size, 0);
    return p;
}

void* __wrap_realloc(void* old, size_t n) {
    const uint32_t pc = caller(__builtin_return_address(0));
    g_pc = pc;
    g_size = n;
    void* p = __real_realloc(old, n);
    if (!p) p = again(n, [&] { return __real_realloc(old, n); });
    if (n >= kBig) push(pc, n, 0);
    return p;
}

void* __wrap_memalign(size_t align, size_t n) {
    const uint32_t pc = caller(__builtin_return_address(0));
    g_pc = pc;
    g_size = n;
    void* p = __real_memalign(align, n);
    if (!p) p = again(n, [&] { return __real_memalign(align, n); });
    if (n >= kBig) push(pc, n, 0);
    return p;
}

void* __wrap__Znwj(size_t n) {
    const uint32_t pc = caller(__builtin_return_address(0));
    g_pc = pc;
    g_size = n;
    ++g_in_new;
    void* p = __real__Znwj(n);
    --g_in_new;
    if (n >= kBig) push(pc, n, 0);
    return p;
}

void* __wrap__Znaj(size_t n) {
    const uint32_t pc = caller(__builtin_return_address(0));
    g_pc = pc;
    g_size = n;
    ++g_in_new;
    void* p = __real__Znaj(n);
    --g_in_new;
    if (n >= kBig) push(pc, n, 0);
    return p;
}

// newlib's malloc grows the heap here (and trims it with a negative increment).
void* __wrap__sbrk_r(struct _reent* r, ptrdiff_t incr) {
    void* p = __real__sbrk_r(r, incr);
    if (incr > 0 && p != reinterpret_cast<void*>(-1)) {
        __atomic_fetch_add(&g_grew_total, static_cast<uint32_t>(incr), __ATOMIC_RELAXED);
        push(g_pc, g_size, static_cast<uint32_t>(incr));
    }
    return p;
}

}  // extern "C"

namespace plat {

void heap_trace_tag(const char* tag) { g_tag = tag; }

void heap_reclaim(size_t (*give)(void* who, size_t need), void* who) {
    g_giver = who;
    g_give = give;
}

void heap_trace_init() {
    LOGI("heap trace: heap_trace_init at 0x%08X (caller addresses are relative to this; nm gives its link address)",
         static_cast<unsigned>(reinterpret_cast<uintptr_t>(&heap_trace_init)));
}

void heap_mark(const char* step) {
    static uint32_t last = 0;
    const struct mallinfo mi = mallinfo();
    const uint32_t use = static_cast<uint32_t>(mi.uordblks);
    LOGI("heap: %+d KB for %s (in use %u KB, grown to %u KB, largest free chunk at the top %u KB)",
         static_cast<int>(use / 1024) - static_cast<int>(last / 1024), step, use / 1024, static_cast<unsigned>(mi.arena / 1024),
         static_cast<unsigned>(mi.keepcost / 1024));
    last = use;
}

size_t heap_room() {
    constexpr size_t kBlock = 0x8000000;  // VitaSDK's default _newlib_heap_size_user
    const size_t use = static_cast<size_t>(mallinfo().uordblks);
    return use < kBlock ? kBlock - use : 0;
}

void heap_trace_report() {
    static uint32_t last_arena = 0;
    const struct mallinfo mi = mallinfo();
    const uint32_t head = __atomic_load_n(&g_head, __ATOMIC_ACQUIRE);
    uint32_t from = g_read, dropped = 0;
    if (head - from > kRing) {
        dropped = head - from - kRing;
        from = head - kRing;
    }
    // Growth by caller (and file), and the biggest requests.
    struct Agg {
        uint32_t pc, grew, times, largest;
        char tag[40];
    };
    Agg grew[12];
    int ng = 0;
    Agg big[8];
    int nb = 0;
    uint32_t grew_sum = 0, steps = 0, bigs = 0;
    for (uint32_t k = from; k != head; ++k) {
        const Rec& r = g_ring[k % kRing];
        if (r.grew) {
            grew_sum += r.grew;
            ++steps;
            int j = 0;
            while (j < ng && !(grew[j].pc == r.pc && strcmp(grew[j].tag, r.tag) == 0)) ++j;
            if (j == ng) {
                if (ng == 12) continue;
                grew[ng] = Agg{r.pc, 0, 0, 0, {}};
                memcpy(grew[ng].tag, r.tag, sizeof r.tag);
                ++ng;
            }
            grew[j].grew += r.grew;
            ++grew[j].times;
            if (r.size > grew[j].largest) grew[j].largest = r.size;
        } else {
            ++bigs;
            int j = 0;
            while (j < nb && !(big[j].pc == r.pc && strcmp(big[j].tag, r.tag) == 0)) ++j;
            if (j == nb) {
                if (nb == 8) continue;
                big[nb] = Agg{r.pc, 0, 0, 0, {}};
                memcpy(big[nb].tag, r.tag, sizeof r.tag);
                ++nb;
            }
            ++big[j].times;
            big[j].grew += r.size;
            if (r.size > big[j].largest) big[j].largest = r.size;
        }
    }
    g_read = head;
    const uint32_t arena = static_cast<uint32_t>(mi.arena);
    LOGI("heap: in use %u KB, grown to %u KB (+%d KB this window in %u steps, %u KB in all), %u free chunks, %u requests of 256 KB+%s",
         static_cast<unsigned>(mi.uordblks / 1024), arena / 1024, static_cast<int>(arena / 1024) - static_cast<int>(last_arena / 1024),
         steps, __atomic_load_n(&g_grew_total, __ATOMIC_RELAXED) / 1024, static_cast<unsigned>(mi.ordblks), bigs,
         dropped ? " (some records dropped)" : "");
    last_arena = arena;
    static uint32_t last_short = 0;  // v0.66.6
    if (const uint32_t n = __atomic_load_n(&g_short, __ATOMIC_RELAXED); n != last_short) {
        LOGI("heap: FULL for %u requests so far; %u KB of sounds given back for them, %u got no memory", n,
             __atomic_load_n(&g_given, __ATOMIC_RELAXED) / 1024, __atomic_load_n(&g_lost, __ATOMIC_RELAXED));
        last_short = n;
    }
    for (int j = 0; j < ng; ++j)
        LOGI("heap grew %u KB for 0x%08X%s%s (%u times, largest request %u KB)", grew[j].grew / 1024, grew[j].pc,
             grew[j].tag[0] ? " reading " : "", grew[j].tag, grew[j].times, grew[j].largest / 1024);
    for (int j = 0; j < nb; ++j)
        LOGI("heap big requests: %u x up to %u KB (%u KB) from 0x%08X%s%s", big[j].times, big[j].largest / 1024, big[j].grew / 1024,
             big[j].pc, big[j].tag[0] ? " reading " : "", big[j].tag);
}

}  // namespace plat
