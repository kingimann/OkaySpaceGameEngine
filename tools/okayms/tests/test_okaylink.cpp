// OkayLink round 1 (docs/platform/okaylink.md): okay-link links real MinGW objects and libraries, and the results are
// compared with the same program linked by MinGW's own linker (GNU ld): same output and exit code, under Wine and
// under our okay-winrun. Then the link.exe-style inputs we can make here (COMDAT selections, .drectve, .def exports,
// /DLL, okay-lib import libraries for Windows SDK DLLs) and the diagnostics (undefined, duplicate, overflow,
// /VERBOSE, /MAP). MinGW's gcc, g++, ar and ld only make the test inputs and the reference programs; nothing of them
// is in OkayLink. The test programs are in tools/okayms/linkcompat/ (the link.exe comparison job uses the same ones).

#include "check.hpp"
#include "okayms/archive.hpp"
#include "okayms/coff.hpp"
#include "okayms/file_io.hpp"
#include "okayms/implib.hpp"
#include "okayms/link.hpp"

#include <cstdio>
#include <cstdlib>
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
    if (ours != 0) {
        std::fprintf(stderr, "  okay-link: %s\n", trace.c_str());
        return;
    }
    compare_runs(tally, "static library", g_dir, "lib-ref.exe", "lib-our.exe", 25);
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
    CHECK(tally, sh("x86_64-w64-mingw32-gcc -shared -o " + ref + "/okdll.dll " + lib + " " + src("dll_lib.def") +
                    " -Wl,--out-implib," + ref + "/libokdll.a && x86_64-w64-mingw32-gcc -o " + ref + "/main.exe " +
                    main_o + " " + ref + "/libokdll.a") == 0);
    std::string c_libs;
    for (const char* name : {"libmingw32.a", "libgcc.a", "libgcc_eh.a", "libmoldname.a", "libmingwex.a", "libmsvcrt.a",
                             "libkernel32.a", "libadvapi32.a", "libshell32.a", "libuser32.a"})
        c_libs += " " + mingw_file(name);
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
    int tests = 4;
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
    const int rc = tally.finish(tests);
    if (rc == 0) sh("rm -rf " + g_dir);
    return rc;
}
