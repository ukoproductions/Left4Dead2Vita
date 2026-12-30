// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bench.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace bench {

namespace {

bool parse_flag(const char* tok, const char* key, bool* out) {
    const size_t n = strlen(key);
    if (strncmp(tok, key, n) != 0 || tok[n] != '=') return false;
    *out = atoi(tok + n + 1) != 0;
    return true;
}

}  // namespace

int parse(const char* text, size_t len, Script* out) {
    *out = Script();
    size_t i = 0;
    while (i < len) {
        char line[1024];
        size_t n = 0;
        while (i < len && text[i] != '\n') {
            if (n + 1 < sizeof line) line[n++] = text[i];
            ++i;
        }
        ++i;
        line[n] = 0;
        if (char* hash = strchr(line, '#')) *hash = 0;
        char* save = nullptr;
        const char* cmd = strtok_r(line, " \t\r", &save);
        if (!cmd) continue;
        if (strcmp(cmd, "keys") == 0) {  // v0.67.0
            while (const char* at = strtok_r(nullptr, " \t\r", &save)) {
                char* what = strtok_r(nullptr, " \t\r", &save);
                if (!what || out->key_count >= kMaxKeys) break;
                Key& k = out->keys[out->key_count];
                k = Key();
                const float before = out->key_count ? out->keys[out->key_count - 1].at : 0.f;
                k.at = at[0] == '+' ? before + static_cast<float>(atof(at + 1)) : static_cast<float>(atof(at));
                if (strncmp(what, "put=", 4) == 0) {
                    snprintf(k.put, sizeof k.put, "%s", what + 4);
                    what[3] = 0;
                } else if (char* colon = strchr(what, ':')) {
                    *colon = 0;
                    k.seconds = static_cast<float>(atof(colon + 1));
                }
                snprintf(k.what, sizeof k.what, "%s", what);
                ++out->key_count;
            }
        } else if (strcmp(cmd, "frames") == 0) {
            const char* a = strtok_r(nullptr, " \t\r", &save);
            const char* b = strtok_r(nullptr, " \t\r", &save);
            if (a && b && atoi(a) >= 0 && atoi(b) > 0) {
                out->warmup = atoi(a);
                out->measured = atoi(b);
            }
        } else if (strcmp(cmd, "config") == 0 && out->config_count < kMaxConfigs) {
            Config c;
            const char* name = strtok_r(nullptr, " \t\r", &save);
            if (!name) continue;
            snprintf(c.name, sizeof c.name, "%s", name);
            while (const char* tok = strtok_r(nullptr, " \t\r", &save)) {
                if (strcmp(tok, "shade=textured") == 0) c.shade = 0;
                else if (strcmp(tok, "shade=material") == 0) c.shade = 1;
                else if (strcmp(tok, "overlay=none") == 0) c.overlay = 0;
                else if (strcmp(tok, "overlay=compact") == 0) c.overlay = 1;
                else if (strcmp(tok, "overlay=full") == 0) c.overlay = 2;
                else if (parse_flag(tok, "split", &c.split_alphatest)) {}
                else if (parse_flag(tok, "fog", &c.fog)) {}
                else if (parse_flag(tok, "farclip", &c.far_clip)) {}
                else if (parse_flag(tok, "shot", &c.shot)) {}
                else parse_flag(tok, "f2b", &c.front_to_back);
            }
            out->configs[out->config_count++] = c;
        } else if (strcmp(cmd, "view") == 0 && out->view_count < kMaxViews) {
            View v;
            const char* map = strtok_r(nullptr, " \t\r", &save);
            const char* f[5];
            int k = 0;
            for (; k < 5; ++k)
                if (!(f[k] = strtok_r(nullptr, " \t\r", &save))) break;
            if (!map || k < 5) continue;
            snprintf(v.map, sizeof v.map, "%s", map);
            for (int a = 0; a < 3; ++a) v.pos[a] = static_cast<float>(atof(f[a]));
            v.yaw = static_cast<float>(atof(f[3]));
            v.pitch = static_cast<float>(atof(f[4]));
            out->views[out->view_count++] = v;
        } else if (strcmp(cmd, "play") == 0 && out->play_count < kMaxPlays) {
            Play p;
            const char* map = strtok_r(nullptr, " \t\r", &save);
            const char* secs = strtok_r(nullptr, " \t\r", &save);
            if (!map || !secs || atof(secs) <= 0) continue;
            snprintf(p.map, sizeof p.map, "%s", map);
            p.seconds = static_cast<float>(atof(secs));
            while (const char* tok = strtok_r(nullptr, " \t\r", &save)) {
                if (strncmp(tok, "shots=", 6) == 0) p.shots = static_cast<float>(atof(tok + 6));
                else if (strncmp(tok, "walk=", 5) == 0) p.walk = static_cast<float>(atof(tok + 5));
                else if (strncmp(tok, "stand=", 6) == 0) p.stand = static_cast<float>(atof(tok + 6));
                else if (strncmp(tok, "look=", 5) == 0) p.look = static_cast<float>(atof(tok + 5)), p.look_set = true;
                else if (strncmp(tok, "run=", 4) == 0 && p.run_count < 4) {
                    Play::Run r;
                    if (sscanf(tok + 4, "%f,%f,%f", &r.at, &r.seconds, &r.yaw) == 3) p.runs[p.run_count++] = r;
                }
                else if (strncmp(tok, "put=", 4) == 0 && tok[4] && (tok[5] == ',' || tok[5] == ':') && strchr(tok, ',') && p.put_count < 12) {
                    Play::Put& put = p.puts[p.put_count++];
                    const char* comma = strchr(tok, ',');
                    put.what = tok[4];
                    if (tok[5] == ':') snprintf(put.name, sizeof put.name, "%.*s", static_cast<int>(comma - tok - 6), tok + 6);
                    put.at = static_cast<float>(atof(comma + 1));
                } else if (strncmp(tok, "eye=", 4) == 0 && p.eye_count < 6) {
                    Play::Eye e;
                    if (sscanf(tok + 4, "%f,%f,%f,%f,%f,%f,%39[^, ]", &e.at, &e.pos[0], &e.pos[1], &e.pos[2], &e.yaw, &e.pitch, e.entity) >= 6) p.eyes[p.eye_count++] = e;
                } else if (strcmp(tok, "hud=1") == 0) {
                    p.hud = true;
                } else if (strcmp(tok, "alone=1") == 0) {
                    p.alone = true;
                } else if (strncmp(tok, "mode=", 5) == 0) {
                    snprintf(p.mode, sizeof p.mode, "%s", tok + 5);
                } else if (strncmp(tok, "do=", 3) == 0 && p.do_count < 12) {
                    Play::Do d;
                    if (sscanf(tok + 3, "%f,%39[^,],%23s", &d.at, d.entity, d.input) == 3) p.dos[p.do_count++] = d;
                } else if (strncmp(tok, "drop=", 5) == 0 && p.drop_count < 4) {
                    Play::Drop d;
                    if (sscanf(tok + 5, "%d,%f,%f,%f,%f,%f", &d.who, &d.at, &d.pos[0], &d.pos[1], &d.pos[2], &d.yaw) == 6) p.drops[p.drop_count++] = d;
                }
            }
            if (p.walk + p.stand <= 0) p.walk = 1;
            out->plays[out->play_count++] = p;
        }
    }
    if (out->view_count && !out->config_count) out->configs[out->config_count++] = Config();
    return out->view_count + out->play_count + out->key_count;
}

}  // namespace bench
