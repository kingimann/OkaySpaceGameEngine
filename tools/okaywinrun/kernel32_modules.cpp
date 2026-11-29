// okay-winrun's own kernel32: loading DLLs while the program runs, and finding modules and their functions.
// Each follows Microsoft's public documentation of the function; the code is our own, on the loader in winrun.cpp.
// Our own DLLs (kernel32.dll, msvcrt.dll, ...) have fake handles (BuiltinDllHandle) and are never read from disk.
#include "handles.hpp"
#include "paths.hpp"
#include "text.hpp"
#include "winrun.hpp"

#include "okay/Core/StringUtil.hpp"

#include <algorithm>
#include <cstring>
#include <memory>
#include <unistd.h>
#include <mutex>

#define WINAPI __attribute__((ms_abi))

namespace okaywinrun {
namespace {

using BOOL = int;
using DWORD = uint32_t;

constexpr uint32_t kErrorModNotFound = 126;
constexpr uint32_t kErrorProcNotFound = 127;
constexpr DWORD kGetModuleHandleExFromAddress = 0x4;
constexpr DWORD kGetModuleHandleExUnchangedRefcount = 0x2;

std::recursive_mutex& LoaderLock() {
    static std::recursive_mutex m;
    return m;
}

void* LoadLibraryUtf8(const std::string& name) {
    if (name.empty()) { SetLastErrorValue(kErrorInvalidParameter); return nullptr; }
    if (IsBuiltinDll(name)) return BuiltinDllHandle(name);
    std::lock_guard<std::recursive_mutex> lock(LoaderLock());
    std::string error;
    std::vector<Module*> fresh;
    Module* m = LoadDll(name, error, fresh);
    if (!m) { SetLastErrorValue(kErrorModNotFound); return nullptr; }
    // A DLL loaded now brings TLS the running thread's block does not have yet; give this thread its copies.
    // (Other threads that already run do not get them: a documented limit of okay-winrun.)
    for (Module* f : fresh)
        for (const TlsTemplate& t : TlsTemplates())
            if (t.module == f->base) {
                void** slots;
                __asm__ volatile("movq %%gs:0x58, %0" : "=r"(slots));
                auto** grown = static_cast<void**>(std::calloc(TlsTemplates().size() + 1, sizeof(void*)));
                if (slots) std::memcpy(grown, slots, t.index * sizeof(void*));
                auto* block = static_cast<uint8_t*>(std::calloc(1, (t.end - t.start) + t.zeroFill + 16));
                std::memcpy(block, reinterpret_cast<void*>(t.start), t.end - t.start);
                grown[t.index] = block;
                __asm__ volatile("movq %0, %%gs:0x58" : : "r"(grown) : "memory");
            }
    if (!AttachDlls(fresh, error)) { SetLastErrorValue(kErrorModNotFound); return nullptr; }
    return m->base;
}

void* WINAPI LoadLibraryA(const char* name) { return LoadLibraryUtf8(name ? name : ""); }
void* WINAPI LoadLibraryW(const char16_t* name) { return LoadLibraryUtf8(Utf16ToUtf8(name)); }
void* WINAPI LoadLibraryExA(const char* name, void* /*file*/, DWORD /*flags*/) { return LoadLibraryA(name); }
void* WINAPI LoadLibraryExW(const char16_t* name, void* /*file*/, DWORD /*flags*/) { return LoadLibraryW(name); }

// Images stay loaded until the program ends (FreeLibrary only checks the handle): unloading would need reference counts
// across every import, and a test runner gains nothing from it.
BOOL WINAPI FreeLibrary(void* module) {
    if (ModuleAt(module) || !BuiltinDllName(module).empty()) return 1;
    SetLastErrorValue(kErrorInvalidHandle);
    return 0;
}

void* WINAPI GetProcAddress(void* module, const char* name) {
    // A name below 0x10000 is an ordinal (documented: "the low-order word").
    const uintptr_t v = reinterpret_cast<uintptr_t>(name);
    const std::string wanted = v < 0x10000 ? "#" + std::to_string(v) : std::string(name ? name : "");
    void* fn = nullptr;
    if (Module* m = ModuleAt(module)) {
        std::lock_guard<std::recursive_mutex> lock(LoaderLock());
        fn = ModuleExport(m, wanted);
    } else {
        const std::string dll = BuiltinDllName(module);
        if (!dll.empty()) fn = FindExport(dll, wanted);
    }
    if (!fn) SetLastErrorValue(kErrorProcNotFound);
    return fn;
}

void* ModuleHandleOf(const std::string& name) {
    if (IsBuiltinDll(name)) return BuiltinDllHandle(name);
    std::string n = name;
    const size_t cut = n.find_last_of("/\\");
    if (cut != std::string::npos) n = n.substr(cut + 1);
    n = okay::str::LowerAscii(n);
    if (n.find('.') == std::string::npos) n += ".dll";
    for (Module* m : Modules())
        if (m->name == n) return m->base;
    SetLastErrorValue(kErrorModNotFound);
    return nullptr;
}

void* WINAPI GetModuleHandleA(const char* name) { return name ? ModuleHandleOf(name) : MainImage(); }
void* WINAPI GetModuleHandleW(const char16_t* name) { return name ? ModuleHandleOf(Utf16ToUtf8(name)) : MainImage(); }

BOOL WINAPI GetModuleHandleExW(DWORD flags, const char16_t* name, void** out) {
    if (!out) { SetLastErrorValue(kErrorInvalidParameter); return 0; }
    *out = nullptr;
    if (flags & kGetModuleHandleExFromAddress) {
        const auto* at = reinterpret_cast<const uint8_t*>(name);
        for (Module* m : Modules())
            if (at >= m->base && at < m->base + m->info.sizeOfImage) *out = m->base;
    } else {
        *out = name ? ModuleHandleOf(Utf16ToUtf8(name)) : MainImage();
    }
    (void)kGetModuleHandleExUnchangedRefcount;  // reference counts are not kept (see FreeLibrary)
    if (!*out) { SetLastErrorValue(kErrorModNotFound); return 0; }
    return 1;
}
BOOL WINAPI GetModuleHandleExA(DWORD flags, const char* name, void** out) {
    if (flags & kGetModuleHandleExFromAddress) return GetModuleHandleExW(flags, reinterpret_cast<const char16_t*>(name), out);
    const std::u16string wide = name ? Utf8ToUtf16(name) : std::u16string();
    return GetModuleHandleExW(flags, name ? wide.c_str() : nullptr, out);
}

// GetModuleFileNameW: the image's full path in the program's form (Z:\...); a module of ours gets a path under
// C:\windows\system32, as on Windows. Documented truncation: when the buffer is too small, the path is cut to size - 1
// characters plus the zero, the size is returned, and the last error is ERROR_INSUFFICIENT_BUFFER (122).
std::u16string ModulePath(void* module) {
    Module* m = module ? ModuleAt(module) : ModuleAt(MainImage());
    if (m) return WidePathFromLinux(AbsoluteLinuxPath(m->path));
    const std::string dll = BuiltinDllName(module);
    if (!dll.empty()) return Utf8ToUtf16("C:\\windows\\system32\\" + dll);
    return std::u16string();
}
DWORD WINAPI GetModuleFileNameW(void* module, char16_t* out, DWORD size) {
    const std::u16string path = ModulePath(module);
    if (path.empty()) { SetLastErrorValue(kErrorModNotFound); return 0; }
    if (!out || size == 0) { SetLastErrorValue(122); return 0; }
    if (path.size() + 1 > size) {
        std::memcpy(out, path.data(), (size - 1) * sizeof(char16_t));
        out[size - 1] = 0;
        SetLastErrorValue(122);
        return size;
    }
    std::memcpy(out, path.c_str(), (path.size() + 1) * sizeof(char16_t));
    SetLastErrorValue(0);
    return static_cast<DWORD>(path.size());
}
DWORD WINAPI GetModuleFileNameA(void* module, char* out, DWORD size) {
    const std::string path = Utf16ToUtf8(ModulePath(module).c_str());
    if (path.empty()) { SetLastErrorValue(kErrorModNotFound); return 0; }
    if (!out || size == 0) { SetLastErrorValue(122); return 0; }
    if (path.size() + 1 > size) {
        std::memcpy(out, path.data(), size - 1);
        out[size - 1] = 0;
        SetLastErrorValue(122);
        return size;
    }
    std::memcpy(out, path.c_str(), path.size() + 1);
    SetLastErrorValue(0);
    return static_cast<DWORD>(path.size());
}

// ---- the tool help snapshot of modules (CreateToolhelp32Snapshot with TH32CS_SNAPMODULE, Module32FirstW/NextW) ----
// MODULEENTRY32W (x64): dwSize 0, th32ModuleID 4, th32ProcessID 8, GlblcntUsage 12, ProccntUsage 16, modBaseAddr 24,
// modBaseSize 32, hModule 40, szModule[256] 48, szExePath[260] 560; 1080 bytes. The program first, then its DLLs.
constexpr uint32_t kSnapModule = 0x8, kErrorNoMoreFiles = 18;
constexpr size_t kModuleEntrySize = 1080;
struct SnapshotObject : KernelObject {
    struct Entry { void* base; uint32_t size; std::u16string name, path; };
    std::vector<Entry> modules;
    size_t next = 0;
};
void* WINAPI CreateToolhelp32Snapshot(DWORD flags, DWORD /*pid*/) {
    auto snap = std::make_shared<SnapshotObject>();
    if (flags & kSnapModule)
        for (Module* m : Modules()) {
            const std::u16string path = ModulePath(m->base);
            const size_t cut = path.find_last_of(u'\\');
            snap->modules.push_back({m->base, m->info.sizeOfImage, cut == std::u16string::npos ? path : path.substr(cut + 1), path});
        }
    return NewHandle(snap);
}
BOOL FillModuleEntry(void* h, uint8_t* entry, bool first) {
    auto snap = HandleAs<SnapshotObject>(h);
    if (!snap || !entry) { SetLastErrorValue(kErrorInvalidHandle); return 0; }
    uint32_t size;
    std::memcpy(&size, entry, 4);
    if (size < kModuleEntrySize) { SetLastErrorValue(24); return 0; }  // ERROR_BAD_LENGTH
    if (first) snap->next = 0;
    if (snap->next >= snap->modules.size()) { SetLastErrorValue(kErrorNoMoreFiles); return 0; }
    const auto& e = snap->modules[snap->next++];
    std::memset(entry + 4, 0, kModuleEntrySize - 4);
    const uint32_t one = 1, pid = static_cast<uint32_t>(getpid());
    std::memcpy(entry + 4, &one, 4);
    std::memcpy(entry + 8, &pid, 4);
    std::memcpy(entry + 12, &one, 4);
    std::memcpy(entry + 16, &one, 4);
    std::memcpy(entry + 24, &e.base, 8);
    std::memcpy(entry + 32, &e.size, 4);
    std::memcpy(entry + 40, &e.base, 8);
    std::memcpy(entry + 48, e.name.c_str(), std::min<size_t>(e.name.size(), 255) * 2);
    std::memcpy(entry + 560, e.path.c_str(), std::min<size_t>(e.path.size(), 259) * 2);
    return 1;
}
BOOL WINAPI Module32FirstW(void* h, uint8_t* entry) { return FillModuleEntry(h, entry, true); }
BOOL WINAPI Module32NextW(void* h, uint8_t* entry) { return FillModuleEntry(h, entry, false); }

const Export kModuleExports[] = {
    {"kernel32.dll", "CreateToolhelp32Snapshot", reinterpret_cast<void*>(&CreateToolhelp32Snapshot)},
    {"kernel32.dll", "Module32FirstW", reinterpret_cast<void*>(&Module32FirstW)},
    {"kernel32.dll", "Module32NextW", reinterpret_cast<void*>(&Module32NextW)},
    {"kernel32.dll", "GetModuleFileNameW", reinterpret_cast<void*>(&GetModuleFileNameW)},
    {"kernel32.dll", "GetModuleFileNameA", reinterpret_cast<void*>(&GetModuleFileNameA)},
    {"kernel32.dll", "LoadLibraryA", reinterpret_cast<void*>(&LoadLibraryA)},
    {"kernel32.dll", "LoadLibraryW", reinterpret_cast<void*>(&LoadLibraryW)},
    {"kernel32.dll", "LoadLibraryExA", reinterpret_cast<void*>(&LoadLibraryExA)},
    {"kernel32.dll", "LoadLibraryExW", reinterpret_cast<void*>(&LoadLibraryExW)},
    {"kernel32.dll", "FreeLibrary", reinterpret_cast<void*>(&FreeLibrary)},
    {"kernel32.dll", "GetProcAddress", reinterpret_cast<void*>(&GetProcAddress)},
    {"kernel32.dll", "GetModuleHandleA", reinterpret_cast<void*>(&GetModuleHandleA)},
    {"kernel32.dll", "GetModuleHandleW", reinterpret_cast<void*>(&GetModuleHandleW)},
    {"kernel32.dll", "GetModuleHandleExA", reinterpret_cast<void*>(&GetModuleHandleExA)},
    {"kernel32.dll", "GetModuleHandleExW", reinterpret_cast<void*>(&GetModuleHandleExW)},
};
const RegisterExports<sizeof(kModuleExports) / sizeof(kModuleExports[0])> gModuleExports(kModuleExports);

}  // namespace
}  // namespace okaywinrun
