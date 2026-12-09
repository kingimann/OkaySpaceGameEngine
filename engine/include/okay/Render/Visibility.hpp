#pragma once
// What the renderers draw this frame (feature map 2.8 / 27): frustum culling,
// occlusion against Occluder components, LOD selection, and static/dynamic
// batching. Build() fills LastCullCounters. A scene with no LOD Group, no
// Occluder and nothing safe to merge produces one draw per mesh, the same list
// the renderers walked before.
#include "okay/Math/Mat4.hpp"
#include "okay/Render/Culling.hpp"
#include "okay/Scene/Scene.hpp"
#include <vector>

namespace okay {

class Mesh;

namespace visibility {

struct Item {
    GameObject* go = nullptr;
    MeshRenderer* mr = nullptr;
    const Mesh* mesh = nullptr;
    Mat4 model;
    int lod = -1;           ///< -1 when the object has no LOD Group
    bool batched = false;   ///< mesh is already in world space; model is identity
    std::uint64_t materialKey = 0;   ///< equal for objects that draw with the same material values and pictures
    Bounds box;             ///< world-space bounds (a batch: all its members); the draw order sorts on its centre
};

struct Frame {
    /// What a GPU renderer submits (merged where safe), in submit order (optimize::DrawOrder): opaque items grouped by
    /// program, material and mesh, then front to back; transparent items last, back to front. While flat ground
    /// shadows are drawn (shadow maps off) the opaque items keep the scene order, because each ground shadow is
    /// blended right after its object and the picture depends on that order.
    std::vector<Item> items;
    int frustumCulled = 0;
    int occluded = 0;
    int lodCulled = 0;
    int lodCount[4] = {0, 0, 0, 0};
    int batches = 0;
    int batchesRebuilt = 0;           ///< merged this frame; the rest were kept from an earlier frame
    int drawsSaved = 0;
    int individuals = 0;              ///< visible objects before merging
    bool ready = false;

    /// Mesh for a shadow pass. Null when this camera's LOD culled the object.
    /// Camera-frustum and occlusion do not apply: a hidden caster can still shade.
    const Mesh* ShadowMesh(const GameObject* go, const MeshRenderer* mr) const;
    /// The mesh `go` draws into a shadow view whose light view-projection gives `lightFr`, or null when it casts none
    /// there: inactive, first-person only, hidden from this camera (`ignore`), no enabled solid MeshRenderer that casts
    /// shadows, transparent (alpha < 1), dropped by this camera's LOD, empty, or outside the light's view. The one rule
    /// every GPU renderer's shadow pass uses (GLRenderer, OkayRenderer); `mrOut` receives the MeshRenderer.
    const Mesh* ShadowCaster(const GameObject* go, const GameObject* ignore, const Frustum& lightFr,
                             const MeshRenderer** mrOut = nullptr) const;
    /// ShadowCaster without the light's frustum test: the mesh `go` casts into any shadow view (a GPU pass tests the
    /// frusta itself, OkayRenderer's culling of the sun's casters).
    const Mesh* ShadowCasterAnyView(const GameObject* go, const GameObject* ignore, const MeshRenderer** mrOut = nullptr) const;
    /// ShadowCasterAnyView without the cast-shadows switch: every opaque mesh object rays can see (OkayRenderer's ray
    /// tracing: an object that casts no shadow still shows in reflections).
    const Mesh* OpaqueAnyView(const GameObject* go, const GameObject* ignore, const MeshRenderer** mrOut = nullptr) const;
    /// False when this camera should not draw the object (mask, frustum, occlusion, LOD).
    bool Visible(const GameObject* go) const;
    /// LOD (or display) mesh for a visible object. Null when not visible.
    const Mesh* MeshFor(const GameObject* go) const;
};

/// Vertical field of view (degrees) the host was rendering with. Renderers pass
/// it into Build. 60 matches a default camera until a host sets it.
inline float& RenderViewFovY() { static float v = 60.0f; return v; }

inline bool& OcclusionCullingEnabled() { static bool on = true; return on; }
/// How many LOD levels coarser than the camera's a shadow caster with an LOD Group draws (clamped to its last level;
/// 0: the camera's own level). A shadow is a dark area with soft edges: the coarser mesh changes it little and the
/// shadow passes draw every caster once per cascade and tile (docs/rendering/okay_renderer.md, stage 4 part 4). A caster
/// the camera's frustum dropped (no level chosen this frame) counts as level 0.
inline int& ShadowLodBias() { static int levels = 1; return levels; }
/// How much detail LOD Groups keep with distance (the quality level's "Detail of far objects", DisplaySettings
/// RendererSwitch::ObjectDetail): an object is judged as if it were this many times bigger on screen (screen-size
/// groups) or this many times closer (distance groups). 1: the groups' own thresholds; 2: every level is left twice
/// as far away; 0.5: at half the distance. Cull distances scale the same way. Forced levels ignore it.
inline float& LodBias() { static float bias = 1.0f; return bias; }
inline bool& StaticBatchingEnabled() { static bool on = true; return on; }
inline bool& DynamicBatchingEnabled() { static bool on = true; return on; }

const Frame& Build(const Scene& scene, const Mat4& vp, const Vec3& eye, int viewW, int viewH,
                   float fovY, const GameObject* ignore);
const Frame& Current();

} // namespace visibility
} // namespace okay
