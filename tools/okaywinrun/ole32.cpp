// okay-winrun's own ole32: COM's start and stop, its task memory and PropVariantClear; no COM classes exist.
//
// Written from Microsoft's documentation of CoInitializeEx (S_OK the first time on a thread, S_FALSE after,
// RPC_E_CHANGED_MODE for a different apartment model; COINIT_APARTMENTTHREADED is 0x2), CoUninitialize, CoCreateInstance
// (REGDB_E_CLASSNOTREG when a class is not registered, with *ppv set to null), CoTaskMemAlloc / CoTaskMemRealloc /
// CoTaskMemFree, and PropVariantClear with PROPVARIANT's x64 layout (vt at 0, the value at 8; VT_LPSTR 30 and VT_LPWSTR
// 31 hold task memory). Our own code.
//
// No class is registered, so every CoCreateInstance fails as it does on a Windows without that component: the engine's
// audio then uses its null device (engine/src/Platform/OwnWin32Audio.cpp: Enumerator fails, OpenAudio returns null) and
// the file dialogs their own fallback.
#include "handles.hpp"
#include "winrun.hpp"

#include <cstdlib>
#include <cstring>

#define WINAPI __attribute__((ms_abi))

namespace okaywinrun {
namespace {

constexpr int32_t kOk = 0, kFalse = 1;
constexpr int32_t kChangedMode = static_cast<int32_t>(0x80010106);   // RPC_E_CHANGED_MODE
constexpr int32_t kClassNotRegistered = static_cast<int32_t>(0x80040154);  // REGDB_E_CLASSNOTREG
constexpr int32_t kInvalidArg = static_cast<int32_t>(0x80070057);    // E_INVALIDARG
constexpr int32_t kPointer = static_cast<int32_t>(0x80004003);       // E_POINTER
constexpr uint32_t kApartmentThreaded = 0x2;

thread_local int tComCount = 0;        // CoInitializeEx calls not yet matched by CoUninitialize
thread_local uint32_t tComModel = 0;   // the apartment model of the first one

int32_t WINAPI CoInitializeEx(void* reserved, uint32_t flags) {
    if (reserved) return kInvalidArg;
    const uint32_t model = flags & kApartmentThreaded;
    if (tComCount > 0 && model != tComModel) return kChangedMode;
    if (tComCount++ == 0) { tComModel = model; return kOk; }
    return kFalse;
}
int32_t WINAPI CoInitialize(void* reserved) { return CoInitializeEx(reserved, kApartmentThreaded); }
void WINAPI CoUninitialize() {
    if (tComCount > 0) --tComCount;
}

int32_t WINAPI CoCreateInstance(const void* /*clsid*/, void* /*outer*/, uint32_t /*context*/, const void* /*iid*/, void** out) {
    if (!out) return kPointer;
    *out = nullptr;
    return kClassNotRegistered;
}

void* WINAPI CoTaskMemAlloc(uint64_t bytes) { return std::malloc(bytes ? bytes : 1); }
void* WINAPI CoTaskMemRealloc(void* p, uint64_t bytes) { return std::realloc(p, bytes ? bytes : 1); }
void WINAPI CoTaskMemFree(void* p) { std::free(p); }

int32_t WINAPI PropVariantClear(uint8_t* pv) {
    if (!pv) return kOk;
    uint16_t vt;
    std::memcpy(&vt, pv, 2);
    if (vt == 30 || vt == 31) {  // VT_LPSTR, VT_LPWSTR: the string is task memory
        void* text;
        std::memcpy(&text, pv + 8, 8);
        CoTaskMemFree(text);
    }
    std::memset(pv, 0, 24);  // VT_EMPTY
    return kOk;
}

#define X(name) {"ole32.dll", #name, reinterpret_cast<void*>(&name)}
const Export kOleExports[] = {
    X(CoInitializeEx), X(CoInitialize), X(CoUninitialize), X(CoCreateInstance), X(CoTaskMemAlloc), X(CoTaskMemRealloc),
    X(CoTaskMemFree), X(PropVariantClear),
};
#undef X
const RegisterExports<sizeof(kOleExports) / sizeof(kOleExports[0])> gOleExports(kOleExports);

}  // namespace
}  // namespace okaywinrun
