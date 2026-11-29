# OkayLink: our own linker

OkayLink is our own native linker. The program is `okay-link`, part of okay-ms (`tools/okayms/`). It takes object
files and libraries and writes Windows x64 programs (EXE) and libraries (DLL). The goal (owner, 2026-11-29) is to stop
needing Microsoft's `link.exe` one day, and with it GNU's `ld`, which is what our releases really use today.

**Nothing in production uses OkayLink.** Release builds are cross-compiled on Linux with MinGW and linked by MinGW's
GNU `ld`. `link.exe` is used only by the optional CI job "MSVC build and test (not required)". Both stay the default and
the fallback. OkayLink is switched on for the engine only when it can link the whole engine reliably, including
exceptions, thread-local storage and runtime start-up (see "Switch only when" below), and only with the owner's
approval (CLAUDE.md rules 17 and 19).

This page is the OkayLink guide: what it does, what each part is written from, what is missing, the plan, and how to
try it. The rest of okay-ms (the compiler `okay-cl` and the librarian `okay-lib`) is in `docs/platform/own_msvc_plan.md`.

## Where the code is

| File | What it does |
|---|---|
| `tools/okayms/include/okayms/coff.hpp`, `src/coff.cpp` | Reads and writes COFF object files, also the big-object form (`/bigobj`). |
| `tools/okayms/include/okayms/archive.hpp`, `src/archive.cpp` | Reads and writes archives (`.lib`, `.a`): Microsoft's and GNU's member names, both symbol indexes, short import members. |
| `tools/okayms/include/okayms/link.hpp`, `src/link.cpp` | The linker: library search, `.drectve`, COMDAT, symbol resolution, layout, imports, exports, TLS, base relocations, the PE file. |
| `tools/okayms/include/okayms/link_target.hpp`, `src/link_amd64.cpp` | The machine interface and its x64 (AMD64) table: relocation types and the import call stub. |
| `tools/okayms/include/okayms/implib.hpp`, `src/implib.cpp` | `.def` files and import libraries (shared with `okay-lib`). |
| `tools/okayms/cmd/okay-link.cpp` | The command line (link.exe's options). |
| `tools/okayms/cmd/okay-pedump.cpp` | Prints and compares the facts of a finished EXE or DLL. |
| `tools/okayms/linkcompat/` | The test programs both comparisons use, and the link.exe comparison script. |
| `tools/okayms/tests/test_okaylink.cpp` | Round 1's tests (the older linker tests are `test_link`, `test_comdat`, `test_import`, `test_dll`, `test_basereloc`, `test_mingw`, ...). |

## Written from

All code is our own (CLAUDE.md rule 19a). Nothing was copied, ported or closely followed from LLVM's lld, GNU ld,
Wine, or any other linker. The sources are documents:

| Part | Written from |
|---|---|
| COFF objects: header, section table, symbol table, string table, relocations, the relocation-count overflow form | Microsoft, "PE Format" (learn.microsoft.com), sections "COFF File Header", "Section Table", "COFF Relocations", "COFF Symbol Table" |
| x64 relocation types (ADDR64, ADDR32, ADDR32NB, REL32 to REL32_5, SECTION, SECREL) | "PE Format", "Type Indicators", x64 processors |
| Grouped sections (`.text$mn`, `.CRT$XCU`: the part after `$` orders the pieces) | "PE Format", "Grouped Sections (Object Only)" |
| COMDAT selection (no duplicates, any, same size, exact match, associative, largest) | "PE Format", "COMDAT Sections (Object Only)" and the section-definition auxiliary record |
| Weak externals and their search rules | "PE Format", "Auxiliary Format 3: Weak Externals" |
| Common symbols (undefined with a size) | "PE Format", "Section Number Values" and "Storage Class" |
| `.drectve` (linker options inside objects) | "PE Format", "The .drectve Section (Object Only)", and Microsoft's link.exe option pages |
| Archives: signature, member headers, first and second linker members, the longnames member | "PE Format", "Archive (Library) File Format" |
| Import libraries, both forms: the short import member (header 00 00 FF FF, version 0) and the long form of ordinary objects with `.idata$2` to `.idata$7` | "PE Format", "Import Library Format" and "The .idata Section" |
| The image: DOS stub, PE header, optional header, data directories, section alignment | "PE Format", "Optional Header (Image Only)" and "Section Table" |
| Import directory, lookup and address tables, hint/name table | "PE Format", "The .idata Section" |
| Export directory, export address table, name pointer table (sorted), ordinal table, forwarders | "PE Format", "The .edata Section (Image Only)" |
| Base relocations (DIR64) | "PE Format", "The .reloc Section (Image Only)" |
| TLS directory and callbacks | "PE Format", "The .tls Section" |
| Exception table (`.pdata`, sorted) | "PE Format", "The .pdata Section" |
| Load configuration directory | "PE Format", "The Load Configuration Structure (Image Only)" |
| Debug directory (CodeView RSDS record, no PDB) | "PE Format", "The Debug Section" |
| Big objects (`/bigobj`): 56-byte header, 32-bit section numbers, 20-byte symbols | The Windows SDK header `winnt.h` (`ANON_OBJECT_HEADER_BIGOBJ`, `IMAGE_SYMBOL_EX`) |
| The command line | Microsoft's documentation of the link.exe options ("MSVC linker reference") |
| The x64 import stub `jmp qword ptr [rip+disp32]` | The Intel and AMD instruction set manuals |
| Library search order (given libraries, then `/DEFAULTLIB` ones; first library that defines a symbol wins) | Microsoft's documentation of how link.exe searches libraries and of the `LIB` environment variable |

Some things GNU's tools put into objects are not in any of these documents. OkayLink reads them as the objects show
them, and says so in the code:

* GNU section names: `.text.startup` and other `.name.more` forms go into the section before the second dot;
  `.ctors` / `.dtors` (and `.ctors.NNNNN` with a priority) are GNU's constructor lists; `.gcc_except_table` is read-only
  data; `.debug_*` (DWARF) is dropped.
* GNU's import libraries keep the pieces of one DLL in member-name order (head, functions, end).
* Stripped GNU libraries (libstdc++) have COMDAT sections with no section symbol: kept once per name.
* Symbols that GNU's runtime expects the linker to make: `__CTOR_LIST__`, `__DTOR_LIST__` (built from the `.ctors` and
  `.dtors` pieces, with -1 at the start and a null at the end, the interface MinGW's start-up code reads),
  `__image_base__`, and the null import descriptor after `.idata$2`.
* GNU's `-aligncomm:name,log2` option in `.drectve`.

And one thing from Microsoft's runtime that is not in the PE Format document: the load-configuration object of the
MSVC runtime names table symbols that link.exe defines (`__guard_*`, `__enclave_config`, `__volatile_metadata`, ...).
OkayLink writes none of those tables, so it defines them as 0 ("no table"). This is unverified until the link.exe
job runs.

## The requirements, what OkayLink does, and what is missing

The owner's list (2026-11-29), one row each. "Round 1" is this change.

| Requirement | What `okay-link` does now | Gaps |
|---|---|---|
| Accept MSVC-generated COFF objects and static libraries | Reads COFF and big objects, Microsoft archives with both linker members and the longnames member, short import members, `.drectve`, every COMDAT selection, weak externals, common symbols, `/ALTERNATENAME`. okay-cl's objects have always linked. | **Never run on real cl.exe objects or the Windows SDK and MSVC runtime libraries**: that is what the link.exe job does (not yet seen running). Link-time code generation objects (`/GL`) cannot be read (they are not COFF; such a member is kept with its error and named if a symbol is missing). |
| Also GNU/MinGW objects and `.a` archives (what production uses) | Round 1: GNU archives, GNU section names, GNU's long import libraries (libkernel32.a, libmsvcrt.a), stripped COMDATs, `.bss` with no bytes, `-export:` and `-aligncomm:`. C and C++ programs built by MinGW link against MinGW's own libgcc, libgcc_eh, libstdc++, libmingw32, libmingwex, libmsvcrt and import libraries, and run like GNU ld's. | MinGW's `.rdata_runtime_pseudo_reloc` (GNU's auto-import of data without `dllimport`) is not made: such code fails to link with a clear undefined-symbol message. No GNU-ld-style command line yet, so g++ cannot call OkayLink as its linker. |
| Resolve symbols and external function references | Library search like link.exe's (first library that defines the symbol wins, then `/DEFAULTLIB` libraries), weak definitions, `/INCLUDE`, entry point picked like link.exe's, `__imp_X` for a local `X` (link.exe's LNK4217 case), dead code may name what nothing defines (like `/OPT:REF`). | Import by ordinal only from a short import member is refused (named in the message). `/OPT:ICF` (folding equal functions) is not done; the image is a little bigger than link.exe's. |
| Relocations, memory alignment, executable sections | All x64 relocation types that objects use in images; section alignment from each piece's flags; grouped sections ordered; `.pdata` sorted; base relocations for every 64-bit address; section flags merged. | `/MERGE` and `/SECTION` are accepted and ignored. No incremental linking (not needed). |
| Valid Windows x64 EXE and DLL files | Headers, sections, imports, exports, base relocations, TLS directory, exception table, load configuration, an optional CodeView debug directory. Wine, okay-winrun and (for okay-cl programs) the earlier rounds run them. | No PDB file (`/DEBUG` writes only the directory). No resources (`.rsrc`, `/MANIFEST`), so no icon or version information yet. No checksum. Never run on real Windows yet (the link.exe job will). |
| Windows SDK libraries, DLL imports and exports | Short-form import libraries (the SDK's and okay-lib's) and long-form (MinGW's), also both in one program; exports from `/EXPORT`, `.def`, and `.drectve`, with `name=internal`, `@ordinal`, `NONAME`, `DATA`, `PRIVATE` and forwarders; the name table sorted; `/IMPLIB` writes the DLL's import library. | Delay-loaded imports (`/DELAYLOAD`) not done. Import by ordinal from a library not done. |
| Detailed error reporting and diagnostics | Undefined symbols: all of them listed, each with the object and section that use it. Duplicates: both objects. Relocation overflow: the symbol, the relocation type's PE Format name, the offset, object and section. `/VERBOSE`: every archive member pulled, the symbol it was pulled for and who wanted it, the default libraries opened, the `.drectve` options ignored, unused code that names undefined symbols, unreadable archive members. `/MAP`: sections, every input piece with its object and size, every public symbol with its address and defining object, the imports. | No "did you mean" for mangled C++ names, no undecorated names in messages yet. The map is our own plain format, not link.exe's. |
| Designed for future Linux and ARM64 | Relocations and the import stub are behind the `Machine` table (`link_target.hpp`); the x64 one is `link_amd64.cpp`. Reading objects, resolving symbols and placing sections do not depend on the machine. | The PE writing is still inside `link_executable` (see "Future targets"). No ELF output, no ARM64 table yet. |

## Command line

`okay-link [options] files... [@response-file]`. Files are objects (`.obj`, `.o`) and libraries (`.lib`, `.a`).
A library named without a folder is looked for in each `/LIBPATH:` folder, then in the folders of the `LIB`
environment variable, as link.exe does.

Options that do something: `/OUT:` `/ENTRY:` `/NOENTRY` `/SUBSYSTEM:CONSOLE|WINDOWS` `/DLL` `/LIBPATH:` `/DEFAULTLIB:`
`/NODEFAULTLIB[:name]` `/INCLUDE:` `/ALTERNATENAME:from=to` `/EXPORT:` `/DEF:` `/IMPLIB:` `/MAP[:file]` `/VERBOSE`
`/DEBUG` `/BASE:` `/STACK:` `/HEAP:` `/MACHINE:X64`.

Accepted with no effect yet (so existing command lines work): `/NOLOGO` `/INCREMENTAL[:NO]` `/OPT:*` `/DYNAMICBASE`
`/NXCOMPAT` `/LARGEADDRESSAWARE` `/HIGHENTROPYVA` `/RELEASE` `/MANIFEST*` `/PDB:` `/ERRORREPORT:*` `/TIME` `/GUARD:*`
`/VERSION:` `/IGNORE:` `/NATVIS:` `/LTCG*` `/MERGE:` `/FILEALIGN:` `/CETCOMPAT*` and a few more (the list is in
`cmd/okay-link.cpp`). Any other option is an error, so nothing is silently ignored.

Without `/ENTRY:` the entry point is `entry` if an object defines it (okay-ms's own programs), otherwise link.exe's
default for the subsystem: `mainCRTStartup` (console), `WinMainCRTStartup` (windows), `_DllMainCRTStartup` (DLL), or
GNU's `DllMainCRTStartup`.

## Design for future targets

What is generic now:

* Reading objects and archives (`coff.cpp`, `archive.cpp`) does not care about the machine; the machine number is kept.
* Library search, `.drectve`, COMDAT selection, symbol resolution, the dead-code walk, section grouping and layout
  (`link.cpp`) never look at instruction bytes.
* Everything machine-specific goes through `struct Machine` (`link_target.hpp`): the relocation names, widths and how
  each is applied, and the import call stub. `link_amd64.cpp` is the x64 table. An object whose machine is not x64 is
  refused by name.

What is left, in order:

1. **ARM64 table.** A second `Machine` (`link_arm64.cpp`) from the ARM64 relocation list in the PE Format document
   (ADDR64, BRANCH26, PAGEBASE_REL21, PAGEOFFSET_12A/12L, SECREL_*, ...), its import stub (ADRP, LDR, BR), and
   range-extension thunks for BRANCH26 calls that do not reach (the one new layout feature). `machine_for` and the
   image's machine field then come from the objects.
2. **Split the PE writer out.** The header, data directories and section table are written at the end of
   `link_executable`. They move behind an output-format interface (`write_image(layout, format)`), so an ELF writer can
   be added for Linux: ELF needs its own relocation types per machine (x86-64 and AArch64 psABI documents) and dynamic
   linking (PLT, GOT, `.dynamic`), which is a larger second project.
3. **Linux objects.** Reading ELF relocatable objects is a separate reader (the System V ABI documents); the symbol
   resolution and layout are reused.

## Compatibility tests

### Against GNU ld, here (MinGW objects, Wine and okay-winrun)

`tools/okayms/tests/test_okaylink.cpp`, run by `sh tools/okayms/build.sh`. For each program in
`tools/okayms/linkcompat/`, MinGW's g++ compiles the objects; MinGW's own linker links them (`g++ -static`) for the
reference; `okay-link` links the same objects with the same MinGW libraries; both programs run under Wine and under our
okay-winrun; the exit code and the whole output must be the same.

Round 1 results (`tests 13, checks passed 152, failed 0`):

| Program | What it covers | GNU ld | okay-link (Wine and okay-winrun) |
|---|---|---|---|
| `plain.c` | C runtime start-up, printf, malloc, qsort | exit 45 | exit 45, same output |
| `eh.cpp` | C++ exceptions through frames with destructors, rethrow, catch by base class, std::string, std::vector, iostream (libstdc++) | exit 22 | exit 22, same output |
| `tls.cpp` | `thread_local` with a constructor, a second thread (GCC's emulated TLS) | exit 9 | exit 9, same output |
| `ctors_a.cpp` + `ctors_b.cpp` | static constructors and destructors in two objects, `atexit`, a `.CRT$XCU` hook | exit 11 | exit 11, same output |
| `weak_a.c` + `weak_b.c` | weak definitions, a strong one overriding | exit 42 | exit 42, same output |
| `eh.cpp` with `-Wa,-mbig-obj` | the big object form | exit 22 | exit 22, same output |
| `lib_main.c` + `libsq.a` | a static library; `/VERBOSE` shows `lib_a.o` pulled for `lib_square` and `lib_b.o` not pulled | exit 25 | exit 25, same output |
| `dll_lib.c` + `dll_lib.def` and `dll_main.c` | a DLL (exports from dllexport and a .def), okay-link's import library, an EXE that imports a function and a variable from it | exit 6 | exit 6, same output |
| `sdk.c` | kernel32 and user32 imports through okay-lib import libraries (short form) next to MinGW's long-form libraries | exit 10 | exit 10, same output |

The same file also checks the COMDAT selections, the diagnostics (exact messages below), `.drectve` (`/DEFAULTLIB`,
`/INCLUDE`, `-export:`, an ignored option, a missing default library) and a DLL built from a `.def` file with
ordinals, `NONAME`, an internal name, a forwarder and `/EXPORT` (the name table is checked to be sorted).

Messages from that run:

```
undefined symbol gone_function (referenced by caller.obj, section .text)
duplicate symbol entry: defined in one.obj and in two.obj
ADDR32 relocation does not fit: symbol far_table, IMAGE_REL_AMD64_ADDR32 at offset 0x1 in wide.obj, section .text
pulled util.lib(helper.obj) for helper, referenced by main.obj
```

### Against link.exe, in CI (unverified until it runs)

CI job **"OkayLink vs link.exe (not required)"** (`okaylink-compat` in `.github/workflows/ci.yml`), beside the
optional MSVC job, on `windows-latest`. Like that job it runs on pushes to main, nightly and by hand, not on pull
requests, and it is not a required check. It runs `tools/okayms/linkcompat/run_linkexe_compat.ps1`, which:

1. builds `okay-link` and `okay-pedump` with cl.exe;
2. compiles each test program with cl.exe (`/EHsc /O2 /MT`);
3. links it twice: with link.exe and with okay-link, the same objects and libraries (the MSVC runtime comes from the
   objects' `/DEFAULTLIB` and the `LIB` folders);
4. runs both and compares stdout, stderr and the exit code;
5. compares the images with `okay-pedump --compare`: kind, subsystem, entry point, TLS directory and callbacks,
   exception table present and sorted, base relocations, every export, every import of link.exe's image (extra imports
   in OkayLink's image are listed as notes: link.exe drops imports of code `/OPT:REF` removed).

It covers plain C, C++ exceptions (`/EHsc`), `thread_local`, static constructors with a `.CRT$XCU` hook, kernel32 and
user32 imports, a static library made by lib.exe, and a DLL (dllexport, `.def` and `/IMPLIB`) with an EXE that imports
from it. **It has not run yet.** It was written carefully and its YAML parsed locally, but no Windows machine was
available here: the first runs will show what real MSVC objects and the MSVC runtime still need.

`okay-pedump image` prints the facts of any EXE or DLL, which is useful on its own.

## Switch only when

The owner's rule: "Do not switch our production build system to OkayLink until it can reliably compile and link our
entire engine, including exception handling, thread-local storage and runtime initialization." Concretely, all of:

1. The link.exe job is green on main for a week (every program the same as link.exe's).
2. OkayLink links every program of the Windows release from the release build's own MinGW objects: `OkaySpace.exe`,
   `OkayEngine.exe`, `OkaySpacePlayer.exe`, the installer and the tests that run on Windows.
3. Those programs pass the same tests as the GNU-ld-linked ones (the Windows test jobs, and the owner trying a build).
4. Exceptions (C++ throw and catch, SEH), thread-local storage (GCC's and MSVC's forms) and runtime start-up
   (constructors, `atexit`, TLS callbacks) are each covered by a test that compares with the reference linker.
5. The owner approves. Then an opt-in CMake option comes first (off), then the default flips, and GNU ld stays the
   fallback for one release before anything is removed (CLAUDE.md rule 17).

## Staged plan

| Stage | What | State |
|---|---|---|
| 1 | Audit, plan (this page), machine interface | Done (round 1) |
| 2 | MinGW objects and libraries: C, C++ with exceptions, thread_local, constructors, DLLs, compared with GNU ld | Done for the test programs (round 1) |
| 3 | MSVC inputs we can make here: okay-lib import libraries, COMDAT selections, `.drectve`, `.def`, `/DLL` | Done (round 1) |
| 4 | Diagnostics: undefined, duplicate, overflow, `/VERBOSE`, `/MAP` | Done (round 1) |
| 5 | link.exe comparison job in CI | Written, not yet run |
| 6 | Fix what the link.exe job finds (real cl.exe objects, the MSVC runtime) | Next |
| 7 | A GNU-ld-style front end (`-o`, `-L`, `-l`, `--start-group`, ...) so `g++ -fuse-ld=` or a CMake option can call OkayLink for MinGW builds; GNU auto-import (pseudo relocations) | Next |
| 8 | Link the engine's real programs (start with the player, then the editor and launcher) from the release build's objects, compare with GNU ld | Planned |
| 9 | Resources (`.rsrc`: icon, version, manifest), PDB or at least a symbol map for crash reports, `/OPT:ICF` | Planned |
| 10 | Opt-in CMake option (off), owner's approval, flip, fallback kept a release | Planned |
| 11 | ARM64 machine table; then ELF output for Linux | Planned |

## Gap list towards "links the whole engine", in order

1. Run the link.exe job and fix what it shows (MSVC runtime libraries, `__guard_*` and load configuration, real cl.exe
   COMDAT and `.xdata` forms).
2. A GNU-ld-style command line so the MinGW build can call OkayLink (`-o`, `-L`, `-l`, `-static`, `--subsystem`,
   `--out-implib`, `-shared`, response files), and an opt-in CMake option (off by default).
3. GNU auto-import (`.rdata_runtime_pseudo_reloc`) for data used without `dllimport`; the engine's MinGW objects may
   need it.
4. Resources (`.rsrc`) from `windres` objects: the programs' icons, version information and manifests.
5. Link the release programs one by one and compare with GNU ld; speed (the engine is large: thousands of objects and
   the whole libstdc++).
6. Import by ordinal, `/DELAYLOAD`.
7. Debug information good enough for crash reports (a PDB, or our own map), `/OPT:ICF`.

## How to try it

It is not in the Windows release (it is a developer tool, like the rest of okay-ms). From a checkout on Linux with
MinGW and Wine installed:

```sh
sh tools/okayms/build.sh                 # builds okay-link and runs okay-ms's tests, test_okaylink among them
cd /tmp && cat > hi.c <<'EOF'
#include <stdio.h>
int main(void) { printf("hello from OkayLink\n"); return 3; }
EOF
x86_64-w64-mingw32-gcc -c hi.c -o hi.o
f() { x86_64-w64-mingw32-gcc -print-file-name=$1; }
~/OkaySpaceGameEngine/tools/okayms/build/okay-link /VERBOSE /MAP /OUT:hi.exe $(f crt2.o) $(f crtbegin.o) hi.o \
  $(f libmingw32.a) $(f libgcc.a) $(f libgcc_eh.a) $(f libmoldname.a) $(f libmingwex.a) $(f libmsvcrt.a) \
  $(f libkernel32.a) $(f crtend.o)
wine hi.exe; echo $?                     # hello from OkayLink, then 3
~/OkaySpaceGameEngine/tools/okayms/build/okay-pedump hi.exe   # its imports, sections, TLS, exception table
```

On Windows with Visual Studio: `pwsh -File tools/okayms/linkcompat/run_linkexe_compat.ps1` runs the link.exe comparison.
