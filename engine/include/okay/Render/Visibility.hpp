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
    /// LOD cross-fade (LodFadeFrames): 0 the item draws whole. t in (0, 1): an LOD level arriving, it draws the pixels
    /// whose dither value (LodDither) is below t. -t: the level leaving (only in Frame::leaving), it draws the others,
    /// so the two together cover every pixel exactly once and nothing is blended.
    float fade = 0.0f;
};

struct Frame {
    /// What a GPU renderer submits (merged where safe), in submit order (optimize::DrawOrder): opaque items grouped by
    /// program, material and mesh, then front to back; transparent items last, back to front. While flat ground
    /// shadows are drawn (shadow maps off) the opaque items keep the scene order, because each ground shadow is
    /// blended right after its object and the picture depends on that order.
    std::vector<Item> items;
    /// The LOD levels being left during a cross-fade (Item::fade < 0), one per item of `items` with fade > 0. Only a
    /// renderer that draws the dither draws these (OkayRenderer's colour pass); every other pass and renderer reads
    /// `items` alone and so draws the arriving level whole: depth, motion and shadows see one mesh per object.
    std::vector<Item> leaving;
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
    /// OpaqueAnyView without the alpha test: every solid (not wireframe) mesh object, see-through or not (OkayRenderer's
    /// shadow tint pass picks the see-through casters from these).
    const Mesh* SolidAnyView(const GameObject* go, const GameObject* ignore, const MeshRenderer** mrOut = nullptr) const;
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
/// Which camera a Build is for. Every LOD Group remembers its level (the hysteresis) and its cross-fade once per view
/// id, so two cameras on one scene (the editor's Scene and Game views, split screen, the cameras of a stack, a probe's
/// capture) do not undo each other's choice. A host sets RenderViewId() around each camera's draw (as RenderViewFovY)
/// and the renderers pass it to Build; ids only need to differ between cameras that draw the same scene.
enum ViewId : int {
    kViewMain = 0,          ///< the game's camera (and every host that draws one camera)
    kViewCapture = 1,       ///< a reflection or light probe's six pictures (no cross-fade: they are drawn once)
    kViewEditor = 8,        ///< + the editor's view slot (Scene view, Game view, camera preview, animation preview)
    kViewStack = 16,        ///< + the camera's place in a camera stack or a split screen
};
inline int& RenderViewId() { static int v = kViewMain; return v; }
/// Sets RenderViewId() for one camera's draw and puts the old one back.
struct ViewIdScope {
    int before;
    explicit ViewIdScope(int id) : before(RenderViewId()) { RenderViewId() = id; }
    ~ViewIdScope() { RenderViewId() = before; }
    ViewIdScope(const ViewIdScope&) = delete;
    ViewIdScope& operator=(const ViewIdScope&) = delete;
};
/// How many frames a change of LOD level is cross-faded over (the "Smooth detail changes" switch,
/// RendererSwitch::LodCrossFade: 8 on, 0 off = the level switches in one frame). While it lasts the item of the new
/// level has Item::fade t = step / (frames + 1) and the old level is in Frame::leaving; both dither with LodDither.
/// Not faded: a forced level, a level chosen for an object this view did not draw last frame, a see-through or
/// custom-shader material, a kViewCapture view.
constexpr int kLodFadeFrames = 8;
inline int& LodFadeFrames() { static int frames = kLodFadeFrames; return frames; }
/// The dither value of the pixel (x, y) for the LOD cross-fade: a 4 x 4 ordered dither (Bayer 1973), (rank + 0.5) / 16,
/// the same for a pixel in every frame (see docs/rendering/okay_renderer.md for why it does not move with the frame).
/// lit.okayshader computes the same number; the software reference for the tests.
float LodDither(int x, int y);
inline bool& StaticBatchingEnabled() { static bool on = true; return on; }
inline bool& DynamicBatchingEnabled() { static bool on = true; return on; }

/// `viewId`: which camera this is (ViewId; the renderers pass RenderViewId()).
const Frame& Build(const Scene& scene, const Mat4& vp, const Vec3& eye, int viewW, int viewH,
                   float fovY, const GameObject* ignore, int viewId);
const Frame& Current();

} // namespace visibility
} // namespace okay
