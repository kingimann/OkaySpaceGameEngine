#pragma once
// Read a model back and check it, with no editor: what a builder (a person's tool, a rule-based generator, a
// script or Claude) needs to choose the right faces and to know its result is sound.
//
//   DescribeFaces   the faces as real polygons (a square side is one face, not two triangles), a page at a time
//   PickFaces       faces by rule: facing a direction, a side, inside a box, a slot, like a face, a whole part, an area
//   SummariseMesh   size, where the pivot sits in the bounds, how many faces of each kind, slot colours in use
//   CheckMesh       a health report: one row per check with a count, pass or fail, plain words and sample faces
//   MeshFaces       the polygons worked out once, for a caller that reads many pages or picks more than once
//
// It joins code that already exists and adds none of its own for those jobs: PolyMesh::FromMesh (the polygons),
// PolyMesh::Check (holes and shared edges, and the edges it walked), SelectByNormal / SelectSimilar /
// SelectByArea / LooseParts (SelectOps.hpp), MeasureMesh (Measure.hpp) and PositionIsNumber (PositionKey.hpp).
// Every triangle number it returns is one the face tools (Mesh::ExtrudeFaces ..., the table in ModelOps.hpp)
// take. Nothing here changes the mesh, and a damaged mesh (a vertex number that does not exist, a corner that
// is not a number) is reported, never read out of range.
//
// The other model checker, and which to use: guided::Validate (Guided.hpp) checks the parts of a model the
// guided generator made, while they are still polygon parts with names (per part: closed, outward, real
// numbers; and how many groups of parts touch). CheckMesh is for any finished Mesh, wherever it came from (made
// by hand, by a rule, by Claude, or imported). Both stand on PolyMesh::Check and PositionIsNumber; a new check
// that both need goes into one of those two, not into either report.
//
// Cost: working out the polygons walks the whole mesh (about 75 ms for 100,000 triangles, measured once on a
// shared machine). The plain functions do it on every call, so a caller that pages or picks repeatedly builds
// one MeshFaces and asks that. A mesh over the triangle budget is never walked: each answer says so instead.
//
// Written from: plain polygon geometry (Newell's sum for a polygon's facing and area, the signed volume of a
// closed surface as a sum of tetrahedra). Our own names.
#include "okay/Math/Vec3.hpp"
#include "okay/Modeling/PolyMesh.hpp"
#include "okay/Modeling/SelectOps.hpp"
#include "okay/Render/Color.hpp"
#include "okay/Render/Mesh.hpp"
#include <string>
#include <vector>
#include <utility>

namespace okay::modeling {

// ---- Faces as a short list ---------------------------------------------------------------------------
/// One face as a person sees it. Sizes are in the mesh's own units times the `objectScale` given.
struct FaceInfo {
    int   face = -1;              ///< the face's number in this list (stable until the mesh changes)
    std::vector<int> triangles;   ///< the triangle numbers that make it up: what the face tools take
    int   corners = 0;            ///< 3 = triangle, 4 = four-sided, more = many-sided
    Vec3  centre{0, 0, 0};        ///< the average of its corners
    Vec3  normal{0, 0, 0};        ///< the way it faces (length 1; zero for a face with no area)
    float area = 0.0f;
    int   slot = 0;               ///< material slot (0 when the mesh has none)
    bool  hasColour = false;      ///< false = the mesh carries no colour for this face (colour is then white)
    Color colour{1, 1, 1, 1};     ///< the face's own colour, else its slot's colour
};
struct FaceList {
    int totalFaces = 0;           ///< every face of the mesh, not just this page
    int first = 0;                ///< the number of the first face returned
    std::vector<FaceInfo> faces;
    bool overBudget = false;      ///< true = the mesh has more triangles than the budget, so no face was worked out
};
/// The most faces one call returns, whatever `max` says: a list is meant to be short.
constexpr int kMaxFaceRows = 500;
/// Faces `first` .. `first + max - 1` (max is held to 1..kMaxFaceRows, first to 0 or more). Ask again with
/// first += max until first reaches totalFaces to see them all, each exactly once. A triangle with no area
/// (two corners at one place) belongs to no face and is counted by CheckMesh instead.
/// This works the polygons out again on every call: to read every page, build one MeshFaces and ask it.
FaceList DescribeFaces(const Mesh& mesh, int first = 0, int max = 50, const Vec3& objectScale = Vec3{1, 1, 1});

// ---- Pick faces by rule ------------------------------------------------------------------------------
/// What to pick. Every part that is switched on must hold for a face (they narrow each other); with nothing
/// switched on every face is picked. Distances and areas are in the mesh's own units, angles in degrees.
struct FaceRule {
    bool  useFacing = false;      ///< faces whose normal is within `withinDegrees` of `facing`
    Vec3  facing{0, 1, 0};
    float withinDegrees = 10.0f;
    std::string side;             ///< "+x" "-x" "+y" "-y" "+z" "-z" (any case): faces that face that way more than any other
    bool  useBox = false;         ///< faces with a corner inside the box (every corner when `wholeInBox`)
    Vec3  boxMin{0, 0, 0}, boxMax{0, 0, 0};
    bool  wholeInBox = false;
    int   slot = -1;              ///< 0 or more: faces in this material slot
    int   similarTo = -1;         ///< a triangle number: faces like the face it is part of ...
    SimilarKind similarKind = SimilarKind::Normal;   ///< ... by facing, area, slot or lying on the same plane
    float similarTolerance = 5.0f;                   ///< degrees / share of the area (0.1 = 10%) / units, as SelectSimilar
    int   connectedTo = -1;       ///< a triangle number: only the separate part of the model it belongs to
    bool  useArea = false;        ///< faces whose area is between `minArea` and `maxArea` (a negative max = no upper limit)
    float minArea = 0.0f, maxArea = -1.0f;
    std::string part;             ///< faces of this named part (Mesh::triPart), or of a part under it ("leg" picks leg/2)
};
/// The unit direction of a side word ("+x" .. "-z", also "x" for "+x"). False for any other word.
bool SideDirection(const std::string& side, Vec3& out);
/// The triangle numbers of every face the rule picks, in rising order, whole faces only (both triangles of a
/// four-sided face). `faces`, if given, receives the face numbers (as DescribeFaces numbers them). A rule that
/// cannot be read (an unknown side word, a triangle number that does not exist, a value that is not a number)
/// picks nothing and says why in `error`.
std::vector<int> PickFaces(const Mesh& mesh, const FaceRule& rule, std::vector<int>* faces = nullptr, std::string* error = nullptr);

// ---- The polygons, worked out once ---------------------------------------------------------------------
/// The faces of one mesh as polygons, built once. Describe and Pick give exactly what DescribeFaces and
/// PickFaces give, without the rebuild, so reading every page of a big model costs one build, not one a page.
/// The mesh must stay alive and unchanged while this is used; after any change build a new one.
/// A mesh with more than `maxTriangles` triangles (never above Mesh::kMaxDetailTriangles; the default is the game
/// budget, Mesh::kMaxTriangles) is not walked at all:
/// OverBudget() is true, there are no faces, Describe says so and Pick picks nothing and says why. A caller on
/// a thread that must not stall (an editor window, a tool Claude calls) can give a smaller budget.
class MeshFaces {
public:
    explicit MeshFaces(const Mesh& mesh, int maxTriangles = Mesh::kMaxTriangles);
    bool OverBudget() const { return overBudget_; }
    int  Count() const { return (int)polygons_.faces.size(); }
    const PolyMesh& Polygons() const { return polygons_; }
    FaceList Describe(int first = 0, int max = 50, const Vec3& objectScale = Vec3{1, 1, 1}) const;
    std::vector<int> Pick(const FaceRule& rule, std::vector<int>* faces = nullptr, std::string* error = nullptr) const;
    /// The face a triangle is part of, or -1 for a number that is no triangle or a triangle that is in no face.
    int FaceOfTriangle(int triangle) const;
    /// The triangle numbers of one face, rising (empty for a face number that does not exist).
    std::vector<int> TrianglesOf(int face) const;
    int TriangleCountOf(int face) const;
private:
    std::vector<char> WholeFaces(const std::vector<int>& triangles) const;
    const Mesh* mesh_ = nullptr;
    bool overBudget_ = false;
    PolyMesh polygons_;
    std::vector<int> triFace_;     // face of each triangle (a number past the last face = in no face)
    std::vector<int> faceStart_;   // where each face's triangles begin in faceTris_ (one more entry than faces)
    std::vector<int> faceTris_;    // the triangles, face by face, rising inside a face
};

// ---- Summary -----------------------------------------------------------------------------------------
struct SlotColourUse { int slot = 0; Color colour{1, 1, 1, 1}; int faces = 0, triangles = 0; };
struct MeshSummary {
    int   vertices = 0, triangles = 0;
    int   faces = 0;                        ///< polygon faces, as DescribeFaces counts them
    int   threeSided = 0, fourSided = 0, manySided = 0;
    Vec3  boundsMin{0, 0, 0}, boundsMax{0, 0, 0}, size{0, 0, 0};
    Vec3  pivotFromCentre{0, 0, 0};         ///< the pivot (the mesh's 0,0,0) minus the middle of the bounds; all zero = centred
    Vec3  pivotFromBottom{0, 0, 0};         ///< the pivot minus the middle of the bottom of the bounds; all zero = stands on its pivot
    float area = 0.0f, volume = 0.0f;       ///< volume is signed: above zero = faces point out
    bool  hasSlots = false, hasFaceColours = false, hasVertexColours = false, hasPictureWrap = false;
    std::vector<SlotColourUse> slots;             ///< the slots faces really use, lowest number first
    bool  overBudget = false;               ///< true = over Mesh::kMaxTriangles: the faces and slots were not counted (sizes still are)
    std::string Text() const;               ///< one short line
};
MeshSummary SummariseMesh(const Mesh& mesh, const Vec3& objectScale = Vec3{1, 1, 1});

// ---- Health report -----------------------------------------------------------------------------------
/// What counts as a failure. The defaults suit a solid model made for a game.
struct MeshCheckLimits {
    int   maxTriangles = Mesh::kMaxTriangles;   ///< the triangle budget (never above Mesh::kMaxTriangles)
    bool  allowOpenEdges = false;               ///< true for a model that is meant to be open (a plane, a leaf card)
    int   maxLooseParts = 0;                    ///< 0 = any number of separate parts is fine
    int   maxDuplicateCorners = -1;             ///< below 0 = not judged (flat-shaded models repeat corners on purpose)
    float minFaceArea = 1e-10f;                 ///< a triangle at or below this area has no area
    int   maxSamples = 8;                       ///< how many sample triangle numbers a row carries (0..64)
    /// A triangle's picture wrap is stretched when its share of the picture, against its share of the surface, is more
    /// than this many times its piece's average (or less than one over it), or it is flat or turned over in the picture.
    float maxUvStretch = 4.0f;
    /// A high-detail model (a sculpt): it is walked up to Mesh::kMaxDetailTriangles (maxTriangles may go that high),
    /// and three more rows follow the twelve: self_intersections, thin_triangles, spikes.
    bool  highDetail = false;
    float thinDegrees = 1.0f;                   ///< highDetail: a triangle with a corner sharper than this is thin
    float spikeRatio = 2.0f;                    ///< highDetail: a corner further from its ring's middle than this many ring sizes is a spike
    /// The shape rows (model.inspect): five more rows after all the others: thin_walls, tiny_features, shading_breaks,
    /// pivot, texel_density.
    bool  shapeChecks = false;
    float minWall = 0.0f;                       ///< thin_walls: a wall thinner than this (units); 0 = 0.5% of the longest side
    float tinyShare = 0.01f;                    ///< tiny_features: a separate piece smaller across than this share of the model
    float maxDensitySpread = 0.25f;             ///< texel_density: most spread (standard deviation over mean) of picture detail per area
};
struct MeshCheckRow {
    std::string code;               ///< stable id: bad_vertex_numbers, bad_positions, open_edges, shared_edges,
                                    ///< zero_area_faces, inside_out, loose_parts, duplicate_corners, triangle_budget,
                                    ///< overlapping_faces, flipped_neighbours, uv_stretch; with highDetail also
                                    ///< self_intersections, thin_triangles, spikes; with shapeChecks also thin_walls,
                                    ///< tiny_features, shading_breaks, pivot, texel_density
    int  count = 0;
    bool passed = true;
    std::string message;            ///< plain words: what it found and what to do
    std::vector<int> sampleFaces;   ///< triangle numbers where it was found, lowest first
};
struct MeshCheckReport {
    bool ok = true;                 ///< every row passed
    std::vector<MeshCheckRow> checks;   ///< one row per check, always all twelve (fifteen with highDetail), in the order above
    int   vertices = 0, triangles = 0, faces = 0;
    int   openEdges = 0, sharedEdges = 0, zeroAreaFaces = 0, insideOutParts = 0, looseParts = 0;
    int   duplicateCorners = 0, unusedCorners = 0, badTriangles = 0;
    int   badPositions = 0;         ///< corners whose position is not a number or is infinite
    int   overlappingFaces = 0;     ///< triangles that lie on top of another one (same plane, sharing area)
    int   flippedNeighbours = 0;    ///< edges whose two triangles run the same way along it (one of them is turned over)
    int   stretchedUvFaces = 0;     ///< triangles whose picture wrap is stretched, flat or turned over (0 with no wrap)
    int   selfIntersecting = 0;     ///< highDetail: triangles that pass through a part of the surface they do not touch
    int   thinTriangles = 0;        ///< highDetail: triangles with a corner sharper than thinDegrees
    int   spikes = 0;               ///< highDetail: corners that stick out of their ring of neighbours
    int   thinWallFaces = 0;        ///< shapeChecks: triangles whose wall (to the surface straight behind them) is thinner than minWall
    int   tinyFeatures = 0;         ///< shapeChecks: separate pieces smaller than tinyShare of the model
    int   shadingBreaks = 0;        ///< shapeChecks: triangles whose corner facings differ from the face by more than 60 degrees
    bool  pivotOff = false;         ///< shapeChecks: the pivot is neither at the middle of the bottom nor at the centre
    float densitySpread = 0.0f;     ///< shapeChecks: spread of picture detail per area over the surface (0 with no wrap)
    bool  hasUvs = false;           ///< the model has a picture wrap (per corner or per vertex)
    float uvAngleError = 0.0f;      ///< the average difference, in degrees, between a corner's angle on the model and in the picture
    Vec3  size{0, 0, 0};            ///< all zero when badPositions is not 0 (a size cannot be worked out then)
    float volume = 0.0f;            ///< likewise
    const MeshCheckRow* Find(const std::string& code) const;
    std::vector<MeshCheckRow> Problems() const;   ///< the rows that failed
    std::string Text() const;                     ///< "Sound." or the failed rows' messages, one per line
};
/// A mesh over Mesh::kMaxTriangles (kMaxDetailTriangles with highDetail), or one with a corner that is not a number, is not walked further: the rows
/// that could not be judged say "Not checked" and the report fails on the row that stopped it.
///
/// The last three rows (written from plain geometry, our own code):
///   overlapping_faces: triangles in one plane (to 1e-4 of the model's size), facing the same way, whose insides
///     overlap: a doubled face, or two faces fighting for the same place (they flicker). Back-to-back faces (parts that
///     touch, a two-sided sheet) are fine. Found by the separating-axis test between triangle pairs in the same plane
///     bucket, at most 4 million pairs.
///   flipped_neighbours: an edge (corners joined by place) that two triangles both run in the same direction, which
///     happens only when one of them is turned over against its neighbour.
///   uv_stretch: per triangle, picture area over surface area against the ratio of its piece of the wrap (the
///     triangles joined to it in the picture), so one piece stretched unevenly is found while pieces laid at different
///     scales on purpose are not; a triangle stretched more one way than the other (the ratio of the singular values of
///     its map into the picture, Sander et al. 2001) by more than maxUvStretch; triangles flat in the picture or folded
///     against their picture neighbours.
///
/// The high-detail rows (limits.highDetail; written from plain geometry, our own code):
///   self_intersections: triangles that pass through another triangle sharing no corner place with it: each edge of
///     one is tested against the inside of the other (plane crossing, then the three edge sides), found through a grid
///     of cells about two edges wide, each pair once, at most 50 million pairs.
///   thin_triangles: a corner angle under thinDegrees (needles and slivers left by sculpting or decimating).
///   spikes: a corner further from the middle of its ring of neighbours than spikeRatio times the ring's size (the
///     neighbours' mean distance from that middle).
///
/// The shape rows (limits.shapeChecks; plain geometry, our own code; Shapira et al. 2008 measure thickness with rays
/// sent inward, the idea used here with one ray):
///   thin_walls: from the middle of each triangle (at most 2,000 spread over the model) a ray goes straight in; when it
///     meets the back of the same wall (a face pointing the other way) nearer than minWall, the wall is too thin to
///     render or print well.
///   tiny_features: separate pieces whose box is smaller across than tinyShare of the model's (specks, stray bits).
///   shading_breaks: triangles with a corner facing (Mesh::normals) more than 60 degrees from the face itself: the
///     model is shaded smooth across a hard edge, which shows as dark smears (needs normals; none = not judged).
///   pivot: the model's 0,0,0 is more than 5% of its size from both the middle of the bottom and the centre (fine for
///     a door on its hinge, otherwise move it).
///   texel_density: the area-weighted spread (standard deviation over mean) of the square root of picture area over
///     surface area per triangle is above maxDensitySpread: some parts get much sharper pictures than others.
MeshCheckReport CheckMesh(const Mesh& mesh, const MeshCheckLimits& limits = MeshCheckLimits());

/// Picture detail per area of triangle `t`: the square root of its picture-wrap area over its surface area (`density`)
/// and its surface area (`area`, the weight). False when the triangle cannot be read, has no area, or the mesh no wrap.
bool TexelDensityOf(const Mesh& m, int t, double& density, double& area);

/// The high-detail geometry the checks use, shared with the rig test (GuidedRig.hpp TestRig) and heat weights:
/// corners joined by place (1e-5 of a unit) as one id per corner; whether segment p-q crosses the inside of triangle
/// a, b, c (touching at a corner or an edge does not count); and the triangles that pass through another triangle sharing
/// no joined corner with it (at most `maxPairs` pairs tested; `crossingPairs`, when given, receives each crossing pair,
/// lower triangle first).
std::vector<int> WeldIds(const Mesh& m);
bool SegmentCrossesTriangle(const Vec3& p, const Vec3& q, const Vec3& a, const Vec3& b, const Vec3& c);
std::vector<int> SelfIntersectingTriangles(const Mesh& m, const std::vector<int>& weld, long long maxPairs,
                                           std::vector<std::pair<int, int>>* crossingPairs = nullptr);

/// What RepairMesh did and what is left.
struct MeshRepairReport {
    MeshCheckReport before, after;
    int weldedCorners = 0, removedFlatFaces = 0, removedOverlaps = 0, turnedFaces = 0, filledHoles = 0;
    int resolvedCrossings = 0;   ///< face pairs that passed through each other, cut and the faces inside removed
    std::vector<std::string> done;       ///< one plain line per fix that changed something
    std::vector<std::string> left;       ///< one plain line per problem it could not fix, with what to do
};
/// Fix what can be fixed safely, in this order: join corners at one place, remove triangles with no area, remove
/// exact doubles of a triangle (the same places wound the same way), turn faces to agree with their neighbours and point out,
/// fill holes (`fillHoles`), then (`crossings`) cut faces that pass through each other along the lines where they cross and
/// remove the faces left inside (the exact boolean's union of the model with itself, Modeling/Boolean.hpp; parts that
/// cross nothing are left as they are). A back-to-back pair (a two-sided sheet) is kept. Never moves a corner (cutting
/// adds corners on the crossing lines). Picture wrap, slots and parts are kept on the faces that stay.
MeshRepairReport RepairMesh(Mesh& mesh, bool fillHoles = true, const MeshCheckLimits& limits = MeshCheckLimits(), bool crossings = true);

} // namespace okay::modeling
