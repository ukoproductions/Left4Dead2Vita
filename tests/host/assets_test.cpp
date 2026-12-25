// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// VPK / GameFS / VMT / VTF tests on synthetic files generated at test time
// (no Valve data in the repository).
#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>

#include "assets.h"
#include "synth.h"
#include "gamefs.h"
#include "test.h"
#include "vmt.h"
#include "vpk.h"
#include "vtf.h"

#ifndef TEST_TMP_DIR
#error "TEST_TMP_DIR must be defined"
#endif

namespace fs = std::filesystem;

using namespace synth;


TEST(normalize_paths) {
    CHECK_EQ(vpk::normalize_path("Materials\\Metal//DrTrimC.VTF"), std::string("materials/metal/drtrimc.vtf"));
    CHECK_EQ(vpk::normalize_path("./a/b"), std::string("a/b"));
    CHECK_EQ(vmt::normalize_texture("Metal\\DrTrimC"), std::string("metal/drtrimc"));
    CHECK_EQ(vmt::normalize_texture("materials/concrete/x.vtf"), std::string("concrete/x"));
    CHECK_EQ(vmt::normalize_material("TOOLS/ToolsNodraw"), std::string("tools/toolsnodraw"));
}

TEST(dxt_block_decoding) {
    uint8_t out[64];
    // 4-colour mode: c0 = red, c1 = blue, indices 0,1,2,3 in the first row.
    std::vector<uint8_t> b;
    put16(b, 0xF800); put16(b, 0x001F); put32(b, 0xE4);  // row0 indices: 0,1,2,3 (2 bits each)
    vtf::decode_dxt1_block(b.data(), out, false);
    CHECK_EQ(int(out[0]), 255); CHECK_EQ(int(out[2]), 0);       // red
    CHECK_EQ(int(out[4]), 0);   CHECK_EQ(int(out[6]), 255);     // blue
    CHECK_EQ(int(out[8]), 170); CHECK_EQ(int(out[10]), 85);     // 2/3 red + 1/3 blue
    CHECK_EQ(int(out[12]), 85); CHECK_EQ(int(out[14]), 170);
    // 3-colour mode (c0 <= c1): index 3 = transparent black with one-bit alpha.
    std::vector<uint8_t> c;
    put16(c, 0x001F); put16(c, 0xF800); put32(c, 0xFF);   // first 4 texels: index 3
    vtf::decode_dxt1_block(c.data(), out, true);
    CHECK_EQ(int(out[3]), 0);
    CHECK_EQ(int(out[0]), 0);
    vtf::decode_dxt1_block(c.data(), out, false);
    CHECK_EQ(int(out[3]), 255);
    // DXT5 alpha: a0=255, a1=0 (8-level); texel0 idx0=255, texel1 idx1=0, texel2 idx2=(6*255+3)/7=219
    std::vector<uint8_t> d = {255, 0};
    const uint64_t bits = 0 | (1ull << 3) | (2ull << 6);
    for (int i = 0; i < 6; ++i) d.push_back(static_cast<uint8_t>(bits >> (8 * i)));
    put16(d, 0xFFFF); put16(d, 0); put32(d, 0);
    vtf::decode_dxt5_block(d.data(), out);
    CHECK_EQ(int(out[3]), 255);
    CHECK_EQ(int(out[7]), 0);
    CHECK_EQ(int(out[11]), 219);
    CHECK_EQ(int(out[0]), 255);
}

TEST(vtf_mip_chain_v72_and_v74) {
    for (int minor : {2, 4}) {
        vtf::Texture t;
        std::string err;
        CHECK(vtf::parse(make_vtf(minor), t, &err));
        if (!err.empty()) std::printf("  %s\n", err.c_str());
        CHECK_EQ(t.width, 8);
        CHECK_EQ(t.height, 4);
        CHECK_EQ(t.mip_count, 4);
        CHECK_EQ(t.format, int32_t(vtf::DXT1));
        CHECK_EQ(t.pick_mip(256), 0);
        CHECK_EQ(t.pick_mip(4), 1);
        CHECK_EQ(t.pick_mip(1), 3);
        std::vector<uint8_t> px;
        CHECK(vtf::decode_mip(t, 0, px, &err));
        CHECK_EQ(px.size(), size_t(8 * 4 * 4));
        CHECK_EQ(int(px[0]), 255); CHECK_EQ(int(px[1]), 0);           // red
        CHECK_EQ(int(px[(8 * 4 - 1) * 4]), 255);                       // last texel red
        CHECK(vtf::decode_mip(t, 1, px, &err));
        CHECK_EQ(px.size(), size_t(4 * 2 * 4));
        CHECK_EQ(int(px[0]), 0); CHECK_EQ(int(px[1]), 255);           // green
        CHECK(vtf::decode_mip(t, 2, px, &err));
        CHECK_EQ(int(px[2]), 255); CHECK_EQ(int(px[0]), 0);           // blue
        CHECK(vtf::decode_mip(t, 3, px, &err));
        CHECK_EQ(int(px[0]), 255); CHECK_EQ(int(px[1]), 255);         // white
    }
}

TEST(vtf_rejects_bad_input) {
    vtf::Texture t;
    std::string err;
    CHECK(!vtf::parse(std::vector<uint8_t>(10, 0), t, &err));
    std::vector<uint8_t> v = make_vtf(2);
    v.resize(v.size() - 4);  // truncate image data
    CHECK(!vtf::parse(v, t, &err));
    CHECK(err.find("truncated") != std::string::npos);
    v = make_vtf(2);
    v[0] = 'X';
    CHECK(!vtf::parse(v, t, &err));
}

TEST(vtf_uncompressed_swizzles) {
    // 2x1 BGRA8888: texel0 = B1 G2 R3 A4 -> RGBA 3,2,1,4
    std::vector<uint8_t> v = make_vtf(2);
    std::vector<uint8_t> h(v.begin(), v.begin() + 80);
    h[16] = 2; h[17] = 0; h[18] = 1; h[19] = 0;  // 2x1
    h[52] = vtf::BGRA8888; h[53] = h[54] = h[55] = 0;
    h[56] = 1;                                   // 1 mip
    h.insert(h.end(), {1, 2, 3, 4, 10, 20, 30, 40});
    vtf::Texture t;
    std::string err;
    CHECK(vtf::parse(h, t, &err));
    std::vector<uint8_t> px;
    CHECK(vtf::decode_mip(t, 0, px, &err));
    CHECK_EQ(int(px[0]), 3); CHECK_EQ(int(px[1]), 2); CHECK_EQ(int(px[2]), 1); CHECK_EQ(int(px[3]), 4);
    CHECK_EQ(int(px[4]), 30); CHECK_EQ(int(px[7]), 40);
}

TEST(vpk_inline_external_and_preload) {
    const fs::path dir = fs::path(TEST_TMP_DIR) / "vpk_test";
    fs::remove_all(dir);
    const std::string a = "hello inline", b = "external data here", c = "PRELOADrest";
    build_vpk((dir / "pak01").string(), {
        {"txt", "docs", "a", std::vector<uint8_t>(a.begin(), a.end()), 0x7FFF, 0},
        {"txt", "docs", "b", std::vector<uint8_t>(b.begin(), b.end()), 0, 0},
        {"bin", " ", "rootfile", std::vector<uint8_t>(c.begin(), c.end()), 0, 7},
    });
    vpk::Archive ar;
    std::string err;
    CHECK(ar.open((dir / "pak01_dir.vpk").string(), &err));
    CHECK_EQ(ar.size(), size_t(3));
    std::vector<uint8_t> out;
    CHECK(ar.read("DOCS/A.txt", out, &err));
    CHECK_EQ(std::string(out.begin(), out.end()), a);
    CHECK(ar.read("docs/b.txt", out, &err));
    CHECK_EQ(std::string(out.begin(), out.end()), b);
    CHECK(ar.read("rootfile.bin", out, &err));
    CHECK_EQ(std::string(out.begin(), out.end()), c);
    CHECK(!ar.read("docs/missing.txt", out, &err));
    vpk::Archive bad;
    CHECK(!bad.open((dir / "pak01_000.vpk").string(), &err));
}

namespace {
std::vector<uint8_t> bytes(const std::string& s) { return std::vector<uint8_t>(s.begin(), s.end()); }

// A single-file VPK, as add-ons ship: everything inline after the tree.
void build_single_vpk(const fs::path& file, const std::vector<VpkFile>& files) {
    const fs::path base = file.parent_path() / (file.stem().string() + "_tmp");
    build_vpk(base.string(), files);
    fs::rename(base.string() + "_dir.vpk", file);
    fs::remove(base.string() + "_000.vpk");
}
}  // namespace

// Also the fixture for the l4d2vita-convert CLI test (tools/l4d2conv/CMakeLists.txt).
TEST(gamefs_addons_order_and_listing) {
    const fs::path root = fs::path(TEST_TMP_DIR) / "addon_game";
    fs::remove_all(root);
    const fs::path mod = root / "left4dead2";
    write_text(mod / "gameinfo.txt",
               "\"GameInfo\"\n{\n  FileSystem\n  {\n    SearchPaths\n    {\n      Game update\n"
               "      Game |gameinfo_path|.\n    }\n  }\n}\n");
    build_vpk((mod / "pak01").string(), {
        {"txt", "scripts", "x", bytes("base"), 0x7FFF, 0},
        {"txt", "scripts", "only_base", bytes("b"), 0, 0},
        {"nuc", "scripts/vscripts", "secret", bytes("enc"), 0x7FFF, 0},
    });
    write_text(mod / "cfg" / "loose.cfg", "echo hi\n");
    write_text(mod / "downloads" / "cache.txt", "never walked");
    write_text(root / "update" / "scripts" / "only_update.txt", "u");
    const std::string info = "\"AddonInfo\"\n{\n  addontitle \"Alpha Mod\"\n}\n";
    build_single_vpk(mod / "addons" / "alpha.vpk", {
        {"txt", " ", "addoninfo", bytes(info), 0x7FFF, 0},
        {"txt", "scripts", "x", bytes("alpha"), 0x7FFF, 0},
        {"vtf", "materials/a", "t", bytes("VTF"), 0x7FFF, 0},
    });
    build_single_vpk(mod / "addons" / "workshop" / "123.vpk", {
        {"txt", "scripts", "x", bytes("ws"), 0x7FFF, 0},
        {"txt", "missions", "m", bytes("\"mission\" {}"), 0x7FFF, 0},
    });
    build_single_vpk(mod / "addons" / "off.vpk", {{"txt", "scripts", "off_only", bytes("off"), 0x7FFF, 0}});
    write_text(mod / "addons" / "zfolder" / "addoninfo.txt", "\"AddonInfo\" { \"addontitle\" \"Folder\" }");
    write_text(mod / "addons" / "zfolder" / "scripts" / "folder_only.txt", "f");
    write_text(mod / "addons" / "zfolder" / "scripts" / "x.txt", "folder");
    write_text(mod / "addons" / "notanaddon" / "readme.txt", "no addoninfo.txt");
    write_text(mod / "addonlist.txt",
               "\"AddonList\"\n{\n  \"workshop\\123.vpk\" \"1\"\n  \"alpha.vpk\" \"1\"\n  \"off.vpk\" \"0\"\n}\n");

    gamefs::GameFS gfs;
    std::string err;
    CHECK(gfs.mount_gameinfo(root.string(), "left4dead2", &err));
    int n = -1;
    CHECK(gfs.mount_addons(root.string(), "left4dead2", &n, &err));
    if (!err.empty()) std::printf("  %s\n", err.c_str());
    CHECK_EQ(n, 3);  // workshop/123, alpha, zfolder; off is listed "0"
    const auto m = gfs.mounts();
    CHECK_EQ(m.size(), size_t(6));
    if (m.size() != 6) return;
    // addonlist.txt order first, then unlisted by name, then the base search paths.
    CHECK_EQ(m[0].label, std::string("workshop/123"));
    CHECK_EQ(m[0].out, std::string("addons/workshop/123"));
    CHECK_EQ(m[1].label, std::string("alpha"));
    CHECK_EQ(m[1].title, std::string("Alpha Mod"));
    CHECK_EQ(m[2].label, std::string("off"));
    CHECK(!m[2].enabled);
    CHECK_EQ(m[3].label, std::string("zfolder"));
    CHECK_EQ(m[3].title, std::string("Folder"));
    CHECK(m[3].enabled);
    CHECK_EQ(m[4].out, std::string("game/update"));
    CHECK_EQ(m[5].out, std::string("game/left4dead2"));

    std::vector<uint8_t> out;
    CHECK(gfs.read("scripts/x.txt", out));
    CHECK_EQ(std::string(out.begin(), out.end()), std::string("ws"));  // the first add-on wins
    CHECK(gfs.read("scripts/folder_only.txt", out));
    CHECK(gfs.read("scripts/only_base.txt", out));
    CHECK(!gfs.exists("scripts/off_only.txt"));  // disabled add-on is never searched

    std::vector<std::string> paths;
    std::vector<bool> in_vpk;
    gfs.list(5, &paths, &in_vpk);  // base left4dead2: VPK entries + loose, minus addons/ downloads/ and pak01*
    std::sort(paths.begin(), paths.end());
    const std::vector<std::string> want = {"addonlist.txt", "cfg/loose.cfg", "gameinfo.txt", "scripts/only_base.txt",
                                           "scripts/vscripts/secret.nuc", "scripts/x.txt"};
    CHECK(paths == want);
    gfs.list(1, &paths, &in_vpk);
    CHECK_EQ(paths.size(), size_t(3));
    CHECK(gfs.read_from(1, "scripts/x.txt", true, out));
    CHECK_EQ(std::string(out.begin(), out.end()), std::string("alpha"));
    CHECK(gfs.read_from(3, "scripts/x.txt", false, out));
    CHECK_EQ(std::string(out.begin(), out.end()), std::string("folder"));
}

TEST(gamefs_search_order_vmt_patch_and_library) {
    const fs::path root = fs::path(TEST_TMP_DIR) / "game_test";
    fs::remove_all(root);
    write_text(root / "mymod" / "gameinfo.txt",
               "\"GameInfo\"\n{\n  FileSystem\n  {\n    SearchPaths\n    {\n"
               "      Game update\n      Game+Mod |gameinfo_path|.\n      GameBin bin\n      Game missing_dir\n"
               "    }\n  }\n}\n");
    // update/ (searched first) overrides one material as a loose file.
    write_text(root / "update" / "materials" / "test" / "wall.vmt",
               "\"LightmappedGeneric\" { \"$basetexture\" \"test/override\" }");
    const std::string wall = "LightmappedGeneric\n{\n \"$baseTexture\" \"Test\\\\Wall\"\n \"$translucent\" \"1\"\n}\n";
    const std::string patch = "patch { include \"materials/test/base.vmt\" insert { \"$alphatest\" \"1\" } "
                              "replace { \"$basetexture\" \"test/patched\" } }";
    const std::string base = "WorldVertexTransition { \"$basetexture\" \"test/wall\" \"$basetexture2\" \"test/b2\" }";
    const std::vector<uint8_t> tex = make_vtf(2);
    build_vpk((root / "mymod" / "pak01").string(), {
        {"vmt", "materials/test", "wall", std::vector<uint8_t>(wall.begin(), wall.end()), 0x7FFF, 0},
        {"vmt", "materials/test", "patched", std::vector<uint8_t>(patch.begin(), patch.end()), 0, 0},
        {"vmt", "materials/test", "base", std::vector<uint8_t>(base.begin(), base.end()), 0, 0},
        {"vtf", "materials/test", "patched", tex, 0, 0},
    });

    gamefs::GameFS gfs;
    std::string err;
    CHECK(gfs.mount_gameinfo(root.string(), "mymod", &err));
    if (!err.empty()) std::printf("  %s\n", err.c_str());
    CHECK_EQ(gfs.mounts().size(), size_t(2));  // update + mymod; bin is GameBin, missing_dir absent
    std::vector<uint8_t> out;
    std::string src;
    CHECK(gfs.read("materials/test/wall.vmt", out, &src));
    CHECK_EQ(src, std::string("update (loose)"));  // first search path wins

    vmt::Loader loader{&gfs};
    vmt::Material wallm = loader.load("TEST/WALL");
    CHECK(wallm.found);
    CHECK_EQ(wallm.basetexture(), std::string("test/override"));

    vmt::Material direct = loader.from_text("x", wall);
    CHECK_EQ(direct.shader, std::string("lightmappedgeneric"));
    CHECK_EQ(direct.basetexture(), std::string("test/wall"));
    CHECK(direct.translucent());
    CHECK(!direct.alphatest());

    vmt::Material p = loader.load("test/patched");
    CHECK(p.found);
    CHECK_EQ(p.shader, std::string("worldvertextransition"));
    CHECK_EQ(p.basetexture(), std::string("test/patched"));
    CHECK_EQ(p.basetexture2(), std::string("test/b2"));
    CHECK(p.alphatest());

    CHECK(!loader.load("test/nonexistent").found);

    assets::Options o;
    o.max_dim = 4;
    assets::Library lib = assets::resolve(gfs, {"test/patched", "test/nonexistent", "test/wall"}, o);
    CHECK_EQ(lib.materials.size(), size_t(3));
    // test/patched (ok), test/b2 (the WVT second layer, missing VTF), test/override (missing VTF)
    CHECK_EQ(lib.textures.size(), size_t(3));
    CHECK(lib.materials[0].texture2 >= 0);
    CHECK(!lib.textures[static_cast<size_t>(lib.materials[0].texture2)].ok);
    CHECK_EQ(lib.textures[static_cast<size_t>(lib.materials[0].texture2)].name, std::string("test/b2"));
    CHECK_EQ(lib.materials[2].texture2, -1);  // LightmappedGeneric: no second layer
    const auto& t0 = lib.textures[static_cast<size_t>(lib.materials[0].texture)];
    CHECK(t0.ok);
    CHECK_EQ(t0.full_w, 8);
    CHECK_EQ(t0.w, 4);  // mip 1 picked for max_dim 4
    CHECK_EQ(int(t0.rgba[1]), 255);  // green mip
    CHECK_EQ(lib.materials[1].texture, -1);
    CHECK(!lib.textures[static_cast<size_t>(lib.materials[2].texture)].ok);
    std::vector<mesh::TexSize> sz = lib.uv_sizes();
    CHECK_EQ(sz[0].w, 8);
    CHECK_EQ(sz[0].h, 4);
    CHECK_EQ(sz[2].w, 0);
}

TEST(vmt_base_alpha_mask_follows_the_sdk_shaders) {
    // [SDK] VertexLitGeneric's output alpha leaves the base alpha out when it is a mask.
    vmt::Loader loader{};
    auto mask = [&](const char* text) { return loader.from_text("x", text).base_alpha_is_mask(); };
    CHECK(!mask("\"VertexLitGeneric\" { \"$basetexture\" \"a\" }"));
    CHECK(mask("\"VertexLitGeneric\" { \"$basetexture\" \"a\" \"$envmap\" \"env_cubemap\" \"$basealphaenvmapmask\" \"1\" }"));
    // With a bump map the bump shader has no base-alpha envmap mask: the alpha is opacity.
    CHECK(!mask("\"VertexLitGeneric\" { \"$bumpmap\" \"n\" \"$basealphaenvmapmask\" \"1\" }"));
    CHECK(mask("\"VertexLitGeneric\" { \"$bumpmap\" \"n\" \"$selfillum\" \"1\" }"));
    CHECK(mask("\"UnlitGeneric\" { \"$selfillum\" \"1\" }"));
    CHECK(mask("\"VertexLitGeneric\" { \"$blendtintbybasealpha\" \"1\" }"));
    // Phong (skin shader): $basemapalphaphongmask makes the alpha a mask; without it, opacity.
    CHECK(mask("\"VertexLitGeneric\" { \"$bumpmap\" \"n\" \"$phong\" \"1\" \"$basemapalphaphongmask\" \"1\" }"));
    CHECK(!mask("\"VertexLitGeneric\" { \"$bumpmap\" \"n\" \"$phong\" \"1\" }"));
    CHECK(!mask("\"LightmappedGeneric\" { \"$basealphaenvmapmask\" \"1\" }"));  // not these shaders
}

TEST(vmt_proxies_hide_infected_only_materials_from_survivors) {
    // 0.55.13: the game's infected-only tools materials (tools/climb_versus, tools/wrongway) set
    // $alpha through PlayerTeam; for a survivor (team 2) it is 0, for the infected (3) it is not.
    vmt::Loader loader{};
    const char* climb =
        "UnlitGeneric { $basetexture \"tools/climb\" $additive 1 $proxRange 0.0 $proxTeam 1.0 $one 1.0\n"
        " Proxies { PlayerTeam { team 3 resultVar $proxTeam }\n"
        "  Subtract { srcVar1 $one srcVar2 $proxRange resultVar $alpha }\n"
        "  Multiply { srcVar1 $alpha srcVar2 $proxTeam resultVar $alpha }\n"
        "  TextureScroll { texturescrollvar $baseTextureTransform texturescrollrate 1 } } }";
    const vmt::Material c = loader.from_text("x", climb);
    CHECK_EQ(c.proxies.size(), size_t(4));
    CHECK(c.hidden_from(2));
    CHECK(!c.hidden_from(3));
    CHECK(c.proxy_alpha(3) == 1.f);
    // PlayerProximity is not evaluated here, but zero times any distance is still zero.
    const char* wrongway =
        "UnlitGeneric { $translucent 1 $proxRange 0.0 $proxTeam 1.0 $one 1.0\n"
        " Proxies { PlayerProximity { scale .004 resultVar $proxRange }\n"
        "  PlayerTeam { team 3 resultVar $proxTeam }\n"
        "  Subtract { srcVar1 $one srcVar2 $proxRange resultVar $alpha }\n"
        "  Multiply { srcVar1 $alpha srcVar2 $proxTeam resultVar $alpha } } }";
    const vmt::Material w = loader.from_text("x", wrongway);
    CHECK(w.hidden_from(2));
    CHECK(!w.hidden_from(3));
    CHECK(std::isnan(w.proxy_alpha(3)));  // depends on the distance
    // Plain tools materials the game draws, $no_draw and $alpha 0.
    CHECK(!loader.from_text("x", "LightmappedGeneric { $basetexture \"tools/toolsblack\" }").hidden_from(2));
    CHECK(loader.from_text("x", "LightmappedGeneric { $basetexture \"a\" $no_draw 1 }").hidden_from(2));
    CHECK(loader.from_text("x", "LightmappedGeneric { $basetexture \"a\" $alpha 0 }").hidden_from(2));
    CHECK(!loader.from_text("x", "LightmappedGeneric { $basetexture \"a\" $alpha 0.5 }").hidden_from(2));
}

TEST(uv_projection_matches_hammer_formula) {
    mesh::Mesh m;
    mesh::Face f;
    f.material = m.material_index("x");
    f.idx = {m.add_vertex({0, 0, 0}), m.add_vertex({128, 0, 0}), m.add_vertex({128, 0, 64})};
    f.uaxis = {{1, 0, 0}, 16, 0.25};   // u = (x / 0.25 + 16) / 512
    f.vaxis = {{0, 0, -1}, 0, 0.5};    // v = (-z / 0.5) / 256
    m.faces.push_back(f);
    mesh::compute_uvs(m, {{512, 256}});
    const auto& uv = m.faces[0].uv;
    CHECK_EQ(uv.size(), size_t(3));
    CHECK_NEAR(uv[0][0], 16.0 / 512, 1e-6);
    CHECK_NEAR(uv[1][0], (512.0 + 16) / 512, 1e-6);
    CHECK_NEAR(uv[2][1], -128.0 / 256, 1e-6);
    mesh::compute_uvs(m, {{0, 0}});  // unknown size -> 512x512 fallback
    CHECK_NEAR(m.faces[0].uv[2][1], -128.0 / 512, 1e-6);
}

TEST_MAIN()
