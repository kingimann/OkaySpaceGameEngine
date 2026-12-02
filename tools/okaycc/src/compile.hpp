#pragma once

#include "diag.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace okaycc {

// A program compiled by okay-cc's front end (lower.hpp) and OkayCodegen's x86-64 back end
// (tools/okaycodegen/x64/linux_elf.hpp). The system assembler and linker are not used.

// A static ELF64 executable for x86-64 from one file (it must define main).
std::vector<unsigned char> compileToElf(const std::string& source, Diagnostics& diags,
                                        const std::string& file = "t.c",
                                        const std::vector<std::string>& includes = {});

// A listing of the x86-64 machine code (okay-cc --asm; tools/okaycodegen/x64/listing.hpp): the
// instructions OkayCodegen chose, with their bytes, then the data. Not assembler input.
std::string compileToListing(const std::string& source, Diagnostics& diags, const std::string& file = "t.c",
                             const std::vector<std::string>& includes = {});

// Keep records for unwinding in every function (for a file that has no try or throw itself, but
// is linked with code that does). Off by default.
void setForceExceptions(bool on);

// A relocatable ELF64 object. Undefined names stay unresolved.
std::vector<unsigned char> compileToObject(const std::string& source, Diagnostics& diags,
                                           const std::string& file = "t.c",
                                           const std::vector<std::string>& includes = {});

}  // namespace okaycc
