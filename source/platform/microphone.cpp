// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "microphone.h"

#include <math.h>
#include <psp2/audioin.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <string.h>

#include <mutex>

#include "log.h"

namespace plat {

int Microphone::entry(SceSize, void* arg) {
    Microphone* const m = *static_cast<Microphone**>(arg);
    m->listen();
    m->runs_.store(false);
    return sceKernelExitDeleteThread(0);
}

bool Microphone::wanted() const { return want_.load() && sceKernelGetProcessTimeLow() - asked_.load() < 500000u; }

void Microphone::listen() {
#ifdef L4D2VITA_ONLINE_TEST
    // Test programs hear a melody instead: whoever tries them out on a PC does not want the room recorded.
    int n = 0;
    float at = 0;
    while (wanted()) {
        sceKernelDelayThread(16000);
        int16_t b[kBlock];
        static const float kTune[4] = {220.f, 277.f, 330.f, 440.f};
        // Six seconds of it, two of silence: who talks takes a breath, and voice::Gate learns from that.
        const float hz = kTune[(n / 16) & 3], loud = n % 16 < 12 && n % 500 < 375 ? 9000.f : 0.f;
        for (int16_t& s : b) {
            at += hz / 16000.f;
            if (at >= 1.f) at -= 1.f;
            s = static_cast<int16_t>(loud * (sinf(6.2831853f * at) + 0.4f * sinf(18.849556f * at)) * 0.6f);
        }
        ++n;
        std::lock_guard<Mutex> l(m_);
        memcpy(ring_[written_++ % kWaiting], b, sizeof b);
    }
#else
    const int port = sceAudioInOpenPort(SCE_AUDIO_IN_PORT_TYPE_VOICE, kBlock, 16000, SCE_AUDIO_IN_PARAM_FORMAT_S16_MONO);
    if (port < 0) {
        LOGI("microphone: could not be opened (0x%08x)", static_cast<unsigned>(port));
        failed_.store(true);
        return;
    }
    LOGI("microphone: open");
    int r = 0;
    while (wanted() && r >= 0) {
        int16_t b[kBlock];
        r = sceAudioInInput(port, b);  // returns when the block is full
        if (r < 0) break;
        std::lock_guard<Mutex> l(m_);
        memcpy(ring_[written_++ % kWaiting], b, sizeof b);
    }
    sceAudioInReleasePort(port);
    if (r < 0) failed_.store(true);
    LOGI("microphone: closed%s", r < 0 ? " (it gave no more samples)" : "");
#endif
}

void Microphone::set(bool on) {
    if (!on) {
        want_.store(false);
        failed_.store(false);
        return;
    }
    asked_.store(sceKernelGetProcessTimeLow());
    if (runs_.load() || failed_.load()) {
        want_.store(true);
        return;
    }
    {
        std::lock_guard<Mutex> l(m_);
        read_ = written_;  // nothing from before
    }
    want_.store(true);
    runs_.store(true);
    // [Ours] beside the sound's thread, on cores 1 and 2 (the game has core 0 to itself): it wakes 62 times a second and copies.
    const int id = sceKernelCreateThread("microphone", entry, 0x10000100 - 10, 0x4000, 0, SCE_KERNEL_CPU_MASK_USER_1 | SCE_KERNEL_CPU_MASK_USER_2, nullptr);
    Microphone* self = this;
    if (id < 0 || sceKernelStartThread(id, sizeof self, &self) < 0) {
        if (id >= 0) sceKernelDeleteThread(id);
        runs_.store(false);
        failed_.store(true);
    }
}

int Microphone::take(int16_t (*out)[kBlock], int most) {
    std::lock_guard<Mutex> l(m_);
    if (written_ - read_ > kWaiting) read_ = written_ - kWaiting;
    int n = 0;
    for (; n < most && read_ != written_; ++n) memcpy(out[n], ring_[read_++ % kWaiting], sizeof ring_[0]);
    return n;
}

}  // namespace plat
