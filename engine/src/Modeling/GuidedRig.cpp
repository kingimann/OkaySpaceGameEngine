// Skeletons and skin weights as scene objects (GuidedRig.hpp). Written from the engine's own SkinnedMesh and humanoid
// bone rules (Components/SkinnedMesh.hpp: v' = mesh^-1 * jointWorld * inverseBind * v, so a bone's inverse bind is
// its bind-pose world matrix inverted times the model's world matrix); no outside code.
#include "okay/Modeling/GuidedRig.hpp"
#include "okay/Components/MeshRenderer.hpp"
#include "okay/Components/SkinnedMesh.hpp"
#include <algorithm>
#include <cmath>
#include <set>

namespace okay::modeling::guided {

namespace {

// Bone objects under `root`, in the order of `joints` (each under its parent bone).
std::vector<GameObject*> MakeBones(Scene& scene, GameObject* root, const std::vector<RigJoint>& joints) {
    std::vector<GameObject*> bones(joints.size(), nullptr);
    for (size_t i = 0; i < joints.size(); ++i) {
        GameObject* b = scene.CreateGameObject(joints[i].name);
        const int p = joints[i].parent;
        b->transform->SetParent(p < 0 ? root->transform : bones[(size_t)p]->transform, false);
        b->transform->localPosition = p < 0 ? joints[i].pos : joints[i].pos - joints[(size_t)p].pos;
        bones[i] = b;
    }
    return bones;
}

// A SkinnedMesh on `body` bound to `mesh` and `bones`, weights by distance to the bones.
void BindSkin(GameObject* body, const Mesh& mesh, const std::vector<GameObject*>& bones, const std::vector<RigJoint>& joints) {
    auto* sm = body->GetComponent<SkinnedMesh>();
    if (!sm) sm = body->AddComponent<SkinnedMesh>();
    sm->bind = mesh;
    sm->joints.clear(); sm->jointNames.clear(); sm->inverseBind.clear();
    const Mat4 meshWorld = body->transform->LocalToWorldMatrix();
    for (size_t i = 0; i < bones.size(); ++i) {
        sm->joints.push_back(bones[i]->transform);
        sm->jointNames.push_back(joints[i].name);
        sm->inverseBind.push_back(bones[i]->transform->LocalToWorldMatrix().Inverse() * meshWorld);
    }
    SkinVertices(mesh.vertices, joints, sm->jointIdx, sm->jointWt);
}

bool Finite(const Vec3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

} // namespace

GameObject* BuildRiggedHuman(Scene& scene, const Recipe& recipe, const std::string& name, std::string* why) {
    std::vector<RigJoint> joints;
    if (!HumanoidSkeleton(recipe, joints)) { if (why) *why = "only a human has a skeleton"; return nullptr; }
    const PolyMesh pm = Create(recipe);
    Mesh mesh = pm.ToMesh();
    mesh.name = "";
    if (DetailOf(recipe) >= 0.9f && (int)recipe.Param("style", 0) != 1) mesh.ComputeAutoSmoothNormals(40.0f);   // the same shading the editor gives a human

    GameObject* root = scene.CreateGameObject(name);
    const std::vector<GameObject*> bones = MakeBones(scene, root, joints);
    GameObject* body = scene.CreateGameObject("Body");
    body->transform->SetParent(root->transform, false);
    auto* mr = body->AddComponent<MeshRenderer>();
    mr->mesh = mesh;
    mr->color = Color{1, 1, 1, 1};   // faces carry their own colours
    BindSkin(body, mesh, bones, joints);
    return root;
}

std::vector<RigJoint> ChainSkeleton(const Mesh& mesh, int bones, int axis) {
    std::vector<RigJoint> out;
    if (mesh.vertices.empty()) return out;
    bones = std::clamp(bones, 1, 64);
    axis = std::clamp(axis, 0, 2);
    Vec3 lo, hi;
    mesh.Bounds(lo, hi);
    if (!Finite(lo) || !Finite(hi)) return out;
    const Vec3 mid = (lo + hi) * 0.5f;
    for (int i = 0; i < bones; ++i) {
        RigJoint j;
        j.name = "bone_" + std::to_string(i + 1);
        j.parent = i - 1;
        Vec3 a = mid, b = mid;
        (&a.x)[axis] = (&lo.x)[axis] + ((&hi.x)[axis] - (&lo.x)[axis]) * (float)i / (float)bones;
        (&b.x)[axis] = (&lo.x)[axis] + ((&hi.x)[axis] - (&lo.x)[axis]) * (float)(i + 1) / (float)bones;
        j.pos = a;
        j.tail = b;
        out.push_back(j);
    }
    return out;
}

bool HumanoidSkeletonFor(const Mesh& mesh, std::vector<RigJoint>& out) {
    out.clear();
    if (mesh.vertices.empty()) return false;
    RegisterBuiltinTemplates();
    const Template* human = Registry::Instance().Find("human");
    if (!human) return false;
    const Recipe r = DefaultRecipe(*human);
    std::vector<RigJoint> base;
    if (!HumanoidSkeleton(r, base)) return false;
    // The default human's own bounds, so its skeleton can be carried into the mesh's bounds part by part.
    const Mesh body = Create(r).ToMesh();
    Vec3 blo, bhi, lo, hi;
    body.Bounds(blo, bhi);
    mesh.Bounds(lo, hi);
    if (!Finite(lo) || !Finite(hi)) return false;
    const Vec3 bs = bhi - blo, s = hi - lo;
    if (!(s.x > 0 && s.y > 0 && s.z > 0) || !(bs.x > 0 && bs.y > 0 && bs.z > 0)) return false;
    auto carry = [&](const Vec3& p) { return Vec3{lo.x + (p.x - blo.x) / bs.x * s.x, lo.y + (p.y - blo.y) / bs.y * s.y, lo.z + (p.z - blo.z) / bs.z * s.z}; };
    for (RigJoint j : base) { j.pos = carry(j.pos); j.tail = carry(j.tail); out.push_back(j); }
    return true;
}

std::string CheckSkeleton(const std::vector<RigJoint>& joints) {
    if (joints.empty()) return "There are no bones.";
    if (joints.size() > 256) return "There are " + std::to_string(joints.size()) + " bones; at most 256 are allowed.";
    std::set<std::string> names;
    for (std::size_t i = 0; i < joints.size(); ++i) {
        const RigJoint& j = joints[i];
        const std::string which = "Bone " + std::to_string(i) + (j.name.empty() ? "" : " (" + j.name + ")");
        if (j.name.empty()) return which + " has no name.";
        if (!names.insert(j.name).second) return which + ": the name is used twice.";
        if (j.parent >= (int)i || j.parent < -1) return which + ": its parent must be an earlier bone (or -1 for none).";
        if (!Finite(j.pos) || !Finite(j.tail)) return which + ": a position is not a number.";
        if ((j.tail - j.pos).Magnitude() <= 1e-6f) return which + ": its tail is on its head (a bone needs a length).";
    }
    return "";
}

SkinReport CheckSkinWeights(const std::vector<std::array<int, 4>>& idx, const std::vector<std::array<float, 4>>& wt, int bones) {
    SkinReport r;
    r.vertices = (int)std::min(idx.size(), wt.size());
    r.perBone.assign((std::size_t)std::max(0, bones), 0);
    for (int v = 0; v < r.vertices; ++v) {
        float sum = 0;
        int used = 0;
        for (int k = 0; k < 4; ++k) {
            const float w = wt[(std::size_t)v][k];
            const int b = idx[(std::size_t)v][k];
            if (!(w > 0) || b < 0 || b >= bones) continue;
            sum += w;
            if (w > 0.01f) { ++used; ++r.perBone[(std::size_t)b]; }
        }
        if (used == 0) ++r.unweighted;
        else if (std::fabs(sum - 1.0f) > 1e-3f) ++r.badSums;
        r.maxInfluences = std::max(r.maxInfluences, used);
    }
    for (int n : r.perBone) if (n == 0) ++r.unusedBones;
    return r;
}

bool RigObject(Scene& scene, GameObject* object, const std::vector<RigJoint>& joints, std::string* why) {
    auto* mr = object ? object->GetComponent<MeshRenderer>() : nullptr;
    if (!mr || mr->mesh.vertices.empty()) { if (why) *why = object ? object->name + " has no model to rig." : "No object."; return false; }
    const std::string bad = CheckSkeleton(joints);
    if (!bad.empty()) { if (why) *why = bad; return false; }
    // A skeleton made before goes: its bone objects (the joints the old SkinnedMesh named) are removed with it.
    if (auto* old = object->GetComponent<SkinnedMesh>()) {
        std::vector<GameObject*> gone;
        for (Transform* t : old->joints) if (t && t->gameObject && t->gameObject != object) gone.push_back(t->gameObject);
        for (GameObject* g : gone) {
            // Only the top of each old bone chain: its children go with it.
            const bool underAnother = std::any_of(gone.begin(), gone.end(), [&](GameObject* o) { return o != g && g->transform->IsChildOf(o->transform); });
            if (!underAnother) scene.DestroyImmediate(g);
        }
        old->joints.clear();
    }
    BindSkin(object, mr->mesh, MakeBones(scene, object, joints), joints);
    return true;
}

} // namespace okay::modeling::guided
