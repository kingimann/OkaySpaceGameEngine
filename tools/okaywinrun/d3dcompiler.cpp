// okay-winrun's own d3dcompiler_47.dll: D3DCompile on our own HLSL compiler (hlsl.cpp), D3DCreateBlob, and the
// ID3DBlob object they hand out.
//
// Written from Microsoft's documentation of D3DCompile (its parameters, D3D_SHADER_MACRO, the error-message blob),
// D3DCreateBlob and ID3D10Blob (GetBufferPointer, GetBufferSize; IID 8BA5FB08-5195-40E2-AC58-0D989C3A0102), and of
// ID3DInclude (Open, Close; D3D_INCLUDE_LOCAL / D3D_INCLUDE_SYSTEM; D3D_COMPILE_STANDARD_FILE_INCLUDE). Our own code.
#include "blob.hpp"
#include "com.hpp"
#include "hlsl.hpp"
#include "paths.hpp"
#include "winrun.hpp"

#include <cstring>
#include <fstream>
#include <sstream>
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

// ID3DInclude is not a COM object: its table has Open(this, type, pFileName, pParentData, ppData, pBytes) and
// Close(this, pData).
using IncludeOpen = int32_t(WINAPI*)(void* self, uint32_t type, const char* file, const void* parent, const void** data, uint32_t* bytes);
using IncludeClose = int32_t(WINAPI*)(void* self, const void* data);

bool ReadWhole(const std::string& linuxPath, std::string& text) {
    std::ifstream f(linuxPath, std::ios::binary);
    if (!f) return false;
    std::stringstream s;
    s << f.rdbuf();
    text = s.str();
    return true;
}

// D3DCompile(pSrcData, SrcDataSize, pSourceName, pDefines, pInclude, pEntrypoint, pTarget, Flags1, Flags2, ppCode,
// ppErrorMsgs). The flags change nothing here (no optimiser, no debug information). On failure the error blob holds the
// messages as text with a terminating zero, as Microsoft's compiler gives them. pInclude: null (an #include fails), the
// program's ID3DInclude, or D3D_COMPILE_STANDARD_FILE_INCLUDE ((ID3DInclude*)1: files relative to the source file's
// folder, then to the current folder).
int32_t WINAPI D3DCompile(const void* src, uint64_t size, const char* name, const void* defines, void* include,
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
    hlsl::IncludeFn inc;
    if (include == reinterpret_cast<void*>(1)) {
        std::string dir;
        if (name) {
            const std::string p = LinuxPathFromAnsi(name);
            const size_t slash = p.rfind('/');
            if (slash != std::string::npos) dir = p.substr(0, slash + 1);
        }
        inc = [dir](const std::string& file, bool, std::string& text) {
            const std::string p = LinuxPathFromAnsi(file.c_str());
            return (!p.empty() && p[0] != '/' && !dir.empty() && ReadWhole(dir + p, text)) || ReadWhole(p, text);
        };
    } else if (include) {
        inc = [include](const std::string& file, bool system, std::string& text) {
            void* const* vtbl = *static_cast<void* const* const*>(include);
            const void* data = nullptr;
            uint32_t bytes = 0;
            if (reinterpret_cast<IncludeOpen>(vtbl[0])(include, system ? 1 : 0, file.c_str(), nullptr, &data, &bytes) < 0) return false;
            text.assign(static_cast<const char*>(data), data ? bytes : 0);
            reinterpret_cast<IncludeClose>(vtbl[1])(include, data);
            return true;
        };
    }
    std::vector<uint8_t> out;
    std::string err;
    const bool ok = hlsl::Compile(std::string(static_cast<const char*>(src), size), name ? name : "", defs, entry, target, out, err, inc);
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
