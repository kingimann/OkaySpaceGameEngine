// Model naming conventions at import (docs/content/model_import.md, "Naming conventions").
//
// Art tools mark the role of a part by its name. The import reads these names, the same way for every model format:
//   * collision:  "<name>_COL" or "<name>_COL_<n>" (any case), or the "UCX_<name>" prefix. Not drawn; the object gets a
//                 Mesh Collider built from its own triangles, placed exactly where the part is (a dynamic body uses the
//                 convex hull, see MeshCollider3D).
//   * LOD levels: "<base>_LOD0", "<base>_LOD1", ... siblings under one parent form one LOD set. Only the most detailed
//                 level present is shown; the other levels stay in the scene, switched off, so nothing is lost. A set
//                 with no "_LOD0" next to plainly named drawn parts (those are the detailed level) is switched off whole.
//   * markers:    objects with no mesh (seat, hand, camera-target points) stay plain invisible transforms; nothing is
//                 added to them and the editor draws no shape for an object without components.
// Blender's duplicate suffix (".001") is ignored when a name is read.
//
// Written for this engine from the naming habits of common art tools (the role written as a name suffix); no other
// project's code was used.
#include "okay/Render/ModelImport.hpp"
#include "okay/Physics/Collider3D.hpp"
#include "okay/Components/MeshRenderer.hpp"
#include "okay/Components/SkinnedMesh.hpp"
#include "okay/Scene/GameObject.hpp"
#include "okay/Scene/Scene.hpp"
#include "okay/Scene/Transform.hpp"

#include <cctype>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace okay {

namespace {

std::string Upper(std::string s) {
    for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

// The name without Blender's ".001" duplicate suffix.
std::string StripDuplicateSuffix(const std::string& name) {
    const std::size_t dot = name.rfind('.');
    if (dot == std::string::npos || dot + 1 >= name.size()) return name;
    for (std::size_t i = dot + 1; i < name.size(); ++i)
        if (!std::isdigit(static_cast<unsigned char>(name[i]))) return name;
    return name.substr(0, dot);
}

std::vector<std::string> Tokens(const std::string& name) {
    std::vector<std::string> out;
    std::string cur;
    for (char c : name) {
        if (c == '_') { out.push_back(cur); cur.clear(); }
        else cur += c;
    }
    out.push_back(cur);
    return out;
}

} // namespace

bool IsCollisionPartName(const std::string& rawName) {
    const std::string name = Upper(StripDuplicateSuffix(rawName));
    if (name.rfind("UCX_", 0) == 0 && name.size() > 4) return true;
    const std::vector<std::string> t = Tokens(name);
    // "_COL" as a whole token after the first one: "Bike_COL", "Bike_COL_2", "Bike_COL_Palette" (a material part of it).
    for (std::size_t i = 1; i < t.size(); ++i)
        if (t[i] == "COL") return true;
    return false;
}

int AuthoredLodLevel(const std::string& rawName, std::string* base) {
    const std::string name = StripDuplicateSuffix(rawName);
    const std::size_t us = name.rfind('_');
    if (us == std::string::npos || us == 0) return -1;
    const std::string tail = Upper(name.substr(us + 1));
    if (tail.size() < 4 || tail.compare(0, 3, "LOD") != 0) return -1;
    int level = 0;
    for (std::size_t i = 3; i < tail.size(); ++i) {
        if (!std::isdigit(static_cast<unsigned char>(tail[i]))) return -1;
        level = level * 10 + (tail[i] - '0');
        if (level > 99) return -1;
    }
    if (base) *base = name.substr(0, us);
    return level;
}

ModelConventionReport ApplyModelConventions(Scene& scene, GameObject* root) {
    (void)scene;
    ModelConventionReport rep;
    if (!root) return rep;

    std::vector<GameObject*> all;
    root->ForEachDescendant([&](GameObject& g) { all.push_back(&g); }, true, false);

    // Collision parts: hidden, and a mesh collider on each object that holds the part's mesh.
    for (GameObject* g : all) {
        if (!IsCollisionPartName(g->name)) continue;
        bool any = false;
        std::vector<GameObject*> holders{g};
        g->ForEachDescendant([&](GameObject& d) { holders.push_back(&d); }, true, false);
        for (GameObject* h : holders) {
            auto* mr = h->GetComponent<MeshRenderer>();
            if (!mr) continue;
            mr->enabled = false;
            mr->castShadows = false;
            if (h->GetComponent<SkinnedMesh>()) continue;   // a skinned hull is not a collider shape
            if (!h->GetComponent<MeshCollider3D>()) h->AddComponent<MeshCollider3D>();
            any = true;
        }
        if (any) { ++rep.colliders; rep.colliderNames.push_back(g->name); }
    }

    // Authored LOD sets: siblings "<base>_LOD<n>" under one parent. The lowest level present stays on.
    std::map<std::pair<GameObject*, std::string>, std::vector<std::pair<int, GameObject*>>> sets;
    for (GameObject* g : all) {
        std::string base;
        const int level = AuthoredLodLevel(g->name, &base);
        if (level < 0) continue;
        GameObject* parent = g->transform && g->transform->Parent() ? g->transform->Parent()->gameObject : nullptr;
        sets[{parent, Upper(base)}].push_back({level, g});
    }
    for (auto& kv : sets) {
        auto& levels = kv.second;
        int best = levels.front().first;
        for (const auto& lv : levels) if (lv.first < best) best = lv.first;
        // No "_LOD0" in the set: when the parent also holds drawn parts outside the set (a car whose detailed parts are
        // "Body", "Door_FL", ... next to "Car_LOD1" and "Car_LOD2"), those parts are level 0 and every level of the set
        // is a cheaper copy of them: all are switched off. Without such parts the lowest level present is shown.
        if (best > 0) {
            GameObject* parent = kv.first.first;
            bool detailOutside = false;
            if (parent && parent->transform) {
                for (int c = 0; c < parent->transform->ChildCount() && !detailOutside; ++c) {
                    GameObject* sib = parent->transform->GetChild(c)->gameObject;
                    if (!sib || AuthoredLodLevel(sib->name) >= 0 || IsCollisionPartName(sib->name)) continue;
                    if (sib->GetComponentInChildren<MeshRenderer>(true)) detailOutside = true;
                }
            }
            if (detailOutside) best = -1;   // matches no level: all off
        }
        bool shown = false;
        for (const auto& lv : levels) {
            if (lv.first == best && !shown) { shown = true; continue; }   // the most detailed level (one object of it)
            lv.second->active = false;
            ++rep.lodHidden;
        }
        if (levels.size() > 1) ++rep.lodSets;
    }

    // Markers: objects with no component of their own (the Transform aside) and no mesh below them.
    for (GameObject* g : all) {
        if (g->Components().size() > 1) continue;
        if (g->transform && g->transform->ChildCount() > 0) continue;
        ++rep.markers;
    }
    return rep;
}

} // namespace okay
