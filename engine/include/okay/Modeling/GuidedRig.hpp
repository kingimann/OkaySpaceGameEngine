#pragma once
// Skeletons and skin weights as objects in a scene, so the animation system can drive a model like any imported rigged
// one (see Render/ModelImport.hpp AttachCharacterModelRoot, and Components/HumanoidRetarget.hpp):
//   - a Guided human built with its own fitted skeleton (BuildRiggedHuman);
//   - any object that has a model: a skeleton from a list of bones, a chain along its length, or the 15-bone humanoid
//     skeleton fitted to its bounds (RigObject), with weights by heat diffusion (HeatSkinWeights, the default) or by
//     distance to the bones (SkinVertices);
//   - the deformation test (TestRig): bend each joint and measure the volume kept and new crossing faces.
#include "okay/Modeling/Guided.hpp"
#include "okay/Scene/Scene.hpp"
#include <string>
#include <vector>

namespace okay::modeling::guided {

/// Build the model from `recipe` (a "human") as a skinned character: a root object with a "Body" object (MeshRenderer +
/// SkinnedMesh) and the 15 bone objects from HumanoidSkeleton() as a hierarchy, weights from SkinVertices(). The root is not
/// parented to anything. Returns null with `why` set when the recipe has no skeleton.
GameObject* BuildRiggedHuman(Scene& scene, const Recipe& recipe, const std::string& name, std::string* why = nullptr);

/// A chain of `bones` bones (1 to 64) through the middle of `mesh` along `axis` (0 X, 1 Y, 2 Z), from its low end to
/// its high end: a tail, a rope, a tentacle, a tree trunk. Bone 0 is the root; each next one is its child.
std::vector<RigJoint> ChainSkeleton(const Mesh& mesh, int bones, int axis = 1);
/// The 15-bone humanoid skeleton of the default Guided human, scaled to the bounds of `mesh` (which should stand on +Y,
/// face +Z, with its left on +X). False when the mesh has no size.
bool HumanoidSkeletonFor(const Mesh& mesh, std::vector<RigJoint>& out);
/// Plain checks of a bone list: a name for every bone, each name once, parents earlier in the list (or -1), real
/// positions, a tail away from the head. Empty when fine, else the first problem in plain words.
std::string CheckSkeleton(const std::vector<RigJoint>& joints);

/// What the skin weights look like.
struct SkinReport {
    int vertices = 0;
    int unweighted = 0;          ///< vertices with no weight (they would not move)
    int badSums = 0;             ///< vertices whose weights do not add up to 1 (within 0.001)
    int maxInfluences = 0;       ///< the most bones one vertex follows
    std::vector<int> perBone;    ///< vertices each bone moves (weight above 0.01)
    int unusedBones = 0;         ///< bones that move no vertex
    bool Sound() const { return unweighted == 0 && badSums == 0; }
};
SkinReport CheckSkinWeights(const std::vector<std::array<int, 4>>& idx, const std::vector<std::array<float, 4>>& wt, int bones);

/// Give `object` (it must have a MeshRenderer) a skeleton: one child object per bone (bone positions are in the
/// object's own space), a SkinnedMesh bound to its model, and weights from SkinVertices(). An existing SkinnedMesh
/// and the bone objects it named are replaced. Returns false with `why` set (nothing changed) when the object has no
/// model or the bone list fails CheckSkeleton.
bool RigObject(Scene& scene, GameObject* object, const std::vector<RigJoint>& joints, std::string* why = nullptr);

/// How skin weights are worked out.
enum class SkinWeighting {
    Distance,   ///< SkinVertices: the three nearest bones by distance (fast; bleeds across close parts)
    Heat,       ///< HeatSkinWeights: heat spread over the surface from the bones each corner can see
    Parts,      ///< each corner follows the bone named after its part (Mesh::triPart), else the first bone: machines
};

// ---- Skeletons from the shape (body plans) --------------------------------------------------------------------------------
/// A slice of a mesh: the plane `axis` = `value` cuts the faces, and the cut is grouped into separate outlines (a leg,
/// the body, a tail), each with its middle and box.
struct SliceBlob { Vec3 centre, lo, hi; int points = 0; };
std::vector<SliceBlob> SliceMesh(const Mesh& mesh, int axis, float value, float cell);
/// Joints placed from the shape of `mesh` (standing on +y, facing +z) for a body plan, found from slices: "quadruped"
/// (four feet found in a slice near the ground, each leg traced up to the belly, the spine from the hips over the back
/// feet to the shoulders over the front feet, the neck and head traced forward, a tail traced back: 19 bones),
/// "bird" (two feet, the body's middle, the neck and head to the highest front point, the tail to the back: 11 bones),
/// "fish" (a spine through the middles of slices along its length: 5 bones). False with `why` (in plain words, such as
/// "found 3 feet, a quadruped needs 4") when the shape does not show the plan.
bool BodyPlanSkeletonFor(const Mesh& mesh, const std::string& plan, std::vector<RigJoint>& out, std::string* why = nullptr);
/// A machine's skeleton from its parts (Mesh::triPart): a root bone, then one bone per moving part, named after the
/// part ("door/2" gives "door_2"): a wheel (a round, thin part, or one named wheel or tyre) turns about its axle through
/// its middle; a door, lid or flap (a thin slab, or one named door, lid, hatch, gate, flap, hinge) turns about one edge
/// (an upright slab: its front edge, or its left one when it faces front; a lying slab: the edge nearest the model's
/// middle); any other part turns about its middle. The largest part (or one named body or base) is the root's. Use with
/// SkinWeighting::Parts. False with `why` when the mesh has no parts.
bool PartsSkeletonFor(const Mesh& mesh, std::vector<RigJoint>& out, std::string* why = nullptr);
/// The bone name a part gets ("door/2" -> "door_2").
std::string BoneNameForPart(const std::string& part);
/// The same, with the weighting chosen (RigObject above uses Heat).
bool RigObject(Scene& scene, GameObject* object, const std::vector<RigJoint>& joints, SkinWeighting weighting, std::string* why = nullptr);

/// What HeatSkinWeights did.
struct HeatWeightReport {
    int corners = 0;          ///< corners after joining those at one place
    int pieces = 0;           ///< separate pieces of surface (a shirt over a body, an eye)
    int unseen = 0;           ///< corners that see no bone straight through the inside (they take heat from their neighbours)
    int blindPieces = 0;      ///< pieces where no corner sees a bone: their nearest bones heat them anyway
    int solverSteps = 0;      ///< conjugate-gradient steps, all bones together
    double seconds = 0;
};
/// Skin weights by heat diffusion (Baran and Popovic, "Automatic Rigging and Animation of 3D Characters", SIGGRAPH
/// 2007): for each bone, solve (-Laplacian + H) w = H p on the surface, where a corner whose nearest bone it can see
/// (the straight line to it crosses no face) is held toward 1 for that bone and 0 for the others with strength
/// 1 / distance^2, and the cotangent Laplacian spreads the heat smoothly between. Weights follow the surface, so a
/// thigh does not take weight from the other thigh across the gap. Corners at one place are joined first; each corner
/// keeps its 4 largest weights (those under 0.02 dropped), adding up to 1. False (nothing written) without bones or
/// corners.
bool HeatSkinWeights(const Mesh& mesh, const std::vector<RigJoint>& joints, std::vector<std::array<int, 4>>& idx,
                     std::vector<std::array<float, 4>>& wt, HeatWeightReport* report = nullptr);

/// One joint of the deformation test.
struct JointBend {
    std::string bone;
    int regionTriangles = 0;          ///< faces that follow this bone, its children or its parent
    float volumeChange[2] = {0, 0};   ///< bent one way and the other: |volume after - before| / before of that region
    int newCrossings[2] = {0, 0};     ///< faces of the region passing through another part after the bend (not before)
    int creaseFolds[2] = {0, 0};      ///< faces of the region crossing a face of the bend's own crease (reported, not judged)
    int better = 0;                   ///< the direction judged (the one that keeps the shape best)
    bool passed = false;
};
/// The deformation test of a rigged object.
struct RigTestReport {
    bool ok = false;                  ///< false: the object has no skin (`message` says why)
    std::string message;
    float degrees = 90, maxVolumeChange = 0.10f;
    std::vector<JointBend> joints;
    int tested = 0, passed = 0;
    float worstVolumeChange = 0;      ///< of the judged direction, over the joints
    int newCrossings = 0;             ///< of the judged direction, over the joints
    int creaseFolds = 0;              ///< of the judged direction, over the joints
    double seconds = 0;
    bool Passed() const { return ok && tested > 0 && passed == tested; }
};
/// Bend each joint of `object`'s skin (every bone that has a parent bone) by `degrees` one way and then the other, about
/// the bone's own x axis (or, when that runs along the bone, the axis across the bone and the model's front), deform
/// the skin as the SkinnedMesh does (its own method: linear or dual quaternion), and measure the region of faces that
/// follow the bone, its children or its parent: its volume (the cone from the joint to those faces, so an open region
/// is measured too) and the faces that newly cross another face. A new crossing pair is a fold of the crease when the
/// way between the two faces along the surface, before the bend, is at most twice the straight line (plus two edges):
/// the surface folding onto itself inside the bend, which real bodies do too; those are counted as `creaseFolds` and
/// not judged. Any other new crossing is a part passing through another (an arm into the body, a thigh into the
/// other) and fails the joint. A joint passes when one direction keeps the volume within `maxVolumeChange` and has no
/// part passing through another (real joints bend one way; the test does not know which).
/// `only`, when not empty, limits the test to those bone names. The pose is put back afterwards.
RigTestReport TestRig(GameObject* object, float degrees = 90.0f, float maxVolumeChange = 0.10f,
                      const std::vector<std::string>& only = {});
/// Run TestRig with linear blending and with dual-quaternion blending (Kavan et al., "Skinning with Dual Quaternions",
/// I3D 2007; the SkinnedMesh's two methods) and keep on `object` the one that keeps more joints (linear on a tie, as
/// the GPU can skin it). Returns the report of the kept method; `dualQuaternion` says which it is.
RigTestReport ChooseSkinMethod(GameObject* object, bool* dualQuaternion = nullptr);

} // namespace okay::modeling::guided
