// GPU frame benchmark and check (docs/rendering/rhi.md, "Upgrade round"). Renders fixed scenes through the OpenGL
// renderer (GLRenderer) on a hidden window and reports, per scene, what one steady frame costs:
//
//   counts   draw calls, triangles, buffer uploads and their bytes, per-object constants set (glUniform calls),
//            program / material / base-texture switches, read-backs (from Debug/RenderStats.hpp)
//   times    CPU ms of RenderToPixels (wall clock, median) and GPU ms (GLRenderer::HardwareTimer: GL timestamp
//            queries, median), both only REPORTED: they depend on the machine
//   hash     a hash of the last picture (meshhash::Bytes), to show which changes moved pixels
//
// Run:     bench_gpu_frame                       every scene, 30 measured frames after 10 warm-up frames, 320x180
//          bench_gpu_frame --scene cubes400 --frames 100 --size 640x360
//          bench_gpu_frame --baseline            print the counts as baseline lines (paste into the baseline file)
//          bench_gpu_frame --check <file>        fail (exit 1) when a count is above its line in <file>
//          bench_gpu_frame --dump <dir>          also write each scene's last picture as <dir>/<scene>.rgba (raw RGBA8)
// The post scenes (postall, postlite) run the scene post chain (rhi::PostChain since round 4); with postall the bench
// also times the software renderer's own post passes against the same chain on the RHI's Software device
// ("software_post" line: the question whether the software renderer can use the chain).
// The particle scenes (particles10k, particles100k) draw their Particle Systems inside the frame (GLRenderer::
// SetDrawParticles: rhi::ParticlePass, one instanced draw per system) and also report the same frame without particles
// and the CPU cost of the player's own particle steps for the same particles (its half-resolution software depth pass,
// FillOcclusionDepth, then projecting, occlusion-testing and sorting each particle; the 2D painter's one or two
// quads per particle are NOT included, so that number is a lower bound of the player's path), and the CPU side of the
// GPU path alone (gather, sort, one upload, record: particle_pass_cpu_ms).
// Needs a display with OpenGL (tests/run_under_xvfb.sh gives Mesa's software GL, llvmpipe); exits 77 (skipped)
// without one. On llvmpipe the "GPU" is the CPU: GPU ms there are not real graphics-card numbers.
// The gate is the counts, never the times: the same scene must not get more draws, uploads or state changes.
// Written from scratch for this repository; it calls only the engine's own API.
#include "test_framework.hpp"
#include <Okay.hpp>
#include "gl_test_context.hpp"
#include "bench_scene_util.hpp"
#include "okay/Debug/GpuTimer.hpp"
#include "okay/Debug/RenderStats.hpp"
#include "okay/Render/GLRenderer.hpp"
#include "okay/Render/RHI/ParticlePass.hpp"
#include "okay/Render/RHI/PostChain.hpp"
#include "okay/Render/MeshHash.hpp"   // meshhash::Bytes: the picture hash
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

using benchutil::Lcg;   // deterministic: every run builds the same scenes (tests/bench_scene_util.hpp)

struct BenchScene {
    std::string name;
    std::unique_ptr<Scene> scene;
    Vec3 eye{0, 20, 40}, target{0, 0, 0};
    bool shadows = true;
    bool particles = false;   // draw the Particle Systems with GLRenderer::SetDrawParticles
};

MeshRenderer* AddMesh(Scene& s, const char* name, const Mesh& m, Vec3 pos, Color col, Vec3 scale = {1, 1, 1}) {
    return benchutil::AddMesh(s, name, m, pos, col, scale)->GetComponent<MeshRenderer>();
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

// `total` particles in 10 Particle Systems (half with a picture) over a floor and 40 boxes. The systems burst every
// particle at once and are simulated for a moment before the frames, which then measure drawing only.
BenchScene MakeParticles(const char* name, int total) {
    BenchScene b; b.name = name; b.scene = std::make_unique<Scene>(name);
    Scene& s = *b.scene;
    AddSun(s);
    AddMesh(s, "Floor", Mesh::Cube(1.0f), {0, -0.5f, 0}, Color(0.4f, 0.45f, 0.4f), {60, 1, 60});
    Lcg r(31);
    const Mesh cube = Mesh::Cube(1.0f);
    for (int i = 0; i < 40; ++i)
        AddMesh(s, "Box", cube, {r.Range(-20, 20), 1.0f, r.Range(-20, 20)}, Color(0.6f, 0.5f, 0.4f), {2, 2, 2});
    for (int i = 0; i < 10; ++i) {
        GameObject* go = s.CreateGameObject("Smoke");
        go->transform->localPosition = Vec3{r.Range(-15, 15), r.Range(2, 5), r.Range(-15, 15)};
        auto* ps = go->AddComponent<ParticleSystem>();
        ps->maxParticles = total / 10; ps->burstCount = total / 10; ps->emissionRate = 0.0f;
        ps->startLifetime = 1000.0f; ps->fadeOverLife = false;
        ps->shape = ParticleSystem::Shape::Box; ps->boxSize = Vec3{8, 4, 8};
        ps->startVelocity = Vec3{0, 0, 0}; ps->velocityRandom = 1.5f; ps->gravityModifier = 0.0f; ps->windInfluence = 0.0f;
        ps->startSize = 0.35f;
        ps->startColor = Color(0.5f + 0.05f * i, 0.6f, 0.9f - 0.05f * i, 0.7f);
        ps->seed = 1000u + (std::uint64_t)i;
        if (i % 2) ps->texture = "@bench_tex" + std::to_string(i % 4);
    }
    b.particles = true;
    return b;
}
// The scene post chain (rhi::PostChain since round 4): 120 boxes, some bright enough to glow, on a floor; "postall"
// turns on every effect (ambient occlusion, bloom, filmic curve, grading, vignette, depth of field, edge smoothing),
// "postlite" only the ones that need no depth image (bloom, ACES, grading, vignette).
BenchScene MakePost(const char* name, bool all) {
    BenchScene b; b.name = name; b.scene = std::make_unique<Scene>(name);
    Scene& s = *b.scene;
    AddSun(s);
    AddMesh(s, "Floor", Mesh::Cube(1.0f), {0, -0.5f, 0}, Color(0.45f, 0.45f, 0.42f), {50, 1, 50});
    Lcg r(41);
    const Mesh cube = Mesh::Cube(1.0f);
    for (int i = 0; i < 120; ++i) {
        MeshRenderer* mr = AddMesh(s, "Box", cube, {r.Range(-18, 18), r.Range(0.5f, 2.5f), r.Range(-18, 18)},
                                   i % 10 == 0 ? Color(1.0f, 0.95f, 0.7f) : Color(0.3f + 0.05f * (i % 8), 0.5f, 0.6f - 0.04f * (i % 8)),
                                   {1.0f + 0.1f * (float)(i % 5), 1.0f, 1.0f});
        mr->specular = 0.3f;
    }
    auto& rs = s.renderSettings;
    auto& ps = rs.post;
    ps.bloom = true; ps.bloomThreshold = 0.7f; ps.bloomIntensity = 0.8f; ps.bloomSoftness = 0.5f;
    ps.grading = true; ps.temperature = 0.2f; ps.saturation = 1.15f; ps.contrast = 1.1f; ps.lift = Vec3{0.02f, 0.0f, 0.03f};
    rs.vignette = 0.5f;
    ps.exposure = 1.1f;
    if (all) {
        ps.tonemap = Scene::RenderSettings::PostSettings::TonemapFilmic;
        ps.ssao = true; ps.ssaoRadius = 0.8f; ps.ssaoIntensity = 0.9f;
        ps.dof = true; ps.dofFocus = 30.0f; ps.dofRange = 12.0f;
        ps.fxaa = true;
    }
    return b;
}
BenchScene MakePostAll() { return MakePost("postall", true); }
BenchScene MakePostLite() { return MakePost("postlite", false); }

BenchScene MakeParticles10k() { return MakeParticles("particles10k", 10000); }
BenchScene MakeParticles100k() { return MakeParticles("particles100k", 100000); }

double Median(std::vector<double> v);

// The CPU side of the GPU path for the same particles: gather every live particle, sort the alpha batches, upload the
// instances once and record the draws (rhi::ParticlePass on an RHI OpenGL device; the list is not submitted, so the
// driver's work is not in it). Median ms of `reps` runs.
double PassCpuMs(const Scene& s, const Mat4& vp, const Vec3& eye, int reps) {
    auto dev = rhi::CreateOpenGLDevice();
    if (!dev) return 0.0;
    std::vector<double> ms;
    {
        rhi::ParticlePass pass;
        if (!pass.Init(*dev)) return 0.0;
        rhi::TextureDesc td; td.width = 1; td.height = 1; td.renderTarget = true;
        const rhi::TextureHandle t = dev->CreateTexture(td);
        rhi::CommandList cl;
        for (int k = 0; k < reps; ++k) {
            const auto t0 = std::chrono::steady_clock::now();
            pass.Begin(rhi::ParticleView::FromCamera(vp, eye));
            pass.AddScene(s, nullptr);
            cl.Reset();
            rhi::RenderPassDesc rp; rp.color = t; cl.BeginRenderPass(rp);
            pass.Record(cl);
            cl.EndRenderPass();
            ms.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
        }
        dev->Destroy(t);
    }
    return Median(ms);
}

std::vector<std::function<BenchScene()>> AllScenes() {
    return {MakeCubes, MakeStatic, MakeTextured, MakeGlass, MakeParticles10k, MakeParticles100k, MakePostAll, MakePostLite};
}

// The player's own CPU steps for the scene's particles (player/PlayerRun.cpp, 3D particles): a half-resolution software
// depth pass for occlusion (FillOcclusionDepth, at most 427 wide), then per live particle a projection, the occlusion
// test, its screen radius and a record, then a back-to-front sort. Median ms of `reps` runs. The painter's quads that
// follow (one or two per particle) are not timed: this is a lower bound of that path.
double PlayerParticleStepsMs(const Scene& s, const Mat4& vp, const Vec3& eye, int W, int H, int reps) {
    static Raster occ; static std::vector<std::uint32_t> occDown;
    struct Item { float depth, x, y, radius; Color col; };
    std::vector<Item> items;
    std::vector<double> ms;
    for (int k = 0; k < reps; ++k) {
        const auto t0 = std::chrono::steady_clock::now();
        const int hw = std::min(W / 2, 427), hh = std::max(1, hw * H / std::max(1, W));
        FillOcclusionDepth(occ, occDown, s, vp, eye, hw, hh);
        items.clear();
        for (const auto& up : s.Objects()) {
            const ParticleSystem* ps = up->GetComponent<ParticleSystem>();
            if (!ps) continue;
            for (const ParticleSystem::Particle& p : ps->Particles()) {
                if (!p.alive) continue;
                const Vec4 c = vp * Vec4{p.position, 1.0f};
                if (c.w <= 0.05f) continue;
                const float x = W * 0.5f + c.x / c.w * W * 0.5f, y = H * 0.5f - c.y / c.w * H * 0.5f;
                if (ParticleOccluded(x / W, y / H, c.w)) continue;
                items.push_back({c.w, x, y, std::max(1.0f, p.size * 0.5f / c.w * W * 0.5f), p.color});
            }
        }
        std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.depth > b.depth; });
        ms.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    }
    SceneOcclusionDepth().valid = false;
    return Median(ms);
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
    // particle scenes only
    std::size_t particles = 0, particleDraws = 0;
    double cpuMsNoParticles = 0, playerStepsMs = 0, passCpuMs = 0;
};

Result Run(BenchScene& b, GLRenderer& gl, int W, int H, int warmup, int frames, const std::string& dumpDir) {
    Scene& s = *b.scene;
    ShadowsEnabled() = b.shadows;
    s.Start();
    s.Update(0.0f);
    if (b.particles) for (int k = 0; k < 5; ++k) s.Update(0.2f);   // spread the burst out (the frames do not simulate)
    ApplySceneLight(s);
    const Mat4 vp = Mat4::Perspective(60.0f, (float)W / (float)H, 0.1f, 200.0f) * Mat4::LookAt(b.eye, b.target, Vec3{0, 1, 0});
    Result r;
    r.scene = b.name;
    std::vector<double> cpu, gpu;
    const std::uint32_t* px = nullptr;
    if (b.particles) {   // the same frame without particles, and the player's own steps for them
        gl.SetDrawParticles(false);
        std::vector<double> off;
        for (int i = 0; i < warmup + frames; ++i) {
            const auto t0 = std::chrono::steady_clock::now();
            if (!gl.RenderToPixels(s, vp, b.eye, W, H, 1, 0.1f, 0.1f, 0.12f, 1.0f)) break;
            if (i >= warmup) off.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
            GpuFrameTiming t;
            while (ActiveGpuTimer() && ActiveGpuTimer()->Poll(t)) {}
        }
        r.cpuMsNoParticles = Median(off);
        r.playerStepsMs = PlayerParticleStepsMs(s, vp, b.eye, W, H, std::max(3, frames / 3));
        r.passCpuMs = PassCpuMs(s, vp, b.eye, std::max(3, frames / 3));
    }
    gl.SetDrawParticles(b.particles);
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
    r.particles = gl.LastParticleCount();
    r.particleDraws = gl.LastParticleDraws();
    gl.SetDrawParticles(false);
    r.cpuMs = Median(cpu);
    r.gpuTimed = !gpu.empty();
    r.gpuMs = Median(gpu);
    r.hash = px ? meshhash::Bytes(px, (std::size_t)W * H * 4) : 0;   // any change to the bytes changes it
    if (px && !dumpDir.empty()) {
        std::ofstream f(dumpDir + "/" + b.name + ".rgba", std::ios::binary);
        f.write(reinterpret_cast<const char*>(px), (std::streamsize)((std::size_t)W * H * 4));
    }
    return r;
}

// The software renderer's cost question (docs/rendering/rhi.md, round 4): the same effects on a W x H frame, (a) by the
// software renderer's own C++ passes (ApplyBloom, ApplyScenePost, ApplySceneDof, ApplyFXAA; its SSAO needs its G-buffer
// and is left out) and (b) by rhi::PostChain on the RHI's Software device (the CPU programs of the OkayShader passes:
// bloom, the uber pass, depth of field, edge smoothing; and once more with ambient occlusion). Median ms of `reps` runs.
struct SoftPostMs { double renderer = 0, device = 0, deviceAo = 0; };
SoftPostMs SoftwarePostCost(int W, int H, int reps) {
    SoftPostMs r;
    Raster ras; ras.Resize(W, H);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const bool bright = (x / 16 + y / 12) % 7 == 0;
            ras.color[(std::size_t)y * W + x] = Raster::PackRGB(bright ? 1.0f : 0.2f + 0.6f * x / W, bright ? 0.95f : 0.3f + 0.5f * y / H, 0.4f);
            ras.depth[(std::size_t)y * W + x] = 1.0f / (5.0f + 40.0f * (float)x / (float)W);
        }
    const Raster src = ras;
    Scene::RenderSettings rs;
    rs.post.bloom = true; rs.post.grading = true; rs.post.saturation = 1.1f; rs.vignette = 0.4f; rs.post.dof = true; rs.post.fxaa = true;
    const ScenePostPlan plan = PlanScenePost(rs);
    const Mat4 vp = Mat4::Perspective(60.0f, (float)W / (float)H, 0.1f, 200.0f);
    const bool bloomWas = BloomEnabled(), fxaaWas = FXAAEnabled();
    BloomEnabled() = true; FXAAEnabled() = true;
    std::vector<double> ms;
    for (int k = 0; k < reps; ++k) {
        ras = src;
        const auto t0 = std::chrono::steady_clock::now();
        ApplyBloom(ras); ApplyScenePost(ras, plan); ApplySceneDof(ras, rs.post.dofFocus, rs.post.dofRange, vp); ApplyFXAA(ras);
        ms.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    }
    BloomEnabled() = bloomWas; FXAAEnabled() = fxaaWas;
    r.renderer = Median(ms);
    auto dev = rhi::CreateSoftwareDevice();
    std::vector<std::uint8_t> px((std::size_t)W * H * 4), dpx((std::size_t)(W / 2) * (H / 2) * 4, 0);
    for (int y = 0; y < H; ++y)   // RHI rows bottom first
        std::memcpy(&px[(std::size_t)y * W * 4], &src.color[(std::size_t)(H - 1 - y) * W], (std::size_t)W * 4);
    for (std::size_t i = 0; i < dpx.size(); i += 4) { dpx[i] = 30; dpx[i + 3] = 255; }
    rhi::TextureDesc fd; fd.width = W; fd.height = H; fd.renderTarget = true; fd.initialData = px.data();
    rhi::TextureDesc dd; dd.width = W / 2; dd.height = H / 2; dd.initialData = dpx.data();
    rhi::TextureDesc od; od.width = W; od.height = H; od.renderTarget = true;
    rhi::PostFrame pf; pf.w = W; pf.h = H; pf.dw = W / 2; pf.dh = H / 2;
    pf.frame = dev->CreateTexture(fd); pf.depth = dev->CreateTexture(dd); pf.out = dev->CreateTexture(od);
    {
        rhi::PostChain chain;
        if (chain.Init(*dev)) {
            rhi::PostChainSettings s = rhi::PostSettingsFor(rs, false);
            s.ao = false;
            for (int pass = 0; pass < 2; ++pass) {
                ms.clear();
                for (int k = 0; k < reps; ++k) {
                    dev->UpdateTexture(pf.frame, px.data());
                    const auto t0 = std::chrono::steady_clock::now();
                    chain.Apply(pf, s);
                    ms.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
                }
                (pass == 0 ? r.device : r.deviceAo) = Median(ms);
                s.ao = true;
            }
        }
    }
    dev->Destroy(pf.frame); dev->Destroy(pf.depth); dev->Destroy(pf.out);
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
        if (r.particles || r.playerStepsMs > 0)
            std::printf("GPUBENCH %-12s particles=%zu particle_draws=%zu cpu_ms_without_particles=%.3f player_particle_steps_ms=%.3f"
                        " particle_pass_cpu_ms=%.3f\n",
                        r.scene.c_str(), r.particles, r.particleDraws, r.cpuMsNoParticles, r.playerStepsMs, r.passCpuMs);
    }
    if (only.empty() || only == "postall") {   // the software renderer's question (see SoftwarePostCost)
        const SoftPostMs sp = SoftwarePostCost(W, H, std::max(3, frames / 3));
        std::printf("GPUBENCH software_post %dx%d software_renderer_post_ms=%.3f rhi_software_device_chain_ms=%.3f rhi_software_device_chain_with_ao_ms=%.3f\n",
                    W, H, sp.renderer, sp.device, sp.deviceAo);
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
