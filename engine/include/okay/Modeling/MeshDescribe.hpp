#pragma once
// Read a model back and check it, with no editor: what a builder (a person's tool, a rule-based generator, a
// script or Claude) needs to choose the right faces and to know its result is sound.
//
//   DescribeFaces   the faces as real polygons (a square side is one face, not two triangles), a page at a time
//   PickFaces       faces by rule: facing a direction, a side, inside a box, a slot, like a face, a whole part, an area
//   SummariseMesh   size, where the pivot sits in the bounds, how many faces of each kind, slot colours in use
//   CheckMesh       a health report: one row per check with a count, pass or fail, plain words and sample faces
//
// It joins code that already exists and adds none of its own for those jobs: PolyMesh::FromMesh (the polygons),
// PolyMesh::Check and Edges (holes and shared edges), SelectByNormal / SelectSimilar / SelectByArea / LooseParts
// (SelectOps.hpp) and MeasureMesh (Measure.hpp). Every triangle number it returns is one the face tools
// (Mesh::ExtrudeFaces ..., the table in ModelOps.hpp) take. Nothing here changes the mesh, and a damaged mesh
// (a vertex number that does not exist) is reported, never read out of range.
//
// Written from: plain polygon geometry (Newell's sum for a polygon's facing and area, the signed volume of a
// closed surface as a sum of tetrahedra). Our own names.
#include "okay/Math/Vec3.hpp"
#include "okay/Modeling/SelectOps.hpp"
#include "okay/Render/Color.hpp"
#include "okay/Render/Mesh.hpp"
#include <string>
#include <vector>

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
};
/// The most faces one call returns, whatever `max` says: a list is meant to be short.
constexpr int kMaxFaceRows = 500;
/// Faces `first` .. `first + max - 1` (max is held to 1..kMaxFaceRows, first to 0 or more). Ask again with
/// first += max until first reaches totalFaces to see them all, each exactly once. A triangle with no area
/// (two corners at one place) belongs to no face and is counted by CheckMesh instead.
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
};
/// The unit direction of a side word ("+x" .. "-z", also "x" for "+x"). False for any other word.
bool SideDirection(const std::string& side, Vec3& out);
/// The triangle numbers of every face the rule picks, in rising order, whole faces only (both triangles of a
/// four-sided face). `faces`, if given, receives the face numbers (as DescribeFaces numbers them). A rule that
/// cannot be read (an unknown side word, a triangle number that does not exist, a value that is not a number)
/// picks nothing and says why in `error`.
std::vector<int> PickFaces(const Mesh& mesh, const FaceRule& rule, std::vector<int>* faces = nullptr, std::string* error = nullptr);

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
};
struct MeshCheckRow {
    std::string code;               ///< stable id: bad_vertex_numbers, open_edges, shared_edges, zero_area_faces,
                                    ///< inside_out, loose_parts, duplicate_corners, triangle_budget
    int  count = 0;
    bool passed = true;
    std::string message;            ///< plain words: what it found and what to do
    std::vector<int> sampleFaces;   ///< triangle numbers where it was found, lowest first
};
struct MeshCheckReport {
    bool ok = true;                 ///< every row passed
    std::vector<MeshCheckRow> checks;   ///< one row per check, always all eight, in the order above
    int   vertices = 0, triangles = 0, faces = 0;
    int   openEdges = 0, sharedEdges = 0, zeroAreaFaces = 0, insideOutParts = 0, looseParts = 0;
    int   duplicateCorners = 0, unusedCorners = 0, badTriangles = 0;
    Vec3  size{0, 0, 0};
    float volume = 0.0f;
    const MeshCheckRow* Find(const std::string& code) const;
    std::vector<MeshCheckRow> Problems() const;   ///< the rows that failed
    std::string Text() const;                     ///< "Sound." or the failed rows' messages, one per line
};
MeshCheckReport CheckMesh(const Mesh& mesh, const MeshCheckLimits& limits = MeshCheckLimits());

} // namespace okay::modeling
