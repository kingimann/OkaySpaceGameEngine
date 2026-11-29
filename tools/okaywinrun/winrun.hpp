#pragma once
// okay-winrun: runs a 64-bit Windows console program made by okay-ms on Linux x86-64, without Wine.
//
// Written from Microsoft's public documentation: "PE Format" (the DOS stub's e_lfanew, the COFF file header, the PE32+
// optional header and its data directories, section headers, the import directory and its lookup and address tables,
// the base relocation table, the TLS directory) and "x64 calling convention" (RCX, RDX, R8, R9, the 32-byte home area,
// callee-saved registers). The thread block layout is the small part of Microsoft's documented NT_TIB / TEB that
// okay-ms programs read through GS. Nothing was taken from Wine or any other loader.
//
// It is a test tool, not a Windows: only the functions in kernel32.cpp exist, and a program importing anything else is
// refused before it starts, with the list of what is missing.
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

// Our own kernel32 (kernel32.cpp). The program's exit code is set by ExitProcess.
const std::vector<Export>& BuiltinExports();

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

// Loads and runs the program; returns its exit code, or 127 with `error` set when it cannot be started.
int RunImage(const std::vector<uint8_t>& bytes, const std::vector<std::string>& args, std::string& error);

}  // namespace okaywinrun
