// World Building (okay/Scene/WorldBuild.hpp): the engine functions a script, the automation commands and a rule-based
// map generator share. Checked on real scenes with no editor and no AI: the kinds' measured sizes, the scene read back
// compactly, the ground under a point (a floor, a terrain, water), placing many things, the placement check and its
// fix, and view framing. Hand-worked values: a unit cube is 1 x 1 x 1 with its lowest point at -0.5; a floor whose top
// is at y = 0 puts a cube resting on it at y = 0.5.
#include "test_framework.hpp"

#include "okay/Components/Light.hpp"
#include "okay/Components/Foliage.hpp"
#include "okay/Components/MeshRenderer.hpp"
#include "okay/Components/Spline.hpp"
#include "okay/Components/SplineMesh.hpp"
#include "okay/Components/Terrain.hpp"
#include "okay/Components/Water.hpp"
#include "okay/Core/Game.hpp"
#include "okay/Core/ImageWrite.hpp"
#include "okay/Core/Log.hpp"
#include "okay/Math/Mathf.hpp"
#include "okay/Scene/GameObject.hpp"
#include "okay/Scene/Scene.hpp"
#include "okay/Scene/SceneSerializer.hpp"
#include "okay/Scene/Transform.hpp"
#include "okay/Scene/WorldBuild.hpp"
#include "okay/Scene/WorldKinds.hpp"
#include "okay/Testing/Regression.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <set>

using namespace okay;

namespace {

/// A 40 x 1 x 40 floor whose top is at y = 0.
GameObject* Floor(Scene& s) {
    world::PlaceItem it;
    it.kind = "cube";
    it.name = "Floor";
    it.position = Vec3{0, -0.5f, 0};
    it.scale = Vec3{40, 1, 40};
    return world::Place(s, {it}).objects[0];
}

world::PlaceItem Item(const char* kind, const char* name, Vec3 pos, bool onGround = false) {
    world::PlaceItem it;
    it.kind = kind;
    it.name = name;
    it.position = pos;
    it.onGround = onGround;
    return it;
}

std::size_t Count(const world::CheckReport& r, world::Problem p) { return r.counts[(int)p]; }

void TestKinds() {
    RUN_SUITE("Kinds: every catalogue shape, with a size measured from its mesh");
    const auto& kinds = world::Kinds();
    std::size_t shapes = 0;
    for (const world::Kind& k : kinds) {
        if (k.mesh.empty()) continue;
        ++shapes;
        // A real size: nothing is zero or absurd (a Plane and a Quad are flat on one axis).
        const int flat = (k.size.x < 1e-4f) + (k.size.y < 1e-4f) + (k.size.z < 1e-4f);
        CHECK(flat <= 1);
        CHECK(k.size.x < 100.0f && k.size.y < 100.0f && k.size.z < 100.0f);
        CHECK(world::FindKind(k.id) == &k);
    }
    const std::size_t table = sizeof(world::kPrimitives) / sizeof(world::kPrimitives[0]) + sizeof(world::kNature) / sizeof(world::kNature[0]) +
                              sizeof(world::kProps) / sizeof(world::kProps[0]) + sizeof(world::kStructures) / sizeof(world::kStructures[0]);
    CHECK(shapes == table);   // every table entry is a kind: none is forgotten
    const world::Kind* cube = world::FindKind("cube");
    CHECK(cube && cube->mesh == "Cube" && world::FindKind("mesh:Cube") == cube && world::FindKind("CUBE") == cube);
    CHECK(cube && std::fabs(cube->size.x - 1.0f) < 1e-4f && std::fabs(cube->size.y - 1.0f) < 1e-4f && std::fabs(cube->min.y + 0.5f) < 1e-4f);
    const world::Kind* tree = world::FindKind("mesh:Tree");
    CHECK(tree && tree->group == "Nature" && tree->size.y > 1.0f && std::fabs(tree->min.y) < 0.05f);   // a tree stands on its pivot
    const world::Kind* house = world::FindKind("mesh:House");
    CHECK(house && house->group == "Structures" && house->size.y > 1.5f);
    CHECK(world::FindKind("light:point") && world::FindKind("empty") && !world::FindKind("mesh:Nope") && !world::FindKind(""));
}

void TestPlaceAndRead() {
    RUN_SUITE("Place many things at once and read the scene back: positions, rotation, scale, colour, parents, paging");
    Scene s("World");
    GameObject* floor = Floor(s);
    CHECK(floor != nullptr);
    GameObject* village = s.CreateGameObject("Village");
    std::vector<world::PlaceItem> items;
    for (int i = 0; i < 30; ++i) {
        world::PlaceItem it = Item(i % 2 ? "mesh:Tree" : "mesh:Pine", ("Tree " + std::to_string(i)).c_str(), Vec3{-15.0f + (float)i, 0, 6}, true);
        it.rotation = Vec3{0, (float)(i * 12), 0};
        it.scale = Vec3{1.5f, 1.5f, 1.5f};
        it.hasColor = true;
        it.color = Color::FromBytes(40, 120, 50);
        it.parent = village;
        items.push_back(it);
    }
    items.push_back(Item("mesh:House", "House A", Vec3{0, 0, -6}, true));
    items.push_back(Item("light:point", "Lamp", Vec3{0, 3, 0}));
    items.push_back(Item("mesh:Treee", "Typo", Vec3{0, 0, 0}));                       // a near miss: reported with a hint
    items.push_back(Item("cube", "Inf", Vec3{std::numeric_limits<float>::infinity(), 0, 0}));   // never made
    world::PlaceItem zero = Item("cube", "Zero", Vec3{1, 1, 1});
    zero.scale = Vec3{0, 1, 1};
    items.push_back(zero);
    const world::PlaceResult res = world::Place(s, items);
    CHECK(res.objects.size() == items.size() && res.errors.size() == 3);
    CHECK(res.objects[32] == nullptr && res.objects[33] == nullptr && res.objects[34] == nullptr);
    CHECK(res.errors.size() == 3 && res.errors[0].find("item 32") == 0 && res.errors[0].find("mesh:Tree") != std::string::npos);
    CHECK(res.errors.size() == 3 && res.errors[1].find("finite") != std::string::npos && res.errors[2].find("scale") != std::string::npos);
    GameObject* t0 = res.objects[0];
    CHECK(t0 && t0->transform->Parent() == village->transform && t0->name == "Tree 0");
    if (t0) {
        const Bounds b = world::ObjectBounds(*t0);
        CHECK(std::fabs(b.Min().y) < 0.02f);                         // rests on the floor's top (y = 0)
        const world::Kind* pine = world::FindKind("mesh:Pine");
        CHECK(pine && std::fabs(b.Size().y - pine->size.y * 1.5f) < 0.05f);   // scaled 1.5: the catalogue's size times the scale
        CHECK(std::fabs(t0->GetComponent<MeshRenderer>()->color.g - 120.0f / 255.0f) < 1e-3f);
    }
    GameObject* lamp = res.objects[31];
    CHECK(lamp && lamp->GetComponent<Light>() && lamp->GetComponent<Light>()->type == Light::Type::Point && world::ObjectBounds(*lamp).IsEmpty());

    // Read back: everything, then filtered, then paged.
    world::ListFilter all;
    const world::ListResult every = world::ListObjects(s, all);
    CHECK(every.total == 34 && every.objects.size() == 34);   // floor, Village, 30 trees, house, lamp
    world::ListFilter trees;
    trees.kind = "tree";
    CHECK(world::ListObjects(s, trees).total == 15);
    world::ListFilter under;
    under.under = "Village";
    under.limit = 10;
    under.offset = 25;
    const world::ListResult page = world::ListObjects(s, under);
    CHECK(page.total == 30 && page.objects.size() == 5 && page.objects[0].name == "Tree 25" && page.objects[0].parent == "Village" && page.objects[0].path == "Village/Tree 25");
    CHECK(page.objects.size() == 5 && (std::fabs(page.objects[0].rotation.y - 300.0f) < 0.5f || std::fabs(page.objects[0].rotation.y + 60.0f) < 0.5f));
    world::ListFilter box;
    box.useBox = true;
    box.boxMin = Vec3{-3, -1, -9};
    box.boxMax = Vec3{3, 10, -3};
    box.kind = "House";
    const world::ListResult inBox = world::ListObjects(s, box);
    CHECK(inBox.total == 1 && inBox.objects[0].name == "House A" && inBox.objects[0].kind == "House");
    world::ListFilter roots;
    roots.rootsOnly = true;
    CHECK(world::ListObjects(s, roots).total == 4);   // Floor, Village, House A, Lamp
    world::ListFilter nobody;
    nobody.under = "No Such Object";
    CHECK(world::ListObjects(s, nobody).total == 0);
    const world::ObjectBrief v = world::Describe(*village);
    CHECK(v.kind == "Group" && v.children == 30);
}

void TestGround() {
    RUN_SUITE("The ground under a point: a floor, a terrain's hills, water over it, nothing past the edge");
    Scene s("Ground");
    Floor(s);
    world::GroundHit g = world::GroundAt(s, 3.0f, -4.0f);
    CHECK(g.hit && std::fabs(g.height) < 1e-3f && g.slopeDegrees < 1.0f && g.object && g.object->name == "Floor" && !g.underWater);
    CHECK(!world::GroundAt(s, 500.0f, 0.0f).hit);   // past the edge
    CHECK(!world::GroundAt(s, std::numeric_limits<float>::quiet_NaN(), 0.0f).hit);
    // A crate on the floor is the ground for what is above it, and is skipped when it asks for its own ground.
    GameObject* crate = world::Place(s, {Item("mesh:Crate", "Crate", Vec3{5, 0, 5}, true)}).objects[0];
    CHECK(crate != nullptr);
    if (crate) {
        const float top = world::ObjectBounds(*crate).Max().y;
        CHECK(top > 0.2f && std::fabs(world::GroundAt(s, 5.0f, 5.0f).height - top) < 0.02f);
        CHECK(std::fabs(world::GroundAt(s, 5.0f, 5.0f, crate).height) < 1e-3f);
    }
    // Distance and overlap between boxes: two unit cubes 3 apart leave a gap of 2; 0.5 apart they overlap by 0.5.
    const world::PlaceResult two = world::Place(s, {Item("cube", "A", Vec3{-10, 0.5f, -10}), Item("cube", "B", Vec3{-7, 0.5f, -10}), Item("cube", "C", Vec3{-9.5f, 0.5f, -10})});
    CHECK(std::fabs(world::Distance(*two.objects[0], *two.objects[1]) - 2.0f) < 1e-3f);
    CHECK(world::Distance(*two.objects[0], *two.objects[2]) == 0.0f);
    CHECK(std::fabs(world::OverlapDepth(world::ObjectBounds(*two.objects[0]), world::ObjectBounds(*two.objects[2])) - 0.5f) < 1e-3f);
    CHECK(world::OverlapDepth(world::ObjectBounds(*two.objects[0]), world::ObjectBounds(*two.objects[1])) == 0.0f);
    CHECK(world::ObjectsInBox(s, Vec3{-11, 0, -11}, Vec3{-9, 1, -9}).size() == 3);   // A, C and the floor under them

    // A terrain with a hill: the height asked for is the height the terrain itself samples.
    Scene t("Terrain");
    GameObject* land = t.CreateGameObject("Land");
    land->AddComponent<MeshRenderer>();
    auto* terrain = land->AddComponent<Terrain>();
    terrain->size = 60.0f;
    terrain->Resize(32);
    terrain->Flatten(1.0f);
    terrain->RaiseAt(10.0f, 10.0f, 8.0f, 6.0f);
    terrain->Apply();
    t.Update(0.0f);
    const float want = terrain->SampleHeight(10.0f, 10.0f);
    CHECK(want > 3.0f);
    const world::GroundHit hill = world::GroundAt(t, 10.0f, 10.0f);
    CHECK(hill.hit && std::fabs(hill.height - want) < 0.35f && hill.object == land);
    const world::GroundHit flat = world::GroundAt(t, -20.0f, -20.0f);
    CHECK(flat.hit && std::fabs(flat.height - 1.0f) < 0.05f && flat.slopeDegrees < 2.0f);
    const world::GroundHit side = world::GroundAt(t, 15.0f, 10.0f);
    CHECK(side.hit && side.slopeDegrees > 8.0f);   // the hill's side slopes
    // Water at y = 2 covers the flat part (height 1) and not the hill top.
    GameObject* sea = t.CreateGameObject("Sea");
    sea->transform->SetPosition(Vec3{0, 2, 0});
    sea->AddComponent<Water>()->size = 60.0f;
    const world::GroundHit wet = world::GroundAt(t, -20.0f, -20.0f);
    CHECK(wet.underWater && std::fabs(wet.waterHeight - 2.0f) < 1e-3f);
    CHECK(!world::GroundAt(t, 10.0f, 10.0f).underWater);
    // A tree placed with onGround stands on the hill, wherever the hill is.
    GameObject* tree = world::Place(t, {Item("mesh:Tree", "Hill Tree", Vec3{10, 0, 10}, true)}).objects[0];
    CHECK(tree && std::fabs(world::ObjectBounds(*tree).Min().y - hill.height) < 0.05f);
    // The check reports what stands in the water, and nothing on the hill.
    world::Place(t, {Item("mesh:Barrel", "Wet Barrel", Vec3{-20, 0, -20}, true)});
    const world::CheckReport rep = world::Check(t);
    CHECK(Count(rep, world::Problem::UnderWater) == 1 && Count(rep, world::Problem::Floating) == 0 && Count(rep, world::Problem::Sunk) == 0);
}

void TestCheckAndFix() {
    RUN_SUITE("The placement check: floating, sunk, overlapping, past the edge; Fix settles the floating and sunk ones");
    Scene s("Check");
    Floor(s);
    world::Place(s, {Item("mesh:Tree", "Good Tree", Vec3{0, 0, 0}, true), Item("mesh:House", "Good House", Vec3{10, 0, 10}, true)});
    world::CheckReport rep = world::Check(s);
    CHECK(rep.checked == 2 && rep.Total() == 0);   // a clean scene is clean: the floor is ground, not a thing to check
    const world::PlaceResult bad = world::Place(s, {Item("mesh:Crate", "High Crate", Vec3{-8, 5, 0}),          // floats 5 m up
                                                    Item("mesh:Tower", "Deep Tower", Vec3{-8, -3, -8}),        // sunk 3 m
                                                    Item("mesh:Barrel", "Barrel 1", Vec3{6, 0, -6}, true),
                                                    Item("mesh:Barrel", "Barrel 2", Vec3{6.1f, 0, -6}),        // inside Barrel 1 (onGround would set it on top)
                                                    Item("mesh:Rock", "Lost Rock", Vec3{300, 2, 0})});         // past the floor's edge
    CHECK(bad.errors.empty());
    rep = world::Check(s);
    CHECK(rep.checked == 7);
    CHECK(Count(rep, world::Problem::Floating) == 1 && Count(rep, world::Problem::Sunk) == 1 && Count(rep, world::Problem::Overlap) == 1 && Count(rep, world::Problem::NoGround) == 1);
    bool sawFloat = false, sawOverlap = false;
    for (const world::Issue& i : rep.issues) {
        if (i.problem == world::Problem::Floating) sawFloat = i.object == bad.objects[0] && i.fixable && std::fabs(i.amount - 5.0f) < 0.1f && i.message.find("High Crate") != std::string::npos;
        if (i.problem == world::Problem::Overlap) sawOverlap = (i.object == bad.objects[2] && i.other == bad.objects[3]) || (i.object == bad.objects[3] && i.other == bad.objects[2]);
    }
    CHECK(sawFloat && sawOverlap);
    // Only one part of the scene.
    GameObject* yard = s.CreateGameObject("Yard");
    bad.objects[0]->transform->SetParent(yard->transform, true);
    world::CheckOptions only;
    only.under = "Yard";
    const world::CheckReport part = world::Check(s, only);
    CHECK(part.checked == 1 && part.Total() == 1 && Count(part, world::Problem::Floating) == 1);
    // maxIssues cuts the list, never the counts.
    world::CheckOptions few;
    few.maxIssues = 1;
    const world::CheckReport cut = world::Check(s, few);
    CHECK(cut.issues.size() == 1 && cut.Total() == 4);
    // Fix: the crate and the tower come to rest; the overlap and the lost rock are left for the builder.
    CHECK(world::Fix(s, rep) == 2);
    CHECK(std::fabs(world::ObjectBounds(*bad.objects[0]).Min().y) < 0.02f && std::fabs(world::ObjectBounds(*bad.objects[1]).Min().y) < 0.02f);
    rep = world::Check(s);
    CHECK(Count(rep, world::Problem::Floating) == 0 && Count(rep, world::Problem::Sunk) == 0 && Count(rep, world::Problem::Overlap) == 1 && Count(rep, world::Problem::NoGround) == 1);
    CHECK(!world::SnapToGround(s, *bad.objects[4]));   // nothing under the lost rock: it stays where it is
    // A house on a steep ramp is reported; a tree on the same ramp is not.
    Scene r("Ramp");
    world::PlaceItem ramp = Item("cube", "Ramp", Vec3{0, 0, 0});
    ramp.scale = Vec3{60, 1, 60};
    ramp.rotation = Vec3{40, 0, 0};
    world::Place(r, {ramp});
    world::Place(r, {Item("mesh:House", "Hill House", Vec3{0, 0, 0}, true), Item("mesh:Tree", "Hill Tree", Vec3{8, 0, 0}, true)});
    const world::CheckReport slope = world::Check(r);
    CHECK(Count(slope, world::Problem::SteepSlope) == 1);
    for (const world::Issue& i : slope.issues) if (i.problem == world::Problem::SteepSlope) CHECK(i.object && i.object->name == "Hill House" && std::fabs(i.amount - 40.0f) < 2.0f);
}

void TestViews() {
    RUN_SUITE("Views: a box framed from a named side fits the picture; an eye and target give back the same angles");
    const Bounds box = Bounds::FromMinMax(Vec3{-10, 0, -10}, Vec3{10, 6, 10});
    float yaw = 0, pitch = 0;
    CHECK(world::ViewAngles("top", yaw, pitch) && pitch > 85.0f);
    CHECK(world::ViewAngles("corner", yaw, pitch) && std::fabs(yaw - 45.0f) < 1e-3f && !world::ViewAngles("sideways", yaw, pitch));
    const world::View top = world::FrameView(box, 0.0f, 89.0f, 60.0f, 16.0f / 9.0f);
    CHECK(std::fabs(top.target.y - 3.0f) < 1e-3f && top.eye.y > 20.0f && std::fabs(top.eye.x) < 1e-3f);
    // Hand-worked, straight down (pitch 90) at 60 degrees and 16:9: the box's top face is 3 above the centre and 10 to
    // each side; it needs 3 + 10 / tan(30) = 20.32 up-down and 3 + 10 / (tan(30) * 16 / 9) = 12.74 across; times the 6%
    // margin = 21.54. At pitch 89 it is within a few percent of that.
    CHECK(top.distance > 21.0f && top.distance < 23.0f);
    // Every corner is inside the picture: its angle off the axis is below half the field of view.
    for (int i = 0; i < 8; ++i) {
        const Vec3 corner{(i & 1) ? 10.0f : -10.0f, (i & 2) ? 6.0f : 0.0f, (i & 4) ? 10.0f : -10.0f};
        const Vec3 toCorner = corner - top.eye, axis = (top.target - top.eye) * (1.0f / top.distance);
        const float along = Vec3::Dot(toCorner, axis);
        CHECK(along > 0.0f && std::sqrt(std::max(0.0f, Vec3::Dot(toCorner, toCorner) - along * along)) / along < std::tan(30.0f * Mathf::Deg2Rad) * 16.0f / 9.0f + 0.01f);
    }
    const world::View corner = world::FrameView(box, 45.0f, 35.0f);
    CHECK(corner.eye.x > 0 && corner.eye.z > 0 && corner.eye.y > corner.target.y);
    const world::View back = world::ViewFromEye(corner.eye, corner.target);
    CHECK(std::fabs(back.yawDegrees - 45.0f) < 0.01f && std::fabs(back.pitchDegrees - 35.0f) < 0.01f && std::fabs(back.distance - corner.distance) < 1e-2f);
    // Bad input never gives a view at infinity or NaN.
    const world::View odd = world::FrameView(Bounds(), std::numeric_limits<float>::quiet_NaN(), 500.0f, -3.0f, 0.0f);
    CHECK(std::isfinite(odd.eye.x) && std::isfinite(odd.eye.y) && std::isfinite(odd.eye.z) && odd.distance > 0.0f);
}

void TestLand() {
    RUN_SUITE("Land and water: a terrain made and shaped as a whole (flat, generated, terraced, fitted to a height range), water made from a preset");
    Scene s("Land");
    world::TerrainOptions flat;
    flat.name = "Flat";
    flat.center = Vec3{0, 2, 0};
    flat.size = 60.0f;
    flat.resolution = 30;
    flat.shape.generate = "flat";
    flat.shape.height = 5.0f;
    std::string why;
    GameObject* f = world::MakeTerrain(s, flat, &why);
    CHECK(f && why.empty());
    if (f) {
        auto* t = f->GetComponent<Terrain>();
        CHECK(t && t->resolution == 30 && std::fabs(t->size - 60.0f) < 1e-4f);
        float lo = 0, hi = 0;
        t->HeightRange(lo, hi);
        CHECK(std::fabs(lo - 5.0f) < 1e-4f && std::fabs(hi - 5.0f) < 1e-4f);   // hand-worked: flat at 5 everywhere
        float h = 0;
        CHECK(world::LandHeight(s, 10.0f, -12.0f, h) && std::fabs(h - 7.0f) < 1e-3f);   // 5 above the terrain's own height 2
        const world::GroundHit g = world::GroundAt(s, 10.0f, -12.0f);
        CHECK(g.hit && std::fabs(g.height - 7.0f) < 0.05f && g.object == f);         // the physics ground agrees
        CHECK(!world::LandHeight(s, 100.0f, 0.0f, h));                                // past its edge
    }
    // Generated, terraced into 4 bands, fitted to 0 .. 30: the lowest is 0, the highest 30, and only 4 heights remain.
    world::TerrainOptions hills;
    hills.name = "Hills";
    hills.center = Vec3{200, 0, 0};
    hills.size = 100.0f;
    hills.resolution = 64;
    hills.shape.generate = "hills";
    hills.shape.height = 25.0f;
    hills.shape.seed = 3;
    hills.shape.terrace = 4;
    hills.shape.fit = true;
    hills.shape.low = 0.0f;
    hills.shape.high = 30.0f;
    GameObject* hg = world::MakeTerrain(s, hills);
    CHECK(hg != nullptr);
    if (hg) {
        auto* t = hg->GetComponent<Terrain>();
        float lo = 0, hi = 0;
        t->HeightRange(lo, hi);
        CHECK(std::fabs(lo) < 1e-3f && std::fabs(hi - 30.0f) < 1e-3f);
        std::set<int> levels;
        for (float v : t->heights) levels.insert((int)std::lround(v * 1000.0f));
        CHECK(levels.size() <= 4 && levels.size() >= 2);
        // The same seed makes the same land; another seed another.
        GameObject* again = world::MakeTerrain(s, hills);
        world::TerrainOptions other = hills;
        other.shape.seed = 4;
        GameObject* differ = world::MakeTerrain(s, other);
        CHECK(again && again->GetComponent<Terrain>()->heights == t->heights);
        CHECK(differ && differ->GetComponent<Terrain>()->heights != t->heights);
        // Reshape the whole of an existing terrain: smoothing and a new range.
        world::TerrainShape reshape;
        reshape.smooth = 3;
        reshape.fit = true;
        reshape.low = -2.0f;
        reshape.high = 8.0f;
        CHECK(world::ShapeTerrain(*hg, reshape).empty());
        t->HeightRange(lo, hi);
        CHECK(std::fabs(lo + 2.0f) < 1e-3f && std::fabs(hi - 8.0f) < 1e-3f);
    }
    // Every bad number is refused, and nothing is made.
    const std::size_t objects = s.Objects().size();
    world::TerrainOptions bad = flat;
    bad.shape.generate = "lumpy";
    CHECK(!world::MakeTerrain(s, bad, &why) && why.find("lumpy") != std::string::npos);
    bad = flat; bad.size = 2.0f;
    CHECK(!world::MakeTerrain(s, bad, &why));
    bad = flat; bad.resolution = 1000;
    CHECK(!world::MakeTerrain(s, bad, &why));
    bad = flat; bad.shape.height = std::numeric_limits<float>::quiet_NaN();
    CHECK(!world::MakeTerrain(s, bad, &why));
    bad = flat; bad.shape.terrace = 1;
    CHECK(!world::MakeTerrain(s, bad, &why));
    CHECK(s.Objects().size() == objects);
    CHECK(!world::ShapeTerrain(*s.CreateGameObject("Not Land"), world::TerrainShape()).empty());

    // Water: a lake at y = 6 over the flat terrain (ground 7 there is dry; dig a hole and it is wet).
    world::WaterOptions w;
    w.center = Vec3{0, 8, 0};
    w.size = 40.0f;
    w.depth = 3.0f;
    w.preset = "ocean";
    GameObject* sea = world::MakeWater(s, w, &why);
    CHECK(sea && sea->name == "Ocean" && sea->GetComponent<Water>() && std::fabs(sea->GetComponent<Water>()->size - 40.0f) < 1e-4f);
    const world::GroundHit wet = world::GroundAt(s, 0.0f, 0.0f);
    CHECK(wet.hit && wet.underWater && std::fabs(wet.waterHeight - 8.0f) < 1e-3f);
    world::WaterOptions badWater = w;
    badWater.preset = "lava";
    CHECK(!world::MakeWater(s, badWater, &why) && why.find("lava") != std::string::npos);
    badWater = w; badWater.size = 0.0f;
    CHECK(!world::MakeWater(s, badWater, &why));
}

/// The road's middle line against the land every half metre: the largest difference, after the road's own lift.
float RoadGap(Scene& s, GameObject* road, float lift = 0.0f) {
    const Spline* sp = road->GetComponent<Spline>();
    float worst = 0.0f;
    for (float d = 0.0f; d <= sp->Length(); d += 0.5f) {
        const Vec3 p = sp->PositionAtDistance(d);
        float h = 0.0f;
        if (world::LandHeight(s, p.x, p.z, h)) worst = std::max(worst, std::fabs(p.y - lift - h));
    }
    return worst;
}

void TestRoads() {
    RUN_SUITE("Roads and paths: they lie on the ground (a floor, a hilly terrain levelled under them), and the check finds a tree or a house on a road");
    Scene s("Roads");
    Floor(s);
    world::RoadOptions ro;
    ro.points = {Vec3{-15, 3, 0}, Vec3{15, -2, 0}};   // y is ignored
    ro.width = 4.0f;
    world::RoadResult r = world::MakeRoad(s, ro);
    CHECK(r.road && r.error.empty() && std::fabs(r.length - 30.0f) < 0.2f && r.samples >= 15);
    CHECK(r.worstGap < 0.01f && RoadGap(s, r.road) < 0.01f);
    CHECK(r.road && r.road->GetComponent<SplineMesh>() && r.road->GetComponent<MeshRenderer>() && !r.road->GetComponent<MeshRenderer>()->mesh.vertices.empty());
    GameObject* hit = nullptr;
    CHECK(world::OnRoad(s, 3.0f, 1.5f, 0.0f, &hit) && hit == r.road);
    CHECK(!world::OnRoad(s, 3.0f, 2.5f) && world::OnRoad(s, 3.0f, 2.5f, 1.0f));
    // A second road from the first one's end: they meet (both cover the joint, at the same height).
    world::RoadOptions branch = ro;
    branch.name = "Branch";
    branch.points = {Vec3{15, 0, 0}, Vec3{15, 0, 15}};
    const world::RoadResult br = world::MakeRoad(s, branch);
    GameObject* atJoint = nullptr;
    CHECK(br.road && world::OnRoad(s, 15.0f, 0.5f, 0.0f, &atJoint));
    CHECK(br.road && std::fabs(br.road->GetComponent<Spline>()->PositionAtDistance(0.0f).y - r.road->GetComponent<Spline>()->PositionAtDistance(r.length).y) < 0.01f);
    // A tree in the middle of the road and a house on its edge are reported; a tree beside it and the road itself are not.
    world::Place(s, {Item("mesh:Tree", "Road Tree", Vec3{5, 0, 0.3f}, true), Item("mesh:House", "Road House", Vec3{-8, 0, 2.5f}, true),
                     Item("mesh:Tree", "Side Tree", Vec3{5, 0, 5}, true), Item("mesh:Cart", "Cart", Vec3{10, 0, 0}, true)});
    world::CheckReport rep = world::Check(s);
    CHECK(Count(rep, world::Problem::OnRoad) == 2 && Count(rep, world::Problem::Floating) == 0 && rep.checked == 4);
    for (const world::Issue& i : rep.issues)
        if (i.problem == world::Problem::OnRoad) CHECK(i.other == r.road && (i.object->name == "Road Tree" || i.object->name == "Road House") && i.message.find("road") != std::string::npos);
    // Bad input.
    world::RoadOptions bad = ro;
    bad.points = {Vec3{0, 0, 0}};
    CHECK(!world::MakeRoad(s, bad).road);
    bad = ro; bad.width = 0.0f;
    CHECK(!world::MakeRoad(s, bad).road);
    bad = ro; bad.points = {Vec3{500, 0, 500}, Vec3{600, 0, 500}};   // no ground
    CHECK(!world::MakeRoad(s, bad).error.empty());
    bad = ro; bad.points = {Vec3{0, 0, 0}, Vec3{std::numeric_limits<float>::infinity(), 0, 0}};
    CHECK(!world::MakeRoad(s, bad).road);

    // Over hills: the terrain is levelled across the road, and the road rests on it within a few centimetres all along.
    Scene h("Hill Roads");
    world::TerrainOptions to;
    to.size = 200.0f;
    to.resolution = 128;
    to.shape.generate = "hills";
    to.shape.height = 18.0f;
    to.shape.seed = 5;
    GameObject* land = world::MakeTerrain(h, to);
    CHECK(land != nullptr);
    world::RoadOptions hr;
    hr.points = {Vec3{-80, 0, -60}, Vec3{-10, 0, 0}, Vec3{30, 0, 10}, Vec3{75, 0, 55}};
    hr.width = 6.0f;
    world::RoadResult hill = world::MakeRoad(h, hr);
    CHECK(hill.road && hill.samples > 60);
    const float gap = hill.road ? RoadGap(h, hill.road) : 99.0f;
    std::printf("  road over hills: %d samples, %.1f m long, worst gap to the ground %.3f m (measured again: %.3f)\n", hill.samples, (double)hill.length, (double)hill.worstGap, (double)gap);
    CHECK(hill.worstGap < 0.15f && gap < 0.15f);
    // Across its width the ground is level with it too (the terrain was levelled), not only along the middle.
    if (hill.road) {
        const Spline* sp = hill.road->GetComponent<Spline>();
        float across = 0.0f;
        for (float d = 2.0f; d < sp->Length() - 2.0f; d += 3.0f) {
            const SplineSample smp = sp->SampleAtDistance(d);
            for (float side : {-2.4f, 2.4f}) {
                const Vec3 p = smp.position + smp.right * side;
                float g = 0.0f;
                if (world::LandHeight(h, p.x, p.z, g)) across = std::max(across, std::fabs(g - smp.position.y));
            }
        }
        std::printf("  road over hills: worst ground step across its width %.3f m\n", (double)across);
        CHECK(across < 0.3f);
    }
    // A path is a thin strip of its own colour.
    world::RoadOptions po = hr;
    po.style = "path";
    po.width = 2.0f;
    po.points = {Vec3{-60, 0, 60}, Vec3{-20, 0, 70}};
    world::RoadResult path = world::MakeRoad(h, po);
    CHECK(path.road && path.road->name == "Path" && path.worstGap < 0.15f && path.road->GetComponent<MeshRenderer>()->color.r > path.road->GetComponent<MeshRenderer>()->color.b);
    const world::CheckReport clean = world::Check(h);
    CHECK(clean.Total() == 0);   // roads are ground: nothing to report
}

/// Every pair of parts of a building that overlap by more than a millimetre (world boxes; for a building that is not turned).
int OverlappingParts(GameObject* building) {
    std::vector<Bounds> boxes;
    for (Transform* k : building->transform->Children()) boxes.push_back(world::ObjectBounds(*k->gameObject));
    int n = 0;
    for (std::size_t i = 0; i < boxes.size(); ++i)
        for (std::size_t j = i + 1; j < boxes.size(); ++j) if (world::OverlapDepth(boxes[i], boxes[j]) > 1e-3f) ++n;
    return n;
}

void TestBuildings() {
    RUN_SUITE("Buildings from parts: the asked footprint and height, the door on the asked side, no part inside another, on the ground");
    Scene s("Buildings");
    Floor(s);
    world::BuildingOptions bo;
    bo.name = "Inn";
    bo.width = 8.0f;
    bo.depth = 6.0f;
    bo.floors = 2;
    bo.floorHeight = 3.0f;
    bo.door = "north";
    world::BuildingResult b = world::MakeBuilding(s, bo);
    CHECK(b.building && b.error.empty() && b.parts > 10);
    if (b.building) {
        // Hand-worked: walls 2 x 3 = 6 m, a 0.2 m ceiling, a gable 6 x 0.35 = 2.1 m high: 8.3 m in all. The footprint is
        // 8 x 6; windows lie 5 cm proud of the walls.
        const Vec3 size = b.box.Size();
        CHECK(std::fabs(size.x - 8.0f) <= 0.11f && std::fabs(size.z - 6.0f) <= 0.11f && std::fabs(size.y - 8.3f) < 0.02f);
        CHECK(std::fabs(b.box.Min().y) < 0.01f);   // on the floor's top
        CHECK(std::fabs(b.doorFacing.z - 1.0f) < 1e-3f && std::fabs(b.door.z - 3.0f) < 0.01f && std::fabs(b.door.x) < 0.01f);
        GameObject* door = nullptr;
        for (Transform* k : b.building->transform->Children()) if (k->gameObject->name == "Door") door = k->gameObject;
        CHECK(door && world::ObjectBounds(*door).center.z > 2.7f && std::fabs(world::ObjectBounds(*door).center.x) < 0.01f && world::ObjectBounds(*door).Min().y < 0.01f);
        CHECK(OverlappingParts(b.building) == 0);
        const world::CheckReport rep = world::Check(s);
        CHECK(rep.checked == 1 && rep.Total() == 0);   // one thing, resting on the ground
        world::ListFilter mine;
        mine.under = "Inn";
        CHECK(world::ListObjects(s, mine).total == (std::size_t)b.parts);
    }
    // The door on another side, and turned towards a point.
    bo.name = "East";
    bo.door = "east";
    bo.position = Vec3{-12, 0, -12};
    bo.roof = "hip";
    world::BuildingResult e = world::MakeBuilding(s, bo);
    CHECK(e.building && std::fabs(e.doorFacing.x - 1.0f) < 1e-3f && e.door.x > -12.0f + 2.9f);
    bo.name = "Facing";
    bo.door.clear();
    bo.faceToward = true;
    bo.toward = Vec3{12, 0, -5};
    bo.position = Vec3{12, 0, -14};
    bo.roof = "flat";
    bo.floors = 1;
    world::BuildingResult fb = world::MakeBuilding(s, bo);
    CHECK(fb.building && std::fabs(fb.doorFacing.z - 1.0f) < 1e-3f && std::fabs(fb.box.Size().y - 3.5f) < 0.02f);   // flat roof: 3 + 0.2 + 0.3
    CHECK(world::Check(s).Total() == 0);
    // Bad input.
    world::BuildingOptions bad = bo;
    bad.floors = 0;
    CHECK(!world::MakeBuilding(s, bad).building);
    bad = bo; bad.roof = "dome";
    CHECK(!world::CheckBuilding(bad).empty() && !world::MakeBuilding(s, bad).building);
    bad = bo; bad.width = 1000.0f;
    CHECK(!world::MakeBuilding(s, bad).building);
    bad = bo; bad.door = "up";
    CHECK(!world::MakeBuilding(s, bad).building);

    // On a hillside terrain: the ground under it is levelled, so it neither floats nor sinks.
    Scene h("Hill House");
    world::TerrainOptions to;
    to.size = 120.0f;
    to.resolution = 96;
    to.shape.generate = "hills";
    to.shape.height = 14.0f;
    to.shape.seed = 9;
    world::MakeTerrain(h, to);
    world::BuildingOptions hb;
    hb.position = Vec3{10, 0, -8};
    hb.width = 10.0f;
    hb.depth = 7.0f;
    world::BuildingResult on = world::MakeBuilding(h, hb);
    CHECK(on.building != nullptr);
    const world::CheckReport hr = world::Check(h);
    if (hr.Total()) for (const world::Issue& i : hr.issues) std::printf("  hill house: %s\n", i.message.c_str());
    CHECK(hr.checked == 1 && hr.Total() == 0);
}

void TestStreet() {
    RUN_SUITE("A street: buildings on both sides of a road at a spacing, every door facing it, none on it or inside another; full lots are skipped");
    Scene s("Street");
    world::TerrainOptions to;
    to.size = 160.0f;
    to.resolution = 80;
    to.shape.generate = "flat";
    to.shape.height = 0.0f;
    world::MakeTerrain(s, to);
    world::RoadOptions ro;
    ro.points = {Vec3{-60, 0, 0}, Vec3{60, 0, 0}};
    ro.width = 6.0f;
    world::RoadResult road = world::MakeRoad(s, ro);
    CHECK(road.road != nullptr);
    world::StreetOptions so;
    so.road = road.road;
    so.building.width = 8.0f;
    so.building.depth = 6.0f;
    so.spacing = 3.0f;
    so.setback = 2.0f;
    so.maxCount = 40;
    so.building.name = "House";
    const world::StreetResult st = world::MakeStreet(s, so);
    // Hand-worked: 120 m of road, lots of 8 + 3 = 11 m, the first in the middle of the first lot: 10 lots a side.
    CHECK(st.error.empty() && st.buildings.size() == 20 && st.skipped == 0);
    int facing = 0;
    for (const world::BuildingResult& b : st.buildings) {
        const Vec3 c = b.box.center;
        const Vec3 toRoad = Vec3{0, 0, -c.z} * (1.0f / std::max(1e-3f, std::fabs(c.z)));
        if (b.doorFacing.x * toRoad.x + b.doorFacing.z * toRoad.z > 0.99f) ++facing;
        // Door wall 3 + 2 = 5 m from the middle line, the back 6 m further.
        CHECK(std::fabs(std::fabs(b.door.z) - 5.0f) < 0.05f);
    }
    CHECK(facing == 20);
    const world::CheckReport rep = world::Check(s);
    if (rep.Total()) for (const world::Issue& i : rep.issues) std::printf("  street: %s\n", i.message.c_str());
    CHECK(rep.checked == 20 && rep.Total() == 0);
    // The same street again: every lot is taken now.
    const world::StreetResult again = world::MakeStreet(s, so);
    CHECK(again.buildings.empty() && again.skipped == 20);
    world::StreetOptions bad = so;
    bad.sides = "middle";
    CHECK(!world::MakeStreet(s, bad).error.empty());
    bad = so; bad.road = s.Find("House 1");
    CHECK(!world::MakeStreet(s, bad).error.empty());

    // A forest planted around it keeps off the road, out of the houses and out of the given square.
    GameObject* land = nullptr;
    for (const auto& up : s.Objects()) if (up->GetComponent<Terrain>()) land = up.get();
    world::ScatterOptions so2;
    so2.mesh = "Tree";
    so2.count = 3000;
    so2.seed = 4;
    so2.keepOut = {Bounds::FromMinMax(Vec3{-70, -10, 20}, Vec3{-40, 10, 50})};
    const world::ScatterResult sc = world::Scatter(s, *land, so2);
    CHECK(sc.layer && sc.planted > 300 && sc.keptOut > 40);
    int bad2 = 0;
    if (sc.layer) {
        const auto* f = sc.layer->GetComponent<Foliage>();
        CHECK((int)f->instances.size() == sc.total);
        for (const FoliageInstance& i : f->instances) {
            const Vec3 p = sc.layer->transform->TransformPoint(i.position);
            if (std::fabs(p.z) < 4.0f && std::fabs(p.x) <= 60.0f) ++bad2;                       // on the road or its edge
            if (p.x > -70 && p.x < -40 && p.z > 20 && p.z < 50) ++bad2;                           // in the square
            for (const world::BuildingResult& b : st.buildings) if (b.box.Contains(Vec3{p.x, b.box.center.y, p.z})) ++bad2;
        }
    }
    std::printf("  forest around the street: %d planted, %d kept out, %d in a place they must not be\n", sc.planted, sc.keptOut, bad2);
    CHECK(bad2 == 0);

    // Saved and loaded, the street is the same: the scene's text reads back to the same text (the editor's undo and
    // redo replay the scene as text, so a world that does not read back the same could not be redone), and it checks clean.
    const std::string text = SceneSerializer::Serialize(s);
    Scene back("Street Again");
    std::string err;
    CHECK(SceneSerializer::Deserialize(back, text, &err));
    const std::string again2 = SceneSerializer::Serialize(back);
    if (again2 != text) {
        std::size_t at = 0;
        while (at < text.size() && at < again2.size() && text[at] == again2[at]) ++at;
        const std::size_t from = text.rfind('\n', at) == std::string::npos ? 0 : text.rfind('\n', at) + 1;
        std::printf("  round trip differs at %zu:\n    saved:  %s\n    loaded: %s\n", at, text.substr(from, 160).c_str(), again2.substr(from, 160).c_str());
    }
    CHECK(again2 == text);
    CHECK(world::Check(back).Total() == 0);
}

void TestLighting() {
    RUN_SUITE("The lighting report: no sun, a noon sun, a low sun; how much of a picture is black or blown out");
    Scene s("Light");
    world::LightingReport r = world::Lighting(s);
    CHECK(!r.sun && !r.advice.empty() && r.advice[0].find("no sun") != std::string::npos);
    GameObject* sun = world::Place(s, {Item("light:directional", "Sun", Vec3{0, 10, 0})}).objects[0];
    sun->transform->SetEulerAngles(Vec3{90, 0, 0});   // pointing straight down
    r = world::Lighting(s);
    CHECK(r.sun == sun && std::fabs(r.sunElevation - 90.0f) < 0.5f && r.sunShadows);
    bool flat = false;
    for (const std::string& a : r.advice) flat |= a.find("overhead") != std::string::npos;
    CHECK(flat);
    sun->transform->SetEulerAngles(Vec3{6, 30, 0});   // just above the horizon, shining towards +Z turned 30 degrees
    r = world::Lighting(s);
    CHECK(std::fabs(r.sunElevation - 6.0f) < 0.5f && std::fabs(r.sunHeading - (-150.0f)) < 1.0f);
    bool low = false;
    for (const std::string& a : r.advice) low |= a.find("very low") != std::string::npos;
    CHECK(low);
    sun->transform->SetEulerAngles(Vec3{45, 30, 0});
    s.renderSettings.ambient = 0.25f;
    r = world::Lighting(s);
    CHECK(r.advice.empty());   // a good daylight setup: nothing to say
    // A picture: a quarter black, a quarter white, half grey.
    std::vector<unsigned char> px(16 * 4, 128);
    for (int i = 0; i < 4; ++i) for (int c = 0; c < 3; ++c) { px[i * 4 + c] = 0; px[(15 - i) * 4 + c] = 255; }
    r = world::Lighting(s, px.data(), 4, 4);
    CHECK(r.hasPicture && std::fabs(r.darkShare - 0.25f) < 1e-4f && std::fabs(r.brightShare - 0.25f) < 1e-4f && r.meanLuma > 0.4f && r.meanLuma < 0.6f);
    bool blown = false;
    for (const std::string& a : r.advice) blown |= a.find("blown out") != std::string::npos;
    CHECK(blown);
}

void TestVillage() {
    RUN_SUITE("A small village built only with the engine functions: land, a lake, two roads, a street of houses, a forest kept off them, a sun; the check is clean");
    Scene s("Village");
    world::TerrainOptions to;
    to.size = 240.0f;
    to.resolution = 160;
    to.shape.generate = "hills";
    to.shape.height = 16.0f;
    to.shape.seed = 11;
    to.shape.erosion = 20000;
    to.shape.smooth = 2;
    to.shape.fit = true;
    to.shape.low = 0.0f;
    to.shape.high = 14.0f;
    GameObject* land = world::MakeTerrain(s, to);
    world::WaterOptions wo;
    wo.center = Vec3{0, 2.0f, 0};
    wo.size = 240.0f;
    wo.preset = "lake";
    world::MakeWater(s, wo);
    world::RoadOptions main;
    main.name = "High Street";
    main.points = {Vec3{-90, 0, -20}, Vec3{-30, 0, -5}, Vec3{30, 0, 5}, Vec3{90, 0, 25}};
    main.width = 7.0f;
    const world::RoadResult high = world::MakeRoad(s, main);
    world::RoadOptions lane;
    lane.name = "Mill Lane";
    lane.points = {Vec3{0, 0, 0}, Vec3{10, 0, 40}, Vec3{0, 0, 80}};
    lane.width = 4.0f;
    const world::RoadResult mill = world::MakeRoad(s, lane);
    CHECK(land && high.road && mill.road && high.worstGap < 0.15f && mill.worstGap < 0.15f);
    world::StreetOptions so;
    so.road = high.road;
    so.building.name = "Cottage";
    so.building.width = 9.0f;
    so.building.depth = 7.0f;
    so.spacing = 5.0f;
    so.setback = 3.0f;
    so.maxCount = 24;
    so.seed = 2;
    const world::StreetResult st = world::MakeStreet(s, so);
    CHECK(st.buildings.size() >= 8);
    for (const auto& up : s.Objects()) if (up->GetComponent<Terrain>()) land = up.get();
    world::ScatterOptions trees;
    trees.mesh = "Pine";
    trees.count = 4000;
    trees.seed = 3;
    trees.maxSlope = 30.0f;
    world::Scatter(s, *land, trees);
    trees.mesh = "Tree";
    trees.seed = 5;
    trees.count = 2000;
    world::Scatter(s, *land, trees);
    GameObject* sun = world::Place(s, {Item("light:directional", "Sun", Vec3{0, 50, 0})}).objects[0];
    sun->transform->SetEulerAngles(Vec3{48, -35, 0});
    s.renderSettings.ambient = 0.3f;
    const world::CheckReport rep = world::Check(s);
    for (const world::Issue& i : rep.issues) std::printf("  village: %s\n", i.message.c_str());
    std::printf("  village: %zu houses (%d lots skipped), %zu things checked, %zu problems\n", st.buildings.size(), st.skipped, rep.checked, rep.Total());
    CHECK(rep.Total() == 0);
    CHECK(world::Lighting(s).advice.empty());
    // Pictures for a person to judge, only when asked for, and never into the repository.
    if (const char* dir = std::getenv("OKAY_SHOT_DIR")) {
        world::ListFilter all;
        all.limit = 0;
        const Bounds box = world::ListObjects(s, all).box;
        struct Shot { const char* name; float yaw, pitch; Bounds frame; };
        const Bounds street = Bounds::FromMinMax(Vec3{-60, 0, -40}, Vec3{40, 15, 40});
        for (const Shot& shot : {Shot{"village_top", 0.0f, 89.0f, box}, Shot{"village_corner", 45.0f, 35.0f, box}, Shot{"village_street_low", 200.0f, 12.0f, street}}) {
            const world::View v = world::FrameView(shot.frame, shot.yaw, shot.pitch, 60.0f, 16.0f / 9.0f);
            testing::SceneRenderOptions opt;
            opt.width = 960;
            opt.height = 540;
            opt.supersample = 2;
            opt.view.use = true;
            opt.view.eye = v.eye;
            opt.view.target = v.target;
            opt.view.farClip = std::max(1000.0f, v.distance * 4.0f);
            Image img;
            std::string err;
            if (!testing::RenderSceneToImage(s, img, opt, &err)) { std::printf("  picture: %s\n", err.c_str()); continue; }
            const std::string path = std::string(dir) + "/" + shot.name + ".png";
            CHECK(ImageWrite::WritePNG(path, img.Width(), img.Height(), 4, img.Data()));
            std::printf("  picture: %s\n", path.c_str());
        }
    }
}

/// The first place two scene texts differ, printed for a person.
void ShowDiff(const char* what, const std::string& a, const std::string& b) {
    if (a == b) return;
    std::size_t at = 0;
    while (at < a.size() && at < b.size() && a[at] == b[at]) ++at;
    const std::size_t from = a.rfind('\n', at) == std::string::npos ? 0 : a.rfind('\n', at) + 1;
    std::printf("  %s: round trip differs at %zu:\n    saved:  %s\n    loaded: %s\n", what, at, a.substr(from, 200).c_str(), b.substr(from, 200).c_str());
}

void TestRoundTrip() {
    RUN_SUITE("Everything the building functions make reads back from a saved scene as the same text (undo and redo replay the scene as text)");
    Scene s("Round Trip");
    Floor(s);
    std::vector<world::PlaceItem> items;
    for (int i = 0; i < 6; ++i) {
        world::PlaceItem it = Item(i % 2 ? "mesh:Tree" : "mesh:Pine", ("T" + std::to_string(i)).c_str(), Vec3{-10.0f + 2.5f * (float)i, 0, 8}, true);
        it.rotation = Vec3{0, (float)(i * 20), 0};
        it.scale = Vec3{1.2f, 1.2f, 1.2f};
        it.hasColor = true;
        it.color = Color{0.2f, 0.5f, 0.2f, 1.0f};
        items.push_back(it);
    }
    items.push_back(Item("light:point", "Lamp", Vec3{0, 3, 0}));
    world::Place(s, items);
    world::BuildingOptions bo;
    bo.name = "Hall";
    bo.position = Vec3{-10, 0, -10};
    bo.door = "east";
    bo.roof = "hip";
    bo.floors = 2;
    world::MakeBuilding(s, bo);
    world::WaterOptions wo;
    wo.center = Vec3{100, 1, 0};
    wo.preset = "pond";
    wo.size = 30.0f;
    world::MakeWater(s, wo);
    world::TerrainOptions to;
    to.name = "Isle";
    to.center = Vec3{0, 0, 200};
    to.size = 100.0f;
    to.resolution = 48;
    to.shape.generate = "islands";
    to.shape.height = 10.0f;
    GameObject* isle = world::MakeTerrain(s, to);
    world::ScatterOptions so;
    so.mesh = "Pine";
    so.count = 200;
    world::Scatter(s, *isle, so);
    // Something made after the plants: the layer's chunks are not saved, and must not shift the numbers of what follows.
    world::Place(s, {Item("mesh:Rock", "Late Rock", Vec3{5, 0, 5}, true)});
    s.renderSettings.fog = true;
    s.renderSettings.fogStart = 40.0f;
    const std::string text = SceneSerializer::Serialize(s);
    Scene back("Back");
    CHECK(SceneSerializer::Deserialize(back, text));
    const std::string again = SceneSerializer::Serialize(back);
    ShowDiff("mixed scene", text, again);
    CHECK(again == text);
}

} // namespace

int main() {
    Log::console = false;
    Game::Reset();
    TestKinds();
    TestPlaceAndRead();
    TestGround();
    TestCheckAndFix();
    TestViews();
    TestLand();
    TestRoads();
    TestBuildings();
    TestStreet();
    TestLighting();
    TestVillage();
    TestRoundTrip();
    TEST_MAIN_RESULT();
}
