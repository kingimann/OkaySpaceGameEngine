#pragma once
// A PDB file (Microsoft's program database) for a Windows x64 program written by OkayCodegen, so Microsoft's debuggers
// (Visual Studio, WinDbg) and other tools that read PDBs show functions, source lines, parameters, local variables and
// their types. The program's PE file names it in its debug directory (an RSDS CodeView record with the same GUID and
// age, okay-link's LinkOptions::debug).
//
// Written from Microsoft's published descriptions of the format (the microsoft-pdb repository's cvinfo.h for the
// CodeView record layouts and numbers, Microsoft Learn's "Debug Interface Access SDK" and "PE Format" (debug directory)
// pages) and the LLVM project's documentation pages "The PDB File Format" (MSF container, PDB info, TPI/IPI, DBI, module
// information, public and global symbol streams, the string table) and "CodeView Symbol/Type Records". Descriptions
// only; no code was copied or followed. Our own code.
//
// What the file holds (streams numbered as kStream* in pdb.cpp):
//  - the MSF container: 4096-byte blocks, two free block maps, the stream directory;
//  - the PDB info stream (version 7.0, the GUID and age, the named stream "/names", feature VC140);
//  - TPI: the types of Image::debugTypes as CodeView type records (simple types, LF_POINTER, LF_ARRAY, LF_STRUCTURE,
//    LF_UNION, LF_ENUM with their field lists, forward references for the ones a pointer or member names), the
//    procedure types; with its hash stream (one hash per record, so a debugger finds a structure by name);
//  - IPI: empty;
//  - DBI: one module (the program) with its section contribution, the section map, the file list, and the PE's
//    section headers in a stream of their own;
//  - the module's symbol stream: S_OBJNAME, S_COMPILE3, and per function S_GPROC32, S_FRAMEPROC, an S_LOCAL with its
//    S_DEFRANGE_REGISTER / S_DEFRANGE_REGISTER_REL records per variable, S_END; then the C13 line information
//    (DEBUG_S_FILECHKSMS and one DEBUG_S_LINES per function);
//  - the global symbols (S_PROCREF per function) and the public symbols (S_PUB32 per function), each with its hash
//    table, and the symbol record stream they point into.

#include "obj/image.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace okaycodegen {

struct PdbInput {
    const Image* image = nullptr;          // the code [0, codeEnd), its rows, functions, variables and types
    std::vector<std::string> files;        // the source paths of LineRow::file and DebugFunc::file
    std::size_t codeEnd = 0;
    std::vector<unsigned char> sectionHeaders;  // the PE's section table: 40 bytes per section ("PE Format")
    std::uint32_t codeRva = 0;             // where image byte 0 is in the loaded program (relative to the image base)
    unsigned char guid[16] = {};           // the same as the PE's RSDS record
    std::uint32_t age = 1;
    std::uint32_t signature = 0;           // a time stamp; any value
    std::string moduleName = "program";    // the module's name (the source file)
};

// The PDB's bytes; empty, with the reason in `error`, when a function or row lies outside every section, or the file
// would need more than 32768 blocks (128 MiB).
std::vector<unsigned char> writePdb(const PdbInput& in, std::string& error);

// A GUID for a PDB made from `bytes` (for example the program's code and the PDB's name): the same input gives the same
// GUID, so a build is repeatable. Version 4 and variant bits set as RFC 4122 asks.
void pdbGuidOf(const std::vector<unsigned char>& bytes, unsigned char guid[16]);

// The hash functions the format uses (exposed for the tests): the string hash of the named stream map, the string table
// and the symbol hash tables ("hashStringV1" in LLVM's description), and CRC-32 without the final inversion (the type
// hash of records that are not named structures).
std::uint32_t pdbHashString(const unsigned char* p, std::size_t n);
std::uint32_t pdbCrc32NoFinal(const unsigned char* p, std::size_t n);

}  // namespace okaycodegen
