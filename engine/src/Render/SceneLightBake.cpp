// The scene pass of the lighting bake (okay/Render/SceneLightBake.hpp). Moved here from the editor's Scene settings
// button (main.cpp), unchanged in what it computes: the same shadow-triangle soup, the same BakeFaceLighting call per
// mesh renderer, the same unlit flag. Our own code.
#include "okay/Render/SceneLightBake.hpp"

#include "okay/Components/Light.hpp"          // ApplySceneLight
#include "okay/Components/MeshRenderer.hpp"
#include "okay/Render/Lighting.hpp"
#include "okay/Render/Lightmap.hpp"
#include "okay/Scene/GameObject.hpp"
#include "okay/Scene/Scene.hpp"
#include "okay/Scene/Transform.hpp"

namespace okay {

struct SceneLightBake::Impl {
    struct Tri { Vec3 a, b, c; };
    struct Item {
        std::string guid;
        Mesh mesh;    // a copy of the renderer's mesh; BakeFaceLighting fills its triColors
        Mat4 model;
        Color base;
        bool baked = false;
    };
    std::vector<Tri> soup;
    std::vector<Item> items;
    std::size_t next = 0;
};

SceneLightBake::SceneLightBake() : m(new Impl) {}
SceneLightBake::~SceneLightBake() { delete m; }
int SceneLightBake::Total() const { return (int)m->items.size(); }
int SceneLightBake::Done() const { return (int)m->next; }

int SceneLightBake::Begin(Scene& scene) {
    m->soup.clear();
    m->items.clear();
    m->next = 0;
    ApplySceneLight(scene);
    for (const auto& up : scene.Objects()) {
        auto* mr = up->GetComponent<MeshRenderer>();
        if (!mr || !up->active || !mr->enabled || mr->wireframe) continue;
        const Mat4 M = up->transform->LocalToWorldMatrix();
        const auto& tr = mr->DisplayMesh().triangles;
        const auto& vs = mr->DisplayMesh().vertices;
        for (std::size_t i = 0; i + 2 < tr.size(); i += 3) {
            if (tr[i] < 0 || tr[i + 1] < 0 || tr[i + 2] < 0) continue;
            if ((std::size_t)tr[i] >= vs.size() || (std::size_t)tr[i + 1] >= vs.size() || (std::size_t)tr[i + 2] >= vs.size()) continue;
            m->soup.push_back({M.MultiplyPoint(vs[tr[i]]), M.MultiplyPoint(vs[tr[i + 1]]), M.MultiplyPoint(vs[tr[i + 2]])});
        }
    }
    for (const auto& up : scene.Objects()) {
        auto* mr = up->GetComponent<MeshRenderer>();
        if (!mr || !mr->enabled || mr->wireframe || mr->mesh.triangles.empty()) continue;
        Impl::Item it;
        it.guid = up->Guid();
        it.mesh = mr->mesh;
        it.model = up->transform->LocalToWorldMatrix();
        it.base = mr->color;
        m->items.push_back(std::move(it));
    }
    return (int)m->items.size();
}

bool SceneLightBake::Step(int maxObjects) {
    const auto& soup = m->soup;
    auto occluded = [&soup](const Vec3& o, const Vec3& d, float maxD) {
        float t;
        for (const auto& tr : soup) if (RayTriangle(o, d, tr.a, tr.b, tr.c, maxD, t)) return true;
        return false;
    };
    for (int n = 0; n < (maxObjects < 1 ? 1 : maxObjects) && m->next < m->items.size(); ++n, ++m->next) {
        Impl::Item& it = m->items[m->next];
        BakeFaceLighting(it.mesh, it.model, it.base, occluded);
        it.baked = true;
    }
    return m->next >= m->items.size();
}

int SceneLightBake::Apply(Scene& scene) {
    int baked = 0;
    for (Impl::Item& it : m->items) {
        if (!it.baked) continue;
        GameObject* go = scene.FindByGuid(it.guid);
        if (!go || go->IsDestroyed()) continue;
        auto* mr = go->GetComponent<MeshRenderer>();
        if (!mr || mr->mesh.TriangleCount() != it.mesh.TriangleCount()) continue;   // changed since Begin: left alone
        mr->mesh.triColors = std::move(it.mesh.triColors);
        mr->unlit = true;
        ++baked;
    }
    return baked;
}

int ClearSceneLightBake(Scene& scene) {
    int cleared = 0;
    for (const auto& up : scene.Objects()) {
        auto* mr = up->GetComponent<MeshRenderer>();
        if (!mr || !mr->mesh.HasFaceColors()) continue;
        mr->mesh.triColors.clear();
        mr->unlit = false;
        ++cleared;
    }
    return cleared;
}

} // namespace okay
