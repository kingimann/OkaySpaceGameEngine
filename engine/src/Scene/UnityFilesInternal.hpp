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
// without conflicts. The tables in UnityFiles.cpp (kConverters, kScriptConverters, and the steps of a whole-project
// import, kBeforeScenes and kAfterScenes) are grouped the same way.
//
// To convert one more kind of part: declare its converter under your banner here, define it in your file, and add
// one line to the table in UnityFiles.cpp, under your file's comment line there. A source file that is new also gets
// its line in engine/CMakeLists.txt, under the comment that names it there. What an area must remember for a whole
// import goes in a struct of its own in its own source file, reached through its slot in Ctx (State<T>). A test of
// an area is a file of its own, tests/test_unity_<area>.cpp: tests/CMakeLists.txt finds it by that name.

#include "okay/Scene/UnityFiles.hpp"

#include "okay/Math/Color.hpp"
#include "okay/Math/Quat.hpp"
#include "okay/Math/Vec2.hpp"
#include "okay/Math/Vec3.hpp"
#include "okay/Scene/GameObject.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <string_view>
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

/// How deep templates may be placed inside templates before the import gives up on one.
inline constexpr int kMaxTemplateDepth = 16;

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
/// a whole import in its own state slot (see the slots at the end, and State<T>), and the files it has made in
/// `written`: a new member anywhere else here is a line every area shares, so two areas that add one at the same
/// time have to be merged by hand.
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

    /// The scenes a whole-project import has converted and saved so far, in the order they were done (ImportProject
    /// only; empty in ImportText).
    struct SceneDone {
        std::string from;   ///< the Unity scene, relative to the Unity project ("Assets/Levels/One.unity")
        std::string to;     ///< our scene, relative to outDir ("Assets/Levels/One.okayscene")
    };
    std::vector<SceneDone> scenesDone;

    // What an area remembers for the length of one import (what it has read or made already): a struct of its own,
    // defined in its own source file and reached with State<T>(c.<area>State). One slot per source file, so two areas
    // never add a member at the same place. It lives as long as the Ctx: for ImportProject, across all the scenes. Do
    // not keep a pointer from Docs or FindDoc in it (c.files is emptied after every scene); keep a copy.
    std::shared_ptr<void> meshState;          // UnityFilesMesh.cpp
    std::shared_ptr<void> materialState;      // UnityFilesMaterial.cpp
    std::shared_ptr<void> textureState;       // UnityFilesTexture.cpp
    std::shared_ptr<void> lightState;         // UnityFilesLight.cpp
    std::shared_ptr<void> environmentState;   // UnityFilesEnvironment.cpp
    std::shared_ptr<void> physicsState;       // UnityFilesPhysics.cpp
    std::shared_ptr<void> audioState;         // UnityFilesAudio.cpp
    std::shared_ptr<void> textState;          // UnityFilesText.cpp
    std::shared_ptr<void> skinState;          // UnityFilesSkin.cpp
    std::shared_ptr<void> animState;          // UnityFilesAnim.cpp
    std::shared_ptr<void> scriptsState;       // UnityFilesScripts.cpp
    std::shared_ptr<void> templatesState;     // UnityFilesTemplates.cpp
    std::shared_ptr<void> worldState;         // UnityFilesWorld.cpp
    std::shared_ptr<void> projectState;       // UnityFilesProject.cpp
    std::shared_ptr<void> reportState;        // UnityFilesReport.cpp
};

/// The struct an area keeps in its slot of Ctx, made the first time it is asked for:
/// `MeshState& s = State<MeshState>(c.meshState);`. Always ask one slot for the same type.
template <class T>
T& State(std::shared_ptr<void>& slot) {
    if (!slot) slot = std::make_shared<T>();
    return *static_cast<T*>(slot.get());
}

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

/// Make the objects of one file (the documents of a scene or a template) with their parts, and parent them: `made`
/// gets its objects by file id and its top-level objects. c.scene must be set (ImportInto does it; a project step that
/// converts a file on its own sets and clears it itself). `depth` is 0 for the file that was asked for, and one more
/// for every template placed inside it. It makes this file the current one (c.file) for the time of the call and
/// runs its c.afterFile jobs; it does not run c.atEnd.
bool ImportDocs(Ctx& c, const std::vector<Document>& docs, int depth, Made& made);

/// A step of a whole-project import (ImportProject only: ImportText runs none). kBeforeScenes steps run before the
/// first scene is converted, kAfterScenes steps when every scene is saved and before the listed files are copied, each
/// table in its own order. A step may read any project file (c.index), write files (c.writeFile), list files to copy
/// (UseAsset) and add to the report. c.scene is null: a step that makes objects fills a Scene of its own. c.files is
/// emptied after every step.
using ProjectStep = void (*)(Ctx& c);

// Big files (meshes, pictures, clips) are read without building a Node tree: a megabyte line of hex digits or a
// million keys would be copied many times over on the way into one. SplitRaw finds the documents of a text, RawLines
// walks the lines of one, and the helpers below read values straight out of the text. Everything is a view into the
// text given to SplitRaw, which has to outlive it. (Small files go through ReadDocuments / Docs as before.)

/// One document of a Unity text file: `--- !u!<classId> &<fileId> [stripped]`, then `ClassName:`, then its lines.
struct RawDocument {
    int classId = 0;
    std::string_view fileId;       ///< as written: ids are 64-bit and may be negative
    bool stripped = false;
    std::string_view className;    ///< "Mesh" (empty when the document has no lines)
    std::size_t begin = 0;         ///< its lines, after the `ClassName:` line: text[begin, end)
    std::size_t end = 0;
};
/// The documents of `text`, in file order. Only the start of each line is looked at, so megabyte lines cost a search
/// for their end and nothing more. Empty when the text has no `--- ` line.
std::vector<RawDocument> SplitRaw(const std::string& text);

/// One line of a document.
struct RawLine {
    int indent = 0;           ///< the column its key (or its value, when it has no key) starts at, a `- ` skipped
    bool item = false;        ///< it starts a list item (`- key: value`, `- value`, or a bare `-`)
    std::string_view key;     ///< "m_VertexCount", "image data"; empty for an item with no key (`- 12`, `- {x: 1}`)
    std::string_view value;   ///< the text after `key: `, spaces trimmed; empty when the value is on the lines below
};
/// Walks the lines of one document (blank lines are skipped). The keys of one mapping all have the same indent, the
/// first of a list item included, so a reader follows the nesting by comparing indents.
struct RawLines {
    RawLines(const std::string& text, const RawDocument& d) : m_text(&text), m_pos(d.begin), m_end(d.end) {}
    RawLines(const std::string& text, std::size_t begin, std::size_t end) : m_text(&text), m_pos(begin), m_end(end) {}
    bool Next(RawLine& line);
    std::size_t Position() const { return m_pos; }   ///< where the next line starts (to come back to with the 2nd form)

private:
    const std::string* m_text;
    std::size_t m_pos, m_end;
};

/// A number: the whole of `v` (a plain decimal, or one with an exponent). False for anything else, `out` unchanged.
bool RawNumber(std::string_view v, double& out);
/// A whole number, sign allowed, the whole of `v`; `d` for anything else. Ids need all 64 bits, so no double is used.
std::int64_t RawInt(std::string_view v, std::int64_t d = 0);
/// The text of one entry of a one-line mapping: RawField("{x: 1, y: -2}", "y") is "-2", and a nested `{...}` comes
/// back whole. Empty when `flow` is not such a mapping or has no such entry.
std::string_view RawField(std::string_view flow, std::string_view name);
/// Hex digits to bytes: writes at most `room` bytes to `out` and returns how many. Stops at the first character
/// that is not a hex digit (Unity ends some of these lines with a stray letter) and at an odd last digit.
std::size_t RawHex(std::string_view hex, std::uint8_t* out, std::size_t room);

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
// UnityFilesTexture.cpp: the pictures a material names (picture files, and pictures stored in Unity .asset files).
// ---------------------------------------------------------------------------------------------------------------

/// The picture a texture reference `{fileID, guid}` names, as a relative path to store through OutPath. A picture
/// file of the project (.png, .jpg ...) is listed to be copied (UseAsset). Empty when the reference is empty or names
/// nothing we can use.
std::string TexturePath(Ctx& c, const Node& ref);
/// List a picture file of the project (a path relative to the Unity project) to be copied, as UseAsset does. Every
/// area that brings a picture file along calls this, not UseAsset, so that what belongs to a picture (its import
/// settings) is dealt with in one place.
void UsePictureFile(Ctx& c, const std::string& rel);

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
// UnityFilesScripts.cpp: script parts and their data, and the parts no converter takes.
// ---------------------------------------------------------------------------------------------------------------

/// A script part (a MonoBehaviour document) that no line of kScriptConverters takes: the game's own scripts, and
/// library scripts nothing converts yet. `scriptClass` is what ScriptClass gives (empty when unknown).
bool ConvertOtherScript(Ctx& c, GameObject& go, const Document& d, const std::string& scriptClass);
/// A part of a Unity class that no line of kConverters takes.
bool ConvertOtherPart(Ctx& c, GameObject& go, const Document& d);

// ---------------------------------------------------------------------------------------------------------------
// UnityFilesTemplates.cpp: templates (prefabs) placed in a file, and templates saved as files.
// ---------------------------------------------------------------------------------------------------------------

/// Expands one placed template (the PrefabInstance document `d` of the file being converted): makes the template's
/// objects with the changes this file made to them, adds its top objects to `made.roots`, and keeps what it made by
/// the template's own file ids in `instances[d.fileId]` (ImportDocs resolves the stand-ins and the parent from that).
/// A template whose source is a model file comes in through our model readers. `depth` is that of the placing file.
void ExpandInstance(Ctx& c, const Document& d, int depth, Made& made, std::unordered_map<std::string, Made>& instances);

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
