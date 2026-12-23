#pragma once
// Unity project import: reads a Unity project's text scene (.unity), template (.prefab) and material (.mat)
// files and builds the same objects in an OkayEngine Scene. Part of the Scene Files system (feature map 1.5).
//
// Written from the file format only: Unity saves these files as YAML 1.1 text ("UnityYAML"), one document per
// object, each headed `--- !u!<class id> &<file id>`, with references written as `{fileID: N, guid: G}` and the
// guid of every asset kept in the `.meta` file next to it. The YAML subset reader below follows the YAML 1.1
// spec (block and flow collections, plain and quoted scalars). No Unity code, editor or tool is used or copied.
// "Unity" is named only to say which files this reads.

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace okay {

class Scene;
class GameObject;

namespace unityfiles {

/// One YAML value: a scalar, a mapping (keys kept in file order) or a sequence.
struct Node {
    enum class Kind { Null, Scalar, Map, Seq };
    Kind kind = Kind::Null;
    std::string text;                                   ///< Scalar
    std::vector<std::pair<std::string, Node>> map;      ///< Map
    std::vector<Node> seq;                              ///< Seq

    /// Child of a mapping by key, or a shared Null node (never null, so lookups chain).
    const Node& operator[](const std::string& key) const;
    bool Has(const std::string& key) const;
    bool IsNull() const { return kind == Kind::Null; }
    double Num(double fallback = 0.0) const;            ///< Scalar as a number (fallback if not one)
    std::string Str() const { return kind == Kind::Scalar ? text : std::string(); }
};

/// Parse a YAML block or flow value (the body of one document). Tolerant: a line it cannot read is skipped.
Node ParseYaml(const std::string& text);

/// One document of a Unity text file: `--- !u!<classId> &<fileId> [stripped]` and its body
/// (a mapping with one key, the class name, e.g. `GameObject:`).
struct Document {
    int classId = 0;
    std::string fileId;            ///< kept as text: ids are 64-bit and may be negative
    bool stripped = false;         ///< a stand-in for an object that lives in a template
    std::string className;         ///< the body's one key ("Transform", "MeshRenderer", ...)
    Node body;                     ///< the value under className
};

/// Split a Unity text file into its documents. False (and `error`) if it is not one (no `%YAML`/`--- !u!` header).
bool ReadDocuments(const std::string& text, std::vector<Document>& out, std::string* error = nullptr);

/// The guid -> file map of a Unity project, read from its `.meta` files.
class ProjectIndex {
public:
    /// Scan `root` (the folder that holds `Assets/`) for `.meta` files. Returns how many were read.
    int Scan(const std::string& root);
    /// Add one mapping by hand (tests, or a caller that already knows it). `path` is relative to the root.
    void Add(const std::string& guid, const std::string& path) { m_paths[guid] = path; }
    /// The asset path relative to the root (`Assets/...`), or empty if the guid is unknown.
    std::string PathOf(const std::string& guid) const;
    const std::string& Root() const { return m_root; }
    /// Read a project file by its relative path. Tests may give files by hand with AddText.
    bool ReadText(const std::string& relPath, std::string& out) const;
    void AddText(const std::string& relPath, std::string text) { m_texts[relPath] = std::move(text); }
    std::size_t Size() const { return m_paths.size(); }

private:
    std::string m_root;
    std::map<std::string, std::string> m_paths;
    std::map<std::string, std::string> m_texts;
};

/// What an import made and what it could not convert, in plain words (one line per kind of thing).
struct Report {
    int objects = 0;               ///< objects made
    int components = 0;            ///< components converted
    int templates = 0;             ///< template (prefab) instances expanded
    std::vector<std::string> notes;            ///< things not converted, each once, with a count
    std::vector<std::string> assets;           ///< project files the scene uses (textures, models), relative paths
    void Note(const std::string& what);        ///< add or count one "not converted" line
    std::string Summary() const;
};

/// Build the objects of one Unity scene or template text into `scene` (added next to what is there).
/// `index` resolves guids to files (templates, materials, textures, scripts); null = built-in meshes only.
/// Positions and rotations are mirrored on Z (Unity's camera looks down +Z, ours down -Z), so the picture is the
/// same, not a mirror image. Returns the top-level objects made, in file order; empty with `error` on a bad file.
std::vector<GameObject*> ImportText(const std::string& text, Scene& scene, const ProjectIndex* index,
                                    Report* report = nullptr, std::string* error = nullptr);

/// Import a `.unity` or `.prefab` file. The project root is found upward from the file (the folder holding
/// `Assets/`) and scanned for `.meta` files. Objects are added to `scene`; a `.unity` file's fog and sky light replace its own.
std::vector<GameObject*> ImportFile(const std::string& path, Scene& scene, Report* report = nullptr,
                                    std::string* error = nullptr);

/// Convert a whole Unity project: every `.unity` scene under `Assets/` becomes an `.okayscene` at the same
/// relative path under `outDir`, and the textures, sounds and model files the scenes use are copied there too, so the
/// paths stay right. Meshes from model files (any format our own readers take) are stored in the scene itself; a model
/// placed as a template instance comes in as its tree of objects. Returns the number of scenes written; `report` gathers every scene's notes.
int ImportProject(const std::string& unityRoot, const std::string& outDir, Report* report = nullptr,
                  std::string* error = nullptr);

/// The scenes already in `outDir` that ImportProject would write over (relative paths), so a person can be asked first.
std::vector<std::string> ScenesReplacedBy(const std::string& unityRoot, const std::string& outDir);

}  // namespace unityfiles
}  // namespace okay
