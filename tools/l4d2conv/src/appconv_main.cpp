// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// appconv: makes the app that is installed on the Vita (l4d2vita-<version>.vpk) from the app's own files and pictures
// out of the user's copy of the game. So nobody but the owner of the game has its pictures. v1.0.0
//
//   appconv --app FILE [--game-dir DIR] [--mod left4dead2] -o OUT.vpk     (FILE: the build's l4d2vita.vpk)
//   appconv --pictures DIR [--game-dir DIR]                               only the pictures, to look at
//
// The pictures ([Data] the files they are made of, [Ours] how they are cut):
//   sce_sys/icon0.png                      128 x 128  the hand of the game's icon (resource/game-icon.bmp)
//   sce_sys/pic0.png                       960 x 544  the start-up screen (console/background01_widescreen, startup_loading)
//   sce_sys/livearea/contents/bg0.png      840 x 500  the hand again, darker
//   sce_sys/livearea/contents/frame1.png   537 x 294  the logo (vgui/left4dead2logo), its splash red as on the start-up screen
//   loading.rgba                           960 x 544  the start-up screen, shown by the app while it loads
//   pain.rgba                              128 x 64   v1.0.3 the mark that says where a hit came from (sprites/640_pain_up)
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "gamefs.h"
#include "packing.h"
#include "vtf.h"

namespace {

using packing::Picture;

bool read_file(const std::filesystem::path& p, std::vector<uint8_t>* out) {
    std::ifstream f(p, std::ios::binary | std::ios::ate);
    if (!f) return false;
    const std::streamoff n = f.tellg();
    f.seekg(0);
    out->resize(static_cast<size_t>(n));
    return n == 0 || static_cast<bool>(f.read(reinterpret_cast<char*>(out->data()), n));
}

bool write_file(const std::filesystem::path& p, const std::vector<uint8_t>& d) {
    std::error_code ec;
    if (p.has_parent_path()) std::filesystem::create_directories(p.parent_path(), ec);
    std::ofstream f(p, std::ios::binary);
    f.write(reinterpret_cast<const char*>(d.data()), static_cast<std::streamsize>(d.size()));
    f.close();
    return !f.fail();
}

bool texture(const gamefs::GameFS& fs, const char* name, Picture* out) {
    std::vector<uint8_t> b;
    vtf::Texture t;
    std::string err;
    if (!fs.read(name, b) || !vtf::parse(std::move(b), t, &err)) {
        std::printf("  %s: %s\n", name, err.empty() ? "not found" : err.c_str());
        return false;
    }
    Picture p(t.width, t.height);
    if (!vtf::decode_mip(t, 0, p.px, &err)) {
        std::printf("  %s: %s\n", name, err.c_str());
        return false;
    }
    *out = std::move(p);
    return true;
}

// A Windows bitmap, 24 or 32 bits a pixel, not packed (BITMAPFILEHEADER and BITMAPINFOHEADER).
bool bitmap(const std::vector<uint8_t>& b, Picture* out) {
    auto u16 = [&](size_t o) { return static_cast<uint32_t>(b[o] | b[o + 1] << 8); };
    auto u32 = [&](size_t o) { return u16(o) | u16(o + 2) << 16; };
    if (b.size() < 54 || b[0] != 'B' || b[1] != 'M') return false;
    const int w = static_cast<int>(u32(18)), h = static_cast<int>(u32(22)), up = h < 0 ? -h : h, bytes = static_cast<int>(u16(28)) / 8;
    if (w <= 0 || up <= 0 || w > 4096 || up > 4096 || (bytes != 3 && bytes != 4) || u32(30) != 0) return false;
    const size_t row = (static_cast<size_t>(w) * bytes + 3) / 4 * 4, at = u32(10);
    if (at + row * up > b.size()) return false;
    Picture p(w, up);
    for (int y = 0; y < up; ++y)
        for (int x = 0; x < w; ++x) {
            const uint8_t* s = &b[at + row * static_cast<size_t>(h < 0 ? y : up - 1 - y) + static_cast<size_t>(x) * bytes];
            uint8_t* d = p.at(x, y);
            d[0] = s[2], d[1] = s[1], d[2] = s[0], d[3] = 255;
        }
    *out = std::move(p);
    return true;
}

// The logo's texture is white all over, its "4" a hole in the splash. On the start-up screen the splash is red and the
// 4 white. [Obs] where they are in the texture (1024 x 512), in parts of its size.
void colour_logo(Picture* p) {
    const int w = p->w, h = p->h;
    const float mx = 0.384f, my = 0.415f, rx = 0.066f, ry = 0.158f;  // inside the splash: the 4 and nothing else
    auto solid = [&](int x, int y) { return p->at(x, y)[3] >= 128; };
    // What hangs together with the splash, found from its right side.
    std::vector<uint8_t> splash(static_cast<size_t>(w) * h, 0);
    std::vector<int> todo;
    for (int y = static_cast<int>(0.36f * h); y < static_cast<int>(0.46f * h); ++y) {
        const int x = static_cast<int>(0.45f * w);
        if (solid(x, y)) todo.push_back(y * w + x);
    }
    while (!todo.empty()) {
        const int i = todo.back();
        todo.pop_back();
        if (splash[static_cast<size_t>(i)]) continue;
        const int x = i % w, y = i / w;
        if (!solid(x, y)) continue;
        splash[static_cast<size_t>(i)] = 1;
        if (x > 0) todo.push_back(i - 1);
        if (x < w - 1) todo.push_back(i + 1);
        if (y > 0) todo.push_back(i - w);
        if (y < h - 1) todo.push_back(i + w);
    }
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            uint8_t* c = p->at(x, y);
            const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(w), v = (static_cast<float>(y) + 0.5f) / static_cast<float>(h);
            const float du = (u - mx) / rx, dv = (v - my) / ry;
            const bool in = du * du + dv * dv < 1.f;
            bool near = splash[static_cast<size_t>(y) * w + x] != 0;
            for (int k = 1; k <= 2 && !near; ++k)  // its soft rim
                near = (x >= k && splash[static_cast<size_t>(y) * w + x - k]) || (x + k < w && splash[static_cast<size_t>(y) * w + x + k]) ||
                       (y >= k && splash[static_cast<size_t>(y - k) * w + x]) || (y + k < h && splash[static_cast<size_t>(y + k) * w + x]);
            const bool drops = v > 0.62f && u < 0.46f, inner = in && c[3] > 0;
            const int a = c[3];
            const int red[3] = {198, 34, 24};
            if (in) {  // the 4: white, over the red
                for (int k = 0; k < 3; ++k) c[k] = static_cast<uint8_t>((red[k] * a + 255 * (255 - a)) / 255);
                c[3] = 255;
            } else if (near || drops || inner) {
                for (int k = 0; k < 3; ++k) c[k] = static_cast<uint8_t>(red[k]);
            }
        }
}

Picture shadow(const Picture& p, int reach, float strength) {
    Picture s(p.w, p.h);
    std::vector<float> a(static_cast<size_t>(p.w) * p.h), b(a.size());
    for (size_t i = 0; i < a.size(); ++i) a[i] = p.px[i * 4 + 3];
    for (int pass = 0; pass < 3; ++pass) {  // three times the mean: nearly a bell
        for (int dir = 0; dir < 2; ++dir) {
            for (int y = 0; y < p.h; ++y)
                for (int x = 0; x < p.w; ++x) {
                    float t = 0;
                    for (int k = -reach; k <= reach; ++k) {
                        const int xx = std::clamp(dir ? x : x + k, 0, p.w - 1), yy = std::clamp(dir ? y + k : y, 0, p.h - 1);
                        t += a[static_cast<size_t>(yy) * p.w + xx];
                    }
                    b[static_cast<size_t>(y) * p.w + x] = t / static_cast<float>(2 * reach + 1);
                }
            std::swap(a, b);
        }
    }
    for (size_t i = 0; i < a.size(); ++i) s.px[i * 4 + 3] = static_cast<uint8_t>(std::min(255.f, a[i] * strength));
    return s;
}

struct File {
    std::string name;
    std::vector<uint8_t> data;
};

std::vector<File> pictures(const gamefs::GameFS& fs) {
    std::vector<File> out;
    // The icon and the LiveArea's background.
    std::vector<uint8_t> b;
    Picture icon;
    if (!fs.read("resource/game-icon.bmp", b) || !bitmap(b, &icon)) {
        std::printf("  resource/game-icon.bmp: not found: a plain icon instead\n");
        icon = Picture(256, 256, 0x6B6318FFu);
    }
    const float u = static_cast<float>(icon.w) / 256.f, v = static_cast<float>(icon.h) / 256.f;
    // Both end above the lettering.
    out.push_back({"sce_sys/icon0.png", packing::png8(packing::scaled(icon, 30 * u, 0, 194 * u, 152 * v, 128, 128), true)});
    Picture bg = packing::scaled(icon, 0, 0, 256 * u, 152 * v, 840, 500);
    for (int y = 0; y < bg.h; ++y)
        for (int x = 0; x < bg.w; ++x) {
            const float t = static_cast<float>(y) / static_cast<float>(bg.h);
            const float f = t < 0.7f ? 0.7f : 0.7f * (1.f - (t - 0.7f) / 0.3f);  // to black at the bottom
            for (int c = 0; c < 3; ++c) bg.at(x, y)[c] = static_cast<uint8_t>(static_cast<float>(bg.at(x, y)[c]) * f);
        }
    out.push_back({"sce_sys/livearea/contents/bg0.png", packing::png8(bg, true)});
    // The logo.
    Picture logo, frame(537, 294);
    if (texture(fs, "materials/vgui/left4dead2logo.vtf", &logo)) {
        colour_logo(&logo);
        Picture small = packing::scaled(logo, 525, 262);
        packing::lay_over(&frame, small, 6, 16);
        Picture dark = shadow(frame, 4, 0.9f);
        packing::lay_over(&dark, frame, 0, 0);
        frame = std::move(dark);
    } else {
        frame = Picture(537, 294, 0x202020C0u);  // still something to tap
    }
    out.push_back({"sce_sys/livearea/contents/frame1.png", packing::png8(frame, false)});
    // The start-up screen.
    Picture screen, tag;
    if (!texture(fs, "materials/console/background01_widescreen.vtf", &screen)) screen = Picture(16, 16, 0x000000FFu);
    screen = packing::scaled(screen, 960, 544);
    if (texture(fs, "materials/console/startup_loading.vtf", &tag)) packing::lay_over(&screen, packing::scaled(tag, 64, 32), 960 - 64, 544 - 32);  // [Obs] its place
    for (size_t i = 3; i < screen.px.size(); i += 4) screen.px[i] = 255;
    out.push_back({"sce_sys/pic0.png", packing::png8(screen, true)});
    out.push_back({"loading.rgba", screen.px});
    Picture pain;
    if (texture(fs, "materials/sprites/640_pain_up.vtf", &pain)) out.push_back({"pain.rgba", packing::scaled(pain, 128, 64).px});
    else std::printf("  sprites/640_pain_up: not found: no marks for hits\n");
    return out;
}

bool own_file(const std::string& name) {
    for (const char* n : {"sce_sys/icon0.png", "sce_sys/pic0.png", "sce_sys/livearea/contents/bg0.png", "sce_sys/livearea/contents/frame1.png", "loading.rgba", "pain.rgba"})
        if (name == n) return false;
    return true;
}

}  // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
    std::setvbuf(stdout, nullptr, _IONBF, 0);  // the converter window shows each line as it comes
#endif
    std::string app, out, pics, game_dir, mod = "left4dead2";
    if (const char* e = std::getenv("L4D2_GAME_DIR")) game_dir = e;
    if (game_dir.empty()) game_dir = L4D2CONV_DEFAULT_GAME_DIR;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&]() { return i + 1 < argc ? std::string(argv[++i]) : std::string(); };
        if (a == "--app") app = next();
        else if (a == "-o") out = next();
        else if (a == "--pictures") pics = next();
        else if (a == "--game-dir") game_dir = next();
        else if (a == "--mod") mod = next();
    }
    if (pics.empty() && (app.empty() || out.empty())) {
        std::fprintf(stderr, "usage: appconv --app FILE [--game-dir DIR] -o OUT.vpk\n       appconv --pictures DIR [--game-dir DIR]\n");
        return 1;
    }
    packing::Zip zip;
    std::string err;
    if (!app.empty()) {
        std::vector<uint8_t> base;
        if (!read_file(std::filesystem::path(app), &base)) {
            std::printf("can't read %s\n", app.c_str());
            return 2;
        }
        if (!zip.take(base, own_file, &err) || zip.count() == 0) {
            std::printf("%s: %s\n", app.c_str(), err.empty() ? "empty" : err.c_str());
            return 2;
        }
    }
    gamefs::GameFS fs;
    if (!fs.mount_gameinfo(game_dir, mod, &err)) {
        std::printf("game filesystem: %s\n", err.c_str());
        return 2;
    }
    for (const File& f : pictures(fs)) {
        std::printf("  %-40s %zu KB\n", f.name.c_str(), (f.data.size() + 1023) / 1024);
        if (!pics.empty() && !write_file(std::filesystem::path(pics) / f.name, f.data)) {
            std::printf("can't write to %s\n", pics.c_str());
            return 3;
        }
        zip.add(f.name, f.data);
    }
    if (app.empty()) return 0;
    const std::vector<uint8_t> vpk = zip.finish();
    if (!write_file(std::filesystem::path(out), vpk)) {
        std::printf("can't write %s\n", out.c_str());
        return 3;
    }
    std::printf("%s: %zu KB, to be installed with VitaShell\n", out.c_str(), (vpk.size() + 1023) / 1024);
    return 0;
}
