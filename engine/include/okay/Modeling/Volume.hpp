#pragma once
// Volume.hpp: modeling with volumes (signed distance fields). A shape is a function that gives, for any point, how far
// it is from the surface (negative inside). Simple shapes (sphere, capsule, box, cylinder, cone, torus) are added,
// cut away or overlapped with a smooth blend of a chosen radius; a model is made into a volume through its distance;
// a volume is grown or shrunk by a distance (offset); and the surface is taken out as a closed mesh.
//
// How (our own code, written from published papers and general mathematics):
//  - The distances of the simple shapes are worked out from their geometry (the distance to a point, a segment, a box,
//    a circle; a cone as the hull of two spheres). Blends use a smooth minimum: within `smooth` of each other, the two
//    distances are mixed by a quadratic, so the join is rounded and the result is never farther than either; this is
//    the blending idea of A. Ricci, "A constructive geometry for computer graphics" (The Computer Journal, 1973), with
//    our own polynomial.
//  - A model's distance: the nearest point on its triangles (the box tree of okay/Physics/TriMesh.hpp), the sign from
//    the angle-weighted normal of the nearest face, edge or corner (J. A. Bærentzen and H. Aanæs, "Signed distance
//    computation using the angle weighted pseudonormal", IEEE TVCG 2005). Each closed piece is its own volume and the
//    pieces are joined (the least distance), so parts pushed into each other become one solid.
//  - The grid is sparse: blocks of 8 x 8 x 8 cells, kept only near the surface (a block whose middle is farther from the
//    surface than the block is wide holds no surface; the idea of a shallow tree of dense blocks from K. Museth, "VDB:
//    High-resolution sparse volumes with dynamic topology", ACM TOG 2013, in our own simpler layout).
//  - The surface out is dual contouring (T. Ju, F. Losasso, S. Schaefer, J. Warren, "Dual Contouring of Hermite Data",
//    SIGGRAPH 2002): one corner per cell that the surface passes through, placed where the planes of the crossings
//    meet best (least squares, small directions dropped, pulled toward the crossings' middle), so sharp edges and
//    corners stay sharp; one four-sided face across each grid edge the surface crosses. "smooth" places the corner at
//    the crossings' middle instead (surface nets: S. F. Gibson, "Constrained elastic surface nets", MICCAI 1998).
#include "okay/Render/Mesh.hpp"
#include <functional>
#include <string>
#include <vector>

namespace okay::modeling {

enum class VolumeShapeKind { Sphere, Capsule, Box, Cylinder, Cone, Torus };

/// One simple shape. Units are the mesh's own; rotation is in degrees (box, cylinder, torus; their axis is +y before it).
struct VolumeShape {
    VolumeShapeKind kind = VolumeShapeKind::Sphere;
    Vec3 position{0, 0, 0};     ///< the middle (capsule and cone: the first end)
    Vec3 end{0, 1, 0};          ///< capsule and cone: the second end
    Vec3 size{1, 1, 1};         ///< box: width, height, depth
    float radius = 0.5f;        ///< sphere, capsule, cylinder; cone at the first end; torus: the ring
    float radius2 = 0.1f;       ///< cone: at the second end; torus: the tube
    float height = 1.0f;        ///< cylinder
    float rounding = 0.0f;      ///< box and cylinder: edges rounded by this much
    Vec3 rotation{0, 0, 0};
    /// The signed distance from p to this shape (negative inside).
    float Distance(const Vec3& p) const;
    /// A box around the shape.
    void Bounds(Vec3& lo, Vec3& hi) const;
};

enum class VolumeBlend { Add, Subtract, Intersect };

struct VolumeStep {
    VolumeShape shape;
    VolumeBlend blend = VolumeBlend::Add;
    float smooth = 0.0f;        ///< blend radius (0 = a sharp join)
};

/// The distance of a closed model (each closed piece its own solid, joined). Built once, asked many times.
class MeshDistance {
public:
    explicit MeshDistance(const Mesh& mesh);
    ~MeshDistance();
    MeshDistance(const MeshDistance&) = delete;
    MeshDistance& operator=(const MeshDistance&) = delete;
    bool Empty() const;
    /// The signed distance from p (negative inside), or +/- `limit` when the surface is farther than that.
    float Signed(const Vec3& p, float limit) const;
    void Bounds(Vec3& lo, Vec3& hi) const;
private:
    struct Impl;
    Impl* impl;
};

struct VolumeOptions {
    float cell = 0.02f;         ///< the grid's cell size in units
    int maxCells = 384;         ///< at most this many cells along the longest side (a bigger cell is used, and reported)
    bool sharp = true;          ///< true: dual contouring (sharp edges kept); false: smooth (crossings' middle)
    float level = 0.0f;         ///< the surface is where the distance equals this (an offset: +grows, -shrinks)
};

struct VolumeReport {
    bool ok = false;
    std::string note;
    float cell = 0;             ///< the cell size that was really used
    int blocks = 0;             ///< blocks of 8x8x8 cells that were kept (near the surface)
    int surfaceCells = 0;       ///< cells the surface passes through (= corners of the result)
    double ms = 0;
};

/// The closed surface where `distance(p) == options.level`, inside the box lo..hi (the box is widened by two cells).
/// `distance` must not change faster than 1 unit per unit (a true distance or a smooth blend of them).
Mesh VolumeSurface(const std::function<float(const Vec3&)>& distance, const Vec3& lo, const Vec3& hi,
                   const VolumeOptions& options = VolumeOptions(), VolumeReport* report = nullptr);

/// The shapes blended in order (the first is added; Subtract cuts, Intersect keeps the overlap), as a closed mesh.
Mesh BuildVolume(const std::vector<VolumeStep>& steps, const VolumeOptions& options = VolumeOptions(), VolumeReport* report = nullptr);
/// A box around the shapes that add (false when none adds).
bool VolumeBounds(const std::vector<VolumeStep>& steps, Vec3& lo, Vec3& hi);
/// The distance of a list of steps at p.
float VolumeDistance(const std::vector<VolumeStep>& steps, const Vec3& p);

/// The model grown (distance > 0) or shrunk (< 0) by `distance`, rebuilt as one closed surface. Parts that overlap
/// are joined. options.level is ignored.
Mesh OffsetMesh(const Mesh& mesh, float distance, const VolumeOptions& options = VolumeOptions(), VolumeReport* report = nullptr);

/// The model rebuilt from its volume at the given cell size (closes holes between closed parts, joins overlapping
/// parts into one shell, sharp or smooth).
Mesh RemeshByVolume(const Mesh& mesh, const VolumeOptions& options = VolumeOptions(), VolumeReport* report = nullptr);

struct HollowOptions {
    float thickness = 0.05f;    ///< the wall
    float cell = 0.0f;          ///< the inner wall's cell size (0 = a third of the wall, at least 1/256 of the model)
    int drainHoles = 0;         ///< 0, 1 or 2 holes through the bottom into the hollow (for resin printing)
    float drainRadius = 0.0f;   ///< 0 = the wall's thickness
};
struct HollowReport {
    bool ok = false;
    std::string note;
    double outerVolume = 0, innerVolume = 0;
    float minWall = 0, meanWall = 0;   ///< measured: distance from the inner wall's corners to the outer surface
    int drainHoles = 0;
    double ms = 0;
};
/// A closed solid made hollow: the outer surface kept exactly, an inner wall at `thickness` inside it (from the volume,
/// so it never crosses itself where the solid is thinner than two walls: there it stays solid), facing inward, and
/// optional drain holes cut by the exact boolean.
Mesh HollowSolid(const Mesh& mesh, const HollowOptions& options = HollowOptions(), HollowReport* report = nullptr);

} // namespace okay::modeling
