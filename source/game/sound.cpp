// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Task 26: see sound.h.
#include "sound.h"

#ifdef __vita__
#include <psp2/io/fcntl.h>
#endif

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>

namespace snd {

namespace {

constexpr uint32_t kStreamBytes = 2048u * 1024u;     // [Ours] longer waves stream (music, long one-shots)
constexpr uint32_t kCacheBudget = 12u * 1024u * 1024u;  // [Ours] on-demand waves kept in memory
constexpr int kMaxStreams = 10;  // v0.66.0: the music's tracks overlap (0.7 MB each while it plays)
constexpr uint32_t kChunk = 16384;                   // frames read per refill

inline float clampf(float x, float a, float b) { return x < a ? a : x > b ? b : x; }

}  // namespace

namespace {
// [Bin engine.dll] the loss in dB over distance every sound has besides its level's fall-off
// (snd_foliage_db_loss 4 dB per 1200 units), snd_gain_min and snd_gain_max.
constexpr float kLossPerUnit = 1.f / 1200.f * 4.f * 0.05f;
constexpr float kGainMin = 0.01f;
constexpr float kCompFrom = 0.5f;  // gains over this are compressed towards 1

struct Curve {
    float mult = 0, p = 2.5f, y = 0;
};
Curve curve(float soundlevel) {
    Curve c;
    if (soundlevel <= 0.f) return c;  // 0: heard everywhere
    c.mult = powf(10.f, (60.f - soundlevel) / 20.f) / 36.f;  // snd_refdb 60, snd_refdist 36
    const int l = static_cast<int>(soundlevel);
    if (l > 90) c.p = 2.5f - static_cast<float>(l - 90) * 1.7f * 0.02f;
    c.y = 1.f / (powf(kCompFrom, c.p) * (1.f - kCompFrom));
    return c;
}
float curve_gain(const Curve& c, float dist) {
    if (c.mult <= 0.f) return 1.f;
    const float rel = dist * c.mult * powf(10.f, dist * kLossPerUnit);
    float g = rel > 0.1f ? 1.f / rel : 10.f;
    if (g > kCompFrom) g = 1.f - 1.f / (c.y * powf(g, c.p));
    if (g < kGainMin) {
        g = kGainMin * (2.f - rel * kGainMin);
        if (g <= 0.f) g = 0.001f;
    }
    return g;
}
}  // namespace

// [Bin engine.dll] the gain of a sound `dist` units away at `soundlevel` dB. v0.65.0: with the
// engine's compression (2 : 1 near full volume), its extra loss over distance and its floor,
// where it was 1 / distance alone.
float distance_gain(float soundlevel, float dist) { return curve_gain(curve(soundlevel), dist); }

void Sounds::set_level(Voice& v, float soundlevel) {
    v.soundlevel = soundlevel;
    const Curve c = curve(soundlevel);
    v.mult = c.mult;
    v.comp_p = c.p;
    v.comp_y = c.y;
}

Sounds::~Sounds() {
    for (Clip& c : clips_) free(c.data);
    if (f_) fclose(f_);
    for (Extra& e : extra_)
        if (e.f) fclose(e.f);
#ifdef __vita__
    if (fd_ >= 0) sceIoClose(fd_);
    for (Extra& e : extra_)
        if (e.fd >= 0) sceIoClose(e.fd);
#endif
}

bool Sounds::open(const char* path, const char** err) {
    static const char* dummy;
    if (!err) err = &dummy;
    FILE* f = fopen(path, "rb");
    if (!f) return (*err = "no file (run sndconv)", false);
    vsnd::Header h;
    if (fread(&h, sizeof h, 1, f) != 1 || memcmp(h.magic, vsnd::kMagic, 4) != 0 || h.version != vsnd::kVersion) {
        fclose(f);
        return (*err = "not a vsnd bank of this version (reconvert with sndconv)", false);
    }
    // The tables are everything before the samples.
    const uint32_t tables = h.samples.count ? h.samples.offset : h.file_size;
    if (tables < sizeof h || tables > h.file_size) {
        fclose(f);
        return (*err = "bad layout", false);
    }
    table_.resize(tables);
    fseek(f, 0, SEEK_SET);
    if (fread(table_.data(), 1, tables, f) != tables) {
        fclose(f);
        return (*err = "short read", false);
    }
    const uint8_t* b = table_.data();
    const vsnd::Header* hh = reinterpret_cast<const vsnd::Header*>(b);
    v_ = vsnd::View();
    if (!vsnd::detail::sec(b, tables, hh->strings, &v_.strings) || !vsnd::detail::sec(b, tables, hh->scripts, &v_.scripts) ||
        !vsnd::detail::sec(b, tables, hh->waves, &v_.waves) || hh->strings.count == 0 || v_.strings[hh->strings.count - 1] != 0) {
        fclose(f);
        return (*err = "bad tables", false);
    }
    v_.strings_size = hh->strings.count;
    for (uint32_t i = 0; i < hh->scripts.count; ++i) {
        const vsnd::Script& s = v_.scripts[i];
        if (s.name >= v_.strings_size || s.wave_first > hh->waves.count || s.wave_count > hh->waves.count - s.wave_first) {
            fclose(f);
            return (*err = "bad script", false);
        }
    }
    for (uint32_t i = 0; i < hh->waves.count; ++i) {
        const vsnd::Wave& w = v_.waves[i];
        if (w.channels < 1 || w.channels > 2 || w.rate == 0 || w.first > hh->samples.count ||
            uint64_t(w.frames) * w.channels > hh->samples.count - w.first || w.loop_start >= int32_t(w.frames)) {
            fclose(f);
            return (*err = "bad wave", false);
        }
    }
    v_.header = hh;
    samples_offset_ = h.samples.offset;
    f_ = f;
#ifdef __vita__
    // v0.43: the bank passes 2 GB with the voice lines; newlib's fseek takes a 32-bit long, so
    // waves are read with sceIoPread's 64-bit offset.
    if (fd_ >= 0) sceIoClose(fd_);
    fd_ = sceIoOpen(path, SCE_O_RDONLY, 0);
#endif
    clips_.assign(hh->waves.count, Clip());
    streams_.assign(kMaxStreams, Stream());
    return true;
}

bool Sounds::add(const char* path, const char** err) {
    static const char* dummy;
    if (!err) err = &dummy;
    if (!f_) return (*err = "no first bank", false);
    Sounds o;  // reads and checks the file like the first
    if (!o.open(path, err)) return false;
    const vsnd::View &a = v_, &b = o.v_;
    // The merged tables: both string blocks, the scripts sorted by name together, then both
    // wave lists (the second's after the first's).
    struct Ref { const char* name; uint32_t i; bool second; };
    std::vector<Ref> refs;
    for (uint32_t i = 0; i < a.header->scripts.count; ++i) refs.push_back({a.str(a.scripts[i].name), i, false});
    for (uint32_t i = 0; i < b.header->scripts.count; ++i) {
        const char* n = b.str(b.scripts[i].name);
        if (a.find(n) < 0) refs.push_back({n, i, true});
    }
    std::sort(refs.begin(), refs.end(), [](const Ref& x, const Ref& y) { return strcmp(x.name, y.name) < 0; });
    std::vector<uint32_t> to_a(a.header->scripts.count, vsnd::kNone), to_b(b.header->scripts.count, vsnd::kNone);
    for (uint32_t k = 0; k < refs.size(); ++k) (refs[k].second ? to_b : to_a)[refs[k].i] = k;
    const uint32_t wa = a.header->waves.count, wb = b.header->waves.count;
    const uint32_t sa = (a.strings_size + 3u) & ~3u, sb = (b.strings_size + 3u) & ~3u;
    vsnd::Header h = *a.header;
    h.strings = {static_cast<uint32_t>(sizeof h), sa + sb};
    h.scripts = {h.strings.offset + h.strings.count, static_cast<uint32_t>(refs.size())};
    h.waves = {h.scripts.offset + h.scripts.count * static_cast<uint32_t>(sizeof(vsnd::Script)), wa + wb};
    std::vector<uint8_t> t(h.waves.offset + size_t(h.waves.count) * sizeof(vsnd::Wave), 0);
    memcpy(t.data(), &h, sizeof h);
    memcpy(t.data() + h.strings.offset, a.strings, a.strings_size);
    memcpy(t.data() + h.strings.offset + sa, b.strings, b.strings_size);
    for (uint32_t k = 0; k < refs.size(); ++k) {
        const bool second = refs[k].second;
        vsnd::Script s = (second ? b : a).scripts[refs[k].i];
        if (second) s.name += sa, s.wave_first += wa;
        if (s.auto_queue != vsnd::kNone) {
            // A track of the second bank may queue one the first has.
            if (!second) s.auto_queue = to_a[s.auto_queue];
            else if (to_b[s.auto_queue] != vsnd::kNone) s.auto_queue = to_b[s.auto_queue];
            else s.auto_queue = to_a[static_cast<size_t>(a.find(b.str(b.scripts[s.auto_queue].name)))];
        }
        memcpy(t.data() + h.scripts.offset + size_t(k) * sizeof s, &s, sizeof s);
    }
    if (wa) memcpy(t.data() + h.waves.offset, a.waves, size_t(wa) * sizeof(vsnd::Wave));
    for (uint32_t i = 0; i < wb; ++i) {
        vsnd::Wave w = b.waves[i];
        w.name += sa;
        memcpy(t.data() + h.waves.offset + size_t(wa + i) * sizeof w, &w, sizeof w);
    }
    // The mixer and loader threads may already run (no voice plays yet): swap under their locks.
    std::lock_guard<plat::Mutex> l(m_);
    std::lock_guard<plat::Mutex> fl(fm_);
    Extra e;
    e.samples_offset = o.samples_offset_;
    e.first_wave = wa;
    e.f = o.f_;
    e.fd = o.fd_;
    extra_.push_back(e);
    o.f_ = nullptr;
    o.fd_ = -1;
    table_.swap(t);
    const uint8_t* p = table_.data();
    v_.header = reinterpret_cast<const vsnd::Header*>(p);
    v_.strings = reinterpret_cast<const char*>(p + h.strings.offset);
    v_.strings_size = h.strings.count;
    v_.scripts = reinterpret_cast<const vsnd::Script*>(p + h.scripts.offset);
    v_.waves = reinterpret_cast<const vsnd::Wave*>(p + h.waves.offset);
    for (const int i : loaded_) free(clips_[static_cast<size_t>(i)].data);
    clips_.assign(h.waves.count, Clip());
    wanted_.clear();
    loaded_.clear();
    return true;
}

uint32_t Sounds::precache(const char* const* names, size_t count) {
    if (!f_) return 0;
    std::vector<uint8_t> want(clips_.size(), 0);
    for (size_t i = 0; i < count; ++i) {
        const int si = v_.find(names[i]);
        if (si < 0) continue;
        const vsnd::Script& s = v_.scripts[si];
        if (!(s.flags & vsnd::SCRIPT_PRELOAD)) continue;
        for (uint32_t k = 0; k < s.wave_count; ++k) {
            const vsnd::Wave& w = v_.waves[s.wave_first + k];
            if (uint64_t(w.frames) * w.channels * 2u <= kStreamBytes) want[s.wave_first + k] = 1;
        }
    }
    {
        // Drop the resident waves no longer wanted (those playing stay until the next precache).
        std::lock_guard<plat::Mutex> l(m_);
        for (size_t i = 0; i < clips_.size(); ++i) {
            Clip& c = clips_[i];
            if (!count && c.failed && !c.users) c = Clip();  // v0.66.6 it may be read the next time
            if (!c.resident && (count || !c.ready)) continue;
            if (want[i]) { want[i] = 0; continue; }  // already in
            if (c.users) continue;
            drop(static_cast<int>(i));
        }
    }
    for (size_t i = 0; i < want.size(); ++i) {
        if (!want[i]) continue;
        const vsnd::Wave& w = v_.waves[i];
        const uint32_t n = w.frames * w.channels;
        int16_t* d = static_cast<int16_t*>(malloc(size_t(n) * 2u));
        if (!d || !read_wave(static_cast<int>(i), 0, w.frames, d)) {
            free(d);
            continue;
        }
        std::lock_guard<plat::Mutex> l(m_);
        Clip& c = clips_[i];
        if (c.ready) {  // the loader got it meanwhile: keep its copy, now resident
            free(d);
            if (!c.resident) {
                st_.cache_bytes -= c.samples * 2u;
                st_.resident_bytes += c.samples * 2u;
                c.resident = true;
            }
            continue;
        }
        c.data = d;
        c.samples = n;
        c.ready = c.resident = true;
        c.failed = false;
        list(static_cast<int>(i));
        st_.resident_bytes += n * 2u;
    }
    std::lock_guard<plat::Mutex> l(m_);
    return st_.resident_bytes;
}

// The room for it first, and apart: when memory is short, asking for it drops clips (give_back, on this very
// thread), and those leave loaded_ meanwhile.
void Sounds::list(int clip) {
    if (loaded_.size() == loaded_.capacity()) {
        std::vector<int> more;
        more.reserve(loaded_.size() * 2 + 256);
        more.assign(loaded_.begin(), loaded_.end());
        loaded_.swap(more);
    }
    loaded_.push_back(clip);
}

int Sounds::oldest(bool resident) const {
    int lru = -1;
    for (const int i : loaded_) {
        const Clip& o = clips_[i];
        if (o.ready && o.resident == resident && !o.users && (lru < 0 || o.last_use < clips_[lru].last_use)) lru = i;
    }
    return lru;
}

size_t Sounds::drop(int clip) {
    Clip& c = clips_[clip];
    const uint32_t bytes = c.samples * 2u;
    free(c.data);
    (c.resident ? st_.resident_bytes : st_.cache_bytes) -= bytes;
    c = Clip();
    for (int& i : loaded_)
        if (i == clip) {
            i = loaded_.back();
            loaded_.pop_back();
            break;
        }
    return bytes;
}

size_t Sounds::give_back(size_t need, bool* busy) {
    std::unique_lock<plat::Mutex> l(m_, std::try_to_lock);
    *busy = !l.owns_lock();
    size_t got = 0;
    for (int kept = 0; kept < 2 && !*busy; ++kept)
        while (got < need) {
            const int i = oldest(kept != 0);
            if (i < 0) break;
            got += drop(i);
        }
    return got;
}

bool Sounds::read_wave(int wave, uint32_t frame, uint32_t frames, int16_t* out) {
    std::lock_guard<plat::Mutex> fl(fm_);
    const vsnd::Wave& w = v_.waves[wave];
    const Extra* bank = nullptr;  // the last bank whose waves start at or before it
    for (const Extra& x : extra_)
        if (static_cast<uint32_t>(wave) >= x.first_wave) bank = &x;
    const uint64_t off = (bank ? bank->samples_offset : samples_offset_) + (uint64_t(w.first) + uint64_t(frame) * w.channels) * 2u;
    const size_t bytes = size_t(frames) * w.channels * 2u;
#ifdef __vita__
    const int fd = bank ? bank->fd : fd_;
    if (fd >= 0) return sceIoPread(fd, out, bytes, static_cast<SceOff>(off)) == static_cast<int>(bytes);
    if (off > 0x7fffffffu) return false;
#endif
    FILE* f = bank ? bank->f : f_;
    if (fseeko(f, static_cast<off_t>(off), SEEK_SET) != 0) return false;
    return fread(out, 1, bytes, f) == bytes;
}

void Sounds::gains(Voice& v) const {
    const float mix = mixers_ ? mixers_->factor(v.match.mix) : 1.f;
    if (!v.placed) {
        v.tl = v.tr = v.volume * mix;
        return;
    }
    const float d[3] = {v.pos[0] - lpos_[0], v.pos[1] - lpos_[1], v.pos[2] - lpos_[2]};
    const float dist = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    Curve c;
    c.mult = v.mult;
    c.p = v.comp_p;
    c.y = v.comp_y;
    const float g = v.volume * mix * curve_gain(c, dist);
    // Pan [Ours]: centred both sides at the gain; to the side the far ear falls to 0.
    const float dot = dist > 1e-3f ? (d[0] * lright_[0] + d[1] * lright_[1] + d[2] * lright_[2]) / dist : 0.f;
    v.tl = g * clampf(1.f - dot, 0.f, 1.f);
    v.tr = g * clampf(1.f + dot, 0.f, 1.f);
}

void Sounds::release(Voice& v) {
    if (v.stream >= 0) streams_[v.stream] = Stream();
    else if (v.wave >= 0 && clips_[v.wave].users > 0) --clips_[v.wave].users;
    v = Voice();
}

int Sounds::start_voice(int script, int wave, const PlayParams& p, float vol, float lvl, float pitch) {
    const vsnd::Script& s = v_.scripts[script];
    const vsnd::Wave& w = v_.waves[wave];
    const int chan = p.channel >= 0 ? p.channel : s.channel;
    // [SDK] a sound on an entity's channel replaces the one playing there (not CHAN_AUTO).
    if (p.entity >= 0 && chan != vsnd::CHAN_AUTO)
        for (Voice& o : voices_)
            if (o.id && o.entity == p.entity && o.channel == chan) release(o);
    // v0.65.0 [Bin engine.dll] at most snd_max_same_sounds (4) voices play one wave, 3 of them on
    // the weapon channel; one more takes the place of the quietest, then of the one nearest its
    // end. Static-channel sounds (ambients, music) are not counted.
    if (chan != vsnd::CHAN_STATIC) {
        int same = 0;
        Voice* q = nullptr;
        float qv = 1e9f;
        double qleft = 0;
        for (Voice& o : voices_) {
            if (!o.id || o.wave != wave || o.done || o.music || o.channel == vsnd::CHAN_STATIC) continue;
            ++same;
            const float vol = (o.tl + o.tr) * o.fade;
            const double left = o.stream >= 0 || w.loop_start >= 0 ? 1e18 : double(w.frames) - o.t;
            if (!q || vol < qv || (vol == qv && left < qleft)) {
                q = &o;
                qv = vol;
                qleft = left;
            }
        }
        if (q && same >= (chan == vsnd::CHAN_WEAPON ? 3 : 4)) release(*q);
    }
    Voice* v = nullptr;
    for (Voice& o : voices_)
        if (!o.id) {
            v = &o;
            break;
        }
    if (!v) {
        // Full: take the quietest voice that is not music [Ours].
        float q = 1e9f;
        for (Voice& o : voices_)
            if (!o.music && (o.tl + o.tr) * o.fade < q) {
                q = (o.tl + o.tr) * o.fade;
                v = &o;
            }
        if (!v) return 0;
        release(*v);
    }
    const bool stream = uint64_t(w.frames) * w.channels * 2u > kStreamBytes;
    int si = -1;
    if (stream) {
        for (int k = 0; k < kMaxStreams; ++k)
            if (streams_[k].cap == 0) {
                si = k;
                break;
            }
        if (si < 0) return 0;
        Stream& st = streams_[si];
        st.cap = w.rate * 4u;  // four seconds (rides out card stalls while a map loads)
        st.ring.assign(size_t(st.cap) * w.channels, 0);
        if (++serial_ == 0) serial_ = 1;
        st.serial = serial_;
    }
    v->id = next_id_++;
    if (next_id_ <= 0) next_id_ = 1;
    v->script = script;
    v->wave = wave;
    v->entity = p.entity;
    v->channel = chan;
    v->placed = p.pos != nullptr;
    if (p.pos) memcpy(v->pos, p.pos, sizeof v->pos);
    v->volume = v->own = vol;
    set_level(*v, lvl);
    if (mixers_) {
        MixSource ms;
        ms.wave = v_.str(w.name);
        ms.wave_id = wave;
        ms.classname = p.classname ? p.classname : "";
        ms.local_player = p.local_player;
        ms.channel = chan;
        ms.soundlevel = lvl;
        v->match = mixers_->match(ms);
        const float lv = mixers_->level(v->match.mix);
        // [Bin engine.dll] the group's level factor on the whole-dB sound level, for fall-off
        // only (0, "everywhere", stays 0).
        if (lvl > 0.f && lv != 1.f) set_level(*v, static_cast<float>(static_cast<int>(static_cast<float>(static_cast<int>(lvl)) * lv)));
    }
    v->step = double(w.rate) * pitch / 100.0 / kRate;
    v->stream = si;
    v->held = p.held;
    v->music = p.music;
    if (!stream) {
        Clip& c = clips_[wave];
        ++c.users;
        c.last_use = ++tick_;
        if (!c.ready && !c.failed && !c.wanted) {
            c.wanted = true;
            wanted_.push_back(wave);
        }
    }
    gains(*v);
    v->gl = v->tl;
    v->gr = v->tr;
    return v->id;
}

int Sounds::play(const char* name, const PlayParams& p) {
    if (!f_) return 0;
    int si = -1;
    if (p.gender) {
        char g[192];
        snprintf(g, sizeof g, "%s@%s", name, p.gender);
        si = v_.find(g);
    }
    if (si < 0) si = v_.find(name);
    if (si < 0) {
        std::lock_guard<plat::Mutex> l(m_);
        ++st_.missing;
        if (unknown_.size() < 64 && std::find(unknown_.begin(), unknown_.end(), name) == unknown_.end()) unknown_.push_back(name);
        return 0;
    }
    std::lock_guard<plat::Mutex> l(m_);
    const vsnd::Script& s = v_.scripts[si];
    auto rnd = [&]() {
        rng_ ^= rng_ << 13;
        rng_ ^= rng_ >> 17;
        rng_ ^= rng_ << 5;
        return float(rng_ >> 8) * (1.f / 16777216.f);
    };
    // [SDK] rndwave: one of the waves at random.
    uint32_t k = s.wave_count > 1 ? uint32_t(rnd() * float(s.wave_count)) : 0;
    if (k >= s.wave_count) k = s.wave_count - 1;
    const float vol = p.exact_volume ? p.volume : (s.volume[0] + (s.volume[1] - s.volume[0]) * rnd()) * p.volume;
    const float lvl = p.soundlevel >= 0.f ? p.soundlevel : s.soundlevel[0] + (s.soundlevel[1] - s.soundlevel[0]) * rnd();
    const float pitch = p.pitch > 0.f ? p.pitch : s.pitch[0] + (s.pitch[1] - s.pitch[0]) * rnd();
    return start_voice(si, int(s.wave_first + k), p, vol, lvl, pitch);
}

bool Sounds::loops(const char* name) const {
    const int si = f_ ? v_.find(name) : -1;
    return si >= 0 && v_.scripts[si].wave_count && v_.waves[v_.scripts[si].wave_first].loop_start >= 0;
}

std::string Sounds::next_unknown() {
    std::lock_guard<plat::Mutex> l(m_);
    return unknown_told_ < unknown_.size() ? unknown_[unknown_told_++] : std::string();
}

void Sounds::move(int id, const float pos[3]) {
    std::lock_guard<plat::Mutex> l(m_);
    for (Voice& v : voices_)
        if (v.id == id && v.placed) {
            memcpy(v.pos, pos, sizeof v.pos);
            gains(v);
        }
}

void Sounds::set_volume(int id, float volume) {
    std::lock_guard<plat::Mutex> l(m_);
    for (Voice& v : voices_)
        if (v.id == id) {
            v.volume = volume;
            gains(v);
        }
}

void Sounds::set_share(int id, float share) {
    std::lock_guard<plat::Mutex> l(m_);
    for (Voice& v : voices_)
        if (v.id == id) {
            v.volume = v.own * share;
            gains(v);
        }
}

void Sounds::stop(int id, float fade) {
    std::lock_guard<plat::Mutex> l(m_);
    for (Voice& v : voices_)
        if (v.id == id) {
            if (fade > 0.f && !v.held) v.fade_rate = 1.f / (fade * kRate);
            else release(v);
        }
}

void Sounds::go(int id) {
    std::lock_guard<plat::Mutex> l(m_);
    for (Voice& v : voices_)
        if (v.id == id && v.held) {
            v.held = false;
            gains(v);
            v.gl = v.tl;
            v.gr = v.tr;
        }
}

bool Sounds::clock(int id, Clock* out) const {
    std::lock_guard<plat::Mutex> l(m_);
    for (const Voice& v : voices_) {
        if (!id || v.id != id) continue;
        const vsnd::Wave& w = v_.waves[v.wave];
        const double rate = v.step * kRate;  // wave frames a second
        out->length = rate > 0 ? w.frames / rate : 0.0;
        out->loops = w.loop_start >= 0;
        out->played = v.begun && rate > 0 ? (static_cast<double>(v.turned) + v.t) / rate : -1.0;
        return true;
    }
    return false;
}

bool Sounds::playing(int id) const {
    std::lock_guard<plat::Mutex> l(m_);
    for (const Voice& v : voices_)
        if (v.id == id) return true;
    return false;
}

void Sounds::set_listener(const float pos[3], const float right[3]) {
    std::lock_guard<plat::Mutex> l(m_);
    memcpy(lpos_, pos, sizeof lpos_);
    memcpy(lright_, right, sizeof lright_);
    for (Voice& v : voices_)
        if (v.id && v.placed) gains(v);
}

bool Sounds::known(const char* name) const { return v_.find(name) >= 0; }

void Sounds::set_layer(const char* name, float amount) {
    std::lock_guard<plat::Mutex> l(m_);
    if (mixers_) mixers_->set_layer(name, amount);
}

void Sounds::update(double now) {
    {
        std::lock_guard<plat::Mutex> l(m_);
        // v0.65.0 the mix layers and the groups' solo change every playing voice's level.
        if (mixers_ && mixers_->ready()) {
            group_vol_.assign(mixers_->group_count(), 0.f);
            for (const Voice& v : voices_) {
                if (!v.id || v.done) continue;
                const float vol = (v.tl > v.tr ? v.tl : v.tr) * v.fade;
                for (int k = 0; k < v.match.count; ++k) group_vol_[static_cast<size_t>(v.match.groups[k])] += vol;
            }
            mixers_->update(group_vol_.data(), now);
            for (Voice& v : voices_)
                if (v.id) gains(v);
        }
    }
}

void Sounds::mix(int16_t* out, int frames) {
    static float acc[2 * 2048];
    if (frames > 2048) frames = 2048;
    memset(acc, 0, sizeof(float) * 2 * size_t(frames));
    {
        int active = 0, waiting = 0, streams = 0;
        for (Voice& v : voices_) {
            // v1.0.1 for one voice at a time: whoever starts or moves a sound meanwhile waits a tenth of a
            // millisecond at most, not for the whole mix.
            std::lock_guard<plat::Mutex> l(m_);
            if (!v.id) continue;
            ++active;
            if (v.held) continue;
            const vsnd::Wave& w = v_.waves[v.wave];
            const int ch = int(w.channels);
            const int16_t* data = nullptr;
            Stream* st = nullptr;
            if (v.stream >= 0) {
                st = &streams_[v.stream];
                ++streams;
                if (st->written == 0) {
                    ++waiting;
                    continue;
                }
            } else {
                Clip& c = clips_[v.wave];
                if (c.failed) {
                    release(v);
                    continue;
                }
                if (!c.ready) {
                    ++waiting;
                    continue;
                }
                data = c.data;
                c.last_use = tick_;
            }
            v.begun = true;
            const float dl = (v.tl - v.gl) / float(frames), dr = (v.tr - v.gr) / float(frames);
            // v0.49 hardware fix: the position in 32.32 fixed point and the stream ring index
            // carried along, so no doubles or 64-bit divides (a library call on the Vita's
            // cores) per sample; the thread report had audio_out at 41-56% of a core. [Ours]
            constexpr double kOne = 4294967296.0;
            constexpr float kInvOne = 1.f / 4294967296.f;
            uint64_t pos = uint64_t(v.t * kOne);
            const uint64_t stepq = uint64_t(v.step * kOne);
            float gl = v.gl, gr = v.gr, fade = v.fade;
            const float fade_rate = v.fade_rate;
            if (data) {
                const uint32_t nf = w.frames;
                for (int i = 0; i < frames;) {
                    const uint32_t i0 = uint32_t(pos >> 32);
                    if (i0 >= nf) {  // past the end: loop back, or finished
                        if (w.loop_start >= 0 && uint32_t(w.loop_start) < nf) {
                            pos -= uint64_t(nf - uint32_t(w.loop_start)) << 32;
                            v.turned += nf - uint32_t(w.loop_start);
                            continue;
                        }
                        v.done = true;
                        break;
                    }
                    uint32_t i1 = i0 + 1;  // the next frame: the loop start after the last
                    if (i1 >= nf) {
                        if (w.loop_start < 0) {
                            v.done = true;
                            break;
                        }
                        i1 = uint32_t(w.loop_start);
                    }
                    const float fr = float(uint32_t(pos)) * kInvOne;
                    const float g0 = gl * fade, g1 = gr * fade;
                    if (ch == 1) {
                        const float s0 = data[i0], smp = s0 + (float(data[i1]) - s0) * fr;
                        acc[2 * i] += smp * g0;
                        acc[2 * i + 1] += smp * g1;
                    } else {
                        const int16_t* d = data + size_t(i0) * 2;
                        const int16_t* e = data + size_t(i1) * 2;
                        const float l0 = d[0], r0 = d[1];
                        acc[2 * i] += (l0 + (float(e[0]) - l0) * fr) * g0;
                        acc[2 * i + 1] += (r0 + (float(e[1]) - r0) * fr) * g1;
                    }
                    gl += dl;
                    gr += dr;
                    pos += stepq;
                    if (fade_rate > 0.f) {
                        fade -= fade_rate;
                        if (fade <= 0.f) {
                            v.done = true;
                            break;
                        }
                    }
                    ++i;
                }
            } else {
                const uint32_t cap = st->cap;
                const int16_t* ring = st->ring.data();
                uint64_t last = pos >> 32;
                uint32_t ra = uint32_t(last % cap);  // once per voice
                for (int i = 0; i < frames; ++i) {
                    const uint64_t i0 = pos >> 32;
                    if (i0 + 1 >= st->end) {
                        v.done = true;
                        break;
                    }
                    if (i0 + 1 >= st->written) {
                        ++st_.underruns;
                        break;
                    }
                    ra += uint32_t(i0 - last);
                    last = i0;
                    while (ra >= cap) ra -= cap;
                    const uint32_t rb = ra + 1 == cap ? 0 : ra + 1;
                    const float fr = float(uint32_t(pos)) * kInvOne;
                    const float g0 = gl * fade, g1 = gr * fade;
                    if (ch == 1) {
                        const float s0 = ring[ra], smp = s0 + (float(ring[rb]) - s0) * fr;
                        acc[2 * i] += smp * g0;
                        acc[2 * i + 1] += smp * g1;
                    } else {
                        const float l0 = ring[2 * ra], r0 = ring[2 * ra + 1];
                        acc[2 * i] += (l0 + (float(ring[2 * rb]) - l0) * fr) * g0;
                        acc[2 * i + 1] += (r0 + (float(ring[2 * rb + 1]) - r0) * fr) * g1;
                    }
                    gl += dl;
                    gr += dr;
                    pos += stepq;
                    if (fade_rate > 0.f) {
                        fade -= fade_rate;
                        if (fade <= 0.f) {
                            v.done = true;
                            break;
                        }
                    }
                }
            }
            v.t = double(pos) / kOne;
            v.fade = fade;
            v.gl = v.tl;
            v.gr = v.tr;
            if (v.done) release(v);
        }
        std::lock_guard<plat::Mutex> l(m_);
        st_.voices = active;
        st_.waiting = waiting;
        st_.streams = streams;
        ++tick_;
    }
    if (Over* const o = over_.load()) o->over(acc, frames);
    for (int i = 0; i < 2 * frames; ++i) {
        const float s = acc[i];
        out[i] = int16_t(s > 32767.f ? 32767.f : s < -32768.f ? -32768.f : s);
    }
}

bool Sounds::service() {
    if (!f_) return false;
    bool did = false;
    // Streams: refill the free part of each ring.
    for (int k = 0; k < kMaxStreams; ++k) {
        int wave = -1;
        uint32_t src = 0, cap = 0, serial = 0;
        uint64_t written = 0, consumed = 0;
        {
            std::lock_guard<plat::Mutex> l(m_);
            const Stream& st = streams_[k];
            if (!st.cap || st.end != ~0ull) continue;
            for (const Voice& v : voices_)
                if (v.id && v.stream == k) {
                    wave = v.wave;
                    consumed = uint64_t(v.t);
                }
            if (wave < 0) continue;
            src = st.src;
            cap = st.cap;
            serial = st.serial;
            written = st.written;
        }
        const vsnd::Wave& w = v_.waves[wave];
        const uint64_t room = cap - (written - (consumed < written ? consumed : written));
        if (room < kChunk / 4) continue;
        const uint32_t ch = w.channels, left = src < w.frames ? w.frames - src : 0;
        uint32_t n = uint32_t(room > kChunk ? kChunk : room);
        bool ended = false;
        if (n >= left) n = left;
        if (refill_.size() < size_t(kChunk) * 2) refill_.resize(size_t(kChunk) * 2);
        if (n && !read_wave(wave, src, n, refill_.data())) n = 0;
        src += n;
        if (src >= w.frames) {
            if (w.loop_start >= 0) src = uint32_t(w.loop_start);
            else ended = true;
        }
        std::lock_guard<plat::Mutex> l(m_);
        Stream& st = streams_[k];
        if (st.serial != serial) continue;  // v1.0.1 released meanwhile, or another sound's by now
        const uint32_t at = uint32_t(st.written % st.cap), first = n < st.cap - at ? n : st.cap - at;
        memcpy(st.ring.data() + size_t(at) * ch, refill_.data(), size_t(first) * ch * 2);
        memcpy(st.ring.data(), refill_.data() + size_t(first) * ch, size_t(n - first) * ch * 2);
        st.written += n;
        st.src = src;
        if (ended) st.end = st.written;
        if (n || ended) did = true;  // (v1.0.1 not when the card gave nothing: it is asked again in a moment)
    }
    // One waiting clip.
    int want = -1;
    {
        std::lock_guard<plat::Mutex> l(m_);
        size_t looked = 0;
        while (want < 0 && looked < wanted_.size()) {
            const int i = wanted_[looked++];
            Clip& c = clips_[i];
            c.wanted = false;
            if (c.users && !c.ready && !c.failed) want = i;  // (else whoever asked has gone)
        }
        wanted_.erase(wanted_.begin(), wanted_.begin() + static_cast<std::ptrdiff_t>(looked));
    }
    if (want >= 0) {
        const vsnd::Wave& w = v_.waves[want];
        const uint32_t n = w.frames * w.channels;
        int16_t* d = static_cast<int16_t*>(malloc(size_t(n) * 2));
        const bool ok = d && read_wave(want, 0, w.frames, d);
        std::lock_guard<plat::Mutex> l(m_);
        Clip& c = clips_[want];
        if (c.ready) {  // v1.0.1 the map's preload got it meanwhile
            free(d);
        } else if (ok) {
            c.data = d;
            c.samples = n;
            c.ready = true;
            list(want);
            st_.cache_bytes += n * 2u;
            ++st_.loads;
        } else {
            free(d);
            c.failed = true;
        }
        // Over budget: drop the least recently used clips nobody plays.
        while (st_.cache_bytes > kCacheBudget) {
            const int lru = oldest(false);
            if (lru < 0) break;
            drop(lru);
        }
        did = true;
    }
    return did;
}

Stats Sounds::stats() const {
    std::lock_guard<plat::Mutex> l(m_);
    return st_;
}

}  // namespace snd
