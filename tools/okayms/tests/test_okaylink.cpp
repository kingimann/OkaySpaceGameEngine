// OkayLink rounds 1 and 2 (docs/platform/okaylink.md): okay-link links real MinGW objects and libraries, and the results are
// compared with the same program linked by MinGW's own linker (GNU ld): same output and exit code, under Wine and
// under our okay-winrun. Then the link.exe-style inputs we can make here (COMDAT selections, .drectve, .def exports,
// /DLL, okay-lib import libraries for Windows SDK DLLs) and the diagnostics (undefined, duplicate, overflow,
// /VERBOSE, /MAP). MinGW's gcc, g++, ar and ld only make the test inputs and the reference programs; nothing of them
// is in OkayLink. The test programs are in tools/okayms/linkcompat/ (the link.exe comparison job uses the same ones).
// Round 2: GNU ld's command line (g++ runs okay-link as its collect2 through -B), GNU auto-import (the runtime
// pseudo-relocation list), and resources (.rsrc from windres objects, two trees merged).
// Round 3: --allow-multiple-definition with GNU ld's rule (the first definition in command-line order, an archive member
// at its archive's place; every use by name goes to it), and delay-loaded imports (/DELAYLOAD, compared with a GNU ld
// program that uses dlltool's delay-import library), and debug information (DWARF sections and the COFF symbol table
// kept as GNU ld keeps them, so dbghelp names functions and lines).

#include "check.hpp"
#include "okayms/archive.hpp"
#include "okayms/coff.hpp"
#include "okayms/file_io.hpp"
#include "okayms/implib.hpp"
#include "okayms/link.hpp"
#include "okayms/link_gnu.hpp"
#include "okayms/link_rsrc.hpp"

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

namespace {

using okayms::ObjectFile;
using okayms::Relocation;
using okayms::Section;
using okayms::Symbol;
using okayms_test::Tally;

std::string g_root;
std::string g_dir;

int sh(const std::string& cmd) {
    const int rc = std::system(cmd.c_str());
    if (rc == -1 || !WIFEXITED(rc)) return -1;
    return WEXITSTATUS(rc);
}

std::string slurp(const std::string& path) {
    std::string error;
    const std::vector<uint8_t> bytes = okayms::read_file(path, &error);
    return std::string(bytes.begin(), bytes.end());
}

std::string capture(const std::string& cmd) {
    std::string text;
    FILE* pipe = popen(cmd.c_str(), "r");
    if (pipe == nullptr) return text;
    char buffer[512];
    while (std::fgets(buffer, sizeof buffer, pipe) != nullptr) text += buffer;
    pclose(pipe);
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) text.pop_back();
    return text;
}

bool has(const std::string& text, const std::string& needle) { return text.find(needle) != std::string::npos; }

std::string link_tool() { return g_root + "/tools/okayms/build/okay-link"; }
std::string pedump_tool() { return g_root + "/tools/okayms/build/okay-pedump"; }
std::string src(const std::string& name) { return g_root + "/tools/okayms/linkcompat/" + name; }

// A file of MinGW's toolchain (crt2.o, libgcc.a, ...), found the way gcc finds it.
std::string mingw_file(const std::string& name) { return capture("x86_64-w64-mingw32-gcc -print-file-name=" + name); }

// The libraries `g++ -static` links a C++ program with, in its order (gcc -v shows them).
std::string mingw_libs() {
    std::string list;
    for (const char* name : {"libstdc++.a", "libmingw32.a", "libgcc.a", "libgcc_eh.a", "libmoldname.a", "libmingwex.a",
                             "libmsvcrt.a", "libkernel32.a", "libpthread.a", "libadvapi32.a", "libshell32.a", "libuser32.a"})
        list += " " + mingw_file(name);
    return list;
}

// The libraries `gcc` links a C program with (no libstdc++), in its order.
std::string mingw_c_libs() {
    std::string list;
    for (const char* name : {"libmingw32.a", "libgcc.a", "libgcc_eh.a", "libmoldname.a", "libmingwex.a", "libmsvcrt.a",
                             "libkernel32.a", "libadvapi32.a", "libshell32.a", "libuser32.a"})
        list += " " + mingw_file(name);
    return list;
}

struct RunResult {
    int code = -1;
    std::string output;
};

// Runs exe (in its folder) under Wine ("wine") or okay-winrun ("own"); stdout and stderr together.
RunResult run_on(const std::string& runner, const std::string& dir, const std::string& exe) {
    const std::string out = dir + "/" + exe + "." + runner + ".txt";
    const std::string command = runner == "wine"
                                    ? "env -u TMPDIR WINEDEBUG=-all WINEPREFIX=$HOME/.okayms-wine timeout 60 wine " + exe
                                    : "timeout 60 " + g_root + "/tools/okayms/build/okay-winrun " + exe;
    RunResult r;
    r.code = sh("cd " + dir + " && " + command + " >" + out + " 2>&1");
    r.output = slurp(out);
    return r;
}

// Both programs under both runners: same exit code and same output, and the reference gives `want`.
void compare_runs(Tally& tally, const std::string& name, const std::string& dir, const std::string& ref,
                  const std::string& ours, int want) {
    for (const char* runner : {"wine", "own"}) {
        const RunResult a = run_on(runner, dir, ref);
        const RunResult b = run_on(runner, dir, ours);
        CHECK(tally, a.code == want);
        CHECK(tally, b.code == a.code);
        CHECK(tally, b.output == a.output);
        std::printf("  %s under %s: GNU ld exit %d, okay-link exit %d, output %s\n", name.c_str(),
                    std::string(runner) == "wine" ? "Wine" : "okay-winrun", a.code, b.code,
                    b.output == a.output ? "same" : "DIFFERENT");
        if (b.output != a.output || b.code != a.code)
            std::fprintf(stderr, "  GNU ld:\n%s\n  okay-link:\n%s\n", a.output.c_str(), b.output.c_str());
    }
}

bool compile_mingw(Tally& tally, const std::string& source, const std::string& object, const std::string& flags = "") {
    const bool cxx = source.size() > 4 && source.compare(source.size() - 4, 4, ".cpp") == 0;
    const std::string cc = cxx ? "x86_64-w64-mingw32-g++" : "x86_64-w64-mingw32-gcc";
    const int rc = sh(cc + " -O1 " + flags + " -c " + src(source) + " -o " + object);
    CHECK(tally, rc == 0);
    return rc == 0;
}

// A program of MinGW objects: GNU ld's link (g++ -static) and okay-link's, run and compared.
void mingw_program(Tally& tally, const std::string& name, const std::vector<std::string>& sources, int want,
                   const std::string& cflags = std::string(), const std::string& extra_link = std::string()) {
    std::printf("mingw_%s\n", name.c_str());
    std::string objects;
    for (const std::string& s : sources) {
        const std::string object = g_dir + "/" + name + "_" + s.substr(0, s.find('.')) + ".o";
        if (!compile_mingw(tally, s, object, cflags)) return;
        objects += " " + object;
    }
    const int ref = sh("x86_64-w64-mingw32-g++ -static -o " + g_dir + "/" + name + "-ref.exe" + objects);
    CHECK(tally, ref == 0);
    const std::string log = g_dir + "/" + name + "-link.txt";
    const int ours = sh(link_tool() + " /OUT:" + g_dir + "/" + name + "-our.exe " + mingw_file("crt2.o") + " " +
                        mingw_file("crtbegin.o") + objects + " " + extra_link + mingw_libs() + " " + mingw_file("crtend.o") +
                        " >" + log + " 2>&1");
    CHECK(tally, ours == 0);
    if (ref != 0 || ours != 0) {
        std::fprintf(stderr, "  okay-link: %s\n", slurp(log).c_str());
        return;
    }
    compare_runs(tally, name, g_dir, name + "-ref.exe", name + "-our.exe", want);
    // The image facts must hold up too: the exception table sorted, TLS and imports present.
    const std::string facts = capture(pedump_tool() + " " + g_dir + "/" + name + "-our.exe");
    CHECK(tally, has(facts, "sorted") && !has(facts, "NOT-SORTED"));
    CHECK(tally, has(facts, "import msvcrt.dll!"));
    // Round 4: the layout rules the Windows loader enforces (Wine does not).
    CHECK(tally, has(capture(pedump_tool() + " --check " + g_dir + "/" + name + "-our.exe"), "layout ok"));
}

void test_mingw_static_library(Tally& tally) {
    std::printf("mingw_static_library\n");
    const std::string a = g_dir + "/lib_a.o", b = g_dir + "/lib_b.o", m = g_dir + "/lib_main.o";
    if (!compile_mingw(tally, "lib_a.c", a) || !compile_mingw(tally, "lib_b.c", b) || !compile_mingw(tally, "lib_main.c", m)) return;
    CHECK(tally, sh("rm -f " + g_dir + "/libsq.a && x86_64-w64-mingw32-ar rcs " + g_dir + "/libsq.a " + a + " " + b) == 0);
    CHECK(tally, sh("x86_64-w64-mingw32-gcc -static -o " + g_dir + "/lib-ref.exe " + m + " " + g_dir + "/libsq.a") == 0);
    const std::string log = g_dir + "/lib-link.txt";
    const int ours = sh(link_tool() + " /VERBOSE /OUT:" + g_dir + "/lib-our.exe " + mingw_file("crt2.o") + " " +
                        mingw_file("crtbegin.o") + " " + m + " " + g_dir + "/libsq.a" + mingw_libs() + " " +
                        mingw_file("crtend.o") + " >" + log + " 2>&1");
    CHECK(tally, ours == 0);
    const std::string trace = slurp(log);
    // /VERBOSE names the member, the symbol it was pulled for and who wanted it; lib_b.o is never pulled.
    CHECK(tally, has(trace, "libsq.a(lib_a.o) for lib_square, referenced by " + m));
    CHECK(tally, !has(trace, "lib_b.o"));
    // Round 3: okay-link reads archives lazily (read_archive_lazy): GNU ar's symbol index lists what each member defines,
    // and a member's object is read only when it is pulled.
    {
        std::string error;
        auto bytes = std::make_shared<const std::vector<uint8_t>>(okayms::read_file(g_dir + "/libsq.a", &error));
        auto lazy = okayms::read_archive_lazy(bytes);
        CHECK(tally, lazy.ok() && lazy.value.members.size() == 2 && !lazy.value.index.empty());
        if (lazy.ok() && lazy.value.members.size() == 2) {
            bool square_in_a = false;
            for (const auto& entry : lazy.value.index) square_in_a = square_in_a || (entry.first == "lib_square" && entry.second == 0);
            CHECK(tally, square_in_a);
            CHECK(tally, lazy.value.members[0].pending && lazy.value.members[1].pending);
            okayms::decode_member(lazy.value.members[0]);
            CHECK(tally, !lazy.value.members[0].pending && lazy.value.members[0].error.empty() &&
                             !lazy.value.members[0].object.symbols.empty() && lazy.value.members[1].pending);
        }
    }
    if (ours != 0) {
        std::fprintf(stderr, "  okay-link: %s\n", trace.c_str());
        return;
    }
    compare_runs(tally, "static library", g_dir, "lib-ref.exe", "lib-our.exe", 25);
}

// The reference: GNU ld links the test DLL (with dll_lib.def and its import library) and an EXE that uses it, in `dir`.
bool gnu_reference_dll(const std::string& dir, const std::string& lib, const std::string& main_o) {
    return sh("x86_64-w64-mingw32-gcc -shared -o " + dir + "/okdll.dll " + lib + " " + src("dll_lib.def") +
              " -Wl,--out-implib," + dir + "/libokdll.a && x86_64-w64-mingw32-gcc -o " + dir + "/main.exe " + main_o + " " +
              dir + "/libokdll.a") == 0;
}

// A DLL of MinGW objects (exports from __declspec(dllexport), which gcc writes as .drectve -export:, and from a .def
// file), with okay-link's import library, and a MinGW EXE that imports from it (mixing that short-form import library
// with MinGW's long-form ones).
void test_mingw_dll(Tally& tally) {
    std::printf("mingw_dll\n");
    const std::string lib = g_dir + "/dll_lib.o", main_o = g_dir + "/dll_main.o";
    if (!compile_mingw(tally, "dll_lib.c", lib) || !compile_mingw(tally, "dll_main.c", main_o)) return;
    const std::string ref = g_dir + "/dll-ref", our = g_dir + "/dll-our";
    sh("rm -rf " + ref + " " + our + " && mkdir -p " + ref + " " + our);
    CHECK(tally, gnu_reference_dll(ref, lib, main_o));
    const std::string c_libs = mingw_c_libs();
    const std::string log = g_dir + "/dll-link.txt";
    const int dll = sh(link_tool() + " /DLL /OUT:" + our + "/okdll.dll /DEF:" + src("dll_lib.def") + " /IMPLIB:" + our +
                       "/okdll.lib " + mingw_file("dllcrt2.o") + " " + mingw_file("crtbegin.o") + " " + lib + c_libs + " " +
                       mingw_file("crtend.o") + " >" + log + " 2>&1");
    CHECK(tally, dll == 0);
    const int exe = sh(link_tool() + " /OUT:" + our + "/main.exe " + mingw_file("crt2.o") + " " + mingw_file("crtbegin.o") +
                       " " + main_o + " " + our + "/okdll.lib" + c_libs + " " + mingw_file("crtend.o") + " >>" + log + " 2>&1");
    CHECK(tally, exe == 0);
    if (dll != 0 || exe != 0) {
        std::fprintf(stderr, "  okay-link: %s\n", slurp(log).c_str());
        return;
    }
    const std::string facts = capture(pedump_tool() + " " + our + "/okdll.dll");
    CHECK(tally, has(facts, "kind dll"));
    CHECK(tally, has(facts, "export dll_twice") && has(facts, "export dll_counter") && has(facts, "export dll_plus"));
    const std::string exe_facts = capture(pedump_tool() + " " + our + "/main.exe");
    CHECK(tally, has(exe_facts, "import okdll.dll!dll_twice") && has(exe_facts, "import okdll.dll!dll_counter"));
    CHECK(tally, has(exe_facts, "import msvcrt.dll!"));
    CHECK(tally, has(capture(pedump_tool() + " --check " + our + "/okdll.dll"), "layout ok"));
    CHECK(tally, has(capture(pedump_tool() + " --check " + our + "/main.exe"), "layout ok"));
    for (const char* runner : {"wine", "own"}) {
        const RunResult a = run_on(runner, ref, "main.exe");
        const RunResult b = run_on(runner, our, "main.exe");
        CHECK(tally, a.code == 6 && b.code == 6);
        CHECK(tally, a.output == b.output);
        std::printf("  dll under %s: GNU ld exit %d, okay-link exit %d, output %s\n",
                    std::string(runner) == "wine" ? "Wine" : "okay-winrun", a.code, b.code, a.output == b.output ? "same" : "DIFFERENT");
    }
}

// Windows SDK imports through okay-lib import libraries (Microsoft's short import form, made from a .def file) for a
// MinGW object, with MinGW's own (long form) libraries for its C runtime.
void test_sdk_import_libraries(Tally& tally) {
    std::printf("sdk_import_libraries\n");
    const std::string object = g_dir + "/sdk.o";
    if (!compile_mingw(tally, "sdk.c", object)) return;
    for (const auto& lib : {std::make_pair(std::string("kernel32"), std::string("GetCurrentProcessId\nSetLastError\nGetLastError\nMultiByteToWideChar\n")),
                            std::make_pair(std::string("user32"), std::string("IsWindow\n"))}) {
        const auto def = okayms::parse_def("LIBRARY " + lib.first + ".dll\nEXPORTS\n" + lib.second);
        CHECK(tally, def.ok());
        if (!def.ok()) return;
        const auto archive = okayms::make_import_library(def.value);
        CHECK(tally, archive.ok());
        const auto bytes = okayms::write_archive(archive.value);
        std::string error;
        CHECK(tally, bytes.ok() && okayms::write_file(g_dir + "/" + lib.first + ".lib", bytes.value, &error));
    }
    CHECK(tally, sh("x86_64-w64-mingw32-gcc -static -o " + g_dir + "/sdk-ref.exe " + object) == 0);
    const std::string log = g_dir + "/sdk-link.txt";
    const int ours = sh(link_tool() + " /VERBOSE /OUT:" + g_dir + "/sdk-our.exe " + mingw_file("crt2.o") + " " +
                        mingw_file("crtbegin.o") + " " + object + " " + g_dir + "/kernel32.lib " + g_dir + "/user32.lib" +
                        mingw_libs() + " " + mingw_file("crtend.o") + " >" + log + " 2>&1");
    CHECK(tally, ours == 0);
    const std::string trace = slurp(log);
    CHECK(tally, has(trace, "user32.lib(user32.dll) for __imp_IsWindow"));
    if (ours != 0) {
        std::fprintf(stderr, "  okay-link: %s\n", trace.c_str());
        return;
    }
    const std::string facts = capture(pedump_tool() + " " + g_dir + "/sdk-our.exe");
    CHECK(tally, has(facts, "import user32.dll!IsWindow"));
    compare_runs(tally, "sdk imports", g_dir, "sdk-ref.exe", "sdk-our.exe", 10);
}

// ---- Synthetic objects: COMDAT selections, diagnostics, .drectve ----

Section code_section(const std::vector<uint8_t>& bytes) {
    Section text;
    text.name = ".text";
    text.data = bytes;
    text.characteristics = okayms::kScnCntCode | okayms::kScnMemExecute | okayms::kScnMemRead | okayms::kScnAlign16;
    return text;
}

Symbol make_symbol(const std::string& name, int16_t section, uint8_t storage, uint32_t value = 0) {
    Symbol s;
    s.name = name;
    s.section = section;
    s.storage = storage;
    s.value = value;
    return s;
}

// An object whose only section is a COMDAT .text holding `bytes`, named `key`, with selection `selection`.
ObjectFile comdat_object(const std::string& origin, const std::string& key, const std::vector<uint8_t>& bytes, uint8_t selection) {
    ObjectFile object;
    object.origin = origin;
    Section text = code_section(bytes);
    text.characteristics |= okayms::kScnLnkComdat;
    object.sections.push_back(text);
    Symbol def = make_symbol(".text", 1, okayms::kClassStatic);
    def.aux.assign(18, 0);
    def.aux[14] = selection;
    object.symbols.push_back(def);
    object.symbols.push_back(make_symbol(key, 1, okayms::kClassExternal));
    return object;
}

// entry: call key; ret.
ObjectFile caller_object(const std::string& origin, const std::string& callee) {
    ObjectFile object;
    object.origin = origin;
    Section text = code_section({0xE8, 0, 0, 0, 0, 0xC3});
    Relocation r;
    r.offset = 1;
    r.symbol = 0;
    r.type = okayms::kRelAmd64Rel32;
    text.relocations.push_back(r);
    object.sections.push_back(text);
    object.symbols.push_back(make_symbol(callee, 0, okayms::kClassExternal));
    object.symbols.push_back(make_symbol("entry", 1, okayms::kClassExternal));
    return object;
}

bool image_contains(const std::vector<uint8_t>& image, const std::vector<uint8_t>& bytes) {
    for (size_t i = 0; i + bytes.size() <= image.size(); ++i)
        if (std::equal(bytes.begin(), bytes.end(), image.begin() + static_cast<long>(i))) return true;
    return false;
}

void test_comdat_selections(Tally& tally) {
    std::printf("comdat_selections\n");
    const std::vector<uint8_t> ret5 = {0xB8, 0x05, 0, 0, 0, 0xC3}, ret7 = {0xB8, 0x07, 0, 0, 0, 0xC3};
    const std::vector<uint8_t> ret9_long = {0x90, 0x90, 0x90, 0x90, 0xB8, 0x09, 0, 0, 0, 0xC3};
    // 2 any: the first copy.
    auto any = okayms::link_executable({caller_object("main.obj", "pick"), comdat_object("a.obj", "pick", ret5, 2),
                                        comdat_object("b.obj", "pick", ret7, 2)}, {});
    CHECK(tally, any.ok() && image_contains(any.value, ret5) && !image_contains(any.value, ret7));
    // 6 largest: the biggest copy, wherever it is.
    auto largest = okayms::link_executable({caller_object("main.obj", "pick"), comdat_object("a.obj", "pick", ret5, 6),
                                            comdat_object("b.obj", "pick", ret9_long, 6)}, {});
    CHECK(tally, largest.ok() && image_contains(largest.value, ret9_long) && !image_contains(largest.value, ret5));
    // 4 exact match: equal copies link, different ones are an error naming both objects.
    auto same = okayms::link_executable({caller_object("main.obj", "pick"), comdat_object("a.obj", "pick", ret5, 4),
                                         comdat_object("b.obj", "pick", ret5, 4)}, {});
    CHECK(tally, same.ok());
    auto differ = okayms::link_executable({caller_object("main.obj", "pick"), comdat_object("a.obj", "pick", ret5, 4),
                                           comdat_object("b.obj", "pick", ret7, 4)}, {});
    CHECK(tally, !differ.ok() && has(differ.error, "exact") && has(differ.error, "a.obj") && has(differ.error, "b.obj"));
    // 1 no duplicates: two copies are a duplicate symbol.
    auto nodup = okayms::link_executable({caller_object("main.obj", "pick"), comdat_object("a.obj", "pick", ret5, 1),
                                          comdat_object("b.obj", "pick", ret5, 1)}, {});
    CHECK(tally, !nodup.ok() && has(nodup.error, "duplicate") && has(nodup.error, "pick"));
    // 5 associative: a data section kept exactly when the function it belongs to is kept.
    auto with_data = [](const std::string& origin, const std::vector<uint8_t>& code, uint8_t marker) {
        ObjectFile object = comdat_object(origin, "pick", code, 2);
        Section data;
        data.name = ".rdata";
        data.data = {marker, marker, marker, marker, 0x5A, 0x5A, 0x5A, 0x5A};
        data.characteristics = okayms::kScnCntInitData | okayms::kScnMemRead | okayms::kScnLnkComdat | okayms::kScnAlign8;
        object.sections.push_back(data);
        Symbol def = make_symbol(".rdata", 2, okayms::kClassStatic);
        def.aux.assign(18, 0);
        def.aux[12] = 1;  // associated with section 1
        def.aux[14] = 5;
        object.symbols.push_back(def);
        return object;
    };
    auto assoc = okayms::link_executable({caller_object("main.obj", "pick"), with_data("a.obj", ret5, 0xAA),
                                          with_data("b.obj", ret5, 0xBB)}, {});
    CHECK(tally, assoc.ok());
    if (assoc.ok()) {
        CHECK(tally, image_contains(assoc.value, {0xAA, 0xAA, 0xAA, 0xAA, 0x5A}));
        CHECK(tally, !image_contains(assoc.value, {0xBB, 0xBB, 0xBB, 0xBB, 0x5A}));
    }
}

void test_diagnostics(Tally& tally) {
    std::printf("diagnostics\n");
    // Undefined: the symbol, the object that uses it and the section.
    auto undefined = okayms::link_executable({caller_object("caller.obj", "gone_function")}, {});
    CHECK(tally, !undefined.ok() && has(undefined.error, "undefined symbol gone_function") &&
                     has(undefined.error, "caller.obj") && has(undefined.error, "section .text"));
    std::printf("  %s\n", undefined.error.c_str());
    // Duplicate: both objects.
    ObjectFile one;
    one.origin = "one.obj";
    one.sections.push_back(code_section({0xC3}));
    one.symbols.push_back(make_symbol("entry", 1, okayms::kClassExternal));
    ObjectFile two = one;
    two.origin = "two.obj";
    auto duplicate = okayms::link_executable({one, two}, {});
    CHECK(tally, !duplicate.ok() && has(duplicate.error, "duplicate symbol entry") && has(duplicate.error, "one.obj") &&
                     has(duplicate.error, "two.obj"));
    std::printf("  %s\n", duplicate.error.c_str());
    // Relocation overflow: an ADDR32 to an address above 4 GiB names the symbol, the type and the object.
    ObjectFile wide;
    wide.origin = "wide.obj";
    Section text = code_section({0xB8, 0, 0, 0, 0, 0xC3});
    Relocation r;
    r.offset = 1;
    r.symbol = 1;
    r.type = okayms::kRelAmd64Addr32;
    text.relocations.push_back(r);
    wide.sections.push_back(text);
    wide.symbols.push_back(make_symbol("entry", 1, okayms::kClassExternal));
    wide.symbols.push_back(make_symbol("far_table", 1, okayms::kClassExternal, 5));
    auto overflow = okayms::link_executable({wide}, {});
    CHECK(tally, !overflow.ok() && has(overflow.error, "does not fit") && has(overflow.error, "far_table") &&
                     has(overflow.error, "IMAGE_REL_AMD64_ADDR32") && has(overflow.error, "wide.obj"));
    std::printf("  %s\n", overflow.error.c_str());
    // /VERBOSE and /MAP: which member was pulled and why; every input section and who defines each symbol.
    okayms::Archive util;
    util.path = "util.lib";
    okayms::ArchiveMember member;
    member.name = "helper.obj";
    member.object.sections.push_back(code_section({0xB8, 0x03, 0, 0, 0, 0xC3}));
    member.object.symbols.push_back(make_symbol("helper", 1, okayms::kClassExternal));
    util.members.push_back(member);
    okayms::ArchiveMember unused = member;
    unused.name = "unused.obj";
    unused.object.symbols[0].name = "not_needed";
    util.members.push_back(unused);
    okayms::LinkOptions options;
    std::string verbose;
    options.verbose = &verbose;
    std::string map;
    auto linked = okayms::link_with_libraries({caller_object("main.obj", "helper")}, {util}, options, &map);
    CHECK(tally, linked.ok());
    CHECK(tally, has(verbose, "pulled util.lib(helper.obj) for helper, referenced by main.obj"));
    CHECK(tally, !has(verbose, "unused.obj"));
    CHECK(tally, has(map, "piece .text") && has(map, "util.lib(helper.obj) .text"));
    CHECK(tally, has(map, "defined helper util.lib(helper.obj)"));
}

// .drectve: /DEFAULTLIB opens a library from the library paths, /INCLUDE pulls a member nothing calls, /EXPORT exports.
void test_drectve(Tally& tally) {
    std::printf("drectve\n");
    okayms::Archive extra;
    okayms::ArchiveMember forced;
    forced.name = "forced.obj";
    forced.object.sections.push_back(code_section({0xB8, 0x11, 0x22, 0x33, 0x44, 0xC3}));
    forced.object.symbols.push_back(make_symbol("forced", 1, okayms::kClassExternal));
    extra.members.push_back(forced);
    const auto bytes = okayms::write_archive(extra);
    std::string error;
    CHECK(tally, bytes.ok() && okayms::write_file(g_dir + "/extra.lib", bytes.value, &error));
    ObjectFile main_obj;
    main_obj.origin = "main.obj";
    main_obj.sections.push_back(code_section({0xC3}));
    Section directives;
    directives.name = ".drectve";
    const std::string text = " /DEFAULTLIB:extra /INCLUDE:forced -export:shown /FAILIFMISMATCH:x=1";
    directives.data.assign(text.begin(), text.end());
    directives.characteristics = okayms::kScnLnkInfo | okayms::kScnLnkRemove | okayms::kScnAlign1;
    main_obj.sections.push_back(directives);
    main_obj.symbols.push_back(make_symbol("entry", 1, okayms::kClassExternal));
    main_obj.symbols.push_back(make_symbol("shown", 1, okayms::kClassExternal));
    okayms::LinkOptions options;
    options.library_paths.push_back(g_dir);
    std::string verbose;
    options.verbose = &verbose;
    std::vector<std::string> exports;
    options.exports_out = &exports;
    auto linked = okayms::link_with_libraries({main_obj}, {}, options);
    CHECK(tally, linked.ok());
    if (!linked.ok()) std::fprintf(stderr, "  %s\n", linked.error.c_str());
    CHECK(tally, has(verbose, "default library " + g_dir + "/extra.lib"));
    CHECK(tally, has(verbose, "pulled " + g_dir + "/extra.lib(forced.obj) for forced"));
    CHECK(tally, has(verbose, "option ignored: /FAILIFMISMATCH"));
    CHECK(tally, exports.size() == 1 && exports[0] == "shown");
    CHECK(tally, linked.ok() && image_contains(linked.value, {0xB8, 0x11, 0x22, 0x33, 0x44, 0xC3}));
    // A missing default library is an error that names it.
    const std::string missing_text = " /DEFAULTLIB:nowhere";
    directives.data.assign(missing_text.begin(), missing_text.end());
    main_obj.sections[1] = directives;
    auto missing = okayms::link_with_libraries({main_obj}, {}, okayms::LinkOptions());
    CHECK(tally, !missing.ok() && has(missing.error, "nowhere.lib"));
}

// The driver with a .def file and /EXPORT: names, ordinals, NONAME, an internal name and a forwarder; /DLL; the
// import library it writes.
void test_def_exports(Tally& tally) {
    std::printf("def_exports\n");
    ObjectFile object;
    object.sections.push_back(code_section({0xB8, 1, 0, 0, 0, 0xC3, 0xB8, 2, 0, 0, 0, 0xC3, 0xB8, 3, 0, 0, 0, 0xC3}));
    object.symbols.push_back(make_symbol("alpha", 1, okayms::kClassExternal, 0));
    object.symbols.push_back(make_symbol("beta", 1, okayms::kClassExternal, 6));
    object.symbols.push_back(make_symbol("alpha_impl", 1, okayms::kClassExternal, 12));
    object.symbols.push_back(make_symbol("hidden", 1, okayms::kClassExternal, 12));
    object.symbols.push_back(make_symbol("cmdline", 1, okayms::kClassExternal, 6));
    const auto coff = okayms::write_coff(object);
    std::string error;
    CHECK(tally, coff.ok() && okayms::write_file(g_dir + "/exp.obj", coff.value, &error));
    CHECK(tally, okayms::write_file(g_dir + "/exp.def",
                                    [] {
                                        const std::string t =
                                            "LIBRARY expdll.dll\nEXPORTS\n  beta @5\n  alpha\n  gamma=alpha_impl\n"
                                            "  hidden @9 NONAME\n  ticks=kernel32.GetTickCount\n";
                                        return std::vector<uint8_t>(t.begin(), t.end());
                                    }(),
                                    &error));
    const std::string log = g_dir + "/exp-link.txt";
    const int rc = sh(link_tool() + " /DLL /NOENTRY /DEF:" + g_dir + "/exp.def /EXPORT:cmdline /OUT:" + g_dir +
                      "/expdll.dll " + g_dir + "/exp.obj >" + log + " 2>&1");
    CHECK(tally, rc == 0);
    if (rc != 0) {
        std::fprintf(stderr, "  okay-link: %s\n", slurp(log).c_str());
        return;
    }
    const std::string facts = capture(pedump_tool() + " " + g_dir + "/expdll.dll");
    for (const char* line : {"export alpha", "export beta", "export gamma", "export cmdline", "export ticks", "export #9",
                             "kind dll", "entry no"})
        CHECK(tally, has(facts, line));
    CHECK(tally, !has(facts, "export hidden"));
    // The import library: one member per export that is not PRIVATE, NONAME by ordinal.
    okayms::Archive implib;
    const std::vector<uint8_t> lib_bytes = okayms::read_file(g_dir + "/expdll.lib", &error);
    const auto lib = okayms::read_archive(lib_bytes.data(), lib_bytes.size());
    CHECK(tally, lib.ok());
    if (lib.ok()) {
        std::string names;
        for (const auto& m : lib.value.members)
            if (m.is_import) names += m.import.symbol + "@" + m.import.dll + " ";
        CHECK(tally, has(names, "alpha@expdll.dll") && has(names, "beta@expdll.dll") && has(names, "cmdline@expdll.dll"));
    }
    // The export table itself: the name pointers in sorted order and the ordinal base. Read it from the image.
    const std::vector<uint8_t> image = okayms::read_file(g_dir + "/expdll.dll", &error);
    auto u32 = [&](size_t at) {
        return at + 4 <= image.size() ? static_cast<uint32_t>(image[at]) | (static_cast<uint32_t>(image[at + 1]) << 8) |
                                            (static_cast<uint32_t>(image[at + 2]) << 16) | (static_cast<uint32_t>(image[at + 3]) << 24)
                                      : 0u;
    };
    const uint32_t pe = u32(0x3C);
    const uint32_t export_rva = u32(pe + 24 + 112);
    // Find the section holding the export table.
    const uint16_t sections = static_cast<uint16_t>(image[pe + 6] | (image[pe + 7] << 8));
    size_t base = 0;
    uint32_t sec_rva = 0;
    for (uint16_t i = 0; i < sections; ++i) {
        const size_t at = pe + 24 + 240 + i * 40u;
        if (export_rva >= u32(at + 12) && export_rva < u32(at + 12) + u32(at + 8)) {
            sec_rva = u32(at + 12);
            base = u32(at + 20);
        }
    }
    auto off = [&](uint32_t rva) { return base + (rva - sec_rva); };
    const size_t dir = off(export_rva);
    CHECK(tally, u32(dir + 16) == 1);  // ordinal base
    const uint32_t count = u32(dir + 24);
    std::vector<std::string> names;
    for (uint32_t i = 0; i < count; ++i) {
        std::string name;
        for (size_t at = off(u32(off(u32(dir + 32)) + i * 4)); at < image.size() && image[at] != 0; ++at) name.push_back(static_cast<char>(image[at]));
        names.push_back(name);
    }
    CHECK(tally, names == (std::vector<std::string>{"alpha", "beta", "cmdline", "gamma", "ticks"}));
    // Round 2: import by ordinal. The import library has `hidden` as a NONAME member (ordinal 9); an EXE that calls it
    // gets an import lookup entry with the high bit set and ordinal 9, and runs (the DLL's code returns 3).
    ObjectFile caller;
    caller.sections.push_back(code_section({0x48, 0x83, 0xEC, 0x28, 0xE8, 0, 0, 0, 0, 0x48, 0x83, 0xC4, 0x28, 0xC3}));
    Relocation call;
    call.offset = 5;
    call.symbol = 0;
    call.type = okayms::kRelAmd64Rel32;
    caller.sections[0].relocations.push_back(call);
    caller.symbols.push_back(make_symbol("hidden", 0, okayms::kClassExternal));
    caller.symbols.push_back(make_symbol("entry", 1, okayms::kClassExternal));
    const auto caller_coff = okayms::write_coff(caller);
    CHECK(tally, caller_coff.ok() && okayms::write_file(g_dir + "/ord.obj", caller_coff.value, &error));
    const int ord = sh(link_tool() + " /OUT:" + g_dir + "/ord.exe " + g_dir + "/ord.obj " + g_dir + "/expdll.lib >" + log + " 2>&1");
    CHECK(tally, ord == 0);
    if (ord != 0) std::fprintf(stderr, "  okay-link: %s\n", slurp(log).c_str());
    CHECK(tally, has(capture(pedump_tool() + " " + g_dir + "/ord.exe"), "import expdll.dll!#9"));
    if (sh("command -v wine >/dev/null") == 0) {
        const RunResult r = run_on("wine", g_dir, "ord.exe");
        CHECK(tally, r.code == 3);
        std::printf("  import by ordinal under Wine: exit %d\n", r.code);
    }
}

// ---- Round 2 ----

// GNU ld's command line, parsed without linking: the options g++ passes, the -l search order, response files, errors.
void test_gnu_command_line(Tally& tally) {
    std::printf("gnu_command_line\n");
    const std::string libs = g_dir + "/gnulibs";
    sh("mkdir -p " + libs + " && : >" + libs + "/libboth.dll.a && : >" + libs + "/libboth.a && : >" + libs +
       "/plain.lib && : >" + libs + "/exact.name && : >" + libs + "/main.o && : >" + libs + "/libonlydll.dll");
    const std::string o = libs + "/main.o";
    auto parsed = okayms::parse_gnu_link_args(
        {"-plugin", "/usr/lib/liblto_plugin.so", "-plugin-opt=-pass-through=-lgcc", "-m", "i386pep", "-Bdynamic", "-o",
         "x.exe", "-L" + libs, o, "--start-group", "-lboth", "-Bstatic", "-lboth", "-lplain", "-l:exact.name",
         "--end-group", "--subsystem", "windows:6.1", "-e", "Start", "--image-base=0x150000000", "--major-os-version",
         "6", "--minor-os-version", "1", "--disable-high-entropy-va", "--tsaware", "--stack", "0x400000,0x2000",
         "--whole-archive", "-lboth", "--no-whole-archive", "-Map=out.map", "-u", "forced", "--gc-sections", "-s"});
    CHECK(tally, parsed.ok());
    if (!parsed.ok()) std::fprintf(stderr, "  %s\n", parsed.error.c_str());
    if (parsed.ok()) {
        const okayms::GnuLinkPlan& plan = parsed.value;
        CHECK(tally, plan.out_path == "x.exe" && plan.map_path == "out.map");
        CHECK(tally, plan.inputs.size() == 6);
        if (plan.inputs.size() == 6) {
            CHECK(tally, plan.inputs[0].path == o);
            CHECK(tally, plan.inputs[1].path == libs + "/libboth.dll.a");  // -Bdynamic: the import library first
            CHECK(tally, plan.inputs[2].path == libs + "/libboth.a");      // -Bstatic: the static library
            CHECK(tally, plan.inputs[3].path == libs + "/plain.lib");
            CHECK(tally, plan.inputs[4].path == libs + "/exact.name");
            CHECK(tally, plan.inputs[5].whole_archive && !plan.inputs[4].whole_archive);
        }
        const okayms::LinkOptions& lo = plan.options;
        CHECK(tally, lo.subsystem == okayms::kSubsystemWindowsGui && lo.major_subsystem == 6 && lo.minor_subsystem == 1);
        CHECK(tally, lo.entry == "Start" && lo.image_base == 0x150000000ULL);
        CHECK(tally, lo.major_operating_system == 6 && lo.minor_operating_system == 1);
        CHECK(tally, lo.dll_characteristics == (0x0040 | 0x0100 | 0x8000) && lo.exact_dll_characteristics);
        CHECK(tally, lo.stack_reserve == 0x400000 && lo.stack_commit == 0x2000);
        CHECK(tally, lo.includes.size() == 1 && lo.includes[0] == "forced");
    }
    // A DLL: -shared, its default base, --out-implib, a .def file named as an input.
    auto dll = okayms::parse_gnu_link_args({"--shared", "-e", "DllMainCRTStartup", "--enable-auto-image-base", "-o",
                                            "a.dll", o, "exports.def", "--out-implib", "liba.a"});
    CHECK(tally, dll.ok() && dll.value.options.dll && dll.value.options.image_base == 0x180000000ULL &&
                     dll.value.implib_path == "liba.a" && dll.value.def_path == "exports.def" &&
                     dll.value.options.entry == "DllMainCRTStartup");
    // Clear errors: an unknown option, a missing library, a DLL found by -l, another emulation, a linker script.
    auto unknown = okayms::parse_gnu_link_args({"--frobnicate", o});
    CHECK(tally, !unknown.ok() && has(unknown.error, "unknown option --frobnicate"));
    std::printf("  %s\n", unknown.error.c_str());
    auto missing = okayms::parse_gnu_link_args({"-L" + libs, "-lnothere", o});
    CHECK(tally, !missing.ok() && has(missing.error, "-lnothere"));
    auto direct = okayms::parse_gnu_link_args({"-L" + libs, "-lonlydll", o});
    CHECK(tally, !direct.ok() && has(direct.error, "linking directly to a DLL"));
    auto emulation = okayms::parse_gnu_link_args({"-m", "i386pe", o});
    CHECK(tally, !emulation.ok() && has(emulation.error, "i386pep"));
    auto script = okayms::parse_gnu_link_args({"-T", "x.ld", o});
    CHECK(tally, !script.ok() && has(script.error, "linker scripts"));
    // Response files, GNU's quoting: quotes group, a backslash takes the next character.
    std::string error;
    const std::string rsp = "-o 'with space.exe' \"" + o + "\" -L" + libs + " -lplain a\\ b\n";
    CHECK(tally, okayms::write_file(g_dir + "/args.rsp", std::vector<uint8_t>(rsp.begin(), rsp.end()), &error));
    const auto words = okayms::expand_gnu_response_files({"first", "@" + g_dir + "/args.rsp", "@/no/such/file"});
    CHECK(tally, words == (std::vector<std::string>{"first", "-o", "with space.exe", o, "-L" + libs, "-lplain", "a b", "@/no/such/file"}));
    // The program names that mean "GNU ld's command line".
    CHECK(tally, okayms::gnu_program_name("/x/collect2") && okayms::gnu_program_name("ld") &&
                     okayms::gnu_program_name("C:\\t\\x86_64-w64-mingw32-ld.exe") && !okayms::gnu_program_name("okay-link"));
    // okay-link itself: -flavor gnu, --version, and an unknown option as an error with exit 1.
    CHECK(tally, has(capture(link_tool() + " -flavor gnu --version"), "GNU ld command line"));
    CHECK(tally, sh(link_tool() + " -flavor gnu --frobnicate " + o + " >/dev/null 2>&1") == 1);
}

// Three things the engine's own objects showed (round 2), as small synthetic objects:
//  1. GNU's .bss: SizeOfRawData holds the size and PointerToRawData is 0, so a 16 MB .bss is larger than the file.
//  2. GNU's weak-symbol defaults ".weak.<name>.<suffix>" with the same name in two objects are not duplicates.
//  3. A section that is kept (GCC's shared .rdata with a switch's jump table) refers to the section symbol of a
//     COMDAT copy that was dropped: the kept copy is used instead of "undefined symbol".
void test_engine_object_forms(Tally& tally) {
    std::printf("engine_object_forms\n");
    ObjectFile big;
    big.sections.push_back(code_section({0xC3}));
    Section bss;
    bss.name = ".bss";
    bss.virtual_size = 0;
    bss.characteristics = okayms::kScnCntUninitData | okayms::kScnMemRead | okayms::kScnMemWrite;
    big.sections.push_back(bss);
    big.symbols.push_back(make_symbol("entry", 1, okayms::kClassExternal));
    auto bytes = okayms::write_coff(big);
    CHECK(tally, bytes.ok());
    if (bytes.ok()) {
        const uint32_t size = 16u * 1024u * 1024u;
        std::vector<uint8_t> raw = bytes.value;
        for (int k = 0; k < 4; ++k) raw[20 + 40 + 16 + k] = static_cast<uint8_t>(size >> (8 * k));  // SizeOfRawData
        for (int k = 0; k < 4; ++k) raw[20 + 40 + 20 + k] = 0;                                       // PointerToRawData
        const auto read = okayms::read_coff(raw.data(), raw.size());
        CHECK(tally, read.ok() && read.value.sections.size() == 2 && read.value.sections[1].virtual_size == size &&
                         read.value.sections[1].data.empty());
        if (!read.ok()) std::fprintf(stderr, "  %s\n", read.error.c_str());
    }
    // 2: two objects with a weak f whose default is the absolute ".weak.f.same" (0).
    auto weak_object = [](const std::string& origin, bool with_entry) {
        ObjectFile object;
        object.origin = origin;
        object.sections.push_back(code_section({0xC3}));
        if (with_entry) object.symbols.push_back(make_symbol("entry", 1, okayms::kClassExternal));
        object.symbols.push_back(make_symbol(".weak.f.same", okayms::kSectionAbsolute, okayms::kClassExternal));
        Symbol weak = make_symbol("f", 0, okayms::kClassWeakExternal);
        weak.aux.assign(18, 0);
        weak.aux[0] = static_cast<uint8_t>(object.symbols.size() - 1);  // tag: the default
        weak.aux[4] = 2;                                                // search libraries
        object.symbols.push_back(weak);
        return object;
    };
    auto weak = okayms::link_executable({weak_object("a.o", true), weak_object("b.o", false)}, {});
    CHECK(tally, weak.ok());
    if (!weak.ok()) std::fprintf(stderr, "  %s\n", weak.error.c_str());
    // 3: each object has the COMDAT .text$f (selection any) and a jump table in .rdata pointing into it.
    auto comdat_with_table = [](const std::string& origin, bool with_entry) {
        ObjectFile object = comdat_object(origin, "f", {0x90, 0x90, 0x90, 0xC3}, 2);
        object.sections[0].name = ".text$f";
        Section table;
        table.name = ".rdata";
        table.data.assign(8, 0);
        table.characteristics = okayms::kScnCntInitData | okayms::kScnMemRead | okayms::kScnAlign8;
        Relocation r;
        r.offset = 0;
        r.symbol = 0;  // the COMDAT's section symbol
        r.type = okayms::kRelAmd64Rel32;
        table.relocations.push_back(r);
        object.sections.push_back(table);
        if (with_entry) object.symbols.push_back(make_symbol("entry", 1, okayms::kClassExternal, 3));
        return object;
    };
    auto tables = okayms::link_executable({comdat_with_table("one.o", true), comdat_with_table("two.o", false)}, {});
    CHECK(tally, tables.ok());
    if (!tables.ok()) std::fprintf(stderr, "  %s\n", tables.error.c_str());
}

// A folder with okay-link under the name collect2: `g++ -B<folder>/` then links with OkayLink. (MinGW's gcc here was
// built with --with-ld, which -fuse-ld and an "ld" in -B do not override; collect2 is looked for in -B first.)
std::string driver_dir() {
    const std::string dir = g_dir + "/driver";
    sh("mkdir -p " + dir + " && ln -sf " + link_tool() + " " + dir + "/collect2");
    return dir + "/";
}

// g++ runs okay-link through -B: a C++ program with exceptions, static (-static) and with libstdc++ and libgcc as
// DLLs (then typeinfo of the DLL is auto-imported), and the GNU-style map.
void test_gnu_driver(Tally& tally) {
    std::printf("gnu_driver\n");
    const std::string obj = g_dir + "/drv_eh.o";
    if (!compile_mingw(tally, "eh.cpp", obj)) return;
    const std::string drv = driver_dir();
    CHECK(tally, sh("x86_64-w64-mingw32-g++ -static -o " + g_dir + "/drv-ref.exe " + obj) == 0);
    const std::string log = g_dir + "/drv-link.txt";
    const int ours = sh("x86_64-w64-mingw32-g++ -B" + drv + " -static -o " + g_dir + "/drv-our.exe " + obj + " -Wl,-Map=" +
                        g_dir + "/drv-our.map >" + log + " 2>&1");
    CHECK(tally, ours == 0);
    if (ours != 0) {
        std::fprintf(stderr, "  %s\n", slurp(log).c_str());
        return;
    }
    // It really was okay-link: GNU ld's map starts differently; ours has the rows module_sizes.py reads.
    const std::string map = slurp(g_dir + "/drv-our.map");
    CHECK(tally, has(map, "Linker script and memory map") && has(map, "drv_eh.o\n"));
    CHECK(tally, has(capture(pedump_tool() + " " + g_dir + "/drv-our.exe"), "exceptions"));
    compare_runs(tally, "g++ -B (static)", g_dir, "drv-ref.exe", "drv-our.exe", 22);
    // libstdc++ and libgcc as DLLs: their import libraries (long form) and auto-imported typeinfo.
    const std::string ref_dir = g_dir + "/dyn-ref", our_dir = g_dir + "/dyn-our";
    const std::string gcc_lib = capture("dirname $(x86_64-w64-mingw32-g++ -print-file-name=libstdc++-6.dll)");
    sh("rm -rf " + ref_dir + " " + our_dir + " && mkdir -p " + ref_dir + " " + our_dir);
    for (const std::string& dir : {ref_dir, our_dir})
        sh("cp " + gcc_lib + "/libstdc++-6.dll " + gcc_lib + "/libgcc_s_seh-1.dll " + dir + "/");
    CHECK(tally, sh("x86_64-w64-mingw32-g++ -o " + ref_dir + "/eh.exe " + obj) == 0);
    const int dyn = sh("x86_64-w64-mingw32-g++ -B" + drv + " -o " + our_dir + "/eh.exe " + obj + " -Wl,--verbose >" + log + " 2>&1");
    CHECK(tally, dyn == 0);
    const std::string trace = slurp(log);
    CHECK(tally, has(trace, "auto-import _ZT") && has(trace, "runtime pseudo-relocations:"));
    if (dyn != 0) {
        std::fprintf(stderr, "  %s\n", trace.c_str());
        return;
    }
    CHECK(tally, has(capture(pedump_tool() + " " + our_dir + "/eh.exe"), "import libstdc++-6.dll!"));
    const RunResult a = run_on("wine", ref_dir, "eh.exe");
    const RunResult b = run_on("wine", our_dir, "eh.exe");
    CHECK(tally, a.code == 22 && b.code == 22 && a.output == b.output);
    std::printf("  g++ -B (libstdc++ DLL) under Wine: GNU ld exit %d, okay-link exit %d, output %s\n", a.code, b.code,
                a.output == b.output ? "same" : "DIFFERENT");
}

// GNU auto-import: a DLL built by g++ through okay-link (-shared, a .def file, --out-implib) and by GNU ld; an EXE that
// uses the DLL's variable without dllimport, linked with each linker against each import library.
void test_auto_import(Tally& tally) {
    std::printf("auto_import\n");
    const std::string lib = g_dir + "/ai_lib.o", main_o = g_dir + "/ai_main.o";
    if (!compile_mingw(tally, "dll_lib.c", lib) || !compile_mingw(tally, "autoimport_main.c", main_o)) return;
    const std::string drv = driver_dir();
    const std::string ref = g_dir + "/ai-ref", our = g_dir + "/ai-our", mix = g_dir + "/ai-mix";
    sh("rm -rf " + ref + " " + our + " " + mix + " && mkdir -p " + ref + " " + our + " " + mix);
    CHECK(tally, gnu_reference_dll(ref, lib, main_o));
    const std::string log = g_dir + "/ai-link.txt";
    const int dll = sh("x86_64-w64-mingw32-gcc -B" + drv + " -shared -o " + our + "/okdll.dll " + lib + " " + src("dll_lib.def") +
                       " -Wl,--out-implib," + our + "/libokdll.a >" + log + " 2>&1");
    CHECK(tally, dll == 0);
    const int exe = sh("x86_64-w64-mingw32-gcc -B" + drv + " -o " + our + "/main.exe " + main_o + " " + our +
                       "/libokdll.a -Wl,--verbose >>" + log + " 2>&1");
    CHECK(tally, exe == 0);
    // okay-link's EXE against GNU ld's DLL and import library (GNU's long form, where the variable is a DATA member).
    sh("cp " + ref + "/okdll.dll " + mix + "/");
    const int mixed = sh("x86_64-w64-mingw32-gcc -B" + drv + " -o " + mix + "/main.exe " + main_o + " " + ref +
                         "/libokdll.a >>" + log + " 2>&1");
    CHECK(tally, mixed == 0);
    const std::string trace = slurp(log);
    CHECK(tally, has(trace, "auto-import dll_counter through __imp_dll_counter"));
    if (dll != 0 || exe != 0 || mixed != 0) {
        std::fprintf(stderr, "  %s\n", trace.c_str());
        return;
    }
    CHECK(tally, has(capture(pedump_tool() + " " + our + "/main.exe"), "import okdll.dll!dll_counter"));
    CHECK(tally, has(capture(pedump_tool() + " " + our + "/okdll.dll"), "export dll_plus"));
    for (const char* runner : {"wine", "own"}) {
        const RunResult a = run_on(runner, ref, "main.exe");
        const RunResult b = run_on(runner, our, "main.exe");
        const RunResult c = run_on(runner, mix, "main.exe");
        CHECK(tally, a.code == 42 && b.code == 42 && c.code == 42);
        CHECK(tally, a.output == b.output && a.output == c.output);
        std::printf("  auto-import under %s: GNU ld exit %d, okay-link exit %d (with GNU's DLL %d), output %s\n",
                    std::string(runner) == "wine" ? "Wine" : "okay-winrun", a.code, b.code, c.code,
                    a.output == b.output && a.output == c.output ? "same" : "DIFFERENT");
        if (a.output != b.output || a.output != c.output)
            std::fprintf(stderr, "  GNU ld:\n%s\n  okay-link:\n%s\n  mixed:\n%s\n", a.output.c_str(), b.output.c_str(), c.output.c_str());
    }
    // --disable-auto-import: the same use is an undefined symbol.
    const int refused = sh("x86_64-w64-mingw32-gcc -B" + drv + " -o " + our + "/no.exe " + main_o + " " + our +
                           "/libokdll.a -Wl,--disable-auto-import >" + log + " 2>&1");
    CHECK(tally, refused != 0 && has(slurp(log), "undefined symbol dll_counter"));
}

// Resources from windres objects: version information, an icon and a manifest in one, an RCDATA and a string table in
// another; the merged tree is read back by the program (Wine) and compared resource by resource with GNU ld's image.
void test_resources(Tally& tally) {
    std::printf("resources\n");
    const std::string main_o = g_dir + "/rs_main.o", ver = g_dir + "/rs_version.o", extra = g_dir + "/rs_extra.o";
    if (!compile_mingw(tally, "rsrc_main.c", main_o)) return;
    const int rc1 = sh("x86_64-w64-mingw32-windres -I " + g_root + "/launcher -I " + g_root + "/cmake " + src("rsrc_version.rc") +
                       " -O coff -o " + ver);
    const int rc2 = sh("x86_64-w64-mingw32-windres " + src("rsrc_extra.rc") + " -O coff -o " + extra);
    CHECK(tally, rc1 == 0 && rc2 == 0);
    if (rc1 != 0 || rc2 != 0) return;
    // Read back from the objects: version (16), manifest (24), the icon (3) and its group (14), RCDATA (10), strings (6).
    std::string error;
    const std::vector<uint8_t> bytes = okayms::read_file(ver, &error);
    const auto object = okayms::read_coff(bytes.data(), bytes.size());
    CHECK(tally, object.ok());
    if (object.ok()) {
        const auto leaves = okayms::read_object_resources(object.value);
        CHECK(tally, leaves.ok());
        std::string types;
        for (const auto& leaf : leaves.value) types += okayms::resource_id_text(leaf.type) + " ";
        CHECK(tally, has(types, "#16 ") && has(types, "#24 ") && has(types, "#14 ") && has(types, "#3 "));
    }
    const std::string objs = " " + main_o + " " + ver + " " + extra;
    CHECK(tally, sh("x86_64-w64-mingw32-gcc -o " + g_dir + "/rs-ref.exe" + objs) == 0);
    const std::string log = g_dir + "/rs-link.txt";
    const int ours = sh("x86_64-w64-mingw32-gcc -B" + driver_dir() + " -o " + g_dir + "/rs-our.exe" + objs + " >" + log + " 2>&1");
    CHECK(tally, ours == 0);
    if (ours != 0) {
        std::fprintf(stderr, "  %s\n", slurp(log).c_str());
        return;
    }
    const std::string facts = capture(pedump_tool() + " " + g_dir + "/rs-our.exe");
    CHECK(tally, has(facts, "resource #16 #1 #1033") && has(facts, "resource #24 #1 #1033") && has(facts, "resource #10 OKAYDATA"));
    const std::string compared = capture(pedump_tool() + " --compare " + g_dir + "/rs-ref.exe " + g_dir + "/rs-our.exe");
    CHECK(tally, has(compared, "facts agree"));
    if (!has(compared, "facts agree")) std::fprintf(stderr, "  %s\n", compared.c_str());
    for (const char* runner : {"wine", "own"}) {  // okay-winrun reads resources since round 2 (kernel32_resources.cpp)
        const RunResult a = run_on(runner, g_dir, "rs-ref.exe");
        const RunResult b = run_on(runner, g_dir, "rs-our.exe");
        CHECK(tally, a.code == 3 && b.code == 3 && a.output == b.output && has(b.output, "file 1.2.3") && has(b.output, "OkayLink string"));
        std::printf("  resources under %s: GNU ld exit %d, okay-link exit %d, output %s\n",
                    std::string(runner) == "wine" ? "Wine" : "okay-winrun", a.code, b.code, a.output == b.output ? "same" : "DIFFERENT");
    }
    // The same leaf in two objects: the first is kept, with a warning naming both.
    std::string warnings;
    okayms::ResourceLeaf leaf;
    leaf.type.id = 10;
    leaf.name.id = 5;
    leaf.language.id = 1033;
    leaf.data = {1, 2, 3};
    leaf.origin = "first.o";
    okayms::ResourceLeaf again = leaf;
    again.data = {9};
    again.origin = "second.o";
    const okayms::ObjectFile merged = okayms::build_resource_object({leaf, again}, &warnings);
    CHECK(tally, has(warnings, "duplicate resource type #10") && has(warnings, "second.o") && has(warnings, "first.o"));
    const auto back = okayms::read_object_resources(merged);
    CHECK(tally, back.ok() && back.value.size() == 1 && back.value[0].data == std::vector<uint8_t>({1, 2, 3}));
}


// ---- Round 3 ----

// --allow-multiple-definition. 1: synthetic objects: b.obj has its own pick and refers to it by name (as cl.exe's
// objects do); the first definition (a.obj's) must be the one used. 2: MinGW objects through g++: main.o, an archive
// whose member defines pick and value, then another object that defines them again; GNU ld loads the member at the
// archive's place, so its definitions are the first (exit 127 under GNU ld).
void test_multiple_definition(Tally& tally) {
    std::printf("multiple_definition\n");
    ObjectFile a;
    a.origin = "a.obj";
    a.sections.push_back(code_section({0xB8, 0x01, 0, 0, 0, 0xC3}));
    a.symbols.push_back(make_symbol("pick", 1, okayms::kClassExternal));
    ObjectFile b;
    b.origin = "b.obj";
    b.sections.push_back(code_section({0xB8, 0x02, 0, 0, 0, 0xC3}));
    Section data;
    data.name = ".data";
    data.data = {0, 0, 0, 0, 0, 0, 0, 0, 0xDE, 0xAD, 0xBE, 0xEF, 0x13, 0x57, 0x9B, 0xDF};
    data.characteristics = okayms::kScnCntInitData | okayms::kScnMemRead | okayms::kScnMemWrite | okayms::kScnAlign8;
    Relocation r;
    r.offset = 0;
    r.symbol = 0;  // pick, b.obj's own
    r.type = okayms::kRelAmd64Addr64;
    data.relocations.push_back(r);
    b.sections.push_back(data);
    b.symbols.push_back(make_symbol("pick", 1, okayms::kClassExternal));
    b.symbols.push_back(make_symbol("entry", 1, okayms::kClassExternal));
    auto refused = okayms::link_executable({a, b}, {});
    CHECK(tally, !refused.ok() && has(refused.error, "duplicate symbol pick"));
    okayms::LinkOptions options;
    options.allow_multiple_definitions = true;
    std::string map;
    auto linked = okayms::link_executable({a, b}, options, &map);
    CHECK(tally, linked.ok());
    if (linked.ok()) {
        const std::vector<uint8_t> marker = {0xDE, 0xAD, 0xBE, 0xEF, 0x13, 0x57, 0x9B, 0xDF};
        uint64_t va = 0;
        for (size_t i = 8; i + marker.size() <= linked.value.size(); ++i)
            if (std::equal(marker.begin(), marker.end(), linked.value.begin() + static_cast<long>(i))) {
                for (int k = 7; k >= 0; --k) va = (va << 8) | linked.value[i - 8 + static_cast<size_t>(k)];
                break;
            }
        const size_t at = map.find("public pick ");
        const uint64_t first = at == std::string::npos ? 0 : std::strtoull(map.c_str() + at + 12, nullptr, 16);
        CHECK(tally, first != 0 && va == 0x140000000ULL + first);
        std::printf("  b.obj's use of pick by name: 0x%llx, the first definition (a.obj): 0x%llx\n",
                    static_cast<unsigned long long>(va), static_cast<unsigned long long>(0x140000000ULL + first));
    }
    // 2: through g++, in GNU ld's command-line order.
    const std::string ma = g_dir + "/muldef_a.o", mb = g_dir + "/muldef_b.o", mm = g_dir + "/muldef_main.o";
    if (!compile_mingw(tally, "muldef_a.c", ma) || !compile_mingw(tally, "muldef_b.c", mb) ||
        !compile_mingw(tally, "muldef_main.c", mm))
        return;
    const std::string lib = g_dir + "/libmuldef_a.a";
    CHECK(tally, sh("rm -f " + lib + " && x86_64-w64-mingw32-ar rcs " + lib + " " + ma) == 0);
    const std::string inputs = " " + mm + " " + lib + " " + mb + " -Wl,--allow-multiple-definition";
    CHECK(tally, sh("x86_64-w64-mingw32-gcc -o " + g_dir + "/muldef-ref.exe" + inputs) == 0);
    const std::string log = g_dir + "/muldef-link.txt";
    const int ours = sh("x86_64-w64-mingw32-gcc -B" + driver_dir() + " -o " + g_dir + "/muldef-our.exe" + inputs + " >" + log + " 2>&1");
    CHECK(tally, ours == 0);
    if (ours != 0) {
        std::fprintf(stderr, "  %s\n", slurp(log).c_str());
        return;
    }
    compare_runs(tally, "--allow-multiple-definition", g_dir, "muldef-ref.exe", "muldef-our.exe", 127);
}

// /DELAYLOAD: okdll.dll (GNU ld's DLL of dll_lib.c) is loaded on the first call. okay-link's program uses an okay-lib
// import library (short form) and /DELAYLOAD:okdll.dll; MinGW's libmingwex supplies __delayLoadHelper2. GNU ld's program
// uses dlltool's delay-import library for the same .def. Both must print the same and exit 48; okay-pedump must list the
// two functions as delay imports and not as ordinary imports. A data import of a delay-loaded DLL is refused.
void test_delay_load(Tally& tally) {
    std::printf("delay_load\n");
    const std::string lib = g_dir + "/dl_lib.o", main_o = g_dir + "/dl_main.o", dir = g_dir + "/delay";
    if (!compile_mingw(tally, "dll_lib.c", lib) || !compile_mingw(tally, "delay_main.c", main_o)) return;
    sh("rm -rf " + dir + " && mkdir -p " + dir);
    CHECK(tally, sh("x86_64-w64-mingw32-gcc -shared -o " + dir + "/okdll.dll " + lib + " " + src("dll_lib.def")) == 0);
    const std::string def_text = "LIBRARY okdll.dll\nEXPORTS\n dll_twice\n dll_plus\n dll_counter DATA\n";
    std::string error;
    CHECK(tally, okayms::write_file(dir + "/delay.def", std::vector<uint8_t>(def_text.begin(), def_text.end()), &error));
    const auto def = okayms::parse_def(def_text);
    CHECK(tally, def.ok());
    if (!def.ok()) return;
    const auto archive = okayms::make_import_library(def.value);
    const auto bytes = archive.ok() ? okayms::write_archive(archive.value) : okayms::Result<std::vector<uint8_t>>::fail("no archive");
    CHECK(tally, bytes.ok() && okayms::write_file(dir + "/okdll.lib", bytes.value, &error));
    CHECK(tally, sh("cd " + dir + " && x86_64-w64-mingw32-dlltool --input-def delay.def --output-delaylib libokdll-delay.a "
                    "--dllname okdll.dll && x86_64-w64-mingw32-gcc -o ref.exe " + main_o + " libokdll-delay.a") == 0);
    const std::string c_libs = mingw_c_libs();
    const std::string log = dir + "/link.txt";
    const int ours = sh(link_tool() + " /DELAYLOAD:OKDLL.dll /VERBOSE /OUT:" + dir + "/our.exe " + mingw_file("crt2.o") + " " +
                        mingw_file("crtbegin.o") + " " + main_o + " " + dir + "/okdll.lib" + c_libs + " " + mingw_file("crtend.o") +
                        " >" + log + " 2>&1");
    CHECK(tally, ours == 0);
    const std::string trace = slurp(log);
    CHECK(tally, has(trace, "for __delayLoadHelper2, referenced by /DELAYLOAD:okdll.dll"));
    if (ours != 0) {
        std::fprintf(stderr, "  %s\n", trace.c_str());
        return;
    }
    const std::string facts = capture(pedump_tool() + " " + dir + "/our.exe");
    CHECK(tally, has(facts, "delay-import okdll.dll!dll_twice") && has(facts, "delay-import okdll.dll!dll_plus"));
    CHECK(tally, !has(facts, "\nimport okdll.dll!"));
    // GNU ld leaves data directory 13 empty (dlltool's delay-import objects work without it): the delay imports are
    // notes in the comparison, everything else must agree.
    const std::string compared = capture(pedump_tool() + " --compare " + dir + "/ref.exe " + dir + "/our.exe");
    CHECK(tally, has(compared, "facts agree") && has(compared, "note: extra delay-import okdll.dll!dll_twice"));
    for (const char* runner : {"wine", "own"}) {
        const RunResult a = run_on(runner, dir, "ref.exe");
        const RunResult b = run_on(runner, dir, "our.exe");
        if (std::string(runner) == "own" && a.code == 127) {
            std::printf("  okay-winrun cannot run the GNU ld delay-load program (exit 127: a missing function); skipped\n");
            continue;
        }
        CHECK(tally, a.code == 48 && b.code == 48 && a.output == b.output);
        CHECK(tally, has(b.output, "before: not loaded, after: loaded, 42 2 4"));
        std::printf("  delay-load under %s: GNU ld exit %d, okay-link exit %d, output %s\n",
                    std::string(runner) == "wine" ? "Wine" : "okay-winrun", a.code, b.code, a.output == b.output ? "same" : "DIFFERENT");
        if (a.output != b.output) std::fprintf(stderr, "  GNU ld:\n%s\n  okay-link:\n%s\n", a.output.c_str(), b.output.c_str());
    }
    // A variable cannot be delay-loaded (its address would be the load thunk's).
    okayms::Archive implib = archive.value;
    implib.path = "okdll.lib";
    ObjectFile user = caller_object("user.obj", "__imp_dll_counter");
    okayms::LinkOptions options;
    options.delay_load = {"okdll.dll"};
    auto refused = okayms::link_with_libraries({user}, {implib}, options);
    CHECK(tally, !refused.ok() && has(refused.error, "cannot delay-load okdll.dll") && has(refused.error, "dll_counter"));
    // A /DELAYLOAD DLL nothing imports is a warning (link.exe's LNK4199).
    okayms::LinkOptions unused;
    unused.delay_load = {"nothing.dll"};
    std::string warnings;
    unused.warnings = &warnings;
    ObjectFile plain;
    plain.sections.push_back(code_section({0xC3}));
    plain.symbols.push_back(make_symbol("entry", 1, okayms::kClassExternal));
    CHECK(tally, okayms::link_with_libraries({plain}, {}, unused).ok() && has(warnings, "/DELAYLOAD:nothing.dll ignored"));
}

// An unresolved weak function called with REL32 (libstdc++'s tzdb.o: `if (zoneinfo_dir_override) zoneinfo_dir_override()`,
// linked when all of libstdc++ is, --whole-archive): the weak symbol's default is the absolute 0, which a REL32 from the
// image cannot reach. GNU ld writes the low 32 bits and links; okay-link refused with "REL32 relocation does not fit"
// (round 3). Now the same low bits are written.
void test_weak_undefined_call(Tally& tally) {
    std::printf("weak_undefined_call\n");
    ObjectFile object;
    object.origin = "weakcall.o";
    Section text = code_section({0xE8, 0, 0, 0, 0, 0xC3});
    Relocation r;
    r.offset = 1;
    r.symbol = 2;  // the weak external
    r.type = okayms::kRelAmd64Rel32;
    text.relocations.push_back(r);
    object.sections.push_back(text);
    object.symbols.push_back(make_symbol("entry", 1, okayms::kClassExternal));
    object.symbols.push_back(make_symbol(".weak.maybe.entry", okayms::kSectionAbsolute, okayms::kClassExternal));
    Symbol weak = make_symbol("maybe", 0, okayms::kClassWeakExternal);
    weak.aux.assign(18, 0);
    weak.aux[0] = 1;  // the default: .weak.maybe.entry
    weak.aux[4] = 2;
    object.symbols.push_back(weak);
    auto linked = okayms::link_executable({object}, {});
    CHECK(tally, linked.ok());
    if (!linked.ok()) {
        std::fprintf(stderr, "  %s\n", linked.error.c_str());
        return;
    }
    // .text at RVA 0x1000: the field is 0 - (0x140001001 + 4), low 32 bits 0xBFFFEFFB.
    CHECK(tally, image_contains(linked.value, {0xE8, 0xFB, 0xEF, 0xFF, 0xBF, 0xC3}));
}

// Round 4: what the link.exe comparison job (GitHub Actions job 145554747491) showed on real Windows. Every program
// okay-link wrote from MSVC objects was refused with "%1 is not a valid Win32 application", one link stopped with
// "ADDR32NB relocation does not fit" (the MSVC runtime's tzset.obj, `imagerel _lpdays - 4`), and a DLL was marked
// CONSOLE where link.exe marks it WINDOWS. The section layout rules ("PE Format", "Section Table": sections in
// ascending order and adjacent) are checked with `okay-pedump --check`, which Wine does not enforce.
uint32_t u32_at(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) | (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

// Where an image's section table starts (file offset) and how many 40-byte headers it has (PE Format: "COFF File
// Header", "Section Table"). The one reader of these fields for the tests below.
struct SectionTable { size_t first; uint16_t count; };
SectionTable image_section_table(const std::vector<uint8_t>& image) {
    const uint32_t pe = u32_at(image.data() + 0x3C);
    const uint16_t count = static_cast<uint16_t>(image[pe + 6] | (image[pe + 7] << 8));
    const uint16_t opt_size = static_cast<uint16_t>(image[pe + 20] | (image[pe + 21] << 8));
    return {pe + 24u + opt_size, count};
}

std::vector<std::string> image_section_names(const std::vector<uint8_t>& image) {
    std::vector<std::string> names;
    if (image.size() < 0x40) return names;
    const SectionTable table = image_section_table(image);
    for (uint16_t i = 0; i < table.count; ++i) {
        const size_t at = table.first + i * 40u;
        if (at + 40 > image.size()) break;
        std::string name(reinterpret_cast<const char*>(image.data() + at), 8);
        names.push_back(name.substr(0, name.find('\0')));
    }
    return names;
}

// The RVA of the image section named `name`, or 0.
uint32_t image_section_rva(const std::vector<uint8_t>& image, const std::string& name) {
    const uint32_t pe = u32_at(image.data() + 0x3C);
    const uint16_t opt_size = static_cast<uint16_t>(image[pe + 20] | (image[pe + 21] << 8));
    const std::vector<std::string> names = image_section_names(image);
    for (size_t i = 0; i < names.size(); ++i)
        if (names[i] == name) return u32_at(image.data() + pe + 24u + opt_size + i * 40u + 12u);
    return 0;
}

void test_windows_loader_rules(Tally& tally) {
    std::printf("windows_loader_rules\n");
    // entry: lea rax, [rip + marker]; mov eax, [rcx + imagerel table - 4]; ret
    ObjectFile object;
    object.origin = "loader.obj";
    Section text = code_section({0x48, 0x8D, 0x05, 0, 0, 0, 0, 0x8B, 0x81, 0xFC, 0xFF, 0xFF, 0xFF, 0xC3});
    Relocation lea;
    lea.offset = 3;
    lea.symbol = 1;  // marker
    lea.type = okayms::kRelAmd64Rel32;
    Relocation rva;
    rva.offset = 9;
    rva.symbol = 2;  // table
    rva.type = okayms::kRelAmd64Addr32Nb;
    text.relocations = {lea, rva};
    object.sections.push_back(text);
    // Two sections with no bytes and no size (an empty initialised one and an empty uninitialised one): before round 4
    // each got a section header with VirtualSize 0 and a page of addresses, so the next section was not adjacent.
    Section empty;
    empty.name = ".empty";
    empty.characteristics = okayms::kScnCntInitData | okayms::kScnMemRead | okayms::kScnAlign8;
    object.sections.push_back(empty);
    Section empty_bss;
    empty_bss.name = ".bss2";
    empty_bss.characteristics = okayms::kScnCntUninitData | okayms::kScnMemRead | okayms::kScnMemWrite | okayms::kScnAlign8;
    object.sections.push_back(empty_bss);
    Section table;
    table.name = ".rdata";
    table.data = {1, 0, 0, 0, 2, 0, 0, 0, 3, 0, 0, 0, 4, 0, 0, 0};
    table.characteristics = okayms::kScnCntInitData | okayms::kScnMemRead | okayms::kScnAlign8;
    object.sections.push_back(table);
    // IMAGE_SCN_LNK_INFO without LNK_REMOVE (MSVC's .voltbl): linker information, not copied into the image.
    Section info;
    info.name = ".voltbl";
    info.data = {0x11, 0x22, 0x33, 0x44};
    info.characteristics = okayms::kScnLnkInfo | okayms::kScnAlign1;
    object.sections.push_back(info);
    Section data;
    data.name = ".data";
    data.data = {9, 9, 9, 9, 9, 9, 9, 9};
    data.characteristics = okayms::kScnCntInitData | okayms::kScnMemRead | okayms::kScnMemWrite | okayms::kScnAlign8;
    object.sections.push_back(data);
    object.symbols.push_back(make_symbol("entry", 1, okayms::kClassExternal));
    object.symbols.push_back(make_symbol("marker", 2, okayms::kClassExternal));
    object.symbols.push_back(make_symbol("table", 4, okayms::kClassExternal));
    auto linked = okayms::link_executable({object}, {});
    CHECK(tally, linked.ok());
    if (!linked.ok()) {
        std::fprintf(stderr, "  %s\n", linked.error.c_str());
        return;
    }
    const std::vector<uint8_t>& image = linked.value;
    const std::vector<std::string> names = image_section_names(image);
    bool any_empty_named = false;
    for (const std::string& n : names) any_empty_named = any_empty_named || n == ".empty" || n == ".bss2" || n == ".voltbl";
    CHECK(tally, !any_empty_named && names.size() >= 3 && names[0] == ".text" && names[1] == ".rdata");
    CHECK(tally, !image_contains(image, {0x11, 0x22, 0x33, 0x44}));
    // The ADDR32NB field: table's RVA plus the addend -4 (0xFFFFFFFC read as signed).
    const uint32_t rdata = image_section_rva(image, ".rdata");
    const uint32_t want = rdata - 4u;
    CHECK(tally, rdata != 0 && image_contains(image, {0x8B, 0x81, static_cast<uint8_t>(want), static_cast<uint8_t>(want >> 8),
                                                      static_cast<uint8_t>(want >> 16), static_cast<uint8_t>(want >> 24), 0xC3}));
    // marker (in the empty section) is where that section would have started: the start of .rdata.
    const uint32_t disp = rdata - (0x1000u + 7u);
    CHECK(tally, image_contains(image, {0x48, 0x8D, 0x05, static_cast<uint8_t>(disp), static_cast<uint8_t>(disp >> 8),
                                        static_cast<uint8_t>(disp >> 16), static_cast<uint8_t>(disp >> 24)}));
    std::string error;
    const std::string path = g_dir + "/loader.exe";
    CHECK(tally, okayms::write_file(path, image, &error));
    const std::string checked = capture(pedump_tool() + " --check " + path);
    CHECK(tally, has(checked, "layout ok"));
    std::printf("  empty sections and LNK_INFO left out, ADDR32NB addend -4: %s\n", checked.c_str());

    // An ADDR32NB whose result is below 0 does not fit (the addend -0x80000000 with a small RVA).
    ObjectFile below = object;
    below.sections[0].data[9] = 0;
    below.sections[0].data[10] = 0;
    below.sections[0].data[11] = 0;
    below.sections[0].data[12] = 0x80;
    auto refused = okayms::link_executable({below}, {});
    CHECK(tally, !refused.ok() && has(refused.error, "ADDR32NB relocation does not fit: symbol table"));

    // The checker itself finds an empty section that is not adjacent (the image as it was before round 4).
    std::vector<uint8_t> broken = image;
    const uint32_t pe = u32_at(broken.data() + 0x3C);
    const uint16_t opt_size = static_cast<uint16_t>(broken[pe + 20] | (broken[pe + 21] << 8));
    const size_t second = pe + 24u + opt_size + 40u;
    for (int i = 8; i < 12; ++i) broken[second + i] = 0;  // the second section's VirtualSize
    for (int i = 16; i < 20; ++i) broken[second + i] = 0;  // and its SizeOfRawData
    CHECK(tally, okayms::write_file(path, broken, &error));
    const std::string bad = capture(pedump_tool() + " --check " + path);
    CHECK(tally, has(bad, "empty (VirtualSize and SizeOfRawData are 0)") && has(bad, "is not adjacent") && has(bad, "layout BAD"));

    // A DLL linked with no /SUBSYSTEM is marked WINDOWS (2), as link.exe marks it; /SUBSYSTEM:CONSOLE still gives 3.
    ObjectFile dll_object;
    dll_object.origin = "dllpart.obj";
    dll_object.sections.push_back(code_section({0xB8, 7, 0, 0, 0, 0xC3}));
    dll_object.symbols.push_back(make_symbol("seven", 1, okayms::kClassExternal));
    auto coff = okayms::write_coff(dll_object);
    CHECK(tally, coff.ok());
    if (!coff.ok()) return;
    const std::string obj_path = g_dir + "/dllpart.obj";
    CHECK(tally, okayms::write_file(obj_path, coff.value, &error));
    CHECK(tally, sh(link_tool() + " /DLL /NOENTRY /EXPORT:seven /OUT:" + g_dir + "/sub2.dll " + obj_path) == 0);
    CHECK(tally, sh(link_tool() + " /DLL /NOENTRY /SUBSYSTEM:CONSOLE /EXPORT:seven /OUT:" + g_dir + "/sub3.dll " + obj_path) == 0);
    const std::string sub2 = capture(pedump_tool() + " " + g_dir + "/sub2.dll");
    const std::string sub3 = capture(pedump_tool() + " " + g_dir + "/sub3.dll");
    CHECK(tally, has(sub2, "subsystem 2") && has(sub2, "export seven"));
    CHECK(tally, has(sub3, "subsystem 3"));
    CHECK(tally, has(capture(pedump_tool() + " --check " + g_dir + "/sub2.dll"), "layout ok"));
}

// Thread-local storage laid out the way the MSVC C runtime expects (the "thread_local" case of the link.exe comparison
// job: okay-link's program printed "thread 7143530 main 0 100" where link.exe's printed "thread 109 main 3 100").
// The runtime's tlssup.obj puts `_tls_start` in ".tls" and `_tls_end` in ".tls$ZZZ", and its `_tls_used` directory
// names both; cl puts each thread_local in ".tls$" and reaches it with a SECREL relocation (its offset from the start of
// the image section .tls). "PE Format", "Grouped Sections (Object Only)": the contributions are ordered by their full
// names, so ".tls" (no '$') comes before ".tls$" (a '$' with nothing after it), even when the object holding ".tls$" is
// given first. Before the fix both had the empty key, object order won, and the variables were placed before
// `_tls_start`: outside the template the loader copies for each thread.
uint64_t u64_at(const uint8_t* p) { return static_cast<uint64_t>(u32_at(p)) | (static_cast<uint64_t>(u32_at(p + 4)) << 32); }

// The file offset of an RVA, or 0 when no section's raw data holds it.
size_t image_rva_offset(const std::vector<uint8_t>& image, uint32_t rva) {
    const SectionTable table = image_section_table(image);
    for (uint16_t i = 0; i < table.count; ++i) {
        const uint8_t* h = image.data() + table.first + i * 40u;
        const uint32_t va = u32_at(h + 12), raw_size = u32_at(h + 16), raw_at = u32_at(h + 20);
        if (rva >= va && rva < va + raw_size) return raw_at + (rva - va);
    }
    return 0;
}

void test_msvc_tls_layout(Tally& tally) {
    std::printf("msvc_tls_layout\n");
    constexpr uint32_t kAlign4 = 0x00300000;
    const uint32_t data_flags = okayms::kScnCntInitData | okayms::kScnMemRead | okayms::kScnMemWrite;
    // The user's object, first: entry: mov eax, [rcx + secrel counter]; ret. `counter` is a thread_local holding 3.
    ObjectFile user;
    user.origin = "tls.obj";
    Section text = code_section({0x8B, 0x81, 0, 0, 0, 0, 0xC3});
    Relocation secrel;
    secrel.offset = 2;
    secrel.symbol = 1;  // counter
    secrel.type = okayms::kRelAmd64Secrel;
    text.relocations.push_back(secrel);
    user.sections.push_back(text);
    Section vars;
    vars.name = ".tls$";
    vars.data = {3, 0, 0, 0};
    vars.characteristics = data_flags | kAlign4;
    user.sections.push_back(vars);
    user.symbols.push_back(make_symbol("entry", 1, okayms::kClassExternal));
    user.symbols.push_back(make_symbol("counter", 2, okayms::kClassExternal));
    user.symbols.push_back(make_symbol("_tls_used", 0, okayms::kClassExternal));  // what pulls tlssup in

    // The runtime's object, second: _tls_start (".tls"), _tls_end (".tls$ZZZ"), _tls_index, the callback list and
    // _tls_used, the IMAGE_TLS_DIRECTORY64 {Start, End, AddressOfIndex, AddressOfCallBacks, SizeOfZeroFill, Flags}.
    ObjectFile sup;
    sup.origin = "tlssup.obj";
    Section start;
    start.name = ".tls";
    start.data = {0xA1};
    start.characteristics = data_flags | okayms::kScnAlign8;
    Section end;
    end.name = ".tls$ZZZ";
    end.data = {0xB2};
    end.characteristics = data_flags | okayms::kScnAlign8;
    Section index;
    index.name = ".data";
    index.data.assign(8, 0);
    index.characteristics = data_flags | okayms::kScnAlign8;
    Section callbacks;
    callbacks.name = ".CRT$XLA";
    callbacks.data.assign(8, 0);
    callbacks.characteristics = okayms::kScnCntInitData | okayms::kScnMemRead | okayms::kScnAlign8;
    Section dir;
    dir.name = ".rdata$T";
    dir.data.assign(40, 0);
    dir.characteristics = okayms::kScnCntInitData | okayms::kScnMemRead | okayms::kScnAlign8;
    for (uint32_t i = 0; i < 4; ++i) {
        Relocation r;
        r.offset = i * 8;
        r.symbol = i;  // _tls_start, _tls_end, _tls_index, __xl_a
        r.type = okayms::kRelAmd64Addr64;
        dir.relocations.push_back(r);
    }
    sup.sections = {start, end, index, callbacks, dir};
    sup.symbols.push_back(make_symbol("_tls_start", 1, okayms::kClassExternal));
    sup.symbols.push_back(make_symbol("_tls_end", 2, okayms::kClassExternal));
    sup.symbols.push_back(make_symbol("_tls_index", 3, okayms::kClassExternal));
    sup.symbols.push_back(make_symbol("__xl_a", 4, okayms::kClassExternal));
    sup.symbols.push_back(make_symbol("_tls_used", 5, okayms::kClassExternal));

    auto linked = okayms::link_executable({user, sup}, {});
    CHECK(tally, linked.ok());
    if (!linked.ok()) {
        std::fprintf(stderr, "  %s\n", linked.error.c_str());
        return;
    }
    const std::vector<uint8_t>& image = linked.value;
    const uint32_t pe = u32_at(image.data() + 0x3C);
    const uint64_t base = u64_at(image.data() + pe + 24 + 24);
    const uint32_t tls_rva = image_section_rva(image, ".tls");
    const uint32_t dir_rva = u32_at(image.data() + pe + 24 + 112 + 9 * 8);  // data directory 9: TLS
    const size_t dir_at = image_rva_offset(image, dir_rva);
    const size_t tls_at = image_rva_offset(image, tls_rva);
    CHECK(tally, tls_rva != 0 && dir_rva != 0 && dir_at != 0 && tls_at != 0);
    if (tls_rva == 0 || dir_at == 0 || tls_at == 0) return;
    const uint64_t start_va = u64_at(image.data() + dir_at), end_va = u64_at(image.data() + dir_at + 8);
    // ".tls" first: _tls_start is the start of the image section, so the template the loader copies starts there.
    CHECK(tally, start_va == base + tls_rva && image[tls_at] == 0xA1);
    // The SECREL field: counter's offset in .tls, after _tls_start and inside the template, holding 3.
    size_t code_at = 0;
    for (size_t i = 0; i + 7 <= image.size(); ++i)
        if (image[i] == 0x8B && image[i + 1] == 0x81 && image[i + 6] == 0xC3) code_at = i;
    CHECK(tally, code_at != 0);
    const uint32_t secrel_value = code_at != 0 ? u32_at(image.data() + code_at + 2) : 0;
    CHECK(tally, secrel_value == 4);
    CHECK(tally, start_va + secrel_value + 4 <= end_va && image[tls_at + secrel_value] == 3);
    // _tls_end (".tls$ZZZ") is last: the end address is past the variables.
    CHECK(tally, image[tls_at + (end_va - start_va)] == 0xB2);
    std::string error;
    const std::string path = g_dir + "/msvc-tls.exe";
    CHECK(tally, okayms::write_file(path, image, &error));
    const std::string checked = capture(pedump_tool() + " --check " + path);
    CHECK(tally, has(checked, "layout ok"));
    std::printf("  .tls before .tls$: start %s, counter at .tls+%u, %s\n", start_va == base + tls_rva ? "at _tls_start" : "WRONG",
                secrel_value, checked.c_str());
}

// Debug information (round 3): the program compiled with -gdwarf-4 asks dbghelp for its own functions' names and lines
// (as the engine's crash handler does). Linked through g++ by GNU ld and by okay-link (DWARF sections kept, COFF symbol
// table written), both must print the same; with -s both lose the names. Wine only (okay-winrun has no dbghelp).
void test_debug_info(Tally& tally) {
    std::printf("debug_info\n");
    const std::string object = g_dir + "/dwarf_main.o";
    if (!compile_mingw(tally, "dwarf_main.c", object, "-gdwarf-4")) return;
    const std::string drv = driver_dir();
    for (const std::string& strip : {std::string(), std::string(" -s")}) {
        const std::string ref = "dwarf-ref" + std::string(strip.empty() ? "" : "-s") + ".exe";
        const std::string our = "dwarf-our" + std::string(strip.empty() ? "" : "-s") + ".exe";
        CHECK(tally, sh("x86_64-w64-mingw32-gcc" + strip + " -o " + g_dir + "/" + ref + " " + object + " -ldbghelp") == 0);
        const std::string log = g_dir + "/dwarf-link.txt";
        const int rc = sh("x86_64-w64-mingw32-gcc -B" + drv + strip + " -o " + g_dir + "/" + our + " " + object + " -ldbghelp >" +
                          log + " 2>&1");
        CHECK(tally, rc == 0);
        if (rc != 0) {
            std::fprintf(stderr, "  %s\n", slurp(log).c_str());
            return;
        }
        const RunResult a = run_on("wine", g_dir, ref);
        const RunResult b = run_on("wine", g_dir, our);
        CHECK(tally, a.code == 7 && b.code == 7 && a.output == b.output);
        if (strip.empty()) {
            CHECK(tally, has(b.output, "deep_function: deep_function at dwarf_main.c:12"));
            CHECK(tally, has(b.output, "main: main at dwarf_main.c:38"));
            const std::string sections = capture("x86_64-w64-mingw32-objdump -h " + g_dir + "/" + our);
            CHECK(tally, has(sections, ".debug_info") && has(sections, ".debug_line"));
        } else {
            CHECK(tally, has(b.output, "(no name)"));
        }
        std::printf("  dbghelp names%s under Wine: GNU ld exit %d, okay-link exit %d, output %s\n", strip.c_str(), a.code, b.code,
                    a.output == b.output ? "same" : "DIFFERENT");
        if (a.output != b.output) std::fprintf(stderr, "  GNU ld:\n%s\n  okay-link:\n%s\n", a.output.c_str(), b.output.c_str());
    }
    // C++ with -g: GCC writes the DWARF of each inline function as a COMDAT ".debug_frame$<function>"; every piece goes
    // into the one image section ".debug_frame" (round 3: the editor got thousands of image sections, and Wine refused
    // to start it). The program still runs like GNU ld's.
    const std::string cxx = g_dir + "/dwarf_eh.o";
    if (!compile_mingw(tally, "eh.cpp", cxx, "-g")) return;
    CHECK(tally, has(capture("x86_64-w64-mingw32-objdump -h " + cxx), ".debug_frame$"));
    CHECK(tally, sh("x86_64-w64-mingw32-g++ -static -o " + g_dir + "/dwarf-eh-ref.exe " + cxx) == 0);
    CHECK(tally, sh("x86_64-w64-mingw32-g++ -B" + drv + " -static -o " + g_dir + "/dwarf-eh-our.exe " + cxx) == 0);
    const std::string sections = capture("x86_64-w64-mingw32-objdump -h " + g_dir + "/dwarf-eh-our.exe");
    CHECK(tally, has(sections, ".debug_frame") && !has(sections, ".debug_frame$") && !has(sections, ".debug_info$"));
    compare_runs(tally, "C++ with -g", g_dir, "dwarf-eh-ref.exe", "dwarf-eh-our.exe", 22);
}

}  // namespace

int main(int argc, char** argv) {
    g_root = argc > 1 ? argv[1] : ".";
    g_dir = "/tmp/okayms-okaylink-" + std::to_string(getpid());
    sh("rm -rf " + g_dir + " && mkdir -p " + g_dir);
    Tally tally;
    test_comdat_selections(tally);
    test_diagnostics(tally);
    test_drectve(tally);
    test_def_exports(tally);
    test_gnu_command_line(tally);
    test_engine_object_forms(tally);
    test_weak_undefined_call(tally);
    test_windows_loader_rules(tally);
    test_msvc_tls_layout(tally);
    int tests = 9;
    if (sh("command -v x86_64-w64-mingw32-g++ >/dev/null && command -v x86_64-w64-mingw32-ar >/dev/null") != 0) {
        std::printf("skipping the MinGW programs: x86_64-w64-mingw32-g++ is not installed\n");
        return tally.finish(tests);
    }
    mingw_program(tally, "plain_c", {"plain.c"}, 45);
    mingw_program(tally, "cxx_exceptions", {"eh.cpp"}, 22);
    mingw_program(tally, "thread_local", {"tls.cpp"}, 9);
    mingw_program(tally, "static_ctors", {"ctors_a.cpp", "ctors_b.cpp"}, 11);
    mingw_program(tally, "weak", {"weak_a.c", "weak_b.c"}, 42);
    // The big object form (cl /bigobj; gas -mbig-obj): 32-bit section numbers and 20-byte symbol records.
    mingw_program(tally, "bigobj", {"eh.cpp"}, 22, "-Wa,-mbig-obj");
    test_mingw_static_library(tally);
    test_mingw_dll(tally);
    test_sdk_import_libraries(tally);
    tests += 9;
    test_gnu_driver(tally);
    test_auto_import(tally);
    test_resources(tally);
    tests += 3;
    test_multiple_definition(tally);
    test_delay_load(tally);
    test_debug_info(tally);
    tests += 3;
    const int rc = tally.finish(tests);
    if (rc == 0) sh("rm -rf " + g_dir);
    return rc;
}
