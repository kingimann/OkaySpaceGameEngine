// The RHI (rendering hardware interface, docs/rendering/rhi.md) on its Software backend, headless:
// device and capabilities, buffer and texture upload and read-back, shader layout checks, command
// list recording, validation and state transitions, the rasterization rules (every pixel of a tiled
// surface drawn exactly once, exact coverage of a triangle), blending, write masks, depth, culling,
// indexed draws, the OkayShader surface path, the bloom pass, the post chain, resource lifetime, the Direct3D 11 HLSL rules
// (as text: that backend runs only on Windows) and the test scene
// against its expected picture (tests/golden/rhi/software_scene.png).
//   OKAY_RHI_WRITE_GOLDEN=1   rewrite the expected picture (then review and commit it)
//   OKAY_RHI_STAGES_WRITE=1   rewrite platform/xbox_uwp/shaders/rhi_stages.txt, the RHI shader stages of the Xbox shader bundle
//                             (generated from the engine's RHI programs; this test fails while the committed file is stale)
//   OKAY_SHOT_DIR=<folder>    also save the scene as rhi_software.png there
#include "test_framework.hpp"
#include "rhi_test_scene.hpp"
#include "okay/Render/RHI/BloomPass.hpp"
#include "okay/Render/RHI/PostChain.hpp"
#include "okay/Render/RHI/PixelBlit.hpp"
#include "okay/Render/D3D11OverlayHlsl.hpp"   // the renderer's bundle text (the Xbox bundle's identity)
#include "okay/Render/ShaderBundle.hpp"
#include <fstream>
#include <iterator>
#include <map>
#include "okay/Render/RHI/SurfaceShader.hpp"
#include "okay/Render/RHI/ParticlePass.hpp"
#include "okay/Components/ParticleSystem.hpp"
#include "okay/Scene/Scene.hpp"
#include "okay/Scene/GameObject.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

using namespace okay;
using namespace okay::rhi;

namespace {

// A fullscreen pipeline whose fragment writes the uniform colour (vec4 at 0).
void PosVert(const float (*a)[4], const void*, const void*, float clip[4], float*) {
    clip[0] = a[0][0]; clip[1] = a[0][1]; clip[2] = a[0][2]; clip[3] = 1.0f;
}
bool UniformColorFrag(const float*, const FragmentContext& ctx, float out[4]) {
    std::memcpy(out, ctx.uniforms, 16);
    return true;
}
ShaderDesc UniformColorShader() {
    ShaderDesc d;
    d.debugName = "uniform colour";
    d.attributes = {"aPos"};
    d.uniforms = {UniformField{"uColor", UniformType::Vec4, 0}};
    d.uniformBytes = 16;
    d.glslVertex = "#version 120\nattribute vec3 aPos; void main(){ gl_Position = vec4(aPos, 1.0); }\n";
    d.glslFragment = "#version 120\nuniform vec4 uColor; void main(){ gl_FragColor = uColor; }\n";
    d.cpuVertex = &PosVert; d.cpuFragment = &UniformColorFrag;
    return d;
}

struct Fixture {
    std::unique_ptr<Device> dev = CreateSoftwareDevice();
    ShaderHandle sh;
    Fixture() { sh = dev->CreateShader(UniformColorShader()); }
    PipelineHandle Pipe(BlendState b = {}, DepthState d = {}, CullMode c = CullMode::None) {
        PipelineDesc pd; pd.shader = sh; pd.blend = b; pd.depth = d; pd.cull = c;
        pd.layout.stride = 12; pd.layout.attributes = {VertexAttribute{0, VertexFormat::Float3, 0}};
        return dev->CreatePipeline(pd);
    }
    BufferHandle Verts(const std::vector<float>& v) {
        BufferDesc bd; bd.size = v.size() * 4; bd.initialData = v.data(); return dev->CreateBuffer(bd);
    }
    TextureHandle Target(int w, int h, Format f = Format::RGBA8) {
        TextureDesc td; td.width = w; td.height = h; td.format = f; td.renderTarget = true; return dev->CreateTexture(td);
    }
};

std::vector<float> Quad(float x0, float y0, float x1, float y1, float z = 0.0f) {   // counter-clockwise
    return {x0, y0, z, x1, y0, z, x1, y1, z, x0, y0, z, x1, y1, z, x0, y1, z};
}

// A device that makes handles and counts them but draws nothing: for the rules every backend shares
// (deferred destruction when the CPU runs ahead; the HLSL rules the Direct3D 11 backend enforces).
struct StandInDevice : Device {
    Caps caps; std::size_t live = 0; bool checkHlsl = false; std::vector<ShaderDesc> shaders;
    const Caps& GetCaps() const override { return caps; }
    BufferHandle CreateBuffer(const BufferDesc&) override { ++live; return BufferHandle{NextId()}; }
    TextureHandle CreateTexture(const TextureDesc&) override { ++live; return TextureHandle{NextId()}; }
    SamplerHandle CreateSampler(const SamplerDesc&) override { ++live; return SamplerHandle{NextId()}; }
    ShaderHandle CreateShader(const ShaderDesc& sd) override {
        if (checkHlsl && !ValidateHlslDesc(sd).empty()) return {};
        shaders.push_back(sd); ++live; return ShaderHandle{NextId()};
    }
    PipelineHandle CreatePipeline(const PipelineDesc&) override { ++live; return PipelineHandle{NextId()}; }
    SwapChainHandle CreateSwapChain(int, int) override { return {}; }
    bool UpdateBuffer(BufferHandle, std::size_t, const void*, std::size_t) override { return false; }
    bool UpdateTexture(TextureHandle, const void*) override { return false; }
    bool ReadTexture(TextureHandle, std::vector<std::uint8_t>&) override { return false; }
    bool TextureSize(TextureHandle, int&, int&) const override { return false; }
    TextureHandle BackBuffer(SwapChainHandle) override { return {}; }
    bool ResizeSwapChain(SwapChainHandle, int, int) override { return false; }
    bool Present(SwapChainHandle) override { return false; }
    bool Submit(const CommandList& l) override { return l.Error().empty(); }
    std::size_t LiveResources() const override { return live; }
    void Release(Kind, std::uint32_t) override { --live; }
};

// One run of the post chain on a frame given as RGBA8 bytes (rows bottom first) and a flat packed depth image.
bool PostOnFrame(Device& dev, int W, int H, const std::vector<std::uint8_t>& frame, float flatDepth, const PostChainSettings& s,
                 std::vector<std::uint8_t>& out, PostChain* keep = nullptr) {
    const int dw = W / 2, dh = H / 2;
    std::vector<std::uint8_t> d((std::size_t)dw * dh * 4, 0);
    const float sc = flatDepth * 255.0f, hi = std::floor(sc);
    for (std::size_t i = 0; i < d.size(); i += 4) { d[i] = (std::uint8_t)hi; d[i + 1] = (std::uint8_t)std::floor((sc - hi) * 255.0f + 0.5f); d[i + 3] = 255; }
    TextureDesc fd; fd.width = W; fd.height = H; fd.renderTarget = true; fd.initialData = frame.data();
    TextureDesc dd; dd.width = dw; dd.height = dh; dd.initialData = d.data();
    TextureDesc od; od.width = W; od.height = H; od.renderTarget = true;
    PostFrame pf; pf.w = W; pf.h = H; pf.dw = dw; pf.dh = dh;
    pf.frame = dev.CreateTexture(fd); pf.depth = dev.CreateTexture(dd); pf.out = dev.CreateTexture(od);
    PostChain local;
    PostChain& chain = keep ? *keep : local;
    const bool ok = pf.frame && pf.depth && pf.out && (chain.Ready() || chain.Init(dev)) && chain.Apply(pf, s) && dev.ReadTexture(pf.out, out);
    dev.Destroy(pf.frame); dev.Destroy(pf.depth); dev.Destroy(pf.out);
    return ok;
}

} // namespace

int main() {
    RUN_SUITE("rhi");

    // ---- Device and capabilities ----
    {
        auto dev = CreateSoftwareDevice();
        CHECK(dev != nullptr);
        const Caps& c = dev->GetCaps();
        CHECK(c.backend == Backend::Software);
        CHECK(std::string(BackendName(c.backend)) == "Software");
        CHECK(c.maxTextureSize >= 4096);
        CHECK(c.floatRenderTargets && c.depthTextures && c.indexU32 && c.drawBaseVertex);
        CHECK(!c.needsBarriers && c.framesInFlight == 1);
        CHECK(dev->LiveResources() == 0);
    }

    // ---- Buffers and textures: upload and read back ----
    {
        auto dev = CreateSoftwareDevice();
        std::uint8_t px[3 * 2 * 4];
        for (int i = 0; i < 24; ++i) px[i] = (std::uint8_t)(i * 10 + 3);
        TextureDesc td; td.width = 3; td.height = 2; td.initialData = px;
        TextureHandle t = dev->CreateTexture(td);
        std::vector<std::uint8_t> back;
        CHECK(t && dev->ReadTexture(t, back) && back.size() == 24 && std::memcmp(back.data(), px, 24) == 0);
        int w = 0, h = 0; CHECK(dev->TextureSize(t, w, h) && w == 3 && h == 2);
        px[5] = 99; CHECK(dev->UpdateTexture(t, px) && dev->ReadTexture(t, back) && back[5] == 99);
        // RGBA16F keeps half-precision values: 1/3 becomes 0.333251953125; RGBA32F keeps it exactly.
        const float f[4] = {1.0f / 3.0f, 1000.7f, -2.5f, 1e-6f};
        td = TextureDesc{}; td.width = 1; td.height = 1; td.format = Format::RGBA16F; td.initialData = f;
        TextureHandle th = dev->CreateTexture(td);
        float r[4];
        CHECK(dev->ReadTexture(th, back) && back.size() == 16);
        std::memcpy(r, back.data(), 16);
        CHECK(r[0] == 0.333251953125f && r[1] == 1000.5f && r[2] == -2.5f);
        CHECK(std::fabs(r[3] - 1e-6f) < 6e-8f && r[3] != 1e-6f);   // a subnormal half
        td.format = Format::RGBA32F; TextureHandle tf = dev->CreateTexture(td);
        CHECK(dev->ReadTexture(tf, back)); std::memcpy(r, back.data(), 16); CHECK(r[0] == 1.0f / 3.0f);
        const std::uint16_t idx[4] = {1, 2, 3, 4};
        BufferDesc bd; bd.usage = BufferUsage::Index; bd.size = 8; bd.initialData = idx;
        BufferHandle b = dev->CreateBuffer(bd);
        CHECK(b && dev->UpdateBuffer(b, 2, idx, 4) && !dev->UpdateBuffer(b, 6, idx, 4));
        bd.size = 0; CHECK(!dev->CreateBuffer(bd));
        td.width = 0; CHECK(!dev->CreateTexture(td));
        CHECK(dev->LiveResources() == 4);
        dev->Destroy(t); dev->Destroy(th); dev->Destroy(tf); dev->Destroy(b);
        CHECK(dev->LiveResources() == 0);
    }

    // ---- Shader descriptions: layout rules every backend shares ----
    {
        ShaderDesc d = UniformColorShader();
        CHECK(ValidateShaderDesc(d).empty());
        d.uniforms = {UniformField{"a", UniformType::Vec3, 8}}; d.uniformBytes = 32;
        CHECK(ValidateShaderDesc(d).find("16-byte") != std::string::npos);
        d.uniforms = {UniformField{"m", UniformType::Mat4, 4}}; d.uniformBytes = 80;
        CHECK(!ValidateShaderDesc(d).empty());
        d.uniforms = {UniformField{"a", UniformType::Vec4, 0}, UniformField{"b", UniformType::Float, 12}}; d.uniformBytes = 16;
        CHECK(ValidateShaderDesc(d).find("overlaps") != std::string::npos);
        d.uniforms = {UniformField{"a", UniformType::Vec4, 16}}; d.uniformBytes = 16;
        CHECK(ValidateShaderDesc(d).find("past") != std::string::npos);
        auto dev = CreateSoftwareDevice();
        ShaderDesc noCpu = UniformColorShader(); noCpu.cpuFragment = nullptr;
        CHECK(!dev->CreateShader(noCpu) && !dev->LastError().empty());
        // Pipeline layouts: attributes inside the stride, each location once.
        ShaderHandle ok = dev->CreateShader(UniformColorShader());
        PipelineDesc pd; pd.shader = ok; pd.layout.stride = 12; pd.layout.attributes = {VertexAttribute{0, VertexFormat::Float3, 0}};
        CHECK(ValidatePipelineDesc(pd).empty() && dev->CreatePipeline(pd));
        pd.layout.attributes = {VertexAttribute{0, VertexFormat::Float3, 4}};
        CHECK(!ValidatePipelineDesc(pd).empty() && !dev->CreatePipeline(pd));
        pd.layout.stride = 16; pd.layout.attributes = {VertexAttribute{1, VertexFormat::Float2, 0}, VertexAttribute{1, VertexFormat::UNorm8x4, 8}};
        CHECK(ValidatePipelineDesc(pd).find("twice") != std::string::npos);
        pd.layout.attributes = {VertexAttribute{kMaxAttributes, VertexFormat::Float1, 0}};
        CHECK(!ValidatePipelineDesc(pd).empty());
        pd.layout.attributes.clear(); pd.shader = ShaderHandle{12345};
        CHECK(!dev->CreatePipeline(pd));   // unknown shader
    }

    // ---- Command lists: validation, uniform memory and state transitions ----
    {
        Fixture fx;
        TextureHandle a = fx.Target(8, 8), b = fx.Target(8, 8);
        PipelineHandle p = fx.Pipe();
        SamplerHandle s = fx.dev->CreateSampler(SamplerDesc{});
        CommandList cl;
        cl.Draw(3); CHECK(cl.Error().find("outside") != std::string::npos);
        CHECK(!fx.dev->Submit(cl));
        cl.Reset(); RenderPassDesc rp; rp.color = a; cl.BeginRenderPass(rp); cl.Draw(3);
        CHECK(cl.Error().find("pipeline") != std::string::npos);
        cl.Reset(); cl.BeginRenderPass(rp); cl.SetTexture(0, a, s);
        CHECK(cl.Error().find("feedback") != std::string::npos);
        cl.Reset(); cl.BeginRenderPass(rp); cl.BeginRenderPass(rp); CHECK(!cl.Error().empty());
        cl.Reset(); cl.EndRenderPass(); CHECK(!cl.Error().empty());
        // Draw into A, then read A while drawing B: A goes RenderTarget -> ShaderRead, and that
        // transition is placed before the second pass begins (explicit APIs cannot change states inside a pass).
        cl.Reset();
        const float red[4] = {1, 0, 0, 1};
        cl.BeginRenderPass(rp); cl.SetPipeline(p); cl.SetUniforms(red, 16); cl.EndRenderPass();
        RenderPassDesc rp2; rp2.color = b;
        cl.BeginRenderPass(rp2); cl.SetPipeline(p); cl.SetTexture(0, a, s); cl.SetUniforms(red, 3); cl.EndRenderPass();
        CHECK(cl.Error().empty());
        const auto tr = cl.Transitions();
        CHECK(tr.size() == 3);
        if (tr.size() == 3) {
            CHECK(tr[0].first == a.id && tr[0].second == ResourceState::RenderTarget);
            CHECK(tr[1].first == b.id && tr[1].second == ResourceState::RenderTarget);
            CHECK(tr[2].first == a.id && tr[2].second == ResourceState::ShaderRead);
        }
        const auto& cmds = cl.Commands();
        std::size_t secondBegin = 0, lastTransition = 0; int begins = 0;
        for (std::size_t i = 0; i < cmds.size(); ++i) {
            if (cmds[i].op == CommandList::Op::BeginPass && ++begins == 2) secondBegin = i;
            if (cmds[i].op == CommandList::Op::Transition) lastTransition = i;
        }
        CHECK(lastTransition < secondBegin);
        CHECK(cl.UniformBytesUsed() == 16 + 3);   // two blocks, the second 16-byte aligned
        CHECK(fx.dev->Submit(cl));
        CHECK(fx.dev->GetStats().transitions == 3 && fx.dev->GetStats().passes == 2);
    }

    // ---- Rasterization rules ----
    {
        // A surface tiled by many triangles (and a full-screen quad), drawn with additive blending:
        // every pixel must be drawn exactly once (no gaps, nothing counted twice on shared edges).
        Fixture fx;
        const int W = 37, H = 23;
        TextureHandle t = fx.Target(W, H);
        PipelineHandle add = fx.Pipe(BlendState::Additive());
        std::vector<float> grid;
        const int NX = 7, NY = 5;
        for (int j = 0; j < NY; ++j)
            for (int i = 0; i < NX; ++i) {
                auto q = Quad(-1 + 2.0f * i / NX, -1 + 2.0f * j / NY, -1 + 2.0f * (i + 1) / NX, -1 + 2.0f * (j + 1) / NY);
                if ((i + j) & 1) { std::swap(q[3], q[6]); std::swap(q[4], q[7]); std::swap(q[12], q[15]); std::swap(q[13], q[16]); }   // mixed windings
                grid.insert(grid.end(), q.begin(), q.end());
            }
        BufferHandle vb = fx.Verts(grid), full = fx.Verts(Quad(-1, -1, 1, 1));
        const float one[4] = {10 / 255.0f, 20 / 255.0f, 30 / 255.0f, 40 / 255.0f};
        CommandList cl; RenderPassDesc rp; rp.color = t; rp.colorLoad = LoadOp::Clear;
        cl.BeginRenderPass(rp); cl.SetPipeline(add); cl.SetUniforms(one, 16);
        cl.SetVertexBuffer(vb); cl.Draw((std::uint32_t)grid.size() / 3);
        cl.SetVertexBuffer(full); cl.Draw(6);
        cl.EndRenderPass();
        std::vector<std::uint8_t> px;
        CHECK(fx.dev->Submit(cl) && fx.dev->ReadTexture(t, px));
        int bad = 0;
        for (int i = 0; i < W * H; ++i)
            if (px[i * 4] != 20 || px[i * 4 + 1] != 40 || px[i * 4 + 2] != 60 || px[i * 4 + 3] != 80) ++bad;
        CHECK(bad == 0);
        if (bad) std::printf("  tiled surface: %d pixels not drawn exactly once\n", bad);

        // Exact coverage of one triangle: a pixel is drawn when its centre is inside.
        const int S = 41;
        TextureHandle t2 = fx.Target(S, S);
        PipelineHandle opaque = fx.Pipe();
        BufferHandle tri = fx.Verts({-1, -1, 0, 1, -1, 0, -1, 1, 0});   // window (0,0) (S,0) (0,S)
        const float white[4] = {1, 1, 1, 1};
        cl.Reset(); rp.color = t2; cl.BeginRenderPass(rp); cl.SetPipeline(opaque); cl.SetVertexBuffer(tri);
        cl.SetUniforms(white, 16); cl.Draw(3); cl.EndRenderPass();
        CHECK(fx.dev->Submit(cl) && fx.dev->ReadTexture(t2, px));
        int wrong = 0;
        for (int y = 0; y < S; ++y)
            for (int x = 0; x < S; ++x) {
                // < 0 inside. 0 is a centre exactly on the long edge: that edge is neither top nor left, so not drawn.
                const double e = (x + 0.5) + (y + 0.5) - S;
                if ((px[(y * S + x) * 4] == 255) != (e < 0)) ++wrong;
            }
        CHECK(wrong == 0);
    }

    // ---- Blending, write mask, depth and culling ----
    {
        Fixture fx;
        TextureHandle t = fx.Target(4, 4);
        BufferHandle full = fx.Verts(Quad(-1, -1, 1, 1));
        auto run = [&](PipelineHandle p, const float* col, std::vector<std::uint8_t>& out) {
            CommandList cl; RenderPassDesc rp; rp.color = t; rp.colorLoad = LoadOp::Clear;
            rp.clearColor[0] = 0.2f; rp.clearColor[1] = 0.4f; rp.clearColor[2] = 0.6f; rp.clearColor[3] = 1.0f;
            cl.BeginRenderPass(rp); cl.SetPipeline(p); cl.SetVertexBuffer(full); cl.SetUniforms(col, 16); cl.Draw(6); cl.EndRenderPass();
            return fx.dev->Submit(cl) && fx.dev->ReadTexture(t, out);
        };
        std::vector<std::uint8_t> px;
        const float src[4] = {1.0f, 0.0f, 0.25f, 0.5f};
        CHECK(run(fx.Pipe(BlendState::Alpha()), src, px));
        const std::uint8_t clear[4] = {51, 102, 153, 255};   // the clear colour as stored
        for (int k = 0; k < 4; ++k) {
            const float d = clear[k] / 255.0f;
            const float e = src[k] * src[3] + d * (1.0f - src[3]);
            CHECK(px[k] == (std::uint8_t)std::lrint(std::fmin(e, 1.0f) * 255.0f));
        }
        BlendState mask; mask.writeMask = 0x1;   // red only
        CHECK(run(fx.Pipe(mask), src, px));
        CHECK(px[0] == 255 && px[1] == clear[1] && px[2] == clear[2] && px[3] == clear[3]);

        // Depth: two overlapping quads give the same picture in either order with a Less test.
        TextureHandle c = fx.Target(16, 16);
        TextureDesc dd; dd.width = 16; dd.height = 16; dd.format = Format::Depth; dd.renderTarget = true;
        TextureHandle depth = fx.dev->CreateTexture(dd);
        DepthState ds; ds.test = true; ds.write = true; ds.compare = CompareOp::Less;
        PipelineHandle pd = fx.Pipe({}, ds);
        BufferHandle nearQ = fx.Verts(Quad(-1, -1, 0.5f, 0.5f, -0.5f)), farQ = fx.Verts(Quad(-0.5f, -0.5f, 1, 1, 0.5f));
        const float red[4] = {1, 0, 0, 1}, blue[4] = {0, 0, 1, 1};
        auto twoQuads = [&](bool nearFirst, std::vector<std::uint8_t>& out) {
            CommandList cl; RenderPassDesc rp; rp.color = c; rp.depth = depth; rp.colorLoad = LoadOp::Clear;
            cl.BeginRenderPass(rp); cl.SetPipeline(pd);
            for (int i = 0; i < 2; ++i) {
                const bool n = (i == 0) == nearFirst;
                cl.SetVertexBuffer(n ? nearQ : farQ); cl.SetUniforms(n ? red : blue, 16); cl.Draw(6);
            }
            cl.EndRenderPass();
            return fx.dev->Submit(cl) && fx.dev->ReadTexture(c, out);
        };
        std::vector<std::uint8_t> a, b;
        CHECK(twoQuads(true, a) && twoQuads(false, b) && a == b);
        const std::size_t mid = ((std::size_t)8 * 16 + 8) * 4;   // inside both quads: the near one (red) wins
        CHECK(a[mid] == 255 && a[mid + 2] == 0);

        // Culling: the counter-clockwise quad is a front face.
        PipelineHandle cullBack = fx.Pipe({}, {}, CullMode::Back), cullFront = fx.Pipe({}, {}, CullMode::Front);
        CHECK(run(cullBack, red, px) && px[0] == 255 && px[1] == 0);
        CHECK(run(cullFront, red, px) && px[0] == clear[0] && px[1] == clear[1]);
    }

    // ---- Indexed draws (U16 and U32) equal the expanded draw; a bad index is refused ----
    {
        Fixture fx;
        std::vector<rhitest::ColorVertex> v; std::vector<std::uint16_t> i16;
        rhitest::BuildCube(v, i16);
        std::vector<std::uint32_t> i32(i16.begin(), i16.end());
        std::vector<rhitest::ColorVertex> expanded;
        for (std::uint16_t i : i16) expanded.push_back(v[i]);
        ShaderHandle cs = fx.dev->CreateShader(rhitest::ColorShader());
        PipelineDesc pd; pd.shader = cs; pd.cull = CullMode::Back;
        pd.depth.test = pd.depth.write = true;
        pd.layout.stride = sizeof(rhitest::ColorVertex);
        pd.layout.attributes = {VertexAttribute{0, VertexFormat::Float3, 0}, VertexAttribute{1, VertexFormat::UNorm8x4, 12}};
        PipelineHandle p = fx.dev->CreatePipeline(pd);
        BufferDesc bd; bd.size = v.size() * sizeof(v[0]); bd.initialData = v.data();
        BufferHandle vb = fx.dev->CreateBuffer(bd);
        bd.size = expanded.size() * sizeof(v[0]); bd.initialData = expanded.data();
        BufferHandle xb = fx.dev->CreateBuffer(bd);
        bd.usage = BufferUsage::Index; bd.size = i16.size() * 2; bd.initialData = i16.data();
        BufferHandle ib16 = fx.dev->CreateBuffer(bd);
        bd.size = i32.size() * 4; bd.initialData = i32.data();
        BufferHandle ib32 = fx.dev->CreateBuffer(bd);
        TextureHandle c = fx.Target(48, 48);
        TextureDesc dd; dd.width = 48; dd.height = 48; dd.format = Format::Depth; dd.renderTarget = true;
        TextureHandle depth = fx.dev->CreateTexture(dd);
        const Mat4 mvp = Mat4::Perspective(60.0f, 1.0f, 0.1f, 10.0f) * Mat4::LookAt(Vec3{2.5f, 2.0f, 3.0f}, Vec3{0, 0, 0}, Vec3{0, 1, 0});
        auto draw = [&](int mode, std::vector<std::uint8_t>& out) {
            CommandList cl; RenderPassDesc rp; rp.color = c; rp.depth = depth; rp.colorLoad = LoadOp::Clear;
            cl.BeginRenderPass(rp); cl.SetPipeline(p); cl.SetUniforms(mvp.m, 64);
            if (mode == 0) { cl.SetVertexBuffer(xb); cl.Draw((std::uint32_t)expanded.size()); }
            else { cl.SetVertexBuffer(vb); cl.SetIndexBuffer(mode == 1 ? ib16 : ib32, mode == 1 ? IndexType::U16 : IndexType::U32);
                   cl.DrawIndexed((std::uint32_t)i16.size() + (mode == 3 ? 3u : 0u)); }
            cl.EndRenderPass();
            return fx.dev->Submit(cl) && fx.dev->ReadTexture(c, out);
        };
        std::vector<std::uint8_t> e, a, b;
        CHECK(draw(0, e) && draw(1, a) && draw(2, b));
        CHECK(a == e && b == e);
        int lit = 0; for (std::size_t k = 0; k < e.size(); k += 4) if (e[k + 3] == 255) ++lit;
        CHECK(lit > 400);   // the cube covers a good part of the picture
        CHECK(!draw(3, a) && fx.dev->LastError().find("index") != std::string::npos);   // reads past the index buffer
    }

    // ---- Instanced draws: one draw of n instances equals n separate draws, pixel for pixel ----
    {
        auto dev = CreateSoftwareDevice();
        CHECK(dev->GetCaps().instancing);
        const int W = 64, H = 48, N = 9;
        for (int indexed = 0; indexed < 2; ++indexed) {
            std::vector<std::uint8_t> one, sep; std::string err;
            const Stats before = dev->GetStats();
            CHECK(rhitest::DrawInstancedScene(*dev, W, H, N, true, indexed != 0, one, &err));
            if (!err.empty()) std::printf("  instanced: %s\n", err.c_str());
            const Stats mid = dev->GetStats();
            CHECK(mid.draws - before.draws == 1 && mid.instances - before.instances == (std::uint64_t)N);
            CHECK(mid.trianglesIn - before.trianglesIn == 2u * N);
            CHECK(rhitest::DrawInstancedScene(*dev, W, H, N, false, indexed != 0, sep, &err));
            CHECK(dev->GetStats().draws - mid.draws == (std::uint64_t)N);
            CHECK(!one.empty() && one == sep);
            int changed = 0;   // the instances really drew (not two empty pictures)
            for (std::size_t k = 0; k < one.size(); k += 4) if (one[k] != one[0] || one[k + 1] != one[1]) ++changed;
            CHECK(changed > W * H / 8);
        }
        CHECK(dev->LiveResources() == 0);
    }
    // ---- Instanced draws: layout rules and validation ----
    {
        Fixture fx;
        ShaderHandle ish = fx.dev->CreateShader(rhitest::InstancedShader());
        PipelineDesc pd; pd.shader = ish;
        pd.layout.streams = {VertexStream{12, InputRate::PerVertex}, VertexStream{sizeof(rhitest::InstanceData), InputRate::PerInstance}};
        pd.layout.attributes = {VertexAttribute{0, VertexFormat::Float3, 0, 0}, VertexAttribute{1, VertexFormat::Float4, 0, 1},
                                VertexAttribute{2, VertexFormat::UNorm8x4, 16, 1}};
        CHECK(ValidatePipelineDesc(pd).empty());
        PipelineDesc bad = pd; bad.layout.attributes[2].stream = 2;
        CHECK(ValidatePipelineDesc(bad).find("stream") != std::string::npos && !fx.dev->CreatePipeline(bad));
        bad = pd; bad.layout.attributes[2].offset = 18;   // 18 + 4 > the 20-byte instance stride
        CHECK(ValidatePipelineDesc(bad).find("stride") != std::string::npos);
        bad = pd; bad.layout.stride = 16;                  // disagrees with streams[0]
        CHECK(!ValidatePipelineDesc(bad).empty());
        bad = pd; bad.layout.streams.resize(kMaxVertexStreams + 1);
        CHECK(!ValidatePipelineDesc(bad).empty());
        PipelineHandle p = fx.dev->CreatePipeline(pd);
        const float quad[18] = {-1, -1, 0, 1, -1, 0, 1, 1, 0, -1, -1, 0, 1, 1, 0, -1, 1, 0};
        const std::vector<rhitest::InstanceData> inst = rhitest::TestInstances(4);
        BufferHandle vb = fx.Verts(std::vector<float>(quad, quad + 18));
        BufferDesc bd; bd.size = inst.size() * sizeof(inst[0]); bd.initialData = inst.data();
        BufferHandle ivb = fx.dev->CreateBuffer(bd);
        TextureHandle c = fx.Target(16, 16);
        auto run = [&](std::uint32_t instances, bool setStream1) {
            CommandList cl; RenderPassDesc rp; rp.color = c;
            cl.BeginRenderPass(rp); cl.SetPipeline(p); cl.SetVertexStream(0, vb);
            if (setStream1) cl.SetVertexStream(1, ivb);
            cl.DrawInstanced(6, instances); cl.EndRenderPass();
            return fx.dev->Submit(cl);
        };
        CHECK(run(4, true));
        CHECK(!run(5, true) && fx.dev->LastError().find("instance read past") != std::string::npos);   // 5 > the 4 in the buffer
        CHECK(!run(1, false) && fx.dev->LastError().find("stream") != std::string::npos);              // stream 1 never set
        CommandList cl; RenderPassDesc rp; rp.color = c;
        cl.BeginRenderPass(rp); cl.SetPipeline(p);
        const std::size_t before = cl.Commands().size();
        cl.DrawInstanced(6, 0);                      // no instances: nothing recorded
        CHECK(cl.Commands().size() == before && cl.Error().empty());
        cl.SetVertexStream(kMaxVertexStreams, vb);   // stream out of range
        CHECK(!cl.Error().empty());
    }

    // ---- Particles (rhi::ParticlePass): camera-facing quads, one instanced draw per batch, depth-tested, sorted ----
    {
        const ShaderDesc psd = ParticleShaderDesc();
        CHECK(ValidateShaderDesc(psd).empty() && ValidateHlslDesc(psd).empty());
        PipelineDesc lp; lp.shader = ShaderHandle{1}; lp.layout = ParticleLayout();
        CHECK(ValidatePipelineDesc(lp).empty() && lp.layout.Stream(1).stride == 52);
        // The camera's axes from its view-projection matrix.
        const Mat4 vp = Mat4::Perspective(50.0f, 1.5f, 0.1f, 50.0f) * Mat4::LookAt(Vec3{0, 0, 5}, Vec3{0, 0, 0}, Vec3{0, 1, 0});
        const ParticleView v = ParticleView::FromCamera(vp, Vec3{0, 0, 5});
        CHECK(std::fabs(v.right.x - 1) < 1e-4f && std::fabs(v.up.y - 1) < 1e-4f && std::fabs(v.forward.z + 1) < 1e-4f);
        const Mat4 vp2 = Mat4::Perspective(50.0f, 1.0f, 0.1f, 50.0f) * Mat4::LookAt(Vec3{3, 0, 0}, Vec3{0, 0, 0}, Vec3{0, 1, 0});
        const ParticleView v2 = ParticleView::FromCamera(vp2, Vec3{3, 0, 0});   // looking down -x: right is -z
        CHECK(std::fabs(v2.right.z + 1) < 1e-4f && std::fabs(v2.up.y - 1) < 1e-4f && std::fabs(v2.forward.x + 1) < 1e-4f);

        auto dev = CreateSoftwareDevice();
        const rhitest::ParticleScene sc;
        std::vector<std::uint8_t> one, each; std::string err; std::size_t batches = 0;
        const Stats s0 = dev->GetStats();
        CHECK(rhitest::DrawParticleScene(*dev, sc, true, one, &err, &batches));
        if (!err.empty()) std::printf("  particles: %s\n", err.c_str());
        const Stats s1 = dev->GetStats();
        CHECK(batches == 3 && s1.draws - s0.draws == 1 + 3);   // the wall, then one draw per batch
        CHECK(s1.instances - s0.instances == 1 + sc.puffs.size() + sc.sprites.size() + sc.glow.size());
        CHECK(rhitest::DrawParticleScene(*dev, sc, false, each, &err));
        CHECK(dev->GetStats().draws - s1.draws == 1 + sc.puffs.size() + sc.sprites.size() + sc.glow.size());
        CHECK(!one.empty() && one == each);   // one instanced draw per batch = one draw per particle, pixel for pixel
        auto px = [&](const rhi::ParticleInstance& q, int k) {
            float x, y; sc.Project(q.pos, x, y);
            return (int)one[((std::size_t)y * sc.W + (std::size_t)x) * 4 + k];
        };
        auto within = [](int a, int b, int tol) { return a - b <= tol && b - a <= tol; };
        // In front of the wall: the puff's core is the particle's colour. Behind it: the wall, untouched.
        const rhi::ParticleInstance& red = sc.puffs[1]; const rhi::ParticleInstance& blue = sc.puffs[2];
        for (int k = 0; k < 3; ++k) CHECK(within(px(red, k), red.color[k], 1));
        for (int k = 0; k < 3; ++k) CHECK(px(blue, k) == sc.wall[k]);
        // Sorted back to front: the green one (far) first, the yellow one (near, given first) over it.
        const rhi::ParticleInstance& yel = sc.puffs[0]; const rhi::ParticleInstance& grn = sc.puffs[3];
        const float ay = yel.color[3] / 255.0f, ag = grn.color[3] / 255.0f;
        for (int k = 0; k < 3; ++k) {
            const float g1 = grn.color[k] * ag + sc.bg[k] * (1 - ag);
            const float right = yel.color[k] * ay + g1 * (1 - ay);
            const float y1 = yel.color[k] * ay + sc.bg[k] * (1 - ay);
            const float wrong = grn.color[k] * ag + y1 * (1 - ag);
            CHECK(within(px(yel, k), (int)std::lround(right), 2));
            if (std::fabs(right - wrong) > 6) CHECK(!within(px(yel, k), (int)std::lround(wrong), 2));
        }
        // Additive: both glows added onto what is behind them, the wall (clamped).
        const rhi::ParticleInstance& gl0 = sc.glow[0];
        for (int k = 0; k < 3; ++k) {
            const float add = gl0.color[k] * (gl0.color[3] / 255.0f);
            const int want = (int)std::min(255L, std::lround(sc.wall[k] + add + add));
            if (!within(px(gl0, k), want, 3)) std::printf("  additive channel %d: %d, expected %d\n", k, px(gl0, k), want);
            CHECK(within(px(gl0, k), want, 3));
        }
        CHECK(dev->LiveResources() == 0);

        // The quad's size and the stretch, against the projection worked out here: a white picture, red tint.
        const int W = 64, H = 64;
        const Mat4 pv = Mat4::Perspective(60.0f, 1.0f, 0.5f, 20.0f) * Mat4::LookAt(Vec3{0, 0, 4}, Vec3{0, 0, 0}, Vec3{0, 1, 0});
        ParticlePass pass;
        CHECK(pass.Init(*dev));
        const std::uint8_t white[4] = {255, 255, 255, 255};
        TextureDesc wd; wd.width = 1; wd.height = 1; wd.initialData = white;
        TextureHandle wpic = dev->CreateTexture(wd);
        TextureDesc cd; cd.width = W; cd.height = H; cd.renderTarget = true;
        TextureHandle col = dev->CreateTexture(cd);
        cd.format = Format::Depth;
        TextureHandle dep = dev->CreateTexture(cd);
        const float ext = 0.5f * (1.0f / std::tan(30.0f * 3.14159265f / 180.0f)) / 4.0f * (W * 0.5f);   // half size 0.5 at distance 4, in pixels
        for (int stretch = 0; stretch < 2; ++stretch) {
            ParticleInstance q; q.halfSize = 0.5f; q.color[1] = q.color[2] = 0;
            if (stretch) q.stretch[0] = 2.0f;   // three half sizes along x
            CommandList clr; RenderPassDesc rp; rp.color = col; rp.depth = dep; rp.colorLoad = LoadOp::Clear;
            clr.BeginRenderPass(rp); clr.EndRenderPass(); CHECK(dev->Submit(clr));
            pass.Begin(ParticleView::FromCamera(pv, Vec3{0, 0, 4}));
            pass.AddBatch(&q, 1, wpic, ParticleBlend::Alpha);
            std::vector<std::uint8_t> pic;
            CHECK(pass.Draw(col, dep) && dev->ReadTexture(col, pic));
            auto red = [&](float dx, float dy) {
                const int x = (int)(W * 0.5f + dx), y = (int)(H * 0.5f + dy);
                return pic[((std::size_t)y * W + x) * 4] == 255 && pic[((std::size_t)y * W + x) * 4 + 1] == 0;
            };
            const float ex = stretch ? ext * 3.0f : ext;
            CHECK(red(0, 0) && red(ex * 0.9f, 0) && red(-ex * 0.9f, 0) && red(0, ext * 0.9f) && red(0, -ext * 0.9f));
            CHECK(!red(ex * 1.1f, 0) && !red(-ex * 1.1f - 1, 0) && !red(0, ext * 1.1f) && !red(0, -ext * 1.1f - 1));
        }
        // A target whose row 0 is the top (the Direct3D 11 renderer's scene target): clip y negated, axes unchanged, so the
        // same particle lands on the mirrored rows of this (bottom-up) target, the right way up.
        {
            const ParticleView plain = ParticleView::FromCamera(pv, Vec3{0, 0, 4});
            const ParticleView down = ParticleView::FromCamera(pv, Vec3{0, 0, 4}, false, true);
            bool rowsOk = true;
            for (int c = 0; c < 4; ++c)
                for (int r = 0; r < 4; ++r)
                    rowsOk = rowsOk && down.viewProj.m[c * 4 + r] == (r == 1 ? -plain.viewProj.m[c * 4 + r] : plain.viewProj.m[c * 4 + r]);
            CHECK(rowsOk);
            CHECK(Vec3::Dot(down.right, plain.right) > 0.9999f && Vec3::Dot(down.up, plain.up) > 0.9999f &&
                  Vec3::Dot(down.forward, plain.forward) > 0.9999f);
            auto redRow = [&](const ParticleView& view) {   // the mean row of the red pixels (-1: none)
                ParticleInstance q; q.pos[1] = 1.0f; q.halfSize = 0.2f; q.color[1] = q.color[2] = 0;
                CommandList clr; RenderPassDesc rp; rp.color = col; rp.depth = dep; rp.colorLoad = LoadOp::Clear;
                clr.BeginRenderPass(rp); clr.EndRenderPass(); CHECK(dev->Submit(clr));
                pass.Begin(view);
                pass.AddBatch(&q, 1, wpic, ParticleBlend::Alpha);
                std::vector<std::uint8_t> pic;
                CHECK(pass.Draw(col, dep) && dev->ReadTexture(col, pic));
                double sum = 0; int n = 0;
                for (int y = 0; y < H; ++y)
                    for (int x = 0; x < W; ++x)
                        if (pic.size() >= (std::size_t)W * H * 4 && pic[((std::size_t)y * W + x) * 4] == 255 && pic[((std::size_t)y * W + x) * 4 + 1] == 0) { sum += y; ++n; }
                return n ? sum / n : -1.0;
            };
            const double up = redRow(plain), mirrored = redRow(down);
            CHECK(up > H * 0.5 && mirrored >= 0.0 && std::fabs(mirrored - (H - 1 - up)) < 1.01);
        }
        pass.Shutdown();
        dev->Destroy(wpic); dev->Destroy(col); dev->Destroy(dep);
        CHECK(dev->LiveResources() == 0);

        // From a scene: every live particle of an active Particle System, one batch per system.
        Scene scene("particles");
        GameObject* a = scene.CreateGameObject("Sparks");
        auto* ps = a->AddComponent<ParticleSystem>();
        ps->emissionRate = 0.0f; ps->burstCount = 25; ps->startLifetime = 10.0f; ps->velocityRandom = 0.0f;
        GameObject* b = scene.CreateGameObject("Off");
        auto* ps2 = b->AddComponent<ParticleSystem>();
        ps2->emissionRate = 0.0f; ps2->burstCount = 7; ps2->startLifetime = 10.0f;
        scene.Start(); scene.Update(0.02f);
        b->active = false;
        CHECK(ps->AliveCount() == 25);
        CHECK(pass.Init(*dev));
        pass.Begin(ParticleView::FromCamera(pv, Vec3{0, 0, 4}));
        pass.AddScene(scene, nullptr);
        CHECK(pass.Instances() == 25 && pass.Batches() == 1);   // the inactive object's 7 are left out
        pass.Shutdown();
        CHECK(dev->LiveResources() == 0);
    }

    // ---- The test scene against its expected picture ----
    {
        auto dev = CreateSoftwareDevice();
        const int W = 128, H = 128;
        std::vector<std::uint8_t> px; std::string err;
        CHECK(rhitest::DrawTestScene(*dev, W, H, px, &err));
        if (!err.empty()) std::printf("  scene: %s\n", err.c_str());
        CHECK(dev->LiveResources() == 0);   // DrawTestScene destroys all it made
        const std::string golden = std::string(OKAY_SOURCE_DIR) + "/tests/golden/rhi/software_scene.png";
        if (std::getenv("OKAY_RHI_WRITE_GOLDEN")) CHECK(rhitest::SaveUpright(golden, px, W, H));
        std::vector<std::uint8_t> ref; int gw = 0, gh = 0;
        CHECK(rhitest::LoadUpright(golden, ref, gw, gh) && gw == W && gh == H);
        const rhitest::Diff d = rhitest::Compare(px, ref, 0);
        std::printf("  scene vs golden: max %d, differing pixels %d\n", d.maxDiff, d.over);
        CHECK(d.over == 0);
        if (const char* dir = std::getenv("OKAY_SHOT_DIR")) rhitest::SaveUpright(std::string(dir) + "/rhi_software.png", px, W, H);
    }

    // ---- OkayShader surfaces become RHI shaders ----
    {
        oshader::Compiled c = oshader::Compile("mode unlit; property float k = 0.5; surface { albedo = vec3(uv, k); }");
        CHECK(c.ok);
        ShaderDesc sd; std::string err;
        CHECK(ShaderFromSurface(c, sd, &err));
        CHECK(sd.glslFragment.find("okaySurface") != std::string::npos && sd.uniformBytes == kSurfacePropsOffset + 16);
        oshader::Compiled lit = oshader::Compile("surface { albedo = vec3(1.0); }");
        CHECK(lit.ok && !ShaderFromSurface(lit, sd, &err) && err.find("lit") != std::string::npos);
        CHECK(ShaderFromSurface(c, sd, &err));
        auto dev = CreateSoftwareDevice();
        const Mat4 I; const float eye[3] = {0, 0, 3};
        const std::vector<std::uint8_t> u = SurfaceUniforms(I.m, I.m, 0.0f, eye, oshader::ResolveProperties(c, "k=0.25"));
        std::vector<std::uint8_t> px;
        CHECK(rhitest::DrawSurfaceQuad(*dev, sd, u, 16, 16, px));
        CHECK(dev->LiveResources() == 0);
        int worst = 0;
        for (int y = 0; y < 16; ++y)
            for (int x = 0; x < 16; ++x) {
                const std::uint8_t* c4 = &px[(y * 16 + x) * 4];
                const int er = std::abs(c4[0] - (int)std::lrint((x + 0.5f) / 16 * 255));
                const int eg = std::abs(c4[1] - (int)std::lrint((y + 0.5f) / 16 * 255));
                const int eb = std::abs(c4[2] - 64);
                worst = std::max(worst, std::max(er, std::max(eg, eb)));
            }
        CHECK(worst <= 1);
    }

    // ---- The bloom pass (the first feature on the RHI) ----
    {
        auto dev = CreateSoftwareDevice();
        BloomPass bloom;
        CHECK(bloom.Init(*dev));
        const int W = 32, H = 32;
        std::vector<std::uint8_t> frame((std::size_t)W * H * 4, 0);
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
                std::uint8_t* p = &frame[((std::size_t)y * W + x) * 4];
                const bool block = x >= 14 && x < 18 && y >= 14 && y < 18;
                p[0] = block ? 255 : 20; p[1] = block ? 250 : 30; p[2] = block ? 240 : 40; p[3] = block ? 255 : (x < 4 ? 0 : 255);
            }
        TextureDesc td; td.width = W; td.height = H; td.renderTarget = true; td.initialData = frame.data();
        TextureHandle t = dev->CreateTexture(td);
        std::vector<std::uint8_t> out;
        CHECK(bloom.Apply(t, W, H, 1.0f, 1.0f) && dev->ReadTexture(t, out));
        CHECK(out == frame);   // threshold 1: nothing is over it, the frame is unchanged
        CHECK(dev->UpdateTexture(t, frame.data()) && bloom.Apply(t, W, H, 0.5f, 1.0f) && dev->ReadTexture(t, out));
        auto at = [&](const std::vector<std::uint8_t>& v, int x, int y, int k) { return (int)v[((std::size_t)y * W + x) * 4 + k]; };
        CHECK(at(out, 13, 15, 0) > at(frame, 13, 15, 0) + 6);   // the glow spreads past the block (20 -> 32 here)
        CHECK(at(out, 20, 16, 1) > at(frame, 20, 16, 1));
        CHECK(std::abs(at(out, 11, 16, 0) - at(out, 20, 16, 0)) <= 2);   // and is symmetric (half-res texel grid: 11 <-> 20)
        bool alphaKept = true;
        for (std::size_t i = 3; i < out.size(); i += 4) if (out[i] != frame[i]) alphaKept = false;
        CHECK(alphaKept);   // additive with shader alpha 0: the host's sky behind empty pixels stays
        const std::size_t before = dev->LiveResources();
        CHECK(before == 1 + 3 + 3 + 1 + 1 + 2);   // frame + shaders + pipelines + quad + sampler + two targets
        CHECK(bloom.TargetSizes() == 1);
        // Frames of other sizes (other editor views) keep their own targets, up to kMaxSizes.
        for (int k = 0; k < 6; ++k) {
            TextureDesc o; o.width = 8 + 2 * k; o.height = 8; o.renderTarget = true;
            TextureHandle ot = dev->CreateTexture(o);
            CHECK(bloom.Apply(ot, o.width, o.height, 0.5f, 1.0f));
            dev->Destroy(ot);
        }
        CHECK(bloom.TargetSizes() == BloomPass::kMaxSizes && dev->LiveResources() == before - 2 + 2 * BloomPass::kMaxSizes);
        bloom.Shutdown();
        CHECK(dev->LiveResources() == 1);
        if (const char* dir = std::getenv("OKAY_SHOT_DIR")) rhitest::SaveUpright(std::string(dir) + "/rhi_bloom_software.png", out, W, H);
    }

    // ---- Swap chain ----
    {
        auto dev = CreateSoftwareDevice();
        SwapChainHandle sc = dev->CreateSwapChain(8, 6);
        TextureHandle bb = dev->BackBuffer(sc);
        CHECK(sc && bb);
        CommandList cl; RenderPassDesc rp; rp.color = bb; rp.colorLoad = LoadOp::Clear; rp.clearColor[1] = 1.0f; rp.clearColor[3] = 1.0f;
        cl.BeginRenderPass(rp); cl.EndRenderPass();
        std::vector<std::uint8_t> px;
        CHECK(dev->Submit(cl) && dev->Present(sc) && dev->ReadTexture(bb, px) && px.size() == 8 * 6 * 4 && px[1] == 255);
        CHECK(dev->ResizeSwapChain(sc, 5, 5)); int w, h; CHECK(dev->TextureSize(bb, w, h) && w == 5 && h == 5);
        dev->Destroy(bb); CHECK(dev->LiveResources() == 2);   // a back buffer is not destroyed on its own
        dev->Destroy(sc); CHECK(dev->LiveResources() == 0);
    }

    // ---- Resource lifetime: destroyed handles are refused; deferred destruction for devices that run ahead ----
    {
        Fixture fx;
        TextureHandle t = fx.Target(4, 4);
        PipelineHandle p = fx.Pipe();
        BufferHandle vb = fx.Verts(Quad(-1, -1, 1, 1));
        fx.dev->Destroy(vb);
        const float c[4] = {1, 1, 1, 1};
        CommandList cl; RenderPassDesc rp; rp.color = t;
        cl.BeginRenderPass(rp); cl.SetPipeline(p); cl.SetVertexBuffer(vb); cl.SetUniforms(c, 16); cl.Draw(6); cl.EndRenderPass();
        CHECK(!fx.dev->Submit(cl) && fx.dev->LastError().find("vertex buffer") != std::string::npos);
        BufferHandle vb2 = fx.Verts(Quad(-1, -1, 1, 1));
        CHECK(vb2.id != vb.id);   // ids are never reused

        // A device that lets the CPU run 3 frames ahead keeps a destroyed resource for 2 more frames.
        StandInDevice ahead;
        ahead.caps.framesInFlight = 3;
        BufferHandle b = ahead.CreateBuffer(BufferDesc{});
        ahead.Destroy(b);
        CHECK(ahead.LiveResources() == 1);
        ahead.EndFrame(); CHECK(ahead.LiveResources() == 1);
        ahead.EndFrame(); CHECK(ahead.LiveResources() == 0);
    }

    // ---- Direct3D 11: the HLSL rules, checked as text (the backend itself runs only on Windows) ----
    {
        // No D3D11 device without one to share; wrapping a D3D11 texture on another backend gives nothing.
        CHECK(CreateD3D11Device(nullptr) == nullptr);
        auto sw = CreateSoftwareDevice();
        TextureDesc td; td.width = 2; td.height = 2;
        int fake = 0;
        CHECK(!WrapD3D11Texture(*sw, &fake, td));
        // rhiClip flips y (Direct3D puts NDC +1 at row 0) and maps depth -w..w to 0..w.
        const std::string pre = kHlslPrelude;
        CHECK(pre.find("float4 rhiClip(float4 p)") != std::string::npos);
        CHECK(pre.find("-p.y") != std::string::npos && pre.find("(p.z + p.w) * 0.5") != std::string::npos);

        ShaderDesc d = UniformColorShader();
        CHECK(ValidateHlslDesc(d) == "no HLSL");
        d.hlslVertex = "float4 VSMain(float3 aPos : TEXCOORD0) : SV_Position { return rhiClip(float4(aPos, 1.0)); }\n";
        d.hlslFragment = "cbuffer U : register(b0) { float4 uColor; };\nfloat4 PSMain() : SV_Target { return uColor; }\n";   // dup-allow: test input for ValidateHlslDesc
        CHECK(ValidateHlslDesc(d).empty());
        ShaderDesc e = d; e.hlslVertex = "float4 VSMain(float3 aPos : TEXCOORD0) : SV_Position { return float4(aPos, 1.0); }\n";
        CHECK(ValidateHlslDesc(e).find("rhiClip") != std::string::npos);
        e = d; e.hlslVertex = "float4 VSMain(float3 aPos : POSITION) : SV_Position { return rhiClip(float4(aPos, 1.0)); }\n";
        CHECK(ValidateHlslDesc(e).find("TEXCOORD0") != std::string::npos);
        e = d; e.hlslFragment = "cbuffer U : register(b1) { float4 uColor; };\nfloat4 PSMain() : SV_Target { return uColor; }\n";
        CHECK(ValidateHlslDesc(e).find("b0") != std::string::npos);
        e = d; e.textures = {"uTex"};
        CHECK(ValidateHlslDesc(e).find("register(t0)") != std::string::npos);
        e = d; e.uniforms[0].name = "uTint";
        CHECK(ValidateHlslDesc(e).find("uTint") != std::string::npos);

        // Every shader the bloom pass makes carries HLSL that keeps the rules (a stand-in device records them).
        StandInDevice rec;   // refuses a shader whose HLSL breaks the rules, keeps the ones it takes
        rec.caps.backend = Backend::D3D11;
        rec.checkHlsl = true;
        {
            BloomPass bloom;
            CHECK(bloom.Init(rec));
            CHECK(rec.shaders.size() == 3);
            for (const ShaderDesc& sd : rec.shaders) {
                CHECK(ValidateHlslDesc(sd).empty());
                // The pixel stages are the GLSL ones line for line: the same constants in both.
                for (const char* k : {"0.227027", "0.316216", "1.384615", "0.2126", "uStrength"})
                    CHECK((sd.glslFragment.find(k) == std::string::npos) == (sd.hlslFragment.find(k) == std::string::npos));
            }
            const TextureHandle frame{999};
            CHECK(bloom.Apply(frame, 64, 32, 0.5f, 1.0f));
        }
        CHECK(rec.LiveResources() == 0);
        // The shared test scenes' shaders (tests/rhi_test_scene.hpp) carry HLSL that keeps the rules too: the Windows test
        // rhi_d3d11 draws them on Direct3D 11 (WARP).
        for (const ShaderDesc& sd : {rhitest::ColorShader(), rhitest::TexturedShader(), rhitest::InstancedShader()})
            CHECK(ValidateHlslDesc(sd).empty() && ValidateShaderDesc(sd).empty());
    }

    // ---- The post chain (rhi::PostChain, round 4) on the Software device ----
    {
        std::string err;
        const std::vector<ShaderDesc>& descs = PostShaderDescs(&err);
        if (!err.empty()) std::printf("  post shaders: %s\n", err.c_str());
        CHECK(err.empty() && descs.size() == (std::size_t)kPostProgCount);
        for (const ShaderDesc& sd : descs) {
            const std::string a = ValidateShaderDesc(sd), b = ValidateHlslDesc(sd), c = ValidateMslDesc(sd);
            if (!a.empty() || !b.empty() || !c.empty()) std::printf("  %s: '%s' '%s' '%s'\n", sd.debugName, a.c_str(), b.c_str(), c.c_str());
            CHECK(a.empty() && b.empty() && c.empty());
        }
        auto dev = CreateSoftwareDevice();
        // Every case runs (and its passes are counted), and nothing is left behind.
        for (const rhitest::PostCase& pc : rhitest::PostCases()) {
            std::vector<std::uint8_t> out; std::string e;
            const bool ran = rhitest::RunPost(*dev, 48, 32, pc.hdr, pc.s, out, &e);
            if (!ran) std::printf("  post %s: %s\n", pc.name, e.c_str());
            CHECK(ran && out.size() == (std::size_t)48 * 32 * 4);
        }
        CHECK(dev->LiveResources() == 0);

        const int W = 32, H = 16;
        // A flat colour: ambient occlusion, depth of field and edge smoothing leave it as it was (the uber pass against the
        // software renderer's C++ of the same maths: test software_scene_post).
        {
            const std::vector<std::uint8_t> frame = rhitest::FlatRgba8(W, H, 150, 90, 40);
            // Ambient occlusion over a flat depth image finds no occluder: the frame stays exactly as it was. All in focus:
            // the depth of field leaves it as it was too. A flat image has no edge to smooth.
            PostChainSettings plain;
            std::vector<std::uint8_t> base, ao, dof, edge;
            CHECK(PostOnFrame(*dev, W, H, frame, 0.1f, plain, base));
            PostChainSettings a; a.ao = true; a.aoRadius = 1.0f; a.aoStrength = 1.0f;
            CHECK(PostOnFrame(*dev, W, H, frame, 0.1f, a, ao));
            PostChainSettings f; f.dof = true; f.dofFocus = 15.0f; f.dofRange = 10.0f;   // depth 0.1 = 15 units: in focus
            CHECK(PostOnFrame(*dev, W, H, frame, 0.1f, f, dof));
            PostChainSettings g; g.edgeSmooth = true;
            CHECK(PostOnFrame(*dev, W, H, frame, 0.1f, g, edge));
            CHECK(!base.empty() && ao == base && dof == base && edge == base);
            // Out of focus (the sky depth, 4 x far away): a flat image blurs to itself, within rounding.
            std::vector<std::uint8_t> sky;
            CHECK(PostOnFrame(*dev, W, H, frame, 1.0f, f, sky));
            CHECK(rhitest::Compare(sky, base, 1).over == 0);
        }
        // Bloom: a dark frame stays dark; a bright spot lights the dark pixels around it.
        {
            std::vector<std::uint8_t> out;
            PostChainSettings b; b.bloom = true; b.bloomThreshold = 0.5f; b.bloomIntensity = 1.0f;
            std::vector<std::uint8_t> dark((std::size_t)W * H * 4, 0);
            for (std::size_t i = 3; i < dark.size(); i += 4) dark[i] = 255;
            CHECK(PostOnFrame(*dev, W, H, dark, 1.0f, b, out));
            CHECK(rhitest::Compare(out, dark, 0).over == 0);   // nothing bright: nothing glows
            std::vector<std::uint8_t> spot = dark;
            for (int y = H / 2 - 1; y <= H / 2; ++y) for (int x = W / 2 - 1; x <= W / 2; ++x) for (int k = 0; k < 3; ++k) spot[((std::size_t)y * W + x) * 4 + k] = 255;
            CHECK(PostOnFrame(*dev, W, H, spot, 1.0f, b, out));
            const std::size_t beside = ((std::size_t)(H / 2) * W + W / 2 + 3) * 4;   // three pixels right of the spot: dark before
            CHECK(!out.empty() && out[beside] > 0 && out[beside] < 255);
        }
        // Target sets: one per frame size, at most kMaxSizes, the oldest forgotten; Shutdown frees everything.
        {
            PostChain keep;
            std::vector<std::uint8_t> out;
            for (int k = 0; k < PostChain::kMaxSizes + 2; ++k) {
                const int w = 8 + 2 * k, h = 8;
                CHECK(PostOnFrame(*dev, w, h, std::vector<std::uint8_t>((std::size_t)w * h * 4, 128), 1.0f, PostChainSettings{}, out, &keep));
            }
            CHECK(keep.TargetSets() == PostChain::kMaxSizes);
            CHECK(keep.LastPasses() == 1);   // all off: the uber pass alone
            keep.Shutdown();
            CHECK(dev->LiveResources() == 0);
        }
    }

    // ---- The Xbox shader bundle carries every RHI program's stages (a UWP app cannot compile HLSL) ----
    {
        namespace sb = okay::shaderbundle;
        const std::string text = BundleStagesText();
        const std::string path = std::string(OKAY_SOURCE_DIR) + "/platform/xbox_uwp/shaders/rhi_stages.txt";
        if (std::getenv("OKAY_RHI_STAGES_WRITE")) { std::ofstream o(path, std::ios::binary); o << text; CHECK((bool)o); }
        std::ifstream in(path, std::ios::binary);
        const std::string committed((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (committed != text) std::printf("  %s is stale: run OKAY_RHI_STAGES_WRITE=1 test_rhi and commit it\n", path.c_str());
        CHECK(committed == text);
        std::vector<sb::RhiStage> stages; std::string err;
        CHECK(sb::ParseRhiStages(text, stages, &err));
        if (!err.empty()) std::printf("  rhi_stages: %s\n", err.c_str());
        // A fake bundle (DXBC-looking bytes per entry) built the way okay-shaders builds it, loaded the way the app loads it.
        std::map<std::string, std::vector<unsigned char>> files;
        auto fake = [&](const std::string& entry) { std::string b = "DXBC" + entry; files[sb::FileNameFor(entry)].assign(b.begin(), b.end()); };
        for (const sb::EntryReq& q : sb::Entries()) fake(q.entry);
        for (const sb::RhiStage& st : stages) fake(st.entry);
        auto rd = [&](const std::string& n, std::vector<unsigned char>& b) { auto it = files.find(n); if (it == files.end()) return false; b = it->second; return true; };
        const std::string identity = sb::BundleIdentity(okay::D3D11BundleSourceText(), text);
        sb::Manifest m; std::vector<std::string> warn;
        CHECK(sb::BuildManifest(rd, identity.c_str(), m, warn, &err, &stages) && warn.empty());
        const std::string mt = sb::WriteManifest(m);
        files["shaders.manifest"].assign(mt.begin(), mt.end());
        sb::Bundle bundle;
        CHECK(bundle.Load(rd, identity.c_str(), &err));
        CHECK(bundle.Count() == sb::Entries().size() + stages.size());
        // Every stage the RHI's Direct3D 11 device asks for (the name it computes from what it would compile) is found.
        std::vector<ShaderDesc> descs = PostShaderDescs();
        descs.push_back(ParticleShaderDesc());
        descs.push_back(PixelBlitShaderDesc());
        CHECK(descs.size() == (std::size_t)kPostProgCount + 2);
        int found = 0;
        for (const ShaderDesc& d : descs)
            for (int v = 0; v < 2; ++v) {
                const std::string entry = sb::RhiStageEntry(std::string(kHlslPrelude) + (v ? d.hlslVertex : d.hlslFragment), v == 1);
                const bool ok = bundle.Find(entry) != nullptr;
                if (!ok) std::printf("  %s: %s stage %s not in the bundle\n", d.debugName, v ? "vertex" : "pixel", entry.c_str());
                found += ok ? 1 : 0;
            }
        std::printf("  xbox bundle: %zu RHI stages for %zu programs; %d of %zu lookups found\n", stages.size(), descs.size(), found, descs.size() * 2);
        CHECK(found == (int)descs.size() * 2);
        // A bundle built before an RHI shader changed is refused (its source hash covers the stages).
        sb::Bundle old;
        CHECK(!old.Load(rd, sb::BundleIdentity(okay::D3D11BundleSourceText(), text + " ").c_str(), &err));
        // Hostile stages files are refused, not trusted.
        std::vector<sb::RhiStage> bad;
        CHECK(!sb::ParseRhiStages("okay-rhi-stages 1\nstage rhi_vs_0000000000000000 vs_4_0 VSMain 99999999 x\nshort\n", bad));
        CHECK(!sb::ParseRhiStages("okay-rhi-stages 1\nstage rhi_vs_0000000000000000 vs_4_0 VSMain 5 x\nabcde\n", bad));   // name is not the hash
        CHECK(!sb::ParseRhiStages("okay-rhi-stages 1\nstage ../evil vs_4_0 VSMain 1 x\na\n", bad));
        CHECK(!sb::ParseRhiStages("", bad) && !sb::ParseRhiStages("okay-rhi-stages 2\n", bad));
    }

    TEST_MAIN_RESULT();
}
