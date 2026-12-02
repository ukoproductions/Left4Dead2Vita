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
        char line[256];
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
        if (strcmp(cmd, "frames") == 0) {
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
        }
    }
    if (out->view_count && !out->config_count) out->configs[out->config_count++] = Config();
    return out->view_count;
}

}  // namespace bench
