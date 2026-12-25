// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "faces.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <set>
#include <sstream>

#include "kv.h"
#include "vface_format.h"

namespace faces {

using namespace vfacefmt;

namespace {
std::string lower(std::string s) {
    for (char& c : s) c = c == '\\' ? '/' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
template <class T>
T rd(const std::vector<uint8_t>& b, size_t o) {
    T v{};
    if (o + sizeof(T) <= b.size()) std::memcpy(&v, b.data() + o, sizeof(T));
    return v;
}
struct Out {
    std::vector<uint8_t> b;
    template <class T>
    Section put(const std::vector<T>& v) {
        while (b.size() & 3) b.push_back(0);
        Section s{static_cast<uint32_t>(v.empty() ? 0 : b.size()), static_cast<uint32_t>(v.size())};
        const uint8_t* p = reinterpret_cast<const uint8_t*>(v.data());
        b.insert(b.end(), p, p + v.size() * sizeof(T));
        return s;
    }
    template <class T>
    void raw(T v) {
        const uint8_t* p = reinterpret_cast<const uint8_t*>(&v);
        b.insert(b.end(), p, p + sizeof(T));
    }
    void str(const std::string& s) {
        const size_t n = std::min<size_t>(s.size(), 255);
        b.push_back(static_cast<uint8_t>(n));
        b.insert(b.end(), s.begin(), s.begin() + static_cast<long>(n));
    }
};
struct Strings {
    std::vector<char> b{'\0'};
    std::map<std::string, uint32_t> at;
    uint32_t add(const std::string& s) {
        auto it = at.find(s);
        if (it != at.end()) return it->second;
        const uint32_t o = static_cast<uint32_t>(b.size());
        b.insert(b.end(), s.begin(), s.end());
        b.push_back('\0');
        return at[s] = o;
    }
};

// Words of a line, quotes taken off.
std::vector<std::string> words(const std::string& line) {
    std::vector<std::string> w;
    for (size_t i = 0; i < line.size();) {
        if (std::isspace(static_cast<unsigned char>(line[i]))) {
            ++i;
            continue;
        }
        size_t e;
        if (line[i] == '"') {
            e = line.find('"', i + 1);
            if (e == std::string::npos) e = line.size();
            w.push_back(line.substr(i + 1, e - i - 1));
            i = e + 1;
        } else {
            for (e = i; e < line.size() && !std::isspace(static_cast<unsigned char>(line[e]));) ++e;
            w.push_back(line.substr(i, e - i));
            i = e;
        }
    }
    return w;
}

// [Data] an expressions/*.txt: "$keys" the controllers, "$hasweighting", then per expression its
// name, its code (a character or 0x number) and a value (and influence) per key.
struct Expression {
    std::string name;
    uint32_t code = 0;
    std::vector<FaceWeight> weights;
};
struct Controllers {
    std::vector<std::string> names;
    std::map<std::string, uint32_t> at;
    uint32_t add(const std::string& n) {
        const std::string k = lower(n);
        auto it = at.find(k);
        if (it != at.end()) return it->second;
        names.push_back(k);
        return at[k] = static_cast<uint32_t>(names.size() - 1);
    }
};
bool read_expressions(const gamefs::GameFS& fs, const std::string& path, Controllers* ctl, std::vector<Expression>* out) {
    std::vector<uint8_t> b;
    if (!fs.read(path, b)) return false;
    std::istringstream in(std::string(b.begin(), b.end()));
    std::vector<uint32_t> keys;
    bool weighted = false;
    for (std::string line; std::getline(in, line);) {
        const std::vector<std::string> w = words(line);
        if (w.empty()) continue;
        if (w[0] == "$keys") {
            for (size_t k = 1; k < w.size(); ++k) keys.push_back(ctl->add(w[k]));
        } else if (w[0] == "$hasweighting") {
            weighted = true;
        } else if (w[0][0] != '$' && w.size() >= 2 + keys.size() * (weighted ? 2 : 1)) {
            Expression e;
            e.name = lower(w[0]);
            e.code = w[1].compare(0, 2, "0x") == 0 ? static_cast<uint32_t>(std::strtoul(w[1].c_str(), nullptr, 16)) : static_cast<uint8_t>(w[1][0]);
            for (size_t k = 0; k < keys.size(); ++k) {
                FaceWeight f;
                f.controller = keys[k];
                f.weight = static_cast<float>(std::atof(w[2 + k * (weighted ? 2 : 1)].c_str()));
                f.influence = weighted ? static_cast<float>(std::atof(w[3 + k * 2].c_str())) : 1.f;
                if (f.weight != 0 || f.influence != 0) e.weights.push_back(f);
            }
            out->push_back(std::move(e));
        }
    }
    return true;
}

// The wave each sound script plays ([Data] the manifest's scripts; its first one).
class Waves {
public:
    explicit Waves(const gamefs::GameFS& fs) : fs_(fs) {
        std::vector<uint8_t> mb;
        if (!fs.read("scripts/game_sounds_manifest.txt", mb)) return;
        const kv::Document m = kv::parse(std::string(mb.begin(), mb.end()));
        if (m.root.children.empty()) return;
        for (const kv::Node& f : m.root.children[0].children) {
            std::vector<uint8_t> sb;
            if (!fs.read(std::string(f.value), sb)) continue;
            try {
                const kv::Document d = kv::parse(std::string(sb.begin(), sb.end()));
                for (const kv::Node& e : d.root.children) {
                    if (!e.is_block) continue;
                    std::string w;
                    for (const kv::Node& c : e.children) {
                        if (w.empty() && kv::iequals(c.key, "wave")) w = std::string(c.value);
                        if (w.empty() && kv::iequals(c.key, "rndwave"))
                            for (const kv::Node& q : c.children)
                                if (w.empty() && kv::iequals(q.key, "wave")) w = std::string(q.value);
                    }
                    by_name_.emplace(lower(std::string(e.key)), w);
                }
            } catch (const std::exception&) {  // sndc::convert reports it
            }
        }
    }
    const Sentence* get(const std::string& sound) {
        const std::string k = lower(sound);
        auto done = read_.find(k);
        if (done != read_.end()) return done->second.get();
        std::unique_ptr<Sentence>& s = read_[k];
        auto it = by_name_.find(k);
        std::string w = it != by_name_.end() ? it->second : k.size() > 4 && k.compare(k.size() - 4, 4, ".wav") == 0 ? k : "";
        while (!w.empty() && std::strchr(")^*#@<>!?&~`+%(", w[0])) w.erase(0, 1);
        std::vector<uint8_t> b;
        if (w.empty() || !fs_.read("sound/" + lower(w), b)) return nullptr;
        s = std::make_unique<Sentence>();
        if (!sentence(b, s.get())) s.reset();
        return s.get();
    }

private:
    const gamefs::GameFS& fs_;
    std::map<std::string, std::string> by_name_;
    std::map<std::string, std::unique_ptr<Sentence>> read_;
};
}  // namespace

bool sentence(const std::vector<uint8_t>& b, Sentence* out) {
    *out = Sentence();
    if (b.size() < 12 || std::memcmp(b.data(), "RIFF", 4) != 0) return false;
    std::string text;
    uint32_t rate = 0, align = 0, per_block = 0, data = 0;
    for (size_t p = 12; p + 8 <= b.size();) {
        const uint32_t len = rd<uint32_t>(b, p + 4);
        const size_t body = p + 8, n = std::min<size_t>(len, b.size() - body);
        if (!std::memcmp(&b[p], "fmt ", 4)) {
            rate = rd<uint32_t>(b, body + 4);
            align = rd<uint16_t>(b, body + 12);
            per_block = rd<uint16_t>(b, body) == 2 ? rd<uint16_t>(b, body + 18) : 1;
        } else if (!std::memcmp(&b[p], "data", 4)) {
            data = static_cast<uint32_t>(n);
        } else if (!std::memcmp(&b[p], "VDAT", 4)) {
            text.assign(reinterpret_cast<const char*>(&b[body]), n);
        }
        p = body + static_cast<size_t>(len) + (len & 1);
    }
    if (rate && align) out->length = static_cast<float>(data / align * per_block) / static_cast<float>(rate);
    std::istringstream in(text);
    std::string t;
    while (in >> t) {
        if (t == "PLAINTEXT") {  // a block of the spoken text: anything up to its "}" line
            std::string line;
            while (std::getline(in, line) && line.compare(0, 1, "}") != 0) {}
        } else if (t == "WORD") {  // WORD text start end { code name start end volume ... }
            while (in >> t && t != "{") {}
            while (in >> t && t != "}") {
                Sentence::Phoneme p;
                std::string name, start, end, volume;
                if (!(in >> name >> start >> end >> volume)) break;
                p.code = static_cast<uint32_t>(std::atoi(t.c_str()));
                p.start = static_cast<float>(std::atof(start.c_str()));
                p.end = static_cast<float>(std::atof(end.c_str()));
                out->phonemes.push_back(p);
            }
        } else if (t == "EMPHASIS") {
            in >> t;
            while (in >> t && t != "}") {
                std::string v;
                in >> v;
                out->emphasis.push_back({static_cast<float>(std::atof(t.c_str())), static_cast<float>(std::atof(v.c_str()))});
            }
        }
    }
    return true;
}

bool build_scenes(const gamefs::GameFS& fs, const std::vector<std::string>& names, const std::set<std::string>& map_scenes,
                  std::vector<uint8_t>* out, std::string* table, std::vector<std::string>* sounds, SceneStats* st,
                  std::vector<std::string>* warnings, std::string* err) {
    *st = SceneStats();
    std::vector<uint8_t> bytes;
    scenes::Image img;
    if (!fs.read("scenes/scenes.image", bytes) || !img.open(std::move(bytes))) {
        *err = "scenes/scenes.image is missing or of another version";
        return false;
    }
    Controllers ctl;
    std::vector<FaceSetting> settings;
    std::vector<FaceWeight> weights;
    auto setting = [&](const Expression& e) {
        settings.push_back({static_cast<uint32_t>(weights.size()), static_cast<uint32_t>(e.weights.size())});
        weights.insert(weights.end(), e.weights.begin(), e.weights.end());
        return static_cast<int32_t>(settings.size() - 1);
    };
    std::vector<FaceViseme> visemes;
    std::map<uint32_t, uint16_t> viseme_at;
    static const char* const kClasses[3] = {"phonemes", "phonemes_strong", "phonemes_weak"};
    for (int k = 0; k < 3; ++k) {
        std::vector<Expression> es;
        if (!read_expressions(fs, std::string("expressions/") + kClasses[k] + ".txt", &ctl, &es)) {
            if (k == 0) {
                *err = "expressions/phonemes.txt not found";
                return false;
            }
            continue;
        }
        for (const Expression& e : es) {
            auto it = viseme_at.emplace(e.code, static_cast<uint16_t>(visemes.size()));
            if (it.second) visemes.push_back({e.code, {-1, -1, -1}});
            int32_t& slot = visemes[it.first->second].setting[k];
            if (slot < 0) slot = setting(e);
        }
    }
    std::map<std::string, std::map<std::string, int32_t>> files;  // expression file -> name -> setting
    std::set<std::string> warned;
    auto warn = [&](const std::string& w) {
        if (warned.insert(w).second) warnings->push_back(w);
    };
    auto expression = [&](const std::string& file, const std::string& name) -> int32_t {
        const std::string f = lower(file);
        auto it = files.find(f);
        if (it == files.end()) {
            it = files.emplace(f, std::map<std::string, int32_t>()).first;
            std::vector<Expression> es;
            if (!read_expressions(fs, "expressions/" + f + ".txt", &ctl, &es)) warn("expressions/" + f + ".txt not found");
            for (const Expression& e : es)
                if (!it->second.count(e.name)) it->second[e.name] = setting(e);
        }
        auto n = it->second.find(lower(name));
        if (n != it->second.end()) return n->second;
        warn("expression \"" + name + "\" is not in " + f);
        return -1;
    };

    Waves waves(fs);
    Out blobs;
    std::vector<SceneRef> refs;
    std::map<uint32_t, uint32_t> sound_scene;  // sound crc -> scene crc
    std::set<std::string> seen, sound_set;
    *table = "// sndconv: per scene, its length / last speech (ms) and its sounds, each \"name@start ms@actor\"; for the maps' own scenes also \"=actor\" and \"!trigger@ms@actor\", -1 one the game does not have ([Data] scenes/scenes.image)\n";
    for (const std::string& sn : names) {
        const std::string key = lower(sn);
        if (!seen.insert(key).second) continue;
        scenes::Scene sc;
        std::string e;
        if (!img.find(sn, &sc, &e)) {
            if (!e.empty()) warn(sn + ": " + e);
            ++st->missing;
            if (map_scenes.count(key)) *table += "\"" + sn + "\" -1\n";
            continue;
        }
        ++st->scenes;
        const bool of_map = map_scenes.count(key) != 0;
        std::string line = "\"" + sn + "\" " + std::to_string(sc.ms) + "/" + std::to_string(sc.last_speech_ms);
        Out ev;
        uint16_t count = 0;
        const uint32_t crc = crc32(key.data(), key.size());
        std::vector<std::pair<float, std::string>> lines;
        auto word = [](std::string s) {  // the table's words end at a space
            for (char& c : s)
                if (std::isspace(static_cast<unsigned char>(c)) || c == '@') c = '_';
            return s;
        };
        auto trigger = [&](const scenes::Event& v, const std::string& actor) {  // [SDK] its parameter: which of the entity's outputs
            if (of_map && v.type == scenes::FIRETRIGGER)
                lines.push_back({v.start, "!" + std::to_string(std::atoi(v.param.c_str())) + "@" + std::to_string(std::lround(v.start * 1000.f)) +
                                              (actor.empty() ? std::string() : "@" + word(actor))});
        };
        for (const scenes::Event& v : sc.events) trigger(v, std::string());
        for (const scenes::Actor& a : sc.actors)
            if (of_map && (!a.events.empty() || sc.actors.size() == 1 || a.name == "Gambler")) lines.push_back({-1.f, "=" + word(a.name)});
        auto ramp = [&](const std::vector<scenes::Sample>& r) {
            ev.raw<uint8_t>(static_cast<uint8_t>(std::min<size_t>(r.size(), 255)));
            for (size_t k = 0; k < r.size() && k < 255; ++k) {
                ev.raw(r[k].time);
                ev.raw(r[k].value);
            }
        };
        for (size_t a = 0; a < sc.actors.size() && a < 255; ++a) {
            for (const scenes::Event& v : sc.actors[a].events) {
                trigger(v, sc.actors[a].name);
                auto head = [&](EventKind k) {
                    ev.raw<uint8_t>(k);
                    ev.raw<uint8_t>(static_cast<uint8_t>(a));
                    ev.raw(v.start);
                    ev.raw(v.end);
                    ++count;
                };
                if (v.type == scenes::EXPRESSION) {
                    const int32_t s = expression(v.param, v.param2);
                    if (s < 0) continue;
                    head(EV_EXPRESSION);
                    ev.raw(static_cast<uint32_t>(s));
                    ramp(v.ramp);
                } else if (v.type == scenes::GESTURE) {
                    if (v.param.empty() || lower(v.param) == "null") continue;
                    head(EV_GESTURE);
                    ev.str(v.param);
                    ramp(v.ramp);
                    const size_t n = v.playback.size() == v.original.size() ? std::min<size_t>(v.playback.size(), 255) : 0;
                    ev.raw<uint8_t>(static_cast<uint8_t>(n));
                    for (size_t k = 0; k < n; ++k) {
                        ev.raw(v.playback[k].at);
                        ev.raw(v.original[k].at);
                        ev.raw<uint8_t>(0);
                    }
                } else if (v.type == scenes::SPEAK && !v.param.empty()) {
                    if (sound_set.insert(lower(v.param)).second) sounds->push_back(v.param);
                    lines.push_back({v.start, v.param + "@" + std::to_string(std::lround(v.start * 1000.f)) +
                                                  (sc.actors.size() > 1 || of_map ? "@" + word(sc.actors[a].name) : std::string())});
                    head(EV_SPEAK);
                    ev.str(v.param);
                    ++st->spoken;
                    static const Sentence kNone;
                    const Sentence* se = waves.get(v.param);
                    if (!se) se = &kNone;
                    if (!se->phonemes.empty()) ++st->with_phonemes;
                    ev.raw(se->length);
                    ev.raw(static_cast<uint16_t>(se->emphasis.size()));
                    for (const scenes::Sample& q : se->emphasis) {
                        ev.raw(q.time);
                        ev.raw(q.value);
                    }
                    std::vector<Sentence::Phoneme> ph;
                    for (const Sentence::Phoneme& p : se->phonemes) {
                        if (viseme_at.count(p.code)) ph.push_back(p);
                        else warn("phoneme code " + std::to_string(p.code) + " has no setting");
                    }
                    ev.raw(static_cast<uint16_t>(ph.size()));
                    for (const Sentence::Phoneme& p : ph) {
                        ev.raw(viseme_at[p.code]);
                        ev.raw(p.start);
                        ev.raw(p.end);
                    }
                    const std::string ls = lower(v.param);
                    sound_scene.emplace(crc32(ls.data(), ls.size()), crc);
                }
            }
        }
        std::stable_sort(lines.begin(), lines.end(), [](const auto& x, const auto& y) { return x.first < y.first; });
        for (const auto& l : lines) line += " " + l.second;
        *table += line + "\n";
        st->events += count;
        SceneRef r;
        r.crc = crc;
        r.offset = static_cast<uint32_t>(blobs.b.size());
        blobs.raw<uint8_t>(static_cast<uint8_t>(std::min<size_t>(sc.actors.size(), 255)));
        for (size_t a = 0; a < sc.actors.size() && a < 255; ++a) blobs.str(sc.actors[a].name);
        blobs.raw(count);
        blobs.b.insert(blobs.b.end(), ev.b.begin(), ev.b.end());
        r.size = static_cast<uint32_t>(blobs.b.size()) - r.offset;
        refs.push_back(r);
    }
    std::sort(refs.begin(), refs.end(), [](const SceneRef& a, const SceneRef& b) { return a.crc < b.crc; });
    std::map<uint32_t, uint32_t> index;
    for (size_t k = 0; k < refs.size(); ++k) {
        if (!index.emplace(refs[k].crc, static_cast<uint32_t>(k)).second) {
            *err = "two scene names have the same checksum";
            return false;
        }
    }
    std::vector<SoundRef> srefs;
    for (const auto& s : sound_scene) srefs.push_back({s.first, index[s.second]});

    Strings str;
    std::vector<uint32_t> ctl_names;
    for (const std::string& n : ctl.names) ctl_names.push_back(str.add(n));
    SceneHeader h{};
    std::memcpy(h.magic, kSceneMagic, 4);
    h.version = kVersion;
    Out o;
    o.b.resize(sizeof h);
    h.strings = o.put(str.b);
    h.controllers = o.put(ctl_names);
    h.settings = o.put(settings);
    h.weights = o.put(weights);
    h.visemes = o.put(visemes);
    h.sounds = o.put(srefs);
    h.scenes = o.put(refs);
    h.tables_size = static_cast<uint32_t>(o.b.size());
    for (size_t k = 0; k < refs.size(); ++k) {
        refs[k].offset += h.tables_size;
        std::memcpy(o.b.data() + h.scenes.offset + k * sizeof(SceneRef), &refs[k], sizeof(SceneRef));
    }
    o.b.insert(o.b.end(), blobs.b.begin(), blobs.b.end());
    h.file_size = static_cast<uint32_t>(o.b.size());
    std::memcpy(o.b.data(), &h, sizeof h);
    st->bytes = o.b.size();
    *out = std::move(o.b);
    return true;
}

namespace {
float half(uint16_t h) {
    const int e = (h >> 10) & 31, m = h & 1023;
    const float v = e == 0 ? std::ldexp(static_cast<float>(m), -24) : std::ldexp(static_cast<float>(m + 1024), (e == 31 ? 30 : e) - 25);
    return (h & 0x8000) ? -v : v;
}
}  // namespace

bool build_model(const std::vector<uint8_t>& b, const mdl::Model& m, std::vector<uint8_t>* out, ModelStats* st, std::string* err) {
    *st = ModelStats();
    err->clear();
    auto fail = [&](const char* w) {
        *err = w;
        return false;
    };
    auto i32 = [&](size_t o) { return rd<int32_t>(b, o); };
    auto f32 = [&](size_t o) { return rd<float>(b, o); };
    auto in = [&](size_t at, long long n, size_t each) { return n >= 0 && n < 100000 && at + static_cast<size_t>(n) * each <= b.size(); };
    auto cstr = [&](size_t o) { return o < b.size() ? std::string(reinterpret_cast<const char*>(&b[o]), strnlen(reinterpret_cast<const char*>(&b[o]), b.size() - o)) : std::string(); };
    if (b.size() < 408) return fail("short .mdl");
    // [SDK] studiohdr_t: flags 152, body parts 232, flex descriptors 260, controllers 268, rules 276.
    const int nd = i32(260), nc = i32(268), nr = i32(276);
    if (nd <= 0 || nc <= 0) return false;
    const size_t co = static_cast<size_t>(i32(272)), ro = static_cast<size_t>(i32(280));
    if (!in(co, nc, 20) || !in(ro, nr, 12)) return fail("bad flex tables");
    const bool fixed = (i32(152) & 0x200000) != 0;  // [SDK] STUDIOHDR_FLAGS_VERT_ANIM_FIXED_POINT_SCALE
    if (fixed) return fail("fixed-point vertex animation (not in the game's survivors)");
    Strings str;
    std::vector<FaceController> ctl;
    std::vector<FaceRule> rules;
    std::vector<FaceOp> ops;
    std::vector<FaceLid> lids;
    std::vector<FaceFlex> flexes;
    std::vector<FaceDelta> deltas;
    for (int k = 0; k < nc; ++k) {
        const size_t p = co + static_cast<size_t>(k) * 20;
        ctl.push_back({str.add(lower(cstr(p + static_cast<size_t>(i32(p + 4))))), f32(p + 12), f32(p + 16)});
    }
    for (int k = 0; k < nr; ++k) {
        const size_t p = ro + static_cast<size_t>(k) * 12, q = p + static_cast<size_t>(i32(p + 8));
        const int n = i32(p + 4), d = i32(p);
        if (!in(q, n, 8) || d < 0 || d >= nd) return fail("bad flex rule");
        rules.push_back({static_cast<uint16_t>(d), 0, static_cast<uint32_t>(ops.size())});
        for (int j = 0; j < n; ++j) {
            FaceOp o;
            o.op = rd<uint32_t>(b, q + static_cast<size_t>(j) * 8);
            o.index = i32(q + static_cast<size_t>(j) * 8 + 4);
            if (o.op >= 9 && o.op <= 12) continue;  // [SDK] EXP, OPEN, CLOSE, COMMA: RunFlexRules does nothing for them
            if (o.op < OP_CONST || o.op > OP_2WAY_1) return fail("a flex rule operation this does not know");
            if ((o.op == OP_FETCH1 || o.op >= OP_2WAY_0) && (o.index < 0 || o.index >= nc)) return fail("bad flex rule controller");
            if (o.op == OP_FETCH2 && (o.index < 0 || o.index >= nd)) return fail("bad flex rule descriptor");
            ops.push_back(o);
            ++rules.back().op_count;
        }
    }
    // The drawn vertices by (mesh, vertex in it).
    std::map<std::pair<int, int>, uint16_t> at;
    for (size_t k = 0; k < m.verts.size() && k < 65536; ++k) at[{m.verts[k].mesh_ordinal, m.verts[k].mesh_vertex}] = static_cast<uint16_t>(k);
    int ordinal = 0;
    const int nb = i32(232);
    const size_t bo = static_cast<size_t>(i32(236));
    if (!in(bo, nb, 16)) return fail("bad body parts");
    for (int part = 0; part < nb; ++part) {
        const size_t p = bo + static_cast<size_t>(part) * 16;
        if (i32(p + 4) < 1) continue;
        const size_t q = p + static_cast<size_t>(i32(p + 12));  // its first sub-model, the drawn one
        const int nm = i32(q + 72), ne = i32(q + 100);
        const size_t mo = q + static_cast<size_t>(i32(q + 76)), eo = q + static_cast<size_t>(i32(q + 104));
        if (!in(mo, nm, 116) || !in(eo, ne, 172)) return fail("bad sub-model");
        for (int e = 0; e < ne; ++e) {
            const size_t z = eo + static_cast<size_t>(e) * 172;
            for (int lid = 0; lid < 2; ++lid) {
                FaceLid l{};
                bool ok = true;
                for (int k = 0; k < 3; ++k) {
                    const int d = i32(z + 68 + static_cast<size_t>(lid * 12 + k * 4));
                    ok = ok && d >= 0 && d < nd;
                    l.from[k] = static_cast<int16_t>(d);
                    l.target[k] = f32(z + 92 + static_cast<size_t>(lid * 12 + k * 4));
                }
                const int to = i32(z + 116 + static_cast<size_t>(lid) * 4);
                l.to = static_cast<int16_t>(to);
                if (ok && to >= 0 && to < nd) lids.push_back(l);
            }
        }
        for (int h = 0; h < nm; ++h, ++ordinal) {
            const size_t z = mo + static_cast<size_t>(h) * 116;
            const int nf = i32(z + 16);
            const size_t fo = z + static_cast<size_t>(i32(z + 20));
            if (!in(fo, nf, 60)) return fail("bad mesh flexes");
            for (int f = 0; f < nf; ++f) {
                const size_t y = fo + static_cast<size_t>(f) * 60;
                const int d = i32(y), nv = i32(y + 20), pair = i32(y + 28);
                const size_t step = b[y + 32] ? 18 : 16, vo = y + static_cast<size_t>(i32(y + 24));
                if (d < 0 || d >= nd || !in(vo, nv, step)) return fail("bad flex");
                FaceFlex x{};
                x.desc = static_cast<int16_t>(d);
                x.pair = static_cast<int16_t>(pair > 0 && pair < nd ? pair : -1);
                for (int k = 0; k < 4; ++k) x.target[k] = f32(y + 4 + static_cast<size_t>(k) * 4);
                x.first = static_cast<uint32_t>(deltas.size());
                struct V {
                    uint16_t v;
                    uint8_t speed, side;
                    float d[6];
                };
                std::vector<V> vs;
                float big[2] = {0, 0};
                for (int k = 0; k < nv; ++k) {
                    const size_t w = vo + static_cast<size_t>(k) * step;
                    auto it = at.find({ordinal, rd<uint16_t>(b, w)});
                    if (it == at.end()) {
                        ++st->dropped;
                        continue;
                    }
                    V v{it->second, b[w + 2], b[w + 3], {}};
                    for (int c = 0; c < 6; ++c) {
                        v.d[c] = half(rd<uint16_t>(b, w + 4 + static_cast<size_t>(c) * 2));
                        big[c / 3] = std::max(big[c / 3], std::fabs(v.d[c]));
                    }
                    vs.push_back(v);
                }
                x.pos_scale = big[0] > 0 ? big[0] / 32767.f : 1.f;
                x.normal_scale = big[1] > 0 ? big[1] / 32767.f : 1.f;
                for (const V& v : vs) {
                    FaceDelta o{v.v, v.speed, v.side, {}, {}};
                    for (int c = 0; c < 3; ++c) {
                        o.pos[c] = static_cast<int16_t>(std::lround(v.d[c] / x.pos_scale));
                        o.normal[c] = static_cast<int16_t>(std::lround(v.d[3 + c] / x.normal_scale));
                    }
                    deltas.push_back(o);
                }
                x.count = static_cast<uint32_t>(vs.size());
                if (x.count) flexes.push_back(x);
            }
        }
    }
    if (flexes.empty()) return false;
    FaceHeader h{};
    std::memcpy(h.magic, kFaceMagic, 4);
    h.version = kVersion;
    h.vertex_count = static_cast<uint32_t>(m.verts.size());
    h.desc_count = static_cast<uint32_t>(nd);
    Out o;
    o.b.resize(sizeof h);
    h.strings = o.put(str.b);
    h.controllers = o.put(ctl);
    h.rules = o.put(rules);
    h.ops = o.put(ops);
    h.lids = o.put(lids);
    h.flexes = o.put(flexes);
    h.deltas = o.put(deltas);
    h.file_size = static_cast<uint32_t>(o.b.size());
    std::memcpy(o.b.data(), &h, sizeof h);
    st->controllers = ctl.size();
    st->rules = rules.size();
    st->flexes = flexes.size();
    st->deltas = deltas.size();
    *out = std::move(o.b);
    return true;
}

}  // namespace faces
