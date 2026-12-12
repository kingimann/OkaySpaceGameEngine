#pragma once

#include "obj/image.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace okaycodegen {

// Fill in the jumps between labels of the Image itself (Rel32, and for AArch64 A64Jump26 and
// A64Branch19 fixes); false (im.why says why)
// when a label is missing. The other fixes become relocations of the object file.
bool resolveLocal(Image& im);

// Fill in every fix, for an executable loaded at 0x400000 (writeElfExecutable's layout); false
// (im.why says why) when a name is missing or a jump is too far.
bool resolveAll(Image& im);

// A relocatable ELF64 object (x86-64, or AArch64 when im.arch says so) of the Image; call resolveLocal first. Empty
// (im.why says why) when the unwind tables cannot describe a frame.
std::vector<unsigned char> writeElfObject(Image& im);

// What a target's object writer (x64/linux_elf.hpp, arm64/linux_elf.hpp) adds beyond the code; all off is the object
// okay-cc has always written.
//  - noteGnuStack: an empty .note.GNU-stack section, so the GNU linkers keep the stack of the program it is linked into
//    not executable (obj/image.hpp, Image::noteGnuStack). For objects that g++/ld link into a C or C++ program.
//  - unwindTables: .eh_frame with a frame description of every function (obj/eh_frame.hpp, Image::unwindTables), so a
//    C++ exception, a debugger or a profiler walks through the object's frames.
struct ObjectOptions {
    bool noteGnuStack = false;
    bool unwindTables = false;
};

// A static ELF64 executable whose one loadable segment is the payload; execution starts
// entryOff bytes into it.
// `arch` sets e_machine (and the segment alignment); the payload's code is for that machine.
std::vector<unsigned char> writeElfExecutable(const std::vector<unsigned char>& payload, std::size_t entryOff,
                                              Arch arch = Arch::X64);

// ---- debug information (additive: nothing above changes)

// The address of byte 0 of an executable's payload (writeElfExecutable puts the payload after the ELF header and room
// for 8 program headers). An offset into Image::bytes is at this address + the offset.
std::uint64_t executablePayloadAddress();

// A section named in the section header table. Not loaded (addr 0): its bytes are written after the segment. Loaded
// (addr not 0): it is already in the payload at that address, `size` bytes, and is listed with SHF_ALLOC; nothing is
// written for it.
struct ElfExtraSection {
    std::string name;  // ".debug_line"
    std::vector<unsigned char> bytes;
    std::uint64_t addr = 0;
    std::uint64_t size = 0;
    std::uint32_t type = 1;  // SHT_PROGBITS
    // A loaded section's flags (SHF_ALLOC 2, | SHF_WRITE 1, | SHF_EXECINSTR 4), the section its sh_link names (by name;
    // "" for none), sh_info and sh_entsize.
    std::uint64_t flags = 2;
    std::string link;
    std::uint32_t info = 0;
    std::uint64_t entsize = 0;
};

// writeElfExecutable, plus the extra sections after the loadable segment with a section header table (the null section,
// each extra section, then .shstrtab) that e_shoff, e_shnum and e_shstrndx point at.
std::vector<unsigned char> writeElfExecutable(const std::vector<unsigned char>& payload, std::size_t entryOff,
                                              const std::vector<ElfExtraSection>& extras, Arch arch = Arch::X64);

// What a target's executable writer (x64/linux_elf.hpp, arm64/linux_elf.hpp, x64/windows_pe.hpp) adds beyond the code:
//  - always: a module global named kTraceGlobal (obj/image.hpp) is filled in with the trace table.
//  - debugLine: a DWARF 5 .debug_line section with the same rows, for outside debuggers (writeDebugLine; ELF only); and,
//    when the selector recorded them (Image::debugFuncs, x86-64 and AArch64), .debug_abbrev and .debug_info with the functions, their
//    variables and the types (obj/debug_info.hpp).
//  - unwindTables: .eh_frame (obj/eh_frame.hpp, the same rules as in an object) and .eh_frame_hdr (its sorted search
//    table) loaded after the payload, with a PT_GNU_EH_FRAME program header, so debuggers and profilers (gdb, perf) walk
//    the stack of an OkayScript program. The code's addresses do not change: the payload still starts at
//    executablePayloadAddress(), after the ELF header and room for 8 program headers (two entries here; a hosted program
//    has six), so `strip` keeps the table where it is.
struct ExecutableOptions {
    bool debugLine = false;
    bool unwindTables = false;
    // A freestanding program (OkayScript's --freestanding, design note 123): the start code calls the global
    // initializers and then this function instead of main, with no arguments and no system call at all; if it returns,
    // the finalizers run and the start code then loops for ever (there is no operating system to end the process).
    std::string entry;
    // A hosted program (OkayScript's linux-x64 programs that load libraries, design note 60): not empty, these shared
    // libraries (DT_NEEDED, "libc.so.6") are loaded with the program by the system's loader (PT_INTERP `interpreter`),
    // the start code goes through the C library's own start (__libc_start_main), and the C functions the code calls
    // (Image::imports) are bound when the program is loaded (DF_BIND_NOW). x86-64 only. Empty: a static program, as before.
    std::vector<std::string> needed;
    std::string interpreter = "/lib64/ld-linux-x86-64.so.2";
};

// The executable of an Image whose code and data are laid out and resolved (resolveAll), for its machine (im.arch),
// starting at entryOff; with options.debugLine, plus a .debug_line section of im.lines for the code [0, codeEnd).
std::vector<unsigned char> writeElfExecutable(const Image& im, std::size_t entryOff, std::size_t codeEnd,
                                              const std::vector<std::string>& files, const ExecutableOptions& options);

// The DWARF 5 line number program (section 6.2 of the DWARF 5 standard) of the rows of Image::lines, as the bytes of a
// .debug_line section: one sequence from the first row to `codeEnd` (an offset into Image::bytes), addresses
// payloadAddress + offset. `files` are the paths of Image/Module file indexes (file entry i is files[i]; directory 0 is
// "."). One row of the program for each entry of `rows`, in order, then DW_LNE_end_sequence at codeEnd.
std::vector<unsigned char> writeDebugLine(const std::vector<Image::LineRow>& rows, const std::vector<std::string>& files,
                                          std::size_t codeEnd, std::uint64_t payloadAddress);

}  // namespace okaycodegen
