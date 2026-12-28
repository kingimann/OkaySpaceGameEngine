#pragma once
#include <cstdint>
#include <cstdlib>
#include <typeindex>
#include "okay/Render/LightProbes.hpp"
#include "okay/Scene/GameObject.hpp"
#include "okay/Scene/SceneSerializer.hpp"
#include "okay/Core/Scheduler.hpp"
#include "okay/Core/Tween.hpp"
#include "okay/Physics/Physics2D.hpp"
#include "okay/Physics/Physics3D.hpp"
#include "okay/Render/Color.hpp"
#include "okay/Math/Bounds.hpp"
#include "okay/Scene/SceneValidation.hpp"
#include "okay/Modeling/Reference.hpp"
#include <algorithm>
#include <memory>
#include <functional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace okay {

class Component;
class SceneLoadJob;
struct SceneStreamRead;   // a streamed load's read and asset decodes (Scene.cpp)
class Camera;
class IRenderer;

/// What a scene holds, counted in one pass (Scene::Stats): enough for a debug overlay or a log line.
struct SceneGraphStats {
    int objects = 0;            ///< live objects (what Scene::Objects() lists)
    int roots = 0;              ///< objects without a parent
    int maxDepth = 0;           ///< levels below the top (a root is level 0; an empty scene is 0)
    int activeInHierarchy = 0;  ///< objects that update and render: switched on, and so is every parent
    int inactive = 0;           ///< objects - activeInHierarchy
    int components = 0;         ///< every component of every live object, the Transforms included
    int runningComponents = 0;  ///< components on the update list (woken up, not removed)
    int awaitingStart = 0;      ///< components added and not yet woken up (they join at the next frame)
    int pendingDestroy = 0;     ///< objects queued by Destroy that the end of the frame will free
    int shells = 0;             ///< destroyed objects still kept as frozen Transforms
    struct TypeCount { std::string type; int count = 0; };
    std::vector<TypeCount> byType;   ///< components per type name, the biggest count first (ties by name)
    /// Short lines for an overlay: "Objects: 120 (3 roots, 40 inactive, depth 4)", the component total and
    /// the `maxTypes` most common component types.
    std::vector<std::string> Lines(int maxTypes = 5) const;
    /// The same lines joined with newlines.
    std::string ToString(int maxTypes = 8) const;
};

/// Owns a graph of GameObjects and drives their lifecycle and rendering.
/// One level / screen of the game.
class Scene {
public:
    explicit Scene(std::string name = "Scene");
    ~Scene();

    Scene(const Scene&) = delete;
    Scene& operator=(const Scene&) = delete;

    const std::string& Name() const { return m_name; }
    void SetName(const std::string& name) { m_name = name; }

    /// Create an empty GameObject (with a Transform) owned by this scene.
    GameObject* CreateGameObject(const std::string& name = "GameObject");

    /// The live object with this persistent id (GameObject::Guid), or nullptr. A hit is a hash lookup
    /// (the index is rebuilt after objects were created, destroyed or reparented); a guid that is not
    /// listed is looked for by scanning the objects, so an id set with SetGuid after the last rebuild is
    /// still found.
    GameObject* FindByGuid(const std::string& guid) const;

    /// Remove every GameObject immediately (used when loading a scene). Components that
    /// are live get OnDisable / OnDestroy first, and the 3D physics world and its gravity
    /// go back to their defaults, like everything else the old scene held. The destructor
    /// does the same OnDestroy pass.
    /// Called while the scene is walking its component lists (from an Awake, Start, Update, LateUpdate,
    /// FixedUpdate, OnRender, OnDisable, OnDestroy or a physics, timer or tween callback: IsUpdating())
    /// the objects are in use, so the call is queued like RequestClear and the scene is emptied at the
    /// end of the frame. Everything made after the call goes with the old scene; to replace the world,
    /// call RequestLoad.
    void Clear();
    /// Empty the scene (what Clear does) at the end of the current frame. Safe from anywhere: a script, a
    /// callback, another thread's main loop hook. The scene is not touched until then; a pending load
    /// then runs on the emptied scene. HasPendingClear() is true until it happened.
    void RequestClear() { m_clearPending = true; }
    bool HasPendingClear() const { return m_clearPending; }
    /// True while the scene is walking its component lists and calling user code (see Clear). Objects
    /// must not be freed then; Clear and SceneSerializer::LoadFromFile / Deserialize check it themselves.
    bool IsUpdating() const { return m_busy > 0; }

    /// Clone a prefab (a GameObject and its descendants) into this scene. The clone is a root
    /// object with the original's LOCAL pose, whatever the original's parent was (Duplicate
    /// keeps the parent). Components, tags, layers and the hierarchy below it are copied;
    /// the clone gets its own instance id and guid.
    GameObject* Instantiate(const GameObject& prefab);
    GameObject* Instantiate(const GameObject& prefab, const Vec3& position);
    /// A root clone at a world position and rotation (scale as the original's).
    GameObject* Instantiate(const GameObject& prefab, const Vec3& position, const Quat& rotation);
    /// A clone under `parent` (nullptr = a root). `worldPositionStays` false keeps the original's
    /// local pose relative to the new parent; true keeps the pose it would have as a root. A
    /// parent that is refused (destroyed, or in another scene) leaves the clone a root.
    GameObject* Instantiate(const GameObject& prefab, Transform* parent, bool worldPositionStays = false);
    /// A clone at a WORLD position and rotation under `parent` (nullptr = a root), like a bullet
    /// leaving a muzzle that is itself moving.
    GameObject* Instantiate(const GameObject& prefab, const Vec3& position, const Quat& rotation, Transform* parent);
    /// A copy of `original` and everything below it, under the same parent with the same local
    /// pose, placed right after it among its siblings, named with UniqueName so "Crate" becomes
    /// "Crate (1)". nullptr when the original is destroyed.
    GameObject* Duplicate(const GameObject& original);
    /// `base` if no sibling already has that name, else "base (1)", "base (2)" ... (the first
    /// free number; a trailing " (n)" on `base` counts from its stem, so "Crate (1)" gives
    /// "Crate (2)"). Siblings are the children of `parent`, or the root objects when it is
    /// null. An empty base reads as "GameObject".
    std::string UniqueName(const std::string& base, const Transform* parent = nullptr) const;

    /// Mark a GameObject for destruction; removed at the end of the frame. Until
    /// then it keeps its place in the hierarchy (and so its world pose), and its
    /// OnDestroy still sees its parent.
    void Destroy(GameObject* go);
    /// End `go`'s life the way it should end: back into the ObjectPool it came from when it came from one that is
    /// still there (it is switched off and kept for the next Get), else Destroy(go). Lifetime, Projectile3D and the
    /// script call `pool_release()` use it, so pooled bullets and effects are reused instead of freed. Queued like
    /// Destroy when the scene is busy. True when the object went back to a pool.
    bool Despawn(GameObject* go);
    /// Destroy every child of `go` (and what is below them), keeping `go`: a list container emptying
    /// its rows, a pool recalling its bullets. Queued like Destroy. Returns how many direct children
    /// were asked (0 for null or a destroyed object).
    int DestroyChildren(GameObject* go);
    /// Destroy `go` after `seconds` of this scene's time (the Update deltas).
    /// Destroying it earlier cancels this; asking again keeps the sooner time.
    /// Zero, less or NaN destroys it like Destroy(go).
    void Destroy(GameObject* go, float seconds);
    /// Take back a delayed destroy asked for with Destroy(go, seconds). True when one was waiting. It does
    /// not touch an object already queued for the end of this frame (see IsDestroyPending).
    bool CancelDelayedDestroy(const GameObject* go);
    /// True when `go` is queued by Destroy for the end of this frame, or waits for a delayed Destroy(go, seconds).
    bool IsDestroyPending(const GameObject* go) const;
    /// Destroy `go` and everything below it right now (OnDestroy runs, the objects are freed),
    /// together with anything else already queued by Destroy. From inside an Update, a physics
    /// callback or an OnDestroy the scene is walking its component lists, so there it does what
    /// Destroy does and the objects go at the end of the frame. Meant for tools, edit mode and
    /// tests; game code should use Destroy.
    void DestroyImmediate(GameObject* go);
    /// Keep `go` and its children when this scene is replaced by RequestLoad (not
    /// by RequestMerge), with the same objects and instance ids. A kept object that
    /// still has a parent outside the kept set moves to the root, keeping its pose.
    /// Timers, tweens and physics contacts of the old scene do not carry over.
    void DontDestroyOnLoad(GameObject* go);
    bool IsDontDestroyOnLoad(const GameObject* go) const;
    /// Take `go` off the DontDestroyOnLoad list again (it is replaced with the scene by the next load). True when it was on it.
    bool CancelDontDestroyOnLoad(const GameObject* go);
    /// Process the pending-destroy queue now (runs OnDestroy + frees the objects).
    /// Update() calls this each frame; the editor calls it in edit mode so deferred
    /// destroys (e.g. removing a rig) take effect without a full simulation tick.
    void FlushDestroyed();

    /// Request loading a .okayscene file at the end of the current frame
    /// (safe to call from a script/Update). Replaces this scene's contents.
    /// The last load requested in a frame wins (a text load requested before it is
    /// dropped). `done`, if given, is told whether the file loaded (false too when
    /// a later request replaced this one).
    void RequestLoad(const std::string& path, std::function<void(bool)> done = {}) {
        if (m_pendingLoadDone) m_pendingLoadDone(false);   // the earlier request never ran
        m_pendingLoad = path; m_hasPendingLoad = true; m_pendingLoadDone = std::move(done);
        m_hasPendingText = false; m_pendingText.clear(); m_pendingTextAfter = {};
    }
    bool HasPendingLoad() const { return m_hasPendingLoad; }
    /// A program-wide hook run at the end of a frame just before a requested file load (RequestLoad) replaces a scene: it gets the
    /// path and returns the path to load (the same one, or another). Empty = no hook. Live Updates sets it in the exported game: a
    /// scene load is the "loading screen" moment where a waiting content version may be applied, and the scene then comes from it.
    static std::function<std::string(const std::string& path)>& BeforeFileLoad();
    /// Why the last RequestLoad / RequestLoadText applied by Update failed (it was also
    /// printed to stderr); empty after a load that worked. The scene is untouched by a failed load.
    const std::string& LastLoadError() const { return m_lastLoadError; }
    /// Like RequestLoad, from serialized scene text (a save game) instead of a
    /// file; `after` runs once the loaded objects have started.
    void RequestLoadText(std::string text, std::function<void(Scene&)> after = {}) {
        if (m_pendingLoadDone) { auto d = std::move(m_pendingLoadDone); m_pendingLoadDone = {}; d(false); }
        m_pendingText = std::move(text); m_pendingTextAfter = std::move(after);
        m_hasPendingText = true; m_hasPendingLoad = false; m_pendingLoad.clear();
    }

    /// Additively MERGE another .okayscene into this one at the end of the frame,
    /// translated by `offset` — combine scenes into one seamless world without
    /// replacing what's already here. Safe to call from a script/Update; the new
    /// objects get Awake/Start on the next flush.
    void RequestMerge(const std::string& path, const Vec3& offset = Vec3{0, 0, 0}) {
        m_pendingMerges.push_back({path, offset});
    }

    // ---- Incremental scene loads ----------------------------------------
    /// How BeginAsyncLoad brings a scene in.
    struct AsyncLoadOptions {
        /// true: merge into what is here (see RequestMerge); false: replace this scene's
        /// contents, DontDestroyOnLoad objects excepted (as RequestLoad does).
        bool  additive = false;
        Vec3  offset{0, 0, 0};          // additive: moves the new top-level objects
        int   objectsPerFrame = 64;    // GameObjects created per Update
        std::function<void(float)> onProgress;   // 0..1, after each step
        std::function<void(bool)>  onDone;       // once: true = loaded, false = failed / cancelled
        /// Streamed load (docs/engine/asset_streaming.md; what WorldStreamer cells use): the file is read on a job
        /// thread, the meshes and textures it names are decoded there too through the asset streamer
        /// (AssetManager::Stream, at `priority`), and only then are the objects made, a few at a time under the
        /// streamer's per-frame time budget (AssetManager::FrameBudgetMs; `objectsPerFrame` is ignored). Every
        /// streamed load and spread unload in a frame shares that one budget. BeginAsyncLoad returns a handle at
        /// once; a file that cannot be read reports through onDone(false) a frame later.
        bool  stream = false;
        float priority = 0.0f;          // stream: higher is read, decoded and made first
    };
    /// Where a load stands (the streamer's per-cell state).
    enum class LoadPhase { None, Reading, Creating, Loaded, Failed, Unloading };
    /// A replacing load (additive false) is the newest word on what the scene should be: a deferred load or text
    /// load still waiting, and a replacing load still in flight, are cancelled (their callbacks hear false; what a
    /// load in flight made is removed) when this one begins. An additive load is not cancelled by it until the
    /// replacing load clears the scene, which takes the additive content with it.
    /// Start loading a .okayscene over several frames: the file is read now and
    /// `objectsPerFrame` objects are made at the end of each Update, so a loading
    /// screen keeps running. Nothing in the new content Awakes or Starts until all of it
    /// is in. Returns a handle (> 0), or 0 if the file could not be read (onDone(false)
    /// has then run). RequestLoad / RequestMerge are unchanged and still load in one go.
    int   BeginAsyncLoad(const std::string& path, AsyncLoadOptions opts);
    int   BeginAsyncLoad(const std::string& path) { return BeginAsyncLoad(path, AsyncLoadOptions()); }
    bool  IsLoading(int handle) const;
    /// Finished without error (and not unloaded yet).
    bool  IsLoaded(int handle) const;
    bool  AnyLoading() const;
    /// 0..1 while loading, 1 once loaded, 0 for an unknown / failed handle.
    float LoadProgress(int handle) const;
    /// Remove what that load brought in (destroyed at the end of the frame), or stop it
    /// half way and remove what it made. False for an unknown handle. For a replacing
    /// (non-additive) load this does not bring the old scene back.
    bool  UnloadAdditive(int handle);
    /// UnloadAdditive spread over frames: the objects go a few at a time (children before parents) under the
    /// streaming frame budget, and a load still reading or decoding its assets is cancelled (its queued decodes are
    /// dropped). The handle reads as Unloading until the last object is gone. False for an unknown handle.
    bool  UnloadAdditiveSpread(int handle);
    LoadPhase GetLoadPhase(int handle) const;
    /// Finish a load now, in this call (a teleport, a loading screen): waits for its read and mesh decodes and makes
    /// every object at once. True when it is loaded.
    bool  CompleteLoad(int handle);
    /// The top-level objects a finished load made (empty while it is loading or after a failure).
    std::vector<std::uint64_t> LoadedRoots(int handle) const;
    /// A streamed load's priority changed (the player moved): its reads, decodes and object creation reorder.
    void  SetLoadPriority(int handle, float priority);
    /// What streamed loads and spread unloads did in the last frame.
    struct StreamFrameStats {
        double ms = 0.0;        ///< main-thread time spent on them
        int created = 0;        ///< objects made
        int destroyed = 0;      ///< objects removed
        int started = 0;        ///< loads that finished (Awake / Start of their components ran)
    };
    const StreamFrameStats& LastStreamFrame() const { return m_streamFrame; }
    /// For tests: the clock (milliseconds) the streaming frame budget is measured with (empty = the real clock).
    void  SetStreamClock(std::function<double()> nowMs) { m_streamClock = std::move(nowMs); }

    // ---- Queries -------------------------------------------------------
    GameObject* Find(const std::string& name) const;
    /// The first object (in scene order) carrying `tag`; an empty tag matches nothing.
    /// Served from a tag index (rebuilt only when objects or tags changed).
    GameObject* FindWithTag(const std::string& tag) const;
    /// Every object carrying `tag`, in scene order.
    std::vector<GameObject*> FindGameObjectsWithTag(const std::string& tag) const;
    /// How many objects carry `tag` (0 for the empty tag).
    int CountWithTag(const std::string& tag) const;
    /// Every object called exactly `name`, in scene order.
    std::vector<GameObject*> FindGameObjectsWithName(const std::string& name) const;
    /// Every object on `layer` (0-31; anything else matches nothing), in scene order, and how many.
    std::vector<GameObject*> FindGameObjectsOnLayer(int layer) const;
    int CountOnLayer(int layer) const;
    /// The tags objects carry that are not in the project tag list (Tags::All), sorted, each once.
    std::vector<std::string> UnlistedTags() const;
    /// Give every object tagged `from` the tag `to` ("" removes the tag). Returns how many changed;
    /// 0 and nothing changed when `from` is empty or `to` is not accepted (Tags::Accepts).
    int ReplaceTag(const std::string& from, const std::string& to);
    /// The world-space box around the renderers (mesh and sprite) of `root` and, with
    /// `includeChildren`, everything below it. Inactive objects (with their subtrees) and disabled
    /// renderers are left out. Empty (Bounds::IsEmpty) when nothing draws. Reads every mesh
    /// vertex: cache the result rather than calling it every frame on a big model.
    static Bounds WorldBounds(const GameObject& root, bool includeChildren = true);

    // ---- Layer collision matrix (shared by 2D and 3D physics) ----------
    /// Whether colliders on layers a and b interact (all do by default). Applies to
    /// both physics worlds, is saved with the scene, and resets on Clear().
    void SetLayerCollision(int a, int b, bool enabled);
    bool LayersCollide(int a, int b) const { return m_physics.LayersCollide(a, b); }
    /// Bit b set = layer b collides with `layer`: a ready layer mask for a physics query.
    std::uint32_t LayerCollisionMask(int layer) const { return m_physics.CollisionMask(layer); }
    /// Every layer collides with every other again.
    void ResetLayerCollisions();
    bool HasCustomLayerCollisions() const;
    /// Ready-made matrices. Everything = the default; Nothing = no pair collides (not even a layer
    /// with itself); SameLayerOnly = a layer collides with itself and with no other.
    enum class LayerCollisionPreset { Everything, Nothing, SameLayerOnly };
    void ApplyLayerCollisionPreset(LayerCollisionPreset preset);
    /// Set every pair (a, b) with layer a in `maskA` and layer b in `maskB` (bit n = layer n).
    void SetLayerCollisionGroups(std::uint32_t maskA, std::uint32_t maskB, bool enabled);
    /// SetLayerCollision with layer names (Layers::NameToLayer). False, nothing changed, when a name is unknown.
    bool SetLayerCollisionByName(const std::string& a, const std::string& b, bool enabled);
    /// The pairs that do not collide, each once with first <= second (a layer that ignores itself is (n, n)).
    std::vector<std::pair<int, int>> DisabledLayerPairs() const;
    /// Look an object up by hierarchy path: "Parent/Child/Leaf" starts at a root object
    /// called "Parent" and follows child names. Siblings with the same name are all tried (the
    /// first complete match in scene and sibling order wins), names that contain '/' work, runs
    /// of '/' count as one and a leading or trailing '/' is allowed. Find() also accepts a path
    /// when no object is literally named so.
    GameObject* FindByPath(const std::string& path) const;
    /// Every object a hierarchy path names, in scene order and sibling order. With two siblings called
    /// "Door" a path through one of them that has no match below it goes on to the other one, which
    /// FindByPath does too (it returns the first object of this list). Names may themselves contain '/':
    /// an object called "a/b" at the top is found by "a/b" and by "a/b/c" for its child "c".
    std::vector<GameObject*> FindAllByPath(const std::string& path) const;
    /// The objects with no parent, in scene order (the top level of the hierarchy).
    std::vector<GameObject*> Roots() const;
    /// Counts for an overlay or a log: objects, roots, depth, active ones, components per type, the
    /// destroy queue. One pass over the scene (a few component names are looked up once per type, not
    /// per component); a deep hierarchy is walked with a stack.
    SceneGraphStats Stats() const;
    /// Check this scene for broken things (see SceneSerializer::Validate): component
    /// records and fields it cannot read, missing asset files, broken parent links and
    /// duplicate guids. Works on the scene's saved form, so runtime-only objects are not covered.
    SceneValidationReport Validate(const std::string& assetRoot = "") const;
    const std::vector<std::unique_ptr<GameObject>>& Objects() const { return m_objects; }
    /// Bumped whenever objects are created or destroyed (or the scene is cleared):
    /// components that cache GameObject/Transform pointers re-resolve when it changes.
    std::uint64_t StructureVersion() const { return m_structureVersion; }
    /// Note a hierarchy change (an object created, destroyed or reparented), so
    /// caches keyed on StructureVersion() re-resolve.
    void MarkStructureChanged() { ++m_structureVersion; }
    /// Bumped whenever a component is added to or removed from any object.
    std::uint64_t ComponentVersion() const { return m_componentVersion; }
    /// A process-unique id for this scene (never reused), for caches keyed by scene.
    std::uint64_t Uid() const { return m_uid; }
    /// How many times Update has delivered OnEnable / OnDisable to the components that were switched on or
    /// off since the last one. A component that was switched off before the count moved has not heard
    /// about it yet (an ObjectPool waits for the count to move before it reuses a released object).
    std::uint64_t UpdateCount() const { return m_updateCount; }

    /// Layer a widget frontmost/backmost. UI draws in hierarchy order, so a parented
    /// object moves to the last/first slot among its SIBLINGS (last = on top); a root
    /// object moves to the end/start of the scene's object list. Used for UI layering.
    void MoveToFront(GameObject* go);
    void MoveToBack(GameObject* go);
    /// Reorder `go` among its siblings (same parent) by `dir` (-1 = up/earlier,
    /// +1 = down/later) — drives hierarchy reordering and UI draw order.
    void MoveSibling(GameObject* go, int dir);
    /// Move `go` to the first (toFront) or last sibling position.
    void MoveSiblingToEdge(GameObject* go, bool toFront);
    /// Make `go` a sibling of `anchor` placed just before/after it (drag-reorder).
    void ReorderSibling(GameObject* go, GameObject* anchor, bool after);

    /// Collect every component of type T across all GameObjects in the scene.
    template <typename T>
    std::vector<T*> FindObjectsOfType() const {
        if (!OldSceneQueries()) {
            // The answer only changes when a component or an object is added, removed or reparented, so it is
            // kept per type and stamped with the scene's structure / component versions. A call in a frame where
            // nothing changed copies the pointer list instead of walking every object with dynamic_cast.
            // (OKAY_OLD_SCENE_QUERIES=1 turns this off to compare.)
            TypeQueryEntry& e = m_typeQueries[std::type_index(typeid(T))];
            const bool fresh = e.list && e.structure == m_structureVersion && e.component == m_componentVersion &&
                               e.objects == m_objects.size();
            if (!fresh) {
                auto list = std::make_shared<std::vector<T*>>();
                list->reserve(m_objects.size());
                for (const auto& go : m_objects) go->template CollectComponents<T>(*list);
                e.list = std::move(list);
                e.structure = m_structureVersion; e.component = m_componentVersion; e.objects = m_objects.size();
            }
            return *static_cast<std::vector<T*>*>(e.list.get());
        }
        std::vector<T*> out;
        out.reserve(m_objects.size());   // typically ~1 of a given type per object
        for (const auto& go : m_objects)
            go->template CollectComponents<T>(out);   // append directly — no per-object temp vector
        return out;
    }
    /// True when OKAY_OLD_SCENE_QUERIES=1: FindObjectsOfType walks every object each call (the old behaviour).
    static bool& OldSceneQueriesFlag() { static bool v = [] { const char* e = std::getenv("OKAY_OLD_SCENE_QUERIES"); return e && *e == '1'; }(); return v; }
    static bool OldSceneQueries() { return OldSceneQueriesFlag(); }
    /// The first component of type T found in the scene, or nullptr.
    template <typename T>
    T* FindObjectOfType() const {
        for (const auto& go : m_objects)
            if (T* c = go->GetComponent<T>()) return c;
        return nullptr;
    }

    /// Set by the UI kit's Event System when one runs: true while the pointer is over UI that keeps its clicks
    /// from world objects. DispatchPointer then sends no mouse messages to world objects. Null: never.
    using WorldPointerFilter = bool (*)(Scene& scene);
    static inline WorldPointerFilter worldPointerFilter = nullptr;

    /// The camera used for rendering. Set automatically by Camera::Awake.
    Camera* mainCamera = nullptr;

    /// Time-based callbacks (Invoke / InvokeRepeating / Tween), ticked each
    /// frame during Update.
    Scheduler& scheduler() { return m_scheduler; }
    /// The script API's key-value store for this scene (Okay.Store, okay/Scripting/OkayApi.hpp). Opaque here; it dies
    /// with the scene.
    std::shared_ptr<void>& ScriptStoreSlot() { return m_scriptStore; }
    /// Running tweens (DOTween-style animations), ticked each frame during Update
    /// and killed with the objects they animate.
    TweenManager& tweens() { return m_tweens; }

    /// The 2D physics world, stepped each frame during Update.
    Physics2D& physics() { return m_physics; }
    const Physics2D& physics() const { return m_physics; }
    /// The 3D physics world, stepped each frame during Update.
    Physics3D& physics3D() { return m_physics3d; }
    const Physics3D& physics3D() const { return m_physics3d; }
    /// Set false to skip the physics step (e.g. for pure-UI scenes).
    bool physicsEnabled = true;
    /// With this above 0, physics runs in steps of this many seconds whatever the
    /// frame rate, so a game behaves the same at 30 and 240 FPS (frame time left
    /// over carries to the next frame). 0 = one step per frame, sized to the frame.
    /// The player, the editor's Play mode and the dedicated server use
    /// kDefaultFixedStep (scripts' FixedUpdate rate) unless the project set another
    /// rate; a bare Scene keeps 0.
    float fixedTimeStep = 0.0f;
    static constexpr float kDefaultFixedStep = 1.0f / 50.0f;
    /// Fixed steps plus interpolation: how games run. A project rate set with
    /// SetProjectPhysicsRate replaces the 50 Hz default; turning it off is unchanged.
    void UseFixedStepPhysics(bool on = true);
    /// Steps per second (1 / fixedTimeStep). 0 means one step per frame.
    /// Values outside 1..500 are pulled into that range; 0 or less turns the fixed step off.
    void SetPhysicsStepsPerSecond(float stepsPerSecond);
    float PhysicsStepsPerSecond() const;
    void SetSmoothPhysics(bool on) { interpolatePhysics = on; }
    bool SmoothPhysics() const { return interpolatePhysics; }
    /// What Play and a built game start from. 50 and smooth-on match UseFixedStepPhysics
    /// before any project set a rate, so old scenes stay the same until this is called.
    static void SetProjectPhysicsRate(float stepsPerSecond, bool smooth);
    /// The most frame time physics catches up on in one frame, so a long hitch
    /// can't snowball into ever more steps.
    float maxPhysicsCatchUp = 1.0f / 3.0f;
    /// Draw rigidbodies part way between their last two physics poses, so motion
    /// stays smooth when the frame rate and the physics rate differ. The player
    /// and the editor's Play mode turn it on; a body moved by game code jumps
    /// there with no blending.
    bool interpolatePhysics = false;
    /// How far the current frame is between the last physics step and the next (0..1).
    float PhysicsAlpha() const { return m_physicsAlpha; }
    /// Physics steps taken during the last Update.
    int PhysicsStepsLastFrame() const { return m_physicsSteps; }
    /// Whether scripts (Script, Visual Script and Actions components) run. The
    /// editor turns it off outside Play, so opening, previewing or editing a scene
    /// never runs game code; their Start runs once it's back on.
    bool runScripts = true;

    /// Per-scene rendering settings, saved with the scene so a built game shows
    /// the same sky and base lighting the editor previews (skybox + ambient).
    struct RenderSettings {
        bool  skybox     = true;
        Color skyTop     = Color::FromBytes(70, 120, 200);   // zenith
        Color skyHorizon = Color::FromBytes(150, 185, 225);  // horizon haze
        Color skyBottom  = Color::FromBytes(120, 120, 130);  // ground-ish
        float ambient    = 0.15f;                            // base light (0..1)
        // Distance fog: fades distant geometry toward `fogColor` between
        // `fogStart` and `fogEnd` world units from the camera (depth cue + it
        // hides the far clip / pop-in). Off by default.
        bool  fog        = false;
        Color fogColor   = Color::FromBytes(150, 185, 225);  // default = horizon
        float fogStart   = 20.0f;
        float fogEnd     = 90.0f;
        // Screen-space vignette: darken the frame's edges/corners by `vignette`
        // strength (0 = off .. 1 = strong). A cheap post overlay drawn on top of the
        // finished frame, so it looks identical on every renderer backend. Great for
        // focus/mood without touching the 3D shading path.
        float vignette   = 0.0f;
        float vignettePulse = 0.0f;   ///< runtime only, never saved: a camera's hit flash, added to `vignette` when drawn
        // Filmic rendering: a gamma-correct pipeline (albedo decoded to linear,
        // lighting in linear space, sRGB-encoded output) plus ACES tonemapping,
        // which rolls bright over-1.0 lighting off toward white instead of
        // hard-clipping. ON by default — this is what gives shading its depth;
        // turn off to get the legacy flat response back.
        bool  tonemap    = true;
        // ---- Skybox customization ----
        // Where the horizon band sits in the sky gradient, as a fraction of the view
        // height (0 = top, 0.5 = middle, 1 = bottom). Raise it for more sky, lower it
        // for a high horizon.
        float skyHorizonPos = 0.5f;
        // An optional sun disc painted into the sky (screen-space): position (0..1 of
        // the view), size (radius as a fraction of view height), color, and a soft
        // glow halo. Cheap and backend-independent, like the vignette.
        bool  skySun      = false;
        float skySunX     = 0.5f;
        float skySunY     = 0.30f;
        float skySunSize  = 0.05f;
        Color skySunColor = Color::FromBytes(255, 245, 214);
        // An optional star field painted in the upper sky (above the horizon band) —
        // great for night / space skies. Stars are placed deterministically from a
        // seed (so they don't flicker) via SkyStars(); density scales the count and
        // brightness scales their alpha. Cheap and backend-independent.
        bool  skyStars      = false;
        float skyStarDensity = 0.5f;    // 0..1 -> up to ~kSkyStarMax stars
        float skyStarBright  = 0.9f;    // 0..1 star alpha
        // How the ambient (indirect) light varies with surface direction:
        // 0 Flat = one colour everywhere; 1 Hemisphere = brighter on up-facing,
        // darker on down-facing surfaces (the default look); 2 Sky = up-facing
        // surfaces take the sky colours and down-facing ones the ground colour; 3 Environment = the light the sky itself
        // gives (its irradiance from the environment cube, the same light the reflections show), as Unity's
        // "Environment Lighting: Skybox" (a new 3D scene's default; renderers without the cube use Sky).
        enum AmbientMode { AmbientFlat = 0, AmbientHemisphere = 1, AmbientSky = 2, AmbientEnvironment = 3 };
        int   ambientMode = AmbientHemisphere;
        float ambientSkyTint = 0.7f;    // Sky mode: how strongly the sky colours tint (0..1.5); Environment: its strength
        // Auto brightness: lights set to real-world units (lux, lumens) are scaled so the scene's brightest light
        // shows as "fully lit", like an eye or camera adapting. Off = a fixed reference (a bright overcast day).
        bool  autoBrightness = true;
        // Baked light probes (Lighting window > Bake probes): ambient light that changes from place to place.
        LightProbeGrid probes;

        // ---- Fog modes (extend the distance fog above) ----
        // Linear uses fogStart/fogEnd. Exponential thickens with `fogDensity` per
        // unit of distance. Height adds a layer that thins above `fogHeight` by
        // `fogFalloff` per unit of altitude (valley mist, a low morning fog).
        // fogMatchSky takes the fog colour from the sky's horizon, so distant
        // geometry dissolves into the sky instead of a flat band.
        enum FogMode { FogLinear = 0, FogExponential = 1, FogHeight = 2 };
        int   fogMode     = FogLinear;
        float fogDensity  = 0.02f;
        float fogHeight   = 0.0f;
        float fogFalloff  = 0.15f;
        bool  fogMatchSky = false;

        // ---- Sky mode ----
        // Colour = the gradient above (painted screen-space by the editor / player).
        // Procedural = a sun-driven sky drawn by the GPU renderers behind
        // everything: colours follow the sun's height (the scene's directional
        // light, so a DayNightCycle drives it), a sun disc with a halo, horizon
        // haze, stars at night (skyStarDensity / skyStarBright) and a cloud layer.
        enum SkyMode { SkyColour = 0, SkyProcedural = 1 };
        int   skyMode      = SkyColour;
        float skySunDisc   = 2.5f;    // sun disc angular radius, degrees
        float skySunHalo   = 0.6f;    // 0..1 halo / glow around the sun
        float skyHaze      = 0.5f;    // 0..1 horizon haze brightness
        float cloudCover   = 0.0f;    // 0 = clear .. 1 = overcast
        float cloudDensity = 0.6f;    // 0..1 opacity of the cloud layer
        float cloudSpeed   = 1.0f;    // drift speed multiplier
        float cloudScale   = 1.0f;    // noise scale (bigger = larger clouds)
        // The Procedural sky's air (OkayRenderer, docs/rendering/okay_renderer.md "Sky: atmosphere and clouds"): on, the
        // sky's colours come from how air scatters sunlight and the clouds are volumetric; off, the gradient above.
        // Saved as `skyair` when not the defaults.
        bool  skyAtmosphere = true;
        float skySunStrength = 16.0f;                         // the sun's brightness above the air (the sky's light)
        Color skyGroundAlbedo = Color{0.3f, 0.3f, 0.3f, 1.0f};  // the ground's colour as the air sees it (light it gives back)

        // ---- Post-processing (GPU renderers; the software renderer keeps its
        // own output). With everything off / neutral the frame is untouched. ----
        struct PostSettings {
            float exposure = 1.0f;                                   // scene brightness multiplier
            enum Tonemap { TonemapNone = 0, TonemapACES = 1, TonemapFilmic = 2 };
            int   tonemap = TonemapACES;                             // curve for the linear pipeline
            bool  bloom = false;
            float bloomThreshold = 1.0f, bloomIntensity = 0.6f, bloomRadius = 1.0f;
            float bloomSoftness = 0.0f;                              // 0 = hard threshold (today), 1 = widest soft knee (PostQualityMath.hpp)
            bool  grading = false;
            float temperature = 0.0f, tint = 0.0f;                  // -1..1 white balance
            float saturation = 1.0f, contrast = 1.0f;
            Vec3  lift{0, 0, 0}, gamma{0, 0, 0}, gain{0, 0, 0};     // -1..1 per channel (0 = neutral)
            float vignetteSmooth = 0.5f;                             // intensity is RenderSettings::vignette
            bool  fxaa = false;
            bool  ssao = false;
            float ssaoRadius = 0.5f, ssaoIntensity = 0.8f;
            float ssaoPower = 1.0f;                                  // 1 = today; above 1 darker creases and crisper, below 1 wider and lighter
            bool  dof = false;
            float dofFocus = 10.0f, dofRange = 8.0f;
            // ---- Camera effects (OkayRenderer; docs/rendering/okay_renderer.md "Camera effects"). Saved as `postcam`
            // when not the defaults; off / neutral by default (the lens flare below is on), so no existing scene changes
            // beyond the flare. ----
            bool  autoExposure = false;          // exposure measured from the frame each frame, the eye adapting over time
            float exposureCompensation = 0.0f;   // EV added to the measured exposure (+1 twice as bright)
            float adaptationSpeed = 1.5f;        // how fast the eye adapts (per second; darkening at half this)
            std::string gradingLut;              // a 3D lookup table: a .cube file or an N^2 x N picture ("" none)
            float lutStrength = 1.0f;            // 0 the frame as it is .. 1 fully through the table
            float dofFStop = 0.0f;               // depth of field from a lens: f-number (0: the focus range above)
            float dofFocalLength = 50.0f;        // mm
            float dofSensorHeight = 24.0f;       // mm (full frame)
            bool  motionBlur = false;            // per-object motion blur from the frame's motion
            float motionBlurShutter = 0.5f;      // share of the frame time the shutter is open (0.5: 180 degrees)
            float filmGrain = 0.0f;              // 0 none .. 1 strong
            float grainSize = 1.0f;              // pixels per grain
            // Lens flare (OkayRenderer, round 9): dim copies and a ring of the brightest light, and the sun's star while
            // it is in view and not hidden. On by default (rule 17); saved in `postcam` only when changed.
            bool  lensFlare = true;
            float lensFlareStrength = 1.0f;      // 0 none .. 1 normal .. 4 strong
        };
        PostSettings post;

        // ---- Weather ----
        // Presets spawn rain / snow particle systems that follow the active camera;
        // storm adds gusts and lightning. `wind` is the global wind vector that
        // particle systems and Water read. Changes fade over `weatherFade` seconds.
        struct WeatherSettings {
            enum Preset { None = 0, Rain = 1, Snow = 2, Storm = 3 };
            int   preset = None;
            float intensity = 0.5f;      // 0..1
            float fade = 2.0f;           // seconds to blend between presets
            Vec3  wind{0, 0, 0};         // world units / second
            std::string thunderSound;    // optional clip played on a lightning strike
        };
        WeatherSettings weather;
    };
    RenderSettings renderSettings;

    /// Reference pictures (blueprint planes) the editor draws in the Scene view to trace a model from; saved as `refimage` records.
    std::vector<modeling::RefImageRecord> refImages;

    /// Default TTF/OTF font for this scene's UI widgets (buttons, dropdowns, tabs,
    /// toggles, sliders, input fields, tooltips, ...). Empty = the built-in 8x8
    /// bitmap font. A widget/Text with its own fontPath overrides this. Travels with
    /// the scene so the editor preview and the shipped player match.
    std::string uiFont;
    /// In-game UI drawing quality: 0 Fast, 1 Good (the default), 2 Best, 3 Old look (the drawing before the UI quality work, kept for comparison).
    /// Saved with the scene as `uiquality N`; a scene without the record is Good. The environment variables
    /// OKAY_UI_QUALITY=fast|good|best|old and OKAY_CLASSIC_UI=1 override it (see okay/UI/UIFontPolicy.hpp).
    int uiQuality = 1;
    /// Scene-level records of the file this build does not know (a setting a newer build wrote), each one whole
    /// line, written back as they were by SceneSerializer::Serialize. Set by a full load (not by a merge or
    /// Instantiate), cleared with the scene. See GameObject::unknownRecords for the per-object ones.
    std::vector<std::string> unknownRecords;

    // ---- Lifecycle (driven by the Application) ------------------------
    /// Run Awake/Start on all components created so far.
    void Start();
    /// Advance one frame: flush pending components, Update, LateUpdate, cleanup.
    void Update(float deltaTime);
    /// Re-pick mainCamera from the live cameras (see PickRenderCamera). Runs at the
    /// end of every Update; call it after switching cameras outside of Update.
    void ResolveMainCamera();
    /// The cameras that can render now (enabled, active in the hierarchy), lowest
    /// depth first; equal depths keep scene order. Render them in this order: the
    /// first clears the frame, later ones follow Camera::ClearPlan.
    std::vector<Camera*> CameraStack() const;
    /// Issue the render pass to the given backend.
    void Render(IRenderer& renderer);
    /// The object the cursor was over at the last OnMouse* dispatch (nullptr if none).
    GameObject* MouseHoverObject() const { return m_mouseHover; }

    /// While alive, records the address of every component removed from this
    /// scene, so code holding raw component pointers across user callbacks (the
    /// physics steps) can skip the ones a callback removed. The recorded pointers
    /// are only compared, never dereferenced.
    class RemovalWatch {
    public:
        explicit RemovalWatch(Scene& scene) : m_scene(scene) { scene.m_removalWatches.push_back(&m_removed); }
        ~RemovalWatch() {
            auto& w = m_scene.m_removalWatches;
            w.erase(std::find(w.begin(), w.end(), &m_removed));
        }
        RemovalWatch(const RemovalWatch&) = delete;
        RemovalWatch& operator=(const RemovalWatch&) = delete;
        bool Gone(const Component* c) const {
            return !m_removed.empty() && std::find(m_removed.begin(), m_removed.end(), c) != m_removed.end();
        }
        bool Any() const { return !m_removed.empty(); }
    private:
        Scene& m_scene;
        std::vector<const Component*> m_removed;
    };

private:
    const std::unordered_map<std::string, std::vector<GameObject*>>& TagIndex() const;
    const std::vector<GameObject*>* TagList(const std::string& tag) const;   // checked against what the objects carry now
    struct BusyScope;                  // marks the stretches where component lists are being walked
    int m_busy = 0;
    std::uint64_t m_updateCount = 0;   // Updates that have passed the activation step (UpdateCount)
    bool m_clearPending = false;       // a Clear / RequestClear waiting for the end of the walk
    void ApplyPendingClear();          // runs it once nothing is being walked
    void FlushDestroyedNow();          // FlushDestroyed without the queued Clear
    void DetachDying(const std::vector<GameObject*>& batch, const std::unordered_set<const GameObject*>& inScene);
    mutable std::unordered_map<std::string, std::vector<GameObject*>> m_tagIndex;
    mutable std::uint64_t m_tagIndexStructure = 0, m_tagIndexTags = 0;
    mutable std::size_t   m_tagIndexCount = 0;
    void StepPhysics(float deltaTime);
    void RunFixedUpdate(float step);   // Component::FixedUpdate for every component that can run
    void DestroyAllLive();             // OnDisable + OnDestroy for live components (Clear, ~Scene)
    float m_physicsAcc = 0.0f;     // frame time not yet simulated
    float m_physicsAlpha = 0.0f;
    int   m_physicsSteps = 0;
    friend class GameObject;
    void QueuePending(Component* component);
    void NotifyComponentRemoved(Component* component);
    void FlushPending();
    /// Pick the object under the cursor (main camera, 2D bounds) and dispatch the
    /// OnMouseEnter/Exit/Over/Down/Up/Click messages, tracking state across frames.
    void DispatchPointer();
    void DispatchActivation();   // OnEnable / OnDisable for components switched on/off
    /// OnEnable (if owed), then Start. True when the component survived (an OnEnable
    /// that removed or destroyed it makes the rest of its start-up unsafe: the caller
    /// must not touch it again).
    bool StartComponent(Component* c);
    void TickDelayedDestroys(float deltaTime);
    void StepAsyncLoads();
    void DestroyLoadedObjects(const std::vector<std::uint64_t>& ids);
    /// DontDestroyOnLoad objects taken out of the scene while it is replaced.
    struct KeptState {
        std::unordered_set<const GameObject*> keep;
        std::vector<std::unique_ptr<GameObject>> objects;
        std::vector<Component*> active, pending;
        std::vector<GameObject*> marked;
        // What a load that did not happen must put back: where every object stood, and which kept objects
        // were taken off a parent that is not kept (with their place among its children).
        std::vector<const GameObject*> order;
        std::vector<Component*> activeOrder;   // the update list as it was
        Camera* mainCamera = nullptr;          // the main camera, when it is a kept one
        struct Unparented { GameObject* go; Transform* parent; int index; };
        std::vector<Unparented> unparented;
    };
    void DetachKept(KeptState& k);
    /// Put the kept objects back. With `undo` (the load failed, the old scene stays) they also go back to the
    /// places they stood in: the object order and the parents they were taken off.
    void ReattachKept(KeptState& k, bool undo = false);
    /// After a multi-frame replacing load: the kept objects come last again, as they do after a one-go load.
    void MoveKeptToEnd();
    struct LoadRecord {
        int handle = 0;
        std::unique_ptr<SceneLoadJob> job;
        AsyncLoadOptions opts;
        std::vector<Component*> held;   // made by the job, not yet adopted
        bool finished = false, ok = false;
        bool rush = false;               // CompleteLoad: no frame budget, wait for the read
        std::string path;                // stream: the file, read on a job thread
        std::shared_ptr<SceneStreamRead> read;   // stream: the read and the asset decodes (Scene.cpp)
    };
    /// A spread unload: object ids, children before parents, removed from `next` on.
    struct UnloadRecord { int handle = 0; std::vector<std::uint64_t> ids; std::size_t next = 0; };
    std::vector<UnloadRecord> m_unloads;
    StreamFrameStats m_streamFrame;
    std::function<double()> m_streamClock;
    double StreamNow() const;
    bool StreamReady(LoadRecord& r);     // stream: the read and its decodes are done (starts the texture prefetch)
    int  RemoveUnloading(std::size_t atMost);   // spread unloads: one batch, returns how many objects went
    void StepUnloads(double start, double budgetMs);
    std::vector<std::uint64_t> ChildrenFirst(const std::vector<std::uint64_t>& ids) const;
    LoadRecord* FindLoad(int handle);
    const LoadRecord* FindLoad(int handle) const;
    std::vector<LoadRecord> m_loads;
    int m_nextLoadHandle = 1;

    GameObject* m_mouseHover = nullptr;   // object the cursor was over last frame
    GameObject* m_mousePress = nullptr;   // object a press began on (for click)
    bool        m_mouseWasDown = false;   // left button state last frame

    std::string m_name;
    Scheduler   m_scheduler;
    std::shared_ptr<void> m_scriptStore;   // Okay.Store (see ScriptStoreSlot)
    TweenManager m_tweens;
    Physics2D   m_physics;
    Physics3D   m_physics3d;
    std::vector<std::unique_ptr<GameObject>> m_objects;
    /// Destroyed objects, stripped to their Transform. Kept until the scene is
    /// cleared so a component still pointing at a deleted bone / target / follow
    /// object reads a frozen transform instead of freed memory.
    std::vector<std::unique_ptr<GameObject>> m_graveyard;
    struct TypeQueryEntry { std::shared_ptr<void> list; std::uint64_t structure = 0, component = 0; std::size_t objects = 0; };
    mutable std::unordered_map<std::type_index, TypeQueryEntry> m_typeQueries;   ///< FindObjectsOfType<T> answers
    std::uint64_t m_structureVersion = 1;
    std::uint64_t m_componentVersion = 1;
    std::uint64_t m_uid = 0;
    bool m_hasOrdered = false;   // some component has a non-zero ExecutionOrder
    std::vector<Component*>  m_pending;   // awaiting Awake/Start
    std::vector<Component*>  m_active;    // receive Update each frame
    std::vector<GameObject*> m_destroyQueue;
    std::unordered_set<const GameObject*> m_destroyQueued;   // members of m_destroyQueue, for O(1) "already queued"
    std::vector<Component*>* m_flushBatch = nullptr;         // the batch FlushPending is walking (removals null its entries)
    std::string m_lastLoadError;
    std::string m_pendingLoad;
    bool        m_hasPendingLoad = false;
    std::function<void(bool)> m_pendingLoadDone;
    std::vector<GameObject*> m_dontDestroy;                       // marked by DontDestroyOnLoad
    std::vector<std::pair<std::uint64_t, float>> m_delayedDestroy;   // instance id, seconds left (in the order they were asked)
    std::unordered_map<std::uint64_t, std::size_t> m_delayedIndex;   // instance id -> its place in m_delayedDestroy: "already waiting?" is a lookup
    mutable std::unordered_map<std::string, GameObject*> m_guidIndex;   // FindByGuid: guid -> object, rebuilt when objects came or went
    mutable std::uint64_t m_guidIndexStructure = 0;
    mutable std::size_t   m_guidIndexCount = 0;
    std::string m_pendingText;
    std::function<void(Scene&)> m_pendingTextAfter;
    bool        m_hasPendingText = false;
    std::vector<std::pair<std::string, Vec3>> m_pendingMerges;   // deferred additive scene merges
    std::vector<std::vector<const Component*>*> m_removalWatches;   // live RemovalWatch lists
};

/// True when `go`'s scene lets scripts run (see Scene::runScripts).
inline bool ScriptsRun(const GameObject* go) {
    const Scene* s = go ? go->scene() : nullptr;
    return !s || s->runScripts;
}

} // namespace okay
