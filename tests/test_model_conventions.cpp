// Model naming conventions at import (ApplyModelConventions, engine/src/Render/ModelImportConventions.cpp) and the
// texture lookup by name (FindModelTexture, okay/Render/TexturePath.hpp), on real OpenWar models:
//   tests/assets/fbx/openwar/...  copies of two OpenWar files (BMXBike.fbx, Diner.fbx; the owner's own models) with
//                                 1x1 stand-in pictures at the folders the files name, so CI needs no Git LFS;
//   OpenWarModels/...             the full set (Git LFS). When those files are present (git lfs pull), a car, the
//                                 human and a garment are imported too; otherwise that part says so and is skipped.
// Each import prints its objects (name, on/off, drawn or not, collider, world position) and the drawn bounds.
#include "test_framework.hpp"
#include <Okay.hpp>
#include "okay/Components/BlendShapes.hpp"
#include "okay/Components/LODGroup.hpp"
#include "okay/Components/MeshRenderer.hpp"
#include "okay/Components/SkinnedMesh.hpp"
#include "okay/Physics/Collider3D.hpp"
#include "okay/Render/ModelImport.hpp"
#include "okay/Render/TexturePath.hpp"
#include <cmath>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

using namespace okay;
namespace fs = std::filesystem;

static const fs::path kFixtures = fs::path(OKAY_SOURCE_DIR) / "tests" / "assets" / "fbx" / "openwar";
static const fs::path kOpenWar = fs::path(OKAY_SOURCE_DIR) / "OpenWarModels";

static GameObject* Find(GameObject* root, const std::string& name) {
    GameObject* hit = nullptr;
    root->ForEachDescendant([&](GameObject& g) { if (!hit && g.name == name) hit = &g; }, true, true);
    return hit;
}

static bool Drawn(GameObject* g) {
    auto* mr = g->GetComponent<MeshRenderer>();
    return mr && mr->enabled && g->ActiveInHierarchy() && !mr->mesh.vertices.empty();
}

struct Box { Vec3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f}; int meshes = 0; };

// World bounds of the drawn meshes, and a dump of every object.
static Box DumpAndBounds(GameObject* root, bool print) {
    Box b;
    root->ForEachDescendant([&](GameObject& g) {
        int depth = 0;
        for (Transform* t = g.transform->Parent(); t; t = t->Parent()) ++depth;
        const bool drawn = Drawn(&g);
        if (print) {
            const Vec3 p = g.transform->Position();
            std::printf("    %*s%s%s%s%s  pos(%.3f %.3f %.3f)\n", depth * 2, "", g.name.c_str(), g.ActiveInHierarchy() ? "" : " [off]",
                        g.GetComponent<MeshRenderer>() ? (drawn ? " [drawn]" : " [mesh hidden]") : "",
                        g.GetComponent<MeshCollider3D>() ? " [mesh collider]" : "", p.x, p.y, p.z);
        }
        if (!drawn) return;
        auto* mr = g.GetComponent<MeshRenderer>();
        ++b.meshes;
        Vec3 lo, hi; mr->mesh.Bounds(lo, hi);
        const Mat4 l2w = g.transform->LocalToWorldMatrix();
        for (int c = 0; c < 8; ++c) {
            const Vec3 w = l2w.MultiplyPoint(Vec3{c & 1 ? hi.x : lo.x, c & 2 ? hi.y : lo.y, c & 4 ? hi.z : lo.z});
            b.lo.x = std::fmin(b.lo.x, w.x); b.lo.y = std::fmin(b.lo.y, w.y); b.lo.z = std::fmin(b.lo.z, w.z);
            b.hi.x = std::fmax(b.hi.x, w.x); b.hi.y = std::fmax(b.hi.y, w.y); b.hi.z = std::fmax(b.hi.z, w.z);
        }
    }, true, true);
    if (print)
        std::printf("    drawn meshes: %d, bounds (%.3f %.3f %.3f) .. (%.3f %.3f %.3f), size %.3f x %.3f x %.3f m\n", b.meshes, b.lo.x,
                    b.lo.y, b.lo.z, b.hi.x, b.hi.y, b.hi.z, b.hi.x - b.lo.x, b.hi.y - b.lo.y, b.hi.z - b.lo.z);
    return b;
}

static bool EndsWith(const std::string& s, const std::string& tail) {
    return s.size() >= tail.size() && s.compare(s.size() - tail.size(), tail.size(), tail) == 0;
}

static bool Near(const Vec3& a, const Vec3& b, float eps) {
    return std::fabs(a.x - b.x) <= eps && std::fabs(a.y - b.y) <= eps && std::fabs(a.z - b.z) <= eps;
}

// A Git LFS pointer (the file was not pulled) is a short text file.
static bool Pulled(const fs::path& p) {
    std::error_code ec;
    return fs::is_regular_file(p, ec) && fs::file_size(p, ec) > 1024;
}

static void NameTests() {
    RUN_SUITE("conventions: names");
    CHECK(IsCollisionPartName("BMXBike_COL"));
    CHECK(IsCollisionPartName("VeloraPico_Cabin_COL"));
    CHECK(IsCollisionPartName("Wall_COL_2"));
    CHECK(IsCollisionPartName("Wall_col"));
    CHECK(IsCollisionPartName("Wall_COL.001"));
    CHECK(IsCollisionPartName("BMXBike_COL_OW_Palette"));   // a material part of a collision mesh
    CHECK(IsCollisionPartName("UCX_Wall"));
    CHECK(!IsCollisionPartName("COL"));
    CHECK(!IsCollisionPartName("Collar"));
    CHECK(!IsCollisionPartName("Wall_Color"));
    CHECK(!IsCollisionPartName("Coll_Box"));
    CHECK(!IsCollisionPartName("UCX_"));
    std::string base;
    CHECK(AuthoredLodLevel("BMXBike_LOD0", &base) == 0 && base == "BMXBike");
    CHECK(AuthoredLodLevel("Diner_LOD2", &base) == 2 && base == "Diner");
    CHECK(AuthoredLodLevel("Hoodie_M_lod1.001", &base) == 1 && base == "Hoodie_M");
    CHECK(AuthoredLodLevel("LOD0") == -1);
    CHECK(AuthoredLodLevel("Bike_LOD") == -1);
    CHECK(AuthoredLodLevel("Bike_LODx") == -1);
    CHECK(AuthoredLodLevel("Diner_LOD0_OWB_Brick") == -1);   // a material part under the LOD object, not a level
}

static void TextureLookupTests() {
    RUN_SUITE("conventions: textures found by name in a sibling Textures folder");
    const std::string bikeDir = (kFixtures / "Art" / "Models" / "Vehicles" / "Bikes").generic_u8string() + "/";
    const std::string written = "C:\\Users\\someone\\My project\\Assets\\OpenWar\\Art\\Models\\Textures\\OW_Palette.png";
    SetModelTextureRoots({});
    CHECK(FindModelTexture(written, bikeDir).empty());   // no allowed root: nothing outside the model's folder
    CHECK(SetModelTextureRoots({fs::absolute(kFixtures).u8string()}) == 1);
    const std::string got = FindModelTexture(written, bikeDir);
    CHECK(EndsWith(fs::u8path(got).generic_u8string(), "Art/Models/Textures/OW_Palette.png"));
    CHECK(EndsWith(fs::u8path(FindModelTexture("..\\..\\Textures\\OW_Palette.png", bikeDir)).generic_u8string(), "Textures/OW_Palette.png"));
    CHECK(FindModelTexture("missing_picture.png", bikeDir).empty());
    SetModelTextureRoots({});
}

static void BikeTests() {
    RUN_SUITE("conventions: OpenWar BMXBike.fbx (collision hull, LOD0/LOD1, markers, nested parts)");
    CHECK(SetModelTextureRoots({fs::absolute(kFixtures).u8string()}) == 1);   // what the editor does for its project
    Scene sc;
    bool ok = false;
    GameObject* root = ImportModelScene(sc, (kFixtures / "Art" / "Models" / "Vehicles" / "Bikes" / "BMXBike.fbx").u8string(), &ok);
    CHECK(ok && root);
    if (!root) return;
    const Box b = DumpAndBounds(root, true);

    GameObject* col = Find(root, "BMXBike_COL");
    CHECK(col && !Drawn(col));
    CHECK(col && col->GetComponent<MeshCollider3D>());
    CHECK(col && col->GetComponent<MeshCollider3D>() && col->GetComponent<MeshCollider3D>()->HasTriangles());
    GameObject* lod0 = Find(root, "BMXBike_LOD0");
    GameObject* lod1 = Find(root, "BMXBike_LOD1");
    CHECK(lod0 && lod0->ActiveInHierarchy());
    CHECK(lod1 && !lod1->ActiveInHierarchy());
    CHECK(lod0 && !lod0->GetComponent<LODGroup>());   // the file's own levels: no generated ones on top
    CHECK(col && !col->GetComponent<LODGroup>());

    // Markers: invisible, nothing but a transform.
    for (const char* m : {"Seat_Rider", "Hand_L", "Hand_R", "Foot_L", "Foot_R", "Enter_L", "Eye_Rider", "CameraTarget", "Light_Head", "Steer_Axis"}) {
        GameObject* g = Find(root, m);
        CHECK(g != nullptr);
        if (g) CHECK(g->Components().size() == 1 && !g->GetComponent<MeshRenderer>());
    }
    // Nesting two and three levels deep: Crank > Pedal_L > Foot_L, Steer > Wheel_F. Positions from the file's
    // Lcl Translation values added up (the rotations in between are 0.000004 degrees), in metres (UnitScaleFactor 100).
    GameObject* foot = Find(root, "Foot_L");
    CHECK(foot && foot->transform->Parent() && foot->transform->Parent()->gameObject->name == "Pedal_L");
    if (foot) CHECK(Near(foot->transform->Position(), Vec3{0.148f, 0.311f, -0.305f}, 2e-3f));
    GameObject* wheel = Find(root, "Wheel_F");
    CHECK(wheel && wheel->transform->Parent() && wheel->transform->Parent()->gameObject->name == "Steer");
    if (wheel) CHECK(Near(wheel->transform->Position(), Vec3{0.0f, 0.258f, 0.490f}, 2e-3f));
    CHECK(Near(root->transform->localScale, Vec3{1, 1, 1}, 1e-6f));   // the size the file states, not rescaled

    // A bike: about 1 to 2 m long, under 1.6 m high, standing on the ground.
    const Vec3 size = b.hi - b.lo;
    CHECK(b.meshes >= 8);
    CHECK(size.z > 1.0f && size.z < 2.2f);
    CHECK(size.y > 0.6f && size.y < 1.6f);
    CHECK(std::fabs(b.lo.y) < 0.05f);

    // The palette picture is found by name in Art/Models/Textures (the file names C:\Users\...\Textures\OW_Palette.png).
    auto* mr = lod0 ? lod0->GetComponentInChildren<MeshRenderer>(true) : nullptr;
    CHECK(mr && EndsWith(fs::u8path(mr->texture).generic_u8string(), "Art/Models/Textures/OW_Palette.png"));
    SetModelTextureRoots({});
}

static void BuildingTests() {
    RUN_SUITE("conventions: OpenWar Diner.fbx (two collision meshes, LOD0/1/2, many materials)");
    CHECK(SetModelTextureRoots({fs::absolute(kFixtures).u8string()}) == 1);
    Scene sc;
    bool ok = false;
    GameObject* root = ImportModelScene(sc, (kFixtures / "Art" / "Models" / "Buildings" / "Diner.fbx").u8string(), &ok);
    CHECK(ok && root);
    if (!root) return;
    const Box b = DumpAndBounds(root, true);
    for (const char* c : {"Diner_COL", "Diner_Door_COL"}) {
        GameObject* g = Find(root, c);
        CHECK(g != nullptr);
        if (!g) continue;
        int colliders = 0, drawn = 0;
        g->ForEachDescendant([&](GameObject& d) { if (d.GetComponent<MeshCollider3D>()) ++colliders; if (Drawn(&d)) ++drawn; }, true, true);
        CHECK(colliders >= 1 && drawn == 0);
    }
    GameObject* l0 = Find(root, "Diner_LOD0");
    GameObject* l1 = Find(root, "Diner_LOD1");
    GameObject* l2 = Find(root, "Diner_LOD2");
    CHECK(l0 && l0->ActiveInHierarchy());
    CHECK(l1 && !l1->ActiveInHierarchy());
    CHECK(l2 && !l2->ActiveInHierarchy());
    GameObject* door = Find(root, "Diner_Door");
    CHECK(door && Drawn(door->GetComponent<MeshRenderer>() ? door : door->transform->GetChild(0)->gameObject));
    // Many materials: one drawn part each under LOD0, with pictures from Buildings/Textures ("Textures\x.png").
    // OW_Glass and OW_Emissive are colour-only materials (the file names no picture for them).
    int parts = 0, textured = 0;
    if (l0) l0->ForEachDescendant([&](GameObject& d) {
        if (!Drawn(&d) || EndsWith(d.name, "_OW_Glass") || EndsWith(d.name, "_OW_Emissive")) return;
        ++parts;
        const std::string t = fs::u8path(d.GetComponent<MeshRenderer>()->texture).generic_u8string();
        if (t.find("Buildings/Textures/OWB_") != std::string::npos || EndsWith(t, "Textures/OW_Palette.png")) ++textured;
    }, true, true);
    std::printf("    LOD0: %d drawn parts, %d with their picture found\n", parts, textured);
    CHECK(parts >= 2);
    CHECK(textured == parts);
    // A building keeps its real size (the file is in metres): not shrunk to 2 units.
    const Vec3 size = b.hi - b.lo;
    CHECK(size.x > 5.0f || size.z > 5.0f);
    CHECK(Near(root->transform->localScale, Vec3{1, 1, 1}, 1e-6f));
    SetModelTextureRoots({});
}

// The full OpenWar set (Git LFS): a car, the human (skinned, blend shapes) and a garment (skinned, LOD0/1/2).
static void FullSetTests() {
    RUN_SUITE("conventions: OpenWarModels (Git LFS) when pulled");
    const fs::path car = kOpenWar / "Art" / "Models" / "Vehicles" / "VeloraPico.fbx";
    const fs::path human = kOpenWar / "Characters" / "OW_Human.fbx";
    const fs::path hoodie = kOpenWar / "Characters" / "Clothing2" / "Hoodie_M.fbx";
    if (!Pulled(car) || !Pulled(human) || !Pulled(hoodie)) {
        std::printf("    skipped: OpenWarModels not pulled (git lfs pull --include=\"OpenWarModels/Art/Models/Vehicles/VeloraPico.fbx,"
                    "OpenWarModels/Characters/OW_Human.fbx,OpenWarModels/Characters/Clothing2/Hoodie_M.fbx\")\n");
        return;
    }
    CHECK(SetModelTextureRoots({fs::absolute(kOpenWar).u8string()}) == 1);
    {
        Scene sc; bool ok = false;
        GameObject* root = ImportModelScene(sc, car.u8string(), &ok);
        CHECK(ok && root);
        if (root) {
            std::printf("  VeloraPico.fbx\n");
            const Box b = DumpAndBounds(root, true);
            for (const char* c : {"VeloraPico_Cabin_COL", "VeloraPico_Lower_COL"}) {
                GameObject* g = Find(root, c);
                CHECK(g && !Drawn(g) && g->GetComponent<MeshCollider3D>());
            }
            const Vec3 size = b.hi - b.lo;
            CHECK(size.z > 3.0f && size.z < 5.5f);   // a small car, metres
            // No VeloraPico_LOD0: the plainly named parts (Body, Door_FL, ...) are the detailed level, so the file's
            // LOD1 and LOD2 copies are both off instead of drawn over them.
            CHECK(Find(root, "VeloraPico_LOD1") && !Find(root, "VeloraPico_LOD1")->ActiveInHierarchy());
            CHECK(Find(root, "VeloraPico_LOD2") && !Find(root, "VeloraPico_LOD2")->ActiveInHierarchy());
            CHECK(Find(root, "Body") && Find(root, "Body")->ActiveInHierarchy());
            CHECK(Near(Find(root, "Door_FL") ? Find(root, "Door_FL")->transform->localPosition : Vec3{}, Vec3{0.876f, 0.766f, 0.715f}, 2e-3f));
        }
    }
    {
        Scene sc; bool ok = false;
        GameObject* root = ImportModelScene(sc, human.u8string(), &ok);
        CHECK(ok && root);
        if (root) {
            int skinned = 0, shapes = 0, drawn = 0;
            root->ForEachDescendant([&](GameObject& g) {
                if (g.GetComponent<SkinnedMesh>()) ++skinned;
                if (auto* bs = g.GetComponent<BlendShapes>()) shapes += (int)bs->shapes.size();
                if (Drawn(&g)) ++drawn;
            }, true, true);
            const Box b = DumpAndBounds(root, false);
            std::printf("  OW_Human.fbx: %d skinned meshes, %d blend shapes, %d drawn, height %.3f m, humanoid bones %d of 15\n", skinned, shapes,
                        drawn, b.hi.y - b.lo.y, CountHumanoidBones(sc, root));
            CHECK(skinned >= 1);
            CHECK(shapes >= 1);
            CHECK(b.hi.y - b.lo.y > 1.4f && b.hi.y - b.lo.y < 2.2f);
            CHECK(CountHumanoidBones(sc, root) >= 8);
        }
    }
    {
        Scene sc; bool ok = false;
        GameObject* root = ImportModelScene(sc, hoodie.u8string(), &ok);
        CHECK(ok && root);
        if (root) {
            int skinned = 0, on = 0, off = 0;
            root->ForEachDescendant([&](GameObject& g) {
                if (g.GetComponent<SkinnedMesh>()) ++skinned;
                const int lv = AuthoredLodLevel(g.name);
                if (lv >= 0) (g.ActiveInHierarchy() ? on : off)++;
            }, true, true);
            std::printf("  Hoodie_M.fbx: %d skinned meshes, LOD objects on %d, off %d\n", skinned, on, off);
            CHECK(skinned >= 1);
            CHECK(on >= 1 && off >= 1);
        }
    }
    SetModelTextureRoots({});
}

int main() {
    NameTests();
    TextureLookupTests();
    BikeTests();
    BuildingTests();
    FullSetTests();
    TEST_MAIN_RESULT();
}
