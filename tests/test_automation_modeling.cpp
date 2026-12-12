// The Modeling lane of the automation system (docs/design/automation_capabilities.md, sections M and MV): every modeling
// command added for it, run on the real editor host with no window, and the engine functions under them.
// Each check looks at the RESULT, not only that a command answered: the model passes the health check, sizes are the
// real ones, a cut box has the volume it should and is closed, baked maps have the values the geometry gives, a rig
// moves every corner. Negative checks: bad settings, missing objects, nothing to do.
// With OKAY_SHOT_DIR set, the props and results are also saved there as pictures from several sides (never in the repo).
#include "test_framework.hpp"
#include "automation_modeling_driver.hpp"

#include "AutomationEditor.hpp"
#include "okay/Automation/Automation.hpp"
#include "okay/Components/LODGroup.hpp"
#include "okay/Components/MeshRenderer.hpp"
#include "okay/Components/SkinnedMesh.hpp"
#include "okay/Core/Game.hpp"
#include "okay/Core/Json.hpp"
#include "okay/Core/Log.hpp"
#include "okay/Core/Time.hpp"
#include "okay/Modeling/Bake.hpp"
#include "okay/Modeling/GuidedRig.hpp"
#include "okay/Modeling/Measure.hpp"
#include "okay/Modeling/MeshDescribe.hpp"
#include "okay/Modeling/ModelOps.hpp"
#include "okay/Modeling/ModelViews.hpp"
#include "okay/Physics/Collider3D.hpp"
#include "okay/Physics/ColliderShapes3D.hpp"

#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <string>

namespace fs = std::filesystem;
using namespace okay;
using namespace okay::modeling;
using automation::Result;
using json::Value;
namespace mc = oked::automation::modelcmd;
namespace code = okay::automation::code;

namespace {

using modeltest::Closed;
using modeltest::Driver;
using modeltest::J;
using modeltest::Op;
using modeltest::ShotDir;
using modeltest::SizeOf;
using modeltest::Volume;

// The corners of `m` at a place (every copy).
std::vector<int> CornersAt(const Mesh& m, const Vec3& p) {
    std::vector<int> out;
    for (std::size_t i = 0; i < m.vertices.size(); ++i) if ((m.vertices[i] - p).Magnitude() < 1e-4f) out.push_back((int)i);
    return out;
}
// An edge of `m` (as two vertex numbers of one triangle) between two places.
std::pair<int, int> EdgeAt(const Mesh& m, const Vec3& a, const Vec3& b) {
    for (int t = 0; t < m.TriangleCount(); ++t)
        for (int k = 0; k < 3; ++k) {
            const int i = m.triangles[(std::size_t)t * 3 + k], j = m.triangles[(std::size_t)t * 3 + (k + 1) % 3];
            if ((m.vertices[(std::size_t)i] - a).Magnitude() < 1e-4f && (m.vertices[(std::size_t)j] - b).Magnitude() < 1e-4f) return {i, j};
        }
    return {-1, -1};
}
// A 1-cube spoiled three ways: a bottom triangle doubled, a +x triangle turned over, the top deleted (a hole).
void Spoil(Mesh& m) {
    const std::vector<int> bottom = SelectByNormal(m, Vec3{0, -1, 0}, 5.0f), side = SelectByNormal(m, Vec3{1, 0, 0}, 5.0f);
    CHECK(!bottom.empty() && !side.empty());
    if (bottom.empty() || side.empty()) return;
    m.DuplicateFaces({bottom[0]});
    m.FlipFaces({side[0]});
    m.DeleteFaces(SelectByNormal(m, Vec3{0, 1, 0}, 5.0f));
}


// ---- Engine: the new operations of the one table ----------------------------------------------------------------------

void ElementEditing() {
    RUN_SUITE("Corners, edges and faces one at a time: the surface stays closed, sizes are exact");
    {   // Move one corner of a 1 x 1 x 1 box up by 0.25: every copy moves, the box stays closed, its top corner is higher.
        Mesh m = Mesh::Cube(1.0f);
        ModelOpSelection sel;
        const std::size_t copies = CornersAt(m, Vec3{0.5f, 0.5f, 0.5f}).size();
        sel.corners = {CornersAt(m, Vec3{0.5f, 0.5f, 0.5f})[0]};
        const ModelOpResult r = Op(m, "move_corners", ModelOpArgs().Set("x", 0.0).Set("y", 0.25).Set("z", 0.0), sel);
        CHECK(r.ok && r.changed && Closed(m));
        CHECK(CornersAt(m, Vec3{0.5f, 0.75f, 0.5f}).size() == copies && CornersAt(m, Vec3{0.5f, 0.5f, 0.5f}).empty());
        CHECK_NEAR(SizeOf(m).y, 1.25f, 1e-5f);
        CHECK(CheckMesh(m).ok);
    }
    {   // Merge the four top corners into one at their middle: a pyramid of height 1 on a 1 x 1 base, volume 1/3.
        Mesh m = Mesh::Cube(1.0f);
        ModelOpSelection sel;
        for (float x : {-0.5f, 0.5f}) for (float z : {-0.5f, 0.5f}) sel.corners.push_back(CornersAt(m, Vec3{x, 0.5f, z})[0]);
        const ModelOpResult r = Op(m, "merge_corners", ModelOpArgs(), sel);
        CHECK(r.ok && r.changed && Closed(m));
        CHECK_NEAR(Volume(m), 1.0f / 3.0f, 1e-4f);
        CHECK(CheckMesh(m).ok);
        Mesh one = Mesh::Cube(1.0f);
        ModelOpSelection single;
        single.corners = {0};
        const ModelOpResult same = Op(one, "merge_corners", ModelOpArgs(), single);
        CHECK(same.ok && !same.changed);   // one corner: nothing to merge, said so
    }
    {   // Split a top edge, then pull the new corner up: a roof ridge. Still closed, more corners.
        Mesh m = Mesh::Cube(1.0f);
        ModelOpSelection sel;
        sel.edges = {EdgeAt(m, Vec3{-0.5f, 0.5f, 0.5f}, Vec3{0.5f, 0.5f, 0.5f})};
        if (sel.edges[0].first < 0) sel.edges = {EdgeAt(m, Vec3{0.5f, 0.5f, 0.5f}, Vec3{-0.5f, 0.5f, 0.5f})};
        CHECK(sel.edges[0].first >= 0);
        const ModelOpResult r = Op(m, "split_edges", ModelOpArgs(), sel);
        CHECK(r.ok && r.changed && Closed(m) && CornersAt(m, Vec3{0, 0.5f, 0.5f}).size() >= 1);
        CHECK_NEAR(Volume(m), 1.0f, 1e-4f);
        ModelOpSelection none;
        none.edges = {{0, 0}};
        Mesh c = Mesh::Cube(1.0f);
        CHECK(!Op(c, "split_edges", ModelOpArgs(), none).ok);   // the same corner twice is no edge
    }
    {   // Collapse a top edge: a wedge-like shape, closed, volume between 0.5 and 1.
        Mesh m = Mesh::Cube(1.0f);
        ModelOpSelection sel;
        sel.edges = {EdgeAt(m, Vec3{-0.5f, 0.5f, 0.5f}, Vec3{0.5f, 0.5f, 0.5f})};
        if (sel.edges[0].first < 0) sel.edges = {EdgeAt(m, Vec3{0.5f, 0.5f, 0.5f}, Vec3{-0.5f, 0.5f, 0.5f})};
        const ModelOpResult r = Op(m, "collapse_edges", ModelOpArgs(), sel);
        CHECK(r.ok && r.changed && Closed(m));
        CHECK(Volume(m) > 0.5f && Volume(m) < 1.0f);
    }
    {   // Poke the top: 2 triangles become 6, the top rises by the height in the middle only.
        Mesh m = Mesh::Cube(1.0f);
        ModelOpSelection sel;
        sel.faces = SelectByNormal(m, Vec3{0, 1, 0}, 5.0f);
        const ModelOpResult r = Op(m, "poke", ModelOpArgs().Set("height", 0.3), sel);
        CHECK(r.ok && m.TriangleCount() == 16 && Closed(m));
        CHECK_NEAR(SizeOf(m).y, 1.3f, 1e-4f);
    }
}

void SurfaceOps() {
    RUN_SUITE("Smooth subdivision, sculpt, cut in two, simplify, rebuild, fill holes, faces out, pack");
    {   // Catmull-Clark on a cube: 24 four-sided faces, closed, rounder (smaller than the cube, bigger than its ball).
        Mesh m = Mesh::Cube(1.0f);
        const ModelOpResult r = Op(m, "subdivide_surface", ModelOpArgs().Set("levels", 1));
        CHECK(r.ok && Closed(m) && m.TriangleCount() == 48);
        CHECK(Volume(m) < 1.0f && Volume(m) > 0.4f);
        Mesh big = Mesh::Sphere(0.5f, 32, 48);
        CHECK(!Op(big, "subdivide_surface", ModelOpArgs().Set("levels", 4)).ok || big.TriangleCount() <= (int)Mesh::kMaxTriangles);
    }
    {   // Inflate a sphere at its top: the volume grows, nothing else breaks; a brush far away moves nothing.
        Mesh m = Mesh::Sphere(0.5f, 16, 24);
        const float before = Volume(m);
        const ModelOpResult r = Op(m, "sculpt", ModelOpArgs().Set("mode", "inflate").Set("centre_y", 0.5).Set("radius", 0.4).Set("strength", 0.1));
        CHECK(r.ok && r.changed && Volume(m) > before && SizeOf(m).y > 1.0f);
        Mesh far = Mesh::Sphere(0.5f, 16, 24);
        const ModelOpResult none = Op(far, "sculpt", ModelOpArgs().Set("centre_y", 50.0).Set("radius", 0.4));
        CHECK(none.ok && none.message.find("No corner") != std::string::npos && far.vertices == Mesh::Sphere(0.5f, 16, 24).vertices);
        Mesh sym = Mesh::Sphere(0.5f, 16, 24);
        CHECK(Op(sym, "sculpt", ModelOpArgs().Set("mode", "grab").Set("centre_x", 0.4).Set("centre_y", 0.0).Set("radius", 0.3).Set("strength", 0.1).Set("dir_x", 1.0).Set("dir_y", 0.0).Set("mirror", "on")).ok);
        Vec3 lo, hi;
        sym.Bounds(lo, hi);
        CHECK_NEAR(hi.x, -lo.x, 1e-4f);   // the mirror stroke keeps it symmetric
    }
    {   // Cut a 1-cube in two with a cap: a closed half of volume 0.5; without the cap it is open.
        Mesh m = Mesh::Cube(1.0f);
        CHECK(Op(m, "bisect", ModelOpArgs().Set("axis", "y").Set("position", 0.0)).ok && Closed(m));
        CHECK_NEAR(Volume(m), 0.5f, 1e-4f);
        Mesh open = Mesh::Cube(1.0f);
        CHECK(Op(open, "bisect", ModelOpArgs().Set("cap", "off")).ok && !Closed(open));
        Mesh gone = Mesh::Cube(1.0f);
        CHECK(!Op(gone, "bisect", ModelOpArgs().Set("position", 5.0)).ok && gone.TriangleCount() == 12);   // nothing on that side: refused, unchanged
    }
    {   // Simplify a dense sphere to a quarter: fewer triangles, still closed, volume within 3%.
        Mesh m = Mesh::Sphere(0.5f, 24, 32);
        m.WeldVertices();
        const int before = m.TriangleCount();
        const float vol = Volume(m);
        const ModelOpResult r = Op(m, "simplify", ModelOpArgs().Set("keep", 0.25));
        CHECK(r.ok && m.TriangleCount() <= before / 3 && Closed(m));
        CHECK(std::fabs(Volume(m) - vol) < vol * 0.03f);
        Mesh t = Mesh::Sphere(0.5f, 24, 32);
        t.WeldVertices();
        CHECK(Op(t, "simplify", ModelOpArgs().Set("triangles", 200)).ok && t.TriangleCount() <= 200);
        CHECK(FindModelOp("decimate") == FindModelOp("simplify"));
    }
    {   // Rebuild: as four-sided faces, and from blocks (closes an open box).
        Mesh m = Mesh::Sphere(0.5f, 16, 24);
        const ModelOpResult q = Op(m, "quad_remesh", ModelOpArgs().Set("faces", 200));
        CHECK(q.ok && m.TriangleCount() > 100 && CheckMesh(m).Find("flipped_neighbours")->passed);
        Mesh open = Mesh::Cube(1.0f);
        open.DeleteFaces(SelectByNormal(open, Vec3{0, 1, 0}, 5.0f));
        CHECK(!Closed(open));
        CHECK(Op(open, "voxel_remesh", ModelOpArgs().Set("size", 0.1)).ok && Closed(open));
    }
    {   // Fill the hole of an open box and turn an inside-out one around.
        Mesh m = Mesh::Cube(1.0f);
        m.DeleteFaces(SelectByNormal(m, Vec3{0, 1, 0}, 5.0f));
        const ModelOpResult r = Op(m, "fill_holes");
        CHECK(r.ok && Closed(m) && r.message.find("1 hole") != std::string::npos);
        CHECK_NEAR(Volume(m), 1.0f, 1e-4f);
        Mesh inv = Mesh::Cube(1.0f);
        inv.FlipNormals();
        CHECK(Volume(inv) < 0);
        CHECK(Op(inv, "face_out").ok && Volume(inv) > 0);
    }
    {   // Pack: a model with no wrap is unwrapped first; every UV ends inside the picture square, and the wrap is even.
        Mesh m = Mesh::Box(2.0f, 1.0f, 0.5f);
        const ModelOpResult r = Op(m, "pack_uvs");
        CHECK(r.ok && (m.HasUVs() || m.HasCornerUVs()) && r.message.find("unwrapped first") != std::string::npos);
        bool inside = true;
        for (const Vec2& uv : m.HasUVs() ? m.uvs : m.cornerUVs) inside = inside && uv.x >= -1e-4f && uv.x <= 1.0001f && uv.y >= -1e-4f && uv.y <= 1.0001f;
        CHECK(inside);
        const MeshCheckReport rep = CheckMesh(m);
        CHECK(rep.hasUvs && rep.Find("uv_stretch")->passed && rep.uvAngleError < 5.0f);
        if (!rep.Find("uv_stretch")->passed) std::printf("  pack: %s\n", rep.Find("uv_stretch")->message.c_str());
    }
}

// ---- Engine: the health check's new rows and repair -------------------------------------------------------------------

void CheckAndRepair() {
    RUN_SUITE("Health check: overlapping faces, flipped neighbours, picture-wrap stretch; repair fixes what it can");
    Mesh box = Mesh::Cube(1.0f);
    box.ProjectUVBox(1.0f);
    MeshCheckReport ok = CheckMesh(box);
    CHECK(ok.ok && ok.checks.size() == 12 && ok.Find("overlapping_faces") && ok.Find("flipped_neighbours") && ok.Find("uv_stretch"));
    CHECK(ok.overlappingFaces == 0 && ok.flippedNeighbours == 0 && ok.stretchedUvFaces == 0 && ok.hasUvs);

    {   // A doubled triangle: two overlap, the row fails and names them.
        Mesh m = Mesh::Cube(1.0f);
        m.DuplicateFaces({0});
        const MeshCheckReport r = CheckMesh(m);
        CHECK(!r.ok && r.overlappingFaces == 2 && !r.Find("overlapping_faces")->passed);
    }
    {   // Two triangles in one plane that overlap by half without sharing corners.
        Mesh m;
        m.vertices = {{0, 0, 0}, {2, 0, 0}, {0, 2, 0}, {1, 0, 0}, {3, 0, 0}, {1, 2, 0}};
        m.triangles = {0, 1, 2, 3, 4, 5};
        CHECK(CheckMesh(m).overlappingFaces == 2);
        Mesh touching;   // sharing only an edge is not an overlap
        touching.vertices = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {1, 1, 0}};
        touching.triangles = {0, 1, 2, 1, 3, 2};
        CHECK(CheckMesh(touching).overlappingFaces == 0);
    }
    {   // One triangle turned over against its neighbours: its three edges are flipped.
        Mesh m = Mesh::Cube(1.0f);
        m.FlipFaces({0});
        const MeshCheckReport r = CheckMesh(m);
        CHECK(!r.ok && r.flippedNeighbours == 3 && !r.Find("flipped_neighbours")->sampleFaces.empty());
    }
    {   // A stretched wrap: one triangle squeezed into a sliver of the picture.
        Mesh m = Mesh::Cube(1.0f);
        m.ProjectUVBox(1.0f);
        if (m.HasCornerUVs()) { m.cornerUVs[0] = m.cornerUVs[1]; m.cornerUVs[0].x += 1e-4f; }
        else { m.uvs[(std::size_t)m.triangles[0]] = m.uvs[(std::size_t)m.triangles[1]]; m.uvs[(std::size_t)m.triangles[0]].x += 1e-4f; }
        const MeshCheckReport r = CheckMesh(m);
        CHECK(!r.ok && r.stretchedUvFaces >= 1 && !r.Find("uv_stretch")->passed);
        const MeshCheckReport plain = CheckMesh(Mesh::Cube(1.0f));
        CHECK(plain.Find("uv_stretch")->passed && !plain.hasUvs);   // no wrap: nothing to judge
    }
    {   // Repair: a box with a hole, a doubled face and a flipped face comes out sound.
        Mesh m = Mesh::Cube(1.0f);
        Spoil(m);
        const MeshRepairReport rep = RepairMesh(m);
        CHECK(!rep.before.ok && rep.after.ok && rep.left.empty() && !rep.done.empty());
        CHECK(rep.removedOverlaps == 1 && rep.filledHoles >= 1 && Closed(m));
        CHECK_NEAR(Volume(m), 1.0f, 1e-4f);
        Mesh bad;
        bad.vertices = {{0, 0, 0}};
        bad.triangles = {0, 0, 5};
        const MeshRepairReport no = RepairMesh(bad);
        CHECK(!no.after.ok && !no.left.empty() && bad.triangles.size() == 3);   // damaged numbers: left alone, said so
    }
}

// ---- Engine: baking ---------------------------------------------------------------------------------------------------

void Baking() {
    RUN_SUITE("Baking: a model baked from itself is flat, a bump shows in the normal and height maps, a box on a floor is dark at the foot");
    // A flat 1 x 1 plane with a picture wrap, facing +y.
    Mesh low = Mesh::Grid(1.0f, 1.0f, 1, 1);
    low.ProjectUVPlanar(1, 1.0f);   // the picture laid straight down onto it
    CHECK(low.HasUVs() || low.HasCornerUVs());
    BakeOptions opt;
    opt.size = 32;
    opt.aoRays = 16;
    {   // From itself: every texel faces straight out (0.5, 0.5, 1), height 0.5, AO 1 (nothing above a lone plane).
        const BakeResult r = BakeTextures(low, nullptr, BakeNormal | BakeDisplacement | BakeAO, opt);
        CHECK(r.ok && r.texelsUsed > 32 * 32 * 0.9 && r.normal.Valid() && r.ao.Valid());
        const Color n = r.normal.GetPixel(16, 16);
        CHECK_NEAR(n.r, 0.5f, 0.02f); CHECK_NEAR(n.g, 0.5f, 0.02f); CHECK_NEAR(n.b, 1.0f, 0.02f);
        CHECK_NEAR(r.displacement.GetPixel(16, 16).r, 0.5f, 0.01f);
        CHECK_NEAR(r.meanAO, 1.0f, 1e-4f);
    }
    {   // From a detailed copy with a raised square in the middle (0.05 high): the middle is higher in the height map than
        // the edge, and a slope texel of the bump's side faces away from straight out.
        Mesh high = Mesh::Grid(1.0f, 1.0f, 40, 40);
        for (Vec3& p : high.vertices) {
            const float d = std::sqrt(p.x * p.x + p.z * p.z);
            p.y += d < 0.25f ? 0.05f * (0.5f + 0.5f * std::cos(d / 0.25f * 3.14159265f)) : 0.0f;
        }
        high.ComputeSmoothNormals();
        BakeOptions far = opt;
        far.cage = 0.1f;   // the rays must start above the bump's top (0.05)
        const BakeResult r = BakeTextures(low, &high, BakeNormal | BakeDisplacement, far);
        CHECK(r.ok && r.texelsMissed == 0);
        CHECK_NEAR(r.displacementRange, 0.05f, 0.005f);
        const float mid = r.displacement.GetPixel(16, 16).r, edge = r.displacement.GetPixel(1, 1).r;
        CHECK(mid > 0.9f && std::fabs(edge - 0.5f) < 0.02f);
        float tilt = 0;
        for (int x = 0; x < 32; ++x) tilt = std::max(tilt, std::fabs(r.normal.GetPixel(x, 16).r - 0.5f));
        CHECK(tilt > 0.05f);
        const BakeResult none = BakeTextures(Mesh::Cube(1.0f), &high, BakeNormal, opt);
        CHECK(!none.ok && none.error.find("picture wrap") != std::string::npos);
        CHECK(!BakeTextures(low, &high, 0, opt).ok);
    }
    {   // AO into vertex colours: a 1-cube standing on a wide floor is darker at its foot than at its top.
        Mesh cube = Mesh::Cube(1.0f);
        Mesh floor = Mesh::Grid(10.0f, 10.0f, 1, 1);
        for (Vec3& p : floor.vertices) p.y = -0.5f;
        const float mean = BakeVertexAO(cube, 64, 1.0f, {&floor});
        CHECK(cube.HasVertexColors() && mean < 1.0f && mean > 0.3f);
        float foot = 0, top = 0;
        int nf = 0, nt = 0;
        for (int t = 0; t < cube.TriangleCount(); ++t) {   // the corners of the side faces only
            const int* v = &cube.triangles[(std::size_t)t * 3];
            const Vec3 n = Vec3::Cross(cube.vertices[(std::size_t)v[1]] - cube.vertices[(std::size_t)v[0]], cube.vertices[(std::size_t)v[2]] - cube.vertices[(std::size_t)v[0]]);
            if (std::fabs(n.y) > 0.5f * n.Magnitude()) continue;
            for (int k = 0; k < 3; ++k) {
                const std::size_t i = (std::size_t)v[k];
                if (cube.vertices[i].y < 0) { foot += cube.vertexColors[i].r; ++nf; } else { top += cube.vertexColors[i].r; ++nt; }
            }
        }
        CHECK(nf > 0 && nt > 0 && foot / nf < top / nt - 0.05f);
    }
}

// ---- Engine: views and comparing outlines -----------------------------------------------------------------------------

void ViewsAndCompare() {
    RUN_SUITE("Views from several sides and outline comparison");
    const Mesh box = Mesh::Box(2.0f, 1.0f, 0.5f);
    const ModelView front = ViewModel(box, ViewSide::Front, 42);
    CHECK_NEAR(front.worldWidth, 2.0f, 1e-5f); CHECK_NEAR(front.worldHeight, 1.0f, 1e-5f);
    CHECK(front.width == 42 && front.height == 22 && front.coveredCells == 40 * 20);
    const ModelView right = ViewModel(box, ViewSide::Right, 42);
    CHECK_NEAR(right.worldWidth, 0.5f, 1e-5f);
    const ModelView top = ViewModel(box, ViewSide::Top, 42);
    CHECK_NEAR(top.worldWidth, 2.0f, 1e-5f); CHECK_NEAR(top.worldHeight, 0.5f, 1e-5f);
    const std::string text = ViewText(front);
    CHECK(std::count(text.begin(), text.end(), '\n') == 22 && text.find('@') != std::string::npos);
    // The same outline matches itself fully; a ball against a box does not; the outline from rows of text matches.
    CHECK_NEAR(CompareSilhouettes(front, front).overlap, 1.0f, 1e-6f);
    const ModelView ball = ViewModel(Mesh::Sphere(0.5f, 24, 32), ViewSide::Front, 42);
    const SilhouetteMatch bm = CompareSilhouettes(ball, ViewModel(Mesh::Cube(1.0f), ViewSide::Front, 42));
    CHECK(bm.ok && bm.overlap > 0.7f && bm.overlap < 0.85f);   // a disc in its square covers pi/4 of it
    const ModelView rows = SilhouetteFromText({"####", "####"});
    const SilhouetteMatch rm = CompareSilhouettes(front, rows);
    CHECK(rm.ok && rm.overlap > 0.95f && std::fabs(rm.aspectReference - 2.0f) < 1e-5f && std::fabs(rm.aspectModel - 2.0f) < 0.06f);
    // A picture with a see-through background, and one with a plain background.
    Image clear(20, 10), plain(20, 10);
    clear.Fill(Color{0, 0, 0, 0});
    plain.Fill(Color{1, 1, 1, 1});
    for (int y = 2; y < 8; ++y) for (int x = 2; x < 18; ++x) { clear.SetPixel(x, y, Color{0.3f, 0.2f, 0.1f, 1}); plain.SetPixel(x, y, Color{0.1f, 0.1f, 0.1f, 1}); }
    CHECK(SilhouetteFromImage(clear).coveredCells == 16 * 6 && SilhouetteFromImage(plain).coveredCells == 16 * 6);
    CHECK(!CompareSilhouettes(front, SilhouetteFromText({})).ok);
    ViewSide s;
    CHECK(ViewSideFromName("Corner", s) && s == ViewSide::Corner && !ViewSideFromName("under", s));
}

// ---- Engine: rigging ---------------------------------------------------------------------------------------------------

void Rigging() {
    RUN_SUITE("Skeletons and weights: a chain along a pole, the humanoid fitted to a body, bad bone lists refused");
    Mesh pole = Mesh::Cylinder(0.1f, 2.0f, 12);
    CHECK(pole.SliceAxis(1, 7));   // rings along it, so every bone of the chain has corners to move
    const std::vector<guided::RigJoint> chain = guided::ChainSkeleton(pole, 4, 1);
    CHECK(chain.size() == 4 && chain[0].parent == -1 && chain[3].parent == 2 && guided::CheckSkeleton(chain).empty());
    CHECK_NEAR(chain[0].pos.y, -1.0f, 1e-5f); CHECK_NEAR(chain[3].tail.y, 1.0f, 1e-5f);
    std::vector<std::array<int, 4>> idx;
    std::vector<std::array<float, 4>> wt;
    guided::SkinVertices(pole.vertices, chain, idx, wt);
    const guided::SkinReport rep = guided::CheckSkinWeights(idx, wt, 4);
    CHECK(rep.Sound() && rep.unusedBones == 0 && rep.maxInfluences <= 3);
    std::vector<guided::RigJoint> bad = chain;
    bad[2].name = bad[1].name;
    CHECK(!guided::CheckSkeleton(bad).empty());
    bad = chain;
    bad[1].parent = 3;
    CHECK(guided::CheckSkeleton(bad).find("earlier") != std::string::npos);
    bad = chain;
    bad[0].tail = bad[0].pos;
    CHECK(!guided::CheckSkeleton(bad).empty());
    std::vector<guided::RigJoint> human;
    CHECK(guided::HumanoidSkeletonFor(Mesh::Box(0.5f, 1.8f, 0.3f), human) && human.size() == 15 && guided::CheckSkeleton(human).empty());
    CHECK(!guided::HumanoidSkeletonFor(Mesh(), human));
}

// ---- Guided templates as prop recipes: real-world sizes, and the health check ----------------------------------------

void PropRecipes() {
    RUN_SUITE("Prop recipes (guided templates): real-world sizes and the health check");
    struct Want { const char* params; const char* what; float minH, maxH; };
    // Heights in metres a person would expect (the low end and the high end).
    const Want wants[] = {
        {R"({"template":"furniture","start":"chair"})", "chair", 0.7f, 1.15f},
        {R"({"template":"furniture","start":"table"})", "table", 0.6f, 0.9f},
        {R"({"template":"container","start":"crate"})", "crate", 0.3f, 1.2f},
        {R"({"template":"container","start":"barrel"})", "barrel", 0.7f, 1.2f},
        {R"({"template":"door"})", "door", 1.8f, 2.6f},
        {R"({"template":"window"})", "window", 0.5f, 2.2f},
        {R"({"template":"stairs"})", "stairs", 0.5f, 4.0f},
        {R"({"template":"fence","seed":1})", "fence", 0.5f, 2.2f},
        {R"({"template":"tree"})", "tree", 2.0f, 25.0f},
        {R"({"template":"rock"})", "rock", 0.1f, 4.0f},
        {R"({"template":"streetlamp"})", "lamp", 2.0f, 8.0f},
        {R"({"template":"car"})", "car", 1.1f, 2.2f},
        {R"({"template":"wall"})", "wall", 1.5f, 6.0f},
    };
    for (const Want& w : wants) {
        okay::modeling::guided::Recipe design;
        Result r = mc::TemplateDesign(J(w.params), design);
        CHECK(r.ok);
        if (!r.ok) continue;
        Mesh m;
        CHECK(mc::TemplateMesh(design, m).ok);
        const Vec3 s = SizeOf(m);
        MeshCheckLimits limits;
        limits.allowOpenEdges = true;   // thin parts (leaves, glass, cloth) are open on purpose; the rest is judged
        const MeshCheckReport rep = CheckMesh(m, limits);
        const bool sizeOk = s.y >= w.minH && s.y <= w.maxH;
        std::printf("  %-7s %6.2f x %5.2f x %5.2f m, %5d triangles, open edges %d, flipped %d, overlapping %d, inside-out %d: %s\n", w.what, s.x, s.y, s.z,
                    m.TriangleCount(), rep.openEdges, rep.flippedNeighbours, rep.overlappingFaces, rep.insideOutParts, rep.Text().c_str());
        CHECK(sizeOk);
        CHECK(rep.Find("bad_vertex_numbers")->passed && rep.Find("bad_positions")->passed && rep.Find("triangle_budget")->passed);
        CHECK(rep.insideOutParts == 0 && rep.flippedNeighbours == 0);
    }
}

// ---- The commands on the editor host -----------------------------------------------------------------------------------

void Commands(Driver& d, const std::string& scratch) {
    RUN_SUITE("Commands on the editor host: repair, views, compare, boolean volume, bake, lod, collision, separate, rig, material");
    CHECK(d.Run("scene.new", R"({"template":"empty","discard":true})").ok);
    const automation::Registry& all = automation::Commands();
    for (const char* name : {"model.repair", "model.views", "model.compare", "model.bake", "model.lod", "model.collision", "model.separate", "model.rig", "model.material"})
        CHECK(all.Find(name) != nullptr);

    // A 1 x 1 x 1 box with a doubled and a flipped face and a hole; model.check fails it, model.repair mends it, undo brings it back.
    CHECK(d.Run("model.shape", R"({"kind":"box","name":"Crate","position":{"x":0,"y":0.5,"z":0}})").ok);
    Mesh* crate = d.MeshOf("Crate");
    CHECK(crate != nullptr);
    if (!crate) return;
    Spoil(*crate);
    Result r = d.Run("model.check", R"({"object":"Crate"})");
    CHECK(r.ok && !r.data.Get("ok")->boolean && r.data.Get("checks")->array.size() == 12);
    const int depth = d.ed.UndoDepth();
    r = d.Run("model.repair", R"({"object":"Crate"})");
    CHECK(r.ok && r.data.Get("changed")->boolean && !r.data.Get("okBefore")->boolean && r.data.Get("okAfter")->boolean && r.data.Get("left")->array.empty());
    // (The spoiling above went round the editor, so the editor records it as a step of its own first.)
    CHECK(d.ed.UndoDepth() > depth);
    CHECK(CheckMesh(*d.MeshOf("Crate")).ok);
    if (!CheckMesh(*d.MeshOf("Crate")).ok) std::printf("  crate after repair: %s\n", CheckMesh(*d.MeshOf("Crate")).Text().c_str());
    CHECK_NEAR(Volume(*d.MeshOf("Crate")), 1.0f, 1e-4f);
    r = d.Run("model.repair", R"({"object":"Crate"})");
    CHECK(r.ok && !r.data.Get("changed")->boolean);   // nothing left to fix
    CHECK(d.Run("undo.undo").ok && !CheckMesh(*d.MeshOf("Crate")).ok);   // one Undo brings the spoiled model back
    CHECK(d.Run("undo.redo").ok && CheckMesh(*d.MeshOf("Crate")).ok);
    CHECK(!d.Run("model.repair", R"({"object":"Nobody"})").ok);

    // A boolean through model.apply: a 1-cube minus a 1-cube moved by half along x leaves half the volume, closed.
    CHECK(d.Run("model.shape", R"({"kind":"box","name":"Block","position":{"x":10,"y":0,"z":0}})").ok);
    CHECK(d.Run("model.shape", R"({"kind":"box","name":"Cutter","position":{"x":10.5,"y":0,"z":0}})").ok);
    r = d.Run("model.apply", R"({"object":"Block","op":"boolean","other":"Cutter","args":{"operation":"cut"}})");
    CHECK(r.ok && r.data.Get("problems")->array.empty());
    CHECK(Closed(*d.MeshOf("Block")));
    CHECK_NEAR(Volume(*d.MeshOf("Block")), 0.5f, 1e-5f);   // exact: the faces are cut, not rebuilt from blocks
    r = d.Run("model.apply", R"({"object":"Block","op":"boolean","other":"Nobody"})");
    CHECK(!r.ok);
    // model.cut with a shape made for the cut: a bolt hole through a plate, its walls in the part named for it.
    CHECK(d.Run("model.shape", R"({"kind":"box","width":1,"height":0.2,"depth":1,"name":"Plate","position":{"x":20,"y":0,"z":0}})").ok);
    // (a 1 x 0.2 x 1 box's sides already have a stretched picture wrap: only that row may be listed, before and after)
    auto onlyStretch = [](const okay::json::Value* problems) {
        if (!problems) return false;
        for (const okay::json::Value& p : problems->array) if (!p.Get("code") || p.Get("code")->string != "uv_stretch") return false;
        return true;
    };
    r = d.Run("model.cut", R"({"object":"Plate","shape":{"kind":"cylinder","radius":0.1,"height":1,"sides":24,"position":[0.2,0,0.2]},"part":"bolt_hole"})");
    CHECK(r.ok && onlyStretch(r.data.Get("problems")));
    CHECK(Closed(*d.MeshOf("Plate")) && d.MeshOf("Plate")->FindPart("bolt_hole") >= 0);
    const double hole = 0.5 * 24 * 0.01 * std::sin(2 * 3.14159265358979 / 24) * 0.2;
    CHECK_NEAR(Volume(*d.MeshOf("Plate")), (float)(0.2 - hole), 1e-5f);
    // model.cut with another object, which is switched off afterwards; model.join of two boxes into one closed skin.
    CHECK(d.Run("model.shape", R"({"kind":"box","name":"Slot","width":0.2,"height":1,"depth":0.6,"position":{"x":19.6,"y":0,"z":0}})").ok);
    CHECK(d.Run("model.cut", R"({"object":"Plate","with":"Slot"})").ok);
    CHECK(d.ed.scene().Find("Slot") && !d.ed.scene().Find("Slot")->active);
    CHECK(d.Run("model.shape", R"({"kind":"box","name":"JoinA","position":{"x":30,"y":0,"z":0}})").ok);
    CHECK(d.Run("model.shape", R"({"kind":"box","name":"JoinB","position":{"x":30.5,"y":0.5,"z":0}})").ok);
    r = d.Run("model.join", R"({"object":"JoinA","with":["JoinB"]})");
    CHECK(r.ok && Closed(*d.MeshOf("JoinA")));
    CHECK_NEAR(Volume(*d.MeshOf("JoinA")), 1.75f, 1e-5f);
    CHECK(d.MeshOf("JoinA")->FindPart("JoinB") >= 0);
    // model.blob: a capsule body and a ball head blended into one closed solid.
    r = d.Run("model.blob", R"({"shapes":[{"kind":"capsule","position":[-0.3,0,0],"end":[0.3,0,0],"radius":0.2},{"kind":"sphere","position":[0.45,0.2,0],"radius":0.18,"smooth":0.1}],"name":"Blob1","position":{"x":40,"y":0,"z":0}})");
    CHECK(r.ok && Closed(*d.MeshOf("Blob1")));
    CHECK(!d.Run("model.blob", R"({"shapes":[{"kind":"pyramid"}]})").ok);

    // Views: real sizes across and up, outlines as text; pictures into a folder.
    CHECK(d.Run("model.shape", R"({"kind":"box","width":2,"height":1,"depth":0.5,"name":"Bench","position":{"x":-10,"y":0.5,"z":0}})").ok);
    r = d.Run("model.views", R"({"object":"Bench","sides":["front","right","top"],"cells":24})");
    CHECK(r.ok && r.data.Get("views")->array.size() == 3);
    if (r.ok) {
        const Value& f = r.data.Get("views")->array[0];
        CHECK(f.Get("side")->string == "front" && std::fabs(f.Get("across")->number - 2.0) < 1e-3 && std::fabs(f.Get("up")->number - 1.0) < 1e-3);
        CHECK(f.Get("text")->string.find('@') != std::string::npos);
        CHECK(std::fabs(r.data.Get("views")->array[1].Get("across")->number - 0.5) < 1e-3);
    }
    fs::create_directories(fs::u8path(scratch + "/views"));
    r = d.Run("model.views", "{\"object\":\"Bench\",\"sides\":[\"corner\"],\"folder\":\"" + scratch + "/views\"}");
    CHECK(r.ok && r.data.Get("files") && r.data.Get("files")->array.size() == 1 && fs::exists(fs::u8path(r.data.Get("files")->array[0].string)));
    CHECK(!d.Run("model.views", R"({"object":"Bench","sides":["under"]})").ok);
    CHECK(!d.Run("model.views", R"({"object":"Bench","cells":500})").ok);

    // Compare: the right sizes pass, a wrong one fails with the measured number; outlines from text; symmetry.
    r = d.Run("model.compare", R"({"object":"Bench","size":{"width":2,"height":1,"depth":0.5},"maxTriangles":100,"symmetric":true,
                                   "references":[{"side":"front","rows":["########","########","########","########"]}]})");
    CHECK(r.ok && r.data.Get("ok")->boolean && r.data.Get("passed")->number == 6);
    r = d.Run("model.compare", R"({"object":"Bench","size":{"height":2},"references":[{"side":"front","rows":["  ##  ","######","  ##  "]}]})");
    CHECK(r.ok && !r.data.Get("ok")->boolean && r.data.Get("failed")->number == 2);
    if (r.ok) CHECK(std::fabs(r.data.Get("constraints")->array[0].Get("measured")->number - 1.0) < 1e-3);
    CHECK(!d.Run("model.compare", R"({"object":"Bench"})").ok);   // nothing to compare
    r = d.Run("model.compare", R"({"object":"Bench","references":[{"side":"front","image":"no_such_picture.png"}]})");
    CHECK(!r.ok && r.error.code == code::NotFound);

    // Bake: ao into vertex colours with a floor; maps need a project and a picture wrap.
    CHECK(d.Run("model.shape", R"({"kind":"box","width":20,"height":0.1,"depth":20,"name":"Floor","position":{"x":0,"y":-0.05,"z":30}})").ok);
    CHECK(d.Run("model.shape", R"({"kind":"box","name":"Pillar","position":{"x":0,"y":0.5,"z":30}})").ok);
    r = d.Run("model.bake", R"({"object":"Pillar","from":"Floor","target":"vertex_colours","rays":32})");
    CHECK(r.ok && r.data.Get("meanAO")->number < 1.0 && d.MeshOf("Pillar")->HasVertexColors());
    r = d.Run("model.bake", R"({"object":"Pillar"})");
    CHECK(!r.ok && r.error.code == code::Failed);   // no picture wrap
    CHECK(d.Run("model.apply", R"({"object":"Pillar","op":"unwrap"})").ok);
    r = d.Run("model.bake", R"({"object":"Pillar","maps":["ao"],"size":32})");
    CHECK(!r.ok && r.error.code == code::Refused);   // no project to put the pictures in
    const std::string project = scratch + "/project";
    fs::create_directories(fs::u8path(project + "/Assets"));
    d.ed.setProjectDir(project);
    r = d.Run("model.bake", R"({"object":"Pillar","maps":["ao","normal"],"size":32,"rays":8})");
    CHECK(r.ok && r.data.Get("files")->array.size() == 2);
    if (r.ok) {
        GameObject* p = d.ed.scene().Find("Pillar");
        auto* mr = p ? p->GetComponent<MeshRenderer>() : nullptr;
        CHECK(mr && !mr->aoMap.empty() && !mr->normalMap.empty() && fs::exists(fs::u8path(mr->aoMap)));
    }
    CHECK(!d.Run("model.bake", R"({"object":"Pillar","maps":["shine"]})").ok);
    // Mask bakes, cuts by place and a layered material (lane E).
    r = d.Run("model.bake", R"({"object":"Pillar","maps":["curvature","thickness","ids","height"],"size":32,"rays":8})");
    CHECK(r.ok && r.data.Get("files")->array.size() == 4 && r.data.Get("maps")->array.size() == 4);
    r = d.Run("model.uv.seams", R"({"object":"Pillar"})");
    CHECK(r.ok && r.data.Get("after")->Get("stretched")->number == 0 && r.data.Get("islands")->number >= 1);
    r = d.Run("model.material", R"({"object":"Pillar","preset":"painted_metal","size":32})");
    CHECK(r.ok && r.data.Get("files")->array.size() == 4 && r.data.Get("layers")->array.size() == 3);
    if (r.ok) {
        auto* mr = d.ed.scene().Find("Pillar")->GetComponent<MeshRenderer>();
        CHECK(!mr->metallicRoughnessMap.empty() && !mr->texture.empty() && fs::exists(fs::u8path(mr->texture)));
    }
    r = d.Run("model.material", R"({"object":"Pillar","size":32,"layers":[{"name":"top","colour":{"r":1,"g":0,"b":0},"mask":{"facing":[0.5,0.9]}}]})");
    CHECK(r.ok && r.data.Get("layers")->array[0].Get("coverage")->number > 0.05);
    CHECK(!d.Run("model.material", R"({"object":"Pillar","preset":"chrome"})").ok);
    CHECK(!d.Run("model.material", R"({"object":"Pillar","layers":[{"mask":{"convex":[1]}}]})").ok);
    CHECK(!d.Run("model.material", R"({"object":"Pillar","layers":[{"shine":1}]})").ok);
    if (const char* shots = std::getenv("OKAY_SHOT_DIR")) {   // pictures of layered materials on real models (never in the repo)
        const std::string dir = std::string(shots);
        struct Look { const char* make; const char* object; const char* preset; };
        const Look looks[] = {
            {R"({"kind":"box","width":0.6,"height":0.6,"depth":0.6,"name":"LookCrate","position":{"x":40,"y":0.3,"z":0}})", "LookCrate", "worn_wood"},
            {R"({"template":"car","name":"LookCar","start":"sedan"})", "LookCar", "painted_metal"},
            {R"({"kind":"box","width":3,"height":1.5,"depth":0.4,"name":"LookWall","position":{"x":50,"y":0.75,"z":0}})", "LookWall", "stone"},
            {R"({"template":"furniture","name":"LookChair","start":"armchair"})", "LookChair", "leather"},
        };
        for (const Look& l : looks) {
            const bool shape = std::string(l.make).find("\"kind\"") != std::string::npos;
            if (!d.Run(shape ? "model.shape" : "model.template.make", l.make).ok) { CHECK(false); continue; }
            const std::string o = l.object;
            CHECK(d.Run("model.views", R"({"object":")" + o + R"(","sides":["corner"],"text":false,"pixels":640,"folder":")" + dir + "/" + o + R"(_before"})").ok);
            CHECK(d.Run("model.uv.seams", R"({"object":")" + o + R"("})").ok);
            const auto m = d.Run("model.material", R"({"object":")" + o + R"(","preset":")" + l.preset + R"(","size":1024})");
            CHECK(m.ok);
            CHECK(d.Run("model.views", R"({"object":")" + o + R"(","sides":["front","corner"],"text":false,"pixels":640,"folder":")" + dir + "/" + o + R"(_after"})").ok);
        }
    }

    // LODs: four levels by default, each with fewer triangles and sound; a bad list is refused.
    CHECK(d.Run("model.shape", R"({"kind":"sphere","radius":0.5,"sides":32,"rings":24,"name":"Ball","position":{"x":0,"y":0.5,"z":-10}})").ok);
    r = d.Run("model.lod", R"({"object":"Ball"})");
    CHECK(r.ok && r.data.Get("levels")->array.size() == 4);
    if (r.ok) {
        double last = 1e30;
        for (const Value& l : r.data.Get("levels")->array) { CHECK(l.Get("triangles")->number < last + 0.5 && l.Get("sound")->boolean); last = l.Get("triangles")->number; }
        GameObject* b = d.ed.scene().Find("Ball");
        CHECK(b && b->GetComponent<LODGroup>() && b->GetComponent<LODGroup>()->lodMeshes.size() == 3);
    }
    CHECK(d.Run("model.lod", R"({"object":"Ball","ratios":[1,0.3]})").ok);
    CHECK(!d.Run("model.lod", R"({"object":"Ball","ratios":[0.5,1]})").ok);

    // Collision: each kind, and how tight it is.
    const char* kinds[] = {"box", "sphere", "capsule", "convex", "mesh", "parts"};
    for (const char* k : kinds) {
        r = d.Run("model.collision", std::string("{\"object\":\"Ball\",\"kind\":\"") + k + "\"}");
        CHECK(r.ok && r.data.Get("colliders")->number == 1);
        // A wrap kept to 64 corners sits a little inside the ball; every other shape holds the whole ball.
        const double lowest = std::string(k) == "convex" ? 0.85 : 0.95;
        if (r.ok && std::string(k) != "mesh") CHECK(r.data.Get("fit")->number >= lowest && r.data.Get("fit")->number < 2.2);
    }
    GameObject* ball = d.ed.scene().Find("Ball");
    CHECK(ball && ball->GetComponent<CompoundCollider3D>() && ball->GetComponents<Collider3D>().size() == 1);
    r = d.Run("model.collision", R"({"object":"Ball","kind":"convex"})");
    CHECK(r.ok && r.data.Get("fit")->number < 1.1);   // a wrap around a ball is nearly the ball
    CHECK(!d.Run("model.collision", R"({"object":"Ball","kind":"blob"})").ok);

    // Separate: the parts of a table become objects of their own; picked faces too.
    CHECK(d.Run("model.template.make", R"({"template":"furniture","start":"table","name":"Table","position":{"x":5,"y":0,"z":5}})").ok);
    const int tableTris = d.MeshOf("Table") ? d.MeshOf("Table")->TriangleCount() : 0;
    r = d.Run("model.separate", R"({"object":"Table","parts":true})");
    CHECK(r.ok && r.data.Get("made")->array.size() >= 4);
    if (r.ok) {
        int sum = d.MeshOf("Table")->TriangleCount();
        for (const Value& m : r.data.Get("made")->array) sum += (int)m.Get("triangles")->number;
        CHECK(sum == tableTris);
    }
    r = d.Run("model.separate", R"({"object":"Bench","pick":{"side":"+y"},"name":"BenchTop"})");
    CHECK(r.ok && d.MeshOf("BenchTop") && d.MeshOf("BenchTop")->TriangleCount() == 2 && d.MeshOf("Bench")->TriangleCount() == 10);
    CHECK(!d.Run("model.separate", R"({"object":"Ball","parts":true})").ok);   // one part
    CHECK(!d.Run("model.separate", R"({"object":"Bench","faces":[999]})").ok);

    // Rig: a chain along a pole, a humanoid on a body-sized box, a custom bone list; every corner is weighted.
    CHECK(d.Run("model.shape", R"({"kind":"cylinder","radius":0.1,"height":2,"name":"Pole","position":{"x":-5,"y":1,"z":5}})").ok);
    CHECK(d.Run("model.apply", R"({"object":"Pole","op":"slice","args":{"axis":"y","count":7}})").ok);   // rings for the bones to bend
    r = d.Run("model.rig", R"({"object":"Pole","skeleton":"chain","count":5})");
    CHECK(r.ok && r.data.Get("sound")->boolean && r.data.Get("bones")->array.size() == 5 && r.data.Get("unusedBones")->number == 0);
    GameObject* pole = d.ed.scene().Find("Pole");
    CHECK(pole && pole->GetComponent<SkinnedMesh>() && pole->GetComponent<SkinnedMesh>()->joints.size() == 5);
    r = d.Run("model.rig", R"({"object":"Pole","skeleton":"chain","count":2})");   // again: the old bones go
    CHECK(r.ok && pole && pole->GetComponent<SkinnedMesh>()->joints.size() == 2 && !d.ed.scene().Find("bone_5"));
    CHECK(d.Run("model.shape", R"({"kind":"box","width":0.5,"height":1.8,"depth":0.3,"name":"Dummy","position":{"x":-6,"y":0.9,"z":5}})").ok);
    r = d.Run("model.rig", R"({"object":"Dummy","skeleton":"humanoid"})");
    CHECK(r.ok && r.data.Get("bones")->array.size() == 15 && r.data.Get("unweighted")->number == 0);
    r = d.Run("model.rig", R"({"object":"Dummy","skeleton":"custom","bones":[{"name":"a","parent":-1,"head":[0,-0.9,0],"tail":[0,0,0]},{"name":"b","parent":0,"head":[0,0,0],"tail":[0,0.9,0]}]})");
    CHECK(r.ok && r.data.Get("sound")->boolean && r.data.Get("bones")->array.size() == 2);
    r = d.Run("model.rig", R"({"object":"Dummy","skeleton":"custom","bones":[{"name":"a","parent":3,"head":[0,0,0],"tail":[0,1,0]}]})");
    CHECK(!r.ok && r.error.code == code::InvalidParams);
    CHECK(!d.Run("model.rig", R"({"object":"Dummy","skeleton":"chain","count":0})").ok);

    // Material: a built-in wood picture on a box with no wrap lays one on; a bad name and a bad number are refused.
    r = d.Run("model.material", R"({"object":"Crate","texture":"wood","colour":{"r":1,"g":0.9,"b":0.8},"roughness":0.7})");
    CHECK(r.ok && r.data.Get("texture")->string == "proc:wood" && r.data.Get("wrapped")->boolean);
    CHECK(d.MeshOf("Crate")->HasUVs() || d.MeshOf("Crate")->HasCornerUVs());
    CHECK(!d.Run("model.material", R"({"object":"Crate","texture":"proc:unknown"})").ok);
    CHECK(!d.Run("model.material", R"({"object":"Crate","metallic":3})").ok);
}

// Pictures of props and results from several sides, for the owner (only with OKAY_SHOT_DIR; never in the repository).
void Pictures(Driver& d) {
    const char* dir = ShotDir();
    if (!dir) return;
    RUN_SUITE("Pictures (OKAY_SHOT_DIR)");
    CHECK(d.Run("scene.new", R"({"template":"empty","discard":true})").ok);
    const char* props[][2] = {
        {"Chair", R"("template":"furniture","start":"chair")"}, {"Table", R"("template":"furniture","start":"table")"},
        {"Crate", R"("template":"container","start":"crate")"}, {"Barrel", R"("template":"container","start":"barrel")"},
        {"Door", R"("template":"door")"}, {"Window", R"("template":"window")"}, {"Stairs", R"("template":"stairs")"},
        {"Fence", R"("template":"fence","seed":1)"}, {"Tree", R"("template":"tree")"}, {"Rock", R"("template":"rock")"},
        {"Lamp", R"("template":"streetlamp")"}, {"Car", R"("template":"car")"}, {"Wall", R"("template":"wall")"},
    };
    for (const auto& p : props) {
        CHECK(d.Run("model.template.make", std::string("{") + p[1] + ",\"name\":\"" + p[0] + "\"}").ok);
        CHECK(d.Run("model.views", std::string("{\"object\":\"") + p[0] + "\",\"sides\":[\"front\",\"right\",\"top\",\"corner\"],\"text\":false,\"folder\":\"" + dir + "\"}").ok);
    }
    // Results: a cut block, a smoothed cube, a sculpted ball, a simplified ball.
    CHECK(d.Run("model.shape", R"({"kind":"box","name":"CutBlock","position":{"x":0,"y":0,"z":0}})").ok);
    CHECK(d.Run("model.shape", R"({"kind":"box","name":"CutTool","position":{"x":0.5,"y":0.5,"z":0}})").ok);
    CHECK(d.Run("model.apply", R"({"object":"CutBlock","op":"boolean","other":"CutTool","args":{"operation":"cut"}})").ok);
    CHECK(d.Run("model.shape", R"({"kind":"box","name":"SmoothCube"})").ok);
    CHECK(d.Run("model.apply", R"({"object":"SmoothCube","op":"subdivide_surface","args":{"levels":3}})").ok);
    CHECK(d.Run("model.shape", R"({"kind":"sphere","sides":48,"rings":32,"name":"SculptBall"})").ok);
    CHECK(d.Run("model.apply", R"({"object":"SculptBall","steps":[{"op":"sculpt","args":{"mode":"inflate","centre_x":0.3,"centre_y":0.3,"centre_z":0.3,"radius":0.3,"strength":0.12}},{"op":"sculpt","args":{"mode":"grab","centre_y":-0.5,"radius":0.35,"strength":0.15,"dir_y":-1}}]})").ok);
    CHECK(d.Run("model.shape", R"({"kind":"sphere","sides":48,"rings":32,"name":"LowBall"})").ok);
    CHECK(d.Run("model.apply", R"({"object":"LowBall","op":"simplify","args":{"keep":0.1}})").ok);
    for (const char* n : {"CutBlock", "SmoothCube", "SculptBall", "LowBall"})
        CHECK(d.Run("model.views", std::string("{\"object\":\"") + n + "\",\"sides\":[\"front\",\"corner\"],\"text\":false,\"folder\":\"" + dir + "\"}").ok);
}

} // namespace

int main() {
    RUN_SUITE("automation_modeling");
    Log::console = false;
    Game::Reset();
    Time::ResetForTesting();
    oked::automation::EnsureEditorCommands();
    std::error_code ec;
    const std::string scratch = (fs::temp_directory_path(ec) / ("okay_automation_modeling_" + std::to_string((long long)std::chrono::steady_clock::now().time_since_epoch().count()))).generic_string();
    fs::create_directories(fs::u8path(scratch), ec);
    ElementEditing();
    SurfaceOps();
    CheckAndRepair();
    Baking();
    ViewsAndCompare();
    Rigging();
    {
        Driver d;
        PropRecipes();
        Commands(d, scratch);
        Pictures(d);
    }
    fs::remove_all(fs::u8path(scratch), ec);
    TEST_MAIN_RESULT();
}
