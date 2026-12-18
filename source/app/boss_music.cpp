// v0.62.8: see boss_music.h.
#include "boss_music.h"

#include <string.h>

#include "../platform/log.h"
#include "vsnd_format.h"

namespace demo {

float BossMusic::rage_volume(float distance) {
    float t = (distance - 360.f) / (1800.f - 360.f);
    t = t < 0.f ? 0.f : t > 1.f ? 1.f : t;
    return 1.f - 0.99f * t;
}

const char* BossMusic::warning(float patience) {
    return patience <= 0.25f ? "Event.WanderingAngryWitch4"
         : patience <= 0.5f  ? "Event.WanderingAngryWitch3"
         : patience <= 0.75f ? "Event.WanderingAngryWitch2"
                             : "Event.WanderingAngryWitch";
}

// The witch track holds one sound at a time ([Data] "MusicTrack" "witch").
void BossMusic::play(snd::Sounds& s, const char* name, bool again, float volume, float fade) {
    if (track_ && name && strcmp(track_, name) == 0) {
        if (voice_ && s.playing(voice_)) {
            s.set_volume(voice_, volume);
            return;
        }
        if (!again) return;
    } else if (voice_) {
        s.stop(voice_, fade);
        voice_ = 0;
    }
    if (!name) {
        track_ = nullptr;
        return;
    }
    if (!track_ || strcmp(track_, name) != 0) LOGI("music: %s", name);
    track_ = name;
    snd::PlayParams p;
    p.entity = -3;  // [Ours] the track's owner
    p.channel = vsnd::CHAN_STATIC;
    p.volume = volume;
    voice_ = s.play(name, p);
}

void BossMusic::update(float dt, snd::Sounds& s, const Witch* w, int n, int tanks, bool finale, bool day, bool bride) {
    bool attack = false, burn = false;
    float nearest = 1e9f, patience = 2.f;
    for (int i = 0; i < n; ++i) {
        if (w[i].attacking) {
            attack = true;
            burn = burn || w[i].burning;
        }
        if (w[i].distance < nearest) nearest = w[i].distance;
        if (!w[i].attacking && w[i].patience >= 0.f && w[i].patience < patience) patience = w[i].patience;
    }
    // [Bin] a burning attacker, then an attacker, then (by night) any Witch at all; ending an
    // attack's track fades 2 s, the theme's 1 s.
    const float fade = attacking_ || burning_ ? 2.f : 1.f;
    if (burn) play(s, "Event.WitchBurning", false, 1.f, fade);
    else if (attack) play(s, "Event.WitchAttack", false, 1.f, fade);
    else if (n > 0 && !day) play(s, bride ? "Event.WitchRageBride" : "Event.WitchRage", true, rage_volume(nearest), fade);
    else play(s, nullptr, false, 0.f, fade);
    attacking_ = attack;
    burning_ = burn;
    // [Bin] by day: the choir for the Witch closest to losing patience, every 2.5 s.
    if (day && !attack && patience <= 1.f) {
        if ((choir_in_ -= dt) <= 0.f) {
            choir_in_ = 2.5f;
            if (choir_) s.stop(choir_, 0.1f);
            snd::PlayParams p;
            p.entity = -4;
            p.channel = vsnd::CHAN_STATIC;
            choir_ = s.play(warning(patience), p);
        }
    } else {
        if (choir_) s.stop(choir_, 1.f);
        choir_ = 0;
        choir_in_ = 0;
    }
    // The Tank's: from the first one's arrival ([Ours] its appearance stands for the game's
    // approach) to the last one's death.
    if (tanks > tanks_ && !finale) {
        s.music("Event.Tank");
        tank_track_ = true;
        LOGI("music: Event.Tank");
    } else if (tanks == 0 && tanks_ > 0 && tank_track_) {
        s.music("");
        tank_track_ = false;
    }
    tanks_ = tanks;
}

void BossMusic::reset(snd::Sounds& s) {
    if (voice_) s.stop(voice_);
    if (choir_) s.stop(choir_);
    *this = BossMusic();
}

}  // namespace demo
