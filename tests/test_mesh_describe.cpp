// Reading a model back and checking it (okay/Modeling/MeshDescribe.hpp): faces as real polygons a page at a
// time, faces picked by rule, the short summary, the health report, and the angle between two faces or two
// edges (Measure.hpp). Needs only the mesh and modeling sources, so it also builds on its own.
#include "test_framework.hpp"
#include "okay/Modeling/Measure.hpp"
#include "okay/Modeling/MeshDescribe.hpp"
#include "okay/Modeling/PositionKey.hpp"
#include <chrono>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <set>
#include <string>
#include <vector>

using namespace okay;
using namespace okay::modeling;

static bool Near(const Vec3& a, const Vec3& b, float eps = 1e-4f) { return (a - b).Magnitude() <= eps; }
static Mesh TwoCubes() { return Mesh::Combined(Mesh::Cube(), Mesh::Cube().Transformed(Vec3{1, 1, 1}, Vec3{3, 0, 0})); }
static std::vector<int> TrianglesOf(const FaceList& l, const Vec3& normal) {
    for (const FaceInfo& f : l.faces) if (Near(f.normal, normal)) return f.triangles;
    return {};
}

static void CubeIsSixFaces() {
    RUN_SUITE("describe: a cube is six four-sided faces");
    const Mesh cube = Mesh::Cube();
    const FaceList l = DescribeFaces(cube);
    CHECK(l.totalFaces == 6 && l.first == 0 && l.faces.size() == 6);
    std::set<int> seen;
    int axes = 0;
    const Vec3 six[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    for (std::size_t i = 0; i < l.faces.size(); ++i) {
        const FaceInfo& f = l.faces[i];
        CHECK(f.face == (int)i && f.corners == 4 && f.triangles.size() == 2);
        CHECK_NEAR(f.area, 1.0, 1e-5);
        CHECK(Near(f.centre, f.normal * 0.5f));                  // the middle of a side of a unit cube
        CHECK(f.slot == 0 && !f.hasColour);
        for (int t : f.triangles) { CHECK(t >= 0 && t < 12); CHECK(seen.insert(t).second); }
        for (const Vec3& n : six) if (Near(f.normal, n)) ++axes;
    }
    CHECK(seen.size() == 12 && axes == 6);
    for (const Vec3& n : six) CHECK(TrianglesOf(l, n).size() == 2);   // each axis exactly once

    // The object's scale: a 2 x 3 x 4 block has sides of 12, 8 and 6, and the normals stay unit length.
    const FaceList big = DescribeFaces(cube, 0, 50, Vec3{2, 3, 4});
    for (const FaceInfo& f : big.faces) {
        const float want = std::fabs(f.normal.x) > 0.5f ? 12.0f : std::fabs(f.normal.y) > 0.5f ? 8.0f : 6.0f;
        CHECK_NEAR(f.area, want, 1e-4);
        CHECK_NEAR(f.normal.Magnitude(), 1.0, 1e-5);
    }
    // Slot and colour come through.
    Mesh painted = cube;
    const std::vector<int> top = TrianglesOf(l, Vec3{0, 1, 0});
    painted.AssignSlot(top, 2);
    if (painted.slotColors.size() < 3) painted.slotColors.resize(3, Color{1, 1, 1, 1});
    painted.slotColors[2] = Color{1, 0, 0, 1};
    const FaceList pl = DescribeFaces(painted);
    int inTwo = 0;
    for (const FaceInfo& f : pl.faces)
        if (f.slot == 2) { ++inTwo; CHECK(Near(f.normal, Vec3{0, 1, 0}) && f.hasColour && f.colour.r == 1.0f && f.colour.g == 0.0f); }
    CHECK(inTwo == 1);
    CHECK(DescribeFaces(Mesh()).totalFaces == 0 && DescribeFaces(Mesh()).faces.empty());
}

static void Paging() {
    RUN_SUITE("describe: pages");
    const Mesh cube = Mesh::Cube();
    const FaceList all = DescribeFaces(cube);
    const FaceList p = DescribeFaces(cube, 2, 2);
    CHECK(p.totalFaces == 6 && p.first == 2 && p.faces.size() == 2);
    CHECK(p.faces[0].face == 2 && p.faces[1].face == 3);
    CHECK(p.faces[0].triangles == all.faces[2].triangles && p.faces[1].triangles == all.faces[3].triangles);
    // Clamps: a negative start is 0, a max below 1 is 1, a huge max is kMaxFaceRows, a start past the end is empty.
    CHECK(DescribeFaces(cube, -5, 3).first == 0 && DescribeFaces(cube, -5, 3).faces.size() == 3);
    CHECK(DescribeFaces(cube, 0, 0).faces.size() == 1 && DescribeFaces(cube, 0, -7).faces.size() == 1);
    CHECK(DescribeFaces(cube, 6, 4).faces.empty() && DescribeFaces(cube, 6, 4).totalFaces == 6);
    CHECK(DescribeFaces(cube, std::numeric_limits<int>::max(), std::numeric_limits<int>::max()).faces.empty());
    const Mesh grid = Mesh::Grid(10, 10, 30, 30);                // 900 four-sided faces
    const FaceList g = DescribeFaces(grid, 0, 1000000);
    CHECK(g.totalFaces == 900 && (int)g.faces.size() == kMaxFaceRows);
    // Pages of 7 cover every face, and every triangle, exactly once.
    std::set<int> faces, tris;
    int calls = 0;
    for (int first = 0; first < g.totalFaces && calls < 1000; first += 7, ++calls) {
        const FaceList page = DescribeFaces(grid, first, 7);
        for (const FaceInfo& f : page.faces) {
            CHECK(faces.insert(f.face).second);
            for (int t : f.triangles) CHECK(tris.insert(t).second);
        }
    }
    CHECK((int)faces.size() == 900 && (int)tris.size() == grid.TriangleCount());
}

static void PickByRule() {
    RUN_SUITE("pick faces by rule");
    const Mesh cube = Mesh::Cube();
    const FaceList l = DescribeFaces(cube);
    const std::vector<int> top = TrianglesOf(l, Vec3{0, 1, 0}), right = TrianglesOf(l, Vec3{1, 0, 0});
    FaceRule up; up.useFacing = true; up.facing = Vec3{0, 1, 0}; up.withinDegrees = 10.0f;
    std::vector<int> faceNumbers;
    CHECK(PickFaces(cube, up, &faceNumbers) == top && top.size() == 2);
    CHECK(faceNumbers.size() == 1 && l.faces[(std::size_t)faceNumbers[0]].triangles == top);
    FaceRule side; side.side = "+X";
    CHECK(PickFaces(cube, side) == right && right.size() == 2);
    side.side = "-y";
    CHECK(PickFaces(cube, side) == TrianglesOf(l, Vec3{0, -1, 0}));
    // A side is "faces that way more than any other": a slope of 40 degrees from up is still the top side.
    Mesh tilted;
    tilted.vertices = {Vec3{-1, 0, -1}, Vec3{-1, 0, 1}, Vec3{1, 1.678f, 1}, Vec3{1, 1.678f, -1}};
    tilted.triangles = {0, 1, 2, 0, 2, 3};
    FaceRule q; q.side = "+y";
    CHECK(PickFaces(tilted, q).size() == 2);
    CHECK(PickFaces(tilted, up).empty());                        // but it does not face up within 10 degrees
    q.side = "-x";
    CHECK(PickFaces(tilted, q).empty());

    // A small box around one corner: the three faces that touch it.
    FaceRule box; box.useBox = true; box.boxMin = Vec3{0.4f, 0.4f, 0.4f}; box.boxMax = Vec3{0.6f, 0.6f, 0.6f};
    std::vector<int> three;
    const std::vector<int> corner = PickFaces(cube, box, &three);
    CHECK(corner.size() == 6 && three.size() == 3);
    for (int f : three) { const Vec3 n = l.faces[(std::size_t)f].normal; CHECK(n.x + n.y + n.z > 0.9f); }
    box.wholeInBox = true;
    CHECK(PickFaces(cube, box).empty());                         // no face fits inside the small box
    box.boxMin = Vec3{-1, 0.4f, -1}; box.boxMax = Vec3{1, 0.6f, 1};
    CHECK(PickFaces(cube, box) == top);                          // the top face lies wholly in the slab

    // Parts narrow each other: facing up AND in the corner box is still just the top.
    FaceRule both = up; both.useBox = true; both.boxMin = Vec3{0.4f, 0.4f, 0.4f}; both.boxMax = Vec3{0.6f, 0.6f, 0.6f};
    CHECK(PickFaces(cube, both) == top);
    // Nothing switched on: everything.
    CHECK(PickFaces(cube, FaceRule()).size() == 12);

    // The whole connected part.
    const Mesh two = TwoCubes();
    FaceRule part; part.connectedTo = 0;
    const std::vector<int> first = PickFaces(two, part);
    CHECK(first.size() == 12);
    for (int t : first) CHECK(two.vertices[(std::size_t)two.triangles[(std::size_t)t * 3]].x < 1.0f);
    part.connectedTo = 23;
    const std::vector<int> second = PickFaces(two, part);
    CHECK(second.size() == 12 && second != first);
    part.side = "+y";                                            // ... and only its top
    CHECK(PickFaces(two, part).size() == 2);

    // Slot, similar, area.
    Mesh painted = cube;
    painted.AssignSlot(top, 1);
    FaceRule slot; slot.slot = 1;
    CHECK(PickFaces(painted, slot) == top);
    slot.slot = 0;
    CHECK(PickFaces(painted, slot).size() == 10);
    FaceRule like; like.similarTo = top[0]; like.similarKind = SimilarKind::Normal; like.similarTolerance = 5.0f;
    CHECK(PickFaces(two, like).size() == 4);                     // both cubes' tops
    like.similarKind = SimilarKind::Coplanar; like.similarTolerance = 0.001f;
    CHECK(PickFaces(two, like).size() == 4);
    like.similarKind = SimilarKind::Slot;
    CHECK(PickFaces(painted, like) == top);
    const Mesh block = Mesh::Box(2.0f, 1.0f, 1.0f);              // two sides of area 1, four of area 2
    FaceRule area; area.useArea = true; area.minArea = 0.9f; area.maxArea = 1.1f;
    CHECK(PickFaces(block, area).size() == 4);
    area.minArea = 1.5f; area.maxArea = -1.0f;
    CHECK(PickFaces(block, area).size() == 8);
    FaceRule likeArea; likeArea.similarTo = PickFaces(block, area)[0]; likeArea.similarKind = SimilarKind::Area; likeArea.similarTolerance = 0.1f;
    CHECK(PickFaces(block, likeArea).size() == 8);               // by the face's area, not half of it

    // Rules that cannot be read pick nothing and say why.
    std::string why;
    FaceRule bad; bad.side = "left";
    CHECK(PickFaces(cube, bad, nullptr, &why).empty() && why.find("side") != std::string::npos);
    bad = FaceRule(); bad.connectedTo = 999;
    why.clear();
    CHECK(PickFaces(cube, bad, nullptr, &why).empty() && !why.empty());
    bad = FaceRule(); bad.similarTo = 12;
    CHECK(PickFaces(cube, bad).empty());
    bad = FaceRule(); bad.useFacing = true; bad.facing = Vec3{0, 0, 0};
    CHECK(PickFaces(cube, bad).empty());
    bad = FaceRule(); bad.useFacing = true; bad.withinDegrees = std::numeric_limits<float>::quiet_NaN();
    CHECK(PickFaces(cube, bad).empty());
    bad = FaceRule(); bad.useBox = true; bad.boxMax = Vec3{std::numeric_limits<float>::infinity(), 0, 0};
    CHECK(PickFaces(cube, bad).empty());
    Vec3 d;
    CHECK(SideDirection("-Z", d) && Near(d, Vec3{0, 0, -1}) && SideDirection("x", d) && Near(d, Vec3{1, 0, 0}));
    CHECK(!SideDirection("", d) && !SideDirection("+w", d) && !SideDirection("++x", d));
}

static void Summary() {
    RUN_SUITE("summary");
    Mesh block = Mesh::Box(2.0f, 1.0f, 4.0f);
    MeshSummary s = SummariseMesh(block);
    CHECK(s.triangles == 12 && s.faces == 6 && s.fourSided == 6 && s.threeSided == 0 && s.manySided == 0);
    CHECK(Near(s.size, Vec3{2, 1, 4}) && Near(s.pivotFromCentre, Vec3{0, 0, 0}) && Near(s.pivotFromBottom, Vec3{0, 0.5f, 0}));
    CHECK_NEAR(s.volume, 8.0, 1e-4);
    CHECK_NEAR(s.area, 28.0, 1e-4);
    CHECK(!s.hasSlots && s.slots.empty() && !s.Text().empty());
    block.GroundPivot();                                         // now it stands on its pivot
    s = SummariseMesh(block);
    CHECK(Near(s.pivotFromBottom, Vec3{0, 0, 0}) && Near(s.pivotFromCentre, Vec3{0, -0.5f, 0}));
    s = SummariseMesh(block, Vec3{2, 2, 2});
    CHECK(Near(s.size, Vec3{4, 2, 8}) && Near(s.pivotFromCentre, Vec3{0, -1.0f, 0}));
    FaceRule up; up.side = "+y";
    block.AssignSlot(PickFaces(block, up), 3);
    if (block.slotColors.size() < 4) block.slotColors.resize(4, Color{1, 1, 1, 1});
    block.slotColors[3] = Color{0, 0, 1, 1};
    s = SummariseMesh(block);
    CHECK(s.hasSlots && s.slots.size() == 2);
    if (s.slots.size() == 2) {
        CHECK(s.slots[0].slot == 0 && s.slots[0].faces == 5 && s.slots[0].triangles == 10);
        CHECK(s.slots[1].slot == 3 && s.slots[1].faces == 1 && s.slots[1].triangles == 2 && s.slots[1].colour.b == 1.0f && s.slots[1].colour.r == 0.0f);
    }
    const MeshSummary none = SummariseMesh(Mesh());
    CHECK(none.triangles == 0 && none.faces == 0 && Near(none.size, Vec3{0, 0, 0}));
}

static void HealthReport() {
    RUN_SUITE("health report");
    const char* codes[12] = {"bad_vertex_numbers", "bad_positions", "open_edges", "shared_edges", "zero_area_faces", "inside_out", "loose_parts", "duplicate_corners", "triangle_budget",
                             "overlapping_faces", "flipped_neighbours", "uv_stretch"};
    const Mesh cube = Mesh::Cube();
    MeshCheckReport r = CheckMesh(cube);
    CHECK(r.ok && r.checks.size() == 12 && r.Problems().empty() && r.Text() == "Sound.");
    for (std::size_t i = 0; i < r.checks.size() && i < 12; ++i) CHECK(r.checks[i].code == codes[i] && r.checks[i].passed && !r.checks[i].message.empty());
    CHECK(r.triangles == 12 && r.faces == 6 && r.openEdges == 0 && r.looseParts == 1 && r.insideOutParts == 0 && r.zeroAreaFaces == 0);
    CHECK(Near(r.size, Vec3{1, 1, 1}));
    CHECK_NEAR(r.volume, 1.0, 1e-5);
    CHECK(r.duplicateCorners == (int)cube.vertices.size() - 8);

    // One side deleted: four open edges, and a sample face beside the hole.
    FaceRule up; up.side = "+y";
    Mesh open = cube;
    open.DeleteFaces(PickFaces(cube, up));
    r = CheckMesh(open);
    const MeshCheckRow* row = r.Find("open_edges");
    CHECK(!r.ok && r.openEdges == 4 && row && !row->passed && row->count == 4 && !row->sampleFaces.empty());
    if (row) for (int t : row->sampleFaces) CHECK(t >= 0 && t < open.TriangleCount());
    CHECK(r.Problems().size() == 1 && r.Text().find("open") != std::string::npos);
    CHECK(r.Find("inside_out") && r.Find("inside_out")->passed);  // an open part has no inside: not judged
    MeshCheckLimits meantOpen; meantOpen.allowOpenEdges = true;
    r = CheckMesh(open, meantOpen);
    CHECK(r.ok && r.openEdges == 4);

    // Flipped: inside out.
    Mesh flipped = cube;
    flipped.FlipNormals();
    r = CheckMesh(flipped);
    row = r.Find("inside_out");
    CHECK(!r.ok && r.insideOutParts == 1 && row && !row->passed && row->count == 1 && !row->sampleFaces.empty() && r.volume < 0.0f);
    // One good cube and one flipped one, far from the origin: only the flipped part is named.
    Mesh mixed = Mesh::Combined(cube.Transformed(Vec3{1, 1, 1}, Vec3{50, 50, 50}), flipped.Transformed(Vec3{1, 1, 1}, Vec3{-70, 20, 9}));
    r = CheckMesh(mixed);
    row = r.Find("inside_out");
    CHECK(r.insideOutParts == 1 && r.looseParts == 2 && row && !row->sampleFaces.empty());
    if (row) for (int t : row->sampleFaces) CHECK(t >= 12 && t < 24);

    // Two cubes: two loose parts; a failure only when a limit is given.
    const Mesh two = TwoCubes();
    r = CheckMesh(two);
    CHECK(r.ok && r.looseParts == 2 && r.Find("loose_parts") && r.Find("loose_parts")->count == 2);
    MeshCheckLimits onePiece; onePiece.maxLooseParts = 1;
    r = CheckMesh(two, onePiece);
    row = r.Find("loose_parts");
    CHECK(!r.ok && row && !row->passed && !row->sampleFaces.empty());

    // A triangle with no area: three corners on a line, and one with a repeated corner.
    Mesh flat = cube;
    const int base = (int)flat.vertices.size();
    flat.vertices.push_back(Vec3{5, 0, 0}); flat.vertices.push_back(Vec3{6, 0, 0}); flat.vertices.push_back(Vec3{7, 0, 0});
    flat.triangles.insert(flat.triangles.end(), {base, base + 1, base + 2, base, base, base + 1});
    r = CheckMesh(flat);
    row = r.Find("zero_area_faces");
    CHECK(!r.ok && r.zeroAreaFaces == 2 && row && !row->passed && row->sampleFaces == std::vector<int>({12, 13}));

    // Three faces on one edge.
    Mesh fin = cube;
    const int fb = (int)fin.vertices.size();
    fin.vertices.push_back(Vec3{-0.5f, 0.5f, -0.5f}); fin.vertices.push_back(Vec3{0.5f, 0.5f, -0.5f}); fin.vertices.push_back(Vec3{0, 2, -0.5f});
    fin.triangles.insert(fin.triangles.end(), {fb, fb + 1, fb + 2});
    r = CheckMesh(fin);
    row = r.Find("shared_edges");
    CHECK(!r.ok && r.sharedEdges == 1 && row && !row->passed && !row->sampleFaces.empty());

    // Budget and duplicate corners against limits.
    MeshCheckLimits tight; tight.maxTriangles = 10;
    r = CheckMesh(cube, tight);
    row = r.Find("triangle_budget");
    CHECK(!r.ok && row && !row->passed && row->count == 12 && row->message.find("10") != std::string::npos);
    tight = MeshCheckLimits(); tight.maxTriangles = std::numeric_limits<int>::max();   // never above the engine's own budget
    CHECK(CheckMesh(cube, tight).ok);
    // Two triangles that meet along an edge but each have their own corners there: two corners sit on another.
    Mesh split;
    split.vertices = {Vec3{0, 0, 0}, Vec3{1, 0, 0}, Vec3{1, 1, 0}, Vec3{0, 0, 0}, Vec3{1, 1, 0}, Vec3{0, 1, 0}};
    split.triangles = {0, 1, 2, 3, 4, 5};
    MeshCheckLimits welded; welded.allowOpenEdges = true;
    r = CheckMesh(split, welded);
    CHECK(r.ok && r.duplicateCorners == 2 && r.faces == 1);       // counted, not failed: flat-shaded models do this on purpose
    welded.maxDuplicateCorners = 0;
    r = CheckMesh(split, welded);
    CHECK(!r.ok && r.Find("duplicate_corners") && !r.Find("duplicate_corners")->passed && r.Find("duplicate_corners")->count == 2);
    Mesh one = split; one.WeldVertices();
    CHECK(CheckMesh(one, welded).ok && CheckMesh(one, welded).duplicateCorners == 0);
    // Samples are capped.
    MeshCheckLimits few; few.maxSamples = 2;
    r = CheckMesh(open, few);
    CHECK(r.Find("open_edges") && r.Find("open_edges")->sampleFaces.size() <= 2);
    few.maxSamples = -3;
    CHECK(CheckMesh(open, few).Find("open_edges")->sampleFaces.empty());
    // An empty mesh is sound and empty.
    r = CheckMesh(Mesh());
    CHECK(r.ok && r.triangles == 0 && r.looseParts == 0);
}

static void DamagedMeshIsReportedNotRead() {
    RUN_SUITE("a damaged mesh is reported, not read out of range");
    Mesh bad = Mesh::Cube();
    bad.triangles[4] = 1000000;                                  // triangle 1
    bad.triangles[9] = -7;                                       // triangle 3
    bad.triangles.push_back(0);                                  // and a stray number that is not a whole triangle
    MeshCheckReport r = CheckMesh(bad);
    const MeshCheckRow* row = r.Find("bad_vertex_numbers");
    CHECK(!r.ok && r.badTriangles == 2 && row && !row->passed && row->count == 3 && row->sampleFaces == std::vector<int>({1, 3}));
    const FaceList l = DescribeFaces(bad);
    CHECK(l.totalFaces >= 4);
    for (const FaceInfo& f : l.faces) for (int t : f.triangles) CHECK(t != 1 && t != 3);
    FaceRule all;
    const std::vector<int> picked = PickFaces(bad, all);
    for (int t : picked) CHECK(t != 1 && t != 3);
    FaceRule part; part.connectedTo = 1;                         // a damaged triangle is not a face
    CHECK(PickFaces(bad, part).empty());
    const MeshSummary s = SummariseMesh(bad);
    CHECK(s.faces == l.totalFaces);
    float deg = 0;
    CHECK(!AngleBetweenFaces(bad, 0, 1, deg) && !AngleBetweenFaces(bad, 0, 3, deg));
    // Mismatched side tables (a slot table that is too short) are ignored, not read past.
    Mesh shortSlots = Mesh::Cube();
    shortSlots.triSlot.assign(3, 1);
    shortSlots.triColors.assign(2, Color{1, 0, 0, 1});
    CHECK(DescribeFaces(shortSlots).totalFaces == 6 && CheckMesh(shortSlots).ok && SummariseMesh(shortSlots).slots.empty());
    // A slot number with no colour in the table.
    Mesh noColour = Mesh::Cube();
    noColour.triSlot.assign(12, 40);
    noColour.slotColors.clear();
    const FaceList nl = DescribeFaces(noColour);
    CHECK(nl.totalFaces == 6 && nl.faces[0].slot == 40 && !nl.faces[0].hasColour);
    Mesh nan = Mesh::Cube();
    nan.vertices[0].x = std::numeric_limits<float>::quiet_NaN();
    DescribeFaces(nan); SummariseMesh(nan); PickFaces(nan, all);   // must not crash or hang
    // A corner that is not a number is a failure with its own row, pointing at the triangles that use it;
    // the rows that need positions are not judged, and no size or volume is made up.
    MeshCheckReport nr = CheckMesh(nan);
    const MeshCheckRow* nrow = nr.Find("bad_positions");
    CHECK(!nr.ok && nr.Text() != "Sound." && nr.badPositions == 1 && nr.checks.size() == 12);
    CHECK(nrow && !nrow->passed && nrow->count == 1 && !nrow->sampleFaces.empty());
    if (nrow) for (int t : nrow->sampleFaces) {
        CHECK(t >= 0 && t < 12);
        CHECK(nan.triangles[(std::size_t)t * 3] == 0 || nan.triangles[(std::size_t)t * 3 + 1] == 0 || nan.triangles[(std::size_t)t * 3 + 2] == 0);
    }
    CHECK(Near(nr.size, Vec3{0, 0, 0}) && nr.volume == 0.0f);
    const MeshCheckRow* skipped = nr.Find("open_edges");
    CHECK(skipped && skipped->passed && skipped->message.find("Not checked") != std::string::npos);
    CHECK(nr.Problems().size() == 1);
    Mesh inf = Mesh::Cube();
    inf.vertices[3].y = std::numeric_limits<float>::infinity();
    inf.vertices[5].z = -std::numeric_limits<float>::infinity();
    nr = CheckMesh(inf);
    CHECK(!nr.ok && nr.badPositions == 2 && nr.Find("bad_positions") && nr.Find("bad_positions")->count == 2);
    // A corner that no triangle uses still counts (it breaks the bounds), with no triangle to point at.
    Mesh stray = Mesh::Cube();
    stray.vertices.push_back(Vec3{std::numeric_limits<float>::quiet_NaN(), 0, 0});
    nr = CheckMesh(stray);
    CHECK(!nr.ok && nr.badPositions == 1 && nr.Find("bad_positions")->sampleFaces.empty());
    // Describing such a mesh gives the same answer every time (the key of "not a number" is one fixed value).
    CHECK(DescribeFaces(nan).totalFaces == DescribeFaces(nan).totalFaces);
}

// Corners far from the middle: the keys that match corners are 64 bits on every platform, so a model 30,000
// or 600,000 units away reads the same as at the middle. (With a 32-bit key, which is what `long` is on
// Windows, 30,000 units times 100,000 steps does not fit.)
static void FarFromTheMiddle() {
    RUN_SUITE("far corners: the same answer as at the middle");
    CHECK(sizeof(PositionKey) == 3 * sizeof(std::int64_t));
    CHECK(GridCoord(30000.0f, 1e5) == 3000000000LL && GridCoord(-30000.0f, 1e5) == -3000000000LL);
    CHECK(GridCoord(30000.0f, 1e5) != GridCoord(30001.0f, 1e5));
    CHECK(GridCoord(0.25f, 4096.0) == 1024 && GridCoord(-0.25f, 4096.0) == -1024 && GridCoord(0.0f, 1e5) == 0);
    // Out of range and not a number: fixed values, never undefined.
    const float big = std::numeric_limits<float>::max(), nanv = std::numeric_limits<float>::quiet_NaN(), infv = std::numeric_limits<float>::infinity();
    CHECK(GridCoord(big, 1e5) == GridCoord(infv, 1e5) && GridCoord(-big, 1e5) == GridCoord(-infv, 1e5));
    CHECK(GridCoord(big, 1e5) > 0 && GridCoord(-big, 1e5) < 0 && GridCoord(big, 1e5) == -GridCoord(-big, 1e5));
    CHECK(GridCoord(nanv, 1e5) == GridCoord(nanv, 4096.0) && GridCoord(nanv, 1e5) != GridCoord(big, 1e5) && GridCoord(nanv, 1e5) != GridCoord(-big, 1e5));
    CHECK(PositionIsNumber(Vec3{1, 2, 3}) && !PositionIsNumber(Vec3{1, nanv, 3}) && !PositionIsNumber(Vec3{infv, 2, 3}));
    for (float far : {30000.0f, -30000.0f, 600000.0f}) {
        const Mesh cube = Mesh::Cube().Transformed(Vec3{1, 1, 1}, Vec3{far, far * 0.5f, -far});
        const FaceList l = DescribeFaces(cube);
        CHECK(l.totalFaces == 6 && l.faces.size() == 6);
        for (const FaceInfo& f : l.faces) CHECK(f.corners == 4 && f.triangles.size() == 2);
        const MeshCheckReport r = CheckMesh(cube);
        CHECK(r.ok && r.openEdges == 0 && r.looseParts == 1 && r.faces == 6 && r.insideOutParts == 0);
        CHECK(r.duplicateCorners == (int)cube.vertices.size() - 8);
        FaceRule part; part.connectedTo = 0;
        CHECK(PickFaces(cube, part).size() == 12);
    }
}

// The polygons worked out once: the same answers as the plain functions, and a budget that is never walked.
static void BuiltOnce() {
    RUN_SUITE("MeshFaces: built once, same answers, budget");
    const Mesh grid = Mesh::Grid(10, 10, 30, 30);
    const MeshFaces faces(grid);
    CHECK(!faces.OverBudget() && faces.Count() == 900);
    for (int first : {0, 7, 450, 899, 900}) {
        const FaceList a = faces.Describe(first, 13), b = DescribeFaces(grid, first, 13);
        CHECK(a.totalFaces == b.totalFaces && a.first == b.first && a.faces.size() == b.faces.size() && !a.overBudget);
        for (std::size_t i = 0; i < a.faces.size() && i < b.faces.size(); ++i)
            CHECK(a.faces[i].face == b.faces[i].face && a.faces[i].triangles == b.faces[i].triangles && Near(a.faces[i].centre, b.faces[i].centre) && a.faces[i].triangles.size() == 2);
    }
    FaceRule box; box.useBox = true; box.boxMin = Vec3{-1, -1, -1}; box.boxMax = Vec3{2, 1, 2};
    std::vector<int> fa, fb;
    CHECK(faces.Pick(box, &fa) == PickFaces(grid, box, &fb) && fa == fb && !fa.empty());
    CHECK(faces.FaceOfTriangle(-1) == -1 && faces.FaceOfTriangle(1800) == -1 && faces.FaceOfTriangle(0) >= 0);
    CHECK(faces.TrianglesOf(-1).empty() && faces.TrianglesOf(900).empty() && faces.TriangleCountOf(0) == 2 && faces.TriangleCountOf(900) == 0);
    // Over a budget the caller gives: nothing is walked, and every answer says so.
    const MeshFaces small(grid, 1000);
    std::string why;
    std::vector<int> picked = {5};
    CHECK(small.OverBudget() && small.Count() == 0 && small.Describe().overBudget && small.Describe().faces.empty());
    CHECK(small.Pick(FaceRule(), &picked, &why).empty() && picked.empty() && why.find("budget") != std::string::npos);
    CHECK(MeshFaces(grid, std::numeric_limits<int>::max()).Count() == 900 && MeshFaces(grid, -5).OverBudget());
    // Over the engine's own budget (1,500,001 triangles on three corners): none of the plain functions walks it.
    Mesh huge;
    huge.vertices = {Vec3{0, 0, 0}, Vec3{1, 0, 0}, Vec3{0, 1, 0}};
    huge.triangles.reserve((std::size_t)(Mesh::kMaxTriangles + 1) * 3);
    for (int t = 0; t <= Mesh::kMaxTriangles; ++t) { huge.triangles.push_back(0); huge.triangles.push_back(1); huge.triangles.push_back(2); }
    const auto t0 = std::chrono::steady_clock::now();
    const FaceList hl = DescribeFaces(huge);
    why.clear();
    const std::vector<int> hp = PickFaces(huge, FaceRule(), nullptr, &why);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    CHECK(hl.overBudget && hl.totalFaces == 0 && hl.faces.empty() && hp.empty() && why.find("budget") != std::string::npos);
    std::cout << "  describe + pick refused on " << huge.TriangleCount() << " triangles: " << ms << " ms\n";
    CHECK(ms < 200.0);                                           // a refusal is a count, not a walk
    const MeshSummary hs = SummariseMesh(huge);
    CHECK(hs.overBudget && hs.faces == 0 && hs.triangles == Mesh::kMaxTriangles + 1 && hs.Text().find("budget") != std::string::npos);
    CHECK(!SummariseMesh(grid).overBudget && !DescribeFaces(grid).overBudget);
    const MeshCheckReport hr = CheckMesh(huge);
    CHECK(!hr.ok && hr.Find("triangle_budget") && !hr.Find("triangle_budget")->passed && hr.Find("open_edges")->message.find("Not checked") != std::string::npos);
}

static void Angles() {
    RUN_SUITE("angle between two faces or two edges");
    const Mesh cube = Mesh::Cube();
    const FaceList l = DescribeFaces(cube);
    const std::vector<int> top = TrianglesOf(l, Vec3{0, 1, 0}), right = TrianglesOf(l, Vec3{1, 0, 0}), bottom = TrianglesOf(l, Vec3{0, -1, 0});
    float deg = -1;
    CHECK(AngleBetweenFaces(cube, top[0], right[0], deg));
    CHECK_NEAR(deg, 90.0, 1e-3);
    CHECK(AngleBetweenFaces(cube, top[0], top[1], deg));
    CHECK_NEAR(deg, 0.0, 0.05);
    CHECK(AngleBetweenFaces(cube, top[0], bottom[0], deg));
    CHECK_NEAR(deg, 180.0, 0.05);
    CHECK(!AngleBetweenFaces(cube, top[0], 12, deg) && !AngleBetweenFaces(cube, -1, 0, deg));
    // Edges: a right triangle with sides 3 and 4.
    Mesh tri;
    tri.vertices = {Vec3{0, 0, 0}, Vec3{3, 0, 0}, Vec3{0, 4, 0}, Vec3{10, 10, 10}, Vec3{13, 10, 10}};
    tri.triangles = {0, 1, 2};
    CHECK(AngleBetweenEdges(tri, 0, 1, 0, 2, deg));
    CHECK_NEAR(deg, 90.0, 1e-3);
    CHECK(AngleBetweenEdges(tri, 1, 0, 2, 0, deg));              // the corner they share, whichever way they are written
    CHECK_NEAR(deg, 90.0, 1e-3);
    CHECK(AngleBetweenEdges(tri, 0, 1, 1, 2, deg));              // at corner 1: atan(4/3)
    CHECK_NEAR(deg, 53.1301, 1e-2);
    CHECK(AngleBetweenEdges(tri, 0, 1, 3, 4, deg));              // no shared corner: the two lines are parallel
    CHECK_NEAR(deg, 0.0, 0.05);
    CHECK(AngleBetweenEdges(tri, 0, 1, 4, 3, deg));              // ... whichever way round: lines have no direction
    CHECK_NEAR(deg, 0.0, 0.05);
    CHECK(AngleBetweenEdges(tri, 0, 2, 3, 4, deg));
    CHECK_NEAR(deg, 90.0, 1e-3);
    CHECK(!AngleBetweenEdges(tri, 0, 0, 1, 2, deg) && !AngleBetweenEdges(tri, 0, 1, 2, 9, deg) && !AngleBetweenEdges(tri, -1, 1, 0, 2, deg));
}

static void CostGuard() {
    RUN_SUITE("cost guard: every page of a big mesh costs one build");
    const Mesh grid = Mesh::Grid(100, 100, 224, 224);            // 100,352 triangles, 50,176 faces
    CHECK(grid.TriangleCount() >= 100000);
    using Clock = std::chrono::steady_clock;
    auto since = [](Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); };
    auto t = Clock::now();
    const MeshFaces faces(grid);
    const double buildMs = since(t);
    // Every page at the largest size: 101 calls. Each face and each triangle is seen exactly once.
    t = Clock::now();
    int calls = 0, seenFaces = 0;
    long long seenTris = 0;
    for (int first = 0; first < faces.Count() && calls < 1000; first += kMaxFaceRows, ++calls) {
        const FaceList page = faces.Describe(first, kMaxFaceRows);
        seenFaces += (int)page.faces.size();
        for (const FaceInfo& f : page.faces) seenTris += (long long)f.triangles.size();
    }
    const double pagesMs = since(t);
    CHECK(faces.Count() == 224 * 224 && seenFaces == faces.Count() && seenTris == grid.TriangleCount() && calls == 101);
    std::cout << "  build " << buildMs << " ms; all " << calls << " pages after it: " << pagesMs << " ms\n";
    // The guard: reading every page must cost about one build, not one build a page (which would be about
    // 100 times the build). Twice the build plus a fixed allowance leaves room for a busy shared machine.
    CHECK(pagesMs < buildMs * 2.0 + 250.0);
    t = Clock::now();
    const FaceList l = DescribeFaces(grid, 1000, 50);            // the plain call: one build
    const double oneMs = since(t);
    CHECK(l.faces.size() == 50 && l.first == 1000 && l.totalFaces == 224 * 224);
    std::cout << "  plain call, 50 of " << l.totalFaces << " faces: " << oneMs << " ms\n";
    t = Clock::now();
    MeshCheckLimits open; open.allowOpenEdges = true;
    const MeshCheckReport r = CheckMesh(grid, open);
    const double ms2 = since(t);
    std::cout << "  health report of " << r.triangles << " triangles: " << ms2 << " ms\n";
    CHECK(r.ok && r.looseParts == 1 && r.openEdges == 4 * 224);
    CHECK(ms2 < buildMs * 20.0 + 2000.0);                        // loose: a few walks of the mesh, never hundreds
}

int main() {
    CubeIsSixFaces();
    Paging();
    PickByRule();
    Summary();
    HealthReport();
    DamagedMeshIsReportedNotRead();
    FarFromTheMiddle();
    BuiltOnce();
    Angles();
    CostGuard();
    TEST_MAIN_RESULT();
}
