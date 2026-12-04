#pragma once
// ---------------------------------------------------------------------------
// One stage of an RHI shader written by hand in SPIR-V, for the Vulkan device: the twin of the
// hand-written GLSL / HLSL / MSL stages (the full-screen and surface vertex stages, the particle
// pass, the pixel blit, the test shaders). It is a spirv::Module that knows the RHI's Vulkan rules
// (RHI.hpp, ShaderDesc::spirvVertex): the uniform block comes from the description's fields (set 0,
// binding 0, the same byte offsets), texture slot i is set 0, binding 1 + i, attributes and
// varyings are located inputs and outputs, and Position applies rhiClip (z from -w..w to 0..w).
//
//   rhi::SpirvStage v(spirv::ExecModel::Vertex, desc);
//   const spirv::Id p = v.Attr(0, 3);                           // vec3 at location 0
//   v.Out(0, v.Attr(1, 4));                                     // varying 0
//   v.Position(v.MatTimesVec(v.U("uMVP"), v.Join({p, v.CFloat(1)})));
//   desc.spirvVertex = v.Finish();
//
// OkayShader surfaces and passes get their fragment stage from the compiler (Compiled::spirvPass /
// spirvSurface), not from here. Written by us (see Spirv.hpp for the sources).
// ---------------------------------------------------------------------------
#include "okay/Render/RHI/RHI.hpp"
#include "okay/Render/Spirv.hpp"

#include <map>
#include <string>
#include <vector>

namespace okay {
namespace rhi {

class SpirvStage : public spirv::Module {
public:
    /// Declares the description's uniform block (when it has one) and, in the fragment stage, its textures, then
    /// begins `main`.
    SpirvStage(spirv::ExecModel stage, const ShaderDesc& d);

    /// The value of the uniform field named `name` (0 and a failed Finish when there is none).
    spirv::Id U(const char* name);
    /// A vertex attribute (vertex stage) or a varying (fragment stage) at `location`, `n` floats.
    spirv::Id In(int location, int n);
    spirv::Id Attr(int location, int n) { return In(location, n); }
    /// A varying (vertex stage) or the colour (fragment stage, location 0) written at `location`.
    void Out(int location, spirv::Id value);
    /// Vertex stage: the clip position (the RHI's OpenGL-style clip space), written to Position after rhiClip.
    void Position(spirv::Id clip);
    /// Fragment stage: texture slot `slot` sampled at `uv` (vec4).
    spirv::Id Tex(int slot, spirv::Id uv);
    /// A float vector built from floats and vectors (vec2..vec4).
    spirv::Id Join(const std::vector<spirv::Id>& parts);
    // Arithmetic on floats and float vectors; a float on either side of a vector is widened.
    spirv::Id Add(spirv::Id a, spirv::Id b);
    spirv::Id Sub(spirv::Id a, spirv::Id b);
    spirv::Id Mul(spirv::Id a, spirv::Id b);
    spirv::Id Div(spirv::Id a, spirv::Id b);
    spirv::Id X(spirv::Id v, int comp) { return Extract(v, (std::uint32_t)comp); }
    spirv::Id Swz(spirv::Id v, const std::vector<std::uint32_t>& comps) { return Shuffle(v, v, comps); }
    spirv::Id Gt(spirv::Id a, spirv::Id b) { return Cmp(spirv::OpFOrdGreaterThan, a, b); }
    spirv::Id F(float v) { return CFloat(v); }

    /// Ends `main` and returns the module's words (empty when a uniform name was unknown).
    std::vector<std::uint32_t> Finish();

private:
    spirv::Id Widened(spirv::Id a, spirv::Id like);
    spirv::Id Arith(spirv::Op op, spirv::Id a, spirv::Id b);
    const ShaderDesc& m_desc;
    spirv::Id m_ubo = 0;
    std::vector<spirv::Id> m_tex;
    std::map<int, spirv::Id> m_in;
    bool m_bad = false;
};

} // namespace rhi
} // namespace okay
