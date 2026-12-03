// GPU frame benchmark and check (docs/rendering/rhi.md, "Upgrade round"). Renders fixed scenes through the OpenGL
// renderer (GLRenderer) on a hidden window and reports, per scene, what one steady frame costs:
//
//   counts   draw calls, triangles, buffer uploads and their bytes, per-object constants set (glUniform calls),
//            program / material / base-texture switches, read-backs (from Debug/RenderStats.hpp)
//   times    CPU ms of RenderToPixels (wall clock, median) and GPU ms (GLRenderer::HardwareTimer: GL timestamp
//            queries, median), both only REPORTED: they depend on the machine
//   hash     an FNV-1a hash of the last picture, to show which changes moved pixels
//
// Run:     bench_gpu_frame                       every scene, 30 measured frames after 10 warm-up frames, 320x180
//          bench_gpu_frame --scene cubes400 --frames 100 --size 640x360
//          bench_gpu_frame --baseline            print the counts as baseline lines (paste into the baseline file)
//          bench_gpu_frame --check <file>        fail (exit 1) when a count is above its line in <file>
//          bench_gpu_frame --dump <dir>          also write each scene's last picture as <dir>/<scene>.rgba (raw RGBA8)
// Needs a display with OpenGL (tests/run_under_xvfb.sh gives Mesa's software GL, llvmpipe); exits 77 (skipped)
// without one. On llvmpipe the "GPU" is the CPU: GPU ms there are not real graphics-card numbers.
// The gate is the counts, never the times: the same scene must not get more draws, uploads or state changes.
// Written from scratch for this repository; it calls only the engine's own API.
#include "test_framework.hpp"
#include <Okay.hpp>
#include "gl_test_context.hpp"
#include "okay/Debug/GpuTimer.hpp"
#include "okay/Debug/RenderStats.hpp"
#include "okay/Render/GLRenderer.hpp"
#include "okay/Render/SoftwareRenderer.hpp"
#include "okay/Render/Visibility.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

using namespace okay;

namespace {

struct Lcg {   // deterministic: every run builds the same scenes
    std::uint64_t s;
    explicit Lcg(std::uint64_t seed) : s(seed) {}
    std::uint32_t Next() { s = s * 6364136223846793005ULL + 1442695040888963407ULL; return (std::uint32_t)(s >> 33); }
    float Unit() { return (float)(Next() & 0xFFFFFF) / 16777216.0f; }
    float Range(float a, float b) { return a + (b - a) * Unit(); }
};

struct BenchScene {
    std::string name;
    std::unique_ptr<Scene> scene;
    Vec3 eye{0, 20, 40}, target{0, 0, 0};
    bool shadows = true;
};

MeshRenderer* AddMesh(Scene& s, const char* name, const Mesh& m, Vec3 pos, Color col, Vec3 scale = {1, 1, 1}) {
    GameObject* go = s.CreateGameObject(name);
    go->transform->localPosition = pos;
    go->transform->localScale = scale;
    auto* mr = go->AddComponent<MeshRenderer>();
    mr->mesh = m;
    mr->color = col;
    return mr;
}

void AddSun(Scene& s) {
    GameObject* go = s.CreateGameObject("Sun");
    go->transform->localRotation = Quat::LookRotation(Vec3{0.3f, -1, 0.2f}.Normalized(), Vec3{0, 0, 1});
    go->AddComponent<Light>()->type = Light::Type::Directional;
}

// Small procedural pictures registered in memory ('@' names), so texture switches are measured without files.
void RegisterBenchTextures() {
    for (int t = 0; t < 4; ++t) {
        Image img(16, 16);
        for (int y = 0; y < 16; ++y)
            for (int x = 0; x < 16; ++x) {
                const bool on = ((x / (2 + t)) + (y / (2 + t))) % 2 == 0;
                img.SetPixel(x, y, on ? Color(0.9f, 0.3f + 0.15f * t, 0.2f, 1.0f) : Color(0.2f, 0.2f, 0.6f + 0.1f * t, 1.0f));
            }
        RegisterTexture("@bench_tex" + std::to_string(t), std::move(img));
    }
}

// 400 moving-style (not static) objects in 8 materials, in scene order that interleaves the materials.
BenchScene MakeCubes() {
    BenchScene b; b.name = "cubes400"; b.scene = std::make_unique<Scene>("cubes400");
    Scene& s = *b.scene;
    AddSun(s);
    AddMesh(s, "Ground", Mesh::Cube(1.0f), {0, -0.5f, 0}, Color(0.35f, 0.5f, 0.3f), {60, 1, 60});
    Lcg r(7);
    const Mesh cube = Mesh::Cube(1.0f), ball = Mesh::Sphere(0.5f, 8, 12);
    for (int i = 0; i < 400; ++i) {
        const int m = i % 8;
        MeshRenderer* mr = AddMesh(s, "Box", (m & 1) ? ball : cube, {r.Range(-25, 25), r.Range(0.5f, 3), r.Range(-25, 25)},
                                   Color(0.2f + 0.1f * m, 0.8f - 0.08f * m, 0.5f, 1.0f));
        mr->specular = 0.2f + 0.05f * (m % 3);
    }
    return b;
}

// 600 static boxes in 4 materials: the static batching path (Visibility merges them).
BenchScene MakeStatic() {
    BenchScene b; b.name = "static600"; b.scene = std::make_unique<Scene>("static600");
    Scene& s = *b.scene;
    AddSun(s);
    Lcg r(11);
    const Mesh cube = Mesh::Cube(1.0f);
    for (int i = 0; i < 600; ++i) {
        const int m = i % 4;
        MeshRenderer* mr = AddMesh(s, "Wall", cube, {r.Range(-30, 30), r.Range(0.5f, 6), r.Range(-30, 30)},
                                   Color(0.3f + 0.15f * m, 0.4f, 0.7f - 0.1f * m, 1.0f), {1, r.Range(1, 4), 1});
        mr->gameObject->isStatic = true;
    }
    return b;
}

// 240 objects with four pictures, interleaved: base-texture switches.
BenchScene MakeTextured() {
    BenchScene b; b.name = "textured240"; b.scene = std::make_unique<Scene>("textured240");
    Scene& s = *b.scene;
    AddSun(s);
    Lcg r(23);
    const Mesh cube = Mesh::Cube(1.0f);
    for (int i = 0; i < 240; ++i) {
        MeshRenderer* mr = AddMesh(s, "Crate", cube, {r.Range(-20, 20), r.Range(0.5f, 3), r.Range(-20, 20)}, Color(1, 1, 1, 1));
        mr->texture = "@bench_tex" + std::to_string(i % 4);
    }
    return b;
}

// Transparent panes over an opaque floor, in scene order nearest first (the order blending gets wrong).
BenchScene MakeGlass() {
    BenchScene b; b.name = "glass60"; b.scene = std::make_unique<Scene>("glass60");
    Scene& s = *b.scene;
    AddSun(s);
    AddMesh(s, "Floor", Mesh::Cube(1.0f), {0, -0.5f, 0}, Color(0.5f, 0.5f, 0.5f), {40, 1, 40});
    for (int i = 0; i < 60; ++i) {
        const float z = 10.0f - (float)(i / 6) * 2.0f;          // nearest rows first in the scene
        const float x = -7.5f + (float)(i % 6) * 3.0f;
        AddMesh(s, "Pane", Mesh::Cube(1.0f), {x, 1.5f, z}, Color(0.2f + 0.08f * (i % 6), 0.5f, 0.9f - 0.07f * (i % 6), 0.5f),
                {2.5f, 3.0f, 0.2f});
    }
    b.eye = {0, 6, 22};
    return b;
}

std::vector<std::function<BenchScene()>> AllScenes() { return {MakeCubes, MakeStatic, MakeTextured, MakeGlass}; }

std::uint64_t Fnv(const void* data, std::size_t n) {
    std::uint64_t h = 1469598103934665603ULL;
    const unsigned char* p = (const unsigned char*)data;
    for (std::size_t i = 0; i < n; ++i) { h ^= p[i]; h *= 1099511628211ULL; }
    return h;
}

double Median(std::vector<double> v) {
    if (v.empty()) return 0.0;
    std::sort(v.begin(), v.end());
    return v[v.size() / 2];
}

// The gated counts of one steady frame, by name (the baseline file uses these names).
std::map<std::string, std::uint64_t> Counts(const GpuFrameStats& f) {
    return {{"draws", f.drawCalls}, {"triangles", f.triangles}, {"uploads", f.bufferUploads}, {"uploadBytes", f.uploadBytes},
            {"constants", f.uniformSets}, {"programSwitches", f.shaderSwitches}, {"materialSwitches", f.materialSwitches},
            {"textureSwitches", f.textureSwitches}, {"readbacks", f.readbacks}};
}

struct Result {
    std::string scene;
    std::map<std::string, std::uint64_t> counts;
    double cpuMs = 0, gpuMs = 0;
    bool gpuTimed = false;
    std::uint64_t hash = 0;
};

Result Run(BenchScene& b, GLRenderer& gl, int W, int H, int warmup, int frames, const std::string& dumpDir) {
    Scene& s = *b.scene;
    ShadowsEnabled() = b.shadows;
    s.Start();
    s.Update(0.0f);
    ApplySceneLight(s);
    const Mat4 vp = Mat4::Perspective(60.0f, (float)W / (float)H, 0.1f, 200.0f) * Mat4::LookAt(b.eye, b.target, Vec3{0, 1, 0});
    Result r;
    r.scene = b.name;
    std::vector<double> cpu, gpu;
    const std::uint32_t* px = nullptr;
    for (int i = 0; i < warmup + frames; ++i) {
        const auto t0 = std::chrono::steady_clock::now();
        px = gl.RenderToPixels(s, vp, b.eye, W, H, 1, 0.1f, 0.1f, 0.12f, 1.0f);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        GpuFrameTiming t;
        while (ActiveGpuTimer() && ActiveGpuTimer()->Poll(t)) if (i >= warmup) gpu.push_back(t.totalMs);
        if (!px) { std::printf("  %s: RenderToPixels failed\n", b.name.c_str()); break; }
        if (i >= warmup) cpu.push_back(ms);
    }
    r.counts = Counts(RenderStatsCollector::Global().Last());
    r.cpuMs = Median(cpu);
    r.gpuTimed = !gpu.empty();
    r.gpuMs = Median(gpu);
    r.hash = px ? Fnv(px, (std::size_t)W * H * 4) : 0;
    if (px && !dumpDir.empty()) {
        std::ofstream f(dumpDir + "/" + b.name + ".rgba", std::ios::binary);
        f.write(reinterpret_cast<const char*>(px), (std::streamsize)((std::size_t)W * H * 4));
    }
    return r;
}

// "scene metric value" lines; '#' starts a comment.
std::map<std::string, std::uint64_t> ReadBaseline(const std::string& path, bool& ok) {
    std::map<std::string, std::uint64_t> out;
    std::ifstream f(path);
    ok = (bool)f;
    std::string line;
    while (std::getline(f, line)) {
        if (line.empty() || line[0] == '#') continue;
        std::istringstream ss(line);
        std::string scene, metric; unsigned long long v = 0;
        if (ss >> scene >> metric >> v) out[scene + " " + metric] = v;
    }
    return out;
}

} // namespace

int main(int argc, char** argv) {
    std::string only, checkPath, dumpDir;
    bool printBaseline = false;
    int frames = 30, warmup = 10, W = 320, H = 180;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--scene" && i + 1 < argc) only = argv[++i];
        else if (a == "--frames" && i + 1 < argc) frames = std::max(1, std::atoi(argv[++i]));
        else if (a == "--warmup" && i + 1 < argc) warmup = std::max(1, std::atoi(argv[++i]));
        else if (a == "--size" && i + 1 < argc) { if (std::sscanf(argv[++i], "%dx%d", &W, &H) != 2 || W < 8 || H < 8 || W > 4096 || H > 4096) { W = 320; H = 180; } }
        else if (a == "--check" && i + 1 < argc) checkPath = argv[++i];
        else if (a == "--baseline") printBaseline = true;
        else if (a == "--dump" && i + 1 < argc) dumpDir = argv[++i];
        else { std::printf("usage: bench_gpu_frame [--scene NAME] [--frames N] [--warmup N] [--size WxH] [--baseline] [--check FILE] [--dump DIR]\n"); return 2; }
    }
    std::unique_ptr<platform::Window> win;
    if (const int skip = gltest::OpenContext("bench_gpu_frame", 64, 64, win)) return skip;
    RegisterBenchTextures();
    auto gl = std::make_unique<GLRenderer>();
    GpuTimer* timer = gl->HardwareTimer();
    SetActiveGpuTimer(timer);
    std::printf("bench_gpu_frame: %dx%d, %d warm-up + %d measured frames; GPU timer: %s\n", W, H, warmup, frames,
                timer ? timer->Name() : "none (no timestamp queries on this context)");

    std::vector<Result> results;
    for (auto& make : AllScenes()) {
        BenchScene b = make();
        if (!only.empty() && b.name != only) continue;
        results.push_back(Run(b, *gl, W, H, warmup, frames, dumpDir));
    }
    for (const Result& r : results) {
        std::printf("GPUBENCH %-12s", r.scene.c_str());
        for (const auto& kv : r.counts) std::printf(" %s=%llu", kv.first.c_str(), (unsigned long long)kv.second);
        std::printf(" cpu_ms=%.3f", r.cpuMs);
        if (r.gpuTimed) std::printf(" gpu_ms=%.3f", r.gpuMs); else std::printf(" gpu_ms=n/a");
        std::printf(" hash=%016llx\n", (unsigned long long)r.hash);
    }
    if (printBaseline)
        for (const Result& r : results)
            for (const auto& kv : r.counts) std::printf("%s %s %llu\n", r.scene.c_str(), kv.first.c_str(), (unsigned long long)kv.second);

    int failures = 0;
    if (!checkPath.empty()) {
        bool ok = false;
        const auto base = ReadBaseline(checkPath, ok);
        if (!ok) { std::printf("FAIL: cannot read the baseline %s\n", checkPath.c_str()); ++failures; }
        int compared = 0;
        for (const Result& r : results)
            for (const auto& kv : r.counts) {
                auto it = base.find(r.scene + " " + kv.first);
                if (it == base.end()) continue;
                ++compared;
                if (kv.second > it->second) {
                    std::printf("FAIL: %s %s = %llu, above the baseline %llu\n", r.scene.c_str(), kv.first.c_str(),
                                (unsigned long long)kv.second, (unsigned long long)it->second);
                    ++failures;
                } else if (kv.second < it->second) {
                    std::printf("  better: %s %s = %llu (baseline %llu; lower the baseline)\n", r.scene.c_str(), kv.first.c_str(),
                                (unsigned long long)kv.second, (unsigned long long)it->second);
                }
            }
        if (ok && compared == 0) { std::printf("FAIL: the baseline names none of the scenes that ran\n"); ++failures; }
        std::printf("%s: %d count(s) compared with %s, %d above\n", failures ? "FAIL" : "PASS", compared, checkPath.c_str(), failures);
    }
    SetActiveGpuTimer(nullptr);
    gl->Destroy();
    gl.reset();
    win.reset();
    return failures ? 1 : 0;
}
