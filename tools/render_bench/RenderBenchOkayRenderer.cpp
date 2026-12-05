// okay-render-bench: OkayRenderer as a benchmark backend (docs/rendering/benchmarks.md "Adding a renderer",
// docs/rendering/okay_renderer.md). `--renderer okayrenderer` (or `okay`) draws the same scenes through OkayRenderer on the
// backend it picks for this machine; OKAY_RENDERER=gl|d3d11|vulkan|... chooses one. Written for this repository.
#include "RenderBench.hpp"
#include <cstdio>
#include "okay/Render/OkayRenderer/OkayRenderer.hpp"
#include "okay/Render/OkayRenderer/SceneRenderer.hpp"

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
        return true;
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
        c.gpuTextureBytes = f.textureBytes;
        if (okay::okr::SceneRenderer* s = r->Scene3D()) c.meshesDrawn = s->LastStats().items;
        return c;
    }
    okay::GpuTimer* Timer(std::string& why) override {
        okay::GpuTimer* t = m_r ? m_r->HardwareTimer() : nullptr;
        if (!t) why = m_r && m_r->GetDevice() ? "the Noop backend draws nothing" : "the software fallback runs on the CPU";
        return t;
    }
    std::vector<std::string> Limits(const renderbench::BenchScene& b) const override {
        (void)b;
        std::vector<std::string> l = {"no spot / point light shadows, light masks or area-light panels yet; only the sun's cascades"};
        if (m_r && !m_r->GetDevice()) l.push_back("ran on the software fallback: " + m_r->GetChoice().Summary());
        return l;
    }
    std::string Device() const override { return m_r ? m_r->FrameLabel() : m_label; }
    void Shutdown() override { m_r.reset(); }

private:
    std::unique_ptr<okay::okr::OkayRenderer> m_r;
    std::string m_label = "not started";   // kept after Shutdown for the report
};

} // namespace

OKAY_RENDER_BENCH_BACKEND("okayrenderer", "OkayRenderer (bgfx; OKAY_RENDERER picks the API, else automatic)", [] {
    return std::unique_ptr<renderbench::RenderBenchBackend>(new OkayRendererBackend()); });
OKAY_RENDER_BENCH_BACKEND("okay", "OkayRenderer (same as okayrenderer)", [] {
    return std::unique_ptr<renderbench::RenderBenchBackend>(new OkayRendererBackend()); });
