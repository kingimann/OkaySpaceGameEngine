#pragma once
#include "okay/Math/Vec3.hpp"
#include "okay/Math/Mat4.hpp"
#include "okay/Render/Mesh.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace okay {

/// A static triangle soup with a bounding-volume hierarchy (BVH), the geometry
/// behind MeshCollider3D. Built once from a Mesh in the mesh's own (local) space;
/// world transforms are applied at query time, so moving, rotating or scaling the
/// object (even non-uniformly) never needs a rebuild. Degenerate triangles (zero
/// area, NaN, out-of-range indices) are dropped at build time.
///
/// Build is O(n log n) (median split on the longest centroid axis); a ray or a
/// small-shape query visits O(log n + hits) nodes, so a 100k-triangle mesh
/// answers in microseconds.
class TriMesh {
public:
    /// Rebuild from `mesh`. An empty / fully degenerate mesh leaves Empty() true.
    void Build(const Mesh& mesh);
    void Clear();

    bool Empty() const { return m_tri.empty(); }
    int  TriangleCount() const { return static_cast<int>(m_tri.size() / 3); }
    int  NodeCount() const { return static_cast<int>(m_nodes.size()); }
    /// Triangles dropped as degenerate by the last Build.
    int  DroppedTriangles() const { return m_dropped; }
    /// Local-space bounds of the kept triangles.
    const Vec3& BoundsMin() const { return m_bmin; }
    const Vec3& BoundsMax() const { return m_bmax; }
    /// Triangle i's local-space corners.
    void Triangle(int i, Vec3& a, Vec3& b, Vec3& c) const {
        a = m_tri[3 * i]; b = m_tri[3 * i + 1]; c = m_tri[3 * i + 2];
    }

    /// Node i of the tree (0 is the root): its local bounds; a leaf (count > 0) holds triangles [first, first + count),
    /// an inner node (count 0) has its children at first and first + 1. For code that lays the tree out again, such as
    /// OkayRenderer's ray tracing (okay/Render/OkayRenderer/RayTracing.hpp), which flattens it for the GPU.
    void NodeAt(int i, Vec3& mn, Vec3& mx, int& first, int& count) const {
        const Node& n = m_nodes[(std::size_t)i];
        mn = n.mn; mx = n.mx; first = n.first; count = n.count;
    }

    /// Triangle i's place in the Mesh it was built from (its first index at mesh.triangles[3 * SourceTriangle(i)]).
    int SourceTriangle(int i) const { return m_src[(std::size_t)i]; }

    /// Nearest ray hit in LOCAL space. `d` need not be unit length; the returned t is
    /// in units of d. Triangles are two-sided. Returns the hit triangle in `tri`.
    bool RayLocal(const Vec3& o, const Vec3& d, float maxT, float& t, int& tri) const;

    /// Call fn(triangleIndex) for every triangle whose local bounds overlap
    /// [mn, mx] (local space). A conservative broad phase for shape queries.
    template <class Fn>
    void QueryAABB(const Vec3& mn, const Vec3& mx, Fn&& fn) const {
        if (m_nodes.empty()) return;
        int stack[64]; int sp = 0; stack[sp++] = 0;
        while (sp > 0) {
            const Node& n = m_nodes[stack[--sp]];
            if (n.mx.x < mn.x || n.mn.x > mx.x || n.mx.y < mn.y || n.mn.y > mx.y ||
                n.mx.z < mn.z || n.mn.z > mx.z) continue;
            if (n.count > 0) { for (int i = 0; i < n.count; ++i) fn(n.first + i); }
            else if (sp + 2 <= 64) { stack[sp++] = n.first; stack[sp++] = n.first + 1; }
        }
    }

    /// The triangle nearest to a query. The tree is walked nearest box first and every box that cannot beat the best
    /// triangle so far is skipped, so a point near a 100k-triangle mesh visits a few dozen nodes, not the mesh.
    /// `boxLowerBound(mn, mx)` is a lower bound of the query's distance to anything inside a (local) box, and
    /// `triDistance(i)` the exact distance to triangle i. Only a triangle no farther than `limit` counts; the
    /// result is that distance, or `limit` with `bestTri` -1 when there is none.
    template <class BoxLB, class TriDist>
    float Nearest(float limit, BoxLB&& boxLowerBound, TriDist&& triDistance, int& bestTri) const {
        bestTri = -1;
        float best = limit;
        if (m_nodes.empty()) return best;
        struct Item { int node; float lb; };
        Item stack[128];
        int sp = 0;
        stack[sp++] = {0, boxLowerBound(m_nodes[0].mn, m_nodes[0].mx)};
        while (sp > 0) {
            const Item it = stack[--sp];
            if (it.lb > best) continue;
            const Node& n = m_nodes[it.node];
            if (n.count > 0) {
                for (int i = 0; i < n.count; ++i) {
                    const float d = triDistance(n.first + i);
                    if (d < best || (bestTri < 0 && d <= best)) { best = d; bestTri = n.first + i; }
                }
            } else if (sp + 2 <= 128) {
                Item a{n.first, boxLowerBound(m_nodes[n.first].mn, m_nodes[n.first].mx)};
                Item b{n.first + 1, boxLowerBound(m_nodes[n.first + 1].mn, m_nodes[n.first + 1].mx)};
                if (a.lb < b.lb) std::swap(a, b);   // the nearer one goes on last, so it is taken first
                if (a.lb <= best) stack[sp++] = a;
                if (b.lb <= best) stack[sp++] = b;
            }
        }
        return best;
    }

    /// The triangle nearest to the point p (Nearest with point-to-box and point-to-triangle distances): its distance,
    /// or `limit` with `bestTri` -1 when none is within `limit`. Defined after trimesh::ClosestPointOnTriangle below.
    float NearestToPoint(const Vec3& p, float limit, int& bestTri) const;

    /// +1 when the triangles are a closed surface wound outward (every edge shared by exactly two triangles, one in
    /// each direction), -1 when wound inward, 0 when the mesh is open or not a clean surface: only a closed mesh has
    /// an inside. Worked out once (the first time it is asked) and kept until the next Build.
    int ClosedWinding() const;

private:
    mutable int m_winding = -2;    // -2 = not worked out yet
    struct Node {
        Vec3 mn, mx;
        int first = 0;    // leaf: first triangle; inner: index of the left child (right = +1)
        int count = 0;    // > 0 for a leaf
    };
    std::vector<Vec3> m_tri;       // 3 corners per triangle, in BVH leaf order
    std::vector<int> m_src;        // per triangle (leaf order): its triangle in the source mesh
    std::vector<Node> m_nodes;
    Vec3 m_bmin, m_bmax;
    int  m_dropped = 0;
    int BuildRange(std::vector<int>& idx, std::vector<Vec3>& cen, int lo, int hi, int depth);
};

/// Geometry helpers shared by the collider code (and OkayRenderer's ray tracing, which walks the same rays on the CPU).
namespace trimesh {
/// Slab test of a ray (o, d) against the box [mn, mx] (Kay and Kajiya's slabs): the entry t (>= 0) when it hits within
/// maxT. `d` need not be unit length; a zero component is a ray parallel to that pair of planes.
bool RayBox(const Vec3& o, const Vec3& d, const Vec3& mn, const Vec3& mx, float maxT, float& tEnter);
/// Moller and Trumbore's ray-triangle test (1997), two-sided: t in units of d (d need not be unit length).
bool RayTri(const Vec3& o, const Vec3& d, const Vec3& a, const Vec3& b, const Vec3& c, float& t);

/// Closest point on triangle (a,b,c) to p (Ericson, Real-Time Collision Detection).
Vec3 ClosestPointOnTriangle(const Vec3& p, const Vec3& a, const Vec3& b, const Vec3& c);
} // namespace trimesh

inline float TriMesh::NearestToPoint(const Vec3& p, float limit, int& bestTri) const {
    return Nearest(limit,
        [&](const Vec3& mn, const Vec3& mx) {
            const float dx = std::max(std::max(mn.x - p.x, 0.0f), p.x - mx.x), dy = std::max(std::max(mn.y - p.y, 0.0f), p.y - mx.y),
                        dz = std::max(std::max(mn.z - p.z, 0.0f), p.z - mx.z);
            return std::sqrt(dx * dx + dy * dy + dz * dz);
        },
        [&](int i) {
            Vec3 a, b, c;
            Triangle(i, a, b, c);
            return (trimesh::ClosestPointOnTriangle(p, a, b, c) - p).Magnitude();
        }, bestTri);
}

namespace trimesh {

/// Result of a shape-vs-mesh contact: `normal` points from the mesh surface toward
/// the shape, `penetration` is how far to push the shape along it to separate.
struct Contact {
    bool  hit = false;
    Vec3  normal{0, 1, 0};
    Vec3  point{0, 0, 0};      // point on the mesh surface
    float penetration = 0.0f;
};

/// A TriMesh placed in the world by `l2w` (local -> world). All queries are in
/// world space and handle rotation and non-uniform scale exactly: candidate
/// triangles are found in the BVH using the query's bounds mapped to local space,
/// then tested in world space.
class WorldView {
public:
    WorldView(const TriMesh& mesh, const Mat4& l2w);
    /// False when the transform is singular (a zero scale): nothing to hit.
    bool Valid() const { return m_valid && !m_mesh->Empty(); }
    /// World-space AABB of the placed mesh.
    void WorldBounds(Vec3& mn, Vec3& mx) const;

    /// Nearest two-sided ray hit. `dir` must be unit length; t is world distance.
    bool Raycast(const Vec3& origin, const Vec3& dir, float maxT, float& t, Vec3& normal) const;
    /// Deepest contact of a sphere / capsule (segment a-b, radius r) / oriented box.
    Contact Sphere(const Vec3& c, float r) const;
    Contact Capsule(const Vec3& a, const Vec3& b, float r) const;
    Contact Box(const Vec3& c, const Vec3& half, const Vec3& ax, const Vec3& ay, const Vec3& az) const;
    /// The point of the placed mesh nearest to `p` and its distance, only when that is no more than `maxDist`.
    /// A point inside a closed mesh (see TriMesh::ClosedWinding) is answered at once, with no search for a triangle:
    /// `inside` is true, `point` is `p` itself and `dist` is 0, however far the skin is. Inside is counted from the
    /// whole surface (crossings of one ray), so it is right beside sharp edges and corners too.
    /// Otherwise walks the tree nearest box first (TriMesh::Nearest), so it costs the same on a small mesh and a huge one.
    bool Nearest(const Vec3& p, float maxDist, Vec3& point, float& dist, bool& inside) const;

private:
    const TriMesh* m_mesh;
    Mat4 m_l2w, m_w2l;
    bool m_valid = true;
    void LocalBounds(const Vec3& wmn, const Vec3& wmx, Vec3& lmn, Vec3& lmx) const;
    void WorldTri(int i, Vec3& a, Vec3& b, Vec3& c) const;
};
} // namespace trimesh

} // namespace okay
