// The physics core's convex shapes and narrow phase (engine/src/Physics/Core/Shape.cpp: HullData::Build and
// FromTriangles, Shape's Support, SupportFeature, Bounds, Mass, OuterRadius and InnerRadius, SortPolygon;
// engine/src/Physics/Core/Collide.cpp: GjkDistance, EpaPenetration, Collide, ReduceContacts) against their OkayScript
// port (okayscript/engine/physics/shape.okay and collide.okay, through shape_c.okay and collide_c.okay, compiled with
// `okayscript build --emit obj` and linked here). Hulls are built on both sides from the same point clouds: random clouds and cube corners, spheres of points,
// fewer than 4 points, points on a line or a plane, repeats, points with a NaN or an infinity, over 4,096 points; each
// must have the same corners, triangles (indices, normal and plane bits), centroid and volume, and so must hulls taken
// from triangles (the built hulls' triangles with flipped windings, slivers and bad indices). Every shape kind but the
// mesh (sphere, box, capsule, cylinder, cone, hull, triangle, plane) with random sizes, also zero and huge, is asked
// for support points and features along random directions (axes, near-axes, zero, -0), for its world box at random
// transforms, its mass at random densities and its outer and inner radius: the same bits each time.
// Then pairs of every kind (planes too), placed apart, touching, overlapping and deep inside each other at random
// rotations, with speculative distances from 0 to 1: GJK's result (overlap, distance, points, normal, iterations), EPA's
// (ok, normal, depth, points) and Collide's (hit, normal, every contact point, separation and normal) must be the same
// bits; and ReduceContacts on random point sets. Mesh shapes: triangle lists (surfaces, closed boxes, soups),
// height grids (NaN heights, too few rows, zero-wide cells) and both seen through scales (also zero and negative):
// the same triangles in the same order for random boxes, the same bounds, and the same manifolds against every convex
// kind on either side. SortPolygon's order depends on atan2f and the cylinder and cone caps'
// corners on cosf and sinf, which okay.math rounds correctly where glibc may be 1 ulp off; no difference came from them
// in these runs (on Windows the test rounds them correctly on the C++ side too, see below). With OKAY_INTEROP_TIMING=1 it also times both sides. Our own code.
#include "c_abi.hpp"

#include <cmath>
#include "okay/Physics/Core/PMath.hpp"
#include "okay/Physics/Core/Shape.hpp"
#include "okay/Physics/Core/DynamicTree.hpp"
#include "okay/Physics/Core/Horizon.hpp"

// On Windows, Shape.cpp's atan2f, cosf and sinf (SortPolygon and the cylinder and cone caps) are those of MinGW's C
// library, which need not round as glibc's do; there they are computed in double and rounded once (what okay.math's
// float versions do), so the check stays exact. On Linux the engine's code runs with the C library unchanged.
#ifdef _WIN32
namespace std {
inline float OkayTestAtan2(float y, float x) { return float(std::atan2(double(y), double(x))); }
inline float OkayTestCos(float x) { return float(std::cos(double(x))); }
inline float OkayTestSin(float x) { return float(std::sin(double(x))); }
}  // namespace std
#define atan2 OkayTestAtan2
#define cos OkayTestCos
#define sin OkayTestSin
#endif
#include "../../../engine/src/Physics/Core/DynamicTree.cpp"
#include "../../../engine/src/Physics/Core/Shape.cpp"
#ifdef _WIN32
#undef atan2
#undef cos
#undef sin
#endif
#include "../../../engine/src/Physics/Core/Collide.cpp"

#include "compare_util.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <vector>

using namespace okay::phys;

namespace {
struct Desc {
    int32_t kind;
    V3 halfExtents;
    float radius;
    float halfHeight;
    V3 tri[3];
    V3 planeNormal;
    float planeOffset;
    uint64_t hull;
    uint64_t mesh;
};
static_assert(sizeof(Desc) == 96 && sizeof(HullData::Tri) == 24 && sizeof(MassProps) == 52 && sizeof(Xf) == 28,
              "shape_c.okay's Desc, HullTri, MassProps and Xf have these layouts");
} // namespace

extern "C" {
OKAY_C uint64_t okay_phys_hull_build(const V3* pts, uint64_t n);
OKAY_C uint64_t okay_phys_hull_from_triangles(const V3* v, uint64_t nv, const int32_t* t, uint64_t nt);
OKAY_C void okay_phys_hull_destroy(uint64_t h);
OKAY_C uint64_t okay_phys_hull_verts(uint64_t h, V3* out, uint64_t room);
OKAY_C uint64_t okay_phys_hull_tris(uint64_t h, HullData::Tri* out, uint64_t room);
OKAY_C void okay_phys_hull_info(uint64_t h, V3* centroid, float* volume);
OKAY_C uint64_t okay_phys_mesh_triangles(const Tri3* t, uint64_t n);
OKAY_C uint64_t okay_phys_mesh_grid(int32_t cols, int32_t rows, float x0, float z0, float cx, float cz, const float* h,
                                    uint64_t n);
OKAY_C uint64_t okay_phys_mesh_scaled(uint64_t m, V3 scale);
OKAY_C void okay_phys_mesh_destroy(uint64_t m);
OKAY_C uint64_t okay_phys_mesh_collect(uint64_t m, Aabb box, Tri3* out, uint64_t room);
OKAY_C void okay_phys_mesh_bounds(uint64_t m, Aabb* out);
OKAY_C uint64_t okay_phys_shape_make(Desc d);
OKAY_C void okay_phys_shape_destroy(uint64_t s);
OKAY_C V3 okay_phys_shape_support(uint64_t s, V3 d);
OKAY_C int32_t okay_phys_shape_feature(uint64_t s, V3 d, V3* out40, V3* normal);
OKAY_C void okay_phys_shape_bounds(uint64_t s, Xf x, Aabb* out);
OKAY_C void okay_phys_shape_mass(uint64_t s, float density, MassProps* out);
OKAY_C float okay_phys_shape_outer_radius(uint64_t s);
OKAY_C float okay_phys_shape_inner_radius(uint64_t s);
OKAY_C void okay_phys_sort_polygon(V3* pts, uint64_t count, V3 n);
OKAY_C void okay_phys_gjk_distance(uint64_t a, Xf xa, uint64_t b, Xf xb, DistanceResult* out);
OKAY_C void okay_phys_epa_penetration(uint64_t a, Xf xa, uint64_t b, Xf xb, PenetrationResult* out);
OKAY_C bool okay_phys_collide(uint64_t a, Xf xa, uint64_t b, Xf xb, float speculative, Manifold* out);
OKAY_C int32_t okay_phys_reduce_contacts(ContactPoint* pts, uint64_t count, V3 n);
}
static_assert(sizeof(DistanceResult) == 48 && sizeof(PenetrationResult) == 44 && sizeof(ContactPoint) == 40 &&
              sizeof(Manifold) == 180, "collide.okay's results have these layouts");

namespace {

V3 RandV(InputRandom& r, float lo, float hi) { return V3{RandIn(r, lo, hi), RandIn(r, lo, hi), RandIn(r, lo, hi)}; }
// t1 * a + t2 * b + nrm * c with a, b, c drawn in that order (C++ leaves the order of a sum's operands open, and GCC
// picks differently on arm64 and x86-64).
V3 Spread(InputRandom& r, V3 t1, V3 t2, V3 nrm) {
    const float a = RandIn(r, -3, 3), b = RandIn(r, -3, 3), c = RandIn(r, -0.01f, 0.01f);
    return t1 * a + t2 * b + nrm * c;
}
Q RandQ(InputRandom& r) {
    if (r.Below(6) == 0) return Q{};
    return NormalizeQ(Q{RandIn(r, -1, 1), RandIn(r, -1, 1), RandIn(r, -1, 1), RandIn(r, -1, 1)});
}
// A direction: random, along an axis, near an axis, zero or -0.
V3 RandDir(InputRandom& r) {
    switch (r.Below(10)) {
    case 0: { V3 d; d[(int)r.Below(3)] = r.Below(2) ? 1.0f : -1.0f; return d; }
    case 1: { V3 d = RandV(r, -0.05f, 0.05f); d[(int)r.Below(3)] = r.Below(2) ? 1.0f : -1.0f; return d; }
    case 2: return r.Below(2) ? V3{} : V3{-0.0f, -0.0f, -0.0f};
    case 3: { V3 d = RandV(r, -1, 1); d[(int)r.Below(3)] = 0.0f; return d; }
    default: { const V3 d = RandV(r, -1, 1); return d * (r.Below(4) == 0 ? 100.0f : 1.0f); }
    }
}

std::vector<V3> RandCloud(InputRandom& r, uint32_t& kindOut) {
    std::vector<V3> p;
    uint32_t kind = r.Below(12);
    if (kind == 6 && r.Below(8) != 0) kind = 8;   // the 4,200-point clouds are slow to wrap: about 1 in 100
    kindOut = kind;
    const float s = r.Below(5) == 0 ? RandIn(r, 0.001f, 0.1f) : RandIn(r, 0.2f, 20.0f);
    const V3 at = r.Below(3) == 0 ? RandV(r, -50, 50) : V3{};
    switch (kind) {
    case 0: for (int i = 0, n = int(r.Below(4)); i < n; ++i) p.push_back(at + RandV(r, -s, s)); break;   // < 4 points
    case 1: { const V3 d = RandV(r, -1, 1); for (int i = 0; i < 8; ++i) p.push_back(at + d * RandIn(r, -s, s)); break; }   // a line
    case 2: {   // a plane
        const V3 u = RandV(r, -1, 1), v = RandV(r, -1, 1);
        for (int i = 0, n = 4 + int(r.Below(30)); i < n; ++i) {
            const float a = RandIn(r, -s, s), b = RandIn(r, -s, s);
            p.push_back(at + u * a + v * b);
        }
        break;
    }
    case 3: for (int i = 0; i < 8; ++i) p.push_back(at + V3{(i & 1) ? s : -s, (i & 2) ? s : -s, (i & 4) ? s : -s}); break;
    case 4: {   // points on a sphere (many coplanar-ish faces)
        for (int i = 0, n = 20 + int(r.Below(200)); i < n; ++i) p.push_back(at + Normalize(RandV(r, -1, 1)) * s);
        break;
    }
    case 5: {   // repeats and a NaN / infinity
        for (int i = 0; i < 12; ++i) p.push_back(at + RandV(r, -s, s));
        for (int i = 0; i < 12; ++i) p.push_back(p[(size_t)r.Below(12)]);
        p.push_back(V3{std::numeric_limits<float>::quiet_NaN(), 0, 0});
        p.push_back(V3{0, std::numeric_limits<float>::infinity(), 0});
        break;
    }
    case 6: for (int i = 0; i < 4200; ++i) p.push_back(at + RandV(r, -s, s)); break;   // past kMaxInput
    case 7: {   // a cylinder of points (rings: many points on each face plane); the circle by its rational
        // parametrisation ((1 - t^2, 2t) / (1 + t^2)), so the inputs need no C library function and are the same everywhere
        for (int i = 0; i < 16; ++i) {
            const float t = -1.0f + float(i) / 8.0f, w = 1.0f + t * t;
            const float cx = (1.0f - t * t) / w, cz = 2.0f * t / w;
            for (float sgn : {1.0f, -1.0f}) {
                p.push_back(at + V3{s * cx * sgn, s, s * cz * sgn});
                p.push_back(at + V3{s * cx * sgn, -s, s * cz * sgn});
            }
        }
        break;
    }
    default: for (int i = 0, n = 4 + int(r.Below(60)); i < n; ++i) p.push_back(at + RandV(r, -s, s));
    }
    return p;
}

int hullsFlat = 0;

bool SameHull(const HullData& c, uint64_t o, const char* name, int i) {
    std::vector<V3> ov(c.verts.size() + 8);
    std::vector<HullData::Tri> ot(c.tris.size() + 8);
    const uint64_t nv = okay_phys_hull_verts(o, ov.data(), ov.size());
    const uint64_t nt = okay_phys_hull_tris(o, ot.data(), ot.size());
    bool ok = SameIntShown((long long)c.verts.size(), (long long)nv, name, i);
    ok = SameIntShown((long long)c.tris.size(), (long long)nt, name, i) && ok;
    if (!ok) return false;
    for (size_t k = 0; k < nv; ++k) ok = SameVec3(c.verts[k], ov[k], name, i) && ok;
    for (size_t k = 0; k < nt; ++k) {
        ok = SameIntShown(c.tris[k].a, ot[k].a, name, i) && SameIntShown(c.tris[k].b, ot[k].b, name, i) &&
             SameIntShown(c.tris[k].c, ot[k].c, name, i) && SameVec3(c.tris[k].n, ot[k].n, name, i) &&
             SameBits(c.tris[k].d, ot[k].d, name, i) && ok;
    }
    V3 cen;
    float vol;
    okay_phys_hull_info(o, &cen, &vol);
    ok = SameVec3(c.centroid, cen, name, i) && SameBits(c.volume, vol, name, i) && ok;
    return ok;
}

int CompareHulls(std::vector<std::shared_ptr<HullData>>& keepC, std::vector<uint64_t>& keepO) {
    int bad = 0, n = 0, fromTris = 0;
    for (int i = 0; i < 3000; ++i) {
        InputRandom r(0x5a11ULL + uint64_t(i) * 104729u);
        uint32_t kind;
        const std::vector<V3> pts = RandCloud(r, kind);
        const auto c = HullData::Build(pts);
        const uint64_t o = okay_phys_hull_build(pts.data(), pts.size());
        ++n;
        if (!SameHull(*c, o, "hull", i)) ++bad;
        hullsFlat += kind <= 2;
        // the same hull from its triangles: windings flipped now and then, a sliver, and sometimes a bad index
        std::vector<int32_t> tris;
        for (const auto& t : c->tris) {
            if (r.Below(3) == 0) { tris.push_back(t.a); tris.push_back(t.c); tris.push_back(t.b); }
            else { tris.push_back(t.a); tris.push_back(t.b); tris.push_back(t.c); }
        }
        if (r.Below(4) == 0 && !tris.empty()) { tris.push_back(tris[0]); tris.push_back(tris[0]); tris.push_back(tris[1]); }
        if (r.Below(10) == 0 && !tris.empty()) tris[(size_t)r.Below(uint32_t(tris.size()))] = r.Below(2) ? -1 : 70000;
        const std::vector<int> tv(tris.begin(), tris.end());
        const auto ct = HullData::FromTriangles(c->verts, tv);
        const uint64_t ot = okay_phys_hull_from_triangles(c->verts.data(), c->verts.size(), tris.data(), tris.size());
        ++fromTris;
        if (!SameHull(*ct, ot, "hull from triangles", i)) ++bad;
        okay_phys_hull_destroy(ot);
        if (i % 10 == 0 && kind != 6) { keepC.push_back(c); keepO.push_back(o); }
        else okay_phys_hull_destroy(o);
    }
    ReportCount("hulls built", n, bad);
    std::printf("hulls from triangles: %d; flat, line or tiny clouds: %d\n", fromTris, hullsFlat);
    return bad;
}

Shape RandShape(InputRandom& r, const std::vector<std::shared_ptr<HullData>>& hulls, size_t& hullIndex) {
    const float big = r.Below(10) == 0 ? 100.0f : 1.0f;
    auto size = [&]() { return r.Below(15) == 0 ? 0.0f : RandIn(r, 0.01f, 3.0f) * big; };
    // Two sizes for one call are drawn into names first, the second argument's before the first's (the order x86-64's
    // g++ picked when they were drawn inside the call): C++ leaves the order of a call's arguments open, and GCC on
    // arm64 picks the other one, which gave those runs other shapes than the expected output's.
    switch (r.Below(8)) {
    case 0: return Shape::Sphere(size());
    case 1: return Shape::Box(V3{size(), size(), size()});
    case 2: { const float second = size(), first = size(); return Shape::Capsule(first, second); }
    case 3: { const float second = size(), first = size(); return Shape::Cylinder(first, second); }
    case 4: { const float second = size(), first = size(); return Shape::Cone(first, second); }
    case 5: hullIndex = r.Below(uint32_t(hulls.size())); return Shape::Hull(hulls[hullIndex]);
    case 6: { const V3 a = RandV(r, -2, 2) * big, b = RandV(r, -2, 2) * big, c = RandV(r, -2, 2) * big; return Shape::Triangle(a, b, c); }
    default: { const V3 n = RandV(r, -1, 1); const float d = RandIn(r, -5, 5); return Shape::Plane(n, d); }
    }
}

Desc ShapeDescFor(const Shape& s, uint64_t hull, uint64_t mesh = 0) {
    Desc d;
    d.kind = int32_t(s.type);
    d.halfExtents = s.halfExtents;
    d.radius = s.radius;
    d.halfHeight = s.halfHeight;
    for (int k = 0; k < 3; ++k) d.tri[k] = s.tri[k];
    d.planeNormal = s.planeNormal;
    d.planeOffset = s.planeOffset;
    d.hull = s.type == ShapeType::Hull ? hull : 0;
    d.mesh = s.type == ShapeType::Mesh ? mesh : 0;
    return d;
}

int CompareShapes(const std::vector<std::shared_ptr<HullData>>& hulls, const std::vector<uint64_t>& hullsO) {
    int bad = 0, n = 0, supports = 0, features = 0, faces = 0, boxes = 0, masses = 0;
    for (int i = 0; i < 6000; ++i) {
        InputRandom r(0xbeefULL + uint64_t(i) * 15485863u);
        size_t hi = 0;
        const Shape c = RandShape(r, hulls, hi);
        const uint64_t o = okay_phys_shape_make(ShapeDescFor(c, hullsO[hi]));
        bool ok = true;
        for (int k = 0; k < 24; ++k) {
            const V3 d = RandDir(r);
            ok = SameVec3(c.Support(d), okay_phys_shape_support(o, d), "support", i) && ok;
            ++supports;
            if (c.type == ShapeType::Plane && k > 4) continue;
            V3 fc[40], fo[40], nc, no;
            const int cc = c.SupportFeature(d, fc, nc);
            const int co = okay_phys_shape_feature(o, d, fo, &no);
            ++features;
            faces += cc >= 3;
            if (!SameIntShown(cc, co, "feature count", i)) { ok = false; continue; }
            ok = SameVec3(nc, no, "feature normal", i) && ok;
            for (int q = 0; q < cc; ++q) ok = SameVec3(fc[q], fo[q], "feature point", i) && ok;
        }
        for (int k = 0; k < 6; ++k) {
            const Xf x{r.Below(4) == 0 ? V3{} : RandV(r, -100, 100), RandQ(r)};
            Aabb bo;
            okay_phys_shape_bounds(o, x, &bo);
            const Aabb bc = c.Bounds(x);
            ok = SameVec3(bc.lo, bo.lo, "bounds", i) && SameVec3(bc.hi, bo.hi, "bounds", i) && ok;
            ++boxes;
        }
        const float density = r.Below(5) == 0 ? 1.0f : RandIn(r, 0.01f, 8000.0f);
        MassProps mo;
        okay_phys_shape_mass(o, density, &mo);
        const MassProps mc = c.Mass(density);
        ok = SameBits(mc.mass, mo.mass, "mass", i) && SameVec3(mc.com, mo.com, "centre of mass", i) && ok;
        for (int a = 0; a < 3; ++a)
            for (int b = 0; b < 3; ++b) ok = SameBits(mc.inertia.m[a][b], mo.inertia.m[a][b], "inertia", i) && ok;
        ++masses;
        ok = SameBits(c.OuterRadius(), okay_phys_shape_outer_radius(o), "outer radius", i) && ok;
        ok = SameBits(c.InnerRadius(), okay_phys_shape_inner_radius(o), "inner radius", i) && ok;
        okay_phys_shape_destroy(o);
        ++n;
        if (!ok) ++bad;
    }
    ReportCount("shapes", n, bad);
    std::printf("support points: %d, features: %d (faces: %d), world boxes: %d, masses: %d\n", supports, features, faces,
                boxes, masses);
    return bad;
}

int ComparePolygonOrder() {
    int bad = 0, n = 0;
    for (int i = 0; i < 20000; ++i) {
        InputRandom r(0x50a7ULL + uint64_t(i) * 7u);
        const int count = int(r.Below(33));
        const V3 nrm = r.Below(4) == 0 ? V3{0, 1, 0} : Normalize(RandV(r, -1, 1));
        V3 t1, t2;
        Basis(nrm, t1, t2);
        V3 pc[32], po[32];
        for (int k = 0; k < count; ++k) {   // points around a centre in the plane, some repeated, a little off it
            pc[k] = r.Below(8) == 0 && k > 0 ? pc[r.Below(uint32_t(k))]
                                              : Spread(r, t1, t2, nrm);
            po[k] = pc[k];
        }
        SortPolygon(pc, count, nrm);
        okay_phys_sort_polygon(po, uint64_t(count), nrm);
        bool ok = true;
        for (int k = 0; k < count; ++k) ok = SameVec3(pc[k], po[k], "sort polygon", i) && ok;
        ++n;
        if (!ok) ++bad;
    }
    ReportCount("polygons sorted", n, bad);
    return bad;
}

void Timing(const std::vector<std::shared_ptr<HullData>>& hulls, const std::vector<uint64_t>& hullsO) {
    if (!TimingWanted()) return;
    InputRandom r(9);
    std::vector<Shape> cs;
    std::vector<uint64_t> os;
    for (int i = 0; i < 64; ++i) {
        size_t hi = 0;
        Shape s = RandShape(r, hulls, hi);
        if (s.type == ShapeType::Plane) s = Shape::Box(V3{1, 2, 3});
        os.push_back(okay_phys_shape_make(ShapeDescFor(s, hullsO[hi])));
        cs.push_back(s);
    }
    std::vector<V3> dirs;
    for (int i = 0; i < 4096; ++i) dirs.push_back(RandDir(r));
    float sink = 0;
    const double sc = BestSeconds([&]() {
        for (size_t s = 0; s < cs.size(); ++s) for (const V3& d : dirs) sink += cs[s].Support(d).x;
    });
    const double so = BestSeconds([&]() {
        for (size_t s = 0; s < os.size(); ++s) for (const V3& d : dirs) sink += okay_phys_shape_support(os[s], d).x;
    });
    TimingLine("shape support", sc, so, double(cs.size() * dirs.size()), "call");
    const double fc = BestSeconds([&]() {
        V3 out[40], n;
        for (size_t s = 0; s < cs.size(); ++s) for (size_t d = 0; d < 512; ++d) sink += float(cs[s].SupportFeature(dirs[d], out, n));
    });
    const double fo = BestSeconds([&]() {
        V3 out[40], n;
        for (size_t s = 0; s < os.size(); ++s) for (size_t d = 0; d < 512; ++d) sink += float(okay_phys_shape_feature(os[s], dirs[d], out, &n));
    });
    TimingLine("shape feature", fc, fo, double(cs.size() * 512), "call");
    std::vector<std::vector<V3>> clouds;
    for (int i = 0; i < 40; ++i) {
        std::vector<V3> p;
        for (int k = 0; k < 200; ++k) p.push_back(RandV(r, -5, 5));
        clouds.push_back(p);
    }
    const double hc = BestSeconds([&]() { for (const auto& p : clouds) sink += HullData::Build(p)->volume; });
    const double ho = BestSeconds([&]() {
        for (const auto& p : clouds) { const uint64_t h = okay_phys_hull_build(p.data(), p.size()); sink += 1; okay_phys_hull_destroy(h); }
    });
    TimingLine("hull of 200 points", hc, ho, double(clouds.size()), "hull");
    for (uint64_t o : os) okay_phys_shape_destroy(o);
    if (sink == 42.0f) std::fprintf(stderr, "-\n");
}


bool SameContact(const ContactPoint& a, const ContactPoint& b, const char* name, int i) {
    bool ok = SameVec3(a.pA, b.pA, name, i);
    ok = SameVec3(a.pB, b.pB, name, i) && ok;
    ok = SameBits(a.separation, b.separation, name, i) && ok;
    return SameVec3(a.normal, b.normal, name, i) && ok;
}

int CompareCollide(const std::vector<std::shared_ptr<HullData>>& hulls, const std::vector<uint64_t>& hullsO) {
    int bad = 0, n = 0, gjk = 0, epa = 0, epaOk = 0, hits = 0, points = 0, edgeOnly = 0;
    int pairs[9][9] = {};
    for (int i = 0; i < 40000; ++i) {
        InputRandom r(0xc011ULL + uint64_t(i) * 2654435761u);
        size_t ha = 0, hb = 0;
        const Shape a = RandShape(r, hulls, ha);
        const Shape b = RandShape(r, hulls, hb);
        const uint64_t oa = okay_phys_shape_make(ShapeDescFor(a, hullsO[ha]));
        const uint64_t ob = okay_phys_shape_make(ShapeDescFor(b, hullsO[hb]));
        const float reach = (a.type == ShapeType::Plane ? 1.0f : a.OuterRadius()) + (b.type == ShapeType::Plane ? 1.0f : b.OuterRadius());
        const Xf xa{r.Below(3) == 0 ? V3{} : RandV(r, -50, 50), RandQ(r)};
        V3 off = RandV(r, -1, 1);
        off = off * (reach * RandIn(r, 0.0f, 1.3f));
        if (r.Below(10) == 0) off = V3{};   // the same centre
        Xf xb{xa.p + off, RandQ(r)};
        if (r.Below(8) == 0) xb.q = xa.q;   // the same rotation (faces parallel)
        const float speculative = r.Below(4) == 0 ? 0.0f : (r.Below(2) ? 0.02f : RandIn(r, 0.0f, 1.0f));
        bool ok = true;
        if (a.IsConvexSolid() && b.IsConvexSolid()) {
            const DistanceResult dc = GjkDistance(a, xa, b, xb);
            DistanceResult dd;
            okay_phys_gjk_distance(oa, xa, ob, xb, &dd);
            ok = SameIntShown(dc.overlap, dd.overlap, "gjk overlap", i) && ok;
            ok = SameBits(dc.distance, dd.distance, "gjk distance", i) && ok;
            ok = SameVec3(dc.pA, dd.pA, "gjk pA", i) && SameVec3(dc.pB, dd.pB, "gjk pB", i) && ok;
            ok = SameVec3(dc.normal, dd.normal, "gjk normal", i) && ok;
            ok = SameIntShown(dc.iterations, dd.iterations, "gjk iterations", i) && ok;
            ++gjk;
            if (dc.overlap) {
                const PenetrationResult pc = EpaPenetration(a, xa, b, xb);
                PenetrationResult pd;
                okay_phys_epa_penetration(oa, xa, ob, xb, &pd);
                ok = SameIntShown(pc.ok, pd.ok, "epa ok", i) && ok;
                ok = SameVec3(pc.normal, pd.normal, "epa normal", i) && SameBits(pc.depth, pd.depth, "epa depth", i) && ok;
                ok = SameVec3(pc.pA, pd.pA, "epa pA", i) && SameVec3(pc.pB, pd.pB, "epa pB", i) && ok;
                ++epa;
                epaOk += pc.ok;
            }
        }
        Manifold mc, mo;
        const bool hc = Collide(a, xa, b, xb, speculative, mc);
        const bool ho = okay_phys_collide(oa, xa, ob, xb, speculative, &mo);
        ok = SameIntShown(hc, ho, "collide", i) && ok;
        if (hc && ho) {
            ++hits;
            ++pairs[(int)a.type][(int)b.type];
            ok = SameIntShown(mc.count, mo.count, "contact count", i) && SameVec3(mc.normal, mo.normal, "manifold normal", i) && ok;
            ok = SameIntShown(mc.mixedNormals, mo.mixedNormals, "mixed normals", i) && ok;
            for (int k = 0; k < mc.count && k < mo.count; ++k) ok = SameContact(mc.pts[k], mo.pts[k], "contact", i) && ok;
            points += mc.count;
            edgeOnly += mc.count == 1;
        }
        okay_phys_shape_destroy(oa);
        okay_phys_shape_destroy(ob);
        ++n;
        if (!ok) ++bad;
    }
    ReportCount("shape pairs", n, bad);
    int kinds = 0;
    for (auto& row : pairs) for (int v : row) kinds += v > 0;
    std::printf("gjk: %d, epa: %d (%d found a depth), touching pairs: %d of %d kind pairs, contacts: %d (single: %d)\n", gjk,
                epa, epaOk, hits, kinds, points, edgeOnly);
    return bad;
}


// A mesh source made the same way on both sides: a triangle list, a height grid, or one of those scaled.
struct MeshPairSource {
    std::shared_ptr<const TriangleSource> c;
    uint64_t o = 0;
};

MeshPairSource RandSource(InputRandom& r) {
    MeshPairSource m;
    const uint32_t kind = r.Below(3);
    if (kind == 0) {
        std::vector<Tri3> tris;
        const uint32_t shape = r.Below(3);
        if (shape == 0) {   // a bumpy surface of triangles
            const int n = 2 + int(r.Below(10));
            const float cell = RandIn(r, 0.2f, 3.0f);
            for (int j = 0; j < n; ++j)
                for (int i = 0; i < n; ++i) {
                    const V3 a{i * cell, RandIn(r, -0.3f, 0.3f), j * cell}, b{(i + 1) * cell, RandIn(r, -0.3f, 0.3f), j * cell};
                    const V3 c{i * cell, RandIn(r, -0.3f, 0.3f), (j + 1) * cell}, d{(i + 1) * cell, RandIn(r, -0.3f, 0.3f), (j + 1) * cell};
                    tris.push_back({a, c, b});
                    tris.push_back({b, c, d});
                }
        } else if (shape == 1) {   // a closed box of 12 triangles
            const V3 h = RandV(r, 0.3f, 4.0f);
            V3 p[8];
            for (int i = 0; i < 8; ++i) p[i] = V3{(i & 1) ? h.x : -h.x, (i & 2) ? h.y : -h.y, (i & 4) ? h.z : -h.z};
            const int f[12][3] = {{0, 2, 1}, {1, 2, 3}, {4, 5, 6}, {5, 7, 6}, {0, 1, 4}, {1, 5, 4},
                                  {2, 6, 3}, {3, 6, 7}, {0, 4, 2}, {2, 4, 6}, {1, 3, 5}, {3, 7, 5}};
            for (const auto& t : f) tris.push_back({p[t[0]], p[t[1]], p[t[2]]});
        } else {   // a soup, sometimes empty
            for (int i = 0, n = int(r.Below(40)); i < n; ++i) {
                const V3 a = RandV(r, -4, 4);
                tris.push_back({a, a + RandV(r, -1, 1), a + RandV(r, -1, 1)});
            }
        }
        m.c = std::make_shared<TriMeshSource>(tris);
        m.o = okay_phys_mesh_triangles(tris.data(), tris.size());
    } else {
        const int cols = int(r.Below(12)), rows = int(r.Below(12));   // 0 and 1 become 2
        const float x0 = RandIn(r, -10, 0), z0 = RandIn(r, -10, 0);
        const float cx = r.Below(20) == 0 ? 0.0f : RandIn(r, 0.2f, 2.0f), cz = r.Below(20) == 0 ? 0.0f : RandIn(r, 0.2f, 2.0f);
        std::vector<float> h;
        for (int i = 0, n = int(r.Below(150)); i < n; ++i)
            h.push_back(r.Below(30) == 0 ? std::numeric_limits<float>::quiet_NaN() : RandIn(r, -1.0f, 1.0f));
        m.c = std::make_shared<HeightGridSource>(cols, rows, x0, z0, cx, cz, h);
        m.o = okay_phys_mesh_grid(cols, rows, x0, z0, cx, cz, h.data(), h.size());
    }
    if (kind == 2 || r.Below(4) == 0) {
        V3 sc = RandV(r, 0.3f, 2.5f);
        if (r.Below(4) == 0) sc[(int)r.Below(3)] = -sc[(int)r.Below(3)];
        if (r.Below(8) == 0) sc[(int)r.Below(3)] = 0.0f;
        const uint64_t so = okay_phys_mesh_scaled(m.o, sc);
        okay_phys_mesh_destroy(m.o);
        m.o = so;
        m.c = std::make_shared<ScaledTriangleSource>(m.c, sc);
    }
    return m;
}

int CompareMeshSources(const std::vector<std::shared_ptr<HullData>>& hulls, const std::vector<uint64_t>& hullsO) {
    int bad = 0, n = 0, collects = 0, trisSeen = 0, pairs = 0, hits = 0, mixed = 0, points = 0;
    for (int i = 0; i < 1500; ++i) {
        InputRandom r(0x3e5bULL + uint64_t(i) * 40503u);
        MeshPairSource src = RandSource(r);
        bool ok = true;
        Aabb bo;
        okay_phys_mesh_bounds(src.o, &bo);
        ok = SameVec3(src.c->Bounds().lo, bo.lo, "mesh bounds", i) && SameVec3(src.c->Bounds().hi, bo.hi, "mesh bounds", i) && ok;
        for (int k = 0; k < 10; ++k) {
            const V3 at = RandV(r, -6, 6), h = RandV(r, 0.0f, k == 0 ? 50.0f : 2.0f);
            const Aabb box{at - h, at + h};
            std::vector<Tri3> tc;
            src.c->Collect(box, tc);
            std::vector<Tri3> to(tc.size() + 4);
            const uint64_t no = okay_phys_mesh_collect(src.o, box, to.data(), to.size());
            ++collects;
            trisSeen += int(tc.size());
            if (!SameIntShown((long long)tc.size(), (long long)no, "collect count", i)) { ok = false; continue; }
            for (size_t t = 0; t < tc.size(); ++t)
                ok = SameVec3(tc[t].a, to[t].a, "collect", i) && SameVec3(tc[t].b, to[t].b, "collect", i) &&
                     SameVec3(tc[t].c, to[t].c, "collect", i) && ok;
        }
        const Shape mc = Shape::Mesh(src.c);
        const uint64_t mo = okay_phys_shape_make(ShapeDescFor(mc, 0, src.o));
        for (int k = 0; k < 4; ++k) {
            const Xf x{RandV(r, -10, 10), RandQ(r)};
            Aabb b;
            okay_phys_shape_bounds(mo, x, &b);
            ok = SameVec3(mc.Bounds(x).lo, b.lo, "mesh shape bounds", i) && SameVec3(mc.Bounds(x).hi, b.hi, "mesh shape bounds", i) && ok;
            const V3 d = RandDir(r);
            ok = SameVec3(mc.Support(d), okay_phys_shape_support(mo, d), "mesh support", i) && ok;
        }
        ok = SameBits(mc.OuterRadius(), okay_phys_shape_outer_radius(mo), "mesh outer radius", i) && ok;
        for (int k = 0; k < 8; ++k) {
            size_t hi = 0;
            const Shape oc = RandShape(r, hulls, hi);
            const uint64_t oo = okay_phys_shape_make(ShapeDescFor(oc, hullsO[hi]));
            const Xf xm{RandV(r, -3, 3), r.Below(3) == 0 ? Q{} : RandQ(r)};
            const Aabb lb = src.c->Bounds();
            const V3 inside = xm.Apply(lb.lo + Mul(lb.hi - lb.lo, V3{RandIn(r, 0, 1), RandIn(r, 0, 1), RandIn(r, 0, 1)}));
            const V3 push = RandV(r, -1, 1);
            const float far = RandIn(r, 0.0f, 1.0f);
            const Xf xo{inside + push * far, RandQ(r)};
            const float speculative = r.Below(3) == 0 ? 0.0f : RandIn(r, 0.0f, 0.3f);
            const bool meshFirst = r.Below(2) == 0;
            Manifold m1, m2;
            const bool h1 = meshFirst ? Collide(mc, xm, oc, xo, speculative, m1) : Collide(oc, xo, mc, xm, speculative, m1);
            const bool h2 = meshFirst ? okay_phys_collide(mo, xm, oo, xo, speculative, &m2) : okay_phys_collide(oo, xo, mo, xm, speculative, &m2);
            ++pairs;
            ok = SameIntShown(h1, h2, "mesh collide", i) && ok;
            if (h1 && h2) {
                ++hits;
                mixed += m1.mixedNormals;
                points += m1.count;
                ok = SameIntShown(m1.count, m2.count, "mesh contact count", i) && SameVec3(m1.normal, m2.normal, "mesh normal", i) && ok;
                ok = SameIntShown(m1.mixedNormals, m2.mixedNormals, "mesh mixed normals", i) && ok;
                for (int q = 0; q < m1.count && q < m2.count; ++q) ok = SameContact(m1.pts[q], m2.pts[q], "mesh contact", i) && ok;
            }
            okay_phys_shape_destroy(oo);
        }
        okay_phys_shape_destroy(mo);
        okay_phys_mesh_destroy(src.o);
        ++n;
        if (!ok) ++bad;
    }
    ReportCount("mesh sources", n, bad);
    std::printf("collects: %d (triangles: %d), pairs with a mesh: %d, touching: %d (mixed normals: %d), contacts: %d\n",
                collects, trisSeen, pairs, hits, mixed, points);
    return bad;
}

int CompareReduce() {
    int bad = 0, n = 0;
    for (int i = 0; i < 20000; ++i) {
        InputRandom r(0x4edcULL + uint64_t(i) * 31u);
        const int count = 1 + int(r.Below(64));
        const V3 nrm = Normalize(RandV(r, -1, 1));
        ContactPoint pc[64], po[64];
        for (int k = 0; k < count; ++k) {
            pc[k].pA = RandV(r, -2, 2);
            pc[k].pB = r.Below(4) == 0 ? pc[k].pA : pc[k].pA + RandV(r, -0.1f, 0.1f);
            pc[k].separation = r.Below(6) == 0 && k > 0 ? pc[k - 1].separation : RandIn(r, -0.5f, 0.1f);
            pc[k].normal = nrm;
            po[k] = pc[k];
        }
        const int kc = ReduceContacts(pc, count, nrm);
        const int ko = okay_phys_reduce_contacts(po, uint64_t(count), nrm);
        bool ok = SameIntShown(kc, ko, "reduce count", i);
        for (int k = 0; k < kc && k < ko; ++k) ok = SameContact(pc[k], po[k], "reduce", i) && ok;
        ++n;
        if (!ok) ++bad;
    }
    ReportCount("contact sets reduced", n, bad);
    return bad;
}

void TimingCollide(const std::vector<std::shared_ptr<HullData>>& hulls, const std::vector<uint64_t>& hullsO) {
    if (!TimingWanted()) return;
    InputRandom r(77);
    struct Pair { Shape a, b; uint64_t oa, ob; Xf xa, xb; };
    std::vector<Pair> ps;
    for (int i = 0; i < 2000; ++i) {
        size_t ha = 0, hb = 0;
        Pair p{RandShape(r, hulls, ha), RandShape(r, hulls, hb), 0, 0, {}, {}};
        p.oa = okay_phys_shape_make(ShapeDescFor(p.a, hullsO[ha]));
        p.ob = okay_phys_shape_make(ShapeDescFor(p.b, hullsO[hb]));
        const float reach = (p.a.type == ShapeType::Plane ? 1.0f : p.a.OuterRadius()) + (p.b.type == ShapeType::Plane ? 1.0f : p.b.OuterRadius());
        p.xa = Xf{RandV(r, -5, 5), RandQ(r)};
        p.xb = Xf{p.xa.p + RandV(r, -1, 1) * (reach * 0.6f), RandQ(r)};
        ps.push_back(p);
    }
    int sink = 0;
    const double c = BestSeconds([&]() { Manifold m; for (const Pair& p : ps) sink += Collide(p.a, p.xa, p.b, p.xb, 0.02f, m); });
    const double o = BestSeconds([&]() { Manifold m; for (const Pair& p : ps) sink += okay_phys_collide(p.oa, p.xa, p.ob, p.xb, 0.02f, &m); });
    TimingLine("collide", c, o, double(ps.size()), "pair");
    for (const Pair& p : ps) { okay_phys_shape_destroy(p.oa); okay_phys_shape_destroy(p.ob); }
    if (sink == 42) std::fprintf(stderr, "-\n");
}

} // namespace

int main() {
    std::vector<std::shared_ptr<HullData>> hulls;
    std::vector<uint64_t> hullsO;
    CompareHulls(hulls, hullsO);
    CompareShapes(hulls, hullsO);
    ComparePolygonOrder();
    CompareCollide(hulls, hullsO);
    CompareReduce();
    CompareMeshSources(hulls, hullsO);
    Timing(hulls, hullsO);
    TimingCollide(hulls, hullsO);
    for (uint64_t o : hullsO) okay_phys_hull_destroy(o);
    std::printf(DifferTotal() == 0 ? "identical\n" : "DIFFERENT\n");
    return 0;
}
