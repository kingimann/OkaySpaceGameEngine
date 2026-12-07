#pragma once

#include "ir/ir.hpp"
#include "obj/image.hpp"

namespace okaycodegen {
namespace x64 {

// The calling convention the code follows: System V AMD64 (Linux, x64/abi_sysv.hpp) or the
// Microsoft x64 convention (Windows, x64/abi_win64.hpp). SysVOnWindows is System V code inside a Windows program
// (x64/windows_pe.hpp, PeOptions::systemVInside): the same code as SysV, except that a frame of 4096 bytes or more
// touches its stack pages one at a time, as Windows needs (it grows the stack through one guard page).
enum class Target { SysV, Win64, SysVOnWindows };

// x86-64 instruction selection for one function: its machine code (prologue, every IR
// instruction, epilogue) is appended to im.bytes, its label and its block labels to im.labels,
// and a symbol for it to im.pubs. Integer values use the registers assignRegs gives them; calls
// and parameters follow the target's ABI (System V by default). Win64 does not yet handle a float and an
// integer argument in one call or one function, a variadic function or call that passes a float, or the
// System V only built-ins (setjmp, atomics, syscall): it sets im.bad and im.why instead of guessing.
void selectFunction(Image& im, const Function& f, Target target = Target::SysV);

// d = the address of this thread's copy of the thread-local symbol `sym` (Inst::tls): the ELF initial-exec sequence, or
// with im.coffTls the Windows COFF one through _tls_index (select.cpp has the encodings). Clobbers rax and rcx (COFF).
void leaTls(Image& im, int d, const std::string& sym);

}  // namespace x64
}  // namespace okaycodegen
