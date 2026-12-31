// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// hudconv (task 24b): the HUD's assets from the user's own install, for the game instructor's
// hints first.
//   - scripts/mod_textures.txt (icon names -> sheet rectangles), copied byte for byte;
//   - every sheet it names under vgui/hud/ that the instructor uses (iconsheet), as .vtex;
//   - the health panel images (task 19);
//   - the InstructorTitle, HUDHealth and L4D_Icons fonts of resource/clientscheme.res, rasterised from the game's own
//     .vfont at the Vita's size, as fonts/<name>.vfnt plus its atlas textures/fonts/<name>.vtex.
//
//   - v0.59.2: the main menu's background videos (media/l4d2_background01-05.bik, Bink) as
//     media/l4d2_background0N.mp4 (H.264, the Vita's hardware decoder), through the user's own
//     FFmpeg when one is found (on PATH, or --ffmpeg). Without it the menu shows its still picture.
//
//   hudconv [--game-dir DIR] [--mod left4dead2] [-o OUTDIR] [--screen-h 544] [--ffmpeg PATH]
//
// Font choice [Data]: clientscheme.res gives InstructorTitle "Trade Gothic Bold" for screens
// that are not high definition and "Stubble bold" for high definition ones; the Vita's 544
// lines are taken as not high definition. Size: "tall" 18, scaled by screen height / 480 as
// proportional HUD fonts are [Ours] (20 pixels on the Vita); cell height = ascent + descent.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/wait.h>
#endif

#include "gamefs.h"
#include "kv.h"
#include "ttf.h"
#include "vfnt_format.h"
#include "vmap_writer.h"
#include "vmt.h"
#include "vtf.h"

namespace {

bool write_file(const std::filesystem::path& p, const std::vector<uint8_t>& b) {
    std::filesystem::create_directories(p.parent_path());
    std::ofstream f(p, std::ios::binary);
    f.write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
    return static_cast<bool>(f);
}

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// The font's .vfont among clientscheme's CustomFontFiles whose full or family name is `face`.
bool find_font(const gamefs::GameFS& fs, const std::vector<std::string>& files, const std::string& face, ttf::Font* out,
               std::string* which) {
    for (const std::string& f : files) {
        std::vector<uint8_t> raw, plain;
        if (!fs.read(f, raw)) continue;
        if (!ttf::decode_vfont(raw, &plain)) plain = raw;
        ttf::Font font;
        std::string err;
        if (!font.load(plain, &err)) continue;
        if (lower(font.name(4)) == lower(face) || lower(font.name(1)) == lower(face)) {
            *out = font;
            *which = f + " (" + font.name(4) + ")";
            return true;
        }
    }
    return false;
}

// v0.59.2: runs a program with its arguments and waits; its exit code, or -1 if it did not run.
int run(const std::string& exe, const std::vector<std::string>& args) {
#ifdef _WIN32
    auto wide = [](const std::string& s) {
        const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
        std::wstring w(static_cast<size_t>(n > 0 ? n - 1 : 0), L'\0');
        if (n > 1) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
        return w;
    };
    std::wstring line = L"\"" + wide(exe) + L"\"";
    for (const std::string& a : args) line += L" \"" + wide(a) + L"\"";
    STARTUPINFOW si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    // Searched for on PATH when `exe` has no folder (lpApplicationName null).
    if (!CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) return -1;
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return static_cast<int>(code);
#else
    auto quote = [](const std::string& s) {
        std::string q = "'";
        for (char c : s) q += c == '\'' ? std::string("'\\''") : std::string(1, c);
        return q + "'";
    };
    std::string line = quote(exe);
    for (const std::string& a : args) line += " " + quote(a);
    line += " >/dev/null 2>&1";
    const int r = std::system(line.c_str());
    if (r == -1) return -1;
    return WIFEXITED(r) ? (WEXITSTATUS(r) == 127 ? -1 : WEXITSTATUS(r)) : 1;
#endif
}

}  // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
    std::setvbuf(stdout, nullptr, _IONBF, 0);  // the converter window shows each line as it comes
#endif
    std::string out_dir = L4D2CONV_DEFAULT_OUT_DIR, game_dir, mod = "left4dead2";
    if (const char* e = std::getenv("L4D2_GAME_DIR")) game_dir = e;
    if (game_dir.empty()) game_dir = L4D2CONV_DEFAULT_GAME_DIR;
    int screen_h = 544;
    std::string ffmpeg = "ffmpeg";
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&]() { return i + 1 < argc ? std::string(argv[++i]) : std::string(); };
        if (a == "-o") out_dir = next();
        else if (a == "--game-dir") game_dir = next();
        else if (a == "--mod") mod = next();
        else if (a == "--screen-h") screen_h = std::atoi(next().c_str());
        else if (a == "--ffmpeg") ffmpeg = next();
        else { std::fprintf(stderr, "usage: hudconv [--game-dir DIR] [--mod NAME] [-o OUTDIR] [--screen-h N] [--ffmpeg PATH]\n"); return 1; }
    }
    gamefs::GameFS fs;
    std::string err;
    if (!fs.mount_gameinfo(game_dir, mod, &err)) {
        std::fprintf(stderr, "game filesystem: %s\n", err.c_str());
        return 2;
    }
    const std::filesystem::path out(out_dir);
    int failed = 0;

    // Icons.
    std::vector<uint8_t> mt;
    if (!fs.read("scripts/mod_textures.txt", mt)) { std::fprintf(stderr, "missing scripts/mod_textures.txt\n"); return 3; }
    write_file(out / "scripts/mod_textures.txt", mt);
    // v0.66.0: the last life's colour table, byte for byte (render/post_effect).
    {
        std::vector<uint8_t> lut;
        if (fs.read("materials/correction/thirdstrike.raw", lut)) write_file(out / "textures/effects/thirdstrike.raw", lut);
        else std::fprintf(stderr, "warning: no materials/correction/thirdstrike.raw: the last life keeps its colours\n");
        // v1.1.0: ... and those of who plays the infected.
        for (const char* name : {"infected", "ghost"}) {
            lut.clear();
            if (fs.read(std::string("materials/correction/") + name + ".raw", lut)) write_file(out / "textures/effects" / (std::string(name) + ".raw"), lut);
            else std::fprintf(stderr, "warning: no materials/correction/%s.raw: an infected player keeps the colours\n", name);
        }
    }
    // v0.56.0: the game mode table (the update's scripts/gamemodes.txt), byte for byte.
    {
        std::vector<uint8_t> gm;
        if (fs.read("scripts/gamemodes.txt", gm)) write_file(out / "scripts/gamemodes.txt", gm);
        else std::fprintf(stderr, "warning: no scripts/gamemodes.txt: only Campaign and Single Player will start\n");
    }
    // Task 19: the local player's health panel (resource/ui/hud/localplayerpanel.res [Data]):
    // its background, the bar images, the Gambler's portrait (the c1 survivor) and the dead
    // overlay.
    for (const char* sheet : {"vgui/hud/iconsheet", "vgui/hud/healthbar_bg_player", "vgui/hud/healthbar_withglow_green",
                              "vgui/hud/healthbar_withglow_orange", "vgui/hud/healthbar_withglow_red", "vgui/hud/healthbar_withglow_white",
                              "vgui/s_panel_gambler", "vgui/s_panel_gambler_incap", "vgui/hud/overlay_dead", "vgui/hud/icon_pistol",
                              // v0.46: every survivor's portrait and its incapacitated one (the panel shows the player's).
                              "vgui/s_panel_producer_incap", "vgui/s_panel_coach_incap", "vgui/s_panel_mechanic_incap",
                              "vgui/s_panel_namvet_incap", "vgui/s_panel_teenangst_incap", "vgui/s_panel_manager_incap",
                              "vgui/s_panel_biker_incap",
                              // v0.48: the teammates' panels (resource/ui/hud/teammatepanel.res BackgroundImage).
                              "vgui/hud/healthbar_bg_1",
                              // v0.67.0: the counter's gas can (icon_gas_can) is on the second sheet.
                              "vgui/hud/iconsheet2",
                              // v1.0.6 a quarter of the glass of a rifle's scope (its material's $refracttinttexture)
                              "vgui/hud/scope_sniper_ul"}) {
        std::vector<uint8_t> vb, ob;
        vtf::Texture t;
        if (!fs.read(std::string("materials/") + sheet + ".vtf", vb) || !vtf::parse(vb, t, &err) || !vmapw::build_vtex(t, 0, ob, &err)) {
            std::fprintf(stderr, "sheet %s: %s\n", sheet, err.c_str());
            ++failed;
            continue;
        }
        write_file(out / "textures" / (std::string(sheet) + ".vtex"), ob);
        std::printf("icons     %s %dx%d (%s) -> textures/%s.vtex\n", sheet, t.width, t.height, vtf::format_name(t.format), sheet);
    }

    // v0.44: every weapon's and item's HUD icon ([Data] the weapon and melee scripts' TextureData
    // "file" values under vgui/hud/icon_).
    {
        std::set<std::string> icons;
        for (size_t mi = 0; mi < fs.mounts().size(); ++mi) {
            std::vector<std::string> paths;
            fs.list(mi, &paths);
            for (std::string p : paths) {
                for (char& c : p) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                const bool script = (p.rfind("scripts/weapon_", 0) == 0 && p.find('/', 8) == std::string::npos) || p.rfind("scripts/melee/", 0) == 0;
                if (!script || p.size() < 5 || p.compare(p.size() - 4, 4, ".txt") != 0) continue;
                std::vector<uint8_t> b;
                if (!fs.read(p, b)) continue;
                const std::string text(b.begin(), b.end());
                for (size_t at = text.find("vgui/hud/icon_"); at != std::string::npos; at = text.find("vgui/hud/icon_", at + 1)) {
                    const size_t e = text.find('"', at);
                    if (e == std::string::npos) break;
                    // only values that are a texture's "file" (not commented out)
                    const size_t ls = text.rfind('\n', at);
                    const std::string line = text.substr(ls == std::string::npos ? 0 : ls + 1, at - (ls == std::string::npos ? 0 : ls + 1));
                    if (line.find("//") != std::string::npos || line.find("\"file\"") == std::string::npos) continue;
                    icons.insert(text.substr(at, e - at));
                }
            }
        }
        int made = 0;
        for (const std::string& icon : icons) {
            std::vector<uint8_t> vb, ob;
            vtf::Texture t;
            if (!fs.read("materials/" + icon + ".vtf", vb) || !vtf::parse(vb, t, &err) || !vmapw::build_vtex(t, 0, ob, &err)) {
                std::fprintf(stderr, "weapon icon %s: missing or unreadable\n", icon.c_str());
                continue;
            }
            std::string low = icon;
            for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            write_file(out / "textures" / (low + ".vtex"), ob);
            ++made;
        }
        std::printf("icons     %d weapon icons of %zu named by the weapon scripts\n", made, icons.size());
    }

    // Main menu (the game's own 360 UI: resource/ui/l4d360ui/mainmenu.res, gamesettings.res,
    // ingamemainmenu.res and the dropdowns): its strings, its images, and the campaigns'
    // chapter list and pictures.
    {
        // The base strings, and the update's (loose in update/resource: the mutations, The
        // Last Stand), which the runtime reads after them.
        // v0.50: and the game's own strings (left4dead2_english.txt: the HUD's notices).
        for (const char* sf : {"resource/l4d360ui_english.txt", "resource/l4d360ui_tu_english.txt", "resource/left4dead2_english.txt"}) {
            std::vector<uint8_t> ui;
            if (fs.read(sf, ui)) {
                write_file(out / sf, ui);
                std::printf("menu      %s (%zu bytes)\n", sf, ui.size());
            } else {
                std::fprintf(stderr, "menu: missing %s\n", sf);
                ++failed;
            }
        }
        std::vector<std::string> images = {
            "console/background_menu_widescreen",  // [Data] materials/console: the menu's still background
            "vgui/menu_mode_campaign", "vgui/menu_mode_mutation", "vgui/menu_mode_realism", "vgui/menu_mode_versus",
            "vgui/menu_mode_realismversus", "vgui/menu_mode_survival", "vgui/menu_mode_versussurvival",
            "vgui/menu_mode_scavenge", "vgui/menu_mode_singleplayer", "vgui/menu_mode_border", "vgui/arrow_left",
            "vgui/arrow_right", "vgui/campaignframe", "vgui/icon_button_arrow_left", "vgui/icon_button_arrow_right",
            "vgui/s_panel_producer", "vgui/s_panel_coach", "vgui/s_panel_mechanic", "vgui/maps/any",
            // v0.46: the L4D1 survivors, shown on the campaigns with "survivor_set" 1.
            "vgui/s_panel_namvet", "vgui/s_panel_teenangst", "vgui/s_panel_manager", "vgui/s_panel_biker",
            // v0.51.1: the flashlight's cookie ([Bin] client.dll's effects/flashlight001).
            "effects/flashlight001",
            // v0.66.0: the cookie of the light on a held or hanging survivor ([Bin] effects/spotlight).
            "effects/spotlight",
            // v0.51.3: the loading screen's progress bar ([Bin] gameui.dll's vgui/loadingbar and
            // vgui/loadingbar_bg; their materials' $basetexture is the same name).
            "vgui/loadingbar", "vgui/loadingbar_bg",
            // v0.59.2: the dialog frames' band ([Data] l4d360uischeme.res Frame.TopBorderImage /
            // BottomBorderImage), the lobby's row icons, ready marks and the character flyout's
            // Random portrait ([Data] gamelobby.res, survivorlistitem.res, dropdowncoopcharacters.res).
            "vgui/menu_backgroud_top", "vgui/menu_backgroud_bottom", "vgui/icon_button_settings", "vgui/icon_button_character",
            "vgui/icon_button_friends", "vgui/icon_button_permissions", "vgui/icon_ready_yes", "vgui/icon_ready_no",
            "vgui/icon_button_voice",  // v1.0.6 [Data] gamelobby.res IconButtonVoice
            "vgui/select_random"};
        // v0.51.3: [Data] a loading poster's material -> its $basetexture ("LoadingScreen_Campaign1"
        // -> vgui/loadingscreen_campaign1), converted with the menu's images.
        const vmt::Loader vl{&fs};
        auto poster_texture = [&](const std::string& material) -> std::string {
            if (material.empty()) return {};
            const vmt::Material pm = vl.load("vgui/" + lower(material));
            const std::string bt = pm.found ? vmt::normalize_texture(pm.basetexture()) : std::string();
            if (bt.empty()) {
                std::fprintf(stderr, "menu: poster material vgui/%s not found\n", material.c_str());
                ++failed;
                return {};
            }
            images.push_back(bt);
            return bt;
        };
        // v0.60.0: a material's $basetexture, converted with the menu's images (the end
        // screens: [Data] TransitionStatsSurvivor.res ClockIcon (mod_textures clock_1 ->
        // vgui/checkpointclock), the highlight panel's ScalableImagePanel and splatters
        // (TransitionStatsSurvivorHighlight.res) and its category icons (mod_textures
        // Stat_Most_* cells of vgui/tipgraphic); a mission's "OuttroImage" (stats_crawl.txt).
        auto material_texture = [&](const std::string& material) -> std::string {
            if (material.empty()) return {};
            const vmt::Material mm = vl.load(lower(material));
            const std::string bt = mm.found ? vmt::normalize_texture(mm.basetexture()) : std::string();
            if (bt.empty()) {
                std::fprintf(stderr, "menu: material %s not found\n", material.c_str());
                ++failed;
                return {};
            }
            images.push_back(bt);
            return bt;
        };
        for (const char* m : {"vgui/checkpointclock", "vgui/tipgraphic", "vgui/hud/scalablepanel_bgblack50_outlinegrey", "vgui/hud/splatter1",
                              "vgui/hud/splatter2", "vgui/hud/splatter3", "vgui/hud/splatter_corner_upper_right", "vgui/hud/splatter_vertical_right",
                              "vgui/hud/splatter_horizontal_bottom",
                              "vgui/hud/scalablepanel_bgmidgrey_glow"})  // v0.67.0 the gas cans' counter
            material_texture(m);
        // v0.60.0 [Data] scripts/stats_crawl.txt: the finale's stats crawl (CStatsCrawl).
        {
            std::vector<uint8_t> b;
            if (fs.read("scripts/stats_crawl.txt", b)) {
                write_file(out / "scripts/stats_crawl.txt", b);
                std::printf("menu      scripts/stats_crawl.txt (%zu bytes)\n", b.size());
            } else {
                std::fprintf(stderr, "menu: missing scripts/stats_crawl.txt\n");
                ++failed;
            }
        }
        // [Data] missions/campaignN.txt (the coop chapters): written as one line per campaign
        // and chapter for the runtime: "campaign<TAB>title token<TAB>image" then
        // "chapter<TAB>map<TAB>name token<TAB>image".
        std::string list = "// hudconv: the campaigns of missions/campaign*.txt (coop)\n";
        // v0.51.3: [Data] resource/ui/l4d360ui/loadingposterdefault.res: the poster of a map in no
        // mission ([Bin] gameui.dll's DefaultPosterData), as "default_poster<TAB>texture".
        {
            std::vector<uint8_t> b;
            if (fs.read("resource/ui/l4d360ui/loadingposterdefault.res", b)) {
                try {
                    const kv::Document d = kv::parse(std::string(b.begin(), b.end()));
                    const kv::Node* p = d.root.find("poster");
                    const std::string t = poster_texture(p ? std::string(p->get("posterImage")) : std::string());
                    if (!t.empty()) list += "default_poster\t" + t + "\n";
                } catch (const std::exception& e) {
                    std::fprintf(stderr, "menu: loadingposterdefault.res: %s\n", e.what());
                }
            }
        }
        int campaigns = 0, chapters = 0, mode_chapters = 0;
        for (int c = 1; c <= 64; ++c) {
            std::vector<uint8_t> b;
            if (!fs.read("missions/campaign" + std::to_string(c) + ".txt", b)) continue;
            try {
                const kv::Document d = kv::parse(std::string(b.begin(), b.end()));
                const kv::Node* m = d.root.find("mission");
                const kv::Node* modes = m ? m->find("modes") : nullptr;
                const kv::Node* coop = modes ? modes->find("coop") : nullptr;
                if (!m || !coop) continue;
                const std::string img(m->get("Image"));
                // v0.45: [Data] "survivor_set" (1 = the L4D1 survivors, 2 = L4D2; default 2).
                std::string set(m->get("survivor_set"));
                if (set.empty()) set = "2";
                // v0.51.3: [Data] the mission's "poster": posterImage, posterImage_widescreen and
                // "fullscreen", as three more fields (textures under materials/).
                const kv::Node* pn = m->find("poster");
                const std::string pi = poster_texture(pn ? std::string(pn->get("posterImage")) : std::string());
                const std::string pw = poster_texture(pn ? std::string(pn->get("posterImage_widescreen")) : std::string());
                const std::string fs_flag = pn && std::atoi(std::string(pn->get("fullscreen")).c_str()) != 0 ? "1" : "0";
                // v0.51.5: [Data] poster "character_order" ("coach;mechanic;gambler;producer"), the
                // order of the loading screen's names ([Bin] gameui.dll SetPosterData).
                const std::string order = pn ? std::string(pn->get("character_order")) : std::string();
                // v0.60.0: [Data] the mission's "OuttroImage" (the stats crawl's title), as its
                // texture, the ninth field.
                const std::string outtro = material_texture(std::string(m->get("OuttroImage")));
                list += "campaign\t" + std::string(m->get("DisplayTitle")) + "\t" + img + "\t" + set + "\t" + pi + "\t" + pw + "\t" +
                        fs_flag + "\t" + order + "\t" + outtro + "\t" + lower(std::string(m->get("meleeweapons"))) + "\n";
                if (!img.empty()) images.push_back("vgui/" + lower(img));
                ++campaigns;
                // v0.57.1 [Data] the mission's other "modes" sections (versus, survival, scavenge,
                // and a mutation's own list such as mutation10), after its coop chapters: one
                // "modechapter<TAB>mode<TAB>map<TAB>name token<TAB>image[<TAB>variants]" line each.
                auto variants = [&](const kv::Node* ch) {
                    std::string var;
                    for (const char* cls : {"Tank", "Witch", "Hunter", "Smoker", "Boomer", "Spitter", "Jockey", "Charger"}) {
                        std::string v = lower(std::string(ch->get((std::string(cls) + "Variant").c_str())));
                        if (v.empty()) continue;
                        const size_t sl = v.find_last_of("/\\");
                        if (sl != std::string::npos) v = v.substr(sl + 1);
                        if (v.size() > 4 && v.compare(v.size() - 4, 4, ".mdl") == 0) v.resize(v.size() - 4);
                        var += (var.empty() ? "" : ",") + std::string(cls) + "=" + v;
                    }
                    // v1.0.6 [Data] a mission whose Boomers may be women has no "no_female_boomers".
                    if (std::atoi(std::string(m->get("no_female_boomers")).c_str()) == 0) var += (var.empty() ? "" : ",") + std::string("Boomette=boomette");
                    return var;
                };
                std::string other;
                for (const kv::Node& md : modes->children) {
                    if (!md.is_block || lower(std::string(md.key)) == "coop") continue;
                    for (int n = 1; n <= 32; ++n) {
                        const kv::Node* ch = md.find(std::to_string(n));
                        if (!ch) break;
                        const std::string ci(ch->get("Image"));
                        const std::string var = variants(ch);
                        other += "modechapter\t" + lower(std::string(md.key)) + "\t" + lower(std::string(ch->get("Map"))) + "\t" +
                                 std::string(ch->get("DisplayName")) + "\t" + ci + (var.empty() ? "" : "\t" + var) + "\n";
                        if (!ci.empty()) images.push_back("vgui/" + lower(ci));
                        ++mode_chapters;
                        // v1.1.0 [Data] what a chapter of Versus is worth, and where its Tank and Witch may stand:
                        // "versuschapter<TAB>map<TAB>points[<TAB>from<TAB>to<TAB>Tank's chance<TAB>Witch's chance<TAB>both near each other]".
                        if (lower(std::string(md.key)) == "versus") {
                            const std::string points(ch->get("VersusCompletionScore"));
                            other += "versuschapter\t" + lower(std::string(ch->get("Map"))) + "\t" + (points.empty() ? "0" : points);
                            if (const kv::Node* bs = ch->find("versus_boss_spawning")) {
                                for (const char* k : {"spawn_pos_min", "spawn_pos_max", "tank_chance", "witch_chance", "allow_boss_mix"}) {
                                    const std::string v(bs->get(k));
                                    other += "\t" + (v.empty() ? std::string("-") : v);
                                }
                            }
                            other += "\n";
                        }
                    }
                }
                for (int n = 1; n <= 32; ++n) {
                    const kv::Node* ch = coop->find(std::to_string(n));
                    if (!ch) break;
                    const std::string ci(ch->get("Image"));
                    // v0.51.1: [Data] the chapter's special infected models ("TankVariant",
                    // "WitchVariant", ... "models/infected/hulk_l4d1.mdl"), as "Tank=hulk_l4d1,...".
                    const std::string var = variants(ch);
                    list += "chapter\t" + lower(std::string(ch->get("Map"))) + "\t" + std::string(ch->get("DisplayName")) + "\t" + ci +
                            (var.empty() ? "" : "\t" + var) + "\n";
                    if (!ci.empty()) images.push_back("vgui/" + lower(ci));
                    ++chapters;
                }
                list += other;
            } catch (const std::exception& e) {
                std::fprintf(stderr, "menu: missions/campaign%d.txt: %s\n", c, e.what());
            }
        }
        write_file(out / "resource/menu_missions.txt", std::vector<uint8_t>(list.begin(), list.end()));
        std::printf("menu      %d campaigns, %d chapters, %d in other modes -> resource/menu_missions.txt\n", campaigns, chapters, mode_chapters);
        int made = 0;
        // v1.1.0: the modes' panels (their clocks, score boards, what a player infected sees), copied as they are; the runtime reads
        // them (source/game/res_layout.h). With each its pictures, under the names it calls them by.
        std::vector<std::pair<std::string, std::string>> renamed;  // the texture, the name a panel has for it
        {
            std::set<std::string> want;
            auto image_name = [&](std::string v) {  // as res::image_name
                v = lower(v);
                for (char& c : v)
                    if (c == '\\') c = '/';
                return v.compare(0, 3, "../") == 0 ? v.substr(3) : "vgui/" + v;
            };
            int copied = 0;
            const char* const kPanels[] = {
                "hud/hudsurvivaltimer", "survivalmodescoreboard", "survivalmodescoreboardentry", "fullscreensurvivalmodescoreboard",
                "hud/hudscavengetimer", "hud/hudscavengeprogress", "scavengemodescoreboard", "scavengeroundpanel", "scavengetiebreakerpanel",
                "versusmodescoreboard", "versusmodescoreboard_survivor", "versusmodescoreboard_infected", "versusmodescoreboard_tiebreak",
                "versusmoderesults", "hudghostpanel", "zombiepanel", "hud/zombieteamdisplayplayer", "hud/frustrationmeter", "hud/tankhealth",
                "hud/zombiehealthleft_large", "hud/zombiehealthleft_small", "hud/chargerhealth", "hud/spitterhealth", "hud/jockeyhealth",
                "hud/pzdamagerecordpanel", "spectatorinfected", "scoreboard", "scoreboardsurvivor", "scoreboardinfectedplayer",
                "versusmodeembeddedscoreboard", "scavengemodeembeddedscoreboard"};
            for (const char* name : kPanels) {
                const std::string path = std::string("resource/ui/") + name + ".res";
                std::vector<uint8_t> b;
                if (!fs.read(path, b)) {
                    std::fprintf(stderr, "menu: missing %s\n", path.c_str());
                    ++failed;
                    continue;
                }
                write_file(out / path, b);
                ++copied;
                try {
                    const kv::Document d = kv::parse(std::string(b.begin(), b.end()));
                    std::function<void(const kv::Node&)> walk = [&](const kv::Node& n) {
                        for (const kv::Node& k : n.children) {
                            if (k.is_block) walk(k);
                            else if ((kv::iequals(k.key, "image") || kv::iequals(k.key, "fg_image") || kv::iequals(k.key, "bg_image")) && !k.value.empty())
                                want.insert(image_name(std::string(k.value)));
                        }
                    };
                    walk(d.root);
                } catch (const std::exception& e) {
                    std::fprintf(stderr, "menu: %s: %s\n", path.c_str(), e.what());
                }
            }
            // [Data] scripts/mod_textures.txt: the infected players' pictures; [Bin] client.dll's own: the aiming marks and the panels' pictures.
            for (const char* m : {"vgui/hud/zombieteamimages", "vgui/hud/ghostzombieteamimages", "vgui/hud/pz_charge_crosshair",
                                  "vgui/hud/healthbar_withglow_white", "vgui/hud/iconsheet2", "vgui/hud/iconsheet",
                                  // ... the score table's letters ([Data] clientscheme.res "GameUIButtons")
                                  "vgui/fonts/buttons_32",
                                  // ... and what the infected see on the walls (render/team_marks.h)
                                  "tools/climb", "tools/climb_alpha", "tools/wrongway"})
                want.insert(m);
            for (const std::string& w : want) {
                const vmt::Material mm = vl.load(w);
                const std::string bt = mm.found ? vmt::normalize_texture(mm.basetexture()) : std::string();
                if (bt.empty()) {
                    std::vector<uint8_t> vb;
                    if (fs.read("materials/" + w + ".vtf", vb)) images.push_back(w);
                    else std::printf("menu      %s: neither a material nor a texture (a name the game fills in)\n", w.c_str());
                    continue;
                }
                if (bt == w) images.push_back(bt);
                else renamed.push_back({bt, w});
            }
            std::printf("menu      %d panel layouts with %zu pictures -> resource/ui/\n", copied, want.size());
        }
        for (const auto& r : renamed) {
            std::vector<uint8_t> vb, ob;
            vtf::Texture t;
            if (!fs.read("materials/" + r.first + ".vtf", vb) || !vtf::parse(vb, t, &err) || !vmapw::build_vtex(t, 0, ob, &err)) {
                std::fprintf(stderr, "menu image %s (%s): not found or unreadable\n", r.second.c_str(), r.first.c_str());
                ++failed;
                continue;
            }
            write_file(out / "textures" / (r.second + ".vtex"), ob);
        }
        for (const std::string& im : images) {
            std::vector<uint8_t> vb, ob;
            vtf::Texture t;
            if (!fs.read("materials/" + im + ".vtf", vb) || !vtf::parse(vb, t, &err) || !vmapw::build_vtex(t, 0, ob, &err)) {
                std::fprintf(stderr, "menu image %s: %s\n", im.c_str(), fs.read("materials/" + im + ".vtf", vb) ? err.c_str() : "not found");
                ++failed;
                continue;
            }
            write_file(out / "textures" / (im + ".vtex"), ob);
            ++made;
        }
        std::printf("menu      %d of %zu images -> textures/\n", made, images.size());
        // v0.51.4: the loading screen's WorkingAnim spinner ([Data] loadingprogress.res image
        // common/l4d_spinner -> its material's $basetexture engine/l4d_spinner, an animated
        // texture). Each frame of the top mip is written as textures/vgui/l4d_spinner_<n>.vtex.
        {
            const vmt::Material sm = vl.load("vgui/common/l4d_spinner");
            const std::string bt = sm.found ? vmt::normalize_texture(sm.basetexture()) : std::string();
            std::vector<uint8_t> vb;
            vtf::Texture t;
            int frames = 0;
            if (!bt.empty() && fs.read("materials/" + bt + ".vtf", vb) && vtf::parse(vb, t, &err)) {
                for (int f = 0; f < t.frames; ++f) {
                    vtf::Texture one = t;  // the frame alone: frames lie together within a mip
                    one.frames = 1;
                    one.mip_count = 1;
                    one.hires_offset = t.mip_offset(0) + static_cast<size_t>(f) * t.mip_size(0);
                    std::vector<uint8_t> ob;
                    if (!vmapw::build_vtex(one, 0, ob, &err)) break;
                    write_file(out / "textures/vgui" / ("l4d_spinner_" + std::to_string(f) + ".vtex"), ob);
                    ++frames;
                }
            }
            if (!frames) {
                std::fprintf(stderr, "menu: spinner vgui/common/l4d_spinner: %s\n", bt.empty() ? "material not found" : err.c_str());
                ++failed;
            }
            std::printf("menu      spinner %d frames -> textures/vgui/l4d_spinner_*.vtex\n", frames);
        }
    }

    // v0.59.2: the main menu's background videos. [Bin] engine.dll names them
    // "media/l4d2_background%02d.bik", 1 to 5 (one chosen per session). [Data] each is
    // 1280 x 720, 24 frames a second, 15 s, no sound. Written at the Vita's screen size
    // (960 x 544, what it shows) as H.264 Main profile for the Vita's decoder; [Est] quality
    // 16 (measured: luma PSNR 49.7 dB on average, 48.3 dB at worst, against the source at the
    // same size: no visible loss).
    {
        int made = 0, found = 0;
        bool have_ffmpeg = true;
        for (int i = 1; i <= 5 && have_ffmpeg; ++i) {
            char name[64];
            std::snprintf(name, sizeof name, "media/l4d2_background%02d", i);
            std::vector<uint8_t> bik;
            if (!fs.read(std::string(name) + ".bik", bik)) continue;
            ++found;
            const std::filesystem::path tmp = out / (std::string(name) + ".bik.tmp");
            const std::filesystem::path mp4 = out / (std::string(name) + ".mp4");
            write_file(tmp, bik);
            const int r = run(ffmpeg, {"-hide_banner", "-loglevel", "error", "-y", "-i", tmp.string(), "-an", "-vf",
                                       "scale=960:544:flags=lanczos", "-c:v", "libx264", "-profile:v", "main", "-level", "3.1",
                                       "-pix_fmt", "yuv420p", "-crf", "16", "-preset", "slow", "-movflags", "+faststart",
                                       "-f", "mp4", mp4.string()});
            std::error_code ec;
            std::filesystem::remove(tmp, ec);
            if (r == -1) {
                have_ffmpeg = false;
            } else if (r != 0) {
                std::fprintf(stderr, "menu video %s: FFmpeg failed (%d)\n", name, r);
                ++failed;
            } else {
                ++made;
            }
        }
        if (!have_ffmpeg)
            std::printf("menu      background videos skipped: FFmpeg not found (install it or pass --ffmpeg); the menu shows its still picture\n");
        else
            std::printf("menu      %d of %d background videos -> media/l4d2_background0N.mp4\n", made, found);
    }

    // Font.
    std::vector<uint8_t> cs;
    if (!fs.read("resource/clientscheme.res", cs)) { std::fprintf(stderr, "missing resource/clientscheme.res\n"); return 3; }
    const std::string text(cs.begin(), cs.end());
    std::vector<std::string> files;
    {
        const size_t p = text.find("CustomFontFiles");
        const size_t b = text.find('{', p), e = text.find('}', b);
        if (p != std::string::npos && b != std::string::npos && e != std::string::npos) {
            const std::string blk = text.substr(b, e - b);
            size_t q = 0;
            while ((q = blk.find('"', q)) != std::string::npos) {
                const size_t r = blk.find('"', q + 1);
                if (r == std::string::npos) break;
                const std::string s = blk.substr(q + 1, r - q - 1);
                if (s.find('/') != std::string::npos) files.push_back(s);
                q = r + 1;
            }
        }
    }
    struct Want {
        const char* scheme;  // clientscheme font name
        const char* file;    // output name
        const char* face;    // the face its condition picks for the Vita [Data]
        float tall;
    };
    // HUDHealth: the health number; L4D_Icons: its cross icon (the "," glyph of ToolBox).
    const Want wants[] = {{"InstructorTitle", "instructortitle", "Trade Gothic Bold", 18.f},
                          {"HUDHealth", "hudhealth", "Trade Gothic Bold", 18.f},
                          {"L4D_Icons", "l4d_icons", "ToolBox", 16.f},
                          {"L4D_Icons_large", "l4d_icons_large", "ToolBox", 24.f},  // v1.0.6 voice_self, one's own voice
                          {"HudAmmo", "hudammo", "Trade Gothic Bold", 18.f},
                          // The menu's fonts, from resource/l4d360uischeme.res ($X360 sizes: the
                          // Vita, like the 360, is driven with a pad; not high definition as above).
                          {"MainBold", "mainbold", "Trade Gothic Bold", 20.f},
                          {"DefaultLarge", "defaultlarge", "Trade Gothic Bold", 18.f},
                          {"DefaultMedium", "defaultmedium", "Trade Gothic Bold", 16.f},
                          // v0.51.3: the loading screen's "Loading" (loadingprogress.res LoadingText).
                          {"DefaultBold", "defaultbold", "Trade Gothic Bold", 18.f},
                          {"Default", "uidefault", "Trade Gothic Bold", 14.f},
                          {"FrameTitle", "frametitle", "Trade Gothic Bold", 24.f},
                          // v0.59.2: the dialogs' major title.
                          {"ScreenTitle", "screentitle", "Trade Gothic Bold", 28.f},
                          // v0.60.0: the saferoom stats panel's rows and subtitle ([Data]
                          // TransitionStatsSurvivorHighlight.res DefaultMedium, clientscheme.res's
                          // 12, not the menu scheme's 16). The crawl's fonts (clientscheme
                          // OuttroStatsCrawl 14, ...Underline 16, ...Titles 18, TransitionTitle 24)
                          // are the same face and size as Default, DefaultMedium (menu),
                          // DefaultLarge and FrameTitle above, so the runtime uses those files.
                          {"DefaultMedium (client)", "client_defaultmedium", "Trade Gothic Bold", 12.f},
                          // v1.1.0 the modes' clocks and score boards.
                          {"SurvivalNumbers", "survivalnumbers", "Stubble bold", 38.f},
                          {"HudNumbers", "hudnumbers", "Stubble bold", 28.f},
                          {"PlayerDisplayHealth", "playerdisplayhealth", "Trade Gothic Bold", 15.f}};
    for (const Want& w : wants) {
        ttf::Font font;
        std::string which;
        if (!find_font(fs, files, w.face, &font, &which)) {
            std::fprintf(stderr, "font %s: face \"%s\" not found in CustomFontFiles\n", w.scheme, w.face);
            ++failed;
            continue;
        }
        const float px = std::round(w.tall * static_cast<float>(screen_h) / 480.f);
        const float scale = font.scale_for_cell(px);
        // ASCII and the punctuation the English captions use.
        std::vector<uint32_t> cps;
        for (uint32_t c = 32; c < 127; ++c) cps.push_back(c);
        for (uint32_t c : {0x2019u, 0x2018u, 0x201Cu, 0x201Du, 0x2026u, 0x2013u, 0x2014u, 0xA9u, 0xAEu}) cps.push_back(c);
        std::vector<ttf::Glyph> gl(cps.size());
        for (size_t i = 0; i < cps.size(); ++i) font.render(cps[i], scale, &gl[i]);
        // Shelf packing into a 256-wide atlas, 1 pixel apart.
        const int aw = 256;
        int x = 1, y = 1, row = 0;
        std::vector<vfnt::Glyph> rec(cps.size());
        for (size_t i = 0; i < cps.size(); ++i) {
            if (x + gl[i].w + 1 > aw) { x = 1; y += row + 1; row = 0; }
            rec[i] = {cps[i], static_cast<uint16_t>(x), static_cast<uint16_t>(y), static_cast<uint16_t>(gl[i].w), static_cast<uint16_t>(gl[i].h),
                      static_cast<int16_t>(gl[i].left), static_cast<int16_t>(gl[i].top), gl[i].advance};
            x += gl[i].w + 1;
            row = std::max(row, gl[i].h);
        }
        int ah = 1;
        while (ah < y + row + 1) ah *= 2;
        std::vector<uint8_t> rgba(static_cast<size_t>(aw) * static_cast<size_t>(ah) * 4, 0);
        for (size_t i = 0; i < cps.size(); ++i)
            for (int r = 0; r < gl[i].h; ++r)
                for (int c = 0; c < gl[i].w; ++c) {
                    uint8_t* p = &rgba[((static_cast<size_t>(rec[i].y) + r) * aw + rec[i].x + c) * 4];
                    p[0] = p[1] = p[2] = 255;
                    p[3] = gl[i].alpha[static_cast<size_t>(r) * static_cast<size_t>(gl[i].w) + static_cast<size_t>(c)];
                }
        std::vector<uint8_t> tex;
        vmapw::build_vtex_rgba(aw, ah, rgba, tex);
        const std::string tname = std::string("fonts/") + w.file;
        write_file(out / "textures" / (tname + ".vtex"), tex);
        vfnt::Header h{};
        h.magic = vfnt::kMagic;
        h.version = vfnt::kVersion;
        h.cell = px;
        h.ascent = font.ascent(scale);
        h.glyph_count = static_cast<uint32_t>(rec.size());
        h.atlas_w = static_cast<uint32_t>(aw);
        h.atlas_h = static_cast<uint32_t>(ah);
        std::snprintf(h.texture, sizeof h.texture, "%s", tname.c_str());
        std::snprintf(h.face, sizeof h.face, "%s", font.name(4).c_str());
        std::vector<uint8_t> fb(sizeof h + rec.size() * sizeof(vfnt::Glyph));
        std::memcpy(fb.data(), &h, sizeof h);
        std::memcpy(fb.data() + sizeof h, rec.data(), rec.size() * sizeof(vfnt::Glyph));
        write_file(out / "fonts" / (std::string(w.file) + ".vfnt"), fb);
        std::printf("font      %s: %s at %.0f px (ascent %.1f), %zu glyphs, atlas %dx%d -> fonts/%s.vfnt\n", w.scheme, which.c_str(), px, h.ascent,
                    rec.size(), aw, ah, w.file);
    }
    return failed ? 4 : 0;
}
