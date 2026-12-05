#pragma once
// okay-render-bench: one benchmark for every 3D renderer (docs/rendering/benchmarks.md).
//
// The harness knows nothing about any one renderer. A renderer takes part through a RenderBenchBackend: it starts (or
// says why it cannot run here), draws one frame of a scene into an RGBA8 picture, and says what it can measure. The
// backends that exist today (software, gl, d3d11, d3d12) are in RenderBenchBackends.cpp. OkayRenderer plugs in the same
// way: one more file that defines a backend and registers it with OKAY_RENDER_BENCH_BACKEND("okayrenderer", ...), and
// `okay-render-bench --renderer okayrenderer` runs the same scenes, frames, camera path and size.
//
// Written for this repository from the engine's own API; nothing here was copied from another project.
#include <Okay.hpp>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace okay {
class GpuTimer;
}

namespace renderbench {

// ---- scenes -----------------------------------------------------------------------------------------------------------

/// The camera for frame t (0 at the first measured frame, 1 at the last): the eye turns `orbitDegrees` about the
/// vertical line through `target`, so every renderer sees the same views in the same order.
struct CameraPath {
    okay::Vec3 eye{0, 10, 20};
    okay::Vec3 target{0, 0, 0};
    float orbitDegrees = 30.0f;
    float fovDegrees = 60.0f;
    float nearClip = 0.1f, farClip = 500.0f;
    /// The view and projection for frame position t in [0, 1] at this aspect ratio.
    void At(float t, float aspect, okay::Mat4& vp, okay::Vec3& eyeOut) const;
};

struct BenchScene {
    std::string name;          ///< stable id: the JSON key, the image name
    std::string what;          ///< one line: what it stresses
    std::string source;        ///< "generated" or the example scene file it was loaded from
    std::unique_ptr<okay::Scene> scene;
    CameraPath camera;
    bool hasParticles = false; ///< ask the backend to draw Particle Systems inside the frame where it can
};

/// Every scene name, in run order.
std::vector<std::string> SceneNames();
/// Build one scene. `examplesDir` is the repository's examples/ folder (for the loaded scenes). On failure the scene
/// pointer is null and `error` says why.
BenchScene MakeScene(const std::string& name, const std::string& examplesDir, std::string& error);

// ---- backends ---------------------------------------------------------------------------------------------------------

/// What a backend could measure in the last frame. A value the backend cannot measure stays at its "unknown" (-1 or
/// false) and the JSON says "not available" with the reason.
struct FrameCounters {
    bool counted = false;                 ///< draws / state changes below are real counts from this backend
    std::int64_t drawCalls = -1, triangles = -1;
    std::int64_t shaderSwitches = -1, materialSwitches = -1, textureSwitches = -1, renderTargetSwitches = -1;
    std::int64_t uniformSets = -1, bufferUploads = -1, uploadBytes = -1, readbacks = -1;
    std::int64_t gpuTextureBytes = -1, gpuMeshBytes = -1;   ///< the renderer's own estimate of what it holds on the GPU
    std::int64_t meshesDrawn = -1, meshesCulled = -1;       ///< objects, where the backend reports culling
    std::int64_t instancedDraws = -1, instances = -1;       ///< draws that drew many copies of one mesh, and the copies
    std::int64_t presents = -1;                             ///< frames shown in a window without a read-back
};

/// The time one pass of the frame took (per-pass timing, where the backend measures it): "shadows", "colour", "depth",
/// "post", "present", "readback". GPU time negative when the API did not answer.
struct PassTime {
    std::string pass;
    double cpuMs = 0.0;
    double gpuMs = -1.0;
};

class RenderBenchBackend {
public:
    virtual ~RenderBenchBackend() = default;
    /// The --renderer name.
    virtual const char* Name() const = 0;
    /// Start: make the device or context. False (with `why`) when this renderer cannot run on this machine.
    virtual bool Init(int width, int height, std::string& why) = 0;
    /// Draw one frame of `scene` at width x height. Returns width * height RGBA8 pixels (byte order R, G, B, A in memory),
    /// TOP row first, or null on failure. The pixels stay valid until the next call. Transparent where nothing was drawn.
    virtual const std::uint32_t* Render(const BenchScene& scene, const okay::Mat4& vp, const okay::Vec3& eye,
                                        int width, int height) = 0;
    /// `--present window`: draw the frame straight into a window of width x height with no read-back. False when this
    /// backend has no such path (`why` says why); then the run reads every frame back as usual. Called once per scene before
    /// its frames; Present then draws each measured frame and Render draws one more, untimed, for the picture.
    virtual bool CanPresent(int width, int height, std::string& why) { (void)width; (void)height; why = "this renderer has no window path in the bench"; return false; }
    virtual bool Present(const BenchScene& scene, const okay::Mat4& vp, const okay::Vec3& eye, int width, int height) {
        (void)scene; (void)vp; (void)eye; (void)width; (void)height; return false;
    }
    /// Per-pass times of the frame just drawn (empty where the backend does not measure them).
    virtual std::vector<PassTime> PassTimes() const { return {}; }
    /// Counters of the frame just drawn (see FrameCounters).
    virtual FrameCounters Counters() const = 0;
    /// A GPU timer that the frame stamps (timestamp queries), or null; `why` explains a null.
    virtual okay::GpuTimer* Timer(std::string& why) = 0;
    /// One line per thing this backend does NOT draw in this scene that another backend does (the comparison must say
    /// so instead of calling a missing effect a difference).
    virtual std::vector<std::string> Limits(const BenchScene& scene) const = 0;
    /// Text describing the device (GL_RENDERER, adapter name, "CPU, N threads").
    virtual std::string Device() const = 0;
    /// Free everything (the context must still be current).
    virtual void Shutdown() = 0;
};

using BackendFactory = std::function<std::unique_ptr<RenderBenchBackend>()>;
struct BackendEntry {
    std::string name;
    std::string about;   ///< one line for --list
    BackendFactory make;
};
std::vector<BackendEntry>& BackendRegistry();
struct RegisterBackend {
    RegisterBackend(const char* name, const char* about, BackendFactory make) {
        BackendRegistry().push_back({name, about, std::move(make)});
    }
};
#define OKAY_RENDER_BENCH_CAT2(a, b) a##b
#define OKAY_RENDER_BENCH_CAT(a, b) OKAY_RENDER_BENCH_CAT2(a, b)
/// Register a backend from any .cpp file linked into okay-render-bench.
#define OKAY_RENDER_BENCH_BACKEND(name, about, ...) \
    static ::renderbench::RegisterBackend OKAY_RENDER_BENCH_CAT(g_renderBenchBackend_, __LINE__)(name, about, __VA_ARGS__)

// ---- small shared helpers ---------------------------------------------------------------------------------------------

/// Samples per pixel asked of every renderer this run (`--samples N`, default 1). What a renderer really draws with is its
/// own business: the old OpenGL renderer's multisampled target of "1" sample is 4 samples on Mesa llvmpipe (the
/// renderbuffer rounds up), so its baselines are anti-aliased; OkayRenderer takes the count as asked.
int& Samples();
/// `--present window`: measured frames go to a window instead of being read back (false: read back, the default).
bool& PresentToWindow();

/// Resident and peak memory of this process in bytes (-1 when the platform does not say).
std::int64_t ProcessResidentBytes();
std::int64_t ProcessPeakResidentBytes();
/// CPU time this process has used, all threads, in milliseconds.
double ProcessCpuMs();

}  // namespace renderbench
