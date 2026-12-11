#include "okay/Modeling/Curve.hpp"
#include "okay/Math/Curves.hpp"
#include <algorithm>
#include <cmath>

namespace okay::modeling {

namespace {
bool Finite(const Vec3& v) { return std::isfinite(v.x + v.y + v.z); }
// Math/Curves' cubic Bezier (the same formula, bit for bit: test curve_formulas).
Vec3 Bez(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d, float t) { return Curves::CubicBezier(a, b, c, d, t); }
Vec3 Turn(const Vec3& v, const Vec3& axis, float a) {   // v turned by angle a (radians) about the unit axis (Rodrigues)
    const float c = std::cos(a), s = std::sin(a);
    return v * c + Vec3::Cross(axis, v) * s + axis * (Vec3::Dot(axis, v) * (1.0f - c));
}
Vec3 Reflect(const Vec3& x, const Vec3& v, float c) { return c > 1e-20f ? x - v * (2.0f / c * Vec3::Dot(v, x)) : x; }
}

float ClosedVolume(const Mesh& m) {
    double v = 0;
    for (int t = 0; t < m.TriangleCount(); ++t)
        v += Vec3::Dot(m.vertices[m.triangles[t * 3]], Vec3::Cross(m.vertices[m.triangles[t * 3 + 1]], m.vertices[m.triangles[t * 3 + 2]])) / 6.0;
    return (float)v;
}

PathFrames FramesAlong(const std::vector<Vec3>& p, bool closed, const Vec3* firstNormal) {
    PathFrames f;
    const int n = (int)p.size();
    if (n == 0) return f;
    f.t.resize(n); f.n.resize(n); f.b.resize(n);
    for (int i = 0; i < n; ++i) {
        const Vec3 prev = p[closed ? (i + n - 1) % n : std::max(0, i - 1)], next = p[closed ? (i + 1) % n : std::min(n - 1, i + 1)];
        Vec3 d = next - prev;
        if (d.SqrMagnitude() < 1e-14f) d = i > 0 ? f.t[i - 1] : Vec3{1, 0, 0};
        f.t[i] = d.Normalized();
    }
    Vec3 up = std::fabs(f.t[0].y) < 0.95f ? Vec3{0, 1, 0} : Vec3{1, 0, 0};
    if (firstNormal && Finite(*firstNormal) && Vec3::Cross(*firstNormal, f.t[0]).SqrMagnitude() > 1e-10f) up = *firstNormal;
    Vec3 r = up - f.t[0] * Vec3::Dot(up, f.t[0]);
    r = r.SqrMagnitude() > 1e-14f ? r.Normalized() : Vec3{0, 0, 1};
    f.n[0] = r;
    // Double reflection: reflect the frame in the plane square to the chord, then in the plane that takes the reflected
    // tangent onto the next tangent. Each step is exact for a circle arc and its error is fourth order in the step.
    auto step = [&](const Vec3& x0, const Vec3& x1, const Vec3& t0, const Vec3& t1, const Vec3& r0) {
        const Vec3 v1 = x1 - x0;
        const float c1 = Vec3::Dot(v1, v1);
        const Vec3 rL = Reflect(r0, v1, c1), tL = Reflect(t0, v1, c1);
        const Vec3 v2 = t1 - tL;
        Vec3 r1 = Reflect(rL, v2, Vec3::Dot(v2, v2));
        r1 = r1 - t1 * Vec3::Dot(r1, t1);   // keep it square to the tangent against rounding
        return r1.SqrMagnitude() > 1e-14f ? r1.Normalized() : Vec3::Cross(t1, Vec3{1, 0, 0}).Normalized();
    };
    for (int i = 1; i < n; ++i) f.n[i] = step(p[i - 1], p[i], f.t[i - 1], f.t[i], f.n[i - 1]);
    if (closed && n > 2) {
        // Carried once round, the normal comes back turned by the curve's total twist; spread the correction evenly.
        const Vec3 back = step(p[n - 1], p[0], f.t[n - 1], f.t[0], f.n[n - 1]);
        const float ang = std::atan2(Vec3::Dot(Vec3::Cross(back, f.n[0]), f.t[0]), Vec3::Dot(back, f.n[0]));
        for (int i = 1; i < n; ++i) f.n[i] = Turn(f.n[i], f.t[i], ang * (float)i / (float)n);
    }
    for (int i = 0; i < n; ++i) f.b[i] = Vec3::Cross(f.t[i], f.n[i]).Normalized();
    return f;
}

void SmoothHandles(BezierCurve& c, float tension) {
    const int n = (int)c.pts.size();
    if (!std::isfinite(tension)) tension = 0.5f;
    tension = std::clamp(tension, 0.0f, 1.0f);
    for (int i = 0; i < n; ++i) {
        const bool first = !c.closed && i == 0, last = !c.closed && i == n - 1;
        const Vec3 prev = c.pts[c.closed ? (i + n - 1) % n : std::max(0, i - 1)].p, next = c.pts[c.closed ? (i + 1) % n : std::min(n - 1, i + 1)].p;
        Vec3 dir = (next - prev) * (tension / 3.0f);             // Catmull-Rom: a third of the way along half the chord
        if (first) dir = (next - c.pts[i].p) * (tension / 3.0f);
        if (last) dir = (c.pts[i].p - prev) * (tension / 3.0f);
        c.pts[i].outH = dir; c.pts[i].inH = dir * -1.0f;
    }
}

BezierCurve CurveThrough(const std::vector<Vec3>& points, bool closed, float tension) {
    BezierCurve c; c.closed = closed && points.size() >= 3;
    for (const Vec3& p : points) if (Finite(p)) { CurvePoint cp; cp.p = p; c.pts.push_back(cp); }
    SmoothHandles(c, tension);
    return c;
}

std::vector<Vec3> SampleCurve(const BezierCurve& c, int perSpan) {
    std::vector<Vec3> out;
    const int spans = c.Spans();
    if (spans < 1) return out;
    perSpan = std::clamp(perSpan, 1, 256);
    const int n = (int)c.pts.size();
    for (int s = 0; s < spans; ++s) {
        const CurvePoint& a = c.pts[s]; const CurvePoint& b = c.pts[(s + 1) % n];
        if (!Finite(a.p) || !Finite(b.p) || !Finite(a.outH) || !Finite(b.inH)) return {};
        for (int k = 0; k < perSpan; ++k) out.push_back(Bez(a.p, a.p + a.outH, b.p + b.inH, b.p, (float)k / (float)perSpan));
    }
    if (!c.closed) out.push_back(c.pts.back().p);
    return out;
}

float CurveLength(const BezierCurve& c, int perSpan) {
    const std::vector<Vec3> p = SampleCurve(c, perSpan);
    float len = 0;
    for (std::size_t i = 1; i < p.size(); ++i) len += (p[i] - p[i - 1]).Magnitude();
    if (c.closed && p.size() > 1) len += (p.front() - p.back()).Magnitude();
    return len;
}

Mesh CurveSweep(const BezierCurve& c, const std::vector<Vec2>& profile, bool closedProfile, int perSpan, float scaleEnd, bool caps) {
    if (profile.size() < 2 || !std::isfinite(scaleEnd)) return Mesh{};
    const std::vector<Vec3> p = SampleCurve(c, perSpan);
    if (p.size() < 2) return Mesh{};
    SurfaceOptions o;
    o.caps = caps;
    return SweepAlong(p, c.closed, profile, closedProfile, 0.0f, {1.0f, scaleEnd}, o);   // the one sweep (CurveSurfaces.cpp)
}

Mesh CurvePipe(const BezierCurve& c, float radius, int sides, int perSpan, bool caps) {
    if (!(radius > 0.0f) || !std::isfinite(radius)) return Mesh{};
    sides = std::clamp(sides, 3, 64);
    std::vector<Vec2> prof;
    for (int k = 0; k < sides; ++k) { const float a = 6.28318530718f * (float)k / (float)sides; prof.push_back({std::cos(a) * radius, std::sin(a) * radius}); }
    return CurveSweep(c, prof, true, perSpan, 1.0f, caps);
}

Mesh CurveRibbon(const BezierCurve& c, float width, int perSpan, bool bothSides) {
    if (!(width > 0.0f) || !std::isfinite(width)) return Mesh{};
    const std::vector<Vec2> prof = {{0, -width * 0.5f}, {0, width * 0.5f}};   // across the curve sideways (the carried frame's binormal), so the strip lies flat
    Mesh m = CurveSweep(c, prof, false, perSpan, 1.0f, false);
    // Face up where the curve runs along +X: the sweep gives quads with the normal along +/-Y for that case.
    if (m.TriangleCount() > 0) {
        Vec3 n{0, 0, 0};
        for (int t = 0; t < m.TriangleCount(); ++t) { const Vec3& a = m.vertices[m.triangles[t * 3]]; n += Vec3::Cross(m.vertices[m.triangles[t * 3 + 1]] - a, m.vertices[m.triangles[t * 3 + 2]] - a); }
        if (n.y < 0) m.FlipWinding();
    }
    if (bothSides && m.TriangleCount() > 0) {   // a second copy of every triangle, wound the other way, on the same points
        const std::size_t n0 = m.triangles.size();
        for (std::size_t i = 0; i + 2 < n0; i += 3) { m.triangles.push_back(m.triangles[i]); m.triangles.push_back(m.triangles[i + 2]); m.triangles.push_back(m.triangles[i + 1]); }
    }
    return m;
}

// ---- Rational curves ---------------------------------------------------------------------------------------------------

bool RationalCurve::Valid() const {
    if (degree < 1 || degree > 3 || ctrl.size() < (std::size_t)degree + 1 || weights.size() != ctrl.size()) return false;
    if (knots.size() != ctrl.size() + (std::size_t)degree + 1) return false;
    for (std::size_t i = 0; i < ctrl.size(); ++i) if (!Finite(ctrl[i]) || !(weights[i] > 0.0f) || !std::isfinite(weights[i])) return false;
    for (std::size_t i = 0; i < knots.size(); ++i) {
        if (!std::isfinite(knots[i])) return false;
        if (i > 0 && knots[i] < knots[i - 1]) return false;
    }
    return End() > Start();
}

Vec3 CurvePointAt(const RationalCurve& c, float u) {
    const int p = c.degree, last = (int)c.ctrl.size() - 1;
    u = std::clamp(u, c.Start(), c.End());
    // The span: the k with knots[k] <= u < knots[k+1], held inside p..last (u at the very end uses the last span).
    int k = p;
    while (k < last && c.knots[(std::size_t)k + 1] <= u) ++k;
    // de Boor on (w x, w y, w z, w): p rounds of blending neighbouring points.
    double d[4][4];
    for (int j = 0; j <= p; ++j) {
        const int i = k - p + j;
        const double w = c.weights[(std::size_t)i];
        d[j][0] = c.ctrl[(std::size_t)i].x * w; d[j][1] = c.ctrl[(std::size_t)i].y * w; d[j][2] = c.ctrl[(std::size_t)i].z * w; d[j][3] = w;
    }
    for (int r = 1; r <= p; ++r)
        for (int j = p; j >= r; --j) {
            const int i = k - p + j;
            const double lo = c.knots[(std::size_t)i], hi = c.knots[(std::size_t)(i + p + 1 - r)];
            const double a = hi > lo ? (u - lo) / (hi - lo) : 0.0;
            for (int q = 0; q < 4; ++q) d[j][q] = (1.0 - a) * d[j - 1][q] + a * d[j][q];
        }
    const double w = d[p][3] != 0.0 ? d[p][3] : 1.0;
    return Vec3{(float)(d[p][0] / w), (float)(d[p][1] / w), (float)(d[p][2] / w)};
}

std::vector<Vec3> SampleRational(const RationalCurve& c, int samples) {
    std::vector<Vec3> out;
    if (!c.Valid()) return out;
    samples = std::clamp(samples, 1, 4096);
    const float a = c.Start(), b = c.End();
    for (int i = 0; i <= samples; ++i) {
        if (c.closed && i == samples) break;
        out.push_back(CurvePointAt(c, a + (b - a) * (float)i / (float)samples));
    }
    return out;
}

RationalCurve ArcCurve(const Vec3& centre, float radius, float fromDeg, float toDeg, const Vec3& xAxis, const Vec3& yAxis) {
    RationalCurve c;
    if (!(radius > 0.0f) || !std::isfinite(radius) || !std::isfinite(fromDeg) || !std::isfinite(toDeg) || !Finite(centre)) return c;
    float sweep = toDeg - fromDeg;
    if (std::fabs(sweep) < 1e-4f) return c;
    if (std::fabs(sweep) > 360.0f) sweep = sweep > 0 ? 360.0f : -360.0f;
    if (!Finite(xAxis) || !Finite(yAxis) || xAxis.SqrMagnitude() < 1e-12f) return c;
    const Vec3 X = xAxis.Normalized();
    Vec3 Y = yAxis - X * Vec3::Dot(yAxis, X);
    if (Y.SqrMagnitude() < 1e-12f) return c;
    Y = Y.Normalized();
    // Pieces of at most 90 degrees: each is a rational quadratic whose middle point sits where the end tangents cross,
    // at radius / cos(half the piece's angle), with that cosine as its weight.
    const int pieces = std::max(1, (int)std::ceil(std::fabs(sweep) / 90.0f - 1e-5f));
    const double step = (double)sweep / pieces * 3.14159265358979323846 / 180.0, a0 = (double)fromDeg * 3.14159265358979323846 / 180.0;
    const double wMid = std::cos(step * 0.5);
    auto on = [&](double a, double rad) { return centre + X * (float)(std::cos(a) * rad) + Y * (float)(std::sin(a) * rad); };
    c.degree = 2;
    c.ctrl.push_back(on(a0, radius)); c.weights.push_back(1.0f);
    for (int i = 0; i < pieces; ++i) {
        const double a = a0 + step * i;
        c.ctrl.push_back(on(a + step * 0.5, radius / wMid)); c.weights.push_back((float)wMid);
        c.ctrl.push_back(on(a + step, radius)); c.weights.push_back(1.0f);
    }
    c.knots = {0, 0, 0};
    for (int i = 1; i < pieces; ++i) { c.knots.push_back((float)i / pieces); c.knots.push_back((float)i / pieces); }
    c.knots.insert(c.knots.end(), {1, 1, 1});
    c.closed = std::fabs(sweep) >= 360.0f;
    return c;
}

RationalCurve ConicCurve(const Vec3& a, const Vec3& apex, const Vec3& b, float weight) {
    RationalCurve c;
    if (!(weight > 0.0f) || !std::isfinite(weight) || !Finite(a) || !Finite(apex) || !Finite(b)) return c;
    c.degree = 2;
    c.ctrl = {a, apex, b};
    c.weights = {1.0f, weight, 1.0f};
    c.knots = {0, 0, 0, 1, 1, 1};
    return c;
}

RationalCurve AsRational(const BezierCurve& bc) {
    RationalCurve c;
    const int spans = bc.Spans(), n = (int)bc.pts.size();
    if (spans < 1) return c;
    c.degree = 3;
    c.ctrl.push_back(bc.pts[0].p);
    for (int s = 0; s < spans; ++s) {
        const CurvePoint& a = bc.pts[(std::size_t)s]; const CurvePoint& b = bc.pts[(std::size_t)((s + 1) % n)];
        c.ctrl.push_back(a.p + a.outH); c.ctrl.push_back(b.p + b.inH); c.ctrl.push_back(b.p);
    }
    c.weights.assign(c.ctrl.size(), 1.0f);
    c.knots = {0, 0, 0, 0};
    for (int s = 1; s < spans; ++s) c.knots.insert(c.knots.end(), 3, (float)s);
    c.knots.insert(c.knots.end(), 4, (float)spans);
    c.closed = bc.closed;
    return c;
}

// ---- Curve edits ---------------------------------------------------------------------------------------------------------

bool FilletCorner(std::vector<Vec3>& pts, int corner, float radius, int segments, bool closed, float* usedRadius, std::string* error) {
    auto fail = [&](const char* why) { if (error) *error = why; return false; };
    const int n = (int)pts.size();
    if (usedRadius) *usedRadius = 0.0f;
    if (n < 3 || corner < 0 || corner >= n) return fail("There is no such corner (corners count from 0).");
    if (!closed && (corner == 0 || corner == n - 1)) return fail("The ends of an open curve are not corners.");
    if (!(radius > 0.0f) || !std::isfinite(radius)) return fail("The radius must be above 0.");
    segments = std::clamp(segments, 1, 64);
    const Vec3 P = pts[(std::size_t)corner], A = pts[(std::size_t)((corner + n - 1) % n)], B = pts[(std::size_t)((corner + 1) % n)];
    const float la = (A - P).Magnitude(), lb = (B - P).Magnitude();
    if (la < 1e-9f || lb < 1e-9f) return fail("The corner has a side of no length.");
    const Vec3 u = (A - P) * (1.0f / la), v = (B - P) * (1.0f / lb);
    const float cosT = std::clamp(Vec3::Dot(u, v), -1.0f, 1.0f);
    if (cosT < -0.9999f) return fail("The corner is straight: there is nothing to round.");
    if (cosT > 0.9999f) return fail("The corner folds back on itself.");
    const float half = 0.5f * std::acos(cosT);                  // half the angle between the two sides
    float r = radius;
    float back = r / std::tan(half);                             // how far along each side the arc starts
    const float room = 0.5f * std::min(la, lb);
    if (back > room) { back = room; r = back * std::tan(half); }
    const Vec3 t1 = P + u * back, t2 = P + v * back;
    const Vec3 mid = (u + v).Normalized();
    const Vec3 centre = P + mid * (r / std::sin(half));
    const Vec3 x = (t1 - centre).Normalized();
    Vec3 y = (t2 - centre) - x * Vec3::Dot(t2 - centre, x);
    if (y.SqrMagnitude() < 1e-14f) return fail("The corner is too flat to round.");
    y = y.Normalized();
    const float sweepDeg = (3.14159265358979f - 2.0f * half) * 180.0f / 3.14159265358979f;
    const std::vector<Vec3> arc = SampleRational(ArcCurve(centre, r, 0.0f, sweepDeg, x, y), segments);
    if (arc.size() < 2) return fail("The arc could not be made.");
    std::vector<Vec3> out(pts.begin(), pts.begin() + corner);
    out.insert(out.end(), arc.begin(), arc.end());
    out.insert(out.end(), pts.begin() + corner + 1, pts.end());
    pts = std::move(out);
    if (usedRadius) *usedRadius = r;
    return true;
}

std::vector<Vec3> OffsetPoints(const std::vector<Vec3>& pts, float distance, const Vec3& normal, bool closed) {
    const int n = (int)pts.size();
    if (n < 2 || !std::isfinite(distance) || !Finite(normal) || normal.SqrMagnitude() < 1e-12f) return {};
    const Vec3 N = normal.Normalized();
    auto side = [&](int i, int j) {   // the left of the run i -> j, in the plane
        Vec3 d = pts[(std::size_t)j] - pts[(std::size_t)i];
        d = d - N * Vec3::Dot(d, N);
        const Vec3 l = Vec3::Cross(N, d);
        return l.SqrMagnitude() > 1e-18f ? l.Normalized() : Vec3{0, 0, 0};
    };
    std::vector<Vec3> out(pts.size());
    for (int i = 0; i < n; ++i) {
        const bool hasPrev = closed || i > 0, hasNext = closed || i < n - 1;
        const Vec3 a = hasPrev ? side((i + n - 1) % n, i) : Vec3{0, 0, 0}, b = hasNext ? side(i, (i + 1) % n) : Vec3{0, 0, 0};
        Vec3 move = hasPrev && hasNext ? a + b : (hasPrev ? a : b);
        if (hasPrev && hasNext) {
            const float d = std::max(0.25f, 1.0f + Vec3::Dot(a, b)) * 0.5f;   // mitre: (a + b) / (1 + a.b), held at 4x
            move = (a + b) * (0.5f / d);
        }
        out[(std::size_t)i] = pts[(std::size_t)i] + move * distance;
    }
    return out;
}

std::vector<Vec3> MirrorPoints(const std::vector<Vec3>& pts, int axis, float at) {
    std::vector<Vec3> out = pts;
    if (axis < 0 || axis > 2) return out;
    for (Vec3& p : out) (&p.x)[axis] = 2.0f * at - (&p.x)[axis];
    return out;
}

std::vector<Vec3> EvenPoints(const std::vector<Vec3>& pts, int count, bool closed) {
    const int n = (int)pts.size();
    if (n < 2 || count < 2) return {};
    std::vector<float> at(1, 0.0f);
    const int runs = closed ? n : n - 1;
    for (int i = 0; i < runs; ++i) at.push_back(at.back() + (pts[(std::size_t)((i + 1) % n)] - pts[(std::size_t)i]).Magnitude());
    const float total = at.back();
    std::vector<Vec3> out;
    if (!(total > 0.0f)) { out.assign((std::size_t)count, pts[0]); return out; }
    const int steps = closed ? count : count - 1;
    int run = 0;
    for (int k = 0; k < count; ++k) {
        const float want = total * (float)k / (float)steps;
        while (run < runs - 1 && at[(std::size_t)run + 1] < want) ++run;
        const float len = at[(std::size_t)run + 1] - at[(std::size_t)run];
        const float f = len > 0.0f ? std::clamp((want - at[(std::size_t)run]) / len, 0.0f, 1.0f) : 0.0f;
        const Vec3& a = pts[(std::size_t)run]; const Vec3& b = pts[(std::size_t)((run + 1) % n)];
        out.push_back(a + (b - a) * f);
    }
    if (!closed) out.back() = pts.back();
    return out;
}

} // namespace okay::modeling
