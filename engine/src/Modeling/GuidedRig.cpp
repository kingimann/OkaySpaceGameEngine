// Skeletons and skin weights as scene objects (GuidedRig.hpp). Written from the engine's own SkinnedMesh and humanoid
// bone rules (Components/SkinnedMesh.hpp: v' = mesh^-1 * jointWorld * inverseBind * v, so a bone's inverse bind is
// its bind-pose world matrix inverted times the model's world matrix); no outside code.
// Heat weights are written from Baran and Popovic, "Automatic Rigging and Animation of 3D Characters" (SIGGRAPH 2007),
// section 4 (the equation and the visibility rule), with the cotangent Laplacian of Pinkall and Polthier, "Computing
// Discrete Minimal Surfaces and Their Conjugates" (1993) and the grid walk of Amanatides and Woo, "A Fast Voxel Traversal
// Algorithm for Ray Tracing" (1987); the deformation test from the benchmark's rule (docs/design/modeling_expansion.md
// section 3). Our own code.
#include "okay/Modeling/GuidedRig.hpp"
#include "okay/Components/MeshRenderer.hpp"
#include "okay/Components/SkinnedMesh.hpp"
#include "okay/Modeling/MeshDescribe.hpp"
#include "okay/Modeling/SparseSolve.hpp"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <numeric>
#include <functional>
#include <set>
#include <unordered_map>

namespace okay::modeling::guided {

namespace {

// Bone objects under `root`, in the order of `joints` (each under its parent bone).
// A bone with an `axis` is turned so its own x axis is that axis (its turn relative to the model is kept in `rel`, so
// its children's places are written in its turned frame).
std::vector<GameObject*> MakeBones(Scene& scene, GameObject* root, const std::vector<RigJoint>& joints) {
    std::vector<GameObject*> bones(joints.size(), nullptr);
    std::vector<Quat> rel(joints.size(), Quat::Identity);
    for (size_t i = 0; i < joints.size(); ++i) {
        GameObject* b = scene.CreateGameObject(joints[i].name);
        const int p = joints[i].parent;
        b->transform->SetParent(p < 0 ? root->transform : bones[(size_t)p]->transform, false);
        const Quat parentRel = p < 0 ? Quat::Identity : rel[(size_t)p];
        const Vec3 offset = p < 0 ? joints[i].pos : joints[i].pos - joints[(size_t)p].pos;
        if (joints[i].axis.SqrMagnitude() > 1e-12f) rel[i] = Quat::FromToRotation(Vec3{1, 0, 0}, joints[i].axis.Normalized());
        else rel[i] = parentRel;
        b->transform->localPosition = parentRel.Conjugate() * offset;
        b->transform->localRotation = (parentRel.Conjugate() * rel[i]).Normalized();
        bones[i] = b;
    }
    return bones;
}

// Each corner on the bone named after its part (the part of the first face that uses it), else on bone 0.
void PartWeights(const Mesh& mesh, const std::vector<RigJoint>& joints, std::vector<std::array<int, 4>>& idx, std::vector<std::array<float, 4>>& wt) {
    idx.assign(mesh.vertices.size(), {0, 0, 0, 0});
    wt.assign(mesh.vertices.size(), {1, 0, 0, 0});
    if (!mesh.HasParts()) return;
    std::vector<int> boneOfPart(mesh.partNames.size(), 0);
    for (std::size_t p = 0; p < mesh.partNames.size(); ++p)
        for (std::size_t j = 0; j < joints.size(); ++j) if (joints[j].name == BoneNameForPart(mesh.partNames[p])) boneOfPart[p] = (int)j;
    std::vector<char> done(mesh.vertices.size(), 0);
    for (int t = 0; t < mesh.TriangleCount(); ++t) {
        const int part = mesh.triPart[(std::size_t)t];
        if (part < 0 || part >= (int)boneOfPart.size()) continue;
        for (int k = 0; k < 3; ++k) {
            const int v = mesh.triangles[(std::size_t)t * 3 + k];
            if (done[(std::size_t)v]) continue;
            done[(std::size_t)v] = 1;
            idx[(std::size_t)v][0] = boneOfPart[(std::size_t)part];
        }
    }
}

// A SkinnedMesh on `body` bound to `mesh` and `bones`, weights by heat (or by distance, or by part).
void BindSkin(GameObject* body, const Mesh& mesh, const std::vector<GameObject*>& bones, const std::vector<RigJoint>& joints,
              SkinWeighting weighting = SkinWeighting::Heat) {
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
    if (weighting == SkinWeighting::Parts) PartWeights(mesh, joints, sm->jointIdx, sm->jointWt);
    else if (weighting != SkinWeighting::Heat || !HeatSkinWeights(mesh, joints, sm->jointIdx, sm->jointWt))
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
    return RigObject(scene, object, joints, SkinWeighting::Heat, why);
}

bool RigObject(Scene& scene, GameObject* object, const std::vector<RigJoint>& joints, SkinWeighting weighting, std::string* why) {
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
    BindSkin(object, mr->mesh, MakeBones(scene, object, joints), joints, weighting);
    return true;
}

// ---- Heat-diffusion weights -------------------------------------------------------------------------------------------------
namespace {

// The nearest point of segment a-b to p.
Vec3 NearestOnSegment(const Vec3& p, const Vec3& a, const Vec3& b) {
    const Vec3 ab = b - a;
    const float l2 = Vec3::Dot(ab, ab);
    float t = l2 > 1e-12f ? Vec3::Dot(p - a, ab) / l2 : 0.0f;
    t = std::min(1.0f, std::max(0.0f, t));
    return a + ab * t;
}

// Triangles in a grid of cubes, to ask whether a straight line crosses any face. The line is walked cell by cell
// (Amanatides and Woo 1987); each triangle is tested once per question.
struct FaceGrid {
    const std::vector<Vec3>* pos = nullptr;
    const std::vector<std::array<int, 3>>* tris = nullptr;
    Vec3 lo;
    float cell = 1;
    int nx = 1, ny = 1, nz = 1;
    std::vector<std::vector<int>> cells;
    std::vector<unsigned> stamp;
    unsigned now = 0;

    void Build(const std::vector<Vec3>& p, const std::vector<std::array<int, 3>>& t) {
        pos = &p; tris = &t;
        Vec3 hi = p.empty() ? Vec3{0, 0, 0} : p[0];
        lo = hi;
        for (const Vec3& v : p) { lo = {std::min(lo.x, v.x), std::min(lo.y, v.y), std::min(lo.z, v.z)}; hi = {std::max(hi.x, v.x), std::max(hi.y, v.y), std::max(hi.z, v.z)}; }
        const Vec3 ext = hi - lo;
        const float longest = std::max(ext.x, std::max(ext.y, ext.z));
        // About 2 triangles' width per cell, at most 96 cells along the longest side.
        double edge = 0;
        for (const auto& f : t) edge += (p[(size_t)f[1]] - p[(size_t)f[0]]).Magnitude();
        cell = std::max((float)(2.0 * edge / std::max<size_t>(1, t.size())), longest / 96.0f);
        if (!(cell > 0)) cell = 1;
        lo = lo - Vec3{cell * 0.01f, cell * 0.01f, cell * 0.01f};
        nx = std::max(1, (int)std::ceil((ext.x + cell * 0.02f) / cell));
        ny = std::max(1, (int)std::ceil((ext.y + cell * 0.02f) / cell));
        nz = std::max(1, (int)std::ceil((ext.z + cell * 0.02f) / cell));
        cells.assign((size_t)nx * ny * nz, {});
        for (int i = 0; i < (int)t.size(); ++i) {
            Vec3 a = p[(size_t)t[(size_t)i][0]], b = a;
            for (int k = 1; k < 3; ++k) { const Vec3 v = p[(size_t)t[(size_t)i][k]]; a = {std::min(a.x, v.x), std::min(a.y, v.y), std::min(a.z, v.z)}; b = {std::max(b.x, v.x), std::max(b.y, v.y), std::max(b.z, v.z)}; }
            const int x0 = Cx(a.x, lo.x, nx), x1 = Cx(b.x, lo.x, nx), y0 = Cx(a.y, lo.y, ny), y1 = Cx(b.y, lo.y, ny), z0 = Cx(a.z, lo.z, nz), z1 = Cx(b.z, lo.z, nz);
            for (int x = x0; x <= x1; ++x) for (int y = y0; y <= y1; ++y) for (int z = z0; z <= z1; ++z) cells[Index(x, y, z)].push_back(i);
        }
        stamp.assign(t.size(), 0);
    }
    int Cx(float v, float o, int n) const { return std::min(n - 1, std::max(0, (int)std::floor((v - o) / cell))); }
    size_t Index(int x, int y, int z) const { return ((size_t)z * ny + y) * nx + x; }

    // True when the open segment p-q passes through the inside of a face.
    bool Blocked(const Vec3& p, const Vec3& q) {
        if (++now == 0) { std::fill(stamp.begin(), stamp.end(), 0u); now = 1; }
        int c[3] = {Cx(p.x, lo.x, nx), Cx(p.y, lo.y, ny), Cx(p.z, lo.z, nz)};
        const int end[3] = {Cx(q.x, lo.x, nx), Cx(q.y, lo.y, ny), Cx(q.z, lo.z, nz)};
        const float d[3] = {q.x - p.x, q.y - p.y, q.z - p.z};
        const float o[3] = {p.x, p.y, p.z}, l[3] = {lo.x, lo.y, lo.z};
        int step[3];
        float tMax[3], tDelta[3];
        for (int a = 0; a < 3; ++a) {
            step[a] = d[a] > 0 ? 1 : (d[a] < 0 ? -1 : 0);
            if (step[a] == 0) { tMax[a] = 2.0f; tDelta[a] = 2.0f; continue; }
            const float edge = l[a] + (float)(c[a] + (step[a] > 0 ? 1 : 0)) * cell;
            tMax[a] = (edge - o[a]) / d[a];
            tDelta[a] = cell / std::fabs(d[a]);
        }
        for (int guard = 0; guard < nx + ny + nz + 3; ++guard) {
            for (int f : cells[Index(c[0], c[1], c[2])]) {
                if (stamp[(size_t)f] == now) continue;
                stamp[(size_t)f] = now;
                const auto& t = (*tris)[(size_t)f];
                if (SegmentCrossesTriangle(p, q, (*pos)[(size_t)t[0]], (*pos)[(size_t)t[1]], (*pos)[(size_t)t[2]])) return true;
            }
            if (c[0] == end[0] && c[1] == end[1] && c[2] == end[2]) break;
            const int a = tMax[0] < tMax[1] ? (tMax[0] < tMax[2] ? 0 : 2) : (tMax[1] < tMax[2] ? 1 : 2);
            if (tMax[a] > 1.0f) break;
            c[a] += step[a];
            const int n = a == 0 ? nx : (a == 1 ? ny : nz);
            if (c[a] < 0 || c[a] >= n) break;
            tMax[a] += tDelta[a];
        }
        return false;
    }
};

int Find(std::vector<int>& up, int a) { while (up[(size_t)a] != a) { up[(size_t)a] = up[(size_t)up[(size_t)a]]; a = up[(size_t)a]; } return a; }

} // namespace

bool HeatSkinWeights(const Mesh& mesh, const std::vector<RigJoint>& joints, std::vector<std::array<int, 4>>& idx,
                     std::vector<std::array<float, 4>>& wt, HeatWeightReport* report) {
    const auto t0 = std::chrono::steady_clock::now();
    const int nb = (int)joints.size();
    if (nb == 0 || mesh.vertices.empty()) return false;
    // Corners joined by place; triangles over the joined corners (those with two corners at one place are left out).
    const std::vector<int> weld = WeldIds(mesh);
    int n = 0;
    for (int w : weld) n = std::max(n, w + 1);
    std::vector<Vec3> P((size_t)n);
    for (size_t i = 0; i < weld.size(); ++i) P[(size_t)weld[i]] = mesh.vertices[i];
    std::vector<std::array<int, 3>> tris;
    tris.reserve(mesh.triangles.size() / 3);
    for (size_t t = 0; t + 2 < mesh.triangles.size(); t += 3) {
        const int a = weld[(size_t)mesh.triangles[t]], b = weld[(size_t)mesh.triangles[t + 1]], c = weld[(size_t)mesh.triangles[t + 2]];
        if (a == b || b == c || a == c) continue;
        tris.push_back({a, b, c});
    }
    // The cotangent Laplacian (edge weight: half the cotangents of the two corners facing the edge) and each corner's
    // area (a third of its triangles). Weights are held at or above a small floor, so the matrix stays positive and no
    // weight leaves 0..1 on badly shaped triangles.
    std::unordered_map<std::uint64_t, double> edgeW;
    edgeW.reserve(tris.size() * 3);
    std::vector<double> area((size_t)n, 0.0);
    std::vector<int> up((size_t)n);
    std::iota(up.begin(), up.end(), 0);
    auto key = [](int a, int b) { if (a > b) std::swap(a, b); return ((std::uint64_t)(std::uint32_t)a << 32) | (std::uint32_t)b; };
    for (const auto& t : tris) {
        const Vec3 A = P[(size_t)t[0]], B = P[(size_t)t[1]], C = P[(size_t)t[2]];
        const double ar = 0.5 * (double)Vec3::Cross(B - A, C - A).Magnitude();
        for (int k = 0; k < 3; ++k) area[(size_t)t[(size_t)k]] += ar / 3.0;
        for (int k = 0; k < 3; ++k) {
            const int i = t[(size_t)k], j = t[(size_t)((k + 1) % 3)], o = t[(size_t)((k + 2) % 3)];
            const Vec3 u = P[(size_t)i] - P[(size_t)o], v = P[(size_t)j] - P[(size_t)o];
            const double cr = (double)Vec3::Cross(u, v).Magnitude();
            const double cot = cr > 1e-20 ? (double)Vec3::Dot(u, v) / cr : 0.0;
            edgeW[key(i, j)] += 0.5 * cot;
            const int ri = Find(up, i), rj = Find(up, j);
            if (ri != rj) up[(size_t)ri] = rj;
        }
    }
    // The nearest bone each corner sees: the straight line from the corner to the bone's nearest point crosses no face.
    FaceGrid grid;
    grid.Build(P, tris);
    Vec3 lo = P[0], hi = P[0];
    for (const Vec3& v : P) { lo = {std::min(lo.x, v.x), std::min(lo.y, v.y), std::min(lo.z, v.z)}; hi = {std::max(hi.x, v.x), std::max(hi.y, v.y), std::max(hi.z, v.z)}; }
    const float minD = std::max(1e-6f, (hi - lo).Magnitude() * 1e-4f);
    std::vector<int> nearest((size_t)n, -1), anyNearest((size_t)n, 0);
    std::vector<float> nearD((size_t)n, 0), anyD((size_t)n, 0);
    std::vector<std::pair<float, int>> order((size_t)nb);
    HeatWeightReport rep;
    rep.corners = n;
    for (int v = 0; v < n; ++v) {
        for (int b = 0; b < nb; ++b) order[(size_t)b] = {(P[(size_t)v] - NearestOnSegment(P[(size_t)v], joints[(size_t)b].pos, joints[(size_t)b].tail)).Magnitude(), b};
        std::sort(order.begin(), order.end());
        anyNearest[(size_t)v] = order[0].second;
        anyD[(size_t)v] = std::max(minD, order[0].first);
        for (const auto& od : order) {
            const Vec3 q = NearestOnSegment(P[(size_t)v], joints[(size_t)od.second].pos, joints[(size_t)od.second].tail);
            const Vec3 start = P[(size_t)v] + (q - P[(size_t)v]) * 1e-3f;
            if (!grid.Blocked(start, q)) { nearest[(size_t)v] = od.second; nearD[(size_t)v] = std::max(minD, od.first); break; }
        }
        if (nearest[(size_t)v] < 0) ++rep.unseen;
    }
    // Pieces where no corner sees a bone (an eye inside the head, a shirt over the body): their nearest bones heat them.
    std::vector<char> seen((size_t)n, 0), piece((size_t)n, 0);
    for (int v = 0; v < n; ++v) { piece[(size_t)Find(up, v)] = 1; if (nearest[(size_t)v] >= 0) seen[(size_t)Find(up, v)] = 1; }
    for (int v = 0; v < n; ++v) if (piece[(size_t)v]) { ++rep.pieces; if (!seen[(size_t)v]) ++rep.blindPieces; }
    for (int v = 0; v < n; ++v)
        if (!seen[(size_t)Find(up, v)]) { nearest[(size_t)v] = anyNearest[(size_t)v]; nearD[(size_t)v] = anyD[(size_t)v]; }
    // The matrix: L + diag(area * H), H = 1 / d^2 for a corner with a bone (Baran and Popovic's c = 1).
    std::vector<double> diagH((size_t)n, 0.0);
    for (int v = 0; v < n; ++v) if (nearest[(size_t)v] >= 0) diagH[(size_t)v] = area[(size_t)v] / ((double)nearD[(size_t)v] * nearD[(size_t)v]);
    std::vector<std::vector<std::pair<int, double>>> rows((size_t)n);
    std::vector<double> diag(diagH);
    for (const auto& kv : edgeW) {
        const int i = (int)(kv.first >> 32), j = (int)(kv.first & 0xffffffffu);
        const double w = std::min(1e3, std::max(1e-3, kv.second));
        rows[(size_t)i].push_back({j, -w});
        rows[(size_t)j].push_back({i, -w});
        diag[(size_t)i] += w; diag[(size_t)j] += w;
    }
    SparseMatrix A;
    A.n = n;
    A.start.assign((size_t)n + 1, 0);
    for (int i = 0; i < n; ++i) {
        A.col.push_back(i); A.val.push_back(diag[(size_t)i] > 0 ? diag[(size_t)i] : 1.0);
        for (const auto& e : rows[(size_t)i]) { A.col.push_back(e.first); A.val.push_back(e.second); }
        A.start[(size_t)i + 1] = (int)A.col.size();
    }
    // One solve per bone. A corner on a piece of its own with no faces keeps no Laplacian row: its diagonal is H alone.
    std::vector<float> W((size_t)n * nb, 0.0f);
    std::vector<double> rhs((size_t)n), x((size_t)n);
    for (int b = 0; b < nb; ++b) {
        bool any = false;
        for (int v = 0; v < n; ++v) { rhs[(size_t)v] = nearest[(size_t)v] == b ? diagH[(size_t)v] : 0.0; x[(size_t)v] = nearest[(size_t)v] == b ? 1.0 : 0.0; any |= rhs[(size_t)v] > 0; }
        if (!any) continue;   // a bone no corner is nearest to: its weight is 0 everywhere
        SolveCG(A, rhs, x, std::max(200, std::min(4000, n)), 1e-7);
        ++rep.solverSteps;
        for (int v = 0; v < n; ++v) W[(size_t)v * nb + b] = (float)std::min(1.0, std::max(0.0, x[(size_t)v]));
    }
    // Each corner: its 4 largest weights, those under 0.02 dropped, adding up to 1.
    idx.assign(mesh.vertices.size(), {0, 0, 0, 0});
    wt.assign(mesh.vertices.size(), {0, 0, 0, 0});
    for (size_t i = 0; i < mesh.vertices.size(); ++i) {
        const int v = weld[i];
        const float* row = &W[(size_t)v * nb];
        int best[4] = {-1, -1, -1, -1};
        for (int b = 0; b < nb; ++b) {
            if (!(row[b] > 0)) continue;
            for (int k = 0; k < 4; ++k)
                if (best[k] < 0 || row[b] > row[best[k]]) { for (int m = 3; m > k; --m) best[m] = best[m - 1]; best[k] = b; break; }
        }
        float sum = 0;
        for (int k = 0; k < 4; ++k) if (best[k] >= 0) sum += row[best[k]];
        float kept = 0;
        for (int k = 0; k < 4; ++k)
            if (best[k] >= 0 && sum > 0 && row[best[k]] / sum >= 0.02f) { idx[i][(size_t)k] = best[k]; wt[i][(size_t)k] = row[best[k]]; kept += row[best[k]]; }
        if (kept <= 0) { idx[i] = {nearest[(size_t)v] >= 0 ? nearest[(size_t)v] : anyNearest[(size_t)v], 0, 0, 0}; wt[i] = {1, 0, 0, 0}; continue; }
        for (int k = 0; k < 4; ++k) wt[i][(size_t)k] /= kept;
    }
    rep.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    if (report) *report = rep;
    return true;
}

// ---- The deformation test ---------------------------------------------------------------------------------------------------
namespace {

// The cone volume from `apex` to the triangles `tris` of `v` (signed; a closed region around the apex gives its volume).
double ConeVolume(const std::vector<Vec3>& v, const std::vector<int>& triangles, const std::vector<int>& tris, const Vec3& apex) {
    double sum = 0;
    for (int t : tris) {
        const Vec3 a = v[(size_t)triangles[(size_t)t * 3]] - apex, b = v[(size_t)triangles[(size_t)t * 3 + 1]] - apex, c = v[(size_t)triangles[(size_t)t * 3 + 2]] - apex;
        sum += (double)Vec3::Dot(a, Vec3::Cross(b, c)) / 6.0;
    }
    return sum;
}

} // namespace

RigTestReport TestRig(GameObject* object, float degrees, float maxVolumeChange, const std::vector<std::string>& only) {
    const auto t0 = std::chrono::steady_clock::now();
    RigTestReport rep;
    rep.degrees = degrees;
    rep.maxVolumeChange = maxVolumeChange;
    auto* sm = object ? object->GetComponent<SkinnedMesh>() : nullptr;
    if (!sm || !sm->Ready() || sm->jointIdx.size() != sm->bind.vertices.size() || sm->jointWt.size() != sm->bind.vertices.size()) {
        rep.message = object ? object->name + " has no skin to test (give it a skeleton with model.rig first)." : "No object.";
        return rep;
    }
    const int nj = (int)sm->joints.size();
    for (Transform* t : sm->joints) if (!t) { rep.message = "A bone of the skin is missing."; return rep; }
    const Mesh& bind = sm->bind;
    const int nt = bind.TriangleCount();
    const std::vector<int> weld = WeldIds(bind);
    const Mat4 meshInv = object->transform->LocalToWorldMatrix().Inverse();
    // The skin in the current pose of every bone (as the SkinnedMesh deforms it).
    auto deform = [&](Mesh& out) { sm->DeformInto(out); };
    Mesh rest;
    deform(rest);
    std::vector<std::pair<int, int>> restPairs;
    SelfIntersectingTriangles(rest, weld, 50000000LL, &restPairs);
    const std::set<std::pair<int, int>> crossedBefore(restPairs.begin(), restPairs.end());
    // The surface as a graph of joined corners, for the walk along the surface between two crossing faces.
    int nw = 0;
    for (int w : weld) nw = std::max(nw, w + 1);
    std::vector<std::vector<std::pair<int, float>>> nbr((size_t)nw);
    double edgeSum = 0;
    for (int t = 0; t < nt; ++t)
        for (int k = 0; k < 3; ++k) {
            const int a = bind.triangles[(size_t)t * 3 + k], b = bind.triangles[(size_t)t * 3 + (k + 1) % 3];
            const float len = (rest.vertices[(size_t)a] - rest.vertices[(size_t)b]).Magnitude();
            nbr[(size_t)weld[(size_t)a]].push_back({weld[(size_t)b], len});
            edgeSum += len;
        }
    const float avgEdge = nt ? (float)(edgeSum / (3.0 * nt)) : 0.0f;
    auto centre = [&](const Mesh& m, int t) { return (m.vertices[(size_t)m.triangles[(size_t)t * 3]] + m.vertices[(size_t)m.triangles[(size_t)t * 3 + 1]] + m.vertices[(size_t)m.triangles[(size_t)t * 3 + 2]]) * (1.0f / 3.0f); };
    // Two crossing faces are one fold of the bend's own crease when the way between them along the surface (before the
    // bend) is not much longer than the straight line: the surface folded onto itself. When it is much longer (the
    // inside of the other thigh, the side of the body under an arm), the parts pass through each other.
    std::vector<float> dist((size_t)nw, 1e30f);
    std::vector<int> touched;
    auto isFold = [&](int ta, int tb) {
        const float straight = (centre(rest, ta) - centre(rest, tb)).Magnitude();
        const float limit = 2.0f * straight + 2.0f * avgEdge;
        for (int v : touched) dist[(size_t)v] = 1e30f;
        touched.clear();
        std::vector<std::pair<float, int>> heap;
        for (int k = 0; k < 3; ++k) { const int v = weld[(size_t)bind.triangles[(size_t)ta * 3 + k]]; dist[(size_t)v] = 0; touched.push_back(v); heap.push_back({0.0f, v}); }
        std::set<int> goal;
        for (int k = 0; k < 3; ++k) goal.insert(weld[(size_t)bind.triangles[(size_t)tb * 3 + k]]);
        std::make_heap(heap.begin(), heap.end(), std::greater<>());
        while (!heap.empty()) {
            std::pop_heap(heap.begin(), heap.end(), std::greater<>());
            const auto [d, v] = heap.back();
            heap.pop_back();
            if (d > dist[(size_t)v]) continue;
            if (goal.count(v)) return true;
            for (const auto& e : nbr[(size_t)v]) {
                const float nd = d + e.second;
                if (nd > limit || nd >= dist[(size_t)e.first]) continue;
                if (dist[(size_t)e.first] >= 1e29f) touched.push_back(e.first);
                dist[(size_t)e.first] = nd;
                heap.push_back({nd, e.first});
                std::push_heap(heap.begin(), heap.end(), std::greater<>());
            }
        }
        return false;
    };
    auto parentJoint = [&](int j) {
        Transform* p = sm->joints[(size_t)j]->Parent();
        for (int k = 0; k < nj; ++k) if (sm->joints[(size_t)k] == p) return k;
        return -1;
    };
    Mesh bent;
    for (int j = 0; j < nj; ++j) {
        const int pj = parentJoint(j);
        if (pj < 0) continue;
        const std::string name = j < (int)sm->jointNames.size() ? sm->jointNames[(size_t)j] : sm->joints[(size_t)j]->gameObject->name;
        if (!only.empty() && std::find(only.begin(), only.end(), name) == only.end()) continue;
        Transform* jt = sm->joints[(size_t)j];
        // The bones that follow: this one and everything under it; and the region: faces with a corner on them or on the parent.
        std::vector<char> moves((size_t)nj, 0), region((size_t)nj, 0);
        for (int k = 0; k < nj; ++k) moves[(size_t)k] = sm->joints[(size_t)k] == jt || sm->joints[(size_t)k]->IsChildOf(jt);
        for (int k = 0; k < nj; ++k) region[(size_t)k] = moves[(size_t)k] || k == pj;
        std::vector<int> tris;
        for (int t = 0; t < nt; ++t) {
            bool in = false;
            for (int c = 0; c < 3 && !in; ++c) {
                const int v = bind.triangles[(size_t)t * 3 + c];
                for (int k = 0; k < 4; ++k) {
                    const int b = sm->jointIdx[(size_t)v][(size_t)k];
                    if (sm->jointWt[(size_t)v][(size_t)k] > 0.01f && b >= 0 && b < nj && region[(size_t)b]) { in = true; break; }
                }
            }
            if (in) tris.push_back(t);
        }
        JointBend jb;
        jb.bone = name;
        jb.regionTriangles = (int)tris.size();
        // The axis: the bone's own x axis, or across the bone and the model's front when x runs along the bone.
        const Vec3 head = jt->Position();
        Vec3 dir{0, 0, 0};
        int children = 0;
        for (int k = 0; k < nj; ++k) if (sm->joints[(size_t)k]->Parent() == jt) { dir = dir + (sm->joints[(size_t)k]->Position() - head); ++children; }
        if (children == 0 || dir.SqrMagnitude() < 1e-12f) dir = head - sm->joints[(size_t)pj]->Position();
        dir = dir.SqrMagnitude() > 1e-12f ? dir.Normalized() : Vec3{0, 1, 0};
        Vec3 axis = jt->TransformDirection(Vec3{1, 0, 0}).Normalized();
        if (std::fabs(Vec3::Dot(axis, dir)) > 0.866f) {
            const Vec3 front = object->transform->TransformDirection(Vec3{0, 0, 1}).Normalized();
            axis = Vec3::Cross(dir, front);
            if (axis.SqrMagnitude() < 1e-6f) axis = Vec3::Cross(dir, object->transform->TransformDirection(Vec3{1, 0, 0}));
            axis = axis.Normalized();
        }
        const Vec3 apex = meshInv.MultiplyPoint(head);
        const double before = ConeVolume(rest.vertices, bind.triangles, tris, apex);
        const Quat saved = jt->localRotation;
        for (int side = 0; side < 2; ++side) {
            jt->SetRotation((Quat::AngleAxis(side == 0 ? degrees : -degrees, axis) * jt->Rotation()).Normalized());
            deform(bent);
            jt->localRotation = saved;
            const double after = ConeVolume(bent.vertices, bind.triangles, tris, apex);
            jb.volumeChange[side] = std::fabs(before) > 1e-12 ? (float)(std::fabs(after - before) / std::fabs(before)) : 0.0f;
            std::vector<char> inRegion((size_t)nt, 0);
            for (int t : tris) inRegion[(size_t)t] = 1;
            std::vector<std::pair<int, int>> pairs;
            SelfIntersectingTriangles(bent, weld, 50000000LL, &pairs);
            std::set<int> through, folded;
            for (const auto& pr : pairs) {
                if (crossedBefore.count(pr) || (!inRegion[(size_t)pr.first] && !inRegion[(size_t)pr.second])) continue;
                std::set<int>& into = isFold(pr.first, pr.second) ? folded : through;
                if (inRegion[(size_t)pr.first]) into.insert(pr.first);
                if (inRegion[(size_t)pr.second]) into.insert(pr.second);
            }
            for (int t : through) folded.erase(t);
            jb.newCrossings[side] = (int)through.size();
            jb.creaseFolds[side] = (int)folded.size();
        }
        auto good = [&](int s) { return jb.volumeChange[s] <= maxVolumeChange && jb.newCrossings[s] == 0; };
        if (good(0) != good(1)) jb.better = good(0) ? 0 : 1;
        else jb.better = (jb.newCrossings[1] < jb.newCrossings[0] || (jb.newCrossings[1] == jb.newCrossings[0] && jb.volumeChange[1] < jb.volumeChange[0])) ? 1 : 0;
        jb.passed = good(jb.better);
        ++rep.tested;
        if (jb.passed) ++rep.passed;
        rep.worstVolumeChange = std::max(rep.worstVolumeChange, jb.volumeChange[jb.better]);
        rep.newCrossings += jb.newCrossings[jb.better];
        rep.creaseFolds += jb.creaseFolds[jb.better];
        rep.joints.push_back(jb);
    }
    rep.ok = true;
    rep.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    if (rep.tested == 0) rep.message = "The skeleton has no joint to bend (every bone needs a parent bone to bend against).";
    else {
        char buf[200];
        std::snprintf(buf, sizeof buf, "%d of %d joints keep their shape bent %.0f degrees (worst volume change %.1f%%, %d faces passing through other parts, %d folded in the creases).",
                      rep.passed, rep.tested, (double)degrees, (double)rep.worstVolumeChange * 100.0, rep.newCrossings, rep.creaseFolds);
        rep.message = buf;
    }
    return rep;
}

RigTestReport ChooseSkinMethod(GameObject* object, bool* dualQuaternion) {
    auto* sm = object ? object->GetComponent<SkinnedMesh>() : nullptr;
    if (!sm) return TestRig(object);
    sm->method = (int)SkinnedMesh::Method::Linear;
    RigTestReport linear = TestRig(object);
    sm->method = (int)SkinnedMesh::Method::DualQuaternion;
    RigTestReport dq = TestRig(object);
    const bool useDq = dq.ok && dq.passed > linear.passed;
    sm->method = (int)(useDq ? SkinnedMesh::Method::DualQuaternion : SkinnedMesh::Method::Linear);
    if (dualQuaternion) *dualQuaternion = useDq;
    return useDq ? dq : linear;
}

// ---- Skeletons from the shape ------------------------------------------------------------------------------------------------

std::string BoneNameForPart(const std::string& part) {
    std::string o;
    for (char c : part) o += (std::isalnum((unsigned char)c) || c == '_') ? c : '_';
    return o.empty() ? std::string("part") : o;
}

std::vector<SliceBlob> SliceMesh(const Mesh& mesh, int axis, float value, float cell) {
    std::vector<SliceBlob> out;
    if (!(cell > 0) || mesh.vertices.empty()) return out;
    const int a1 = (axis + 1) % 3, a2 = (axis + 2) % 3;
    std::vector<Vec3> pts;
    for (std::size_t t = 0; t + 2 < mesh.triangles.size(); t += 3) {
        Vec3 cut[2];
        int n = 0;
        for (int k = 0; k < 3 && n < 2; ++k) {
            const Vec3 p = mesh.vertices[(std::size_t)mesh.triangles[t + (std::size_t)k]], q = mesh.vertices[(std::size_t)mesh.triangles[t + (std::size_t)((k + 1) % 3)]];
            const float dp = (&p.x)[axis] - value, dq = (&q.x)[axis] - value;
            if ((dp < 0) == (dq < 0) || dp == dq) continue;
            cut[n++] = p + (q - p) * (dp / (dp - dq));
        }
        if (n < 2) continue;
        const int steps = std::max(1, (int)std::ceil((cut[1] - cut[0]).Magnitude() / (cell * 0.5f)));
        for (int i = 0; i <= steps; ++i) pts.push_back(cut[0] + (cut[1] - cut[0]) * ((float)i / (float)steps));
    }
    if (pts.empty()) return out;
    // Points to cells, then cells joined to their eight neighbours.
    std::unordered_map<std::uint64_t, std::vector<int>> cells;
    auto key = [](long long x, long long y) { return ((std::uint64_t)(std::uint32_t)(int)x << 32) | (std::uint32_t)(int)y; };
    for (std::size_t i = 0; i < pts.size(); ++i)
        cells[key((long long)std::floor((&pts[i].x)[a1] / cell), (long long)std::floor((&pts[i].x)[a2] / cell))].push_back((int)i);
    std::unordered_map<std::uint64_t, int> blobOf;
    for (const auto& kv : cells) {
        if (blobOf.count(kv.first)) continue;
        const int id = (int)out.size();
        out.push_back({});
        std::vector<std::uint64_t> stack{kv.first};
        blobOf[kv.first] = id;
        SliceBlob b;
        b.lo = Vec3{1e30f, 1e30f, 1e30f};
        b.hi = Vec3{-1e30f, -1e30f, -1e30f};
        Vec3 sum{0, 0, 0};
        while (!stack.empty()) {
            const std::uint64_t c = stack.back();
            stack.pop_back();
            for (int i : cells[c]) {
                const Vec3 p = pts[(std::size_t)i];
                sum = sum + p; ++b.points;
                b.lo = {std::min(b.lo.x, p.x), std::min(b.lo.y, p.y), std::min(b.lo.z, p.z)};
                b.hi = {std::max(b.hi.x, p.x), std::max(b.hi.y, p.y), std::max(b.hi.z, p.z)};
            }
            const long long cx = (long long)(int)(std::uint32_t)(c >> 32), cy = (long long)(int)(std::uint32_t)(c & 0xffffffffu);
            for (int dx = -1; dx <= 1; ++dx)
                for (int dy = -1; dy <= 1; ++dy) {
                    const std::uint64_t nk = key(cx + dx, cy + dy);
                    if (cells.count(nk) && !blobOf.count(nk)) { blobOf[nk] = id; stack.push_back(nk); }
                }
        }
        b.centre = sum * (1.0f / (float)std::max(1, b.points));
        out[(std::size_t)id] = b;
    }
    std::sort(out.begin(), out.end(), [](const SliceBlob& x, const SliceBlob& y) { return x.points > y.points; });
    return out;
}

namespace {

// The blob of a slice nearest a point (in the slice's plane), or the largest when `near` is not given.
const SliceBlob* NearestBlob(const std::vector<SliceBlob>& blobs, const Vec3* near, int axis) {
    const SliceBlob* best = nullptr;
    float bd = 1e30f;
    for (const SliceBlob& b : blobs) {
        if (!near) return &b;
        Vec3 d = b.centre - *near;
        (&d.x)[axis] = 0;
        if (d.SqrMagnitude() < bd) { bd = d.SqrMagnitude(); best = &b; }
    }
    return best;
}

void AddJoint(std::vector<RigJoint>& out, const std::string& name, const std::string& parent, Vec3 head, Vec3 tail) {
    RigJoint j;
    j.name = name;
    for (std::size_t i = 0; i < out.size(); ++i) if (out[i].name == parent) j.parent = (int)i;
    j.pos = head;
    j.tail = (tail - head).SqrMagnitude() > 1e-10f ? tail : head + Vec3{0, 0.01f, 0};
    out.push_back(j);
}

// Feet: the separate blobs of a slice near the ground, the largest `want` of them that are not tiny.
std::vector<SliceBlob> Feet(const Mesh& m, float y, float cell, int want) {
    std::vector<SliceBlob> b = SliceMesh(m, 1, y, cell);
    std::vector<SliceBlob> out;
    const int biggest = b.empty() ? 0 : b[0].points;
    for (const SliceBlob& x : b) if (x.points * 6 >= biggest && (int)out.size() < want) out.push_back(x);
    return out;
}

// Trace a limb from a foot up to `top`: at each height, the blob nearest the last one.
std::vector<Vec3> TraceUp(const Mesh& m, Vec3 foot, float top, float cell, int steps) {
    std::vector<Vec3> path{foot};
    for (int i = 1; i <= steps; ++i) {
        const float y = foot.y + (top - foot.y) * (float)i / (float)steps;
        const std::vector<SliceBlob> b = SliceMesh(m, 1, y, cell);
        const Vec3 last = path.back();
        const SliceBlob* n = NearestBlob(b, &last, 1);
        path.push_back(n ? Vec3{n->centre.x, y, n->centre.z} : Vec3{last.x, y, last.z});
    }
    return path;
}

// Trace along z from `from` to `toZ`: at each step, the blob nearest the last point (chooser may prefer the highest).
std::vector<Vec3> TraceZ(const Mesh& m, Vec3 from, float toZ, float cell, int steps, bool highest) {
    std::vector<Vec3> path{from};
    for (int i = 1; i <= steps; ++i) {
        const float z = from.z + (toZ - from.z) * (float)i / (float)steps;
        const std::vector<SliceBlob> b = SliceMesh(m, 2, z, cell);
        if (b.empty()) break;
        const Vec3 last = path.back();
        const SliceBlob* n = nullptr;
        if (highest) { for (const SliceBlob& x : b) if (!n || x.centre.y > n->centre.y) n = &x; }
        else n = NearestBlob(b, &last, 2);
        path.push_back({n->centre.x, n->centre.y, z});
    }
    return path;
}

} // namespace

bool BodyPlanSkeletonFor(const Mesh& mesh, const std::string& plan, std::vector<RigJoint>& out, std::string* why) {
    out.clear();
    if (mesh.vertices.empty() || mesh.triangles.empty()) { if (why) *why = "The model is empty."; return false; }
    Vec3 lo, hi;
    mesh.Bounds(lo, hi);
    const Vec3 ext = hi - lo;
    if (!(ext.x > 0 && ext.y > 0 && ext.z > 0)) { if (why) *why = "The model has no size in one direction."; return false; }
    const float H = ext.y, L = ext.z;
    const float cell = std::max(ext.x, std::max(ext.y, ext.z)) / 60.0f;
    if (plan == "fish") {
        // A spine through the middles of slices along z, from the middle to the head and back to the tail.
        std::vector<Vec3> mids;
        for (int i = 0; i <= 8; ++i) {
            const float z = lo.z + L * (0.04f + 0.92f * (float)i / 8.0f);
            const std::vector<SliceBlob> b = SliceMesh(mesh, 2, z, cell);
            mids.push_back(b.empty() ? Vec3{(lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f, z} : Vec3{b[0].centre.x, b[0].centre.y, z});
        }
        AddJoint(out, "spine_1", "", mids[4], mids[6]);
        AddJoint(out, "head", "spine_1", mids[6], Vec3{mids[8].x, mids[8].y, hi.z});
        AddJoint(out, "spine_2", "spine_1", mids[4], mids[3]);
        AddJoint(out, "spine_3", "spine_2", mids[3], mids[1]);
        AddJoint(out, "tail", "spine_3", mids[1], Vec3{mids[0].x, mids[0].y, lo.z});
        return true;
    }
    if (plan == "quadruped" || plan == "bird") {
        const int nFeet = plan == "bird" ? 2 : 4;
        std::vector<SliceBlob> feet = Feet(mesh, lo.y + H * 0.06f, cell, nFeet);
        if ((int)feet.size() < nFeet) {
            if (why) *why = "Found " + std::to_string(feet.size()) + " feet near the ground; a " + plan + " needs " + std::to_string(nFeet) + ".";
            return false;
        }
        std::sort(feet.begin(), feet.end(), [](const SliceBlob& a, const SliceBlob& b) { return a.centre.z > b.centre.z; });   // front first
        // The belly: the lowest slice where the legs have joined one body (one blob spanning the feet).
        const float feetSpanZ = feet.front().centre.z - feet.back().centre.z;
        float belly = lo.y + H * 0.5f;
        for (int i = 2; i <= 40; ++i) {
            const float y = lo.y + H * 0.025f * (float)i;
            const std::vector<SliceBlob> b = SliceMesh(mesh, 1, y, cell);
            if (!b.empty() && b[0].hi.z - b[0].lo.z >= std::max(feetSpanZ * 0.8f, L * 0.2f) && b[0].hi.x - b[0].lo.x >= (hi.x - lo.x) * 0.3f) { belly = y; break; }
        }
        // The body's middle height over the back and the front feet.
        auto bodyMid = [&](float z) {
            const std::vector<SliceBlob> b = SliceMesh(mesh, 2, z, cell);
            const SliceBlob* best = nullptr;
            for (const SliceBlob& x : b) if (x.hi.y > belly && (!best || x.points > best->points)) best = &x;
            return best ? Vec3{0.5f * (lo.x + hi.x), std::max(belly + 0.02f * H, best->centre.y), z} : Vec3{0.5f * (lo.x + hi.x), belly + 0.15f * H, z};
        };
        if (plan == "quadruped") {
            SliceBlob fl = feet[0], fr = feet[1], bl = feet[2], br = feet[3];
            if (fl.centre.x < fr.centre.x) std::swap(fl, fr);
            if (bl.centre.x < br.centre.x) std::swap(bl, br);
            const float backZ = 0.5f * (bl.centre.z + br.centre.z), frontZ = 0.5f * (fl.centre.z + fr.centre.z);
            const Vec3 hipJ = bodyMid(backZ), chestJ = bodyMid(frontZ), midJ = bodyMid(0.5f * (backZ + frontZ));
            const std::vector<Vec3> fwd = TraceZ(mesh, chestJ, hi.z - L * 0.02f, cell, 6, true);
            std::size_t top = 0;
            for (std::size_t i = 0; i < fwd.size(); ++i) if (fwd[i].y > fwd[top].y) top = i;
            const Vec3 headJ = top > 0 ? fwd[top] : chestJ + Vec3{0, 0.1f * H, 0.2f * L};
            AddJoint(out, "hips", "", hipJ, midJ);
            AddJoint(out, "spine", "hips", midJ, chestJ);
            AddJoint(out, "chest", "spine", chestJ, fwd.size() > 1 ? fwd[std::max<std::size_t>(1, top / 2)] : headJ);
            AddJoint(out, "neck", "chest", out.back().tail, headJ);
            AddJoint(out, "head", "neck", headJ, Vec3{fwd.back().x, fwd.back().y, hi.z});
            if (backZ - lo.z > L * 0.1f) {
                const std::vector<Vec3> back = TraceZ(mesh, hipJ, lo.z + L * 0.01f, cell, 6, false);
                const Vec3 mid = back[back.size() / 2];
                AddJoint(out, "tail_1", "hips", hipJ + (back.size() > 1 ? (back[1] - hipJ) * 0.5f : Vec3{0, 0, -0.01f}), mid);
                AddJoint(out, "tail_2", "tail_1", mid, Vec3{back.back().x, back.back().y, lo.z});
            }
            const SliceBlob* legs[4] = {&bl, &br, &fl, &fr};
            const char* names[4][3] = {{"back_thigh_l", "back_shin_l", "back_foot_l"}, {"back_thigh_r", "back_shin_r", "back_foot_r"},
                                       {"front_upper_l", "front_lower_l", "front_foot_l"}, {"front_upper_r", "front_lower_r", "front_foot_r"}};
            for (int k = 0; k < 4; ++k) {
                const Vec3 foot{legs[k]->centre.x, lo.y + H * 0.06f, legs[k]->centre.z};
                const float topY = belly + (std::max(hipJ.y, chestJ.y) - belly) * 0.4f;
                const std::vector<Vec3> path = TraceUp(mesh, foot, topY, cell, 6);
                const Vec3 knee = path[3], hipTop = path.back();
                AddJoint(out, names[k][0], k < 2 ? "hips" : "chest", hipTop, knee);
                AddJoint(out, names[k][1], names[k][0], knee, foot);
                AddJoint(out, names[k][2], names[k][1], foot, Vec3{foot.x, lo.y + H * 0.02f, legs[k]->hi.z});
            }
            return true;
        }
        // Bird: two feet, the body above them.
        SliceBlob fl = feet[0], fr = feet[1];
        if (fl.centre.x < fr.centre.x) std::swap(fl, fr);
        const float footZ = 0.5f * (fl.centre.z + fr.centre.z);
        const Vec3 hipJ = bodyMid(footZ);
        // The head: the highest point's slice; the tail: the back end.
        const std::vector<SliceBlob> topSlice = SliceMesh(mesh, 1, hi.y - H * 0.08f, cell);
        const Vec3 headJ = topSlice.empty() ? Vec3{hipJ.x, hi.y - H * 0.1f, hipJ.z} : topSlice[0].centre;
        const Vec3 chestJ = hipJ + (headJ - hipJ) * 0.45f, neckJ = hipJ + (headJ - hipJ) * 0.75f;
        AddJoint(out, "hips", "", hipJ, chestJ);
        AddJoint(out, "chest", "hips", chestJ, neckJ);
        AddJoint(out, "neck", "chest", neckJ, headJ);
        AddJoint(out, "head", "neck", headJ, Vec3{headJ.x, headJ.y, hi.z});
        AddJoint(out, "tail", "hips", hipJ, Vec3{hipJ.x, lo.y + (hipJ.y - lo.y) * 0.6f, lo.z});
        const SliceBlob* legs[2] = {&fl, &fr};
        const char* names[2][3] = {{"thigh_l", "shin_l", "foot_l"}, {"thigh_r", "shin_r", "foot_r"}};
        for (int k = 0; k < 2; ++k) {
            const Vec3 foot{legs[k]->centre.x, lo.y + H * 0.06f, legs[k]->centre.z};
            const std::vector<Vec3> path = TraceUp(mesh, foot, belly + (hipJ.y - belly) * 0.3f, cell, 6);
            AddJoint(out, names[k][0], "hips", path.back(), path[3]);
            AddJoint(out, names[k][1], names[k][0], path[3], foot);
            AddJoint(out, names[k][2], names[k][1], foot, Vec3{foot.x, lo.y + H * 0.02f, legs[k]->hi.z});
        }
        return true;
    }
    if (why) *why = "There is no body plan '" + plan + "' (quadruped, bird or fish).";
    return false;
}

bool PartsSkeletonFor(const Mesh& mesh, std::vector<RigJoint>& out, std::string* why) {
    out.clear();
    if (!mesh.HasParts() || mesh.partNames.empty()) { if (why) *why = "The model has no parts (faces with part names) to hinge."; return false; }
    struct P { Vec3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f}; int tris = 0; };
    std::vector<P> parts(mesh.partNames.size());
    Vec3 lo, hi;
    mesh.Bounds(lo, hi);
    for (int t = 0; t < mesh.TriangleCount(); ++t) {
        const int p = mesh.triPart[(std::size_t)t];
        if (p < 0 || p >= (int)parts.size()) continue;
        ++parts[(std::size_t)p].tris;
        for (int k = 0; k < 3; ++k) {
            const Vec3 v = mesh.vertices[(std::size_t)mesh.triangles[(std::size_t)t * 3 + k]];
            P& q = parts[(std::size_t)p];
            q.lo = {std::min(q.lo.x, v.x), std::min(q.lo.y, v.y), std::min(q.lo.z, v.z)};
            q.hi = {std::max(q.hi.x, v.x), std::max(q.hi.y, v.y), std::max(q.hi.z, v.z)};
        }
    }
    auto lower = [](std::string s) { for (char& c : s) c = (char)std::tolower((unsigned char)c); return s; };
    auto has = [&](const std::string& name, std::initializer_list<const char*> words) { const std::string n = lower(name); for (const char* w : words) if (n.find(w) != std::string::npos) return true; return false; };
    int body = -1;
    for (std::size_t p = 0; p < parts.size(); ++p) if (parts[p].tris > 0 && has(mesh.partNames[p], {"body", "base", "frame", "chassis"})) { body = (int)p; break; }
    if (body < 0) for (std::size_t p = 0; p < parts.size(); ++p) if (parts[p].tris > 0 && (body < 0 || parts[p].tris > parts[(std::size_t)body].tris)) body = (int)p;
    const Vec3 mid = (lo + hi) * 0.5f;
    const Vec3 rootHead{mid.x, lo.y, mid.z};
    AddJoint(out, body >= 0 ? BoneNameForPart(mesh.partNames[(std::size_t)body]) : std::string("root"), "", rootHead, rootHead + Vec3{0, std::max(0.01f, (hi.y - lo.y) * 0.5f), 0});
    const std::string root = out[0].name;
    const Vec3 axes[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    for (std::size_t p = 0; p < parts.size(); ++p) {
        if ((int)p == body || parts[p].tris == 0) continue;
        const P& q = parts[p];
        const Vec3 e = q.hi - q.lo, c = (q.lo + q.hi) * 0.5f;
        int order[3] = {0, 1, 2};
        std::sort(order, order + 3, [&](int a, int b) { return (&e.x)[a] < (&e.x)[b]; });   // thinnest first
        const float thin = (&e.x)[order[0]], midE = (&e.x)[order[1]], longE = (&e.x)[order[2]];
        const std::string& name = mesh.partNames[p];
        RigJoint j;
        j.name = BoneNameForPart(name);
        for (const RigJoint& k : out) if (k.name == j.name) j.name += "_" + std::to_string(p);
        j.parent = 0;
        const bool round = midE > 0 && longE / midE < 1.25f && thin < 0.6f * midE;
        if (has(name, {"wheel", "tyre", "tire"}) || (round && !has(name, {"door", "lid", "hatch", "gate", "flap", "hinge"}))) {
            j.pos = c;
            j.axis = axes[order[0]];
            j.tail = c + Vec3{0, std::max(0.01f, midE * 0.5f), 0};
            if (order[0] == 1) j.tail = c + Vec3{0, 0, std::max(0.01f, midE * 0.5f)};
        } else if (has(name, {"door", "lid", "hatch", "gate", "flap", "hinge"}) || thin < 0.25f * midE) {
            if (order[0] != 1) {   // upright slab: turns about an upright edge
                j.axis = {0, 1, 0};
                const int along = order[0] == 0 ? 2 : 0;   // the slab's horizontal direction
                Vec3 edge = c;
                if (along == 2) edge.z = q.hi.z; else edge.x = q.lo.x;
                j.pos = Vec3{edge.x, q.lo.y, edge.z};
                j.tail = Vec3{edge.x, q.hi.y, edge.z};
                if ((j.tail - j.pos).SqrMagnitude() < 1e-8f) j.tail = j.pos + Vec3{0, 0.01f, 0};
            } else {               // lying slab: turns about the edge nearest the model's middle
                const int along = (&e.x)[0] >= (&e.x)[2] ? 0 : 2;   // the hinge runs along the slab's long side
                const int across = along == 0 ? 2 : 0;
                Vec3 a = c, b = c;
                const float nearEnd = std::fabs((&q.lo.x)[across] - (&mid.x)[across]) < std::fabs((&q.hi.x)[across] - (&mid.x)[across]) ? (&q.lo.x)[across] : (&q.hi.x)[across];
                (&a.x)[across] = nearEnd; (&b.x)[across] = nearEnd;
                (&a.x)[along] = (&q.lo.x)[along]; (&b.x)[along] = (&q.hi.x)[along];
                j.pos = a; j.tail = b;
                j.axis = axes[along];
            }
        } else {
            j.pos = c;
            j.tail = c + Vec3{0, std::max(0.01f, e.y * 0.5f), 0};
        }
        out.push_back(j);
    }
    if (out.size() < 2) { if (why) *why = "The model has only one part: nothing to hinge."; return false; }
    return true;
}

} // namespace okay::modeling::guided
