// The renderers okay-render-bench can run today: the software rasterizer, OpenGL (GLRenderer), Direct3D 11 and
// Direct3D 12 (Windows only). Each one is a thin adapter from RenderBenchBackend to that renderer's own frame call; the
// harness itself never names a renderer. OkayRenderer adds its own adapter file the same way (RenderBench.hpp).
// Written for this repository from the engine's own API.
#include "RenderBench.hpp"

#include "okay/Debug/GpuTimer.hpp"
#include "okay/Debug/MemoryTracker.hpp"
#include "okay/Debug/RenderStats.hpp"
#include "okay/Platform/Platform.hpp"
#include "okay/Render/Culling.hpp"
#include "okay/Render/GLRenderer.hpp"
#include "okay/Render/RHI/RHI.hpp"
#include "okay/Render/SoftwareRenderer.hpp"
#if defined(_WIN32)
#include "okay/Render/D3D11Renderer.hpp"
#include "okay/Render/D3D12Renderer.hpp"
#endif

#include <cstdlib>
#include <thread>

using namespace okay;

namespace renderbench {

std::vector<BackendEntry>& BackendRegistry() {
    static std::vector<BackendEntry> list;
    return list;
}

namespace {

// What every renderer draws differently, from the scene's settings (RendererFeatures.hpp and docs/rendering/rendering.md).
bool ProceduralSky(const BenchScene& b) { return b.scene && b.scene->renderSettings.skyMode != 0; }
bool AnyPost(const BenchScene& b) {
    if (!b.scene) return false;
    const auto& p = b.scene->renderSettings.post;
    return p.bloom || p.ssao || p.dof || p.fxaa || p.grading;
}

// Counters a GPU renderer fed into the process-wide RenderStatsCollector for the frame it just finished.
FrameCounters FromCollector() {
    const GpuFrameStats f = RenderStatsCollector::Global().Last();
    FrameCounters c;
    c.counted = true;
    c.drawCalls = f.drawCalls;
    c.triangles = (std::int64_t)f.triangles;
    c.shaderSwitches = f.shaderSwitches;
    c.materialSwitches = f.materialSwitches;
    c.textureSwitches = f.textureSwitches;
    c.renderTargetSwitches = f.renderTargetSwitches;
    c.uniformSets = f.uniformSets;
    c.bufferUploads = f.bufferUploads;
    c.uploadBytes = (std::int64_t)f.uploadBytes;
    c.readbacks = f.readbacks;
    // GPU memory: the renderers count uploaded textures in MemoryTracker's "Textures (GPU)" (GL, D3D12) or in the
    // collector; nobody counts vertex / index buffers yet, so a zero there means "not counted", not "none".
    const int texCat = MemoryTracker::Global().FindCategory("Textures (GPU)");
    c.gpuTextureBytes = texCat >= 0 ? MemoryTracker::Global().Bytes(texCat) : (f.textureBytes ? (std::int64_t)f.textureBytes : -1);
    c.gpuMeshBytes = f.meshBytes ? (std::int64_t)f.meshBytes : -1;
    const CullCounters& cull = LastCullCounters();
    c.meshesDrawn = cull.drawn;
    c.meshesCulled = cull.culled;
    return c;
}

// ---- software ---------------------------------------------------------------------------------------------------------

class SoftwareBackend : public RenderBenchBackend {
public:
    const char* Name() const override { return "software"; }
    bool Init(int, int, std::string&) override { return true; }   // always runs: it is plain C++ on the CPU
    const std::uint32_t* Render(const BenchScene& b, const Mat4& vp, const Vec3& eye, int w, int h) override {
        return RenderMeshesSS(m_work, m_down, *b.scene, vp, eye, w, h, 1);
    }
    FrameCounters Counters() const override {
        FrameCounters c;   // it has no draw calls or GPU state; it does report the meshes it drew and culled
        const CullCounters& cull = LastCullCounters();
        c.meshesDrawn = cull.drawn;
        c.meshesCulled = cull.culled;
        return c;
    }
    GpuTimer* Timer(std::string& why) override { why = "no GPU: the software renderer runs on the CPU (CPU time is its frame time)"; return nullptr; }
    std::vector<std::string> Limits(const BenchScene& b) const override {
        std::vector<std::string> l;
        if (b.hasParticles) l.push_back("particles: not drawn inside the frame (the player paints them afterwards as a 2D overlay)");
        if (ProceduralSky(b)) l.push_back("procedural sky: no sun disc, halo, clouds or stars (a plain gradient, painted by the host)");
        if (AnyPost(b)) l.push_back("post effects: its own CPU versions on an 8-bit frame (no HDR): a different look from the GPU chain");
        l.push_back("lighting: shaded in display space on an 8-bit frame, per vertex where no shadow map is on; the GPU renderers "
                    "light per pixel in linear space with a tonemap, so colours differ everywhere");
        return l;
    }
    std::string Device() const override { return "CPU, " + std::to_string(std::thread::hardware_concurrency()) + " hardware threads"; }
    void Shutdown() override { m_work = Raster{}; m_down.clear(); m_down.shrink_to_fit(); }

private:
    Raster m_work;
    std::vector<std::uint32_t> m_down;
};

// ---- OpenGL -----------------------------------------------------------------------------------------------------------

class GLBackend : public RenderBenchBackend {
public:
    const char* Name() const override { return "gl"; }
    bool Init(int, int, std::string& why) override {
#if !defined(_WIN32) && !defined(__APPLE__)
        if (!std::getenv("DISPLAY")) { why = "no $DISPLAY (on Linux run it under Xvfb: tests/run_under_xvfb.sh)"; return false; }
#endif
        platform::Backend* pb = platform::Default();
        if (!pb || !pb->Init(platform::InitFlags{true, false, false})) { why = "no window backend"; return false; }
        platform::WindowDesc d;
        d.title = "okay-render-bench"; d.width = 64; d.height = 64; d.opengl = true; d.hidden = true; d.resizable = false;
        m_window = pb->MakeWindow(d);
        if (!m_window) { why = "could not make a window: " + pb->LastError(); return false; }
        if (!m_window->CreateGLContext(platform::GLAttributes{})) { why = "no OpenGL context"; return false; }
        if (!GLRenderer::LoadGL([](const char* n) -> void* { return platform::Default()->GLProcAddress(n); })) {
            why = "OpenGL entry points missing";
            return false;
        }
        m_caps = rhi::QueryOpenGLCaps();
        m_gl = std::make_unique<GLRenderer>();
        return true;
    }
    const std::uint32_t* Render(const BenchScene& b, const Mat4& vp, const Vec3& eye, int w, int h) override {
        m_gl->SetDrawParticles(b.hasParticles);
        return m_gl->RenderToPixels(*b.scene, vp, eye, w, h, Samples(), 0, 0, 0, 0);
    }
    FrameCounters Counters() const override { return FromCollector(); }
    GpuTimer* Timer(std::string& why) override {
        GpuTimer* t = m_gl ? m_gl->HardwareTimer() : nullptr;
        if (!t) why = "this OpenGL context has no timer queries (GL 3.3 or GL_ARB_timer_query)";
        return t;
    }
    std::vector<std::string> Limits(const BenchScene&) const override { return {}; }
    std::string Device() const override { return m_caps.deviceName; }   // already says "OpenGL: ..."
    void Shutdown() override {
        if (m_gl) { m_gl->Destroy(); m_gl.reset(); }
        m_window.reset();
    }

private:
    std::unique_ptr<platform::Window> m_window;
    std::unique_ptr<GLRenderer> m_gl;
    rhi::Caps m_caps;
};

#if defined(_WIN32)
// ---- Direct3D 11 and 12 (Windows) -------------------------------------------------------------------------------------

class D3D11Backend : public RenderBenchBackend {
public:
    const char* Name() const override { return "d3d11"; }
    bool Init(int, int, std::string& why) override {
        m_r = std::make_unique<D3D11Renderer>();
        if (!m_r->Init()) { why = "Direct3D 11 did not start"; m_r.reset(); return false; }
        m_caps = rhi::QueryD3D11Caps(m_r->DeviceForPresent());
        return true;
    }
    const std::uint32_t* Render(const BenchScene& b, const Mat4& vp, const Vec3& eye, int w, int h) override {
        m_r->SetDrawParticles(b.hasParticles);
        return m_r->RenderToPixels(*b.scene, vp, eye, w, h, Samples(), 0, 0, 0, 0);
    }
    FrameCounters Counters() const override { return FromCollector(); }
    GpuTimer* Timer(std::string& why) override {
        GpuTimer* t = m_r ? m_r->HardwareTimer() : nullptr;
        if (!t) why = "no timestamp queries on this device";
        return t;
    }
    std::vector<std::string> Limits(const BenchScene&) const override { return {}; }
    std::string Device() const override { return m_caps.deviceName; }   // already says "Direct3D 11 ..."
    void Shutdown() override { if (m_r) { m_r->Destroy(); m_r.reset(); } }

private:
    std::unique_ptr<D3D11Renderer> m_r;
    rhi::Caps m_caps;
};

class D3D12Backend : public RenderBenchBackend {
public:
    const char* Name() const override { return "d3d12"; }
    bool Init(int, int, std::string& why) override {
        m_r = std::make_unique<D3D12Renderer>();
        if (!m_r->Init()) { why = "Direct3D 12 did not start"; m_r.reset(); return false; }
        return true;
    }
    const std::uint32_t* Render(const BenchScene& b, const Mat4& vp, const Vec3& eye, int w, int h) override {
        return m_r->RenderToPixels(*b.scene, vp, eye, w, h, Samples(), 0, 0, 0, 0);
    }
    FrameCounters Counters() const override { return FromCollector(); }   // it brackets its frame with RenderFrameMarks too
    GpuTimer* Timer(std::string& why) override {
        GpuTimer* t = m_r ? m_r->HardwareTimer() : nullptr;
        if (!t) why = "no timestamp queries on this queue";
        return t;
    }
    std::vector<std::string> Limits(const BenchScene& b) const override {
        std::vector<std::string> l;
        if (b.hasParticles) l.push_back("particles: not drawn inside the frame");
        if (AnyPost(b)) l.push_back("post effects: none (the Direct3D 12 preview has no post chain)");
        if (ProceduralSky(b)) l.push_back("procedural sky: plain gradient only");
        l.push_back("spot and point light shadows: not drawn; one sun shadow map, no cascades");
        return l;
    }
    std::string Device() const override { return "Direct3D 12"; }
    void Shutdown() override { if (m_r) { m_r->Destroy(); m_r.reset(); } }

private:
    std::unique_ptr<D3D12Renderer> m_r;
};
#endif

}  // namespace

OKAY_RENDER_BENCH_BACKEND("software", "the CPU rasterizer (SoftwareRenderer.hpp); runs everywhere",
                          [] { return std::unique_ptr<RenderBenchBackend>(new SoftwareBackend()); });
OKAY_RENDER_BENCH_BACKEND("gl", "OpenGL (GLRenderer) on a hidden window; Linux needs a display (Xvfb + Mesa here)",
                          [] { return std::unique_ptr<RenderBenchBackend>(new GLBackend()); });
#if defined(_WIN32)
OKAY_RENDER_BENCH_BACKEND("d3d11", "Direct3D 11 (D3D11Renderer), Windows",
                          [] { return std::unique_ptr<RenderBenchBackend>(new D3D11Backend()); });
OKAY_RENDER_BENCH_BACKEND("d3d12", "Direct3D 12 preview (D3D12Renderer), Windows",
                          [] { return std::unique_ptr<RenderBenchBackend>(new D3D12Backend()); });
#endif

}  // namespace renderbench
