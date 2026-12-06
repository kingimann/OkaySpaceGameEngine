// OkayRenderer shader compile (see okay/Render/OkayRenderer/ShaderCompile.hpp). D3DCompile's use is written from
// Microsoft's documentation of the function (d3dcompiler.h: source, entry point, target profile, flags, code and error
// blobs). Written by us.
#include "okay/Render/OkayRenderer/ShaderCompile.hpp"
#include "okay/Render/OkayRenderer/ShaderCache.hpp"   // the runtime cache BuildProgram reads first

#if defined(_WIN32) && !defined(OKAY_XBOX_UWP)
#define OKAY_OKR_HAS_D3DCOMPILE 1
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3dcompiler.h>
#endif

namespace okay {
namespace okr {

bool CanCompileTarget(ShaderTarget target, std::string* why) {
    if (target != ShaderTarget::Dxbc) return true;
#ifdef OKAY_OKR_HAS_D3DCOMPILE
    return true;
#else
    if (why) *why = "Direct3D bytecode is made by Microsoft's D3DCompile, which exists only on Windows desktop";
    return false;
#endif
}

bool CompileHlsl(const std::string& hlsl, oshader::Stage stage, std::vector<std::uint8_t>& out, std::string& error) {
    out.clear();
#ifdef OKAY_OKR_HAS_D3DCOMPILE
    ID3DBlob* code = nullptr;
    ID3DBlob* errs = nullptr;
    const char* profile = stage == oshader::Stage::Vertex ? "vs_5_0" : stage == oshader::Stage::Fragment ? "ps_5_0" : "cs_5_0";
    const HRESULT hr = D3DCompile(hlsl.data(), (SIZE_T)hlsl.size(), "okayshader", nullptr, nullptr, "main", profile,
                                  D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &errs);
    if (FAILED(hr) || !code) {
        error = "D3DCompile (" + std::string(profile) + ") failed";
        if (errs) { error += ": " + std::string((const char*)errs->GetBufferPointer(), errs->GetBufferSize()); errs->Release(); }
        if (code) code->Release();
        return false;
    }
    const std::uint8_t* p = (const std::uint8_t*)code->GetBufferPointer();
    out.assign(p, p + code->GetBufferSize());
    code->Release();
    if (errs) errs->Release();
    return true;
#else
    (void)hlsl; (void)stage;
    CanCompileTarget(ShaderTarget::Dxbc, &error);
    return false;
#endif
}

ProgramBinaries BuildProgram(const oshader::CompiledProgram& p, ShaderTarget target) {
    ProgramBinaries b;
    b.target = target;
    if (!p.ok) { b.error = p.FirstError(); return b; }
    if (target == ShaderTarget::Spirv && (p.isCompute ? p.compute.spirv.empty() : (p.vertex.spirv.empty() || p.fragment.spirv.empty()))) {
        b.error = "the program was compiled without SPIR-V (ProgramOptions::spirv)";
        return b;
    }
    b.info.name = p.name;
    b.info.props = p.props;
    b.info.textures = p.textures;
    b.info.writesColor = p.writesColor;
    b.info.hasSurface = p.hasSurface;
    b.info.surfaceUnlit = p.surfaceUnlit;
    b.info.surfaceWritesAlpha = p.surfaceWritesAlpha;
    b.info.isCompute = p.isCompute;
    b.info.buffers = p.buffers;
    if (p.isCompute) {
        std::vector<std::uint8_t> ccode;
        if (target == ShaderTarget::Dxbc) {
            std::string err;
            if (!CompileHlsl(p.compute.hlsl, oshader::Stage::Compute, ccode, err)) { b.error = err; return b; }
        }
        b.compute = WriteShaderBinary(MakeStageBinary(p, oshader::Stage::Compute, target, ccode));
        b.ok = true;
        return b;
    }
    std::vector<std::uint8_t> vcode, fcode;
    if (target == ShaderTarget::Dxbc) {
        std::string err;
        if (!CompileHlsl(p.vertex.hlsl, oshader::Stage::Vertex, vcode, err) || !CompileHlsl(p.fragment.hlsl, oshader::Stage::Fragment, fcode, err)) {
            b.error = err;
            return b;
        }
    }
    b.vertex = WriteShaderBinary(MakeStageBinary(p, oshader::Stage::Vertex, target, vcode));
    b.fragment = WriteShaderBinary(MakeStageBinary(p, oshader::Stage::Fragment, target, fcode));
    b.ok = true;
    return b;
}

ProgramBinaries BuildProgram(const std::string& source, const oshader::ProgramOptions& options, ShaderTarget target, const std::string& file) {
    // An exported game's precompiled programs (SetRuntimeShaderCache): a hit needs no compiler.
    if (ShaderCache* c = RuntimeShaderCache()) return c->Build(source, options, target, file);
    return CompileProgramUncached(source, options, target, file);
}

ProgramBinaries CompileProgramUncached(const std::string& source, const oshader::ProgramOptions& options, ShaderTarget target,
                                       const std::string& file) {
    oshader::ProgramOptions o = options;
    o.spirv = target == ShaderTarget::Spirv;   // only pay for the modules when they are the output
    const oshader::CompiledProgram p = oshader::CompileProgram(source, o);
    ProgramBinaries b = BuildProgram(p, target);
    if (!p.ok) b.error = p.FirstError(file);
    return b;
}

bool ShaderTargetFor(Backend b, ShaderTarget& out) {
    switch (b) {
        case Backend::OpenGL: case Backend::Noop: out = ShaderTarget::Glsl; return true;
        case Backend::Vulkan: out = ShaderTarget::Spirv; return true;
        case Backend::Metal: out = ShaderTarget::Msl; return true;
        case Backend::Direct3D11: case Backend::Direct3D12: out = ShaderTarget::Dxbc; return true;
        default: return false;
    }
}

std::vector<UniformDecl> UniformsOf(const ProgramBinaries& b) {
    std::vector<UniformDecl> out;
    for (const std::vector<std::uint8_t>* file : {&b.vertex, &b.fragment, &b.compute}) {
        ShaderBinary sb;
        if (file->empty() || !ReadShaderBinary(file->data(), file->size(), sb)) continue;
        for (const BinaryUniform& u : sb.uniforms) {
            if (IsPredefinedUniform(u.name)) continue;
            if ((u.type & 0x0F) == kUniformBuffer && !(u.type & kUniformSamplerBit)) continue;   // a Vulkan storage buffer entry
            bool seen = false;
            for (const UniformDecl& d : out) if (d.name == u.name) seen = true;
            if (seen) continue;
            UniformDecl d;
            d.name = u.name;
            const std::uint8_t t = (std::uint8_t)(u.type & 0x0F);
            d.type = (u.type & kUniformSamplerBit) || t == kUniformSampler ? ((u.type & kUniformCompareBit) ? UniformType::ShadowSampler : UniformType::Sampler)
                     : t == kUniformMat4 ? UniformType::Mat4 : UniformType::Vec4;
            d.count = d.type == UniformType::Sampler || d.type == UniformType::ShadowSampler ? 1 : u.num;
            out.push_back(d);
        }
    }
    return out;
}

ShaderLanguage LanguageOf(ShaderTarget t) {
    switch (t) {
        case ShaderTarget::Glsl: return ShaderLanguage::Glsl430;
        case ShaderTarget::Spirv: return ShaderLanguage::SpirV;
        case ShaderTarget::Msl: return ShaderLanguage::Msl;
        case ShaderTarget::Dxbc: return ShaderLanguage::Hlsl5;
    }
    return ShaderLanguage::None;
}

ProgramDesc ToProgramDesc(const ProgramBinaries& b) {
    ProgramDesc d;
    d.name = b.info.name;
    ProgramBinary pb;
    pb.language = LanguageOf(b.target);
    pb.vertex = b.vertex;
    pb.fragment = b.fragment;
    d.binaries.push_back(std::move(pb));
    d.uniforms = UniformsOf(b);
    return d;
}

ComputeProgramDesc ToComputeProgramDesc(const ProgramBinaries& b) {
    ComputeProgramDesc d;
    d.name = b.info.name;
    ComputeBinary cb;
    cb.language = LanguageOf(b.target);
    cb.code = b.compute;
    d.binaries.push_back(std::move(cb));
    d.uniforms = UniformsOf(b);
    return d;
}

bool BackendShadersAvailable(Backend b, bool inCache, std::string* why) {
    ShaderTarget t;
    if (!ShaderTargetFor(b, t)) { if (why) *why = std::string(BackendName(b)) + " takes no bgfx shaders"; return false; }
    if (inCache) return true;
    return CanCompileTarget(t, why);
}

} // namespace okr
} // namespace okay
