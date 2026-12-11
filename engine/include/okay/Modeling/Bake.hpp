#pragma once
// Baking: surface detail and shadowing written into pictures or vertex colours, so a low-poly model can look like a
// detailed one. Software only (no GPU), the same answer on every machine for the same input.
//
//   BakeTextures       normal map (tangent space), displacement map and ambient occlusion (AO) map in the low model's
//                      picture wrap (its UVs), taken from a detailed model (or from the low model itself for AO)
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
//   - Empty texels next to filled ones are filled outward a few rings (dilation) so filtering does not pull in the
//     background colour at the seams.
// Our own code and names.
#include "okay/Graphics/Image.hpp"
#include "okay/Render/Mesh.hpp"
#include <string>

namespace okay::modeling {

enum BakeMap : unsigned { BakeNormal = 1u, BakeDisplacement = 2u, BakeAO = 4u };

struct BakeOptions {
    int   size = 256;           ///< the pictures are size x size texels (16 to 2048)
    int   aoRays = 32;          ///< rays per texel or vertex for AO (4 to 256)
    float aoDistance = 0.0f;    ///< how far a ray looks for something in the way, in units (0 = a quarter of the model's size)
    float cage = 0.0f;          ///< how far outside the low surface the detail rays start, in units (0 = 3% of the size)
    int   dilate = 4;           ///< rings of empty texels filled around the used ones (0 to 32)
};

struct BakeResult {
    bool ok = false;
    std::string error;          ///< plain words when !ok
    Image normal, displacement, ao;   ///< the maps asked for (empty otherwise)
    float displacementRange = 0.0f;   ///< units that 0 and 1 in the displacement map stand for (+/- range)
    int   texelsUsed = 0;       ///< texels that lie on the model
    int   texelsMissed = 0;     ///< of those, texels whose detail ray hit nothing (they keep the low model's own facing)
    float meanAO = 1.0f;        ///< average AO over the used texels
};

/// Bake `what` (BakeMap bits) for `low` from `high` (null = `low` itself; then normal and displacement are flat).
/// `low` needs a picture wrap (per-vertex `uvs` or `cornerUVs`); `ok` is false with a reason otherwise.
BakeResult BakeTextures(const Mesh& low, const Mesh* high, unsigned what, const BakeOptions& opt = BakeOptions());

/// Ambient occlusion per vertex, written to `m.vertexColors` as grey (multiplied with `tint`). `occluders` are extra
/// models in the same space that cast shade (a floor, a wall); the model always shades itself. Returns the average AO.
float BakeVertexAO(Mesh& m, int rays = 32, float distance = 0.0f, const std::vector<const Mesh*>& occluders = {},
                   const Color& tint = Color{1, 1, 1, 1});

} // namespace okay::modeling
