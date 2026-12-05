// okay-render-bench: draw the same scenes with the same camera path on a chosen renderer and record what it cost and
// what it drew. docs/rendering/benchmarks.md is the guide; tools/render_bench/compare_runs.py compares two runs.
//
//   okay-render-bench --list                                   the renderers in this build and the scenes
//   okay-render-bench --renderer software --out runs/sw        every scene, 60 frames after 5 warm-up frames, 640x360
//   okay-render-bench --renderer gl --scenes simple,post --frames 120 --size 1280x720 --out runs/gl
//   okay-render-bench --renderer okayrenderer --present window   measured frames shown in a window, no read-back
//
// Per scene it writes, into results.json: FPS; CPU frame time (wall clock of the renderer's frame call, and the process
// CPU time it used on all threads); GPU frame time from timestamp queries where the backend has them ("not available"
// with the reason otherwise); the first frame (shader builds and first uploads land there); shader builds and their
// time; process memory and the renderer's own GPU memory estimate; draw calls and state changes where the backend
// counts them; and a picture of the last frame (images/<scene>.png) with its hash, for the correctness check.
//
// Before every frame the scene steps by a fixed 1/60 s (water, particles and physics move the same way on every
// renderer) and its lights are gathered; neither is timed. Only the renderer's own frame call is.
// Written for this repository from the engine's own API.
#include "RenderBench.hpp"

#include "okay/Debug/GpuTimer.hpp"
#include "okay/Debug/RenderStats.hpp"
#include "okay/Core/Json.hpp"
#include "okay/Core/StringUtil.hpp"
#include "okay/Render/MeshHash.hpp"
#include "okay/Render/SoftwareRenderer.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <map>
#include <fstream>
#include <sstream>
#include <thread>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <psapi.h>
#else
#include <sys/resource.h>
#endif

using namespace okay;
namespace fs = std::filesystem;

namespace renderbench {

int& Samples() { static int n = 1; return n; }
bool& PresentToWindow() { static bool on = false; return on; }

std::int64_t ProcessResidentBytes() {
#if defined(_WIN32)
    PROCESS_MEMORY_COUNTERS pmc{};
    if (K32GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof pmc)) return (std::int64_t)pmc.WorkingSetSize;
    return -1;
#elif defined(__linux__)
    std::ifstream f("/proc/self/statm");
    long long pages = 0, resident = 0;
    if (f >> pages >> resident) return (std::int64_t)resident * 4096;
    return -1;
#else
    return -1;
#endif
}

std::int64_t ProcessPeakResidentBytes() {
#if defined(_WIN32)
    PROCESS_MEMORY_COUNTERS pmc{};
    if (K32GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof pmc)) return (std::int64_t)pmc.PeakWorkingSetSize;
    return -1;
#else
    rusage ru{};
    if (getrusage(RUSAGE_SELF, &ru) != 0) return -1;
#if defined(__APPLE__)
    return (std::int64_t)ru.ru_maxrss;          // bytes on macOS
#else
    return (std::int64_t)ru.ru_maxrss * 1024;   // kilobytes on Linux
#endif
#endif
}

double ProcessCpuMs() {
#if defined(_WIN32)
    FILETIME c, e, k, u;
    if (!GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u)) return 0.0;
    auto ms = [](const FILETIME& t) { return (double)(((unsigned long long)t.dwHighDateTime << 32) | t.dwLowDateTime) / 1.0e4; };
    return ms(k) + ms(u);
#else
    rusage ru{};
    if (getrusage(RUSAGE_SELF, &ru) != 0) return 0.0;
    return (double)(ru.ru_utime.tv_sec + ru.ru_stime.tv_sec) * 1000.0 + (double)(ru.ru_utime.tv_usec + ru.ru_stime.tv_usec) / 1000.0;
#endif
}

}  // namespace renderbench

using namespace renderbench;

namespace {

struct Options {
    std::string renderer = "software";
    std::vector<std::string> scenes;
    int frames = 60, warmup = 5, width = 640, height = 360;
    std::string outDir = "render-bench-out";
    std::string examplesDir;
    bool images = true;
};

struct Stats { double mean = 0, median = 0, p95 = 0, min = 0, max = 0; };
Stats Summarise(std::vector<double> v) {
    Stats s;
    if (v.empty()) return s;
    std::sort(v.begin(), v.end());
    double sum = 0;
    for (double x : v) sum += x;
    s.mean = sum / (double)v.size();
    s.median = v[v.size() / 2];
    s.p95 = v[std::min(v.size() - 1, (std::size_t)std::ceil(0.95 * (double)v.size()) - 1)];
    s.min = v.front();
    s.max = v.back();
    return s;
}

// The harness writes its JSON by hand: objects, arrays, numbers, booleans and null, with strings quoted by the engine's
// own JSON writer.
std::string Esc(const std::string& s) { return okay::json::Quoted(s); }
std::string Num(double v) {
    if (!std::isfinite(v)) return "null";
    char b[64];
    std::snprintf(b, sizeof b, "%.4f", v);
    std::string s = b;   // trim trailing zeros, keep it readable
    while (s.size() > 1 && s.back() == '0') s.pop_back();
    if (!s.empty() && s.back() == '.') s.pop_back();
    return s;
}
std::string Int(std::int64_t v) { return v < 0 ? std::string("null") : std::to_string(v); }
std::string StatsJson(const Stats& s) {
    return "{\"mean\": " + Num(s.mean) + ", \"median\": " + Num(s.median) + ", \"p95\": " + Num(s.p95) + ", \"min\": " + Num(s.min) +
           ", \"max\": " + Num(s.max) + "}";
}

std::string FindExamples(const char* argv0) {
    if (const char* e = std::getenv("OKAY_EXAMPLES_DIR")) return e;
    std::error_code ec;
    const fs::path exe = fs::absolute(fs::path(argv0), ec).parent_path();
    for (const fs::path& p : {exe / "examples", exe.parent_path() / "examples", fs::path("examples")})
        if (fs::exists(p / "perf" / "many_lights.okayscene", ec)) return p.string();
#ifdef OKAY_SOURCE_DIR
    return std::string(OKAY_SOURCE_DIR) + "/examples";
#else
    return "examples";
#endif
}

std::string NowUtc() {
    const std::time_t t = std::time(nullptr);
    char b[32];
    std::strftime(b, sizeof b, "%Y-%m-%dT%H:%M:%SZ", std::gmtime(&t));
    return b;
}

// Frames drawn by this process so far. A GPU timer numbers its frames 1, 2, ... from its first BeginFrame and the backends
// stamp exactly one frame per Render call, so a timing whose frame number is N belongs to the N-th Render call. Results
// arrive a frame or more late, so this is how a late result is given to the right scene and only measured frames count.
std::uint64_t g_framesDrawn = 0;

// One scene on one backend: the JSON object for results.json, or an object with "error".
std::string RunScene(const std::string& name, RenderBenchBackend& be, const Options& o, int& failures) {
    std::string err;
    const std::int64_t rssBefore = ProcessResidentBytes();
    const auto tBuild = std::chrono::steady_clock::now();
    BenchScene b = MakeScene(name, o.examplesDir, err);
    if (!b.scene) {
        std::printf("  %-13s FAILED: %s\n", name.c_str(), err.c_str());
        ++failures;
        return "{\"name\": " + Esc(name) + ", \"error\": " + Esc(err) + "}";
    }
    Scene& s = *b.scene;
    s.Start();
    s.Update(0.0f);
    if (b.hasParticles) for (int k = 0; k < 5; ++k) s.Update(0.2f);   // let the burst spread before the frames
    const double buildMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tBuild).count();

    const int W = o.width, H = o.height;
    const float aspect = (float)W / (float)H;
    std::string whyNoTimer;
    GpuTimer* timer = be.Timer(whyNoTimer);
    SetActiveGpuTimer(timer);

    const ShaderBuildTotals shadersBefore = ShaderBuildsSoFar();
    std::uint64_t firstMeasured = 0;
    std::vector<double> wall, cpu, gpu;
    double firstFrameMs = -1, firstCpuMs = -1;
    ShaderBuildTotals shadersFirst{};
    const std::uint32_t* px = nullptr;
    FrameCounters counters;
    // --present window: the measured frames go to a window (no read-back); one more frame, untimed, is read back for the
    // picture. A backend without a window path reads every frame back, and the JSON says why.
    std::string presentWhy;
    const bool present = PresentToWindow() && be.CanPresent(W, H, presentWhy);
    if (PresentToWindow() && !present) std::printf("  %-13s reads frames back: %s\n", name.c_str(), presentWhy.c_str());
    // Per-pass times, summed over the measured frames (the GPU part only over the frames the API answered for).
    struct PassSum { double cpu = 0, gpu = 0; int frames = 0, gpuFrames = 0; };
    std::map<std::string, PassSum> passes;
    std::vector<std::string> passOrder;
    const int total = o.warmup + o.frames;
    for (int i = 0; i < total; ++i) {
        s.Update(1.0f / 60.0f);
        ApplySceneLight(s);
        const int m = i - o.warmup;
        const float t = (m <= 0 || o.frames < 2) ? 0.0f : (float)m / (float)(o.frames - 1);
        Mat4 vp;
        Vec3 eye;
        b.camera.At(t, aspect, vp, eye);
        const double c0 = ProcessCpuMs();
        const auto w0 = std::chrono::steady_clock::now();
        if (present) {
            static const std::uint32_t kShown = 0;   // not null: the frame went to the window
            px = be.Present(b, vp, eye, W, H) ? &kShown : nullptr;
        } else {
            px = be.Render(b, vp, eye, W, H);
        }
        ++g_framesDrawn;
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - w0).count();
        const double cms = ProcessCpuMs() - c0;
        if (!px) {
            std::printf("  %-13s FAILED: the renderer returned no picture on frame %d\n", name.c_str(), i);
            ++failures;
            SetActiveGpuTimer(nullptr);
            return "{\"name\": " + Esc(name) + ", \"error\": \"the renderer returned no picture\"}";
        }
        if (i == 0) {
            firstFrameMs = ms;
            firstCpuMs = cms;
            shadersFirst = ShaderBuildsSoFar();
        }
        if (i == o.warmup) firstMeasured = g_framesDrawn;
        GpuFrameTiming gt;
        while (timer && timer->Poll(gt))
            if (firstMeasured && gt.frame >= firstMeasured && gt.frame <= g_framesDrawn) gpu.push_back(gt.totalMs);
        if (i >= o.warmup) {
            wall.push_back(ms);
            cpu.push_back(cms);
            std::map<std::string, PassSum> frame;   // one frame's views added up per pass
            for (const PassTime& p : be.PassTimes()) {
                PassSum& f = frame[p.pass];
                f.cpu += p.cpuMs;
                if (p.gpuMs >= 0) { f.gpu += p.gpuMs; f.gpuFrames = 1; }
            }
            for (const auto& [pass, f] : frame) {
                if (!passes.count(pass)) passOrder.push_back(pass);
                PassSum& sum = passes[pass];
                sum.cpu += f.cpu; ++sum.frames;
                if (f.gpuFrames) { sum.gpu += f.gpu; ++sum.gpuFrames; }
            }
        }
        if (i == total - 1) counters = be.Counters();
    }
    if (present) {   // the picture: one more frame, read back, not timed
        Mat4 vp;
        Vec3 eye;
        b.camera.At(1.0f, aspect, vp, eye);
        px = be.Render(b, vp, eye, W, H);
        ++g_framesDrawn;
        if (!px) {
            std::printf("  %-13s FAILED: the renderer returned no picture\n", name.c_str());
            ++failures;
            SetActiveGpuTimer(nullptr);
            return "{\"name\": " + Esc(name) + ", \"error\": \"the renderer returned no picture\"}";
        }
    }
    SetActiveGpuTimer(nullptr);
    const ShaderBuildTotals shadersAfter = ShaderBuildsSoFar();
    const std::int64_t rssAfter = ProcessResidentBytes();
    const std::int64_t peak = std::max(ProcessPeakResidentBytes(), rssAfter);   // the two are read differently; never below "after"

    // The picture: composited over one fixed background (what the hosts paint behind an empty pixel differs), so
    // every renderer's image is compared on the same terms. Also its hash, mean colour and covered fraction.
    const std::size_t n = (std::size_t)W * H;
    Image img(W, H);
    std::uint8_t* dst = img.Data();
    double sumR = 0, sumG = 0, sumB = 0;
    std::size_t covered = 0;
    const float bg[3] = {26.0f, 26.0f, 31.0f};
    for (std::size_t i = 0; i < n; ++i) {
        const std::uint32_t p = px[i];
        const float a = (float)((p >> 24) & 255u) / 255.0f;
        if (a > 0.0f) ++covered;
        for (int c = 0; c < 3; ++c) {
            const float v = (float)((p >> (8 * c)) & 255u) + bg[c] * (1.0f - a);   // colours are already weighted by coverage
            dst[i * 4 + c] = (std::uint8_t)std::min(255.0f, v + 0.5f);
        }
        dst[i * 4 + 3] = 255;
        sumR += dst[i * 4]; sumG += dst[i * 4 + 1]; sumB += dst[i * 4 + 2];
    }
    const std::uint64_t hash = meshhash::Bytes(dst, n * 4);   // equal hashes: equal pictures
    std::string imagePath;
    if (o.images) {
        std::error_code ec;
        fs::create_directories(fs::path(o.outDir) / "images", ec);
        imagePath = "images/" + name + ".png";
        if (!img.SavePNG((fs::path(o.outDir) / imagePath).string())) {
            std::printf("  %-13s could not write %s\n", name.c_str(), imagePath.c_str());
            imagePath.clear();
        }
    }

    const Stats ws = Summarise(wall), cs = Summarise(cpu), gs = Summarise(gpu);
    const double fps = ws.mean > 0 ? 1000.0 / ws.mean : 0.0;
    char hashText[24];
    std::snprintf(hashText, sizeof hashText, "%016llx", (unsigned long long)hash);
    std::printf("  %-13s %7.1f fps  cpu %7.2f ms (median)  gpu %s  draws %s  shaders %llu in %.1f ms  first frame %.1f ms\n",
                name.c_str(), fps, ws.median, gpu.empty() ? "n/a" : (Num(gs.median) + " ms").c_str(),
                counters.counted ? std::to_string(counters.drawCalls).c_str() : "n/a",
                (unsigned long long)(shadersAfter.builds - shadersBefore.builds), shadersAfter.ms - shadersBefore.ms, firstFrameMs);
    std::string passJson = "{";
    if (!passOrder.empty()) {
        std::printf("  %-13s passes (mean ms, cpu / gpu):", "");
        for (std::size_t k = 0; k < passOrder.size(); ++k) {
            const PassSum& p = passes[passOrder[k]];
            const double c = p.frames ? p.cpu / p.frames : 0.0;
            const double g = p.gpuFrames ? p.gpu / p.gpuFrames : NAN;
            std::printf(" %s %.2f / %s", passOrder[k].c_str(), c, p.gpuFrames ? Num(g).c_str() : "n/a");
            passJson += (k ? ", " : "") + Esc(passOrder[k]) + ": {\"cpu_ms\": " + Num(c) + ", \"gpu_ms\": " + Num(g) + "}";
        }
        std::printf("\n");
    }
    passJson += "}";

    std::ostringstream j;
    j << "{\"name\": " << Esc(name) << ", \"what\": " << Esc(b.what) << ", \"source\": " << Esc(b.source)
      << ",\n     \"camera\": {\"eye\": [" << Num(b.camera.eye.x) << ", " << Num(b.camera.eye.y) << ", " << Num(b.camera.eye.z)
      << "], \"target\": [" << Num(b.camera.target.x) << ", " << Num(b.camera.target.y) << ", " << Num(b.camera.target.z)
      << "], \"orbit_degrees\": " << Num(b.camera.orbitDegrees) << ", \"fov\": " << Num(b.camera.fovDegrees) << "}"
      << ",\n     \"scene_build_ms\": " << Num(buildMs) << ", \"fps\": " << Num(fps)
      << ",\n     \"cpu_frame_ms\": " << StatsJson(ws)
      << ",\n     \"process_cpu_ms\": " << StatsJson(cs)
      << ",\n     \"gpu_frame_ms\": " << (gpu.empty() ? "null" : StatsJson(gs))
      << ", \"gpu_timer\": " << (timer ? Esc(timer->Name()) : Esc("not available: " + whyNoTimer))
      << ",\n     \"presented_to_window\": " << (present ? "true" : "false")
      << (PresentToWindow() && !present ? ", \"present_not_available\": " + Esc(presentWhy) : std::string())
      << ",\n     \"pass_ms\": " << (passOrder.empty() ? std::string("null") : passJson)
      << ",\n     \"first_frame_ms\": " << Num(firstFrameMs) << ", \"first_frame_process_cpu_ms\": " << Num(firstCpuMs)
      << ",\n     \"shader_builds\": {\"count\": " << (shadersAfter.builds - shadersBefore.builds)
      << ", \"ms\": " << Num(shadersAfter.ms - shadersBefore.ms) << ", \"in_first_frame\": " << (shadersFirst.builds - shadersBefore.builds)
      << ", \"first_frame_ms\": " << Num(shadersFirst.ms - shadersBefore.ms) << "}"
      << ",\n     \"memory\": {\"rss_before_mb\": " << Num(rssBefore < 0 ? NAN : rssBefore / 1048576.0)
      << ", \"rss_after_mb\": " << Num(rssAfter < 0 ? NAN : rssAfter / 1048576.0)
      << ", \"peak_rss_mb\": " << Num(peak < 0 ? NAN : peak / 1048576.0)
      << ", \"gpu_texture_mb_estimate\": " << Num(counters.gpuTextureBytes < 0 ? NAN : counters.gpuTextureBytes / 1048576.0)
      << ", \"gpu_mesh_mb_estimate\": " << Num(counters.gpuMeshBytes < 0 ? NAN : counters.gpuMeshBytes / 1048576.0) << "}"
      << ",\n     \"counters_available\": " << (counters.counted ? "true" : "false")
      << ", \"draw_calls\": " << Int(counters.drawCalls) << ", \"triangles\": " << Int(counters.triangles)
      << ",\n     \"state_changes\": {\"shader\": " << Int(counters.shaderSwitches) << ", \"material\": " << Int(counters.materialSwitches)
      << ", \"texture\": " << Int(counters.textureSwitches) << ", \"render_target\": " << Int(counters.renderTargetSwitches)
      << ", \"constants_set\": " << Int(counters.uniformSets) << "}"
      << ",\n     \"uploads\": " << Int(counters.bufferUploads) << ", \"upload_bytes\": " << Int(counters.uploadBytes)
      << ", \"readbacks\": " << Int(counters.readbacks) << ", \"presents\": " << Int(counters.presents)
      << ", \"instanced_draws\": " << Int(counters.instancedDraws) << ", \"instances\": " << Int(counters.instances)
      << ", \"meshes_drawn\": " << Int(counters.meshesDrawn) << ", \"meshes_culled\": " << Int(counters.meshesCulled)
      << ",\n     \"image\": " << (imagePath.empty() ? std::string("null") : Esc(imagePath)) << ", \"image_hash\": \"" << hashText << "\""
      << ", \"image_mean_rgb\": [" << Num(sumR / (double)n) << ", " << Num(sumG / (double)n) << ", " << Num(sumB / (double)n) << "]"
      << ", \"covered_fraction\": " << Num((double)covered / (double)n)
      << ",\n     \"not_drawn_by_this_renderer\": [";
    const std::vector<std::string> lim = be.Limits(b);
    for (std::size_t i = 0; i < lim.size(); ++i) j << (i ? ", " : "") << Esc(lim[i]);
    j << "]}";
    return j.str();
}

int Usage() {
    std::printf("usage: okay-render-bench [--renderer NAME] [--scenes a,b,...] [--frames N] [--warmup N] [--size WxH]\n"
                "                         [--samples N] [--present window|readback] [--out DIR] [--examples DIR] [--no-images]\n"
                "                         [--list]\n");
    return 2;
}

}  // namespace

int main(int argc, char** argv) {
    Options o;
    bool list = false;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&](std::string& v) { if (i + 1 >= argc) return false; v = argv[++i]; return true; };
        std::string v;
        if (a == "--list") list = true;
        else if (a == "--no-images") o.images = false;
        else if (a == "--renderer" && next(v)) o.renderer = v;
        else if (a == "--scenes" && next(v)) o.scenes = okay::str::SplitTrimmed(v, ',');
        else if (a == "--frames" && next(v)) o.frames = std::max(1, std::atoi(v.c_str()));
        else if (a == "--warmup" && next(v)) o.warmup = std::max(0, std::atoi(v.c_str()));
        else if (a == "--samples" && next(v)) renderbench::Samples() = std::max(1, std::min(16, std::atoi(v.c_str())));
        else if (a == "--present" && next(v)) {
            if (v != "window" && v != "readback") return Usage();
            renderbench::PresentToWindow() = v == "window";
        }
        else if (a == "--out" && next(v)) o.outDir = v;
        else if (a == "--examples" && next(v)) o.examplesDir = v;
        else if (a == "--size" && next(v)) {
            if (std::sscanf(v.c_str(), "%dx%d", &o.width, &o.height) != 2 || o.width < 16 || o.height < 16 || o.width > 4096 || o.height > 4096) {
                std::printf("bad --size %s (16x16 to 4096x4096)\n", v.c_str());
                return 2;
            }
        } else return Usage();
    }
    if (o.examplesDir.empty()) o.examplesDir = FindExamples(argv[0]);
    if (list) {
        std::printf("renderers in this build:\n");
        for (const BackendEntry& e : BackendRegistry()) std::printf("  %-12s %s\n", e.name.c_str(), e.about.c_str());
        std::printf("scenes:\n");
        for (const std::string& n : SceneNames()) std::printf("  %s\n", n.c_str());
        return 0;
    }
    if (o.scenes.empty()) o.scenes = SceneNames();
    const BackendEntry* entry = nullptr;
    for (const BackendEntry& e : BackendRegistry()) if (e.name == o.renderer) entry = &e;
    if (!entry) {
        std::printf("no renderer called '%s' in this build. Renderers here:", o.renderer.c_str());
        for (const BackendEntry& e : BackendRegistry()) std::printf(" %s", e.name.c_str());
        std::printf("\n");
        if (o.renderer == "okayrenderer")
            std::printf("OkayRenderer joins once its adapter file is in tools/render_bench (docs/rendering/benchmarks.md).\n");
        return 2;
    }
    std::unique_ptr<RenderBenchBackend> be = entry->make();
    std::string why;
    if (!be->Init(o.width, o.height, why)) {
        std::printf("okay-render-bench: the %s renderer cannot run here: %s\n", entry->name.c_str(), why.c_str());
        return 77;   // the ctest "skipped" code
    }
    std::error_code ec;
    fs::create_directories(o.outDir, ec);
    std::printf("okay-render-bench: %s (%s), %dx%d, %d warm-up + %d measured frames, examples from %s\n", entry->name.c_str(),
                be->Device().c_str(), o.width, o.height, o.warmup, o.frames, o.examplesDir.c_str());
    int failures = 0;
    std::vector<std::string> sceneJson;
    for (const std::string& name : o.scenes) sceneJson.push_back(RunScene(name, *be, o, failures));
    be->Shutdown();

    std::ostringstream j;
    j << "{\n  \"tool\": \"okay-render-bench\", \"format\": 1,\n  \"renderer\": " << Esc(entry->name) << ", \"device\": " << Esc(be->Device())
      << ",\n  \"when_utc\": " << Esc(NowUtc()) << ", \"hardware_threads\": " << std::thread::hardware_concurrency()
#if defined(_WIN32)
      << ", \"os\": \"windows\""
#elif defined(__APPLE__)
      << ", \"os\": \"macos\""
#else
      << ", \"os\": \"linux\""
#endif
      << ",\n  \"width\": " << o.width << ", \"height\": " << o.height << ", \"frames\": " << o.frames << ", \"warmup\": " << o.warmup
      << ", \"samples\": " << renderbench::Samples()
      << ", \"present\": " << (renderbench::PresentToWindow() ? "\"window\"" : "\"readback\"")
      << ",\n  \"background_rgb\": [26, 26, 31],\n  \"scenes\": [\n";
    for (std::size_t i = 0; i < sceneJson.size(); ++i) j << "    " << sceneJson[i] << (i + 1 < sceneJson.size() ? ",\n" : "\n");
    j << "  ]\n}\n";
    const fs::path out = fs::path(o.outDir) / "results.json";
    std::ofstream f(out, std::ios::binary);
    f << j.str();
    if (!f) { std::printf("could not write %s\n", out.string().c_str()); return 1; }
    std::printf("wrote %s\n", out.string().c_str());
    return failures ? 1 : 0;
}
