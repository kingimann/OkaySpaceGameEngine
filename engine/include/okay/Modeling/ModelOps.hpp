#pragma once
// ModelOps: the one list of modeling operations with real numbers. The Modeling window, scripts, a rule-based
// generator and the Claude tools all read this same table, so "push out by 2 units along +X" means the same
// thing everywhere and no caller keeps its own amounts.
//
// Every row has: a stable lower-case id (letters, digits and '_' only), a plain name, a tip, typed settings
// (unit, lowest, highest and default value), what must be picked first, whether it throws away picture wrap /
// slots / colours, and ONE C++ function. The rows call the mesh functions that already exist (Mesh, PolyOps,
// SelectOps, UVUnwrap, ShapeOps); nothing is implemented a second time here. The few low-poly building blocks
// that did not exist (push out along a direction with an end size, an even-width inset, a radial and a grid
// array) are plain functions at the bottom of this file and can be called with no table at all.
//
// Not to be confused with the editor's ModelOp() (one undo step around a mesh change, editor/main.cpp) or with
// ModelOpUndo.hpp (the undo helper both panels share): this file is the list of WHAT can be done; those two
// are about undo. RunModelOp never touches undo, so a caller wraps it in its own undo step.
//
// Units: lengths are the mesh's own units (1 unit is 1 metre in a scene at scale 1), angles are degrees,
// axis 0 = X (right), 1 = Y (up), 2 = Z. Face numbers are triangle numbers (a flat four-sided face is two).
//
// Written from: general polygon-modeling ideas (push out a region and bridge its rim, offset a rim inward by a
// fixed distance with a mitre at each corner, rotate copies about an axis) and plain vector math. Our own code
// and our own names; no other program's code or names were used.
#include "okay/Math/Vec3.hpp"
#include "okay/Render/Mesh.hpp"
#include <string>
#include <utility>
#include <vector>

namespace okay::modeling {

/// What has to be picked before an operation can run.
enum class ModelOpNeeds { Nothing, Faces, Edges, Corners };
/// What a setting's number means. Axis and Choice settings are a position in `choices` (0 = the first word).
/// Factor is a multiplier (1 = no change); Fraction is a share from 0 to 1.
enum class ModelOpUnit { Units, Degrees, Count, Axis, Fraction, Factor, Choice };

const char* ModelOpNeedsWord(ModelOpNeeds n);   ///< "nothing", "faces", "edges", "corners"
const char* ModelOpUnitWord(ModelOpUnit u);     ///< "units", "degrees", "count", "axis", "fraction", "factor", "choice"

/// One setting of an operation.
struct ModelOpParam {
    const char* id = "";        ///< stable, lower case, letters / digits / '_'
    const char* label = "";     ///< the plain name people see
    const char* tip = "";       ///< one sentence, with the exact term where the plain label would mislead
    ModelOpUnit unit = ModelOpUnit::Units;
    double min = 0, max = 0, def = 0;
    std::vector<const char*> choices;   ///< Axis and Choice only: the words, in order
    /// Above 0: a good default depends on how big the model is, and is this share of its longest side
    /// (DefaultAmountFor). `def` stays the fixed default that is used when a caller gives nothing.
    double sizeShare = 0;
};

/// The numbers a caller gives. A setting that is not given takes its default.
struct ModelOpArgs {
    std::vector<std::pair<std::string, double>> numbers;      ///< setting id -> number
    std::vector<std::pair<std::string, std::string>> words;   ///< setting id -> word of an Axis / Choice setting ("x", "join")
    const Mesh* other = nullptr;                              ///< the second model, for operations that need one
    ModelOpArgs& Set(const std::string& id, double v) { numbers.emplace_back(id, v); return *this; }
    ModelOpArgs& Set(const std::string& id, int v) { numbers.emplace_back(id, (double)v); return *this; }
    ModelOpArgs& Set(const std::string& id, const char* word) { words.emplace_back(id, word ? word : ""); return *this; }
    ModelOpArgs& Set(const std::string& id, const std::string& word) { words.emplace_back(id, word); return *this; }
    ModelOpArgs& With(const Mesh& second) { other = &second; return *this; }
};

/// What is picked: triangle numbers, edges as pairs of vertex numbers, and vertex numbers.
struct ModelOpSelection {
    std::vector<int> faces;
    std::vector<std::pair<int, int>> edges;
    std::vector<int> corners;
};

/// What one operation did.
struct ModelOpResult {
    bool ok = false;        ///< false: refused or failed, the mesh is exactly as it was
    bool changed = false;   ///< true: the mesh is different now
    std::string message;    ///< always a plain sentence; on a refusal it names the setting or what to pick
    int vertices = 0, triangles = 0;   ///< the mesh after the call
    /// The triangles this call made, under the numbers they have NOW. For an operation that keeps the old
    /// triangle numbers (ModelOpDef::keepsFaceNumbers: push out, inset) these are the added ones, at or above
    /// the old triangle count, and the picked faces stay valid and are the moved or inner face. "subdivide"
    /// does not keep numbers (the 4 pieces of a picked triangle take its place, so every later triangle moves
    /// up): it lists the pieces of the picked faces, 4 each in the order of the old numbers, or every triangle
    /// when nothing was picked. After any other operation read the faces again before using a remembered number.
    std::vector<int> newFaces;
};

struct ModelOpDef;
/// What a row's function is handed: the checked values (every one finite and inside its range) and the checked
/// selection (every number in range, each once).
struct ModelOpCall {
    const ModelOpDef* def = nullptr;
    std::vector<double> values;          ///< parallel to def->params
    ModelOpSelection picked;
    const Mesh* other = nullptr;
    std::vector<int>* made = nullptr;    ///< a row that numbers the faces again puts the faces it made here (ModelOpResult::newFaces)
    double Num(const char* id) const;    ///< the value of setting `id` (its default if a row has no such setting: 0)
    float F(const char* id) const { return (float)Num(id); }
    int Int(const char* id) const { return (int)(Num(id) < 0 ? Num(id) - 0.5 : Num(id) + 0.5); }
};

/// One row of the table.
struct ModelOpDef {
    const char* id = "";
    const char* name = "";
    const char* tip = "";
    ModelOpNeeds needs = ModelOpNeeds::Nothing;     ///< must be picked
    ModelOpNeeds alsoUses = ModelOpNeeds::Nothing;  ///< read when picked, the whole model otherwise
    bool needsOther = false;                        ///< takes a second model (ModelOpArgs::other)
    bool dropsSurfaceData = false;                  ///< throws away picture wrap, slots and colours
    bool keepsFaceNumbers = false;                  ///< every old triangle keeps its number (newFaces = the added ones)
    /// A high-detail tool (smooth subdivision, multiresolution, sculpting with dynamic detail): its result may reach
    /// Mesh::kMaxDetailTriangles. Every other row may not take a model past Mesh::kMaxTriangles (one already above it,
    /// a sculpt, may be worked on as long as it does not grow).
    bool highDetail = false;
    std::vector<ModelOpParam> params;
    std::vector<const char*> aliases;               ///< older ids that still resolve to this row
    /// Returns false with `message` set when it cannot do the job. The mesh may be half changed then:
    /// RunModelOp puts it back.
    bool (*run)(Mesh& m, const ModelOpCall& c, std::string& message) = nullptr;
    const ModelOpParam* Param(const std::string& paramId) const;
};

/// Every operation, in a fixed order. Built once.
const std::vector<ModelOpDef>& ModelOps();
/// The row with this id, or with this older id (for example "shape.subdiv_+_smooth" and "push.out"). Null when unknown.
const ModelOpDef* FindModelOp(const std::string& idOrAlias);

/// Run one operation. Checks first, changes second: an unknown id, an unknown setting, a value that is not a
/// number or is outside the setting's range, a count that is not whole, a word that is not one of the choices,
/// a missing or wrong kind of selection, a picked number that does not exist, a missing second model and a
/// result above Mesh::kMaxTriangles (Mesh::kMaxDetailTriangles for a high-detail row; a row may keep a model that was
/// already above the first at its size) all return ok = false with a message that names the setting, and the mesh
/// is exactly as it was. A repeated picked number counts once. Never throws.
ModelOpResult RunModelOp(Mesh& m, const std::string& id, const ModelOpArgs& args = ModelOpArgs(),
                         const ModelOpSelection& picked = ModelOpSelection());

/// One entry of a step list.
struct ModelStep {
    std::string op;
    ModelOpArgs args;
    ModelOpSelection picked;
};
/// Run many operations as one call, in order. Stops at the first step that fails and puts the starting mesh
/// back, so a list either happens whole or not at all. Returns one result for every step that ran (the last
/// one is the failure, if any).
std::vector<ModelOpResult> RunModelSteps(Mesh& m, const std::vector<ModelStep>& steps);

/// A default that fits the model's size: for a setting with `sizeShare`, that share of the longest side of
/// `meshSize` (about one tenth for widths and distances); for every other setting, and for an empty or broken
/// size, the fixed default. 0 for an unknown operation or setting.
double DefaultAmountFor(const std::string& op, const std::string& param, const Vec3& meshSize);

// ---- The low-poly building blocks that did not exist yet (plain functions) --------------------------------

/// Push the picked faces out by `distance` along `direction` (any length; (0,0,0) = straight out, the
/// averaged face direction, like Mesh::ExtrudeFaces) and bridge the rim with side walls. `endScale` then
/// resizes the moved face about its own middle (1 = same size, 0.5 = half: a tapered push). The picked
/// triangle numbers stay valid and are the moved face. Returns true when the mesh changed; false with `error`
/// for bad numbers, nothing usable picked or a result over the triangle budget (mesh unchanged).
bool ExtrudeFacesAlong(Mesh& m, const std::vector<int>& tris, const Vec3& direction, float distance,
                       float endScale = 1.0f, std::string* error = nullptr);

/// Inset the picked faces by an even `width` in units: the rim of the picked region moves inward by that
/// distance on every side (a mitre at each corner keeps the border the same width along both edges), unlike
/// Mesh::InsetFaces whose amount is a share of the way to the middle. `depth` then sinks the inner face in by
/// that many units (negative raises it). A width that does not fit is cut down, and `usedWidth` receives the
/// width that was used: just under half the narrowest part (where opposite sides would meet) and just under
/// the width at which the first side of the outline runs out of length (on a single triangle that is the
/// radius of the circle that fits inside it, between a third and a half of its shortest height). Up to that
/// width the result is exact on flat, outward-bulging (convex) regions, a single triangle included; a region
/// with a notch can still fold at the notch. The picked triangle numbers stay valid
/// and are the inner face. Returns true when the mesh changed.
bool InsetFacesByWidth(Mesh& m, const std::vector<int>& tris, float width, float depth = 0.0f,
                       std::string* error = nullptr, float* usedWidth = nullptr);

/// Copies in a circle: the model plus `count` - 1 copies turned about `axis` (0 = X, 1 = Y, 2 = Z) through
/// `centre`. Over a full turn (360 degrees or more) the copies are `totalDegrees` / `count` apart, so 6 copies
/// sit 60 degrees apart; over a part turn the first and last copy sit at the two ends of the arc. Picture
/// wrap, slots and colours are copied exactly. Returns false (mesh unchanged, `error` says why) for a count
/// under 2, a bad axis or number, an empty mesh, or a result over the triangle budget.
bool RadialArray(Mesh& m, int count, int axis, float totalDegrees = 360.0f, const Vec3& centre = Vec3{0, 0, 0},
                 std::string* error = nullptr);

/// Copies in rows: `countX` x `countY` x `countZ` copies, `spacing` apart on each axis (uses Mesh::Array once
/// per axis). Returns false (mesh unchanged) when every count is 1, a count is under 1, a number is bad or the
/// result would pass the triangle budget.
bool GridArray(Mesh& m, int countX, int countY, int countZ, const Vec3& spacing, std::string* error = nullptr);

} // namespace okay::modeling
