// okay-winrun's own d3dcompiler_47.dll: D3DCompile on our own HLSL compiler (hlsl.cpp), D3DCreateBlob, and the
// ID3DBlob object they hand out.
//
// Written from Microsoft's documentation of D3DCompile (its parameters, D3D_SHADER_MACRO, the error-message blob),
// D3DCreateBlob and ID3D10Blob (GetBufferPointer, GetBufferSize; IID 8BA5FB08-5195-40E2-AC58-0D989C3A0102). Our own code.
#include "blob.hpp"
#include "com.hpp"
#include "hlsl.hpp"
#include "winrun.hpp"

#include <cstring>
#include <vector>

namespace okaywinrun {
namespace {

constexpr Guid kIID_ID3D10Blob = {0x8BA5FB08, 0x5195, 0x40E2, {0xAC, 0x58, 0x0D, 0x98, 0x9C, 0x3A, 0x01, 0x02}};
const Guid* const kBlobIids[] = {&kIID_ID3D10Blob, nullptr};

struct Blob : ComObject {
    std::vector<unsigned char> bytes;
};

void* WINAPI BlobPointer(Blob* self) { return self->bytes.empty() ? nullptr : self->bytes.data(); }
uint64_t WINAPI BlobSize(Blob* self) { return self->bytes.size(); }

const void* const kBlobVtbl[] = {reinterpret_cast<const void*>(&ComQueryInterface), reinterpret_cast<const void*>(&ComAddRef),
                                 reinterpret_cast<const void*>(&ComRelease), reinterpret_cast<const void*>(&BlobPointer),
                                 reinterpret_cast<const void*>(&BlobSize)};

constexpr int32_t kOutOfMemory = static_cast<int32_t>(0x8007000E);
constexpr int32_t kFail = static_cast<int32_t>(0x80004005);
constexpr int32_t kInvalidArg = static_cast<int32_t>(0x80070057);

// D3DCompile(pSrcData, SrcDataSize, pSourceName, pDefines, pInclude, pEntrypoint, pTarget, Flags1, Flags2, ppCode,
// ppErrorMsgs). The flags change nothing here (no optimiser, no debug information). On failure the error blob holds the
// messages as text with a terminating zero, as Microsoft's compiler gives them.
int32_t WINAPI D3DCompile(const void* src, uint64_t size, const char* name, const void* defines, void* /*include*/,
                          const char* entry, const char* target, uint32_t /*flags1*/, uint32_t /*flags2*/, void** code,
                          void** errors) {
    if (code) *code = nullptr;
    if (errors) *errors = nullptr;
    if (!src || !entry || !target || !code) return kInvalidArg;
    std::vector<hlsl::Define> defs;
    if (defines) {
        // D3D_SHADER_MACRO: { LPCSTR Name; LPCSTR Definition; }, ended by a null Name.
        for (const char* const* d = static_cast<const char* const*>(defines); d[0]; d += 2) defs.push_back({d[0], d[1] ? d[1] : ""});
    }
    std::vector<uint8_t> out;
    std::string err;
    const bool ok = hlsl::Compile(std::string(static_cast<const char*>(src), size), name ? name : "", defs, entry, target, out, err);
    if (!ok) {
        if (errors) *errors = NewBlob(err.c_str(), err.size() + 1);
        return kFail;
    }
    *code = NewBlob(out.data(), out.size());
    return *code ? 0 : kOutOfMemory;
}

int32_t WINAPI D3DCreateBlob(uint64_t size, void** blob) {
    if (!blob) return kInvalidArg;
    *blob = NewBlob(nullptr, size);
    return *blob ? 0 : kOutOfMemory;
}

const Export kD3DCompilerExports[] = {
    {"d3dcompiler_47.dll", "D3DCompile", reinterpret_cast<void*>(&D3DCompile)},
    {"d3dcompiler_47.dll", "D3DCreateBlob", reinterpret_cast<void*>(&D3DCreateBlob)},
};
const RegisterExports<sizeof(kD3DCompilerExports) / sizeof(kD3DCompilerExports[0])> gD3DCompilerExports(kD3DCompilerExports);

}  // namespace

void* NewBlob(const void* data, size_t size) {
    Blob* b = NewComObject<Blob>(kBlobVtbl, kBlobIids);
    b->bytes.assign(size, 0);
    if (data && size) std::memcpy(b->bytes.data(), data, size);
    return b;
}

}  // namespace okaywinrun
