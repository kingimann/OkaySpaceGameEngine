#pragma once
// Curves and the surfaces made from them (NURBS-lite): Bezier curves through points, exact rational arcs and conics, curve
// edits (round a corner, offset, mirror, even spacing), and surfaces as our Mesh with four-sided faces, UVs from the curve
// parameters and a part id: a pipe, a ribbon, a profile swept along a path (twist and a scale curve), a loft through
// sections, a revolve with limits, a four-curve Coons patch and a skin over a stick skeleton.
// Written from: the cubic Bezier form; the B-spline and rational (NURBS) curve definitions and the de Boor evaluation as
// published by Piegl and Tiller ("The NURBS Book", 2nd ed., 1997: rational quadratic circle arcs with middle weight
// cos(half the angle), conics by their middle weight); the double reflection method for rotation-minimizing frames (Wang,
// Juttler, Zheng and Liu, "Computation of Rotation Minimizing Frames", ACM TOG 2008); the bilinearly blended Coons patch
// (Coons 1967, as in any CAGD text). Our own code and names; no other project's code.
#include "okay/Math/Vec2.hpp"
#include "okay/Math/Vec3.hpp"
#include "okay/Render/Mesh.hpp"
#include <string>
#include <utility>
#include <vector>

namespace okay::modeling {

/// One control point. The handles are offsets from the point (the curve leaves along `outH` and arrives along `inH`).
struct CurvePoint {
    Vec3 p{0, 0, 0};
    Vec3 inH{0, 0, 0}, outH{0, 0, 0};
};
struct BezierCurve {
    std::vector<CurvePoint> pts;
    bool closed = false;
    int Spans() const { return pts.size() < 2 ? 0 : (int)pts.size() - (closed ? 0 : 1); }
};

/// A smooth curve through `points` (handles set from the neighbours, Catmull-Rom style; `tension` 0.5 is the usual look,
/// 0 makes straight segments).
BezierCurve CurveThrough(const std::vector<Vec3>& points, bool closed = false, float tension = 0.5f);
/// Recompute every handle of the curve the same way (after the points moved).
void SmoothHandles(BezierCurve& c, float tension = 0.5f);

/// Points along the curve: `perSpan` samples per span (clamped 1..256), the end points included; a closed curve does not
/// repeat its first point. Fewer than two control points give nothing.
std::vector<Vec3> SampleCurve(const BezierCurve& c, int perSpan);
/// Length of the sampled curve.
float CurveLength(const BezierCurve& c, int perSpan = 16);

/// A round pipe along the curve (`sides` 3..64). Open curves get end caps when `caps` is set. Empty on bad input.
Mesh CurvePipe(const BezierCurve& c, float radius, int sides = 12, int perSpan = 8, bool caps = true);
/// Any 2D `profile` (x across, y up from the curve) swept along it; `closedProfile` joins the last profile point to the first.
/// `scaleEnd` scales the profile linearly along the curve (1 = no taper). Open curves with a closed profile get caps.
Mesh CurveSweep(const BezierCurve& c, const std::vector<Vec2>& profile, bool closedProfile, int perSpan = 8, float scaleEnd = 1.0f, bool caps = true);
/// A flat strip `width` wide following the curve (it faces up where the curve runs along X).
/// `bothSides` adds the same strip facing the other way, so it shows from above and below (a flat sheet has no inside).
Mesh CurveRibbon(const BezierCurve& c, float width, int perSpan = 8, bool bothSides = false);

// ---- Rational curves (NURBS-lite) ----------------------------------------------------------------------------------------

/// A rational B-spline curve: `degree` 1..3, control points with a weight each (above 0), and a clamped knot list of
/// ctrl.size() + degree + 1 non-decreasing numbers. Weights of 1 give a plain B-spline; a rational quadratic draws exact
/// circle arcs and conics.
struct RationalCurve {
    int degree = 2;
    std::vector<Vec3> ctrl;
    std::vector<float> weights;
    std::vector<float> knots;
    bool closed = false;   ///< the last point equals the first (a full circle): sampling does not repeat it
    bool Valid() const;
    float Start() const { return knots.empty() ? 0.0f : knots[(std::size_t)degree]; }
    float End() const { return knots.empty() ? 0.0f : knots[knots.size() - 1 - (std::size_t)degree]; }
};
/// The point at parameter `u` (held to Start..End), by de Boor's steps on the weighted (homogeneous) points.
Vec3 CurvePointAt(const RationalCurve& c, float u);
/// `samples` + 1 points evenly spread in the parameter (a closed curve drops the repeated last one). Empty when invalid.
std::vector<Vec3> SampleRational(const RationalCurve& c, int samples);
/// An exact circle arc: centre + radius * (cos a * xAxis + sin a * yAxis) for a from `fromDeg` to `toDeg` (any sweep up
/// to a full turn; xAxis and yAxis are made unit and square to each other). Built from rational quadratic pieces of at
/// most 90 degrees each. Empty (invalid) for a radius of 0 or less, a zero sweep or bad axes.
RationalCurve ArcCurve(const Vec3& centre, float radius, float fromDeg, float toDeg, const Vec3& xAxis = Vec3{1, 0, 0},
                       const Vec3& yAxis = Vec3{0, 0, 1});
/// A conic through `a` and `b` pulled toward `apex` by its middle `weight`: under 1 an ellipse arc, 1 a parabola, over 1 a
/// hyperbola. Invalid for a weight of 0 or less.
RationalCurve ConicCurve(const Vec3& a, const Vec3& apex, const Vec3& b, float weight);
/// The Bezier curve as a rational cubic (weights 1, every inner knot three times), so both kinds sample the same way.
RationalCurve AsRational(const BezierCurve& c);

// ---- Curve edits on point lists ------------------------------------------------------------------------------------------

/// Round corner `corner` of the point list with an exact arc of `radius` (`segments` 1..64 pieces). A radius that does
/// not fit (the arc would pass the middle of a side) is cut down and `usedRadius` gets the one used. False (points
/// unchanged) for a corner that is an end of an open list, a straight or folded-back corner, or bad numbers.
bool FilletCorner(std::vector<Vec3>& pts, int corner, float radius, int segments, bool closed, float* usedRadius = nullptr,
                  std::string* error = nullptr);
/// The list moved sideways by `distance` in the plane square to `normal` (positive: to the left going along, seen from
/// the normal's tip), each corner on the mitre so both sides stay `distance` away. Corners sharper than about 10 degrees
/// are held to four times the distance. Empty for fewer than two points.
std::vector<Vec3> OffsetPoints(const std::vector<Vec3>& pts, float distance, const Vec3& normal, bool closed);
/// The list mirrored across the plane `axis` (0 X, 1 Y, 2 Z) = `at`.
std::vector<Vec3> MirrorPoints(const std::vector<Vec3>& pts, int axis, float at = 0.0f);
/// `count` points evenly spaced by length along the list (an open list keeps both ends; a closed one starts at its first
/// point and does not repeat it). Empty for fewer than two points or a count under 2.
std::vector<Vec3> EvenPoints(const std::vector<Vec3>& pts, int count, bool closed);

// ---- Frames along a path -------------------------------------------------------------------------------------------------

/// Rotation-minimizing frames along points by double reflection (Wang et al. 2008): tangent t, normal n and side b at
/// each point. The first normal is square to the first tangent, toward +Y where it can be (else +X), or `firstNormal`
/// when given. On a closed path the twist left over where the ends meet is spread evenly along it, so the seam matches.
struct PathFrames { std::vector<Vec3> t, n, b; };
PathFrames FramesAlong(const std::vector<Vec3>& p, bool closed, const Vec3* firstNormal = nullptr);

// ---- Surfaces from curves ------------------------------------------------------------------------------------------------

/// What every surface maker shares.
struct SurfaceOptions {
    bool caps = true;            ///< close the open ends of closed sections with flat faces (a bottle's bottom and top)
    std::string part;            ///< the part name on every face (Mesh::triPart); empty = none
};

/// A surface through `sections` (each a list of points; all the same count). `closedSection`: each section is a loop;
/// `closedAlong`: the last section joins the first (a torus). Faces are four-sided (two triangles each), UVs run u along
/// a section by length and v across the sections by length, and caps close the two end sections when they are loops.
/// The faces point out of a closed result. Empty for fewer than two sections, sections of different counts or bad points.
Mesh GridSurface(const std::vector<std::vector<Vec3>>& sections, bool closedSection, bool closedAlong, const SurfaceOptions& opt = {});

/// Loft: a surface through the sections in order. The sections are first brought to one point count (`points` 3..512,
/// spaced evenly by length; 0 = the largest count given), and a closed section starts at the point nearest the previous
/// section's start so the surface does not twist. `smooth` > 0 adds that many in-between rings per gap on a smooth curve
/// (Catmull-Rom through the matched points) instead of straight runs.
Mesh Loft(const std::vector<std::vector<Vec3>>& sections, bool closedSection, bool closedAlong, int points = 0, int smooth = 0,
          const SurfaceOptions& opt = {});

/// Sweep: a 2D `profile` (x across, y up from the path) carried along `path` by rotation-minimizing frames. `twistDeg`
/// turns the profile by that much from start to end; `scales` (one or more factors, spread evenly from start to end and
/// blended in between) sizes it along the way. Caps close a loop profile on an open path.
Mesh SweepAlong(const std::vector<Vec3>& path, bool closedPath, const std::vector<Vec2>& profile, bool closedProfile,
                float twistDeg = 0.0f, const std::vector<float>& scales = {}, const SurfaceOptions& opt = {});

/// Revolve: a 2D `profile` ([distance from the axis, height]) turned about the Y axis from `fromDeg` to `toDeg` in
/// `sides` steps (3..256). A full turn closes round; a part turn gets flat faces on its two cut sides when `opt.caps` and
/// the profile reaches the axis or is a loop (`closedProfile`). Points on the axis are shared, so the tip of a vase or a
/// dome has no hole.
Mesh Revolve(const std::vector<Vec2>& profile, bool closedProfile, int sides, float fromDeg = 0.0f, float toDeg = 360.0f,
             const SurfaceOptions& opt = {});

/// Coons patch: the bilinearly blended surface bounded by four curves. `bottom` and `top` run the same way (u), `left`
/// and `right` run from bottom to top (v); their ends must meet (within 1% of the patch size). Each is first spaced
/// evenly to `nu` + 1 or `nv` + 1 points. The result interpolates all four curves. `bothSides` adds the back faces (a
/// flat sheet has no inside).
Mesh CoonsPatch(const std::vector<Vec3>& bottom, const std::vector<Vec3>& top, const std::vector<Vec3>& left,
                const std::vector<Vec3>& right, int nu, int nv, bool bothSides = false, std::string* error = nullptr,
                const SurfaceOptions& opt = {});

/// A stick skeleton: joints with a radius each, and bones between two joints.
struct StickSkeleton {
    std::vector<Vec3> joints;
    std::vector<float> radii;            ///< one per joint
    std::vector<std::pair<int, int>> bones;
    std::vector<std::string> names;      ///< optional: a name per joint, used for the part of the chain it starts
};
/// Skin: a closed tube over every chain of the skeleton (a chain runs between joints that are not simple two-bone
/// joints), its radius blended between the joints' radii, rounded ends (half a sphere's worth of rings), `sides` 3..64
/// around and `perBone` rings per bone. Each chain is its own closed shell and its own part ("<part>/<n>", or the
/// starting joint's name). Chains meet by overlapping at branch joints (join them with a boolean or a block rebuild for
/// one shell). Empty with `error` for a bone that names a missing joint, a radius of 0 or less or a skeleton of no bones.
Mesh SkinSticks(const StickSkeleton& s, int sides = 12, int perBone = 4, std::string* error = nullptr, const SurfaceOptions& opt = {});

/// The enclosed volume of a closed mesh (divergence theorem over its triangles; negative when it faces inward).
float ClosedVolume(const Mesh& m);

} // namespace okay::modeling
