# OkayLink: our own linker

OkayLink is our own native linker. The program is `okay-link`, part of okay-ms (`tools/okayms/`). It takes object
files and libraries and writes Windows x64 programs (EXE) and libraries (DLL). The goal (owner, 2026-11-29) is to stop
needing Microsoft's `link.exe` one day, and with it GNU's `ld`, which is what our releases really use today.

**Nothing in production uses OkayLink.** (Round 2 added an opt-in switch, `-DOKAY_USE_OKAYLINK=ON`, for developer MinGW builds; releases refuse it: "The CMake option" below.) Release builds are cross-compiled on Linux with MinGW and linked by MinGW's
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
| `tools/okayms/include/okayms/link_gnu.hpp`, `src/link_gnu.cpp` | Round 2: GNU ld's command line (what MinGW's g++ passes), response files, the `-l` search. |
| `tools/okayms/include/okayms/link_rsrc.hpp`, `src/link_rsrc.cpp` | Round 2: resources: reads the resource trees of windres and cvtres objects, merges them, writes one `.rsrc`. |
| `tools/okayms/cmd/okay-link.cpp` | The command line: link.exe's options, or GNU ld's when started as `ld`, `collect2`, `*-ld` or with `-flavor gnu`. |
| `tools/okayms/cmd/okay-pedump.cpp` | Prints and compares the facts of a finished EXE or DLL. |
| `tools/okayms/linkcompat/` | The test programs both comparisons use, and the link.exe comparison script. |
| `tools/okayms/tests/test_okaylink.cpp` | Round 1's and round 2's tests (the older linker tests are `test_link`, `test_comdat`, `test_import`, `test_dll`, `test_basereloc`, `test_mingw`, ...). |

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
| GNU ld's command line (round 2): the options, `-l` and its search order on Windows targets, response files | The GNU ld manual: "Command Line Options", "Options Specific to i386 PE Targets", "ld and WIN32 (cygwin/mingw)"; and the command lines `x86_64-w64-mingw32-g++ -v` shows |
| GNU auto-import (round 2): the runtime pseudo-relocation list | The documented layout of the list MinGW's start-up code reads (mingw-w64's `pseudo-reloc.c`, version 2: a header of three 32-bit words 0, 0, 1, then {import slot RVA, field RVA, field size in bits} per place); only the data structure, not its code |
| Resources (round 2): the `.rsrc` tree | "PE Format", "The .rsrc Section" (directory tables, entries, strings, data entries); windres and cvtres objects as they are (data entries are ADDR32NB relocations) |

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
| Also GNU/MinGW objects and `.a` archives (what production uses) | Round 1: GNU archives, GNU section names, GNU's long import libraries (libkernel32.a, libmsvcrt.a), stripped COMDATs, `.bss` with no bytes, `-export:` and `-aligncomm:`. C and C++ programs built by MinGW link against MinGW's own libgcc, libgcc_eh, libstdc++, libmingw32, libmingwex, libmsvcrt and import libraries, and run like GNU ld's. Round 2: GNU ld's command line, so `g++ -B<folder>/` links with OkayLink (and the CMake option `OKAY_USE_OKAYLINK`); GNU auto-import (data of a DLL used without `dllimport`, with the runtime pseudo-relocation list), also for libstdc++ and libgcc as DLLs. | Objects compiled with `-flto` are refused (GCC's own intermediate code). `--export-all-symbols`, linker scripts (`-T`) and linking directly to a DLL are refused with a message. |
| Resolve symbols and external function references | Library search like link.exe's (first library that defines the symbol wins, then `/DEFAULTLIB` libraries), weak definitions, `/INCLUDE`, entry point picked like link.exe's, `__imp_X` for a local `X` (link.exe's LNK4217 case), dead code may name what nothing defines (like `/OPT:REF`). | `/OPT:ICF` (folding equal functions) is not done; the image is a little bigger than link.exe's. |
| Relocations, memory alignment, executable sections | All x64 relocation types that objects use in images; section alignment from each piece's flags; grouped sections ordered; `.pdata` sorted; base relocations for every 64-bit address; section flags merged. | `/MERGE` and `/SECTION` are accepted and ignored. No incremental linking (not needed). |
| Valid Windows x64 EXE and DLL files | Headers, sections, imports, exports, base relocations, TLS directory, exception table, load configuration, an optional CodeView debug directory. Round 2: resources (icons, version information, manifests, string tables, any resource) from windres and cvtres objects, several objects' trees merged into one `.rsrc`. Wine, okay-winrun and (for okay-cl programs) the earlier rounds run them. | No PDB file (`/DEBUG` writes only the directory). `/MANIFEST` (link.exe making a manifest itself) is not done: the manifest comes from a resource object. No checksum. Never run on real Windows yet (the link.exe job will). |
| Windows SDK libraries, DLL imports and exports | Short-form import libraries (the SDK's and okay-lib's) and long-form (MinGW's), also both in one program; exports from `/EXPORT`, `.def`, and `.drectve`, with `name=internal`, `@ordinal`, `NONAME`, `DATA`, `PRIVATE` and forwarders; the name table sorted; `/IMPLIB` writes the DLL's import library. | Delay-loaded imports (`/DELAYLOAD`) not done. (Round 2: import by ordinal from a short import member, a `NONAME` export, works: the lookup entry is the ordinal with the high bit set.) |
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
`cmd/okay-link.cpp`). Any other option is an error, so nothing is silently ignored. GNU ld's command line is the next
section.

Without `/ENTRY:` the entry point is `entry` if an object defines it (okay-ms's own programs), otherwise link.exe's
default for the subsystem: `mainCRTStartup` (console), `WinMainCRTStartup` (windows), `_DllMainCRTStartup` (DLL), or
GNU's `DllMainCRTStartup`.

## GNU ld's command line (round 2)

`okay-link` takes GNU ld's command line when it is started under the name `ld`, `collect2`, `ld.okay`, `ld.bfd` or
`<anything>-ld` (a symbolic link or a copy), or with `-flavor gnu` as its first two arguments. Without that it is
link.exe's command line, as before (`-flavor link` says so explicitly).

How g++ uses it: MinGW's g++ runs `collect2`, which runs GNU ld. The g++ here was built with `--with-ld`, which wins over
`-fuse-ld=` and over an `ld` found through `-B`; but g++ looks for `collect2` in the `-B` folder first. So a folder with a
link named `collect2` that points at `okay-link`, and `g++ -B<that folder>/ ...`, makes g++ link with OkayLink. It then
gets exactly the command line collect2 would get (shown by `g++ -v`), including `-plugin`, `-plugin-opt=...` and
`-m i386pep`.

Options that do something: `-o` `-L` `-l` (also `-l:file`) `-Bstatic` `-Bdynamic` `-static` (and `-dn`, `-dy`,
`-non_shared`, `-call_shared`) `--whole-archive` `--no-whole-archive` `-shared` / `--dll` `--out-implib` `-e` / `--entry`
`--subsystem windows|console[:major[.minor]]` `--image-base` `--major-os-version` `--minor-os-version`
`--major-subsystem-version` `--minor-subsystem-version` `--major-image-version` `--minor-image-version` `--stack`
`--heap` `--file-alignment` `--section-alignment` `--dynamicbase` `--nxcompat` `--high-entropy-va` `--tsaware` and
their `--disable-` forms, `--no-isolation`, `--no-bind`, `--enable-auto-import`, `--disable-auto-import`
(`--enable/--disable-runtime-pseudo-reloc`), `--allow-multiple-definition` / `-z muldefs`, `-u` / `--undefined` /
`--require-defined`, `-Map`, `--def` and a `.def` file given as an input, `--verbose`, `--version` / `-v`, `--help`,
`@file` (GNU's quoting: quotes group, a backslash takes the next character).

Accepted with no effect (they change nothing in what OkayLink writes): `--start-group` / `--end-group` (OkayLink always
searches every library again, like link.exe), `-plugin`, `-plugin-opt`, `--sysroot`, `-O<n>`, `--gc-sections`,
`--no-gc-sections`, `-s`, `-S`, `--enable-auto-image-base`, `--disable-auto-image-base`, `--as-needed`,
`--no-insert-timestamp`, `--no-undefined`, `--nostdlib`, `--large-address-aware`, `--build-id`, and a few more
(`kIgnored` in `src/link_gnu.cpp`; `--verbose` lists each one it ignored). Any other option is an error that names it
(`unknown option --frobnicate`), and so are `-T` (linker scripts), `--export-all-symbols`, another emulation than
`i386pep`, and an `-l` that finds only a DLL.

`-l NAME` looks in each `-L` folder in order, and in each folder for these names in order (the GNU ld manual's order for
Windows targets): with `-Bdynamic` `libNAME.dll.a`, `NAME.dll.a`, `libNAME.a`, `NAME.lib` (then `libNAME.dll` and
`NAME.dll`, which are refused); with `-Bstatic` `libNAME.a`, `NAME.lib`. A library given twice is read once.

Defaults are GNU ld's for PE+ images (what `objdump -p` shows on its programs): image base 0x140000000 (DLL
0x180000000), OS version 4.0, subsystem version 5.2, 2 MiB stack reserve, dynamic base, NX and high-entropy addresses
on. `-Map` writes the map in GNU ld's layout (a "Linker script and memory map" line, then each output section and every
input section in it with its address, size and object), so `scripts/module_sizes.py`, which reads the player's map,
reads OkayLink's too. The output gets mode 0755 like GNU ld's.

## GNU auto-import (round 2)

MinGW code may use a variable of a DLL without `__declspec(dllimport)`: `extern int dll_counter;`. The import library has
only `__imp_dll_counter` (the import slot) for it. GNU's answer, which OkayLink now does too:

1. When a symbol `X` is defined nowhere but an import library gives `__imp_X`, `X` is auto-imported (`--verbose`:
   `auto-import X through __imp_X, referenced by ...`). `--disable-auto-import` turns this off: `X` is then undefined.
2. Every place that uses `X` is written as if `X` were at the import slot, and gets an entry in the runtime
   pseudo-relocation list: `{RVA of __imp_X, RVA of the place, size of the place in bits}` after a 12-byte header
   `{0, 0, 1}` (the list's version 2). The list is a linker-made piece of `.rdata`, between the symbols
   `__RUNTIME_PSEUDO_RELOC_LIST__` and `__RUNTIME_PSEUDO_RELOC_LIST_END__`; libmingw32's empty fallback list is set aside.
3. At start-up, before `main`, MinGW's runtime (`_pei386_runtime_relocator` in libmingw32) walks the list: it subtracts the
   slot's address from each place and adds the address in the slot, the variable in the DLL.

Places of 64 bits (GCC's `.refptr.X` pointers, a pointer in initialised data) and 32-bit places (`ADDR32`, `REL32` to
`REL32_5`) are listed; any other relocation type to an auto-imported symbol is an error that says to use
`__declspec(dllimport)`.

## Resources (round 2)

A resource object (windres's `.rsrc` section, or cvtres's `.rsrc$01` and `.rsrc$02`) is read into its leaves: type,
name, language, bytes and code page, with the data entries' addresses taken from its ADDR32NB relocations. The leaves of
every resource object in the link (a program's own `.rc`, a library's version resource) are merged into one tree and one
new `.rsrc` section is written ("PE Format", "The .rsrc Section": at each level the named entries first in upper-case
order, then the numbered ones in increasing order; then the strings, the data entries and the data). Data directory 2
points at it. The same type, name and language given twice keeps the first one (the program's own objects come before
library members) and warns, naming both objects. `okay-pedump` lists every resource with its size and a checksum of its
bytes, and `okay-pedump --compare` compares them.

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

Round 2 adds (`test_okaylink` now `tests 17, checks passed 229, failed 0`; 18 tests):

| Test | What it covers | GNU ld | okay-link |
|---|---|---|---|
| `engine_object_forms` | the three object forms the engine showed (GNU `.bss` sizes, `.weak.` defaults, jump tables into a dropped COMDAT) | - | link |
| `def_exports` (extended) | an EXE imports the DLL's `NONAME` export by ordinal through okay-link's import library (`import expdll.dll!#9`), runs under Wine | - | exit 3 |
| `gnu_command_line` | ld's options as g++ passes them, the `-l` search order with `-Bdynamic` and `-Bstatic`, `-l:file`, `--whole-archive`, a DLL's options, response files with quotes, the errors (unknown option, missing library, a DLL found by `-l`, another emulation, `-T`) | - | parsed as expected |
| `gnu_driver` | `x86_64-w64-mingw32-g++ -B<folder>/` with okay-link as collect2: `eh.cpp` with `-static` (Wine and okay-winrun), and with libstdc++ and libgcc as DLLs (their typeinfo is auto-imported; Wine); `-Wl,-Map=` in GNU's layout | exit 22 | exit 22, same output |
| `auto_import` | `autoimport_main.c` uses the test DLL's variable without `dllimport` (read, written, its address in initialised data): DLL and EXE linked through g++ by okay-link (`-shared`, a `.def` file, `--out-implib`), and okay-link's EXE with GNU ld's DLL and import library; `--disable-auto-import` makes it an undefined symbol | exit 42 | exit 42, same output (Wine and okay-winrun, both DLLs) |
| `resources` | `rsrc_main.c` with two windres objects (`rsrc_version.rc`: version information, a manifest, the launcher's icon; `rsrc_extra.rc`: an RCDATA and a string table): the program reads its version, icon group, manifest, RCDATA and string; `okay-pedump --compare` finds every resource the same as in GNU ld's image; a duplicate leaf keeps the first and warns | exit 3 | exit 3, same output (Wine and okay-winrun; okay-winrun got `FindResource`, `LoadResource`, `LoadString` and friends in this round) |

### Engine programs (round 2)

The MinGW cross build of the engine (`cmake/mingw-w64-x86_64.toolchain.cmake`, Release, tests and player on,
`OKAY_USE_SODIUM=OFF`) was built once with GNU ld; then each program's own link command (from `ninja -t commands`) was
run again with `-B<folder>/` added, so okay-link linked the very same objects and libraries with the same options
(`-static-libgcc -static-libstdc++`, libwinpthread `--whole-archive`, `-lws2_32 -lwinhttp -ld3d11 ...`,
`--out-implib`, `--major-image-version`). Both programs were run under Wine and okay-winrun from sibling folders.

| Program | What it uses | GNU ld | okay-link (Wine and okay-winrun) |
|---|---|---|---|
| `OkaySpacePlayer.exe` (the whole engine, OkayUI, okayscript, its own resource file with version information and manifest; a GUI program, `-mwindows`) | `--help`; `OKAY_PRINT_STACK_AND_EXIT=1`; `game.okayscene --server --cheat-sim` (a local server and a rogue client over loopback sockets, threads, the anti-cheat; prints "8 of 8 cheats caught") | exit 0 | exit 0, same output in all three under both runners (apart from the program's folder name, port numbers, temporary folder names and clock times); `okay-pedump --compare`: facts agree (imports, exports, TLS, exception table, resources) |
| `test_modules.exe` (links the whole engine) | the engine's module tests | exit 0 | exit 0, same output |
| `test_physcore_collide.exe`, `test_self_update.exe` | collision tests; the self-updater's tests (crypto, files) | exit 0 | exit 0, same output |
| `test_physcore_world.exe`, `test_physcore_tree.exe` | physics world and broad-phase tests with timing lines | exit 0 | exit 0; same output apart from the measured milliseconds |
| `test_launcher_versions.exe`, `test_winhttp_loopback.exe` | launcher and WinHTTP tests | exit 5 (Wine) / 3 (okay-winrun), exit 1 / 3 | the same exit codes and the same failures as GNU ld's program (these two tests fail under Wine and okay-winrun whichever linker made them: a filesystem error and timeouts); output the same apart from addresses and milliseconds |

The engine showed three object forms the test programs had not, now handled (and covered by `engine_object_forms`):
GNU's `.bss` written with its size in SizeOfRawData and no bytes (a 16 MB `.bss` in `OkayUI.cpp.obj` was refused as
"truncated"); GNU's weak-symbol defaults `.weak.<name>.<suffix>` with the same name in many objects (were duplicate
symbols); and GCC's jump tables of inline functions placed in the object's shared `.rdata`, which point at a COMDAT copy
that was dropped (were undefined symbols; now the kept copy is used).

Speed: the player (the whole engine library, OkayUI and libstdc++) links in 2.8 s with GNU ld and in 4.4 s with okay-link built with
`-O2`; `tools/okayms/build.sh` builds okay-link without optimisation, and that build takes about 45 s. The image is
smaller (38.7 MB against 61.6 MB) because OkayLink writes no COFF symbol table and drops DWARF debug sections.
`scripts/module_sizes.py` reads OkayLink's `-Map` file and makes its table.

Not linked yet: `OkaySpace.exe` (launcher), `OkayEngine.exe` (editor), the Script Editor, Visual Script and Browser
programs, the installer, and the rest of the test programs (each only needs time to build here).

The CMake option was also tried end to end: a separate tree configured with `-DOKAY_USE_OKAYLINK=ON` put
`-B<build>/okaylink-driver/` on every link line (1101 times in `build.ninja`), built `test_physcore_collide.exe` with
okay-link (its header says linker version 0.1; GNU ld writes 2.41) and that program passed under Wine (80 checks, 0
failures). Configuring with `-DOKAY_REQUIRE_SODIUM=ON` (what a release build passes) and `OKAY_USE_OKAYLINK=ON` stops
with an error.

## The CMake option (round 2)

`-DOKAY_USE_OKAYLINK=ON` (OFF by default) in the MinGW cross build makes every program link with okay-link instead of
GNU ld. It needs okay-link built first (`sh tools/okayms/build.sh`; `-DOKAY_OKAYLINK_PATH=` points at another one). It
makes `<build>/okaylink-driver/collect2`, a link to okay-link, and adds `-B<build>/okaylink-driver/` to every link.
Guards, so a release never uses it: configuring stops if `OKAY_REQUIRE_SODIUM=ON` (every release build passes it) or if
the build is not MinGW; `scripts/check_release_own_stack.sh` (run by `scripts/build-windows-dist.sh` and `release.yml`)
refuses `OKAY_USE_OKAYLINK` in the environment, on a `-D` argument and in a configured cache (its self-test covers the
three). Nothing in production changes: GNU ld stays the linker of every release and CI build.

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
| 7 | A GNU-ld-style front end (`-o`, `-L`, `-l`, `--start-group`, ...) so g++ (through `-B`) or a CMake option can call OkayLink for MinGW builds; GNU auto-import (pseudo relocations) | Done (round 2) |
| 8 | Link the engine's real programs (start with the player, then the editor and launcher) from the release build's objects, compare with GNU ld | Started (round 2): `OkaySpacePlayer.exe` and seven test programs link and run the same as with GNU ld; the launcher, editor and other programs next |
| 9 | Resources (`.rsrc`: icon, version, manifest) done (round 2); PDB or at least a symbol map for crash reports, `/OPT:ICF` | Resources done; the rest planned |
| 10 | Opt-in CMake option (off) done (round 2: `OKAY_USE_OKAYLINK`, releases refuse it); owner's approval, flip, fallback kept a release | Option done; the rest waits for the "Switch only when" list |
| 11 | ARM64 machine table; then ELF output for Linux | Planned |

## Gap list towards "links the whole engine", in order

Done in round 2: the GNU-ld command line, the opt-in CMake option, GNU auto-import, resources (the old items 2, 3 and 4).

1. Run the link.exe job and fix what it shows (MSVC runtime libraries, `__guard_*` and load configuration, real cl.exe
   COMDAT and `.xdata` forms).
2. Link the remaining release programs (`OkaySpace.exe`, `OkayEngine.exe`, Script Editor, Visual Script, Browser,
   the installer) and more test programs; compare each with GNU ld. Build okay-link optimised for that (`-O2`: 4.4 s
   for the player).
3. Run the engine's Windows test suite (ctest on the Windows CI runner) with an `OKAY_USE_OKAYLINK=ON` build: a CI job
   (not required) like the link.exe one; and the owner trying such a build on real Windows.
4. `/DELAYLOAD`, `--export-all-symbols`.
5. Debug information good enough for crash reports (a PDB, or our own map), `/OPT:ICF`; speed on the largest programs.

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

Through g++, as the engine's build would call it (round 2):

```sh
mkdir -p /tmp/okl && ln -sf ~/OkaySpaceGameEngine/tools/okayms/build/okay-link /tmp/okl/collect2
x86_64-w64-mingw32-gcc -B/tmp/okl/ -o hi.exe hi.c -Wl,--verbose   # --verbose lists what okay-link pulled and ignored
wine hi.exe; echo $?                                                 # hello from OkayLink, then 3
```

The whole MinGW cross build with OkayLink (a developer build; never for a release):

```sh
sh tools/okayms/build.sh
cmake -S . -B build-okl -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-w64-x86_64.toolchain.cmake -DCMAKE_BUILD_TYPE=Release \
      -DOKAY_USE_OKAYLINK=ON -DOKAY_USE_SODIUM=OFF     # prints a warning: OKAY_USE_OKAYLINK=ON ... do not ship it
ninja -C build-okl -j2 test_physcore_collide            # or any program; run it with wine
```

On Windows with Visual Studio: `pwsh -File tools/okayms/linkcompat/run_linkexe_compat.ps1` runs the link.exe comparison.
