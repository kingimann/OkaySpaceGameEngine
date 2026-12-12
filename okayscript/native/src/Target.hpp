#pragma once
// The machines `okayscript build --target` writes programs for (design note 20), and the one table of the operating
// system calls the standard library makes. Our own code.
//
// The standard library (okayscript/okay/core.okay) talks to the operating system through okay.arch.linux_x64: SyscallN
// with a Linux x86-64 system call number. That stays the one way in on every target; the compiler turns each call into
// what the target has:
// - linux-x64:   the `syscall` instruction with the number as written (any number, also one worked out at run time).
// - linux-arm64: `svc #0` with the arm64 number of the same call (the kernel's generic table, asm-generic/unistd.h).
// - windows-x64: a call of a small function of the compiler's (WindowsOs.cpp) that does the same job through kernel32.
// On linux-arm64 and windows-x64 the number must be known while compiling and be in OsCalls(); anything else is a
// compile error (OS2031) that names the target and the call.
#include <string>
#include <vector>

namespace okayscript {
namespace native {

// Wasm32: a WebAssembly module for a browser (OkayCodegen wasm/module.hpp, docs/design/okayscript_wasm.md); its system
// calls keep their Linux x86-64 numbers and go to the JavaScript loader the compiler writes beside the module.
enum class Target { LinuxX64, LinuxArm64, WindowsX64, Wasm32 };

// "linux-x64", "linux-arm64", "windows-x64", "wasm32".
const char* TargetName(Target t);
// What `when os == ...` and `when arch == ...` test, and the program text `os` and `arch` (design notes 48 and 157):
// "linux", "windows" or "web"; "x64", "arm64" or "wasm32".
const char* TargetOs(Target t);
const char* TargetArch(Target t);
bool ParseTarget(const std::string& name, Target& t);
// The names, for messages: "linux-x64, linux-arm64, windows-x64, wasm32".
std::string TargetNames();
// The machine this compiler runs on, the default of --target: windows-x64 for okayscript.exe, linux-x64 otherwise.
inline Target HostTarget() {
#ifdef _WIN32
    return Target::WindowsX64;
#else
    return Target::LinuxX64;
#endif
}

// One system call okay.arch.linux_x64 names.
struct OsCall {
    const char* name;      // the constant: WRITE
    int x64;               // Linux x86-64 number (arch/x86/entry/syscalls/syscall_64.tbl)
    int arm64;             // Linux arm64 number (include/uapi/asm-generic/unistd.h), or -1: no such call there
    const char* windows;   // the compiler's function that does it on Windows (WindowsOs.cpp), or nullptr
    int args;              // how many arguments the call takes
    const char* noArm64;   // why there is no arm64 call (when arm64 is -1)
};
const std::vector<OsCall>& OsCalls();
// The call with this Linux x86-64 number, or nullptr.
const OsCall* FindOsCall(long long x64Number);

}  // namespace native
}  // namespace okayscript
