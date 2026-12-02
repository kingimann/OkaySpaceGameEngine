#pragma once

#include "obj/image.hpp"

#include <cstddef>
#include <vector>

namespace okaycodegen {

// Fill in the jumps between labels of the Image itself (Rel32 fixes); false (im.why says why)
// when a label is missing. The other fixes become relocations of the object file.
bool resolveLocal(Image& im);

// Fill in every fix, for an executable loaded at 0x400000 (writeElfExecutable's layout); false
// (im.why says why) when a name is missing or a jump is too far.
bool resolveAll(Image& im);

// A relocatable ELF64 object (x86-64) of the Image; call resolveLocal first.
std::vector<unsigned char> writeElfObject(Image& im);

// A static ELF64 executable (x86-64) whose one loadable segment is the payload; execution starts
// entryOff bytes into it.
std::vector<unsigned char> writeElfExecutable(const std::vector<unsigned char>& payload, std::size_t entryOff);

}  // namespace okaycodegen
