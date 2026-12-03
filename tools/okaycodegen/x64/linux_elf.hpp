#pragma once

#include "ir/ir.hpp"
#include "obj/elf.hpp"

#include <string>
#include <vector>

namespace okaycodegen {
namespace x64 {

// A whole module for x86-64 Linux: a relocatable ELF64 object, or empty with the reason in
// `error` (undefined names stay relocations for the linker, link/link.hpp).
std::vector<unsigned char> elfObject(const Module& m, std::string& error);

// What an object carries beyond its code (additive: elfObject(m, error) is the same as options all off).
//  - noteGnuStack: an empty .note.GNU-stack section, so the GNU linkers keep the stack of the program it is linked into
//    not executable (obj/image.hpp, Image::noteGnuStack). For objects that g++/ld link into a C or C++ program.
struct ObjectOptions {
    bool noteGnuStack = false;
};
std::vector<unsigned char> elfObject(const Module& m, std::string& error, const ObjectOptions& options);

// A whole module as a static ELF64 executable on its own (no linker): start code that runs the
// __okay_init_* functions, calls main(argc, argv, envp), runs the __okay_fini_* functions and
// exits with main's result. Empty with the reason in `error` (no main, a name not defined).
std::vector<unsigned char> elfExecutable(const Module& m, std::string& error);

// What an executable carries beyond its code (obj/elf.hpp ExecutableOptions: the trace table and DWARF .debug_line);
// elfExecutable(m, error) is the same as all options off.
std::vector<unsigned char> elfExecutable(const Module& m, std::string& error, const ExecutableOptions& options);

}  // namespace x64
}  // namespace okaycodegen
