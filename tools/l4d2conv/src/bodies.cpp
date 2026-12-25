// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bodies.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>

#include "animator.h"
#include "chr_writer.h"
#include "collision.h"
#include "entities.h"
#include "map_body.h"
#include "mdl.h"
#include "phy.h"
#include "ragdoll.h"
#include "studio.h"
#include "vchr_reader.h"
#include "vmap_reader.h"
#include "vrag_format.h"

namespace bodies {
namespace {

// A model as the runtime reads it: its skeleton, its own sequences and its ragdoll.
struct Model {
    std::vector<uint8_t> vb;
    std::vector<std::vector<uint8_t>> ab;
    std::vector<vchrfmt::VanmView> libs;
    vchrfmt::VchrView view;
    anim::Rig rig;
    float ref[ragdoll::kMaxBodies][4];
    bool ok = false;
};

bool load(const gamefs::GameFS& gfs, const std::string& path, Model* b, std::string* err) {
    mdl::Model m;
    studio::Library meta;
    if (!mdl::load(gfs, path, &m, err) || !studio::load(gfs, path, &meta, err, false)) return false;
    chrw::CharacterInput in;
    in.name = path;
    in.model = &m;
    in.materials = {{"a", "a", 0, ""}};
    in.mesh_material.assign(m.meshes.size(), 0);
    std::vector<std::string> from = {path};  // [Data] the model's .phy, else its first include's, as chrconv takes it
    from.insert(from.end(), meta.includes.begin(), meta.includes.end());
    for (const std::string& pp : from) {
        phy::Collision pc;
        if (!phy::load(gfs, pp, &pc, err)) continue;
        chrw::PhyInput pin;
        pin.text = pc.text;
        pin.solid_points.resize(static_cast<size_t>(pc.solid_count));
        for (const phy::Hull& hl : pc.hulls)
            for (const phy::Vec3& q : hl.points) pin.solid_points[static_cast<size_t>(hl.solid)].push_back({q.x, q.y, q.z});
        if (!chrw::build_ragdoll(pin, m, in.ragdoll, err)) return false;
        break;
    }
    const char* perr = nullptr;
    if (!chrw::build_vchr(in, b->vb, err) || !vchrfmt::parse_vchr(b->vb.data(), b->vb.size(), &b->view, &perr)) return false;
    std::vector<std::string> lib = meta.includes;
    if (!meta.sequences.empty()) lib.insert(lib.begin(), path);
    b->ab.resize(lib.size());
    b->libs.resize(lib.size());
    std::vector<const vchrfmt::VanmView*> ptr;
    for (size_t i = 0; i < lib.size() && ptr.size() < static_cast<size_t>(anim::kMaxRigLibs); ++i) {
        studio::Library l;
        if (!studio::load(gfs, lib[i], &l, err) || !chrw::build_vanm(l, b->ab[i], err) ||
            !vchrfmt::parse_vanm(b->ab[i].data(), b->ab[i].size(), &b->libs[i], &perr))
            return false;
        ptr.push_back(&b->libs[i]);
    }
    if (!b->rig.init(b->view, ptr.data(), static_cast<int>(ptr.size()))) {
        *err = "no usable sequence";
        return false;
    }
    if (!ragdoll::bind_reference(b->view, b->ref)) {
        *err = "no ragdoll";
        return false;
    }
    return true;
}

}  // namespace

bool build(const gamefs::GameFS& gfs, const void* vmap, size_t size, std::vector<uint8_t>& out, Stats* stats) {
    out.clear();
    vmapfmt::VmapView v;
    const char* perr = nullptr;
    if (!vmapfmt::parse_vmap(vmap, size, &v, &perr)) return false;
    auto world = std::make_unique<coll::World>();
    world->init(v);
    auto ents = std::make_unique<ent::System>();
    if (!ents->init(v, world.get())) return false;
    // The map's own start (doors, what its scripts take away): they fall in the world as it then is.
    const ent::PlayerView pv;
    ent::Effects fx;
    for (int k = 0; k < 6; ++k) ents->update(1.f / 60.f, pv, &fx);
    std::map<std::string, std::unique_ptr<Model>> models;
    std::vector<vragfmt::Body> recs;
    std::vector<float> mats;
    ragdoll::Params p;
    p.gravity = mapbody::kGravity;
    p.mask = vmapfmt::MASK_SOLID;
    for (uint32_t i = 0; i < ents->count(); ++i) {
        const int e = static_cast<int>(i);
        if (!ents->is_class(e, "prop_ragdoll")) continue;
        std::string path = ents->value(e, "model");
        for (char& c : path) c = c == '\\' ? '/' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        std::unique_ptr<Model>& slot = models[path];
        if (!slot) {
            slot = std::make_unique<Model>();
            std::string err;
            slot->ok = load(gfs, path, slot.get(), &err);
            if (!slot->ok && stats) stats->warnings.push_back(path + ": " + err + ": this body is not laid out");
        }
        const Model& m = *slot;
        if (!m.ok) continue;
        float org[3] = {0, 0, 0}, ang[3] = {0, 0, 0}, place[12];
        std::sscanf(ents->value(e, "origin").c_str(), "%f %f %f", &org[0], &org[1], &org[2]);
        std::sscanf(ents->value(e, "angles").c_str(), "%f %f %f", &ang[0], &ang[1], &ang[2]);
        mapbody::angle_matrix(ang, org, place);
        static anim::Pose pose;
        static anim::PoseScratch scratch;
        static float skin[anim::kMaxBones * 12], bones[anim::kMaxBones * 12];
        const uint32_t nb = m.view.header->bones.count;
        anim::Animator a;
        a.reset(&m.rig);
        a.play(anim::SeqRef{0, 0});  // [Bin] nothing picks another for a body the map lays out
        a.pose(&pose);
        anim::skin_matrices(m.view, pose, place, skin, &scratch);
        std::memcpy(bones, scratch.world, nb * 12 * sizeof(float));
        mapbody::Limbs limbs;
        Laid l;
        l.entity = e;
        l.model = path;
        l.own_angles = mapbody::parse_limbs(ents->value(e, "angleoverride").c_str(), &limbs) > 0;
        if (l.own_angles) mapbody::pose_limbs(m.view, limbs, org, bones);
        static ragdoll::Ragdoll r;
        if (!ragdoll::start(&r, m.view, bones, bones, 0.1f, m.ref)) continue;
        float at0[3], at1[3];
        ragdoll::root_origin(r, at0);
        int steps = 0;
        for (; steps < 60 * 15 && !r.asleep; ++steps) ragdoll::step(&r, m.view, 1.f / 60.f, *world, p);
        ragdoll::root_origin(r, at1);
        ragdoll::bones(r, m.view, bones);
        vragfmt::Body b{};
        b.entity = i;
        b.bone_count = nb;
        b.first_matrix = static_cast<uint32_t>(mats.size() / 12);
        mapbody::bounds(r, m.view, bones, b.mins, b.maxs);
        bool good = true;
        for (uint32_t k = 0; k < nb * 12; ++k) good = good && std::isfinite(bones[k]);
        if (!good) {
            if (stats) stats->warnings.push_back("entity " + std::to_string(e) + " (" + path + "): lost while falling: not laid out");
            continue;
        }
        l.asleep = r.asleep;
        l.seconds = static_cast<float>(steps) / 60.f;
        l.along = std::hypot(at1[0] - at0[0], at1[1] - at0[1]);
        l.down = at0[2] - at1[2];
        // v1.0.0 a limb with something right under it (it was the middle of the body's box, which hangs in the air when
        // the body lies over an edge).
        for (uint32_t k = 0; k < m.view.header->ragdoll.count; ++k) {
            const float* w = bones + m.view.ragdoll[k].bone * 12;
            const float mid[3] = {w[3], w[7], w[11]}, under[3] = {w[3], w[7], w[11] - 12.f}, zero[3] = {0, 0, 0};
            coll::Trace t;
            world->trace(mid, under, zero, zero, vmapfmt::MASK_SOLID, &t);
            l.limbs_down += t.fraction < 1.f;
        }
        l.ground = l.limbs_down > 0;
        if (stats) stats->laid.push_back(l);
        mats.insert(mats.end(), bones, bones + nb * 12);
        recs.push_back(b);
    }
    if (recs.empty()) return false;
    vragfmt::Header h{};
    std::memcpy(h.magic, vragfmt::kMagic, 4);
    h.version = vragfmt::kVersion;
    h.body_count = static_cast<uint32_t>(recs.size());
    h.matrix_count = static_cast<uint32_t>(mats.size() / 12);
    out.resize(sizeof h + recs.size() * sizeof(vragfmt::Body) + mats.size() * sizeof(float));
    std::memcpy(out.data(), &h, sizeof h);
    std::memcpy(out.data() + sizeof h, recs.data(), recs.size() * sizeof(vragfmt::Body));
    std::memcpy(out.data() + sizeof h + recs.size() * sizeof(vragfmt::Body), mats.data(), mats.size() * sizeof(float));
    return true;
}

}  // namespace bodies
