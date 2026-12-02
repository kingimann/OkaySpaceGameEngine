#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include "okay/Math/Vec3.hpp"
#include "okay/Scene/GameObject.hpp"
#include "okay/Scene/SceneValidation.hpp"

namespace okay {

class Scene;
class GameObject;

struct ParseSession;

/// A scene document being loaded a few objects at a time. The file is read and
/// unpacked up front (Open*), then Step() creates up to N objects per call; when the
/// last one is made the parent links resolve and the job is Finished. Used by
/// Scene::BeginAsyncLoad; `Step` must be called with the scene the objects go into.
class SceneLoadJob {
public:
    ~SceneLoadJob();
    SceneLoadJob(const SceneLoadJob&) = delete;
    SceneLoadJob& operator=(const SceneLoadJob&) = delete;

    /// Read a scene file. `additive`: objects are added to the scene as a merge (the
    /// host's name / lighting stay, roots move by `offset`); otherwise the scene is
    /// cleared by the first Step and takes the file's settings. Null + `error` if the
    /// file cannot be read.
    /// `referencedFiles` (optional) gets the asset paths the document names (ExtractSceneRefs), so a streamed
    /// load can decode them before the objects are made. Touches no scene: safe on a job thread.
    static std::unique_ptr<SceneLoadJob> OpenFile(const std::string& path, bool additive,
                                                  const Vec3& offset = Vec3{0, 0, 0}, std::string* error = nullptr,
                                                  std::vector<std::string>* referencedFiles = nullptr);
    /// The folder the document was read from (where its relative mesh files are looked for too).
    const std::string& Folder() const { return m_dir; }
    /// A prefab with nested prefabs or a variant (PrefabTools::UsesPrefabStructure): Step cannot make it; the
    /// caller instantiates the file in one go and hands the result back with FinishWith.
    bool UsesPrefabStructure() const { return m_prefabStructure; }
    /// The objects were made another way (see UsesPrefabStructure): the job is Finished with these top-level objects.
    void FinishWith(std::vector<std::uint64_t> roots) { m_roots = std::move(roots); m_started = m_finished = true; }
    static std::unique_ptr<SceneLoadJob> OpenText(std::string text, bool additive,
                                                  const Vec3& offset = Vec3{0, 0, 0});

    /// Create up to `maxObjects` objects (0 = all that are left). False on a parse
    /// error (the job is then Finished and Failed).
    bool Step(Scene& scene, int maxObjects, std::string* error = nullptr);
    bool Started() const { return m_started; }
    bool Finished() const { return m_finished; }
    bool Failed() const { return m_failed; }
    bool Additive() const { return m_additive; }
    /// How much of the document has been read (0..1; 1 once finished OK).
    float Progress() const;
    /// Objects created so far.
    int  ObjectsCreated() const { return m_created; }
    /// Instance ids of the top-level objects made (known once Finished).
    const std::vector<std::uint64_t>& RootIds() const { return m_roots; }
    /// Instance ids of every object made so far.
    std::vector<std::uint64_t> AllIds() const;

private:
    SceneLoadJob() = default;
    std::unique_ptr<ParseSession> m_session;
    std::string m_dir;
    Vec3 m_offset;
    bool m_additive = false, m_started = false, m_finished = false, m_failed = false, m_prefabStructure = false;
    int  m_created = 0;
    std::size_t m_size = 1;
    std::vector<std::uint64_t> m_roots;
};

/// Saves and loads a Scene to a simple, human-readable text format. Covers the
/// built-in components (Transform, SpriteRenderer, Camera, MeshRenderer,
/// Rigidbody2D, box/circle colliders) and preserves the parent/child hierarchy.
/// Used by the editor's File menu and for prefab instantiation.
class SceneSerializer {
public:
    /// The `okayscene` version this build writes. A file with a larger version
    /// still loads (records this build doesn't know are skipped, with a warning);
    /// version 0 or a non-number is an error.
    static constexpr int kSceneFormatVersion = 3;

    // Every loader below is all-or-nothing: if the text is bad (no header, a bad
    // version or count, a record cut short, a duplicate object index) it returns
    // false / nullptr with `error` set and the scene exactly as it was. Records a
    // newer build wrote that this one doesn't know are skipped, not fatal; their
    // names go in `warnings` when given, else to stderr.

    /// Serialize an entire scene to a string.
    static std::string Serialize(const Scene& scene);
    /// Write a scene to a file. Returns false on I/O error, with `error` saying why. The old file is
    /// replaced only once the new one is complete and checked (it keeps one rolling "<path>.bak"), so a
    /// failed save (read-only file, missing folder, full disk) leaves the scene on disk as it was.
    static bool SaveToFile(const Scene& scene, const std::string& path, std::string* error = nullptr);
    /// Forget the decoded prefab text InstantiateFromFile keeps for recently read files. The engine's
    /// own writers call this; call it after changing a prefab file by other means.
    static void ClearPrefabCache();

    /// Rebuild `scene` (cleared first, but only once the text has parsed) from
    /// serialized text. Returns false on a parse error, with details in `error`.
    static bool Deserialize(Scene& scene, const std::string& text, std::string* error = nullptr,
                            std::vector<std::string>* warnings = nullptr);
    /// A file a running game names (a script's sound, prefab or scene part): `path` as written when it exists from the
    /// working folder (an exported game's folder), else the same path next to the last scene file loaded on this thread
    /// (a scene opened from another folder, as the editor does with the examples), else `path` unchanged.
    static std::string GameFile(const std::string& path);
    /// Load a scene from a file.
    static bool LoadFromFile(Scene& scene, const std::string& path, std::string* error = nullptr,
                             std::vector<std::string>* warnings = nullptr);

    /// Additively MERGE a serialized scene into `scene` — the host scene is NOT
    /// cleared and keeps its own name / gravity / lighting / fog. Every new root
    /// object is translated by `offset`, so scene "chunks" can be dropped side by
    /// side into one seamless world. `addedRoots` (optional) receives the new
    /// top-level objects. Returns false on a parse error.
    static bool MergeFromText(Scene& scene, const std::string& text, const Vec3& offset = Vec3{0, 0, 0},
                              std::vector<GameObject*>* addedRoots = nullptr, std::string* error = nullptr,
                              std::vector<std::string>* warnings = nullptr);
    /// Merge a scene FILE into `scene` (see MergeFromText).
    static bool MergeFromFile(Scene& scene, const std::string& path, const Vec3& offset = Vec3{0, 0, 0},
                              std::vector<GameObject*>* addedRoots = nullptr, std::string* error = nullptr,
                              std::vector<std::string>* warnings = nullptr);

    /// Serialize a single GameObject and its descendants (a prefab).
    static std::string SerializeObject(const GameObject& root);
    /// Clone `prefab` (and its descendants) into `scene`; returns the new root,
    /// or nullptr (nothing added) if the clone's text fails to parse.
    static GameObject* Instantiate(Scene& scene, const GameObject& prefab);

    /// Save a GameObject (and descendants) to a .okayprefab file.
    static bool SaveObjectToFile(const GameObject& root, const std::string& path);
    /// Instantiate a prefab file into `scene`; returns the new root (or nullptr).
    static GameObject* InstantiateFromFile(Scene& scene, const std::string& path,
                                           std::string* error = nullptr,
                                           std::vector<std::string>* warnings = nullptr);
    /// Instantiate an object from serialized text (e.g. an editor clipboard).
    static GameObject* InstantiateFromText(Scene& scene, const std::string& text,
                                           std::string* error = nullptr,
                                           std::vector<std::string>* warnings = nullptr);

    /// Prefab overrides (data only; see docs/engine/prefabs.md). Compare the instance with
    /// its source prefab file and store every record that differs in
    /// `instanceRoot.prefabOverrides`. Call it while the prefab file still matches
    /// what the instance was made from (a later prefab edit would otherwise read as
    /// an override). False, with `error`, if it is not an instance or the file is bad.
    static bool CapturePrefabOverrides(GameObject& instanceRoot, std::string* error = nullptr);
    /// Instantiate a prefab file with `overrides` swapped in over its records.
    static GameObject* InstantiatePrefab(Scene& scene, const std::string& path,
                                         const std::vector<GameObject::PrefabOverride>& overrides,
                                         std::string* error = nullptr, std::vector<std::string>* warnings = nullptr);
    /// Rebuild an instance from its (possibly edited) prefab file, keeping its
    /// overrides, name, parent, sibling position and persistent ids. Returns the new
    /// root and queues the old one for destruction; nullptr leaves the instance as it was.
    static GameObject* ReapplyPrefab(Scene& scene, GameObject& instanceRoot, std::string* error = nullptr,
                                     std::vector<std::string>* warnings = nullptr);

    /// Collect the unique external asset paths a scene references (sprite
    /// textures, audio WAVs, sprite-animator frames). Used by Build Game to copy
    /// the files a shipped game needs alongside the executable.
    static std::vector<std::string> CollectAssetPaths(const Scene& scene);

    /// Check scene text without touching any live scene: component records this build
    /// does not know, unknown top-level records, referenced asset files that do not
    /// exist (looked up as written, then under `assetRoot`), `parent` links to objects
    /// that are not in the file, and duplicate `guid` records. A file that cannot be
    /// loaded at all reports a LoadError issue.
    static SceneValidationReport Validate(const std::string& text, const std::string& assetRoot = "");
    static SceneValidationReport ValidateFile(const std::string& path, const std::string& assetRoot = "");
};

} // namespace okay
