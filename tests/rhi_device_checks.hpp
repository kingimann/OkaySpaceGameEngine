#pragma once
// The checks a GPU device of the RHI must pass against the Software device, shared by tests/test_rhi_d3d11.cpp (Direct3D 11 on
// WARP), tests/test_rhi_d3d12.cpp (Direct3D 12 on WARP) and tests/test_rhi_vulkan.cpp (Vulkan, where a driver is installed), with rhi_gl's tolerances (the scenes: tests/rhi_test_scene.hpp):
//   * upload and read-back, byte for byte
//   * the RHI test scene (triangle, indexed cube with depth and culling, textured quad, blending) against Software
//   * instancing: one DrawInstanced / DrawIndexedInstanced equals n separate draws exactly; against Software
//   * particles (rhi::ParticlePass): one instanced draw per batch equals one draw per particle exactly; against Software,
//     which includes the depth test (the blue puff behind the wall stays hidden)
//   * the post chain (rhi::PostChain, RunPostChecks): every effect alone and all together against Software
// Include after test_framework.hpp (the checks use CHECK).
#include "rhi_test_scene.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace rhitest {

inline void DiffLine(const char* what, const Diff& d, std::size_t pixels) {
    std::printf("  %s: max %d, mean %.3f, pixels over the limit %d of %zu\n", what, d.maxDiff, d.mean, d.over, pixels);
}

/// The post chain (rhi::PostChain) on `dev` against the Software device, one case per effect and all together
/// (PostCases, on PostInputs' frame). The two run the same OkayShader programs (GLSL / HLSL against the CPU program):
/// they may differ by sampling and storage rounding (8-bit and half-float targets), and a threshold (an occluder, an
/// edge) may tip the other way on a few pixels.
inline void RunPostChecks(rhi::Device& dev, const char* api, const char* prefix, const char* shots, void (*settle)(rhi::Device&)) {
    auto sw = rhi::CreateSoftwareDevice();
    const int W = 96, H = 64;
    std::vector<std::uint8_t> plain;   // every effect must change the picture (else the comparison proves nothing)
    for (const PostCase& pc : PostCases()) {
        std::vector<std::uint8_t> a, ref; std::string err;
        const bool ran = RunPost(dev, W, H, pc.hdr, pc.s, a, &err);
        if (!ran) std::printf("  %s post %s: %s\n", api, pc.name, err.c_str());
        CHECK(ran);
        if (std::string(pc.name) == "plain") plain = a;
        else if (!pc.hdr) CHECK(Compare(a, plain, 2).over > W * H / 100);
        CHECK(RunPost(*sw, W, H, pc.hdr, pc.s, ref, &err));
        const Diff d = ComparePremultiplied(a, ref, 4);   // as seen: colour x coverage (see ComparePremultiplied)
        DiffLine((std::string("post ") + pc.name + ": " + api + " vs Software, premultiplied (limit 4)").c_str(), d, (std::size_t)W * H);
        CHECK(d.mean < 1.0);
        CHECK(d.over <= W * H / 100);   // at most 1% of the pixels past 4 / 255
        if (shots) {
            const std::string P = std::string(shots) + "/" + prefix + "_post_" + pc.name;
            SaveUpright(P + ".png", a, W, H); SaveUpright(P + "_software_ref.png", ref, W, H);
        }
    }
    if (settle) settle(dev);
    CHECK(dev.LiveResources() == 0 && sw->LiveResources() == 0);
}

/// Run every check on `dev` (named `api` in the output, e.g. "Direct3D 12"; pictures `<prefix>*.png` go to `shots` when set).
/// `settle` (may be null) is called before each leak check: a device that keeps destroyed resources for frames in flight ends
/// its frames there (EndFrame) so LiveResources can reach 0.
inline void RunDeviceChecks(rhi::Device& dev, const char* api, const char* prefix, const char* shots, void (*settle)(rhi::Device&)) {
    auto sw = rhi::CreateSoftwareDevice();
    const std::string P = shots ? std::string(shots) + "/" + prefix : std::string();
    auto line = [&](const std::string& what, const Diff& d, std::size_t px) { DiffLine(what.c_str(), d, px); };

    // ---- Upload and read back ----
    CHECK(UploadReadsBack(dev, settle));

    // ---- The test scene on both devices ----
    {
        const int W = 128, H = 128;
        std::vector<std::uint8_t> a, s; std::string err;
        CHECK(DrawTestScene(dev, W, H, a, &err));
        if (!err.empty()) std::printf("  %s scene: %s\n", api, err.c_str());
        CHECK(DrawTestScene(*sw, W, H, s, &err));
        if (settle) settle(dev);
        CHECK(dev.LiveResources() == 0);
        const Diff d = Compare(a, s, 8);
        line(std::string("scene ") + api + " vs Software (limit 8)", d, (std::size_t)W * H);
        CHECK(d.mean < 1.0);
        CHECK(d.over <= W * H / 50);   // only triangle edges may differ (2%)
        if (shots) { SaveUpright(P + ".png", a, W, H); SaveUpright(P + "_software_ref.png", s, W, H); }
    }

    // ---- Instanced draws: one DrawInstanced against n separate draws and against Software ----
    {
        const int W = 96, H = 64, N = 9;
        for (int indexed = 0; indexed < 2; ++indexed) {
            std::vector<std::uint8_t> one, sep, ref; std::string err;
            const rhi::Stats s0 = dev.GetStats();
            CHECK(DrawInstancedScene(dev, W, H, N, true, indexed != 0, one, &err));
            if (!err.empty()) std::printf("  %s instanced: %s\n", api, err.c_str());
            const rhi::Stats s1 = dev.GetStats();
            CHECK(s1.instances - s0.instances == (std::uint64_t)N);
            CHECK(s1.draws - s0.draws == 1);
            CHECK(DrawInstancedScene(dev, W, H, N, false, indexed != 0, sep, &err));
            const Diff exact = Compare(one, sep, 0);
            line(std::string(indexed ? "indexed instanced" : "instanced") + " vs separate draws, " + api + " (exact)", exact, (std::size_t)W * H);
            CHECK(!one.empty() && exact.over == 0);
            CHECK(DrawInstancedScene(*sw, W, H, N, true, indexed != 0, ref, &err));
            const Diff d = Compare(one, ref, 2);
            line(std::string("instanced ") + api + " vs Software (limit 2)", d, (std::size_t)W * H);
            CHECK(d.over <= W * H / 50 && d.mean < 1.0);   // only quad edges may differ
            if (shots && !indexed) SaveUpright(P + "_instanced.png", one, W, H);
        }
        if (settle) settle(dev);
        CHECK(dev.LiveResources() == 0);
    }

    // ---- Particles (rhi::ParticlePass): the device against Software, instanced against one draw per particle ----
    {
        const ParticleScene sc;
        std::vector<std::uint8_t> one, each, ref; std::string err; std::size_t batches = 0;
        const rhi::Stats s0 = dev.GetStats();
        CHECK(DrawParticleScene(dev, sc, true, one, &err, &batches));
        if (!err.empty()) std::printf("  %s particles: %s\n", api, err.c_str());
        const rhi::Stats s1 = dev.GetStats();
        CHECK(s1.draws - s0.draws == 1 + batches);   // the wall, then one instanced draw per batch
        CHECK(s1.uploads - s0.uploads >= 1);
        CHECK(DrawParticleScene(dev, sc, false, each, &err));
        const Diff same = Compare(one, each, 0);
        line(std::string("particles: one instanced draw per batch vs one draw per particle, ") + api + " (exact)", same, (std::size_t)sc.W * sc.H);
        CHECK(!one.empty() && same.over == 0);
        CHECK(DrawParticleScene(*sw, sc, true, ref, &err));
        const Diff d = Compare(one, ref, 3);
        line(std::string("particles: ") + api + " vs Software (limit 3)", d, (std::size_t)sc.W * sc.H);
        CHECK(d.over <= sc.W * sc.H / 50 && d.mean < 1.0);   // quad edges and sampling may differ a little
        // The depth test: the blue puff sits behind the wall, so at its centre the picture is the wall's colour.
        if (one.size() == (std::size_t)sc.W * sc.H * 4) {
            float x = 0, y = 0;
            sc.Project(sc.puffs[2].pos, x, y);
            const std::uint8_t* p = &one[((std::size_t)(int)y * sc.W + (std::size_t)(int)x) * 4];
            std::printf("  hidden puff's centre: %d %d %d (wall %d %d %d)\n", p[0], p[1], p[2], sc.wall[0], sc.wall[1], sc.wall[2]);
            for (int k = 0; k < 3; ++k) CHECK(std::abs((int)p[k] - (int)sc.wall[k]) <= 1);
        }
        if (shots) SaveUpright(P + "_particles.png", one, sc.W, sc.H);
        if (settle) settle(dev);
        CHECK(dev.LiveResources() == 0 && sw->LiveResources() == 0);
    }

    RunPostChecks(dev, api, prefix, shots, settle);
}


// ---- Devices that run frames ahead and record barriers (Direct3D 12, Vulkan) ----

/// Ends framesInFlight frames, so resources destroyed before are really freed (Device::Destroy keeps them that long).
inline void SettleFrames(rhi::Device& d) { for (int i = 0; i < d.GetCaps().framesInFlight; ++i) d.EndFrame(); }
/// The RGBA8 pixel at (x, y) (rows bottom-up) of a read-back.
inline const std::uint8_t* PixelAt(const std::vector<std::uint8_t>& px, int w, int x, int y) { return &px[((std::size_t)y * w + x) * 4]; }
inline bool NearRgb(const std::uint8_t* p, int r, int g, int b, int tol = 1) {
    return std::abs(p[0] - r) <= tol && std::abs(p[1] - g) <= tol && std::abs(p[2] - b) <= tol;
}
/// A triangle covering the middle of the target, all three corners `rgb`.
inline void ColorTriangle(ColorVertex v[3], const std::uint8_t rgb[3]) {
    const float pos[3][3] = {{-0.8f, -0.8f, 0}, {0.8f, -0.8f, 0}, {0.0f, 0.8f, 0}};
    for (int i = 0; i < 3; ++i) {
        for (int k = 0; k < 3; ++k) v[i].p[k] = pos[i][k];
        v[i].c[0] = rgb[0]; v[i].c[1] = rgb[1]; v[i].c[2] = rgb[2]; v[i].c[3] = 255;
    }
}

/// The checks of a device with framesInFlight > 1 and real barriers, shared by rhi_d3d12 and rhi_vulkan:
///   * the pipeline cache: two pipelines with the same description share one device pipeline (`pipelineCount` counts them)
///   * barriers: a texture drawn into, sampled, drawn into again and sampled again (render target -> shader read -> render
///     target), each picture right
///   * the frame ring: 10 frames with a dynamic vertex buffer rewritten each frame; the CPU waits for a frame slot at most
///     frames - ring size times and never for anything else; the last frame's picture right; one wait for the read-back
///   * a dynamic buffer not rewritten for longer than the ring still draws its contents
inline void RunExplicitDeviceChecks(rhi::Device& dx, const char* prefix, const char* shots, std::size_t (*pipelineCount)(rhi::Device&)) {
    const rhi::Caps& caps = dx.GetCaps();
    // ---- The pipeline cache: the same description twice is one device pipeline ----
    {
        rhi::ShaderHandle cs = dx.CreateShader(ColorShader());
        rhi::PipelineDesc pd; pd.shader = cs; pd.layout.stride = sizeof(ColorVertex);
        pd.layout.attributes = {rhi::VertexAttribute{0, rhi::VertexFormat::Float3, 0}, rhi::VertexAttribute{1, rhi::VertexFormat::UNorm8x4, 12}};
        const std::size_t before = pipelineCount(dx);
        rhi::PipelineHandle a = dx.CreatePipeline(pd);
        const std::size_t afterOne = pipelineCount(dx);
        rhi::PipelineHandle b = dx.CreatePipeline(pd);
        const std::size_t afterTwo = pipelineCount(dx);
        pd.blend = rhi::BlendState::Alpha();
        rhi::PipelineHandle c = dx.CreatePipeline(pd);
        const std::size_t afterThree = pipelineCount(dx);
        std::printf("  device pipelines: %zu, after one pipeline %zu, the same again %zu, a blended one %zu\n", before, afterOne, afterTwo, afterThree);
        CHECK(a && b && c && a != b);
        CHECK(afterOne == before + 1 && afterTwo == afterOne && afterThree == afterTwo + 1);
        dx.Destroy(a); dx.Destroy(b); dx.Destroy(c); dx.Destroy(cs);
        SettleFrames(dx);
        CHECK(dx.LiveResources() == 0);
    }

    // ---- Barriers: draw into A, sample A into B, draw into A again, sample again (one frame, one list each) ----
    {
        const int W = 32, H = 32;
        rhi::ShaderHandle ts = dx.CreateShader(TexturedShader());
        rhi::PipelineDesc tp; tp.shader = ts; tp.layout.stride = sizeof(TexVertex);
        tp.layout.attributes = {rhi::VertexAttribute{0, rhi::VertexFormat::Float3, 0}, rhi::VertexAttribute{1, rhi::VertexFormat::Float2, 12}};
        rhi::PipelineHandle pipe = dx.CreatePipeline(tp);
        const TexVertex quad[6] = {{{-1, -1, 0}, {0, 0}}, {{1, -1, 0}, {1, 0}}, {{1, 1, 0}, {1, 1}},
                                            {{-1, -1, 0}, {0, 0}}, {{1, 1, 0}, {1, 1}}, {{-1, 1, 0}, {0, 1}}};
        rhi::BufferDesc bd; bd.size = sizeof(quad); bd.initialData = quad;
        rhi::BufferHandle vb = dx.CreateBuffer(bd);
        rhi::TextureDesc td; td.width = W; td.height = H; td.renderTarget = true;
        rhi::TextureHandle A = dx.CreateTexture(td), B = dx.CreateTexture(td);
        rhi::SamplerDesc sd; sd.minFilter = sd.magFilter = rhi::Filter::Nearest;
        rhi::SamplerHandle smp = dx.CreateSampler(sd);
        CHECK(ts && pipe && vb && A && B && smp);
        float u[20] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 1, 1, 1, 1};
        const float colours[2][4] = {{1, 0, 0, 1}, {0, 1, 0, 1}};
        const std::uint64_t t0 = dx.GetStats().transitions;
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
            CHECK(cl.Error().empty() && dx.Submit(cl) && dx.ReadTexture(B, out));
            if (out.size() == (std::size_t)W * H * 4) {
                const std::uint8_t* p = PixelAt(out, W, W / 2, H / 2);
                std::printf("  sampled render target, round %d: %d %d %d\n", round, p[0], p[1], p[2]);
                CHECK(NearRgb(p, round == 0 ? 255 : 0, round == 0 ? 0 : 255, 0));
            }
            cl.Reset();
        }
        std::printf("  transitions recorded: %llu\n", (unsigned long long)(dx.GetStats().transitions - t0));
        CHECK(dx.GetStats().transitions - t0 >= 4);   // A: target -> read, B: target (once per list); the device turns them into barriers
        dx.Destroy(pipe); dx.Destroy(ts); dx.Destroy(vb); dx.Destroy(A); dx.Destroy(B); dx.Destroy(smp);
        SettleFrames(dx);
        CHECK(dx.LiveResources() == 0);
    }

    // ---- The frame ring ----
    {
        const int W = 48, H = 48, kFramesRun = 10;
        rhi::ShaderHandle cs = dx.CreateShader(ColorShader());
        rhi::PipelineDesc pd; pd.shader = cs; pd.layout.stride = sizeof(ColorVertex);
        pd.layout.attributes = {rhi::VertexAttribute{0, rhi::VertexFormat::Float3, 0}, rhi::VertexAttribute{1, rhi::VertexFormat::UNorm8x4, 12}};
        rhi::PipelineHandle pipe = dx.CreatePipeline(pd);
        rhi::BufferDesc bd; bd.size = 3 * sizeof(ColorVertex); bd.dynamic = true;
        rhi::BufferHandle tri = dx.CreateBuffer(bd), other = dx.CreateBuffer(bd);
        rhi::TextureDesc td; td.width = W; td.height = H; td.renderTarget = true;
        rhi::TextureHandle target = dx.CreateTexture(td);
        CHECK(cs && pipe && tri && other && target);
        const float ident[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        auto colourOf = [](int f, std::uint8_t rgb[3]) { rgb[0] = (std::uint8_t)(20 * f + 10); rgb[1] = (std::uint8_t)(200 - 15 * f); rgb[2] = 77; };
        auto drawFrame = [&](rhi::BufferHandle vb) {
            rhi::CommandList cl;
            rhi::RenderPassDesc rp; rp.color = target; rp.colorLoad = rhi::LoadOp::Clear;
            cl.BeginRenderPass(rp); cl.SetPipeline(pipe); cl.SetVertexBuffer(vb); cl.SetUniforms(ident, 64); cl.Draw(3); cl.EndRenderPass();
            return dx.Submit(cl);
        };
        SettleFrames(dx);
        const rhi::Stats s0 = dx.GetStats();
        bool allOk = true;
        for (int f = 0; f < kFramesRun; ++f) {
            std::uint8_t rgb[3]; colourOf(f, rgb);
            ColorVertex v[3]; ColorTriangle(v, rgb);
            allOk = allOk && dx.UpdateBufferDiscard(tri, v, sizeof(v)) && drawFrame(tri);
            dx.EndFrame();
        }
        const rhi::Stats s1 = dx.GetStats();
        const std::uint64_t frameWaits = s1.frameWaits - s0.frameWaits, waits = s1.cpuWaits - s0.cpuWaits;
        std::printf("  frame ring: %d frames, %llu waits for a frame slot (at most %d allowed), %llu waits in all\n", kFramesRun,
                    (unsigned long long)frameWaits, kFramesRun - caps.framesInFlight, (unsigned long long)waits);
        CHECK(allOk);
        CHECK(frameWaits <= (std::uint64_t)(kFramesRun - caps.framesInFlight));
        CHECK(waits == frameWaits);   // nothing else waited: no per-frame full wait
        std::vector<std::uint8_t> out;
        CHECK(dx.ReadTexture(target, out));
        CHECK(dx.GetStats().cpuWaits - s1.cpuWaits <= 1);   // the read-back: one wait at most
        if (out.size() == (std::size_t)W * H * 4) {
            std::uint8_t want[3]; colourOf(kFramesRun - 1, want);
            const std::uint8_t* p = PixelAt(out, W, W / 2, H / 2);
            std::printf("  last frame's triangle: %d %d %d (want %d %d %d)\n", p[0], p[1], p[2], want[0], want[1], want[2]);
            CHECK(NearRgb(p, want[0], want[1], want[2]));
            if (shots) SaveUpright(std::string(shots) + "/" + prefix + "_frames.png", out, W, H);
        }

        // A dynamic buffer left alone for longer than the ring: written once, then other frames reuse every slot's ring.
        std::uint8_t kept[3] = {33, 66, 199};
        ColorVertex v[3]; ColorTriangle(v, kept);
        CHECK(dx.UpdateBufferDiscard(tri, v, sizeof(v)) && drawFrame(tri));
        dx.EndFrame();
        for (int f = 0; f < 2 * caps.framesInFlight; ++f) {
            std::uint8_t rgb[3] = {(std::uint8_t)(f * 9), 1, 2};
            ColorVertex o[3]; ColorTriangle(o, rgb);
            CHECK(dx.UpdateBufferDiscard(other, o, sizeof(o)) && drawFrame(other));
            dx.EndFrame();
        }
        CHECK(drawFrame(tri));   // `tri` was not written since: its contents come from the device's own copy
        CHECK(dx.ReadTexture(target, out));
        if (out.size() == (std::size_t)W * H * 4) {
            const std::uint8_t* p = PixelAt(out, W, W / 2, H / 2);
            std::printf("  dynamic buffer unchanged for %d frames: %d %d %d (want 33 66 199)\n", 2 * caps.framesInFlight, p[0], p[1], p[2]);
            CHECK(NearRgb(p, 33, 66, 199));
        }
        dx.Destroy(pipe); dx.Destroy(cs); dx.Destroy(tri); dx.Destroy(other); dx.Destroy(target);
        SettleFrames(dx);
        CHECK(dx.LiveResources() == 0);
    }

}

} // namespace rhitest
