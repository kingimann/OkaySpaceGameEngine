#pragma once
// Baking: surface detail and shadowing written into pictures or vertex colours, so a low-poly model can look like a
// detailed one. Software only (no GPU), the same answer on every machine for the same input.
//
//   BakeTextures       normal map (tangent space), displacement map and ambient occlusion (AO) map in the low model's
//                      picture wrap (its UVs), taken from a detailed model (or from the low model itself for AO)
//                      and, for masks (layered materials), curvature, thickness, part-ID and height maps
//   BakeVertexAO       ambient occlusion into the vertex colours (no picture wrap needed)
//
// How it works, written from the general method (not from any program's code):
//   - Every texel of the picture is found on the low model by walking its triangles in picture space (barycentric
//     coordinates of the texel centre in each triangle's UV triangle).
//   - From that point a ray is cast back along the low model's facing, starting a "cage" distance outside, and the
//     first hit on the detailed model gives its surface point and facing (ray against a bounding-volume tree,
//     okay/Physics/TriMesh.hpp).
//   - Normal map: the detailed facing in the low triangle's tangent frame (tangent and bitangent from the UV
//     derivatives of the triangle, made square to the low facing), stored as colour = facing * 0.5 + 0.5.
//   - Displacement: the signed distance from the low surface to the detailed one along the low facing, stored as
//     0.5 + d / (2 * range), with `range` in the result.
//   - Ambient occlusion: the share of rays over the half-sphere above the point (cosine-weighted, a fixed pseudo-random
//     pattern per point) that reach `aoDistance` without hitting the model; 1 is open sky, 0 is fully closed in.
//   - Curvature (grey 0.5 flat, lighter convex, darker hollow): two sources added. Smooth bends: at each corner of the
//     detailed model (corners joined by place) the umbrella vector (the mean of its neighbours across smooth edges
//     minus the corner, the discrete Laplacian) taken along the corner's facing and divided by half the mean squared
//     edge length is about one over the bend radius (Meyer, Desbrun, Schroeder and Barr, "Discrete Differential-
//     Geometry Operators for Triangulated 2-Manifolds", 2003, in a simpler uniform-weight form); it is read between the
//     corners and scaled by `edgeWidth`. Hard edges (faces meeting at 30 degrees or more): a band `edgeWidth` wide
//     on each side, full strength at the edge and fading to nothing, lighter on an outside edge and darker in an
//     inside corner, so a box's edges wear and its inside corners gather dirt.
//   - Thickness (black thin, white `thicknessRange` or thicker): rays from just under the surface into the model (a
//     cosine-weighted cone around the inward facing), the mean distance to the far side (a miss counts as the range).
//   - Part ID: each part (Mesh::triPart) in its own flat colour (hues a golden-ratio step apart); no part is black.
//   - Height: the grey is the place from the model's lowest point (black) to its highest (white).
//   - Empty texels next to filled ones are filled outward a few rings (dilation) so filtering does not pull in the
//     background colour at the seams.
// Our own code and names.
#include "okay/Graphics/Image.hpp"
#include "okay/Render/Mesh.hpp"
#include <string>
#include <vector>

namespace okay::modeling {

enum BakeMap : unsigned {
    BakeNormal = 1u, BakeDisplacement = 2u, BakeAO = 4u,
    BakeCurvature = 8u, BakeThickness = 16u, BakePartIds = 32u, BakeHeight = 64u,
};

struct BakeOptions {
    int   size = 256;           ///< the pictures are size x size texels (16 to 2048)
    int   aoRays = 32;          ///< rays per texel or vertex for AO (4 to 256)
    float aoDistance = 0.0f;    ///< how far a ray looks for something in the way, in units (0 = a quarter of the model's size)
    float cage = 0.0f;          ///< how far outside the low surface the detail rays start, in units (0 = 3% of the size)
    int   dilate = 4;           ///< rings of empty texels filled around the used ones (0 to 32)
    float edgeWidth = 0.0f;     ///< curvature: how wide the band along a hard edge is, in units (0 = 2% of the size)
    float thicknessRange = 0.0f;///< thickness: the distance that is white, in units (0 = a quarter of the size)
};

/// What each used texel of a bake stands on, for building pictures from it (layered materials). Arrays have
/// size * size entries, row 0 the top of the picture; only texels with `used` set mean anything.
struct BakeTexels {
    int size = 0;
    std::vector<char>  used;
    std::vector<Vec3>  position;  ///< on the detailed surface (the low one where no ray hit), model space
    std::vector<Vec3>  facing;    ///< the detailed surface's facing there, model space
    std::vector<Vec3>  tangent, bitangent, lowFacing;   ///< the low model's tangent frame (picture u, v, out)
    std::vector<float> ao;        ///< 1 open .. 0 closed in (1 when ao was not asked for)
    std::vector<float> curvature; ///< -1 hollow .. 0 flat .. 1 convex (0 when not asked for)
    std::vector<float> thickness; ///< 0 thin .. 1 thick (1 when not asked for)
    std::vector<int>   part;      ///< part id (-1 none)
    std::vector<int>   lowTri;    ///< the low model's triangle the texel lies on
};

struct BakeResult {
    bool ok = false;
    std::string error;          ///< plain words when !ok
    Image normal, displacement, ao;   ///< the maps asked for (empty otherwise)
    Image curvature, thickness, partIds, height;
    float displacementRange = 0.0f;   ///< units that 0 and 1 in the displacement map stand for (+/- range)
    int   texelsUsed = 0;       ///< texels that lie on the model
    int   texelsMissed = 0;     ///< of those, texels whose detail ray hit nothing (they keep the low model's own facing)
    float meanAO = 1.0f;        ///< average AO over the used texels
};

/// Bake `what` (BakeMap bits) for `low` from `high` (null = `low` itself; then normal and displacement are flat).
/// `low` needs a picture wrap (per-vertex `uvs` or `cornerUVs`); `ok` is false with a reason otherwise.
/// With `texels`, what each texel stands on is also written there.
BakeResult BakeTextures(const Mesh& low, const Mesh* high, unsigned what, const BakeOptions& opt = BakeOptions(),
                        BakeTexels* texels = nullptr);

/// The colour a part id gets in a part-ID map (black for -1).
Color PartIdColour(int part);

/// Fill empty texels of `img` from their filled neighbours (`used` marks the filled ones), `rings` times.
void DilateTexels(Image& img, std::vector<char>& used, int rings);

/// Ambient occlusion per vertex, written to `m.vertexColors` as grey (multiplied with `tint`). `occluders` are extra
/// models in the same space that cast shade (a floor, a wall); the model always shades itself. Returns the average AO.
float BakeVertexAO(Mesh& m, int rays = 32, float distance = 0.0f, const std::vector<const Mesh*>& occluders = {},
                   const Color& tint = Color{1, 1, 1, 1});

} // namespace okay::modeling
