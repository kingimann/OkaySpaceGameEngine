#pragma once
// Skeletons and skin weights as objects in a scene, so the animation system can drive a model like any imported rigged
// one (see Render/ModelImport.hpp AttachCharacterModelRoot, and Components/HumanoidRetarget.hpp):
//   - a Guided human built with its own fitted skeleton (BuildRiggedHuman);
//   - any object that has a model: a skeleton from a list of bones, a chain along its length, or the 15-bone humanoid
//     skeleton fitted to its bounds (RigObject), with weights from SkinVertices (distance to the bones).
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

} // namespace okay::modeling::guided
