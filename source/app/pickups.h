// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.44: weapons and items lying in the world, and picking them up.
//
// [Data] the map's spawns: weapon_<name>_spawn, weapon_spawn ("weapon_selection"),
// weapon_item_spawn ("itemN" = weapon ID N, [Bin] table in game/items.h), weapon_melee_spawn
// ("melee_weapon", "any"), weapon_ammo_spawn (its own "model"), weapon_scavenge_item_spawn
// (gas cans), each with "count" (how many can be taken; default 1). prop_physics entities whose
// model is a carried prop's world model (the cola, gas cans, propane, oxygen, fireworks, the
// gnome) are carryables: the entity itself is drawn baked; taking it removes the entity.
// [Bin] player_use_radius 96 and z_use_tolerance 0.82: what can be reached and aimed at.
// v0.62.8 which spawns a round uses and what each holds: game/item_placement.h.
//
// World models come from <data>/pickups/<stem>.vchr (chrconv --weapons world), drawn in their
// bind pose.
#pragma once

#include <stdint.h>
#include <string.h>

#include <vector>

#include "../anim/pose.h"
#include "../game/collision.h"
#include "../game/entities.h"
#include "../game/handover.h"
#include "../game/item_placement.h"
#include "../game/items.h"
#include "../game/mutation.h"
#include "../game/navmesh.h"
#include "../game/tossed.h"
#include "../game/use_search.h"
#include "../render/character_renderer.h"
#include "../render/mat4.h"

class Pickups {
public:
    // v1.1.0 as ViewModel::foresee: what this one looks like lying there (who swaps a weapon drops the old one).
    bool foresee(const items::Kind* k, const char* data_dir, render::TexFilter filter);
    static constexpr int kMaxModels = 64;

    bool init();  // the skinning program
    // v1.0.6 what a round knows before its things lie there: what the mode's script says of them, and which of the map's
    // own entities were in the world before the scripts ran (what those make later comes by add_runtime). The same on
    // every Vita playing together.
    struct Round {
        mutation::Things words;
        std::vector<uint8_t> lived;
    };
    void set_round(const Round* r) { round_ = r; }  // before setup(); it has to stay
    void set_versus(bool on) { versus_ = on; }      // v1.1.0 before setup(): a mode made from Versus
    // A new round: the map's spawns, each with its item chosen (`seed`).
    // v0.44: `nav` gives the walkable area the director's item densities apply to.
    // v0.62.8: `world` is what they come to rest on; `map_melee` the mission's "meleeweapons".
    void setup(ent::System& ents, const items::Catalog& cat, const navm::NavMesh* nav, const coll::World& world, const std::string& map_melee,
               const char* data_dir, render::TexFilter filter, uint32_t seed, void (*log)(const char*, ...));
    static constexpr int kLaserBox = 3;  // box_type of a laser sight box (upgrade_laser_sight): never used up
    void clear();
    // v0.56.1: a weapon spawn the game's scripts made at run time (ent::System::spawn):
    // weapon_scavenge_item_spawn (a gas can), weapon_<x>_spawn or a weapon placed as itself.
    void add_runtime(ent::System& ents, const items::Catalog& cat, int e, const char* data_dir, render::TexFilter filter);
    // v0.66.0 [Bin] CPropHealthCabinet (server.dll 0x102c1870), once a round after setup(): the
    // "HealthCount" (1 to 4) shelves of cabinet `e` that hold something, picked at random from its
    // four ("item1".."item4": their places `pos`, their angles `ang`, `ok` a bit for each it has).
    // First aid kits (`kits`: in or by a saferoom, or in a finale) or pain pills. Nobody sees or
    // reaches them until it is open.
    void fill_cabinet(ent::System& ents, const items::Catalog& cat, int e, bool kits, const float pos[4][3], const float ang[4][3], unsigned ok,
                      uint32_t seed, const char* data_dir, render::TexFilter filter);
    // v0.66.0 what lies about and can be taken, for the search USE and the outlines share (use_search.h).
    // Only what may come within `within` units of `about`.
    void list_usable(const ent::System& ents, std::vector<use::Thing>* out, const float about[3], float within) const;
    const items::Kind* kind(int i) const { return i >= 0 && static_cast<size_t>(i) < items_.size() ? items_[static_cast<size_t>(i)].kind : nullptr; }
    bool is_ammo(int i) const { return i >= 0 && static_cast<size_t>(i) < items_.size() && items_[static_cast<size_t>(i)].ammo; }
    // Takes item i into the inventory (an ammo pile refills). What the survivor had in that slot
    // is put down where item i was. Returns false if nothing changed.
    bool take(int i, items::Inventory& inv, ent::System& ents, const char* data_dir, render::TexFilter filter);
    // v1.0.6 the box of the model a thing lies about with, at no angles; false: not converted.
    bool model_box(const items::Kind* k, const char* data_dir, render::TexFilter filter, float mins[3], float maxs[3]) {
        const float level[3] = {0, 0, 0};
        return extent(model_index(k->world, data_dir, filter), level, mins, maxs);
    }
    // Puts `h` down at `pos` (feet), facing `yaw` (a dropped carried prop, a swapped weapon).
    void drop(const items::Held& h, const float pos[3], float yaw, const char* data_dir, render::TexFilter filter);
    void draw(const rmath::Mat4& vp, const float fog[3], const float fog_color[3], ent::System& ents, const float eye[3],
              render::CharacterDrawStats* stats);
    // v0.54.3: the camera's PVS test for draw() (the world renderer's box_in_pvs): an item whose
    // bounds touch no leaf the camera can see is not drawn, like one outside the frustum. Null = none.
    void set_visibility(bool (*in_pvs)(void* ctx, const float mn[3], const float mx[3]), void* ctx) {
        in_pvs_ = in_pvs;
        pvs_ctx_ = ctx;
    }
    // v0.54.3: items in draw range last frame, and how many of them were drawn.
    int last_in_range() const { return last_in_range_; }
    int last_drawn() const { return last_drawn_; }
    int count() const { return static_cast<int>(items_.size()); }
    float density(place::Pool p) const { return params_.density[p]; }  // v1.0.6 this round's
    // v1.0.6 what lies in a saferoom goes along into the next chapter (game/handover.h).
    struct Left {
        const items::Kind* kind = nullptr;  // null: a pile of ammunition
        int pile = 0;                       // ... which of its models
        bool put_down = false;              // somebody had it (`held`); else it is a spawn
        bool in_hand = false;               // ... to the last moment: it falls from there
        items::Held held;
        int count = 1, flags = 0;
        float pos[3] = {0, 0, 0}, ang[3] = {0, 0, 0};
    };
    // What there is in the box.
    void leftovers(ent::System& ents, const handover::Box& in, std::vector<Left>* out) const;
    // The map's own weapon spawns in the box go; how many.
    int make_room(ent::System& ents, const handover::Box& in);
    void bring(const Left& l, const char* data_dir, render::TexFilter filter);
    // The nearest thing there is to take that nobody put down and is no ammunition. False: none.
    bool nearest_spawn(const ent::System& ents, const float from[3], float out[3]) const;
    // v1.0.6 [Bin] 0x10280860 (game/pill_change.h): a thing that lies there is one of another kind from now on.
    void turn(int i, const items::Kind* k, const char* data_dir, render::TexFilter filter);
    // Is it still there, in a cabinet that is shut too?
    bool lies(int i, const ent::System& ents) const;
    // v0.66.0 The one item outlined for being looked at (-1 none), and in which colour. [Bin] Nothing else
    // is, but for the gas cans of a weapon_scavenge_item_spawn, which glow by themselves (docs/SPEC_use.md).
    void look_at(int i, const float rgb[3]) {
        looked_ = i;
        if (i >= 0) memcpy(looked_rgb_, rgb, sizeof looked_rgb_);
    }

    // v0.44: thrown things. `live`: a lit molotov, a pipe bomb with its fuse burning or a broken
    // bile jar to be (not takeable while it flies); otherwise a carried prop or a weapon that
    // lands and can be taken again. Returns the item's index.
    // v0.66.0 the survivor something thrown or shot belongs to: -1 the player, 0.. a teammate.
    static constexpr int kNobody = -3;
    void set_owner(int i, int by) { if (i >= 0 && static_cast<size_t>(i) < items_.size()) items_[static_cast<size_t>(i)].by = by; }
    int owner(int i) const { return i >= 0 && static_cast<size_t>(i) < items_.size() ? items_[static_cast<size_t>(i)].by : kNobody; }
    int throw_item(const items::Held& h, const float from[3], const float vel[3], bool live, const char* data_dir,
                   render::TexFilter filter);
    struct Event {
        enum Type { Burst, Explode, Beep, Bounce } type;
        const items::Kind* kind;
        float pos[3];
        int upgrade = 0;  // v0.62.8 a launcher's grenade: the rounds it was fired with
        int by = kNobody;  // v0.66.0 whose it is
        float normal[3] = {0, 0, 1}, push[3] = {0, 0, 0};  // v0.66.2 a Burst: what it struck, and how it came
    };
    // Moves what flies (gravity, bounces), burns pipe bomb fuses. Events: a live molotov or bile
    // jar hitting something (Burst), a pipe bomb's blast (Explode), its beeps, bounces.
    void update(float dt, const coll::World& world, ent::System& ents, std::vector<Event>* events);
    // v0.62.8 the nearest body (infected, survivor, breakable) along a..b: its fraction, or > 1.
    // A grenade launcher's shot bursts on them ([Bin] its Touch).
    float (*body_hit)(void* ctx, const float a[3], const float b[3]) = nullptr;
    void* body_ctx = nullptr;
    // v1.1.0 what item i is while it flies or lies there live (a molotov, a pipe bomb), null else; and a place on it, by the
    // name of its attachment. False: it has none, or has not been drawn.
    const items::Kind* live_kind(int i) const { return i >= 0 && static_cast<size_t>(i) < items_.size() && items_[static_cast<size_t>(i)].live && !items_[static_cast<size_t>(i)].gone ? items_[static_cast<size_t>(i)].kind : nullptr; }
    bool attachment(int i, const char* name, float pos[3], float axis[3][3]) const;
    // A live pipe bomb's position (the first), for the infected's lure. False if none.
    bool live_pipe_bomb(float pos[3]) const;
    // The first explosive prop lying along a..b (a gas can, propane or oxygen tank, fireworks
    // crate: [Obs] a bullet sets them off), its fraction along the line in *frac. -1 if none.
    int trace_explosive(ent::System& ents, const float a[3], const float b[3], float* frac) const;
    // v0.65.0 [Data] propdata.txt: a gas can, a propane or oxygen tank, a box of fireworks has 20
    // health; bullets, blasts and fire take from it, blows nothing. True when item i goes off now.
    bool hurt_explosive(int i, float amount, int by = kNobody);  // v0.66.0 `by`: the survivor who did it
    // v1.0.6 what survivors carried and let go, for the map's triggers (ent::PlayerView::loose; ids by item).
    void list_loose(std::vector<ent::Loose>* out) const;
    // The explosive props there are, by number (at most `max`), and the box around one.
    int explosives(ent::System& ents, int* out, int max) const;
    bool box(int i, ent::System& ents, float mins[3], float maxs[3]) const;
    // Removes item i (blown up); its entity too if it is a map prop. Its position in pos.
    void destroy(int i, ent::System& ents, float pos[3]);
    // v0.44: a deployed upgrade pack's box ([Bin] server.dll's models: incendiary_ammo,
    // exploding_ammo): `type` 1 incendiary, 2 explosive. v1.1.0 [Bin] 0x10356ae0, 0x10356c20: four times, once for each survivor.
    void deploy_box(int type, const float pos[3], float yaw, const char* data_dir, render::TexFilter filter);
    // Where item i is (false if it is gone).
    // v0.66.0 `shut`: one in a cabinet nobody has opened yet too (the bots know of those).
    bool position(int i, ent::System& ents, float out[3], bool shut = false) const {
        if (i < 0 || static_cast<size_t>(i) >= items_.size()) return false;
        const Item& it = items_[static_cast<size_t>(i)];
        if (!present(it, ents) && !(shut && it.cabinet >= 0 && !it.gone)) return false;
        where(items_[static_cast<size_t>(i)], ents, out);
        return true;
    }
    int entity(int i) const { return i >= 0 && static_cast<size_t>(i) < items_.size() ? items_[static_cast<size_t>(i)].entity : -1; }
    bool carried_prop(int i) const { return i >= 0 && static_cast<size_t>(i) < items_.size() && items_[static_cast<size_t>(i)].carry_prop; }
    // v0.66.0 where to look for item i: itself, or for one in a cabinet the place before its doors.
    bool sight_point(int i, ent::System& ents, float out[3]) const {
        if (!position(i, ents, out, true)) return false;
        if (items_[static_cast<size_t>(i)].cabinet >= 0) memcpy(out, items_[static_cast<size_t>(i)].front, 3 * sizeof(float));
        return true;
    }
    int cabinet(int i) const { return i >= 0 && static_cast<size_t>(i) < items_.size() ? items_[static_cast<size_t>(i)].cabinet : -1; }
    int box_type(int i) const { return i >= 0 && static_cast<size_t>(i) < items_.size() ? items_[static_cast<size_t>(i)].box : 0; }
    // Survivor `who` (0 the player, 1.. teammate + 1) had theirs of box i; whether they had.
    void box_used(int i, int who) {
        if (i < 0 || static_cast<size_t>(i) >= items_.size()) return;
        Item& it = items_[static_cast<size_t>(i)];
        it.had |= static_cast<uint8_t>(1u << (who & 7));
        if (blocked() || --it.uses > 0) return;  // a joined player's Vita: the host says when it is gone
        it.gone = true;
        note_gone(i);
    }
    bool box_had(int i, int who) const { return i >= 0 && static_cast<size_t>(i) < items_.size() && (items_[static_cast<size_t>(i)].had >> (who & 7) & 1); }

    // v0.62.0 multiplayer. The host's item list is everyone's: the host records each change
    // to it (an item added at the end, gone, or its count), and a client, following, adds or
    // removes items only as the host's records say (apply). A client's own takes, drops,
    // throws and boxes go to the host instead (the calls above do nothing while following);
    // thrown things still fly and burst on its screen.
    // v1.0.6 Turn: `index` is a `kind` now; Blank: an empty place at the end, so that the numbers after it are the same.
    enum class OpType : uint8_t { Add, AddRuntime, Gone, Count, Turn, Blank };
    struct Op {
        OpType type = OpType::Add;
        int index = 0;
        const items::Kind* kind = nullptr;
        float pos[3] = {0, 0, 0}, vec[3] = {0, 0, 0};  // vec: a throw's velocity, else angles
        bool flying = false, live = false, has_held = false;
        bool left = false;  // v1.0.6 bring(): `count`, `flags`, `pile`, vec: all three angles
        int flags = 0, pile = 0;
        items::Held held;
        int box = 0, entity = -1, count = 1;
    };
    void set_record(bool on) { record_ = on; }
    std::vector<Op>& recorded() { return recorded_; }
    // v1.0.6 the host: what makes the list of a Vita that has just begun this round (setup, fill_cabinet) the one it is now,
    // for a player who comes in late. The entities that the scripts have made since must be there before.
    void past(const ent::System& ents, std::vector<Op>* out) const;
    void set_follower(bool on) { follower_ = on; }
    bool follower() const { return follower_; }
    // A client: one of the host's records (false: it does not fit this Vita's list).
    bool apply(const Op& op, ent::System& ents, const items::Catalog& cat, const char* data_dir, render::TexFilter filter);
    // The host: item i taken by another Vita's survivor, who puts `give_back` down in its
    // place. What it gets: *got (its kind and state), or *ammo (a pile), or *box (an upgrade
    // box's type). False if item i is not there to take.
    // v0.62.8 `same_gun`: it already has this primary (it gets ammo, and the spawn loses nothing).
    bool take_for(int i, const items::Held& give_back, bool same_gun, ent::System& ents, const char* data_dir, render::TexFilter filter,
                  items::Held* got, bool* ammo, int* box, int who);

private:
    bool record_ = false, follower_ = false, applying_ = false;
    std::vector<Op> recorded_;
    size_t base_ = 0;  // v1.0.6 how many every Vita has by itself: the map's, and the cabinets'
    bool blocked() const { return follower_ && !applying_; }
    void note_gone(int i) {
        if (!record_) return;
        Op o;
        o.type = OpType::Gone;
        o.index = i;
        recorded_.push_back(o);
    }
    struct Model {
        render::CharacterModel body;
        bool ok = false;
        // [SDK] a model is drawn in its sequence 0 (the default sequence), not the bind pose:
        // the w_ weapons' idle turns the root bone a quarter turn, which the maps' angles expect.
        // 12 floats per bone at the model origin; empty: the bind pose (no .vanm).
        std::vector<float> rest;
        float radius = 0;  // v0.54.3: about the origin, holding the whole mesh in its rest pose at any angle
        float lo[3] = {-8, -8, 0}, hi[3] = {8, 8, 8};  // v0.66.0 the mesh's box in its rest pose
    };
    bool (*in_pvs_)(void*, const float*, const float*) = nullptr;
    void* pvs_ctx_ = nullptr;
    int last_in_range_ = 0, last_drawn_ = 0;
    const Round* round_ = nullptr;
    bool versus_ = false;
    place::Params params_;
    const coll::World* world_ = nullptr;
    std::vector<const items::Kind*> melee_;  // what "any" melee weapon means on this map
    uint32_t seed_ = 1;
    struct Item {
        const items::Kind* kind = nullptr;
        bool ammo = false;         // an ammo pile (never runs out)
        int entity = -1;           // the spawn entity, or -1 for one put down
        bool carry_prop = false;   // the entity is a prop_physics drawn baked
        bool scavenge = false;     // v0.66.0 a weapon_scavenge_item_spawn's can
        int model = -1;
        int count = 1;
        float pos[3] = {0, 0, 0}, ang[3] = {0, 0, 0};
        items::Held held;          // put down: its clip and ammo
        bool has_held = false;
        bool gone = false;
        bool turned = false;       // v1.0.6 turn()
        bool never = false;        // v1.0.6 not in this round from the start, as every Vita knows by itself
        // v0.62.8: the spawn's spawnflags, what it started with (0: not a spawn), and that it
        // was moved to rest at pos[] (else it is where its entity is).
        int flags = 0, full = 0;
        bool placed = false, falls = false, rests = false;
        tossed::Fall fall;         // v1.0.6 its flight and what it lies on
        bool live = false;
        float thrown[3] = {0, 0, 0};  // v0.66.2 the velocity it was thrown with
        float spin = 0;            // degrees/s about the up axis while flying ([Ours])
        float fuse = -1, beep = 0; // pipe bomb: seconds to the blast, to the next beep
        float spent = -1;          // v1.0.6 an empty M60: seconds until it is gone; nobody can take it
        float beep_iv = 0;
        int box = 0;               // a deployed upgrade box's type
        int uses = 4;              // v1.1.0 how many may still take from it
        uint8_t had = 0;           // and who has, a bit each
        int cabinet = -1;          // v0.66.0 the health cabinet it is in
        float front[3] = {0, 0, 0};  // and the place before its doors, for sight lines (the cabinet is solid)
        float health = 20.f;       // v0.65.0 an explosive prop's
        int by = kNobody;          // v0.66.0 who threw it, or set it off
        bool boxed = false;        // v1.0.6 the box round it where it lies, once worked out (list_loose)
        float box_lo[3] = {0, 0, 0}, box_hi[3] = {0, 0, 0};
        std::vector<float> skin;   // its rest pose in the world (items do not move), made on first draw
        float skin_at[3] = {0, 0, 0};  // where it was made (a carried entity's position may change)
    };
    // v0.67.0 destroyed gas cans whose spawners make another, and when.
    struct Back {
        int spawner;
        float left;
    };
    std::vector<Back> back_;
    void bring_back(int spawner);
    int pile_of(const Item& it) const;  // v1.0.6 which of the ammunition's models it is
    int looked_ = -1;              // v0.66.0 look_at
    float looked_rgb_[3] = {0, 0, 0};
    // Its own glow, whatever anybody looks at.
    bool own_glow(const Item& it, const ent::System& ents, float rgb[3]) const;
    int model_index(const std::string& stem, const char* data_dir, render::TexFilter filter);
    // v0.62.8: how far below its origin the model reaches at these angles (<= 0 as a rule).
    float lowest(int model, const float ang[3]) const;
    // v0.65.0 the box around the model at these angles, about its origin.
    bool extent(int model, const float ang[3], float mins[3], float maxs[3]) const;
    // v1.0.6 What a spawn of class `c` ("weapon_x_spawn", "upgrade_laser_sight", ...) holds, for the map's own and the
    // scripts' (`e`: its entity). *cls: the class that it is in the end, "" when the mode's script won't have it. False:
    // no spawn of anything we know.
    bool hold(ent::System& ents, const items::Catalog& cat, int e, const std::string& c, uint32_t* rng, const char* data_dir, render::TexFilter filter,
              Item* it, std::string* cls);
    // v0.62.8: puts it on the first solid surface within `down` units under `from`.
    bool settle(Item* it, const coll::World& world, const float from[3], float down) const;
    // v0.62.8 [Bin] a weapon put down within 200 units of a spawn of its kind (spawnflags 4: of
    // any kind) goes back into that spawn, unless it carries an upgrade; a thrown thing only
    // where one is missing.
    bool give_back(const items::Held& h, const float at[3]);
    bool present(const Item& it, const ent::System& ents) const;

public:
    // v1.1.0 [Bin] 0x10287320, 0x102871a0 cm_SingleScavengeCluster ("linear scavenge"): the places for cans in clusters, each can with
    // the first one within `range2` (squared) of a cluster's first. Only one cluster's cans are there, the next one's come when all
    // of them are poured in. `at`: the nozzle; of the nearer half of the clusters one is drawn by lot. clusters_begin: all are taken
    // away and the first comes; false: the map has none.
    bool clusters_begin(const ent::System& ents, const float at[3], float range2, uint32_t seed);
    bool cluster_can_poured();  // true: that was the cluster's last
    int cluster_left() const { return cluster_left_; }
    // Scavenge: how many places the map has for its cans (one that burned comes back to its own).
    int scavenge_cans(const ent::System& ents) const {
        int n = 0;
        for (const Item& it : items_) n += it.scavenge && ents.alive(it.entity);
        return n;
    }

private:
    bool next_cluster();
    std::vector<std::vector<int>> clusters_;  // spawners, the nearest cluster to the nozzle first
    int cluster_left_ = 0;
    uint32_t cluster_rng_ = 1;
    void where(const Item& it, const ent::System& ents, float pos[3]) const;

    render::CharacterRenderer renderer_;
    bool ready_ = false;
    Model models_[kMaxModels];
    int model_count_ = 0;
    std::vector<Item> items_;
    anim::Pose pose_;
    float skin_[render::kMaxSkinBones * 12];
    void (*log_)(const char*, ...) = nullptr;
};
