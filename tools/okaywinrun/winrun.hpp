#pragma once
// okay-winrun: runs a 64-bit Windows console program made by okay-ms on Linux x86-64, without Wine.
//
// Written from Microsoft's public documentation: "PE Format" (the DOS stub's e_lfanew, the COFF file header, the PE32+
// optional header and its data directories, section headers, the import directory and its lookup and address tables,
// the base relocation table, the TLS directory) and "x64 calling convention" (RCX, RDX, R8, R9, the 32-byte home area,
// callee-saved registers). The thread block layout is the small part of Microsoft's documented NT_TIB / TEB that
// okay-ms programs read through GS. Nothing was taken from Wine or any other loader.
//
// It is not a Windows: only the functions in its own DLL files exist (kernel32.cpp and the others); see RunOptions for
// what happens to an import it does not have.
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace okaywinrun {

// One function a program may import: the DLL (lower case, with ".dll"), its name, and our own code for it.
struct Export {
    const char* dll;
    const char* name;
    void* address;
};

// Every DLL's functions live in their own file (kernel32.cpp, ...), each with one table registered at start-up by a
// static ExportTable, so files can be added without touching a central list.
struct ExportTable {
    const Export* items;
    size_t count;
    ExportTable* next;
    ExportTable(const Export* items, size_t count);
};
template <size_t N>
struct RegisterExports : ExportTable {
    explicit RegisterExports(const Export (&table)[N]) : ExportTable(table, N) {}
};

// All registered functions, in one list.
const std::vector<Export>& BuiltinExports();
// Our function for dll!name (the DLL name in any case), or null.
void* FindExport(const std::string& dll, const std::string& name);

// The facts read from a PE32+ file, kept for tests and for --info.
struct ImageInfo {
    uint64_t preferredBase = 0;
    uint32_t entryRva = 0;
    uint32_t sizeOfImage = 0;
    uint32_t sizeOfHeaders = 0;
    uint16_t subsystem = 0;
    struct Section { std::string name; uint32_t rva, virtualSize, fileOffset, fileSize, flags; };
    std::vector<Section> sections;
    struct Import { std::string dll, name; uint32_t iatRva; };
    std::vector<Import> imports;
    uint32_t relocRva = 0, relocSize = 0;
    uint32_t tlsRva = 0, tlsSize = 0;
    uint32_t exportRva = 0, exportSize = 0;
    uint32_t pdataRva = 0, pdataSize = 0;  // the exception directory: RUNTIME_FUNCTION entries
    bool isDll = false;  // IMAGE_FILE_DLL in the COFF characteristics
    uint64_t stackReserve = 0;  // SizeOfStackReserve: the main thread's stack size
    uint16_t dllCharacteristics = 0;  // IMAGE_DLLCHARACTERISTICS_* (0x40: DYNAMIC_BASE)
};

// Reads the headers of `bytes`; false and a plain reason in `error` when it is not an x64 PE32+ program.
bool ReadImage(const std::vector<uint8_t>& bytes, ImageInfo& info, std::string& error);

// How a missing import is handled. Lazy (the default): the program starts, and the import points at a small trap that
// names the function and ends the program with 127 if it is ever called (MinGW programs import many functions they
// never call). Strict (OKAY_WINRUN_STRICT=1): refused before the program starts, with the whole list, as Windows does.
struct RunOptions {
    bool strict = false;
};

// Loads and runs the program; returns its exit code, or 127 with `error` set when it cannot be started.
int RunImage(const std::vector<uint8_t>& bytes, const std::vector<std::string>& args, std::string& error,
             const RunOptions& options = RunOptions());

// The program's command line as okay-winrun was given it (the program's path first), for msvcrt's __getmainargs.
std::vector<std::string>& ProgramArguments();
// Work to do when the process ends (msvcrt writes out its stream buffers, as its DLL_PROCESS_DETACH does on Windows):
// ExitProcess and a returning entry point run every hook once, in the reverse order of registration.
void AddProcessExitHook(void (*hook)());
void RunProcessExitHooks();

// ---- Loaded images: the program and the DLL files it uses (kernel32_modules.cpp: LoadLibrary, GetProcAddress) ----
struct Module {
    std::string name;   // the file name in lower case ("math.dll")
    std::string path;   // where it was read from
    uint8_t* base = nullptr;
    ImageInfo info;
    bool attached = false;  // DllMain(DLL_PROCESS_ATTACH) has run
};
// Every loaded image, the program first.
std::vector<Module*>& Modules();
// The loaded image whose base is `base` (an HMODULE), or null.
Module* ModuleAt(const void* base);
// Loads the DLL named `dll` (a file name, or a path) with everything it imports, unless it is loaded already; null and
// `error` when it cannot be found or loaded. Images loaded by this call are appended to `fresh`, dependencies first.
Module* LoadDll(const std::string& dll, std::string& error, std::vector<Module*>& fresh);
// Runs DllMain(DLL_PROCESS_ATTACH) of each image in `fresh` that is a DLL and has not been attached; false (with
// `error`) when one returns FALSE.
bool AttachDlls(const std::vector<Module*>& fresh, std::string& error);
// The address exported by `m` under `name` ("#12" for an ordinal), following forwarders; null when there is none.
void* ModuleExport(Module* m, const std::string& name);
// Whether `dll` is one of okay-winrun's own DLLs (a name in some export table), which are never read from disk.
bool IsBuiltinDll(const std::string& dll);
// The fake module handle of one of our own DLLs (for LoadLibrary("kernel32.dll") and GetModuleHandle), and back.
void* BuiltinDllHandle(const std::string& dll);
std::string BuiltinDllName(const void* handle);

// ---- Shared by the loader and the thread functions (kernel32_threads.cpp) ----
// One image's thread-local storage: its template [start, end) plus zeroFill zero bytes, its index in each thread's TLS
// array, and its TLS callbacks (addresses, already relocated).
struct TlsTemplate {
    uint64_t start = 0, end = 0;
    uint32_t zeroFill = 0, index = 0;
    std::vector<uint64_t> callbacks;
    void* module = nullptr;
};
std::vector<TlsTemplate>& TlsTemplates();
void*& MainImage();     // the program's image base (null before it is loaded)
void* ProcessBlock();   // the one PEB (ImageBaseAddress at 0x10)
constexpr size_t kTebSize = 0x2000;
constexpr size_t kTebTlsSlots = 0x1480;  // TEB.TlsSlots: 64 pointers
// A new thread block for the calling thread (stack bounds, ids, its own TLS copies); EnterThreadBlock points GS at it.
void* NewThreadBlock();
bool EnterThreadBlock(void* teb);
// Makes the calling thread (the program's main thread) known to OpenThread (kernel32_threads.cpp).
void RegisterProgramMainThread();
// Every image's TLS callbacks with `reason` (1 process attach, 2 thread attach, 3 thread detach).
void RunTlsCallbacks(uint32_t reason);

}  // namespace okaywinrun
