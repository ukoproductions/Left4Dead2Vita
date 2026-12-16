// v0.44: weapons and items lying in the world, and picking them up.
//
// [Data] the map's spawns: weapon_<name>_spawn, weapon_spawn ("weapon_selection"),
// weapon_item_spawn ("itemN" = weapon ID N, [Bin] table in game/items.h), weapon_melee_spawn
// ("melee_weapon", "any"), weapon_ammo_spawn (its own "model"), weapon_scavenge_item_spawn
// (gas cans), each with "count" (how many can be taken; default 1). prop_physics entities whose
// model is a carried prop's world model (the cola, gas cans, propane, oxygen, fireworks, the
// gnome) are carryables: the entity itself is drawn baked; taking it removes the entity.
// [Bin] player_use_radius 96 and z_use_tolerance 0.82: what can be reached and aimed at.
// [Ours] which of a spawn's choices appears (random), and that every spawn appears.
//
// World models come from <data>/pickups/<stem>.vchr (chrconv --weapons world), drawn in their
// bind pose.
#pragma once

#include <stdint.h>

#include <vector>

#include "../anim/pose.h"
#include "../game/collision.h"
#include "../game/entities.h"
#include "../game/items.h"
#include "../game/navmesh.h"
#include "../render/character_renderer.h"
#include "../render/mat4.h"

class Pickups {
public:
    static constexpr int kMaxModels = 64;

    bool init();  // the skinning program
    // A new round: the map's spawns, each with its item chosen (`seed`).
    // v0.44: `nav` gives the walkable area the director's item densities apply to.
    void setup(ent::System& ents, const items::Catalog& cat, const navm::NavMesh* nav, const char* data_dir, render::TexFilter filter,
               uint32_t seed, void (*log)(const char*, ...));
    void clear();
    // What the survivor aims at within reach (index), or -1.
    int target(const coll::World& world, ent::System& ents, const float eye[3], const float fwd[3]) const;
    const items::Kind* kind(int i) const { return i >= 0 && static_cast<size_t>(i) < items_.size() ? items_[static_cast<size_t>(i)].kind : nullptr; }
    bool is_ammo(int i) const { return i >= 0 && static_cast<size_t>(i) < items_.size() && items_[static_cast<size_t>(i)].ammo; }
    // Takes item i into the inventory (an ammo pile refills). What the survivor had in that slot
    // is put down where item i was. Returns false if nothing changed.
    bool take(int i, items::Inventory& inv, ent::System& ents, const char* data_dir, render::TexFilter filter);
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
    // v0.50: the item glow ([Bin] client.dll cl_glow_*): items in sight within
    // cl_glow_range_end glow, fading in and out over cl_glow_los_fade_in/out_time. Call once
    // a frame before draw(); a few sight lines are traced each call.
    void glow_update(float dt, const float eye[3], const coll::World& world, ent::System& ents);

    // v0.44: thrown things. `live`: a lit molotov, a pipe bomb with its fuse burning or a broken
    // bile jar to be (not takeable while it flies); otherwise a carried prop or a weapon that
    // lands and can be taken again. Returns the item's index.
    int throw_item(const items::Held& h, const float from[3], const float vel[3], bool live, const char* data_dir,
                   render::TexFilter filter);
    struct Event {
        enum Type { Burst, Explode, Beep, Bounce } type;
        const items::Kind* kind;
        float pos[3];
    };
    // Moves what flies (gravity, bounces), burns pipe bomb fuses. Events: a live molotov or bile
    // jar hitting something (Burst), a pipe bomb's blast (Explode), its beeps, bounces.
    void update(float dt, const coll::World& world, ent::System& ents, std::vector<Event>* events);
    // A live pipe bomb's position (the first), for the infected's lure. False if none.
    bool live_pipe_bomb(float pos[3]) const;
    // The first explosive prop lying along a..b (a gas can, propane or oxygen tank, fireworks
    // crate: [Obs] a bullet sets them off), its fraction along the line in *frac. -1 if none.
    int trace_explosive(ent::System& ents, const float a[3], const float b[3], float* frac) const;
    // Removes item i (blown up); its entity too if it is a map prop. Its position in pos.
    void destroy(int i, ent::System& ents, float pos[3]);
    // v0.44: a deployed upgrade pack's box ([Bin] server.dll's models: incendiary_ammo,
    // exploding_ammo): `type` 1 incendiary, 2 explosive. Taken once ([Ours]: one survivor).
    void deploy_box(int type, const float pos[3], float yaw, const char* data_dir, render::TexFilter filter);
    // Where item i is (false if it is gone).
    bool position(int i, ent::System& ents, float out[3]) const {
        if (i < 0 || static_cast<size_t>(i) >= items_.size() || !present(items_[static_cast<size_t>(i)], ents)) return false;
        where(items_[static_cast<size_t>(i)], ents, out);
        return true;
    }
    int box_type(int i) const { return i >= 0 && static_cast<size_t>(i) < items_.size() ? items_[static_cast<size_t>(i)].box : 0; }
    void box_used(int i) { if (i >= 0 && static_cast<size_t>(i) < items_.size()) items_[static_cast<size_t>(i)].gone = true; }

private:
    struct Model {
        render::CharacterModel body;
        bool ok = false;
        // [SDK] a model is drawn in its sequence 0 (the default sequence), not the bind pose:
        // the w_ weapons' idle turns the root bone a quarter turn, which the maps' angles expect.
        // 12 floats per bone at the model origin; empty: the bind pose (no .vanm).
        std::vector<float> rest;
        float radius = 0;  // v0.54.3: about the origin, holding the whole mesh in its rest pose at any angle
    };
    bool (*in_pvs_)(void*, const float*, const float*) = nullptr;
    void* pvs_ctx_ = nullptr;
    int last_in_range_ = 0, last_drawn_ = 0;
    struct Item {
        const items::Kind* kind = nullptr;
        bool ammo = false;         // an ammo pile (never runs out)
        int entity = -1;           // the spawn entity, or -1 for one put down
        bool carry_prop = false;   // the entity is a prop_physics drawn baked
        int model = -1;
        int count = 1;
        float pos[3] = {0, 0, 0}, ang[3] = {0, 0, 0};
        items::Held held;          // put down: its clip and ammo
        bool has_held = false;
        bool gone = false;
        bool flying = false, live = false;
        float vel[3] = {0, 0, 0};
        float spin = 0;            // degrees/s about the up axis while flying ([Ours])
        float fuse = -1, beep = 0; // pipe bomb: seconds to the blast, to the next beep
        float beep_iv = 0;
        int box = 0;               // a deployed upgrade box's type
        std::vector<float> skin;   // its rest pose in the world (items do not move), made on first draw
        float skin_at[3] = {0, 0, 0};  // where it was made (a carried entity's position may change)
        float glow = 0;            // v0.50: the glow's fade, 0..1
        bool in_sight = false;     // v0.50: at the last sight check
    };
    size_t glow_next_ = 0;         // v0.50: the next item whose sight line is traced
    int model_index(const std::string& stem, const char* data_dir, render::TexFilter filter);
    bool present(const Item& it, ent::System& ents) const;
    void where(const Item& it, ent::System& ents, float pos[3]) const;

    render::CharacterRenderer renderer_;
    bool ready_ = false;
    Model models_[kMaxModels];
    int model_count_ = 0;
    std::vector<Item> items_;
    anim::Pose pose_;
    float skin_[render::kMaxSkinBones * 12];
    void (*log_)(const char*, ...) = nullptr;
};
