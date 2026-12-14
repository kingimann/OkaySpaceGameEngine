#pragma once
// Sculpt: brush strokes on a dense model. One stroke is a path of points; dabs are laid along it every `spacing`
// radii, and each dab moves the corners within the brush radius, weighted by a falloff curve, a strength and a mask.
// It is THE sculpt engine: Mesh::SculptBrush (the editor's sculpt mode, one dab) and the ModelOps "sculpt" row both
// call it.
//
//  - Copies of one point (split for UVs or at a pole) are one group and move together, so the surface never tears.
//  - A uniform grid of the groups (cells one radius wide) finds the corners under a dab without walking the whole
//    model, so a stroke of many dabs on a model of millions of triangles stays fast (the grid is built once per stroke).
//  - Symmetry: the mirrored stroke across the plane x = 0 (or y = 0, z = 0) is applied with it; each corner takes the
//    stroke on its own side and corners on the plane the average of the two, so a symmetric model stays symmetric.
//  - Mask: Mesh::sculptMask (0 = free, 1 = held) scales every brush down; the Mask brush paints it.
//  - Dynamic detail (dynamic topology): with `detail` above 0, before each dab the edges under the brush longer than
//    `detail` are split at their middle and those shorter than 0.4 x `detail` are collapsed, so detail is added only
//    where the brush works. The model is welded into one corner per point first, so its picture wrap (UVs) is not kept.
//
// Written for this project from general descriptions of digital sculpting: a brush as a radial falloff around a point
// on the surface, dabs spaced along a stroke, a plane fitted to the corners under the brush (their mean position and
// mean facing) for the flatten / clay / draw brushes, a Laplacian step (move toward the mean of the neighbours) for
// smooth; and for dynamic detail, the general idea of splitting long edges at their middle and collapsing short ones
// with a link-condition check (only collapse an edge whose two ends share exactly the two corners across it, so the
// surface stays a manifold) and a check that no triangle turns over. No other program's code or names were used.
#include "okay/Graphics/Image.hpp"
#include "okay/Math/Vec3.hpp"
#include "okay/Render/Mesh.hpp"
#include <string>
#include <vector>

namespace okay::modeling {

/// The brushes. The numbers of the first five are frozen: Mesh::SculptBrush's `mode` (0 grab ... 4 pinch).
enum class SculptBrushKind {
    Grab = 0,     ///< push along `dir` by strength x weight (units)
    Inflate = 1,  ///< push along each corner's own facing by strength x weight (units; minus shrinks)
    Smooth = 2,   ///< move toward the mean of the neighbours by strength x weight of the way (0..1)
    Flatten = 3,  ///< press onto the plane fitted under the brush, strength x weight of the way (0..1)
    Pinch = 4,    ///< draw toward the brush centre, strength x weight of the way (0..1)
    Draw = 5,     ///< push out along the facing of the area under the brush by strength x weight (units; minus digs in)
    Clay = 6,     ///< build up to a plane `strength` units above the area under the brush (only corners below it move)
    Crease = 7,   ///< cut a groove: pull in toward the brush centre line and push in by strength x weight (units)
    Layer = 8,    ///< raise to a fixed height of `strength` units over where the stroke started (overlapping dabs do not add up)
    Mask = 9,     ///< paint the mask: plus holds the corners (up to 1), minus frees them (down to 0); nothing moves
};
/// Lower-case word of a brush ("grab" ... "mask"), and back (-1 when unknown).
const char* SculptBrushWord(SculptBrushKind k);
int SculptBrushFromWord(const std::string& word);

/// How the weight falls off from the middle (1) to the radius (0). t = 1 - distance / radius.
enum class SculptFalloff {
    Smooth = 0,    ///< t^2 (3 - 2t): soft both ends (the default, and what Mesh::BrushFalloff gives)
    Linear = 1,    ///< t
    Sharp = 2,     ///< t^2: a point in the middle
    Root = 3,      ///< sqrt(t): broad and full
    Sphere = 4,    ///< sqrt(1 - (distance / radius)^2): a round dome
    Constant = 5,  ///< 1 everywhere inside
};
const char* SculptFalloffWord(SculptFalloff f);
int SculptFalloffFromWord(const std::string& word);
/// The weight at `distance` from the middle of a brush of `radius` (0 at or past the radius).
float SculptWeight(SculptFalloff f, float distance, float radius);

/// How a stroke's points are put on the surface before the stroke, so a point given roughly (in front of a face, beside
/// a trunk) lands where it was meant to.
enum class SculptSnap {
    Off = 0,       ///< the points are used as given
    Nearest = 1,   ///< each point moves to the nearest corner of the model
    AlongX = 2,    ///< along the x direction through the point (the surface hit nearest the point, either way)
    AlongY = 3,    ///< along y
    AlongZ = 4,    ///< along z (a point in front of a face lands on the face straight behind it)
    ToAxis = 5,    ///< along the line from the point to the up (y) axis at its height: a ring round a trunk lands on the bark
};
/// "off", "nearest", "along_x", "along_y", "along_z", "toward_axis", and back (-1 when unknown).
const char* SculptSnapWord(SculptSnap s);
int SculptSnapFromWord(const std::string& word);

struct SculptStrokeOptions {
    SculptBrushKind brush = SculptBrushKind::Draw;
    SculptFalloff falloff = SculptFalloff::Smooth;
    float radius = 0.25f;                 ///< in the model's own units
    float strength = 0.05f;               ///< per dab; units or a share, see the brush
    Vec3 dir{0, 1, 0};                    ///< Grab only: the push direction
    float spacing = 0.25f;                ///< distance between dabs along the path, as a share of the radius (0.01..4)
    int symmetryAxis = -1;                ///< -1 none, 0 mirror across x = 0, 1 across y = 0, 2 across z = 0
    bool useMask = true;                  ///< scale the brushes by (1 - mask)
    float detail = 0.0f;                  ///< above 0: dynamic detail, the longest edge left under the brush (units)
    bool refreshNormals = true;           ///< recompute the smooth normals at the end (Mesh::ComputeSmoothNormals)
    SculptSnap snap = SculptSnap::Off;    ///< put every path point on the surface first (see SculptSnap)
};

struct SculptStrokeReport {
    bool ok = false;
    std::string message;                  ///< a plain sentence
    int dabs = 0;
    int moved = 0;                        ///< corners that moved (or, for the Mask brush, whose mask changed)
    int split = 0, collapsed = 0;         ///< dynamic detail: edges split and collapsed
    int trianglesBefore = 0, trianglesAfter = 0;
    double setupSeconds = 0, dabSeconds = 0, totalSeconds = 0;
};

/// One stroke along `path` (one point = one dab). The mesh is changed in place. A NaN in any number, a radius of 0
/// or less, an empty path or an empty mesh changes nothing (ok = false and the reason). Dynamic detail is refused
/// (nothing changed) when it would pass Mesh::kMaxDetailTriangles.
SculptStrokeReport SculptStroke(Mesh& m, const std::vector<Vec3>& path, const SculptStrokeOptions& opt);

/// A panel line (hard-surface detail): a groove `width` wide and `depth` deep where the surface crosses the plane
/// across `axis` (0 x, 1 y, 2 z) at `position`, pressed in along each corner's facing with a round profile
/// (sqrt(1 - u^2) of the distance u across, in widths). Needs a model dense enough to hold it (subdivide first).
/// Returns how many corners moved.
int SculptPanelLine(Mesh& m, int axis, float position, float depth, float width);

/// Detail from a height picture: every corner moves along its facing by `amount` x (grey - `mid`), the grey (0..1, the
/// mean of red, green and blue) read from `height` at the corner's picture-wrap position (UV; bilinear). Copies of one
/// point (a UV seam) take the mean of their readings so the surface does not tear. Needs a picture wrap and a model
/// dense enough to show the picture (subdivide first). Returns how many corners moved (0: no UVs or no picture).
int SculptDisplaceImage(Mesh& m, const Image& height, float amount, float mid = 0.5f);

/// Mask helpers on Mesh::sculptMask: clear it, invert it, or hold every corner whose facing is within `degrees` of `dir`.
/// Return how many corners are held (mask above 0.5) afterwards.
int SculptMaskClear(Mesh& m);
int SculptMaskInvert(Mesh& m);
int SculptMaskByFacing(Mesh& m, const Vec3& dir, float degrees);

} // namespace okay::modeling
