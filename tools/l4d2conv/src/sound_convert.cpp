// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "sound_convert.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>

#include "kv.h"
#include "vsnd_format.h"

namespace sndc {

namespace {

uint16_t u16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | p[1] << 8); }
uint32_t u32(const uint8_t* p) { return static_cast<uint32_t>(p[0] | p[1] << 8 | p[2] << 16 | static_cast<uint32_t>(p[3]) << 24); }

std::string lower(std::string s) {
    for (char& c : s) c = c == '\\' ? '/' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// [SDK] soundflags.h: the named sound levels; "SNDLVL_<n>dB" otherwise.
float soundlevel(std::string v) {
    v = lower(v);
    while (!v.empty() && std::isspace(static_cast<unsigned char>(v.back()))) v.pop_back();
    while (!v.empty() && std::isspace(static_cast<unsigned char>(v.front()))) v.erase(0, 1);
    if (v == "sndlvl_none") return 0;
    if (v == "sndlvl_idle") return 60;
    if (v == "sndlvl_static") return 66;
    if (v == "sndlvl_norm") return 75;
    if (v == "sndlvl_talking") return 80;
    if (v == "sndlvl_gunfire") return 140;
    if (v.compare(0, 7, "sndlvl_") == 0) return static_cast<float>(std::atof(v.c_str() + 7));
    return static_cast<float>(std::atof(v.c_str()));
}
float named(std::string v, float def) {
    v = lower(v);
    while (!v.empty() && std::isspace(static_cast<unsigned char>(v.front()))) v.erase(0, 1);
    if (v.compare(0, 8, "vol_norm") == 0) return 1.f;
    if (v.compare(0, 10, "pitch_norm") == 0) return 100.f;
    if (v.compare(0, 9, "pitch_low") == 0) return 95.f;
    if (v.compare(0, 10, "pitch_high") == 0) return 120.f;
    if (v.empty()) return def;
    return static_cast<float>(std::atof(v.c_str()));
}
// "a" or "a, b" (any of the named constants).
void range(std::string_view sv, float def, float out[2], bool level) {
    std::string s(sv);
    if (s.empty()) {
        out[0] = out[1] = def;
        return;
    }
    const size_t c = s.find(',');
    const std::string a = s.substr(0, c), b = c == std::string::npos ? a : s.substr(c + 1);
    out[0] = level ? soundlevel(a) : named(a, def);
    out[1] = level ? soundlevel(b) : named(b, def);
}
// A wave as the scripts spell it ("^)weapons/x.wav"): its path under sound/, and what the characters
// before it say.
std::string wave_path(std::string spelled, uint32_t* flags = nullptr) {
    while (!spelled.empty() && std::strchr(")^*#@<>!?&~`+%(", spelled[0])) {
        if (flags && spelled[0] == ')') *flags |= vsnd::WAVE_SPATIAL_STEREO;
        if (flags && spelled[0] == '#') *flags |= vsnd::WAVE_MUSIC;
        spelled.erase(0, 1);
    }
    return lower(spelled);
}
uint8_t channel(std::string_view sv) {
    const std::string v = lower(std::string(sv));
    static const char* names[] = {"chan_auto", "chan_weapon", "chan_voice", "chan_item", "chan_body", "chan_stream", "chan_static", "chan_voice2"};
    for (uint8_t i = 0; i < 8; ++i)
        if (v == names[i]) return i;
    return vsnd::CHAN_AUTO;
}

}  // namespace

bool decode_wav(const std::vector<uint8_t>& b, Pcm* out, std::string* err) {
    auto fail = [&](const char* w) {
        if (err) *err = w;
        return false;
    };
    *out = Pcm();
    if (b.size() < 12 || std::memcmp(b.data(), "RIFF", 4) != 0 || std::memcmp(b.data() + 8, "WAVE", 4) != 0) return fail("not a RIFF WAVE");
    const uint8_t* fmt = nullptr;
    uint32_t fmt_len = 0;
    const uint8_t* data = nullptr;
    uint32_t data_len = 0;
    int32_t cue = -1, smpl = -1;
    for (size_t p = 12; p + 8 <= b.size();) {
        const uint32_t len = u32(&b[p + 4]);
        const size_t body = p + 8;
        const uint32_t avail = static_cast<uint32_t>(std::min<size_t>(len, b.size() - body));
        if (!std::memcmp(&b[p], "fmt ", 4)) {
            fmt = &b[body];
            fmt_len = avail;
        } else if (!std::memcmp(&b[p], "data", 4)) {
            data = &b[body];
            data_len = avail;
        } else if (!std::memcmp(&b[p], "cue ", 4) && avail >= 28 && u32(&b[body]) > 0) {
            cue = static_cast<int32_t>(u32(&b[body + 4 + 20]));  // the first cue's sample offset
        } else if (!std::memcmp(&b[p], "smpl", 4) && avail >= 60 && u32(&b[body + 28]) > 0) {
            smpl = static_cast<int32_t>(u32(&b[body + 36 + 8]));  // the first loop's start
        }
        p = body + len + (len & 1);
    }
    if (!fmt || fmt_len < 16 || !data) return fail("no fmt or data chunk");
    const uint16_t tag = u16(fmt), ch = u16(fmt + 2), bits = u16(fmt + 14), align = u16(fmt + 12);
    out->rate = u32(fmt + 4);
    out->channels = ch;
    if (ch < 1 || ch > 2 || out->rate == 0) return fail("unsupported channel count or rate");
    if (tag == 1 && bits == 16) {
        out->samples.resize(data_len / 2);
        for (size_t i = 0; i < out->samples.size(); ++i) out->samples[i] = static_cast<int16_t>(u16(data + i * 2));
    } else if (tag == 1 && bits == 8) {
        out->samples.resize(data_len);
        for (size_t i = 0; i < data_len; ++i) out->samples[i] = static_cast<int16_t>((static_cast<int>(data[i]) - 128) << 8);
    } else if (tag == 2) {
        // Microsoft ADPCM: per block and channel a predictor, delta and two samples, then
        // 4-bit codes (high nibble first, channels interleaved).
        if (fmt_len < 22) return fail("short ADPCM fmt");
        const uint16_t per_block = u16(fmt + 18), ncoef = u16(fmt + 20);
        if (fmt_len < 22u + ncoef * 4u || ncoef == 0 || align == 0 || per_block < 2) return fail("bad ADPCM fmt");
        std::vector<int> c1(ncoef), c2(ncoef);
        for (int i = 0; i < ncoef; ++i) {
            c1[i] = static_cast<int16_t>(u16(fmt + 22 + i * 4));
            c2[i] = static_cast<int16_t>(u16(fmt + 24 + i * 4));
        }
        static const int adapt[16] = {230, 230, 230, 230, 307, 409, 512, 614, 768, 614, 512, 409, 307, 230, 230, 230};
        for (uint32_t off = 0; off + 7u * ch <= data_len; off += align) {
            const uint8_t* blk = data + off;
            const uint32_t blen = std::min<uint32_t>(align, data_len - off);
            int pred[2], delta[2], s1[2], s2[2];
            for (int k = 0; k < ch; ++k) {
                pred[k] = std::min<int>(blk[k], ncoef - 1);
                delta[k] = static_cast<int16_t>(u16(blk + ch + k * 2));
                s1[k] = static_cast<int16_t>(u16(blk + ch * 3 + k * 2));
                s2[k] = static_cast<int16_t>(u16(blk + ch * 5 + k * 2));
            }
            for (int k = 0; k < ch; ++k) out->samples.push_back(static_cast<int16_t>(s2[k]));
            for (int k = 0; k < ch; ++k) out->samples.push_back(static_cast<int16_t>(s1[k]));
            uint32_t frames = 2;
            int k = 0;
            for (uint32_t i = 7u * ch; i < blen && frames < per_block; ++i) {
                for (int h = 0; h < 2; ++h) {
                    const int nib = h == 0 ? blk[i] >> 4 : blk[i] & 15;
                    const int sn = nib >= 8 ? nib - 16 : nib;
                    int v = (s1[k] * c1[pred[k]] + s2[k] * c2[pred[k]]) / 256 + sn * delta[k];
                    v = std::max(-32768, std::min(32767, v));
                    s2[k] = s1[k];
                    s1[k] = v;
                    delta[k] = std::max(16, adapt[nib] * delta[k] / 256);
                    out->samples.push_back(static_cast<int16_t>(v));
                    if (++k == ch) {
                        k = 0;
                        ++frames;
                    }
                }
            }
        }
    } else if (tag == 0x55) {
        return fail("MP3 in a WAVE container (not decoded)");
    } else {
        return fail("unsupported WAVE format");
    }
    const int32_t frames = static_cast<int32_t>(out->samples.size() / ch);
    out->samples.resize(static_cast<size_t>(frames) * ch);
    const int32_t loop = cue >= 0 ? cue : smpl;
    out->loop_start = loop >= 0 && loop < frames ? loop : -1;
    return true;
}

bool convert(const gamefs::GameFS& fs, const std::vector<std::string>& names, Result* out, std::string* err) {
    {   // (what the caller set stays; v1.0.1: until then the progress was never told)
        Result fresh;
        fresh.to = out->to;
        fresh.progress = std::move(out->progress);
        *out = std::move(fresh);
    }
    std::ostream* const to = out->to;
    std::vector<uint8_t> mb;
    if (!fs.read("scripts/game_sounds_manifest.txt", mb)) {
        if (err) *err = "no scripts/game_sounds_manifest.txt";
        return false;
    }
    // [Data] the manifest's files in order; the first definition of a name is kept [Ours].
    std::vector<std::unique_ptr<kv::Document>> docs;
    std::map<std::string, const kv::Node*> entries;
    std::map<std::string, bool> preload;  // entry -> from a "preload_file"
    try {
        auto m = std::make_unique<kv::Document>(kv::parse(std::string(mb.begin(), mb.end())));
        const kv::Node* root = m->root.children.empty() ? nullptr : &m->root.children[0];
        for (size_t i = 0; root && i < root->children.size(); ++i) {
            const kv::Node& f = root->children[i];
            std::vector<uint8_t> sb;
            if (!fs.read(std::string(f.value), sb)) {
                out->warnings.push_back("manifest lists " + std::string(f.value) + ", not found");
                continue;
            }
            try {
                auto d = std::make_unique<kv::Document>(kv::parse(std::string(sb.begin(), sb.end())));
                for (const kv::Node& e : d->root.children)
                    if (e.is_block && entries.emplace(lower(std::string(e.key)), &e).second)
                        preload[lower(std::string(e.key))] = kv::iequals(f.key, "preload_file");
                docs.push_back(std::move(d));
            } catch (const std::exception& ex) {
                out->warnings.push_back(std::string(f.value) + ": " + ex.what());
            }
        }
        docs.push_back(std::move(m));
    } catch (const std::exception& ex) {
        if (err) *err = std::string("manifest: ") + ex.what();
        return false;
    }

    std::vector<char> strings{'\0'};
    std::map<std::string, uint32_t> str_at;
    auto add_str = [&](const std::string& s) {
        auto it = str_at.find(s);
        if (it != str_at.end()) return it->second;
        const uint32_t o = static_cast<uint32_t>(strings.size());
        strings.insert(strings.end(), s.begin(), s.end());
        strings.push_back('\0');
        return str_at[s] = o;
    };
    std::vector<vsnd::Wave> waves;
    uint64_t sample_count = 0, samples_at = 0;  // samples_at: where they begin in the stream
    std::map<std::string, int> wave_index;
    // A wave by its script spelling: index into waves, -1 if unusable.
    auto wave = [&](const std::string& spelled) -> int {
        uint32_t flags = 0;
        const std::string path = wave_path(spelled, &flags);
        auto it = wave_index.find(path);
        if (it != wave_index.end()) return it->second;
        std::vector<uint8_t> wb;
        Pcm pcm;
        std::string e;
        int idx = -1;
        if (!fs.read("sound/" + path, wb)) {
            out->warnings.push_back("wave sound/" + path + " not found");
        } else if (!decode_wav(wb, &pcm, &e)) {
            out->warnings.push_back("wave sound/" + path + ": " + e);
        } else {
            vsnd::Wave w{};
            w.name = add_str(path);
            w.rate = pcm.rate;
            w.channels = pcm.channels;
            w.frames = static_cast<uint32_t>(pcm.samples.size() / pcm.channels);
            w.loop_start = pcm.loop_start;
            w.first = static_cast<uint32_t>(sample_count);
            w.flags = flags;
            if (to) to->write(reinterpret_cast<const char*>(pcm.samples.data()), static_cast<std::streamsize>(pcm.samples.size() * sizeof(int16_t)));
            else out->samples.insert(out->samples.end(), pcm.samples.begin(), pcm.samples.end());
            sample_count += pcm.samples.size();
            idx = static_cast<int>(waves.size());
            waves.push_back(w);
            if (out->progress && waves.size() % 500 == 0) out->progress(static_cast<int>(waves.size()), static_cast<size_t>(sample_count * 2));
        }
        return wave_index[path] = idx;
    };

    std::map<std::string, vsnd::Script> scripts;  // by lower-case name (sorted)
    std::vector<std::vector<int>> script_waves;
    std::map<std::string, std::vector<int>> pending;
    std::map<std::string, std::string> queue_of;
    // [Data] infected waves spell "$gender": the game puts in the speaker's "male" or
    // "female"; such a script becomes "<name>@male" and "<name>@female".
    // v0.65.0 and "$survivor" the speaker's name: "<name>@gambler" and so on.
    static const char* const kGender = "$gender", *const kSurvivor = "$survivor";
    static const char* const kSurvivors[] = {"gambler", "producer", "coach", "mechanic", "namvet", "teengirl", "biker", "manager"};
    std::vector<std::pair<std::string, std::string>> todo;  // (name as asked, who speaks or "")
    // Music queues the next track ([Data] GameData MusicAutoQueue): follow the chain.
    std::vector<std::string> all = names;
    for (size_t i = 0; i < all.size(); ++i) {
        auto e = entries.find(lower(all[i]));
        if (e == entries.end()) continue;
        if (const kv::Node* gd = e->second->find("GameData")) {
            const std::string q(gd->get("MusicAutoQueue"));
            if (!q.empty() && std::find(all.begin(), all.end(), q) == all.end()) all.push_back(q);
        }
    }
    for (const std::string& name : all) {
        auto e = entries.find(lower(name));
        auto spells = [&](const char* what) {
            if (e != entries.end())
                for (const kv::Node& c : e->second->children) {
                    if (c.value.find(what) != std::string_view::npos) return true;
                    for (const kv::Node& w : c.children)
                        if (w.value.find(what) != std::string_view::npos) return true;
                }
            return false;
        };
        if (spells(kGender)) {
            todo.push_back({name, "male"});
            todo.push_back({name, "female"});
        } else if (spells(kSurvivor)) {
            for (const char* who : kSurvivors) todo.push_back({name, who});
        } else {
            todo.push_back({name, ""});
        }
    }
    // What each of them is made of; no wave is read for that.
    struct Plan {
        std::string name, key, queue;
        vsnd::Script script{};
        std::vector<std::string> waves;  // as the script spells them, for this speaker
    };
    std::vector<Plan> plans;
    std::set<std::string> planned;
    for (const auto& [name, speaker] : todo) {
        // A bare wave's script name drops its prefix characters ("(ambient/x.wav" ->
        // "ambient/x.wav"); the wave itself keeps them for its flags.
        std::string bare = lower(name);
        if (bare.size() > 4 && bare.compare(bare.size() - 4, 4, ".wav") == 0)
            while (!bare.empty() && std::strchr(")^*#@<>!?&~`+%(", bare[0])) bare.erase(0, 1);
        const std::string key = bare + (speaker.empty() ? "" : "@" + speaker);
        if (!planned.insert(key).second) continue;
        plans.push_back({name, key, {}, {}, {}});
        vsnd::Script& s = plans.back().script;
        std::vector<std::string>& ws = plans.back().waves;
        auto gwave = [&](std::string w) {
            for (const char* what : {kGender, kSurvivor}) {
                const size_t g = w.find(what);
                if (g != std::string::npos) w.replace(g, std::strlen(what), speaker);
            }
            return w;
        };
        auto e = entries.find(lower(name));
        if (e != entries.end()) {
            const kv::Node& n = *e->second;
            s.channel = channel(n.get("channel"));
            if (preload[e->first]) s.flags |= vsnd::SCRIPT_PRELOAD;
            if (const kv::Node* gd = n.find("GameData")) {
                s.fade_out = static_cast<float>(std::atof(std::string(gd->get("MusicFadeOut", "0")).c_str()));
                plans.back().queue = lower(std::string(gd->get("MusicAutoQueue")));
            }
            range(n.get("volume"), 1.f, s.volume, false);
            range(n.get("pitch"), 100.f, s.pitch, false);
            const std::string_view lvl = n.get("soundlevel");
            if (lvl.empty()) s.soundlevel[0] = s.soundlevel[1] = 75.f;  // [SDK] SNDLVL_NORM
            else range(lvl, 75.f, s.soundlevel, true);
            for (const kv::Node& c : n.children) {
                if (kv::iequals(c.key, "wave")) ws.push_back(gwave(std::string(c.value)));
                if (kv::iequals(c.key, "rndwave"))
                    for (const kv::Node& w : c.children)
                        if (kv::iequals(w.key, "wave")) ws.push_back(gwave(std::string(w.value)));
            }
        } else if (key.size() > 4 && (key.compare(key.size() - 4, 4, ".wav") == 0)) {
            // A bare wave (ambient_generic's message can name one): [SDK] defaults.
            s.channel = vsnd::CHAN_AUTO;
            s.volume[0] = s.volume[1] = 1.f;
            s.pitch[0] = s.pitch[1] = 100.f;
            s.soundlevel[0] = s.soundlevel[1] = 75.f;
            ws.push_back(name);
        } else {
            out->warnings.push_back("sound " + name + " is not in the sound scripts");
            plans.pop_back();
        }
    }
    if (to) {
        // The most the tables can take, laid out as below: every wave that is there counts as usable.
        std::set<std::string> said;
        std::map<std::string, bool> there;
        uint64_t text = 1, count = 0, used = 0;
        auto say = [&](const std::string& s) {
            if (said.insert(s).second) text += s.size() + 1;
        };
        for (const Plan& p : plans) {
            uint64_t n = 0;
            for (const std::string& w : p.waves) {
                const std::string path = wave_path(w);
                auto it = there.find(path);
                if (it == there.end()) it = there.emplace(path, fs.exists("sound/" + path)).first;
                if (!it->second) continue;
                say(path);
                ++n;
            }
            if (!n) continue;
            say(p.key);
            ++count;
            used += n;
        }
        for (const uint64_t n : {uint64_t(sizeof(vsnd::Header)), text, count * sizeof(vsnd::Script), used * sizeof(vsnd::Wave)})
            samples_at = (samples_at + n + vmapfmt::kSectionAlign - 1) / vmapfmt::kSectionAlign * vmapfmt::kSectionAlign;
        const std::vector<char> room(static_cast<size_t>(samples_at), 0);
        to->write(room.data(), static_cast<std::streamsize>(room.size()));
    }
    for (Plan& p : plans) {
        std::vector<int> ws;
        for (const std::string& w : p.waves) ws.push_back(wave(w));
        if (to && !*to) {
            if (err) *err = "the sound bank could not be written";
            return false;
        }
        if (samples_at + sample_count * sizeof(int16_t) > 0xFFFFFFF0ull) {
            if (err) *err = "sound bank over 4 GB";
            return false;
        }
        ws.erase(std::remove(ws.begin(), ws.end(), -1), ws.end());
        if (ws.empty()) {
            out->warnings.push_back("sound " + p.name + ": no usable wave");
            continue;
        }
        if (!p.queue.empty()) queue_of[p.key] = p.queue;
        p.script.name = add_str(p.key);
        scripts[p.key] = p.script;
        pending[p.key] = ws;
    }
    // Each script's waves, contiguous.
    std::vector<vsnd::Wave> ordered;
    std::vector<vsnd::Script> list;
    std::map<std::string, uint32_t> index_of;
    for (auto& kvp : scripts) index_of[kvp.first] = static_cast<uint32_t>(index_of.size());
    for (auto& kvp : scripts) {
        vsnd::Script s = kvp.second;
        s.auto_queue = vsnd::kNone;
        auto q = queue_of.find(kvp.first);
        if (q != queue_of.end() && index_of.count(q->second)) s.auto_queue = index_of[q->second];
        s.wave_first = static_cast<uint32_t>(ordered.size());
        s.wave_count = static_cast<uint32_t>(pending[kvp.first].size());
        for (int w : pending[kvp.first]) ordered.push_back(waves[static_cast<size_t>(w)]);
        list.push_back(s);
    }

    // Layout: header, strings, scripts, waves, samples (each 16-byte aligned).
    std::vector<uint8_t>& b = out->vsnd;
    b.assign(sizeof(vsnd::Header), 0);
    auto put = [&](const void* p, size_t n, size_t count) {
        while (b.size() % vmapfmt::kSectionAlign) b.push_back(0);
        vsnd::Section s{count ? static_cast<uint32_t>(b.size()) : 0u, static_cast<uint32_t>(count)};
        const uint8_t* q = static_cast<const uint8_t*>(p);
        b.insert(b.end(), q, q + n);
        return s;
    };
    vsnd::Header h{};
    std::memcpy(h.magic, vsnd::kMagic, 4);
    h.version = vsnd::kVersion;
    h.strings = put(strings.data(), strings.size(), strings.size());
    h.scripts = put(list.data(), list.size() * sizeof(vsnd::Script), list.size());
    h.waves = put(ordered.data(), ordered.size() * sizeof(vsnd::Wave), ordered.size());
    while (b.size() % vmapfmt::kSectionAlign) b.push_back(0);
    if (to) {
        if (b.size() > samples_at) {  // (cannot be)
            if (err) *err = "the sound bank's tables do not fit before its samples";
            return false;
        }
        b.resize(static_cast<size_t>(samples_at), 0);
    }
    h.samples = {sample_count ? static_cast<uint32_t>(b.size()) : 0u, static_cast<uint32_t>(sample_count)};
    uint64_t total = b.size() + sample_count * sizeof(int16_t);
    std::vector<int16_t> pad;  // whole samples
    while (total % vmapfmt::kSectionAlign) pad.push_back(0), total += 2;
    if (total > 0xFFFFFFFFull) {
        if (err) *err = "sound bank over 4 GB";
        return false;
    }
    h.file_size = static_cast<uint32_t>(total);
    std::memcpy(b.data(), &h, sizeof h);
    out->scripts = static_cast<int>(list.size());
    out->waves = static_cast<int>(waves.size());
    out->sample_bytes = static_cast<size_t>(sample_count + pad.size()) * 2;
    if (!to) {
        out->samples.insert(out->samples.end(), pad.begin(), pad.end());
        return true;
    }
    to->write(reinterpret_cast<const char*>(pad.data()), static_cast<std::streamsize>(pad.size() * sizeof(int16_t)));
    to->seekp(0);
    to->write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
    to->flush();
    if (*to) return true;
    if (err) *err = "the sound bank could not be written";
    return false;
}

bool music_table(const gamefs::GameFS& fs, std::string* text, std::vector<std::string>* names, std::string* err) {
    text->clear();
    if (names) names->clear();
    std::vector<uint8_t> mb;
    if (!fs.read("scripts/game_sounds_manifest.txt", mb)) {
        if (err) *err = "no scripts/game_sounds_manifest.txt";
        return false;
    }
    // A value without what separates the fields.
    auto plain = [](std::string_view v) {
        std::string s(v);
        for (char& c : s)
            if (c == '\t' || c == '\r' || c == '\n') c = ' ';
        while (!s.empty() && s.front() == ' ') s.erase(0, 1);
        while (!s.empty() && s.back() == ' ') s.pop_back();
        return s;
    };
    *text = "# sndconv: how the game's pieces of music follow each other ([Data] the sound scripts' GameData)\n";
    std::map<std::string, bool> seen;  // [Ours] the first of a name counts, as in convert()
    try {
        const kv::Document m = kv::parse(std::string(mb.begin(), mb.end()));
        const kv::Node* root = m.root.children.empty() ? nullptr : &m.root.children[0];
        for (size_t i = 0; root && i < root->children.size(); ++i) {
            std::vector<uint8_t> sb;
            if (!fs.read(std::string(root->children[i].value), sb)) continue;
            kv::Document d;
            try {
                d = kv::parse(std::string(sb.begin(), sb.end()));
            } catch (const std::exception&) {
                continue;  // (convert() says which)
            }
            for (const kv::Node& n : d.root.children) {
                if (!n.is_block || !seen.emplace(lower(std::string(n.key)), true).second) continue;
                const kv::Node* gd = n.find("GameData");
                bool music = false;
                if (gd)
                    for (const kv::Node& c : gd->children) music = music || (c.key.size() > 5 && kv::iequals(c.key.substr(0, 5), "Music"));
                if (!music) continue;
                std::string line = plain(n.key);
                auto field = [&](const char* as, const char* key) {
                    const std::string v = plain(gd->get(key));
                    if (!v.empty()) line += std::string("\t") + as + "=" + v;
                };
                field("track", "MusicTrack");
                field("queue", "MusicAutoQueue");
                field("tagtrack", "MusicTagTrack");
                field("block", "MusicBlockTrackList");
                field("duck", "MusicDuckTrackList");
                field("stop", "MusicStopTrackList");
                field("priority", "MusicPriority");
                field("div", "MusicMasterDivTags");
                field("index", "MusicTagIndex");
                field("tagdelay", "MusicTagDelay");
                field("tagmult", "MusicTagDelayMult");
                field("delay", "MusicDelayTime");
                field("fade", "MusicFadeOut");
                if (const kv::Node* tags = gd->find("MusicMasterTags")) {
                    std::string list;
                    for (const kv::Node& t : tags->children)
                        if (!t.is_block) list += (list.empty() ? "" : ",") + plain(t.value);
                    if (!list.empty()) line += "\ttags=" + list;
                }
                std::string is;
                auto flag = [&](const char* key, const char* what, const char* as) {
                    if (gd->get(key).find(what) != std::string_view::npos) is += (is.empty() ? "" : ",") + std::string(as);
                };
                flag("MusicMaster", "PLAY_TO_END", "to_end");
                flag("MusicParameters", "AFTER_DEATH", "after_death");
                flag("MusicParameters", "AFTER_MISSION_END", "after_end");
                // [Bin] such a wave is never started.
                std::string wave = lower(std::string(n.get("wave")));
                while (!wave.empty() && std::strchr(")^*#@<>!?&~`+%(", wave[0])) wave.erase(0, 1);
                for (char& c : wave) c = c == '\\' ? '/' : c;
                if (wave == "common/null.wav") is += (is.empty() ? "" : ",") + std::string("silent");
                if (!is.empty()) line += "\tis=" + is;
                *text += line + "\n";
                if (names) names->push_back(std::string(n.key));
            }
        }
    } catch (const std::exception& ex) {
        if (err) *err = std::string("manifest: ") + ex.what();
        return false;
    }
    return true;
}

bool Result::write(std::ostream& o) const {
    o.write(reinterpret_cast<const char*>(vsnd.data()), static_cast<std::streamsize>(vsnd.size()));
    const char* p = reinterpret_cast<const char*>(samples.data());
    size_t left = samples.size() * sizeof(int16_t);
    while (left && o) {  // in pieces: some streams take at most 2 GB per write
        const size_t n = left < (size_t(64) << 20) ? left : (size_t(64) << 20);
        o.write(p, static_cast<std::streamsize>(n));
        p += n;
        left -= n;
    }
    return static_cast<bool>(o);
}

}  // namespace sndc
