#pragma once
// World Building: the engine-level functions for building and checking a level, with no window and no AI in them.
// Three callers share them: scripts (the Okay API's World area), the automation commands (world.*, view.*: the AI
// assistant and MCP) and a future rule-based map generator. Design and audit: docs/design/claude_integration_audit.md.
//
//   Kinds        what can be placed (the ready-made shapes of WorldKinds.hpp, lights, an empty object), each with its
//                real size and where its pivot sits, measured from the mesh itself, never typed by hand.
//   ListObjects  the scene read back in a compact form: name, kind, world position, rotation, world box, parent;
//                filtered (name, kind, box) and paged.
//   Queries      ObjectBounds, GroundHeight (colliders and terrains), Distance, ObjectsInBox.
//   Place        make many objects in one call (position, rotation, scale, colour, parent, set on the ground).
//   Check        find floating and sunk objects, overlapping solid objects, things on slopes too steep for them and
//                things under water; Fix puts back on the ground what can be put back.
//   Views        where a camera must stand to frame a box from a named side (top, front, corner ...).
//
// Units and axes (the engine's own): 1 unit = 1 metre, +Y is up, the ground is the XZ plane, rotations are Euler
// angles in degrees, a scale of 1 is the shape's own size. Nothing here needs <thread> or <mutex> (CLAUDE.md rule 21a).
//
// Written for this engine from its own Scene, Physics3D, Terrain and Mesh classes; box overlap is the plain
// interval test per axis, the framing distance is radius / sin(fov / 2). No code from another project.
#include "okay/Math/Bounds.hpp"
#include "okay/Math/Color.hpp"
#include "okay/Math/Vec3.hpp"

#include <cstddef>
#include <string>
#include <vector>

namespace okay {
class Scene;
class GameObject;
}

namespace okay::world {

// ---- Kinds ------------------------------------------------------------------------------------------------------------

struct Kind {
    std::string id;       ///< "cube", "mesh:Tree", "light:point", "empty" (what Place and object.create take)
    std::string label;    ///< "Tree"
    std::string group;    ///< "Shapes", "Nature", "Props", "Structures", "Lights", "Empty"
    std::string mesh;     ///< the Mesh::FromName name ("" for a light or an empty object)
    Vec3 size{0, 0, 0};   ///< width (x), height (y), depth (z) in metres at scale 1 (zero for a light or an empty object)
    Vec3 min{0, 0, 0};    ///< the box's lowest corner relative to the pivot (min.y = 0: the pivot is at the bottom)
    Vec3 max{0, 0, 0};
};
/// Every kind, in menu order. Sizes are measured from the meshes the first time this is called.
const std::vector<Kind>& Kinds();
/// The kind with this id (any case; "cube" and "mesh:Cube" are one), or null.
const Kind* FindKind(const std::string& id);

// ---- Reading the scene back -------------------------------------------------------------------------------------------

struct ObjectBrief {
    GameObject* object = nullptr;
    std::string id;         ///< GUID
    std::string name;
    std::string path;       ///< "Village/House 3"
    std::string kind;       ///< the mesh's name ("Tree"), else its main part: "Terrain", "Light", "Camera", "Water", "Empty" ...
    std::string parent;     ///< the parent's name ("" at the top of the scene)
    Vec3 position{0, 0, 0}; ///< world
    Vec3 rotation{0, 0, 0}; ///< world, Euler degrees
    Vec3 scale{1, 1, 1};    ///< world
    Bounds box;             ///< world box of what it draws or collides with (empty for a light, a camera, an empty object)
    int children = 0;
};

struct ListFilter {
    std::string nameContains;   ///< any case
    std::string kind;           ///< exact kind, any case ("Tree", "Light")
    std::string under;          ///< only objects below this one (id, path or unique name; "" = the whole scene)
    bool useBox = false;        ///< only objects whose box (or position) touches [boxMin, boxMax]
    Vec3 boxMin{0, 0, 0}, boxMax{0, 0, 0};
    bool rootsOnly = false;     ///< only the top level (a parent stands for its children)
    std::size_t offset = 0;     ///< skip this many matches
    std::size_t limit = 200;    ///< at most this many (0 = no limit)
};
struct ListResult {
    std::vector<ObjectBrief> objects;
    std::size_t total = 0;      ///< how many matched before paging
    Bounds box;                 ///< the box around every match with a size (their positions when none has one)
};
/// The scene's objects (not destroyed, not transient), in scene order.
ListResult ListObjects(Scene& scene, const ListFilter& filter = {});
ObjectBrief Describe(GameObject& go);

// ---- Spatial queries ---------------------------------------------------------------------------------------------------

/// The world box of an object and what is below it: what it draws (Scene::WorldBounds), else its colliders, else a
/// Terrain's or Water's area. Empty when it has no size (a light, an empty object).
Bounds ObjectBounds(const GameObject& go);

struct GroundHit {
    bool hit = false;
    float height = 0.0f;           ///< world Y of the ground
    Vec3 normal{0, 1, 0};
    float slopeDegrees = 0.0f;     ///< 0 = flat, 90 = a wall
    GameObject* object = nullptr;  ///< what the ground is (a terrain, a floor)
    bool underWater = false;       ///< a Water surface is above the ground here
    float waterHeight = 0.0f;
};
/// The highest solid ground at (x, z): a ray straight down from `fromY` through the colliders and terrains, skipping
/// `ignore` and what is below it. Surfaces steeper than 75 degrees (walls) are not ground.
GroundHit GroundAt(Scene& scene, float x, float z, GameObject* ignore = nullptr, float fromY = 5000.0f);

/// The gap between two objects' boxes in metres (0 when they touch or overlap; centre to centre when one has no size).
float Distance(const GameObject& a, const GameObject& b);
/// How deep two boxes are inside each other on the axis where they overlap least (0 when they do not overlap).
float OverlapDepth(const Bounds& a, const Bounds& b);
/// The objects whose box touches [mn, mx] (roots of drawn things: a parent with children that draw is listed once).
std::vector<GameObject*> ObjectsInBox(Scene& scene, const Vec3& mn, const Vec3& mx);

// ---- Placing -----------------------------------------------------------------------------------------------------------

struct PlaceItem {
    std::string kind = "cube";       ///< a Kind id, or a prefab file (.okayprefab, absolute or as the caller resolved it)
    std::string name;                ///< "" = the kind's label
    Vec3 position{0, 0, 0};          ///< world (local when `parent` is set and `localSpace`)
    Vec3 rotation{0, 0, 0};          ///< Euler degrees
    Vec3 scale{1, 1, 1};
    bool hasColor = false;
    Color color = Color::White;
    GameObject* parent = nullptr;
    bool onGround = false;           ///< put its lowest point on the ground at (x, z); position.y is then a lift above it
    bool collider = true;            ///< a fitted box collider on a shape
};
struct PlaceResult {
    std::vector<GameObject*> objects;    ///< one per item, null where it failed
    std::vector<std::string> errors;     ///< "item 3: there is no kind 'treee' (did you mean mesh:Tree?)"
};
/// Checks one item without making anything: "" when it is fine, else what is wrong (unknown kind, a number that is
/// not finite, a scale of 0 or above 10000, a position further than 1,000,000 from the origin).
std::string CheckItem(const PlaceItem& item);
/// Make the objects. A bad item is skipped and reported; the others are made. Nothing is selected and no undo step is
/// opened here: the caller owns that (the automation command is one undo step; a script's run is one).
PlaceResult Place(Scene& scene, const std::vector<PlaceItem>& items);
/// One shape the way the editor's create menu makes it: an object named `name` with the mesh, the neutral grey and a
/// fitted box collider, at the origin. Null when Mesh::FromName does not know `mesh`.
GameObject* MakeShape(Scene& scene, const std::string& mesh, const std::string& name, bool collider = true);
/// Move `go` straight up or down so the lowest point of its box rests on the ground under its centre (plus `lift`): the
/// first surface below its middle (a chair under a roof stays on the floor), or the surface above it when it is buried.
/// False when there is no ground there or it has no transform.
bool SnapToGround(Scene& scene, GameObject& go, float lift = 0.0f);

// ---- Vegetation --------------------------------------------------------------------------------------------------------

struct ScatterOptions {
    std::string mesh = "Tree";      ///< a nature shape (Tree, Pine, PalmTree, DeadTree, Bush, Rock, Mushroom, Cactus, Crystal)
    int count = 80;                 ///< how many to try to plant (1 to 20000)
    float minScale = 0.7f, maxScale = 1.5f;
    float maxSlope = 35.0f;         ///< skip ground steeper than this many degrees
    float minHeight = -10000.0f, maxHeight = 10000.0f;   ///< the world-Y band that may be planted (keep plants out of water: minHeight above it)
    unsigned seed = 1;              ///< the same seed plants the same places
};
struct ScatterResult {
    GameObject* layer = nullptr;    ///< the Foliage layer under the terrain ("Scatter Tree"), made when missing
    int planted = 0;                ///< how many this call added
    int total = 0;                  ///< how many the layer holds now
    std::string error;              ///< why nothing could be done ("" when fine)
};
/// Plant copies of a nature shape over a terrain, into the terrain's Foliage layer for that shape (one layer per shape,
/// drawn in chunks: thousands of plants are a handful of objects). The Terrain inspector's Scatter button and
/// world.scatter both call this.
ScatterResult Scatter(Scene& scene, GameObject& terrain, const ScatterOptions& options);
/// The terrain's scatter layer for `mesh`, or null.
GameObject* ScatterLayer(GameObject& terrain, const std::string& mesh);

// ---- Checking ----------------------------------------------------------------------------------------------------------

enum class Problem { Floating, Sunk, Overlap, SteepSlope, UnderWater, NoGround, FarAway };
const char* ProblemName(Problem p);   ///< "floating", "sunk", "overlap", "steep_slope", "under_water", "no_ground", "far_away"

struct Issue {
    Problem problem = Problem::Floating;
    GameObject* object = nullptr;
    GameObject* other = nullptr;    ///< Overlap: the object it is inside
    float amount = 0.0f;            ///< metres above / below the ground, metres of overlap, degrees of slope, metres under water
    bool fixable = false;           ///< Fix can settle it (floating, sunk)
    std::string message;            ///< one plain sentence
};
struct CheckOptions {
    float floatTolerance = 0.15f;   ///< higher above the ground than this is floating
    float sinkTolerance = 0.25f;    ///< deeper than this (and more than a quarter of its height, or a metre) is sunk
    float overlapTolerance = 0.20f; ///< boxes deeper inside each other than this (and a quarter of the smaller one) overlap
    float maxSlopeDegrees = 30.0f;  ///< structures on steeper ground are reported
    float farAway = 100000.0f;      ///< further from the origin than this is a mistake
    std::string under;              ///< only objects below this one ("" = the whole scene)
    std::size_t maxIssues = 200;    ///< stop listing after this many (the counts still cover everything)
};
struct CheckReport {
    std::vector<Issue> issues;
    std::size_t checked = 0;                   ///< objects looked at
    std::size_t counts[7] = {0, 0, 0, 0, 0, 0, 0};   ///< per Problem, before maxIssues cut the list
    std::size_t Total() const { std::size_t n = 0; for (std::size_t c : counts) n += c; return n; }
};
/// Look at every top-level drawn object (a model with children is one thing): is it resting on the ground, inside
/// another solid thing, on ground too steep for a building, or under water. Terrains, water, lights, cameras and
/// objects with no size are not checked themselves; they are the ground and the water.
CheckReport Check(Scene& scene, const CheckOptions& options = {});
/// Settle every fixable issue (SnapToGround). Returns how many objects moved.
int Fix(Scene& scene, const CheckReport& report);

// ---- Views -------------------------------------------------------------------------------------------------------------

struct View {
    Vec3 eye{0, 5, -10};
    Vec3 target{0, 0, 0};
    float distance = 10.0f;
    float yawDegrees = 0.0f;     ///< around Y, 0 = looking along +Z from behind
    float pitchDegrees = 30.0f;  ///< above the horizon (90 = straight down)
};
/// The named sides: "top", "front", "back", "left", "right", "corner" (from above at 45 degrees; the default), "low".
bool ViewAngles(const std::string& preset, float& yawDegrees, float& pitchDegrees);
/// Where a camera with this vertical field of view stands so that `box` fills the picture, from the given angles.
View FrameView(const Bounds& box, float yawDegrees, float pitchDegrees, float fovDegrees = 60.0f, float aspect = 16.0f / 9.0f);
/// The same from an eye and a target (for a host that keeps yaw, pitch and distance).
View ViewFromEye(const Vec3& eye, const Vec3& target);

} // namespace okay::world
