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
        return m_r ? m_r->RenderScene(*b.scene, vp, eye, w, h, clear) : nullptr;
    }
    renderbench::FrameCounters Counters() const override {
        renderbench::FrameCounters c;
        okay::okr::OkayRenderer* r = m_r.get();
        if (!r || !r->GetDevice()) return c;
        c.counted = true;
        c.drawCalls = r->GetDevice()->LastFrame().draws;
        if (okay::okr::SceneRenderer* s = r->Scene3D()) {
            c.meshesDrawn = s->LastStats().items;
            c.bufferUploads = s->LastStats().meshUploads;
        }
        c.readbacks = 1;   // every frame is read back (stage 1)
        return c;
    }
    okay::GpuTimer* Timer(std::string& why) override {
        why = "OkayRenderer has no GPU timer yet (stage 1)";
        return nullptr;
    }
    std::vector<std::string> Limits(const renderbench::BenchScene& b) const override {
        std::vector<std::string> l = {"no sky pass, no post chain, no MSAA (stage 1)",
                                      "no spot / point light shadows; only the sun's cascades"};
        if (b.hasParticles) l.push_back("no particles inside the frame");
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
