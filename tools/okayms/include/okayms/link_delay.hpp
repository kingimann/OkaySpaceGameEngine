#pragma once

// OkayLink round 3: the delay-load import table (link.exe's /DELAYLOAD). Written from Microsoft's "PE Format" document,
// section "Delay-Load Import Tables (Image Only)" (the 32-byte directory entry and its name, module handle, address and
// name tables), from Microsoft's documentation of the delay-load helper ("Linker support for delay-loaded DLLs",
// "Understanding the delay load helper function": FARPROC __delayLoadHelper2(PCImgDelayDescr, FARPROC* iat_entry), and
// the attribute dlattrRva = 1 that marks a table of RVAs), and from Microsoft's "x64 exception handling" page for the
// unwind information of the shared thunk. The machine code is from the Intel and AMD instruction set manuals. Our own
// code and layout; nothing was copied from another linker.

#include "okayms/coff.hpp"
#include "okayms/link.hpp"

#include <vector>

namespace okayms {

// One object that holds the whole delay-load table for `imports` (every DLL among them), to be linked like any other:
//   .rdata  the directory (one 32-byte entry per DLL and a null entry; __okay_delay_import_directory and
//           __okay_delay_import_directory_end bound it, link_executable points data directory 13 at it), the name tables
//           (hint/name RVAs or ordinals with the high bit set), the hint/name entries and the DLL names;
//   .data   the delay import address tables (each entry first holds the address of its load thunk) and one module
//           handle slot per DLL;
//   .text   per function a stub `X: jmp [__imp_X]` and a load thunk `lea rax, [__imp_X]; jmp __tailMerge_<dll>`; per DLL
//           the shared thunk that saves the argument registers, calls __delayLoadHelper2(descriptor, rax) and jumps to the
//           address it returns (the helper has written it into the address table, so later calls go straight there);
//   .pdata / .xdata  unwind information for each shared thunk (it pushes registers, so an exception the helper raises
//           must unwind through it correctly).
// __delayLoadHelper2 is left undefined: the runtime library supplies it.
ObjectFile delay_import_object(const std::vector<ImportedSymbol>& imports);

}  // namespace okayms
