#pragma once
// ---------------------------------------------------------------------------------------------------------------------
// OkayRenderer's bgfx backend: the shader binary bgfx::createShader takes, written by us (docs/rendering/okay_renderer.md,
// "Shaders"). bgfx's own shaderc tool is not used: OkayRenderer hands bgfx the code our own shader paths produce
// (GLSL text, HLSL compiled to DXBC by Direct3D's run-time compiler) inside this container.
//
// Layout (format version 14, worked out from bgfx's reader in src/bgfx_p.h createShader and each renderer's
// ShaderXX::create; all numbers little-endian):
//   u32 magic 'V','S','H',14 (vertex) or 'F','S','H',14 (fragment)
//   u32 hashIn, u32 hashOut          a vertex stage's hashOut must equal its fragment stage's hashIn (bgfx refuses the
//                                    program otherwise); bit 31 of a fragment hashOut is a flag, so it is kept clear
//   u32 srvMask, u32 uavMask         raw buffer bindings: 0 (none)
//   u16 count, then per uniform:     u8 nameLength, name, u8 type (bgfx UniformType | 0x10 fragment | 0x20 sampler),
//                                    u16 num, u16 regIndex (byte offset in the constant buffer; texture register for a
//                                    sampler), u16 regCount (16-byte registers), u8 texComponent, u8 texDimension
//                                    (2 = 2D), u16 texFormat
//   u32 codeSize, code, u8 0
//   u8 attribute count, u16 bgfx attribute id each, u16 constant buffer size in bytes (read by Direct3D only)
// Written and read by okay/Render/OkayRenderer/ShaderBinary.hpp (the shader pipeline's one writer and reader).
// This file includes no bgfx header: the ids it needs are the stable numbers of the format, listed below.
// ---------------------------------------------------------------------------------------------------------------------
#include <cstdint>
#include <string>
#include <vector>

namespace okay {
namespace okr {
namespace bgfxblob {

enum class Stage : std::uint8_t { Vertex, Fragment };

/// bgfx's UniformType numbers (Sampler 0, Vec4 2, Mat3 3, Mat4 4) and the container's flag bits.
constexpr std::uint8_t kTypeSampler = 0, kTypeVec4 = 2, kTypeMat3 = 3, kTypeMat4 = 4;
constexpr std::uint8_t kFragmentBit = 0x10, kSamplerBit = 0x20, kCompareBit = 0x80;
constexpr std::uint8_t kDimension2D = 0x02;
/// bgfx's attribute ids in shader binaries (stable ids, not the enum order).
constexpr std::uint16_t kAttribPosition = 0x0001, kAttribNormal = 0x0002, kAttribTangent = 0x0003,
                        kAttribColor0 = 0x0005, kAttribTexCoord0 = 0x0010, kAttribTexCoord1 = 0x0011;
constexpr std::uint8_t kFormatVersion = 14;

struct Uniform {
    std::string name;
    std::uint8_t type = kTypeVec4;   ///< with the flag bits
    std::uint16_t num = 1;
    std::uint16_t regIndex = 0;
    std::uint16_t regCount = 1;
    std::uint8_t texDimension = 0;
};

struct Desc {
    Stage stage = Stage::Vertex;
    std::uint32_t hashIn = 0, hashOut = 0;
    std::vector<Uniform> uniforms;
    std::vector<std::uint8_t> code;
    bool d3dTail = false;                     ///< kept for callers; the attribute list and block size are always written now (ShaderBinary.hpp)
    std::vector<std::uint16_t> attribs;       ///< vertex stage, Direct3D
    std::uint16_t constantBufferSize = 0;     ///< Direct3D
};

std::vector<std::uint8_t> Write(const Desc& d);

/// What Read found (tests check Write against it).
struct Parsed {
    bool ok = false;
    Stage stage = Stage::Vertex;
    std::uint8_t version = 0;
    std::uint32_t hashIn = 0, hashOut = 0;
    std::vector<Uniform> uniforms;
    std::uint32_t codeSize = 0;
};
Parsed Read(const std::vector<std::uint8_t>& blob);

/// A 31-bit hash of the text that links two stages (the varyings both stages share are named in it).
std::uint32_t InterfaceHash(const std::string& text);

} // namespace bgfxblob
} // namespace okr
} // namespace okay
