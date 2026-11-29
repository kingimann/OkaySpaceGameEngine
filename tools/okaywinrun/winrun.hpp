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
// Every image's TLS callbacks with `reason` (1 process attach, 2 thread attach, 3 thread detach).
void RunTlsCallbacks(uint32_t reason);

}  // namespace okaywinrun
