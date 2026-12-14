// Three maps built by rules, with no AI and no editor, from the same engine functions the AI assistant's commands
// call (okay/Scene/WorldBuild.hpp): a village on a green, a forest valley with a lake, and a road town. Each map must
// pass the placement check (nothing floating, sunk, overlapping, under water or past the ground), and is drawn from
// four sides; with OKAY_SHOT_DIR=<folder> the pictures are written there as PNG for a person to judge (never into the
// repository). This is stage 6 of docs/design/claude_integration_audit.md in its first form, and the seed of the
// rule-based map generator: every step is a plain function call.
#include "test_framework.hpp"

#include "okay/Components/Light.hpp"
#include "okay/Components/MeshRenderer.hpp"
#include "okay/Components/Terrain.hpp"
#include "okay/Components/Water.hpp"
#include "okay/Core/Game.hpp"
#include "okay/Core/ImageWrite.hpp"
#include "okay/Core/Log.hpp"
#include "okay/Core/Random.hpp"
#include "okay/Math/Mathf.hpp"
#include "okay/Scene/GameObject.hpp"
#include "okay/Scene/Scene.hpp"
#include "okay/Scene/Transform.hpp"
#include "okay/Scene/WorldBuild.hpp"
#include "okay/Testing/Regression.hpp"

#include <cmath>
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>

using namespace okay;

namespace {

world::PlaceItem Thing(const std::string& kind, const std::string& name, float x, float z, float turn, Color color, float scale = 1.0f) {
    world::PlaceItem it;
    it.kind = kind;
    it.name = name;
    it.position = Vec3{x, 0, z};
    it.rotation = Vec3{0, turn, 0};
    it.scale = Vec3{scale, scale, scale};
    it.hasColor = true;
    it.color = color;
    it.onGround = true;
    return it;
}

/// A flat slab whose top is at y = 0 (ground, a road, a square).
world::PlaceItem Slab(const std::string& name, float x, float z, float width, float depth, Color color, float top = 0.0f, float turn = 0.0f) {
    world::PlaceItem it;
    it.kind = "cube";
    it.name = name;
    it.scale = Vec3{width, 0.4f, depth};
    it.position = Vec3{x, top - 0.2f, z};
    it.rotation = Vec3{0, turn, 0};
    it.hasColor = true;
    it.color = color;
    return it;
}

void Sun(Scene& s, float pitch, float yaw, Color color, float intensity) {
    world::PlaceItem sun;
    sun.kind = "light:directional";
    sun.name = "Sun";
    sun.position = Vec3{0, 40, 0};
    sun.rotation = Vec3{pitch, yaw, 0};
    sun.hasColor = true;
    sun.color = color;
    GameObject* g = world::Place(s, {sun}).objects[0];
    if (g) g->GetComponent<Light>()->intensity = intensity;
}

float Footprint(const char* kind) {
    const world::Kind* k = world::FindKind(kind);
    return k ? std::max(k->size.x, k->size.z) : 1.0f;
}

/// Draw the scene from four sides; with OKAY_SHOT_DIR the pictures are written there. Returns the share of the top
/// view the scene covers (0 to 1); a view that could not be drawn gives 0.
float Pictures(Scene& s, const std::string& name) {
    world::ListFilter all;
    all.limit = 0;
    const Bounds box = world::ListObjects(s, all).box;
    const char* dir = std::getenv("OKAY_SHOT_DIR");
    float least = 1.0f;
    for (const char* side : {"top", "corner", "front", "low"}) {
        float yaw = 0, pitch = 0;
        world::ViewAngles(side, yaw, pitch);
        testing::SceneRenderOptions opt;
        opt.width = 640;
        opt.height = 360;
        const world::View v = world::FrameView(box, yaw, pitch, 60.0f, (float)opt.width / (float)opt.height);
        opt.view.use = true;
        opt.view.eye = v.eye;
        opt.view.target = v.target;
        opt.view.fovDegrees = 60.0f;
        opt.view.farClip = std::max(1000.0f, v.distance * 4.0f);
        opt.background = Color::FromBytes(150, 185, 225);
        Image img;
        std::string why;
        if (!testing::RenderSceneToImage(s, img, opt, &why)) { std::printf("  %s %s: %s\n", name.c_str(), side, why.c_str()); least = 0.0f; continue; }
        const std::uint8_t* px = img.Data();
        std::size_t drawn = 0;
        for (int i = 0; i < img.Width() * img.Height(); ++i)
            if (std::abs(px[i * 4] - 150) > 2 || std::abs(px[i * 4 + 1] - 185) > 2 || std::abs(px[i * 4 + 2] - 225) > 2) ++drawn;
        const float share = (float)drawn / (float)(img.Width() * img.Height());
        if (std::string(side) == "top") least = std::min(least, share);
        if (share < 0.03f) least = 0.0f;   // a side view of a flat level is thin, but never empty
        if (dir && *dir) {
            const std::vector<std::uint8_t> png = ImageWrite::EncodePNG(img.Width(), img.Height(), 4, img.Data());
            std::ofstream f(std::string(dir) + "/" + name + "_" + side + ".png", std::ios::binary | std::ios::trunc);
            f.write((const char*)png.data(), (std::streamsize)png.size());
        }
    }
    return least;
}

/// The score a map gets: the placement check's counts and how much of the least-filled picture it covers.
void Judge(Scene& s, const std::string& name, std::size_t atLeastChecked = 20) {
    const world::CheckReport rep = world::Check(s);
    const float share = Pictures(s, name);
    world::ListFilter all;
    all.limit = 1;
    std::printf("  %s: %zu objects, %zu checked, %zu placement problems (floating %zu, sunk %zu, overlap %zu, slope %zu, water %zu, no ground %zu); top view filled %.0f%%\n",
                name.c_str(), world::ListObjects(s, all).total, rep.checked, rep.Total(), rep.counts[0], rep.counts[1], rep.counts[2], rep.counts[3], rep.counts[4], rep.counts[5],
                (double)share * 100.0);
    for (std::size_t i = 0; i < rep.issues.size() && i < 8; ++i) std::printf("    %s\n", rep.issues[i].message.c_str());
    CHECK(rep.checked >= atLeastChecked);
    CHECK(rep.Total() == 0);
    CHECK(share > 0.3f);
}

const Color kGrass = Color::FromBytes(92, 148, 74), kStone = Color::FromBytes(150, 148, 140), kWood = Color::FromBytes(140, 96, 58);
const Color kRoof = Color::FromBytes(176, 84, 60), kLeaf = Color::FromBytes(54, 118, 62), kPine = Color::FromBytes(38, 92, 60);
const Color kRoad = Color::FromBytes(84, 84, 88), kSand = Color::FromBytes(206, 190, 140), kWall = Color::FromBytes(222, 206, 172);

// ---- 1. A village on a green ------------------------------------------------------------------------------------------

void Village() {
    RUN_SUITE("Map 1: a village around a square (rules: a ring of houses facing the well, props beside each house, trees around the edge)");
    Scene s("Village");
    Random rng(11);
    std::vector<world::PlaceItem> items;
    items.push_back(Slab("Green", 0, 0, 96, 96, kGrass));
    items.push_back(Slab("Square", 0, 0, 16, 16, kSand, 0.05f));
    world::Place(s, items);
    items.clear();
    GameObject* town = s.CreateGameObject("Village");
    items.push_back(Thing("mesh:Well", "Well", 0, 0, 0, kStone));
    const int houses = 8;
    const float ring = 22.0f, house = Footprint("mesh:House");
    CHECK(2.0f * Mathf::PI * ring / (float)houses > house * 1.6f);   // the rule that keeps neighbours apart
    for (int i = 0; i < houses; ++i) {
        const float a = (float)i / (float)houses * 2.0f * Mathf::PI;
        const float x = std::sin(a) * ring, z = std::cos(a) * ring;
        const float face = a * Mathf::Rad2Deg + 180.0f;   // the door looks at the well
        items.push_back(Thing("mesh:House", "House " + std::to_string(i + 1), x, z, face, i % 2 ? kWall : kRoof, 1.4f));
        // A barrel and a crate beside the house, a lamp in front of it, each a fixed step away along the ring.
        const float side = a + 0.26f, lampR = ring - house * 1.4f * 0.5f - 2.5f;
        items.push_back(Thing("mesh:Barrel", "Barrel " + std::to_string(i + 1), std::sin(side) * (ring - 1.0f), std::cos(side) * (ring - 1.0f), 0, kWood));
        items.push_back(Thing("mesh:Crate", "Crate " + std::to_string(i + 1), std::sin(side + 0.07f) * (ring + 1.5f), std::cos(side + 0.07f) * (ring + 1.5f), 20.0f * (float)i, kWood));
        if (i % 2 == 0) items.push_back(Thing("mesh:StreetLamp", "Lamp " + std::to_string(i / 2 + 1), std::sin(a) * lampR, std::cos(a) * lampR, face, kStone));
    }
    items.push_back(Thing("mesh:Tower", "Watch Tower", 34, 34, 0, kStone, 1.2f));
    items.push_back(Thing("mesh:Windmill", "Windmill", -36, 30, 140, kWall, 1.2f));
    for (int i = 0; i < 4; ++i) items.push_back(Thing("mesh:Bench", "Bench " + std::to_string(i + 1), i < 2 ? -5.5f + 11.0f * (float)i : 0, i < 2 ? 0 : -5.5f + 11.0f * (float)(i - 2), i < 2 ? 90.0f : 0.0f, kWood));
    // Trees and bushes in a band around the edge, on a jittered grid so no two share a place.
    for (int gx = -8; gx <= 8; ++gx)
        for (int gz = -8; gz <= 8; ++gz) {
            const float x = (float)gx * 6.0f + rng.Range(-1.2f, 1.2f), z = (float)gz * 6.0f + rng.Range(-1.2f, 1.2f);
            const float r = std::sqrt(x * x + z * z);
            if (r < ring + 10.0f || std::fabs(x) > 45.0f || std::fabs(z) > 45.0f) continue;
            if ((std::fabs(x - 34) < 7 && std::fabs(z - 34) < 7) || (std::fabs(x + 36) < 8 && std::fabs(z - 30) < 8)) continue;   // the tower and the windmill
            const bool pine = rng.Range(0.0f, 1.0f) < 0.4f;
            items.push_back(Thing(pine ? "mesh:Pine" : "mesh:Tree", pine ? "Pine" : "Tree", x, z, rng.Range(0.0f, 360.0f), pine ? kPine : kLeaf, rng.Range(0.9f, 1.5f)));
        }
    for (world::PlaceItem& it : items) it.parent = town;
    const world::PlaceResult res = world::Place(s, items);
    CHECK(res.errors.empty());
    Sun(s, 50, 35, Color::FromBytes(255, 244, 220), 1.1f);
    s.renderSettings.ambient = 0.3f;
    Judge(s, "village");
}

// ---- 2. A forest valley with a lake -------------------------------------------------------------------------------------

void Valley() {
    RUN_SUITE("Map 2: a forest valley with a lake (rules: hills, a basin, water, plants only on dry gentle ground, a camp on the flattest dry spot)");
    Scene s("Valley");
    GameObject* land = s.CreateGameObject("Land");
    land->AddComponent<MeshRenderer>();
    auto* t = land->AddComponent<Terrain>();
    t->size = 160.0f;
    t->Resize(64);
    t->Hills(40, 14.0f, 5u);
    for (int i = 0; i < 2; ++i) t->Smooth();
    t->Normalize(3.0f, 15.0f);                            // every hill between 3 and 15 m
    t->FlattenAt(0.0f, 0.0f, 30.0f, 0.5f, 1.0f, 0.3f);   // the basin the lake fills
    t->Smooth();
    const float waterY = 2.2f;
    t->waterLevel = waterY;
    t->snowLevel = 17.0f;
    t->Apply();
    GameObject* lake = s.CreateGameObject("Lake");
    lake->transform->SetPosition(Vec3{0, waterY, 0});
    lake->AddComponent<Water>()->size = 160.0f;
    s.Update(0.0f);

    world::ScatterOptions pines;
    pines.mesh = "Pine"; pines.count = 900; pines.minHeight = waterY + 0.8f; pines.maxHeight = 16.0f; pines.maxSlope = 32.0f; pines.seed = 3;
    const world::ScatterResult a = world::Scatter(s, *land, pines);
    world::ScatterOptions trees = pines;
    trees.mesh = "Tree"; trees.count = 500; trees.maxHeight = 11.0f; trees.seed = 4;
    const world::ScatterResult b = world::Scatter(s, *land, trees);
    world::ScatterOptions rocks = pines;
    rocks.mesh = "Rock"; rocks.count = 160; rocks.maxSlope = 60.0f; rocks.maxHeight = 100.0f; rocks.seed = 5;
    const world::ScatterResult c = world::Scatter(s, *land, rocks);
    CHECK(a.planted > 150 && b.planted > 60 && c.planted > 60);
    std::printf("  planted %d pines, %d trees, %d rocks in 3 layers\n", a.planted, b.planted, c.planted);

    // The camp: the flattest dry spot near the shore, found by asking the ground on a grid.
    float bestX = 0, bestZ = 0, bestSlope = 1e9f;
    for (float x = -60; x <= 60; x += 4)
        for (float z = -60; z <= 60; z += 4) {
            // The whole camp (4 m around the spot) must be dry: the worst of five points counts.
            float worst = 0.0f;
            bool dry = true;
            static const float kAround[5][2] = {{0, 0}, {4, 0}, {-4, 0}, {0, 4}, {0, -4}};
            for (const auto& o : kAround) {
                const world::GroundHit g = world::GroundAt(s, x + o[0], z + o[1]);
                if (!g.hit || g.underWater || g.height < waterY + 0.4f || g.height > waterY + 8.0f) { dry = false; break; }
                worst = std::max(worst, g.slopeDegrees);
            }
            if (dry && worst < bestSlope) { bestSlope = worst; bestX = x; bestZ = z; }
        }
    CHECK(bestSlope < 25.0f);
    GameObject* camp = s.CreateGameObject("Camp");
    std::vector<world::PlaceItem> items = {
        Thing("mesh:Tent", "Tent", bestX, bestZ, 30, Color::FromBytes(196, 120, 60), 1.3f),
        Thing("mesh:Campfire", "Campfire", bestX + 3.2f, bestZ + 1.0f, 0, kStone),
        Thing("mesh:Crate", "Supplies", bestX - 2.6f, bestZ + 2.4f, 15, kWood),
        Thing("mesh:Lantern", "Lantern", bestX + 1.2f, bestZ - 2.8f, 0, Color::FromBytes(240, 200, 90)),
    };
    for (world::PlaceItem& it : items) it.parent = camp;
    CHECK(world::Place(s, items).errors.empty());
    Sun(s, 38, -50, Color::FromBytes(255, 236, 205), 1.15f);
    s.renderSettings.ambient = 0.28f;
    Judge(s, "valley", 4);
}

// ---- 3. A road town -----------------------------------------------------------------------------------------------------

void RoadTown() {
    RUN_SUITE("Map 3: a road town (rules: a crossroads, houses set back from the road at a fixed spacing, lamps every 12 m, nothing on the road)");
    Scene s("RoadTown");
    std::vector<world::PlaceItem> items;
    items.push_back(Slab("Ground", 0, 0, 140, 140, Color::FromBytes(118, 150, 84)));
    items.push_back(Slab("Main Road", 0, 0, 140, 7, kRoad, 0.04f));
    items.push_back(Slab("Cross Road", 0, 0, 7, 140, kRoad, 0.05f));
    world::Place(s, items);
    items.clear();
    GameObject* town = s.CreateGameObject("Town");
    const float house = Footprint("mesh:House") * 1.3f, setback = 3.5f + house * 0.5f + 3.5f;
    int n = 0;
    for (float x = -60; x <= 60; x += 12) {
        if (std::fabs(x) < 10) continue;   // keep the crossroads clear
        for (int sideZ = -1; sideZ <= 1; sideZ += 2) {
            ++n;
            const Color wall = n % 3 == 0 ? kRoof : n % 3 == 1 ? kWall : Color::FromBytes(170, 190, 205);
            items.push_back(Thing("mesh:House", "House " + std::to_string(n), x, (float)sideZ * setback, sideZ > 0 ? 180.0f : 0.0f, wall, 1.3f));
            items.push_back(Thing("mesh:Fence", "Fence " + std::to_string(n), x + 4.6f, (float)sideZ * (setback - house * 0.5f - 1.2f), 0, kWood));
            if (n % 2 == 0) items.push_back(Thing("mesh:Tree", "Yard Tree " + std::to_string(n), x - 4.2f, (float)sideZ * (setback + house * 0.5f + 3.0f), 37.0f * (float)n, kLeaf, 1.2f));
        }
        items.push_back(Thing("mesh:StreetLamp", "Lamp", x + 6.0f, 4.6f, 180, kStone));
    }
    for (float z = -60; z <= 60; z += 15) {
        if (std::fabs(z) < 24) continue;
        items.push_back(Thing("mesh:StreetLamp", "Lamp", 4.6f, z, 90, kStone));
        items.push_back(Thing("mesh:Bench", "Bench", -5.2f, z, 90, kWood));
        items.push_back(Thing("mesh:Pine", "Pine", -11.0f, z + 3.0f, 0, kPine, 1.3f));
    }
    items.push_back(Thing("mesh:Tower", "Clock Tower", 12, 34, 0, kStone, 1.3f));
    items.push_back(Thing("mesh:Well", "Well", -12, 34, 0, kStone));
    items.push_back(Thing("mesh:Cart", "Cart", 14.5f, -30, 25, kWood));
    items.push_back(Thing("mesh:Signpost", "Signpost", 5.0f, 5.0f, 45, kWood));
    for (world::PlaceItem& it : items) it.parent = town;
    const world::PlaceResult res = world::Place(s, items);
    CHECK(res.errors.empty());
    // The rule "nothing on the road", checked the way a generator would: no thing's box touches the road's strip.
    std::size_t onRoad = 0;
    for (GameObject* g : world::ObjectsInBox(s, Vec3{-70, 0.3f, -3.4f}, Vec3{70, 20, 3.4f})) onRoad += g->name != "Ground" && g->name != "Main Road" && g->name != "Cross Road";
    CHECK(onRoad == 0);
    Sun(s, 60, 20, Color::FromBytes(255, 250, 235), 1.2f);
    s.renderSettings.ambient = 0.32f;
    Judge(s, "road_town");
}

} // namespace

int main() {
    Log::console = false;
    Game::Reset();
    Village();
    Valley();
    RoadTown();
    TEST_MAIN_RESULT();
}
