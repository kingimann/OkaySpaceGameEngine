#pragma once
// Shape-keeping deform: change a model's overall shape while its details keep their form.
//   Lattice   the eight corners of a box round the model move; every point follows by trilinear blending. The one lattice
//             is the Lattice modifier's (Modifiers.hpp); LatticeDeform runs it once on the mesh.
//   Cage      a closed cage of triangles round the model; when its corners move, every point follows by its mean value
//             coordinates (Floater 2003 for the plane; Ju, Schaefer and Warren, "Mean Value Coordinates for Closed
//             Triangular Meshes", SIGGRAPH 2005, for closed triangle cages). The coordinates reproduce straight-line
//             (affine) maps exactly, so moving the whole cage rigidly moves the model rigidly.
//   Handle    pick part of the surface and move or turn it; the rest bends as rigidly as it can (as-rigid-as-possible
//             surface modeling, Sorkine and Alexa 2007: alternate a best rotation per corner and one Laplacian solve with
//             cotangent weights), so bumps, edges and panels keep their shape instead of stretching.
// Points at the same place (the corners of a flat-shaded model) move together, so the surface stays closed.
// Our own code, written from those papers and plain vector math.
#include "okay/Math/Quat.hpp"
#include "okay/Math/Vec3.hpp"
#include "okay/Render/Mesh.hpp"
#include <string>
#include <vector>

namespace okay::modeling {

/// Lattice: the corner k of the model's box (x = k & 1, y = k & 2, z = k & 4: 0 the low side, 1 the high side) moves by
/// offsets[k]; `amount` scales the moves; `parts` limits it to those named parts ("" = all). False with `error` when the
/// lattice could not run.
bool LatticeDeform(Mesh& m, const Vec3 offsets[8], float amount = 1.0f, const std::string& parts = {}, std::string* error = nullptr);

/// A closed cage of triangles (facing out).
struct DeformCage {
    std::vector<Vec3> verts;
    std::vector<int> tris;
};
/// A box cage round `m`: its box grown by `margin` of its longest side on every side, each side cut into `cuts` x `cuts`
/// squares (1..8). Empty for an empty mesh.
DeformCage BoxCage(const Mesh& m, float margin = 0.05f, int cuts = 2);
/// The mean value coordinates of `x` in the closed cage: one weight per cage corner, summing to 1, with
/// sum(w_i * corner_i) = x. A point on the cage gets its triangle's (or corner's) own weights. False for a cage with no
/// triangles or a bad point.
bool MeanValueWeights(const DeformCage& cage, const Vec3& x, std::vector<double>& weights);
/// Move every vertex of `m` by the cage: `moved` is the cage's corners after (one per cage corner). False (mesh as it
/// was) with `error` for a cage that does not match or a point the cage cannot place.
bool CageDeform(Mesh& m, const DeformCage& rest, const std::vector<Vec3>& moved, std::string* error = nullptr);

/// What a handle move did.
struct HandleMoveReport {
    int moved = 0, held = 0, free = 0;    ///< places in the handle, held still, and solved for
    int rounds = 0;
    float stretch = 0;                    ///< the mean change of an edge's length, as a share of its length
};
/// Handle move: the corners `handle` (vertex numbers) are turned by `turn` about their middle and moved by `offset`; the
/// corners `held` (vertex numbers) stay where they are; with `radius` above 0 every place farther than that from the
/// handle stays too. The rest is solved as rigidly as it can in `rounds` rounds (1..50). A part of the surface joined to
/// nothing that is moved or held keeps its shape and place. False (mesh as it was) with `error` when there is no handle.
bool HandleMove(Mesh& m, const std::vector<int>& handle, const Vec3& offset, const Quat& turn, const std::vector<int>& held,
                float radius = 0.0f, int rounds = 8, HandleMoveReport* report = nullptr, std::string* error = nullptr);

} // namespace okay::modeling
