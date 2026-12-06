#pragma once
#include "okay/AI/PerceptionMath.hpp"   // SenseSettings, SenseResult, HorizontalDistance, InSightCone
#include "okay/Math/Vec3.hpp"

namespace okay {

class Scene;
class GameObject;

/// True when no solid collider stands between the two eye points. Trigger
/// volumes do not count (they are not walls). A hit on `target`, or on one of
/// its children, does not count either, and neither does a hit in the last
/// 0.3 units of the ray, so the quarry's own body is not a wall. `self` is
/// skipped. With no scene there is nothing to block the ray.
bool SightLineClear(Scene* scene, const Vec3& from, const Vec3& targetPosition,
                    GameObject* self, GameObject* target, float eyeHeight);

/// One sight and hearing check. `forward` is the facing the caller already
/// uses: an NPC Controller passes its local facing (that is what it turns),
/// a behavior tree passes the object's world facing. Given the same origin,
/// facing and settings, every caller gets the same answer.
SenseResult Sense(Scene* scene, const Vec3& origin, const Vec3& forward,
                  const Vec3& targetPosition, GameObject* self, GameObject* target,
                  const SenseSettings& settings);

} // namespace okay
