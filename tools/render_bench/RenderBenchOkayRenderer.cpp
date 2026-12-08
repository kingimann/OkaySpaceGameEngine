// okay-render-bench: OkayRenderer as a benchmark backend (docs/rendering/benchmarks.md "Adding a renderer",
// docs/rendering/okay_renderer.md). `--renderer okayrenderer` (or `okay`) draws the same scenes through OkayRenderer on the
// backend it picks for this machine; OKAY_RENDERER=gl|d3d11|vulkan|... chooses one. Written for this repository.
#include "RenderBench.hpp"
#include <cstdio>
#include "okay/Render/OkayRenderer/OkayRenderer.hpp"
#include "okay/Render/OkayRenderer/SceneRenderer.hpp"
#include "okay/Platform/Platform.hpp"
#include <cstdlib>

namespace {

class OkayRendererBackend : public renderbench::RenderBenchBackend {
public:
    const char* Name() const override { return "okayrenderer"; }
    bool Init(int, int, std::string& why) override {
        m_r = okay::okr::OkayRenderer::Create(okay::okr::Config{});
        if (m_r->ActiveBackend() == okay::okr::Backend::Software && !m_r->GetDevice()) {
            // Still a valid run (the software fallback), but say so: it is not OkayRenderer's GPU path.
            std::fprintf(stderr, "okay-render-bench: %s\n", m_r->GetChoice().Summary().c_str());
        }
        (void)why;
        m_label = m_r->FrameLabel();
        // Per-pass timing (the device's profiler: CPU per view, GPU per view where the API has timer queries).
        if (okay::okr::Device* d = m_r->GetDevice()) d->SetProfiling(true);
        return true;
    }
    bool CanPresent(int w, int h, std::string& why) override {
        if (!m_r || !m_r->GetDevice()) { why = "no GPU device (the software renderer has no window path)"; return false; }
        if (m_window && (m_winW != w || m_winH != h)) m_window.reset();
        if (!m_window) {
#if !defined(_WIN32) && !defined(__APPLE__)
            if (!std::getenv("DISPLAY")) { why = "no $DISPLAY (on Linux run it under Xvfb: tests/run_under_xvfb.sh)"; return false; }
#endif
            okay::platform::Backend* pb = okay::platform::Default();
            if (!pb || !pb->Init(okay::platform::InitFlags{true, false, false})) { why = "no window backend"; return false; }
            okay::platform::WindowDesc d;
            d.title = "okay-render-bench (OkayRenderer)"; d.width = w; d.height = h; d.resizable = false;
            m_window = pb->MakeWindow(d);
            if (!m_window || !m_window->NativeHandle()) { why = "could not make a window: " + pb->LastError(); m_window.reset(); return false; }
            m_winW = w; m_winH = h;
        }
        // The device's swap chain for it is made at the first Present (OkayRenderer::PresentScene); a device that cannot
        // (no swap chains) makes Present return false and the scene fails with that said.
        okay::okr::PresentTarget to;
        to.kind = okay::okr::PresentTarget::Kind::Window;
        to.window = m_window->NativeHandle();
        m_to = to;
        return true;
    }
    bool Present(const renderbench::BenchScene& b, const okay::Mat4& vp, const okay::Vec3& eye, int w, int h) override {
        if (!m_r || !m_window) return false;
        const float clear[4] = {0, 0, 0, 0};
        m_r->SetDrawParticles(b.hasParticles);
        if (okay::platform::Backend* pb = okay::platform::Default()) {   // keep the window answering its desktop
            pb->PumpEvents();
            okay::platform::Event e;
            while (pb->PollEvent(e)) {}
        }
        return m_r->PresentScene(*b.scene, vp, eye, w, h, clear, m_to, nullptr, renderbench::Samples());
    }
    std::vector<renderbench::PassTime> PassTimes() const override {
        std::vector<renderbench::PassTime> out;
        okay::okr::OkayRenderer* r = m_r.get();
        if (!r || !r->GetDevice()) return out;
        const okay::okr::FrameStats f = r->GetDevice()->LastFrame();
        const std::uint32_t maxViews = r->GetDevice()->GetCaps().maxViews;
        for (const okay::okr::ViewTiming& v : f.viewTimes) {
            renderbench::PassTime p;
            p.pass = okay::okr::PassOfView(v.view, maxViews);
            p.cpuMs = v.cpuMs;
            p.gpuMs = v.gpuMs;
            out.push_back(p);
        }
        return out;
    }
    const std::uint32_t* Render(const renderbench::BenchScene& b, const okay::Mat4& vp, const okay::Vec3& eye,
                                int w, int h) override {
        const float clear[4] = {0, 0, 0, 0};
        if (!m_r) return nullptr;
        m_r->SetDrawParticles(b.hasParticles);   // as the OpenGL backend: particles inside the frame where asked
        return m_r->RenderScene(*b.scene, vp, eye, w, h, clear, nullptr, renderbench::Samples());
    }
    renderbench::FrameCounters Counters() const override {
        renderbench::FrameCounters c;
        okay::okr::OkayRenderer* r = m_r.get();
        if (!r || !r->GetDevice()) return c;
        c.counted = true;
        const okay::okr::FrameStats f = r->GetDevice()->LastFrame();
        c.drawCalls = f.draws;
        c.triangles = (std::int64_t)f.triangles;
        c.bufferUploads = f.uploads;
        c.uploadBytes = (std::int64_t)f.uploadBytes;
        c.readbacks = f.readbacks;
        c.presents = f.presents;
        c.gpuTextureBytes = f.textureBytes;
        if (okay::okr::SceneRenderer* s = r->Scene3D()) {
            c.meshesDrawn = s->LastStats().items;
            c.instancedDraws = s->LastStats().instancedDraws;
            c.instances = s->LastStats().instances;
            c.meshesCulled = s->LastStats().occlusionCulled;   // left out of the colour pass by occlusion culling
        }
        return c;
    }
    okay::GpuTimer* Timer(std::string& why) override {
        okay::GpuTimer* t = m_r ? m_r->HardwareTimer() : nullptr;
        if (!t) why = m_r && m_r->GetDevice() ? "the Noop backend draws nothing" : "the software fallback runs on the CPU";
        return t;
    }
    std::vector<std::string> Limits(const renderbench::BenchScene& b) const override {
        (void)b;
        std::vector<std::string> l;
        if (m_r && !m_r->GetDevice()) l.push_back("ran on the software fallback: " + m_r->GetChoice().Summary());
        return l;
    }
    std::string Device() const override { return m_r ? m_r->FrameLabel() : m_label; }
    void Shutdown() override { m_r.reset(); m_window.reset(); }

private:
    std::unique_ptr<okay::okr::OkayRenderer> m_r;
    std::unique_ptr<okay::platform::Window> m_window;   // --present window
    int m_winW = 0, m_winH = 0;
    okay::okr::PresentTarget m_to;
    std::string m_label = "not started";   // kept after Shutdown for the report
};

} // namespace

OKAY_RENDER_BENCH_BACKEND("okayrenderer", "OkayRenderer (bgfx; OKAY_RENDERER picks the API, else automatic)", [] {
    return std::unique_ptr<renderbench::RenderBenchBackend>(new OkayRendererBackend()); });
OKAY_RENDER_BENCH_BACKEND("okay", "OkayRenderer (same as okayrenderer)", [] {
    return std::unique_ptr<renderbench::RenderBenchBackend>(new OkayRendererBackend()); });
