#pragma once

// Link COFF objects into a PE32+ image. Field layout follows Microsoft's
// "PE Format" document. Relocation numbers are the AMD64 values from
// that document.

#include "okayms/archive.hpp"
#include "okayms/coff.hpp"

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace okayms {

constexpr uint16_t kSubsystemConsole = 3;
constexpr uint16_t kSubsystemWindowsGui = 2;

// One function imported by name from a DLL. The linker defines
// `__imp_<name>` on the import address table and `<name>` as a
// jmp-through-the-table thunk.
struct ImportedSymbol {
    std::string dll;
    std::string name;
    uint16_t hint = 0;
    // A variable (an import library's DATA or CONST member): only __imp_<name> is defined, no call stub.
    bool data = false;
    // Round 2: imported by ordinal (a short import member of name type IMPORT_ORDINAL): the lookup and address table
    // entries are the ordinal with the high bit set, and there is no hint/name entry ("PE Format", "Import Lookup Table").
    bool by_ordinal = false;
    uint16_t ordinal = 0;
};

struct LinkOptions {
    // The entry point symbol. Empty: link_with_libraries picks one like link.exe does (mainCRTStartup,
    // WinMainCRTStartup or _DllMainCRTStartup by subsystem, or GNU's DllMainCRTStartup), or "entry" when an object
    // defines that (okay-ms's own programs).
    std::string entry = "entry";
    bool no_entry = false;  // /NOENTRY: AddressOfEntryPoint is zero (a DLL with no DllMain)
    std::vector<ImportedSymbol> imports;
    uint64_t image_base = 0x140000000ULL;
    uint32_t section_alignment = 0x1000;
    uint32_t file_alignment = 0x200;
    uint16_t subsystem = kSubsystemConsole;
    uint16_t major_operating_system = 6;
    uint16_t minor_operating_system = 0;
    uint16_t major_subsystem = 6;
    uint16_t minor_subsystem = 0;
    uint64_t stack_reserve = 0x100000;
    uint64_t stack_commit = 0x1000;
    uint64_t heap_reserve = 0x100000;
    uint64_t heap_commit = 0x1000;
    // IMAGE_DLLCHARACTERISTICS_NX_COMPAT. Dynamic base is left off until
    // a base-relocation table is written.
    uint16_t dll_characteristics = 0x0100;
    bool dll = false;
    // Names of defined symbols to put in the export table. The DLL's
    // file name (for example "math.dll") is image_name.
    std::vector<std::string> exports;
    std::string image_name;
    // When set, the image gets one IMAGE_DEBUG_DIRECTORY of type
    // IMAGE_DEBUG_TYPE_CODEVIEW (2) and a small RSDS record. The linker writes no PDB: the record names
    // debug_pdb_path with debug_guid and debug_age, which a PDB written by someone else (OkayCodegen's
    // obj/pdb.hpp) must carry too, so a debugger takes it for this image's.
    bool debug = false;
    std::string debug_pdb_path = "okay.pdb";
    uint8_t debug_guid[16] = {};
    uint32_t debug_age = 1;
    // Directories searched for the libraries that objects name with /DEFAULTLIB in their .drectve section.
    std::vector<std::string> library_paths;
    bool no_default_libraries = false;            // /NODEFAULTLIB
    std::vector<std::string> no_default_library;  // /NODEFAULTLIB:name
    std::vector<std::string> includes;            // /INCLUDE:symbol: symbols that must be linked in
    // /ALTERNATENAME:from=to: a symbol still undefined at the end takes the definition of another.
    std::vector<std::pair<std::string, std::string>> alternate_names;
    // Alignments of common symbols asked for by GNU's .drectve "-aligncomm:name,log2" (name, bytes).
    std::vector<std::pair<std::string, uint32_t>> common_alignments;
    // When set, /VERBOSE: which archive member was pulled in and why, the default libraries opened, the .drectve
    // options that were ignored.
    std::string* verbose = nullptr;
    // When set, receives the export list as linked: the given exports plus the /EXPORT options in objects' .drectve
    // sections (GNU's __declspec(dllexport) writes those). The driver writes the import library from it.
    std::vector<std::string>* exports_out = nullptr;
    // When set, warnings (things link.exe also warns about) are appended here, one per line.
    std::string* warnings = nullptr;

    // ---- Round 2: what GNU ld's command line can ask for (link_gnu.hpp) ----
    uint16_t major_image = 0;  // MajorImageVersion / MinorImageVersion of the optional header
    uint16_t minor_image = 0;
    // DllCharacteristics exactly as given. Off (link.exe's command line): dynamic base (0x0040) is always added.
    bool exact_dll_characteristics = false;
    // The map in GNU ld's layout (a "Linker script and memory map" line, then one row per input section: name, address,
    // size, object), so tools that read GNU maps (scripts/module_sizes.py) read OkayLink's too.
    bool gnu_map = false;
    // GNU auto-import: a symbol X that nothing defines, while an import library gives __imp_X, is taken from the DLL
    // through __imp_X; each place that uses X gets an entry in the runtime pseudo-relocation list MinGW's start-up code
    // (pseudo-reloc.c, _pei386_runtime_relocator) patches before main. Off: such a symbol is undefined.
    bool auto_import = true;
    // Filled by link_with_libraries: the symbols that are auto-imported.
    std::vector<std::string> auto_imports;
    // --allow-multiple-definition / -z muldefs: the first definition of a symbol wins instead of an error. Round 3: "first"
    // is GNU ld's rule (its manual: "the first definition will be used"): the first in the order the files are loaded,
    // where an archive member counts at its archive's place on the command line (input_order below), and every reference
    // to the symbol by name, also from an object that has its own copy, goes to that first definition.
    bool allow_multiple_definitions = false;

    // ---- Round 3 ----
    // Where each given object and library stands on the command line (GNU ld's order), one number per entry of the
    // `objects` and `libraries` given to link_with_libraries. Empty: link.exe's order (all objects, then the archive
    // members in the order they were pulled). When set, the objects are laid out and their definitions counted in
    // command-line order, an archive member at its archive's place, as GNU ld loads them.
    std::vector<uint32_t> object_order;
    std::vector<uint32_t> library_order;
    // /DELAYLOAD:dll (link.exe) and the delay-load import table ("PE Format", "Delay-Load Import Tables"): imports of
    // these DLLs (from short import members) go into the delay-load directory instead of the import table, and the DLL is
    // loaded on the first call through the helper __delayLoadHelper2 (the MSVC runtime's delayimp.lib or MinGW's
    // libmingwex provides it). Names are compared without case.
    std::vector<std::string> delay_load;
    // Keep GNU's DWARF debug sections (.debug_info, .debug_line, ...) in the image, each as a section of its own full
    // name after the others, as GNU ld does unless -s or -S is given (round 3: the shipped editor is built with -g so
    // its crash reports name functions and lines). Off (link.exe's command line, -s, -S): they are dropped.
    bool keep_dwarf = false;
    // Write a COFF symbol table into the image (every defined external symbol and every static function, with the string
    // table for long names), as GNU ld does unless -s is given. Off: link.exe's images, which have none.
    bool keep_symbols = false;
    // Filled by link_with_libraries: the functions and variables that were delay-loaded.
    std::vector<ImportedSymbol> delay_imports;
};

// map_text, when not null, receives a text map: the preferred base, each
// section RVA, each public symbol, and the entry point.
Result<std::vector<uint8_t>> link_executable(const std::vector<ObjectFile>& objects,
                                             const LinkOptions& options,
                                             std::string* map_text = nullptr);

// Reads archives, pulls members that define a symbol still missing from
// `objects`, and links the result. A short import member becomes an import.
Result<std::vector<uint8_t>> link_with_libraries(std::vector<ObjectFile> objects,
                                                 const std::vector<Archive>& libraries,
                                                 LinkOptions options,
                                                 std::string* map_text = nullptr);

// The same, for a caller that hands its libraries over (okay-link's driver): members that are pulled are moved into the
// program instead of copied (round 3, for the speed of large links).
Result<std::vector<uint8_t>> link_with_owned_libraries(std::vector<ObjectFile> objects,
                                                       std::vector<Archive>&& libraries,
                                                       LinkOptions options,
                                                       std::string* map_text = nullptr);

}  // namespace okayms
