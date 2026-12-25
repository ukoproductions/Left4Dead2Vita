// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "preview.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <limits>

namespace preview {

using geom::cross;
using geom::dot;
using geom::normalize;
using vmf::Vec3;

namespace {

constexpr double kPi = 3.14159265358979323846;

struct Basis {
    Vec3 right, up, fwd;
};

Basis basis_from_angles(double yaw_deg, double pitch_deg) {
    const double y = yaw_deg * kPi / 180.0, p = pitch_deg * kPi / 180.0;
    Basis b;
    b.fwd = {std::cos(p) * std::cos(y), std::cos(p) * std::sin(y), -std::sin(p)};
    b.right = normalize(cross(b.fwd, Vec3{0, 0, 1}));
    if (geom::length(b.right) < 0.5) b.right = {1, 0, 0};  // looking straight up/down
    b.up = cross(b.right, b.fwd);
    return b;
}

struct SV {  // projected vertex
    double x, y;  // pixels
    double iz;    // 1/depth (perspective) or -depth (ortho); larger = closer
    double wgt;   // perspective weight: 1/depth (perspective) or 1 (ortho)
    double u, v;  // texture coordinates (repeats)
    double b;     // blend factor (second texture layer)
    double ls = 0, lt = 0;  // lightmap luxel coordinates (lit faces)
    double cr = 1, cg = 1, cb = 1;  // vertex colour (vertex-lit props)
};

struct Affine {  // a*x + b*y + c over the screen
    double a = 0, b = 0, c = 0;
    double at(double x, double y) const { return a * x + b * y + c; }
};

}  // namespace

Image render(const mesh::Mesh& m, const Camera& cam, int w, int h, RenderStats* stats,
             const std::vector<TexView>* textures) {
    Image img;
    img.w = w;
    img.h = h;
    img.rgb.assign(static_cast<size_t>(w) * h * 3, 0);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const uint8_t g = static_cast<uint8_t>(28 + 20 * y / std::max(1, h - 1));
            uint8_t* p = &img.rgb[(static_cast<size_t>(y) * w + x) * 3];
            p[0] = g; p[1] = g; p[2] = static_cast<uint8_t>(g + 8);
        }
    std::vector<double> zbuf(static_cast<size_t>(w) * h, -std::numeric_limits<double>::infinity());
    RenderStats st;

    const bool persp = cam.mode == Camera::Mode::Perspective;
    Basis B;
    if (cam.mode == Camera::Mode::Top) B = {{1, 0, 0}, {0, 1, 0}, {0, 0, -1}};
    else B = basis_from_angles(cam.yaw_deg, cam.pitch_deg);

    // Optional cut plane (keep z <= cut).
    std::optional<geom::Plane> cut;
    if (cam.cut_above_z) cut = geom::Plane{{0, 0, 1}, *cam.cut_above_z};

    // Ortho framing: fit projected bounds of all (cut) vertices.
    double ox = 0, oy = 0, oscale = 1;
    if (!persp) {
        double x0 = 1e300, x1 = -1e300, y0 = 1e300, y1 = -1e300;
        for (const Vec3& v : m.verts) {
            if (cut && v.z > *cam.cut_above_z) continue;
            const double px = dot(v, B.right), py = dot(v, B.up);
            x0 = std::min(x0, px); x1 = std::max(x1, px);
            y0 = std::min(y0, py); y1 = std::max(y1, py);
        }
        if (x1 < x0) { x0 = y0 = -1; x1 = y1 = 1; }
        const double margin = 0.04;
        oscale = std::min(w * (1 - 2 * margin) / std::max(1e-9, x1 - x0), h * (1 - 2 * margin) / std::max(1e-9, y1 - y0));
        ox = w * 0.5 - oscale * (x0 + x1) * 0.5;
        oy = h * 0.5 + oscale * (y0 + y1) * 0.5;
    }
    const double focal = (w * 0.5) / std::tan(cam.fov_deg * kPi / 360.0);
    const double near_z = 2.0;
    const Vec3 light = normalize(Vec3{0.35, 0.55, 0.75});

    std::vector<Vec3> poly;
    std::vector<SV> sv;
    for (const mesh::Face& f : m.faces) {
        // Back-face culling: faces are CCW seen from the front, `normal` points to the front.
        if (persp) {
            if (dot(f.normal, cam.eye - m.verts[f.idx[0]]) <= 0) { ++st.faces_culled; continue; }
        } else if (dot(f.normal, B.fwd) >= 0) { ++st.faces_culled; continue; }

        poly.clear();
        for (uint32_t i : f.idx) poly.push_back(m.verts[i]);
        if (cut) geom::clip_winding(poly, *cut, 1e-6);
        if (persp) {
            // Clip against the near plane in world space: keep dot(v - eye, fwd) >= near_z.
            geom::Plane np{B.fwd * -1.0, -(dot(B.fwd, cam.eye) + near_z)};
            geom::clip_winding(poly, np, 1e-6);
        }
        if (poly.size() < 3) { ++st.faces_culled; continue; }

        const TexView* tex = nullptr;
        if (textures && f.material < textures->size() && (*textures)[f.material].rgba) tex = &(*textures)[f.material];
        const double tw = tex && tex->full_w > 0 ? tex->full_w : 512, th = tex && tex->full_h > 0 ? tex->full_h : 512;
        const double us = f.uaxis.scale != 0 ? f.uaxis.scale : 0.25, vs = f.vaxis.scale != 0 ? f.vaxis.scale : 0.25;

        // Displacement triangles: UVs come from the undisplaced grid (uv_pos) and the blend factor
        // is per corner, so both are interpolated barycentrically over the displaced triangle.
        const bool propf = f.kind == mesh::FaceKind::Prop && f.uv.size() == 3 && f.idx.size() == 3;
        const bool dispf = propf || (f.uv_pos.size() == f.idx.size() && f.idx.size() == 3);
        double cu[3] = {0, 0, 0}, cv[3] = {0, 0, 0}, cb[3] = {0, 0, 0}, cls[3] = {0, 0, 0}, clt[3] = {0, 0, 0};
        double crgb[3][3] = {{1, 1, 1}, {1, 1, 1}, {1, 1, 1}};  // vertex-lit corners (x2 applied)
        const bool vlit = f.lightmap == mesh::Face::kVertexLit && f.corner_rgba.size() == 3;
        Vec3 P0, E1, E2;
        double d00 = 0, d01 = 0, d11 = 0, den = 1;
        if (dispf) {
            for (int k = 0; k < 3; ++k) {
                if (propf) {  // model UVs, already in texture repeats
                    cu[k] = f.uv[k][0];
                    cv[k] = f.uv[k][1];
                    if (vlit)
                        for (int ch = 0; ch < 3; ++ch) crgb[k][ch] = 2.0 * f.corner_rgba[static_cast<size_t>(k)][static_cast<size_t>(ch)] / 255.0;
                    continue;
                }
                if (f.lightmap >= 0) {  // displacement lightmaps map over the flat grid
                    cls[k] = dot(f.uv_pos[k], f.lm_s.axis) + f.lm_s.offset;
                    clt[k] = dot(f.uv_pos[k], f.lm_t.axis) + f.lm_t.offset;
                }
                cu[k] = (dot(f.uv_pos[k], f.uaxis.axis) / us + f.uaxis.offset) / tw;
                cv[k] = (dot(f.uv_pos[k], f.vaxis.axis) / vs + f.vaxis.offset) / th;
                cb[k] = f.blend.size() == 3 ? f.blend[k] : 0.0;
            }
            P0 = m.verts[f.idx[0]];
            E1 = m.verts[f.idx[1]] - P0;
            E2 = m.verts[f.idx[2]] - P0;
            d00 = dot(E1, E1); d01 = dot(E1, E2); d11 = dot(E2, E2);
            den = d00 * d11 - d01 * d01;
            if (std::fabs(den) < 1e-12) den = 1e-12;
        }

        sv.clear();
        for (const Vec3& v : poly) {
            double tu, tv, tb = 0, lsb = 0, ltb = 0, vr = 1, vg = 1, vb = 1;
            if (dispf) {
                const Vec3 dp = v - P0;
                const double d20 = dot(dp, E1), d21 = dot(dp, E2);
                const double bb = (d11 * d20 - d01 * d21) / den, bc = (d00 * d21 - d01 * d20) / den, ba = 1 - bb - bc;
                tu = ba * cu[0] + bb * cu[1] + bc * cu[2];
                tv = ba * cv[0] + bb * cv[1] + bc * cv[2];
                tb = ba * cb[0] + bb * cb[1] + bc * cb[2];
                lsb = ba * cls[0] + bb * cls[1] + bc * cls[2];
                vr = ba * crgb[0][0] + bb * crgb[1][0] + bc * crgb[2][0];
                vg = ba * crgb[0][1] + bb * crgb[1][1] + bc * crgb[2][1];
                vb = ba * crgb[0][2] + bb * crgb[1][2] + bc * crgb[2][2];
                ltb = ba * clt[0] + bb * clt[1] + bc * clt[2];
            } else {
                // Planar texture projection evaluated at every (possibly clipped) vertex.
                tu = (dot(v, f.uaxis.axis) / us + f.uaxis.offset) / tw;
                tv = (dot(v, f.vaxis.axis) / vs + f.vaxis.offset) / th;
            }
            double ls = f.lightmap >= 0 ? dot(v, f.lm_s.axis) + f.lm_s.offset : 0;
            double lt = f.lightmap >= 0 ? dot(v, f.lm_t.axis) + f.lm_t.offset : 0;
            if (dispf && !propf && f.lightmap >= 0) { ls = lsb; lt = ltb; }
            if (persp) {
                const Vec3 p = v - cam.eye;
                const double cz = dot(p, B.fwd);
                sv.push_back({w * 0.5 + dot(p, B.right) / cz * focal, h * 0.5 - dot(p, B.up) / cz * focal, 1.0 / cz, 1.0 / cz, tu, tv, tb, ls, lt, vr, vg, vb});
            } else {
                sv.push_back({ox + dot(v, B.right) * oscale, oy - dot(v, B.up) * oscale, -dot(v, B.fwd), 1.0, tu, tv, tb, ls, lt, vr, vg, vb});
            }
        }

        // Signed screen area; make edge functions positive inside.
        double area2 = 0;
        for (size_t i = 0; i < sv.size(); ++i) {
            const SV& a = sv[i];
            const SV& b = sv[(i + 1) % sv.size()];
            area2 += a.x * b.y - b.x * a.y;
        }
        if (std::fabs(area2) < 1e-9) { ++st.faces_culled; continue; }
        const double orient = area2 > 0 ? 1.0 : -1.0;

        // iz is affine in screen space for planar polygons: iz = A*x + B*y + C.
        // Solve from the triangle with the largest area for stability.
        size_t bi = 1;
        double best = 0;
        for (size_t i = 1; i + 1 < sv.size(); ++i) {
            const double a = std::fabs((sv[i].x - sv[0].x) * (sv[i + 1].y - sv[0].y) - (sv[i + 1].x - sv[0].x) * (sv[i].y - sv[0].y));
            if (a > best) { best = a; bi = i; }
        }
        const SV &p0 = sv[0], &p1 = sv[bi], &p2 = sv[bi + 1];
        const double det = (p1.x - p0.x) * (p2.y - p0.y) - (p2.x - p0.x) * (p1.y - p0.y);
        if (std::fabs(det) < 1e-12) { ++st.faces_culled; continue; }
        auto fit = [&](double a0, double a1, double a2) {
            Affine r;
            r.a = ((a1 - a0) * (p2.y - p0.y) - (a2 - a0) * (p1.y - p0.y)) / det;
            r.b = ((a2 - a0) * (p1.x - p0.x) - (a1 - a0) * (p2.x - p0.x)) / det;
            r.c = a0 - r.a * p0.x - r.b * p0.y;
            return r;
        };
        const Affine zf = fit(p0.iz, p1.iz, p2.iz);
        const double zA = zf.a, zB = zf.b, zC = zf.c;
        // u*wgt, v*wgt and wgt are affine in screen space (perspective-correct texturing).
        const Affine wf = fit(p0.wgt, p1.wgt, p2.wgt);
        const Affine uf = fit(p0.u * p0.wgt, p1.u * p1.wgt, p2.u * p2.wgt);
        const Affine vf = fit(p0.v * p0.wgt, p1.v * p1.wgt, p2.v * p2.wgt);
        const Affine bf = fit(p0.b * p0.wgt, p1.b * p1.wgt, p2.b * p2.wgt);
        const Affine lsf = fit(p0.ls * p0.wgt, p1.ls * p1.wgt, p2.ls * p2.wgt);
        const Affine ltf = fit(p0.lt * p0.wgt, p1.lt * p1.wgt, p2.lt * p2.wgt);
        const Affine crf = fit(p0.cr * p0.wgt, p1.cr * p1.wgt, p2.cr * p2.wgt);
        const Affine cgf = fit(p0.cg * p0.wgt, p1.cg * p1.wgt, p2.cg * p2.wgt);
        const Affine cbf = fit(p0.cb * p0.wgt, p1.cb * p1.wgt, p2.cb * p2.wgt);
        const mesh::Lightmap* lmap = f.lightmap >= 0 && static_cast<size_t>(f.lightmap) < m.lightmaps.size() ? &m.lightmaps[static_cast<size_t>(f.lightmap)] : nullptr;

        double rgbf[3];
        mesh::material_color(m.materials[f.material], rgbf);
        // Baked lighting replaces the fake directional term (fullbright faces: 1).
        const double shade = f.lightmap == mesh::Face::kFakeLit ? 0.45 + 0.55 * (0.5 + 0.5 * dot(f.normal, light)) : 1.0;
        // Subtle per-face variation so coplanar neighbours are distinguishable.
        const double jitter = 0.94 + 0.06 * static_cast<double>((static_cast<uint64_t>(f.side_id) * 2654435761u >> 8) & 0xFF) / 255.0;
        uint8_t col[3], edge[3];
        for (int c = 0; c < 3; ++c) {
            double v = rgbf[c] * shade * jitter;
            if (f.kind == mesh::FaceKind::Displacement) v = v * 0.75 + 0.25 * (c == 1 ? 0.8 : 0.3);  // greenish tint
            col[c] = static_cast<uint8_t>(std::clamp(v, 0.0, 1.0) * 255);
            edge[c] = static_cast<uint8_t>(col[c] * 0.35);
        }

        double minx = 1e300, maxx = -1e300, miny = 1e300, maxy = -1e300;
        for (const SV& p : sv) {
            minx = std::min(minx, p.x); maxx = std::max(maxx, p.x);
            miny = std::min(miny, p.y); maxy = std::max(maxy, p.y);
        }
        const int ix0 = std::max(0, static_cast<int>(std::floor(minx)));
        const int ix1 = std::min(w - 1, static_cast<int>(std::ceil(maxx)));
        const int iy0 = std::max(0, static_cast<int>(std::floor(miny)));
        const int iy1 = std::min(h - 1, static_cast<int>(std::ceil(maxy)));
        if (ix0 > ix1 || iy0 > iy1) { ++st.faces_culled; continue; }

        // Precompute edges: e(x,y) = (a*x + b*y + c) * orient, normalised to pixel distance.
        struct E { double a, b, c; };
        std::vector<E> edges(sv.size());
        for (size_t i = 0; i < sv.size(); ++i) {
            const SV& a = sv[i];
            const SV& b = sv[(i + 1) % sv.size()];
            double ea = -(b.y - a.y), eb = (b.x - a.x);
            double ec = -(ea * a.x + eb * a.y);
            const double len = std::sqrt(ea * ea + eb * eb);
            if (len < 1e-12) { edges[i] = {0, 0, 1e9}; continue; }
            edges[i] = {ea * orient / len, eb * orient / len, ec * orient / len};
        }
        // With y pointing down the sign convention flips; detect with the centroid.
        double cx = 0, cy = 0;
        for (const SV& p : sv) { cx += p.x; cy += p.y; }
        cx /= sv.size(); cy /= sv.size();
        double s = 0;
        for (const E& e : edges) s += e.a * cx + e.b * cy + e.c;
        if (s < 0) for (E& e : edges) { e.a = -e.a; e.b = -e.b; e.c = -e.c; }

        bool drew = false;
        for (int y = iy0; y <= iy1; ++y) {
            const double py = y + 0.5;
            for (int x = ix0; x <= ix1; ++x) {
                const double px = x + 0.5;
                double dmin = 1e300;
                bool inside = true;
                for (const E& e : edges) {
                    const double d = e.a * px + e.b * py + e.c;
                    if (d < -0.0) { inside = false; break; }
                    dmin = std::min(dmin, d);
                }
                if (!inside) continue;
                const double iz = zA * px + zB * py + zC;
                const size_t k = static_cast<size_t>(y) * w + x;
                if (iz <= zbuf[k]) continue;
                uint8_t* p = &img.rgb[k * 3];
                if (tex) {
                    const double wg = wf.at(px, py);
                    double u = uf.at(px, py) / wg, v = vf.at(px, py) / wg;
                    u -= std::floor(u);
                    v -= std::floor(v);
                    const int tx = std::min(tex->w - 1, static_cast<int>(u * tex->w));
                    const int ty = std::min(tex->h - 1, static_cast<int>(v * tex->h));
                    const uint8_t* t = tex->rgba + (static_cast<size_t>(ty) * tex->w + tx) * 4;
                    uint8_t mixed[4];
                    if (tex->rgba2) {
                        const double bl = std::clamp(bf.at(px, py) / wg, 0.0, 1.0);
                        const int tx2 = std::min(tex->w2 - 1, static_cast<int>(u * tex->w2));
                        const int ty2 = std::min(tex->h2 - 1, static_cast<int>(v * tex->h2));
                        const uint8_t* t2 = tex->rgba2 + (static_cast<size_t>(ty2) * tex->w2 + tx2) * 4;
                        for (int q = 0; q < 4; ++q) mixed[q] = static_cast<uint8_t>(t[q] * (1 - bl) + t2[q] * bl);
                        t = mixed;
                    }
                    if (tex->alphatest && t[3] < 128) continue;
                    double s = (cam.outline && dmin < 1.0) ? shade * 0.6 : shade;
                    double lmc[3] = {1, 1, 1};
                    if (vlit) {
                        const double wg3 = wf.at(px, py);
                        lmc[0] = crf.at(px, py) / wg3;
                        lmc[1] = cgf.at(px, py) / wg3;
                        lmc[2] = cbf.at(px, py) / wg3;
                    }
                    if (lmap) {  // bilinear lightmap sample, x2 (stored at half brightness)
                        const double wg2 = wf.at(px, py);
                        const double fs = std::clamp(lsf.at(px, py) / wg2, 0.0, double(lmap->w - 1));
                        const double ft = std::clamp(ltf.at(px, py) / wg2, 0.0, double(lmap->h - 1));
                        const int s0 = std::min(lmap->w - 1, int(fs)), t0 = std::min(lmap->h - 1, int(ft));
                        const int s1 = std::min(lmap->w - 1, s0 + 1), t1 = std::min(lmap->h - 1, t0 + 1);
                        const double as = fs - s0, at = ft - t0;
                        for (int c = 0; c < 3; ++c) {
                            auto L = [&](int ss, int tt) { return lmap->rgba[(size_t(tt) * lmap->w + ss) * 4 + c] / 255.0; };
                            lmc[c] = 2.0 * ((L(s0, t0) * (1 - as) + L(s1, t0) * as) * (1 - at) + (L(s0, t1) * (1 - as) + L(s1, t1) * as) * at);
                        }
                    }
                    if (tex->translucent) {
                        const double a = t[3] / 255.0;
                        for (int c = 0; c < 3; ++c)
                            p[c] = static_cast<uint8_t>(std::clamp(p[c] * (1 - a) + t[c] * s * lmc[c] * a, 0.0, 255.0));
                    } else {
                        zbuf[k] = iz;
                        for (int c = 0; c < 3; ++c) p[c] = static_cast<uint8_t>(std::clamp(t[c] * s * lmc[c], 0.0, 255.0));
                    }
                } else {
                    zbuf[k] = iz;
                    const uint8_t* c = (cam.outline && dmin < 1.0) ? edge : col;
                    p[0] = c[0]; p[1] = c[1]; p[2] = c[2];
                }
                ++st.pixels_written;
                drew = true;
            }
        }
        if (drew) ++st.faces_drawn;
        else ++st.faces_culled;
    }
    if (cam.fog && persp) {
        const vmapfmt::Fog& f = *cam.fog;
        const double th = std::tan(cam.fov_deg * 0.5 * 3.14159265358979 / 180.0), tv = th * h / w;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const size_t k = static_cast<size_t>(y) * w + x;
                if (!std::isfinite(zbuf[k]) || zbuf[k] <= 0) continue;
                const double nx = (x + 0.5 - w * 0.5) / (w * 0.5), ny = (y + 0.5 - h * 0.5) / (h * 0.5);
                const double d = (1.0 / zbuf[k]) * std::sqrt(1 + nx * nx * th * th + ny * ny * tv * tv);
                uint8_t* p = &img.rgb[k * 3];
                if (f.far_z > 0 && d > f.far_z) {
                    const uint8_t g = static_cast<uint8_t>(28 + 20 * y / std::max(1, h - 1));  // background, as above
                    p[0] = g; p[1] = g; p[2] = static_cast<uint8_t>(g + 8);
                    continue;
                }
                if (!f.enabled) continue;
                const double a = std::clamp((d - f.start) / (f.end - f.start), 0.0, 1.0) * f.max_density;
                for (int c = 0; c < 3; ++c) p[c] = static_cast<uint8_t>(std::clamp(p[c] * (1 - a) + f.color[c] * 255.0 * a, 0.0, 255.0));
            }
    }
    if (stats) *stats = st;
    return img;
}

uint32_t crc32(const uint8_t* data, size_t n, uint32_t crc) {
    static uint32_t table[256];
    static bool init = false;
    if (!init) {
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
        init = true;
    }
    crc = ~crc;
    for (size_t i = 0; i < n; ++i) crc = table[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
    return ~crc;
}

uint32_t adler32(const uint8_t* data, size_t n) {
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < n; ++i) {
        a = (a + data[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    return (b << 16) | a;
}

namespace {

void put_be32(std::vector<uint8_t>& v, uint32_t x) {
    v.push_back(static_cast<uint8_t>(x >> 24)); v.push_back(static_cast<uint8_t>(x >> 16));
    v.push_back(static_cast<uint8_t>(x >> 8)); v.push_back(static_cast<uint8_t>(x));
}

void put_chunk(std::vector<uint8_t>& out, const char type[4], const std::vector<uint8_t>& data) {
    put_be32(out, static_cast<uint32_t>(data.size()));
    std::vector<uint8_t> td(type, type + 4);
    td.insert(td.end(), data.begin(), data.end());
    out.insert(out.end(), td.begin(), td.end());
    put_be32(out, crc32(td.data(), td.size()));
}

}  // namespace

bool write_png(const Image& img, const std::string& path, std::string* error) {
    // Raw scanlines with filter byte 0.
    std::vector<uint8_t> raw;
    const int ch = img.channels == 4 ? 4 : 3;
    raw.reserve(static_cast<size_t>(img.h) * (img.w * ch + 1));
    for (int y = 0; y < img.h; ++y) {
        raw.push_back(0);
        const uint8_t* row = &img.rgb[static_cast<size_t>(y) * img.w * ch];
        raw.insert(raw.end(), row, row + img.w * ch);
    }
    // zlib stream with stored (uncompressed) deflate blocks.
    std::vector<uint8_t> z = {0x78, 0x01};
    size_t pos = 0;
    do {
        const size_t len = std::min<size_t>(65535, raw.size() - pos);
        const bool final_block = pos + len == raw.size();
        z.push_back(final_block ? 1 : 0);
        z.push_back(static_cast<uint8_t>(len)); z.push_back(static_cast<uint8_t>(len >> 8));
        z.push_back(static_cast<uint8_t>(~len)); z.push_back(static_cast<uint8_t>(~len >> 8));
        z.insert(z.end(), raw.begin() + static_cast<std::ptrdiff_t>(pos), raw.begin() + static_cast<std::ptrdiff_t>(pos + len));
        pos += len;
    } while (pos < raw.size());
    put_be32(z, adler32(raw.data(), raw.size()));

    std::vector<uint8_t> out = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    std::vector<uint8_t> ihdr;
    put_be32(ihdr, static_cast<uint32_t>(img.w));
    put_be32(ihdr, static_cast<uint32_t>(img.h));
    // 8-bit, colour type 2 (RGB) or 6 (RGBA), deflate, no filter, no interlace
    ihdr.insert(ihdr.end(), {8, static_cast<uint8_t>(ch == 4 ? 6 : 2), 0, 0, 0});
    put_chunk(out, "IHDR", ihdr);
    put_chunk(out, "IDAT", z);
    put_chunk(out, "IEND", {});

    std::ofstream f(path, std::ios::binary);
    if (!f.write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size()))) {
        if (error) *error = "cannot write " + path;
        return false;
    }
    return true;
}

}  // namespace preview
