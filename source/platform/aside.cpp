// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "aside.h"

#include <string.h>

#include <utility>

#include "file.h"
#include "heap_trace.h"
#include "log.h"
#ifdef __vita__
#include "timer.h"
#endif

namespace plat {

void Aside::post(std::function<void()> what) {
    if (!start()) {
        what();
        return;
    }
    {
        std::lock_guard<Mutex> l(mu_);
        queue_.push_back(std::move(what));
    }
#ifdef __vita__
    sceKernelSignalSema(wake_, 1);
#else
    thread_.wake();
#endif
}

bool Aside::step() {
    std::function<void()> what;
    {
        std::lock_guard<Mutex> l(mu_);
        busy_ = !queue_.empty();
        if (!busy_) return false;
        what = std::move(queue_.front());
        queue_.pop_front();
    }
    what();
    return true;
}

bool Aside::idle() {
    std::lock_guard<Mutex> l(mu_);
    return queue_.empty() && !busy_;
}

void Aside::drain() {
    while (!idle()) nap(500);
}

#ifdef __vita__

int Aside::entry(SceSize, void* self) {
    Aside* a = *static_cast<Aside**>(self);
    for (;;)
        if (!a->step()) sceKernelWaitSema(a->wake_, 1, nullptr);
    return 0;
}

bool Aside::start() {
    if (tried_) return wake_ >= 0;
    tried_ = true;
    const SceUID wake = sceKernelCreateSema(name_, 0, 0, 0x7FFFFFFF, nullptr);
    if (wake < 0) return false;
    // As the thread that reads animations ahead: below the sound's and the job workers', it mostly waits for the card.
    const SceUID t = sceKernelCreateThread(name_, entry, 0x10000100 + 10, 0x10000, 0, SCE_KERNEL_CPU_MASK_USER_1 | SCE_KERNEL_CPU_MASK_USER_2, nullptr);
    if (t < 0) {
        sceKernelDeleteSema(wake);
        LOGI("%s: no thread for it (0x%08X)", name_, static_cast<unsigned>(t));
        return false;
    }
    wake_ = wake;
    Aside* self = this;
    sceKernelStartThread(t, sizeof self, &self);
    return true;
}

Aside::~Aside() { drain(); }  // (they live as long as the program)

#else

bool Aside::start() {
    if (!tried_) thread_.start([this] { while (step()) {} });
    return tried_ = true;
}

Aside::~Aside() { thread_.end(); }

#endif

namespace {
Aside& writer() {
    static Aside* const w = new Aside("file_writer");
    return *w;
}
}  // namespace

void write_file_later(const char* path, std::string data) {
    writer().post([p = std::string(path), d = std::move(data)] {
        if (!write_file(p.c_str(), d.data(), d.size())) LOGI("file: could not write %s", p.c_str());
    });
}

void files_written() { writer().drain(); }

#ifndef __vita__
static uint64_t now_us() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}
#endif

namespace {
struct AheadFile {
    std::string path;
    FileData data;
    enum State { Free, Queued, Reading, Done } state = Free;
    bool ok = false;
    uint32_t serial = 0;   // each asking is another
    uint64_t asked = 0;    // us, the last time
};
AheadFile g_ahead[kMostAhead];
Mutex g_ahead_mu;
uint32_t g_ahead_serial = 0;

Aside& reader() {
    static Aside* const r = new Aside("file_ahead");
    return *r;
}

AheadFile* find_ahead(const char* path) {
    for (AheadFile& f : g_ahead)
        if (f.state != AheadFile::Free && f.path == path) return &f;
    return nullptr;
}

// (locked) One that is being read stays until that is over.
bool let_go(AheadFile* f) {
    if (f->state == AheadFile::Reading) return false;
    f->data.release();
    f->data = FileData();
    f->state = AheadFile::Free;
    f->ok = false;
    return true;
}
}  // namespace

Ahead file_ahead(const char* path) {
    std::lock_guard<Mutex> l(g_ahead_mu);
    const AheadFile* f = find_ahead(path);
    return !f ? Ahead::None : f->state != AheadFile::Done ? Ahead::Coming : f->ok ? Ahead::There : Ahead::Missing;
}

bool ask_file_ahead(const char* path) {
    const uint64_t now = now_us();
    AheadFile* to = nullptr;
    {
        std::lock_guard<Mutex> l(g_ahead_mu);
        for (AheadFile& f : g_ahead) {
            if (f.state != AheadFile::Free && f.path == path) {
                f.asked = now;
                return false;
            }
            if (f.state != AheadFile::Free && now - f.asked > 20000000u) let_go(&f);
            if (f.state == AheadFile::Free && !to) to = &f;
        }
    }
    static uint64_t short_at = 0;  // (to ask the heap costs something: not every time while it is short)
    if (!to || (short_at && now - short_at < 5000000u)) return false;
    short_at = heap_room() < kSpareAhead ? now : 0;
    if (short_at) return false;
    uint32_t serial;
    {
        std::lock_guard<Mutex> l(g_ahead_mu);
        to->path = path;
        to->state = AheadFile::Queued;
        to->ok = false;
        to->asked = now;
        serial = to->serial = ++g_ahead_serial;
    }
    reader().post([to, serial] {
        std::string p;
        {
            std::lock_guard<Mutex> l(g_ahead_mu);
            if (to->state != AheadFile::Queued || to->serial != serial) return;  // taken or forgotten meanwhile
            to->state = AheadFile::Reading;
            p = to->path;
        }
        FileData d;
        const bool ok = read_file(p.c_str(), &d);
        std::lock_guard<Mutex> l(g_ahead_mu);
        to->data = d;
        to->ok = ok;
        to->state = AheadFile::Done;
    });
    return true;
}

bool take_file(const char* path, FileData* out, int* err_code) {
    for (;;) {
        {
            std::lock_guard<Mutex> l(g_ahead_mu);
            AheadFile* f = find_ahead(path);
            if (!f) break;
            if (f->state != AheadFile::Reading) {
                const bool there = f->state == AheadFile::Done && f->ok;
                if (there) {
                    *out = f->data;
                    f->data = FileData();
                }
                let_go(f);
                if (there) return true;
                break;
            }
        }
        nap(300);  // it is on its way: sooner here than when read again
    }
    return read_file(path, out, err_code);
}

void forget_files_ahead() {
    reader().drain();
    std::lock_guard<Mutex> l(g_ahead_mu);
    for (AheadFile& f : g_ahead) let_go(&f);
}

}  // namespace plat
