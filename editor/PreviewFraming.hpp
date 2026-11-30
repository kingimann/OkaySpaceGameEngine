#pragma once
// How the editor's small 3D pictures frame an object (round 8: moved out of main.cpp so it can be tested): the Project panel's
// model and prefab thumbnails and the Animation tab's live preview. Written from the plain geometry of a view frustum and a
// bounding sphere; no other project's code.
#include "okay/Math/Bounds.hpp"
#include "okay/Math/Vec3.hpp"
#include "okay/Scene/GameObject.hpp"
#include "okay/Scene/Scene.hpp"
#include "okay/Scene/Transform.hpp"
#include <algorithm>
#include <cmath>
#include <functional>
#include <vector>

namespace oked {

/// What to aim at and how big it is: the centre and the radius of a sphere around what is drawn.
struct Framing {
    okay::Vec3 center{0, 0, 0};
    float radius = 1.0f;
};

/// A thumbnail's camera sits this many radii from the centre: a 40 degree view then shows 3 * tan(20 deg) = 1.09 radii either side
/// of it, so the whole sphere fits with a small margin (at 2.5 it showed 0.91 radii and a model framed by its own bounds ran off the
/// tile's edges).
constexpr float kThumbDistanceRadii = 3.0f;
constexpr float kThumbFovDegrees = 40.0f;

inline bool FiniteVec(const okay::Vec3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

/// A box (world space) as a sphere: its centre and half its diagonal (at least a millimetre, so a flat or point-sized mesh is
/// still framed by its own size: round 7's 2 cm cube was framed as if it were a metre across).
inline Framing FrameBox(const okay::Bounds& box) {
    Framing f;
    f.center = box.center;
    f.radius = std::max(0.001f, std::sqrt(okay::Vec3::Dot(box.extents, box.extents)));
    return f;
}

/// Objects with nothing to draw: the mean of their pivots, and a radius that reaches each pivot plus 0.3 (at least 0.5). With no
/// pivots at all, `fallback` with radius 1.
inline Framing FramePivots(const std::vector<okay::Vec3>& pivots, const okay::Vec3& fallback) {
    Framing f;
    if (pivots.empty()) { f.center = fallback; f.radius = 1.0f; return f; }
    okay::Vec3 c{0, 0, 0};
    for (const okay::Vec3& p : pivots) c = c + p;
    f.center = c * (1.0f / (float)pivots.size());
    float r = 0.0f;
    for (const okay::Vec3& p : pivots) { const okay::Vec3 d = p - f.center; r = std::max(r, std::sqrt(okay::Vec3::Dot(d, d)) + 0.3f); }
    f.radius = std::max(0.5f, r);
    return f;
}

/// The near clip distance for a camera framing something `radius` across from `dist` away: close enough for a 2 cm model, far
/// enough for depth precision on a large one.
inline float FramedNearClip(float radius, float dist) { return std::clamp(std::min(radius * 0.05f, dist * 0.25f), 0.0005f, 0.05f); }

/// Frame an object and its whole subtree (a rig's parts): the world-space box around what it draws (Scene::WorldBounds: every
/// mesh and sprite, each mesh's box turned and scaled as drawn, so a model authored in centimetres with the unit fix on an
/// ancestor is framed by its real size); objects with nothing to draw (an empty root, a light) do not pull the frame off the
/// model. With nothing drawn at all, the objects' pivots (FramePivots).
inline Framing FrameObject(okay::GameObject* go) {
    if (!go) return Framing{};
    const okay::Bounds box = okay::Scene::WorldBounds(*go, true);
    if (!box.IsEmpty() && FiniteVec(box.center) && FiniteVec(box.extents)) return FrameBox(box);
    std::vector<okay::Vec3> pivots;
    std::function<void(okay::GameObject*)> collect = [&](okay::GameObject* g) {
        if (!g || !g->transform) return;
        pivots.push_back(g->transform->Position());
        for (okay::Transform* c : g->transform->Children()) if (c) collect(c->gameObject);
    };
    collect(go);
    return FramePivots(pivots, go->transform ? go->transform->Position() : okay::Vec3{0, 0, 0});
}

}  // namespace oked
