// okay-winrun's answers for hardware and services it does not have: Direct3D 11 and 12 and the shader compiler, the
// input method editor (imm32), HID game devices (hid), and the registry (advapi32's RegGetValueW). Each function answers
// as Windows itself documents for a machine without that hardware or service, so a program takes its own fallback:
//
//   D3D11CreateDevice, D3D12CreateDevice, D3D12SerializeRootSignature: DXGI_ERROR_UNSUPPORTED (no Direct3D device); the
//     engine then draws with OpenGL (engine/src/Render/D3D11Renderer.cpp and D3D12Renderer.cpp report the failure, and
//     the renderer choice falls back to GL).
//   D3DCompile: E_FAIL with no code and no message.
//   ImmGetContext: null (Microsoft: a window with no input context, as with no IME installed); the other imm32 calls
//     fail for a null context.
//   HidD_GetProductString: FALSE with ERROR_INVALID_HANDLE; HidP_*: HIDP_STATUS_INVALID_PREPARSED_DATA (there is never a
//     device, so never parsed data); HidP_MaxUsageListLength: 0.
//   RegGetValueW: ERROR_FILE_NOT_FOUND (the value does not exist).
//
// Written from Microsoft's documentation of each function and of the DXGI_ERROR, HIDP_STATUS, IMM_ERROR and system error
// codes named here. Our own code.
#include "handles.hpp"
#include "winrun.hpp"

#define WINAPI __attribute__((ms_abi))

namespace okaywinrun {
namespace {

constexpr int32_t kDxgiUnsupported = static_cast<int32_t>(0x887A0004);  // DXGI_ERROR_UNSUPPORTED
constexpr int32_t kFail = static_cast<int32_t>(0x80004005);             // E_FAIL
constexpr int32_t kHidInvalidPreparsedData = static_cast<int32_t>(0xC0110001);
constexpr int32_t kImmErrorGeneral = -2;                                // IMM_ERROR_GENERAL

// ---- Direct3D ----
int32_t WINAPI D3D11CreateDevice(void*, int, void*, uint32_t, const void*, uint32_t, uint32_t, void** device, int* level,
                                 void** context) {
    if (device) *device = nullptr;
    if (context) *context = nullptr;
    if (level) *level = 0;
    return kDxgiUnsupported;
}
int32_t WINAPI D3D12CreateDevice(void*, int, const void*, void** device) {
    if (device) *device = nullptr;
    return kDxgiUnsupported;
}
int32_t WINAPI D3D12SerializeRootSignature(const void*, int, void** blob, void** errors) {
    if (blob) *blob = nullptr;
    if (errors) *errors = nullptr;
    return kDxgiUnsupported;
}
int32_t WINAPI D3DCompile(const void*, uint64_t, const char*, const void*, void*, const char*, const char*, uint32_t,
                          uint32_t, void** code, void** errors) {
    if (code) *code = nullptr;
    if (errors) *errors = nullptr;
    return kFail;
}

// ---- input method editor: no input context ----
void* WINAPI ImmGetContext(void*) { return nullptr; }
int WINAPI ImmReleaseContext(void*, void* context) { return context ? 1 : 0; }
int32_t WINAPI ImmGetCompositionStringW(void*, uint32_t, void*, uint32_t) { return kImmErrorGeneral; }
int WINAPI ImmSetCandidateWindow(void*, const void*) { return 0; }
int WINAPI ImmSetCompositionWindow(void*, const void*) { return 0; }

// ---- HID: no devices ----
uint8_t WINAPI HidD_GetProductString(void*, void*, uint32_t) {
    SetLastErrorValue(kErrorInvalidHandle);
    return 0;
}
int32_t WINAPI HidP_GetCaps(const void*, void*) { return kHidInvalidPreparsedData; }
int32_t WINAPI HidP_GetButtonCaps(int, void*, uint16_t*, const void*) { return kHidInvalidPreparsedData; }
int32_t WINAPI HidP_GetValueCaps(int, void*, uint16_t*, const void*) { return kHidInvalidPreparsedData; }
int32_t WINAPI HidP_GetUsages(int, uint16_t, uint16_t, uint16_t*, uint32_t*, const void*, char*, uint32_t) {
    return kHidInvalidPreparsedData;
}
int32_t WINAPI HidP_GetUsageValue(int, uint16_t, uint16_t, uint16_t, uint32_t*, const void*, char*, uint32_t) {
    return kHidInvalidPreparsedData;
}
uint32_t WINAPI HidP_MaxUsageListLength(int, uint16_t, const void*) { return 0; }

// ---- registry: no values ----
int32_t WINAPI RegGetValueW(void*, const char16_t*, const char16_t*, uint32_t, uint32_t* type, void*, uint32_t* size) {
    if (type) *type = 0;
    if (size) *size = 0;
    return 2;  // ERROR_FILE_NOT_FOUND
}

#define X(dll, name) {dll, #name, reinterpret_cast<void*>(&name)}
const Export kAbsentExports[] = {
    X("d3d11.dll", D3D11CreateDevice), X("d3d12.dll", D3D12CreateDevice), X("d3d12.dll", D3D12SerializeRootSignature),
    X("d3dcompiler_47.dll", D3DCompile),
    X("imm32.dll", ImmGetContext), X("imm32.dll", ImmReleaseContext), X("imm32.dll", ImmGetCompositionStringW),
    X("imm32.dll", ImmSetCandidateWindow), X("imm32.dll", ImmSetCompositionWindow),
    X("hid.dll", HidD_GetProductString), X("hid.dll", HidP_GetCaps), X("hid.dll", HidP_GetButtonCaps),
    X("hid.dll", HidP_GetValueCaps), X("hid.dll", HidP_GetUsages), X("hid.dll", HidP_GetUsageValue),
    X("hid.dll", HidP_MaxUsageListLength),
    X("advapi32.dll", RegGetValueW),
};
#undef X
const RegisterExports<sizeof(kAbsentExports) / sizeof(kAbsentExports[0])> gAbsentExports(kAbsentExports);

}  // namespace
}  // namespace okaywinrun
