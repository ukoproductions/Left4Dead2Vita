// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.49: cube map reflections (source/shared/venv_format.h, tools/l4d2conv/src/envmap.*): the
// converter reads a material's envmap parameters as the engine would, and the runtime reader
// accepts what the converter writes and rejects damaged files.
#include <cmath>
#include <cstring>
#include <vector>

#include "envmap.h"
#include "test.h"
#include "venv_format.h"
#include "vmt.h"

namespace {

vmt::Material mat(const char* text) {
    vmt::Loader l;
    return l.from_text("maps/c1m3_mall/glass/test", text);
}

bool near(float a, float b) { return std::fabs(a - b) < 1e-4f; }

}  // namespace

TEST(envmap_colours_read_both_notations) {
    float c[3];
    CHECK(envmap::parse_color("[.9 .9 .9]", c) && near(c[0], .9f) && near(c[2], .9f));
    CHECK(envmap::parse_color("{255 128 0}", c) && near(c[0], 1.f) && near(c[1], 128 / 255.f) && near(c[2], 0.f));
    CHECK(envmap::parse_color(".5", c) && near(c[1], .5f));
    CHECK(!envmap::parse_color("[x y]", c));
}

TEST(envmap_cube_names_give_positions) {
    float o[3];
    CHECK(envmap::cube_origin("maps/c1m3_mall/c-320_-4223_545", o) && o[0] == -320 && o[1] == -4223 && o[2] == 545);
    CHECK(!envmap::cube_origin("maps/c1m3_mall/cubemapdefault", o));
    CHECK(!envmap::cube_origin("environment maps/metal_generic_002", o));
}

TEST(envmap_material_parameters) {
    envmap::Params p;
    // [Data] glass/urban_glass_02: opaque, masked by its base alpha, tint .9.
    CHECK(envmap::material_params(mat("LightmappedGeneric { $basetexture glass/urban_glass_02 $envmap maps/c1m3_mall/c3267_-2623_544 "
                                      "$basealphaenvmapmask 1 $envmaptint \"[.9 .9 .9]\" }"),
                                  "c1m3_mall", &p));
    CHECK(p.texture == "maps/c1m3_mall/c3267_-2623_544");
    CHECK(p.mask == venvfmt::MASK_INV_BASE_ALPHA && near(p.tint[1], .9f) && p.fresnel == 1.f && p.contrast == 0.f && p.saturation == 1.f);
    // Unpatched env_cubemap falls back to the map's default cube.
    CHECK(envmap::material_params(mat("LightmappedGeneric { $envmap env_cubemap $envmapmask glass/x_ref $fresnelreflection .25 }"), "c1m3_mall", &p));
    CHECK(p.texture == "maps/c1m3_mall/cubemapdefault" && p.mask == venvfmt::MASK_TEXTURE && p.mask_texture == "glass/x_ref" &&
          near(p.fresnel, .25f));
    // The bump map's alpha comes first, then the base alpha, then $envmapmask.
    CHECK(envmap::material_params(mat("LightmappedGeneric { $envmap env_cubemap $bumpmap metal/m_normal $normalmapalphaenvmapmask 1 "
                                      "$basealphaenvmapmask 1 $envmapmask metal/m_mask }"),
                                  "m", &p));
    CHECK(p.mask == venvfmt::MASK_TEXTURE_ALPHA && p.mask_texture == "metal/m_normal");
    CHECK(envmap::material_params(mat("LightmappedGeneric { $envmap env_cubemap $basealphaenvmapmask 1 $envmapmask metal/m_mask }"), "m", &p));
    CHECK(p.mask == venvfmt::MASK_INV_BASE_ALPHA && p.mask_texture.empty());
    // Not reflecting: no envmap, or another shader.
    CHECK(!envmap::material_params(mat("LightmappedGeneric { $basetexture a/b }"), "m", &p));
    CHECK(!envmap::material_params(mat("VertexLitGeneric { $envmap env_cubemap }"), "m", &p));
}

TEST(venv_reader_accepts_written_layout_and_rejects_damage) {
    const uint32_t n = 2;
    std::vector<uint8_t> f(sizeof(venvfmt::VenvHeader) + sizeof(venvfmt::VenvCube) + sizeof(venvfmt::VenvMaterial) + n * n * 18);
    venvfmt::VenvHeader h{};
    memcpy(h.magic, "VENV", 4);
    h.version = venvfmt::kVersion;
    h.file_size = static_cast<uint32_t>(f.size());
    h.cube_count = 1;
    h.material_count = 1;
    venvfmt::VenvCube c{};
    c.size = n;
    c.data_offset = sizeof h + sizeof c + sizeof(venvfmt::VenvMaterial);
    venvfmt::VenvMaterial m{};
    m.material = 7;
    m.mask_name = 0xFFFFFFFFu;
    memcpy(f.data(), &h, sizeof h);
    memcpy(f.data() + sizeof h, &c, sizeof c);
    memcpy(f.data() + sizeof h + sizeof c, &m, sizeof m);
    for (size_t i = c.data_offset; i < f.size(); ++i) f[i] = static_cast<uint8_t>(i);
    venvfmt::View v;
    const char* err = nullptr;
    CHECK(venvfmt::parse(f.data(), f.size(), &v, &err));
    CHECK(v.materials[0].material == 7 && v.face(0, 5) == f.data() + c.data_offset + 5 * n * n * 3 && !v.mask_name(v.materials[0]));
    std::vector<uint8_t> bad = f;
    bad.pop_back();
    CHECK(!venvfmt::parse(bad.data(), bad.size(), &v, &err));  // size mismatch
    bad = f;
    reinterpret_cast<venvfmt::VenvMaterial*>(bad.data() + sizeof h + sizeof c)->cube = 1;
    CHECK(!venvfmt::parse(bad.data(), bad.size(), &v, &err));  // no such cube
    bad = f;
    reinterpret_cast<venvfmt::VenvMaterial*>(bad.data() + sizeof h + sizeof c)->mask_name = 0;
    CHECK(!venvfmt::parse(bad.data(), bad.size(), &v, &err));  // a name with no strings
    bad = f;
    reinterpret_cast<venvfmt::VenvCube*>(bad.data() + sizeof h)->size = 3;
    CHECK(!venvfmt::parse(bad.data(), bad.size(), &v, &err));  // faces past the end
}

TEST_MAIN()
