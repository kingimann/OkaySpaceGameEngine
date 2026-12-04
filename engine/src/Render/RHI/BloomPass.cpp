// The bloom pass on the RHI (BloomPass.hpp). Its three programs (bright, blur, add) are OkayShader sources in
// PostChain.cpp, shared with the post chain, compiled into GLSL, HLSL, MSL and the CPU program (rhi::ShaderFromPass);
// the hand-written GLSL / HLSL / MSL / C++ twins this file carried until round 4 are deleted. Moved here from the
// OpenGL renderer's own bloom (round 1). The 9-tap gaussian: SsaoMath.hpp. Written by us; see BloomPass.hpp.
#include "okay/Render/RHI/BloomPass.hpp"
#include "okay/Render/RHI/PostChain.hpp"   // the programs, PostUniforms, the quad
#include "okay/Render/RHI/SpirvStage.hpp"

namespace okay {
namespace rhi {

const char* const kFullscreenVertGlsl =
    "#version 120\n"
    "attribute vec2 aPos; varying vec2 vUV;\n"
    "void main(){ vUV = aPos * 0.5 + 0.5; gl_Position = vec4(aPos, 0.0, 1.0); }\n";

const char* const kFullscreenVertHlsl =
    "struct VOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; };\n"
    "VOut VSMain(float2 aPos : TEXCOORD0) {\n"
    "  VOut o; o.uv = aPos * 0.5 + 0.5; o.pos = rhiClip(float4(aPos, 0.0, 1.0)); return o;\n"
    "}\n";

const char* const kFullscreenVertMsl =
    "struct VIn { float2 aPos [[attribute(0)]]; };\n"
    "struct VOut { float4 pos [[position]]; float2 uv; };\n"
    "vertex VOut rhiVertex(VIn i [[stage_in]]) {\n"
    "  VOut o; o.uv = i.aPos * 0.5 + 0.5; o.pos = rhiClip(float4(i.aPos, 0.0, 1.0)); return o;\n"
    "}\n";

void FullscreenVertCpu(const float (*attr)[4], const void*, const void*, float clip[4], float* var) {
    clip[0] = attr[0][0]; clip[1] = attr[0][1]; clip[2] = 0.0f; clip[3] = 1.0f;
    var[0] = attr[0][0] * 0.5f + 0.5f; var[1] = attr[0][1] * 0.5f + 0.5f;
}

const std::vector<std::uint32_t>& FullscreenVertSpirv() {
    static const std::vector<std::uint32_t> words = [] {
        const ShaderDesc none;   // no uniforms, no textures
        SpirvStage v(spirv::ExecModel::Vertex, none);
        const spirv::Id pos = v.Attr(0, 2);
        v.Out(0, v.Add(v.Mul(pos, v.F(0.5f)), v.F(0.5f)));   // uv = pos * 0.5 + 0.5
        v.Position(v.Join({pos, v.F(0.0f), v.F(1.0f)}));
        return v.Finish();
    }();
    return words;
}

std::vector<ShaderDesc> BloomPassShaderDescs() {
    const std::vector<ShaderDesc>& all = PostShaderDescs();
    if (all.size() != (std::size_t)kPostProgCount) return {};
    return {all[kPostBright], all[kPostBlur], all[kPostAdd]};
}

bool BloomPass::Init(Device& dev) {
    Shutdown();
    const std::vector<ShaderDesc> sh = BloomPassShaderDescs();
    if (sh.size() != 3) return false;
    m_brightSh = dev.CreateShader(sh[0]);
    m_blurSh = dev.CreateShader(sh[1]);
    m_addSh = dev.CreateShader(sh[2]);
    BufferDesc bd; bd.size = sizeof(kPostQuad); bd.initialData = kPostQuad; bd.debugName = "bloom quad";
    m_quad = dev.CreateBuffer(bd);
    m_linear = dev.CreateSampler(SamplerDesc{});
    m_dev = &dev;
    if (!m_brightSh || !m_blurSh || !m_addSh || !m_quad || !m_linear) { Shutdown(); return false; }
    m_bright = dev.CreatePipeline(PostPipelineDesc(m_brightSh, "bloom bright"));
    m_blur = dev.CreatePipeline(PostPipelineDesc(m_blurSh, "bloom blur"));
    m_add = dev.CreatePipeline(PostPipelineDesc(m_addSh, "bloom add", BlendState::Additive()));
    if (!m_bright || !m_blur || !m_add) { Shutdown(); return false; }
    return true;
}

void BloomPass::Shutdown() {
    if (!m_dev) return;
    Device& d = *m_dev;
    d.Destroy(m_bright); d.Destroy(m_blur); d.Destroy(m_add);
    d.Destroy(m_brightSh); d.Destroy(m_blurSh); d.Destroy(m_addSh);
    d.Destroy(m_quad); d.Destroy(m_linear);
    for (Targets& t : m_targets) { d.Destroy(t.a); d.Destroy(t.b); }
    m_targets.clear();
    m_bright = m_blur = m_add = PipelineHandle{};
    m_brightSh = m_blurSh = m_addSh = ShaderHandle{};
    m_quad = BufferHandle{}; m_linear = SamplerHandle{};
    m_list.Reset();
    m_dev = nullptr;
}

BloomPass::Targets* BloomPass::EnsureTargets(int hw, int hh) {
    ++m_use;
    for (Targets& t : m_targets)
        if (t.hw == hw && t.hh == hh) { t.lastUse = m_use; return &t; }
    if ((int)m_targets.size() >= kMaxSizes) {   // forget the size used longest ago
        std::size_t old = 0;
        for (std::size_t i = 1; i < m_targets.size(); ++i) if (m_targets[i].lastUse < m_targets[old].lastUse) old = i;
        m_dev->Destroy(m_targets[old].a); m_dev->Destroy(m_targets[old].b);
        m_targets.erase(m_targets.begin() + (std::ptrdiff_t)old);
    }
    Targets t; t.hw = hw; t.hh = hh; t.lastUse = m_use;
    TextureDesc td; td.width = hw; td.height = hh; td.format = Format::RGBA8; td.renderTarget = true;
    td.debugName = "bloom A"; t.a = m_dev->CreateTexture(td);
    td.debugName = "bloom B"; t.b = m_dev->CreateTexture(td);
    if (!t.a || !t.b) { m_dev->Destroy(t.a); m_dev->Destroy(t.b); return nullptr; }
    m_targets.push_back(t);
    return &m_targets.back();
}

bool BloomPass::Apply(TextureHandle frame, int w, int h, float threshold, float intensity) {
    if (!m_dev || !frame || w <= 0 || h <= 0) return false;
    const int hw = w / 2 > 0 ? w / 2 : 1, hh = h / 2 > 0 ? h / 2 : 1;
    const Targets* tg = EnsureTargets(hw, hh);
    if (!tg) return false;
    const TextureHandle a = tg->a, b = tg->b;
    CommandList& cl = m_list;
    cl.Reset();
    auto pass = [&](TextureHandle dst, LoadOp load, PipelineHandle pipe, TextureHandle src, const PostUniforms& u) {
        RenderPassDesc rp; rp.color = dst; rp.colorLoad = load;
        cl.BeginRenderPass(rp);
        cl.SetPipeline(pipe);
        cl.SetVertexBuffer(m_quad);
        cl.SetTexture(0, src, m_linear);
        cl.SetUniforms(u.Data(), u.Bytes());
        cl.Draw(6);
        cl.EndRenderPass();
    };
    // 1) bright pass: frame -> half-size A
    pass(a, LoadOp::DontCare, m_bright, frame, PostUniforms(kPostBright).Set("thresh", threshold));
    // 2) two separable gaussian rounds: A -> B (horizontal), B -> A (vertical)
    for (int it = 0; it < 2; ++it) {
        pass(b, LoadOp::DontCare, m_blur, a, PostUniforms(kPostBlur).Set("dir", 1.0f / (float)hw, 0.0f));
        pass(a, LoadOp::DontCare, m_blur, b, PostUniforms(kPostBlur).Set("dir", 0.0f, 1.0f / (float)hh));
    }
    // 3) additive composite back onto the frame (shader alpha 0: the frame's alpha stays)
    pass(frame, LoadOp::Load, m_add, a, PostUniforms(kPostAdd).Set("strength", intensity));
    return m_dev->Submit(cl);
}

} // namespace rhi
} // namespace okay
