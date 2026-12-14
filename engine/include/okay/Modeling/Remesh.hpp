#pragma once
// Quad remesh: turn a triangle mesh into a mesh made mostly (or only) of quads, with fewer faces, that still follows the
// original surface. Our own method, written from general geometry-processing ideas:
//   1. cut the triangle count to a working surface a few times finer than the result with our edge-collapse simplifier
//      (it keeps the shape where it cuts),
//   2. build an even surface of nearly equal-sided triangles from it (isotropic remeshing, as described in general terms
//      by Botsch and Kobbelt, 2004): split long edges, collapse short ones, flip edges toward six neighbours per point,
//      slide the points toward the middle of their neighbours along the surface, and pull them back onto the FULL
//      original surface each round. The edges are shorter where the surface bends more (the wanted length goes as one
//      over the square root of the bend, so the gap to a curve stays about even). Sharp edges (faces meeting at more than `featureDegrees`) and open borders are kept
//      as feature lines: never flipped or collapsed across, their points slide only along them. The edge length comes
//      from the surface area and is corrected from the face count it gives, so the count lands near what was asked,
//   3. pair neighbouring triangles into quads, best-shaped first (square corners, flat, convex),
//   4. optionally split every face into quads at its middle and the middles of its edges (a triangle gives 3, a quad
//      gives 4), so the result has no triangles and the feature lines stay where they were,
//   5. even the points out along the surface and pull them back onto the original surface (nearest point, through a
//      bounding-volume tree built once),
//   6. fit: move each free point along its facing by half the mean gap at the middles of its faces and edges, so the
//      flat faces straddle the curved source instead of lying under it (halves the largest gap on round shapes).
// Limits (plain words): the quads follow the even triangles, not flow lines drawn by an artist (the loops around an eye
// or a mouth); odd corners (poles) appear where triangles did not pair up. Open meshes work; holes and borders stay
// where they are. Slots, colours and UVs are not kept.
#include "okay/Modeling/PolyMesh.hpp"
#include "okay/Render/Mesh.hpp"
#include <string>

namespace okay::modeling {

/// Pair triangles into quads. Two triangles that share an edge become one quad when the four corners are all convex, the two
/// triangles are within `maxAngleDegrees` of flat against each other and the quad's worst corner is within `minQuality`
/// (0..1, 1 = four right angles). Best pairs are taken first. `leftover` (optional) gets the number of triangles left single.
/// The vertices keep their numbers. Bad triangle indices are skipped.
PolyMesh TrisToQuads(const Mesh& m, float maxAngleDegrees = 40.0f, float minQuality = 0.3f, int* leftover = nullptr);

/// How close a rebuilt surface is to its source and how well its faces are shaped.
struct RemeshQuality {
    bool ok = false;
    float maxDistance = 0;    ///< the largest gap between the two surfaces, both ways (units): points, edge and face middles of the
                              ///< low model to the source, and source points to the low model
    float meanDistance = 0;   ///< the mean of those gaps (units)
    float size = 0;           ///< the source's largest size (units), to read the gaps against
    float meanMinAngle = 0;   ///< the mean over the faces of each face's smallest corner (degrees; 90 for squares, 60 for equal-sided triangles)
    int slivers = 0;          ///< faces with a corner under 30 degrees
    int quads = 0, others = 0, faces = 0;
    float quadShare = 0;      ///< quads / faces
};
struct QuadRemeshOptions {
    int  targetQuads = 400;       ///< about how many faces to end with (kept between 8 and 100000)
    bool allQuads = true;         ///< false: quads where triangles paired and triangles elsewhere; true: split everything into quads
    int  relaxIterations = 8;     ///< smooth + snap rounds (0..50)
    bool snapToSource = true;     ///< pull the points back onto the original surface after each smooth
    float featureDegrees = 60.0f; ///< faces meeting more sharply than this keep the edge between them (a feature line)
    int  evenRounds = 6;          ///< rounds of evening out the triangles before pairing (1..30)
    float adapt = 1.0f;           ///< 0: one edge length everywhere; 1: shorter edges where the surface bends more (0..1)
    bool fit = true;              ///< place the points so the faces straddle the source (half the gap each side) instead of touching it
    bool measure = false;         ///< also measure the result against the source (QuadRemeshReport::quality)
};
struct QuadRemeshReport {
    bool ok = false;
    std::string error;
    int inputTriangles = 0, simplifiedTriangles = 0, pairedQuads = 0, leftoverTriangles = 0, outputQuads = 0, outputTriangles = 0;
    RemeshQuality quality;        ///< with QuadRemeshOptions::measure
};
/// Build a new PolyMesh from the surface of `src`. An empty mesh, or one with no valid triangle, gives ok = false and an empty result.
PolyMesh QuadRemesh(const Mesh& src, const QuadRemeshOptions& opt = QuadRemeshOptions(), QuadRemeshReport* report = nullptr);

/// Measure `low` against `high` (about `samples` source points are measured back onto the low model).
RemeshQuality MeasureRemesh(const PolyMesh& low, const Mesh& high, int samples = 20000);

} // namespace okay::modeling
