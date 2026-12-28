// Unity project import (okay/Scene/UnityFiles.hpp): the YAML subset reader, a scene with every converted
// component, a template instance with changes, the Z mirror, the report, and a whole project to .okayscene.
// The Unity files below are written by hand for this test in the documented text layout (no file was copied).
#include "test_framework.hpp"
#include <Okay.hpp>
#include "okay/Components/AudioSource.hpp"
#include "okay/Components/Camera.hpp"
#include "okay/Components/Light.hpp"
#include "okay/Components/MeshRenderer.hpp"
#include "okay/Physics/Collider3D.hpp"
#include "okay/Physics/Rigidbody3D.hpp"
#include "okay/Render/ModelImport.hpp"
#include "okay/Scene/SceneSerializer.hpp"
#include "okay/Scene/UnityFiles.hpp"

#include <cmath>
#include <filesystem>
#include <fstream>

using namespace okay;
namespace uf = okay::unityfiles;
namespace fs = std::filesystem;

static void TestYaml() {
    RUN_SUITE("YAML subset");
    const uf::Node n = uf::ParseYaml(
        "a: 1\n"
        "name: 'it''s'\n"
        "q: \"x\\ty\"\n"
        "pos: {x: 1, y: -2.5, z: 3}\n"
        "list:\n"
        "- {fileID: 4}\n"
        "- component: {fileID: 5}\n"
        "  extra: yes\n"
        "nested:\n"
        "  inner:\n"
        "    deep: 7\n"
        "  seq:\n"
        "  - 1\n"
        "  - 2\n"
        "empty: []\n"
        "long: {a: 1,\n"
        "  b: 2}\n"
        "folded: one\n"
        "  two\n");
    CHECK(n.kind == uf::Node::Kind::Map);
    CHECK(n["a"].Num() == 1);
    CHECK(n["name"].Str() == "it's");
    CHECK(n["q"].Str() == "x\ty");
    CHECK_NEAR(n["pos"]["y"].Num(), -2.5, 1e-9);
    CHECK(n["list"].seq.size() == 2);
    CHECK(n["list"].seq[0]["fileID"].Str() == "4");
    CHECK(n["list"].seq[1]["component"]["fileID"].Str() == "5");
    CHECK(n["list"].seq[1]["extra"].Str() == "yes");
    CHECK(n["nested"]["inner"]["deep"].Num() == 7);
    CHECK(n["nested"]["seq"].seq.size() == 2 && n["nested"]["seq"].seq[1].Num() == 2);
    CHECK(n["empty"].kind == uf::Node::Kind::Seq && n["empty"].seq.empty());
    CHECK(n["long"]["b"].Num() == 2);
    CHECK(n["folded"].Str() == "one two");
    CHECK(n["missing"]["chain"].IsNull());   // lookups chain safely

    std::vector<uf::Document> docs;
    std::string err;
    CHECK(!uf::ReadDocuments("just some text\n", docs, &err) && !err.empty());
    CHECK(uf::ReadDocuments("%YAML 1.1\n--- !u!4 &-123 stripped\nTransform:\n  m_Father: {fileID: 0}\n", docs));
    CHECK(docs.size() == 1 && docs[0].classId == 4 && docs[0].fileId == "-123" && docs[0].stripped);
    CHECK(docs[0].className == "Transform");
}

// A template (prefab): a root "Crate" with a child "Lid".
static const char* kCratePrefab =
    "%YAML 1.1\n%TAG !u! tag:unity3d.com,2011:\n"
    "--- !u!1 &100\nGameObject:\n  m_Component:\n  - component: {fileID: 101}\n  - component: {fileID: 102}\n"
    "  m_Layer: 0\n  m_Name: Crate\n  m_TagString: Untagged\n  m_IsActive: 1\n"
    "--- !u!4 &101\nTransform:\n  m_GameObject: {fileID: 100}\n  m_LocalRotation: {x: 0, y: 0, z: 0, w: 1}\n"
    "  m_LocalPosition: {x: 0, y: 0, z: 0}\n  m_LocalScale: {x: 1, y: 1, z: 1}\n  m_Children:\n  - {fileID: 201}\n"
    "  m_Father: {fileID: 0}\n"
    "--- !u!33 &102\nMeshFilter:\n  m_GameObject: {fileID: 100}\n"
    "  m_Mesh: {fileID: 10202, guid: 0000000000000000e000000000000000, type: 0}\n"
    "--- !u!1 &200\nGameObject:\n  m_Component:\n  - component: {fileID: 201}\n  m_Name: Lid\n  m_IsActive: 1\n"
    "--- !u!4 &201\nTransform:\n  m_GameObject: {fileID: 200}\n  m_LocalRotation: {x: 0, y: 0, z: 0, w: 1}\n"
    "  m_LocalPosition: {x: 0, y: 0.5, z: 0.25}\n  m_LocalScale: {x: 1, y: 0.1, z: 1}\n  m_Children: []\n"
    "  m_Father: {fileID: 101}\n";

static const char* kRedMaterial =
    "%YAML 1.1\n%TAG !u! tag:unity3d.com,2011:\n"
    "--- !u!21 &2100000\nMaterial:\n  m_Name: Red\n  m_ShaderKeywords: _EMISSION\n  m_SavedProperties:\n"
    "    m_TexEnvs:\n    - _BumpMap:\n        m_Texture: {fileID: 0}\n        m_Scale: {x: 1, y: 1}\n"
    "    - _MainTex:\n        m_Texture: {fileID: 2800000, guid: aaaa0000aaaa0000aaaa0000aaaa0000, type: 3}\n"
    "        m_Scale: {x: 1, y: 1}\n"
    "    m_Floats:\n    - _Metallic: 0.25\n"
    "    m_Colors:\n    - _Color: {r: 1, g: 0, b: 0, a: 1}\n    - _EmissionColor: {r: 0.5, g: 0.5, b: 0, a: 1}\n";

// The scene: a camera, a sun, a turned cube with a child sphere, a body with a collider and a script, and the
// crate template placed under the cube with its name and height changed.
static const char* kScene =
    "%YAML 1.1\n%TAG !u! tag:unity3d.com,2011:\n"
    "--- !u!104 &2\nRenderSettings:\n  m_Fog: 0\n"
    // Camera at z = -10 looking down +Z (Unity's forward).
    "--- !u!1 &10\nGameObject:\n  m_Name: Main Camera\n  m_TagString: MainCamera\n  m_IsActive: 1\n"
    "--- !u!4 &11\nTransform:\n  m_GameObject: {fileID: 10}\n  m_LocalRotation: {x: 0, y: 0, z: 0, w: 1}\n"
    "  m_LocalPosition: {x: 0, y: 1, z: -10}\n  m_LocalScale: {x: 1, y: 1, z: 1}\n  m_Children: []\n  m_Father: {fileID: 0}\n"
    "--- !u!20 &12\nCamera:\n  m_GameObject: {fileID: 10}\n  m_NormalizedViewPortRect:\n    serializedVersion: 2\n"
    "    x: 0\n    y: 0\n    width: 1\n    height: 1\n  near clip plane: 0.3\n  far clip plane: 1000\n"
    "  field of view: 70\n  orthographic: 0\n  orthographic size: 5\n"
    // Sun.
    "--- !u!1 &20\nGameObject:\n  m_Name: Sun\n  m_IsActive: 1\n"
    "--- !u!4 &21\nTransform:\n  m_GameObject: {fileID: 20}\n  m_LocalRotation: {x: 0.40821788, y: -0.23456968, z: 0.10938163, w: 0.8754261}\n"
    "  m_LocalPosition: {x: 0, y: 3, z: 0}\n  m_LocalScale: {x: 1, y: 1, z: 1}\n  m_Children: []\n  m_Father: {fileID: 0}\n"
    "--- !u!108 &22\nLight:\n  m_GameObject: {fileID: 20}\n  m_Enabled: 1\n  m_Type: 1\n"
    "  m_Color: {r: 1, g: 0.95686275, b: 0.8392157, a: 1}\n  m_Intensity: 1.5\n  m_Range: 10\n  m_SpotAngle: 30\n"
    // Cube turned 90 degrees about Y, red material, with a child sphere listed in m_Children.
    "--- !u!1 &30\nGameObject:\n  m_Component:\n  - component: {fileID: 31}\n  - component: {fileID: 32}\n"
    "  - component: {fileID: 33}\n  m_Name: Cube\n  m_Layer: 3\n  m_IsActive: 1\n"
    "--- !u!4 &31\nTransform:\n  m_GameObject: {fileID: 30}\n  m_LocalRotation: {x: 0, y: 0.70710677, z: 0, w: 0.70710677}\n"
    "  m_LocalPosition: {x: 1, y: 2, z: 3}\n  m_LocalScale: {x: 2, y: 2, z: 2}\n  m_Children:\n  - {fileID: 41}\n"
    "  m_Father: {fileID: 0}\n"
    "--- !u!33 &32\nMeshFilter:\n  m_GameObject: {fileID: 30}\n"
    "  m_Mesh: {fileID: 10202, guid: 0000000000000000e000000000000000, type: 0}\n"
    "--- !u!23 &33\nMeshRenderer:\n  m_GameObject: {fileID: 30}\n  m_Enabled: 1\n  m_CastShadows: 0\n"
    "  m_ReceiveShadows: 1\n  m_Materials:\n  - {fileID: 2100000, guid: bbbb0000bbbb0000bbbb0000bbbb0000, type: 2}\n"
    "--- !u!1 &40\nGameObject:\n  m_Name: Ball\n  m_IsActive: 0\n"
    "--- !u!4 &41\nTransform:\n  m_GameObject: {fileID: 40}\n  m_LocalRotation: {x: 0, y: 0, z: 0, w: 1}\n"
    "  m_LocalPosition: {x: 0, y: 1, z: 0}\n  m_LocalScale: {x: 1, y: 1, z: 1}\n  m_Children: []\n  m_Father: {fileID: 31}\n"
    "--- !u!33 &42\nMeshFilter:\n  m_GameObject: {fileID: 40}\n"
    "  m_Mesh: {fileID: 10207, guid: 0000000000000000e000000000000000, type: 0}\n"
    "--- !u!23 &43\nMeshRenderer:\n  m_GameObject: {fileID: 40}\n  m_Enabled: 1\n  m_Materials:\n"
    "  - {fileID: 10303, guid: 0000000000000000f000000000000000, type: 0}\n"
    // A falling box with a script.
    "--- !u!1 &50\nGameObject:\n  m_Name: Box\n  m_IsActive: 1\n"
    "--- !u!4 &51\nTransform:\n  m_GameObject: {fileID: 50}\n  m_LocalRotation: {x: 0, y: 0, z: 0, w: 1}\n"
    "  m_LocalPosition: {x: -2, y: 5, z: 0}\n  m_LocalScale: {x: 1, y: 1, z: 1}\n  m_Children: []\n  m_Father: {fileID: 0}\n"
    "--- !u!54 &52\nRigidbody:\n  m_GameObject: {fileID: 50}\n  m_Mass: 3\n  m_Drag: 0.1\n  m_AngularDrag: 0.05\n"
    "  m_UseGravity: 1\n  m_IsKinematic: 0\n  m_Constraints: 2\n  m_CollisionDetection: 1\n"
    "--- !u!65 &53\nBoxCollider:\n  m_GameObject: {fileID: 50}\n  m_IsTrigger: 0\n  m_Enabled: 1\n"
    "  m_Size: {x: 1, y: 2, z: 3}\n  m_Center: {x: 0, y: 0, z: 0.5}\n"
    "--- !u!136 &54\nCapsuleCollider:\n  m_GameObject: {fileID: 50}\n  m_IsTrigger: 1\n  m_Radius: 0.25\n"
    "  m_Height: 1.5\n  m_Direction: 2\n  m_Center: {x: 0, y: 0, z: 0}\n"
    "--- !u!114 &55\nMonoBehaviour:\n  m_GameObject: {fileID: 50}\n  m_Enabled: 1\n"
    "  m_Script: {fileID: 11500000, guid: cccc0000cccc0000cccc0000cccc0000, type: 3}\n  speed: 4\n"
    "--- !u!82 &56\nAudioSource:\n  m_GameObject: {fileID: 50}\n  m_audioClip: {fileID: 8300000, guid: dddd0000dddd0000dddd0000dddd0000, type: 3}\n"
    "  m_PlayOnAwake: 1\n  m_Volume: 0.5\n  m_Pitch: 1\n  Loop: 1\n  MinDistance: 2\n"
    // The crate template under the cube, renamed and raised; a stand-in for its root transform, and an object
    // of the scene placed under the template's lid.
    "--- !u!1001 &60\nPrefabInstance:\n  m_ObjectHideFlags: 0\n  serializedVersion: 2\n  m_Modification:\n"
    "    m_TransformParent: {fileID: 31}\n    m_Modifications:\n"
    "    - target: {fileID: 100, guid: eeee0000eeee0000eeee0000eeee0000, type: 3}\n      propertyPath: m_Name\n"
    "      value: Big Crate\n      objectReference: {fileID: 0}\n"
    "    - target: {fileID: 101, guid: eeee0000eeee0000eeee0000eeee0000, type: 3}\n"
    "      propertyPath: m_LocalPosition.z\n      value: 4\n      objectReference: {fileID: 0}\n"
    "    - target: {fileID: 101, guid: eeee0000eeee0000eeee0000eeee0000, type: 3}\n"
    "      propertyPath: m_LocalEulerAnglesHint.y\n      value: 0\n      objectReference: {fileID: 0}\n"
    "    m_RemovedComponents: []\n  m_SourcePrefab: {fileID: 100100000, guid: eeee0000eeee0000eeee0000eeee0000, type: 3}\n"
    "--- !u!4 &61 stripped\nTransform:\n  m_CorrespondingSourceObject: {fileID: 201, guid: eeee0000eeee0000eeee0000eeee0000, type: 3}\n"
    "  m_PrefabInstance: {fileID: 60}\n"
    "--- !u!1 &70\nGameObject:\n  m_Name: Coin\n  m_IsActive: 1\n"
    "--- !u!4 &71\nTransform:\n  m_GameObject: {fileID: 70}\n  m_LocalRotation: {x: 0, y: 0, z: 0, w: 1}\n"
    "  m_LocalPosition: {x: 0, y: 0, z: 0}\n  m_LocalScale: {x: 1, y: 1, z: 1}\n  m_Children: []\n  m_Father: {fileID: 61}\n";

static uf::ProjectIndex MakeIndex() {
    uf::ProjectIndex idx;
    idx.Add("aaaa0000aaaa0000aaaa0000aaaa0000", "Assets/Textures/brick.png");
    idx.Add("bbbb0000bbbb0000bbbb0000bbbb0000", "Assets/Materials/Red.mat");
    idx.Add("cccc0000cccc0000cccc0000cccc0000", "Assets/Scripts/Mover.cs");
    idx.Add("dddd0000dddd0000dddd0000dddd0000", "Assets/Audio/hum.wav");
    idx.Add("eeee0000eeee0000eeee0000eeee0000", "Assets/Prefabs/Crate.prefab");
    idx.AddText("Assets/Materials/Red.mat", kRedMaterial);
    idx.AddText("Assets/Prefabs/Crate.prefab", kCratePrefab);
    return idx;
}

static bool Near(const Vec3& a, const Vec3& b, float eps = 1e-4f) {
    return std::fabs(a.x - b.x) < eps && std::fabs(a.y - b.y) < eps && std::fabs(a.z - b.z) < eps;
}

static void TestScene() {
    RUN_SUITE("scene: objects, components, the Z mirror");
    Scene scene("Imported");
    uf::ProjectIndex idx = MakeIndex();
    uf::Report rep;
    std::string err;
    std::vector<GameObject*> roots = uf::ImportText(kScene, scene, &idx, &rep, &err);
    CHECK(err.empty());
    // Main Camera, Sun, Cube, Box, Coin? No: Coin hangs under the crate's lid. Roots: camera, sun, cube, box.
    CHECK(roots.size() == 4);
    CHECK(rep.objects == 8);   // 6 in the scene + Crate and Lid from the template
    CHECK(rep.templates == 1);

    GameObject* cam = scene.Find("Main Camera");
    CHECK(cam && cam->GetComponent<Camera>());
    if (cam) {
        CHECK(cam->tag == "MainCamera");
        CHECK(Near(cam->transform->localPosition, Vec3{0, 1, 10}));   // z mirrored
        // Unity's camera looked down +Z at the scene; ours looks down -Z (the Back vector) at the mirrored scene.
        CHECK(Near(cam->transform->Rotation() * Vec3::Back, Vec3{0, 0, -1}));
        const Camera* c = cam->GetComponent<Camera>();
        CHECK_NEAR(c->fieldOfView, 70, 1e-5);
        CHECK(c->projection == Camera::Projection::Perspective);
        CHECK_NEAR(c->farClip, 1000, 1e-3);
    }

    GameObject* sun = scene.Find("Sun");
    CHECK(sun && sun->GetComponent<Light>());
    if (sun && sun->GetComponent<Light>()) {
        CHECK(sun->GetComponent<Light>()->type == Light::Type::Directional);
        CHECK_NEAR(sun->GetComponent<Light>()->intensity, 1.5, 1e-6);
        // It shines down and away from the camera, as in Unity (50, -30, 0): our lights shine along Forward, our cameras look
        // the other way, so the camera's mirror alone left every sun shining up from under the floor.
        CHECK(Near(sun->transform->Forward(), Vec3{-0.3214f, -0.7660f, -0.5567f}, 1e-3f));
    }

    GameObject* cube = scene.Find("Cube");
    CHECK(cube != nullptr);
    if (cube) {
        CHECK(Near(cube->transform->localPosition, Vec3{1, 2, -3}));
        CHECK(Near(cube->transform->localScale, Vec3{2, 2, 2}));
        // Turned 90 degrees about Y in Unity: its forward (+Z) pointed at +X. After the mirror the forward is -Z,
        // and it must still point at +X.
        CHECK(Near(cube->transform->Rotation() * Vec3::Back, Vec3{1, 0, 0}));
        CHECK(cube->layer == 3);
        const MeshRenderer* mr = cube->GetComponent<MeshRenderer>();
        CHECK(mr != nullptr);
        if (mr) {
            CHECK(mr->mesh.name == "Cube");
            CHECK(!mr->castShadows && mr->receiveShadows);
            CHECK_NEAR(mr->color.r, 1, 1e-6);
            CHECK_NEAR(mr->color.g, 0, 1e-6);
            CHECK(mr->texture == "Assets/Textures/brick.png");
            CHECK_NEAR(mr->metallic, 0.25, 1e-6);
            CHECK_NEAR(mr->emissive.r, 0.5, 1e-6);
        }
        CHECK(cube->transform->ChildCount() == 2);   // Ball, then the crate template
    }

    GameObject* ball = scene.Find("Ball");
    CHECK(ball && cube && ball->transform->Parent() == cube->transform);
    if (ball) {
        CHECK(!ball->active);
        CHECK(ball->GetComponent<MeshRenderer>() && ball->GetComponent<MeshRenderer>()->mesh.name == "Sphere");
    }

    GameObject* box = scene.Find("Box");
    CHECK(box != nullptr);
    if (box) {
        const Rigidbody3D* rb = box->GetComponent<Rigidbody3D>();
        CHECK(rb && rb->mass == 3.0f && rb->freezeX && !rb->freezeY && rb->continuousCollision && !rb->freezeRotation);
        const BoxCollider3D* bc = box->GetComponent<BoxCollider3D>();
        CHECK(bc && Near(bc->size, Vec3{1, 2, 3}) && Near(bc->offset, Vec3{0, 0, -0.5f}));
        const CapsuleCollider3D* cc = box->GetComponent<CapsuleCollider3D>();
        CHECK(cc && cc->isTrigger && cc->axis == 2 && cc->radius == 0.25f && cc->height == 1.5f);
        const AudioSource* a = box->GetComponent<AudioSource>();
        CHECK(a && a->clipPath == "Assets/Audio/hum.wav" && a->loop && a->volume == 0.5f && a->playOnAwake);
    }

    GameObject* crate = scene.Find("Big Crate");
    CHECK(crate && cube && crate->transform->Parent() == cube->transform);
    if (crate) {
        CHECK(Near(crate->transform->localPosition, Vec3{0, 0, -4}));   // the change, mirrored
        CHECK(crate->GetComponent<MeshRenderer>() != nullptr);
    }
    GameObject* lid = scene.Find("Lid");
    CHECK(lid && crate && lid->transform->Parent() == crate->transform);
    if (lid) CHECK(Near(lid->transform->localPosition, Vec3{0, 0.5f, -0.25f}));
    GameObject* coin = scene.Find("Coin");
    CHECK(coin && lid && coin->transform->Parent() == lid->transform);   // placed under a stand-in

    // The report: the script is named, everything else converted; the files the scene uses are listed.
    const std::string sum = rep.Summary();
    CHECK(sum.find("Mover.cs") != std::string::npos);
    CHECK(rep.notes.size() == 1);
    CHECK(std::find(rep.assets.begin(), rep.assets.end(), "Assets/Textures/brick.png") != rep.assets.end());
    CHECK(std::find(rep.assets.begin(), rep.assets.end(), "Assets/Audio/hum.wav") != rep.assets.end());

    // The imported scene saves and loads back as an okayscene with every object.
    const std::string text = SceneSerializer::Serialize(scene);
    Scene back("Back");
    CHECK(SceneSerializer::Deserialize(back, text, &err));
    CHECK(back.Find("Big Crate") && back.Find("Coin") && back.Find("Main Camera"));
    if (GameObject* c2 = back.Find("Cube")) CHECK(Near(c2->transform->localPosition, Vec3{1, 2, -3}));
}

static void TestMissing() {
    RUN_SUITE("report: what is missing");
    Scene scene("NoIndex");
    uf::Report rep;
    // No project index: the template and material cannot be found; the objects still come in.
    uf::ImportText(kScene, scene, nullptr, &rep);
    CHECK(scene.Find("Cube") != nullptr);
    CHECK(rep.templates == 0);
    CHECK(rep.Summary().find("template") != std::string::npos);
    CHECK(scene.Find("Coin") != nullptr);   // its parent (the stand-in) is unknown: it stays at the top

    uf::Report r2;
    std::string err;
    CHECK(uf::ImportText("PNG binary bytes", scene, nullptr, &r2, &err).empty() && !err.empty());

    uf::Report r3;
    r3.Note("x");
    r3.Note("x");
    r3.Note("x");
    CHECK(r3.notes.size() == 1 && r3.notes[0] == "x (x3)");
}

static void Write(const fs::path& p, const std::string& text) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << text;
}

static void Meta(const fs::path& asset, const std::string& guid) {
    Write(fs::path(asset.string() + ".meta"), "fileFormatVersion: 2\nguid: " + guid + "\nDefaultImporter:\n");
}

// A top-level object at the origin, turned and sized as Unity makes a new one: the GameObject is `id`, its Transform `id + 1`.
static std::string PlainObject(int id, const std::string& name) {
    const std::string n = std::to_string(id), t = std::to_string(id + 1);
    return "--- !u!1 &" + n + "\nGameObject:\n  m_Name: " + name + "\n  m_IsActive: 1\n--- !u!4 &" + t +
           "\nTransform:\n  m_GameObject: {fileID: " + n + "}\n  m_LocalRotation: {x: 0, y: 0, z: 0, w: 1}\n"
           "  m_LocalPosition: {x: 0, y: 0, z: 0}\n  m_LocalScale: {x: 1, y: 1, z: 1}\n  m_Children: []\n  m_Father: {fileID: 0}\n";
}

static void TestProject() {
    RUN_SUITE("whole project to okayscene files");
    const fs::path tmp = fs::temp_directory_path() / ("okay_unity_files_" + std::to_string(std::rand()));
    const fs::path unity = tmp / "UnityGame", out = tmp / "OkayGame";
    Write(unity / "Assets/Scenes/Level1.unity", kScene);
    Meta(unity / "Assets/Scenes/Level1.unity", "ffff0000ffff0000ffff0000ffff0000");
    Write(unity / "Assets/Materials/Red.mat", kRedMaterial);
    Meta(unity / "Assets/Materials/Red.mat", "bbbb0000bbbb0000bbbb0000bbbb0000");
    Write(unity / "Assets/Prefabs/Crate.prefab", kCratePrefab);
    Meta(unity / "Assets/Prefabs/Crate.prefab", "eeee0000eeee0000eeee0000eeee0000");
    Write(unity / "Assets/Textures/brick.png", "not really a png");
    Meta(unity / "Assets/Textures/brick.png", "aaaa0000aaaa0000aaaa0000aaaa0000");
    Write(unity / "Assets/Scripts/Mover.cs", "// script");
    Meta(unity / "Assets/Scripts/Mover.cs", "cccc0000cccc0000cccc0000cccc0000");

    uf::Report rep;
    std::string err;
    CHECK(uf::ScenesReplacedBy(unity.string(), out.string()).empty());
    CHECK(uf::ImportProject(unity.string(), out.string(), &rep, &err) == 1);
    CHECK((uf::ScenesReplacedBy(unity.string(), out.string()) == std::vector<std::string>{"Assets/Scenes/Level1.okayscene"}));
    CHECK(fs::exists(out / "Assets/Scenes/Level1.okayscene"));
    CHECK(fs::exists(out / "Assets/Textures/brick.png"));
    Scene back("Back");
    CHECK(SceneSerializer::LoadFromFile(back, (out / "Assets/Scenes/Level1.okayscene").string(), &err));
    CHECK(back.Find("Big Crate") != nullptr);
    // Its files open whatever folder the program was started in (the editor starts in its own).
    int textured = 0;
    for (const auto& go : back.Objects())
        if (auto* mr = go->GetComponent<MeshRenderer>(); mr && !mr->texture.empty()) {
            ++textured;
            CHECK(fs::path(mr->texture).is_absolute() && fs::exists(mr->texture));
        }
    CHECK(textured > 0);

    // A single file finds its project upward.
    Scene one("One");
    uf::Report r1;
    CHECK(!uf::ImportFile((unity / "Assets/Prefabs/Crate.prefab").string(), one, &r1).empty());
    CHECK(one.Find("Crate") && one.Find("Lid"));

    // Models. A mesh taken from a model file (an ASCII STL here) comes in through our own reader, turned a half turn
    // about Y (Unity mirrors X when it imports a model, we mirror Z), and a model placed as a template instance (an OBJ)
    // comes in as its objects with the instance's name and position.
    Write(unity / "Assets/Models/tri.stl",
          "solid t\nfacet normal 0 0 1\n outer loop\n  vertex 1 0 0.5\n  vertex 0 1 0.5\n  vertex 0 0 0.5\n endloop\nendfacet\nendsolid t\n");
    Meta(unity / "Assets/Models/tri.stl", "1111000011110000111100001111abcd");
    Write(unity / "Assets/Models/post.obj", "v 0 0 0\nv 1 0 0\nv 0 2 0\nf 1 2 3\n");
    Meta(unity / "Assets/Models/post.obj", "2222000022220000222200002222abcd");
    Write(unity / "Assets/Scenes/Models.unity",
          "%YAML 1.1\n%TAG !u! tag:unity3d.com,2011:\n"
          + PlainObject(1, "Rock") +
          "--- !u!33 &3\nMeshFilter:\n  m_GameObject: {fileID: 1}\n"
          "  m_Mesh: {fileID: 4300000, guid: 1111000011110000111100001111abcd, type: 3}\n"
          "--- !u!1001 &10\nPrefabInstance:\n  m_Modification:\n    m_TransformParent: {fileID: 0}\n    m_Modifications:\n"
          "    - target: {fileID: 400000, guid: 2222000022220000222200002222abcd, type: 3}\n"
          "      propertyPath: m_LocalPosition.x\n      value: 1\n      objectReference: {fileID: 0}\n"
          "    - target: {fileID: 400000, guid: 2222000022220000222200002222abcd, type: 3}\n"
          "      propertyPath: m_LocalPosition.z\n      value: 2\n      objectReference: {fileID: 0}\n"
          "    - target: {fileID: 100000, guid: 2222000022220000222200002222abcd, type: 3}\n"
          "      propertyPath: m_Name\n      value: Tree\n      objectReference: {fileID: 0}\n"
          "    m_RemovedComponents: []\n  m_SourcePrefab: {fileID: 100100000, guid: 2222000022220000222200002222abcd, type: 3}\n");
    Scene models("Models");
    uf::Report rm;
    CHECK(!uf::ImportFile((unity / "Assets/Scenes/Models.unity").string(), models, &rm, &err).empty());
    GameObject* rock = models.Find("Rock");
    bool stlOk = false;
    const Mesh direct = ImportModel((unity / "Assets/Models/tri.stl").string(), &stlOk);
    CHECK(stlOk && rock && rock->GetComponent<MeshRenderer>());
    if (stlOk && rock && rock->GetComponent<MeshRenderer>()) {
        const Mesh& got = rock->GetComponent<MeshRenderer>()->mesh;
        CHECK(got.vertices.size() == direct.vertices.size() && !got.vertices.empty());
        bool mirrored = got.vertices.size() == direct.vertices.size();
        for (std::size_t i = 0; mirrored && i < got.vertices.size(); ++i)
            mirrored = Near(got.vertices[i], Vec3{-direct.vertices[i].x, direct.vertices[i].y, -direct.vertices[i].z});
        CHECK(mirrored);
        CHECK(got.name.empty());   // stored in the scene itself, not as a built-in shape
    }
    GameObject* tree = models.Find("Tree");
    CHECK(tree != nullptr);
    if (tree) {
        CHECK(Near(tree->transform->localPosition, Vec3{1, 0, -2}));
        CHECK(Near(tree->transform->Rotation() * Vec3::Forward, Vec3{0, 0, -1}));   // the half turn
    }
    CHECK(rm.templates == 1);
    CHECK(rm.Summary().find("cannot read") == std::string::npos);

    CHECK(uf::ImportProject((tmp / "nothing").string(), out.string(), nullptr, &err) == 0 && !err.empty());
    std::error_code ec;
    fs::remove_all(tmp, ec);
}

// Settings that used to be dropped without a word in the report: Unity 6's names for the two body drags, how often a
// texture repeats, smoothness, fog and light from the sky.
static void TestSettings() {
    RUN_SUITE("settings kept: Unity 6 drag, texture repeat, smoothness, fog, sky light");
    uf::ProjectIndex idx;
    idx.Add("aaaa0000aaaa0000aaaa0000aaaa0000", "Assets/brick.png");
    idx.Add("bbbb0000bbbb0000bbbb0000bbbb0000", "Assets/Wall.mat");
    idx.AddText("Assets/Wall.mat",
        "%YAML 1.1\n%TAG !u! tag:unity3d.com,2011:\n--- !u!21 &2100000\nMaterial:\n  m_Name: Wall\n  m_SavedProperties:\n"
        "    m_TexEnvs:\n    - _BaseMap:\n        m_Texture: {fileID: 2800000, guid: aaaa0000aaaa0000aaaa0000aaaa0000, type: 3}\n"
        "        m_Scale: {x: 4, y: 2}\n        m_Offset: {x: 0.5, y: 0}\n"
        "    m_Floats:\n    - _Glossiness: 0.1\n    - _Smoothness: 0.75\n    m_Colors:\n    - _BaseColor: {r: 1, g: 1, b: 1, a: 1}\n");
    const std::string scene =
        "%YAML 1.1\n%TAG !u! tag:unity3d.com,2011:\n"
        "--- !u!104 &2\nRenderSettings:\n  m_Fog: 1\n  m_FogColor: {r: 0.2, g: 0.4, b: 0.6, a: 1}\n  m_FogMode: 1\n"
        "  m_FogDensity: 0.03\n  m_LinearFogStart: 5\n  m_LinearFogEnd: 60\n  m_AmbientIntensity: 1\n  m_AmbientMode: 0\n"
        + PlainObject(10, "Wall") +
        "--- !u!33 &12\nMeshFilter:\n  m_GameObject: {fileID: 10}\n  m_Mesh: {fileID: 10202, guid: 0000000000000000e000000000000000, type: 0}\n"
        "--- !u!23 &13\nMeshRenderer:\n  m_GameObject: {fileID: 10}\n  m_Enabled: 1\n  m_Materials:\n"
        "  - {fileID: 2100000, guid: bbbb0000bbbb0000bbbb0000bbbb0000, type: 2}\n"
        "--- !u!54 &14\nRigidbody:\n  m_GameObject: {fileID: 10}\n  m_Mass: 1\n  m_LinearDamping: 0.5\n  m_AngularDamping: 0.2\n  m_UseGravity: 1\n";
    Scene s("Settings");
    uf::Report rep;
    CHECK(!uf::ImportText(scene, s, &idx, &rep).empty());
    GameObject* wall = s.Find("Wall");
    auto* rb = wall ? wall->GetComponent<Rigidbody3D>() : nullptr;
    auto* mr = wall ? wall->GetComponent<MeshRenderer>() : nullptr;
    CHECK(rb && mr);
    if (rb) { CHECK_NEAR(rb->drag, 0.5, 1e-6); CHECK_NEAR(rb->angularDrag, 0.2, 1e-6); }
    if (mr) {
        CHECK_NEAR(mr->tiling.x, 4.0, 1e-6);
        CHECK_NEAR(mr->tiling.y, 2.0, 1e-6);
        CHECK_NEAR(mr->roughness, 0.25, 1e-6);   // _Smoothness wins over the older _Glossiness left in the file
    }
    CHECK(rep.Summary().find("texture offset") != std::string::npos);   // not converted, so it must say so
    CHECK(s.renderSettings.fog && s.renderSettings.fogMode == Scene::RenderSettings::FogLinear);
    CHECK_NEAR(s.renderSettings.fogStart, 5.0, 1e-6);
    CHECK_NEAR(s.renderSettings.fogEnd, 60.0, 1e-6);
    CHECK_NEAR(s.renderSettings.fogColor.g, 0.4, 1e-6);
    CHECK(s.renderSettings.ambientMode == Scene::RenderSettings::AmbientEnvironment);
}

// A part switched off in Unity stays off, and a character controller keeps the capsule it collides with.
static void TestSwitchedOff() {
    RUN_SUITE("switched-off parts, character controller");
    const std::string scene = "%YAML 1.1\n%TAG !u! tag:unity3d.com,2011:\n" + PlainObject(10, "Thing") +
        "--- !u!108 &12\nLight:\n  m_GameObject: {fileID: 10}\n  m_Enabled: 0\n  m_Type: 2\n"
        "--- !u!65 &13\nBoxCollider:\n  m_GameObject: {fileID: 10}\n  m_Enabled: 0\n"
        "--- !u!20 &14\nCamera:\n  m_GameObject: {fileID: 10}\n  m_Enabled: 1\n"
        "--- !u!54 &15\nRigidbody:\n  m_GameObject: {fileID: 10}\n  m_Mass: 1\n"
        "--- !u!143 &16\nCharacterController:\n  m_GameObject: {fileID: 10}\n  m_Enabled: 1\n  m_Height: 1.8\n  m_Radius: 0.3\n"
        "  m_Center: {x: 0, y: 0.9, z: 0.1}\n";
    Scene s("Off");
    uf::Report rep;
    CHECK(!uf::ImportText(scene, s, nullptr, &rep).empty());
    // Through a saved scene file as well, since that is what an import gives.
    Scene back("Back");
    CHECK(SceneSerializer::Deserialize(back, SceneSerializer::Serialize(s)));
    for (Scene* sc : {&s, &back}) {
        GameObject* go = sc->Find("Thing");
        CHECK(go != nullptr);
        if (!go) continue;
        GameObject* lamp = sc->Find("Thing light");   // on a child: the object has other parts
        auto* light = lamp ? lamp->GetComponent<Light>() : nullptr;
        auto* box = go->GetComponent<BoxCollider3D>();
        auto* cam = go->GetComponent<Camera>();
        auto* body = go->GetComponent<Rigidbody3D>();
        auto* cap = go->GetComponent<CapsuleCollider3D>();
        CHECK(light && !light->enabled);
        CHECK(box && !box->enabled);
        CHECK(cam && cam->enabled);
        CHECK(body && body->enabled);
        CHECK(cap && cap->enabled && cap->height == 1.8f && cap->radius == 0.3f && Near(cap->offset, Vec3{0, 0.9f, -0.1f}));
    }
    CHECK(rep.Summary().find("character controllers") != std::string::npos);
}

// A light on an object that also has a shape or children: the object keeps its own rotation and the light still shines the right way.
static void TestLamp() {
    RUN_SUITE("a lamp: light on an object with a shape");
    const std::string scene = "%YAML 1.1\n%TAG !u! tag:unity3d.com,2011:\n" + PlainObject(10, "Lamp") +
        "--- !u!33 &12\nMeshFilter:\n  m_GameObject: {fileID: 10}\n  m_Mesh: {fileID: 10202, guid: 0000000000000000e000000000000000, type: 0}\n"
        "--- !u!108 &13\nLight:\n  m_GameObject: {fileID: 10}\n  m_Enabled: 1\n  m_Type: 0\n  m_SpotAngle: 40\n";
    Scene s("Lamp");
    CHECK(!uf::ImportText(scene, s, nullptr, nullptr).empty());
    GameObject* lamp = s.Find("Lamp");
    CHECK(lamp && Near(lamp->transform->Forward(), Vec3{0, 0, 1}));
    Light* light = nullptr;
    for (const auto& go : s.Objects()) if (auto* l = go->GetComponent<Light>()) light = l;
    CHECK(light && light->spotAngle == 40.0f);
    // Unity's spot shines along its +Z, which is our -Z.
    if (light) CHECK(Near(light->gameObject->transform->Forward(), Vec3{0, 0, -1}));
    if (light) CHECK(light->gameObject->transform->Parent() == lamp->transform);
}

int main() {
    TestYaml();
    TestScene();
    TestMissing();
    TestSettings();
    TestSwitchedOff();
    TestLamp();
    TestProject();
    TEST_MAIN_RESULT();
}
