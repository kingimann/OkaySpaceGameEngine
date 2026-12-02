#pragma once

// okay-cc's front end ends in OkayCodegen's IR (tools/okaycodegen/ir/ir.hpp): the lowerer
// (lower.cpp) writes it, OkayCodegen optimizes it and makes machine code from it.
#include "diag.hpp"
#include "ir/ir.hpp"

#include <string>
#include <vector>

namespace okaycc {

using okaycodegen::Block;
using okaycodegen::Function;
using okaycodegen::Global;
using okaycodegen::Inst;
using okaycodegen::Module;
using okaycodegen::Operand;
using okaycodegen::SrcPos;

// Lower a C or C++ program to the IR and optimize it.
Module lowerSource(const std::string& source, Diagnostics& diags, const std::string& file = "t.c",
                   const std::vector<std::string>& includes = {});
// The IR of a program as text (okay-cc --ir).
std::string irText(const std::string& source, Diagnostics& diags, const std::string& file = "t.c",
                   const std::vector<std::string>& includes = {});

}  // namespace okaycc
