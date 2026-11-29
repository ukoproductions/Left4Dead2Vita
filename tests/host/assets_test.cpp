// VPK / GameFS / VMT / VTF tests on synthetic files generated at test time
// (no Valve data in the repository).
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>

#include "assets.h"
#include "gamefs.h"
#include "test.h"
#include "vmt.h"
#include "vpk.h"
#include "vtf.h"

#ifndef TEST_TMP_DIR
#error "TEST_TMP_DIR must be defined"
#endif

namespace fs = std::filesystem;

namespace {

void put32(std::vector<uint8_t>& v, uint32_t x) { for (int i = 0; i < 4; ++i) v.push_back(static_cast<uint8_t>(x >> (8 * i))); }
void put16(std::vector<uint8_t>& v, uint16_t x) { v.push_back(static_cast<uint8_t>(x)); v.push_back(static_cast<uint8_t>(x >> 8)); }
void putz(std::vector<uint8_t>& v, const std::string& s) { v.insert(v.end(), s.begin(), s.end()); v.push_back(0); }

void write_file(const fs::path& p, const std::vector<uint8_t>& d) {
    fs::create_directories(p.parent_path());
    std::ofstream f(p, std::ios::binary);
    f.write(reinterpret_cast<const char*>(d.data()), static_cast<std::streamsize>(d.size()));
}
void write_text(const fs::path& p, const std::string& s) { write_file(p, std::vector<uint8_t>(s.begin(), s.end())); }

struct VpkFile {
    std::string ext, dir, name;
    std::vector<uint8_t> data;
    uint16_t archive;   // 0x7FFF inline, else external archive index
    uint16_t preload;   // bytes of `data` stored as preload in the tree
};

// Writes "<base>_dir.vpk" (v1) and "<base>_000.vpk".
void build_vpk(const std::string& base, const std::vector<VpkFile>& files) {
    std::vector<uint8_t> tree, inline_data, ext0;
    // Group by ext then dir (tree requires it).
    std::vector<std::string> exts;
    for (const auto& f : files) if (std::find(exts.begin(), exts.end(), f.ext) == exts.end()) exts.push_back(f.ext);
    for (const auto& e : exts) {
        putz(tree, e);
        std::vector<std::string> dirs;
        for (const auto& f : files) if (f.ext == e && std::find(dirs.begin(), dirs.end(), f.dir) == dirs.end()) dirs.push_back(f.dir);
        for (const auto& d : dirs) {
            putz(tree, d);
            for (const auto& f : files) {
                if (f.ext != e || f.dir != d) continue;
                putz(tree, f.name);
                std::vector<uint8_t>& store = f.archive == 0x7FFF ? inline_data : ext0;
                put32(tree, 0);  // crc (unchecked)
                put16(tree, f.preload);
                put16(tree, f.archive);
                put32(tree, static_cast<uint32_t>(store.size()));
                put32(tree, static_cast<uint32_t>(f.data.size() - f.preload));
                put16(tree, 0xFFFF);
                tree.insert(tree.end(), f.data.begin(), f.data.begin() + f.preload);
                store.insert(store.end(), f.data.begin() + f.preload, f.data.end());
            }
            tree.push_back(0);
        }
        tree.push_back(0);
    }
    tree.push_back(0);
    std::vector<uint8_t> dir;
    put32(dir, 0x55AA1234u);
    put32(dir, 1);
    put32(dir, static_cast<uint32_t>(tree.size()));
    dir.insert(dir.end(), tree.begin(), tree.end());
    dir.insert(dir.end(), inline_data.begin(), inline_data.end());
    write_file(base + "_dir.vpk", dir);
    write_file(base + "_000.vpk", ext0);
}

// DXT1 block of a single solid 565 colour (indices all 0, c0 > c1 so 4-colour mode).
void dxt1_solid(std::vector<uint8_t>& v, uint16_t c565) {
    put16(v, c565);
    put16(v, 0);
    put32(v, 0);
}

// 8x4 DXT1 VTF with 4 mips; mip0 red, mip1 green, mip2 blue, mip3 white.
std::vector<uint8_t> make_vtf(int minor) {
    std::vector<uint8_t> v;
    const uint32_t header = minor >= 3 ? 96 : 80;  // 80 + one 8-byte resource entry (+ pad) for 7.3+
    v.insert(v.end(), {'V', 'T', 'F', 0});
    put32(v, 7);
    put32(v, static_cast<uint32_t>(minor));
    put32(v, header);
    put16(v, 8);   // width
    put16(v, 4);   // height
    put32(v, 0);   // flags
    put16(v, 1);   // frames
    put16(v, 0);   // first frame
    put32(v, 0);   // padding
    for (int i = 0; i < 3; ++i) put32(v, 0);  // reflectivity
    put32(v, 0);   // padding
    put32(v, 0);   // bumpmap scale (float 0)
    put32(v, vtf::DXT1);
    v.push_back(4);                            // mip count
    put32(v, static_cast<uint32_t>(vtf::FMT_NONE));  // low-res format (none)
    v.push_back(0);
    v.push_back(0);                            // low-res w/h
    put16(v, 1);                               // depth
    while (v.size() < 68) v.push_back(0);
    put32(v, minor >= 3 ? 1 : 0);              // resource count
    while (v.size() < 80) v.push_back(0);
    if (minor >= 3) {
        v.insert(v.end(), {0x30, 0, 0, 0});
        put32(v, header);                      // high-res data offset
    }
    while (v.size() < header) v.push_back(0);
    dxt1_solid(v, 0xFFFF);           // mip3 1x1 white
    dxt1_solid(v, 0x001F);           // mip2 2x1 blue
    dxt1_solid(v, 0x07E0);           // mip1 4x2 green
    dxt1_solid(v, 0xF800);           // mip0 8x4 red (2 blocks)
    dxt1_solid(v, 0xF800);
    return v;
}

}  // namespace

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
    CHECK_EQ(lib.textures.size(), size_t(2));  // test/patched (ok) + test/override (missing VTF)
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
