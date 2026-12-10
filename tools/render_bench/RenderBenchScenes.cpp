// The fixed scenes of okay-render-bench (docs/rendering/benchmarks.md). Generated scenes use a seeded generator so every
// run, on every machine and every renderer, builds exactly the same objects; three come from the shipped examples.
// Written for this repository from the engine's own API.
#include "RenderBench.hpp"

#include "okay/Components/Terrain.hpp"
#include "okay/Core/Random.hpp"
#include "okay/Scene/SceneSerializer.hpp"

#include <cmath>
#include <cstdint>

using namespace okay;

namespace renderbench {

void CameraPath::At(float t, float aspect, Mat4& vp, Vec3& eyeOut) const {
    const float a = (t - 0.5f) * orbitDegrees * 3.14159265f / 180.0f;   // the path is centred on the authored view
    const float dx = eye.x - target.x, dz = eye.z - target.z;
    const float c = std::cos(a), s = std::sin(a);
    eyeOut = Vec3{target.x + dx * c - dz * s, eye.y, target.z + dx * s + dz * c};
    vp = Mat4::Perspective(fovDegrees, aspect, nearClip, farClip) * Mat4::LookAt(eyeOut, target, Vec3{0, 1, 0});
}

namespace {

// The scenes' random numbers: the engine's seeded generator, so the same seed builds the same scene everywhere.
struct Rng {
    okay::Random r;
    explicit Rng(std::uint64_t seed) : r(seed) {}
    float In(float lo, float hi) { return r.Range(lo, hi); }
};

GameObject* Put(Scene& s, const char* name, const Mesh& mesh, Vec3 at, Color colour, Vec3 scale = {1, 1, 1}) {
    GameObject* go = s.CreateGameObject(name);
    go->transform->localPosition = at;
    go->transform->localScale = scale;
    MeshRenderer* mr = go->AddComponent<MeshRenderer>();
    mr->mesh = mesh;
    mr->color = colour;
    return go;
}

Light* PutLight(Scene& s, Light::Type type, Vec3 at, Vec3 lookDir, Color colour, float intensity, float range = 10.0f) {
    GameObject* go = s.CreateGameObject("Light");
    go->transform->localPosition = at;
    go->transform->localRotation = Quat::LookRotation(lookDir.Normalized(), std::fabs(lookDir.y) > 0.95f ? Vec3{0, 0, 1} : Vec3{0, 1, 0});
    Light* l = go->AddComponent<Light>();
    l->type = type;
    l->color = colour;
    l->intensity = intensity;
    l->range = range;
    return l;
}

void Sun(Scene& s) { PutLight(s, Light::Type::Directional, {0, 20, 0}, Vec3{0.35f, -1.0f, 0.25f}, Color(1, 0.97f, 0.9f), 1.0f); }

BenchScene Start(const char* name, const char* what) {
    BenchScene b;
    b.name = name;
    b.what = what;
    b.source = "generated";
    b.scene = std::make_unique<Scene>(name);
    return b;
}

BenchScene Simple() {
    BenchScene b = Start("simple", "a floor, five shapes and a sun: the fixed cost of a frame");
    Scene& s = *b.scene;
    Sun(s);
    Put(s, "Floor", Mesh::Cube(1.0f), {0, -0.5f, 0}, Color(0.55f, 0.55f, 0.5f), {20, 1, 20});
    Put(s, "Cube", Mesh::Cube(1.0f), {-3, 0.5f, 0}, Color(0.8f, 0.3f, 0.25f));
    Put(s, "Ball", Mesh::Sphere(0.6f, 16, 24), {0, 0.6f, 0}, Color(0.25f, 0.6f, 0.85f));
    Put(s, "Cone", Mesh::Cone(0.6f, 1.4f, 24), {3, 0.0f, 0}, Color(0.9f, 0.8f, 0.3f));
    Put(s, "Torus", Mesh::Torus(0.6f, 0.2f, 24, 12), {-1.5f, 0.6f, 2.5f}, Color(0.4f, 0.8f, 0.45f));
    Put(s, "Cylinder", Mesh::Cylinder(0.5f, 1.5f, 20), {1.5f, 0.75f, -2.5f}, Color(0.7f, 0.5f, 0.85f));
    b.camera.eye = {0, 4, 9};
    b.camera.target = {0, 0.5f, 0};
    return b;
}

BenchScene ManyObjects() {
    BenchScene b = Start("many_objects", "2000 separate objects in 16 colours, not static: draw-call and culling cost");
    Scene& s = *b.scene;
    Sun(s);
    Put(s, "Floor", Mesh::Cube(1.0f), {0, -0.5f, 0}, Color(0.4f, 0.45f, 0.4f), {90, 1, 90});
    Rng r(101);
    const Mesh shapes[4] = {Mesh::Cube(1.0f), Mesh::Sphere(0.5f, 8, 12), Mesh::Cylinder(0.45f, 1.0f, 10), Mesh::Cone(0.5f, 1.0f, 10)};
    for (int i = 0; i < 2000; ++i) {
        const int m = i % 16;
        MeshRenderer* mr = Put(s, "Thing", shapes[i % 4], {r.In(-42, 42), r.In(0.5f, 4), r.In(-42, 42)},
                               Color(0.15f + 0.05f * m, 0.9f - 0.045f * m, 0.3f + 0.03f * (m % 5)))->GetComponent<MeshRenderer>();
        mr->specular = 0.1f + 0.05f * (float)(m % 4);
    }
    b.camera.eye = {0, 28, 55};
    b.camera.target = {0, 0, 0};
    b.camera.orbitDegrees = 40.0f;
    return b;
}

BenchScene Shadows() {
    BenchScene b = Start("shadows", "sun cascades plus two spot and two point lights that cast shadows over 60 pillars");
    Scene& s = *b.scene;
    PutLight(s, Light::Type::Directional, {0, 20, 0}, Vec3{0.5f, -0.8f, 0.3f}, Color(1, 0.96f, 0.9f), 0.8f);
    PutLight(s, Light::Type::Spot, {-8, 9, -4}, Vec3{0.3f, -1, 0.2f}, Color(1, 0.6f, 0.4f), 1.6f, 22)->spotAngle = 60.0f;
    PutLight(s, Light::Type::Spot, {8, 9, 4}, Vec3{-0.3f, -1, -0.2f}, Color(0.5f, 0.7f, 1), 1.6f, 22)->spotAngle = 55.0f;
    PutLight(s, Light::Type::Point, {-4, 3, 6}, Vec3{0, -1, 0}, Color(1, 0.9f, 0.6f), 1.4f, 12);
    PutLight(s, Light::Type::Point, {5, 3, -6}, Vec3{0, -1, 0}, Color(0.7f, 1, 0.7f), 1.4f, 12);
    Put(s, "Floor", Mesh::Cube(1.0f), {0, -0.5f, 0}, Color(0.6f, 0.6f, 0.58f), {50, 1, 50});
    Rng r(202);
    for (int i = 0; i < 60; ++i) {
        const float h = r.In(1.0f, 5.0f);
        Put(s, "Pillar", (i % 3) ? Mesh::Cube(1.0f) : Mesh::Cylinder(0.5f, 1.0f, 16), {r.In(-20, 20), h * 0.5f, r.In(-20, 20)},
            Color(0.75f, 0.72f, 0.68f), {r.In(0.6f, 1.6f), h, r.In(0.6f, 1.6f)});
    }
    b.camera.eye = {0, 16, 30};
    b.camera.target = {0, 1, 0};
    return b;
}

BenchScene TerrainScene() {
    BenchScene b = Start("terrain", "a 160 x 160 cell heightmap terrain with mountains, three painted ground layers (grass, sand, "
                                    "stone; round 13) and 120 rocks");
    Scene& s = *b.scene;
    Sun(s);
    GameObject* go = s.CreateGameObject("Terrain");
    Terrain* t = go->AddComponent<Terrain>();
    t->resolution = 160;
    t->size = 200.0f;
    t->Resize(160);
    t->Generate(0, 30.0f, 4.0f, 5, 9u);   // mountains: sharp peaks over valleys
    t->snowLevel = 16.0f;   // (the auto colours; the layers below take their place)
    // Round 13: three painted ground layers with height blending (OkayRenderer blends them per pixel, OKAY_TERRAIN_LAYERS=0
    // the baked ground picture the other renderers draw).
    TerrainLayer grass; grass.texture = "proc:grass"; grass.tiling = 60.0f;
    TerrainLayer sand; sand.texture = "proc:sand"; sand.tiling = 50.0f;
    TerrainLayer stone; stone.texture = "proc:stone"; stone.tiling = 40.0f;
    t->AddLayer(grass); t->AddLayer(sand); t->AddLayer(stone);
    t->layerHeightBlend = 0.5f;
    Rng lr(77);
    for (int i = 0; i < 12; ++i) t->PaintLayerAt(1 + i % 2, lr.In(-90, 90), lr.In(-90, 90), lr.In(10, 30), 1.0f, 0.3f);
    Rng r(303);
    for (int i = 0; i < 120; ++i)
        Put(s, "Rock", Mesh::Sphere(1.0f, 6, 8), {r.In(-90, 90), r.In(2, 10), r.In(-90, 90)}, Color(0.45f, 0.43f, 0.4f),
            {r.In(1, 3), r.In(0.6f, 1.6f), r.In(1, 3)});
    b.camera.eye = {0, 55, 150};
    b.camera.target = {0, 5, 0};
    b.camera.orbitDegrees = 50.0f;
    b.camera.farClip = 800.0f;
    return b;
}

BenchScene Particles() {
    BenchScene b = Start("particles", "20 000 live particles in 10 systems over a floor and 30 boxes");
    Scene& s = *b.scene;
    Sun(s);
    Put(s, "Floor", Mesh::Cube(1.0f), {0, -0.5f, 0}, Color(0.42f, 0.45f, 0.42f), {60, 1, 60});
    Rng r(404);
    for (int i = 0; i < 30; ++i)
        Put(s, "Box", Mesh::Cube(1.0f), {r.In(-20, 20), 1.0f, r.In(-20, 20)}, Color(0.6f, 0.5f, 0.42f), {2, 2, 2});
    for (int i = 0; i < 10; ++i) {
        GameObject* go = s.CreateGameObject("Emitter");
        go->transform->localPosition = Vec3{r.In(-14, 14), r.In(2, 5), r.In(-14, 14)};
        ParticleSystem* ps = go->AddComponent<ParticleSystem>();
        ps->maxParticles = 2000;
        ps->burstCount = 2000;
        ps->emissionRate = 0.0f;
        ps->startLifetime = 1000.0f;   // nobody dies during the run: the count stays 20 000
        ps->fadeOverLife = false;
        ps->shape = ParticleSystem::Shape::Box;
        ps->boxSize = Vec3{7, 4, 7};
        ps->startVelocity = Vec3{0, 0, 0};
        ps->velocityRandom = 1.0f;
        ps->gravityModifier = 0.0f;
        ps->windInfluence = 0.0f;
        ps->startSize = 0.3f;
        ps->startColor = Color(0.95f - 0.06f * i, 0.55f + 0.03f * i, 0.3f + 0.06f * i, 0.75f);
        ps->seed = 7000u + (std::uint64_t)i;
    }
    b.hasParticles = true;
    b.camera.eye = {0, 14, 32};
    b.camera.target = {0, 2, 0};
    return b;
}

BenchScene Post() {
    BenchScene b = Start("post", "every post effect on (AO, bloom, filmic tonemap, grading, vignette, depth of field, "
                                 "edge smoothing) plus height fog over 150 boxes");
    Scene& s = *b.scene;
    Sun(s);
    Put(s, "Floor", Mesh::Cube(1.0f), {0, -0.5f, 0}, Color(0.46f, 0.46f, 0.43f), {60, 1, 60});
    Rng r(505);
    for (int i = 0; i < 150; ++i) {
        const bool glow = i % 9 == 0;
        MeshRenderer* mr = Put(s, "Box", Mesh::Cube(1.0f), {r.In(-22, 22), r.In(0.5f, 2.5f), r.In(-22, 22)},
                               glow ? Color(1.0f, 0.96f, 0.75f) : Color(0.3f + 0.05f * (i % 8), 0.5f, 0.62f - 0.04f * (i % 8)),
                               {r.In(0.8f, 2.0f), r.In(0.8f, 2.0f), r.In(0.8f, 2.0f)})->GetComponent<MeshRenderer>();
        mr->specular = 0.35f;
    }
    auto& rs = s.renderSettings;
    rs.vignette = 0.45f;
    auto& p = rs.post;
    p.exposure = 1.05f;
    p.tonemap = Scene::RenderSettings::PostSettings::TonemapFilmic;
    p.bloom = true; p.bloomThreshold = 0.75f; p.bloomIntensity = 0.7f; p.bloomSoftness = 0.4f;
    p.grading = true; p.temperature = 0.15f; p.saturation = 1.1f; p.contrast = 1.08f;
    p.ssao = true; p.ssaoRadius = 0.8f; p.ssaoIntensity = 0.9f;
    p.dof = true; p.dofFocus = 28.0f; p.dofRange = 14.0f;
    p.fxaa = true;
    b.camera.eye = {0, 10, 30};
    b.camera.target = {0, 1, 0};
    return b;
}

// A shipped example scene, viewed from its own main camera: the path turns about a point 15 units in front of it.
// `view` (when given) replaces that camera: the lake example's camera looks away from the water, at the shore.
BenchScene Loaded(const char* name, const char* what, const std::string& file, const std::string& examplesDir,
                  float orbitDegrees, std::string& error, const CameraPath* view = nullptr) {
    BenchScene b;
    b.name = name;
    b.what = what;
    b.source = "examples/" + file;
    b.scene = std::make_unique<Scene>(name);
    std::string err;
    if (!SceneSerializer::LoadFromFile(*b.scene, examplesDir + "/" + file, &err)) {
        error = "could not load examples/" + file + ": " + err;
        b.scene.reset();
        return b;
    }
    Camera* cam = b.scene->mainCamera;
    if (!cam) {
        const auto cams = b.scene->FindObjectsOfType<Camera>();
        if (!cams.empty()) cam = cams.front();
    }
    if (cam && cam->transform) {
        b.camera.eye = cam->transform->Position();
        // Where it looks, from its own view matrix (view space looks down -Z), so the same convention as the hosts.
        const Vec4 f = cam->ViewMatrix().Inverse() * Vec4{0, 0, -1, 0};
        const Vec3 dir = Vec3{f.x, f.y, f.z}.Normalized();
        b.camera.target = b.camera.eye + dir * 15.0f;
        b.camera.fovDegrees = cam->fieldOfView;
        b.camera.nearClip = cam->nearClip > 0.01f ? cam->nearClip : 0.1f;
        b.camera.farClip = cam->farClip < 1000.0f ? cam->farClip : 1000.0f;
    }
    if (view) b.camera = *view;
    b.camera.orbitDegrees = orbitDegrees;
    return b;
}

}  // namespace

std::vector<std::string> SceneNames() {
    return {"simple", "many_objects", "many_lights", "shadows", "terrain", "water", "particles", "post", "sky_fog"};
}

BenchScene MakeScene(const std::string& name, const std::string& examplesDir, std::string& error) {
    if (name == "simple") return Simple();
    if (name == "many_objects") return ManyObjects();
    if (name == "many_lights") return Loaded("many_lights", "the shipped 65-light, 400-mesh performance example", "perf/many_lights.okayscene", examplesDir, 20.0f, error);
    if (name == "shadows") return Shadows();
    if (name == "terrain") return TerrainScene();
    if (name == "water") {
        CameraPath lake;   // over the shore, looking across the water to the middle of the lake
        lake.eye = {-38, 14, 38};
        lake.target = {0, 1, 0};
        lake.farClip = 600.0f;
        return Loaded("water", "the shipped lake example: terrain, an animated water surface, floating crates", "water/lake.okayscene",
                      examplesDir, 30.0f, error, &lake);
    }
    if (name == "particles") return Particles();
    if (name == "post") return Post();
    if (name == "sky_fog") return Loaded("sky_fog", "the shipped sunset example: procedural sky, height fog and its post look", "lighting/sunset.okayscene", examplesDir, 20.0f, error);
    error = "no scene called '" + name + "'";
    return BenchScene{};
}

}  // namespace renderbench
