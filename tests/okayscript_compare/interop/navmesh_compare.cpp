// The engine's navmesh queries (engine/src/AI/NavMesh.cpp: NavMesh::Finalize, FindPath, FindNearestPoly and Raycast,
// with the lookup grid, A* over the polygons and the funnel) against their OkayScript port
// (okayscript/engine/ai/navmesh.okay, compiled with `okayscript build --emit obj` and linked here), through both of its
// C interfaces: the kept mesh (a handle made from the arrays before Finalize) and the round-1 one (the finalized arrays
// on every call). Both get the same meshes: irregular grids of rectangles with holes,
// sloped corners, some with no width or depth, areas 0-4, portals of full or partial edges given in either order, sometimes a second floor 3 units up
// joined by off-mesh edges, sometimes one huge or empty mesh; and the same queries: points on, beside and off the mesh,
// on either floor, smoothed or not, without a filter or with a random area mask, area costs (also 0 and below 0) and
// random off-mesh edges. Each path must be the same corners (the same float bits) with the same edge ids, or no path on
// both sides; Finalize must give the same polygons, links and bounds (the same bytes); each raycast the same answer,
// hit point bits and last polygon. With OKAY_INTEROP_TIMING=1 it also times both sides. Our own code.
#include "c_abi.hpp"

#include "../../../engine/src/AI/NavMesh.cpp"   // the mesh queries (only SafeCast.hpp besides the standard library)

#include "compare_util.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

using okay::NavMesh;
using okay::NavOffMeshEdge;
using okay::NavQueryFilter;
using okay::Vec3;

// navmesh.okay's Filter: NavQueryFilter's mask and costs, without the edge pointer.
struct CFilter {
    uint32_t areaMask;
    float areaCost[32];
};

extern "C" {
OKAY_C int64_t okay_navmesh_find_path(const Vec3* v, uint64_t nv, const NavMesh::Poly* p, uint64_t np, const NavMesh::Link* l,
                                      uint64_t nl, Vec3 boundsMin, Vec3 boundsMax, Vec3 from, Vec3 to, bool smooth,
                                      bool filtered, CFilter f, const NavOffMeshEdge* e, uint64_t ne, Vec3* out,
                                      uint64_t room, int32_t* legEdges, uint64_t legRoom);
OKAY_C int32_t okay_navmesh_nearest_poly(const Vec3* v, uint64_t nv, const NavMesh::Poly* p, uint64_t np,
                                         const NavMesh::Link* l, uint64_t nl, Vec3 boundsMin, Vec3 boundsMax, Vec3 pt,
                                         Vec3 extents, Vec3* nearest);
OKAY_C uint64_t okay_navmesh_create(const Vec3* v, uint64_t nv, const NavMesh::Poly* p, uint64_t np,
                                    const NavMesh::Link* l, uint64_t nl);
OKAY_C void okay_navmesh_destroy(uint64_t h);
OKAY_C int64_t okay_navmesh_path(uint64_t h, Vec3 from, Vec3 to, bool smooth, bool filtered, CFilter f,
                                 const NavOffMeshEdge* e, uint64_t ne, Vec3* out, uint64_t room, int32_t* legEdges,
                                 uint64_t legRoom);
OKAY_C int32_t okay_navmesh_nearest(uint64_t h, Vec3 p, Vec3 extents, Vec3* nearest);
OKAY_C bool okay_navmesh_raycast(uint64_t h, Vec3 from, Vec3 to, Vec3* hit, int32_t* lastPoly);
OKAY_C uint64_t okay_navmesh_polys(uint64_t h, NavMesh::Poly* out, uint64_t room);
OKAY_C uint64_t okay_navmesh_links(uint64_t h, NavMesh::Link* out, uint64_t room);
OKAY_C void okay_navmesh_bounds(uint64_t h, Vec3* boundsMin, Vec3* boundsMax);
}

static_assert(sizeof(NavMesh::Poly) == 64 && sizeof(NavMesh::Link) == 32 && sizeof(NavOffMeshEdge) == 44,
              "navmesh.okay's Poly, Link and OffMeshEdge have these layouts");

namespace {

InputRandom rnd(0x6A09E667F3BCC908ULL);
float Range(float lo, float hi) { return lo + (hi - lo) * float(rnd.Below(1u << 20)) / float(1u << 20); }

struct Case {
    NavMesh mesh;
    float floorY = 0;
    bool upper = false;
    // The arrays as they were before Finalize (what okay_navmesh_create takes), and the OkayScript handle.
    std::vector<Vec3> rawV;
    std::vector<NavMesh::Poly> rawP;
    std::vector<NavMesh::Link> rawL;
    uint64_t handle = 0;
};

// Keep the arrays before Finalize, with the fields Finalize fills in set to rubbish (it must not read them).
void KeepRaw(Case& c) {
    c.rawV = c.mesh.vertices;
    c.rawP = c.mesh.polys;
    c.rawL = c.mesh.links;
    for (NavMesh::Poly& p : c.rawP) {
        p.firstLink = int(rnd.Below(1000)) - 500;
        p.linkCount = int(rnd.Below(1000));
        p.minX = p.maxZ = Range(-9, 9);
        p.center = Vec3{Range(-9, 9), 1e30f, -3};
    }
}

// An irregular nx x nz grid of rectangles (cut positions random), some cells missing; corners shared, so neighbouring
// rectangles meet in height; each pair of neighbours gets a portal both ways.
void Build(Case& c) {
    NavMesh& m = c.mesh;
    const int nx = 1 + int(rnd.Below(12)), nz = 1 + int(rnd.Below(12));
    std::vector<float> xs(size_t(nx) + 1), zs(size_t(nz) + 1);
    const float scale = rnd.Below(20) == 0 ? 400.0f : 3.0f;   // now and then a mesh wider than 64 grid cells of 8
    xs[0] = Range(-50, 50);
    zs[0] = Range(-50, 50);
    // Now and then a rectangle with no width or depth, or 0.0005 (HeightAt's flat case is below 1e-4).
    auto step = [&] { return rnd.Below(25) == 0 ? (rnd.Below(2) ? 0.0f : 0.0005f) : 0.25f + Range(0, scale); };
    for (int i = 0; i < nx; ++i) xs[size_t(i) + 1] = xs[size_t(i)] + step();
    for (int j = 0; j < nz; ++j) zs[size_t(j) + 1] = zs[size_t(j)] + step();
    c.floorY = Range(-5, 5);
    std::vector<float> h(size_t(nx + 1) * size_t(nz + 1));
    for (float& y : h) y = c.floorY + (rnd.Below(3) == 0 ? 0.0f : Range(-0.6f, 0.6f));
    auto H = [&](int i, int j) { return h[size_t(j) * size_t(nx + 1) + size_t(i)]; };
    const uint32_t holes = rnd.Below(40);
    std::vector<int> id(size_t(nx) * size_t(nz), -1);
    for (int j = 0; j < nz; ++j)
        for (int i = 0; i < nx; ++i) {
            if (rnd.Below(100) < holes) continue;
            NavMesh::Poly p;
            const int base = int(m.vertices.size());
            m.vertices.push_back({xs[size_t(i)], H(i, j), zs[size_t(j)]});
            m.vertices.push_back({xs[size_t(i) + 1], H(i + 1, j), zs[size_t(j)]});
            m.vertices.push_back({xs[size_t(i) + 1], H(i + 1, j + 1), zs[size_t(j) + 1]});
            m.vertices.push_back({xs[size_t(i)], H(i, j + 1), zs[size_t(j) + 1]});
            for (int k = 0; k < 4; ++k) p.v[k] = base + k;
            p.area = rnd.Below(4) == 0 ? int(rnd.Below(5)) : 0;
            id[size_t(j) * size_t(nx) + size_t(i)] = int(m.polys.size());
            m.polys.push_back(p);
        }
    auto portal = [&](int a, int b, Vec3 p0, Vec3 p1) {
        if (a < 0 || b < 0) return;
        if (rnd.Below(4) == 0) {   // only part of the edge is shared
            const float t0 = Range(0, 0.4f), t1 = Range(0.6f, 1);
            const Vec3 d = p1 - p0;
            const Vec3 q0 = p0 + d * t0, q1 = p0 + d * t1;
            p0 = q0;
            p1 = q1;
        }
        NavMesh::Link l;
        l.from = a; l.to = b;
        l.a = rnd.Below(2) ? p0 : p1;
        l.b = rnd.Below(2) ? p0 : p1;
        if (l.a.x == l.b.x && l.a.z == l.b.z && rnd.Below(2)) l.b = (l.a.x == p0.x && l.a.z == p0.z) ? p1 : p0;
        m.links.push_back(l);
        std::swap(l.from, l.to);
        m.links.push_back(l);
    };
    for (int j = 0; j < nz; ++j)
        for (int i = 0; i < nx; ++i) {
            const int a = id[size_t(j) * size_t(nx) + size_t(i)];
            if (i + 1 < nx)
                portal(a, id[size_t(j) * size_t(nx) + size_t(i) + 1], {xs[size_t(i) + 1], H(i + 1, j), zs[size_t(j)]},
                       {xs[size_t(i) + 1], H(i + 1, j + 1), zs[size_t(j) + 1]});
            if (j + 1 < nz)
                portal(a, id[size_t(j + 1) * size_t(nx) + size_t(i)], {xs[size_t(i)], H(i, j + 1), zs[size_t(j) + 1]},
                       {xs[size_t(i) + 1], H(i + 1, j + 1), zs[size_t(j) + 1]});
        }
    // A second floor: a strip of rectangles 3 units up over the first ones, joined to each other.
    if (rnd.Below(3) == 0 && nx > 1) {
        c.upper = true;
        const int j = int(rnd.Below(uint32_t(nz)));
        int prev = -1;
        for (int i = 0; i < nx; ++i) {
            NavMesh::Poly p;
            const int base = int(m.vertices.size());
            const float y = c.floorY + 3.0f;
            m.vertices.push_back({xs[size_t(i)], y, zs[size_t(j)]});
            m.vertices.push_back({xs[size_t(i) + 1], y, zs[size_t(j)]});
            m.vertices.push_back({xs[size_t(i) + 1], y, zs[size_t(j) + 1]});
            m.vertices.push_back({xs[size_t(i)], y, zs[size_t(j) + 1]});
            for (int k = 0; k < 4; ++k) p.v[k] = base + k;
            const int me = int(m.polys.size());
            m.polys.push_back(p);
            portal(prev, me, {xs[size_t(i)], y, zs[size_t(j)]}, {xs[size_t(i)], y, zs[size_t(j) + 1]});
            prev = me;
        }
    }
    KeepRaw(c);
    m.Finalize();
}

Vec3 Point(const Case& c) {
    const NavMesh& m = c.mesh;
    const Vec3 lo = m.boundsMin, hi = m.boundsMax;
    if (!m.polys.empty() && rnd.Below(3) != 0) {   // mostly a point on a random polygon, a little above or below it
        const int pi = int(rnd.Below(uint32_t(m.polys.size())));
        const NavMesh::Poly& q = m.polys[size_t(pi)];
        const float x = Range(q.minX, q.maxX), z = Range(q.minZ, q.maxZ);
        return {x, m.HeightAt(pi, x, z) + Range(-0.5f, 0.5f), z};
    }
    Vec3 p{Range(lo.x - 2, hi.x + 2), c.floorY + Range(-1.5f, 1.5f), Range(lo.z - 2, hi.z + 2)};
    if (c.upper && rnd.Below(3) == 0) p.y += 3.0f;
    if (rnd.Below(30) == 0) p.y += 10.0f;   // too high: off the mesh
    return p;
}

struct Query {
    Vec3 from, to;
    bool smooth = true, filtered = false;
    CFilter f{};
    std::vector<NavOffMeshEdge> edges;
};

Query MakeQuery(const Case& c) {
    Query q;
    q.from = Point(c);
    q.to = Point(c);
    q.smooth = rnd.Below(4) != 0;
    q.filtered = rnd.Below(2) == 0;
    NavQueryFilter def;
    q.f.areaMask = def.areaMask;
    for (int a = 0; a < 32; ++a) q.f.areaCost[a] = def.areaCost[a];
    if (q.filtered) {
        if (rnd.Below(2) == 0) q.f.areaMask = 0xFFFFFFFFu;
        if (rnd.Below(3) == 0) q.f.areaMask &= ~(1u << rnd.Below(5));
        for (int a = 0; a < 5; ++a)
            if (rnd.Below(3) == 0) q.f.areaCost[a] = rnd.Below(10) == 0 ? (rnd.Below(2) ? 0.0f : -1.0f) : Range(0.2f, 5);
        const size_t n = c.mesh.polys.size();
        const int ne = n ? int(rnd.Below(5)) : 0;
        for (int k = 0; k < ne; ++k) {
            NavOffMeshEdge e;
            e.fromPoly = int(rnd.Below(uint32_t(n)));
            e.toPoly = rnd.Below(20) == 0 ? -1 : int(rnd.Below(uint32_t(n)));
            e.from = c.mesh.polys[size_t(e.fromPoly)].center;
            e.to = e.toPoly >= 0 ? c.mesh.polys[size_t(e.toPoly)].center : Vec3{0, 0, 0};
            e.cost = rnd.Below(10) == 0 ? -1.0f : Range(0.5f, 3);
            e.area = rnd.Below(3) == 0 ? int(rnd.Below(5)) : 0;
            e.id = 100 + k;
            q.edges.push_back(e);
        }
    }
    return q;
}

struct Result {
    bool ok = false;
    std::vector<Vec3> corners;
    std::vector<int> legs;
};

Result Cpp(const Case& c, const Query& q) {
    NavQueryFilter f;
    f.areaMask = q.f.areaMask;
    for (int a = 0; a < 32; ++a) f.areaCost[a] = q.f.areaCost[a];
    f.edges = &q.edges;
    Result r;
    r.ok = c.mesh.FindPath(q.from, q.to, r.corners, q.smooth, q.filtered ? &f : nullptr, &r.legs);
    return r;
}

// Room for every corner, the call `run(corners, legs, room)` (the corner count or -1), the result cut to its size.
template <class Run>
Result OkayResult(const Case& c, Run run) {
    const size_t room = c.mesh.polys.size() * 2 + 8;
    Result r;
    r.corners.resize(room);
    r.legs.resize(room);
    const int64_t n = run(r.corners.data(), r.legs.data(), uint64_t(room));
    r.ok = n >= 0;
    r.corners.resize(size_t(n < 0 ? 0 : n));
    r.legs.resize(size_t(n < 0 ? 0 : n));
    return r;
}

// The same query through the kept mesh (okay_navmesh_path).
Result OkayKept(const Case& c, const Query& q) {
    return OkayResult(c, [&](Vec3* out, int32_t* legs, uint64_t room) {
        return okay_navmesh_path(c.handle, q.from, q.to, q.smooth, q.filtered, q.f, q.edges.data(),
                                 q.filtered ? q.edges.size() : 0, out, room, legs, room);
    });
}

// The same query through the round-1 interface (the finalized arrays on every call).
Result Okay(const Case& c, const Query& q) {
    const NavMesh& m = c.mesh;
    return OkayResult(c, [&](Vec3* out, int32_t* legs, uint64_t room) {
        return okay_navmesh_find_path(m.vertices.data(), m.vertices.size(), m.polys.data(), m.polys.size(),
                                      m.links.data(), m.links.size(), m.boundsMin, m.boundsMax, q.from, q.to, q.smooth,
                                      q.filtered, q.f, q.edges.data(), q.filtered ? q.edges.size() : 0, out, room, legs,
                                      room);
    });
}

bool SameResult(const Result& a, const Result& b, int i) {
    bool same = a.ok == b.ok && a.corners.size() == b.corners.size() && a.legs == b.legs;
    for (size_t k = 0; same && k < a.corners.size(); ++k)
        same = Bits(a.corners[k].x) == Bits(b.corners[k].x) && Bits(a.corners[k].y) == Bits(b.corners[k].y) &&
               Bits(a.corners[k].z) == Bits(b.corners[k].z);
    if (same) return true;
    static int shown = 0;
    if (shown++ < 10) {
        std::printf("  path #%d: C++ %s %zu corners, OkayScript %s %zu corners\n", i, a.ok ? "found" : "none",
                    a.corners.size(), b.ok ? "found" : "none", b.corners.size());
        for (size_t k = 0; k < a.corners.size() || k < b.corners.size(); ++k) {
            if (k < a.corners.size()) std::printf("    C++ %zu: %.9g %.9g %.9g leg %d\n", k, a.corners[k].x, a.corners[k].y, a.corners[k].z, a.legs[k]);
            if (k < b.corners.size()) std::printf("    Oks %zu: %.9g %.9g %.9g leg %d\n", k, b.corners[k].x, b.corners[k].y, b.corners[k].z, b.legs[k]);
        }
    }
    return false;
}

}  // namespace

int main() {
    const int kMeshes = 400, kQueries = 25;
    std::vector<Case> cases(kMeshes);
    for (int i = 0; i < kMeshes; ++i) {
        if (i == 7) continue;   // one empty mesh
        Build(cases[size_t(i)]);
    }
    KeepRaw(cases[7]);
    cases[7].mesh.Finalize();

    // Finalize: the handle's polygons, links and bounds against the C++ mesh's, byte for byte.
    int badMeshes = 0, links = 0;
    for (int i = 0; i < kMeshes; ++i) {
        Case& c = cases[size_t(i)];
        c.handle = okay_navmesh_create(c.rawV.data(), c.rawV.size(), c.rawP.data(), c.rawP.size(), c.rawL.data(),
                                       c.rawL.size());
        const NavMesh& m = c.mesh;
        std::vector<NavMesh::Poly> p(m.polys.size() + 1);
        std::vector<NavMesh::Link> l(m.links.size() + 1);
        const uint64_t np = okay_navmesh_polys(c.handle, p.data(), p.size());
        const uint64_t nl = okay_navmesh_links(c.handle, l.data(), l.size());
        Vec3 bmin{-7, -7, -7}, bmax{-7, -7, -7};
        okay_navmesh_bounds(c.handle, &bmin, &bmax);
        bool same = c.handle != 0 && np == m.polys.size() && nl == m.links.size() &&
                    (np == 0 || std::memcmp(p.data(), m.polys.data(), np * sizeof(NavMesh::Poly)) == 0) &&
                    (nl == 0 || std::memcmp(l.data(), m.links.data(), nl * sizeof(NavMesh::Link)) == 0) &&
                    std::memcmp(&bmin, &m.boundsMin, sizeof(Vec3)) == 0 && std::memcmp(&bmax, &m.boundsMax, sizeof(Vec3)) == 0;
        if (!same && ++badMeshes <= 10)
            std::printf("  finalize #%d: handle %s, %llu/%zu polys, %llu/%zu links\n", i, c.handle ? "made" : "0",
                        (unsigned long long)np, m.polys.size(), (unsigned long long)nl, m.links.size());
        links += int(m.links.size());
    }
    ReportCount("finalized meshes", kMeshes, badMeshes);
    std::printf("links grouped: %d\n", links);
    // Arrays Finalize would read out of range: no handle.
    {
        std::vector<NavMesh::Poly> p(1);
        p[0].v[0] = 0; p[0].v[1] = 1; p[0].v[2] = 2; p[0].v[3] = 4;
        std::vector<Vec3> v(4);
        NavMesh::Link l; l.from = 1; l.to = 0;
        const bool refused = okay_navmesh_create(v.data(), 4, p.data(), 1, nullptr, 0) == 0 &&
                             okay_navmesh_create(v.data(), 4, p.data(), 0, &l, 1) == 0;
        okay_navmesh_destroy(0);
        ReportCount("bad arrays refused", 1, refused ? 0 : 1);
    }
    std::vector<std::pair<int, Query>> queries;
    for (int i = 0; i < kMeshes; ++i)
        for (int k = 0; k < kQueries; ++k) queries.emplace_back(i, MakeQuery(cases[size_t(i)]));

    int bad = 0, badKept = 0, found = 0, jumps = 0;
    for (size_t i = 0; i < queries.size(); ++i) {
        const Case& c = cases[size_t(queries[i].first)];
        const Result a = Cpp(c, queries[i].second);
        if (!SameResult(a, Okay(c, queries[i].second), int(i))) ++bad;
        if (!SameResult(a, OkayKept(c, queries[i].second), int(i))) ++badKept;
        if (a.ok) ++found;
        for (int l : a.legs) jumps += l >= 0 ? 1 : 0;
    }
    ReportCount("paths", int(queries.size()), bad);
    ReportCount("paths on the kept mesh", int(queries.size()), badKept);
    std::printf("paths found: %d, none: %d, corners reached by an off-mesh edge: %d\n", found,
                int(queries.size()) - found, jumps);

    // The nearest polygon on its own, with random extents.
    bad = 0;
    int hits = 0;
    const int kNear = 20000;
    for (int i = 0; i < kNear; ++i) {
        const Case& c = cases[size_t(i) % cases.size()];
        const NavMesh& m = c.mesh;
        const Vec3 p = Point(c);
        const Vec3 ext{Range(0, 3), Range(0, 4), Range(0, 3)};
        Vec3 n1{-7, -7, -7}, n2{-7, -7, -7};
        const int a = m.FindNearestPoly(p, ext, &n1);
        const int b = okay_navmesh_nearest_poly(m.vertices.data(), m.vertices.size(), m.polys.data(), m.polys.size(),
                                                m.links.data(), m.links.size(), m.boundsMin, m.boundsMax, p, ext, &n2);
        Vec3 n3{-7, -7, -7};
        const int k = okay_navmesh_nearest(c.handle, p, ext, &n3);
        bool same = a == b && Bits(n1.x) == Bits(n2.x) && Bits(n1.y) == Bits(n2.y) && Bits(n1.z) == Bits(n2.z) &&
                    a == k && Bits(n1.x) == Bits(n3.x) && Bits(n1.y) == Bits(n3.y) && Bits(n1.z) == Bits(n3.z);
        if (!same) {
            ++bad;
            if (bad <= 10) std::printf("  nearest #%d: C++ %d (%.9g %.9g %.9g), OkayScript %d (%.9g %.9g %.9g)\n", i, a,
                                       n1.x, n1.y, n1.z, b, n2.x, n2.y, n2.z);
        }
        hits += a >= 0 ? 1 : 0;
    }
    ReportCount("nearest polygon", kNear, bad);
    std::printf("points on the mesh: %d of %d\n", hits, kNear);

    // Raycast: from a point to another (sometimes far off the mesh, sometimes straight along x or z).
    struct Ray { int mesh; Vec3 from, to; };
    std::vector<Ray> rays;
    const int kRays = 40000;
    for (int i = 0; i < kRays; ++i) {
        const Case& c = cases[size_t(i) % cases.size()];
        Ray r{i % kMeshes, Point(c), Point(c)};
        const uint32_t kind = rnd.Below(8);
        if (kind == 0) r.to.z = r.from.z;   // straight along x
        if (kind == 1) r.to.x = r.from.x;   // straight along z
        if (kind == 2) r.to = r.from;       // no length
        if (kind == 3) { r.to.x += Range(-200, 200); r.to.z += Range(-200, 200); }
        rays.push_back(r);
    }
    bad = 0;
    int reached = 0, offMesh = 0;
    for (int i = 0; i < kRays; ++i) {
        const Ray& r = rays[size_t(i)];
        const Case& c = cases[size_t(r.mesh)];
        Vec3 h1{-7, -7, -7}, h2{-7, -7, -7};
        int p1 = -7;
        int32_t p2 = -7;
        const bool a = c.mesh.Raycast(r.from, r.to, h1, &p1);
        const bool b = okay_navmesh_raycast(c.handle, r.from, r.to, &h2, &p2);
        const bool same = a == b && p1 == p2 && Bits(h1.x) == Bits(h2.x) && Bits(h1.y) == Bits(h2.y) &&
                          Bits(h1.z) == Bits(h2.z);
        if (!same && ++bad <= 10)
            std::printf("  raycast #%d: C++ %d poly %d (%.9g %.9g %.9g), OkayScript %d poly %d (%.9g %.9g %.9g)\n", i, a,
                        p1, h1.x, h1.y, h1.z, b, p2, h2.x, h2.y, h2.z);
        reached += a ? 0 : 1;
        offMesh += p1 < 0 ? 1 : 0;
    }
    ReportCount("raycasts", kRays, bad);
    std::printf("raycasts reaching the end: %d, blocked: %d (from off the mesh: %d)\n", reached, kRays - reached, offMesh);

    if (TimingWanted()) {
        volatile size_t sink = 0;
        const double a = BestSeconds([&] {
            size_t s = 0;
            for (auto& q : queries) s += Cpp(cases[size_t(q.first)], q.second).corners.size();
            sink = s;
        });
        const double b = BestSeconds([&] {
            size_t s = 0;
            for (auto& q : queries) s += Okay(cases[size_t(q.first)], q.second).corners.size();
            sink = s;
        });
        const double k = BestSeconds([&] {
            size_t s = 0;
            for (auto& q : queries) s += OkayKept(cases[size_t(q.first)], q.second).corners.size();
            sink = s;
        });
        // The round-1 interface builds the lookup grid on every call; the kept mesh keeps it, as the C++ does.
        TimingLine("navmesh paths, arrays each call", a, b, double(queries.size()), "path");
        TimingLine("navmesh paths, kept mesh", a, k, double(queries.size()), "path");
        const double ra = BestSeconds([&] {
            size_t s = 0;
            for (const Ray& r : rays) {
                Vec3 h;
                int p = 0;
                s += cases[size_t(r.mesh)].mesh.Raycast(r.from, r.to, h, &p) ? 1 : 0;
            }
            sink = s;
        });
        const double rb = BestSeconds([&] {
            size_t s = 0;
            for (const Ray& r : rays) {
                Vec3 h;
                int32_t p = 0;
                s += okay_navmesh_raycast(cases[size_t(r.mesh)].handle, r.from, r.to, &h, &p) ? 1 : 0;
            }
            sink = s;
        });
        TimingLine("navmesh raycasts, kept mesh", ra, rb, double(rays.size()), "ray");
        const double fa = BestSeconds([&] {
            size_t s = 0;
            for (const Case& c : cases) {
                NavMesh m;
                m.vertices = c.rawV;
                m.polys = c.rawP;
                m.links = c.rawL;
                m.Finalize();
                s += m.links.size();
            }
            sink = s;
        });
        const double fb = BestSeconds([&] {
            size_t s = 0;
            for (const Case& c : cases) {
                const uint64_t h = okay_navmesh_create(c.rawV.data(), c.rawV.size(), c.rawP.data(), c.rawP.size(),
                                                       c.rawL.data(), c.rawL.size());
                s += h != 0;
                okay_navmesh_destroy(h);
            }
            sink = s;
        });
        TimingLine("navmesh finalize (copy in, grid, scratch)", fa, fb, double(cases.size()), "mesh");
        (void)sink;
    }
    for (Case& c : cases) okay_navmesh_destroy(c.handle);
    std::printf("%s\n", DifferTotal() ? "DIFFERENT" : "identical");
    return DifferTotal() ? 1 : 0;
}
