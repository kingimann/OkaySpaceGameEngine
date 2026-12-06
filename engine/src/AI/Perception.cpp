#include "okay/AI/Perception.hpp"

#include "okay/Physics/Physics3D.hpp"
#include "okay/Scene/GameObject.hpp"
#include "okay/Scene/Scene.hpp"

#include <cmath>

namespace okay {

bool SightLineClear(Scene* scene, const Vec3& from, const Vec3& targetPosition,
                    GameObject* self, GameObject* target, float eyeHeight) {
    if (!scene) return true;
    const Vec3 o{from.x, from.y + eyeHeight, from.z};
    const Vec3 e{targetPosition.x, targetPosition.y + eyeHeight, targetPosition.z};
    Vec3 d = e - o;
    const float m = d.Magnitude();
    if (m < 1e-4f) return true;
    d = d * (1.0f / m);
    // Triggers are volumes, not walls. The ray runs the full eye-to-eye length;
    // a hit in the last 0.3 units is the quarry's body, not a wall in the way.
    const RaycastHit3D hit = scene->physics3D().Raycast(
        *scene, o, d, m, self, Physics3D::kAllLayers, /*queryTriggers=*/false);
    if (!hit) return true;
    if (target && hit.gameObject &&
        (hit.gameObject == target || hit.gameObject->IsSelfOrDescendantOf(target)))
        return true;
    return hit.distance >= m - 0.3f;
}

SenseResult Sense(Scene* scene, const Vec3& origin, const Vec3& forward,
                  const Vec3& targetPosition, GameObject* self, GameObject* target,
                  const SenseSettings& settings) {
    // The ray is cast only when line of sight is asked for; the rest is PerceptionMath.hpp.
    const bool clear = settings.lineOfSight
        ? SightLineClear(scene, origin, targetPosition, self, target, settings.eyeHeight) : true;
    return SenseWithLine(origin, forward, targetPosition, settings, clear);
}

} // namespace okay
