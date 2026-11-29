// okay-winrun's own D3D12SerializeRootSignature (d3d12.dll): a root signature description in, its serialized form
// out, in a container with one RTS0 chunk. No device is needed (Direct3D 12 devices themselves are not available:
// not_available.cpp).
//
// Written from Microsoft's documentation of D3D12SerializeRootSignature and the structures it reads
// (D3D12_ROOT_SIGNATURE_DESC, D3D12_ROOT_PARAMETER and its union, D3D12_DESCRIPTOR_RANGE, D3D12_ROOT_CONSTANTS,
// D3D12_ROOT_DESCRIPTOR, D3D12_STATIC_SAMPLER_DESC) with the x64 layout rules. The RTS0 layout (a header, one 12-byte
// entry per parameter, each parameter's payload in order, then the static samplers as their 13 fields) was worked
// out from the bytes Wine's d3d12.dll writes, used as a black box only; tools/okayms/tests/winrun_d3d/rootsig.c checks
// that ours are the same bytes. Our own code.
#include "blob.hpp"
#include "hlsl.hpp"
#include "winrun.hpp"

#include <cstring>
#include <vector>

#define WINAPI __attribute__((ms_abi))

namespace okaywinrun {
namespace {

constexpr int32_t kInvalidArg = static_cast<int32_t>(0x80070057);
constexpr int32_t kOutOfMemory = static_cast<int32_t>(0x8007000E);

uint32_t U32(const void* base, size_t offset) {
    uint32_t v;
    std::memcpy(&v, static_cast<const uint8_t*>(base) + offset, 4);
    return v;
}
const uint8_t* Ptr(const void* base, size_t offset) {
    const uint8_t* p;
    std::memcpy(&p, static_cast<const uint8_t*>(base) + offset, 8);
    return p;
}
void Put(std::vector<uint8_t>& b, uint32_t v) {
    for (int i = 0; i < 4; ++i) b.push_back(static_cast<uint8_t>(v >> (8 * i)));
}
void Set(std::vector<uint8_t>& b, size_t at, uint32_t v) {
    for (int i = 0; i < 4; ++i) b[at + i] = static_cast<uint8_t>(v >> (8 * i));
}

// x64 layouts: D3D12_ROOT_SIGNATURE_DESC {NumParameters @0, pParameters @8, NumStaticSamplers @16,
// pStaticSamplers @24, Flags @32}; D3D12_ROOT_PARAMETER {ParameterType @0, union @8, ShaderVisibility @24; 32 bytes};
// D3D12_DESCRIPTOR_RANGE 5 UINTs (20 bytes); D3D12_STATIC_SAMPLER_DESC 13 four-byte fields (52 bytes).
bool Serialize(const uint8_t* desc, std::vector<uint8_t>& out) {
    const uint32_t numParams = U32(desc, 0), numSamplers = U32(desc, 16), flags = U32(desc, 32);
    const uint8_t* params = Ptr(desc, 8);
    const uint8_t* samplers = Ptr(desc, 24);
    if ((numParams && !params) || (numSamplers && !samplers)) return false;
    std::vector<uint8_t> b;
    Put(b, 1);  // version 1.0
    Put(b, numParams);
    Put(b, 24);
    Put(b, numSamplers);
    Put(b, 0);  // static samplers' offset, set below
    Put(b, flags);
    const size_t entries = b.size();
    b.resize(entries + 12 * numParams, 0);
    for (uint32_t i = 0; i < numParams; ++i) {
        const uint8_t* p = params + 32 * i;
        const uint32_t type = U32(p, 0);
        Set(b, entries + 12 * i, type);
        Set(b, entries + 12 * i + 4, U32(p, 24));
        Set(b, entries + 12 * i + 8, static_cast<uint32_t>(b.size()));
        switch (type) {
            case 0: {  // descriptor table: the range count, where the ranges are, the ranges
                const uint32_t n = U32(p, 8);
                const uint8_t* ranges = Ptr(p, 16);
                if (n && !ranges) return false;
                Put(b, n);
                Put(b, static_cast<uint32_t>(b.size() + 4));
                for (uint32_t r = 0; r < n; ++r)
                    for (int f = 0; f < 5; ++f) Put(b, U32(ranges, 20 * r + 4 * f));
                break;
            }
            case 1:  // 32-bit constants: register, space, count
                for (int f = 0; f < 3; ++f) Put(b, U32(p, 8 + 4 * f));
                break;
            case 2: case 3: case 4:  // a root CBV, SRV or UAV: register, space
                for (int f = 0; f < 2; ++f) Put(b, U32(p, 8 + 4 * f));
                break;
            default:
                return false;
        }
    }
    Set(b, 16, static_cast<uint32_t>(b.size()));
    for (uint32_t s = 0; s < numSamplers; ++s)
        for (int f = 0; f < 13; ++f) Put(b, U32(samplers, 52 * s + 4 * f));

    // The container: magic, checksum, version 1, total size, one chunk.
    out.assign({'D', 'X', 'B', 'C'});
    out.resize(20, 0);
    Put(out, 1);
    Put(out, static_cast<uint32_t>(36 + 8 + b.size()));
    Put(out, 1);
    Put(out, 36);
    out.insert(out.end(), {'R', 'T', 'S', '0'});
    Put(out, static_cast<uint32_t>(b.size()));
    out.insert(out.end(), b.begin(), b.end());
    hlsl::ContainerChecksum(out.data(), out.size(), &out[4]);
    return true;
}

int32_t WINAPI D3D12SerializeRootSignature(const void* desc, int version, void** blob, void** errors) {
    if (blob) *blob = nullptr;
    if (errors) *errors = nullptr;
    if (!desc || !blob || version != 1) return kInvalidArg;  // D3D_ROOT_SIGNATURE_VERSION_1 only (1.1 has its own call)
    std::vector<uint8_t> out;
    if (!Serialize(static_cast<const uint8_t*>(desc), out)) return kInvalidArg;
    *blob = NewBlob(out.data(), out.size());
    return *blob ? 0 : kOutOfMemory;
}

const Export kD3D12Exports[] = {
    {"d3d12.dll", "D3D12SerializeRootSignature", reinterpret_cast<void*>(&D3D12SerializeRootSignature)},
};
const RegisterExports<sizeof(kD3D12Exports) / sizeof(kD3D12Exports[0])> gD3D12Exports(kD3D12Exports);

}  // namespace
}  // namespace okaywinrun
