// Unity project import, meshes: the MeshFilter part, which says what shape an object shows. Unity's built-in shapes
// come in as our own, and a mesh that lives in a model file is read by our own model readers.
//
// Written from: the observable layout of Unity's text files (a MeshFilter's `m_Mesh: {fileID, guid}` reference, the
// guid Unity writes for its built-in shapes). The built-in mesh ids (10202 Cube ...) and the sizes of those shapes
// are facts about the files, checked by the tests. No Unity code or tool was used.

#include "UnityFilesInternal.hpp"

#include "okay/Components/MeshRenderer.hpp"
#include "okay/Core/StringUtil.hpp"
#include "okay/Render/Mesh.hpp"
#include "okay/Render/ModelImport.hpp"

#include <filesystem>

namespace fs = std::filesystem;

namespace okay::unityfiles::detail {

namespace {

// The built-in shapes by their file id, sized as Unity's are (a 1 unit cube, a 10 x 10 plane, ...).
bool BuiltinMesh(const std::string& fileId, Mesh& out) {
    if (fileId == "10202") out = Mesh::Cube(1.0f);
    else if (fileId == "10206") out = Mesh::Cylinder(0.5f, 2.0f, 24);
    else if (fileId == "10207") out = Mesh::Sphere(0.5f, 12, 24);
    else if (fileId == "10208") out = Mesh::Capsule(0.5f, 2.0f, 16, 8);
    else if (fileId == "10209") out = Mesh::Plane(10.0f);
    else if (fileId == "10210") out = Mesh::Quad(1.0f);
    else return false;
    return true;
}

// Unity turns a model file into its own (left-handed) space by mirroring X when it imports it; our model readers keep
// the file's right-handed space. Followed by our Z mirror of Unity's space, the two add up to a half turn about Y:
// (x, y, z) -> (-x, y, -z). A turn keeps the winding, so only positions and normals change.
void MirrorModelMesh(Mesh& m) {
    for (Vec3& v : m.vertices) { v.x = -v.x; v.z = -v.z; }
    for (Vec3& n : m.normals) { n.x = -n.x; n.z = -n.z; }
}

void SetMesh(Ctx& c, GameObject& go, const Node& ref) {
    auto* mr = go.GetOrAddComponent<MeshRenderer>();
    const std::string guid = ref["guid"].Str();
    if (guid == kBuiltinMeshGuid) {
        if (!BuiltinMesh(Id(ref), mr->mesh)) { mr->mesh = Mesh::Cube(1.0f); c.report.Note("a built-in mesh we do not have (shown as a cube)"); }
        return;
    }
    const std::string path = (c.index && !guid.empty()) ? c.index->PathOf(guid) : std::string();
    const std::string ext = str::LowerAscii(fs::path(path).extension().string());
    const std::string full = c.index ? (fs::path(c.index->Root()) / path).string() : path;
    if (!path.empty() && IsModelFile(ext)) {
        // Any other model format our own readers take (FBX, glTF, ...): the file's mesh, merged. The scene keeps the
        // geometry itself (meshgeo), so it loads without the model file. Unity names one part of the file by an id we
        // cannot map to a part, so a file with several meshes comes in whole: that is reported.
        bool ok = false;
        Mesh m = ImportModel(full, &ok);
        if (ok && !m.vertices.empty()) {
            m.name.clear();
            mr->mesh = std::move(m);
            MirrorModelMesh(mr->mesh);
            c.report.Note("meshes taken from a model file (the whole file's mesh is used; check models with several parts)");
            return;
        }
    }
    // Nothing we can read: no mesh is drawn (never a stand-in shape), and the report says which file.
    mr->mesh = Mesh{};
    c.report.Note(path.empty() ? std::string("a mesh whose file was not found (nothing is drawn)")
                               : "a mesh in a file we cannot read: " + path + " (nothing is drawn)");
}

}  // namespace

bool IsModelFile(const std::string& ext) {
    if (ext.empty()) return false;
    const std::string list = " " + ImportableExtensions() + " ";
    return list.find(" " + ext + " ") != std::string::npos;
}

bool ConvertMeshFilter(Ctx& c, GameObject& go, const Document& d) {
    SetMesh(c, go, d.body["m_Mesh"]);
    return true;
}

}  // namespace okay::unityfiles::detail
