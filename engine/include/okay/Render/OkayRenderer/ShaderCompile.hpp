#pragma once
// ---------------------------------------------------------------------------
// OkayRenderer shader compile: an .okayshader program (and optionally a surface spliced into it) to the two bgfx shader
// containers (ShaderBinary.hpp) for one target.
//
//   okr::ProgramBinaries b = okr::BuildProgram(source, options, okr::ShaderTarget::Spirv);
//   if (b.ok) { vs = bgfx::createShader(bgfx::copy(b.vertex.data(), ...)); fs = ...; prog = bgfx::createProgram(vs, fs); }
//
// Glsl, Spirv and Msl are made by our own compiler on every platform. Dxbc (Direct3D 11 and 12) needs Microsoft's
// compiler: on Windows desktop D3DCompile (d3dcompiler_47.dll, which ships with Windows and which the engine already
// links) turns our HLSL into Shader Model 5 bytecode; everywhere else, and in the Xbox UWP build (where an app may not
// call D3DCompile), Dxbc can only come from the shader cache (ShaderCache.hpp) filled on a Windows machine.
// UNVERIFIED: the Dxbc path has never run (no Windows here); only its HLSL text is checked, by our tests' text checks.
// ---------------------------------------------------------------------------
#include "okay/Render/OkayRenderer/Device.hpp"
#include "okay/Render/OkayRenderer/ShaderBinary.hpp"
#include "okay/Render/OkayShader.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace okay {
namespace okr {

/// What the engine needs to know about a program to use it (kept in the shader cache with the binaries, so a cache
/// hit needs no compile): its material properties and textures and how it blends.
struct ProgramInfo {
    std::string name;
    std::vector<oshader::Property> props;        ///< uniform "okp_<name>" (vec4) each
    std::vector<oshader::TextureSlot> textures;  ///< sampler "s_<name>" at texture stage i
    bool writesColor = true;
    bool hasSurface = false, surfaceUnlit = false, surfaceWritesAlpha = false;
    bool isCompute = false;                      ///< a compute program (its container is ProgramBinaries::compute)
    std::vector<oshader::ProgramBuffer> buffers; ///< a compute program's buffers (their stages)
};

struct ProgramBinaries {
    bool ok = false;
    std::string error;                     ///< first problem ("file:line:col: error: ..." for a source error)
    ShaderTarget target = ShaderTarget::Glsl;
    std::vector<std::uint8_t> vertex, fragment;   ///< bgfx shader containers (WriteShaderBinary)
    std::vector<std::uint8_t> compute;            ///< a compute program's one container (vertex and fragment stay empty)
    ProgramInfo info;
    bool fromCache = false;                ///< filled from ShaderCache without compiling
};

/// Whether this machine can compile shaders for `target` now. Glsl, Spirv, Msl: always. Dxbc: Windows desktop only.
/// `why` says what is missing when false. A renderer backend whose target cannot be compiled AND whose shaders are not
/// in the cache must not be offered (OkayRenderer's capability check).
bool CanCompileTarget(ShaderTarget target, std::string* why = nullptr);

/// One HLSL stage (CompiledProgram's hlsl text) to Shader Model 5 bytecode with D3DCompile, entry point "main",
/// profile vs_5_0 / ps_5_0 / cs_5_0. False with `error` set on failure, and always false off Windows desktop.
bool CompileHlsl(const std::string& hlsl, oshader::Stage stage, std::vector<std::uint8_t>& out, std::string& error);

/// Compile and wrap both stages. `file` names the source in error messages.
/// With a runtime cache set (SetRuntimeShaderCache, ShaderCache.hpp: an exported game's precompiled programs) a hit there
/// is used and nothing is compiled.
ProgramBinaries BuildProgram(const std::string& source, const oshader::ProgramOptions& options, ShaderTarget target,
                             const std::string& file = std::string());
/// BuildProgram without the runtime cache (what the caches themselves call on a miss).
ProgramBinaries CompileProgramUncached(const std::string& source, const oshader::ProgramOptions& options, ShaderTarget target,
                                       const std::string& file = std::string());
/// The same from an already compiled program (no second compile).
ProgramBinaries BuildProgram(const oshader::CompiledProgram& program, ShaderTarget target);

// ---- Handing a program to the OkayRenderer device --------------------------------------------------------------------
//   okr::ShaderTarget t;
//   if (okr::ShaderTargetFor(dev.GetCaps().backend, t)) {
//       const okr::ProgramBinaries b = cache.Build(source, options, t);
//       if (b.ok) prog = dev.CreateProgram(okr::ToProgramDesc(b));
//   }

/// The target a backend takes: OpenGL and Noop Glsl, Vulkan Spirv, Metal Msl, Direct3D 11 and 12 Dxbc. False for
/// Software and Auto (no bgfx shaders).
bool ShaderTargetFor(Backend b, ShaderTarget& out);
/// Every uniform and sampler either stage reads, read back from the two shader files, without bgfx's own (u_model,
/// u_viewProj, ...: bgfx sets those and refuses to create them).
std::vector<UniformDecl> UniformsOf(const ProgramBinaries& b);
/// The shading language a target's containers are for (Device.hpp ProgramBinary::language): Glsl -> Glsl430,
/// Spirv -> SpirV, Msl -> Msl, Dxbc -> Hlsl5.
ShaderLanguage LanguageOf(ShaderTarget t);
/// A ProgramDesc holding the two built containers (ProgramDesc::binaries) and every uniform they read (UniformsOf), what
/// Device::CreateProgram takes.
ProgramDesc ToProgramDesc(const ProgramBinaries& b);
/// The same for a compute program: what Device::CreateComputeProgram takes.
ComputeProgramDesc ToComputeProgramDesc(const ProgramBinaries& b);
/// Whether a backend can have its programs: its target compiles here, or (Direct3D off Windows, or the Xbox) the caller's
/// shader cache holds them. `why` says what is missing. The capability check: a backend that is false here is not offered.
bool BackendShadersAvailable(Backend b, bool inCache, std::string* why = nullptr);

} // namespace okr
} // namespace okay
