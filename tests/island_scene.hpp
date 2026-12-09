#pragma once
// A fixed "low-poly island" scene, the size and shape of the map an owner builds in the editor: ground tiles, roads, a
// river, a few hundred small trees of a few kinds, rocks, some houses, one large water plane and a sun that casts
// shadows. Every run builds the same scene (benchutil::Lcg). Shared by bench_okr_frame (what a frame of it costs in
// OkayRenderer) and test_okay_renderer (how many draws a frame of it may take).
// Written from scratch for this repository; it only calls the engine's own public API.
#include <Okay.hpp>
#include "bench_scene_util.hpp"
#include "okay/Components/Water.hpp"

namespace islandscene {

struct Options {
    int trees = 300;        ///< small trees of three kinds, each kind one mesh; three leaf colours
    bool water = true;      ///< the sea: one Water component, 300 units across
    bool fog = false;       ///< the scene's distance fog (exponential)
};

struct Island {
    okay::Vec3 eye{0.0f, 14.0f, 34.0f};
    okay::Vec3 lookAt{0.0f, 0.0f, 0.0f};
    int meshObjects = 0;    ///< objects with a MeshRenderer (the sea not counted)
};

/// Fills `s` (not started: the caller runs Start / Update and ApplySceneLight) and returns where to look from.
inline Island Build(okay::Scene& s, const Options& o = Options{}) {
    using namespace okay;
    Island out;
    benchutil::Lcg rng(20261209u);
    auto add = [&](const char* name, const Mesh& m, Vec3 pos, Color col, Vec3 scale = {1, 1, 1}) {
        ++out.meshObjects;
        return benchutil::AddMesh(s, name, m, pos, col, scale);
    };
    const Mesh cube = Mesh::Cube(1.0f);
    // Ground: 8 x 8 tiles of 8 units, two greens.
    for (int z = 0; z < 8; ++z)
        for (int x = 0; x < 8; ++x)
            add("Ground", cube, Vec3{(float)x * 8.0f - 28.0f, -0.5f, (float)z * 8.0f - 28.0f},
                ((x + z) & 1) ? Color::FromBytes(96, 150, 70) : Color::FromBytes(104, 160, 76), Vec3{8.0f, 1.0f, 8.0f});
    // A road across (30 pieces) and a river along (20 pieces), just above the ground.
    for (int i = 0; i < 30; ++i)
        add("Road", cube, Vec3{(float)i * 2.0f - 29.0f, 0.02f, 4.0f}, Color::FromBytes(90, 90, 96), Vec3{2.0f, 0.06f, 3.0f});
    for (int i = 0; i < 20; ++i)
        add("River", cube, Vec3{-10.0f, 0.03f, (float)i * 3.0f - 28.5f}, Color::FromBytes(60, 120, 190), Vec3{4.0f, 0.06f, 3.0f});
    // Trees: three kinds, three leaf colours, scattered.
    const Mesh kinds[3] = {Mesh::Tree(0), Mesh::Pine(0), Mesh::Bush(0)};
    const Color leaf[3] = {Color::FromBytes(60, 140, 60), Color::FromBytes(40, 110, 70), Color::FromBytes(90, 160, 50)};
    for (int i = 0; i < o.trees; ++i) {
        const float x = rng.Range(-30.0f, 30.0f), z = rng.Range(-30.0f, 30.0f);
        GameObject* go = add("Tree", kinds[i % 3], Vec3{x, 0.0f, z}, leaf[(i / 3) % 3]);
        go->transform->localRotation = Quat::Euler(0.0f, rng.Range(0.0f, 360.0f), 0.0f);
    }
    // Rocks (24) and houses (8).
    const Mesh rock = Mesh::Rock(0), house = Mesh::House();
    for (int i = 0; i < 24; ++i)
        add("Rock", rock, Vec3{rng.Range(-30.0f, 30.0f), 0.0f, rng.Range(-30.0f, 30.0f)}, Color::FromBytes(130, 130, 135));
    for (int i = 0; i < 8; ++i)
        add("House", house, Vec3{(float)i * 6.0f - 21.0f, 0.0f, 9.0f}, Color::FromBytes(200, 170, 130));
    if (o.water) {
        GameObject* sea = s.CreateGameObject("Sea");
        sea->transform->localPosition = Vec3{0.0f, -0.3f, 0.0f};
        auto* w = sea->AddComponent<Water>();
        w->size = 300.0f;
    }
    if (o.fog) {
        s.renderSettings.fog = true;
        s.renderSettings.fogMode = Scene::RenderSettings::FogExponential;
        s.renderSettings.fogDensity = 0.02f;
    }
    GameObject* sun = s.CreateGameObject("Sun");
    sun->transform->localRotation = Quat::Euler(50.0f, -30.0f, 0.0f);
    sun->AddComponent<Light>();
    return out;
}

} // namespace islandscene
