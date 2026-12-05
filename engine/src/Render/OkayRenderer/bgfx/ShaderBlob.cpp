// The bgfx shader container: see ShaderBlob.hpp for the layout and where it was worked out from.
#include "ShaderBlob.hpp"
#include "okay/Core/StringId.hpp"

#include <cstring>

namespace okay {
namespace okr {
namespace bgfxblob {

namespace {
void Put8(std::vector<std::uint8_t>& o, std::uint8_t v) { o.push_back(v); }
void Put16(std::vector<std::uint8_t>& o, std::uint16_t v) { o.push_back((std::uint8_t)v); o.push_back((std::uint8_t)(v >> 8)); }
void Put32(std::vector<std::uint8_t>& o, std::uint32_t v) { for (int i = 0; i < 4; ++i) o.push_back((std::uint8_t)(v >> (8 * i))); }

struct Cursor {
    const std::vector<std::uint8_t>& b;
    std::size_t at = 0;
    bool bad = false;
    bool Need(std::size_t n) { if (at + n > b.size()) bad = true; return !bad; }
    std::uint8_t U8() { if (!Need(1)) return 0; return b[at++]; }
    std::uint16_t U16() { if (!Need(2)) return 0; std::uint16_t v = (std::uint16_t)(b[at] | (b[at + 1] << 8)); at += 2; return v; }
    std::uint32_t U32() { if (!Need(4)) return 0; std::uint32_t v = 0; for (int i = 0; i < 4; ++i) v |= (std::uint32_t)b[at + i] << (8 * i); at += 4; return v; }
};
} // namespace

std::vector<std::uint8_t> Write(const Desc& d) {
    std::vector<std::uint8_t> o;
    o.reserve(d.code.size() + 256);
    Put8(o, d.stage == Stage::Vertex ? 'V' : 'F');
    Put8(o, 'S');
    Put8(o, 'H');
    Put8(o, kFormatVersion);
    Put32(o, d.hashIn);
    Put32(o, d.hashOut);
    Put32(o, 0);   // raw SRV bindings
    Put32(o, 0);   // raw UAV bindings
    Put16(o, (std::uint16_t)d.uniforms.size());
    for (const Uniform& u : d.uniforms) {
        const std::size_t n = u.name.size() > 255 ? 255 : u.name.size();
        Put8(o, (std::uint8_t)n);
        o.insert(o.end(), u.name.begin(), u.name.begin() + (std::ptrdiff_t)n);
        Put8(o, u.type);
        Put16(o, u.num);
        Put16(o, u.regIndex);
        Put16(o, u.regCount);
        Put8(o, 0);                 // texComponent
        Put8(o, u.texDimension);
        Put16(o, 0);                // texFormat
    }
    Put32(o, (std::uint32_t)d.code.size());
    o.insert(o.end(), d.code.begin(), d.code.end());
    Put8(o, 0);
    if (d.d3dTail) {
        Put8(o, (std::uint8_t)d.attribs.size());
        for (std::uint16_t a : d.attribs) Put16(o, a);
        Put16(o, d.constantBufferSize);
    }
    return o;
}

Parsed Read(const std::vector<std::uint8_t>& blob) {
    Parsed p;
    Cursor c{blob};
    const std::uint8_t k = c.U8(), s = c.U8(), h = c.U8();
    p.version = c.U8();
    if (c.bad || s != 'S' || h != 'H' || (k != 'V' && k != 'F')) return p;
    p.stage = k == 'V' ? Stage::Vertex : Stage::Fragment;
    p.hashIn = c.U32();
    p.hashOut = c.U32();
    c.U32(); c.U32();
    const std::uint16_t count = c.U16();
    for (std::uint16_t i = 0; i < count && !c.bad; ++i) {
        Uniform u;
        const std::uint8_t n = c.U8();
        if (!c.Need(n)) break;
        u.name.assign((const char*)blob.data() + c.at, n);
        c.at += n;
        u.type = c.U8();
        u.num = c.U16();
        u.regIndex = c.U16();
        u.regCount = c.U16();
        c.U8();
        u.texDimension = c.U8();
        c.U16();
        p.uniforms.push_back(u);
    }
    p.codeSize = c.U32();
    if (c.bad || !c.Need(p.codeSize + 1)) return p;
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
