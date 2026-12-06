#pragma once
// Scene view gizmos for lights and cameras: the shapes (as world-space line segments) and the drag handles (as
// positions, a drag axis and the value a handle position means). No UI library: the editor projects the segments and
// draws them with ImGui, and tests check the geometry without a window (tests/test_scene_gizmos.cpp).
//
// Written from first principles for this engine (CLAUDE.md rule 19a): pinhole-camera frustum geometry (half height =
// distance * tan(vertical fov / 2), half width = half height * aspect), the right-angle tangent construction for the
// outline of a sphere seen from a point, the closest points of two 3D lines (minimise |P(t) - Q(s)|^2, a 2x2 linear
// system), and the engine's own conventions: a Light shines along its object's +Z (okay/Components/Light.hpp), a
// Camera looks down its local -Z (okay/Components/Camera.hpp), the spot cone's inner edge is spotSoftness of the way
// in from the outer edge (ApplySceneLight), and an orthographic camera's half height is orthographicSize / zoom.
#include "okay/Math/Mathf.hpp"
#include "okay/Math/Vec3.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace oked::gizmo {

using okay::Vec3;

/// A world-space line segment. `strong` lines are drawn at full colour, the others dimmer (inner cone, rays).
struct Seg { Vec3 a, b; bool strong = true; };

/// Where a gizmo sits and how it is turned: position plus its own right, up and forward (unit, at right angles).
/// For a light `fwd` is the way it shines (+Z); for a camera it is the way it looks (-Z of its object).
struct Frame { Vec3 pos{0, 0, 0}, right{1, 0, 0}, up{0, 1, 0}, fwd{0, 0, 1}; };

/// The far plane of a camera frustum is drawn no further than this (a 4000 m far plane would fill the view).
constexpr float kFrustumDrawCap = 25.0f;

inline float Deg2Rad(float d) { return d * 0.017453292519943295f; }
inline float Rad2Deg(float r) { return r * 57.29577951308232f; }

/// Distance the far plane is drawn at: the real far, but never past `cap`, and always a little beyond near.
inline float DrawFar(float nearClip, float farClip, float cap = kFrustumDrawCap) {
    const float n = std::max(nearClip, 0.0f);
    float f = std::min(std::max(farClip, n + 0.01f), std::max(cap, n + 0.01f));
    return f;
}

/// Ring of `seg` segments round `c` in the plane of u and v (unit, at right angles).
inline void AddRing(std::vector<Seg>& out, const Vec3& c, const Vec3& u, const Vec3& v, float r, int seg = 32, bool strong = true) {
    if (!(r > 0.0f) || seg < 3) return;
    Vec3 prev = c + u * r;
    for (int k = 1; k <= seg; ++k) {
        const float a = (float)k / (float)seg * 6.2831853f;
        const Vec3 cur = c + u * (r * std::cos(a)) + v * (r * std::sin(a));
        out.push_back({prev, cur, strong});
        prev = cur;
    }
}

// ---------------------------------------------------------------- cameras

/// What a camera's lens needs for the frustum. `vfovDeg` is the effective vertical angle (after zoom, physical
/// lens and the horizontal-axis option: Camera::VerticalFovDegrees); `orthoHalf` the effective half height.
struct Lens {
    bool  ortho = false;
    float vfovDeg = 60.0f;
    float orthoHalf = 5.0f;
    float aspect = 16.0f / 9.0f;
    float nearClip = 0.3f;
    float farClip = 1000.0f;
};

/// Half width and half height of the frustum's cross-section `dist` in front of the camera.
inline void FrustumHalfSize(const Lens& l, float dist, float& halfW, float& halfH) {
    const float aspect = l.aspect > 1e-4f ? l.aspect : 1.0f;
    if (l.ortho) halfH = std::max(l.orthoHalf, 1e-4f);
    else halfH = dist * std::tan(Deg2Rad(okay::Mathf::Clamp(l.vfovDeg, 0.01f, 179.0f)) * 0.5f);
    halfW = halfH * aspect;
}

/// The 8 corners of the drawn frustum: [0..3] the near rectangle, [4..7] the (capped) far rectangle, each in the
/// order top-right, top-left, bottom-left, bottom-right. An orthographic box starts at the camera (it sees everything
/// in its box whatever the near plane, see Camera::ProjectionMatrix).
inline std::array<Vec3, 8> FrustumCorners(const Frame& f, const Lens& l, float cap = kFrustumDrawCap) {
    const float n = l.ortho ? 0.0f : std::max(l.nearClip, 1e-3f);
    const float fa = DrawFar(n, l.farClip, cap);
    std::array<Vec3, 8> c{};
    const float d[2] = {n, fa};
    for (int k = 0; k < 2; ++k) {
        float hw, hh; FrustumHalfSize(l, d[k], hw, hh);
        const Vec3 m = f.pos + f.fwd * d[k];
        c[k * 4 + 0] = m + f.right * hw + f.up * hh;
        c[k * 4 + 1] = m - f.right * hw + f.up * hh;
        c[k * 4 + 2] = m - f.right * hw - f.up * hh;
        c[k * 4 + 3] = m + f.right * hw - f.up * hh;
    }
    return c;
}

/// The frustum as segments: both rectangles, the four side edges, lines from the camera to the near corners
/// (perspective), and the "up" triangle standing on the far rectangle's top edge.
inline std::vector<Seg> CameraFrustum(const Frame& f, const Lens& l, float cap = kFrustumDrawCap) {
    std::vector<Seg> s;
    const auto c = FrustumCorners(f, l, cap);
    for (int i = 0; i < 4; ++i) {
        s.push_back({c[i], c[(i + 1) % 4], true});
        s.push_back({c[4 + i], c[4 + (i + 1) % 4], true});
        s.push_back({c[i], c[4 + i], true});
        if (!l.ortho) s.push_back({f.pos, c[i], false});
    }
    // Up marker: a triangle on top of the far rectangle, a third of its width, pointing along the camera's up.
    const Vec3 tl = c[5], tr = c[4];
    const Vec3 mid = (tl + tr) * 0.5f;
    const float w = (tr - tl).Magnitude();
    const Vec3 a = mid - f.right * (w / 6.0f), b = mid + f.right * (w / 6.0f), apex = mid + f.up * (w / 6.0f);
    s.push_back({a, apex, true}); s.push_back({apex, b, true}); s.push_back({b, a, true});
    return s;
}

// ---------------------------------------------------------------- lights

enum class LightKind { Directional = 0, Point = 1, Spot = 2, Area = 3 };   // the same values as okay::Light::Type

/// What a light's gizmo needs (copied from okay::Light so this file does not depend on the component).
struct LightShape {
    LightKind kind = LightKind::Point;
    float range = 10.0f;
    float spotAngleDeg = 45.0f;   // full outer angle
    float spotSoftness = 0.5f;    // 0..1: the inner edge's share of the way from the outer edge to the axis
    float areaW = 0.0f, areaH = 0.0f;
};

/// Outer half angle of a spot cone, in radians (the same clamp the gizmo has always used: 0.5..89.5 degrees).
inline float SpotOuterHalf(float spotAngleDeg) { return Deg2Rad(okay::Mathf::Clamp(spotAngleDeg * 0.5f, 0.5f, 89.5f)); }
/// Inner half angle: the shading's full-brightness cone (ApplySceneLight: half * (1 - softness)).
inline float SpotInnerHalf(float spotAngleDeg, float softness) {
    return SpotOuterHalf(spotAngleDeg) * (1.0f - okay::Mathf::Clamp(softness, 0.0f, 1.0f));
}
/// Radius of a cone of half angle `half` (radians) at distance `range` along its axis.
inline float ConeRadius(float half, float range) { return std::max(range, 0.0f) * std::tan(half); }

/// The outline of a sphere (centre c, radius r) seen from `eye`: a circle at right angles to the view line. The lines
/// from the eye that just touch the sphere meet it at a right angle to the radius, so with d = |c - eye| the circle
/// sits r^2/d nearer the eye than c and has radius r * sqrt(d^2 - r^2) / d. False when the eye is inside the sphere.
inline bool SphereSilhouette(const Vec3& c, float r, const Vec3& eye, Vec3& outCentre, float& outRadius, Vec3& outNormal) {
    const Vec3 v = c - eye;
    const float d = v.Magnitude();
    if (!(r > 0.0f) || d <= r * 1.0001f) return false;
    outNormal = v * (1.0f / d);
    outCentre = c - outNormal * (r * r / d);
    outRadius = r * std::sqrt(d * d - r * r) / d;
    return true;
}

/// Any two unit vectors at right angles to `n` (and to each other).
inline void Perpendiculars(const Vec3& n, Vec3& u, Vec3& v) {
    const Vec3 t = std::fabs(n.y) < 0.9f ? Vec3{0, 1, 0} : Vec3{1, 0, 0};
    u = Vec3::Cross(n, t).Normalized();
    v = Vec3::Cross(n, u);
}

/// A light's shape as segments. Point (and an Area light with no panel size): three range rings and, given an eye,
/// the outline circle facing the view. Spot: the outer cone (four edges and its rim) and the inner cone's rim
/// (dim). Directional: an arrow plus parallel rays round a small disc. Area: the panel rectangle with its facing
/// arrow, plus the range rings (an area light reaches `range` like a point light).
inline std::vector<Seg> LightGizmo(const Frame& f, const LightShape& l, const Vec3* eye = nullptr) {
    std::vector<Seg> s;
    const float range = std::max(l.range, 0.0f);
    auto rangeSphere = [&]() {
        const Vec3 X{1, 0, 0}, Y{0, 1, 0}, Z{0, 0, 1};
        AddRing(s, f.pos, X, Y, range, 40, false);
        AddRing(s, f.pos, X, Z, range, 40, false);
        AddRing(s, f.pos, Y, Z, range, 40, false);
        Vec3 sc, sn; float sr;
        if (eye && SphereSilhouette(f.pos, range, *eye, sc, sr, sn)) {
            Vec3 u, v; Perpendiculars(sn, u, v);
            AddRing(s, sc, u, v, sr, 48, true);
        }
    };
    switch (l.kind) {
    case LightKind::Point: rangeSphere(); break;
    case LightKind::Spot: {
        const float oh = SpotOuterHalf(l.spotAngleDeg), ih = SpotInnerHalf(l.spotAngleDeg, l.spotSoftness);
        const Vec3 base = f.pos + f.fwd * range;
        const float ro = ConeRadius(oh, range), ri = ConeRadius(ih, range);
        AddRing(s, base, f.right, f.up, ro, 40, true);
        const Vec3 rim[4] = {f.right, f.right * -1.0f, f.up, f.up * -1.0f};
        for (const Vec3& d : rim) s.push_back({f.pos, base + d * ro, true});
        if (ri > 1e-4f && ri < ro * 0.999f) {
            AddRing(s, base, f.right, f.up, ri, 32, false);
            for (const Vec3& d : rim) s.push_back({f.pos, base + d * ri, false});
        }
        s.push_back({f.pos, base, false});   // the axis
        break;
    }
    case LightKind::Directional: {
        // A disc of rays shining the same way, the look of light from very far away.
        const float r = 0.35f, len = 1.2f;
        AddRing(s, f.pos, f.right, f.up, r, 24, true);
        for (int k = 0; k < 8; ++k) {
            const float a = (float)k / 8.0f * 6.2831853f;
            const Vec3 o = f.pos + f.right * (r * std::cos(a)) + f.up * (r * std::sin(a));
            s.push_back({o, o + f.fwd * len, false});
        }
        const Vec3 tip = f.pos + f.fwd * (len * 1.35f);
        s.push_back({f.pos, tip, true});
        s.push_back({tip, tip - f.fwd * 0.3f + f.up * 0.14f, true});
        s.push_back({tip, tip - f.fwd * 0.3f - f.up * 0.14f, true});
        s.push_back({tip, tip - f.fwd * 0.3f + f.right * 0.14f, true});
        s.push_back({tip, tip - f.fwd * 0.3f - f.right * 0.14f, true});
        break;
    }
    case LightKind::Area: {
        rangeSphere();
        const float hw = std::max(l.areaW, 0.0f) * 0.5f, hh = std::max(l.areaH, 0.0f) * 0.5f;
        float arrow = 0.5f;
        if (hw > 0.0f && hh > 0.0f) {
            const Vec3 q[4] = {f.pos + f.right * hw + f.up * hh, f.pos - f.right * hw + f.up * hh,
                               f.pos - f.right * hw - f.up * hh, f.pos + f.right * hw - f.up * hh};
            for (int i = 0; i < 4; ++i) s.push_back({q[i], q[(i + 1) % 4], true});
            s.push_back({q[0], q[2], false}); s.push_back({q[1], q[3], false});   // the panel's diagonals
            arrow = std::max(0.3f, 0.6f * std::max(hw, hh));
        } else {
            AddRing(s, f.pos, f.right, f.up, 0.2f, 20, true);   // no panel size: a small disc shows the facing
        }
        const Vec3 tip = f.pos + f.fwd * arrow;
        s.push_back({f.pos, tip, true});
        s.push_back({tip, tip - f.fwd * (arrow * 0.25f) + f.up * (arrow * 0.12f), true});
        s.push_back({tip, tip - f.fwd * (arrow * 0.25f) - f.up * (arrow * 0.12f), true});
        break;
    }
    }
    return s;
}

// ---------------------------------------------------------------- handles

/// What a handle changes.
enum class HandleKind {
    Range,          // point / spot / area range
    SpotOuter,      // spot outer (full) angle
    SpotInner,      // spot inner edge (writes spotSoftness)
    AreaWidth, AreaHeight,
    CamFov,         // perspective field of view
    CamOrthoSize,   // orthographic size
    CamNear, CamFar,
};

/// A handle: where it is drawn, and the line it slides along (origin + unit direction). The handle's value is a
/// function of how far along that line the mouse is (see ValueFromAxisParam).
struct Handle {
    HandleKind kind;
    Vec3 pos;
    Vec3 axisOrigin, axisDir;
};

/// Smallest distance of a spot's inner-edge handle from the cone's axis, as a share of the rim radius (see LightHandles).
constexpr float kMinInnerHandle = 0.15f;

/// Handles for a selected light (none for a directional light, which has no size or reach to drag).
inline std::vector<Handle> LightHandles(const Frame& f, const LightShape& l) {
    std::vector<Handle> h;
    const float range = std::max(l.range, 0.0f);
    if (l.kind == LightKind::Point || l.kind == LightKind::Area) {
        const Vec3 d[6] = {f.right, f.right * -1.0f, f.up, f.up * -1.0f, f.fwd, f.fwd * -1.0f};
        for (const Vec3& v : d) h.push_back({HandleKind::Range, f.pos + v * range, f.pos, v});
    }
    if (l.kind == LightKind::Spot) {
        const Vec3 base = f.pos + f.fwd * range;
        h.push_back({HandleKind::Range, base, f.pos, f.fwd});
        const float ro = ConeRadius(SpotOuterHalf(l.spotAngleDeg), range);
        // The inner-edge dots sit at least kMinInnerHandle of the rim radius out from the axis: at softness 1 the inner
        // cone has no width, and dots on the axis would sit on the range dot, which wins the click, so the inner edge
        // could never be dragged out again.
        const float ri = std::max(ConeRadius(SpotInnerHalf(l.spotAngleDeg, l.spotSoftness), range), kMinInnerHandle * ro);
        h.push_back({HandleKind::SpotOuter, base + f.right * ro, base, f.right});
        h.push_back({HandleKind::SpotOuter, base - f.right * ro, base, f.right * -1.0f});
        h.push_back({HandleKind::SpotInner, base + f.up * ri, base, f.up});
        h.push_back({HandleKind::SpotInner, base - f.up * ri, base, f.up * -1.0f});
    }
    if (l.kind == LightKind::Area && l.areaW > 0.0f && l.areaH > 0.0f) {
        h.push_back({HandleKind::AreaWidth, f.pos + f.right * (l.areaW * 0.5f), f.pos, f.right});
        h.push_back({HandleKind::AreaWidth, f.pos - f.right * (l.areaW * 0.5f), f.pos, f.right * -1.0f});
        h.push_back({HandleKind::AreaHeight, f.pos + f.up * (l.areaH * 0.5f), f.pos, f.up});
        h.push_back({HandleKind::AreaHeight, f.pos - f.up * (l.areaH * 0.5f), f.pos, f.up * -1.0f});
    }
    return h;
}

/// Handles for a selected camera: near and far on the view axis, and the lens (fov or ortho size) on the top and
/// bottom edges of the drawn far rectangle.
inline std::vector<Handle> CameraHandles(const Frame& f, const Lens& l, float cap = kFrustumDrawCap) {
    std::vector<Handle> h;
    const float n = std::max(l.nearClip, 1e-3f);
    const float fa = DrawFar(l.ortho ? 0.0f : n, l.farClip, cap);
    if (!l.ortho) h.push_back({HandleKind::CamNear, f.pos + f.fwd * n, f.pos, f.fwd});
    h.push_back({HandleKind::CamFar, f.pos + f.fwd * fa, f.pos, f.fwd});
    float hw, hh; FrustumHalfSize(l, fa, hw, hh);
    const Vec3 m = f.pos + f.fwd * fa;
    const HandleKind k = l.ortho ? HandleKind::CamOrthoSize : HandleKind::CamFov;
    h.push_back({k, m + f.up * hh, m, f.up});
    h.push_back({k, m - f.up * hh, m, f.up * -1.0f});
    return h;
}

/// Closest point on the line o + d*t to the ray ro + rd*s: returns t (d and rd need not be unit). Found by setting
/// both partial derivatives of |o + d t - ro - rd s|^2 to zero. `ok` is false when the two are (nearly) parallel.
inline float ClosestParamToRay(const Vec3& o, const Vec3& d, const Vec3& ro, const Vec3& rd, bool* ok = nullptr) {
    const Vec3 w = o - ro;
    const float a = Vec3::Dot(d, d), b = Vec3::Dot(d, rd), c = Vec3::Dot(rd, rd);
    const float dd = Vec3::Dot(d, w), e = Vec3::Dot(rd, w);
    const float den = a * c - b * b;
    if (std::fabs(den) <= 1e-8f * a * c || a <= 0.0f) { if (ok) *ok = false; return 0.0f; }
    if (ok) *ok = true;
    return (b * e - c * dd) / den;
}

/// The values a handle drag can change. A drag starts from the values when the mouse went down (`start`) and
/// produces the new ones; fields a handle does not own are copied through unchanged.
struct Values {
    float range = 10.0f;
    float spotAngleDeg = 45.0f, spotSoftness = 0.5f;
    float areaW = 0.0f, areaH = 0.0f;
    float vfovDeg = 60.0f;      // effective vertical fov (see Lens)
    float orthoHalf = 5.0f;     // effective ortho half height
    float nearClip = 0.3f, farClip = 1000.0f;
};

/// Limits a dragged value is kept inside.
constexpr float kMinRange = 0.01f, kMinArea = 0.01f, kMinSpot = 1.0f, kMaxSpot = 179.0f;
constexpr float kMinFov = 1.0f, kMaxFov = 179.0f, kMinOrtho = 0.01f, kMinNear = 0.01f, kNearFarGap = 0.01f;

/// New values for handle `k` when the mouse is `t` along the handle's axis (t from ClosestParamToRay; the axis origin
/// and direction are those of the handle at drag start). `drawDist` is how far the drag-start far rectangle was drawn
/// (the lens handles sit there), `cap` the frustum draw cap: a far plane already beyond the cap is scaled by how far
/// the handle moved (far * t / cap) so a 4000 m far plane can still be dragged without jumping to the cap.
inline Values ValueFromAxisParam(HandleKind k, const Values& start, float t, float drawDist = 0.0f, float cap = kFrustumDrawCap) {
    Values v = start;
    switch (k) {
    case HandleKind::Range:      v.range = std::max(kMinRange, t); break;
    case HandleKind::SpotOuter: {
        const float r = std::max(start.range, kMinRange);
        v.spotAngleDeg = okay::Mathf::Clamp(2.0f * Rad2Deg(std::atan2(std::max(t, 0.0f), r)), kMinSpot, kMaxSpot);
        break;
    }
    case HandleKind::SpotInner: {
        const float r = std::max(start.range, kMinRange);
        const float outer = SpotOuterHalf(start.spotAngleDeg);
        const float inner = std::atan2(std::max(t, 0.0f), r);
        v.spotSoftness = okay::Mathf::Clamp(1.0f - inner / outer, 0.0f, 1.0f);
        break;
    }
    case HandleKind::AreaWidth:  v.areaW = std::max(kMinArea, 2.0f * t); break;
    case HandleKind::AreaHeight: v.areaH = std::max(kMinArea, 2.0f * t); break;
    case HandleKind::CamFov: {
        const float d = std::max(drawDist, 1e-3f);
        v.vfovDeg = okay::Mathf::Clamp(2.0f * Rad2Deg(std::atan2(std::max(t, 0.0f), d)), kMinFov, kMaxFov);
        break;
    }
    case HandleKind::CamOrthoSize: v.orthoHalf = std::max(kMinOrtho, t); break;
    case HandleKind::CamNear:
        v.nearClip = okay::Mathf::Clamp(t, kMinNear, std::max(kMinNear, start.farClip - kNearFarGap));
        break;
    case HandleKind::CamFar: {
        float f = start.farClip > cap ? start.farClip * (t / std::max(cap, 1e-3f)) : t;
        v.farClip = std::max(f, start.nearClip + kNearFarGap);
        break;
    }
    }
    return v;
}

// ---------------------------------------------------------------- camera fields from an effective lens

/// The camera's own `fieldOfView` that gives effective vertical angle `vfovDeg`, undoing zoom (zoom divides the
/// tangent of the half angle) and the horizontal-axis option (the field then holds the horizontal angle).
inline float FieldOfViewFromVertical(float vfovDeg, float zoom, bool horizontalAxis, float aspect) {
    float th = std::tan(Deg2Rad(okay::Mathf::Clamp(vfovDeg, kMinFov, kMaxFov)) * 0.5f);
    if (zoom > 0.01f && std::fabs(zoom - 1.0f) > 1e-4f) th *= zoom;
    if (horizontalAxis && aspect > 1e-4f) th *= aspect;
    return okay::Mathf::Clamp(2.0f * Rad2Deg(std::atan(th)), kMinFov, kMaxFov);
}
/// A physical camera's focal length (mm) that gives effective vertical angle `vfovDeg` on its sensor.
inline float FocalLengthFromVertical(float vfovDeg, float zoom, float sensorHeight) {
    float th = std::tan(Deg2Rad(okay::Mathf::Clamp(vfovDeg, kMinFov, kMaxFov)) * 0.5f);
    if (zoom > 0.01f && std::fabs(zoom - 1.0f) > 1e-4f) th *= zoom;
    return std::max(0.01f, sensorHeight / (2.0f * th));
}

// ---------------------------------------------------------------- icons

/// How big a light or camera icon is drawn, as a multiple of its normal size, for an object `dist` metres from the
/// view: full size at 10 m, gently bigger when near and smaller when far (square root, so it never vanishes or
/// fills the view), kept between 0.6 and 1.5.
inline float IconScale(float dist) {
    const float d = std::max(dist, 0.01f);
    return okay::Mathf::Clamp(std::sqrt(10.0f / d), 0.6f, 1.5f);
}

/// Index of the icon nearest `mouse` (screen pixels) within its own radius, or -1. Icons are (x, y, radius).
struct IconHit { float x, y, r; };
inline int PickIcon(const std::vector<IconHit>& icons, float mx, float my) {
    int best = -1; float bestD = 1e30f;
    for (int i = 0; i < (int)icons.size(); ++i) {
        const float dx = mx - icons[(std::size_t)i].x, dy = my - icons[(std::size_t)i].y, d2 = dx * dx + dy * dy;
        const float r = icons[(std::size_t)i].r;
        if (d2 <= r * r && d2 < bestD) { bestD = d2; best = i; }
    }
    return best;
}

} // namespace oked::gizmo
