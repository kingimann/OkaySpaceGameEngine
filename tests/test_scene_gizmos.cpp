#include "test_framework.hpp"
#include "SceneGizmos.hpp"
#include <cmath>
#include <vector>

// The Scene view's light and camera gizmos (editor/SceneGizmos.hpp): frustum corners, the far-plane cap, the orthographic
// box, cone radii, the sphere outline, handle placement, handle drags turned into clamped values, the camera fields
// written back from a dragged lens, icon size and icon picking. Expected numbers are worked out by hand in the comments.
using namespace oked::gizmo;
using okay::Vec3;

static bool Near(const Vec3& a, const Vec3& b, float eps = 1e-4f) {
    return std::fabs(a.x - b.x) <= eps && std::fabs(a.y - b.y) <= eps && std::fabs(a.z - b.z) <= eps;
}

int main() {
    RUN_SUITE("scene_gizmos");

    // A camera at the origin looking down -Z (the engine's camera convention), right +X, up +Y.
    Frame cam; cam.pos = {0, 0, 0}; cam.right = {1, 0, 0}; cam.up = {0, 1, 0}; cam.fwd = {0, 0, -1};

    {   // Perspective: 90 degree vertical fov, aspect 2, near 1, far 10. tan(45) = 1, so at distance d the half height
        // is d and the half width 2d.
        Lens l; l.vfovDeg = 90.0f; l.aspect = 2.0f; l.nearClip = 1.0f; l.farClip = 10.0f;
        const auto c = FrustumCorners(cam, l);
        CHECK(Near(c[0], Vec3{2, 1, -1}));      // near top-right
        CHECK(Near(c[2], Vec3{-2, -1, -1}));    // near bottom-left
        CHECK(Near(c[4], Vec3{20, 10, -10}));   // far top-right
        CHECK(Near(c[6], Vec3{-20, -10, -10})); // far bottom-left
        float hw, hh; FrustumHalfSize(l, 3.0f, hw, hh);
        CHECK_NEAR(hh, 3.0f, 1e-4); CHECK_NEAR(hw, 6.0f, 1e-4);
        // 4 near edges + 4 far edges + 4 sides + 4 lines from the eye + 3 for the up triangle.
        const auto segs = CameraFrustum(cam, l);
        CHECK((int)segs.size() == 19);
        // The up triangle stands on the far top edge (y = 10) and points up (+Y): its apex is above the edge.
        bool apexAbove = false;
        for (const Seg& s : segs) if (s.a.y > 10.5f || s.b.y > 10.5f) apexAbove = true;
        CHECK(apexAbove);
    }
    {   // 60 degree fov: half height at distance 2 is 2 * tan(30) = 1.1547.
        Lens l; l.vfovDeg = 60.0f; l.aspect = 1.0f;
        float hw, hh; FrustumHalfSize(l, 2.0f, hw, hh);
        CHECK_NEAR(hh, 1.1547005f, 1e-4); CHECK_NEAR(hw, hh, 1e-6);
    }
    {   // The far plane is drawn at the cap, not at 4000 m; a far inside the cap is drawn where it is.
        CHECK_NEAR(DrawFar(0.3f, 4000.0f), kFrustumDrawCap, 1e-5);
        CHECK_NEAR(DrawFar(0.3f, 12.0f), 12.0f, 1e-5);
        CHECK_NEAR(DrawFar(5.0f, 5.0f), 5.01f, 1e-4);          // far not beyond near: just past near
        Lens l; l.vfovDeg = 90.0f; l.aspect = 1.0f; l.nearClip = 0.3f; l.farClip = 4000.0f;
        const auto c = FrustumCorners(cam, l);
        CHECK_NEAR(c[4].z, -kFrustumDrawCap, 1e-4);
    }
    {   // Orthographic: a box of half height orthoHalf and half width orthoHalf * aspect, from the camera to the far.
        Lens l; l.ortho = true; l.orthoHalf = 5.0f; l.aspect = 1.5f; l.nearClip = 0.3f; l.farClip = 20.0f;
        const auto c = FrustumCorners(cam, l);
        CHECK(Near(c[0], Vec3{7.5f, 5, 0}));
        CHECK(Near(c[4], Vec3{7.5f, 5, -20}));
        CHECK(Near(c[6], Vec3{-7.5f, -5, -20}));
        const auto segs = CameraFrustum(cam, l);
        CHECK((int)segs.size() == 15);                          // no lines from the eye: the box has parallel sides
        const auto hs = CameraHandles(cam, l);
        bool hasNear = false, hasOrtho = false;
        for (const Handle& h : hs) { hasNear |= h.kind == HandleKind::CamNear; hasOrtho |= h.kind == HandleKind::CamOrthoSize; }
        CHECK(!hasNear && hasOrtho);
    }

    // A light at (1, 2, 3) shining along +Z.
    Frame lf; lf.pos = {1, 2, 3}; lf.right = {1, 0, 0}; lf.up = {0, 1, 0}; lf.fwd = {0, 0, 1};
    {   // Cone radius: 90 degree spot (half 45) at range 10 has radius 10; 60 degree (half 30) at range 3 has sqrt(3).
        CHECK_NEAR(ConeRadius(SpotOuterHalf(90.0f), 10.0f), 10.0f, 1e-4);
        CHECK_NEAR(ConeRadius(SpotOuterHalf(60.0f), 3.0f), std::sqrt(3.0f), 1e-4);
        // Inner edge: softness 0.5 halves the half angle (45 -> 22.5 degrees).
        CHECK_NEAR(SpotInnerHalf(90.0f, 0.5f), Deg2Rad(22.5f), 1e-5);
        CHECK_NEAR(SpotInnerHalf(90.0f, 0.0f), SpotOuterHalf(90.0f), 1e-6);
        // Spot handles: range on the axis at the base, outer on the rim, inner on the inner rim.
        LightShape s; s.kind = LightKind::Spot; s.range = 10.0f; s.spotAngleDeg = 90.0f; s.spotSoftness = 0.5f;
        const auto hs = LightHandles(lf, s);
        CHECK((int)hs.size() == 5);
        CHECK(hs[0].kind == HandleKind::Range && Near(hs[0].pos, Vec3{1, 2, 13}));
        CHECK(hs[1].kind == HandleKind::SpotOuter && Near(hs[1].pos, Vec3{11, 2, 13}));
        CHECK(hs[3].kind == HandleKind::SpotInner && Near(hs[3].pos, Vec3{1, 2 + 10.0f * std::tan(Deg2Rad(22.5f)), 13}, 1e-3f));
        const auto segs = LightGizmo(lf, s);
        CHECK(!segs.empty());
        // Softness 1: the inner cone has no width, but its dots stay 0.15 of the rim radius (10, the 45 degree half
        // angle at range 10) off the axis, 1.5 m, so they do not sit on the range dot and can still be dragged out.
        LightShape s1 = s; s1.spotSoftness = 1.0f;
        const auto h1 = LightHandles(lf, s1);
        CHECK(h1[3].kind == HandleKind::SpotInner && Near(h1[3].pos, Vec3{1, 3.5f, 13}, 1e-3f));
        CHECK(!Near(h1[3].pos, h1[0].pos, 0.5f) && !Near(h1[4].pos, h1[0].pos, 0.5f));
    }
    {   // Sphere outline: radius 3 seen from 5 m away. The touching lines are 4 long (3-4-5 triangle), the circle sits
        // 9/5 = 1.8 nearer the eye than the centre and has radius 3 * 4 / 5 = 2.4.
        Vec3 c, n; float r;
        CHECK(SphereSilhouette(Vec3{0, 0, 0}, 3.0f, Vec3{0, 0, 5}, c, r, n));
        CHECK(Near(c, Vec3{0, 0, 1.8f})); CHECK_NEAR(r, 2.4f, 1e-4); CHECK(Near(n, Vec3{0, 0, -1}));
        CHECK(!SphereSilhouette(Vec3{0, 0, 0}, 3.0f, Vec3{0, 0, 2}, c, r, n));   // eye inside: no outline
        // A point light gives 3 rings of 40 plus a 48-segment outline when it has an eye; without one just the rings.
        LightShape p; p.kind = LightKind::Point; p.range = 3.0f;
        const Vec3 eye{0, 0, 30};
        CHECK((int)LightGizmo(lf, p, &eye).size() == 3 * 40 + 48);
        CHECK((int)LightGizmo(lf, p).size() == 3 * 40);
        CHECK((int)LightHandles(lf, p).size() == 6);
    }
    {   // Area light 4 x 2: the panel's corners are 2 and 1 from the centre, and its handles sit on the edge midpoints.
        LightShape a; a.kind = LightKind::Area; a.range = 5.0f; a.areaW = 4.0f; a.areaH = 2.0f;
        const auto segs = LightGizmo(lf, a);
        bool corner = false;
        for (const Seg& s : segs) if (Near(s.a, Vec3{3, 3, 3}) || Near(s.b, Vec3{3, 3, 3})) corner = true;
        CHECK(corner);
        const auto hs = LightHandles(lf, a);
        bool w = false, h = false;
        for (const Handle& hh : hs) {
            if (hh.kind == HandleKind::AreaWidth && Near(hh.pos, Vec3{3, 2, 3})) w = true;
            if (hh.kind == HandleKind::AreaHeight && Near(hh.pos, Vec3{1, 3, 3})) h = true;
        }
        CHECK(w && h);
        // A directional light has nothing to drag.
        LightShape d; d.kind = LightKind::Directional;
        CHECK(LightHandles(lf, d).empty());
        CHECK(!LightGizmo(lf, d).empty());
    }
    {   // The closest point on an axis to a mouse ray. Axis: the X axis. Ray: from (3, 5, 0) straight down -Y: t = 3.
        bool ok = false;
        CHECK_NEAR(ClosestParamToRay(Vec3{0, 0, 0}, Vec3{1, 0, 0}, Vec3{3, 5, 0}, Vec3{0, -1, 0}, &ok), 3.0f, 1e-5);
        CHECK(ok);
        // Skew lines: ray along -Z through (2, 1, 10): the closest axis point is still x = 2.
        CHECK_NEAR(ClosestParamToRay(Vec3{0, 0, 0}, Vec3{1, 0, 0}, Vec3{2, 1, 10}, Vec3{0, 0, -1}, &ok), 2.0f, 1e-5);
        // A non-unit axis returns t in its own units (half).
        CHECK_NEAR(ClosestParamToRay(Vec3{0, 0, 0}, Vec3{2, 0, 0}, Vec3{3, 5, 0}, Vec3{0, -1, 0}, &ok), 1.5f, 1e-5);
        // Parallel: not ok.
        ClosestParamToRay(Vec3{0, 0, 0}, Vec3{1, 0, 0}, Vec3{0, 1, 0}, Vec3{1, 0, 0}, &ok);
        CHECK(!ok);
    }
    {   // Drags to values, with clamps.
        Values s; s.range = 10.0f; s.spotAngleDeg = 90.0f; s.spotSoftness = 0.5f; s.nearClip = 0.3f; s.farClip = 20.0f;
        CHECK_NEAR(ValueFromAxisParam(HandleKind::Range, s, 7.5f).range, 7.5f, 1e-5);
        CHECK_NEAR(ValueFromAxisParam(HandleKind::Range, s, -3.0f).range, kMinRange, 1e-6);   // never negative
        // Rim at radius 10 on a range-10 cone is 45 degrees half, 90 full; radius sqrt(3)*10/3 (= tan 30 * 10) gives 60.
        CHECK_NEAR(ValueFromAxisParam(HandleKind::SpotOuter, s, 10.0f).spotAngleDeg, 90.0f, 1e-3);
        CHECK_NEAR(ValueFromAxisParam(HandleKind::SpotOuter, s, 10.0f * std::tan(Deg2Rad(30.0f))).spotAngleDeg, 60.0f, 1e-3);
        CHECK_NEAR(ValueFromAxisParam(HandleKind::SpotOuter, s, 1e6f).spotAngleDeg, kMaxSpot, 1e-3);   // clamped
        CHECK_NEAR(ValueFromAxisParam(HandleKind::SpotOuter, s, 0.0f).spotAngleDeg, kMinSpot, 1e-3);
        // Inner rim at tan(22.5)*10 on a 90 degree cone is half way in: softness 0.5. On the axis: softness 1. Past the
        // outer rim: softness 0 (the inner edge cannot leave the cone).
        CHECK_NEAR(ValueFromAxisParam(HandleKind::SpotInner, s, 10.0f * std::tan(Deg2Rad(22.5f))).spotSoftness, 0.5f, 1e-4);
        CHECK_NEAR(ValueFromAxisParam(HandleKind::SpotInner, s, 0.0f).spotSoftness, 1.0f, 1e-5);
        CHECK_NEAR(ValueFromAxisParam(HandleKind::SpotInner, s, 50.0f).spotSoftness, 0.0f, 1e-5);
        // Area handles sit at half the size from the centre.
        CHECK_NEAR(ValueFromAxisParam(HandleKind::AreaWidth, s, 1.5f).areaW, 3.0f, 1e-5);
        CHECK_NEAR(ValueFromAxisParam(HandleKind::AreaHeight, s, -1.0f).areaH, kMinArea, 1e-6);
        // FOV: a lens handle 10 m out at height 10 is a 90 degree view.
        CHECK_NEAR(ValueFromAxisParam(HandleKind::CamFov, s, 10.0f, 10.0f).vfovDeg, 90.0f, 1e-3);
        CHECK_NEAR(ValueFromAxisParam(HandleKind::CamFov, s, 1e7f, 10.0f).vfovDeg, kMaxFov, 1e-3);
        CHECK_NEAR(ValueFromAxisParam(HandleKind::CamOrthoSize, s, 3.25f).orthoHalf, 3.25f, 1e-5);
        // Near stays below far; far stays above near.
        CHECK_NEAR(ValueFromAxisParam(HandleKind::CamNear, s, 2.0f).nearClip, 2.0f, 1e-5);
        CHECK_NEAR(ValueFromAxisParam(HandleKind::CamNear, s, 50.0f).nearClip, 20.0f - kNearFarGap, 1e-4);
        CHECK_NEAR(ValueFromAxisParam(HandleKind::CamNear, s, -1.0f).nearClip, kMinNear, 1e-6);
        CHECK_NEAR(ValueFromAxisParam(HandleKind::CamFar, s, 15.0f).farClip, 15.0f, 1e-5);
        CHECK_NEAR(ValueFromAxisParam(HandleKind::CamFar, s, 0.0f).farClip, 0.3f + kNearFarGap, 1e-5);
        // A far beyond the cap scales with the handle: the handle sits at the cap, so moving it to twice the cap doubles it.
        Values big = s; big.farClip = 4000.0f;
        CHECK_NEAR(ValueFromAxisParam(HandleKind::CamFar, big, kFrustumDrawCap).farClip, 4000.0f, 1e-2);
        CHECK_NEAR(ValueFromAxisParam(HandleKind::CamFar, big, 2.0f * kFrustumDrawCap).farClip, 8000.0f, 1e-1);
    }
    {   // Camera fields from a dragged effective lens.
        CHECK_NEAR(FieldOfViewFromVertical(60.0f, 1.0f, false, 1.0f), 60.0f, 1e-3);
        // Zoom 2 halves the tangent, so an effective 2*atan(0.5) needs a field of 90 degrees.
        CHECK_NEAR(FieldOfViewFromVertical(2.0f * Rad2Deg(std::atan(0.5f)), 2.0f, false, 1.0f), 90.0f, 1e-3);
        // Horizontal axis, aspect 2: an effective vertical of 2*atan(0.5) is a horizontal of 90.
        CHECK_NEAR(FieldOfViewFromVertical(2.0f * Rad2Deg(std::atan(0.5f)), 1.0f, true, 2.0f), 90.0f, 1e-3);
        // Physical lens: 24 mm sensor, vertical 2*atan(12/50) needs a 50 mm lens.
        CHECK_NEAR(FocalLengthFromVertical(2.0f * Rad2Deg(std::atan(12.0f / 50.0f)), 1.0f, 24.0f), 50.0f, 1e-2);
    }
    {   // Icons: normal size at 10 m, bigger near (clamped at 1.5), smaller far (clamped at 0.6).
        CHECK_NEAR(IconScale(10.0f), 1.0f, 1e-5);
        CHECK_NEAR(IconScale(2.5f), 1.5f, 1e-5);       // sqrt(4) = 2, clamped
        CHECK_NEAR(IconScale(40.0f), 0.6f, 1e-5);      // sqrt(0.25) = 0.5, clamped
        CHECK(IconScale(5.0f) > 1.0f && IconScale(20.0f) < 1.0f);
        std::vector<IconHit> icons{{100, 100, 12}, {110, 100, 12}, {300, 300, 8}};
        CHECK(PickIcon(icons, 108, 100) == 1);          // nearest of two overlapping icons
        CHECK(PickIcon(icons, 300, 309) == -1);         // just outside the radius
        CHECK(PickIcon(icons, 302, 302) == 2);
        CHECK(PickIcon({}, 0, 0) == -1);
    }

    TEST_MAIN_RESULT();
}
