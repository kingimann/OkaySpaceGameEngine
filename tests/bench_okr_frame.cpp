// OkayRenderer frame benchmark (opt-in, NOT a test). Draws the fixed island scene (tests/island_scene.hpp: about 450
// objects, the size of a map built in the editor) the way the editor's Scene view does (RenderScene with a read-back,
// 4 samples asked, the renderer's default switches) and reports what one steady frame costs:
//
//   counts   the device's draws per frame, and the scene renderer's own split (colour, shadow, depth-and-motion
//            draws; instanced draws and copies)
//   times    CPU ms of RenderScene (wall clock, median), the device's own CPU ms, and with --profile the CPU and GPU
//            ms per pass (bgfx's per-view times; on Mesa llvmpipe the "GPU" is the CPU)
//
// Run:     bench_okr_frame                         Noop device: every call accepted, nothing drawn (counts and the
//                                                  renderer's CPU side; needs no display)
//          bench_okr_frame --backend gl --profile  OpenGL (tests/run_under_xvfb.sh gives Mesa's software GL)
//          bench_okr_frame --trees 600 --frames 60 --size 1072x473
//          bench_okr_frame --moving                the camera moves every frame (no cached shadow views)
//          bench_okr_frame --backend gl --views    --profile, and each view (pass) of the last frame on a line of its own
//          bench_okr_frame --save DIR              the last frame of each variant as DIR/<variant>.png and .rgba (raw
//                                                  RGBA8 rows, for comparing two runs byte by byte; never into the repo)
//          bench_okr_frame --quality 1             the Medium level (0 Low .. 3 Ultra); without it no level is chosen,
//                                                  which is how the editor starts: every feature on, ray tracing included
//          bench_okr_frame --scaling               instead of the island: what each added object and light costs. A
//                                                  ground, a sun and N editor cubes (1, 100, 1000, 5000), then 100 cubes
//                                                  and M point and spot lights as the editor makes them (1, 8, 32, 128;
//                                                  shadows on). --cubes N / --lights M run one such scene.
// Each line is one variant of the scene: plain, with the sea, with fog, with both, and without the trees (what the
// frame costs before the objects).
// Honest limits: no Windows and no graphics card here. Noop measures the CPU work to submit a frame, not Direct3D's
// driver or the GPU; llvmpipe's times are a CPU rasterizer's.
// Written from scratch for this repository; it only calls the engine's own public API.
#include "test_framework.hpp"
#include "island_scene.hpp"
#include "okay/Render/OkayRenderer/OkayRenderer.hpp"
#include "okay/Render/OkayRenderer/SceneRenderer.hpp"
#include "okay/Core/ImageWrite.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <string>
#include <vector>

using namespace okay;
using namespace okay::okr;

namespace {

double Median(std::vector<double> v) {
    if (v.empty()) return 0.0;
    std::sort(v.begin(), v.end());
    return v[v.size() / 2];
}

struct Args {
    Backend backend = Backend::Noop;
    int frames = 30, warmup = 10, w = 1072, h = 473, trees = 300;
    bool profile = false, moving = false, views = false, scaling = false;
    int cubes = -1, lights = 0;   // --cubes / --lights: one scaling scene
    std::string save;   // a folder for the last frame's picture ("" = none)
    int quality = -1;   // -1: no level chosen (the renderer as it ships: every feature on); 0 Low .. 3 Ultra
};

struct Variant { const char* name; bool trees, water, fog; int cubes = -1, lights = 0; };

// The scaling scene (--scaling): a ground, a sun, `cubes` cubes on a grid (each its own Mesh::Cube, as the editor's Add
// Cube makes them), and `lights` point and spot lights above them as the editor's Add Light makes them (range 12 and 16,
// shadows on). Returns the camera position; the camera looks at the middle.
Vec3 BuildGrid(Scene& s, int cubes, int lights, int& meshObjects) {
    const int side = std::max(1, (int)std::ceil(std::sqrt((double)std::max(cubes, 1))));
    const float step = 1.6f, half = 0.5f * step * (float)(side - 1);
    benchutil::AddMesh(s, "Ground", Mesh::Cube(1.0f), Vec3{0.0f, -0.5f, 0.0f}, Color::FromBytes(110, 150, 90),
                       Vec3{2.0f * half + 8.0f, 1.0f, 2.0f * half + 8.0f});
    meshObjects = 1;
    for (int i = 0; i < cubes; ++i) {
        const float x = (float)(i % side) * step - half, z = (float)(i / side) * step - half;
        benchutil::AddMesh(s, "Cube", Mesh::Cube(1.0f), Vec3{x, 0.5f, z}, Color::FromBytes(196, 128, 96));
        ++meshObjects;
    }
    GameObject* sun = s.CreateGameObject("Sun");
    sun->transform->localRotation = Quat::Euler(50.0f, -30.0f, 0.0f);
    sun->AddComponent<Light>();
    const int lside = std::max(1, (int)std::ceil(std::sqrt((double)std::max(lights, 1))));
    const float lstep = std::max(4.0f, 2.0f * half / (float)lside);
    for (int i = 0; i < lights; ++i) {
        GameObject* go = s.CreateGameObject(i % 2 ? "Spot Light" : "Point Light");
        auto* l = go->AddComponent<Light>();
        const float x = ((float)(i % lside) - 0.5f * (float)(lside - 1)) * lstep, z = ((float)(i / lside) - 0.5f * (float)(lside - 1)) * lstep;
        if (i % 2) { l->type = Light::Type::Spot; l->range = 16.0f; l->spotAngle = 50.0f; go->transform->localPosition = {x, 5.0f, z};
                     go->transform->localRotation = Quat::Euler(90.0f, 0.0f, 0.0f); }
        else { l->type = Light::Type::Point; l->range = 12.0f; go->transform->localPosition = {x, 3.0f, z}; }
        l->color = Color::FromBytes((std::uint8_t)(160 + (i * 37) % 96), (std::uint8_t)(160 + (i * 53) % 96), (std::uint8_t)(160 + (i * 71) % 96));
    }
    const float back = std::max(6.0f, half * 1.4f);
    return Vec3{0.0f, back * 0.8f + 2.0f, back + 4.0f};
}

void Run(OkayRenderer& r, const Args& a, const Variant& v) {
    Scene s{v.name};
    islandscene::Island isl;
    if (v.cubes >= 0) isl.eye = BuildGrid(s, v.cubes, v.lights, isl.meshObjects);
    else {
        islandscene::Options o;
        o.trees = v.trees ? a.trees : 0;
        o.water = v.water;
        o.fog = v.fog;
        isl = islandscene::Build(s, o);
    }
    s.Start();
    s.Update(0.0f);
    ApplySceneLight(s);
    Device* dev = r.GetDevice();
    SceneRenderer* sc = r.Scene3D();
    const float clear[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    const Mat4 proj = Mat4::Perspective(60.0f, (float)a.w / (float)a.h, 0.1f, 500.0f);
    std::vector<double> ms, devMs, gpuMs;
    std::map<std::string, std::pair<std::vector<double>, std::vector<double>>> pass;   // name -> cpu, gpu per frame
    SceneRenderer::Stats st{};
    okr::FrameStats fs{};
    for (int f = 0; f < a.warmup + a.frames; ++f) {
        Vec3 eye = isl.eye;
        if (a.moving) eye.x += 0.05f * (float)f;
        const Mat4 vp = proj * Mat4::LookAt(eye, isl.lookAt, Vec3{0, 1, 0});
        const auto t0 = std::chrono::steady_clock::now();
        const std::uint32_t* px = r.RenderScene(s, vp, eye, a.w, a.h, clear, nullptr, 4);
        const auto t1 = std::chrono::steady_clock::now();
        if (!px) { std::printf("  %-14s RenderScene failed\n", v.name); return; }
        if (!a.save.empty() && f == a.warmup + a.frames - 1) {
            const std::string base = a.save + "/" + v.name;
            std::ofstream(base + ".rgba", std::ios::binary).write(reinterpret_cast<const char*>(px), (std::streamsize)a.w * a.h * 4);
            ImageWrite::WritePNG(base + ".png", a.w, a.h, 4, reinterpret_cast<const std::uint8_t*>(px));
        }
        if (f < a.warmup) continue;
        ms.push_back(std::chrono::duration<double, std::milli>(t1 - t0).count());
        st = sc->LastStats();
        fs = dev->LastFrame();
        devMs.push_back(fs.cpuMs);
        if (fs.gpuMs >= 0.0) gpuMs.push_back(fs.gpuMs);
        std::map<std::string, std::pair<double, double>> sum;
        for (const ViewTiming& vt : fs.viewTimes) {
            auto& e = sum[PassOfView(vt.view, dev->GetCaps().maxViews)];
            e.first += vt.cpuMs;
            if (vt.gpuMs > 0.0) e.second += vt.gpuMs;
        }
        for (const auto& kv : sum) { pass[kv.first].first.push_back(kv.second.first); pass[kv.first].second.push_back(kv.second.second); }
    }
    std::printf("  %-14s objects %4d  device draws %5u  (colour %3u, shadow %3u, depth+motion %4u; instanced %3u with %5u copies)  "
                "shadow views drawn %u kept %u  frame %.2f ms  device %.2f ms",
                v.name, isl.meshObjects, fs.draws, st.colorDraws, st.shadowDraws, (st.distanceDraws + st.motionDraws), st.instancedDraws, st.instances,
                st.shadowViewsDrawn, st.shadowViewsCached, Median(ms), Median(devMs));
    if (!gpuMs.empty()) std::printf("  gpu %.2f ms", Median(gpuMs));
    std::printf("%s%s%s%s%s\n", st.volumetricFog ? (st.volumetricFogKept ? "  [froxel fog, cells kept]" : "  [froxel fog]") : "", st.waterItems ? "  [water]" : "", sc->RayTracingReady() ? "  [ray tracing built]" : "",
                st.rtDraws ? "  [traced frame]" : "", st.distanceKept ? "  [distances kept]" : "");
    std::printf("      views: shadow cascades %u, fog-only cascades %u, screen passes %u, post passes %u, traced draws %u (instanced %u), items %u\n",
                st.cascades, st.fogCascades, st.screenPasses, st.postPasses, st.rtDraws, st.rtInstancedDraws, st.items);
    std::printf("BENCH okr_frame %s draws=%u colour=%u shadow=%u pass=%u lights=%u frame_ms=%.3f\n", v.name, fs.draws, st.colorDraws,
                st.shadowDraws, (st.distanceDraws + st.motionDraws), st.lights, Median(ms));
    if (a.views)
        for (const ViewTiming& vt : fs.viewTimes)
            if (vt.cpuMs > 0.05 || vt.gpuMs > 0.05)
                std::printf("      view %3u %-10s cpu %.3f ms  gpu %.3f ms\n", (unsigned)vt.view, PassOfView(vt.view, dev->GetCaps().maxViews), vt.cpuMs, vt.gpuMs);
    if (a.profile)
        for (const auto& kv : pass)
            std::printf("      %-10s cpu %.3f ms  gpu %.3f ms\n", kv.first.c_str(), Median(kv.second.first), Median(kv.second.second));
}

} // namespace

int main(int argc, char** argv) {
    Args a;
    for (int i = 1; i < argc; ++i) {
        const std::string k = argv[i];
        const char* v = i + 1 < argc ? argv[i + 1] : "";
        if (k == "--backend" && ParseBackend(v, a.backend)) ++i;
        else if (k == "--frames") { a.frames = std::max(1, std::atoi(v)); ++i; }
        else if (k == "--warmup") { a.warmup = std::max(0, std::atoi(v)); ++i; }
        else if (k == "--trees") { a.trees = std::max(0, std::atoi(v)); ++i; }
        else if (k == "--size") { if (std::sscanf(v, "%dx%d", &a.w, &a.h) != 2) { a.w = 1072; a.h = 473; } ++i; }
        else if (k == "--quality") { a.quality = std::min(std::max(std::atoi(v), 0), DisplaySettings::kQualityLevels - 1); ++i; }
        else if (k == "--save") { a.save = v; ++i; }
        else if (k == "--profile") a.profile = true;
        else if (k == "--views") a.profile = a.views = true;   // --profile, and every view of the last frame on its own line
        else if (k == "--moving") a.moving = true;
        else if (k == "--scaling") a.scaling = true;
        else if (k == "--cubes") { a.cubes = std::max(0, std::atoi(v)); ++i; }
        else if (k == "--lights") { a.lights = std::max(0, std::atoi(v)); if (a.cubes < 0) a.cubes = 100; ++i; }
        else { std::printf("unknown argument %s\n", argv[i]); return 2; }
    }
    if (!BackendCompiled(a.backend)) { std::printf("SKIP: %s is not in this build\n", BackendName(a.backend)); return 77; }
    if (a.quality >= 0) {   // as a level picked in Lighting > Graphics features
        DisplaySettings::SetQualityForThisRun(a.quality);
        DisplaySettings::ApplyQuality();
    }
    Config cfg;
    cfg.backend = a.backend;
    cfg.readEnvironment = false;
    cfg.allowSoftwareFallback = false;
    auto r = OkayRenderer::Create(cfg);
    std::printf("%s\n", r->GetChoice().Summary().c_str());
    if (r->ActiveBackend() != a.backend || !r->GetDevice() || !r->Scene3D()) { std::printf("SKIP: the backend did not start\n"); return 77; }
    r->SetDrawParticles(true);   // as the editor's views
    if (a.profile) r->GetDevice()->SetProfiling(true);
    std::printf("bench_okr_frame: %s, %dx%d, %d frames after %d, camera %s\n", r->GetDevice()->GetCaps().rendererName.c_str(), a.w, a.h,
                a.frames, a.warmup, a.moving ? "moving" : "still");
    const Variant variants[] = {
        {"no_trees", false, false, false}, {"island", true, false, false}, {"island_sea", true, true, false},
        {"island_fog", true, false, true}, {"island_sea_fog", true, true, true},
    };
    if (a.cubes >= 0) {
        static char name[48];
        std::snprintf(name, sizeof name, "cubes%d_lights%d", a.cubes, a.lights);
        Run(*r, a, Variant{name, false, false, false, a.cubes, a.lights});
    } else if (a.scaling) {
        const Variant scaling[] = {
            {"cubes1", false, false, false, 1, 0},       {"cubes100", false, false, false, 100, 0},
            {"cubes1000", false, false, false, 1000, 0}, {"cubes5000", false, false, false, 5000, 0},
            {"lights1", false, false, false, 100, 1},    {"lights8", false, false, false, 100, 8},
            {"lights32", false, false, false, 100, 32},  {"lights128", false, false, false, 100, 128},
        };
        for (const Variant& v : scaling) Run(*r, a, v);
    } else
        for (const Variant& v : variants) Run(*r, a, v);
    return 0;
}
