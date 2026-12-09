// World Building (okay/Scene/WorldBuild.hpp): the engine functions a script, the automation commands and a rule-based
// map generator share. Checked on real scenes with no editor and no AI: the kinds' measured sizes, the scene read back
// compactly, the ground under a point (a floor, a terrain, water), placing many things, the placement check and its
// fix, and view framing. Hand-worked values: a unit cube is 1 x 1 x 1 with its lowest point at -0.5; a floor whose top
// is at y = 0 puts a cube resting on it at y = 0.5.
#include "test_framework.hpp"

#include "okay/Components/Light.hpp"
#include "okay/Components/MeshRenderer.hpp"
#include "okay/Components/Terrain.hpp"
#include "okay/Components/Water.hpp"
#include "okay/Core/Game.hpp"
#include "okay/Core/Log.hpp"
#include "okay/Math/Mathf.hpp"
#include "okay/Scene/GameObject.hpp"
#include "okay/Scene/Scene.hpp"
#include "okay/Scene/Transform.hpp"
#include "okay/Scene/WorldBuild.hpp"
#include "okay/Scene/WorldKinds.hpp"

#include <cmath>
#include <limits>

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
    CHECK(std::fabs(top.target.y - 3.0f) < 1e-3f && top.eye.y > 25.0f && std::fabs(top.eye.x) < 1e-3f);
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

} // namespace

int main() {
    Log::console = false;
    Game::Reset();
    TestKinds();
    TestPlaceAndRead();
    TestGround();
    TestCheckAndFix();
    TestViews();
    TEST_MAIN_RESULT();
}
