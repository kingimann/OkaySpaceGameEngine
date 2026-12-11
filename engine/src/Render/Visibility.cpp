#include "okay/Render/Visibility.hpp"
#include "okay/Components/Character.hpp"
#include "okay/Components/LODGroup.hpp"
#include "okay/Components/MeshRenderer.hpp"
#include "okay/Components/Occluder.hpp"
#include "okay/Components/SkinnedMesh.hpp"
#include "okay/Optimize/BatchPlanner.hpp"
#include "okay/Optimize/LodGroup.hpp"
#include "okay/Optimize/MeshSimplify.hpp"
#include "okay/Optimize/OcclusionBuffer.hpp"
#include "okay/Render/MeshHash.hpp"
#include "okay/Render/SoftwareRenderer.hpp"
#include "okay/Scene/GameObject.hpp"
#include "okay/Scene/Transform.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace okay {
namespace visibility {
namespace {

struct Cand {
    GameObject* go = nullptr;
    MeshRenderer* mr = nullptr;
    const Mesh* mesh = nullptr;
    Mat4 model;
    Bounds box;
    int lod = -1;
    float fade = 0.0f;                ///< Item::fade of the arriving level (0: no cross-fade)
    const Mesh* leaving = nullptr;    ///< the mesh of the level being left while it fades
    int leavingLod = -1;
    bool batchable = false;
    bool dynamic = false;
    std::uint64_t key = 0;
};

std::uint64_t Mix(std::uint64_t h, std::uint64_t v) {
    h ^= v + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2);
    return h;
}
std::uint64_t MixF(std::uint64_t h, float f) {
    std::uint32_t u; std::memcpy(&u, &f, 4); return Mix(h, u);
}

std::uint64_t MaterialKey(const MeshRenderer& mr) {
    std::uint64_t h = 1469598103934665603ull;
    h = Mix(h, (std::uint64_t)mr.shader);
    h = Mix(h, mr.unlit ? 1 : 0);
    h = Mix(h, mr.doubleSided ? 1 : 0);
    h = Mix(h, (std::uint64_t)mr.texFilter);
    h = MixF(h, mr.color.r); h = MixF(h, mr.color.g); h = MixF(h, mr.color.b); h = MixF(h, mr.color.a);
    h = MixF(h, mr.emissive.r); h = MixF(h, mr.emissive.g); h = MixF(h, mr.emissive.b);
    h = MixF(h, mr.metallic); h = MixF(h, mr.specular); h = MixF(h, mr.shininess);
    // Roughness and the richer material values (#1649) only when they differ from their defaults (MeshRenderer.hpp):
    // then a material that leaves them alone keeps the key it had before they existed. The key is also the draw order's
    // material id (DrawOrder sorts by it), so mixing unset defaults in reordered every scene's materials and cost cubes400
    // one more constant set (gpu_frame_bench 1990 > 1989). Each set value is mixed with its place, so two values never swap.
    if (mr.roughness >= 0.0f) h = MixF(h, mr.roughness);
    const float rich[][2] = {
        {mr.clearCoat, 0.0f}, {mr.clearCoatRoughness, 0.03f}, {mr.sheenColor.r, 0.0f}, {mr.sheenColor.g, 0.0f},
        {mr.sheenColor.b, 0.0f}, {mr.sheenRoughness, 0.5f}, {mr.subsurface, 0.0f}, {mr.subsurfaceColor.r, 1.0f},
        {mr.subsurfaceColor.g, 0.35f}, {mr.subsurfaceColor.b, 0.25f}, {mr.thickness, 0.1f}, {mr.anisotropy, 0.0f},
        {mr.anisotropyRotation, 0.0f}, {mr.emissiveStrength, 1.0f}, {mr.emissiveNits, 0.0f}, {mr.transmission, 0.0f},
        {mr.ior, 1.5f}, {mr.attenuationColor.r, 1.0f}, {mr.attenuationColor.g, 1.0f}, {mr.attenuationColor.b, 1.0f},
        {mr.attenuationDistance, 0.0f}, {mr.subsurfaceRadius, 0.01f}};   // (round 13's Light Spread last: the older places stay)
    for (std::uint64_t i = 0; i < sizeof rich / sizeof rich[0]; ++i)
        if (rich[i][0] != rich[i][1]) { h = Mix(h, i + 1); h = MixF(h, rich[i][0]); }
    h = MixF(h, mr.reflectivity); h = MixF(h, mr.tiling.x); h = MixF(h, mr.tiling.y);
    h = MixF(h, mr.texOffset.x); h = MixF(h, mr.texOffset.y);
    h = Mix(h, std::hash<std::string>{}(mr.texture));
    h = Mix(h, std::hash<std::string>{}(mr.normalMap));
    h = Mix(h, std::hash<std::string>{}(mr.specularMap));
    h = Mix(h, std::hash<std::string>{}(mr.aoMap));
    h = Mix(h, std::hash<std::string>{}(mr.metallicRoughnessMap));
    h = Mix(h, std::hash<std::string>{}(mr.emissiveMap));
    // The richer models' maps likewise only when set: mixing an empty name's hash in still changes every key (it reordered
    // cubes400 again, 1990 > 1989, measured). Each set map is mixed with its place.
    std::uint64_t mapPlace = 100;
    for (const std::string* m : {&mr.clearCoatMap, &mr.clearCoatRoughnessMap, &mr.sheenColorMap, &mr.sheenRoughnessMap, &mr.anisotropyMap}) {
        ++mapPlace;
        if (!m->empty()) { h = Mix(h, mapPlace); h = Mix(h, std::hash<std::string>{}(*m)); }
    }
    // Round 11, the height picture: its name and values only when one is set (a material without one keeps its key).
    if (!mr.heightMap.empty()) {
        h = Mix(h, 200); h = Mix(h, std::hash<std::string>{}(mr.heightMap)); h = MixF(h, mr.heightScale);
        h = Mix(h, (mr.heightShadows ? 1u : 0u) | (mr.heightClipEdges ? 2u : 0u));
    }
    // Round 12, a cut-out material: its level only when set (a material without one keeps its key).
    if (mr.alphaCutoff != 0.0f) { h = Mix(h, 300); h = MixF(h, mr.alphaCutoff); }
    return h;
}

Bounds WorldBox(const GameObject* go, const Mesh& mesh) {
    Bounds b;
    if (mesh.vertices.empty() || !go->transform) return b;
    Vec3 lo, hi;
    MeshLocalBox(mesh, lo, hi);   // cached (Culling.hpp): Mesh::Bounds reads every vertex
    const Mat4 M = go->transform->LocalToWorldMatrix();
    for (int i = 0; i < 8; ++i)
        b.Encapsulate(M.MultiplyPoint({(i & 1) ? hi.x : lo.x, (i & 2) ? hi.y : lo.y, (i & 4) ? hi.z : lo.z}));
    return b;
}

// A merged batch kept between frames. Keyed by WHO is in it (the group key and the member objects); `content` says
// what they looked like when it was merged (each member's mesh arrays, sizes, sampled contents and transform), `full`
// the exact contents, checked about once a second (a lone vertex edited in place can slip past the sample). When the
// content changes the batch is merged again into the SAME Mesh object, so the GPU renderers' buffer caches (keyed by
// the Mesh's address) update one buffer instead of making a new one per frame.
struct CachedBatch {
    std::unique_ptr<Mesh> mesh;
    std::uint64_t content = 0, full = 0;
    unsigned lastUsed = 0, lastFull = 0;
    bool empty = false;               ///< the merge produced nothing drawable
};

struct Store {
    Frame frame;
    std::unordered_map<const GameObject*, const Mesh*> lodMesh;
    std::unordered_map<const GameObject*, const Mesh*> shadowMesh;   ///< a coarser level for the shadow passes (ShadowLodBias)
    std::unordered_set<const GameObject*> lodCulled;
    std::unordered_set<const GameObject*> visible;
    std::unordered_map<std::uint64_t, CachedBatch> batches;   ///< item pointers address these meshes
    std::unordered_map<int, unsigned> viewBuilds;             ///< Build calls per view id (LODGroup::ViewLevel::stamp)
    unsigned builds = 0;
};

// What a member contributes to its batch: the mesh arrays (address and size), a sample of their contents and the
// transform. `exact` hashes every byte instead of the sample.
std::uint64_t MemberKey(std::uint64_t h, const Mesh& m, const Mat4& model, bool exact) {
    h = Mix(h, (std::uint64_t)reinterpret_cast<std::uintptr_t>(m.vertices.data()));
    h = Mix(h, (std::uint64_t)reinterpret_cast<std::uintptr_t>(m.triangles.data()));
    h = Mix(h, exact ? meshhash::MeshFull(m) : meshhash::MeshSample(m));
    return meshhash::Bytes(model.m, sizeof(model.m), h);
}

Store& S() { static Store s; return s; }

// What ChooseLod says about a cross-fade: the level being left and how far the fade is (Item::fade).
struct LodFade {
    const Mesh* leaving = nullptr;
    int leavingLod = -1;
    float t = 0.0f;
};

// The level one camera draws of `go` (`view`: its id, `stamp`: that view's Build count), with that camera's own
// hysteresis memory, and the cross-fade when the level just changed (`fade`, null: none wanted).
const Mesh* ChooseLod(GameObject* go, MeshRenderer* mr, const Vec3& eye, float fovY, int viewH,
                      int& lodOut, bool& culled, int view, unsigned stamp, LodFade* fade) {
    lodOut = -1;
    culled = false;
    auto* group = go->GetComponent<LODGroup>();
    const Mesh& src = mr->DisplayMesh();
    if (!group || group->levels.empty() || go->GetComponent<SkinnedMesh>() || go->GetComponent<Character>())
        return &src;
    LODGroup::ViewLevel& vl = group->LevelFor(view);
    // The level this view drew on its previous Build (-1: none, so nothing to fade from).
    const int drawnBefore = stamp > 0u && vl.stamp + 1u == stamp ? vl.level : -1;
    vl.stamp = stamp;
    auto none = [&]() { culled = true; group->activeLevel = -1; vl.level = -1; vl.fadeFrom = -1; return nullptr; };
    if (group->forceLevel >= (int)group->levels.size()) return none();
    if (group->forceLevel >= 0) {
        lodOut = group->forceLevel;
        group->activeLevel = lodOut;
        vl.state = vl.level = lodOut;
        vl.fadeFrom = -1;
        return group->MeshForLevel(lodOut, mr);
    }
    Vec3 c; float r = 0.5f;
    if (!ObjectWorldSphere(go, mr, c, r) || !(r > 1e-4f)) {
        c = go->transform->Position();
        r = 0.5f;
    }
    const float bias = std::clamp(LodBias(), 0.05f, 20.0f);
    const float dist = (c - eye).Magnitude();
    const int n = std::min((int)group->levels.size(), LODGroup::kMaxLevels);
    optimize::LodSelection sel;
    if (group->useScreenSize) {
        optimize::LodGroup g;
        g.size = std::max(r * 2.0f, 0.01f);
        g.hysteresis = group->hysteresis;
        g.fadeMode = optimize::LodFadeMode::None;
        g.levels.resize((std::size_t)n);
        optimize::LodView lodView{(float)std::max(viewH, 1), fovY > 1.0f ? fovY : 60.0f};
        for (int i = 0; i < n; ++i)
            g.levels[(std::size_t)i].screenHeight = i + 1 < n ? group->levels[(std::size_t)i].screenSize : 0.0f;
        g.cullScreenHeight = std::max(0.0f, group->cullScreen);
        // Thresholds must fall, or SelectLod rejects the group.
        for (int i = 1; i + 1 < n; ++i)
            if (!(g.levels[(std::size_t)i].screenHeight < g.levels[(std::size_t)i - 1].screenHeight))
                g.levels[(std::size_t)i].screenHeight = g.levels[(std::size_t)i - 1].screenHeight * 0.5f;
        if (n >= 2 && g.cullScreenHeight >= g.levels[(std::size_t)(n - 2)].screenHeight)
            g.cullScreenHeight = g.levels[(std::size_t)(n - 2)].screenHeight * 0.5f;
        if (!g.Valid()) return &src;
        sel = optimize::SelectLod(g, dist, lodView, bias, vl.state);
    } else {
        // Distance mode compares the camera distance with the typed distances directly, whatever the
        // object's size (issue #888, finding 77: a screen-height conversion clamped short distances away).
        std::vector<float> d((std::size_t)n);
        for (int i = 0; i < n; ++i) d[(std::size_t)i] = group->levels[(std::size_t)i].distance;
        sel = optimize::SelectLodByDistance(d, group->cullDistance, group->hysteresis, dist / bias, vl.state);
    }
    vl.state = sel.state;
    if (sel.culled) return none();
    lodOut = sel.level;
    group->activeLevel = sel.level;
    vl.level = sel.level;
    // The cross-fade: started when this view's level changed since its last frame, one step per Build after that. A
    // second change while one runs starts again from the level that was arriving (the rest of the older one is dropped).
    const int frames = fade ? LodFadeFrames() : 0;
    if (frames <= 0) vl.fadeFrom = -1;
    else if (drawnBefore >= 0 && drawnBefore != sel.level) { vl.fadeFrom = drawnBefore; vl.fadeStep = 1; }
    else if (vl.fadeFrom >= 0 && (drawnBefore < 0 || ++vl.fadeStep > frames)) vl.fadeFrom = -1;
    const Mesh* chosen = group->MeshForLevel(sel.level, mr);
    if (vl.fadeFrom >= 0 && fade) {
        const Mesh* old = group->MeshForLevel(vl.fadeFrom, mr);
        if (old && old != chosen && !old->vertices.empty() && old->triangles.size() >= 3) {
            fade->leaving = old;
            fade->leavingLod = vl.fadeFrom;
            fade->t = (float)vl.fadeStep / (float)(frames + 1);
        }
    }
    return chosen;
}

// The shadow passes' mesh for an object whose camera level is `level` (ShadowLodBias levels coarser, clamped to the
// group's last level). Nothing is stored when that is the camera's own level.
void ShadowLevel(Store& st, const GameObject* go, const MeshRenderer* mr, const LODGroup& group, int level) {
    const int n = std::min((int)group.levels.size(), LODGroup::kMaxLevels);
    const int want = std::min(std::max(level, 0) + ShadowLodBias(), n - 1);
    if (want <= std::max(level, 0)) return;
    const Mesh* m = group.MeshForLevel(want, mr);
    if (m && !m->vertices.empty() && m->triangles.size() >= 3) st.shadowMesh[go] = m;
}

} // namespace

const Frame& Current() { return S().frame; }

const Mesh* Frame::ShadowMesh(const GameObject* go, const MeshRenderer* mr) const {
    if (!ready || !go) return mr ? &mr->DisplayMesh() : nullptr;
    if (S().lodCulled.count(go)) return nullptr;
    auto sh = S().shadowMesh.find(go);
    if (sh != S().shadowMesh.end()) return sh->second;
    auto it = S().lodMesh.find(go);
    if (it != S().lodMesh.end() && it->second) return it->second;
    return mr ? &mr->DisplayMesh() : nullptr;
}

const Mesh* Frame::ShadowCasterAnyView(const GameObject* go, const GameObject* ignore, const MeshRenderer** mrOut) const {
    const MeshRenderer* mr = nullptr;
    const Mesh* mesh = OpaqueAnyView(go, ignore, &mr);
    if (!mesh || !mr->castShadows) return nullptr;
    if (mrOut) *mrOut = mr;
    return mesh;
}

const Mesh* Frame::OpaqueAnyView(const GameObject* go, const GameObject* ignore, const MeshRenderer** mrOut) const {
    const MeshRenderer* mr = nullptr;
    const Mesh* mesh = SolidAnyView(go, ignore, &mr);
    if (!mesh || mr->Blended()) return nullptr;   // transparent meshes don't cast (a cut-out one does)
    if (mrOut) *mrOut = mr;
    return mesh;
}

const Mesh* Frame::SolidAnyView(const GameObject* go, const GameObject* ignore, const MeshRenderer** mrOut) const {
    if (!go || !go->ActiveInHierarchy() || go->firstPersonOnly || go->HiddenFromCamera(ignore)) return nullptr;
    const auto* mr = go->GetComponent<MeshRenderer>();
    if (!mr || mr->wireframe || !mr->enabled) return nullptr;
    const Mesh* mesh = ShadowMesh(go, mr);
    if (!mesh || mesh->vertices.empty() || mesh->triangles.size() < 3) return nullptr;   // LOD dropped it, or nothing to draw
    if (mrOut) *mrOut = mr;
    return mesh;
}

const Mesh* Frame::ShadowCaster(const GameObject* go, const GameObject* ignore, const Frustum& lightFr,
                                const MeshRenderer** mrOut) const {
    const MeshRenderer* mr = nullptr;
    const Mesh* mesh = ShadowCasterAnyView(go, ignore, &mr);
    if (!mesh || CulledByFrustum(lightFr, go, mr)) return nullptr;
    if (mrOut) *mrOut = mr;
    return mesh;
}

bool Frame::Visible(const GameObject* go) const {
    return ready && go && S().visible.count(go) != 0;
}

const Mesh* Frame::MeshFor(const GameObject* go) const {
    if (!Visible(go)) return nullptr;
    auto it = S().lodMesh.find(go);
    return it != S().lodMesh.end() ? it->second : nullptr;
}

float LodDither(int x, int y) {
    // The 4 x 4 ordered dither as two 2 x 2 steps: the rank of a cell in a 2 x 2 block is 2 * (x xor y) + y, the low
    // bits pick the coarse rank (worth 4), the high bits the fine one.
    auto rank2 = [](int bx, int by) { return 2 * (bx ^ by) + by; };
    const int lx = x & 1, ly = y & 1, hx = (x >> 1) & 1, hy = (y >> 1) & 1;
    return ((float)(4 * rank2(lx, ly) + rank2(hx, hy)) + 0.5f) / 16.0f;
}

const Frame& Build(const Scene& scene, const Mat4& vp, const Vec3& eye, int viewW, int viewH,
                   float fovY, const GameObject* ignore, int viewId) {
    Store& st = S();
    st.frame = Frame{};
    st.lodMesh.clear();
    st.shadowMesh.clear();
    st.lodCulled.clear();
    st.visible.clear();
    ++st.builds;
    const unsigned stamp = ++st.viewBuilds[viewId];
    const Frustum fr = Frustum::FromVP(vp);
    const bool occOn = OcclusionCullingEnabled();
    optimize::OcclusionBuffer occ(160, 90);
    bool haveOcc = false;
    if (occOn) {
        bool any = false;
        for (const auto& up : scene.Objects()) {
            if (up && up->GetComponent<Occluder>() && up->ActiveInHierarchy()) { any = true; break; }
        }
        if (any) {
            occ.SetViewProjection(vp);
            haveOcc = true;
            int budget = 0;
            for (const auto& up : scene.Objects()) {
                GameObject* go = up.get();
                if (!go || !go->ActiveInHierarchy()) continue;
                auto* oc = go->GetComponent<Occluder>();
                auto* mr = go->GetComponent<MeshRenderer>();
                if (!oc || !mr || !mr->enabled || mr->wireframe || mr->Blended() || mr->CutOut()) continue;
                if (CulledByFrustum(fr, go, mr)) continue;
                const Mesh& mesh = mr->DisplayMesh();
                if (mesh.triangles.size() < 3) continue;
                if (oc->useMesh && mesh.TriangleCount() <= 8000) {
                    occ.RasterizeMesh(mesh, go->transform->LocalToWorldMatrix(), true);
                } else {
                    occ.RasterizeBox(WorldBox(go, mesh));
                }
                if (++budget >= 24) break;
            }
        }
    }

    std::vector<Cand> cands;
    cands.reserve(scene.Objects().size());
    bool anyPlanar = false;   // a flat ground shadow is drawn: keep the opaque scene order (Frame::items)
    for (const auto& up : scene.Objects()) {
        GameObject* go = up.get();
        if (!go || !go->ActiveInHierarchy() || go->HiddenFromCamera(ignore)) continue;
        if (!(RenderCullingMask() & (1 << (go->layer & 31)))) continue;
        auto* mr = go->GetComponent<MeshRenderer>();
        if (!mr || !mr->enabled || mr->wireframe) continue;
        const Mesh& shown = mr->DisplayMesh();
        if (shown.vertices.empty() || shown.triangles.size() < 3) continue;
        // Shadow casters with an LOD Group draw a coarser level (ShadowLodBias); a skinned or forced group keeps its own.
        const LODGroup* group = ShadowLodBias() > 0 ? go->GetComponent<LODGroup>() : nullptr;
        if (group && (group->levels.empty() || group->forceLevel >= 0 || go->GetComponent<SkinnedMesh>() || go->GetComponent<Character>()))
            group = nullptr;
        if (CulledByFrustum(fr, go, mr)) {
            ++st.frame.frustumCulled;
            if (group) ShadowLevel(st, go, mr, *group, 0);   // off screen: no camera level this frame
            continue;
        }
        int lod = -1; bool lodOff = false;
        // No cross-fade where the two levels cannot both draw with the dither: a see-through material (blended) and a
        // custom surface's own program; and none in a probe's capture.
        LodFade lodFade;
        const bool fadeable = viewId != kViewCapture && mr->color.a >= 0.999f && mr->shader != MeshRenderer::Shader::Custom;
        const Mesh* mesh = ChooseLod(go, mr, eye, fovY, viewH, lod, lodOff, viewId, stamp, fadeable ? &lodFade : nullptr);
        if (lodOff || !mesh) { ++st.frame.lodCulled; st.lodCulled.insert(go); continue; }
        st.lodMesh[go] = mesh;
        if (group && lod >= 0) ShadowLevel(st, go, mr, *group, lod);
        if (haveOcc && !go->GetComponent<Occluder>()) {
            const Bounds box = WorldBox(go, *mesh);
            if (!box.IsEmpty() && occ.IsOccluded(box)) { ++st.frame.occluded; continue; }
        }
        Cand c;
        c.go = go; c.mr = mr; c.mesh = mesh; c.model = go->transform->LocalToWorldMatrix();
        c.lod = lod; c.box = WorldBox(go, *mesh);
        c.fade = lodFade.t; c.leaving = lodFade.leaving; c.leavingLod = lodFade.leavingLod;
        const bool skinned = go->GetComponent<SkinnedMesh>() || go->GetComponent<Character>();
        const bool movingUv = mr->uvScroll.x != 0.0f || mr->uvScroll.y != 0.0f;
        const bool opaque = !mr->Blended();
        const bool planar = mr->groundShadow && mr->castShadows && !ShadowsEnabled();
        anyPlanar = anyPlanar || planar;
        c.batchable = opaque && !skinned && !movingUv && !mr->outline && !mr->triplanar && !planar && !c.leaving
                      && mesh->TriangleCount() > 0 && mesh->TriangleCount() < 20000;
        c.dynamic = c.batchable && !go->isStatic;
        c.batchable = c.batchable && (go->isStatic ? StaticBatchingEnabled() : DynamicBatchingEnabled());
        c.key = MaterialKey(*mr);
        if (lod >= 0 && lod < 4) ++st.frame.lodCount[lod];
        st.visible.insert(go);
        cands.push_back(c);
    }
    st.frame.individuals = (int)cands.size();

    // Static groups share a material. Dynamic groups also share the mesh, and
    // only small ones are merged (a moving crowd must not rebuild a huge mesh).
    struct Group { std::vector<int> idx; bool dyn = false; };
    std::unordered_map<std::uint64_t, Group> groups;
    for (int i = 0; i < (int)cands.size(); ++i) {
        const Cand& c = cands[(std::size_t)i];
        if (!c.batchable) continue;
        std::uint64_t k = c.key;
        if (c.dynamic) k = Mix(k, (std::uint64_t)reinterpret_cast<std::uintptr_t>(c.mesh));
        else k = Mix(k, 1);
        groups[k].idx.push_back(i);
        groups[k].dyn = c.dynamic;
    }
    std::vector<int> consumed(cands.size(), 0);   // 0 draw, 1 swallowed, 2 emit batch
    std::vector<int> batchAt(cands.size(), -1);
    struct Batch { const Mesh* mesh = nullptr; MeshRenderer* mr = nullptr; GameObject* go = nullptr; int lod = -1; Bounds box; };
    std::vector<Batch> batches;
    for (auto& kv : groups) {
        Group& g = kv.second;
        if ((int)g.idx.size() < 2) continue;
        int verts = 0;
        for (int i : g.idx) verts += (int)cands[(std::size_t)i].mesh->vertices.size();
        if (g.dyn && (g.idx.size() < 4 || verts > 8000)) continue;
        if (!g.dyn && verts > 65535) continue;
        // Reuse the batch merged on an earlier frame when nothing in it changed (CachedBatch).
        std::uint64_t who = Mix(kv.first, (std::uint64_t)g.idx.size());
        std::uint64_t content = Mix(kv.first, 0x5354u);
        for (int i : g.idx) {
            const Cand& c = cands[(std::size_t)i];
            who = Mix(who, (std::uint64_t)reinterpret_cast<std::uintptr_t>(c.go));
            content = MemberKey(content, *c.mesh, c.model, false);
        }
        CachedBatch& cb = st.batches[who];
        cb.lastUsed = st.builds;
        bool keep = cb.mesh && cb.content == content;
        std::uint64_t full = 0;
        const bool exactDue = !keep || st.builds - cb.lastFull >= 60u;
        if (exactDue) {
            full = Mix(kv.first, 0x4655u);
            for (int i : g.idx) full = MemberKey(full, *cands[(std::size_t)i].mesh, cands[(std::size_t)i].model, true);
            if (keep && full != cb.full) keep = false;
            cb.lastFull = st.builds;
        }
        if (!keep) {
            std::vector<optimize::MergeInput> in;
            in.reserve(g.idx.size());
            for (int i : g.idx) {
                optimize::MergeInput m;
                m.mesh = cands[(std::size_t)i].mesh;
                m.transform = cands[(std::size_t)i].model;
                in.push_back(m);
            }
            optimize::MergeResult merged = optimize::MergeStaticMeshes(in);
            cb.empty = merged.mesh.triangles.size() < 3 || merged.skipped == (int)in.size();
            if (!cb.mesh) cb.mesh.reset(new Mesh());
            *cb.mesh = std::move(merged.mesh);   // the same Mesh object: the GPU caches update one buffer
            cb.content = content;
            cb.full = full;
            ++st.frame.batchesRebuilt;
        }
        if (cb.empty) continue;
        const int slot = (int)batches.size();
        Batch b;
        b.mesh = cb.mesh.get();
        const int first = g.idx.front();
        b.mr = cands[(std::size_t)first].mr;
        b.go = cands[(std::size_t)first].go;
        b.lod = cands[(std::size_t)first].lod;
        for (int i : g.idx) {
            const Bounds& mb = cands[(std::size_t)i].box;
            if (mb.IsEmpty()) continue;
            if (b.box.IsEmpty()) b.box = mb;
            else b.box.Encapsulate(mb);
        }
        for (int i : g.idx) consumed[(std::size_t)i] = 1;
        consumed[(std::size_t)first] = 2;
        batchAt[(std::size_t)first] = slot;
        batches.push_back(std::move(b));
        st.frame.drawsSaved += (int)g.idx.size() - 1;
        ++st.frame.batches;
    }
    // Forget batches no view has used for a while (objects deleted, or a camera that no longer sees the same set).
    for (auto it = st.batches.begin(); it != st.batches.end();)
        if (st.builds - it->second.lastUsed > 8u) it = st.batches.erase(it); else ++it;
    st.frame.items.reserve(cands.size());
    for (int i = 0; i < (int)cands.size(); ++i) {
        if (consumed[(std::size_t)i] == 1) continue;
        if (consumed[(std::size_t)i] == 2) {
            const int slot = batchAt[(std::size_t)i];
            Item it;
            it.go = batches[(std::size_t)slot].go;
            it.mr = batches[(std::size_t)slot].mr;
            it.mesh = batches[(std::size_t)slot].mesh;
            it.model = Mat4::Identity();
            it.lod = batches[(std::size_t)slot].lod;
            it.materialKey = cands[(std::size_t)i].key;
            it.box = batches[(std::size_t)slot].box;
            it.batched = true;
            st.frame.items.push_back(it);
            continue;
        }
        const Cand& c = cands[(std::size_t)i];
        Item it;
        it.go = c.go; it.mr = c.mr; it.mesh = c.mesh; it.model = c.model; it.lod = c.lod; it.materialKey = c.key; it.box = c.box;
        if (c.leaving) {   // a cross-fade: this level arrives, the other leaves with the pixels this one does not draw
            it.fade = c.fade;
            Item old = it;
            old.mesh = c.leaving; old.lod = c.leavingLod; old.fade = -c.fade; old.box = WorldBox(c.go, *c.leaving);
            st.frame.leaving.push_back(old);
        }
        st.frame.items.push_back(it);
    }
    // Submit order (optimize::DrawOrder, the rules PlanBatches uses): transparents after opaques, back to front, so
    // each blended surface lands on what is behind it; opaques grouped by program, material and mesh so the renderers
    // skip the constants that stay the same, then front to back.
    {
        std::vector<optimize::DrawItem> keys(st.frame.items.size());
        for (std::size_t i = 0; i < keys.size(); ++i) {
            const Item& it = st.frame.items[i];
            optimize::DrawItem& d = keys[i];
            d.transparent = !it.mr || it.mr->Blended();
            d.stateKey = it.mr && it.mr->shader == MeshRenderer::Shader::Custom
                         ? (std::hash<std::string>{}(it.mr->customShader) | 1u) : 0u;   // the program: main, or a custom one
            const std::uint64_t mk = it.materialKey;
            d.materialId = (int)(std::uint32_t)(mk ^ (mk >> 32));
            const std::uint64_t mp = (std::uint64_t)reinterpret_cast<std::uintptr_t>(it.mesh);
            d.meshId = (int)(std::uint32_t)(mp ^ (mp >> 32));
            d.bounds = it.box;
        }
        const std::vector<int> order = optimize::DrawOrder(keys, eye, anyPlanar);
        std::vector<Item> sorted;
        sorted.reserve(order.size());
        for (int i : order) sorted.push_back(st.frame.items[(std::size_t)i]);
        st.frame.items.swap(sorted);
    }
    st.frame.ready = true;
    LastCullCounters().drawn = (int)st.frame.items.size();
    LastCullCounters().culled = st.frame.frustumCulled;
    LastCullCounters().occluded = st.frame.occluded;
    LastCullCounters().lodCulled = st.frame.lodCulled;
    LastCullCounters().lod0 = st.frame.lodCount[0];
    LastCullCounters().lod1 = st.frame.lodCount[1];
    LastCullCounters().lod2 = st.frame.lodCount[2];
    LastCullCounters().lod3 = st.frame.lodCount[3];
    LastCullCounters().batches = st.frame.batches;
    LastCullCounters().drawsSaved = st.frame.drawsSaved;
    return st.frame;
}

} // namespace visibility
} // namespace okay
