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
//   Land         make a terrain and shape the whole of it (generate, erode, terrace, smooth, fit a height range); make water.
//   Roads        a road or path along points that lies on the ground, with the terrain levelled under it.
//   Buildings    a building from parts (walls, door, windows, roof) as one parent object; a street of them along a road
//                with every door facing the road.
//   Check        find floating and sunk objects, overlapping solid objects, things on slopes too steep for them, things
//                under water and trees or buildings standing on a road; Fix puts back on the ground what can be put back.
//   Lighting     what lights the scene (the sun's height and direction, shadows, base light) with plain advice, and how
//                much of a picture is too dark or blown out.
//   Views        where a camera must stand to frame a box from a named side (top, front, corner ...).
//
// Units and axes (the engine's own): 1 unit = 1 metre, +Y is up, the ground is the XZ plane, rotations are Euler
// angles in degrees, a scale of 1 is the shape's own size. Nothing here needs <thread> or <mutex> (CLAUDE.md rule 21a).
//
// Written for this engine from its own Scene, Physics3D, Terrain, Water, Spline, SplineMesh and Mesh classes; box overlap
// is the plain interval test per axis, the framing distance is radius / sin(fov / 2), a building is boxes and wedges
// laid out by hand-worked arithmetic, brightness is the Rec. 709 luma weighting. No code from another project.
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
    std::vector<Bounds> keepOut;    ///< world areas left bare (only x and z count): a square, a field, a camp
    bool avoidRoads = true;         ///< nothing on a road or path, nor within a metre of its edge
    bool avoidBuildings = true;     ///< nothing inside a building or structure, nor within a metre and a half of it
    bool avoidWater = true;         ///< nothing where water covers the ground
};
struct ScatterResult {
    GameObject* layer = nullptr;    ///< the Foliage layer under the terrain ("Scatter Tree"), made when missing
    int planted = 0;                ///< how many this call added
    int keptOut = 0;                ///< how many were planted and then taken out again by the keep-out rules
    int total = 0;                  ///< how many the layer holds now
    std::string error;              ///< why nothing could be done ("" when fine)
};
/// Plant copies of a nature shape over a terrain, into the terrain's Foliage layer for that shape (one layer per shape,
/// drawn in chunks: thousands of plants are a handful of objects). The Terrain inspector's Scatter button and
/// world.scatter both call this.
ScatterResult Scatter(Scene& scene, GameObject& terrain, const ScatterOptions& options);
/// The terrain's scatter layer for `mesh`, or null.
GameObject* ScatterLayer(GameObject& terrain, const std::string& mesh);

// ---- Land and water ----------------------------------------------------------------------------------------------------

/// Whole-map operations on a terrain, run in this order: generate (or keep the heights), erosion, thermal erosion,
/// smoothing, terraces, then fit into [low, high]. Every number is checked (CheckTerrainShape).
struct TerrainShape {
    std::string generate;          ///< "" keeps the heights; "flat", "hills", "mountains", "plains", "plateau", "islands", "ridges", "canyons"
    float height = 20.0f;          ///< how tall the generated land is, metres (0 to 2000); for "flat" the height of the ground
    float frequency = 3.0f;        ///< how many hills across the map (0.2 to 64)
    int octaves = 5;               ///< layers of detail (1 to 10)
    unsigned seed = 1;             ///< the same seed makes the same land
    int erosion = 0;               ///< rain drops of hydraulic erosion: river valleys and gullies (0 to 300000)
    float erosionStrength = 0.3f;  ///< 0 to 1
    int thermal = 0;               ///< passes of slumping that soften cliffs into scree (0 to 200)
    int smooth = 0;                ///< whole-map smoothing passes (0 to 50)
    int terrace = 0;               ///< flat height bands (0 = none, else 2 to 64)
    bool fit = false;              ///< remap the heights so the lowest is `low` and the highest `high`
    float low = 0.0f, high = 20.0f;
};
/// "" when every field is in range, else what is wrong.
std::string CheckTerrainShape(const TerrainShape& shape);
/// Run the operations on the terrain of `go` and rebuild its mesh. "" when done, else why nothing was changed.
std::string ShapeTerrain(GameObject& go, const TerrainShape& shape);

struct TerrainOptions {
    std::string name = "Terrain";
    Vec3 center{0, 0, 0};          ///< the middle of the terrain; heights are measured from center.y
    float size = 200.0f;           ///< width and depth in metres (4 to 8000)
    int resolution = 128;          ///< cells per side (8 to 512): the land's detail is size / resolution metres
    TerrainShape shape;            ///< what to make (generate "" is taken as "hills")
    GameObject* parent = nullptr;
};
/// A new terrain object (a Terrain with its mesh), shaped. Null with `error` set when an option is out of range.
GameObject* MakeTerrain(Scene& scene, const TerrainOptions& options, std::string* error = nullptr);

struct WaterOptions {
    std::string name;              ///< "" = the preset's name ("Calm Lake") or "Water"
    Vec3 center{0, 0, 0};          ///< the middle of the surface; center.y is the water level
    float size = 100.0f;           ///< width and depth in metres (1 to 20000)
    float depth = 4.0f;            ///< how deep things can sink and swim (0 to 1000)
    std::string preset = "lake";   ///< "plain", "lake", "pond", "ocean", "stormy", "river", "swamp", "tropical", "icy"
    GameObject* parent = nullptr;
};
/// A new water surface. Null with `error` set when an option is out of range.
GameObject* MakeWater(Scene& scene, const WaterOptions& options, std::string* error = nullptr);

/// The height of the land at (x, z) for building on: the highest terrain covering that point, else GroundAt (a floor,
/// a platform). False when there is neither.
bool LandHeight(Scene& scene, float x, float z, float& height);

// ---- Roads and paths -----------------------------------------------------------------------------------------------------

struct RoadOptions {
    std::string name;              ///< "" = "Road" or "Path"
    std::vector<Vec3> points;      ///< where it goes, in order (x and z; y is ignored: it lies on the ground); 2 to 256
    float width = 4.0f;            ///< metres across (0.5 to 40)
    std::string style = "road";    ///< "road": a slab with sides; "path": a thin flat strip
    bool flatten = true;           ///< level a terrain across the road's width under it, so the road never floats or sinks
    bool hasColor = false;
    Color color = Color::White;    ///< default: asphalt grey for a road, earth brown for a path
    GameObject* parent = nullptr;
};
struct RoadResult {
    GameObject* road = nullptr;    ///< the road object (Spline + SplineMesh + MeshRenderer)
    float length = 0.0f;           ///< metres along it
    int samples = 0;               ///< points along it that were set on the ground
    float worstGap = 0.0f;         ///< largest distance between the road's surface and the ground under it, metres
    std::string error;             ///< why nothing was made ("" when fine)
};
/// A road or path along `points` that follows the ground: the line is sampled every few metres, a terrain under it is
/// levelled across its width (smoothed along it so the road does not bump), and a Spline through the samples carries a
/// SplineMesh that sweeps the road's profile. One object; it is ground for world.check, never a thing on it.
RoadResult MakeRoad(Scene& scene, const RoadOptions& options);
/// Whether (x, z) is on a road or path of the scene (within half its width plus `margin`); `road` gets which one and
/// `along` the closest point of its middle line.
bool OnRoad(Scene& scene, float x, float z, float margin = 0.0f, GameObject** road = nullptr, Vec3* along = nullptr);

// ---- Buildings -----------------------------------------------------------------------------------------------------------

struct BuildingOptions {
    std::string name = "Building";
    Vec3 position{0, 0, 0};        ///< the middle of its footprint; with onGround y is the lift above the ground
    float width = 8.0f;            ///< along the door's wall, metres (3 to 100)
    float depth = 6.0f;            ///< from the door's wall to the back wall, metres (3 to 100)
    int floors = 1;                ///< 1 to 30
    float floorHeight = 3.0f;      ///< 2.4 to 8 metres
    float yaw = 0.0f;              ///< degrees around the up axis; 0 puts the door on the +Z side
    std::string door = "";         ///< instead of yaw: the door faces "north" (+Z), "south" (-Z), "east" (+X) or "west" (-X)
    bool faceToward = false;       ///< instead of both: turn the door towards `toward` (a road, a square)
    Vec3 toward{0, 0, 0};
    std::string roof = "gable";    ///< "gable" (two slopes), "hip" (four slopes), "flat"
    bool windows = true;
    bool onGround = true;          ///< stand it on the ground (a terrain under it is levelled)
    bool hasWallColor = false, hasRoofColor = false;
    Color wallColor = Color::FromBytes(222, 208, 182);
    Color roofColor = Color::FromBytes(150, 64, 48);
    GameObject* parent = nullptr;
};
struct BuildingResult {
    GameObject* building = nullptr;   ///< the parent object; its parts are its children
    Bounds box;                       ///< world box of the whole building
    Vec3 door{0, 0, 0};               ///< the middle of the doorway on the ground, world
    Vec3 doorFacing{0, 0, 1};         ///< the way the door faces (world, flat)
    int parts = 0;
    std::string error;
};
/// "" when the options are in range, else what is wrong.
std::string CheckBuilding(const BuildingOptions& options);
/// A building made of shapes (walls with a doorway, a door, windows, a ceiling and a roof) under one parent object at
/// the footprint's middle. The parts touch and never overlap; the parent carries a trigger box the size of the building
/// so the placement check and ObjectsInBox treat it as one thing.
BuildingResult MakeBuilding(Scene& scene, const BuildingOptions& options);

struct StreetOptions {
    GameObject* road = nullptr;    ///< the road to line (made by MakeRoad, or any Spline + SplineMesh road)
    BuildingOptions building;      ///< size, floors, roof, colours of each (position and the facing are set here)
    float spacing = 3.0f;          ///< gap between neighbours along the road, metres (0 to 100)
    float setback = 2.0f;          ///< gap between the road's edge and the door wall, metres (0 to 100)
    std::string sides = "both";    ///< "left", "right" or "both" sides of the road
    int maxCount = 20;             ///< at most this many buildings (1 to 200)
    unsigned seed = 1;             ///< varies the colours and floors a little when vary is set
    bool vary = true;
};
struct StreetResult {
    std::vector<BuildingResult> buildings;
    int skipped = 0;               ///< lots left empty: something already stands there, the ground is too steep, or there is none
    std::string error;
};
/// Buildings along a road on a regular spacing, every door facing the road; a lot where something already stands, the
/// ground is steeper than 20 degrees, under water or missing, or that reaches onto a road, is skipped.
StreetResult MakeStreet(Scene& scene, const StreetOptions& options);

// ---- Checking ----------------------------------------------------------------------------------------------------------

enum class Problem { Floating, Sunk, Overlap, SteepSlope, UnderWater, NoGround, FarAway, OnRoad };
constexpr int kProblemCount = 8;
const char* ProblemName(Problem p);   ///< "floating", "sunk", "overlap", "steep_slope", "under_water", "no_ground", "far_away", "on_road"

struct Issue {
    Problem problem = Problem::Floating;
    GameObject* object = nullptr;
    GameObject* other = nullptr;    ///< Overlap: the object it is inside; OnRoad: the road
    float amount = 0.0f;            ///< metres above / below the ground, metres of overlap, degrees of slope, metres under water, metres onto the road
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
    std::size_t counts[kProblemCount] = {0, 0, 0, 0, 0, 0, 0, 0};   ///< per Problem, before maxIssues cut the list
    std::size_t Total() const { std::size_t n = 0; for (std::size_t c : counts) n += c; return n; }
};
/// Look at every top-level drawn object (a model with children is one thing): is it resting on the ground, inside
/// another solid thing, on ground too steep for a building, under water, or (a plant or a building) on a road. Terrains, water, lights, cameras and
/// objects with no size are not checked themselves; they are the ground and the water (and so are roads).
CheckReport Check(Scene& scene, const CheckOptions& options = {});
/// Settle every fixable issue (SnapToGround). Returns how many objects moved.
int Fix(Scene& scene, const CheckReport& report);

// ---- Lighting ------------------------------------------------------------------------------------------------------------

struct LightingReport {
    GameObject* sun = nullptr;     ///< the brightest switched-on directional light
    float sunElevation = 0.0f;     ///< degrees above the horizon the light comes from (90 = noon overhead, below 0 = night)
    float sunHeading = 0.0f;       ///< degrees around the up axis the light comes FROM (0 = from +Z, 90 = from +X)
    float sunIntensity = 0.0f;
    bool sunShadows = false;
    int otherLights = 0;           ///< switched-on point, spot and area lights
    float ambient = 0.0f;          ///< the scene's base light (RenderSettings::ambient)
    bool fog = false, sky = false;
    bool hasPicture = false;       ///< the numbers below come from a picture
    float darkShare = 0.0f;        ///< part of the picture (0 to 1) that is nearly black (luma below 0.08)
    float brightShare = 0.0f;      ///< part that is blown out (luma above 0.96)
    float meanLuma = 0.0f;         ///< 0 to 1
    std::vector<std::string> advice;   ///< plain sentences; empty when nothing stands out
};
/// The scene's light: the sun, the other lights, the base light, fog and sky, with advice. When `rgba` (width x height,
/// 4 bytes a pixel) is given, also how dark or blown out that picture is.
LightingReport Lighting(Scene& scene, const unsigned char* rgba = nullptr, int width = 0, int height = 0);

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
