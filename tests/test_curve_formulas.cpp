#include "test_framework.hpp"
#include <Okay.hpp>
#include "okay/Components/DollyPath.hpp"
#include "okay/Components/Spline.hpp"
#include "okay/Math/Curves.hpp"
#include "okay/Modeling/Curve.hpp"
#include "okay/Render/MeshHash.hpp"
#include "okay/Modeling/MeshDescribe.hpp"
#include "okay/Modeling/ModelViews.hpp"
#include <cstdlib>
#include <string>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

// Grok's #422 finding 6: the Spline component, Modeling/Curve, DollyPath and the DOTween path each wrote their own curve
// formula next to Math/Curves. They now call Math/Curves. This test proves the change is safe:
//   1. each old formula (kept below exactly as it was) and the Math/Curves function it was replaced by give the SAME
//      BITS on 200,000 random inputs (Bezier and its tangent; the uniform Catmull-Rom DollyPath used). Equal bits mean
//      SplineMesh and CurveSweep regenerate exactly the same meshes for saved scenes.
//   2. the DOTween path used the same Catmull-Rom polynomial with its terms added in another order, so it can differ in
//      the last bits of a float: the test measures the largest difference and holds it under 1e-5 of the point spread.
//   3. it prints a hash of real outputs (Spline samples, CurveSweep and CurvePipe meshes, DollyPath and a running
//      DOTween path) so a run before and a run after the change can be compared on one machine.
using namespace okay;

namespace {

// ---- the old copies, as they were ---------------------------------------------------------------------------------
Vec3 OldSplineBez(const Vec3* c, float u) {          // engine/src/Components/Spline.cpp
    const float v = 1.0f - u;
    return c[0] * (v * v * v) + c[1] * (3.0f * v * v * u) + c[2] * (3.0f * v * u * u) + c[3] * (u * u * u);
}
Vec3 OldSplineBezD(const Vec3* c, float u) {
    const float v = 1.0f - u;
    return (c[1] - c[0]) * (3.0f * v * v) + (c[2] - c[1]) * (6.0f * v * u) + (c[3] - c[2]) * (3.0f * u * u);
}
Vec3 OldModelingBez(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d, float t) {   // Modeling/Curve.cpp
    const float u = 1.0f - t;
    return a * (u * u * u) + b * (3.0f * u * u * t) + c * (3.0f * u * t * t) + d * (t * t * t);
}
Vec3 OldDollyCatmullRom(const Vec3& p0, const Vec3& p1, const Vec3& p2, const Vec3& p3, float u) {   // DollyPath.hpp
    float u2 = u * u, u3 = u2 * u;
    return 0.5f * ((2.0f * p1)
                   + u  * (p2 - p0)
                   + u2 * (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3)
                   + u3 * (3.0f * p1 - 3.0f * p2 + p3 - p0));
}
Vec3 OldTweenCatmullRom(const Vec3& p0, const Vec3& p1, const Vec3& p2, const Vec3& p3, float s) {   // Tween.cpp Path
    const float s2 = s * s, s3 = s2 * s;
    return (p1 * 2.0f + (p2 - p0) * s + (p0 * 2.0f - p1 * 5.0f + p2 * 4.0f - p3) * s2
            + (p1 * 3.0f - p0 - p2 * 3.0f + p3) * s3) * 0.5f;
}

bool SameBits(const Vec3& a, const Vec3& b) { return std::memcmp(&a, &b, sizeof(Vec3)) == 0; }

struct Lcg {
    std::uint32_t s;
    float Next(float lo, float hi) { s = s * 1664525u + 1013904223u; return lo + (hi - lo) * (float)(s >> 8) / 16777216.0f; }
    Vec3 V(float r) { return Vec3(Next(-r, r), Next(-r, r), Next(-r, r)); }
};

std::uint64_t HashVecs(const std::vector<Vec3>& v, std::uint64_t h = meshhash::kSeed) {
    return v.empty() ? h : meshhash::Bytes(v.data(), v.size() * sizeof(Vec3), h);
}

} // namespace

// ---- Curves as data and surfaces from curves (Curve.hpp, CurveSurfaces.cpp; tracker rows M-36, M-37) ----------------
// Exact arcs and conics (rational quadratics), fillet, offset, even spacing; loft, sweep, revolve, Coons patch and skin,
// each measured against what it must be and run through the model check. With OKAY_SHOT_DIR set, pictures are saved.
namespace surf {
using namespace okay::modeling;

void Shot(const Mesh& m, const std::string& name) {
    const char* dir = std::getenv("OKAY_SHOT_DIR");
    if (!dir || !*dir) return;
    ViewModel(m, ViewSide::Corner, 192, ViewLook::Picture()).ToImage(2).SavePNG(std::string(dir) + "/" + name + "_corner.png");
    ViewModel(m, ViewSide::Front, 192, ViewLook::Picture()).ToImage(2).SavePNG(std::string(dir) + "/" + name + "_front.png");
}
bool Sound(const Mesh& m, bool open = false) {
    MeshCheckLimits lim;
    lim.allowOpenEdges = open;
    const MeshCheckReport r = CheckMesh(m, lim);
    if (!r.ok) std::printf("    check: %s\n", r.Text().c_str());
    return r.ok;
}
std::vector<Vec3> Circle(float r, float y, int n, float cx = 0, float cz = 0) {
    std::vector<Vec3> c;
    for (int k = 0; k < n; ++k) { const float a = 6.2831853f * (float)k / (float)n; c.push_back({cx + r * std::cos(a), y, cz + r * std::sin(a)}); }
    return c;
}

void Run() {
    RUN_SUITE("curves: exact arcs, conics, fillet, offset");
    {
        // A quarter, a half and a full turn: every sampled point is exactly the radius from the centre.
        for (float sweep : {90.0f, 180.0f, 270.0f, 360.0f}) {
            const RationalCurve arc = ArcCurve({1, 2, 3}, 2.5f, 10.0f, 10.0f + sweep, {1, 0, 0}, {0, 0, 1});
            CHECK(arc.Valid());
            float worst = 0;
            for (const Vec3& p : SampleRational(arc, 400)) worst = std::max(worst, std::fabs((p - Vec3{1, 2, 3}).Magnitude() - 2.5f));
            CHECK(worst < 2e-6f * 2.5f * 4);
            std::printf("  arc %.0f deg: worst radius error %.2e\n", sweep, worst);
            const Vec3 end = CurvePointAt(arc, arc.End());
            CHECK_NEAR(end.x, 1 + 2.5f * std::cos((10 + sweep) * 3.14159265f / 180), 1e-5);
            CHECK_NEAR(end.z, 3 + 2.5f * std::sin((10 + sweep) * 3.14159265f / 180), 1e-5);
        }
        CHECK(!ArcCurve({0, 0, 0}, 0.0f, 0, 90).Valid());
        CHECK(!ArcCurve({0, 0, 0}, 1.0f, 0, 0).Valid());
        // A conic with weight cos(45 deg) through (1,0),(1,1),(0,1) is the quarter of the unit circle; weight 1 is a parabola.
        const RationalCurve q = ConicCurve({1, 0, 0}, {1, 1, 0}, {0, 1, 0}, std::sqrt(0.5f));
        float worst = 0;
        for (const Vec3& p : SampleRational(q, 100)) worst = std::max(worst, std::fabs(p.Magnitude() - 1.0f));
        CHECK(worst < 1e-5f);
        const Vec3 mid = CurvePointAt(ConicCurve({0, 0, 0}, {1, 2, 0}, {2, 0, 0}, 1.0f), 0.5f);
        CHECK_NEAR(mid.y, 1.0f, 1e-6);   // the parabola's middle is halfway to its apex
        // The Bezier curve as a rational cubic gives the same points.
        const BezierCurve bc = CurveThrough({{0, 0, 0}, {2, 1, 0}, {4, 0, 2}, {5, 3, 4}}, false, 0.5f);
        const RationalCurve br = AsRational(bc);
        CHECK(br.Valid());
        const std::vector<Vec3> a = SampleCurve(bc, 4), b = SampleRational(br, 12);
        CHECK(a.size() == b.size());
        float diff = 0;
        for (std::size_t i = 0; i < std::min(a.size(), b.size()); ++i) diff = std::max(diff, (a[i] - b[i]).Magnitude());
        CHECK(diff < 1e-5f);
        // Fillet a square corner: every new point is the radius from the arc's centre, which sits r in from both sides.
        std::vector<Vec3> sq = {{0, 0, 0}, {2, 0, 0}, {2, 0, 2}, {0, 0, 2}};
        float used = 0;
        CHECK(FilletCorner(sq, 1, 0.5f, 8, true, &used));
        CHECK_NEAR(used, 0.5f, 1e-6);
        CHECK(sq.size() == 4 + 8);
        for (std::size_t i = 1; i <= 9; ++i) CHECK_NEAR((sq[i] - Vec3{1.5f, 0, 0.5f}).Magnitude(), 0.5f, 1e-5);
        std::vector<Vec3> tight = {{0, 0, 0}, {1, 0, 0}, {1, 0, 1}};
        CHECK(FilletCorner(tight, 1, 5.0f, 4, false, &used));
        CHECK(used < 0.51f);   // cut down to fit half the shorter side
        std::vector<Vec3> line = {{0, 0, 0}, {1, 0, 0}, {2, 0, 0}};
        std::string why;
        CHECK(!FilletCorner(line, 1, 0.2f, 4, false, nullptr, &why) && !why.empty());
        // Offset a square loop 0.25 outward: the left of its runs (seen from +Y) is its inside, so the distance is negative.
        const std::vector<Vec3> off = OffsetPoints({{0, 0, 0}, {0, 0, 1}, {1, 0, 1}, {1, 0, 0}}, -0.25f, {0, 1, 0}, true);
        CHECK(off.size() == 4);
        if (off.size() == 4) { CHECK_NEAR(off[0].x, -0.25f, 1e-6); CHECK_NEAR(off[0].z, -0.25f, 1e-6); CHECK_NEAR(off[2].x, 1.25f, 1e-6); }
        const std::vector<Vec3> ev = EvenPoints({{0, 0, 0}, {3, 0, 0}, {3, 0, 1}}, 5, false);
        CHECK(ev.size() == 5);
        if (ev.size() == 5) { CHECK_NEAR(ev[1].x, 1.0f, 1e-6); CHECK_NEAR(ev[4].z, 1.0f, 1e-6); }
        CHECK_NEAR(MirrorPoints({{1, 2, 3}}, 0, 0.5f)[0].x, 0.0f, 1e-6);
    }

    RUN_SUITE("frames: double reflection keeps a helix's frame steady and a closed loop's seam matched");
    {
        std::vector<Vec3> helix;
        for (int i = 0; i <= 400; ++i) { const float a = 0.05f * (float)i; helix.push_back({std::cos(a), 0.1f * a, std::sin(a)}); }
        const PathFrames f = FramesAlong(helix, false);
        float worstTurn = 0, worstSquare = 0;
        for (std::size_t i = 1; i < helix.size(); ++i) {
            worstTurn = std::max(worstTurn, (f.n[i] - f.n[i - 1]).Magnitude());
            worstSquare = std::max(worstSquare, std::fabs(Vec3::Dot(f.n[i], f.t[i])));
        }
        std::printf("  helix: largest normal step %.4f, largest |n.t| %.2e\n", worstTurn, worstSquare);
        CHECK(worstTurn < 0.06f);    // no flips: one step of 0.05 rad turns the normal by about that much at most
        CHECK(worstSquare < 1e-5f);
        // A trefoil-like closed loop: the normal at the seam matches the start.
        std::vector<Vec3> knot;
        for (int i = 0; i < 300; ++i) { const float a = 6.2831853f * (float)i / 300; knot.push_back({std::sin(a) + 2 * std::sin(2 * a), std::cos(a) - 2 * std::cos(2 * a), -std::sin(3 * a)}); }
        const PathFrames k = FramesAlong(knot, true);
        float seam = (k.n.back() - k.n.front()).Magnitude(), most = 0;
        for (std::size_t i = 1; i < knot.size(); ++i) most = std::max(most, (k.n[i] - k.n[i - 1]).Magnitude());
        std::printf("  closed loop: seam step %.4f, largest step %.4f\n", seam, most);
        CHECK(seam < 2.0f * most + 1e-3f);
    }

    RUN_SUITE("loft: a bottle through circles has the volume of its shape");
    {
        // A cylinder body of radius 0.4, height 1, then a straight cone to a neck of radius 0.15 over 0.3, a neck to 1.5.
        const int n = 96;
        std::vector<std::vector<Vec3>> secs = {Circle(0.4f, 0, n), Circle(0.4f, 1.0f, n), Circle(0.15f, 1.3f, n), Circle(0.15f, 1.5f, n)};
        SurfaceOptions o; o.part = "bottle";
        const Mesh m = Loft(secs, true, false, 0, 0, o);
        const double pi = 3.14159265358979, polyK = n / (2 * pi) * std::sin(2 * pi / n);   // a polygon of n sides has this share of the circle's area
        const double exact = polyK * (pi * 0.16 * 1.0 + pi * 0.3 / 3 * (0.16 + 0.4 * 0.15 + 0.0225) + pi * 0.0225 * 0.2);
        const float vol = ClosedVolume(m);
        std::printf("  bottle: %d triangles, volume %.6f, exact %.6f\n", m.TriangleCount(), vol, exact);
        CHECK_NEAR(vol, exact, exact * 1e-4);
        CHECK(Sound(m));
        CHECK(m.HasParts() && m.partNames.size() == 1 && m.partNames[0] == "bottle");
        CHECK(!m.cornerUVs.empty() || !m.uvs.empty());
        // Smooth in-between rings and a section with a different count: still closed and sound.
        std::vector<std::vector<Vec3>> mixed = {{{-0.5f, 0, -0.5f}, {0.5f, 0, -0.5f}, {0.5f, 0, 0.5f}, {-0.5f, 0, 0.5f}}, Circle(0.3f, 0.6f, 24), Circle(0.45f, 1.2f, 24)};
        const Mesh lm = Loft(mixed, true, false, 32, 3);
        CHECK(lm.TriangleCount() > 0);
        CHECK(Sound(lm));
        Shot(m, "lanec_loft_bottle");
        Shot(lm, "lanec_loft_square_to_round");
        // A section of one point closes the end with a tip.
        const Mesh tip = Loft({Circle(0.5f, 0, 16), {{0, 0.8f, 0}}}, true, false);
        CHECK(Sound(tip));
    }

    RUN_SUITE("sweep: a tube along a curve keeps its radius; twist and scale");
    {
        const BezierCurve path = CurveThrough({{0, 0, 0}, {2, 1, 0}, {4, 0, 2}, {5, 3, 4}, {3, 5, 6}}, false, 0.5f);
        const std::vector<Vec3> p = SampleCurve(path, 16);
        std::vector<Vec2> prof;
        for (int k = 0; k < 24; ++k) { const float a = 6.2831853f * (float)k / 24; prof.push_back({0.3f * std::cos(a), 0.3f * std::sin(a)}); }
        const Mesh tube = SweepAlong(p, false, prof, true);
        // Every ring point is 0.3 from its path point, square to the tangent.
        const PathFrames f = FramesAlong(p, false);
        float worst = 0;
        for (std::size_t i = 0; i < p.size(); ++i)
            for (const Vec2& q : prof) {
                const Vec3 at = p[i] + f.n[i] * q.x + f.b[i] * q.y;
                worst = std::max(worst, std::fabs((at - p[i]).Magnitude() - 0.3f));
            }
        CHECK(worst < 1e-5f);
        // And the mesh itself: every vertex lies 0.3 from the nearest path point's line.
        float far = 0;
        for (const Vec3& v : tube.vertices) {
            float best = 1e9f;
            for (std::size_t i = 0; i < p.size(); ++i) best = std::min(best, std::fabs(Vec3::Dot(v - p[i], f.t[i])) < 1e-4f ? std::fabs((v - p[i]).Magnitude() - 0.3f) : 1e9f);
            if (best < 1e8f) far = std::max(far, best);
        }
        std::printf("  tube: %d triangles, radius error %.2e\n", tube.TriangleCount(), far);
        CHECK(far < 1e-4f);
        CHECK(Sound(tube));
        // Twisted and tapered: a square profile turned 180 degrees and scaled 1 -> 0.4 -> 1.
        const Mesh tw = SweepAlong(p, false, {{-0.3f, -0.3f}, {0.3f, -0.3f}, {0.3f, 0.3f}, {-0.3f, 0.3f}}, true, 180.0f, {1.0f, 0.4f, 1.0f});
        CHECK(tw.TriangleCount() > 0);
        CHECK(Sound(tw));
        Shot(tube, "lanec_sweep_tube");
        Shot(tw, "lanec_sweep_twist");
        // A closed path (a torus) and the old CurvePipe (now on the same sweep) are closed too.
        const Mesh torus = SweepAlong(Circle(1.0f, 0, 48), true, prof, true);
        CHECK(Sound(torus));
        CHECK(Sound(CurvePipe(path, 0.2f, 10, 8, true)));
    }

    RUN_SUITE("revolve: a vase, a part turn with closed cut sides");
    {
        const std::vector<Vec2> vase = {{0, 0}, {0.3f, 0}, {0.35f, 0.1f}, {0.4f, 0.4f}, {0.2f, 0.8f}, {0.25f, 1.0f}, {0, 1.0f}};
        const Mesh full = Revolve(vase, false, 32);
        CHECK(Sound(full));
        const Mesh part = Revolve(vase, false, 16, 0, 270);
        CHECK(Sound(part));
        // A cylinder by revolve: volume of the n-gon prism.
        const Mesh cyl = Revolve({{0, 0}, {1, 0}, {1, 2}, {0, 2}}, false, 64);
        const double k = 64 / (2 * 3.14159265358979) * std::sin(2 * 3.14159265358979 / 64);
        CHECK_NEAR(ClosedVolume(cyl), k * 3.14159265358979 * 2.0, 1e-4);
        Shot(full, "lanec_revolve_vase");
        Shot(part, "lanec_revolve_part");
    }

    RUN_SUITE("Coons patch: passes through its four curves");
    {
        std::vector<Vec3> bottom, top, left, right;
        for (int i = 0; i <= 20; ++i) {
            const float u = (float)i / 20;
            bottom.push_back({u * 2, 0.3f * std::sin(u * 3.14159f), 0});
            top.push_back({u * 2, 0.2f + 0.4f * u * (1 - u), 2});
            left.push_back({0, 0.2f * u * u, u * 2});
            right.push_back({2, 0.2f * u + 0.3f * std::sin(u * 3.14159f), u * 2});
        }
        std::string why;
        const Mesh pm = CoonsPatch(bottom, top, left, right, 20, 20, false, &why);
        CHECK(pm.TriangleCount() == 20 * 20 * 2);
        // The patch's edges are the four curves: each curve, spaced evenly as the patch spaces it, lies on the patch.
        float worst = 0;
        const std::vector<Vec3> eb = EvenPoints(bottom, 21, false), et = EvenPoints(top, 21, false), el = EvenPoints(left, 21, false), er = EvenPoints(right, 21, false);
        for (const auto* c : {&eb, &et, &el, &er})
            for (const Vec3& q : *c) {
                float best = 1e9f;
                for (const Vec3& v : pm.vertices) best = std::min(best, (v - q).Magnitude());
                worst = std::max(worst, best);
            }
        std::printf("  patch: worst distance from a boundary point to the patch %.2e\n", worst);
        CHECK(worst < 1e-5f);
        CHECK(Sound(pm, true));
        bottom.back() = {3, 0, 0};
        CHECK(CoonsPatch(bottom, top, left, right, 8, 8, false, &why).triangles.empty() && !why.empty());
        Shot(pm, "lanec_coons_patch");
    }

    RUN_SUITE("skin: a stick figure becomes closed tubes, one part per chain");
    {
        StickSkeleton s;
        s.joints = {{0, 1.0f, 0}, {0, 1.6f, 0}, {0, 1.8f, 0}, {-0.4f, 1.5f, 0}, {0.4f, 1.5f, 0}, {-0.15f, 0, 0}, {0.15f, 0, 0}, {-0.1f, 0.5f, 0}, {0.1f, 0.5f, 0}};
        s.radii = {0.14f, 0.12f, 0.1f, 0.05f, 0.05f, 0.06f, 0.06f, 0.07f, 0.07f};
        s.bones = {{0, 1}, {1, 2}, {1, 3}, {1, 4}, {0, 7}, {7, 5}, {0, 8}, {8, 6}};
        std::string why;
        SurfaceOptions o; o.part = "body";
        const Mesh sk = SkinSticks(s, 12, 4, &why, o);
        CHECK(why.empty());
        std::printf("  skin: %d triangles, %zu parts\n", sk.TriangleCount(), sk.partNames.size());
        CHECK(sk.partNames.size() == 6);   // spine, head, two arms, two legs
        // Each chain is closed on its own: check each part apart.
        int closedParts = 0;
        for (std::size_t pi = 0; pi < sk.partNames.size(); ++pi) {
            Mesh one;
            for (int t = 0; t < sk.TriangleCount(); ++t) if (sk.triPart[(std::size_t)t] == (int)pi) for (int k = 0; k < 3; ++k) { one.vertices.push_back(sk.vertices[(std::size_t)sk.triangles[(std::size_t)t * 3 + k]]); one.triangles.push_back((int)one.vertices.size() - 1); }
            one.WeldVertices(1e-6f);
            if (CheckMesh(one).Find("open_edges")->passed && ClosedVolume(one) > 0) ++closedParts;
        }
        CHECK(closedParts == 6);
        StickSkeleton bad = s; bad.bones.push_back({0, 40});
        CHECK(SkinSticks(bad, 8, 2, &why).triangles.empty() && !why.empty());
        Shot(sk, "lanec_skin_figure");
    }
}
} // namespace surf

int main() {
    RUN_SUITE("curve_formulas");

    // ---- 1. the formulas: same bits -------------------------------------------------------------------------------------
    {
        Lcg rng{12345u};
        int bez = 0, bezD = 0, model = 0, dolly = 0, n = 0;
        for (int i = 0; i < 200000; ++i) {
            const float scale = i % 4 == 0 ? 1000.0f : (i % 4 == 1 ? 1.0f : 50.0f);
            Vec3 c[4] = {rng.V(scale), rng.V(scale), rng.V(scale), rng.V(scale)};
            const float u = i % 97 == 0 ? (float)(i % 2) : rng.Next(0.0f, 1.0f);   // the ends too
            ++n;
            bez   += SameBits(OldSplineBez(c, u), Curves::CubicBezier(c[0], c[1], c[2], c[3], u));
            bezD  += SameBits(OldSplineBezD(c, u), Curves::CubicBezierTangent(c[0], c[1], c[2], c[3], u));
            model += SameBits(OldModelingBez(c[0], c[1], c[2], c[3], u), Curves::CubicBezier(c[0], c[1], c[2], c[3], u));
            dolly += SameBits(OldDollyCatmullRom(c[0], c[1], c[2], c[3], u), Curves::CatmullRomUniform(c[0], c[1], c[2], c[3], u));
        }
        std::printf("  same bits out of %d: Spline Bezier %d, its tangent %d, Modeling Bezier %d, DollyPath Catmull-Rom %d\n",
                    n, bez, bezD, model, dolly);
        CHECK(bez == n); CHECK(bezD == n); CHECK(model == n); CHECK(dolly == n);
    }
    // ---- 2. the DOTween path's formula: the same curve, rounding apart ----------------------------------------------------
    {
        Lcg rng{777u};
        double worst = 0.0; int same = 0, n = 0;
        for (int i = 0; i < 200000; ++i) {
            const float scale = i % 2 ? 100.0f : 1.0f;
            const Vec3 p0 = rng.V(scale), p1 = rng.V(scale), p2 = rng.V(scale), p3 = rng.V(scale);
            const float s = rng.Next(0.0f, 1.0f);
            const Vec3 a = OldTweenCatmullRom(p0, p1, p2, p3, s), b = Curves::CatmullRomUniform(p0, p1, p2, p3, s);
            ++n; same += SameBits(a, b);
            worst = std::max(worst, (double)(a - b).Magnitude() / (double)scale);
        }
        std::printf("  DOTween path: %d of %d exactly equal; largest difference %.3g of the point spread\n", same, n, worst);
        CHECK(worst < 1e-5);
    }

    // ---- 3. real outputs, hashed (compare a run before the change with a run after) ---------------------------------------
    std::uint64_t splineH = meshhash::kSeed, sweepH = meshhash::kSeed, dollyH = meshhash::kSeed, tweenH = meshhash::kSeed;
    {
        Scene scene;
        for (int type = 0; type < 2; ++type)
            for (int closed = 0; closed < 2; ++closed) {
                GameObject* go = scene.CreateGameObject("Spline");
                auto* sp = go->AddComponent<Spline>();
                sp->type = type ? Spline::Type::CatmullRom : Spline::Type::Bezier;
                sp->closed = closed != 0;
                const Vec3 pts[] = {{0, 0, 0}, {4, 1, 2}, {8, 0, -3}, {12, 3, 1}, {15, -2, 6}};
                for (const Vec3& p : pts) sp->AddPoint(p);
                sp->points[2].mode = SplinePoint::Mode::Linear;
                sp->points[3].mode = SplinePoint::Mode::Free;
                sp->points[3].tangentOut = Vec3(1, 2, 0.5f); sp->points[3].tangentIn = Vec3(-2, 0, 1);
                std::vector<Vec3> out;
                for (int k = 0; k <= 256; ++k) {
                    const float t = (float)k / 256.0f;
                    out.push_back(sp->EvaluatePosition(t)); out.push_back(sp->EvaluateTangent(t)); out.push_back(sp->EvaluateUp(t));
                }
                const float len = sp->SampleAtDistance(1e9f).distance;
                for (int k = 0; k <= 64; ++k) { const SplineSample s = sp->SampleAtDistance(len * (float)k / 64.0f); out.push_back(s.position); out.push_back(s.tangent); out.push_back(s.right); }
                splineH = HashVecs(out, splineH);
            }
    }
    {
        const modeling::BezierCurve c = modeling::CurveThrough({{0, 0, 0}, {2, 1, 0}, {4, 0, 2}, {5, 3, 4}, {3, 5, 6}}, false, 0.5f);
        const modeling::BezierCurve cc = modeling::CurveThrough({{0, 0, 0}, {3, 0, 1}, {3, 2, 4}, {-1, 1, 3}}, true, 0.7f);
        sweepH = HashVecs(modeling::SampleCurve(c, 9), sweepH);
        sweepH = HashVecs(modeling::CurvePipe(c, 0.3f, 10, 8, true).vertices, sweepH);
        sweepH = HashVecs(modeling::CurveSweep(cc, {{-0.5f, 0}, {0.5f, 0}, {0.3f, 0.4f}}, true, 6, 0.5f, true).vertices, sweepH);
        sweepH = HashVecs(modeling::CurveRibbon(c, 0.8f, 7, true).vertices, sweepH);
    }
    {
        Scene scene;
        for (int looped = 0; looped < 2; ++looped) {
            GameObject* go = scene.CreateGameObject("Rail");
            auto* dp = go->AddComponent<DollyPath>();
            dp->waypoints = {{0, 0, 0}, {5, 2, 1}, {9, 0, 7}, {3, -1, 12}, {-4, 3, 8}};
            dp->looped = looped != 0;
            std::vector<Vec3> out;
            for (int k = 0; k <= 300; ++k) out.push_back(dp->EvaluatePosition((float)k / 300.0f));
            dollyH = HashVecs(out, dollyH);
        }
    }
    {
        Scene scene;
        GameObject* go = scene.CreateGameObject("Mover");
        DOTween::Path(go, {{0, 0, 0}, {2, 3, 1}, {5, 1, 4}, {7, 4, 2}}, 2.0f, DOTween::PathType::CatmullRom);
        std::vector<Vec3> out;
        for (int i = 0; i < 25; ++i) { scene.Update(0.07f); out.push_back(go->transform->localPosition); }
        tweenH = HashVecs(out, tweenH);
    }
    std::printf("  output hashes: spline %016llx  sweep %016llx  dolly %016llx  tween %016llx\n",
                (unsigned long long)splineH, (unsigned long long)sweepH, (unsigned long long)dollyH, (unsigned long long)tweenH);

    surf::Run();
    TEST_MAIN_RESULT();
}
