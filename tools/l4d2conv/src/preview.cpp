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
};

}  // namespace

Image render(const mesh::Mesh& m, const Camera& cam, int w, int h, RenderStats* stats) {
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

        sv.clear();
        for (const Vec3& v : poly) {
            if (persp) {
                const Vec3 p = v - cam.eye;
                const double cz = dot(p, B.fwd);
                sv.push_back({w * 0.5 + dot(p, B.right) / cz * focal, h * 0.5 - dot(p, B.up) / cz * focal, 1.0 / cz});
            } else {
                sv.push_back({ox + dot(v, B.right) * oscale, oy - dot(v, B.up) * oscale, -dot(v, B.fwd)});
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
        const double zA = ((p1.iz - p0.iz) * (p2.y - p0.y) - (p2.iz - p0.iz) * (p1.y - p0.y)) / det;
        const double zB = ((p2.iz - p0.iz) * (p1.x - p0.x) - (p1.iz - p0.iz) * (p2.x - p0.x)) / det;
        const double zC = p0.iz - zA * p0.x - zB * p0.y;

        double rgbf[3];
        mesh::material_color(m.materials[f.material], rgbf);
        const double shade = 0.45 + 0.55 * (0.5 + 0.5 * dot(f.normal, light));
        // Subtle per-face variation so coplanar neighbours are distinguishable.
        const double jitter = 0.94 + 0.06 * static_cast<double>((static_cast<uint64_t>(f.side_id) * 2654435761u >> 8) & 0xFF) / 255.0;
        uint8_t col[3], edge[3];
        for (int c = 0; c < 3; ++c) {
            double v = rgbf[c] * shade * jitter;
            if (f.kind == mesh::FaceKind::DisplacementBase) v = v * 0.6 + 0.4 * (c == 1 ? 0.8 : 0.3);  // greenish tint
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
                zbuf[k] = iz;
                uint8_t* p = &img.rgb[k * 3];
                const uint8_t* c = dmin < 1.0 ? edge : col;
                p[0] = c[0]; p[1] = c[1]; p[2] = c[2];
                ++st.pixels_written;
                drew = true;
            }
        }
        if (drew) ++st.faces_drawn;
        else ++st.faces_culled;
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
    raw.reserve(static_cast<size_t>(img.h) * (img.w * 3 + 1));
    for (int y = 0; y < img.h; ++y) {
        raw.push_back(0);
        const uint8_t* row = &img.rgb[static_cast<size_t>(y) * img.w * 3];
        raw.insert(raw.end(), row, row + img.w * 3);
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
    ihdr.insert(ihdr.end(), {8, 2, 0, 0, 0});  // 8-bit, RGB, deflate, no filter, no interlace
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
