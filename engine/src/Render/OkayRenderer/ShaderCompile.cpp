// OkayRenderer shader compile (see okay/Render/OkayRenderer/ShaderCompile.hpp). D3DCompile's use is written from
// Microsoft's documentation of the function (d3dcompiler.h: source, entry point, target profile, flags, code and error
// blobs). Written by us.
#include "okay/Render/OkayRenderer/ShaderCompile.hpp"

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
    const char* profile = stage == oshader::Stage::Vertex ? "vs_5_0" : "ps_5_0";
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
    if (target == ShaderTarget::Spirv && (p.vertex.spirv.empty() || p.fragment.spirv.empty())) {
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
    oshader::ProgramOptions o = options;
    o.spirv = target == ShaderTarget::Spirv;   // only pay for the modules when they are the output
    const oshader::CompiledProgram p = oshader::CompileProgram(source, o);
    ProgramBinaries b = BuildProgram(p, target);
    if (!p.ok) b.error = p.FirstError(file);
    return b;
}

} // namespace okr
} // namespace okay
