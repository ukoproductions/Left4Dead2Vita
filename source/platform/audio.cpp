// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "audio.h"

#include <psp2/audioout.h>
#include <psp2/kernel/threadmgr.h>

#include "../game/sound.h"

namespace plat {

namespace {
constexpr int kGrain = 512;  // frames per output (about 10.7 ms at 48 kHz) [Ours]
}

int Audio::out_entry(SceSize, void* argp) {
    Audio* a = *static_cast<Audio**>(argp);
    static int16_t buf[2][kGrain * 2];
    int k = 0;
    while (!a->stop_) {
        a->sounds_->mix(buf[k], kGrain);
        sceAudioOutOutput(a->port_, buf[k]);  // blocks until the port takes it
        k ^= 1;
    }
    return sceKernelExitDeleteThread(0);
}

int Audio::load_entry(SceSize, void* argp) {
    Audio* a = *static_cast<Audio**>(argp);
    while (!a->stop_)
        if (!a->sounds_->service()) sceKernelDelayThread(5000);
    return sceKernelExitDeleteThread(0);
}

bool Audio::init(snd::Sounds* sounds) {
    sounds_ = sounds;
    port_ = sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_BGM, kGrain, snd::kRate, SCE_AUDIO_OUT_MODE_STEREO);
    if (port_ < 0) return false;
    int vol[2] = {SCE_AUDIO_VOLUME_0DB, SCE_AUDIO_VOLUME_0DB};
    sceAudioOutSetVolume(port_, static_cast<SceAudioOutChannelFlag>(SCE_AUDIO_VOLUME_FLAG_L_CH | SCE_AUDIO_VOLUME_FLAG_R_CH), vol);
    // The mixer above the game thread so output never starves; the loader at the default
    // priority (it mostly waits on the card). [Ours] v0.62.6 on cores 1 and 2 only: on any core
    // they were found on core 0 at times (the 5-second thread report), where the mixer, above
    // the game thread, took its time outright and the loader shared it. The game thread has
    // core 0 to itself (jobs.cpp).
    const int cores = SCE_KERNEL_CPU_MASK_USER_1 | SCE_KERNEL_CPU_MASK_USER_2;
    out_ = sceKernelCreateThread("audio_out", out_entry, 0x10000100 - 20, 0x4000, 0, cores, nullptr);
    load_ = sceKernelCreateThread("audio_load", load_entry, 0x10000100, 0x8000, 0, cores, nullptr);
    if (out_ < 0 || load_ < 0) {
        shutdown();
        return false;
    }
    Audio* self = this;
    sceKernelStartThread(out_, sizeof self, &self);
    sceKernelStartThread(load_, sizeof self, &self);
    return true;
}

void Audio::shutdown() {
    stop_ = true;
    if (out_ >= 0) sceKernelWaitThreadEnd(out_, nullptr, nullptr);
    if (load_ >= 0) sceKernelWaitThreadEnd(load_, nullptr, nullptr);
    out_ = load_ = -1;
    if (port_ >= 0) sceAudioOutReleasePort(port_);
    port_ = -1;
}

}  // namespace plat
