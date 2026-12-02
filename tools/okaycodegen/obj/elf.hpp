#pragma once

#include "obj/image.hpp"

#include <cstddef>
#include <vector>

namespace okaycodegen {

// Fill in the jumps between labels of the Image itself (Rel32, and for AArch64 A64Jump26 and
// A64Branch19 fixes); false (im.why says why)
// when a label is missing. The other fixes become relocations of the object file.
bool resolveLocal(Image& im);

// Fill in every fix, for an executable loaded at 0x400000 (writeElfExecutable's layout); false
// (im.why says why) when a name is missing or a jump is too far.
bool resolveAll(Image& im);

// A relocatable ELF64 object (x86-64, or AArch64 when im.arch says so) of the Image; call resolveLocal first.
std::vector<unsigned char> writeElfObject(Image& im);

// A static ELF64 executable whose one loadable segment is the payload; execution starts
// entryOff bytes into it.
// `arch` sets e_machine (and the segment alignment); the payload's code is for that machine.
std::vector<unsigned char> writeElfExecutable(const std::vector<unsigned char>& payload, std::size_t entryOff,
                                              Arch arch = Arch::X64);

}  // namespace okaycodegen
