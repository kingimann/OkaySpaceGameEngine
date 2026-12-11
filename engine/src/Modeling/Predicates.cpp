// Predicates.cpp: exact orientation tests (see Predicates.hpp for what they answer and where the method comes from).
//
// An "expansion" is a list of doubles, smallest first, whose exact sum is the value: no two of them overlap, so the
// last one has the sign of the whole. Two doubles are added or multiplied with no rounding by keeping the rounding
// error as a second double (the error-free sum and product of Shewchuk 1997, section 2). Everything here is our own
// code written from that paper's descriptions.
#include "okay/Modeling/Predicates.hpp"
#include <cmath>
#include <vector>

namespace okay::modeling::exact {
namespace {

using Exp = std::vector<double>;

inline void TwoSum(double a, double b, double& x, double& y) {
    x = a + b;
    const double bv = x - a, av = x - bv;
    y = (a - av) + (b - bv);
}
inline void TwoDiff(double a, double b, double& x, double& y) {
    x = a - b;
    const double bv = a - x, av = x + bv;
    y = (a - av) + (bv - b);
}
// Split a double into two halves of 26 bits each, so their products are exact (Dekker's split).
inline void HalveBits(double a, double& hi, double& lo) {
    const double c = 134217729.0 * a;   // 2^27 + 1
    const double big = c - a;
    hi = c - big;
    lo = a - hi;
}
inline void TwoProduct(double a, double b, double& x, double& y) {
    x = a * b;
    double ah, al, bh, bl;
    HalveBits(a, ah, al);
    HalveBits(b, bh, bl);
    const double e1 = x - ah * bh, e2 = e1 - al * bh, e3 = e2 - ah * bl;
    y = al * bl - e3;
}

// e + b, keeping e's order and dropping zero parts.
Exp Grow(const Exp& e, double b) {
    Exp h;
    h.reserve(e.size() + 1);
    double q = b;
    for (double ei : e) {
        double s, r;
        TwoSum(q, ei, s, r);
        if (r != 0.0) h.push_back(r);
        q = s;
    }
    if (q != 0.0 || h.empty()) h.push_back(q);
    return h;
}
Exp Add(const Exp& e, const Exp& f) {
    Exp h = e;
    for (double fi : f) h = Grow(h, fi);
    return h;
}
Exp Neg(Exp e) {
    for (double& x : e) x = -x;
    return e;
}
Exp Sub(const Exp& e, const Exp& f) { return Add(e, Neg(f)); }
Exp Scale(const Exp& e, double b) {
    Exp h;
    if (e.empty() || b == 0.0) return Exp{0.0};
    h.reserve(e.size() * 2);
    double q, r;
    TwoProduct(e[0], b, q, r);
    if (r != 0.0) h.push_back(r);
    for (std::size_t i = 1; i < e.size(); ++i) {
        double p, pr;
        TwoProduct(e[i], b, p, pr);
        double s, sr;
        TwoSum(q, pr, s, sr);
        if (sr != 0.0) h.push_back(sr);
        double t, tr;
        TwoSum(p, s, t, tr);
        if (tr != 0.0) h.push_back(tr);
        q = t;
    }
    if (q != 0.0 || h.empty()) h.push_back(q);
    return h;
}
Exp Mul(const Exp& e, const Exp& f) {
    Exp h{0.0};
    for (double fi : f) h = Add(h, Scale(e, fi));
    return h;
}
int SignOf(const Exp& e) {
    for (std::size_t i = e.size(); i-- > 0;)
        if (e[i] != 0.0) return e[i] > 0 ? 1 : -1;
    return 0;
}
double Approx(const Exp& e) {
    double s = 0;
    for (double x : e) s += x;
    return s;
}
Exp Diff(double a, double b) {
    double x, y;
    TwoDiff(a, b, x, y);
    Exp e;
    if (y != 0.0) e.push_back(y);
    e.push_back(x);
    return e;
}

constexpr double kEps = 1.1102230246251565e-16;            // 2^-53: half a unit in the last place of 1
constexpr double kOrient2dBound = (3.0 + 16.0 * kEps) * kEps;
constexpr double kOrient3dBound = (7.0 + 56.0 * kEps) * kEps;

// A polynomial in eps with exact coefficients (degree at most 3 here).
using Poly = std::array<Exp, 4>;
Poly PolyMul(const Poly& a, const Poly& b) {
    Poly r;
    for (auto& c : r) c = Exp{0.0};
    for (int i = 0; i < 4; ++i)
        for (int j = 0; i + j < 4; ++j) {
            if (SignOf(a[(std::size_t)i]) == 0 || SignOf(b[(std::size_t)j]) == 0) continue;
            r[(std::size_t)(i + j)] = Add(r[(std::size_t)(i + j)], Mul(a[(std::size_t)i], b[(std::size_t)j]));
        }
    return r;
}
Poly PolySub(const Poly& a, const Poly& b) {
    Poly r;
    for (int i = 0; i < 4; ++i) r[(std::size_t)i] = Sub(a[(std::size_t)i], b[(std::size_t)i]);
    return r;
}
Poly PolyAdd(const Poly& a, const Poly& b) {
    Poly r;
    for (int i = 0; i < 4; ++i) r[(std::size_t)i] = Add(a[(std::size_t)i], b[(std::size_t)i]);
    return r;
}

} // namespace

double Orient2dValue(const Point2& a, const Point2& b, const Point2& c) {
    return (a[0] - c[0]) * (b[1] - c[1]) - (a[1] - c[1]) * (b[0] - c[0]);
}

int Orient2d(const Point2& a, const Point2& b, const Point2& c) {
    const double l = (a[0] - c[0]) * (b[1] - c[1]);
    const double r = (a[1] - c[1]) * (b[0] - c[0]);
    const double det = l - r;
    const double bound = kOrient2dBound * (std::fabs(l) + std::fabs(r));
    if (det > bound) return 1;
    if (-det > bound) return -1;
    if (l == 0.0 && r == 0.0) return 0;
    // Too close to call: the exact value.
    const Exp acx = Diff(a[0], c[0]), bcy = Diff(b[1], c[1]), acy = Diff(a[1], c[1]), bcx = Diff(b[0], c[0]);
    return SignOf(Sub(Mul(acx, bcy), Mul(acy, bcx)));
}

namespace {
Exp Det3Exact(const Exp m[3][3]) {
    const Exp c0 = Sub(Mul(m[1][1], m[2][2]), Mul(m[1][2], m[2][1]));
    const Exp c1 = Sub(Mul(m[1][2], m[2][0]), Mul(m[1][0], m[2][2]));
    const Exp c2 = Sub(Mul(m[1][0], m[2][1]), Mul(m[1][1], m[2][0]));
    return Add(Add(Mul(m[0][0], c0), Mul(m[0][1], c1)), Mul(m[0][2], c2));
}
// The quick determinant and whether its sign can be trusted.
inline double Orient3dQuick(const Point3& a, const Point3& b, const Point3& c, const Point3& d, bool& sure) {
    const double adx = a[0] - d[0], bdx = b[0] - d[0], cdx = c[0] - d[0];
    const double ady = a[1] - d[1], bdy = b[1] - d[1], cdy = c[1] - d[1];
    const double adz = a[2] - d[2], bdz = b[2] - d[2], cdz = c[2] - d[2];
    const double bc = bdy * cdz, cb = bdz * cdy, ca = cdy * adz, ac = cdz * ady, ab = ady * bdz, ba = adz * bdy;
    const double det = adx * (bc - cb) + bdx * (ca - ac) + cdx * (ab - ba);
    const double perm = (std::fabs(bc) + std::fabs(cb)) * std::fabs(adx) + (std::fabs(ca) + std::fabs(ac)) * std::fabs(bdx) +
                        (std::fabs(ab) + std::fabs(ba)) * std::fabs(cdx);
    const double bound = kOrient3dBound * perm;
    sure = det > bound || -det > bound || perm == 0.0;
    return det;
}
} // namespace

int Orient3d(const Point3& a, const Point3& b, const Point3& c, const Point3& d) {
    bool sure = false;
    const double det = Orient3dQuick(a, b, c, d, sure);
    if (sure) return det > 0 ? 1 : det < 0 ? -1 : 0;
    Exp m[3][3];
    const Point3* p[3] = {&a, &b, &c};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) m[i][j] = Diff((*p[i])[(std::size_t)j], d[(std::size_t)j]);
    return SignOf(Det3Exact(m));
}

int Orient3dPushed(const Point3& a, const Point3& b, const Point3& c, const Point3& d,
                   const Point3& da, const Point3& db, const Point3& dc, const Point3& dd, double coef[4], int* order) {
    bool sure = false;
    const double det = Orient3dQuick(a, b, c, d, sure);
    if (sure && det != 0.0) {
        if (coef) { coef[0] = det; coef[1] = coef[2] = coef[3] = 0.0; }
        if (order) *order = 0;
        return det > 0 ? 1 : -1;
    }
    // Rows (p_i - p_d) + eps * (d_i - d_d): each coefficient is the exact difference of two doubles.
    const Point3* p[3] = {&a, &b, &c};
    const Point3* q[3] = {&da, &db, &dc};
    Poly m[3][3];
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) {
            Poly& e = m[i][j];
            e[0] = Diff((*p[i])[(std::size_t)j], d[(std::size_t)j]);
            e[1] = Diff((*q[i])[(std::size_t)j], dd[(std::size_t)j]);
            e[2] = Exp{0.0};
            e[3] = Exp{0.0};
        }
    // The constant term first: most ties are not ties once computed exactly.
    {
        Exp m0[3][3];
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) m0[i][j] = m[i][j][0];
        const Exp d0 = Det3Exact(m0);
        const int s0 = SignOf(d0);
        if (s0 != 0) {
            if (coef) { coef[0] = Approx(d0); coef[1] = coef[2] = coef[3] = 0.0; }
            if (order) *order = 0;
            return s0;
        }
    }
    const Poly c0 = PolySub(PolyMul(m[1][1], m[2][2]), PolyMul(m[1][2], m[2][1]));
    const Poly c1 = PolySub(PolyMul(m[1][2], m[2][0]), PolyMul(m[1][0], m[2][2]));
    const Poly c2 = PolySub(PolyMul(m[1][0], m[2][1]), PolyMul(m[1][1], m[2][0]));
    const Poly D = PolyAdd(PolyAdd(PolyMul(m[0][0], c0), PolyMul(m[0][1], c1)), PolyMul(m[0][2], c2));
    if (coef)
        for (int k = 0; k < 4; ++k) coef[k] = Approx(D[(std::size_t)k]);
    for (int k = 0; k < 4; ++k) {
        const int s = SignOf(D[(std::size_t)k]);
        if (s != 0) {
            if (coef) for (int j = 0; j < k; ++j) coef[j] = 0.0;
            if (order) *order = k;
            return s;
        }
    }
    if (order) *order = 4;
    if (coef) coef[0] = coef[1] = coef[2] = coef[3] = 0.0;
    return 0;
}

} // namespace okay::modeling::exact
