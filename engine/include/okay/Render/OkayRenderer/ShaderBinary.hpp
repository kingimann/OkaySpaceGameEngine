#pragma once
// ---------------------------------------------------------------------------
// OkayRenderer shader binaries: an .okayshader program as the shader files bgfx's createShader takes.
//
// bgfx loads every shader from one small container (bgfx calls it the shader binary): a header, the uniforms the
// shader reads, the shader code for one renderer, the vertex attributes it reads and the size of its uniform block.
// This file writes and reads that container, and turns a compiled program (OkayShader.hpp, CompileProgram) into one
// container per stage for each target:
//
//   Glsl   OpenGL, OpenGL ES and WebGL: GLSL text without a #version line (bgfx's renderer adds `#version 430` or
//          `#version 300 es`).
//   Spirv  Vulkan: SPIR-V 1.0 written by our own emitter (Spirv.hpp), with bgfx's binding model.
//   Msl    Metal: Metal Shading Language text; bgfx compiles it with newLibraryWithSource at run time. Never compiled
//          here (no Mac): checked by our own text checks only.
//   Dxbc   Direct3D 11 and 12: bytecode made from our HLSL by Microsoft's compiler (D3DCompile in the system's
//          d3dcompiler_47.dll, ShaderCompile.hpp). Only on Windows; nothing on Linux can make or check it.
//
// The container's layout, written from bgfx's readers (bgfx_p.h createShader, and renderer_gl.cpp, renderer_vk.cpp,
// renderer_mtl.cpp and renderer_d3d11.cpp ShaderX::create), version 14, all numbers little-endian:
//   u32 magic         'V','S','H',14 / 'F','S','H',14 (the fourth byte is the version)
//   u32 hashIn, hashOut   vertex hashOut must equal fragment hashIn (createProgram refuses the pair otherwise);
//                     fragment hashOut = 0x80000000 | 2 bits per colour output (1 = float), bgfx's kFragDataValid
//   u32 rawSrvMask, rawUavMask   (0: we bind nothing raw)
//   u16 uniform count, then per uniform:
//       u8 name length, the name (no terminator), u8 type (bgfx UniformType: 0 Sampler, 2 Vec4, 4 Mat4; | 0x10 fragment
//       stage, | 0x20 a sampler), u16 num (array length), u16 regIndex (byte offset in the block; a sampler's texture
//       stage, plus 2 on Vulkan where it is the image's binding), u16 regCount (16-byte registers; 4 per mat4),
//       u8 texComponent (0 float), u8 texDimension (2 = 2D, 4 = cube), u16 texFormat (0)
//   (compute containers for Metal only: u16 x 3, the workgroup size; bgfx's Metal renderer reads it before the code)
//   u32 code size, the code, one 0 byte
//   u8 attribute count, u16 bgfx attribute id each (vertexlayout.cpp's ids: a_position 0x0001, ...)
//   u16 uniform block size in bytes
// No code from bgfx: the layout above is a file format, written here from that description.
// ---------------------------------------------------------------------------
#include "okay/Render/OkayShader.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace okay {
namespace okr {

/// The shader code one bgfx renderer family takes.
enum class ShaderTarget : std::uint8_t { Glsl, Spirv, Msl, Dxbc };
constexpr int kShaderTargetCount = 4;
const char* ShaderTargetName(ShaderTarget t);              ///< "glsl", "spirv", "msl", "dxbc"
bool ShaderTargetFromName(const std::string& name, ShaderTarget& out);

constexpr std::uint8_t kBgfxShaderVersion = 14;            ///< the container version written (bgfx accepts 12 and newer)
constexpr std::uint32_t kFragDataValid = 0x80000000u;

// bgfx UniformType values and type-byte flags.
constexpr std::uint8_t kUniformSampler = 0, kUniformVec4 = 2, kUniformMat4 = 4;
constexpr std::uint8_t kUniformFragmentBit = 0x10, kUniformSamplerBit = 0x20;
constexpr std::uint8_t kUniformBuffer = 1;         ///< bgfx's UniformType::End: in a Vulkan container, a storage buffer entry
constexpr std::uint16_t kVulkanStorageBuffer = 7;  ///< bgfx's descriptor type id of a storage buffer (a buffer entry's regCount on Vulkan)
constexpr std::uint8_t kUniformCompareBit = 0x80;   ///< a sampler read with a depth compare (bgfx masks it off; its WebGPU renderer reads it)
/// A sampler's texDimension byte: 2 = a 2D texture, 4 = a cube texture (bgfx checks that both stages agree, and its
/// Vulkan and Direct3D renderers make the matching view).
constexpr std::uint8_t kTexDimension2D = 0x02, kTexDimensionCube = 0x04;
constexpr std::uint16_t kVulkanBindShift = 2;              ///< bgfx's Vulkan model: texture stage t is the image at binding 2 + t
constexpr std::uint16_t kVulkanSamplerShift = 16;          ///< ... and its sampler at binding 2 + t + 16

struct BinaryUniform {
    std::string name;
    std::uint8_t type = kUniformVec4;
    std::uint16_t num = 1;
    std::uint16_t regIndex = 0, regCount = 0;
    std::uint8_t texComponent = 0, texDimension = 0;
    std::uint16_t texFormat = 0;
};

struct ShaderBinary {
    char kind = 'V';                         ///< 'V' vertex, 'F' fragment, 'C' compute
    std::uint8_t version = kBgfxShaderVersion;
    std::uint32_t hashIn = 0, hashOut = 0;
    std::uint32_t rawSrvMask = 0, rawUavMask = 0;
    std::vector<BinaryUniform> uniforms;
    std::vector<std::uint8_t> code;
    std::vector<std::uint16_t> attributes;   ///< bgfx attribute ids, in input order
    std::uint16_t blockSize = 0;
    bool hasNumThreads = false;              ///< a Metal compute container: numThreads is written before the code
    std::uint16_t numThreads[3] = {1, 1, 1};
};

/// The container's bytes.
std::vector<std::uint8_t> WriteShaderBinary(const ShaderBinary& b);
/// Read a container (versions 12 to 14, as bgfx does). A compute container is read with or without Metal's workgroup
/// size (the one that fits the file exactly). False and `error` set on anything malformed: a short file, a
/// bad magic, a name longer than the file, trailing bytes. Never reads past `size`.
bool ReadShaderBinary(const std::uint8_t* data, std::size_t size, ShaderBinary& out, std::string* error = nullptr);

/// bgfx's id of an attribute name ("a_position" -> 0x0001); 0 for a name bgfx does not know.
std::uint16_t AttributeId(const std::string& name);
/// One of bgfx's own uniforms (u_viewRect, u_model, u_modelViewProj, ...): bgfx sets them and refuses to create them.
bool IsPredefinedUniform(const std::string& name);
/// The hash both stages agree on: the engine string hash of the varyings, folded to 32 bits ("vec2 v_uv;" ...), never 0.
std::uint32_t VaryingHash(const oshader::CompiledProgram& p);

/// One stage of a compiled program as a container for `target`. `code` is the stage's code: for Glsl, Msl and Spirv
/// leave it empty and the program's own text / words are used; Dxbc needs the D3DCompile bytes (ShaderCompile.hpp).
ShaderBinary MakeStageBinary(const oshader::CompiledProgram& p, oshader::Stage stage, ShaderTarget target,
                             const std::vector<std::uint8_t>& code = {});

} // namespace okr
} // namespace okay
