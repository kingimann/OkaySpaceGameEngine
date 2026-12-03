#pragma once

#include "ir/ir.hpp"

#include <string>
#include <vector>

namespace okaycodegen {
namespace x64 {

// A whole module for Windows x64: a relocatable COFF object (AMD64) whose code follows the Microsoft x64
// calling convention (x64/abi_win64.hpp), or empty with the reason in `error` (a Windows x64 case that is
// not done yet, or a jump to a label that is missing). Names the module does not define stay undefined
// symbols for the linker (obj/pe.hpp links them to kernel32.dll).
std::vector<unsigned char> coffObject(const Module& m, std::string& error);

}  // namespace x64
}  // namespace okaycodegen
