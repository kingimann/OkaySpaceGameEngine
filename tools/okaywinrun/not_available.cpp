// okay-winrun's answers for hardware and services it does not have: Direct3D 11 and 12 devices (the shader compiler is d3dcompiler.cpp, root signatures d3d12.cpp), the
// input method editor (imm32), HID game devices (hid), and the registry (advapi32's RegGetValueW). Each function answers
// as Windows itself documents for a machine without that hardware or service, so a program takes its own fallback:
//
//   D3D11CreateDevice, D3D12CreateDevice: DXGI_ERROR_UNSUPPORTED (no Direct3D device); the
//     engine then draws with OpenGL (engine/src/Render/D3D11Renderer.cpp and D3D12Renderer.cpp report the failure, and
//     the renderer choice falls back to GL).
//   ImmGetContext: null (Microsoft: a window with no input context, as with no IME installed); the other imm32 calls
//     fail for a null context.
//   HidD_GetProductString: FALSE with ERROR_INVALID_HANDLE; HidP_*: HIDP_STATUS_INVALID_PREPARSED_DATA (there is never a
//     device, so never parsed data); HidP_MaxUsageListLength: 0.
//   RegGetValueW: ERROR_FILE_NOT_FOUND (the value does not exist).
//   (round 6) dbghelp's SymInitialize, SymFromAddr, SymGetLineFromAddr64: FALSE with ERROR_NOT_SUPPORTED (no symbol
//     handler: a crash report then names modules and offsets only); SymSetOptions gives back the options; SymCleanup
//     succeeds. shell32's ShellExecuteW / ExW (round 7: a Windows program is started, see below; anything else is
//     SE_ERR_NOASSOC, 31: okay-winrun opens no Linux program for a document or a web address);
//     SHCreateItemFromParsingName: E_NOTIMPL (no shell namespace).
//
// Written from Microsoft's documentation of each function and of the DXGI_ERROR, HIDP_STATUS, IMM_ERROR and system error
// codes named here. Our own code.
#include "handles.hpp"
#include "text.hpp"
#include "winrun.hpp"

#include <cstring>
#include <string>
#include <unistd.h>

#define WINAPI __attribute__((ms_abi))

namespace okaywinrun {
namespace {

constexpr int32_t kDxgiUnsupported = static_cast<int32_t>(0x887A0004);  // DXGI_ERROR_UNSUPPORTED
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

// ---- dbghelp and the shell (round 6) ----
constexpr uint32_t kErrorNotSupported = 50;
int WINAPI SymInitialize(void*, const char*, int) { SetLastErrorValue(kErrorNotSupported); return 0; }
int WINAPI SymInitializeW(void*, const char16_t*, int) { SetLastErrorValue(kErrorNotSupported); return 0; }
int WINAPI SymCleanup(void*) { return 1; }
uint32_t WINAPI SymSetOptions(uint32_t options) { return options; }
uint32_t WINAPI SymGetOptions() { return 0; }
int WINAPI SymFromAddr(void*, uint64_t, uint64_t*, void*) { SetLastErrorValue(kErrorNotSupported); return 0; }
int WINAPI SymGetLineFromAddr64(void*, uint64_t, uint32_t*, void*) { SetLastErrorValue(kErrorNotSupported); return 0; }
// ShellExecuteW / A / ExW (round 7): the "open" verb (or none) on a Windows program starts it, as CreateProcessW does
// (the parameters after its quoted name, the folder given); "runas" does the same when this process already has
// administrator rights (root: GetTokenInformation reports an elevated token), else it fails with ERROR_NOT_SUPPORTED
// (okay-winrun cannot ask for rights). A program that cannot be found gives ERROR_FILE_NOT_FOUND / SE_ERR_FNF (2);
// anything else (a document, a folder, a web address, another verb) ERROR_NO_ASSOCIATION / SE_ERR_NOASSOC (31):
// okay-winrun opens no Linux program for them. Written from Microsoft's pages for ShellExecuteW, ShellExecuteExW and
// SHELLEXECUTEINFOW (x64: cbSize 0, fMask 4, hwnd 8, lpVerb 16, lpFile 24, lpParameters 32, lpDirectory 40, nShow 48,
// hInstApp 56, ..., hProcess 104; 112 bytes; SEE_MASK_NOCLOSEPROCESS 0x40 hands back the process handle), and
// PROCESS_INFORMATION.
using CreateProcessFn = int(WINAPI*)(const char16_t*, char16_t*, void*, void*, int, uint32_t, void*, const char16_t*,
                                     void*, void*);
using CloseHandleFn = int(WINAPI*)(void*);

bool SameText(const char16_t* a, const char* b) {
    for (; *a && *b; ++a, ++b) {
        char16_t x = *a;
        if (x >= u'A' && x <= u'Z') x = static_cast<char16_t>(x - u'A' + u'a');
        if (x != static_cast<unsigned char>(*b)) return false;
    }
    return !*a && !*b;
}

// 0 on success (the process handle in *process, or closed when process is null); else the SE_ERR_* code, with the
// last error set.
uint32_t ShellRun(const char16_t* verb, const char16_t* file, const char16_t* params, const char16_t* dir, void** process) {
    constexpr uint32_t kFnf = 2, kNoAssoc = 31, kNotSupported = 50;
    if (process) *process = nullptr;
    if (!file || !*file) { SetLastErrorValue(kErrorInvalidParameter); return kFnf; }
    const bool open = !verb || !*verb || SameText(verb, "open");
    const bool runas = verb && SameText(verb, "runas");
    if (!open && !runas) { SetLastErrorValue(1155); return kNoAssoc; }
    if (runas && geteuid() != 0) { SetLastErrorValue(kNotSupported); return kNoAssoc; }
    auto create = reinterpret_cast<CreateProcessFn>(FindExport("kernel32.dll", "CreateProcessW"));
    auto closeHandle = reinterpret_cast<CloseHandleFn>(FindExport("kernel32.dll", "CloseHandle"));
    if (!create || !closeHandle) { SetLastErrorValue(1155); return kNoAssoc; }
    std::u16string line = u"\"";
    line += file;
    line += u"\"";
    if (params && *params) { line += u' '; line += params; }
    uint8_t startup[104] = {};
    const uint32_t cb = sizeof startup;
    std::memcpy(startup, &cb, 4);
    void* info[3] = {};  // hProcess, hThread, the two ids
    if (!create(nullptr, &line[0], nullptr, nullptr, 0, 0, nullptr, dir && *dir ? dir : nullptr, startup, info)) {
        const uint32_t e = LastErrorValue();
        if (e == 2 || e == 3) return kFnf;
        SetLastErrorValue(1155);  // not a Windows program: no program is associated with it here
        return kNoAssoc;
    }
    closeHandle(info[1]);
    if (process) *process = info[0];
    else closeHandle(info[0]);
    return 0;
}

void* WINAPI ShellExecuteW(void*, const char16_t* verb, const char16_t* file, const char16_t* params, const char16_t* dir, int) {
    const uint32_t r = ShellRun(verb, file, params, dir, nullptr);
    return reinterpret_cast<void*>(static_cast<uintptr_t>(r ? r : 42));  // above 32: success
}
void* WINAPI ShellExecuteA(void* hwnd, const char* verb, const char* file, const char* params, const char* dir, int show) {
    const std::u16string v = verb ? Utf8ToUtf16(verb) : std::u16string(), f = file ? Utf8ToUtf16(file) : std::u16string(),
                         p = params ? Utf8ToUtf16(params) : std::u16string(), d = dir ? Utf8ToUtf16(dir) : std::u16string();
    return ShellExecuteW(hwnd, verb ? v.c_str() : nullptr, file ? f.c_str() : nullptr, params ? p.c_str() : nullptr,
                         dir ? d.c_str() : nullptr, show);
}
int WINAPI ShellExecuteExW(uint8_t* info) {
    uint32_t cb = 0;
    if (info) std::memcpy(&cb, info, 4);
    if (!info || cb != 112) { SetLastErrorValue(kErrorInvalidParameter); return 0; }
    uint32_t mask = 0;
    const char16_t *verb = nullptr, *file = nullptr, *params = nullptr, *dir = nullptr;
    std::memcpy(&mask, info + 4, 4);
    std::memcpy(&verb, info + 16, 8);
    std::memcpy(&file, info + 24, 8);
    std::memcpy(&params, info + 32, 8);
    std::memcpy(&dir, info + 40, 8);
    void* process = nullptr;
    const uint32_t r = ShellRun(verb, file, params, dir, (mask & 0x40) ? &process : nullptr);
    void* inst = reinterpret_cast<void*>(static_cast<uintptr_t>(r ? r : 42));
    std::memcpy(info + 56, &inst, 8);
    std::memcpy(info + 104, &process, 8);
    return r == 0 ? 1 : 0;
}
int32_t WINAPI SHCreateItemFromParsingName(const char16_t*, void*, const void*, void** out) {
    if (out) *out = nullptr;
    return static_cast<int32_t>(0x80004001);  // E_NOTIMPL
}

#define X(dll, name) {dll, #name, reinterpret_cast<void*>(&name)}
const Export kAbsentExports[] = {
    X("d3d11.dll", D3D11CreateDevice), X("d3d12.dll", D3D12CreateDevice),
    X("imm32.dll", ImmGetContext), X("imm32.dll", ImmReleaseContext), X("imm32.dll", ImmGetCompositionStringW),
    X("imm32.dll", ImmSetCandidateWindow), X("imm32.dll", ImmSetCompositionWindow),
    X("hid.dll", HidD_GetProductString), X("hid.dll", HidP_GetCaps), X("hid.dll", HidP_GetButtonCaps),
    X("hid.dll", HidP_GetValueCaps), X("hid.dll", HidP_GetUsages), X("hid.dll", HidP_GetUsageValue),
    X("hid.dll", HidP_MaxUsageListLength),
    X("advapi32.dll", RegGetValueW),
    X("dbghelp.dll", SymInitialize), X("dbghelp.dll", SymInitializeW), X("dbghelp.dll", SymCleanup),
    X("dbghelp.dll", SymSetOptions), X("dbghelp.dll", SymGetOptions), X("dbghelp.dll", SymFromAddr),
    X("dbghelp.dll", SymGetLineFromAddr64), X("shell32.dll", ShellExecuteW), X("shell32.dll", ShellExecuteA),
    X("shell32.dll", ShellExecuteExW),
    X("shell32.dll", SHCreateItemFromParsingName),
};
#undef X
const RegisterExports<sizeof(kAbsentExports) / sizeof(kAbsentExports[0])> gAbsentExports(kAbsentExports);

}  // namespace
}  // namespace okaywinrun
