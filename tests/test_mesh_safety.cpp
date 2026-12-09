// Mesh safety: the triangle-level tools cannot corrupt a mesh, read out of range or grow without limit.
// Repeated face numbers, a bad vertex number inside a triangle, the shared triangle budget (Mesh::kMaxTriangles),
// zero or huge segment counts, Box with three sizes, and every closed shape facing outward (signed volume > 0).
// Needs only the mesh and modeling sources (no scene, no window), so it also builds on its own.
#include "test_framework.hpp"
#include "okay/Render/Mesh.hpp"
#include "okay/Modeling/Measure.hpp"
#include "okay/Modeling/PolyMesh.hpp"
#include "okay/Modeling/PolyOps.hpp"
#include <cmath>
#include <cstdio>
#include <vector>

using namespace okay;

static bool AllFinite(const Mesh& m) {
    for (const Vec3& v : m.vertices) if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z)) return false;
    return true;
}
// A triangle whose three corners are the same vertex number (what the old repeat bug left behind).
static int CollapsedTriangles(const Mesh& m) {
    int n = 0;
    for (int t = 0; t < m.TriangleCount(); ++t)
        if (m.triangles[t * 3] == m.triangles[t * 3 + 1] && m.triangles[t * 3 + 1] == m.triangles[t * 3 + 2]) ++n;
    return n;
}
static bool SameGeometry(const Mesh& a, const Mesh& b) {   // dup-allow: five-line exact compare; each test program builds on its own and they share no mesh helper header
    if (a.triangles != b.triangles || a.vertices.size() != b.vertices.size()) return false;
    for (std::size_t i = 0; i < a.vertices.size(); ++i)
        if (a.vertices[i].x != b.vertices[i].x || a.vertices[i].y != b.vertices[i].y || a.vertices[i].z != b.vertices[i].z) return false;
    return true;
}
static float Volume(const Mesh& m) { return modeling::MeasureMesh(m).volume; }

int main() {
    RUN_SUITE("mesh_safety");

    // --- A repeated face number is one face ---------------------------------------------
    {
        Mesh rep = Mesh::Cube(), once = Mesh::Cube();
        rep.ExtrudeFaces({0, 1, 0}, 0.5f);
        once.ExtrudeFaces({0, 1}, 0.5f);
        CHECK(CollapsedTriangles(rep) == 0);
        CHECK(SameGeometry(rep, once));

        rep = Mesh::Cube(); once = Mesh::Cube();
        rep.InsetFaces({0, 1, 0}, 0.3f);
        once.InsetFaces({0, 1}, 0.3f);
        CHECK(CollapsedTriangles(rep) == 0);
        CHECK(SameGeometry(rep, once));

        rep = Mesh::Cube(); once = Mesh::Cube();
        rep.ExtrudeFacesIndividual({2, 2, 3}, 0.25f);
        once.ExtrudeFacesIndividual({2, 3}, 0.25f);
        CHECK(SameGeometry(rep, once));
        rep = Mesh::Cube(); once = Mesh::Cube();
        rep.InsetFacesIndividual({2, 2, 3}, 0.25f);
        once.InsetFacesIndividual({2, 3}, 0.25f);
        CHECK(SameGeometry(rep, once));
    }

    // --- A triangle with a bad vertex number is skipped, never read -----------------------
    // (Built with -fsanitize=address when run standalone; an out-of-range read stops the program.)
    {
        auto broken = [] {
            Mesh m = Mesh::Cube();
            m.triangles.insert(m.triangles.end(), {0, 1, 9999});     // triangle 12
            m.triangles.insert(m.triangles.end(), {-5, 2, 3});       // triangle 13
            return m;
        };
        const std::vector<int> pick = {0, 12, 13, -1, 400};          // good, bad vertex numbers, bad triangle numbers
        { Mesh m = broken(); m.ExtrudeFaces(pick, 0.5f);            CHECK(AllFinite(m)); CHECK(m.triangles[36] == 0 && m.triangles[38] == 9999); }
        { Mesh m = broken(); m.InsetFaces(pick, 0.3f);              CHECK(AllFinite(m)); CHECK(m.triangles[36] == 0 && m.triangles[38] == 9999); }
        { Mesh m = broken(); m.ExtrudeFacesIndividual(pick, 0.5f);  CHECK(AllFinite(m)); }
        { Mesh m = broken(); m.InsetFacesIndividual(pick, 0.3f);    CHECK(AllFinite(m)); }
        { Mesh m = broken(); const int before = m.TriangleCount(); m.Subdivide(); CHECK(AllFinite(m)); CHECK(m.TriangleCount() > before); }
        { Mesh m = broken(); m.SubdivideFaces(pick);                CHECK(AllFinite(m)); CHECK(m.TriangleCount() == 14 + 3); }
        { Mesh m = broken(); m.PokeFaces(pick, 0.2f);               CHECK(AllFinite(m)); CHECK(m.TriangleCount() == 14 + 2); }
        // Only bad numbers picked: nothing changes.
        { Mesh m = broken(); const Mesh was = m; m.ExtrudeFaces({12, 13, 99}, 0.5f); CHECK(SameGeometry(m, was)); }
        { Mesh m = broken(); const Mesh was = m; m.InsetFaces({12, 13, 99}, 0.5f);   CHECK(SameGeometry(m, was)); }
    }

    // --- One shared triangle budget -------------------------------------------------------
    {
        CHECK(Mesh::kMaxTriangles == 1500000);
        CHECK(!Mesh::WouldExceedBudget(1500000));
        CHECK(Mesh::WouldExceedBudget(1500001));
        CHECK(Mesh::WouldExceedBudget(-1));                          // a count that overflowed is over the budget too

        // Subdivide until it refuses: 12 * 4^8 = 786,432 fits, the ninth round (3,145,728) does not.
        Mesh m = Mesh::Cube();
        int rounds = 0;
        while (rounds < 20 && m.Subdivide()) { ++rounds; CHECK(m.TriangleCount() <= Mesh::kMaxTriangles); }
        CHECK(rounds == 8);
        CHECK(m.TriangleCount() == 786432);
        const std::size_t verts = m.vertices.size();
        CHECK(!m.Subdivide());                                       // refused ...
        CHECK(m.TriangleCount() == 786432 && m.vertices.size() == verts);   // ... and unchanged
        CHECK(!m.SubdivideSmooth(1));
        CHECK(m.TriangleCount() == 786432 && m.vertices.size() == verts);
        CHECK(!m.Array(2, Vec3{1, 0, 0}));                           // 2 copies would be 1,572,864
        CHECK(m.TriangleCount() == 786432 && m.vertices.size() == verts);

        std::vector<int> all((std::size_t)m.TriangleCount());
        for (std::size_t i = 0; i < all.size(); ++i) all[i] = (int)i;
        m.SubdivideFaces(all);                                       // every face picked is the same growth as Subdivide
        CHECK(m.TriangleCount() == 786432 && m.vertices.size() == verts);
        m.PokeFaces(all);                                            // 3 times the triangles: also over
        CHECK(m.TriangleCount() == 786432 && m.vertices.size() == verts);

        Mesh c = Mesh::Cube();
        CHECK(!c.Array(2000000000, Vec3{1, 0, 0}));
        CHECK(c.TriangleCount() == 12);
        CHECK(c.Array(3, Vec3{2, 0, 0}));
        CHECK(c.TriangleCount() == 36);
        Mesh s = Mesh::Cube();
        CHECK(s.SubdivideSmooth(2));
        CHECK(s.TriangleCount() == 12 * 16);
    }

    // --- Segment counts of 0, below 0 or huge ---------------------------------------------
    {
        const Mesh shapes[] = {
            Mesh::Sphere(0.5f, 0, 0), Mesh::Sphere(0.5f, -3, 1), Mesh::Sphere(0.5f, 1000000, 1000000),
            Mesh::Cylinder(0.5f, 1.0f, 0), Mesh::Cylinder(0.5f, 1.0f, 2000000000),
            Mesh::Cone(0.5f, 1.0f, 0), Mesh::Cone(0.5f, 1.0f, 2000000000),
            Mesh::Torus(0.5f, 0.2f, 0, 0), Mesh::Torus(0.5f, 0.2f, 1000000, 1000000),
            Mesh::Tube(0.5f, 0.3f, 1.0f, 0), Mesh::Tube(0.5f, 0.3f, 1.0f, 2000000000),
            Mesh::Capsule(0.5f, 1.0f, 0, 0), Mesh::Capsule(0.5f, 1.0f, 1000000, 1000000),
            Mesh::Hemisphere(0.5f, 0, 0), Mesh::Hemisphere(0.5f, 1000000, 1000000),
            Mesh::Icosphere(0.5f, 20), Mesh::Icosphere(0.5f, -4),
        };
        for (const Mesh& m : shapes) {
            CHECK(AllFinite(m));
            CHECK(m.TriangleCount() > 0);
            CHECK(m.TriangleCount() <= Mesh::kMaxTriangles);
            CHECK(Volume(m) > 0.0f);
        }
        // The smallest allowed counts give the smallest real shape, not an empty or flat one.
        CHECK(Mesh::Cylinder(0.5f, 1.0f, 0).TriangleCount() == Mesh::Cylinder(0.5f, 1.0f, 3).TriangleCount());
        CHECK(Mesh::Sphere(0.5f, 0, 0).TriangleCount() == Mesh::Sphere(0.5f, 2, 3).TriangleCount());
        // Ordinary counts are untouched.
        CHECK(Mesh::Sphere(0.5f, 8, 12).TriangleCount() == 8 * 12 * 2);
        CHECK(Mesh::Icosphere(0.5f, 2).TriangleCount() == 320);
    }

    // --- Box with three sizes; Cube is a Box ----------------------------------------------
    {
        const Mesh b = Mesh::Box(2.0f, 3.0f, 4.0f);
        const modeling::Measurement mm = modeling::MeasureMesh(b);
        CHECK(mm.size.x == 2.0f && mm.size.y == 3.0f && mm.size.z == 4.0f);
        CHECK(b.vertices.size() == 8 && b.TriangleCount() == 12);
        CHECK_NEAR(mm.volume, 24.0f, 1e-4f);
        CHECK(b.name.empty());                       // not a named primitive: it is saved as it is, not rebuilt as a unit cube
        const Mesh c = Mesh::Cube(1.5f);
        CHECK(c.name == "Cube");
        CHECK(SameGeometry(c, Mesh::Box(1.5f, 1.5f, 1.5f)));
        CHECK_NEAR(Volume(c), 1.5f * 1.5f * 1.5f, 1e-4f);
        CHECK(AllFinite(Mesh::Box(std::nanf(""), -1.0f, 0.0f)));     // bad sizes fall back to 0, never NaN
    }

    // --- Every closed shape faces outward: signed volume (sum of tetrahedra to the origin) > 0
    {
        struct Named { const char* name; Mesh mesh; };
        const Named closed[] = {
            {"Cube", Mesh::Cube()}, {"Box", Mesh::Box(1, 2, 3)}, {"Sphere", Mesh::Sphere()}, {"Cylinder", Mesh::Cylinder()},
            {"Cone", Mesh::Cone()}, {"Tube", Mesh::Tube()}, {"Torus", Mesh::Torus()}, {"TorusKnot", Mesh::TorusKnot()},
            {"Capsule", Mesh::Capsule()}, {"Icosphere", Mesh::Icosphere()}, {"Prism", Mesh::Prism()},
            {"Hemisphere", Mesh::Hemisphere()}, {"Wedge", Mesh::Wedge()}, {"Pyramid", Mesh::Pyramid()},
            {"RoundedBox", Mesh::RoundedBox()}, {"Octahedron", Mesh::Octahedron()}, {"Tetrahedron", Mesh::Tetrahedron()},
            {"Bipyramid", Mesh::Bipyramid()},
        };
        for (const Named& s : closed) {
            const float v = Volume(s.mesh);
            if (!(v > 0.0f)) std::printf("  inside out: %s has signed volume %g\n", s.name, v);
            CHECK(v > 0.0f);
        }
    }

    // --- PolyOps limits ---------------------------------------------------------------------
    {
        using namespace okay::modeling;
        const PolyMesh cube = PolyMesh::FromMesh(Mesh::Cube());
        CHECK(cube.faces.size() == 6);

        // Catmull-Clark: 6 * 4^9 = 1,572,864 faces is over the budget, so the mesh comes back as it was.
        long long faces = 0;
        CHECK(CatmullClarkFits(cube, 8, &faces) && faces == 393216);
        CHECK(!CatmullClarkFits(cube, 9, &faces) && faces == 1572864);
        CHECK(!CatmullClarkFits(cube, 2000000000));
        CHECK(CatmullClark(cube, 9).faces.size() == 6);
        CHECK(CatmullClark(cube, 2000000000).faces.size() == 6);
        CHECK(CatmullClark(cube, 2).faces.size() == 96);
        CHECK(CatmullClark(cube, -3).faces.size() == 6);

        // Loop cut: the number of cuts is capped.
        PolyMesh a = cube, b = cube;
        const PolyFace& f0 = cube.faces[0];
        const int e0 = f0.verts[0], e1 = f0.verts[1];
        const EdgeList la = LoopCut(a, e0, e1, 2000000000);
        const EdgeList lb = LoopCut(b, e0, e1, kMaxLoopCuts);
        CHECK(!lb.empty());
        CHECK(a.verts.size() == b.verts.size() && a.faces.size() == b.faces.size());
        CHECK(a.faces.size() == 6 + 4 * (std::size_t)kMaxLoopCuts);

        // Split edge: t outside 0..1 stays on the edge.
        PolyMesh p = cube, q = cube;
        const int np = SplitEdge(p, e0, e1, 7.5f), nq = SplitEdge(q, e0, e1, -3.0f);
        CHECK(np >= 0 && nq >= 0);
        if (np >= 0 && nq >= 0) {
            CHECK((p.verts[np] - cube.verts[e1]).Magnitude() < 1e-6f);
            CHECK((q.verts[nq] - cube.verts[e0]).Magnitude() < 1e-6f);
        }
    }

    TEST_MAIN_RESULT();
}
