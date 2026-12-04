// A picture in memory drawn over a whole RHI render target (see PixelBlit.hpp). Written by us.
#include "okay/Render/RHI/PixelBlit.hpp"
#include "okay/Render/RHI/BloomPass.hpp"   // the full-screen vertex stage of every backend
#include "okay/Render/RHI/SpirvStage.hpp"

namespace okay {
namespace rhi {
namespace {

// The picture's top row is its row 0 in memory, uploaded as texture row 0, which the RHI puts at the bottom: read 1 - y.
const char* const kCopyGlsl =
    "#version 120\n"
    "uniform sampler2D uSrc; varying vec2 vUV;\n"
    "void main(){ gl_FragColor = texture2D(uSrc, vec2(vUV.x, 1.0 - vUV.y)); }\n";

const char* const kCopyHlsl =
    "Texture2D uSrc : register(t0); SamplerState uSrcS : register(s0);\n"
    "float4 PSMain(float4 pos : SV_Position, float2 vUV : TEXCOORD0) : SV_Target {\n"
    "  return uSrc.Sample(uSrcS, float2(vUV.x, 1.0 - vUV.y));\n"
    "}\n";

const char* const kCopyMsl =
    "struct VOut { float4 pos [[position]]; float2 uv; };\n"
    "fragment float4 rhiFragment(VOut i [[stage_in]], texture2d<float> uSrc [[texture(0)]], sampler uSrcS [[sampler(0)]]) {\n"
    "  return uSrc.sample(uSrcS, float2(i.uv.x, 1.0 - i.uv.y));\n"
    "}\n";

bool CopyFrag(const float* v, const FragmentContext& ctx, float out[4]) {
    ctx.Sample(0, v[0], 1.0f - v[1], out);
    return true;
}

} // namespace

ShaderDesc PixelBlitShaderDesc() {
    ShaderDesc d;
    d.debugName = "pixel blit";
    d.attributes = {"aPos"};
    d.textures = {"uSrc"};
    d.glslVertex = kFullscreenVertGlsl; d.glslFragment = kCopyGlsl;
    d.hlslVertex = kFullscreenVertHlsl; d.hlslFragment = kCopyHlsl;
    d.mslVertex = kFullscreenVertMsl; d.mslFragment = kCopyMsl;
    d.cpuVertex = &FullscreenVertCpu; d.cpuFragment = &CopyFrag; d.cpuVaryings = 2;
    d.spirvVertex = FullscreenVertSpirv();
    SpirvStage f(spirv::ExecModel::Fragment, d);   // the same copy: texture at (u, 1 - v)
    const spirv::Id uv = f.In(0, 2);
    f.Out(0, f.Tex(0, f.Join({f.X(uv, 0), f.Sub(f.F(1.0f), f.X(uv, 1))})));
    d.spirvFragment = f.Finish();
    return d;
}

bool PixelBlit::Init(Device& dev) {
    Shutdown();
    m_shader = dev.CreateShader(PixelBlitShaderDesc());
    static const float quad[12] = {-1, -1, 1, -1, 1, 1, -1, -1, 1, 1, -1, 1};   // two triangles, counter-clockwise
    BufferDesc bd; bd.size = sizeof(quad); bd.initialData = quad; bd.debugName = "pixel blit quad";
    m_quad = dev.CreateBuffer(bd);
    m_linear = dev.CreateSampler(SamplerDesc{});
    m_dev = &dev;
    if (!m_shader || !m_quad || !m_linear) { Shutdown(); return false; }
    PipelineDesc pd;
    pd.shader = m_shader; pd.debugName = "pixel blit";
    pd.layout.stride = 8;
    pd.layout.attributes = {VertexAttribute{0, VertexFormat::Float2, 0}};
    m_pipe = dev.CreatePipeline(pd);
    if (!m_pipe) { Shutdown(); return false; }
    return true;
}

void PixelBlit::Shutdown() {
    if (!m_dev) return;
    m_dev->Destroy(m_pipe); m_dev->Destroy(m_shader); m_dev->Destroy(m_quad); m_dev->Destroy(m_linear); m_dev->Destroy(m_tex);
    m_pipe = PipelineHandle{}; m_shader = ShaderHandle{}; m_quad = BufferHandle{}; m_linear = SamplerHandle{}; m_tex = TextureHandle{};
    m_tw = m_th = 0;
    m_list.Reset();
    m_dev = nullptr;
}

bool PixelBlit::Draw(TextureHandle target, const std::uint8_t* rgba, int w, int h) {
    if (!m_dev || !target || !rgba || w <= 0 || h <= 0) return false;
    if (!m_tex || w != m_tw || h != m_th) {
        m_dev->Destroy(m_tex);
        TextureDesc td; td.width = w; td.height = h; td.format = Format::RGBA8; td.initialData = rgba; td.debugName = "pixel blit picture";
        m_tex = m_dev->CreateTexture(td);
        if (!m_tex) { m_tw = m_th = 0; return false; }
        m_tw = w; m_th = h;
    } else if (!m_dev->UpdateTexture(m_tex, rgba)) {
        return false;
    }
    CommandList& cl = m_list;
    cl.Reset();
    RenderPassDesc rp; rp.color = target; rp.colorLoad = LoadOp::DontCare;
    cl.BeginRenderPass(rp);
    cl.SetPipeline(m_pipe);
    cl.SetVertexBuffer(m_quad);
    cl.SetTexture(0, m_tex, m_linear);
    cl.Draw(6);
    cl.EndRenderPass();
    return m_dev->Submit(cl);
}

} // namespace rhi
} // namespace okay
