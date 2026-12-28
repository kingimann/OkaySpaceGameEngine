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
#include "../engine/src/Scene/UnityFilesInternal.hpp"   // what the importer's source files share (TestShared)

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>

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
// With `father` (a Transform's id) it hangs under that one instead.
static std::string PlainObject(int id, const std::string& name, int father = 0) {
    const std::string n = std::to_string(id), t = std::to_string(id + 1);
    return "--- !u!1 &" + n + "\nGameObject:\n  m_Name: " + name + "\n  m_IsActive: 1\n--- !u!4 &" + t +
           "\nTransform:\n  m_GameObject: {fileID: " + n + "}\n  m_LocalRotation: {x: 0, y: 0, z: 0, w: 1}\n"
           "  m_LocalPosition: {x: 0, y: 0, z: 0}\n  m_LocalScale: {x: 1, y: 1, z: 1}\n  m_Children: []\n  m_Father: {fileID: " +
           std::to_string(father) + "}\n";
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

// A template placed in a scene or in another template (a PrefabInstance document): `id` is the instance, `parent` the
// Transform it hangs under (0 = none) and `changes` what the placing file changed (see Change).
static std::string Placed(int id, const std::string& guid, int parent, const std::string& changes) {
    return "--- !u!1001 &" + std::to_string(id) + "\nPrefabInstance:\n  m_Modification:\n    m_TransformParent: {fileID: " +
           std::to_string(parent) + "}\n    m_Modifications:\n" + changes +
           "    m_RemovedComponents: []\n  m_SourcePrefab: {fileID: 100100000, guid: " + guid + ", type: 3}\n";
}

// One change to a placed template: the property `path` of the template's document `target` gets `value`.
static std::string Change(int target, const std::string& guid, const std::string& path, const std::string& value) {
    return "    - target: {fileID: " + std::to_string(target) + ", guid: " + guid + ", type: 3}\n      propertyPath: " + path +
           "\n      value: " + value + "\n      objectReference: {fileID: 0}\n";
}

// The placing file's stand-in `id` for the Transform `source` inside the placed template `instance` (a stripped document):
// what the placing file hangs its own objects under.
static std::string TransformStandIn(int id, int source, const std::string& guid, int instance) {
    return "--- !u!4 &" + std::to_string(id) + " stripped\nTransform:\n  m_CorrespondingSourceObject: {fileID: " +
           std::to_string(source) + ", guid: " + guid + ", type: 3}\n  m_PrefabInstance: {fileID: " + std::to_string(instance) + "}\n";
}

static const char* kYamlHead = "%YAML 1.1\n%TAG !u! tag:unity3d.com,2011:\n";
static const char* kScriptLine = "C# script components, which use Unity's script API";

// One picture of a material file: the property it is for, the picture's guid, how often it repeats and where it starts.
static std::string Picture(const std::string& property, const std::string& guid, const std::string& repeat, const std::string& start) {
    return "    - " + property + ":\n        m_Texture: {fileID: 2800000, guid: " + guid + ", type: 3}\n        m_Scale: {" + repeat +
           "}\n        m_Offset: {" + start + "}\n";
}

// A material file: its pictures (see Picture) and then its other saved properties, as written.
static std::string MaterialText(const std::string& name, const std::string& picturesThenRest) {
    return std::string(kYamlHead) + "--- !u!21 &2100000\nMaterial:\n  m_Name: " + name + "\n  m_SavedProperties:\n    m_TexEnvs:\n" +
           picturesThenRest;
}

// A script part with no converter leaves the same line in the report whichever way the file names its class (Unity 6
// writes the class in the part itself), and is not counted as converted. So does a part of a class we do not convert.
static void TestScriptParts() {
    RUN_SUITE("script parts: the report line");
    uf::ProjectIndex idx;
    idx.Add("cccc0000cccc0000cccc0000cccc0000", "Assets/Scripts/Thing.cs");
    idx.Add("dddd0000dddd0000dddd0000dddd0000", "Assets/Scripts/Mover.cs");
    const std::string scene = kYamlHead + PlainObject(10, "Scripted") +
        // The class named in the part.
        "--- !u!114 &12\nMonoBehaviour:\n  m_GameObject: {fileID: 10}\n  m_Enabled: 1\n"
        "  m_Script: {fileID: 11500000, guid: cccc0000cccc0000cccc0000cccc0000, type: 3}\n  m_Name: \n"
        "  m_EditorClassIdentifier: Assembly-CSharp::Thing\n  speed: 4\n"
        // Only the script's guid (files from before Unity 6 leave the name empty).
        "--- !u!114 &13\nMonoBehaviour:\n  m_GameObject: {fileID: 10}\n  m_Enabled: 1\n"
        "  m_Script: {fileID: 11500000, guid: dddd0000dddd0000dddd0000dddd0000, type: 3}\n  m_Name: \n"
        "  m_EditorClassIdentifier: \n"
        // A class from a package: named in the part, its script file not in the project.
        "--- !u!114 &14\nMonoBehaviour:\n  m_GameObject: {fileID: 10}\n  m_Enabled: 1\n"
        "  m_Script: {fileID: 11500000, guid: eeee1111eeee1111eeee1111eeee1111, type: 3}\n"
        "  m_EditorClassIdentifier: Unity.RenderPipelines.Core.Runtime::UnityEngine.Rendering.Volume\n"
        "--- !u!114 &15\nMonoBehaviour:\n  m_GameObject: {fileID: 10}\n"
        "  m_Script: {fileID: 11500000, guid: cccc0000cccc0000cccc0000cccc0000, type: 3}\n"
        "  m_EditorClassIdentifier: Assembly-CSharp::Thing\n"
        "--- !u!95 &16\nAnimator:\n  m_GameObject: {fileID: 10}\n  m_Enabled: 1\n";
    Scene s("Scripts");
    uf::Report rep;
    CHECK(uf::ImportText(scene, s, &idx, &rep).size() == 1);
    CHECK(rep.objects == 1 && rep.components == 0);
    const std::vector<std::string> lines = {std::string(kScriptLine) + ": Thing.cs (x2)", std::string(kScriptLine) + ": Mover.cs",
                                            kScriptLine, "Animator components"};
    CHECK(rep.notes == lines);
    GameObject* go = s.Find("Scripted");
    CHECK(go && go->Components().size() == 1);   // its transform only: nothing was made from the parts
}

// A template that is only a lamp, placed three times: as saved, turned by the scene, and with an object of the scene
// hung under it. Lights are made at the very end of the import, when the scene's changes are in place and it is known
// what else each object has: only then can a light be turned to shine as in Unity.
static void TestTemplateLamps() {
    RUN_SUITE("lamps from a template: lights are made last");
    const std::string guid = "9999000099990000999900009999abcd";
    uf::ProjectIndex idx;
    idx.Add(guid, "Assets/Prefabs/Lamp.prefab");
    idx.AddText("Assets/Prefabs/Lamp.prefab", kYamlHead + PlainObject(100, "Lamp") +
        "--- !u!108 &102\nLight:\n  m_GameObject: {fileID: 100}\n  m_Enabled: 1\n  m_Type: 0\n  m_SpotAngle: 50\n");
    const std::string scene = kYamlHead +
        Placed(10, guid, 0, Change(100, guid, "m_Name", "Lamp A")) +
        Placed(20, guid, 0, Change(100, guid, "m_Name", "Lamp B") + Change(101, guid, "m_LocalRotation.y", "0.70710677") +
                                Change(101, guid, "m_LocalRotation.w", "0.70710677") + Change(101, guid, "m_LocalPosition.z", "3")) +
        Placed(30, guid, 0, Change(100, guid, "m_Name", "Lamp C")) + TransformStandIn(31, 101, guid, 30) + PlainObject(40, "Shade", 31);
    Scene s("Lamps");
    uf::Report rep;
    CHECK(uf::ImportText(scene, s, &idx, &rep).size() == 3);
    CHECK(rep.templates == 3 && rep.objects == 4 && rep.components == 3 && rep.notes.empty());
    GameObject* a = s.Find("Lamp A");
    GameObject* b = s.Find("Lamp B");
    GameObject* c = s.Find("Lamp C");
    CHECK(a && b && a->GetComponent<Light>() && b->GetComponent<Light>());
    if (a && b && a->GetComponent<Light>() && b->GetComponent<Light>()) {
        CHECK(b->GetComponent<Light>()->type == Light::Type::Spot && b->GetComponent<Light>()->spotAngle == 50.0f);
        // Each is only a lamp, so the object itself is turned. Unity's spot shines along its +Z, which is our -Z; turned
        // 90 degrees about Y in Unity it shines along +X there, and +X here.
        CHECK(a->transform->ChildCount() == 0 && b->transform->ChildCount() == 0);
        CHECK(Near(a->transform->Forward(), Vec3{0, 0, -1}));
        CHECK(Near(b->transform->Forward(), Vec3{1, 0, 0}));
        CHECK(Near(b->transform->localPosition, Vec3{0, 0, -3}));
    }
    // The third has a child by the end (the scene's Shade), so it keeps its own turn and its light is on a child of its
    // own, named after the name the scene gave the lamp.
    GameObject* shade = s.Find("Shade");
    GameObject* lightC = s.Find("Lamp C light");
    CHECK(c && shade && lightC);
    if (c && shade && lightC) {
        CHECK(!c->GetComponent<Light>() && lightC->GetComponent<Light>());
        CHECK(shade->transform->Parent() == c->transform && lightC->transform->Parent() == c->transform);
        CHECK(Near(c->transform->Forward(), Vec3{0, 0, 1}));
        CHECK(Near(lightC->transform->Forward(), Vec3{0, 0, -1}));
    }
}

// A template placed inside another template: each file's objects are made with their own file ids, and the stand-ins of
// the outer file point into the inner one.
static void TestNestedTemplates() {
    RUN_SUITE("a template inside a template");
    const std::string crate = "eeee0000eeee0000eeee0000eeee0000", shelf = "8888000088880000888800008888abcd";
    uf::ProjectIndex idx = MakeIndex();
    idx.Add(shelf, "Assets/Prefabs/Shelf.prefab");
    // The shelf: its own object, the crate template under it (renamed and raised), and a label under the crate's lid.
    idx.AddText("Assets/Prefabs/Shelf.prefab", kYamlHead + PlainObject(300, "Shelf") +
        Placed(310, crate, 301, Change(100, crate, "m_Name", "Shelf Crate") + Change(101, crate, "m_LocalPosition.y", "1")) +
        TransformStandIn(311, 201, crate, 310) + PlainObject(320, "Label", 311));
    const std::string scene = kYamlHead + PlainObject(10, "Room") +
        Placed(20, shelf, 11, Change(300, shelf, "m_Name", "Shelf 1") + Change(301, shelf, "m_LocalPosition.z", "2"));
    Scene s("Nested");
    uf::Report rep;
    const std::vector<GameObject*> roots = uf::ImportText(scene, s, &idx, &rep);
    CHECK(roots.size() == 1 && roots[0]->name == "Room");
    CHECK(rep.templates == 2);
    CHECK(rep.objects == 5);      // Room, Shelf, Crate, Lid, Label
    CHECK(rep.components == 1);   // the crate's shape
    CHECK(rep.notes.empty());
    GameObject* room = s.Find("Room");
    GameObject* shelf1 = s.Find("Shelf 1");
    GameObject* crate1 = s.Find("Shelf Crate");
    GameObject* lid = s.Find("Lid");
    GameObject* label = s.Find("Label");
    CHECK(room && shelf1 && crate1 && lid && label);
    if (room && shelf1 && crate1 && lid && label) {
        CHECK(shelf1->transform->Parent() == room->transform && Near(shelf1->transform->localPosition, Vec3{0, 0, -2}));
        CHECK(crate1->transform->Parent() == shelf1->transform && Near(crate1->transform->localPosition, Vec3{0, 1, 0}));
        CHECK(lid->transform->Parent() == crate1->transform);
        CHECK(label->transform->Parent() == lid->transform);
        CHECK(crate1->GetComponent<MeshRenderer>() && crate1->GetComponent<MeshRenderer>()->mesh.name == "Cube");
    }
}

// Two scenes of one project that use the same material: the project is converted as one import, so the material file is
// read once, and still both scenes get its look, each scene's report lines are counted, and the paths are full paths.
static void TestTwoScenes() {
    RUN_SUITE("two scenes, one material");
    const fs::path tmp = fs::temp_directory_path() / ("okay_unity_two_" + std::to_string(std::rand()));
    const fs::path unity = tmp / "UnityGame", out = tmp / "OkayGame";
    const std::string wallGuid = "bbbb0000bbbb0000bbbb0000bbbb0000", moverGuid = "cccc0000cccc0000cccc0000cccc0000";
    // The picture starts off the corner, which we do not keep: the report says so.
    Write(unity / "Assets/Materials/Wall.mat",
          MaterialText("Wall", Picture("_BaseMap", "aaaa0000aaaa0000aaaa0000aaaa0000", "x: 4, y: 2", "x: 0.5, y: 0") +
                               Picture("_BumpMap", "aaaa1111aaaa1111aaaa1111aaaa1111", "x: 1, y: 1", "x: 0, y: 0") +
                               "    m_Floats:\n    - _Smoothness: 0.75\n    m_Colors:\n    - _BaseColor: {r: 0.2, g: 0.4, b: 0.6, a: 1}\n"));
    Meta(unity / "Assets/Materials/Wall.mat", wallGuid);
    Write(unity / "Assets/Textures/brick.png", "not really a png");
    Meta(unity / "Assets/Textures/brick.png", "aaaa0000aaaa0000aaaa0000aaaa0000");
    Write(unity / "Assets/Textures/bump.png", "not really a png either");
    Meta(unity / "Assets/Textures/bump.png", "aaaa1111aaaa1111aaaa1111aaaa1111");
    Write(unity / "Assets/Audio/hum.wav", "not really a wav");
    Meta(unity / "Assets/Audio/hum.wav", "dddd0000dddd0000dddd0000dddd0000");
    Write(unity / "Assets/Scripts/Mover.cs", "// script");
    Meta(unity / "Assets/Scripts/Mover.cs", moverGuid);
    // A wall: a cube with the shared material.
    auto wall = [&](int id, const std::string& name) {
        const std::string n = std::to_string(id);
        return PlainObject(id, name) +
               "--- !u!33 &" + std::to_string(id + 2) + "\nMeshFilter:\n  m_GameObject: {fileID: " + n + "}\n"
               "  m_Mesh: {fileID: 10202, guid: 0000000000000000e000000000000000, type: 0}\n"
               "--- !u!23 &" + std::to_string(id + 3) + "\nMeshRenderer:\n  m_GameObject: {fileID: " + n + "}\n  m_Enabled: 1\n"
               "  m_Materials:\n  - {fileID: 2100000, guid: " + wallGuid + ", type: 2}\n";
    };
    auto script = [&](int id, int owner) {
        return "--- !u!114 &" + std::to_string(id) + "\nMonoBehaviour:\n  m_GameObject: {fileID: " + std::to_string(owner) + "}\n"
               "  m_Script: {fileID: 11500000, guid: " + moverGuid + ", type: 3}\n";
    };
    // The first scene uses the material twice, and has a sound and a script; the second uses the material and the script.
    Write(unity / "Assets/Scenes/One.unity", kYamlHead + wall(10, "Wall A") + wall(20, "Wall A2") + PlainObject(30, "Radio") +
        "--- !u!82 &32\nAudioSource:\n  m_GameObject: {fileID: 30}\n"
        "  m_audioClip: {fileID: 8300000, guid: dddd0000dddd0000dddd0000dddd0000, type: 3}\n  m_Volume: 1\n" + script(33, 30));
    Meta(unity / "Assets/Scenes/One.unity", "ffff0000ffff0000ffff0000ffff0001");
    Write(unity / "Assets/Scenes/Two.unity", kYamlHead + wall(10, "Wall B") + script(14, 10));
    Meta(unity / "Assets/Scenes/Two.unity", "ffff0000ffff0000ffff0000ffff0002");

    uf::Report rep;
    std::string err;
    CHECK(uf::ImportProject(unity.string(), out.string(), &rep, &err) == 2);
    CHECK(rep.objects == 4 && rep.templates == 0);
    CHECK(rep.components == 7);   // 3 shapes, 3 renderers, 1 sound; the scripts are not converted
    // What could not be kept is said once for each scene that has it, as when each scene was imported on its own: the
    // offset is one line per scene (not per use, and not once for the whole project), and so is the script.
    const std::vector<std::string> lines = {"a material's texture offset (the texture starts at the corner) (x2)",
                                            std::string(kScriptLine) + ": Mover.cs (x2)"};
    CHECK(rep.notes == lines);
    for (const char* used : {"Assets/Textures/brick.png", "Assets/Textures/bump.png", "Assets/Audio/hum.wav"}) {
        CHECK(std::find(rep.assets.begin(), rep.assets.end(), used) != rep.assets.end());
        CHECK(fs::exists(out / used));
    }
    // The full path of a project file's copy in the new project.
    auto copy = [&](const char* rel) { return (fs::absolute(out) / rel).lexically_normal().generic_string(); };
    int walls = 0;
    for (const char* file : {"Assets/Scenes/One.okayscene", "Assets/Scenes/Two.okayscene"}) {
        Scene back("Back");
        CHECK(SceneSerializer::LoadFromFile(back, (out / file).string(), &err));
        for (const char* name : {"Wall A", "Wall A2", "Wall B"}) {
            GameObject* go = back.Find(name);
            const MeshRenderer* mr = go ? go->GetComponent<MeshRenderer>() : nullptr;
            if (!mr) continue;
            ++walls;
            CHECK_NEAR(mr->color.r, 0.2, 1e-6);
            CHECK_NEAR(mr->color.b, 0.6, 1e-6);
            CHECK_NEAR(mr->tiling.x, 4.0, 1e-6);
            CHECK_NEAR(mr->roughness, 0.25, 1e-6);
            // Full paths of the copies in the new project, whatever folder the program was started in.
            CHECK(mr->texture == copy("Assets/Textures/brick.png") && fs::exists(mr->texture));
            CHECK(mr->normalMap == copy("Assets/Textures/bump.png") && fs::exists(mr->normalMap));
        }
        if (GameObject* radio = back.Find("Radio")) {
            const AudioSource* a = radio->GetComponent<AudioSource>();
            CHECK(a && a->clipPath == copy("Assets/Audio/hum.wav") && fs::exists(a->clipPath));
        }
    }
    CHECK(walls == 3);
    std::error_code ec;
    fs::remove_all(tmp, ec);
}

// What the importer's source files share (engine/src/Scene/UnityFilesInternal.hpp), looked at directly: the parts
// converted today use only some of it, and the files that are added next build on all of it.
static void TestShared() {
    RUN_SUITE("what the importer's files share: script class, parts of one object, paths, project files, jobs");
    namespace ufd = okay::unityfiles::detail;
    const std::string mover = "cccc0000cccc0000cccc0000cccc0000", red = "bbbb0000bbbb0000bbbb0000bbbb0000";
    const std::string tool = "dddd1111dddd1111dddd1111dddd1111", wall = "bbbb1111bbbb1111bbbb1111bbbb1111";
    uf::ProjectIndex idx = MakeIndex();   // Mover.cs, Red.mat, brick.png ...
    idx.Add(tool, "Assets/Plugins/Tools.dll");
    idx.Add(wall, "Assets/Materials/Wall.mat");
    idx.AddText("Assets/Materials/Wall.mat",
                MaterialText("Wall", Picture("_BaseMap", "aaaa0000aaaa0000aaaa0000aaaa0000", "x: 4, y: 2", "x: 0.5, y: 0")));
    uf::Report rep, repNone;
    ufd::Ctx c(&idx, rep);
    ufd::Ctx none(nullptr, repNone);   // an import with no project

    // The class of a script part: named in the part (Unity 6), or else the name of its C# file.
    const std::string script = "m_Script: {fileID: 11500000, guid: " + mover + ", type: 3}\n";
    auto scriptClass = [](const ufd::Ctx& with, const std::string& body) { return ufd::ScriptClass(with, uf::ParseYaml(body)); };
    CHECK(scriptClass(c, script + "m_EditorClassIdentifier: Assembly-CSharp::Game.Things.Thing\n") == "Game.Things.Thing");
    CHECK(scriptClass(c, script + "m_EditorClassIdentifier: Assembly-CSharp::Thing\n") == "Thing");
    CHECK(scriptClass(c, script + "m_EditorClassIdentifier: \n") == "Mover");
    CHECK(scriptClass(c, script) == "Mover");
    CHECK(scriptClass(none, script).empty());   // no project to ask for the file
    CHECK(scriptClass(none, script + "m_EditorClassIdentifier: Assembly-CSharp::Thing\n") == "Thing");
    CHECK(scriptClass(c, "m_Script: {fileID: 11500000, guid: " + tool + ", type: 3}\n").empty());   // a library names no class
    CHECK(scriptClass(c, "m_Script: {fileID: 0}\n").empty());

    // Another part of the same object, in the object's own order.
    std::vector<uf::Document> docs;
    CHECK(uf::ReadDocuments(std::string(kYamlHead) +
        "--- !u!1 &10\nGameObject:\n  m_Component:\n  - component: {fileID: 11}\n  - component: {fileID: 13}\n"
        "  - component: {fileID: 12}\n  - component: {fileID: 14}\n  - component: {fileID: 15}\n  - component: {fileID: 16}\n"
        "  m_Name: Listed\n"
        "--- !u!4 &11\nTransform:\n  m_GameObject: {fileID: 10}\n"
        "--- !u!65 &12\nBoxCollider:\n  m_GameObject: {fileID: 10}\n"
        "--- !u!65 &13\nBoxCollider:\n  m_GameObject: {fileID: 10}\n"
        "--- !u!114 &14\nMonoBehaviour:\n  m_GameObject: {fileID: 10}\n  " + script +
        "--- !u!114 &15\nMonoBehaviour:\n  m_GameObject: {fileID: 10}\n  " + script + "  m_EditorClassIdentifier: Assembly-CSharp::Thing\n"
        "--- !u!54 &16\nRigidbody:\n  m_GameObject: {fileID: 10}\n"
        // An object that does not list its parts (a file written by hand), and a stand-in part, which holds no values.
        "--- !u!1 &20\nGameObject:\n  m_Name: Unlisted\n"
        "--- !u!4 &21\nTransform:\n  m_GameObject: {fileID: 20}\n"
        "--- !u!82 &22 stripped\nAudioSource:\n  m_GameObject: {fileID: 20}\n"
        "--- !u!135 &23\nSphereCollider:\n  m_GameObject: {fileID: 20}\n"
        "--- !u!54 &24\nRigidbody:\n  m_GameObject: {fileID: 20}\n"
        // An older file: each entry's key is the part's class id.
        "--- !u!1 &30\nGameObject:\n  m_Component:\n  - 4: {fileID: 31}\n  - 54: {fileID: 33}\n  - 65: {fileID: 32}\n  m_Name: Older\n"
        "--- !u!4 &31\nTransform:\n  m_GameObject: {fileID: 30}\n"
        "--- !u!65 &32\nBoxCollider:\n  m_GameObject: {fileID: 30}\n"
        "--- !u!54 &33\nRigidbody:\n  m_GameObject: {fileID: 30}\n", docs));
    ufd::FileScope scope;
    scope.docs = &docs;
    for (const uf::Document& d : docs) scope.byId[d.fileId] = &d;
    CHECK(scope.byId.size() == 16);
    if (scope.byId.size() == 16) {
        auto doc = [&](const char* id) -> const uf::Document& { return *scope.byId.at(id); };
        auto found = [](const uf::Document* d) { return d ? d->fileId : std::string("none"); };
        CHECK(found(ufd::Sibling(c, doc("16"), "BoxCollider")) == "none");   // no file is being converted
        c.file = &scope;
        CHECK(found(ufd::Sibling(c, doc("16"), "BoxCollider")) == "13");     // the object's order, not the file's
        CHECK(found(ufd::Sibling(c, doc("13"), "BoxCollider")) == "12");     // never the part itself
        CHECK(found(ufd::Sibling(c, doc("12"), "BoxCollider")) == "13");
        CHECK(found(ufd::Sibling(c, doc("16"), "Transform")) == "11");
        CHECK(found(ufd::Sibling(c, doc("16"), "Rigidbody")) == "none");
        CHECK(found(ufd::Sibling(c, doc("16"), "SphereCollider")) == "none");   // that one is on another object
        CHECK(found(ufd::SiblingScript(c, doc("16"), "Mover")) == "14");
        CHECK(found(ufd::SiblingScript(c, doc("16"), "Thing")) == "15");
        CHECK(found(ufd::SiblingScript(c, doc("14"), "Mover")) == "none");
        CHECK(found(ufd::SiblingScript(c, doc("16"), "Nobody")) == "none");
        CHECK(found(ufd::Sibling(c, doc("24"), "SphereCollider")) == "23");
        CHECK(found(ufd::Sibling(c, doc("24"), "AudioSource")) == "none");   // a stand-in is not a part to read
        CHECK(found(ufd::Sibling(c, doc("24"), "BoxCollider")) == "none");
        CHECK(found(ufd::Sibling(c, doc("33"), "BoxCollider")) == "32");
        CHECK(found(ufd::Sibling(c, doc("32"), "Rigidbody")) == "33");
        c.file = nullptr;
    }

    // The other files of the project: read and split once, and "none" is kept as well.
    const std::vector<uf::Document>* mat = ufd::Docs(c, red);
    CHECK(mat && mat->size() == 1 && (*mat)[0].className == "Material");
    CHECK(ufd::Docs(c, red) == mat);
    const uf::Document* m = ufd::FindDoc(c, red, "2100000");
    CHECK(m && m->body["m_Name"].Str() == "Red");
    CHECK(!ufd::FindDoc(c, red, "5") && !ufd::FindDoc(c, "0123456789abcdef0123456789abcdef", "2100000"));
    CHECK(!ufd::Docs(c, mover) && !ufd::Docs(c, "") && !ufd::Docs(none, red));   // Mover.cs is not a Unity text file
    CHECK(c.files.count(red) == 1 && c.files.count(mover) == 1);

    // A path to store: as it is when the import writes nowhere, the full path of the copy when it has a folder.
    const fs::path tmp = fs::temp_directory_path() / ("okay_unity_shared_" + std::to_string(std::rand()));
    CHECK(ufd::OutPath(c, "Assets/Textures/brick.png") == "Assets/Textures/brick.png");
    c.outDir = (tmp / "Out").string();
    CHECK(ufd::OutPath(c, "Assets/Textures/brick.png") ==
          (fs::absolute(tmp) / "Out/Assets/Textures/brick.png").lexically_normal().generic_string());
    CHECK(ufd::OutPath(c, "").empty());
    const std::string full = (fs::absolute(tmp) / "elsewhere.png").generic_string();
    CHECK(ufd::OutPath(c, full) == full);

    // A file the import makes itself: under the folder with its own folders, and nowhere else.
    const std::string bytes("a\0b", 3);
    CHECK(ufd::WriteUnder(c.outDir, "Made/Pictures/a.bin", bytes));
    std::ifstream in(tmp / "Out/Made/Pictures/a.bin", std::ios::binary);
    CHECK(std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()) == bytes);
    CHECK(!ufd::WriteUnder(c.outDir, "../outside.bin", "x") && !fs::exists(tmp / "outside.bin"));
    CHECK(!ufd::WriteUnder(c.outDir, "Made/../../outside.bin", "x") && !fs::exists(tmp / "outside.bin"));
    CHECK(!ufd::WriteUnder(c.outDir, (fs::absolute(tmp) / "full.bin").string(), "x") && !fs::exists(tmp / "full.bin"));
    CHECK(!ufd::WriteUnder(c.outDir, "", "x"));
    c.outDir.clear();
    std::error_code ec;
    fs::remove_all(tmp, ec);

    // One import for two scenes, as ImportProject does it: the material file is read once and each scene's report
    // still gets its line. A job for the end of a scene runs when the scene's objects are made, in the order the jobs
    // were added (the lamp's light is such a job), and a job may add another.
    const std::string scene = kYamlHead + PlainObject(10, "Wall") +
        "--- !u!33 &12\nMeshFilter:\n  m_GameObject: {fileID: 10}\n  m_Mesh: {fileID: 10202, guid: 0000000000000000e000000000000000, type: 0}\n"
        "--- !u!23 &13\nMeshRenderer:\n  m_GameObject: {fileID: 10}\n  m_Materials:\n  - {fileID: 2100000, guid: " + wall + ", type: 2}\n" +
        PlainObject(20, "Lamp") + "--- !u!108 &22\nLight:\n  m_GameObject: {fileID: 20}\n  m_Type: 2\n";
    Scene one("One"), two("Two");
    int ran = 0;
    bool lightAtFirst = true, lightAtSecond = false, fileAtEnd = true, sceneAtEnd = false, fileJobRan = false;
    auto lampHasLight = [&] {
        GameObject* lamp = one.Find("Lamp");
        return lamp && lamp->GetComponent<Light>();
    };
    c.atEnd.push_back([&] {   // added before the scene's own jobs: the lamp has no light yet
        ++ran;
        lightAtFirst = lampHasLight();
        fileAtEnd = c.file != nullptr;
        sceneAtEnd = c.scene == &one;
        c.atEnd.push_back([&] {
            ++ran;
            lightAtSecond = lampHasLight();
        });
    });
    c.afterFile.push_back([&] { fileJobRan = true; });   // not added while a file was converted: no file runs or drops it
    std::string err;
    CHECK(ufd::ImportInto(c, one, scene, &err).size() == 2 && err.empty());
    CHECK(ran == 2 && !lightAtFirst && lightAtSecond && !fileAtEnd && sceneAtEnd);
    CHECK(c.atEnd.empty() && c.file == nullptr && c.scene == nullptr && c.sceneNumber == 1);
    CHECK(!fileJobRan && c.afterFile.size() == 1);
    c.afterFile.clear();
    CHECK(c.materials.size() == 1 && rep.notes.size() == 1);
    CHECK(ufd::ImportInto(c, two, scene, &err).size() == 2);
    CHECK(c.sceneNumber == 2 && c.materials.size() == 1 && c.atEnd.empty());
    const std::vector<std::string> lines = {"a material's texture offset (the texture starts at the corner) (x2)"};
    CHECK(rep.notes == lines);
    CHECK(rep.objects == 4 && rep.components == 6);
    CHECK((rep.assets == std::vector<std::string>{"Assets/Textures/brick.png"}));   // listed once for the whole import
    for (Scene* s : {&one, &two}) {
        GameObject* w = s->Find("Wall");
        GameObject* lamp = s->Find("Lamp");
        CHECK(w && w->GetComponent<MeshRenderer>() && w->GetComponent<MeshRenderer>()->tiling.x == 4.0f);
        CHECK(w && w->GetComponent<MeshRenderer>() && w->GetComponent<MeshRenderer>()->texture == "Assets/Textures/brick.png");
        CHECK(lamp && lamp->GetComponent<Light>() && lamp->GetComponent<Light>()->type == Light::Type::Point);
    }
}

// The second reader, for big files (meshes, pictures, clips): documents and lines as views into the text, numbers and
// hex digits read straight from it, and an area's own state for the length of an import.
static void TestBigFiles() {
    RUN_SUITE("big files: documents and lines without a value tree, hex, an area's own state");
    using namespace okay::unityfiles::detail;
    const std::string text =
        "%YAML 1.1\n"
        "%TAG !u! tag:unity3d.com,2011:\n"
        "--- !u!43 &4300000\n"
        "Mesh:\n"
        "  m_Name: Quad one\n"
        "  serializedVersion: 12\n"
        "  m_SubMeshes:\n"
        "  - serializedVersion: 2\r\n"
        "    firstByte: 0\n"
        "    indexCount: 6\n"
        "  - serializedVersion: 2\n"
        "    firstByte: 12\n"
        "\n"
        "  m_LocalAABB:\n"
        "    m_Center: {x: 0.5, y: -2, z: 1e-3}\n"
        "  m_Shapes:\n"
        "    vertices:\n"
        "    - {x: 1, y: 2, z: 3}\n"
        "    - 12\n"
        "    -\n"
        "  m_IndexBuffer: 000001000200y\n"
        "  image data: 4\n"
        "  _typelessdata: 0A0b0C0d\n"
        "  m_Note: \"a: b\"\n"
        "--- !u!21 &-8421505046046046046 stripped\n"
        "Material:\n"
        "  m_Name: Two\n"
        "--- !u!1 &7\n"
        "--- !u!4 &8\n"
        "Transform:\n"
        "  m_Father: {fileID: 0}";   // no line break at the end of the file

    const std::vector<RawDocument> docs = SplitRaw(text);
    CHECK(docs.size() == 4);
    if (docs.size() == 4) {
        CHECK(docs[0].classId == 43 && docs[0].fileId == "4300000" && !docs[0].stripped && docs[0].className == "Mesh");
        CHECK(docs[1].classId == 21 && docs[1].fileId == "-8421505046046046046" && docs[1].stripped);
        CHECK(docs[1].className == "Material");
        CHECK(text.substr(docs[1].begin, docs[1].end - docs[1].begin) == "  m_Name: Two\n");
        // A document with no lines at all: no class, nothing to walk.
        CHECK(docs[2].classId == 1 && docs[2].fileId == "7" && docs[2].className.empty() && docs[2].begin == docs[2].end);
        CHECK(docs[3].className == "Transform" && docs[3].end == text.size());

        // The lines of the mesh: keys, values, indents, list items; the blank line is skipped, \r\n is taken.
        struct Want { int indent; bool item; const char* key; const char* value; };
        const Want want[] = {
            {2, false, "m_Name", "Quad one"},
            {2, false, "serializedVersion", "12"},
            {2, false, "m_SubMeshes", ""},
            {4, true, "serializedVersion", "2"},
            {4, false, "firstByte", "0"},
            {4, false, "indexCount", "6"},
            {4, true, "serializedVersion", "2"},
            {4, false, "firstByte", "12"},
            {2, false, "m_LocalAABB", ""},
            {4, false, "m_Center", "{x: 0.5, y: -2, z: 1e-3}"},
            {2, false, "m_Shapes", ""},
            {4, false, "vertices", ""},
            {6, true, "", "{x: 1, y: 2, z: 3}"},
            {6, true, "", "12"},
            {5, true, "", ""},
            {2, false, "m_IndexBuffer", "000001000200y"},
            {2, false, "image data", "4"},
            {2, false, "_typelessdata", "0A0b0C0d"},
            {2, false, "m_Note", "\"a: b\""},
        };
        RawLines lines(text, docs[0]);
        RawLine line;
        std::size_t n = 0;
        bool same = true;
        std::size_t afterSubMeshes = 0;
        while (lines.Next(line)) {
            if (n < std::size(want)) {
                const Want& w = want[n];
                if (line.indent != w.indent || line.item != w.item || line.key != w.key || line.value != w.value) {
                    same = false;
                    std::printf("  line %zu: indent %d item %d key '%.*s' value '%.*s'\n", n, line.indent, (int)line.item,
                                (int)line.key.size(), line.key.data(), (int)line.value.size(), line.value.data());
                }
            }
            if (line.key == "m_SubMeshes") afterSubMeshes = lines.Position();
            ++n;
        }
        CHECK(n == std::size(want));
        CHECK(same);
        // A reader can come back to a place it passed: the lines from there to the end of the document.
        RawLines again(text, afterSubMeshes, docs[0].end);
        CHECK(again.Next(line) && line.item && line.key == "serializedVersion" && line.indent == 4);
        // The last document ends with the text, with no line break.
        RawLines last(text, docs[3]);
        CHECK(last.Next(line) && line.key == "m_Father" && line.value == "{fileID: 0}");
        CHECK(!last.Next(line));
    }
    CHECK(SplitRaw("no documents here\n").empty());
    CHECK(SplitRaw("").empty());

    // Numbers: the whole text or nothing.
    double d = 7.0;
    CHECK(RawNumber("0.5", d) && d == 0.5);
    CHECK(RawNumber("-2", d) && d == -2.0);
    CHECK(RawNumber("1e-3", d) && std::fabs(d - 0.001) < 1e-12);
    d = 7.0;
    CHECK(!RawNumber("", d) && !RawNumber("1.5x", d) && !RawNumber("abc", d) && d == 7.0);
    CHECK(RawInt("4300000") == 4300000);
    CHECK(RawInt("-8421505046046046046") == -8421505046046046046LL);   // a file id needs all 64 bits
    CHECK(RawInt("12y", 5) == 5 && RawInt("", 5) == 5 && RawInt(" 3", 5) == 5 && RawInt("1.5", 5) == 5);

    // One entry of a one-line mapping.
    CHECK(RawField("{x: 0.5, y: -2, z: 1e-3}", "y") == "-2");
    CHECK(RawField("{x: 0.5, y: -2, z: 1e-3}", "z") == "1e-3");
    CHECK(RawField("{x: 0.5, y: -2, z: 1e-3}", "x") == "0.5");
    CHECK(RawField("{x: 0.5, y: -2}", "w").empty());
    CHECK(RawField("{xy: 1, y: 2}", "y") == "2");               // a longer name that starts the same is not it
    CHECK(RawField("{a: {x: 1, y: 2}, y: 9}", "y") == "9");     // an entry of a nested mapping is not it
    CHECK(RawField("{a: {x: 1, y: 2}, y: 9}", "a") == "{x: 1, y: 2}");
    CHECK(RawField("{fileID: 0}", "fileID") == "0");
    CHECK(RawField("x: 1", "x").empty() && RawField("{}", "x").empty() && RawField("", "x").empty());

    // Hex digits to bytes: both letter cases, a stray last letter, an odd digit, and no more than there is room for.
    std::uint8_t bytes[8] = {0};
    CHECK(RawHex("0A0b0C0d", bytes, 8) == 4 && bytes[0] == 0x0A && bytes[1] == 0x0B && bytes[2] == 0x0C && bytes[3] == 0x0D);
    CHECK(RawHex("000001000200y", bytes, 8) == 6 && bytes[2] == 1 && bytes[4] == 2);
    CHECK(RawHex("ffF", bytes, 8) == 1 && bytes[0] == 0xFF);
    CHECK(RawHex("0102030405", bytes, 2) == 2 && bytes[0] == 1 && bytes[1] == 2);
    CHECK(RawHex("", bytes, 8) == 0 && RawHex("zz", bytes, 8) == 0);

    // An area's own state: made on first use, the same one after that, and gone with the import.
    struct Counted {
        int uses = 0;
        std::shared_ptr<int> alive = std::make_shared<int>(1);
    };
    std::weak_ptr<int> watch;
    {
        uf::Report report;
        Ctx c(nullptr, report);
        CHECK(!c.meshState);
        Counted& first = State<Counted>(c.meshState);
        ++first.uses;
        watch = first.alive;
        CHECK(&State<Counted>(c.meshState) == &first && State<Counted>(c.meshState).uses == 1);
        CHECK(!c.textureState);   // one area's state is not another's
        CHECK(!watch.expired());
    }
    CHECK(watch.expired());
}

int main() {
    TestYaml();
    TestBigFiles();
    TestScene();
    TestMissing();
    TestSettings();
    TestSwitchedOff();
    TestLamp();
    TestProject();
    TestScriptParts();
    TestTemplateLamps();
    TestNestedTemplates();
    TestTwoScenes();
    TestShared();
    TEST_MAIN_RESULT();
}
