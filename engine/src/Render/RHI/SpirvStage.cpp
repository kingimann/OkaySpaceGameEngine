// Hand-built SPIR-V stages with the RHI's Vulkan rules, and the check of a description's SPIR-V (see SpirvStage.hpp and
// RHI.hpp, ShaderDesc::spirvVertex). Written by us from the SPIR-V specification and the RHI's binding rules.
#include "okay/Render/RHI/SpirvStage.hpp"

#include <algorithm>
#include <cstring>

namespace okay {
namespace rhi {

namespace {
spirv::MemberType MemberOf(UniformType t) {
    switch (t) {
        case UniformType::Float: return spirv::MemberType::Float;
        case UniformType::Vec2: return spirv::MemberType::Vec2;
        case UniformType::Vec3: return spirv::MemberType::Vec3;
        case UniformType::Vec4: return spirv::MemberType::Vec4;
        case UniformType::Mat4: return spirv::MemberType::Mat4;
        case UniformType::Int: return spirv::MemberType::Int;
    }
    return spirv::MemberType::Float;
}
// The description's uniform fields in byte order (a Block's members are declared in increasing Offset order).
std::vector<std::size_t> FieldOrder(const ShaderDesc& d) {
    std::vector<std::size_t> order(d.uniforms.size());
    for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return d.uniforms[a].offset < d.uniforms[b].offset; });
    return order;
}
} // namespace

SpirvStage::SpirvStage(spirv::ExecModel stage, const ShaderDesc& d) : spirv::Module(stage), m_desc(d) {
    if (d.uniformBytes > 0 && !d.uniforms.empty()) {
        std::vector<spirv::BlockMember> mem;
        for (std::size_t i : FieldOrder(d)) mem.push_back(spirv::BlockMember{d.uniforms[i].name, MemberOf(d.uniforms[i].type), d.uniforms[i].offset});
        m_ubo = UniformBlock(mem, spirv::kRhiSet, spirv::kRhiUniformBinding, "U");
    }
    if (stage == spirv::ExecModel::Fragment)
        for (std::size_t i = 0; i < d.textures.size(); ++i)
            m_tex.push_back(SampledImage(spirv::kRhiSet, spirv::kRhiFirstTextureBinding + (std::uint32_t)i, d.textures[i].c_str()));
    BeginMain();
}

spirv::Id SpirvStage::U(const char* name) {
    const std::vector<std::size_t> order = FieldOrder(m_desc);
    for (std::size_t k = 0; k < order.size(); ++k)
        if (m_desc.uniforms[order[k]].name == name && m_ubo) return Member(m_ubo, (std::uint32_t)k);
    m_bad = true;
    return CFloat(0.0f);
}

spirv::Id SpirvStage::In(int location, int n) {
    auto it = m_in.find(location);
    if (it == m_in.end()) {
        const bool vs = Stage() == spirv::ExecModel::Vertex;
        const std::string name = (vs ? "a" : "v") + std::to_string(location);
        it = m_in.emplace(location, Input(TVec(n), location, name.c_str())).first;
    }
    return Load(it->second);
}

void SpirvStage::Out(int location, spirv::Id value) {
    const bool vs = Stage() == spirv::ExecModel::Vertex;
    const std::string name = vs ? "v" + std::to_string(location) : std::string("outColor");
    Store(Output(TypeOf(value), location, name.c_str()), value);
}

void SpirvStage::Position(spirv::Id clip) {
    // rhiClip for Vulkan: z' = (z + w) / 2 (depth 0..1); x and y unchanged (see RHI.hpp).
    const spirv::Id var = BuiltInVar(spirv::Output, TVec(4), spirv::BuiltInPosition, "gl_Position");
    const spirv::Id z = X(clip, 2), w = X(clip, 3);
    const spirv::Id z2 = Bin(spirv::OpFMul, Bin(spirv::OpFAdd, z, w), CFloat(0.5f));
    Store(var, Join({X(clip, 0), X(clip, 1), z2, w}));
}

spirv::Id SpirvStage::Tex(int slot, spirv::Id uv) {
    if (slot < 0 || (std::size_t)slot >= m_tex.size()) { m_bad = true; return CVec({0, 0, 0, 0}); }
    return Sample(m_tex[(std::size_t)slot], uv);
}

spirv::Id SpirvStage::Join(const std::vector<spirv::Id>& parts) {
    int n = 0;
    for (spirv::Id p : parts) n += Width(TypeOf(p));
    return Construct(TVec(n), parts);
}

spirv::Id SpirvStage::Widened(spirv::Id a, spirv::Id like) {
    const int wa = Width(TypeOf(a)), wl = Width(TypeOf(like));
    return wa == 1 && wl > 1 ? Splat(a, wl) : a;
}
spirv::Id SpirvStage::Arith(spirv::Op op, spirv::Id a, spirv::Id b) { return Bin(op, Widened(a, b), Widened(b, a)); }
spirv::Id SpirvStage::Add(spirv::Id a, spirv::Id b) { return Arith(spirv::OpFAdd, a, b); }
spirv::Id SpirvStage::Sub(spirv::Id a, spirv::Id b) { return Arith(spirv::OpFSub, a, b); }
spirv::Id SpirvStage::Div(spirv::Id a, spirv::Id b) { return Arith(spirv::OpFDiv, a, b); }
spirv::Id SpirvStage::Mul(spirv::Id a, spirv::Id b) {
    const int wa = Width(TypeOf(a)), wb = Width(TypeOf(b));
    if (wa > 1 && wb == 1) return Emit(spirv::OpVectorTimesScalar, TypeOf(a), {a, b});
    if (wb > 1 && wa == 1) return Emit(spirv::OpVectorTimesScalar, TypeOf(b), {b, a});
    return Bin(spirv::OpFMul, a, b);
}

std::vector<std::uint32_t> SpirvStage::Finish() {
    EndMain();
    if (m_bad) return {};
    return spirv::Module::Finish();
}

// ---- ValidateSpirvDesc ----------------------------------------------------------------------------------------------

std::string ValidateSpirvDesc(const ShaderDesc& d) {
    if (d.spirvVertex.empty() || d.spirvFragment.empty()) return "no SPIR-V";
    spirv::ModuleInfo vi, fi;
    std::string e = spirv::Validate(d.spirvVertex, &vi);
    if (!e.empty()) return "vertex SPIR-V: " + e;
    e = spirv::Validate(d.spirvFragment, &fi);
    if (!e.empty()) return "fragment SPIR-V: " + e;
    if (vi.stage != spirv::ExecModel::Vertex) return "the vertex SPIR-V is not a Vertex entry point";
    if (fi.stage != spirv::ExecModel::Fragment) return "the fragment SPIR-V is not a Fragment entry point";
    if (!vi.writesPosition) return "the vertex SPIR-V does not write Position";
    for (int loc : vi.inputLocations)
        if (loc < 0 || (std::size_t)loc >= d.attributes.size()) return "the vertex SPIR-V reads location " + std::to_string(loc) + ", which is not an attribute";
    for (int loc : fi.inputLocations)
        if (std::find(vi.outputLocations.begin(), vi.outputLocations.end(), loc) == vi.outputLocations.end())
            return "the fragment SPIR-V reads varying " + std::to_string(loc) + ", which the vertex stage does not write";
    if (fi.outputLocations.size() != 1 || fi.outputLocations[0] != 0) return "the fragment SPIR-V must write exactly location 0";
    for (const spirv::ModuleInfo* m : {&vi, &fi})
        for (std::uint32_t b : m->bindings) {
            const std::uint32_t set = b >> 16, binding = b & 0xFFFFu;
            if (set != spirv::kRhiSet) return "a resource outside descriptor set 0";
            if (binding == spirv::kRhiUniformBinding) {
                if (d.uniformBytes == 0) return "the SPIR-V reads a uniform block the description does not have";
            } else if (binding - spirv::kRhiFirstTextureBinding >= d.textures.size()) {
                return "the SPIR-V reads binding " + std::to_string(binding) + ", which is not a texture slot of the description";
            }
        }
    return std::string();
}

} // namespace rhi
} // namespace okay
