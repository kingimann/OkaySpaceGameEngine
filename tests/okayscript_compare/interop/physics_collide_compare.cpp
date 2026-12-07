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
// bits; and ReduceContacts on random point sets. SortPolygon's order depends on atan2f and the cylinder and cone caps'
// corners on cosf and sinf, which okay.math rounds correctly where glibc may be 1 ulp off; no difference came from them
// in these runs. With OKAY_INTEROP_TIMING=1 it also times both sides. Our own code.
#include "c_abi.hpp"

#include "../../../engine/src/Physics/Core/DynamicTree.cpp"
#include "../../../engine/src/Physics/Core/Shape.cpp"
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
};
static_assert(sizeof(Desc) == 88 && sizeof(HullData::Tri) == 24 && sizeof(MassProps) == 52 && sizeof(Xf) == 28,
              "shape_c.okay's Desc, HullTri, MassProps and Xf have these layouts");
} // namespace

extern "C" {
OKAY_C uint64_t okay_phys_hull_build(const V3* pts, uint64_t n);
OKAY_C uint64_t okay_phys_hull_from_triangles(const V3* v, uint64_t nv, const int32_t* t, uint64_t nt);
OKAY_C void okay_phys_hull_destroy(uint64_t h);
OKAY_C uint64_t okay_phys_hull_verts(uint64_t h, V3* out, uint64_t room);
OKAY_C uint64_t okay_phys_hull_tris(uint64_t h, HullData::Tri* out, uint64_t room);
OKAY_C void okay_phys_hull_info(uint64_t h, V3* centroid, float* volume);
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
    default: return RandV(r, -1, 1) * (r.Below(4) == 0 ? 100.0f : 1.0f);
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
        for (int i = 0, n = 4 + int(r.Below(30)); i < n; ++i) p.push_back(at + u * RandIn(r, -s, s) + v * RandIn(r, -s, s));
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
    case 7: {   // a cylinder of points (rings: many points on each face plane)
        for (int i = 0; i < 16; ++i) {
            const float a = 6.2831853f * float(i) / 16.0f;
            p.push_back(at + V3{s * std::cos(a), s, s * std::sin(a)});
            p.push_back(at + V3{s * std::cos(a), -s, s * std::sin(a)});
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
    switch (r.Below(8)) {
    case 0: return Shape::Sphere(size());
    case 1: return Shape::Box(V3{size(), size(), size()});
    case 2: return Shape::Capsule(size(), size());
    case 3: return Shape::Cylinder(size(), size());
    case 4: return Shape::Cone(size(), size());
    case 5: hullIndex = r.Below(uint32_t(hulls.size())); return Shape::Hull(hulls[hullIndex]);
    case 6: return Shape::Triangle(RandV(r, -2, 2) * big, RandV(r, -2, 2) * big, RandV(r, -2, 2) * big);
    default: return Shape::Plane(RandV(r, -1, 1), RandIn(r, -5, 5));
    }
}

Desc DescOf(const Shape& s, uint64_t hull) {
    Desc d;
    d.kind = int32_t(s.type);
    d.halfExtents = s.halfExtents;
    d.radius = s.radius;
    d.halfHeight = s.halfHeight;
    for (int k = 0; k < 3; ++k) d.tri[k] = s.tri[k];
    d.planeNormal = s.planeNormal;
    d.planeOffset = s.planeOffset;
    d.hull = s.type == ShapeType::Hull ? hull : 0;
    return d;
}

int CompareShapes(const std::vector<std::shared_ptr<HullData>>& hulls, const std::vector<uint64_t>& hullsO) {
    int bad = 0, n = 0, supports = 0, features = 0, faces = 0, boxes = 0, masses = 0;
    for (int i = 0; i < 6000; ++i) {
        InputRandom r(0xbeefULL + uint64_t(i) * 15485863u);
        size_t hi = 0;
        const Shape c = RandShape(r, hulls, hi);
        const uint64_t o = okay_phys_shape_make(DescOf(c, hullsO[hi]));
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

int CompareSort() {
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
                                              : t1 * RandIn(r, -3, 3) + t2 * RandIn(r, -3, 3) + nrm * RandIn(r, -0.01f, 0.01f);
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
        os.push_back(okay_phys_shape_make(DescOf(s, hullsO[hi])));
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
        const uint64_t oa = okay_phys_shape_make(DescOf(a, hullsO[ha]));
        const uint64_t ob = okay_phys_shape_make(DescOf(b, hullsO[hb]));
        const float reach = (a.type == ShapeType::Plane ? 1.0f : a.OuterRadius()) + (b.type == ShapeType::Plane ? 1.0f : b.OuterRadius());
        const Xf xa{r.Below(3) == 0 ? V3{} : RandV(r, -50, 50), RandQ(r)};
        V3 off = RandV(r, -1, 1) * (reach * RandIn(r, 0.0f, 1.3f));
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
        p.oa = okay_phys_shape_make(DescOf(p.a, hullsO[ha]));
        p.ob = okay_phys_shape_make(DescOf(p.b, hullsO[hb]));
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
    CompareSort();
    CompareCollide(hulls, hullsO);
    CompareReduce();
    Timing(hulls, hullsO);
    TimingCollide(hulls, hullsO);
    for (uint64_t o : hullsO) okay_phys_hull_destroy(o);
    std::printf(DifferTotal() == 0 ? "identical\n" : "DIFFERENT\n");
    return 0;
}
