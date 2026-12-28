#pragma once
// Private to the Unity project importer (engine/src/Scene/UnityFiles*.cpp). Not a public header: callers use
// okay/Scene/UnityFiles.hpp. Our own code, written from the observable layout of Unity's text files (see the head of
// UnityFiles.cpp). No Unity code or tool was used.
//
// The importer is a core (UnityFiles.cpp: the reader of Unity's text files, the project index, the report, and the
// loop that makes the objects of a file and hands each of their parts to a converter) plus one source file per area
// (meshes, materials, lights ...). This header is what those files share.
//
// It is laid out in SECTIONS, one per source file, each under a banner. Add your lines under the banner of the file
// you work in and nowhere else, and keep the blank line that ends each section: then work on different areas merges
// without conflicts. The two tables in UnityFiles.cpp (kConverters, kScriptConverters) are grouped the same way.
//
// To convert one more kind of part: declare its converter under your banner here, define it in your file, and add
// one line to the table in UnityFiles.cpp, under your file's comment line there. A source file that is new also gets
// its line in engine/CMakeLists.txt, under the comment that names it there.

#include "okay/Scene/UnityFiles.hpp"

#include "okay/Math/Color.hpp"
#include "okay/Math/Quat.hpp"
#include "okay/Math/Vec2.hpp"
#include "okay/Math/Vec3.hpp"
#include "okay/Scene/GameObject.hpp"

#include <functional>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

// A section below that needs one more header adds its #include on a line of its own under its file's name here (the
// order of the sections), not in the lists above: then two areas never add at the same place.
// UnityFilesMesh.cpp
// UnityFilesMaterial.cpp
// UnityFilesTexture.cpp
// UnityFilesLight.cpp
// UnityFilesEnvironment.cpp
// UnityFilesPhysics.cpp
// UnityFilesAudio.cpp
// UnityFilesText.cpp
// UnityFilesSkin.cpp
// UnityFilesAnim.cpp
// UnityFilesScripts.cpp
// UnityFilesTemplates.cpp
// UnityFilesWorld.cpp
// UnityFilesProject.cpp
// UnityFilesReport.cpp

namespace okay::unityfiles::detail {

// ---------------------------------------------------------------------------------------------------------------
// UnityFiles.cpp: the core. Reading values out of a document, the state of one import (Ctx), the file being
// converted (FileScope), the other files of the project, and the converter types.
// ---------------------------------------------------------------------------------------------------------------

// The guids Unity writes for what it has built in.
inline constexpr const char* kBuiltinMeshGuid = "0000000000000000e000000000000000";    // its own shapes (Cube ...)
inline constexpr const char* kBuiltinExtraGuid = "0000000000000000f000000000000000";   // default material, etc.

/// The file id of a reference `{fileID: N, guid: G, type: T}`, as text (ids are 64-bit and may be negative).
std::string Id(const Node& ref);
/// An id that points at nothing: empty or 0.
bool IsZero(const std::string& id);

// Unity is left-handed (its camera looks down +Z); ours is right-handed (camera down -Z). Mirroring Z keeps
// what is on screen the same: position z negates, and a rotation (x, y, z, w) becomes (-x, -y, z, w).
Vec3 Pos(const Node& v);                    ///< a position `{x, y, z}`, mirrored
Vec3 Size(const Node& v, float d = 1.0f);   ///< a size `{x, y, z}` as written (`d` where a number is missing)
Quat Rot(const Node& v);                    ///< a rotation `{x, y, z, w}`, mirrored
Color Col(const Node& v);                   ///< a colour `{r, g, b, a}` (1 where a number is missing)
bool On(const Node& v, bool d = true);      ///< a 0/1 switch (`d` when the file does not say)

/// One entry of a material property list (m_Colors, m_Floats, m_TexEnvs): a sequence of one-key mappings.
const Node& Prop(const Node& list, const char* name);

/// A component made from `b`, switched off when it was off in Unity (a kind with no switch, such as a body, is on).
template <class T>
T* AddFrom(GameObject& go, const Node& b) {
    T* made = go.AddComponent<T>();
    made->enabled = On(b["m_Enabled"]);
    return made;
}

/// What the import keeps of a Unity material file (UnityFilesMaterial.cpp reads it; LoadMaterial gives it out). Not
/// the engine's own okay::Material. It is defined here because Ctx keeps the materials it has read.
struct Material {
    bool known = false;
    Color color = Color::White;
    std::string texture, normalMap;   // project files, relative to the Unity project (store them through OutPath)
    Color emissive = Color::Black;
    float metallic = 0.0f;
    float roughness = -1.0f;   // -1 = the file does not say
    Vec2 tiling{1.0f, 1.0f};
    // A material is read once for a whole import, so the report lines its reading gave are kept with it and said
    // again in every later scene that uses it (once per scene, as when each scene read the file for itself).
    std::vector<std::string> notes;
    int saidInScene = 0;       // the Ctx::sceneNumber whose report has `notes` already
};

/// What one file made: its objects by file id (GameObjects and their Transforms both point at the object).
struct Made {
    std::unordered_map<std::string, GameObject*> byId;
    std::vector<GameObject*> roots;
};

/// The file being converted right now: one scene or template text.
struct FileScope {
    const std::vector<Document>* docs = nullptr;             ///< every document of the file, in file order
    std::unordered_map<std::string, const Document*> byId;   ///< the same, by file id
    Made* made = nullptr;                                    ///< the objects made for it so far
    int depth = 0;   ///< 0 = the scene or template that was asked for; 1 and up = a template placed inside it
};

/// One import: what the converters share. ImportText makes one for its text. ImportProject makes ONE for all the
/// scenes of a project, so what was read or made for one scene is there for the next. An area keeps what it needs for
/// a whole import in `files` and `written` where it can: a new member here is a line every area shares, so two areas
/// that add one at the same time have to be merged by hand.
struct Ctx {
    Ctx(const ProjectIndex* projectIndex, Report& importReport) : index(projectIndex), report(importReport) {}
    Ctx(const Ctx&) = delete;   // the jobs below keep a reference to their Ctx
    Ctx& operator=(const Ctx&) = delete;

    Scene* scene = nullptr;      ///< the scene being filled: ImportInto sets it for the time of its call; null outside one
    const ProjectIndex* index;   ///< guid -> project file; null when there is no project (built-in shapes only)
    Report& report;              ///< what was made, and what could not be converted
    int sceneNumber = 0;         ///< counts the texts converted with this Ctx (ImportInto): 1 while the first is converted
    std::unordered_map<std::string, Material> materials;   ///< the material files read so far, by guid (LoadMaterial)
    std::set<std::string> assets;                          ///< the project files listed in report.assets so far (UseAsset)

    /// The file whose documents are being converted now. ImportDocs sets it, and puts the outer file back when a
    /// template placed inside it has been converted. Null outside ImportDocs (so also inside an atEnd job).
    FileScope* file = nullptr;
    /// Jobs for the end of the CURRENT file: they run when its objects are all made and parented (the end of that
    /// file's ImportDocs, in the order they were added, c.file still set), for what needs the finished hierarchy,
    /// such as a skinned mesh looking up its bones. A template's jobs run before the scene that placed it applies its
    /// changes to the template.
    std::vector<std::function<void()>> afterFile;
    /// Jobs for the very end of one scene's import (ImportInto, in the order they were added): template instances
    /// have had their changes applied by then. Lights are made this way. The documents are gone when they run:
    /// keep a copy of what the job needs (a Node copies), not a pointer into a file.
    std::vector<std::function<void()>> atEnd;

    /// The project files already read and split into documents, by guid (Docs). ImportProject empties it after
    /// every scene, so a pointer from Docs or FindDoc is good until the scene being converted is finished.
    std::unordered_map<std::string, std::shared_ptr<const std::vector<Document>>> files;

    std::string outDir;   ///< the folder the import writes into; empty when there is none (ImportText)
    /// Writes a file the import makes itself (a picture decoded from a Unity texture asset, a mesh file, a clip ...)
    /// as `relPath` under outDir, making its folders. False when it could not, or when `relPath` would leave outDir.
    /// Empty (not callable) when there is nowhere to write: check it before making anything.
    std::function<bool(const std::string& relPath, const std::string& bytes)> writeFile;
    /// The files already made through writeFile: a key the maker chooses (for example guid + ":" + fileID) -> the
    /// relative path written, so a second scene does not make the same file again.
    std::unordered_map<std::string, std::string> written;
};

/// List a project file the import uses (a path relative to the Unity project), so ImportProject copies it. Each file
/// is listed once per import, however often it is used.
void UseAsset(Ctx& c, const std::string& rel);

/// The path to store in a part for a project file (`relPath` is relative to the Unity project, as the index gives
/// it): the full path of its copy under c.outDir (forward slashes), or `relPath` unchanged when the import writes
/// nowhere. The editor keeps full paths in its scenes: a short one only opens when the program starts in the
/// project's folder. Store every path through it, and give UseAsset the short path.
std::string OutPath(const Ctx& c, const std::string& relPath);

/// What c.writeFile does in ImportProject: writes `bytes` as `relPath` under `outDir`, making its folders. False when
/// it could not, or when `relPath` is not a plain relative name that stays inside `outDir` (okay/Core/PathSafety.hpp:
/// no "..", no absolute path, nothing Windows cannot store). Converters call c.writeFile, not this.
bool WriteUnder(const std::string& outDir, const std::string& relPath, const std::string& bytes);

/// The documents of a project file by its guid, read and split once and kept in c.files. Null when the guid is
/// unknown or the file is not a readable Unity text file (that answer is kept too: the file is not tried again).
const std::vector<Document>* Docs(Ctx& c, const std::string& guid);
/// One document of a project file (see Docs), by its file id. Null when the file or the document is missing.
const Document* FindDoc(Ctx& c, const std::string& guid, const std::string& fileId);

/// Another part on the same object as `part`, by its Unity class name ("Animator", "MeshFilter" ...): the first one
/// in the object's own order. Looked up in the file being converted (c.file); null when there is none.
const Document* Sibling(const Ctx& c, const Document& part, const char* className);
/// The same for a script part (a MonoBehaviour document) of the script class `scriptClass` (see ScriptClass).
const Document* SiblingScript(const Ctx& c, const Document& part, const std::string& scriptClass);

/// The class a script part (the body of a MonoBehaviour document) belongs to. Unity 6 writes it in the part itself,
/// `m_EditorClassIdentifier: <assembly>::<full class name>`: the text after `::` is returned, namespace included
/// ("UnityEngine.Rendering.Volume", or plain "StudioLamp" for a class in no namespace). Older files leave that
/// field empty: then it is the name of the C# file `m_Script` points at, without ".cs" (Assets/Foo/Bar.cs -> "Bar",
/// so no namespace), when the project index knows that file. Empty when neither is known.
std::string ScriptClass(const Ctx& c, const Node& monoBehaviourBody);

/// Converts one part (the document `d`, of the Unity class its table line names) onto `go`. Returns true when it
/// made or changed a part of ours: the core then counts it in report.components. One that only leaves a line in the
/// report returns false.
using Converter = bool (*)(Ctx& c, GameObject& go, const Document& d);
/// The same for a script part (a MonoBehaviour document) whose script class is the one its table line names.
using ScriptConverter = bool (*)(Ctx& c, GameObject& go, const Document& d, const std::string& scriptClass);

/// Convert one scene or template text into `scene` with an import that is already going: sets c.scene for the call,
/// makes the objects and their parts, then runs and empties c.atEnd. Returns the top-level objects made, in file
/// order; empty with `error` when the text is not a Unity text file.
std::vector<GameObject*> ImportInto(Ctx& c, Scene& scene, const std::string& text, std::string* error);

// ---------------------------------------------------------------------------------------------------------------
// UnityFilesMesh.cpp: the MeshFilter part (Unity's built-in shapes, meshes taken from model files).
// ---------------------------------------------------------------------------------------------------------------

/// True for the extension (lower case, with its dot) of a model file our own readers take.
bool IsModelFile(const std::string& ext);
bool ConvertMeshFilter(Ctx& c, GameObject& go, const Document& d);

// ---------------------------------------------------------------------------------------------------------------
// UnityFilesMaterial.cpp: material files and the MeshRenderer part.
// ---------------------------------------------------------------------------------------------------------------

/// The material a reference `{fileID, guid}` names, read once per import (an unknown one has `known` false).
const Material& LoadMaterial(Ctx& c, const Node& ref);
bool ConvertMeshRenderer(Ctx& c, GameObject& go, const Document& d);

// ---------------------------------------------------------------------------------------------------------------
// UnityFilesTexture.cpp: pictures stored in Unity .asset files.
// ---------------------------------------------------------------------------------------------------------------

// ---------------------------------------------------------------------------------------------------------------
// UnityFilesLight.cpp: the Light part.
// ---------------------------------------------------------------------------------------------------------------

bool ConvertLight(Ctx& c, GameObject& go, const Document& d);

// ---------------------------------------------------------------------------------------------------------------
// UnityFilesEnvironment.cpp: the Camera part and the scene's own settings (fog, light from the sky).
// ---------------------------------------------------------------------------------------------------------------

bool ConvertCamera(Ctx& c, GameObject& go, const Document& d);
/// The scene's own fog and light from the sky: the body of the RenderSettings document, which belongs to no object.
void ConvertSceneSettings(Ctx& c, const Node& renderSettings);

// ---------------------------------------------------------------------------------------------------------------
// UnityFilesPhysics.cpp: bodies and colliders.
// ---------------------------------------------------------------------------------------------------------------

bool ConvertRigidbody(Ctx& c, GameObject& go, const Document& d);
bool ConvertBoxCollider(Ctx& c, GameObject& go, const Document& d);
bool ConvertSphereCollider(Ctx& c, GameObject& go, const Document& d);
bool ConvertCapsuleCollider(Ctx& c, GameObject& go, const Document& d);
bool ConvertCharacterController(Ctx& c, GameObject& go, const Document& d);
bool ConvertMeshCollider(Ctx& c, GameObject& go, const Document& d);

// ---------------------------------------------------------------------------------------------------------------
// UnityFilesAudio.cpp: the AudioSource part.
// ---------------------------------------------------------------------------------------------------------------

bool ConvertAudioSource(Ctx& c, GameObject& go, const Document& d);

// ---------------------------------------------------------------------------------------------------------------
// UnityFilesText.cpp: 3D text.
// ---------------------------------------------------------------------------------------------------------------

// ---------------------------------------------------------------------------------------------------------------
// UnityFilesSkin.cpp: skinned meshes.
// ---------------------------------------------------------------------------------------------------------------

// ---------------------------------------------------------------------------------------------------------------
// UnityFilesAnim.cpp: animation clips and controllers.
// ---------------------------------------------------------------------------------------------------------------

// ---------------------------------------------------------------------------------------------------------------
// UnityFilesScripts.cpp: script parts and their data.
// ---------------------------------------------------------------------------------------------------------------

// ---------------------------------------------------------------------------------------------------------------
// UnityFilesTemplates.cpp: templates saved as files.
// ---------------------------------------------------------------------------------------------------------------

// ---------------------------------------------------------------------------------------------------------------
// UnityFilesWorld.cpp: streamed world cells.
// ---------------------------------------------------------------------------------------------------------------

// ---------------------------------------------------------------------------------------------------------------
// UnityFilesProject.cpp: project settings.
// ---------------------------------------------------------------------------------------------------------------

// ---------------------------------------------------------------------------------------------------------------
// UnityFilesReport.cpp: the import report.
// ---------------------------------------------------------------------------------------------------------------

}  // namespace okay::unityfiles::detail
