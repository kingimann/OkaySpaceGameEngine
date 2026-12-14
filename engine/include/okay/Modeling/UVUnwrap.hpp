#pragma once
// UV unwrapping on a PolyMesh: flatten the surface into texture space so a
// texture lands on it without stretching.
//
//   Unwrap()          Least Squares Conformal Maps (Lévy et al. 2002): each
//                     island (faces joined by edges that aren't seams) is
//                     flattened keeping angles as true as possible, then all
//                     islands are scaled to the same texel density and packed
//                     into the 0..1 square. Only a disc lies flat: a closed
//                     part (a sphere) is first cut along the shortest path
//                     between its two farthest points, and a part with more
//                     than one border (a tube's two rims, a hole) gets its
//                     borders joined by shortest paths. Those cuts are marked
//                     as seams.
//   MarkSeamsByAngle  seams on every edge whose faces meet sharper than an
//                     angle (Smart Unwrap = this, then Unwrap).
//   PackUVIslands     re-pack existing UV islands (faces joined by edges with
//                     the same UVs on both sides) without re-flattening them.
//   MarkSeamsByPlace  seams where a person rarely looks and where the surface
//                     changes anyway: between parts (PolyFace::part) and
//                     material slots, along sharp and creased edges. The cuts
//                     the unwrapper adds itself (closing a part, joining a
//                     tube's rims) run along the hidden sides: their path
//                     costs more on faces that face up or to the front.
//
// Packing (Unwrap and PackUVIslands): each island is turned to its smallest
// box, the islands of one part are packed into a block of their own, and the
// blocks are packed into the square; an island is stood up (turned a quarter)
// when that fits the shelf it goes on. Shelf packing with a search over shelf
// widths; the idea of packing charts by their boxes is Sander et al., "Texture
// Mapping Progressive Meshes" (2001), the code our own.
//
// Faces are given by index; an empty list means every face. UVs are written
// per face corner (PolyFace::uvs), so seams split them.
#include "okay/Math/Vec2.hpp"
#include "okay/Modeling/PolyMesh.hpp"
#include <vector>

namespace okay::modeling {

struct UnwrapOptions {
    float margin = 0.02f;   ///< gap between packed islands, as a fraction of the UV square
    bool  pack = true;      ///< false: islands keep their solved place and scale
    bool  cutClosed = true; ///< cut parts that aren't discs open along shortest paths (marked as seams)
    /// Cuts the unwrapper adds run along the hidden sides: an edge's length counts up to 3x more on faces that
    /// face away from `hiddenDown` and `hiddenBack` (local axes: down and back, the views' convention).
    bool  hiddenCuts = true;
    Vec3  hiddenDown{0, -1, 0};
    Vec3  hiddenBack{0, 0, -1};
    /// An island whose texel density (picture area per surface area) varies more than this (weighted coefficient
    /// of variation) is split in two by facing and flattened again, up to 3 times deep. 0 = never split.
    float maxDensitySpread = 0.25f;
    bool  groupByPart = true; ///< pack each part's islands into one block
};

struct SeamOptions {
    bool  byPart = true;          ///< between faces of different parts (PolyFace::part)
    bool  bySlot = true;          ///< between faces of different material slots
    float sharpDegrees = 60.0f;   ///< along edges whose faces meet at this angle or sharper (0 = off)
    bool  creased = true;         ///< along creased edges (PolyMesh::creases)
};

struct SeamReport {
    int part = 0, slot = 0, sharp = 0, creased = 0;   ///< seams added for each reason (an edge counts once, first reason)
    int Total() const { return part + slot + sharp + creased; }
};

struct UnwrapReport {
    int islands = 0;        ///< islands flattened
    int openedClosed = 0;   ///< parts that weren't discs and were cut open
    int projected = 0;      ///< islands the solver couldn't flatten, given a planar projection instead
    int seamsAdded = 0;     ///< seam edges added by cutting closed parts
    int split = 0;          ///< islands split in two because their texel density was too uneven
    int rotated = 0;        ///< islands stood up a quarter turn to fit their shelf
};

/// How even a picture wrap is: the share of triangles whose wrap stretches one way more than `limit` times the
/// other (anisotropy, Sander et al. 2001), and the spread (area-weighted coefficient of variation) of the texel
/// density sqrt(picture area / surface area). Faces with no UVs are skipped.
struct UVQuality {
    int   triangles = 0;
    int   stretched = 0;
    float densitySpread = 0.0f;
    float StretchShare() const { return triangles ? (float)stretched / (float)triangles : 0.0f; }
};
UVQuality MeasureUVQuality(const PolyMesh& pm, const std::vector<int>& faces = {}, float limit = 4.0f);

/// Mark seams by place (see MarkSeamsByPlace above) on edges between two of `faces` (all when empty).
SeamReport MarkSeamsByPlace(PolyMesh& pm, const SeamOptions& opt = SeamOptions(), const std::vector<int>& faces = {});

/// Faces joined across edges that are neither seams nor borders.
std::vector<std::vector<int>> SeamIslands(const PolyMesh& pm, const std::vector<int>& faces = {});
/// Faces joined across edges whose two sides have the same UVs.
std::vector<std::vector<int>> UVIslands(const PolyMesh& pm, const std::vector<int>& faces = {});

/// Flatten `faces` (all when empty) with LSCM. False when there was nothing to unwrap.
bool Unwrap(PolyMesh& pm, const std::vector<int>& faces = {}, const UnwrapOptions& opt = UnwrapOptions(),
            UnwrapReport* report = nullptr);

/// Mark a seam on every edge (between two of `faces`) whose faces meet at
/// `degrees` or sharper. Returns how many seams were added.
int MarkSeamsByAngle(PolyMesh& pm, float degrees, const std::vector<int>& faces = {});

/// Pack the UV islands of `faces` into the 0..1 square. `rescale` first gives
/// every island the same texel density (UV area in proportion to surface area). `byPart` packs each part's islands
/// into one block.
void PackUVIslands(PolyMesh& pm, const std::vector<int>& faces = {}, float margin = 0.02f, bool rescale = false, bool byPart = true);

/// Angle distortion of the UVs of `faces`: the mean absolute difference, in
/// degrees, between each triangle corner's angle on the surface and in UV.
/// 0 = perfectly conformal.
float UVAngleDistortion(const PolyMesh& pm, const std::vector<int>& faces = {});

} // namespace okay::modeling
