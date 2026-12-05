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
| `tools/okayms/include/okayms/link_delay.hpp`, `src/link_delay.cpp` | Round 3: the delay-load import table (`/DELAYLOAD`), its thunks and their unwind information. |
| `tools/okayms/cmd/okay-link.cpp` | The command line: link.exe's options, or GNU ld's when started as `ld`, `collect2`, `*-ld` or with `-flavor gnu`. |
| `tools/okayms/cmd/okay-pedump.cpp` | Prints and compares the facts of a finished EXE or DLL. |
| `tools/okayms/linkcompat/` | The test programs both comparisons use, and the link.exe comparison script. |
| `tools/okayms/tests/test_okaylink.cpp` | Round 1's, 2's and 3's tests (the older linker tests are `test_link`, `test_comdat`, `test_import`, `test_dll`, `test_basereloc`, `test_mingw`, ...). |

## Written from

All code is our own (CLAUDE.md rule 19a). Nothing was copied, ported or closely followed from LLVM's lld, GNU ld,
Wine, or any other linker. The sources are documents:

| Part | Written from |
|---|---|
| COFF objects: header, section table, symbol table, string table, relocations, the relocation-count overflow form | Microsoft, "PE Format" (learn.microsoft.com), sections "COFF File Header", "Section Table", "COFF Relocations", "COFF Symbol Table" |
| x64 relocation types (ADDR64, ADDR32, ADDR32NB, REL32 to REL32_5, SECTION, SECREL) | "PE Format", "Type Indicators", x64 processors |
| Grouped sections (`.text$mn`, `.CRT$XCU`: the part after `$` orders the pieces; a name with no `$` comes before one ending in `$`, so the MSVC runtime's `_tls_start` in `.tls` is before the `.tls$` variables) | "PE Format", "Grouped Sections (Object Only)" |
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
| Delay-loaded imports (round 3) | "PE Format", "Delay-Load Import Tables (Image Only)" (the 32-byte directory entry, name table, address table, module handle); Microsoft's "Linker support for delay-loaded DLLs" and "Understanding the delay load helper function" (`__delayLoadHelper2(descriptor, address table entry)`, the attribute `dlattrRva` = 1); "x64 exception handling" for the thunk's unwind codes; the Intel and AMD manuals for the thunk's instructions |
| `--allow-multiple-definition` (round 3) | The GNU ld manual: "the first definition will be used", and its description of how archives are searched where they stand on the command line |
| Debug information (round 3): DWARF sections kept, COFF symbol table, long section names | "PE Format", "Section Table" (a name longer than 8 bytes is `/` and an offset into the string table), "COFF Symbol Table" and "COFF String Table"; the GNU ld manual (`-s` strips all symbols, `-S` the debug sections) |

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
| Windows SDK libraries, DLL imports and exports | Short-form import libraries (the SDK's and okay-lib's) and long-form (MinGW's), also both in one program; exports from `/EXPORT`, `.def`, and `.drectve`, with `name=internal`, `@ordinal`, `NONAME`, `DATA`, `PRIVATE` and forwarders; the name table sorted; `/IMPLIB` writes the DLL's import library. Round 3: delay-loaded imports (`/DELAYLOAD:dll`, also in `.drectve`). | `/DELAY:UNLOAD` and `/DELAY:NOBIND` are accepted and ignored (no unload or bound tables). (Round 2: import by ordinal from a short import member, a `NONAME` export, works: the lookup entry is the ordinal with the high bit set.) |
| Detailed error reporting and diagnostics | Undefined symbols: all of them listed, each with the object and section that use it. Duplicates: both objects. Relocation overflow: the symbol, the relocation type's PE Format name, the offset, object and section. `/VERBOSE`: every archive member pulled, the symbol it was pulled for and who wanted it, the default libraries opened, the `.drectve` options ignored, unused code that names undefined symbols, unreadable archive members. `/MAP`: sections, every input piece with its object and size, every public symbol with its address and defining object, the imports. | No "did you mean" for mangled C++ names, no undecorated names in messages yet. The map is our own plain format, not link.exe's. |
| Designed for future Linux and ARM64 | Relocations and the import stub are behind the `Machine` table (`link_target.hpp`); the x64 one is `link_amd64.cpp`. Reading objects, resolving symbols and placing sections do not depend on the machine. | The PE writing is still inside `link_executable` (see "Future targets"). No ELF output, no ARM64 table yet. |

## Command line

`okay-link [options] files... [@response-file]`. Files are objects (`.obj`, `.o`) and libraries (`.lib`, `.a`).
A library named without a folder is looked for in each `/LIBPATH:` folder, then in the folders of the `LIB`
environment variable, as link.exe does.

Options that do something: `/OUT:` `/ENTRY:` `/NOENTRY` `/SUBSYSTEM:CONSOLE|WINDOWS` `/DLL` `/LIBPATH:` `/DEFAULTLIB:`
`/NODEFAULTLIB[:name]` `/INCLUDE:` `/ALTERNATENAME:from=to` `/EXPORT:` `/DEF:` `/IMPLIB:` `/MAP[:file]` `/VERBOSE`
`/DEBUG` `/BASE:` `/STACK:` `/HEAP:` `/MACHINE:X64`, and (round 3) `/DELAYLOAD:dll`.

Accepted with no effect yet (so existing command lines work): `/NOLOGO` `/INCREMENTAL[:NO]` `/OPT:*` `/DYNAMICBASE`
`/NXCOMPAT` `/LARGEADDRESSAWARE` `/HIGHENTROPYVA` `/RELEASE` `/MANIFEST*` `/PDB:` `/ERRORREPORT:*` `/TIME` `/GUARD:*`
`/VERSION:` `/IGNORE:` `/NATVIS:` `/LTCG*` `/MERGE:` `/FILEALIGN:` `/CETCOMPAT*` `/DELAY:` and a few more (the list is in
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
`@file` (GNU's quoting: quotes group, a backslash takes the next character), and (round 3) `-s` / `--strip-all` (no
symbol table, no DWARF) and `-S` / `--strip-debug` (no DWARF).

Accepted with no effect (they change nothing in what OkayLink writes): `--start-group` / `--end-group` (OkayLink always
searches every library again, like link.exe), `-plugin`, `-plugin-opt`, `--sysroot`, `-O<n>`, `--gc-sections`,
`--no-gc-sections`, `--enable-auto-image-base`, `--disable-auto-image-base`, `--as-needed`,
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

## Round 3: delay loading, the multiple-definition rule, debug information, speed

**Delay-loaded imports (`/DELAYLOAD:dll`).** Imports of that DLL (from short import members, the SDK's and okay-lib's
form) leave the import table and go into the delay-load table ("PE Format", "Delay-Load Import Tables"), which the
linker builds as one object of its own (`link_delay.cpp`):

* `.rdata`: one 32-byte entry per DLL (Attributes 1, the RVAs of the DLL name, its module handle slot, its address table
  and its name table) and a null entry; data directory 13 points at them. The name tables (hint/name RVAs, or the
  ordinal with the high bit set), the hint/name entries and the DLL names.
* `.data`: the delay address tables, whose entries first hold the address of a load thunk (with a base relocation), and
  one module handle slot per DLL.
* `.text`: per function a stub `X: jmp [__imp_X]` (for calls without `dllimport`) and a load thunk
  `lea rax, [__imp_X]; jmp __tailMerge_<dll>`; per DLL the shared thunk, which saves the four argument registers and
  the four argument XMM registers, calls `__delayLoadHelper2(descriptor, rax)` and jumps to the address it returns (the
  helper has written it into the address table, so later calls go straight to the DLL).
* `.pdata` / `.xdata`: unwind information for the shared thunk (it pushes registers; an exception the helper raises,
  for a missing DLL, must unwind through it).

`__delayLoadHelper2` comes from the runtime: the MSVC runtime's `delayimp.lib`, or MinGW's `libmingwex.a`. A variable of a
delay-loaded DLL is refused (`cannot delay-load x.dll: v is a variable`), and a `/DELAYLOAD` DLL nothing imports is a
warning, both as link.exe does. GNU ld has no such option (MinGW programs delay-load through `dlltool --output-delaylib`,
ordinary objects that OkayLink already links). The engine does not use delay loading today, and its build does not use
`--export-all-symbols` (checked: no CMake file passes it), so that option is still refused with a message.

**`--allow-multiple-definition`, GNU ld's rule.** Round 2 let the first definition win, but "first" was OkayLink's own
order: all objects of the command line, then the archive members. GNU ld loads files in command-line order and an
archive member at its archive's place, so for `main.o libpick.a other.o` the member's `pick` comes before `other.o`'s.
OkayLink now orders the program the same way when it runs with GNU's command line (`LinkOptions::object_order`), and a
use of the symbol by name, also from an object with its own copy, goes to the first definition. (GCC writes a file's use
of its own function or variable through the section, not the name, so `other.o`'s own uses keep its own copy, under GNU
ld too.) `test_okaylink multiple_definition` checks both against GNU ld.

**Debug information.** GNU ld keeps the DWARF sections (`.debug_info`, `.debug_line`, ...) and writes a COFF symbol table
into the image unless `-s` or `-S` is given; OkayLink dropped both, so the shipped editor (built with `-g` so that
`okay_crash.txt` names functions and lines through dbghelp) would have lost its names. With GNU's command line OkayLink
now keeps each DWARF section as an image section of its own full name after the others (no base relocations for the
addresses in it), writes the long names as `/<offset>` into the string table, and writes one symbol record per defined
external symbol and per static function. Wine's dbghelp only reads the long section names when there are symbols, so
both are needed. `-s` drops both, `-S` only the DWARF. `test_okaylink debug_info` asks dbghelp under Wine for a
function's name and line in GNU ld's and OkayLink's program and gets the same answer (with `-gdwarf-4`: Wine 9's dbghelp
does not read GCC 13's default DWARF 5, whichever linker made the program).

**An unresolved weak function.** libstdc++'s `tzdb.o` calls `zoneinfo_dir_override()` only after testing its address;
the weak symbol has no definition, so its value is the absolute 0, which a REL32 call cannot reach. GNU ld writes the
low 32 bits; OkayLink stopped with "REL32 relocation does not fit" (seen linking all of libstdc++ with
`--whole-archive`). It now writes the same low bits, only for a weak symbol that resolved to an absolute value.

**Speed.** `tools/okayms/build.sh` builds the tools with `-O2` (`OPT=` changes it, `OPT=-O0` is the old build; `SAN=1`
stays unoptimised). Profiling okay-link (gprof) on engine links showed three costs, now fixed: reading files a byte at a
time (`read_file` now reads a file in one read); copying every object several times (the linker now owns and moves its
objects, and the driver hands its archives over so pulled members are moved, not copied); and COMDAT selection, which
walked every symbol of an object for every COMDAT section (quadratic in the engine's objects, which have thousands of
both; now one pass per object). A fourth showed in small links (the Browser took 1.6 s against GNU ld's 0.7 s): every
member of every archive was read, also the ones never pulled; now `read_archive_lazy` reads the archive's symbol index
and reads a member's object only when the link pulls it (0.7 to 0.9 s). The player's link, okay-link called directly with the command line g++ gives it, on this
machine while other builds ran (three runs each):

| Linker | Wall time | User time |
|---|---|---|
| GNU ld 2.41 | 1.85 to 2.35 s | 1.03 to 1.16 s |
| okay-link round 2 (`-O2`) | 4.50 to 4.88 s | 2.79 to 3.05 s |
| okay-link round 3 (`-O2`) | 1.96 to 2.14 s | 1.16 to 1.31 s |

A last run with the final okay-link of this round (after lazy archives), three runs each: GNU ld 2.18 to 2.69 s wall
(1.07 to 1.17 s user), okay-link 2.46 to 2.53 s (1.19 to 1.22 s user). So the two are about even; the measurements move
with the other work on the machine. (Round 2 measured 4.4 s against GNU ld's 2.8 s on a quieter machine. The whole g++ command, which also runs
`scripts/module_sizes.py`, took about 4 to 5.4 s with GNU ld and 5.3 s with okay-link round 3, against 7.6 to 8.0 s with
round 2.) The player is now 47.6 MB (GNU ld's 61.6 MB; round 2's 38.7 MB without a symbol table).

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

Round 3 adds (`test_okaylink` now `tests 22, checks passed 290, failed 0`):

| Test | What it covers | GNU ld | okay-link |
|---|---|---|---|
| `weak_undefined_call` | a REL32 call to a weak function nothing defines (libstdc++'s `tzdb.o`): the low 32 bits are written | - | links, the same bytes |
| `mingw_static_library` (extended) | `read_archive_lazy` on GNU ar's archive: the index names the member, members stay unread until pulled | - | as expected |
| `multiple_definition` | `--allow-multiple-definition`: a use by name in an object with its own copy goes to the first definition; `main.o libpick.a other.o` through g++ keeps the archive member's definitions | exit 127 | exit 127, same output (Wine and okay-winrun) |
| `delay_load` | `/DELAYLOAD:okdll.dll` with an okay-lib import library against a GNU ld program using dlltool's delay-import library: the DLL is not loaded before the first call and is after; a data import is refused; an unused `/DELAYLOAD` warns | exit 48 | exit 48, same output (Wine and okay-winrun) |
| `debug_info` | dbghelp's names and lines for two functions (`-gdwarf-4`), the same with `-s` (no names), and C++ with `-g` (`.debug_frame$...` pieces joined) | exit 7, exit 22 | the same output under Wine (and okay-winrun for the C++ program) |

`test_okaylink` also passed built with the `SAN=1` flags (AddressSanitizer and UBSan; 22 tests, 279 checks at that
point, before the editor fixes), and okay-link built that way linked the player with no report.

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

### Engine programs (round 3)

A MinGW cross build configured with `-DOKAY_USE_OKAYLINK=ON` (Release, tests, launcher, player and editor on,
`OKAY_USE_SODIUM=OFF`, `CMAKE_CROSSCOMPILING_EMULATOR` set to a Wine wrapper so ctest runs the `.exe` tests). The link
named `collect2` in `<build>/okaylink-driver/` was pointed at MinGW's real `collect2` for the build, so ninja linked with
GNU ld; then each program's own link command (`ninja -t commands`) was run twice more with `-B` pointing at a folder whose
`collect2` is GNU's or okay-link, writing the two programs side by side. Each pair was run from sibling folders under Wine
and okay-winrun, on a virtual X display (Xvfb) for the windowed programs (a screenshot after 20 s, compared pixel by
pixel), and compared with `okay-pedump --compare`.

| Program | What was run | GNU ld | okay-link | `okay-pedump --compare` |
|---|---|---|---|---|
| `OkaySpacePlayer.exe` | `--help`; `OKAY_PRINT_STACK_AND_EXIT=1`; `game.okayscene --server --cheat-sim` (Wine and okay-winrun); `examples/physics_toys/physics_toys.okayscene` on the virtual display | exit 0, 0, 0 ("8 of 8 cheats caught"); the scene runs | the same exits and output (the cheat run apart from ports, temporary names, times and random ids); the scene renders the same picture: 0.76 % of the pixels differ, the falling bodies | facts agree |
| `OkaySpace.exe` (launcher) | `OKAY_PRINT_STACK_AND_EXIT=1`; `--version` (no display: exit 1 under Wine, 127 under okay-winrun, which has no `RegisterWindowMessageA` yet); on the virtual display | the sign-in screen | the same exits and output; the same sign-in screen (5 of 1 024 000 pixels differ) | facts agree |
| `OkaySpaceScriptEditor.exe` | `--help`; `OKAY_PRINT_STACK_AND_EXIT=1`; on the virtual display | its start page | the same output; the same picture, 0 pixels differ | facts agree |
| `OkaySpaceVisualScript.exe` | `--help`; `OKAY_PRINT_STACK_AND_EXIT=1`; on the virtual display | its start page | the same output; 0 pixels differ | facts agree |
| `OkaySpaceBrowser.exe` | `--help`; `OKAY_PRINT_STACK_AND_EXIT=1`; on the virtual display | its start page | the same output; 0 pixels differ | facts agree |
| `OkayEngine.exe` (editor; built with `-g`, so its DWARF and symbol table are kept) | `--version`; `OKAY_PRINT_STACK_AND_EXIT=1`; `--selftest` (Wine; okay-winrun stops both programs with exit 139); `OKAY_TEST_CRASH=1` (the crash handler writes `okay_crash.txt`); `--dev` on the virtual display | exit 0, 0, 0 ("editor selftest: OK"), the crash report, the editor window with its sign-in box | the same exits and output; the same crash report backtrace (the same module offsets; Wine's dbghelp names no frame for either, it does not read GCC 13's DWARF 5); the same window (0.08 % of the pixels differ: the clock and frame counter) | facts agree |
| The installer | Not a linker's job: `OkaySpaceSetup.exe` is made by NSIS (`makensis`, `scripts/okayspace-installer.nsi` in `release.yml`), which writes its own prebuilt stub; neither GNU ld nor OkayLink links it | - | - | - |

Link times of these programs (the whole g++ link command, one run each, while other builds ran): the player 4.3 to
5.4 s with GNU ld, 4.9 s with okay-link (it includes `scripts/module_sizes.py`); the launcher 2.8 to 4.5 s and 2.4 to
3.4 s; the Script Editor 3.1 s and 2.6 s; Visual Script 3.0 s and 2.8 s; the Browser 0.7 to 0.8 s and 0.7 to 0.9 s; the
editor (731 MB with its DWARF) 13.9 s and 9.4 to 10.9 s.

The editor showed two more differences, both fixed: `read_coff` refused a section over 32 MB (its `main.cpp` object has a
larger `.debug_info`; a section is now bounded by the file only), and GCC's DWARF of inline functions,
`.debug_frame$<function>`, became one image section each, thousands of them, so Wine refused to start the program (they
now join `.debug_frame`). Its `main.cpp` was compiled with `-O1` instead of the release's `-O3`: at `-O3 -g` the
compiler needs more than 5 GB, more than the memory limit shared by the sessions on this machine left; both linkers
linked the same objects.

### The engine's Windows tests (round 3)

The same build's ctest set (1135 tests; each `.exe` test runs under Wine through `CMAKE_CROSSCOMPILING_EMULATOR`). There
was neither the disk nor the time here to build all 1006 test programs (each links the whole engine), so every tenth
test was taken plus the ones the Windows CI jobs run (`math`, `scene`, `serialize`, `physics3d`, `vs_acceptance`,
`self_update`, `launcher_versions`, ...): 131 tests. In batches of six: build with GNU ld, run ctest; link each program
again in place with okay-link (its own link command, `-B` pointing at okay-link), run ctest again; delete the programs.

| | With GNU ld | With okay-link |
|---|---|---|
| Passed | 122 | 122 (the same tests) |
| Failed | 3: `vs_registry_effect`, `launcher_versions`, `md5_reader` | the same 3 |
| Not built (the MinGW build fails before linking, with either linker) | 5 | 5 |
| Not a program (a CMake script test, `okayscript_cli_imports`) | 1 | 1 |

No test passed with one linker and failed with the other. The five that do not build are engine problems on Windows,
not linker ones, and are worth fixing: `test_physics2d_casts.cpp`, `test_queries.cpp` (`physics_queries`) and
`test_perception.cpp` name variables `near` and `far`, which `<windows.h>` defines as macros; `test_amf_reader.cpp` uses
`setenv` and `unsetenv`, which MinGW does not have; `test_okay_backend_golden_storage` calls WinHTTP but its link line
has no `-lwinhttp` (GNU ld and okay-link both refuse it, naming the same undefined `__imp_WinHttp*` functions). The
three failures fail the same way with both linkers (`launcher_versions` also failed under Wine in round 2). Not run:
the other 1004 tests.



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
from it.

First run (job 145554747491, 2026-12-05): 0 of 7 agreed. Causes found and fixed (round 4, not yet re-run on Windows):

| What the job showed | Cause | Fix |
|---|---|---|
| plain_c, thread_local, static_ctors, sdk_imports, static_library and the DLL test's EXE: "%1 is not a valid Win32 application" | A section with no bytes and no size (every contribution empty, as MSVC objects and the MSVC runtime have) got a header with VirtualSize 0 and a page of addresses, so the next section was not adjacent ("PE Format", "Section Table": VAs "in ascending order and adjacent"). Wine does not check this; Windows does (OkayCodegen met the same rule, `test_win64_pe`). Also, sections marked `IMAGE_SCN_LNK_INFO` ("valid for object files only", such as `.voltbl`) were copied into the image. | `link.cpp`: an empty section gets no header and no addresses (its symbols get the address where it would start); `LNK_INFO` sections are not copied. |
| cxx_exceptions: "ADDR32NB relocation does not fit: symbol _lpdays" (libucrt `tzset.obj`) | The 32 bits in an ADDR32 or ADDR32NB field were read as unsigned; MSVC writes `table[i - 1]` as `imagerel table - 4`, the field 0xFFFFFFFC. | `link_amd64.cpp`: the field is a signed addend; the result must be 0 to 0xFFFFFFFF. |
| dll: "DIFFERS subsystem: 2 vs 3" | link.exe marks a DLL linked with no `/SUBSYSTEM` WINDOWS (2); okay-link wrote CONSOLE (3). | `okay-link.cpp`: `/DLL` with no `/SUBSYSTEM` gives 2 (GNU ld's command line keeps GNU's default). |

The script now prints `okay-pedump --compare` and `okay-pedump --check` (the header and section layout rules Windows'
loader enforces, run on both images) before it runs the programs, so a program that does not start still shows its
image's facts. `test_okaylink` runs `--check` on every image it links (`windows_loader_rules` covers each cause).
Still a note, not a failure: link.exe's images have a load configuration (`_load_config_used` from the MSVC runtime),
OkayLink's do not (link.exe pulls that symbol in by itself).

`okay-pedump image` prints the facts of any EXE or DLL, which is useful on its own; `okay-pedump --check image` checks its
layout against the loader's rules (exit 1 and one `BAD` line per problem).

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
| 5 | link.exe comparison job in CI | Ran once (0 of 7) |
| 6 | Fix what the link.exe job finds (real cl.exe objects, the MSVC runtime) | Round 4: the three causes of the first run fixed; waits for the next Windows run |
| 7 | A GNU-ld-style front end (`-o`, `-L`, `-l`, `--start-group`, ...) so g++ (through `-B`) or a CMake option can call OkayLink for MinGW builds; GNU auto-import (pseudo relocations) | Done (round 2) |
| 8 | Link the engine's real programs (start with the player, then the editor and launcher) from the release build's objects, compare with GNU ld | Round 2: `OkaySpacePlayer.exe` and seven test programs. Round 3: the launcher, editor, Script Editor, Visual Script and Browser too, and 125 of the engine's tests pass and fail the same as with GNU ld |
| 9 | Resources (`.rsrc`: icon, version, manifest) done (round 2); PDB or at least a symbol map for crash reports, `/OPT:ICF` | Resources done; round 3: DWARF and the COFF symbol table kept like GNU ld (crash reports name functions); PDB and `/OPT:ICF` planned |
| 10 | Opt-in CMake option (off) done (round 2: `OKAY_USE_OKAYLINK`, releases refuse it); owner's approval, flip, fallback kept a release | Option done; the rest waits for the "Switch only when" list |
| 11 | ARM64 machine table; then ELF output for Linux | Planned |

## Gap list towards "links the whole engine", in order

Done in round 2: the GNU-ld command line, the opt-in CMake option, GNU auto-import, resources. Done in round 3: the
`-O2` build and the speed of large links, the launcher, editor, Script Editor, Visual Script and Browser, 125 engine tests, `/DELAYLOAD`, GNU ld's
`--allow-multiple-definition` rule, DWARF and the COFF symbol table, unresolved weak calls (`--export-all-symbols` is
not used by the build, so it stays refused).

1. Run the link.exe job and fix what it shows (MSVC runtime libraries, `__guard_*` and load configuration, real cl.exe
   COMDAT and `.xdata` forms).
2. Build the editor with `-O3` as the release does and compare it again (here its `main.cpp` was `-O1`: memory).
3. Run the whole engine test suite (1135 ctest tests; round 3 ran 125 of them here) with an
   `OKAY_USE_OKAYLINK=ON` build: a CI job (not required) like the link.exe one, on the Windows runner; and the owner
   trying such a build on real Windows.
4. A PDB (or our own symbol map) for MSVC-style crash reports, `/OPT:ICF`.
5. `--export-all-symbols` if a DLL of the engine ever needs it.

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

Round 3: `/DELAYLOAD`, a DLL loaded on the first call (MinGW's libmingwex has `__delayLoadHelper2`):

```sh
printf '__declspec(dllexport) int twice(int x) { return 2 * x; }\n' > lib.c
cat > main.c <<'END'
#include <stdio.h>
#include <windows.h>
__declspec(dllimport) int twice(int x);
int main(void) {
    printf("before: %p\n", (void*)GetModuleHandleA("lib.dll"));   /* null: not loaded yet */
    printf("twice: %d\n", twice(21));
    printf("after: %p\n", (void*)GetModuleHandleA("lib.dll"));    /* an address: loaded by the first call */
    return 0;
}
END
x86_64-w64-mingw32-gcc -shared -o lib.dll lib.c
printf 'LIBRARY lib.dll\nEXPORTS\n twice\n' > lib.def
~/OkaySpaceGameEngine/tools/okayms/build/okay-lib /DEF:lib.def /OUT:lib.lib
x86_64-w64-mingw32-gcc -c main.c
f() { x86_64-w64-mingw32-gcc -print-file-name=$1; }
~/OkaySpaceGameEngine/tools/okayms/build/okay-link /DELAYLOAD:lib.dll /OUT:main.exe $(f crt2.o) $(f crtbegin.o) main.o lib.lib \
  $(f libmingw32.a) $(f libgcc.a) $(f libmoldname.a) $(f libmingwex.a) $(f libmsvcrt.a) $(f libkernel32.a) $(f crtend.o)
wine main.exe                                                   # before: 0000000000000000, twice: 42, after: an address
~/OkaySpaceGameEngine/tools/okayms/build/okay-pedump main.exe | grep delay   # delay-import lib.dll!twice
```

The whole MinGW cross build with OkayLink (a developer build; never for a release):

```sh
sh tools/okayms/build.sh
cmake -S . -B build-okl -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-w64-x86_64.toolchain.cmake -DCMAKE_BUILD_TYPE=Release \
      -DOKAY_USE_OKAYLINK=ON -DOKAY_USE_SODIUM=OFF     # prints a warning: OKAY_USE_OKAYLINK=ON ... do not ship it
ninja -C build-okl -j2 test_physcore_collide            # or any program; run it with wine
```

On Windows with Visual Studio: `pwsh -File tools/okayms/linkcompat/run_linkexe_compat.ps1` runs the link.exe comparison.
