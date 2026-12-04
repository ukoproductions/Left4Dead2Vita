#include "weapon.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "kv_text.h"

namespace weapon {

bool parse_script(const char* text, size_t size, Script* out) {
    std::vector<kvt::Node> root;
    kvt::KvLexer lx(text, text + size);
    kvt::parse_block(lx, root, 0);
    const kvt::Node* wd = nullptr;
    for (const kvt::Node& n : root)
        if (n.block && strcasecmp(n.key.c_str(), "WeaponData") == 0) wd = &n;
    if (!wd) return false;
    for (const kvt::Node& k : wd->kids) {
        if (k.block) continue;
        const char* key = k.key.c_str();
        const float f = static_cast<float>(atof(k.value.c_str()));
        if (!strcasecmp(key, "Damage")) out->damage = f;
        else if (!strcasecmp(key, "Range")) out->range = f;
        else if (!strcasecmp(key, "RangeModifier")) out->range_modifier = f;
        else if (!strcasecmp(key, "Bullets")) out->bullets = atoi(k.value.c_str());
        else if (!strcasecmp(key, "GainRange")) out->gain_range = f;
        else if (!strcasecmp(key, "PenetrationNumLayers")) out->penetration_layers = atoi(k.value.c_str());
        else if (!strcasecmp(key, "PenetrationPower")) out->penetration_power = f;
        else if (!strcasecmp(key, "PenetrationMaxDistance")) out->penetration_max_distance = f;
        else if (!strcasecmp(key, "CharacterPenetrationMaxDistance")) out->character_penetration_max_distance = f;
        else if (!strcasecmp(key, "CycleTime")) out->cycle_time = f;
        else if (!strcasecmp(key, "clip_size")) out->clip_size = atoi(k.value.c_str());
        else if (!strcasecmp(key, "DeployDuration")) out->deploy = f;
        else if (!strcasecmp(key, "VerticalPunch")) out->vertical_punch = f;
        else if (!strcasecmp(key, "SpreadPerShot")) out->spread_per_shot = f;
        else if (!strcasecmp(key, "MaxSpread")) out->max_spread = f;
        else if (!strcasecmp(key, "SpreadDecay")) out->spread_decay = f;
        else if (!strcasecmp(key, "MinDuckingSpread")) out->min_ducking = f;
        else if (!strcasecmp(key, "MinStandingSpread")) out->min_standing = f;
        else if (!strcasecmp(key, "MinInAirSpread")) out->min_in_air = f;
        else if (!strcasecmp(key, "MaxMovementSpread")) out->max_movement = f;
        else if (!strcasecmp(key, "MaxPlayerSpeed")) out->max_player_speed = f;
        else if (!strcasecmp(key, "WeaponType")) out->semi_auto = strcasecmp(k.value.c_str(), "pistol") == 0;
        else if (!strcasecmp(key, "viewmodel")) snprintf(out->viewmodel, sizeof out->viewmodel, "%s", k.value.c_str());
        else if (!strcasecmp(key, "MuzzleFlashEffect_1stPerson"))
            snprintf(out->muzzle_flash_fp, sizeof out->muzzle_flash_fp, "%s", k.value.c_str());
    }
    return true;
}

const char* anim_activity(Anim a) {
    switch (a) {
        case Anim::Deploy: return "ACT_VM_DEPLOY";
        case Anim::Idle: return "ACT_VM_IDLE";
        case Anim::Fire: return "ACT_VM_PRIMARYATTACK";
        case Anim::FireLast: return "ACT_VM_DRYFIRE";  // [Data] v_pistolA: fire_last_layer's activity
        case Anim::Reload: return "ACT_VM_RELOAD";
        case Anim::ReloadEmpty: return "ACT_VM_RELOAD_EMPTY";
        case Anim::Shove: return "ACT_VM_MELEE";
        case Anim::None: break;
    }
    return "";
}

bool reloading(const State& s) { return s.reload_done >= 0; }

void deploy(State* s, const Script& w, Events* ev) {
    *ev = Events();
    s->clip = w.clip_size;
    s->reload_done = -1;
    s->next_attack = s->now + w.deploy;
    s->next_shove = s->now + w.deploy;
    s->spread = w.min_standing;
    ev->anim = Anim::Deploy;
}

// [Bin] server.dll's damage-at-distance routine (0x103c4800), in our words.
float damage_at(const Script& w, float distance) {
    if (distance <= 0) return w.damage;
    float f = powf(w.range_modifier, distance * 0.002f);
    if (w.gain_range > 0 && distance > w.gain_range) {
        if (distance > w.range) return 0.f;
        f *= powf(1.f - (distance - w.gain_range) / (w.range - w.gain_range), 0.8f);
    }
    return w.damage * f;
}

void update(State* s, const Script& w, const ShoveTuning& st, const Input& in, float dt, Events* ev) {
    *ev = Events();
    s->now += dt;
    // Spread rests at the minimum for the stance, plus movement up to MaxMovementSpread at full
    // speed [Ours: linear in speed], and decays towards it.
    float rest = in.in_air ? w.min_in_air : in.ducking ? w.min_ducking : w.min_standing;
    const float sp = w.max_player_speed > 0 ? in.speed / w.max_player_speed : 0.f;
    rest += w.max_movement * (sp > 1 ? 1 : sp);
    if (s->spread > rest) {
        s->spread -= w.spread_decay * dt;
        if (s->spread < rest) s->spread = rest;
    } else {
        s->spread = rest;
    }

    // Reload finishing.
    if (reloading(*s) && s->now >= s->reload_done) {
        s->clip = w.clip_size;
        s->reload_done = -1;
        ev->anim = Anim::Idle;
    }

    // Shove (allowed during a reload, which carries on [Ours]).
    const bool shove_press = in.shove && !s->shove_was_down;
    s->shove_was_down = in.shove;
    if (shove_press && s->now >= s->next_shove) {
        s->next_shove = s->now + st.interval;
        if (s->next_attack < s->now + st.duration) s->next_attack = s->now + st.duration;
        ev->shove = true;
        if (!reloading(*s)) ev->anim = Anim::Shove;
    }

    // Fire.
    const bool press = in.fire && !s->fire_was_down;
    s->fire_was_down = in.fire;
    const bool want = w.semi_auto ? press : in.fire;
    if (want && !reloading(*s) && s->now >= s->next_attack && s->clip > 0) {
        --s->clip;
        s->next_attack = s->now + w.cycle_time;
        ev->shots = w.bullets;
        ev->spread = s->spread;
        ev->punch = w.vertical_punch;
        ev->anim = s->clip == 0 ? Anim::FireLast : Anim::Fire;
        s->spread += w.spread_per_shot;
        if (s->spread > w.max_spread) s->spread = w.max_spread;
    }

    // Reload: on request with a part-used clip, or by itself once the clip is empty and the last
    // shot's cycle is over [Ours: the game reloads an empty gun automatically].
    const bool want_reload = (in.reload && s->clip < w.clip_size) || (s->clip == 0 && s->now >= s->next_attack);
    if (want_reload && !reloading(*s) && s->now >= s->next_attack) {
        const bool empty = s->clip == 0;
        s->reload_done = s->now + (empty ? s->reload_empty_time : s->reload_time);
        ev->anim = empty ? Anim::ReloadEmpty : Anim::Reload;
    }
}

}  // namespace weapon
