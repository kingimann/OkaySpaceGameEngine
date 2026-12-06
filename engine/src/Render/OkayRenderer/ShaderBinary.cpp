// bgfx's shader container: writer, reader and the stage builder. See okay/Render/OkayRenderer/ShaderBinary.hpp for the
// layout and where it was read from. Written by us.
#include "okay/Render/OkayRenderer/ShaderBinary.hpp"
#include "okay/Core/StringId.hpp"

#include <cstring>

namespace okay {
namespace okr {

const char* ShaderTargetName(ShaderTarget t) {
    switch (t) {
        case ShaderTarget::Glsl: return "glsl";
        case ShaderTarget::Spirv: return "spirv";
        case ShaderTarget::Msl: return "msl";
        case ShaderTarget::Dxbc: return "dxbc";
    }
    return "?";
}
bool ShaderTargetFromName(const std::string& name, ShaderTarget& out) {
    for (int i = 0; i < kShaderTargetCount; ++i)
        if (name == ShaderTargetName((ShaderTarget)i)) { out = (ShaderTarget)i; return true; }
    return false;
}

namespace {

void Put8(std::vector<std::uint8_t>& o, std::uint8_t v) { o.push_back(v); }
void Put16(std::vector<std::uint8_t>& o, std::uint16_t v) { o.push_back((std::uint8_t)v); o.push_back((std::uint8_t)(v >> 8)); }
void Put32(std::vector<std::uint8_t>& o, std::uint32_t v) { for (int i = 0; i < 4; ++i) o.push_back((std::uint8_t)(v >> (8 * i))); }

struct Reader {
    const std::uint8_t* p;
    std::size_t n, at = 0;
    bool ok = true;
    bool Need(std::size_t k) { if (!ok || k > n - at) ok = false; return ok; }
    std::uint8_t U8() { if (!Need(1)) return 0; return p[at++]; }
    std::uint16_t U16() { if (!Need(2)) return 0; const std::uint16_t v = (std::uint16_t)(p[at] | (p[at + 1] << 8)); at += 2; return v; }
    std::uint32_t U32() {
        if (!Need(4)) return 0;
        const std::uint32_t v = (std::uint32_t)p[at] | ((std::uint32_t)p[at + 1] << 8) | ((std::uint32_t)p[at + 2] << 16) | ((std::uint32_t)p[at + 3] << 24);
        at += 4;
        return v;
    }
};

// The engine's string hash (StringId, FNV-1a 64) folded to 32 bits.
std::uint32_t Fnv32(const std::string& s) {
    const std::uint64_t h = StringId::HashOf(s);
    return (std::uint32_t)(h ^ (h >> 32));
}

} // namespace

std::vector<std::uint8_t> WriteShaderBinary(const ShaderBinary& b) {
    std::vector<std::uint8_t> o;
    o.reserve(64 + b.code.size() + b.uniforms.size() * 32);
    Put8(o, (std::uint8_t)b.kind); Put8(o, 'S'); Put8(o, 'H'); Put8(o, b.version);
    Put32(o, b.hashIn);
    Put32(o, b.hashOut);
    Put32(o, b.rawSrvMask);
    Put32(o, b.rawUavMask);
    Put16(o, (std::uint16_t)b.uniforms.size());
    for (const BinaryUniform& u : b.uniforms) {
        const std::size_t len = u.name.size() > 255 ? 255 : u.name.size();
        Put8(o, (std::uint8_t)len);
        o.insert(o.end(), u.name.begin(), u.name.begin() + (std::ptrdiff_t)len);
        Put8(o, u.type);
        Put16(o, u.num);
        Put16(o, u.regIndex);
        Put16(o, u.regCount);
        Put8(o, u.texComponent);
        Put8(o, u.texDimension);
        Put16(o, u.texFormat);
    }
    if (b.kind == 'C' && b.hasNumThreads) for (int k = 0; k < 3; ++k) Put16(o, b.numThreads[k]);
    Put32(o, (std::uint32_t)b.code.size());
    o.insert(o.end(), b.code.begin(), b.code.end());
    Put8(o, 0);
    Put8(o, (std::uint8_t)b.attributes.size());
    for (std::uint16_t a : b.attributes) Put16(o, a);
    Put16(o, b.blockSize);
    return o;
}

namespace {
bool ReadBgfxContainer(const std::uint8_t* data, std::size_t size, ShaderBinary& out, std::string* error, bool numThreads) {
    auto fail = [&](const char* why) { if (error) *error = why; return false; };
    if (!data && size) return fail("no data");
    Reader r{data, size};
    out = ShaderBinary();
    const std::uint8_t k = r.U8(), s1 = r.U8(), s2 = r.U8(), ver = r.U8();
    if (!r.ok) return fail("shorter than the magic");
    if ((k != 'V' && k != 'F' && k != 'C') || s1 != 'S' || s2 != 'H') return fail("not a bgfx shader (bad magic)");
    if (ver < 12) return fail("a container version older than 12 (bgfx refuses those)");
    out.kind = (char)k; out.version = ver;
    out.hashIn = r.U32();
    out.hashOut = r.U32();
    out.rawSrvMask = r.U32();
    out.rawUavMask = r.U32();
    const std::uint16_t count = r.U16();
    if (!r.ok) return fail("the header is cut short");
    for (std::uint16_t i = 0; i < count; ++i) {
        BinaryUniform u;
        const std::uint8_t len = r.U8();
        if (!r.Need(len)) return fail("a uniform name runs past the end");
        u.name.assign((const char*)data + r.at, len);
        r.at += len;
        u.type = r.U8();
        u.num = ver >= 14 ? r.U16() : r.U8();
        u.regIndex = r.U16();
        u.regCount = r.U16();
        u.texComponent = r.U8();
        u.texDimension = r.U8();
        u.texFormat = r.U16();
        if (!r.ok) return fail("a uniform runs past the end");
        out.uniforms.push_back(u);
    }
    if (k == 'C' && numThreads) {
        out.hasNumThreads = true;
        for (int q = 0; q < 3; ++q) out.numThreads[q] = r.U16();
    }
    const std::uint32_t codeSize = r.U32();
    if (!r.ok || !r.Need((std::size_t)codeSize + 1)) return fail("the code runs past the end");
    out.code.assign(data + r.at, data + r.at + codeSize);
    r.at += codeSize;
    if (data[r.at] != 0) return fail("the code is not followed by a 0 byte");
    r.at += 1;
    const std::uint8_t nAttr = r.U8();
    for (std::uint8_t i = 0; i < nAttr; ++i) out.attributes.push_back(r.U16());
    out.blockSize = r.U16();
    if (!r.ok) return fail("the attribute list or the block size is cut short");
    if (r.at != size) return fail("bytes after the end of the shader");
    return true;
}
} // namespace

bool ReadShaderBinary(const std::uint8_t* data, std::size_t size, ShaderBinary& out, std::string* error) {
    if (ReadBgfxContainer(data, size, out, error, false)) return true;
    if (size >= 1 && data && data[0] == 'C') {   // a Metal compute container carries the workgroup size before the code
        std::string second;
        if (ReadBgfxContainer(data, size, out, &second, true)) { if (error) error->clear(); return true; }
    }
    return false;
}

std::uint16_t AttributeId(const std::string& n) {
    // bgfx vertexlayout.cpp: the ids are fixed by bgfx and never change (they are stored in shader files).
    static const struct { const char* n; std::uint16_t id; } k[] = {
        {"a_position", 0x0001}, {"a_normal", 0x0002}, {"a_tangent", 0x0003}, {"a_bitangent", 0x0004},
        {"a_color0", 0x0005}, {"a_color1", 0x0006}, {"a_color2", 0x0018}, {"a_color3", 0x0019},
        {"a_indices", 0x000e}, {"a_weight", 0x000f},
        {"a_texcoord0", 0x0010}, {"a_texcoord1", 0x0011}, {"a_texcoord2", 0x0012}, {"a_texcoord3", 0x0013},
        {"a_texcoord4", 0x0014}, {"a_texcoord5", 0x0015}, {"a_texcoord6", 0x0016}, {"a_texcoord7", 0x0017},
    };
    for (const auto& e : k) if (n == e.n) return e.id;
    // Per-instance data i_data<n>: 0x0100 + n (vertexlayout.cpp's instance ids).
    if (n.size() > 6 && n.compare(0, 6, "i_data") == 0) {
        int v = 0;
        for (std::size_t i = 6; i < n.size(); ++i) { if (n[i] < '0' || n[i] > '9') return 0; v = v * 10 + (n[i] - '0'); if (v > 15) return 0; }
        return (std::uint16_t)(0x0100 + v);
    }
    return 0;
}

bool IsPredefinedUniform(const std::string& name) {
    static const char* k[] = {"u_viewRect", "u_viewTexel", "u_view", "u_invView", "u_proj", "u_invProj", "u_viewProj", "u_invViewProj",
                              "u_model", "u_modelView", "u_invModelView", "u_modelViewProj", "u_alphaRef4", "bgfx_indirectArgBase",
                              "bgfx_numWorkGroups"};
    for (const char* x : k) if (name == x) return true;
    return false;
}

std::uint32_t VaryingHash(const oshader::CompiledProgram& p) {
    std::string s;
    for (const oshader::ProgramVarying& v : p.varyings) s += std::string(oshader::TypeName(v.type)) + " " + v.name + ";";
    const std::uint32_t h = Fnv32(s);
    return h ? h : 1u;
}

ShaderBinary MakeStageBinary(const oshader::CompiledProgram& p, oshader::Stage stage, ShaderTarget target,
                             const std::vector<std::uint8_t>& code) {
    using oshader::ProgramUniform;
    const bool frag = stage == oshader::Stage::Fragment;
    const oshader::ProgramStage& L = p.StageOf(stage);
    const bool comp = stage == oshader::Stage::Compute;
    ShaderBinary b;
    b.kind = comp ? 'C' : frag ? 'F' : 'V';
    if (comp) {   // no stage pairs with it: both hashes name the program's buffers
        std::string bufs;
        for (const oshader::ProgramBuffer& pb : p.buffers) bufs += pb.name + ";";
        b.hashIn = b.hashOut = Fnv32("compute:" + bufs) | 1u;
        if (target == ShaderTarget::Msl) {
            b.hasNumThreads = true;
            for (int k = 0; k < 3; ++k) b.numThreads[k] = (std::uint16_t)p.localSize[k];
        }
    } else if (frag) {
        b.hashIn = VaryingHash(p);
        b.hashOut = kFragDataValid | (p.writesColor ? 1u : 0u);   // colour 0 is a float vec4 (2 bits per output, 1 = float)
    } else {
        std::string attrs;
        for (const oshader::ProgramAttribute& a : p.attributes) attrs += a.name + ";";
        b.hashIn = Fnv32(attrs) | 1u;
        b.hashOut = VaryingHash(p);
    }
    for (const ProgramUniform& u : L.uniforms) {
        BinaryUniform bu;
        bu.name = u.name;
        bu.num = (std::uint16_t)u.count;
        if (u.kind == ProgramUniform::Kind::Sampler) {
            bu.type = (std::uint8_t)(kUniformSampler | kUniformSamplerBit | (u.compare ? kUniformCompareBit : 0));
            bu.regIndex = (std::uint16_t)(u.offset + (target == ShaderTarget::Spirv ? kVulkanBindShift : 0));
            bu.regCount = target == ShaderTarget::Spirv ? 0 : 1;
            bu.texComponent = 0x00;   // float
            bu.texDimension = u.cube ? kTexDimensionCube : kTexDimension2D;
        } else {
            const bool mat = u.kind == ProgramUniform::Kind::Mat4;
            bu.type = mat ? kUniformMat4 : kUniformVec4;
            bu.regIndex = (std::uint16_t)u.offset;
            bu.regCount = (std::uint16_t)(u.count * (mat ? 4 : 1));
        }
        if (frag) bu.type = (std::uint8_t)(bu.type | kUniformFragmentBit);
        b.uniforms.push_back(bu);
    }
    // Vulkan finds a stage's buffers in the table (bgfx renderer_vk.cpp: type End, regIndex = binding 2 + stage,
    // regCount = the storage buffer descriptor id). The other renderers bind buffers by stage alone. A vertex or fragment
    // stage lists the buffers it reads.
    if (target == ShaderTarget::Spirv)
        for (const oshader::ProgramBuffer& pb : p.buffers) {
            if (!comp && !(frag ? pb.inFragment : pb.inVertex)) continue;
            BinaryUniform bu;
            bu.name = "okb_" + pb.name;
            bu.type = kUniformBuffer;
            bu.num = 1;
            bu.regIndex = (std::uint16_t)(pb.stage + kVulkanBindShift);
            bu.regCount = kVulkanStorageBuffer;
            b.uniforms.push_back(bu);
        }
    // Direct3D: an indirect buffer is a raw buffer in our HLSL (RWByteAddressBuffer: Store4 and InterlockedAdd at byte
    // addresses). bgfx binds a raw view only where the container's raw UAV mask has the stage's bit; without it, it binds
    // its typed R32G32B32A32_UINT view, which a byte-address buffer cannot use (seen on WARP: most commands never drew).
    if (comp && target == ShaderTarget::Dxbc)
        for (const oshader::ProgramBuffer& pb : p.buffers)
            if (pb.indirect && pb.stage >= 0 && pb.stage < 32) b.rawUavMask |= 1u << (unsigned)pb.stage;
    if (!frag && !comp)
        for (const oshader::ProgramAttribute& a : p.attributes) b.attributes.push_back(AttributeId(a.name));
    b.blockSize = (std::uint16_t)L.blockSize;
    switch (target) {
        case ShaderTarget::Glsl: b.code.assign(L.glsl.begin(), L.glsl.end()); break;
        case ShaderTarget::Msl: b.code.assign(L.msl.begin(), L.msl.end()); break;
        case ShaderTarget::Spirv:
            b.code.resize(L.spirv.size() * 4);
            for (std::size_t i = 0; i < L.spirv.size(); ++i)
                for (int k = 0; k < 4; ++k) b.code[i * 4 + (std::size_t)k] = (std::uint8_t)(L.spirv[i] >> (8 * k));
            break;
        case ShaderTarget::Dxbc: b.code = code; break;
    }
    if (!code.empty() && target != ShaderTarget::Dxbc) b.code = code;
    return b;
}

} // namespace okr
} // namespace okay
