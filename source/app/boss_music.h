// v0.62.8 the Tank's and the Witch's music, as each player hears it ([Bin] server.dll's Music
// update 0x102b1ac0 and Music::OnBossApproaching 0x102ac000; [Data] game_sounds_music*.txt).
#pragma once

#include "../game/sound.h"

namespace demo {

class BossMusic {
public:
    struct Witch {
        bool attacking = false, burning = false;
        float distance = 1e9f;  // walking distance to the listener; huge: out of reach
        float patience = -1.f;  // a wandering Witch someone stands too close to: 1 .. 0 left, else -1
    };
    // Once a frame. `finale`: a finale's stages choose their own Tank music. `day`: Witches wander.
    void update(float dt, snd::Sounds& s, const Witch* w, int n, int tanks, bool finale, bool day, bool bride);
    void reset(snd::Sounds& s);

    // [Bin] the Witch theme's volume at `distance`: 1 at music_dynamic_witch_near_min 360, 0.01
    // at music_dynamic_witch_near_max 1800 and beyond.
    static float rage_volume(float distance);
    // [Bin] the wandering Witch's warning for what is left of her patience.
    static const char* warning(float patience);

private:
    void play(snd::Sounds& s, const char* name, bool again, float volume, float fade);
    int voice_ = 0;             // the "witch" track
    const char* track_ = nullptr;
    int choir_ = 0;             // the "witchChoir" track
    float choir_in_ = 0;
    bool attacking_ = false, burning_ = false, tank_track_ = false;
    int tanks_ = 0;
};

}  // namespace demo
