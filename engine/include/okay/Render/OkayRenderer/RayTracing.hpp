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

/// Instance flags (record 3's z of an instance).
enum RayInstanceFlag : std::uint32_t {
    kRayCastsShadow = 1,   ///< shadow rays stop at it
};

struct RayHit {
    float t = 0.0f;            ///< along the ray, in units of its direction
    int instance = -1;         ///< the instance's place in the order Add was called this frame
    int triangle = -1;         ///< the triangle's place in its mesh's tree (TriMesh leaf order)
    Vec3 normal{0, 1, 0};      ///< world-space unit geometric normal, facing the ray's origin
};

/// The frame's ray-traceable scene. Each frame: Begin, Add every instance, Commit; then upload Data() (or only the
/// records DirtyFirst() / DirtyCount() name) and hand the walk's entry points (TopRoot, TopEnd) to the programs.
class RayScene {
public:
    /// vec4 records per node, per triangle and per instance in Data().
    static constexpr std::uint32_t kNodeRecords = 2, kTriangleRecords = 3, kInstanceRecords = 5;
    /// Bottom-level trees not used for this many frames are dropped (their space is packed away at the next change).
    static constexpr std::uint32_t kKeepFrames = 120;

    RayScene();
    ~RayScene();

    void Begin();
    /// One instance of `mesh` (its vertices and triangles; degenerate triangles are left out) placed by `model`. `albedo`
    /// is the colour a reflected ray shades it with. Meshes are told apart by their geometry: copies share one tree.
    void Add(const Mesh& mesh, const Mat4& model, const Vec3& albedo, std::uint32_t flags = kRayCastsShadow);
    /// Build what changed. False (and nothing to trace) when the distinct meshes hold more than `triangleBudget`
    /// triangles or there is nothing to trace.
    bool Commit(std::uint64_t triangleBudget);

    /// The packed records (4 floats each): bottom-level trees and their triangles first, then the top-level tree and the
    /// instances. Valid after a Commit that returned true.
    const std::vector<float>& Data() const { return m_data; }
    std::uint32_t Records() const { return (std::uint32_t)(m_data.size() / 4); }
    /// The records that changed in the last Commit (a mesh came or went: all of them; only a move: the top level).
    std::uint32_t DirtyFirst() const { return m_dirtyFirst; }
    std::uint32_t DirtyCount() const { return m_dirtyCount; }
    /// The walk starts at record TopRoot() and ends at TopEnd() (the top-level tree's records).
    std::uint32_t TopRoot() const { return m_topRoot; }
    std::uint32_t TopEnd() const { return m_topEnd; }
    int Instances() const { return (int)m_inst.size(); }
    std::uint64_t Triangles() const { return m_triangles; }        ///< in the distinct meshes' trees
    std::uint32_t Meshes() const { return (std::uint32_t)m_blas.size(); }
    std::uint32_t MeshesBuilt() const { return m_built; }            ///< trees built in the last Commit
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
        std::uint32_t triangles = 0;
        std::uint32_t root = 0;        // its first record in Data() (nodes, then triangles)
        std::uint32_t end = 0;         // the record after its nodes
        std::uint64_t lastUse = 0;
        Vec3 mn, mx;
    };
    struct Link {                      // a Mesh object and the geometry key it had
        const void* vp = nullptr; std::size_t vn = 0;
        const void* tp = nullptr; std::size_t tn = 0;
        std::uint64_t sample = 0, key = 0, lastUse = 0;
    };
    struct Instance {
        std::uint64_t key = 0;
        Mat4 model, worldToLocal;
        Vec3 albedo;
        std::uint32_t flags = 0;
        Vec3 mn, mx;                   // world bounds
    };
    std::uint64_t KeyFor(const Mesh& mesh);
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
    std::uint32_t m_built = 0;
    bool m_bottomDirty = true, m_topRebuilt = false, m_valid = false;
};

/// The ray-traced effects' world-space unit directions of a cone around `axis` (unit) of half angle `halfAngle`
/// (radians): sample `i` of `count`, turned by `turn` (0..1): a golden-angle spiral on the cone's disk (H. Vogel 1979), so
/// a few samples cover the disk evenly.
/// The GPU programs make the same directions (raytrace.okayshader); the CPU form is for tests and the shadow reference.
Vec3 ConeSample(const Vec3& axis, float halfAngle, int i, int count, float turn);

} // namespace okr
} // namespace okay
