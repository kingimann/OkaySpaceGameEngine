#pragma once
// World Building's own helpers, shared by its source files (WorldBuild.cpp, WorldBuildLand.cpp,
// WorldBuildStructures.cpp). Not a public header: callers use okay/Scene/WorldBuild.hpp. Our own code.
#include "okay/Math/Bounds.hpp"
#include "okay/Math/Vec3.hpp"

#include <string>
#include <vector>

namespace okay {
class GameObject;
class Scene;
class Terrain;
}

namespace okay::world::detail {

/// Not destroyed and not a transient helper object.
bool Live(const GameObject* g);
/// `go` is `root` or below it.
bool IsUnder(const GameObject& go, const GameObject& root);
/// What an object mainly is ("Tree", "Terrain", "Water", "Light", "Group" ...).
std::string KindOf(const GameObject& go);
/// A number for a message: at most `places` decimals, no trailing zeros.
std::string Num(float v, int places = 2);
/// Something stood on rather than a thing on the ground: a terrain, water, a plant layer, a road, or anything wide and
/// flat (a floor, a slab). `box` is its world box.
bool IsGround(const GameObject& go, const Bounds& box);
/// A nature shape (Tree, Rock ...) by its kind.
bool IsNatureKind(const std::string& kind);

/// One road or path of the scene as a flat polyline of its middle line (world), for "is this point on a road".
struct RoadLine {
    GameObject* road = nullptr;
    float halfWidth = 2.0f;
    std::vector<Vec3> points;   ///< world, about a metre apart
    Bounds box;                 ///< the points' box grown by the half width
};
/// Every road and path of the scene: objects whose SplineMesh sweeps the Road or Strip profile along a Spline.
std::vector<RoadLine> CollectRoads(Scene& scene);
/// The flat (x, z) distance from (x, z) to the line's middle; `along` gets the closest point (world, with its height).
float DistanceToRoad(const RoadLine& line, float x, float z, Vec3* along = nullptr);

/// The terrains whose area covers (x, z).
std::vector<Terrain*> TerrainsAt(Scene& scene, float x, float z);

} // namespace okay::world::detail
