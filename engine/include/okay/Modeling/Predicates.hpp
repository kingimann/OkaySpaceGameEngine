#pragma once
// Predicates.hpp: geometric tests whose answer is always right, never a rounding accident.
//
// "Which side of the plane through a, b, c is d on?" decides how the exact mesh boolean (Boolean.hpp) cuts faces. In
// plain floating point a point very near the plane can get the wrong answer, and two tests that should agree can
// disagree, which tears a mesh. These tests first try the fast floating-point answer, and when it is too close to
// call they work the value out exactly with sums of doubles that never round ("expansions").
//
// Written from: J. R. Shewchuk, "Adaptive Precision Floating-Point Arithmetic and Fast Robust Geometric Predicates",
// Discrete & Computational Geometry 18 (1997): the error-free sum and product of two doubles, sums of expansions, and
// the error bound that says when the quick answer can be trusted. Ties (a point exactly on a plane) are broken by a
// symbolic push of each point along its own direction by an amount too small to measure (the idea of H. Edelsbrunner
// and E. P. Mücke, "Simulation of Simplicity", ACM Transactions on Graphics 9 (1990)), worked out exactly as a
// polynomial in that small amount. Our own code and layout; no other library's code was used.
#include <array>

namespace okay::modeling::exact {

using Point3 = std::array<double, 3>;
using Point2 = std::array<double, 2>;

/// The sign (+1, 0, -1) of the determinant |a-c, b-c| : +1 when a, b, c turn counter-clockwise. Always exact.
int Orient2d(const Point2& a, const Point2& b, const Point2& c);
/// The same as a plain double (only the sign is exact; the size is the floating-point value).
double Orient2dValue(const Point2& a, const Point2& b, const Point2& c);

/// The sign (+1, 0, -1) of det[a-d, b-d, c-d]: +1 when d is behind the plane through a, b, c (on the side away from
/// the normal (b-a) x (c-a)). Always exact.
int Orient3d(const Point3& a, const Point3& b, const Point3& c, const Point3& d);

/// The same test with every point moved by eps * its own direction (pa + eps*da ...), eps a positive amount smaller than
/// any that could be measured. The determinant is then a polynomial in eps; `coef` gets its four coefficients as
/// doubles (coefficient k is exact zero when it is zero, otherwise a close double) and `order` the first one that is
/// not zero. Returns that coefficient's sign, which is the side for every small enough eps. Only when the
/// directions cannot break the tie (every coefficient is zero) does it return 0 (order = 4).
int Orient3dPushed(const Point3& a, const Point3& b, const Point3& c, const Point3& d,
                   const Point3& da, const Point3& db, const Point3& dc, const Point3& dd,
                   double coef[4] = nullptr, int* order = nullptr);

} // namespace okay::modeling::exact
