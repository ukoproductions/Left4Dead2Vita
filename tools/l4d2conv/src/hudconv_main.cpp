// hudconv (task 24b): the HUD's assets from the user's own install, for the game instructor's
// hints first.
//   - scripts/mod_textures.txt (icon names -> sheet rectangles), copied byte for byte;
//   - every sheet it names under vgui/hud/ that the instructor uses (iconsheet), as .vtex;
//   - the health panel images (task 19);
//   - the InstructorTitle, HUDHealth and L4D_Icons fonts of resource/clientscheme.res, rasterised from the game's own
//     .vfont at the Vita's size, as fonts/<name>.vfnt plus its atlas textures/fonts/<name>.vtex.
//
//   hudconv [--game-dir DIR] [--mod left4dead2] [-o OUTDIR] [--screen-h 544]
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
#include <fstream>
#include <map>
#include <string>
#include <vector>

#include "gamefs.h"
#include "kv.h"
#include "ttf.h"
#include "vfnt_format.h"
#include "vmap_writer.h"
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

}  // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
    std::setvbuf(stdout, nullptr, _IONBF, 0);  // the converter window shows each line as it comes
#endif
    std::string out_dir = L4D2CONV_DEFAULT_OUT_DIR, game_dir, mod = "left4dead2";
    if (const char* e = std::getenv("L4D2_GAME_DIR")) game_dir = e;
    if (game_dir.empty()) game_dir = L4D2CONV_DEFAULT_GAME_DIR;
    int screen_h = 544;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&]() { return i + 1 < argc ? std::string(argv[++i]) : std::string(); };
        if (a == "-o") out_dir = next();
        else if (a == "--game-dir") game_dir = next();
        else if (a == "--mod") mod = next();
        else if (a == "--screen-h") screen_h = std::atoi(next().c_str());
        else { std::fprintf(stderr, "usage: hudconv [--game-dir DIR] [--mod NAME] [-o OUTDIR] [--screen-h N]\n"); return 1; }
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
    // Task 19: the local player's health panel (resource/ui/hud/localplayerpanel.res [Data]):
    // its background, the bar images, the Gambler's portrait (the c1 survivor) and the dead
    // overlay.
    for (const char* sheet : {"vgui/hud/iconsheet", "vgui/hud/healthbar_bg_player", "vgui/hud/healthbar_withglow_green",
                              "vgui/hud/healthbar_withglow_orange", "vgui/hud/healthbar_withglow_red", "vgui/hud/healthbar_withglow_white",
                              "vgui/s_panel_gambler", "vgui/s_panel_gambler_incap", "vgui/hud/overlay_dead", "vgui/hud/icon_pistol"}) {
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

    // Main menu (the game's own 360 UI: resource/ui/l4d360ui/mainmenu.res, gamesettings.res,
    // ingamemainmenu.res and the dropdowns): its strings, its images, and the campaigns'
    // chapter list and pictures.
    {
        // The base strings, and the update's (loose in update/resource: the mutations, The
        // Last Stand), which the runtime reads after them.
        for (const char* sf : {"resource/l4d360ui_english.txt", "resource/l4d360ui_tu_english.txt"}) {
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
            "vgui/s_panel_producer", "vgui/s_panel_coach", "vgui/s_panel_mechanic", "vgui/maps/any"};
        // [Data] missions/campaignN.txt (the coop chapters): written as one line per campaign
        // and chapter for the runtime: "campaign<TAB>title token<TAB>image" then
        // "chapter<TAB>map<TAB>name token<TAB>image".
        std::string list = "// hudconv: the campaigns of missions/campaign*.txt (coop)\n";
        int campaigns = 0, chapters = 0;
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
                list += "campaign\t" + std::string(m->get("DisplayTitle")) + "\t" + img + "\n";
                if (!img.empty()) images.push_back("vgui/" + lower(img));
                ++campaigns;
                for (int n = 1; n <= 32; ++n) {
                    const kv::Node* ch = coop->find(std::to_string(n));
                    if (!ch) break;
                    const std::string ci(ch->get("Image"));
                    list += "chapter\t" + lower(std::string(ch->get("Map"))) + "\t" + std::string(ch->get("DisplayName")) + "\t" + ci + "\n";
                    if (!ci.empty()) images.push_back("vgui/" + lower(ci));
                    ++chapters;
                }
            } catch (const std::exception& e) {
                std::fprintf(stderr, "menu: missions/campaign%d.txt: %s\n", c, e.what());
            }
        }
        write_file(out / "resource/menu_missions.txt", std::vector<uint8_t>(list.begin(), list.end()));
        std::printf("menu      %d campaigns, %d chapters -> resource/menu_missions.txt\n", campaigns, chapters);
        int made = 0;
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
                          {"HudAmmo", "hudammo", "Trade Gothic Bold", 18.f},
                          // The menu's fonts, from resource/l4d360uischeme.res ($X360 sizes: the
                          // Vita, like the 360, is driven with a pad; not high definition as above).
                          {"MainBold", "mainbold", "Trade Gothic Bold", 20.f},
                          {"DefaultLarge", "defaultlarge", "Trade Gothic Bold", 18.f},
                          {"DefaultMedium", "defaultmedium", "Trade Gothic Bold", 16.f},
                          {"Default", "uidefault", "Trade Gothic Bold", 14.f},
                          {"FrameTitle", "frametitle", "Trade Gothic Bold", 24.f}};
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
