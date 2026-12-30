// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "lamp_light.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../platform/log.h"
#include "../platform/timer.h"

namespace render {

LampLight* g_lamp_light = nullptr;

namespace {
const lampmath::Tables& math() {
    static const lampmath::Tables t;
    return t;
}
// How much is made anew in a frame beyond which the rest waits for the next ones, at most three. [Ours]
constexpr uint32_t kColorsAFrame = 40000;
constexpr uint32_t kSights = 1024;
}  // namespace

bool LampLight::load(const char* data_dir, const char* map, const vmapfmt::VmapView& v) {
    unload();
    char path[192];
    snprintf(path, sizeof path, "%s/maps/%s.vlamp", data_dir, map);
    int code = 0;
    const bool apart = (v.header->flags & vmapfmt::VMAP_LAMPS_APART) != 0;
    if (!plat::read_file(path, &file_, &code)) {
        if (apart) LOGI("lamps: no %s (0x%08X); the lamps that change are dark", path, static_cast<unsigned>(code));
        return false;
    }
    const char* err = nullptr;
    vlampfmt::View w;
    if (!vlampfmt::parse(file_.data, file_.size, &w, &err) || w.header->vmap_size != v.header->file_size) {
        LOGI("lamps: %s: %s", path, err ? err : "of another conversion of the map");
        unload();
        return false;
    }
    const uint32_t patches = w.header->patches.count, props = w.header->props.count, chunks = v.header->chunks.count, instances = v.header->prop_instances.count;
    bool fits = true;
    size_t base = 0, prop_base = 0;
    places_.resize(patches);
    for (uint32_t i = 0; i < patches; ++i) {
        const vlampfmt::Patch& p = w.patches[i];
        places_[i].base = static_cast<uint32_t>(base);
        base += size_t(p.w) * p.h * 3;
        for (int s = 0; s < p.style_count; ++s) fits = fits && p.styles[s] < lightstyle::kStyles;
        for (uint32_t c = 0; c < p.chunk_count; ++c) fits = fits && w.chunk_refs[p.first_chunk + c] < chunks;
    }
    prop_places_.resize(props);
    prop_of_.assign(instances, -1);
    for (uint32_t i = 0; i < props && fits; ++i) {
        const vlampfmt::PropPatch& p = w.props[i];
        fits = p.instance < instances && v.prop_models[v.prop_instances[p.instance].model].vertex_count == p.vertex_count;
        for (int s = 0; s < p.style_count; ++s) fits = fits && p.styles[s] < lightstyle::kStyles;
        if (!fits) break;
        prop_places_[i].base = static_cast<uint32_t>(prop_base);
        prop_base += p.lit;
        prop_of_[p.instance] = static_cast<int32_t>(i);
    }
    for (uint32_t i = 0; i < w.header->lamps.count; ++i) fits = fits && w.lamps[i].style < lightstyle::kStyles;
    if (!fits) {
        LOGI("lamps: %s does not fit the map", path);
        unload();
        return false;
    }
    base_.resize(base);
    prop_base_.resize(prop_base * 4);
    made_.assign(size_t(patches) * vlampfmt::kMaxStyles, 0);  // the pages come without any of it
    prop_made_.assign(size_t(props) * vlampfmt::kMaxStyles, 0);
    stale_.assign(patches, 0);
    prop_stale_.assign(props, 0);
    chunk_first_.assign(chunks + 1, 0);
    for (uint32_t i = 0; i < patches; ++i)
        for (uint32_t c = 0; c < w.patches[i].chunk_count; ++c) ++chunk_first_[w.chunk_refs[w.patches[i].first_chunk + c] + 1];
    for (uint32_t c = 0; c < chunks; ++c) chunk_first_[c + 1] += chunk_first_[c];
    chunk_patches_.resize(chunk_first_[chunks]);
    std::vector<uint32_t> at(chunk_first_.begin(), chunk_first_.end() - 1);
    for (uint32_t i = 0; i < patches; ++i)
        for (uint32_t c = 0; c < w.patches[i].chunk_count; ++c) chunk_patches_[at[w.chunk_refs[w.patches[i].first_chunk + c]]++] = i;
    table_.assign(size_t(lightstyle::kStyles) * 256, 0);
    sight_.assign(w.header->lamps.count ? kSights : 0, 0u);
    view_ = w;
    math();
    LOGI("lamps: %u with a style of their own light %u lightmaps and %u props; %u materials of glows; %u KB", w.header->lamps.count, patches, props, w.header->sprites.count,
         static_cast<unsigned>((file_.size + base_.size() + prop_base_.size()) / 1024));
    return true;
}

void LampLight::unload() {
    view_ = vlampfmt::View();
    file_.release();
    // Their memory too: the next map may need it.
    std::vector<uint8_t>().swap(base_);
    std::vector<uint8_t>().swap(prop_base_);
    std::vector<uint8_t>().swap(made_);
    std::vector<uint8_t>().swap(prop_made_);
    std::vector<Place>().swap(places_);
    std::vector<PropPlace>().swap(prop_places_);
    stale_.clear();
    prop_stale_.clear();
    chunk_first_.clear();
    chunk_patches_.clear();
    prop_of_.clear();
    sight_.clear();
    work_.clear();
    memset(level_, 0, sizeof level_);
    stale_count_ = 0;
    first_ = true;
}

void LampLight::page(uint32_t n, const uint8_t* rgba, uint32_t w, uint32_t h, uint8_t* gpu, uint32_t stride) {
    for (uint32_t i = 0; i < places_.size(); ++i) {
        const vlampfmt::Patch& p = view_.patches[i];
        if (p.page != n || uint32_t(p.x) + p.w + 1 > w || uint32_t(p.y) + p.h + 1 > h) continue;
        Place& o = places_[i];
        o.gpu = gpu;
        o.stride = stride;
        uint8_t* b = base_.data() + o.base;
        for (uint32_t y = 0; y < p.h; ++y) {
            const uint8_t* s = rgba + ((p.y + y) * w + p.x) * 4;
            for (uint32_t x = 0; x < p.w; ++x, s += 4, b += 3) memcpy(b, s, 3);
        }
    }
}

void LampLight::prop(uint32_t instance, const uint8_t* rgba, uint8_t* gpu) {
    if (!reaches_prop(instance)) return;
    const uint32_t i = static_cast<uint32_t>(prop_of_[instance]);
    const vlampfmt::PropPatch& p = view_.props[i];
    PropPlace& o = prop_places_[i];
    o.gpu = gpu;
    uint8_t* b = prop_base_.data() + size_t(o.base) * 4;
    for (uint32_t r = 0; r < p.run_count; ++r) {
        const vlampfmt::Run& q = view_.runs[p.first_run + r];
        memcpy(b, rgba + size_t(q.first) * 4, size_t(q.count) * 4);
        b += size_t(q.count) * 4;
    }
}

void LampLight::set(const float* strength) {
    if (!ok()) return;
    bool any = false;
    for (int s = 0; s < lightstyle::kStyles; ++s) {
        const float v = strength[s] * 12.f + 0.5f;
        const uint8_t l = static_cast<uint8_t>(v < 0.f ? 0.f : v > 255.f ? 255.f : v);
        if (l == level_[s]) continue;
        level_[s] = l;
        lampmath::scaled(math(), static_cast<float>(l) / 12.f, &table_[size_t(s) * 256]);
        any = true;
    }
    if (!any) return;
    stale_count_ = 0;
    for (uint32_t i = 0; i < stale_.size(); ++i) {
        const vlampfmt::Patch& p = view_.patches[i];
        stale_[i] = places_[i].gpu && stale(p.styles, p.style_count, &made_[size_t(i) * vlampfmt::kMaxStyles]);
        stale_count_ += stale_[i];
    }
    for (uint32_t i = 0; i < prop_stale_.size(); ++i) {
        const vlampfmt::PropPatch& p = view_.props[i];
        prop_stale_[i] = prop_places_[i].gpu && stale(p.styles, p.style_count, &prop_made_[size_t(i) * vlampfmt::kMaxStyles]);
        stale_count_ += prop_stale_[i];
    }
}

void LampLight::queue(uint32_t item, uint32_t colors) {
    uint8_t& s = item & kPropItem ? prop_stale_[item & ~kPropItem] : stale_[item];
    if (s != 1) return;
    s = 2;
    work_.push_back(item);
    work_colors_ += colors;
}

void LampLight::seen(const uint32_t* chunks, uint32_t chunk_count, const uint32_t* props, uint32_t prop_count, const uint32_t* more, uint32_t more_count) {
    if (!stale_count_) {
        first_ = false;  // every lamp dark: the pages are right as they came
        return;
    }
    const uint64_t t0 = plat::now_us();
    work_.clear();
    work_colors_ = 0;
    const auto size_of = [&](uint32_t item) {
        if (item & kPropItem) return view_.props[item & ~kPropItem].lit;
        return uint32_t(view_.patches[item].w) * view_.patches[item].h;
    };
    if (first_) {
        for (uint32_t i = 0; i < stale_.size(); ++i) queue(i, size_of(i));
        for (uint32_t i = 0; i < prop_stale_.size(); ++i) queue(i | kPropItem, size_of(i | kPropItem));
    } else {
        for (uint32_t k = 0; k < chunk_count; ++k)
            for (uint32_t j = chunk_first_[chunks[k]]; j < chunk_first_[chunks[k] + 1]; ++j) queue(chunk_patches_[j], size_of(chunk_patches_[j]));
        const auto prop = [&](uint32_t instance) {
            if (!reaches_prop(instance)) return;
            const uint32_t i = static_cast<uint32_t>(prop_of_[instance]) | kPropItem;
            queue(i, size_of(i));
        };
        for (uint32_t k = 0; k < prop_count; ++k) prop(props[k]);
        for (uint32_t k = 0; k < more_count; ++k) prop(more[k]);
    }
    if (work_.empty()) return;
    // As many as there is time for, in the order they were seen (the nearest chunks first).
    uint32_t n = static_cast<uint32_t>(work_.size()), colors = work_colors_;
    const uint32_t limit = first_ ? work_colors_ : kColorsAFrame > work_colors_ / 3 ? kColorsAFrame : work_colors_ / 3;
    if (work_colors_ > limit) {
        colors = 0;
        for (n = 0; n < work_.size() && colors < limit; ++n) colors += size_of(work_[n]);
        for (uint32_t k = n; k < work_.size(); ++k) (work_[k] & kPropItem ? prop_stale_[work_[k] & ~kPropItem] : stale_[work_[k]]) = 1;
    }
    if (jobs_) jobs_->parallel_for(static_cast<int>(n), &LampLight::work, this);
    else
        for (uint32_t k = 0; k < n; ++k) work(this, static_cast<int>(k), 0);
    for (uint32_t k = 0; k < n; ++k) {
        const bool prop = (work_[k] & kPropItem) != 0;
        (prop ? prop_stale_[work_[k] & ~kPropItem] : stale_[work_[k]]) = 0;
        ++(prop ? stats_.props : stats_.patches);
    }
    stale_count_ -= n;
    const float ms = (plat::now_us() - t0) / 1000.f;
    if (first_) {
        LOGI("lamps: %u lightmaps and props (%u colours) lit in %.1f ms", n, colors, ms);
        first_ = false;
        stats_ = Stats();
        return;
    }
    ++stats_.frames;
    stats_.colors += colors;
    stats_.ms += ms;
    if (ms > stats_.ms_max) stats_.ms_max = ms;
}

void LampLight::work(void* self, int index, int worker) {
    (void)worker;
    LampLight& l = *static_cast<LampLight*>(self);
    const uint32_t item = l.work_[static_cast<size_t>(index)];
    if (item & kPropItem) l.make_prop(item & ~kPropItem);
    else l.make_patch(item);
}

// The styles that are not dark, where their light starts, and their tables.
int LampLight::tables(const uint8_t* styles, int n, const uint8_t* first, uint32_t bytes, const uint8_t** light, const uint32_t** table) const {
    int k = 0;
    for (int s = 0; s < n; ++s) {
        if (!level_[styles[s]]) continue;
        light[k] = first + size_t(bytes) * static_cast<size_t>(s);
        table[k++] = &table_[size_t(styles[s]) * 256];
    }
    return k;
}

void LampLight::make_patch(uint32_t i) {
    const vlampfmt::Patch& p = view_.patches[i];
    const Place& o = places_[i];
    const uint8_t* light[vlampfmt::kMaxStyles];
    const uint32_t* table[vlampfmt::kMaxStyles];
    const uint32_t row = p.w * 3u;
    const int k = tables(p.styles, p.style_count, view_.light[p.first_light], row * p.h, light, table);
    for (int s = 0; s < p.style_count; ++s) made_[size_t(i) * vlampfmt::kMaxStyles + static_cast<size_t>(s)] = level_[p.styles[s]];
    // A row at a time in the CPU's own memory: the GPU's is not cached. The border texels beside the
    // lightmap's own sides repeat them (the pages are read filtered).
    uint8_t line[(4096 + 2) * 3];
    const bool left = p.edges & vlampfmt::kLeft, right = p.edges & vlampfmt::kRight;
    const uint8_t* b = base_.data() + o.base;
    uint8_t* to = o.gpu + size_t(p.y) * o.stride + size_t(p.x) * 3 - (left ? 3 : 0);
    const size_t bytes = row + (left ? 3u : 0u) + (right ? 3u : 0u);
    for (uint32_t y = 0; y < p.h; ++y, to += o.stride, b += row) {
        uint8_t* out = line + 3;
        lampmath::relight(math(), b, light, table, k, row, out);
        if (left) memcpy(line, out, 3);
        if (right) memcpy(out + row, out + row - 3, 3);
        const uint8_t* from = left ? line : out;
        memcpy(to, from, bytes);
        if (y == 0 && (p.edges & vlampfmt::kTop)) memcpy(to - o.stride, from, bytes);
        if (y + 1u == p.h && (p.edges & vlampfmt::kBottom)) memcpy(to + o.stride, from, bytes);
        for (int s = 0; s < k; ++s) light[s] += row;
    }
}

void LampLight::make_prop(uint32_t i) {
    const vlampfmt::PropPatch& p = view_.props[i];
    const PropPlace& o = prop_places_[i];
    const uint8_t* light[vlampfmt::kMaxStyles];
    const uint32_t* table[vlampfmt::kMaxStyles];
    const int k = tables(p.styles, p.style_count, view_.light[p.first_light], p.lit * 3, light, table);
    for (int s = 0; s < p.style_count; ++s) prop_made_[size_t(i) * vlampfmt::kMaxStyles + static_cast<size_t>(s)] = level_[p.styles[s]];
    const lampmath::Tables& t = math();
    const uint8_t* b = prop_base_.data() + size_t(o.base) * 4;
    for (uint32_t r = 0; r < p.run_count; ++r) {
        const vlampfmt::Run& q = view_.runs[p.first_run + r];
        uint32_t* to = reinterpret_cast<uint32_t*>(o.gpu) + q.first;
        for (uint32_t v = 0; v < q.count; ++v, b += 4) {
            uint8_t c[4] = {b[0], b[1], b[2], b[3]};
            for (int a = 0; a < 3; ++a) {
                uint32_t x = 0;
                for (int s = 0; s < k; ++s) x += table[s][*light[s]++];
                if (x) c[a] = t.encode(t.linear[c[a]] + x);
            }
            memcpy(to + v, c, 4);
        }
    }
}

void LampLight::light_at(const float p[3], const coll::World& world, float cube[6][3]) {
    if (!ok()) return;
    float add[6][3] = {};
    bool any = false;
    for (uint32_t i = 0; i < view_.header->lamps.count; ++i) {
        const vlampfmt::Lamp& l = view_.lamps[i];
        if (!level_[l.style]) continue;
        const float strength = static_cast<float>(level_[l.style]) / 12.f;
        float d[3] = {l.pos[0] - p[0], l.pos[1] - p[1], l.pos[2] - p[2]}, dist;
        const float much = strength * lampmath::arrives(l, d, &dist);
        float most = l.rgb[0] > l.rgb[1] ? l.rgb[0] : l.rgb[1];
        most = l.rgb[2] > most ? l.rgb[2] : most;
        if (much <= 0.f || (l.type != 0 && most * much < 0.0002f)) continue;  // [Bin] r_worldlightmin
        // What it sees: by cells of 32, the world does not move.
        const int cx = static_cast<int>(floorf(p[0] / 32.f)), cy = static_cast<int>(floorf(p[1] / 32.f)), cz = static_cast<int>(floorf(p[2] / 32.f));
        uint32_t key = ((i + 1) * 0x9E3779B1u) ^ (static_cast<uint32_t>(cx & 0x7FF) << 21 | static_cast<uint32_t>(cy & 0x7FF) << 10 | static_cast<uint32_t>(cz & 0x3FF));
        key = (key ^ key >> 16) * 0x85EBCA6Bu;  // well mixed: one bit of it is not kept
        key = (key ^ key >> 13) * 0xC2B2AE35u;
        key ^= key >> 16;
        uint32_t& cell = sight_[key % kSights];
        uint32_t known = __atomic_load_n(&cell, __ATOMIC_RELAXED);
        if (known >> 1 != (key & 0x7FFFFFFFu) || !known) {
            bool sees = dist <= 8.f;
            if (!sees) {
                const float back = 8.f / dist;
                const float to[3] = {l.pos[0] - (l.pos[0] - p[0]) * back, l.pos[1] - (l.pos[1] - p[1]) * back, l.pos[2] - (l.pos[2] - p[2]) * back};
                sees = world.clear(p, to, 0x4481);
            }
            known = key << 1 | (sees ? 1u : 0u);
            __atomic_store_n(&cell, known, __ATOMIC_RELAXED);
        }
        if (!(known & 1u)) continue;
        for (int f = 0; f < 6; ++f) {
            const float c = (f & 1 ? -1.f : 1.f) * d[f / 2];
            if (c <= 0.f) continue;
            for (int a = 0; a < 3; ++a) add[f][a] += l.rgb[a] * much * c;
        }
        any = true;
    }
    if (!any) return;
    for (int f = 0; f < 6; ++f)
        for (int a = 0; a < 3; ++a) {
            if (add[f][a] <= 0.f) continue;
            const float v = powf(powf(cube[f][a], 2.2f) + add[f][a] * view_.header->exposure, 1.f / 2.2f);
            cube[f][a] = v > 2.f ? 2.f : v;  // as a byte would hold it
        }
}

}  // namespace render
