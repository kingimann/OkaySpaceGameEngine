#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace okaycodegen {

// One function a program calls in a Windows DLL, by name.
struct PeImport {
    std::string dll;  // "kernel32.dll"
    std::string name;
};

// Link COFF objects (AMD64) into one PE32+ console program, with the given DLL imports. The linker is
// okay-link's (tools/okayms/, okayms::link_executable): it writes the DOS header, PE headers, sections, import
// directory and the call thunks for the imports. OkayCodegen has no PE writer of its own (CLAUDE.md rules
// 19c, 19d). `entry` names the function the image starts at. Empty, with the reason in `error`, when the
// linker refuses (a name nothing defines or imports, an unreadable object).
//
// Needs tools/okayms/include on the include path and okay-ms's linker objects at link time (the
// OkayCodegen build keeps them apart from build/obj, which okay-cc links without them).
// `stackReserve`: the SizeOfStackReserve of the image (bytes); 0 keeps the linker's default.
std::vector<unsigned char> linkPe(const std::vector<std::vector<unsigned char>>& coffObjects,
                                  const std::vector<PeImport>& imports, const std::string& entry, std::string& error,
                                  std::uint64_t stackReserve = 0);

}  // namespace okaycodegen
