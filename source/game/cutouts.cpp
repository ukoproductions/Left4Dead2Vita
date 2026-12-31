// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "cutouts.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../shared/kv_text.h"

namespace cutout {

namespace {

bool ieq(const std::string& a, const char* b) {
    if (a.size() != strlen(b)) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if ((a[i] | 32) != (b[i] | 32)) return false;
    return true;
}

const kvt::Node* find(const std::vector<kvt::Node>& kids, const char* key) {
    for (const kvt::Node& n : kids)
        if (ieq(n.key, key)) return &n;
    return nullptr;
}

std::vector<std::string> words(const std::string& s) {
    std::vector<std::string> out;
    size_t i = 0;
    while (i < s.size()) {
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i;
        size_t j = i;
        while (j < s.size() && s[j] != ' ' && s[j] != '\t') ++j;
        if (j > i) out.push_back(s.substr(i, j - i));
        i = j;
    }
    return out;
}

void vec3(const std::vector<kvt::Node>& kids, const char* key, float out[3]) {
    const kvt::Node* n = find(kids, key);
    if (n) sscanf(n->value.c_str(), "%f %f %f", &out[0], &out[1], &out[2]);
}

uint32_t next(uint32_t* r) {
    *r = *r * 1664525u + 1013904223u;
    return *r >> 8;
}

void norm(float v[3]) {
    const float l = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (l > 1e-6f)
        for (int k = 0; k < 3; ++k) v[k] /= l;
}

}  // namespace

const char* list_file(int list) {
    static const char* const kFiles[kListCount] = {"scripts/damagecutout.txt",      "scripts/damagecutout_l4d1.txt",
                                                   "scripts/damagecutout_female.txt", "scripts/damagecutout_female_l4d1.txt",
                                                   "scripts/damagecutout_ceda.txt",   "scripts/damagecutout_laughriot.txt"};
    return list >= 0 && list < kListCount ? kFiles[list] : nullptr;
}

int list_for_model(const char* name, bool l4d1_anims) {
    if (strstr(name, "jimmy") || strstr(name, "patient")) return kNone;
    if (strstr(name, "ceda")) return kCeda;
    if (strstr(name, "riot")) return kRiot;
    const bool female = strstr(name, "female") != nullptr;
    if (l4d1_anims) return female ? kFemaleL4D1 : kL4D1;
    return female ? kFemale : kDefault;
}

bool parse(const char* text, size_t size, std::vector<Cutout>* out) {
    out->clear();
    kvt::KvLexer lx(text, text + size);
    std::vector<kvt::Node> root;
    kvt::parse_block(lx, root, 0);
    const kvt::Node* data = root.empty() ? nullptr : &root[0];
    if (!data || !data->block) return false;
    // [Bin] DamageCutout1 to DamageCutout50; a missing one, or one without a required key, is
    // skipped.
    for (int n = 1; n <= 50; ++n) {
        char key[32];
        snprintf(key, sizeof key, "DamageCutout%d", n);
        const kvt::Node* b = find(data->kids, key);
        if (!b) continue;
        const kvt::Node* model = find(b->kids, "Model");
        const kvt::Node* hb = find(b->kids, "HitBoxes");
        const kvt::Node* ex = find(b->kids, "ExclusionList");
        const kvt::Node* ty = find(b->kids, "Type");
        const kvt::Node* fa = find(b->kids, "Fatal");
        const kvt::Node* pr = find(b->kids, "Primary");
        if (!model || !hb || !ex || !ty || !fa || !pr) continue;
        Cutout c;
        c.model = model->value;
        for (const std::string& w : words(hb->value))
            if (c.hitbox_count < 5) c.hitboxes[c.hitbox_count++] = atoi(w.c_str());
        for (const std::string& w : words(ex->value))
            if (c.exclusion_names.size() < 10) c.exclusion_names.push_back(w);
        static const char* const kTypes[8] = {"gunshot", "explosion", "dismember", "slash", "blunt", "chainsaw", "decapitate", "headshot"};
        for (int k = 0; k < 8; ++k)
            if (strstr(ty->value.c_str(), kTypes[k])) c.type |= 1u << k;
        c.fatal = atoi(fa->value.c_str()) != 0;
        if (const kvt::Node* g = find(b->kids, "Gibs"))
            for (const std::string& w : words(g->value))
                if (c.gibs.size() < 8) c.gibs.push_back(w);
        if (const kvt::Node* pa = find(b->kids, "ParticleAttach")) c.particle_attach = pa->value;
        if (const kvt::Node* pe = find(b->kids, "ParticleEffect")) {
            const std::vector<std::string> w = words(pe->value);
            for (size_t k = 0; k + 1 < w.size() && c.particles.size() < 8; k += 2) {
                c.particles.push_back(w[k]);
                c.particle_weights.push_back(static_cast<float>(atof(w[k + 1].c_str())));
            }
        }
        if (const kvt::Node* n1 = find(b->kids, "SwingStart")) c.from = swing::side(n1->value.c_str());
        if (const kvt::Node* n2 = find(b->kids, "SwingEnd")) c.to = swing::side(n2->value.c_str());
        if (const kvt::Node* n3 = find(b->kids, "Back")) c.back = atoi(n3->value.c_str()) != 0;
        const kvt::Node* sec = find(b->kids, "Secondary");
        const kvt::Node* blocks[2] = {pr, sec};
        for (int e = 0; e < 2; ++e) {
            if (!blocks[e]) continue;
            Ellipsoid& el = c.ell[c.ell_count++];
            vec3(blocks[e]->kids, "Center", el.center);
            vec3(blocks[e]->kids, "Scale", el.scale);
            vec3(blocks[e]->kids, "LookAt", el.look);
            vec3(blocks[e]->kids, "Up", el.up);
        }
        out->push_back(std::move(c));
    }
    // The exclusion names as indices: every cutout with that model.
    for (Cutout& c : *out)
        for (const std::string& nm : c.exclusion_names)
            for (size_t k = 0; k < out->size(); ++k)
                if (ieq((*out)[k].model, nm.c_str()) && c.exclusions.size() < 10) c.exclusions.push_back(static_cast<int>(k));
    return !out->empty();
}

bool request(const std::vector<Cutout>& set, Wounds* w, int cut) {
    if (cut < 0) {
        const bool had = w->w[0] >= 0 || w->w[1] >= 0;
        w->w[0] = w->w[1] = -1;
        return had;
    }
    if (w->w[0] == cut || w->w[1] == cut || w->w[1] >= 0) return false;
    if (cut >= static_cast<int>(set.size())) return false;
    const Cutout& c = set[static_cast<size_t>(cut)];
    if (c.hitbox_count == 0) {
        w->w[0] = cut;
        w->w[1] = -1;
        return true;
    }
    if (w->w[0] < 0) {
        w->w[0] = cut;
        return true;
    }
    const Cutout& first = set[static_cast<size_t>(w->w[0])];
    if (first.ell_count >= 2 || c.ell_count >= 2) return false;
    for (int e : first.exclusions)
        if (e == cut) return false;
    w->w[1] = cut;
    return true;
}

int gunshot(const std::vector<Cutout>& set, Wounds* w, int hitbox, bool fatal, uint32_t* rng) {
    if (w->w[0] >= 0 && w->w[1] >= 0) return -1;
    int cand[8], n = 0;
    for (size_t i = 0; i < set.size(); ++i) {
        const Cutout& c = set[i];
        if (c.fatal && !fatal) continue;
        if (!(c.type & kGunshot)) continue;
        for (int k = 0; k < c.hitbox_count; ++k)
            if (c.hitboxes[k] >= 0 && c.hitboxes[k] == hitbox && n < 8) cand[n++] = static_cast<int>(i);
    }
    if (n == 0) return -1;
    const int pick = cand[next(rng) % static_cast<uint32_t>(n)];
    return request(set, w, pick) ? pick : -1;
}

int by_type(const std::vector<Cutout>& set, Wounds* w, uint32_t mask, int hitbox, uint32_t* rng) {
    if (w->w[0] >= 0 && w->w[1] >= 0) return -1;
    std::vector<int> cand;
    for (size_t i = 0; i < set.size(); ++i) {
        const Cutout& c = set[i];
        if (!(c.type & mask)) continue;
        bool ok = hitbox == -1;
        for (int k = 0; k < c.hitbox_count && !ok; ++k) ok = c.hitboxes[k] >= 0 && c.hitboxes[k] == hitbox;
        if (ok) cand.push_back(static_cast<int>(i));
    }
    if (cand.empty()) return -1;
    const int pick = cand[next(rng) % static_cast<uint32_t>(cand.size())];
    return request(set, w, pick) ? pick : -1;
}

int melee(const std::vector<Cutout>& set, Wounds* w, int hitbox, const Blade& b, uint32_t* rng) {
    if (w->w[0] >= 0 && w->w[1] >= 0) return -1;
    int cand[8], n = 0;
    for (size_t i = 0; i < set.size(); ++i) {
        const Cutout& c = set[i];
        if (b.slash && !(c.type & (kSlash | kDismember))) continue;
        if (b.club && !(c.type & kBlunt)) continue;
        if (c.type & kSlash) {
            if (c.from != b.from || c.to != b.to || c.back != b.back) continue;
            if (w->w[0] >= 0 && (set[static_cast<size_t>(w->w[0])].type & kSlash)) continue;
        }
        for (int k = 0; k < c.hitbox_count; ++k)
            if (c.hitboxes[k] >= 0 && c.hitboxes[k] == hitbox && n < 8) cand[n++] = static_cast<int>(i);
    }
    if (n == 0) return -1;
    const int pick = cand[next(rng) % static_cast<uint32_t>(n)];
    return request(set, w, pick) ? pick : -1;
}

void rows(const Ellipsoid& e, float out[12]) {
    float z[3] = {e.look[0], e.look[1], e.look[2]}, y[3] = {e.up[0], e.up[1], e.up[2]};
    norm(z);
    norm(y);
    float x[3] = {y[1] * z[2] - y[2] * z[1], y[2] * z[0] - y[0] * z[2], y[0] * z[1] - y[1] * z[0]};
    norm(x);
    const float* ax[3] = {x, y, z};
    for (int r = 0; r < 3; ++r) {
        const float s = e.scale[r] > 1e-4f ? e.scale[r] : 1e-4f;
        for (int k = 0; k < 3; ++k) out[r * 4 + k] = ax[r][k] / s;
        out[r * 4 + 3] = -(ax[r][0] * e.center[0] + ax[r][1] * e.center[1] + ax[r][2] * e.center[2]) / s;
    }
}

bool inside(const Ellipsoid& e, const float p[3]) {
    float r[12];
    rows(e, r);
    float d = 0;
    for (int k = 0; k < 3; ++k) {
        const float v = r[k * 4] * p[0] + r[k * 4 + 1] * p[1] + r[k * 4 + 2] * p[2] + r[k * 4 + 3];
        d += v * v;
    }
    return d < 1.f;
}

}  // namespace cutout
