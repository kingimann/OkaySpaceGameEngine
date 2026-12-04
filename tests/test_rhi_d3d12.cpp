// The RHI's Direct3D 12 backend (engine/src/Render/RHI/D3D12Device.cpp) on a real Direct3D 12 device: WARP (Microsoft's software
// rasteriser, built into Windows; IDXGIFactory4::EnumWarpAdapter), so it runs on the windows-tests workflow's runner, which has no
// graphics card. Windows only (registered for WIN32 builds in tests/CMakeLists.txt).
//   * the shared device checks (tests/rhi_device_checks.hpp, as rhi_d3d11): upload and read-back, the RHI test scene,
//     instancing and particles against the Software device with rhi_gl's tolerances
//   * the PSO cache: two pipelines with the same description share one pipeline state object
//   * barriers: a texture drawn into, then sampled, then drawn into again and sampled again in one frame (render target ->
//     shader read -> render target), each picture right
//   * the frame ring: 10 frames recorded and sent with EndFrame (a dynamic vertex buffer rewritten each frame); the CPU waits
//     for a frame slot at most frames - ring size times, never for a read-back inside the loop; the last frame's picture right
//   * a dynamic buffer not rewritten for more frames than the ring holds still draws its contents (its ring copy is written
//     again the first time a later frame uses it)
//   OKAY_SHOT_DIR=<folder>   save rhi_d3d12*.png there (to look at; never committed)
#include "test_framework.hpp"
#include "rhi_device_checks.hpp"

#if defined(_WIN32)
#include "d3d12_test_device.hpp"
#endif

#include <cstdio>
#include <cstdlib>
#include <memory>

using namespace okay;

#if defined(_WIN32)
namespace {

// Ends framesInFlight frames, so resources destroyed before are really freed (Device::Destroy keeps them that long).
void Settle(rhi::Device& d) { for (int i = 0; i < d.GetCaps().framesInFlight; ++i) d.EndFrame(); }

// The RGBA8 pixel at (x, y) (rows bottom-up) of a read-back.
const std::uint8_t* At(const std::vector<std::uint8_t>& px, int w, int x, int y) { return &px[((std::size_t)y * w + x) * 4]; }

bool Near(const std::uint8_t* p, int r, int g, int b, int tol = 1) {
    return std::abs(p[0] - r) <= tol && std::abs(p[1] - g) <= tol && std::abs(p[2] - b) <= tol;
}

// A triangle covering the middle of the target, all three corners `rgb`.
void Triangle(rhitest::ColorVertex v[3], const std::uint8_t rgb[3]) {
    const float pos[3][3] = {{-0.8f, -0.8f, 0}, {0.8f, -0.8f, 0}, {0.0f, 0.8f, 0}};
    for (int i = 0; i < 3; ++i) {
        for (int k = 0; k < 3; ++k) v[i].p[k] = pos[i][k];
        v[i].c[0] = rgb[0]; v[i].c[1] = rgb[1]; v[i].c[2] = rgb[2]; v[i].c[3] = 255;
    }
}

} // namespace
#endif

int main() {
    RUN_SUITE("rhi_d3d12");
#if !defined(_WIN32)
    std::printf("SKIP: Direct3D 12 exists on Windows only\n");
    return 77;
#else
    d3d12test::WarpDevice warp;
    CHECK(static_cast<bool>(warp));
    if (!warp) TEST_MAIN_RESULT();
    auto dx = rhi::CreateD3D12Device(warp.dev);
    CHECK(dx != nullptr);
    if (!dx) TEST_MAIN_RESULT();
    const rhi::Caps& caps = dx->GetCaps();
    std::printf("  device: %s, %s, frames in flight %d\n", caps.deviceName.c_str(), caps.version.c_str(), caps.framesInFlight);
    CHECK(caps.backend == rhi::Backend::D3D12 && caps.needsBarriers && caps.instancing && caps.framesInFlight == 3);
    const char* shots = std::getenv("OKAY_SHOT_DIR");

    rhitest::RunDeviceChecks(*dx, "Direct3D 12", "rhi_d3d12", shots, &Settle);

    // ---- The PSO cache: the same description twice is one pipeline state object ----
    {
        rhi::ShaderHandle cs = dx->CreateShader(rhitest::ColorShader());
        rhi::PipelineDesc pd; pd.shader = cs; pd.layout.stride = sizeof(rhitest::ColorVertex);
        pd.layout.attributes = {rhi::VertexAttribute{0, rhi::VertexFormat::Float3, 0}, rhi::VertexAttribute{1, rhi::VertexFormat::UNorm8x4, 12}};
        const std::size_t before = rhi::D3D12PipelineStates(*dx);
        rhi::PipelineHandle a = dx->CreatePipeline(pd);
        const std::size_t afterOne = rhi::D3D12PipelineStates(*dx);
        rhi::PipelineHandle b = dx->CreatePipeline(pd);
        const std::size_t afterTwo = rhi::D3D12PipelineStates(*dx);
        pd.blend = rhi::BlendState::Alpha();
        rhi::PipelineHandle c = dx->CreatePipeline(pd);
        const std::size_t afterThree = rhi::D3D12PipelineStates(*dx);
        std::printf("  pipeline state objects: %zu, after one pipeline %zu, the same again %zu, a blended one %zu\n", before, afterOne, afterTwo, afterThree);
        CHECK(a && b && c && a != b);
        CHECK(afterOne == before + 1 && afterTwo == afterOne && afterThree == afterTwo + 1);
        dx->Destroy(a); dx->Destroy(b); dx->Destroy(c); dx->Destroy(cs);
        Settle(*dx);
        CHECK(dx->LiveResources() == 0);
    }

    // ---- Barriers: draw into A, sample A into B, draw into A again, sample again (one frame, one list each) ----
    {
        const int W = 32, H = 32;
        rhi::ShaderHandle ts = dx->CreateShader(rhitest::TexturedShader());
        rhi::PipelineDesc tp; tp.shader = ts; tp.layout.stride = sizeof(rhitest::TexVertex);
        tp.layout.attributes = {rhi::VertexAttribute{0, rhi::VertexFormat::Float3, 0}, rhi::VertexAttribute{1, rhi::VertexFormat::Float2, 12}};
        rhi::PipelineHandle pipe = dx->CreatePipeline(tp);
        const rhitest::TexVertex quad[6] = {{{-1, -1, 0}, {0, 0}}, {{1, -1, 0}, {1, 0}}, {{1, 1, 0}, {1, 1}},
                                            {{-1, -1, 0}, {0, 0}}, {{1, 1, 0}, {1, 1}}, {{-1, 1, 0}, {0, 1}}};
        rhi::BufferDesc bd; bd.size = sizeof(quad); bd.initialData = quad;
        rhi::BufferHandle vb = dx->CreateBuffer(bd);
        rhi::TextureDesc td; td.width = W; td.height = H; td.renderTarget = true;
        rhi::TextureHandle A = dx->CreateTexture(td), B = dx->CreateTexture(td);
        rhi::SamplerDesc sd; sd.minFilter = sd.magFilter = rhi::Filter::Nearest;
        rhi::SamplerHandle smp = dx->CreateSampler(sd);
        CHECK(ts && pipe && vb && A && B && smp);
        float u[20] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 1, 1, 1, 1};
        const float colours[2][4] = {{1, 0, 0, 1}, {0, 1, 0, 1}};
        const std::uint64_t t0 = dx->GetStats().transitions;
        rhi::CommandList cl;
        for (int round = 0; round < 2; ++round) {
            rhi::RenderPassDesc fill; fill.color = A; fill.colorLoad = rhi::LoadOp::Clear;
            for (int k = 0; k < 4; ++k) fill.clearColor[k] = colours[round][k];
            cl.BeginRenderPass(fill); cl.EndRenderPass();
            rhi::RenderPassDesc copy; copy.color = B; copy.colorLoad = rhi::LoadOp::Clear;
            cl.BeginRenderPass(copy);
            cl.SetPipeline(pipe); cl.SetVertexBuffer(vb); cl.SetTexture(0, A, smp); cl.SetUniforms(u, sizeof(u)); cl.Draw(6);
            cl.EndRenderPass();
            std::vector<std::uint8_t> out;
            CHECK(cl.Error().empty() && dx->Submit(cl) && dx->ReadTexture(B, out));
            if (out.size() == (std::size_t)W * H * 4) {
                const std::uint8_t* p = At(out, W, W / 2, H / 2);
                std::printf("  sampled render target, round %d: %d %d %d\n", round, p[0], p[1], p[2]);
                CHECK(Near(p, round == 0 ? 255 : 0, round == 0 ? 0 : 255, 0));
            }
            cl.Reset();
        }
        std::printf("  transitions recorded: %llu\n", (unsigned long long)(dx->GetStats().transitions - t0));
        CHECK(dx->GetStats().transitions - t0 >= 4);   // A: target -> read, B: target (once per list); the device turns them into barriers
        dx->Destroy(pipe); dx->Destroy(ts); dx->Destroy(vb); dx->Destroy(A); dx->Destroy(B); dx->Destroy(smp);
        Settle(*dx);
        CHECK(dx->LiveResources() == 0);
    }

    // ---- The frame ring ----
    {
        const int W = 48, H = 48, kFramesRun = 10;
        rhi::ShaderHandle cs = dx->CreateShader(rhitest::ColorShader());
        rhi::PipelineDesc pd; pd.shader = cs; pd.layout.stride = sizeof(rhitest::ColorVertex);
        pd.layout.attributes = {rhi::VertexAttribute{0, rhi::VertexFormat::Float3, 0}, rhi::VertexAttribute{1, rhi::VertexFormat::UNorm8x4, 12}};
        rhi::PipelineHandle pipe = dx->CreatePipeline(pd);
        rhi::BufferDesc bd; bd.size = 3 * sizeof(rhitest::ColorVertex); bd.dynamic = true;
        rhi::BufferHandle tri = dx->CreateBuffer(bd), other = dx->CreateBuffer(bd);
        rhi::TextureDesc td; td.width = W; td.height = H; td.renderTarget = true;
        rhi::TextureHandle target = dx->CreateTexture(td);
        CHECK(cs && pipe && tri && other && target);
        const float ident[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        auto colourOf = [](int f, std::uint8_t rgb[3]) { rgb[0] = (std::uint8_t)(20 * f + 10); rgb[1] = (std::uint8_t)(200 - 15 * f); rgb[2] = 77; };
        auto drawFrame = [&](rhi::BufferHandle vb) {
            rhi::CommandList cl;
            rhi::RenderPassDesc rp; rp.color = target; rp.colorLoad = rhi::LoadOp::Clear;
            cl.BeginRenderPass(rp); cl.SetPipeline(pipe); cl.SetVertexBuffer(vb); cl.SetUniforms(ident, 64); cl.Draw(3); cl.EndRenderPass();
            return dx->Submit(cl);
        };
        Settle(*dx);
        const rhi::Stats s0 = dx->GetStats();
        bool allOk = true;
        for (int f = 0; f < kFramesRun; ++f) {
            std::uint8_t rgb[3]; colourOf(f, rgb);
            rhitest::ColorVertex v[3]; Triangle(v, rgb);
            allOk = allOk && dx->UpdateBufferDiscard(tri, v, sizeof(v)) && drawFrame(tri);
            dx->EndFrame();
        }
        const rhi::Stats s1 = dx->GetStats();
        const std::uint64_t frameWaits = s1.frameWaits - s0.frameWaits, waits = s1.cpuWaits - s0.cpuWaits;
        std::printf("  frame ring: %d frames, %llu waits for a frame slot (at most %d allowed), %llu waits in all\n", kFramesRun,
                    (unsigned long long)frameWaits, kFramesRun - caps.framesInFlight, (unsigned long long)waits);
        CHECK(allOk);
        CHECK(frameWaits <= (std::uint64_t)(kFramesRun - caps.framesInFlight));
        CHECK(waits == frameWaits);   // nothing else waited: no per-frame full wait
        std::vector<std::uint8_t> out;
        CHECK(dx->ReadTexture(target, out));
        CHECK(dx->GetStats().cpuWaits - s1.cpuWaits <= 1);   // the read-back: one wait at most
        if (out.size() == (std::size_t)W * H * 4) {
            std::uint8_t want[3]; colourOf(kFramesRun - 1, want);
            const std::uint8_t* p = At(out, W, W / 2, H / 2);
            std::printf("  last frame's triangle: %d %d %d (want %d %d %d)\n", p[0], p[1], p[2], want[0], want[1], want[2]);
            CHECK(Near(p, want[0], want[1], want[2]));
            if (shots) rhitest::SaveUpright(std::string(shots) + "/rhi_d3d12_frames.png", out, W, H);
        }

        // A dynamic buffer left alone for longer than the ring: written once, then other frames reuse every slot's ring.
        std::uint8_t kept[3] = {33, 66, 199};
        rhitest::ColorVertex v[3]; Triangle(v, kept);
        CHECK(dx->UpdateBufferDiscard(tri, v, sizeof(v)) && drawFrame(tri));
        dx->EndFrame();
        for (int f = 0; f < 2 * caps.framesInFlight; ++f) {
            std::uint8_t rgb[3] = {(std::uint8_t)(f * 9), 1, 2};
            rhitest::ColorVertex o[3]; Triangle(o, rgb);
            CHECK(dx->UpdateBufferDiscard(other, o, sizeof(o)) && drawFrame(other));
            dx->EndFrame();
        }
        CHECK(drawFrame(tri));   // `tri` was not written since: its contents come from the device's own copy
        CHECK(dx->ReadTexture(target, out));
        if (out.size() == (std::size_t)W * H * 4) {
            const std::uint8_t* p = At(out, W, W / 2, H / 2);
            std::printf("  dynamic buffer unchanged for %d frames: %d %d %d (want 33 66 199)\n", 2 * caps.framesInFlight, p[0], p[1], p[2]);
            CHECK(Near(p, 33, 66, 199));
        }
        dx->Destroy(pipe); dx->Destroy(cs); dx->Destroy(tri); dx->Destroy(other); dx->Destroy(target);
        Settle(*dx);
        CHECK(dx->LiveResources() == 0);
    }

    dx.reset();
    TEST_MAIN_RESULT();
#endif
}
