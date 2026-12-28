// Unity project import, templates: a template (prefab) placed in a scene or in another template. The template's file
// is converted like any other file, then the changes the placing file made to it are applied. A model file placed the
// same way comes in through our own model readers.
//
// Written from: the observable layout of Unity's text files (a PrefabInstance document's `m_SourcePrefab` reference
// and its `m_Modification` with `m_TransformParent`, the `m_Modifications` list of `target` / `propertyPath` / `value`
// entries, `m_RemovedComponents` and `m_RemovedGameObjects`). No Unity code or tool was used.

#include "UnityFilesInternal.hpp"

#include "okay/Components/MeshRenderer.hpp"
#include "okay/Core/StringUtil.hpp"
#include "okay/Render/ModelImport.hpp"
#include "okay/Scene/GameObject.hpp"
#include "okay/Scene/Transform.hpp"

#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

namespace fs = std::filesystem;

namespace okay::unityfiles::detail {

namespace {

// A template instance whose source is a model file (Unity places a model in a scene this way): the model comes in
// through our own model readers as a tree of objects. Unity's ids for the parts inside a model are its own, so only the
// changes to the model's top object are applied: Unity writes the instance's position, rotation and size (and its name)
// first, against the top object, so the first target named by those is taken as the top.
void ExpandModelInstance(Ctx& c, const Document& d, const std::string& path, Made& made,
                         std::unordered_map<std::string, Made>& instances) {
    bool ok = false;
    GameObject* root = ImportModelScene(*c.scene, (fs::path(c.index->Root()) / path).string(), &ok);
    if (!ok || !root) {
        c.report.Note("a model placed in the scene that our readers could not read: " + path);
        return;
    }
    UseAsset(c, path);
    ++c.report.templates;
    ++c.report.objects;
    // The model's own pictures: a path the model reader left short is stored as one under the folder the import writes
    // into, as ImportProject has always stored every short picture path of a finished scene.
    for (MeshRenderer* mr : root->GetComponentsInChildren<MeshRenderer>(true)) {
        mr->texture = OutPath(c, mr->texture);
        mr->normalMap = OutPath(c, mr->normalMap);
    }
    // The model's own top transform is turned a half turn about Y to match Unity's import (see MirrorModelMesh), then
    // the instance's own values are written over its position, rotation and size by the changes below.
    Transform& t = *root->transform;
    const Quat half(0.0f, 1.0f, 0.0f, 0.0f);   // 180 degrees about Y
    Vec3 pos{0, 0, 0}, scale{1, 1, 1};
    float rx = 0, ry = 0, rz = 0, rw = 1;   // in Unity's space, as written
    std::string rootTransform, rootObject;
    bool anyOther = false;
    const Node& mod = d.body["m_Modification"];
    for (const Node& m : mod["m_Modifications"].seq) {
        const std::string target = Id(m["target"]);
        const std::string p = m["propertyPath"].Str();
        const float f = (float)m["value"].Num(0);
        const bool trs = p.rfind("m_LocalPosition.", 0) == 0 || p.rfind("m_LocalRotation.", 0) == 0 ||
                         p.rfind("m_LocalScale.", 0) == 0;
        if (trs && rootTransform.empty()) rootTransform = target;
        if (p == "m_Name" && rootObject.empty()) rootObject = target;
        if (trs && target == rootTransform) {
            if (p == "m_LocalPosition.x") pos.x = f;
            else if (p == "m_LocalPosition.y") pos.y = f;
            else if (p == "m_LocalPosition.z") pos.z = -f;
            else if (p == "m_LocalRotation.x") rx = f;
            else if (p == "m_LocalRotation.y") ry = f;
            else if (p == "m_LocalRotation.z") rz = f;
            else if (p == "m_LocalRotation.w") rw = f;
            else if (p == "m_LocalScale.x") scale.x = f;
            else if (p == "m_LocalScale.y") scale.y = f;
            else if (p == "m_LocalScale.z") scale.z = f;
        } else if (p == "m_Name" && target == rootObject) {
            root->name = m["value"].Str();
        } else if (p == "m_IsActive" && target == rootObject) {
            root->active = f != 0.0f;
        } else if (p.rfind("m_LocalEulerAnglesHint", 0) != 0 && p != "m_RootOrder") {
            anyOther = true;
        }
    }
    t.localPosition = pos;
    t.localRotation = (Quat(-rx, -ry, rz, rw).Normalized() * half).Normalized();
    t.localScale = scale;
    if (anyOther) c.report.Note("changes to parts inside a placed model (only its top object's changes are applied)");
    Made inner;
    inner.roots.push_back(root);
    if (!rootTransform.empty()) inner.byId[rootTransform] = root;
    if (!rootObject.empty()) inner.byId[rootObject] = root;
    for (GameObject* g : inner.roots) made.roots.push_back(g);
    instances[d.fileId] = std::move(inner);
}

}  // namespace

// Expand one template instance (PrefabInstance): import the template's file, then apply the scene's changes.
void ExpandInstance(Ctx& c, const Document& d, int depth, Made& made,
                    std::unordered_map<std::string, Made>& instances) {
    const Node& mod = d.body["m_Modification"];
    const std::string guid = d.body["m_SourcePrefab"]["guid"].Str();
    const std::string path = c.index ? c.index->PathOf(guid) : std::string();
    std::string text;
    std::vector<Document> docs;
    if (depth >= kMaxTemplateDepth) { c.report.Note("templates nested too deep"); return; }
    const std::string ext = str::LowerAscii(fs::path(path).extension().string());
    if (!path.empty() && ext != ".prefab" && IsModelFile(ext)) {
        ExpandModelInstance(c, d, path, made, instances);
        return;
    }
    if (path.empty() || !c.index->ReadText(path, text) || !ReadDocuments(text, docs)) {
        c.report.Note("a template instance whose template file was not found" + (path.empty() ? "" : ": " + path));
        return;
    }
    Made inner;
    if (!ImportDocs(c, docs, depth + 1, inner)) return;
    ++c.report.templates;
    // The changes the scene made to the template's objects, by property path.
    for (const Node& m : mod["m_Modifications"].seq) {
        auto it = inner.byId.find(Id(m["target"]));
        if (it == inner.byId.end()) continue;
        GameObject& go = *it->second;
        Transform& t = *go.transform;
        const std::string p = m["propertyPath"].Str();
        const Node& v = m["value"];
        const float f = (float)v.Num(0);
        if (p == "m_Name") go.name = v.Str();
        else if (p == "m_IsActive") go.active = f != 0.0f;
        else if (p == "m_LocalPosition.x") t.localPosition.x = f;
        else if (p == "m_LocalPosition.y") t.localPosition.y = f;
        else if (p == "m_LocalPosition.z") t.localPosition.z = -f;
        else if (p == "m_LocalRotation.x") t.localRotation.x = -f;
        else if (p == "m_LocalRotation.y") t.localRotation.y = -f;
        else if (p == "m_LocalRotation.z") t.localRotation.z = f;
        else if (p == "m_LocalRotation.w") t.localRotation.w = f;
        else if (p == "m_LocalScale.x") t.localScale.x = f;
        else if (p == "m_LocalScale.y") t.localScale.y = f;
        else if (p == "m_LocalScale.z") t.localScale.z = f;
        else if (p.rfind("m_LocalEulerAnglesHint", 0) == 0 || p == "m_RootOrder") continue;   // editor-only hints
        else c.report.Note("changes to template properties other than name, on/off and position, rotation, size");
    }
    for (GameObject* g : inner.roots) g->transform->localRotation = g->transform->localRotation.Normalized();
    if (!mod["m_RemovedComponents"].seq.empty() || !mod["m_RemovedGameObjects"].seq.empty())
        c.report.Note("parts removed from a template instance (they are kept)");
    // Parent: the instance hangs under m_TransformParent (resolved by the caller once every object exists).
    for (GameObject* g : inner.roots) made.roots.push_back(g);
    instances[d.fileId] = std::move(inner);
}

}  // namespace okay::unityfiles::detail
