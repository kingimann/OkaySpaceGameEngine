#pragma once
// The pure maths of sight and hearing (no scene, no physics): the horizontal distance, the sight cone, and one check
// given the sight ray's answer. Perception.hpp adds the ray (it asks the scene's physics) and Sense, which calls these.
// Kept free of the engine's other headers (only Vec3) so the OkayScript comparison test can include it
// (tests/okayscript_compare/interop/perception_compare.cpp, against okayscript/engine/ai/perception.okay). Our own code.
#include "okay/Math/Vec3.hpp"

#include <cmath>

namespace okay {

/// The numbers for one sight and hearing check. The NPC Controller and a
/// behavior tree's Perception node each keep their own copy of these; the
/// check itself is `Sense`.
struct SenseSettings {
    float sightRange  = 8.0f;    ///< horizontal distance (X/Z) at which the target can be seen
    float fieldOfView = 200.0f;  ///< full cone width in degrees (360 sees all around)
    bool  lineOfSight = false;   ///< a solid collider between the eyes blocks sight
    float eyeHeight   = 1.2f;    ///< eyes above each object's origin, for the sight ray
    float hearingRange = 0.0f;   ///< notices the target inside this radius, cone and walls ignored (0 = deaf)
};

/// What `Sense` found. `canSee` is range, cone and (when asked) a clear line.
/// `heard` ignores the cone and walls. `noticed` is either.
struct SenseResult {
    float distance  = 0.0f;   ///< horizontal distance (X/Z)
    bool  inRange   = false;
    bool  inCone    = false;
    bool  lineClear = true;   ///< true when line of sight is off, or the ray is clear
    bool  canSee    = false;
    bool  heard     = false;
    bool  noticed   = false;
};

/// Horizontal distance on X/Z. Sight range, the cone and hearing all use this,
/// so a target on a ledge is not "far" just because it is above you.
inline float HorizontalDistance(const Vec3& a, const Vec3& b) {
    const float dx = a.x - b.x, dz = a.z - b.z;
    return std::sqrt(dx * dx + dz * dz);
}

/// The cosine of the angle between the horizontal part of `forward` and the horizontal direction to `targetPosition`
/// (clamped to [-1, 1]), in `dot`. False when there is no angle to test: standing on the target, or facing straight
/// up or down (both count as inside the cone).
inline bool SightConeCosine(const Vec3& origin, const Vec3& forward, const Vec3& targetPosition, float& dot) {
    const float dx = targetPosition.x - origin.x;
    const float dz = targetPosition.z - origin.z;
    const float len = std::sqrt(dx * dx + dz * dz);
    // On top of the target there is no direction to be outside the cone.
    if (len <= 1e-5f) return false;
    const float tx = dx / len, tz = dz / len;
    const float fm = std::sqrt(forward.x * forward.x + forward.z * forward.z);
    if (fm < 1e-5f) return false;   // facing straight up or down: no horizontal cone
    dot = (tx * forward.x + tz * forward.z) / fm;
    if (dot > 1.0f) dot = 1.0f;
    if (dot < -1.0f) dot = -1.0f;
    return true;
}

/// True when `targetPosition` lies inside a cone of `fieldOfViewDegrees` (full
/// width) around the horizontal part of `forward`. A cone of 359 degrees or
/// more sees all around. Standing on the target, or facing straight up or
/// down, counts as inside.
inline bool InSightCone(const Vec3& origin, const Vec3& forward, const Vec3& targetPosition,
                        float fieldOfViewDegrees) {
    if (fieldOfViewDegrees >= 359.0f) return true;
    float dot = 0.0f;
    if (!SightConeCosine(origin, forward, targetPosition, dot)) return true;
    return std::acos(dot) * 57.29578f <= fieldOfViewDegrees * 0.5f;
}

/// One sight and hearing check, given the sight ray's answer `lineClear` (only
/// used when settings.lineOfSight is on; Sense casts the ray only then).
inline SenseResult SenseWithLine(const Vec3& origin, const Vec3& forward, const Vec3& targetPosition,
                                 const SenseSettings& settings, bool lineClear) {
    SenseResult r;
    r.distance = HorizontalDistance(origin, targetPosition);
    r.inRange = r.distance <= settings.sightRange;
    r.inCone = InSightCone(origin, forward, targetPosition, settings.fieldOfView);
    if (settings.lineOfSight) r.lineClear = lineClear;
    r.canSee = r.inRange && r.inCone && r.lineClear;
    r.heard = settings.hearingRange > 0.0f && r.distance <= settings.hearingRange;
    r.noticed = r.canSee || r.heard;
    return r;
}

} // namespace okay
