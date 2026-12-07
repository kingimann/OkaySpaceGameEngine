// The engine's transform hierarchy (engine/src/Scene/Transform.cpp, okay::Transform, compiled into this program) against
// its OkayScript port (okayscript/engine/scene/transform_tree.okay through transform_tree_c.okay). The C++ transforms
// here belong to no GameObject (as the engine's own tests build them), which is the state the port models: the scene's
// root order and names are not part of it. Random forests of 2 to 40 transforms, and wide ones where one parent has 70
// to 150 children (so a child that leaves leaves a hole that is swept out later), each get 250 random steps on both
// sides: local values written directly (zero, negative, tiny and huge scales, unnormalized, zero and NaN rotations),
// reparenting with and without keeping the world pose (cycles refused), world position, rotation and scale set and
// read, the world matrix and its version stamp, points, vectors and directions converted both ways, sibling order
// (index, moves, edges, reorders, detaching all children), IsChildOf, Root, Depth. Every float must have the same bits
// (NaN: both NaN), every answer the same, and the diagnostic counters (chain walk steps, world rebuilds, child-list
// work) and stamps the same numbers: the cache rebuilds exactly what the C++'s does. Our own code.
#include "c_abi.hpp"
#include "okay/Scene/Transform.hpp"
#include "okay/Scene/Scene.hpp"

#include "compare_util.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <memory>
#include <unordered_map>
#include <vector>

// Transform.cpp calls these two only for a transform whose GameObject is in a scene; none here is. Linked so the
// program needs no scene code; reaching one is a bug in this test.
namespace okay {
void Scene::ReorderSibling(GameObject*, GameObject*, bool) { std::abort(); }
std::vector<GameObject*> Scene::Roots() const { std::abort(); }
} // namespace okay

#include "../../../engine/src/Scene/Transform.cpp"

using okay::Quat;
using okay::Transform;
using okay::Vec3;

extern "C" {
OKAY_C uint64_t okay_tt_new();
OKAY_C void okay_tt_free(uint64_t h);
OKAY_C int32_t okay_tt_add(uint64_t h);
OKAY_C void okay_tt_set_local(uint64_t h, int32_t i, Vec3 p, Quat r, Vec3 s);
OKAY_C void okay_tt_get_local(uint64_t h, int32_t i, Vec3* p, Quat* r, Vec3* s);
OKAY_C bool okay_tt_set_parent(uint64_t h, int32_t i, int32_t parent, bool stays);
OKAY_C int32_t okay_tt_parent(uint64_t h, int32_t i);
OKAY_C Vec3 okay_tt_position(uint64_t h, int32_t i);
OKAY_C Quat okay_tt_rotation(uint64_t h, int32_t i);
OKAY_C Vec3 okay_tt_lossy_scale(uint64_t h, int32_t i);
OKAY_C void okay_tt_matrix(uint64_t h, int32_t i, float* out, uint64_t n);
OKAY_C uint64_t okay_tt_world_version(uint64_t h, int32_t i);
OKAY_C void okay_tt_set_position(uint64_t h, int32_t i, Vec3 v);
OKAY_C void okay_tt_set_rotation(uint64_t h, int32_t i, Quat q);
OKAY_C void okay_tt_set_lossy_scale(uint64_t h, int32_t i, Vec3 v);
OKAY_C void okay_tt_translate(uint64_t h, int32_t i, Vec3 delta, int32_t space);
OKAY_C Vec3 okay_tt_convert(uint64_t h, int32_t i, int32_t what, Vec3 v);
OKAY_C int32_t okay_tt_child_count(uint64_t h, int32_t i);
OKAY_C int32_t okay_tt_get_child(uint64_t h, int32_t i, int32_t index);
OKAY_C int32_t okay_tt_sibling_index(uint64_t h, int32_t i);
OKAY_C void okay_tt_set_sibling_index(uint64_t h, int32_t i, int32_t index);
OKAY_C void okay_tt_move_child(uint64_t h, int32_t i, int32_t child, int32_t dir);
OKAY_C void okay_tt_move_child_to_edge(uint64_t h, int32_t i, int32_t child, bool toFront);
OKAY_C void okay_tt_reorder_child(uint64_t h, int32_t i, int32_t child, int32_t anchor, bool after);
OKAY_C void okay_tt_detach_children(uint64_t h, int32_t i);
OKAY_C bool okay_tt_is_child_of(uint64_t h, int32_t i, int32_t ancestor);
OKAY_C int32_t okay_tt_root(uint64_t h, int32_t i);
OKAY_C int32_t okay_tt_depth(uint64_t h, int32_t i);
OKAY_C void okay_tt_counters(uint64_t h, uint64_t* walk, uint64_t* rebuilds, uint64_t* childWork);
}

namespace {

InputRandom rnd(0x7F0A11E5ULL);

float Range(float lo, float hi) { return RandIn(rnd, lo, hi); }

float ScaleAxis() {
    const uint32_t pick = rnd.Below(25);
    if (pick == 0) return 0.0f;
    if (pick == 1) return -Range(0.2f, 3.0f);
    if (pick == 2) return 1e-7f;
    if (pick == 3) return 1e6f;
    return Range(0.2f, 3.0f);
}

Vec3 RandomPoint() {
    const float x = Range(-10.0f, 10.0f);
    const float y = Range(-10.0f, 10.0f);
    const float z = Range(-10.0f, 10.0f);
    return {x, y, z};
}

Vec3 RandomScale() {
    const float x = ScaleAxis();
    const float y = ScaleAxis();
    const float z = ScaleAxis();
    return {x, y, z};
}

Quat RandomQuat() {
    const uint32_t pick = rnd.Below(40);
    if (pick == 0) return {0, 0, 0, 0};
    if (pick == 1) return {std::numeric_limits<float>::quiet_NaN(), 0, 0, 1};
    if (pick == 2) return {0, 0, 0, 1};
    const float x = Range(-1.0f, 1.0f);
    const float y = Range(-1.0f, 1.0f);
    const float z = Range(-1.0f, 1.0f);
    const float w = Range(-1.0f, 1.0f);
    const Quat q{x, y, z, w};
    return pick < 10 ? q : q.Normalized();   // now and then not unit length
}

struct World {
    std::vector<std::unique_ptr<Transform>> cpp;
    std::unordered_map<const Transform*, int> index;
    uint64_t h = 0;
    int Idx(const Transform* t) const { return t ? index.at(t) : -1; }
    Transform* At(int i) const { return i < 0 ? nullptr : cpp[size_t(i)].get(); }
};

int bad = 0;
long long steps = 0;

bool SameQ(const Quat& a, const Quat& b, const char* name, int i) {
    bool ok = SameFloat(a.x, b.x, name, i, true);
    ok = SameFloat(a.y, b.y, name, i, true) && ok;
    ok = SameFloat(a.z, b.z, name, i, true) && ok;
    return SameFloat(a.w, b.w, name, i, true) && ok;
}

bool SameInt(long long a, long long b, const char* name, int i) { return SameIntShown(a, b, name, i); }

// The whole state: every transform's parent, locals and child order, then the counters.
bool CompareAll(World& w, int first, int last, int step) {
    bool ok = true;
    for (int i = first; i < last; ++i) {
        Transform* t = w.At(i);
        ok = SameInt(w.Idx(t->Parent()), okay_tt_parent(w.h, i), "parent", step) && ok;
        Vec3 p, s;
        Quat r;
        okay_tt_get_local(w.h, i, &p, &r, &s);
        ok = SameVec3(t->localPosition, p, "local position", step, true) && ok;
        ok = SameQ(t->localRotation, r, "local rotation", step) && ok;
        ok = SameVec3(t->localScale, s, "local scale", step, true) && ok;
        const int n = t->ChildCount();
        ok = SameInt(n, okay_tt_child_count(w.h, i), "child count", step) && ok;
        for (int k = 0; k < n; ++k) ok = SameInt(w.Idx(t->GetChild(k)), okay_tt_get_child(w.h, i, k), "child", step) && ok;
    }
    uint64_t walk = 0, rebuilds = 0, work = 0;
    okay_tt_counters(w.h, &walk, &rebuilds, &work);
    ok = SameInt((long long)Transform::WorldWalkSteps(), (long long)walk, "walk steps", step) && ok;
    ok = SameInt((long long)Transform::WorldRebuilds(), (long long)rebuilds, "rebuilds", step) && ok;
    ok = SameInt((long long)Transform::ChildListWork(), (long long)work, "child list work", step) && ok;
    return ok;
}

// One random step on transform i of [first, last).
bool Step(World& w, int first, int last, int step) {
    const int n = last - first;
    const int i = first + int(rnd.Below(uint32_t(n)));
    Transform* t = w.At(i);
    const uint32_t op = rnd.Below(22);
    bool ok = true;
    switch (op) {
    case 0: case 1: {   // the public fields, written directly
        const Vec3 p = RandomPoint();
        const Quat r = RandomQuat();
        const Vec3 s = RandomScale();
        t->localPosition = p;
        t->localRotation = r;
        t->localScale = s;
        okay_tt_set_local(w.h, i, p, r, s);
        break;
    }
    case 2: case 3: {   // reparent (sometimes to a root, sometimes to a descendant: refused)
        const uint32_t pick = rnd.Below(8);
        const int parent = pick == 0 ? -1 : first + int(rnd.Below(uint32_t(n)));
        const bool stays = rnd.Below(3) != 0;
        const bool a = t->SetParent(w.At(parent), stays);
        const bool b = okay_tt_set_parent(w.h, i, parent, stays);
        ok = SameInt(a, b, "set parent", step);
        break;
    }
    case 4: ok = SameVec3(t->Position(), okay_tt_position(w.h, i), "position", step, true); break;
    case 5: ok = SameQ(t->Rotation(), okay_tt_rotation(w.h, i), "rotation", step); break;
    case 6: ok = SameVec3(t->LossyScale(), okay_tt_lossy_scale(w.h, i), "lossy scale", step, true); break;
    case 7: {
        const okay::Mat4 m = t->LocalToWorldMatrix();
        float o[16];
        okay_tt_matrix(w.h, i, o, 16);
        for (int k = 0; k < 16; ++k) ok = SameFloat(m.m[k], o[k], "matrix", step, true) && ok;
        break;
    }
    case 8: ok = SameInt((long long)t->WorldVersion(), (long long)okay_tt_world_version(w.h, i), "world version", step); break;
    case 9: {
        const Vec3 v = RandomPoint();
        t->SetPosition(v);
        okay_tt_set_position(w.h, i, v);
        break;
    }
    case 10: {
        const Quat q = RandomQuat();
        t->SetRotation(q);
        okay_tt_set_rotation(w.h, i, q);
        break;
    }
    case 11: {
        const Vec3 v = RandomScale();
        t->SetLossyScale(v);
        okay_tt_set_lossy_scale(w.h, i, v);
        break;
    }
    case 12: {
        const Vec3 d = RandomPoint();
        const int space = int(rnd.Below(2));
        t->Translate(d, space == 0 ? okay::Space::Local : okay::Space::World);
        okay_tt_translate(w.h, i, d, space);
        break;
    }
    case 13: case 14: {
        const int what = int(rnd.Below(6));
        const Vec3 v = RandomPoint();
        Vec3 c;
        switch (what) {
        case 0: c = t->TransformPoint(v); break;
        case 1: c = t->TransformVector(v); break;
        case 2: c = t->TransformDirection(v); break;
        case 3: c = t->InverseTransformPoint(v); break;
        case 4: c = t->InverseTransformVector(v); break;
        default: c = t->InverseTransformDirection(v); break;
        }
        ok = SameVec3(c, okay_tt_convert(w.h, i, what, v), "convert", step, true);
        break;
    }
    case 15: {
        ok = SameInt(t->GetSiblingIndex(), okay_tt_sibling_index(w.h, i), "sibling index", step);
        const int to = int(rnd.Below(200)) - 20;
        t->SetSiblingIndex(to);
        okay_tt_set_sibling_index(w.h, i, to);
        break;
    }
    case 16: {   // a child of i (or any transform, which is then not found)
        const int cc = t->ChildCount();
        const uint32_t pick = rnd.Below(6);
        int child = 0;
        if (cc > 0 && pick != 0) {
            child = w.Idx(t->GetChild(int(rnd.Below(uint32_t(cc)))));
            okay_tt_get_child(w.h, i, 0);   // the C++'s GetChild settled the list: the port's must too
        } else {
            child = first + int(rnd.Below(uint32_t(n)));
        }
        const int dir = rnd.Below(2) ? 1 : -1;
        t->MoveChild(w.At(child), dir);
        okay_tt_move_child(w.h, i, child, dir);
        break;
    }
    case 17: {
        const int cc = t->ChildCount();
        if (cc == 0) break;
        const int child = w.Idx(t->GetChild(int(rnd.Below(uint32_t(cc)))));
        okay_tt_get_child(w.h, i, 0);
        const bool front = rnd.Below(2) != 0;
        t->MoveChildToEdge(w.At(child), front);
        okay_tt_move_child_to_edge(w.h, i, child, front);
        break;
    }
    case 18: {
        const int cc = t->ChildCount();
        if (cc == 0) break;
        const int child = w.Idx(t->GetChild(int(rnd.Below(uint32_t(cc)))));
        const uint32_t pick = rnd.Below(5);
        const int anchor = pick == 0 ? first + int(rnd.Below(uint32_t(n))) : w.Idx(t->GetChild(int(rnd.Below(uint32_t(cc)))));
        okay_tt_get_child(w.h, i, 0);
        const bool after = rnd.Below(2) != 0;
        t->ReorderChild(w.At(child), w.At(anchor), after);
        okay_tt_reorder_child(w.h, i, child, anchor, after);
        break;
    }
    case 19:
        if (rnd.Below(4) != 0) break;   // rarer: it flattens the forest
        t->DetachChildren();
        okay_tt_detach_children(w.h, i);
        break;
    case 20: {
        const int other = first + int(rnd.Below(uint32_t(n)));
        ok = SameInt(t->IsChildOf(w.At(other)), okay_tt_is_child_of(w.h, i, other), "is child of", step);
        ok = SameInt(w.Idx(t->Root()), okay_tt_root(w.h, i), "root", step) && ok;
        ok = SameInt(t->Depth(), okay_tt_depth(w.h, i), "depth", step) && ok;
        break;
    }
    default: {   // a whole chain read: three reads of the same transform in a row (the second and third are cached)
        ok = SameVec3(t->Position(), okay_tt_position(w.h, i), "position", step, true);
        ok = SameQ(t->Rotation(), okay_tt_rotation(w.h, i), "rotation", step) && ok;
        ok = SameVec3(t->LossyScale(), okay_tt_lossy_scale(w.h, i), "lossy scale", step, true) && ok;
        break;
    }
    }
    ++steps;
    return ok;
}

} // namespace

// Fixed cases the random steps are unlikely to reach. Returns the number of cases run.
int EdgeCases(World& w) {
    int cases = 0;
    auto add = [&]() {
        w.cpp.push_back(std::make_unique<Transform>());
        const int i = int(w.cpp.size()) - 1;
        w.index[w.cpp.back().get()] = i;
        if (okay_tt_add(w.h) != i) { std::printf("  edge add out of step\n"); ++bad; }
        return i;
    };
    // 1. A rotation whose length is exactly Mathf::Epsilon (sqrt(x*x) == x for a float, so (1e-6f, 0, 0, 0) has
    //    length 1e-6f): the normalize test is `length >= epsilon`, so it is scaled up to (1, 0, 0, 0), not reset.
    {
        const int root = add();
        const int kid = add();
        const Quat tiny{0.000001f, 0.0f, 0.0f, 0.0f};
        w.At(root)->localRotation = tiny;
        okay_tt_set_local(w.h, root, Vec3{0, 0, 0}, tiny, Vec3{1, 1, 1});
        bool ok = SameInt(w.At(kid)->SetParent(w.At(root), false), okay_tt_set_parent(w.h, kid, root, false), "edge parent", 0);
        const Quat want = w.At(kid)->Rotation();
        if (want.x != 1.0f || want.w != 0.0f) { std::printf("  edge 1 did not reach the epsilon case\n"); ok = false; }
        ok = SameQ(want, okay_tt_rotation(w.h, kid), "edge rotation at epsilon", 0) && ok;
        ok = CompareAll(w, root, kid + 1, -1) && ok;
        if (!ok) ++bad;
        ++cases;
    }
    // 2. A long child list losing children one after another with no lookup in between: holes pile up and the
    //    list is swept exactly when holes pass half its length (the child-list work counter shows when).
    {
        const int parent = add();
        const int first = parent + 1;
        for (int k = 0; k < 100; ++k) add();
        const int last = first + 100;
        bool ok = true;
        for (int k = first; k < last; ++k) ok = SameInt(w.At(k)->SetParent(w.At(parent), false), okay_tt_set_parent(w.h, k, parent, false), "edge fill", 1) && ok;
        for (int k = first; k < first + 60; ++k) {
            ok = SameInt(w.At(k)->SetParent(nullptr, false), okay_tt_set_parent(w.h, k, -1, false), "edge leave", 1) && ok;
            uint64_t walk = 0, rebuilds = 0, work = 0;
            okay_tt_counters(w.h, &walk, &rebuilds, &work);
            ok = SameInt((long long)Transform::ChildListWork(), (long long)work, "edge child list work after a leave", k - first) && ok;
            ok = SameInt(w.At(parent)->ChildCount(), okay_tt_child_count(w.h, parent), "edge child count", k - first) && ok;
        }
        ok = CompareAll(w, parent, last, -2) && ok;
        if (!ok) ++bad;
        ++cases;
    }
    return cases;
}

int main() {
    World w;
    w.h = okay_tt_new();
    const int forests = 400;
    int wide = 0;
    for (int f = 0; f < forests; ++f) {
        const int first = int(w.cpp.size());
        const bool isWide = f % 5 == 4;
        const int n = isWide ? 70 + int(rnd.Below(81)) : 2 + int(rnd.Below(39));
        for (int k = 0; k < n; ++k) {
            w.cpp.push_back(std::make_unique<Transform>());
            w.index[w.cpp.back().get()] = first + k;
            const int pi = okay_tt_add(w.h);
            if (pi != first + k) { std::printf("  add gave %d, want %d\n", pi, first + k); ++bad; }
        }
        const int last = first + n;
        bool ok = true;
        if (isWide) {   // one parent with many children: leaving children make holes, swept later
            ++wide;
            for (int k = first + 1; k < last; ++k) {
                const bool stays = rnd.Below(2) != 0;
                ok = SameInt(w.At(k)->SetParent(w.At(first), stays), okay_tt_set_parent(w.h, k, first, stays), "wide parent", f) && ok;
            }
        }
        for (int s = 0; s < 250; ++s) ok = Step(w, first, last, f) && ok;
        ok = CompareAll(w, first, last, f) && ok;
        if (!ok) ++bad;
    }
    const int edges = EdgeCases(w);
    std::printf("transform tree: %d forests (%d wide), %lld steps, %d edge cases, %d differ\n", forests, wide, steps, edges, bad);
    std::printf("counters: %llu walk steps, %llu rebuilds, %llu child-list work\n",
                (unsigned long long)Transform::WorldWalkSteps(), (unsigned long long)Transform::WorldRebuilds(),
                (unsigned long long)Transform::ChildListWork());
    okay_tt_free(w.h);
    DifferTotal() += bad;
    std::printf(DifferTotal() == 0 ? "identical\n" : "DIFFERENT\n");
    return DifferTotal() == 0 ? 0 : 1;
}
