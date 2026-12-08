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
// hit point bits and last polygon. Then (design note 102) through navmesh_file_c.okay and navmesh_carve_c.okay on the
// same handles, all three objects on one shared OkayScript runtime: random points (RandomPoint, RandomPointNear,
// SamplePosition, Area; the same points and the same seed after), .okaynav files (each mesh written by both with random
// settings, NaN and infinite ones too, the same bytes; then read back, hand-made texts of odd records and numbers,
// damaged files and random bytes: the same answer, message and mesh), and carving (hull and circle footprints, their
// strips, Delta, then Carve on every mesh: the same cut count and carved mesh, and paths and raycasts on it). Where the
// C library's cosf or sinf (RandomPointNear, SetCircle) is not correctly rounded and OkayScript's math.Cos and math.Sin
// are, the C++ is recomputed with correctly rounded ones and must then agree. With OKAY_INTEROP_TIMING=1 it also times
// both sides. Our own code.
#include "c_abi.hpp"

#include "../../../engine/src/AI/NavMesh.cpp"   // the mesh queries (only SafeCast.hpp and NumberParse.hpp besides the standard library)
#include "../../../engine/src/AI/NavMeshCarve.cpp"   // the carve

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
OKAY_C uint64_t okay_navmesh_vertices(uint64_t h, Vec3* out, uint64_t room);
OKAY_C float okay_navmesh_area(uint64_t h);
OKAY_C bool okay_navmesh_random_point(uint64_t h, uint32_t* seed, Vec3* out);
OKAY_C bool okay_navmesh_random_point_near(uint64_t h, Vec3 center, float radius, uint32_t* seed, Vec3* out);
OKAY_C int32_t okay_navmesh_sample_position(uint64_t h, Vec3 p, float maxDistance, Vec3* out);
OKAY_C void okay_navmesh_settings(uint64_t h, okay::NavMeshBuildSettings* out);
OKAY_C void okay_navmesh_set_settings(uint64_t h, okay::NavMeshBuildSettings s);
// navmesh_file_c.okay
OKAY_C uint64_t okay_navmesh_save(uint64_t h, char* out, uint64_t room);
OKAY_C uint64_t okay_navmesh_load(const char* text, uint64_t n, char* error, uint64_t room, uint64_t* errorLen);
// navmesh_carve_c.okay
OKAY_C int32_t okay_navmesh_carve(uint64_t h, const okay::NavCarveVolume* v, uint64_t n, uint64_t* out);
OKAY_C uint64_t okay_navmesh_carve_rects(const okay::NavCarveVolume* v, float inflate, float strip,
                                         okay::NavCarveRect* out, uint64_t room);
OKAY_C void okay_navmesh_carve_hull(okay::NavCarveVolume* v, const float* xs, uint64_t nx, const float* zs, uint64_t nz,
                                    int32_t n);
OKAY_C void okay_navmesh_carve_circle(okay::NavCarveVolume* v, float cx, float cz, float radius);
OKAY_C float okay_navmesh_carve_delta(const okay::NavCarveVolume* a, const okay::NavCarveVolume* b);
}

static_assert(sizeof(NavMesh::Poly) == 64 && sizeof(NavMesh::Link) == 32 && sizeof(NavOffMeshEdge) == 44,
              "navmesh.okay's Poly, Link and OffMeshEdge have these layouts");
static_assert(sizeof(okay::NavMeshBuildSettings) == 24 && sizeof(okay::NavCarveVolume) == 140 &&
                  sizeof(okay::NavCarveRect) == 24,
              "navmesh.okay's Settings and navmesh_carve.okay's Volume and CarveRect have these layouts");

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

// The kept mesh's arrays against the C++ mesh's, byte for byte (vertices, polygons, links, bounds, settings).
bool SameMesh(const NavMesh& m, uint64_t h) {
    if (h == 0) return false;
    std::vector<Vec3> v(m.vertices.size() + 1);
    std::vector<NavMesh::Poly> p(m.polys.size() + 1);
    std::vector<NavMesh::Link> l(m.links.size() + 1);
    const uint64_t nv = okay_navmesh_vertices(h, v.data(), v.size());
    const uint64_t np = okay_navmesh_polys(h, p.data(), p.size());
    const uint64_t nl = okay_navmesh_links(h, l.data(), l.size());
    Vec3 bmin{-7, -7, -7}, bmax{-7, -7, -7};
    okay_navmesh_bounds(h, &bmin, &bmax);
    okay::NavMeshBuildSettings st{};
    okay_navmesh_settings(h, &st);
    return nv == m.vertices.size() && np == m.polys.size() && nl == m.links.size() &&
           (nv == 0 || std::memcmp(v.data(), m.vertices.data(), nv * sizeof(Vec3)) == 0) &&
           (np == 0 || std::memcmp(p.data(), m.polys.data(), np * sizeof(NavMesh::Poly)) == 0) &&
           (nl == 0 || std::memcmp(l.data(), m.links.data(), nl * sizeof(NavMesh::Link)) == 0) &&
           std::memcmp(&bmin, &m.boundsMin, sizeof(Vec3)) == 0 && std::memcmp(&bmax, &m.boundsMax, sizeof(Vec3)) == 0 &&
           std::memcmp(&st, &m.settings, sizeof st) == 0;
}

bool SameV(const Vec3& a, const Vec3& b) { return Bits(a.x) == Bits(b.x) && Bits(a.y) == Bits(b.y) && Bits(a.z) == Bits(b.z); }

// NavMesh::RandomPointNear with a correctly rounded cos and sin ((float)cos(double)): the C library's cosf and sinf
// (what std::cos(float) calls) are not always correctly rounded, OkayScript's math.Cos and math.Sin of a float are.
bool RandomPointNearRounded(const NavMesh& m, const Vec3& center, float radius, uint32_t& seed, Vec3& out) {
    if (radius < 0.0f) radius = 0.0f;
    for (int k = 0; k < 12; ++k) {
        const float a = okay::Rand01(seed) * 6.2831853f, d = std::sqrt(okay::Rand01(seed)) * radius;
        // (through volatile doubles, so the compiler does not turn them back into cosf and sinf)
        volatile double cd = std::cos(double(a)), sd = std::sin(double(a));
        const Vec3 c{center.x + float(cd) * d, center.y, center.z + float(sd) * d};
        Vec3 s;
        if (m.SamplePosition(c, std::max(radius * 0.5f, 0.5f), s) && okay::Dist2D(s, center) <= radius + 1e-3f) {
            out = s;
            return true;
        }
    }
    return m.SamplePosition(center, std::max(radius, 1.0f), out);
}

// NavCarveVolume::SetCircle with a correctly rounded cos and sin (see RandomPointNearRounded).
void SetCircleRounded(okay::NavCarveVolume& v, float cx, float cz, float radius) {
    const int n = okay::NavCarveVolume::kMaxPoints;
    volatile double c0 = std::cos(double(3.14159265f / (float)n));
    const float r = std::fabs(radius) / float(c0);
    v.count = n;
    for (int i = 0; i < n; ++i) {
        const float a = 6.28318531f * (float)i / (float)n;
        volatile double ca = std::cos(double(a)), sa = std::sin(double(a));
        v.x[i] = cx + r * float(ca);
        v.z[i] = cz + r * float(sa);
    }
}
int libmCircles = 0;   // circles where the C library's cosf or sinf rounded differently

// A setting: usually an ordinary value, now and then one printf and the stream make something of (a NaN either sign,
// an infinity, 0, -0, a tiny or a huge number, many digits).
float OddSetting(float lo, float hi) {
    switch (rnd.Below(30)) {
    case 0: return std::numeric_limits<float>::quiet_NaN();
    case 1: return -std::numeric_limits<float>::quiet_NaN();
    case 2: return rnd.Below(2) ? std::numeric_limits<float>::infinity() : -std::numeric_limits<float>::infinity();
    case 3: return rnd.Below(2) ? 0.0f : -0.0f;
    case 4: return 1.17549435e-38f * Range(0, 4);
    case 5: return 3.0e38f * Range(-1, 1);
    case 6: return Range(-1, 1) * 1234567.875f;
    default: return Range(lo, hi);
    }
}
okay::NavMeshBuildSettings RandomSettings(bool odd) {
    okay::NavMeshBuildSettings s;
    s.agentRadius = odd ? OddSetting(0, 0.8f) : Range(0, 0.8f);
    s.agentHeight = odd ? OddSetting(0.5f, 3) : Range(0.5f, 3);
    s.maxSlope = odd ? OddSetting(0, 80) : Range(0, 80);
    s.maxStep = odd ? OddSetting(0, 1) : Range(0, 1);
    s.cellSize = odd ? OddSetting(0.05f, 1.5f) : Range(0.05f, 1.5f);
    s.cellHeight = odd ? OddSetting(0.05f, 1) : Range(0.05f, 1);
    return s;
}

// A number as text in one of the forms the stream reads or refuses.
std::string NumberText() {
    static const char* const kOdd[] = {"1e", "1e+", "-", "+", ".", "-.5", "+.5e-3", "0x1p3", "nan", "inf", "-inf", "1e99",
                                       "-1e99", "1e-50", "99999999999", "-99999999999", "2147483648", "-2147483649",
                                       "4294967296", "18446744073709551616", "-3", "007", "1.5.3", "3e4.5", "1E5",
                                       "12abc", "", "0", "-0", "1e-45", "3.4028236e38"};
    char b[64];
    switch (rnd.Below(6)) {
    case 0: return kOdd[rnd.Below(sizeof kOdd / sizeof kOdd[0])];
    case 1: std::snprintf(b, sizeof b, "%d", int(rnd.Below(40)) - 5); return b;
    case 2: std::snprintf(b, sizeof b, "%.4f", double(Range(-60, 60))); return b;
    case 3: std::snprintf(b, sizeof b, "%.9g", double(Range(-60, 60))); return b;
    case 4: std::snprintf(b, sizeof b, "%d", int(rnd.Below(6))); return b;
    default: std::snprintf(b, sizeof b, "%u", rnd.Below(12)); return b;
    }
}
std::string Space() {
    static const char* const kSpace[] = {" ", " ", " ", "  ", "\t", "\n", "\r\n", "\v", "\f", " \n "};
    return kSpace[rnd.Below(sizeof kSpace / sizeof kSpace[0])];
}
// An .okaynav-like text made of records and numbers in odd forms, in any order, often cut off.
std::string TokenText() {
    static const char* const kTags[] = {"settings", "bounds", "verts", "v", "polys", "p", "links", "l", "future", "v",
                                        "p", "l", "v"};
    std::string t = rnd.Below(20) == 0 ? "okaynav2" : "okaynav";
    t += Space();
    t += rnd.Below(15) == 0 ? NumberText() : std::string("1");
    const int records = int(rnd.Below(30));
    for (int r = 0; r < records; ++r) {
        t += rnd.Below(8) == 0 ? Space() : std::string("\n");
        t += kTags[rnd.Below(sizeof kTags / sizeof kTags[0])];
        const int numbers = int(rnd.Below(10));
        for (int k = 0; k < numbers; ++k) {
            t += Space();   // one draw per statement: the order of two in one expression is not fixed
            t += NumberText();
        }
    }
    if (rnd.Below(3) == 0) t += "\n";
    return t;
}

std::string CppSave(const NavMesh& m) { return m.Serialize(); }
std::string OkaySave(uint64_t h) {
    std::string t(okay_navmesh_save(h, nullptr, 0), '\0');
    okay_navmesh_save(h, t.empty() ? nullptr : &t[0], t.size());
    return t;
}

// One text loaded by both: the same answer and message, and the same mesh when it loads. `loaded` counts the loads.
bool SameLoad(const std::string& text, int i, int& loaded) {
    NavMesh m;
    std::string err1;
    const bool a = m.Deserialize(text, &err1);
    char buf[128];
    uint64_t errLen = 0;
    const uint64_t h = okay_navmesh_load(text.data(), text.size(), buf, sizeof buf, &errLen);
    const std::string err2(buf, size_t(errLen < sizeof buf ? errLen : sizeof buf));
    bool same = a == (h != 0) && (a || err1 == err2);
    if (same && a) same = SameMesh(m, h) && CppSave(m) == OkaySave(h);
    if (a) ++loaded;
    static int shown = 0;
    if (!same && shown++ < 10)
        std::printf("  load #%d: C++ %s '%s', OkayScript %s '%s' (%zu bytes)\n", i, a ? "loaded" : "refused", err1.c_str(),
                    h ? "loaded" : "refused", err2.c_str(), text.size());
    okay_navmesh_destroy(h);
    return same;
}

// A convex-ish footprint near a point of the mesh: a hull of random points, or a circle, a height range near the floor.
okay::NavCarveVolume RandomVolume(const Case& c, uint64_t& hullFromOkay, bool& sameShape) {
    okay::NavCarveVolume v, w;
    for (int k = 0; k < okay::NavCarveVolume::kMaxPoints; ++k) {   // rubbish where the shape does not write
        v.x[k] = w.x[k] = Range(-5, 5);
        v.z[k] = w.z[k] = Range(-5, 5);
    }
    const Vec3 at = Point(c);
    const float size = rnd.Below(6) == 0 ? Range(2, 12) : Range(0.1f, 2.5f);
    v.minY = w.minY = at.y - Range(-0.5f, 2.0f);
    v.maxY = w.maxY = v.minY + (rnd.Below(15) == 0 ? -Range(0, 1) : Range(0, 4));
    if (rnd.Below(4) == 0) {
        const float r = rnd.Below(20) == 0 ? -size : size;
        v.SetCircle(at.x, at.z, r);
        okay_navmesh_carve_circle(&w, at.x, at.z, r);
        if (std::memcmp(&v, &w, sizeof v) != 0) {
            okay::NavCarveVolume u = v;
            SetCircleRounded(u, at.x, at.z, r);
            if (std::memcmp(&u, &w, sizeof u) == 0) { ++libmCircles; v = w; }
        }
    } else {
        const int n = rnd.Below(15) == 0 ? int(rnd.Below(3)) : 3 + int(rnd.Below(22));
        std::vector<float> xs(size_t(n) + 1), zs(size_t(n) + 1);
        const bool box = rnd.Below(3) == 0;   // an axis-aligned box (with its corners repeated now and then)
        for (int k = 0; k < n; ++k) {
            if (box) {
                xs[size_t(k)] = at.x + ((k & 1) ? size : -size) * 0.5f;
                zs[size_t(k)] = at.z + ((k & 2) ? size : -size) * 0.3f;
                if (rnd.Below(4) == 0) xs[size_t(k)] += Range(-0.00005f, 0.00005f);
            } else {
                xs[size_t(k)] = at.x + Range(-size, size);
                zs[size_t(k)] = at.z + Range(-size, size);
            }
        }
        v.SetHull(xs.data(), zs.data(), n);
        okay_navmesh_carve_hull(&w, xs.data(), size_t(n), zs.data(), size_t(n), n);
        ++hullFromOkay;
    }
    sameShape = std::memcmp(&v, &w, sizeof v) == 0;
    return v;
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
        // (the handle's settings are the defaults, as the C++ mesh's are, and Finalize does not change the vertices)
        const bool same = SameMesh(m, c.handle);
        const uint64_t np = okay_navmesh_polys(c.handle, nullptr, 0), nl = okay_navmesh_links(c.handle, nullptr, 0);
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

    // Random points: Area, RandomPoint (20 draws per mesh from a random seed), RandomPointNear (random centres and
    // radii, also below 0, 0 and NaN) and SamplePosition, on the kept meshes.
    bad = 0;
    int badNear = 0, badSample = 0, drawn = 0, nearFound = 0, samples = 0, libmNear = 0;
    for (int i = 0; i < kMeshes; ++i) {
        Case& c = cases[size_t(i)];
        const float a1 = c.mesh.Area(), a2 = okay_navmesh_area(c.handle);
        bool same = Bits(a1) == Bits(a2);
        uint32_t s1 = uint32_t(rnd.Next()), s2 = s1;
        for (int k = 0; k < 20; ++k) {
            Vec3 p1{-7, -7, -7}, p2{-7, -7, -7};
            const bool r1 = c.mesh.RandomPoint(s1, p1);
            const bool r2 = okay_navmesh_random_point(c.handle, &s2, &p2);
            same = same && r1 == r2 && s1 == s2 && SameV(p1, p2);
            drawn += r1 ? 1 : 0;
        }
        if (!same && ++bad <= 10) std::printf("  random point mesh #%d differs\n", i);
        for (int k = 0; k < 25; ++k) {
            const Vec3 center = Point(c);
            float radius = rnd.Below(10) == 0 ? -Range(0, 3) : Range(0, 6);
            if (rnd.Below(40) == 0) radius = std::numeric_limits<float>::quiet_NaN();
            if (rnd.Below(20) == 0) radius = 0.0f;
            uint32_t t1 = uint32_t(rnd.Next()), t2 = t1;
            const uint32_t t0 = t1;
            Vec3 p1{-7, -7, -7}, p2{-7, -7, -7};
            const bool r1 = c.mesh.RandomPointNear(center, radius, t1, p1);
            const bool r2 = okay_navmesh_random_point_near(c.handle, center, radius, &t2, &p2);
            bool sameNear = r1 == r2 && t1 == t2 && SameV(p1, p2);
            if (!sameNear) {   // the C library's cosf or sinf decided: compare with correctly rounded ones
                uint32_t t3 = t0;
                Vec3 p3{-7, -7, -7};
                const bool r3 = RandomPointNearRounded(c.mesh, center, radius, t3, p3);
                sameNear = r3 == r2 && t3 == t2 && SameV(p3, p2);
                libmNear += sameNear ? 1 : 0;
            }
            if (!sameNear && ++badNear <= 10)
                std::printf("  random point near #%d/%d: C++ %d (%.9g %.9g %.9g), OkayScript %d (%.9g %.9g %.9g)\n", i, k,
                            r1, p1.x, p1.y, p1.z, r2, p2.x, p2.y, p2.z);
            nearFound += r2 ? 1 : 0;   // the port's answer: the C++'s depends on the C library's cosf and sinf
            const float maxD = Range(0, 3);
            Vec3 q1{-7, -7, -7}, q2{-7, -7, -7};
            int poly1 = -7;
            const bool f1 = c.mesh.SamplePosition(center, maxD, q1, &poly1);
            const int poly2 = okay_navmesh_sample_position(c.handle, center, maxD, &q2);
            if (!(f1 == (poly2 >= 0) && poly1 == poly2 && SameV(q1, q2)) && ++badSample <= 10)
                std::printf("  sample position #%d/%d differs\n", i, k);
            samples += f1 ? 1 : 0;
        }
    }
    {   // A draw of exactly 0 on a mesh whose first polygons have no area: std::lower_bound's "not below" picks the first.
        NavMesh m;
        const float xs[3][4] = {{0, 0, 0, 0}, {1, 3, 3, 1}, {4, 6, 6, 4}}, zs[3][4] = {{0, 0, 2, 2}, {5, 5, 5, 5}, {0, 0, 2, 2}};
        for (int p = 0; p < 3; ++p) {
            NavMesh::Poly q;
            for (int k = 0; k < 4; ++k) {
                q.v[k] = int(m.vertices.size());
                m.vertices.push_back({xs[p][k], 1.0f, zs[p][k]});
            }
            m.polys.push_back(q);
        }
        const uint64_t h = okay_navmesh_create(m.vertices.data(), m.vertices.size(), m.polys.data(), m.polys.size(),
                                               nullptr, 0);
        m.Finalize();
        uint32_t inv = 1664525u;   // 1664525's inverse mod 2^32 (Newton's step doubles the right bits each time)
        for (int k = 0; k < 5; ++k) inv *= 2u - 1664525u * inv;
        bool same = true;
        for (uint32_t low = 0; low < 256; low += 51) {   // the next state is `low`: its top 24 bits are 0, the draw 0
            uint32_t s1 = (low - 1013904223u) * inv, s2 = s1;
            Vec3 p1{-7, -7, -7}, p2{-7, -7, -7};
            const bool r1 = m.RandomPoint(s1, p1), r2 = okay_navmesh_random_point(h, &s2, &p2);
            same = same && r1 == r2 && s1 == s2 && SameV(p1, p2);
        }
        okay_navmesh_destroy(h);
        if (!same && ++bad <= 10) std::printf("  random point: a draw of 0 differs\n");
    }
    ReportCount("random points (20 per mesh, and the area)", kMeshes + 1, bad);
    ReportCount("random points near a centre", kMeshes * 25, badNear);
    ReportCount("sample position", kMeshes * 25, badSample);
    std::printf("random points drawn: %d, near a centre found: %d, sampled: %d\n", drawn, nearFound, samples);


    // .okaynav files: each mesh written by both (random settings, some NaN or infinite), the texts compared, then read
    // back by both; hand-made texts of odd records and numbers; damaged copies of written files; random bytes.
    bad = 0;
    int badLoad = 0, loaded = 0, loads = 0;
    std::vector<std::string> written;
    for (int i = 0; i < kMeshes; ++i) {
        Case& c = cases[size_t(i)];
        c.mesh.settings = RandomSettings(rnd.Below(3) == 0);
        okay_navmesh_set_settings(c.handle, c.mesh.settings);
        const std::string a = CppSave(c.mesh), b = OkaySave(c.handle);
        if (a != b && ++bad <= 10) {
            size_t k = 0;
            while (k < a.size() && k < b.size() && a[k] == b[k]) ++k;
            std::printf("  save #%d: differ at byte %zu: C++ '%.40s' OkayScript '%.40s'\n", i, k, a.c_str() + k, b.c_str() + k);
        }
        written.push_back(a);
        badLoad += SameLoad(a, loads++, loaded) ? 0 : 1;
    }
    ReportCount("files written", kMeshes, bad);
    const int kTokenTexts = 20000, kDamaged = 6000, kBytes = 2000;
    for (int i = 0; i < kTokenTexts; ++i) badLoad += SameLoad(TokenText(), loads++, loaded) ? 0 : 1;
    static const char kOthers[] = "0123456789 .-+eE\n\tvplx";
    for (int i = 0; i < kDamaged; ++i) {
        const std::string& w = written[size_t(rnd.Below(uint32_t(written.size())))];
        badLoad += SameLoad(DamagedText(rnd, w, kOthers, sizeof kOthers - 1, true), loads++, loaded) ? 0 : 1;
    }
    for (int i = 0; i < kBytes; ++i) {
        std::string t = rnd.Below(2) ? "okaynav 1\n" : "";
        const uint32_t n = rnd.Below(200);
        for (uint32_t k = 0; k < n; ++k) t += char(rnd.Next() >> 56);
        badLoad += SameLoad(t, loads++, loaded) ? 0 : 1;
    }
    ReportCount("files read (written, made of odd records, damaged, random bytes)", loads, badLoad);
    std::printf("files that loaded: %d of %d\n", loaded, loads);

    // Carving: footprints from hulls and circles (the same volume bytes from both), their strips with random inflation
    // and strip width, Delta between two volumes, then Carve of 1-4 volumes on each mesh with random settings: the
    // same count of cut polygons and the same carved mesh, then paths and raycasts on it.
    int badShape = 0, badRects = 0, badCarve = 0, badCarvedPath = 0, shapes = 0, rectsMade = 0, cutPolys = 0;
    uint64_t hulls = 0;
    std::vector<std::pair<int, okay::NavCarveVolume>> volumes;
    for (int i = 0; i < 6000; ++i) {
        const Case& c = cases[size_t(i) % cases.size()];
        bool sameShape = false;
        const okay::NavCarveVolume v = RandomVolume(c, hulls, sameShape);
        ++shapes;
        if (!sameShape && ++badShape <= 10) std::printf("  volume shape #%d differs (%d points)\n", i, v.count);
        std::vector<okay::NavCarveRect> r1, r2(80);
        const float inflate = rnd.Below(10) == 0 ? 0.0f : Range(0, 0.6f), strip = rnd.Below(10) == 0 ? Range(-1, 0.05f) : Range(0.05f, 1.5f);
        const int n1 = okay::NavCarveRects(v, inflate, strip, r1);
        const uint64_t n2 = okay_navmesh_carve_rects(&v, inflate, strip, r2.data(), r2.size());
        if (!(uint64_t(n1) == n2 && n2 <= r2.size() && (n1 == 0 || std::memcmp(r1.data(), r2.data(), r1.size() * sizeof r1[0]) == 0)) &&
            ++badRects <= 10)
            std::printf("  carve rects #%d: C++ %d, OkayScript %llu\n", i, n1, (unsigned long long)n2);
        rectsMade += n1;
        if (!volumes.empty()) {
            const okay::NavCarveVolume& o = volumes[size_t(rnd.Below(uint32_t(volumes.size())))].second;
            okay::NavCarveVolume o2 = o;
            if (rnd.Below(2) == 0) { o2 = v; o2.x[0] += Range(-0.01f, 0.01f); o2.maxY += Range(-0.01f, 0.01f); }
            if (Bits(v.Delta(o2)) != Bits(okay_navmesh_carve_delta(&v, &o2)) && ++badShape <= 10) std::printf("  delta #%d differs\n", i);
        }
        volumes.emplace_back(i % kMeshes, v);
    }
    ReportCount("carve volumes (hulls, circles, Delta)", shapes, badShape);
    ReportCount("carve strips", shapes, badRects);
    std::printf("hulls: %llu, circles: %llu, strips made: %d\n", (unsigned long long)hulls,
                (unsigned long long)(shapes - int(hulls)), rectsMade);
    int carvedFound = 0, carvedPaths = 0;
    std::vector<NavMesh> carvedCpp;
    std::vector<uint64_t> carvedOkay;
    std::vector<std::vector<okay::NavCarveVolume>> carveSets;
    for (int i = 0; i < kMeshes; ++i) {
        Case& c = cases[size_t(i)];
        c.mesh.settings = RandomSettings(false);
        okay_navmesh_set_settings(c.handle, c.mesh.settings);
        std::vector<okay::NavCarveVolume> vs;
        const int nv = 1 + int(rnd.Below(4));
        for (int k = 0; k < nv; ++k) {
            bool sameShape = false;
            vs.push_back(RandomVolume(c, hulls, sameShape));
        }
        NavMesh out;
        const int changed1 = c.mesh.Carve(vs, out);
        uint64_t h = 0;
        const int changed2 = okay_navmesh_carve(c.handle, vs.data(), vs.size(), &h);
        const bool same = changed1 == changed2 && SameMesh(out, h);
        if (!same && ++badCarve <= 10)
            std::printf("  carve #%d: C++ %d cut, %zu polys, %zu links; OkayScript %d cut\n", i, changed1, out.polys.size(),
                        out.links.size(), changed2);
        cutPolys += changed1;
        for (int k = 0; k < 10; ++k) {
            Case cc;
            cc.mesh = out;
            cc.floorY = c.floorY;
            cc.upper = c.upper;
            cc.handle = h;
            const Query q = MakeQuery(cc);
            const Result a = Cpp(cc, q);
            if (!SameResult(a, OkayKept(cc, q), 1000000 + i * 10 + k)) ++badCarvedPath;
            ++carvedPaths;
            carvedFound += a.ok ? 1 : 0;
            Vec3 h1{-7, -7, -7}, h2{-7, -7, -7};
            int p1 = -7;
            int32_t p2 = -7;
            const bool r1 = out.Raycast(q.from, q.to, h1, &p1);
            const bool r2 = okay_navmesh_raycast(h, q.from, q.to, &h2, &p2);
            if (!(r1 == r2 && p1 == p2 && SameV(h1, h2))) ++badCarvedPath;
            cc.handle = 0;
        }
        carvedCpp.push_back(out);
        carvedOkay.push_back(h);
        carveSets.push_back(vs);
    }
    ReportCount("carved meshes", kMeshes, badCarve);
    ReportCount("paths and raycasts on carved meshes", carvedPaths * 2, badCarvedPath);
    std::printf("polygons cut: %d, paths found on carved meshes: %d of %d\n", cutPolys, carvedFound, carvedPaths);

    if (TimingWanted()) {
        // Answers the C library's cosf and sinf decided (the C++ was then recomputed with correctly rounded ones).
        std::fprintf(stderr, "random points near a centre: %d, circles: %d, where cosf or sinf rounded differently\n",
                     libmNear, libmCircles);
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
        const double pa = BestSeconds([&] {
            size_t s = 0;
            uint32_t seed = 1;
            for (const Case& c : cases)
                for (int k = 0; k < 50; ++k) { Vec3 p; s += c.mesh.RandomPoint(seed, p) ? 1 : 0; }
            sink = s;
        });
        const double pb = BestSeconds([&] {
            size_t s = 0;
            uint32_t seed = 1;
            for (const Case& c : cases)
                for (int k = 0; k < 50; ++k) { Vec3 p; s += okay_navmesh_random_point(c.handle, &seed, &p) ? 1 : 0; }
            sink = s;
        });
        TimingLine("navmesh random points", pa, pb, double(cases.size()) * 50, "point");
        const double sa = BestSeconds([&] {
            size_t s = 0;
            for (const Case& c : cases) s += c.mesh.Serialize().size();
            sink = s;
        });
        const double sb = BestSeconds([&] {
            size_t s = 0;
            for (const Case& c : cases) s += OkaySave(c.handle).size();
            sink = s;
        });
        TimingLine("navmesh file written", sa, sb, double(cases.size()), "file");
        const double la = BestSeconds([&] {
            size_t s = 0;
            for (const std::string& w : written) { NavMesh m; s += m.Deserialize(w) ? m.polys.size() : 0; }
            sink = s;
        });
        const double lb = BestSeconds([&] {
            size_t s = 0;
            char buf[64];
            uint64_t n = 0;
            for (const std::string& w : written) {
                const uint64_t h = okay_navmesh_load(w.data(), w.size(), buf, sizeof buf, &n);
                s += h != 0;
                okay_navmesh_destroy(h);
            }
            sink = s;
        });
        TimingLine("navmesh file read", la, lb, double(written.size()), "file");
        const double ca = BestSeconds([&] {
            size_t s = 0;
            for (size_t i = 0; i < cases.size(); ++i) { NavMesh out; s += size_t(cases[i].mesh.Carve(carveSets[i], out)); }
            sink = s;
        });
        const double cb = BestSeconds([&] {
            size_t s = 0;
            for (size_t i = 0; i < cases.size(); ++i) {
                uint64_t h = 0;
                s += size_t(okay_navmesh_carve(cases[i].handle, carveSets[i].data(), carveSets[i].size(), &h));
                okay_navmesh_destroy(h);
            }
            sink = s;
        });
        TimingLine("navmesh carve", ca, cb, double(cases.size()), "mesh");
        (void)sink;
    }
    for (Case& c : cases) okay_navmesh_destroy(c.handle);
    for (uint64_t h : carvedOkay) okay_navmesh_destroy(h);
    std::printf("%s\n", DifferTotal() ? "DIFFERENT" : "identical");
    return DifferTotal() ? 1 : 0;
}
