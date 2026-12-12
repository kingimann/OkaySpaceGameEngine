#pragma once
// ---------------------------------------------------------------------------------------------------------------------
// OkayRenderer's ray tracing: the scene's triangles in a two-level bounding volume hierarchy laid out for the GPU
// (docs/rendering/okay_renderer.md, "Ray tracing"). No graphics API here and no bgfx: this is the CPU side that builds the
// hierarchy, packs it into one array of vec4 records (uploaded as one compute buffer), and walks it exactly as the GPU
// programs do (assets/shaders/okr/raytrace.okayshader), so the GPU's answers can be checked against it.
//
// Two levels:
//   * bottom: one tree per distinct mesh (by geometry), in the mesh's own space: the physics TriMesh's tree
//     (okay/Physics/TriMesh.hpp, median split, at most 4 triangles a leaf), built once and kept while the mesh is used;
//     (a deforming mesh, such as a character skinned on the GPU, keeps its tree and has its boxes refitted each frame);
//   * top: one tree over the frame's instances (a mesh and its object-to-world matrix), built again only when an
//     instance was added, removed or moved, with the surface area heuristic over binned centroids.
// A ray that reaches a top-level leaf is moved into the instance's own space (the world-to-local matrix: its
// parameter t stays the same, so hits in different instances compare directly) and walks that mesh's tree.
//
// The walk has no stack: both levels are stored depth first, and every inner node keeps the record where the walk goes
// when its box is missed (its "escape": the node after its whole subtree). A hit goes to the next node, a miss to the
// escape; a leaf always continues with the next node. The bottom-level walk keeps one value, the top-level node to go
// back to. This suits a shader language with no stack and no recursion (ours has neither).
//
// Written from: the slab test (T. Kay and J. Kajiya, "Ray tracing complex scenes", SIGGRAPH 1986); the ray-triangle test of
// T. Moller and B. Trumbore, "Fast, minimum storage ray-triangle intersection" (JGT 1997); the surface area heuristic of
// J. D. MacDonald and K. S. Booth, "Heuristics for ray tracing using space subdivision" (The Visual Computer, 1990), with
// binned centroids as in I. Wald, "On fast construction of SAH-based bounding volume hierarchies" (IEEE RT 2007);
// two-level hierarchies over instances as in I. Wald et al., "Interactive rendering with coherent ray tracing" (2001);
// the skip-pointer layout of B. Smits, "Efficiency issues for ray tracing" (JGT 1998). Our own code throughout.
// ---------------------------------------------------------------------------------------------------------------------
#include "okay/Math/Mat4.hpp"
#include "okay/Math/Vec3.hpp"

#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

namespace okay {

class Mesh;
class TriMesh;

namespace okr {

/// Instance flags (record 3's z of an instance): which rays see it.
enum RayInstanceFlag : std::uint32_t {
    kRayCastsShadow = 1,   ///< shadow rays stop at it (the object casts shadows)
    kRayReflects = 2,      ///< reflection and camera rays see it
    kRayAll = 3,
};

/// How a reflected ray shades an instance it hits: its colour, and optionally its base-colour picture's tile in the
/// renderer's atlas (u, v, width, height in atlas coordinates; width 0: no picture) with the material's tiling and offset.
struct RayMaterial {
    Vec3 albedo{1, 1, 1};
    float tile[4] = {0, 0, 0, 0};
    float tiling[2] = {1, 1};
    float offset[2] = {0, 0};
    Vec3 emission{0, 0, 0};   ///< light it gives off (the probes' rays see it)
    /// Round 16: a Terrain's painted layers, as lit blends them (Terrain::BlendLayers). layers: x how many (0: none; then
    /// the picture tile above is not used), y Height Blend, z the weights picture's size (Terrain::Dim). weightsTile: the
    /// weights picture's tile in the atlas (layer k in channel k, box-filtered to the tile: a lower resolution than lit's).
    /// layerTile[k]: layer k's picture tile (width 0: its tint alone); layerInfo[k]: rgb its tint, w its repeats across the
    /// terrain (negative where the picture's alpha is its height).
    float layers[4] = {0, 0, 0, 0};
    float weightsTile[4] = {0, 0, 0, 0};
    float layerTile[4][4] = {};
    float layerInfo[4][4] = {};
};

struct RayHit {
    float t = 0.0f;            ///< along the ray, in units of its direction
    int instance = -1;         ///< the instance's place in the order Add was called this frame
    int triangle = -1;         ///< the triangle's place in its mesh's tree (TriMesh leaf order)
    float u = 0.0f, v = 0.0f;  ///< the hit's barycentric weights of corners 1 and 2 (corner 0: 1 - u - v)
    Vec3 normal{0, 1, 0};      ///< world-space unit geometric normal, facing the ray's origin
    Vec3 shadingNormal{0, 1, 0};   ///< the mesh's vertex normals blended at the hit (world, facing the origin)
};

/// The frame's ray-traceable scene. Each frame: Begin, Add every instance, Commit; then upload Data() (or only the
/// records DirtyFirst() / DirtyCount() name) and hand the walk's entry points (TopRoot, TopEnd) to the programs.
class RayScene {
public:
    /// vec4 records per node, per triangle and per instance in Data(). A triangle: its corners (xyz) with the uv of
    /// corner 0 in the first two w's, then the corners' normals with the uvs of corners 1 and 2 in their w's. An
    /// instance: three world-to-local rows, (tree root, tree end, flags, index), (albedo, terrain layers' first record or 0),
    /// (picture tile), (tiling, offset), (emission, 0). Round 16: after the instances, one block of kLayerRecords for each
    /// instance with painted terrain layers: (layers), (weights tile), then (layer tile), (layer info) for each of four.
    static constexpr std::uint32_t kNodeRecords = 2, kTriangleRecords = 6, kInstanceRecords = 8, kLayerRecords = 10;
    /// Bottom-level trees not used for this many frames are dropped (their space is packed away at the next change).
    static constexpr std::uint32_t kKeepFrames = 120;

    RayScene();
    ~RayScene();

    void Begin();
    /// One instance of `mesh` (its vertices, normals, uvs and triangles; degenerate triangles are left out) placed by
    /// `model`. Meshes are told apart by their geometry: copies share one tree.
    void Add(const Mesh& mesh, const Mat4& model, const RayMaterial& material, std::uint32_t flags = kRayAll);
    /// A mesh whose positions change every frame (a skinned character): `owner` names it. `bind` gives its triangles and
    /// uvs, `positions` and `normals` (empty: face normals) this frame's shape in its own space. Its tree is built from the
    /// first shape and then only refitted (the boxes grown or shrunk around the moved triangles, the same tree) while the
    /// triangles stay the same; new triangles build it again.
    void AddDeforming(const void* owner, const Mesh& bind, const std::vector<Vec3>& positions, const std::vector<Vec3>& normals,
                      const Mat4& model, const RayMaterial& material, std::uint32_t flags = kRayAll);
    /// A mesh skinned on the GPU for the rays (rtskin.okayshader): its tree is built once from `bind` and kept; each frame
    /// the GPU writes its skinned triangles and refits its boxes in place, level by level. `localMn` / `localMx` must hold
    /// every pose's vertex in the mesh's own space (the bind box moved by every joint's matrix), for the tree over objects.
    /// False (nothing added: skin it on the CPU with AddDeforming) when a leaf of its tree holds more than kRaySkinLeafMost
    /// triangles (rtskin.okayshader's refit loop).
    bool AddSkinnedGpu(const void* owner, const Mesh& bind, const Mat4& model, const Vec3& localMn, const Vec3& localMx,
                       const RayMaterial& material, std::uint32_t flags = kRayAll);
    static constexpr int kRaySkinLeafMost = 64;
    /// This frame's GPU-skinned meshes (after Commit): where their records are, and their static tables.
    struct GpuSkinned {
        const void* owner = nullptr;
        const Mesh* bind = nullptr;
        std::uint32_t root = 0;              ///< first node record in Data()
        std::uint32_t triBase = 0;           ///< first triangle record
        std::uint32_t nodes = 0, triangles = 0;
        const std::vector<int>* corners = nullptr;               ///< 3 per tree triangle: the bind mesh's vertex indices
        const std::vector<float>* tris = nullptr;                ///< the bind pose's triangle records (24 floats each: the uvs)
        const std::vector<float>* nodeTable = nullptr;           ///< 8 floats per node (rtskin.okayshader MODE 1's table)
        const std::vector<std::vector<int>>* levels = nullptr;   ///< node indices by depth (root first)
    };
    const std::vector<GpuSkinned>& SkinnedGpu() const { return m_skinned; }

    /// Build what changed. False (and nothing to trace) when the distinct meshes hold more than `triangleBudget`
    /// triangles or there is nothing to trace.
    bool Commit(std::uint64_t triangleBudget);

    /// The packed records (4 floats each): bottom-level trees and their triangles first, then the top-level tree and the
    /// instances. Valid after a Commit that returned true.
    const std::vector<float>& Data() const { return m_data; }
    std::uint32_t Records() const { return (std::uint32_t)(m_data.size() / 4); }
    /// The records that changed in the last Commit (a mesh came or went: all of them; a refit: from that mesh on; only a
    /// move: the top level).
    std::uint32_t DirtyFirst() const { return m_dirtyFirst; }
    std::uint32_t DirtyCount() const { return m_dirtyCount; }
    /// The walk starts at record TopRoot() and ends at TopEnd() (the top-level tree's records).
    std::uint32_t TopRoot() const { return m_topRoot; }
    std::uint32_t TopEnd() const { return m_topEnd; }
    /// The world box around every instance (false: nothing to trace).
    bool WorldBounds(Vec3& mn, Vec3& mx) const;
    int Instances() const { return (int)m_inst.size(); }
    std::uint64_t Triangles() const { return m_triangles; }        ///< in the distinct meshes' trees
    std::uint32_t Meshes() const { return (std::uint32_t)m_blas.size(); }
    std::uint32_t MeshesBuilt() const { return m_built; }            ///< trees built in the last Commit
    std::uint32_t MeshesRefit() const { return m_refit; }            ///< deforming meshes' trees refitted this frame
    bool TopRebuilt() const { return m_topRebuilt; }                 ///< the top level was built again in the last Commit

    /// The nearest hit (or, with `anyHit`, the first one found: shadow rays) of the ray (o, d) within (0, tMax], walking
    /// Data() exactly as raytrace.okayshader does. Only instances with all of `needFlags` count. `maxSteps` > 0 stops the
    /// walk after that many nodes as the GPU program's fixed loop does (`steps` gets the nodes visited).
    bool Trace(const Vec3& o, const Vec3& d, float tMax, bool anyHit, RayHit& hit, std::uint32_t needFlags = 0,
               int maxSteps = 0, int* steps = nullptr) const;
    /// The same answer by testing every triangle of every instance (for tests).
    bool TraceBruteForce(const Vec3& o, const Vec3& d, float tMax, RayHit& hit, std::uint32_t needFlags = 0) const;

private:
    struct Blas {
        std::unique_ptr<TriMesh> tree;
        std::vector<float> nodes;      // flattened depth first, records relative to the tree's start
        std::vector<float> tris;       // kTriangleRecords records per triangle (tree order)
        std::uint32_t triangles = 0;
        std::uint32_t root = 0;        // its first record in Data() (nodes, then triangles)
        std::uint32_t end = 0;         // the record after its nodes
        std::uint64_t lastUse = 0;
        std::uint64_t topology = 0;    // deforming meshes: the triangles' hash (refit while it stays)
        bool packed = false;           // has its place in Data()
        Vec3 mn, mx;
        // GPU skinning (AddSkinnedGpu): the bind mesh's vertex of each corner, the refit table, the nodes by depth.
        std::vector<int> corners;
        std::vector<float> nodeTable;
        std::vector<std::vector<int>> levels;
    };
    struct Link {                      // a Mesh object and the geometry key it had
        const void* vp = nullptr; std::size_t vn = 0;
        const void* tp = nullptr; std::size_t tn = 0;
        std::uint64_t sample = 0, key = 0, lastUse = 0;
    };
    struct Instance {
        std::uint64_t key = 0;
        Mat4 model, worldToLocal;
        RayMaterial material;
        std::uint32_t flags = 0;
        Vec3 mn, mx;                   // world bounds
    };
    std::uint64_t KeyFor(const Mesh& mesh);
    void AddInstance(std::uint64_t key, Blas& b, const Mat4& model, const RayMaterial& material, std::uint32_t flags,
                     const Vec3* localMn = nullptr, const Vec3* localMx = nullptr);
    struct SkinRef { const void* owner; const Mesh* bind; std::uint64_t key; };
    std::vector<SkinRef> m_skinRefs;    // this frame's AddSkinnedGpu calls
    std::vector<GpuSkinned> m_skinned;
    std::unordered_map<std::uint64_t, std::uint64_t> m_skinRefused;   // GPU-skinned meshes sent to the CPU: key -> topology
    void WriteBottom(const Blas& b);   // its records into m_data at b.root
    void PackBottom();
    void BuildTop();
    int BuildTopRange(std::vector<int>& idx, int lo, int hi);

    std::unordered_map<const Mesh*, Link> m_links;
    std::unordered_map<std::uint64_t, Blas> m_blas;
    std::vector<Instance> m_inst, m_prevInst;
    std::vector<float> m_data;
    std::vector<float> m_top;          // the top-level tree being built (records relative to m_topRoot)
    std::uint64_t m_frame = 0;
    std::uint64_t m_triangles = 0;
    std::uint32_t m_bottomRecords = 0; // records of the bottom levels (the top level follows)
    std::uint32_t m_topRoot = 0, m_topEnd = 0, m_instBase = 0;
    std::uint32_t m_dirtyFirst = 0, m_dirtyCount = 0;
    std::uint32_t m_built = 0, m_refit = 0;
    std::uint32_t m_refitFirst = 0xffffffffu;   // the first record a refit rewrote this frame
    bool m_bottomDirty = true, m_topRebuilt = false, m_valid = false;
};

/// The ray-traced effects' world-space unit directions of a cone around `axis` (unit) of half angle `halfAngle`
/// (radians): sample `i` of `count`, turned by `turn` (0..1): a golden-angle spiral on the cone's disk (H. Vogel 1979), so
/// a few samples cover the disk evenly.
/// The GPU programs make the same directions (raytrace.okayshader); the CPU form is for tests and the shadow reference.
Vec3 ConeSample(const Vec3& axis, float halfAngle, int i, int count, float turn);

} // namespace okr
} // namespace okay
