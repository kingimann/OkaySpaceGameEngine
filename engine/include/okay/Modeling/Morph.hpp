#pragma once
// Body plans, base meshes and shape targets (docs/design/modeling_expansion.md section 2.8, tracker rows M-42 to M-44).
//
// A body plan (human, quadruped, bird, fish) is built by our own code as ONE closed mesh of four-sided faces: a cage is
// grown from a slab by extruding rings along the torso, the limbs, the neck and head, the tail, fins and wings (each
// ring becomes an edge loop: around the joints there are loops just above and below), then smoothed by two rounds of
// Catmull-Clark subdivision; on a human, insets before the second round put loops around the eyes and the mouth. The
// faces carry part names (torso, leg_l, arm_r, neck, head, tail, wing_l, fin ...), and the plan's skeleton is made from
// the same numbers, so its joints sit inside the shape.
//
// Shape targets are per-corner offsets on the base: each target is the base rebuilt with one set of proportions
// changed (taller legs, a heavier body, an older stoop ...) minus the base, so mixing them is a weighted sum
// (base + sum of weight * offsets) of meshes with the same corners. Sliders (age, weight, muscle, leg length ...) map to
// target weights; height (or, for animals, size) is an even scale at the end. The idea of one base mesh plus targets
// mixed by macro sliders is from MakeHuman's documentation; its mesh, targets and body data are NOT used (rule 19a):
// the base mesh, every target and every number are our own, typed from general knowledge of proportions.
//
// Clothing (FitClothing): a shell over the body's faces of chosen parts, pushed out along the corner normals by an
// ease, with its open edges finished by a hem (a band turned inward), each corner taking the skin weights of the body
// corner it was made from, so it follows the body's skeleton.
//
// Written from: Catmull and Clark, "Recursively generated B-spline surfaces on arbitrary topological meshes" (1978) for
// the smoothing (PolyOps CatmullClark), box modelling by extrusion as general practice, and MakeHuman's published
// description of targets and macro sliders. Our own code.
#include "okay/Modeling/Guided.hpp"
#include "okay/Modeling/PolyMesh.hpp"
#include <map>
#include <string>
#include <vector>

namespace okay::modeling::morph {

enum class BodyPlan { Human, Quadruped, Bird, Fish };
/// "human", "quadruped", "bird", "fish". False for another word.
bool BodyPlanFromWord(const std::string& word, BodyPlan& out);
const char* BodyPlanWord(BodyPlan plan);

/// One slider of a body plan: its range and default, and what it does in plain words.
struct SliderInfo { std::string id; float min = 0, max = 1, def = 0.5f; std::string about; };
/// The sliders of a plan, in order. Every plan has "size" (human: "height", in metres).
const std::vector<SliderInfo>& SlidersOf(BodyPlan plan);
/// Named slider settings ("child", "elderly", "heavy"; "dog", "cat", "horse"; "eagle", "sparrow"; "trout" ...).
struct Preset { std::string id; std::map<std::string, float> sliders; std::string about; };
const std::vector<Preset>& PresetsOf(BodyPlan plan);

/// One shape target: an offset per base corner (and per joint head and tail of the plan's skeleton).
struct ShapeTarget {
    std::string name, about;
    std::vector<Vec3> offsets;
    std::vector<Vec3> jointOffsets, tailOffsets;
};

/// A body plan's base mesh (the neutral shape), its skeleton and its targets. Built once per plan and kept.
struct BodyBase {
    BodyPlan plan = BodyPlan::Human;
    PolyMesh base;                       ///< four-sided faces only, closed, with part names
    std::vector<guided::RigJoint> joints;
    std::vector<ShapeTarget> targets;
    const ShapeTarget* Find(const std::string& name) const;
};
/// `low`: one round of smoothing fewer (about a quarter of the faces: a game character at crowd or mobile detail);
/// the same loops, parts, skeleton and targets.
const BodyBase& BaseOf(BodyPlan plan, bool low = false);

/// The target weights that slider values give (sliders not named take their default). Unknown slider names and values
/// out of range give false with `why` (nothing written).
bool TargetWeights(BodyPlan plan, const std::map<std::string, float>& sliders, std::map<std::string, float>& weights, std::string* why = nullptr);
/// The base with the targets mixed in (unknown target names are skipped), the skeleton moved the same way.
PolyMesh MixTargets(const BodyBase& body, const std::map<std::string, float>& weights, std::vector<guided::RigJoint>* joints = nullptr);

/// A body from slider values: the targets mixed, then scaled evenly so its height (human) or its size slider is met,
/// standing on y = 0 with its feet centred on x = z = 0, facing +z. `weights` receives the target weights used.
struct Character {
    PolyMesh mesh;
    std::vector<guided::RigJoint> joints;
    std::map<std::string, float> weights;
    float scale = 1;                      ///< the even scale applied after mixing
};
bool MakeCharacter(BodyPlan plan, const std::map<std::string, float>& sliders, Character& out, std::string* why = nullptr, bool low = false);

// ---- Clothing ----------------------------------------------------------------------------------------------------------

/// The garments FitClothing knows, and the body parts each covers (on a human).
struct GarmentInfo { std::string id; std::vector<std::string> parts; std::string about; };
const std::vector<GarmentInfo>& Garments();

struct ClothingOptions {
    float ease = 0.012f;        ///< how far the shell stands off the skin, in units
    float thickness = 0.004f;   ///< the cloth's thickness (the hem turns in by this much)
    float hem = 0.02f;          ///< the hem band's width along the body
    /// Faces of a covered part are left out where their middle is below this share of the part's length from its far end
    /// (sleeves and trouser legs that stop short): {part: share 0..1}. Empty = whole parts.
    std::map<std::string, float> shorten;
};
/// A garment over `body` (a PolyMesh with part names, such as a Character's): the faces of the garment's parts, pushed
/// out along the smoothed corner normals by `ease`, given a thickness, and every open edge finished with a hem. The
/// result is a closed shell (part name: the garment id). `fromCorner` receives, per corner of the result, the body
/// corner it was made from (for its skin weights). False with `why` when the garment is unknown or covers nothing.
bool FitClothing(const PolyMesh& body, const std::string& garment, const ClothingOptions& opt, PolyMesh& out,
                 std::vector<int>* fromCorner = nullptr, std::string* why = nullptr);

} // namespace okay::modeling::morph
