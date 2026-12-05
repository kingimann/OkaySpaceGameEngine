// The bgfx shader container: see ShaderBlob.hpp for the layout and where it was worked out from.
#include "ShaderBlob.hpp"
#include "okay/Core/StringId.hpp"
#include "okay/Render/OkayRenderer/ShaderBinary.hpp"

#include <cstring>

namespace okay {
namespace okr {
namespace bgfxblob {

// One writer and reader of the container for the whole engine: the shader pipeline's (okay/Render/OkayRenderer/
// ShaderBinary.hpp). These keep this file's interface for the device's own GLSL / HLSL path.
std::vector<std::uint8_t> Write(const Desc& d) {
    ShaderBinary b;
    b.kind = d.stage == Stage::Vertex ? 'V' : 'F';
    b.version = kFormatVersion;
    b.hashIn = d.hashIn;
    b.hashOut = d.hashOut;
    for (const Uniform& u : d.uniforms) {
        BinaryUniform bu;
        bu.name = u.name; bu.type = u.type; bu.num = u.num; bu.regIndex = u.regIndex; bu.regCount = u.regCount;
        bu.texDimension = u.texDimension;
        b.uniforms.push_back(bu);
    }
    b.code = d.code;
    // The attribute list and block size: bgfx's Direct3D renderers read them; the others stop after the code, so they are
    // always written (empty when the caller has none).
    b.attributes = d.attribs;
    b.blockSize = d.constantBufferSize;
    return WriteShaderBinary(b);
}

Parsed Read(const std::vector<std::uint8_t>& blob) {
    Parsed p;
    ShaderBinary b;
    if (!ReadShaderBinary(blob.data(), blob.size(), b)) return p;
    p.stage = b.kind == 'V' ? Stage::Vertex : Stage::Fragment;
    p.version = b.version;
    p.hashIn = b.hashIn;
    p.hashOut = b.hashOut;
    for (const BinaryUniform& bu : b.uniforms) {
        Uniform u;
        u.name = bu.name; u.type = bu.type; u.num = bu.num; u.regIndex = bu.regIndex; u.regCount = bu.regCount;
        u.texDimension = bu.texDimension;
        p.uniforms.push_back(u);
    }
    p.codeSize = (std::uint32_t)b.code.size();
    p.ok = true;
    return p;
}

std::uint32_t InterfaceHash(const std::string& text) {
    // The engine's string hash (FNV-1a), folded to 31 bits (bit 31 of a fragment hashOut means something to bgfx).
    const std::uint64_t h64 = StringId::HashOf(text);
    std::uint32_t hsh = (std::uint32_t)(h64 ^ (h64 >> 32)) & 0x7fffffffu;
    return hsh ? hsh : 1u;
}

} // namespace bgfxblob
} // namespace okr
} // namespace okay
