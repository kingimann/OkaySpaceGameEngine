#include "okay/Modeling/MeshAsset.hpp"
#include "okay/Modeling/PolyMesh.hpp"
#include "okay/Core/AssetManager.hpp"

#include <cstring>
#include <fstream>

namespace okay::modeling {

namespace {
bool Exists(const std::string& p) { std::ifstream f(p, std::ios::binary); return f.good(); }

bool LoadOne(const std::string& path, Mesh& out, std::string* texture, std::string* error) {
    if (IsOkayMeshPath(path)) {
        PolyMesh pm;
        if (!PolyMesh::Load(path, pm, error)) return false;
        out = pm.ToMesh();
        if (out.vertices.empty()) { if (error) *error = path + " has no faces"; return false; }
        return true;
    }
    bool ok = false;
    Mesh m = Mesh::LoadOBJ(path, &ok, texture);
    if (!ok || m.vertices.empty()) { if (error) *error = "couldn't read " + path; return false; }
    out = std::move(m);
    return true;
}
} // namespace

std::string ResolveMeshAssetPath(const std::string& path, const std::string& fallbackDir) {
    if (path.empty()) return std::string();
    if (Exists(path)) return path;
    if (!fallbackDir.empty()) {
        const std::size_t slash = path.find_last_of("/\\");
        const std::string name = slash == std::string::npos ? path : path.substr(slash + 1);
        std::string dir = fallbackDir;
        if (dir.back() != '/' && dir.back() != '\\') dir += '/';
        if (Exists(dir + name)) return dir + name;
        if (Exists(dir + path)) return dir + path;
    }
    return std::string();
}

bool DecodeMeshFile(const std::string& file, MeshFile& out, std::string* error) {
    out.texture.clear();
    return LoadOne(file, out.mesh, &out.texture, error);
}

bool LoadMeshAsset(const std::string& path, Mesh& out, std::string* texture, std::string* error, const std::string& fallbackDir) {
    if (path.empty()) { if (error) *error = "no mesh file"; return false; }
    const std::string file = ResolveMeshAssetPath(path, fallbackDir);
    if (file.empty()) { if (error) *error = "can't find " + path; return false; }
    // Streamed already (decoded on a job thread, file unchanged since): copy it, no second read.
    if (AssetHandle<MeshFile> h = AssetManager::Instance().FindFresh<MeshFile>(file)) {
        out = h->mesh;
        if (texture) *texture = h->texture;
        return true;
    }
    return LoadOne(file, out, texture, error);
}

namespace {
// What a mesh is saved as: hidden faces are part of the model, so the file gets them too. False for an empty mesh.
bool AsSavedPolygons(const Mesh& mesh, PolyMesh& out, std::string* error) {
    Mesh whole = mesh;
    if (whole.HasHidden()) whole.RevealHidden();
    if (whole.vertices.empty() || whole.triangles.empty()) { if (error) *error = "the mesh is empty"; return false; }
    out = PolyMesh::FromMesh(whole);
    return true;
}
}

bool MeshAssetText(const Mesh& mesh, std::string& out, std::string* error) {
    PolyMesh pm;
    if (!AsSavedPolygons(mesh, pm, error)) return false;
    out = pm.Serialize();
    return true;
}

bool SaveMeshAsset(const std::string& path, const Mesh& mesh, std::string* error) {
    PolyMesh pm;
    return AsSavedPolygons(mesh, pm, error) && pm.Save(path, error);
}

std::uint64_t GeometryHash(const Mesh& mesh) {
    // FNV-1a over the raw numbers. Exact: any edit at all changes it.
    std::uint64_t h = 1469598103934665603ull;
    auto mix = [&](const void* data, std::size_t n) {
        const unsigned char* p = static_cast<const unsigned char*>(data);
        for (std::size_t i = 0; i < n; ++i) { h ^= p[i]; h *= 1099511628211ull; }
    };
    const std::size_t counts[4] = {mesh.vertices.size(), mesh.triangles.size(), mesh.uvs.size(), mesh.triColors.size()};
    mix(counts, sizeof(counts));
    if (!mesh.vertices.empty()) mix(mesh.vertices.data(), mesh.vertices.size() * sizeof(Vec3));
    if (!mesh.triangles.empty()) mix(mesh.triangles.data(), mesh.triangles.size() * sizeof(int));
    if (!mesh.uvs.empty()) mix(mesh.uvs.data(), mesh.uvs.size() * sizeof(Vec2));
    if (!mesh.triColors.empty()) mix(mesh.triColors.data(), mesh.triColors.size() * sizeof(Color));
    // Material slots only when there are some, so meshes without slots keep the hash they had.
    for (const EdgeCrease& c : mesh.bevelWeights) { const int ab[2] = {c.a, c.b}; mix(ab, sizeof ab); mix(&c.w, sizeof c.w); }
    for (const EdgeCrease& c : mesh.creases) { const int ab[2] = {c.a, c.b}; mix(ab, sizeof ab); mix(&c.w, sizeof c.w); }
    if (!mesh.vertexColors.empty()) mix(mesh.vertexColors.data(), mesh.vertexColors.size() * sizeof(Color));
    if (!mesh.triSlot.empty()) mix(mesh.triSlot.data(), mesh.triSlot.size() * sizeof(int));
    if (!mesh.slotColors.empty()) mix(mesh.slotColors.data(), mesh.slotColors.size() * sizeof(Color));
    // Parts only when there are some, for the same reason.
    if (!mesh.triPart.empty()) mix(mesh.triPart.data(), mesh.triPart.size() * sizeof(int));
    for (const std::string& n : mesh.partNames) mix(n.data(), n.size() + 1);
    // Polygon grouping, per-corner UVs, UV seams and hidden faces are part of the model too: an edit that
    // only changes one of them must still count as an edit (it is what makes leaving edit mode keep an undo step).
    if (!mesh.polyFace.empty()) mix(mesh.polyFace.data(), mesh.polyFace.size() * sizeof(int));
    if (!mesh.cornerUVs.empty()) mix(mesh.cornerUVs.data(), mesh.cornerUVs.size() * sizeof(Vec2));
    for (const auto& sm : mesh.seams) { const int ab[2] = {sm.first, sm.second}; mix(ab, sizeof ab); }
    if (!mesh.hiddenPos.empty()) mix(mesh.hiddenPos.data(), mesh.hiddenPos.size() * sizeof(Vec3));
    if (!mesh.hiddenUV.empty()) mix(mesh.hiddenUV.data(), mesh.hiddenUV.size() * sizeof(Vec2));
    if (!mesh.hiddenSlot.empty()) mix(mesh.hiddenSlot.data(), mesh.hiddenSlot.size() * sizeof(int));
    if (!mesh.hiddenPoly.empty()) mix(mesh.hiddenPoly.data(), mesh.hiddenPoly.size() * sizeof(int));
    return h == 0 ? 1 : h;   // 0 means "not known" to callers
}

} // namespace okay::modeling
