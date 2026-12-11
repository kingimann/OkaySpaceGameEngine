#pragma once
// A polygon mesh for modeling: faces are quads and n-gons (ordered vertex
// loops), with a UV per face corner, an optional colour and a material slot
// per face. It is the authoring form of a model; okay::Mesh (triangles) stays
// what the renderer, physics and exporters use, and the two convert both ways:
//
//   PolyMesh::FromMesh(mesh)  welds shared corners and rebuilds the polygons:
//                             exactly from mesh.polyFace when it is set, else
//                             by recovering quads from pairs of coplanar
//                             triangles (a triangulated cube comes back as 6 quads)
//   poly.ToMesh()             triangulates each face (ear clipping, so concave
//                             faces work), splits vertices only where a corner's
//                             UV differs, and fills mesh.polyFace
//
// Saved as a .okaymesh text file (see Serialize) so a model can be reused
// across objects and scenes.
#include "okay/Math/Vec2.hpp"
#include "okay/Math/Vec3.hpp"
#include "okay/Render/Color.hpp"
#include "okay/Render/Mesh.hpp"
#include <string>
#include <vector>

namespace okay::modeling {

struct PolyFace {
    std::vector<int>  verts;   ///< corner vertex indices, counter-clockwise seen from outside
    std::vector<Vec2> uvs;     ///< one per corner, or empty for none
    int   material = 0;        ///< material slot
    int   part = -1;           ///< part id (PolyMesh::partNames; Mesh::triPart), -1 = in no part
    bool  hasColor = false;
    Color color{1, 1, 1, 1};
    int Size() const { return (int)verts.size(); }
};

struct PolyFromMeshOptions {
    bool  weld = true;          ///< merge vertices at the same position
    bool  mergeQuads = true;    ///< recover quads from coplanar triangle pairs
    float planarDegrees = 1.0f; ///< how far from flat a pair may be and still merge
};

class PolyMesh {
public:
    std::vector<Vec3>     verts;
    std::vector<PolyFace> faces;
    /// Colour of each material slot (PolyFace::material indexes it). Empty = no slot table.
    /// Saved in the .okaymesh as "slot N r g b a" lines; older files simply have none.
    std::vector<Color> slotColors;
    /// The name of each part id (PolyFace::part indexes it; Mesh::partNames). Saved as "part N name" lines and a
    /// " part N" field on each face line; older files have none.
    std::vector<std::string> partNames;
    /// Colour per vertex (parallel to `verts`; may be shorter: missing ones are white). Saved as "vcolor i r g b a" lines.
    std::vector<Color> vertColors;
    /// UV seams: edges (a < b) the unwrapper cuts the surface open along.
    std::vector<std::pair<int, int>> seams;
    /// Subdivision creases (see EdgeCrease): saved as "crease a b w" lines.
    std::vector<EdgeCrease> creases;
    /// Bevel weights (see Mesh::bevelWeights): saved as "bevelw a b w" lines.
    std::vector<EdgeCrease> bevelWeights;
    float BevelWeightOf(int a, int b) const;
    void SetBevelWeight(int a, int b, float w);
    float CreaseOf(int a, int b) const;
    /// Set the sharpness of an edge (0 or less clears it).
    void SetCrease(int a, int b, float w);
    bool IsSeam(int a, int b) const;
    /// Mark (on) or clear an edge as a seam.
    void SetSeam(int a, int b, bool on);

    /// An edge between two vertices and the faces on either side.
    struct Edge {
        int a = -1, b = -1;        ///< a < b
        int faceCount = 0;         ///< 1 = boundary, 2 = interior, more = non-manifold
        int f0 = -1, f1 = -1;      ///< the first two faces using it
    };
    std::vector<Edge> Edges() const;

    /// Soundness check. Closed = no boundary and no non-manifold edges.
    struct Report {
        int boundaryEdges = 0, nonManifoldEdges = 0, degenerateFaces = 0, badIndices = 0, unusedVerts = 0;
        bool Closed() const { return boundaryEdges == 0 && nonManifoldEdges == 0; }
        bool Valid() const { return degenerateFaces == 0 && badIndices == 0; }
    };
    /// `edges`, if given, receives the edges it walked (empty when a face names a missing vertex), so a caller
    /// that also wants to know where the open edges are does not walk them a second time.
    Report Check(std::vector<Edge>* edges = nullptr) const;
    /// V - E + F (2 for anything shaped like a sphere, 0 for a torus).
    int EulerCharacteristic() const;
    int CountFaces(int corners) const;   ///< faces with exactly this many corners
    int CountNgons() const;              ///< faces with more than four corners

    using FromMeshOptions = PolyFromMeshOptions;
    /// `triFace`, if given, receives the face each of the mesh's triangles went into
    /// (skipped degenerate triangles get numbers past the last face).
    static PolyMesh FromMesh(const Mesh& mesh, const FromMeshOptions& opt = FromMeshOptions(),
                             std::vector<int>* triFace = nullptr);
    /// Triangles for rendering. `triFace`, if given, receives the face each triangle came from.
    /// Vertex i of the result is polygon vertex i. With `splitSeams` (the default)
    /// vertices are copied where a corner's UV differs, so the per-vertex uvs are
    /// exact; without it the result keeps exactly these vertices and the exact
    /// UVs go to Mesh::cornerUVs (what mesh edit mode works on). Seams that are
    /// still edges carry over.
    Mesh ToMesh(std::vector<int>* triFace = nullptr, bool splitSeams = true) const;
    /// Face normal (Newell's method, so it works for any planar or near-planar polygon).
    /// Zero for a face with a corner that is not a vertex.
    Vec3 FaceNormal(int face) const;
    /// Triangulate one face into corner positions within that face (triples of 0..n-1).
    /// None for a face with a corner that is not a vertex.
    std::vector<int> TriangulateFace(int face) const;

    // ---- .okaymesh files -------------------------------------------------
    std::string Serialize() const;
    static bool Parse(const std::string& text, PolyMesh& out, std::string* error = nullptr);
    bool Save(const std::string& path, std::string* error = nullptr) const;
    static bool Load(const std::string& path, PolyMesh& out, std::string* error = nullptr);
};

/// True for paths ending in ".okaymesh" (any case).
bool IsOkayMeshPath(const std::string& path);

} // namespace okay::modeling
