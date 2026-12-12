// The exact mesh boolean (okay/Modeling/Boolean.hpp, tracker row M-27): volumes exact on boxes, the inclusion-exclusion
// identities on spheres, faces in one plane (a cutter flush with a face, identical models), touching boxes, a cube cut
// by many cylinders (hard surface), random placements (closed whenever the inputs are closed), surface data carried
// (UVs, slots, parts, flat faces stay flat), slightly open inputs, the self-crossing repair, and the time against the
// voxel sampling the old boolean was built on. With OKAY_SHOT_DIR set it saves pictures of the hard-surface results.
#include "test_framework.hpp"
#include "model_fixture_util.hpp"
#include "okay/Modeling/Boolean.hpp"
#include "okay/Modeling/ModelOps.hpp"
#include "okay/Modeling/ModelViews.hpp"
#include "okay/Math/Quat.hpp"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <random>
#include <string>
#include <tuple>
#include <vector>

using namespace okay;
using namespace okay::modeling;

namespace {

double Volume(const Mesh& m) { return fx::MeshVolume(m); }
bool ClosedByPlace(const Mesh& m) { return fx::ClosedByPlace(m); }
int ZeroAreaFaces(const Mesh& m, double rel = 1e-12) {
    Vec3 lo, hi; m.Bounds(lo, hi);
    const double s = std::max(1e-9, (double)(hi - lo).Magnitude());
    int n = 0;
    for (std::size_t i = 0; i + 2 < m.triangles.size(); i += 3) {
        const Vec3 &a = m.vertices[(std::size_t)m.triangles[i]], &b = m.vertices[(std::size_t)m.triangles[i + 1]], &c = m.vertices[(std::size_t)m.triangles[i + 2]];
        if (Vec3::Cross(b - a, c - a).Magnitude() <= rel * s * s) ++n;
    }
    return n;
}
Mesh Moved(Mesh m, const Vec3& d) { for (Vec3& v : m.vertices) v += d; return m; }
Mesh BoxAt(float x0, float y0, float z0, float x1, float y1, float z1) {
    Mesh m = Mesh::Box(x1 - x0, y1 - y0, z1 - z0);
    return Moved(m, Vec3{(x0 + x1) * 0.5f, (y0 + y1) * 0.5f, (z0 + z1) * 0.5f});
}
bool Near(double a, double b, double tol) { return std::fabs(a - b) <= tol; }
void Shot(const Mesh& m, const char* name) {
    const char* dir = std::getenv("OKAY_SHOT_DIR");
    if (!dir || !*dir) return;
    for (ViewSide side : {ViewSide::Front, ViewSide::Corner, ViewSide::Top}) {
        const ModelView v = ViewModel(m, side, 320, ViewLook::Picture());
        v.ToImage(1).SavePNG(std::string(dir) + "/" + name + "_" + ViewSideName(side) + ".png");
    }
}

void BoxesAreExact() {
    const Mesh a = BoxAt(-1, -1, -1, 1, 1, 1);
    const Mesh b = BoxAt(0, -0.5f, -0.75f, 2, 1.5f, 1.25f);   // overlap 1 x 1.5 x 1.75
    BooleanReport ru, rd, ri;
    const Mesh u = BooleanMeshes(a, b, Mesh::BoolOp::Union, {}, &ru);
    const Mesh d = BooleanMeshes(a, b, Mesh::BoolOp::Difference, {}, &rd);
    const Mesh i = BooleanMeshes(a, b, Mesh::BoolOp::Intersect, {}, &ri);
    std::printf("boxes: union %.9f, minus %.9f, overlap %.9f (%d crossing pairs, %d pieces)\n", Volume(u), Volume(d), Volume(i), ru.crossingPairs, ru.pieces);
    CHECK(Near(Volume(u), 13.375, 1e-6));
    CHECK(Near(Volume(d), 5.375, 1e-6));
    CHECK(Near(Volume(i), 2.625, 1e-6));
    CHECK(ru.closed && rd.closed && ri.closed);
    CHECK(ClosedByPlace(u) && ClosedByPlace(d) && ClosedByPlace(i));
    CHECK(ZeroAreaFaces(u) == 0 && ZeroAreaFaces(d) == 0 && ZeroAreaFaces(i) == 0);
    // Flat faces stay flat: every face of a box result faces along an axis.
    int offAxis = 0;
    for (const Mesh* m : {&u, &d, &i})
        for (std::size_t t = 0; t + 2 < m->triangles.size(); t += 3) {
            Vec3 n = Vec3::Cross(m->vertices[(std::size_t)m->triangles[t + 1]] - m->vertices[(std::size_t)m->triangles[t]], m->vertices[(std::size_t)m->triangles[t + 2]] - m->vertices[(std::size_t)m->triangles[t]]);
            n = n * (1.0f / std::max(1e-20f, n.Magnitude()));
            const float big = std::max(std::fabs(n.x), std::max(std::fabs(n.y), std::fabs(n.z)));
            if (big < 1.0f - 1e-6f) ++offAxis;
        }
    CHECK(offAxis == 0);
    // Mesh::Boolean is the same function.
    CHECK(Near(Volume(Mesh::Boolean(a, b, Mesh::BoolOp::Difference)), 5.375, 1e-6));
}

void SpheresKeepTheIdentities() {
    const Mesh a = Mesh::Sphere(1.0f, 16, 24);
    const Mesh b = Moved(Mesh::Sphere(0.8f, 14, 20), Vec3{0.7f, 0.31f, -0.17f});
    BooleanReport r1, r2, r3;
    const double u = Volume(BooleanMeshes(a, b, Mesh::BoolOp::Union, {}, &r1));
    const double d = Volume(BooleanMeshes(a, b, Mesh::BoolOp::Difference, {}, &r2));
    const double i = Volume(BooleanMeshes(a, b, Mesh::BoolOp::Intersect, {}, &r3));
    const double va = Volume(a), vb = Volume(b);
    std::printf("spheres: A %.7f B %.7f union %.7f minus %.7f overlap %.7f; A-(minus+overlap) %.2e, A+B-(union+overlap) %.2e\n",
                va, vb, u, d, i, va - (d + i), va + vb - (u + i));
    CHECK(Near(va + vb, u + i, 1e-6 * (va + vb)));
    CHECK(Near(va, d + i, 1e-6 * va));
    CHECK(r1.closed && r2.closed && r3.closed);
    CHECK(i > 0.1 && i < vb);
}

void FacesInOnePlane() {
    const Mesh a = BoxAt(-1, -1, -1, 1, 1, 1);
    // A cutter flush with the top: a pocket, not a skin.
    {
        BooleanReport r;
        const Mesh m = BooleanMeshes(a, BoxAt(-0.5f, 0, -0.5f, 0.5f, 1, 0.5f), Mesh::BoolOp::Difference, {}, &r);
        std::printf("flush pocket: volume %.9f closed %d zero-area %d\n", Volume(m), (int)r.closed, ZeroAreaFaces(m));
        CHECK(Near(Volume(m), 7.0, 1e-6) && r.closed && ClosedByPlace(m));
        CHECK(ZeroAreaFaces(m) == 0);
    }
    // Flush with top and bottom: a clean through hole (Euler number 0: one hole).
    {
        BooleanReport r;
        const Mesh m = BooleanMeshes(a, BoxAt(-0.5f, -1, -0.5f, 0.5f, 1, 0.5f), Mesh::BoolOp::Difference, {}, &r);
        CHECK(Near(Volume(m), 6.0, 1e-6) && r.closed && ClosedByPlace(m));
        Mesh w = m;
        w.WeldVertices(0.0f);
        std::map<std::pair<int, int>, int> edges;
        for (std::size_t t = 0; t + 2 < w.triangles.size(); t += 3)
            for (int k = 0; k < 3; ++k) { int x = w.triangles[t + (std::size_t)k], y = w.triangles[t + (std::size_t)((k + 1) % 3)]; edges[{std::min(x, y), std::max(x, y)}] = 1; }
        const int euler = (int)w.vertices.size() - (int)edges.size() + w.TriangleCount();
        std::printf("through hole: volume %.9f euler %d\n", Volume(m), euler);
        CHECK(euler == 0);
    }
    // Identical models.
    {
        const Mesh u = BooleanMeshes(a, a, Mesh::BoolOp::Union);
        const Mesh i = BooleanMeshes(a, a, Mesh::BoolOp::Intersect);
        const Mesh d = BooleanMeshes(a, a, Mesh::BoolOp::Difference);
        std::printf("identical: union %.9f overlap %.9f minus %.9f (%d faces)\n", Volume(u), Volume(i), Volume(d), d.TriangleCount());
        CHECK(Near(Volume(u), 8.0, 1e-6) && ClosedByPlace(u));
        CHECK(Near(Volume(i), 8.0, 1e-6) && ClosedByPlace(i));
        CHECK(d.TriangleCount() == 0);
    }
    // A smaller box sharing the top face, joined: just the big box.
    {
        const Mesh u = BooleanMeshes(a, BoxAt(-0.5f, 0, -0.5f, 0.5f, 1, 0.5f), Mesh::BoolOp::Union);
        CHECK(Near(Volume(u), 8.0, 1e-6) && ClosedByPlace(u));
    }
}

void TouchingBoxes() {
    const Mesh a = BoxAt(0, 0, 0, 1, 1, 1);
    const Mesh side = BoxAt(1, 0, 0, 2, 1, 1);             // shares a whole face
    const Mesh offset = BoxAt(0.5f, 1, 0.25f, 1.5f, 2, 1.25f);   // sits on top, half over the edge
    const Mesh corner = BoxAt(1, 1, 1, 2, 2, 2);            // touches at one corner
    BooleanReport r;
    const Mesh u1 = BooleanMeshes(a, side, Mesh::BoolOp::Union, {}, &r);
    std::printf("touching: side-by-side union %.9f (%d faces, closed %d)\n", Volume(u1), u1.TriangleCount(), (int)r.closed);
    CHECK(Near(Volume(u1), 2.0, 1e-6) && r.closed && ClosedByPlace(u1));
    const Mesh u2 = BooleanMeshes(a, offset, Mesh::BoolOp::Union, {}, &r);
    CHECK(Near(Volume(u2), 2.0, 1e-6) && r.closed && ClosedByPlace(u2));
    const Mesh i1 = BooleanMeshes(a, side, Mesh::BoolOp::Intersect);
    CHECK(std::fabs(Volume(i1)) < 1e-6);
    const Mesh d1 = BooleanMeshes(a, offset, Mesh::BoolOp::Difference, {}, &r);
    CHECK(Near(Volume(d1), 1.0, 1e-6) && r.closed && ClosedByPlace(d1));
    const Mesh u3 = BooleanMeshes(a, corner, Mesh::BoolOp::Union);
    CHECK(Near(Volume(u3), 2.0, 1e-6));
}

// The cylinder Mesh::Cylinder makes: its area across is a polygon with `sides` sides.
double PolygonArea(double r, int sides) { return 0.5 * sides * r * r * std::sin(2.0 * 3.14159265358979323846 / sides); }

void CubeCutByCylinders() {
    Mesh m = Mesh::Box(2, 2, 2);
    const int sides = 24;
    const float r = 0.12f;
    double expect = 8.0;
    BooleanReport rep;
    double ms = 0;
    for (int ix = 0; ix < 4; ++ix)
        for (int iz = 0; iz < 4; ++iz) {
            const Mesh cyl = Moved(Mesh::Cylinder(r, 3.0f, sides), Vec3{-0.75f + 0.5f * (float)ix, 0, -0.75f + 0.5f * (float)iz});
            m = BooleanMeshes(m, cyl, Mesh::BoolOp::Difference, {}, &rep);
            ms += rep.ms;
            expect -= 2.0 * PolygonArea(r, sides);
            CHECK(rep.closed);
        }
    std::printf("cube with 16 holes: volume %.7f expected %.7f, %d faces, %.1f ms in all\n", Volume(m), expect, m.TriangleCount(), ms);
    CHECK(Near(Volume(m), expect, 1e-5));
    CHECK(ClosedByPlace(m));
    // Cross holes along X, through the first ones (cylinders crossing cylinders).
    for (int k = 0; k < 3; ++k) {
        Mesh cyl = Mesh::Cylinder(0.1f, 3.0f, 20);
        cyl.RotateVerts(Vec3{0, 0, 90});
        cyl = Moved(cyl, Vec3{0, -0.5f + 0.5f * (float)k, -0.25f});
        const double before = Volume(m);
        m = BooleanMeshes(m, cyl, Mesh::BoolOp::Difference, {}, &rep);
        CHECK(rep.closed && Volume(m) < before);
    }
    std::printf("plus 3 cross holes: %d faces, closed %d, zero-area %d, %d cut lines skipped\n", m.TriangleCount(), (int)ClosedByPlace(m), ZeroAreaFaces(m), rep.skipped);
    CHECK(ClosedByPlace(m));
    Shot(m, "boolean_cube_holes");
    // A panel recess and a raised boss: the hard-surface pair.
    Mesh panel = BooleanMeshes(Mesh::Box(2, 0.4f, 1.2f), BoxAt(-0.8f, 0.1f, -0.4f, 0.8f, 0.3f, 0.4f), Mesh::BoolOp::Difference, {}, &rep);
    CHECK(rep.closed);
    Mesh boss = Moved(Mesh::Cylinder(0.25f, 0.3f, 32), Vec3{0, 0.25f, 0});
    panel = BooleanMeshes(panel, boss, Mesh::BoolOp::Union, {}, &rep);
    CHECK(rep.closed);
    panel = BooleanMeshes(panel, Moved(Mesh::Cylinder(0.1f, 1.0f, 24), Vec3{0, 0.2f, 0}), Mesh::BoolOp::Difference, {}, &rep);
    CHECK(rep.closed && ClosedByPlace(panel));
    Shot(panel, "boolean_panel");
}

void RandomPlacements() {
    std::mt19937 rng(12345);
    std::uniform_real_distribution<float> U(-1.0f, 1.0f);
    int closedAll = 0, runs = 0, idOk = 0;
    const Mesh shapes[3] = {Mesh::Box(1.2f, 0.9f, 1.0f), Mesh::Sphere(0.7f, 10, 14), Mesh::Cylinder(0.5f, 1.3f, 16)};
    double worst = 0;
    for (int it = 0; it < 30; ++it) {
        Mesh a = shapes[it % 3], b = shapes[(it / 3) % 3];
        a.RotateVerts(Vec3{U(rng) * 180, U(rng) * 180, U(rng) * 180});
        b.RotateVerts(Vec3{U(rng) * 180, U(rng) * 180, U(rng) * 180});
        b = Moved(b, Vec3{U(rng) * 0.6f, U(rng) * 0.6f, U(rng) * 0.6f});
        BooleanReport r1, r2, r3;
        const Mesh u = BooleanMeshes(a, b, Mesh::BoolOp::Union, {}, &r1);
        const Mesh d = BooleanMeshes(a, b, Mesh::BoolOp::Difference, {}, &r2);
        const Mesh i = BooleanMeshes(a, b, Mesh::BoolOp::Intersect, {}, &r3);
        ++runs;
        const bool closed = ClosedByPlace(u) && ClosedByPlace(d) && (i.TriangleCount() == 0 || ClosedByPlace(i));
        if (closed) ++closedAll;
        else std::printf("  placement %d: union %d minus %d overlap %d closed (skipped %d %d %d)\n", it, (int)ClosedByPlace(u), (int)ClosedByPlace(d), (int)ClosedByPlace(i), r1.skipped, r2.skipped, r3.skipped);
        const double va = Volume(a), vb = Volume(b), vu = Volume(u), vd = Volume(d), vi = Volume(i);
        const double e = std::max(std::fabs(va + vb - vu - vi), std::fabs(va - vd - vi)) / (va + vb);
        worst = std::max(worst, e);
        if (e < 1e-5) ++idOk;
    }
    std::printf("random placements: %d/%d closed in all three, %d/%d volume identities within 1e-5 (worst %.2e)\n", closedAll, runs, idOk, runs, worst);
    CHECK(closedAll == runs);
    CHECK(idOk == runs);
}

void SurfaceDataIsCarried() {
    Mesh a = Mesh::Box(2, 2, 2);
    a.SetWholePart("body");
    a.triSlot.assign((std::size_t)a.TriangleCount(), 0);
    a.slotColors = {Color{0.8f, 0.2f, 0.2f, 1}};
    Mesh b = Moved(Mesh::Cylinder(0.4f, 3.0f, 20), Vec3{0.3f, 0, 0});
    b.SetWholePart("bolt_hole");
    const bool uvIn = a.HasUVs() || b.HasUVs();
    BooleanReport r;
    const Mesh m = BooleanMeshes(a, b, Mesh::BoolOp::Difference, {}, &r);
    CHECK(r.closed);
    CHECK(m.HasParts() && m.HasSlots());
    int body = 0, hole = 0;
    for (int t = 0; t < m.TriangleCount(); ++t) {
        const int p = m.triPart[(std::size_t)t];
        if (p >= 0 && m.partNames[(std::size_t)p] == "body") ++body;
        if (p >= 0 && m.partNames[(std::size_t)p] == "bolt_hole") ++hole;
    }
    std::printf("parts: %d body faces, %d hole faces; UVs %d -> %d\n", body, hole, (int)uvIn, (int)m.HasUVs());
    CHECK(body > 0 && hole > 0 && body + hole == m.TriangleCount());
    CHECK(m.HasUVs() == uvIn);
    if (m.HasUVs()) {
        bool finite = true;
        for (const Vec2& t : m.uvs) finite = finite && std::isfinite(t.x) && std::isfinite(t.y) && t.x >= -1e-4f && t.x <= 1.0001f && t.y >= -1e-4f && t.y <= 1.0001f;
        CHECK(finite);
    }
    // keepSurface off: only the shape.
    BooleanOptions bare;
    bare.keepSurface = false;
    const Mesh s = BooleanMeshes(a, b, Mesh::BoolOp::Difference, bare);
    CHECK(!s.HasParts() && !s.HasSlots() && !s.HasUVs() && Near(Volume(s), Volume(m), 1e-6));
    // The op row: keeps parts, says what it cut.
    Mesh row = a;
    const ModelOpResult res = RunModelOp(row, "boolean", ModelOpArgs().Set("operation", "cut").With(b));
    std::printf("op row: %s\n", res.message.c_str());
    CHECK(res.ok && row.HasParts() && Near(Volume(row), Volume(m), 1e-6));
}

void SlightlyOpenInputs() {
    // A box with its top missing (two triangles gone): the winding number still knows inside from outside.
    Mesh a = Mesh::Box(2, 2, 2);
    Mesh open = a;
    open.triangles.clear();
    int dropped = 0;
    for (int t = 0; t < a.TriangleCount(); ++t) {
        const Vec3& p0 = a.vertices[(std::size_t)a.triangles[(std::size_t)t * 3]];
        const Vec3& p1 = a.vertices[(std::size_t)a.triangles[(std::size_t)t * 3 + 1]];
        const Vec3& p2 = a.vertices[(std::size_t)a.triangles[(std::size_t)t * 3 + 2]];
        if (p0.y > 0.99f && p1.y > 0.99f && p2.y > 0.99f) { ++dropped; continue; }
        for (int k = 0; k < 3; ++k) open.triangles.push_back(a.triangles[(std::size_t)t * 3 + (std::size_t)k]);
    }
    open.uvs.clear(); open.normals.clear(); open.triColors.clear(); open.polyFace.clear();
    CHECK(dropped == 2);
    const Mesh cutter = Moved(Mesh::Sphere(0.6f, 12, 16), Vec3{1.0f, -0.2f, 0.0f});
    BooleanReport r;
    const Mesh m = BooleanMeshes(cutter, open, Mesh::BoolOp::Difference, {}, &r);   // the part of the ball outside the open box
    const double half = Volume(BooleanMeshes(cutter, a, Mesh::BoolOp::Difference));
    std::printf("open input: ball minus open box %.6f, minus closed box %.6f\n", Volume(m), half);
    CHECK(r.ok && !r.inputsClosed);
    CHECK(Near(Volume(m), half, 1e-5));
}

void SelfCrossingsAreResolved() {
    // Two boxes pushed into each other in one mesh, plus a tube through a wall.
    Mesh m = BoxAt(0, 0, 0, 1, 1, 1);
    m.Combine(BoxAt(0.5f, 0.25f, 0.25f, 1.5f, 0.75f, 0.75f));
    m.Combine(Moved(Mesh::Cylinder(0.1f, 2.0f, 12), Vec3{0.2f, 0.5f, 0.2f}));
    BooleanReport r;
    const Mesh f = ResolveSelfCrossings(m, {}, &r);
    const double expect = 1.0 + 0.5 * 0.5 * 0.5 + PolygonArea(0.1, 12) * 1.0;   // the box, the part sticking out, the tube outside the box
    std::printf("self crossings: %d pairs crossed, volume %.7f expected %.7f, closed %d\n", r.crossingPairs, Volume(f), expect, (int)r.closed);
    CHECK(r.crossingPairs > 0 && r.closed && ClosedByPlace(f));
    CHECK(Near(Volume(f), expect, 1e-5));
    // Nothing crossing: the same faces back.
    BooleanReport r2;
    const Mesh g = ResolveSelfCrossings(Mesh::Sphere(1, 8, 12), {}, &r2);
    CHECK(r2.crossingPairs == 0 && Near(Volume(g), Volume(Mesh::Sphere(1, 8, 12)), 1e-6));
}

void ThreeFacesMeetingAtOnePoint() {
    // Three bars along x, y and z crossing in one mesh (a jack): every face of one bar is crossed by faces of the
    // other two, and where three faces meet the two cut lines inside a face cross each other. Those points must be
    // shared by all three faces, or a cut line is dropped and the joined surface has holes (round I: the bookshelf's
    // boards in its case, the building's walls on its base).
    const float b[3][6] = {{-1.0f, -0.2f, -0.2f, 1.0f, 0.2f, 0.2f}, {-0.15f, -1.0f, -0.18f, 0.25f, 1.0f, 0.22f}, {-0.22f, -0.17f, -1.0f, 0.18f, 0.23f, 1.0f}};
    Mesh m;
    for (const auto& x : b) m.Combine(BoxAt(x[0], x[1], x[2], x[3], x[4], x[5]));
    auto vol = [&](std::initializer_list<int> which) {   // volume of the overlap of the listed boxes
        double v = 1.0;
        for (int ax = 0; ax < 3; ++ax) {
            double lo = -1e9, hi = 1e9;
            for (int i : which) { lo = std::max(lo, (double)b[i][ax]); hi = std::min(hi, (double)b[i][ax + 3]); }
            v *= std::max(0.0, hi - lo);
        }
        return v;
    };
    const double expect = vol({0}) + vol({1}) + vol({2}) - vol({0, 1}) - vol({0, 2}) - vol({1, 2}) + vol({0, 1, 2});
    BooleanReport r;
    const Mesh f = ResolveSelfCrossings(m, {}, &r);
    std::printf("three bars: %d pairs, %d cut lines not placed, volume %.7f expected %.7f, closed %d\n", r.crossingPairs, r.skipped, Volume(f), expect, (int)r.closed);
    CHECK(r.skipped == 0 && r.closed && ClosedByPlace(f));
    CHECK(Near(Volume(f), expect, 1e-5));
}

void FasterThanTheVoxelBoolean() {
    // The old boolean sampled both models on a grid of up to 96 cells a side (detail 0.03) and rebuilt the surface
    // from it; VoxelRemesh at the same grid is that sampling for one model.
    const Mesh a = Mesh::Sphere(1.0f, 24, 32);
    const Mesh b = Moved(Mesh::Cylinder(0.4f, 3.0f, 32), Vec3{0.3f, 0, 0});
    auto ms = [](auto&& f) {
        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < 3; ++i) f();
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 3.0;
    };
    Mesh out;
    const double exactMs = ms([&] { out = BooleanMeshes(a, b, Mesh::BoolOp::Difference); });
    const double voxelMs = ms([&] { Mesh x = Mesh::VoxelRemesh(a, 0.03f, 96); Mesh y = Mesh::VoxelRemesh(b, 0.03f, 96); (void)x; (void)y; });
    const Mesh big = Mesh::Sphere(1.0f, 96, 128);
    const double bigMs = ms([&] { out = BooleanMeshes(big, b, Mesh::BoolOp::Difference); });
    std::printf("time: exact boolean %.2f ms (%d + %d faces), voxel sampling of the same two at the old grid %.2f ms; exact on %d faces %.2f ms\n",
                exactMs, a.TriangleCount(), b.TriangleCount(), voxelMs, big.TriangleCount(), bigMs);
    CHECK(exactMs < voxelMs);
}

} // namespace

int main() {
    BoxesAreExact();
    SpheresKeepTheIdentities();
    FacesInOnePlane();
    TouchingBoxes();
    CubeCutByCylinders();
    RandomPlacements();
    SurfaceDataIsCarried();
    SlightlyOpenInputs();
    SelfCrossingsAreResolved();
    ThreeFacesMeetingAtOnePoint();
    FasterThanTheVoxelBoolean();
    TEST_MAIN_RESULT();
}
