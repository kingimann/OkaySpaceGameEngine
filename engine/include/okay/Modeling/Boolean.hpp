#pragma once
// Boolean.hpp: the exact mesh boolean. Join two models (union), cut one out of the other (difference) or keep only
// where they overlap (intersection), cutting the real faces along the real crossing lines: flat faces stay flat,
// picture wrap (UVs) is carried across (worked out inside each cut face), material slots, face colours and parts
// stay with the faces they came from, and the result is closed when both models were closed.
//
// How (our own code, written from published papers):
//  1. Every pair of triangles whose boxes touch (a box tree) is tested with exact orientation tests (Predicates.hpp,
//     after Shewchuk 1997). Ties, such as two flat faces in one plane or a corner exactly on a face, are broken by a
//     symbolic push of each model along its own corner normals by an amount too small to measure (the idea of
//     Edelsbrunner and Mücke, "Simulation of Simplicity", 1990): a join grows both models a hair, a cut grows the
//     cutter and shrinks the model, an overlap shrinks both. So touching boxes join into one, a cutter flush with a
//     face opens a clean hole, and the decisions never contradict each other.
//  2. Each crossing of an edge with a triangle makes one shared point (named by that edge and that triangle, so both
//     sides of the cut use the same point); each crossing triangle pair makes one cut segment.
//  3. Each cut triangle is split again in its own plane: its corners, the points on its edges and inside it, and the
//     cut segments as fixed edges (a constrained triangulation by ear cutting and edge flips, then flips toward
//     Delaunay for better shapes).
//  4. The new faces are grouped into pieces bounded by the cut lines. Each piece is judged inside or outside the
//     other model by its generalised winding number (A. Jacobson, L. Kavan, O. Sorkine-Hornung, "Robust Inside-Outside
//     Segmentation using Generalized Winding Numbers", SIGGRAPH 2013; the solid angle of a triangle from A. van
//     Oosterom and J. Strackee, IEEE Trans. Biomedical Engineering 1983), so slightly open models still work. Faces
//     that lie on the other model's face are judged by the same symbolic push. Which pieces stay follows the table of
//     D. H. Laidlaw, W. B. Trumbore and J. F. Hughes, "Constructive Solid Geometry for Polyhedral Objects", SIGGRAPH
//     1986 (inside, outside, same, opposite), written as: keep a piece when the result is solid on one side of it and
//     empty on the other, facing the empty side.
// The crossing points are rounded to doubles (the decisions are exact, the new points' places are not exact numbers);
// points that round to the same place are merged.
#include "okay/Render/Mesh.hpp"
#include <string>

namespace okay::modeling {

struct BooleanOptions {
    /// Keep picture wrap, slots, face and corner colours and parts. Off: only the shape (faster, plain mesh).
    bool keepSurface = true;
    /// Shading: edges sharper than this many degrees stay hard (0 = the larger of the two models' own, or 40).
    float smoothAngle = 0.0f;
};

struct BooleanReport {
    bool ok = false;
    std::string note;           ///< plain words when something could not be done exactly
    int crossingPairs = 0;      ///< triangle pairs that cross
    int cutFaces = 0;           ///< triangles of the inputs that were cut again
    int pieces = 0;             ///< pieces between the cut lines
    int skipped = 0;            ///< cut segments that could not be placed (crossing each other after rounding; where three faces meet they are split at the shared point first)
    bool inputsClosed = false;  ///< both inputs had no open edges
    bool closed = false;        ///< the result has no open edges (welded by place)
    double ms = 0;
};

/// The exact boolean of a and b (Mesh::BoolOp: Union, Difference = a minus b, Intersect). Faces from b take b's slot
/// (after a's, as Mesh::Combine numbers them), colour and part (joined by name). Empty when nothing is left.
Mesh BooleanMeshes(const Mesh& a, const Mesh& b, Mesh::BoolOp op, const BooleanOptions& options = BooleanOptions(),
                   BooleanReport* report = nullptr);

/// One mesh whose parts cross each other or itself (two boxes pushed into each other, a tube through a wall): the
/// outer skin of everything it encloses, with the faces inside removed and the crossings cut (a union of the mesh
/// with itself). Open pieces are judged by winding number as well. Pieces that cross nothing are kept exactly as they
/// are (a two-sided card, a loose part). `report->crossingPairs` is 0 when nothing crossed.
Mesh ResolveSelfCrossings(const Mesh& m, const BooleanOptions& options = BooleanOptions(), BooleanReport* report = nullptr);

} // namespace okay::modeling
