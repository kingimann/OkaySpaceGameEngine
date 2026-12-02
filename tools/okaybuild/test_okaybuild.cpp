// Tests for okay-build using tiny synthetic projects under a temp dir. usage: test_okaybuild PATH_TO_okay-build
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <algorithm>
#include <sstream>
#include <string>
#include <vector>
#include <chrono>
#include <thread>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
namespace fs = std::filesystem;
using std::string;
static string gTool; static int gFail = 0, gPass = 0; static fs::path gRoot;
static void write(const string& rel, const string& txt) { fs::create_directories((gRoot / rel).parent_path()); std::ofstream(gRoot / rel, std::ios::trunc) << txt; }
static string sh(const string& args = "", int* rc = nullptr) {
    string cmd = "cd '" + gRoot.string() + "' && " + gTool + " " + args + " 2>&1"; string out; char b[4096];
    FILE* p = popen(cmd.c_str(), "r"); size_t n; while ((n = fread(b, 1, sizeof b, p)) > 0) out.append(b, n);
    int st = pclose(p); if (rc) *rc = WEXITSTATUS(st); return out;
}
static int ran(const string& out) { auto p = out.find("ran "); return p == string::npos ? -1 : atoi(out.c_str() + p + 4); }
static void check(bool c, const string& what, const string& ctx = "") { if (c) ++gPass; else { ++gFail; printf("  FAIL: %s\n%s\n", what.c_str(), ctx.c_str()); } }
// A check that cannot run on this machine (no working wine, a library that is not installed) is counted as skipped, never as
// passed, and the reason is printed. OKAYBUILD_NO_SKIP=1 counts every skip as a failure (for a machine that should run them all).
static int gSkip = 0;
static void skip(int n, const string& why) {
    if (getenv("OKAYBUILD_NO_SKIP")) { gFail += n; printf("  FAIL (%d check(s) cannot run, OKAYBUILD_NO_SKIP is set): %s\n", n, why.c_str()); return; }
    gSkip += n; printf("  SKIP (%d check(s)): %s\n", n, why.c_str());
}
static void fresh(const string& name) { gRoot = fs::temp_directory_path() / ("okaybuild_test_" + name); fs::remove_all(gRoot); fs::create_directories(gRoot); }
static void sleepMs() { std::this_thread::sleep_for(std::chrono::milliseconds(20)); }
static long long mtimeNs(const fs::path& p) { struct stat st{}; if (stat(p.c_str(), &st) != 0) return -1; return (long long)st.st_mtim.tv_sec * 1000000000ll + st.st_mtim.tv_nsec; }
static string readFile(const fs::path& p) { std::ifstream f(p); return string((std::istreambuf_iterator<char>(f)), {}); }

static void basicProject() {
    write("inc/util.h", "#pragma once\nint util();\n");
    write("src/util.cpp", "#include \"util.h\"\nint util(){return 7;}\n");
    write("src/main.cpp", "#include \"util.h\"\n#include <cstdio>\nint main(){printf(\"%d\\n\",util());return util()==7?0:1;}\n");
    write("build.okay", "target util lib\n sources = src/util.cpp\n export_include = inc\nend\ntarget app exe\n sources = src/main.cpp\n deps = util\nend\n");
}

static void testBasicAndNoop() {
    printf("test: build, run, no-op rebuild\n"); fresh("basic"); basicProject();
    int rc; string o = sh("-j2", &rc); check(rc == 0 && ran(o) == 4, "first build runs 4 steps", o);
    check(system(("'" + (gRoot / "build/app").string() + "' >/dev/null").c_str()) == 0, "built exe runs and returns 0");
    o = sh("", &rc); check(rc == 0 && ran(o) == 0, "no-op rebuild runs 0 steps", o);
    o = sh("--dry-run", &rc); check(ran(o) == 0, "dry run on clean tree runs 0", o);
}
static void testHeaderTouch() {
    printf("test: touching a header rebuilds only dependents; content hash ignores touch\n"); fresh("hdr"); basicProject();
    sh("");
    sleepMs(); fs::last_write_time(gRoot / "inc/util.h", fs::file_time_type::clock::now());
    string o = sh(); check(ran(o) == 0, "mtime-only touch rebuilds nothing", o);
    write("inc/util.h", "#pragma once\nint util();\n// changed\n");
    o = sh("--explain"); check(ran(o) == 3 || ran(o) == 2, "header edit rebuilds the two compiles (+ maybe link)", o);
    check(o.find("util.h changed") != string::npos, "explain names the header", o);
    o = sh(); check(ran(o) == 0, "then no-op again", o);
}
static void testDefine() {
    printf("test: changed define rebuilds that target only\n"); fresh("def"); basicProject(); sh("");
    write("build.okay", "target util lib\n sources = src/util.cpp\n export_include = inc\n define = FOO=1\nend\ntarget app exe\n sources = src/main.cpp\n deps = util\nend\n");
    string o = sh("--explain"); check(o.find("command line changed") != string::npos, "explain says command line changed", o);
    check(o.find("CC src/util.cpp") != string::npos && o.find("CC src/main.cpp") == string::npos, "only util.cpp recompiled", o);
}
static void testMissingHeader() {
    printf("test: missing header gives a clear error\n"); fresh("miss"); basicProject(); write("src/main.cpp", "#include \"nope.h\"\nint main(){}\n");
    int rc; string o = sh("-j1", &rc); check(rc == 1, "exit code 1", o);
    check(o.find("nope.h") != string::npos && o.find("FAILED") != string::npos, "error names header and FAILED", o);
    write("src/main.cpp", "int main(){}\n"); write("build.okay", "target app exe\n sources = src/main.cpp src/ghost.cpp\nend\n");
    o = sh("", &rc); check(rc == 2 && o.find("src/ghost.cpp") != string::npos && o.find("does not exist") != string::npos, "missing source reported at plan time", o);
    // round 17: like Ninja, a target nobody asked for may lack a source (the real tree's launcher_imgui before `okay-build fetch imgui`)
    write("build.okay", "fetch imgui\n git = https://example.invalid/imgui.git\n commit = 0123456789012345678901234567890123456789\n dir = _deps/imgui\nend\n"
          "target ui lib\n sources = _deps/imgui/imgui.cpp\nend\ntarget uiapp exe\n sources = src/main.cpp\n deps = ui\nend\ntarget app exe\n sources = src/main.cpp\nend\n");
    o = sh("-j1 app", &rc); check(rc == 0 && fs::exists(gRoot / "build/app"), "a wanted target builds although another target's fetched source is missing", o);
    o = sh("-j1 uiapp", &rc); check(rc == 2 && o.find("target 'ui': source '_deps/imgui/imgui.cpp' does not exist (it comes from fetch 'imgui'") != string::npos, "a target that needs the missing source still gets the error", o);
    o = sh("-j1", &rc); check(rc == 2 && o.find("does not exist") != string::npos, "building everything still reports it", o);
}
static void testCycle() {
    printf("test: cyclic dependency detected\n"); fresh("cyc"); write("a.cpp", "int a(){return 1;}\n");
    write("build.okay", "target a lib\n sources = a.cpp\n deps = b\nend\ntarget b lib\n sources = a.cpp\n deps = c\nend\ntarget c lib\n sources = a.cpp\n deps = a\nend\n");
    int rc; string o = sh("", &rc); check(rc == 2 && o.find("cycle") != string::npos && o.find("a -> b -> c -> a") != string::npos, "cycle path printed", o);
}
static void testLinkOrder() {
    printf("test: static library link order (a needs b needs c, deps listed backwards)\n"); fresh("order");
    write("c.cpp", "int c(){return 3;}\n"); write("b.cpp", "int c(); int b(){return c()+1;}\n"); write("a.cpp", "int b(); int a(){return b()+1;}\n");
    write("m.cpp", "int a(); int main(){return a()==5?0:1;}\n");
    write("build.okay", "target c lib\n sources = c.cpp\nend\ntarget b lib\n sources = b.cpp\n deps = c\nend\ntarget a lib\n sources = a.cpp\n deps = b\nend\ntarget m exe\n sources = m.cpp\n deps = c b a\nend\n");
    int rc; string o = sh("", &rc); check(rc == 0, "links with correct order", o);
    check(system(("'" + (gRoot / "build/m").string() + "'").c_str()) == 0, "result runs");
}
static void testParallelDeterministic() {
    printf("test: 40-file project, -j1 and -j4 give identical output files\n"); fresh("par");
    string man = "target big exe\n sources ="; string mainBody = "int main(){int s=0;";
    string decls;
    for (int i = 0; i < 40; ++i) { write("s/f" + std::to_string(i) + ".cpp", "#include \"h.h\"\nint f" + std::to_string(i) + "(){return " + std::to_string(i) + "+K;}\n"); man += " s/f" + std::to_string(i) + ".cpp"; decls += "int f" + std::to_string(i) + "();"; mainBody += "s+=f" + std::to_string(i) + "();"; }
    write("h.h", "#define K 1\n"); write("s/main.cpp", decls + mainBody + "return s==820?0:1;}\n"); man += " s/main.cpp\n include = .\nend\n"; write("build.okay", man);
    int rc; string o = sh("-j1", &rc); check(rc == 0 && ran(o) == 42, "-j1 builds 42 steps", o);
    string h1; { std::ifstream f(gRoot / "build/big", std::ios::binary); h1.assign(std::istreambuf_iterator<char>(f), {}); }
    sh("clean"); o = sh("-j4", &rc); check(rc == 0 && ran(o) == 42, "-j4 builds 42 steps", o);
    string h2; { std::ifstream f(gRoot / "build/big", std::ios::binary); h2.assign(std::istreambuf_iterator<char>(f), {}); }
    check(h1 == h2 && !h1.empty(), "binaries are byte-identical");
    check(system(("'" + (gRoot / "build/big").string() + "'").c_str()) == 0, "binary runs correctly");
}
static void testCompdbCleanDry() {
    printf("test: compdb, clean, dry run\n"); fresh("misc"); basicProject();
    string o = sh("--dry-run"); check(ran(o) == 4 && !fs::exists(gRoot / "build"), "dry run lists 4 steps, builds nothing", o);
    sh("compdb"); std::ifstream f(gRoot / "compile_commands.json"); string j((std::istreambuf_iterator<char>(f)), {});
    check(j.find("\"file\": \"src/util.cpp\"") != string::npos && j.find("\"arguments\"") != string::npos && j.find("-Iinc") != string::npos, "compile_commands.json has entries incl. exported include", j);
    sh(""); sh("clean"); check(!fs::exists(gRoot / "build/app") && !fs::exists(gRoot / ".okaybuild"), "clean removes outputs and state");
}
static void testManifestErrors() {
    printf("test: manifest errors carry line numbers\n"); fresh("err"); write("a.cpp", "int main(){}\n");
    write("build.okay", "target a exe\n sources = a.cpp\n bogus = 1\nend\n"); int rc; string o = sh("", &rc);
    check(rc == 2 && o.find("build.okay:3: unknown target key 'bogus'") != string::npos, "unknown key with line", o);
    write("build.okay", "target a exe\n sources = a.cpp\n deps = zzz\nend\n"); o = sh("", &rc);
    check(rc == 2 && o.find("unknown target 'zzz'") != string::npos, "unknown dep", o);
}
static void testMingwSlice() {
    printf("test: mingw toolchain links a library and an exe\n");
    if (system("x86_64-w64-mingw32-g++-win32 -v >/dev/null 2>&1") != 0) { printf("  skipped (no mingw)\n"); return; }
    fresh("mwslice");
    write("add.cpp", "int add(int a, int b){return a+b;}\n");
    write("mul.cpp", "int mul(int a, int b){return a*b;}\n");
    write("main.cpp", "int add(int,int); int mul(int,int); int main(){return add(2,3)==5 && mul(2,3)==6 ? 0 : 1;}\n");
    write("build.okay",
          "toolchain mingw\n  flags = -std=c++17 -O0\nend\n"
          "target math lib\n  sources = add.cpp mul.cpp\nend\n"
          "target app exe\n  sources = main.cpp\n  deps = math\nend\n");
    int rc; string o = sh("-j2", &rc);
    check(rc == 0 && fs::exists(gRoot / "build/app.exe") && fs::exists(gRoot / "build/libmath.a"), "mingw lib and exe linked", o);
    FILE* f = popen(("file '" + (gRoot / "build/app.exe").string() + "'").c_str(), "r");
    char b[256] = {}; if (f) { size_t n = fread(b, 1, sizeof b - 1, f); pclose(f); b[n] = 0; }
    check(std::string(b).find("PE32+") != std::string::npos, "exe is a Windows PE32+ program", b);
}

static void testMingwCompdb() {
    printf("test: mingw toolchain preset (plan only, compdb)\n"); fresh("mingw"); write("a.cpp", "int main(){}\n");
    write("build.okay", "toolchain mingw\n flags = -std=c++17\nend\ntarget a exe\n sources = a.cpp\nend\n");
    string o = sh("--dry-run"); check(o.find("x86_64-w64-mingw32-g++-win32") != string::npos && o.find("build/a.exe") != string::npos, "uses mingw compiler and .exe", o);
    if (system("which x86_64-w64-mingw32-g++-win32 >/dev/null 2>&1") == 0) { int rc; o = sh("", &rc); check(rc == 0 && fs::exists(gRoot / "build/a.exe"), "real mingw cross build produced a.exe", o); }
}

static void testStatShortcut() {
    printf("test: no-op does not hash old inputs (stat shortcut); same-mtime edit with new size still caught\n"); fresh("stat"); basicProject();
    auto old = fs::file_time_type::clock::now() - std::chrono::hours(1);
    for (auto f : {"inc/util.h", "src/util.cpp", "src/main.cpp"}) fs::last_write_time(gRoot / f, old);
    sh(); string o = sh("-v"); check(o.find("trusted size+mtime for") != string::npos, "stats line present", o);
    int hashed = atoi(o.c_str() + o.find("hashed ") + 7); check(hashed <= 4, "no-op hashed at most the build outputs, sources trusted by stat", o);
    string o2 = sh("--no-stat -v"); check(atoi(o2.c_str() + o2.find("hashed ") + 7) > hashed, "--no-stat hashes more", o2);
    write("inc/util.h", "#pragma once\nint util();\nint other();\n"); fs::last_write_time(gRoot / "inc/util.h", old);
    o = sh("--explain"); check(ran(o) >= 2 && o.find("util.h changed") != string::npos, "edit with restored mtime but new size is caught", o);
}
static void testFreshNoopTrust() {
    printf("test: no-op immediately after a build does not re-read inputs with nanosecond mtimes\n");
    fresh("fresh"); basicProject();
    int rc; string o = sh("-j2", &rc); check(rc == 0, "build", o);
    o = sh("-v");
    check(ran(o) == 0, "immediate no-op", o);
    int hashed = atoi(o.c_str() + o.find("hashed ") + 7);
    struct stat st{}; stat((gRoot / "src/util.cpp").c_str(), &st);
    if (st.st_mtim.tv_nsec != 0) check(hashed == 0, "fresh inputs trusted by size and mtime", o);
    else check(hashed >= 0, "coarse timestamps still finish the no-op", o);
}

static void testSpacesBuildDirRsp() {
    printf("test: paths with spaces, --build-dir, response file for long link lines\n"); fresh("sp");
    write("my src/a b.cpp", "int ab(){return 2;}\n"); write("my src/main.cpp", "int ab(); int main(){return ab()==2?0:1;}\n");
    write("build.okay", "toolchain\n rsp_threshold = 40\nend\ntarget lib1 lib\n sources = \"my src/a b.cpp\"\nend\ntarget app exe\n sources = \"my src/main.cpp\"\n deps = lib1\nend\n");
    string bd = "--build-dir '" + (gRoot / "out dir").string() + "'";
    int rc; string o = sh(bd, &rc); check(rc == 0 && ran(o) == 4, "builds with spaces", o);
    check(fs::exists(gRoot / "out dir/build/app") && !fs::exists(gRoot / ".okaybuild"), "outputs and state live in the build dir");
    check(fs::exists(gRoot / "out dir/.okaybuild/state") && fs::exists(gRoot / "out dir/.okaybuild/rsp"), "state and response files in build dir");
    check(system(("'" + (gRoot / "out dir/build/app").string() + "'").c_str()) == 0, "program linked through response file runs");
    o = sh(bd); check(ran(o) == 0, "no-op in build dir", o);
}
static void testRawActions() {
    printf("test: raw action blocks (importer form): edges, depfile, dir, selection\n"); fresh("raw");
    write("src/x.cpp", "#include \"x.h\"\nint x(){return X;}\n"); write("src/x.h", "#define X 3\n"); write("src/m.cpp", "int x(); int main(){return x()==3?0:1;}\n");
    string rd = (gRoot / "run").string(), sx = (gRoot / "src/x.cpp").string(), sm = (gRoot / "src/m.cpp").string(); fs::create_directories(gRoot / "run");
    write("build.okay", "action\n dir = \"" + rd + "\"\n cmd = g++ -MD -MF x.o.d -c " + sx + " -o x.o\n output = x.o\n depfile = x.o.d\n inputs = " + sx + "\nend\n"
          "action\n dir = \"" + rd + "\"\n cmd = g++ -c " + sm + " -o m.o\n output = m.o\n inputs = " + sm + "\nend\n"
          "action\n dir = \"" + rd + "\"\n cmd = g++ m.o x.o -o prog\n output = prog\n inputs = m.o x.o\nend\n");
    int rc; string o = sh("-j2 prog", &rc); check(rc == 0 && ran(o) == 3, "3 raw steps with inferred link edge", o);
    check(system(("'" + rd + "/prog'").c_str()) == 0, "prog runs");
    check(ran(sh()) == 0, "no-op");
    write("src/x.h", "#define X 4\n"); o = sh("--explain"); check(ran(o) == 2 && o.find("x.h changed") != string::npos, "depfile header change rebuilds x.o and relinks", o);
    o = sh("x.o --dry-run"); check(ran(o) == 0, "selecting one output works", o);
}

// Bug: the manifest reader cut every line at the first '#', so a command that prints a
// preprocessor line, and a quoted path that contains '#', were both truncated.
static void testHashInCommandAndPath() {
    printf("test: '#' inside a command and inside a quoted path is kept\n");
    fresh("hashc");
    write("a#b.cpp", "int main(){return 0;}\n");
    write("build.okay",
          "action\n"
          "  cmd = sh -c \"printf '#define V 3\\n' > gen.h\"\n"
          "  output = gen.h\n"
          "end\n"
          "target app exe\n"
          "  sources = \"a#b.cpp\"\n"
          "  include = .\n"
          "end\n");
    int rc; string o = sh("-j2", &rc);
    check(rc == 0, "build with hash in cmd and path", o);
    string h; { std::ifstream f(gRoot / "gen.h"); h.assign(std::istreambuf_iterator<char>(f), {}); }
    check(h.find("#define V 3") != string::npos, "command kept the hash character", h + o);
    check(fs::exists(gRoot / "build/app"), "quoted source path with a hash compiled");
}

static void testImportGenerated() {
    printf("test: importer keeps order-only edges for generated files (real CMake+Ninja configure of a tiny project)\n");
    if (system("cmake --version >/dev/null 2>&1 && ninja --version >/dev/null 2>&1") != 0) { printf("  skipped (no cmake/ninja)\n"); return; }
    fresh("gen");
    write("CMakeLists.txt", "cmake_minimum_required(VERSION 3.16)\nproject(g CXX)\n"
          "add_custom_command(OUTPUT gen.h COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_SOURCE_DIR}/gen.h.in gen.h DEPENDS ${CMAKE_SOURCE_DIR}/gen.h.in)\n"
          "add_library(lib1 STATIC a.cpp gen.h)\ntarget_include_directories(lib1 PUBLIC ${CMAKE_CURRENT_BINARY_DIR})\n"
          "add_executable(app main.cpp)\ntarget_link_libraries(app lib1)\n");
    write("gen.h.in", "#define GEN 5\n"); write("a.cpp", "#include \"gen.h\"\nint a(){return GEN;}\n"); write("main.cpp", "#include \"gen.h\"\nint a(); int main(){return a()==GEN?0:1;}\n");
    string cfg = "cd '" + gRoot.string() + "' && cmake -S . -B nb -G Ninja -DCMAKE_BUILD_TYPE=Debug >/dev/null 2>&1";
    check(system(cfg.c_str()) == 0, "tiny CMake project configures");
    string o = sh("import nb --run-dir run -o imp.okay", nullptr); string man; { std::ifstream f(gRoot / "imp.okay"); man.assign(std::istreambuf_iterator<char>(f), {}); }
    check(o.find("custom") != string::npos && o.find("1 custom output(s) found") != string::npos, "custom command and its output were identified", o + man);
    check(man.find("after =") != string::npos && man.find("gen.h") != string::npos, "compiles wait for gen.h (order-only edge kept)", man);
    int rc; o = sh("-f imp.okay -j4", &rc); check(rc == 0, "imported build succeeds (generated header exists before compile)", o);
    check(system(("'" + gRoot.string() + "/run/app'").c_str()) == 0, "built program runs");
    check(ran(sh("-f imp.okay")) == 0, "no-op");
    write("gen.h.in", "#define GEN 9\n"); o = sh("-f imp.okay --explain"); check(o.find("CC ") == string::npos && ran(o) >= 3, "changing the generator input regenerates and rebuilds dependents", o);
    check(system(("'" + gRoot.string() + "/run/app'").c_str()) == 0, "program still correct with GEN=9");
}

static void testPools() {
    printf("test: a pool limits how many commands overlap\n");
    fresh("pool");
    write("tick.sh",
          "#!/bin/sh\n"
          "dir=$1; out=$2; limit=$3\n"
          "exec 9>>\"$dir/lock\"\n"
          "flock 9\n"
          "n=$(cat \"$dir/cur\" 2>/dev/null || echo 0)\n"
          "n=$((n+1)); echo \"$n\" > \"$dir/cur\"\n"
          "m=$(cat \"$dir/max\" 2>/dev/null || echo 0)\n"
          "if [ \"$n\" -gt \"$m\" ]; then echo \"$n\" > \"$dir/max\"; fi\n"
          "if [ \"$n\" -gt \"$limit\" ]; then echo OVERLAP >> \"$dir/bad\"; fi\n"
          "flock -u 9\n"
          "sleep 0.4\n"
          "flock 9\n"
          "n=$(cat \"$dir/cur\"); echo $((n-1)) > \"$dir/cur\"\n"
          "flock -u 9\n"
          "echo ok > \"$out\"\n");
    string man = "pool heavy\n  depth = 1\nend\n";
    for (int i = 0; i < 3; ++i) man += "action\n  cmd = sh tick.sh . o" + std::to_string(i) + " 1\n  output = o" + std::to_string(i) + "\n  pool = heavy\nend\n";
    write("build.okay", man);
    int rc; string o = sh("-j4", &rc);
    check(rc == 0, "depth 1 build succeeds", o);
    check(!fs::exists(gRoot / "bad"), "depth 1 never runs two commands at once", readFile(gRoot / "bad") + o);
    check(fs::exists(gRoot / "o0") && fs::exists(gRoot / "o1") && fs::exists(gRoot / "o2"), "all three outputs exist");

    fresh("pool2");
    write("tick.sh",
          "#!/bin/sh\n"
          "dir=$1; out=$2; limit=$3\n"
          "exec 9>>\"$dir/lock\"\n"
          "flock 9\n"
          "n=$(cat \"$dir/cur\" 2>/dev/null || echo 0)\n"
          "n=$((n+1)); echo \"$n\" > \"$dir/cur\"\n"
          "m=$(cat \"$dir/max\" 2>/dev/null || echo 0)\n"
          "if [ \"$n\" -gt \"$m\" ]; then echo \"$n\" > \"$dir/max\"; fi\n"
          "if [ \"$n\" -gt \"$limit\" ]; then echo OVERLAP >> \"$dir/bad\"; fi\n"
          "flock -u 9\n"
          "sleep 0.4\n"
          "flock 9\n"
          "n=$(cat \"$dir/cur\"); echo $((n-1)) > \"$dir/cur\"\n"
          "flock -u 9\n"
          "echo ok > \"$out\"\n");
    man = "pool heavy\n  depth = 2\nend\n";
    for (int i = 0; i < 4; ++i) man += "action\n  cmd = sh tick.sh . o" + std::to_string(i) + " 2\n  output = o" + std::to_string(i) + "\n  pool = heavy\nend\n";
    write("build.okay", man);
    o = sh("-j4", &rc);
    check(rc == 0 && !fs::exists(gRoot / "bad"), "depth 2 stays within 2", readFile(gRoot / "bad") + o);
    int mx = atoi(readFile(gRoot / "max").c_str());
    check(mx == 2, "depth 2 actually runs two commands together", "max=" + std::to_string(mx));
}

static void testGeneratorRestat() {
    printf("test: generator with declared outputs, and restat leaves dependents alone\n");
    fresh("genr");
    write("spec.txt", "base\n");
    write("gen.sh", "#!/bin/sh\nprintf 'int gen(){return 5;}\\n' > gen.cpp\nprintf '#pragma once\\n#define G 5\\n' > gen.h\n");
    write("main.cpp", "#include \"gen.h\"\nint gen(); int main(){return gen()==G?0:1;}\n");
    write("build.okay",
          "action\n"
          "  cmd = sh gen.sh\n"
          "  outputs = gen.cpp gen.h\n"
          "  inputs = spec.txt\n"
          "  restat = 1\n"
          "end\n"
          "target app exe\n"
          "  sources = gen.cpp main.cpp\n"
          "  needs = gen.h\n"
          "  include = .\n"
          "end\n");
    int rc; string o = sh("-j2", &rc);
    check(rc == 0 && ran(o) == 4, "generator, two compiles and the link", o);
    check(system(("'" + (gRoot / "build/app").string() + "'").c_str()) == 0, "generated program runs");
    long long mt = mtimeNs(gRoot / "gen.h");
    write("spec.txt", "base\n# ignored by the generator\n");
    o = sh("--explain", &rc);
    check(rc == 0 && ran(o) == 1, "only the generator reruns when its output bytes do not change", o);
    check(mtimeNs(gRoot / "gen.h") == mt && mt > 0, "restat put the output mtime back", "before " + std::to_string(mt) + " after " + std::to_string(mtimeNs(gRoot / "gen.h")));
    check(system(("'" + (gRoot / "build/app").string() + "'").c_str()) == 0, "program still runs");
}

static void testKeepGoing() {
    printf("test: -k keeps building steps that do not depend on the failure\n");
    fresh("keep");
    write("build.okay",
          "action\n  cmd = echo ok > good.txt\n  output = good.txt\nend\n"
          "action\n  cmd = echo no > bad.txt; exit 1\n  output = bad.txt\nend\n"
          "action\n  cmd = echo dep > dep.txt\n  output = dep.txt\n  inputs = bad.txt\nend\n");
    int rc; string o = sh("-j1", &rc);
    check(rc == 1, "a failed step exits 1", o);
    check(!fs::exists(gRoot / "good.txt"), "without -k an independent step does not run", o);
    check(!fs::exists(gRoot / "dep.txt"), "a step that needs the failed output does not run", o);
    o = sh("-j1 -k", &rc);
    check(rc == 1, "-k still exits 1", o);
    check(fs::exists(gRoot / "good.txt"), "-k runs the independent step", o);
    check(!fs::exists(gRoot / "dep.txt"), "-k still skips the dependent of the failure", o);
}

static int countLines(const fs::path& p) { std::ifstream f(p); int n = 0; string s; while (std::getline(f, s)) ++n; return n; }
static int progPrint(const fs::path& p) {
    string cmd = "'" + p.string() + "'"; FILE* f = popen(cmd.c_str(), "r"); if (!f) return -1;
    char b[64] = {}; size_t n = fread(b, 1, sizeof b - 1, f); pclose(f); b[n] = 0; return atoi(b);
}
static void testRegenManifest() {
    printf("test: regenerate the manifest when a declared input changes\n");
    fresh("regen");
    write("main.cpp", "#include <cstdio>\n#ifndef VAL\n#define VAL 0\n#endif\nint main(){printf(\"%d\\n\", VAL); return 0;}\n");
    write("flag.txt", "3\n"); write("extra.txt", "a\n");
    write("gen.sh",
          "#!/bin/sh\n"
          "v=$(tr -d '[:space:]' < flag.txt)\n"
          "echo R >> regen.log\n"
          "printf 'build.okay: flag.txt extra.txt\\n' > build.okay.d\n"
          "cat > build.okay << EOF\n"
          "buildfile\n"
          "  cmd = sh gen.sh\n"
          "  inputs = flag.txt\n"
          "  depfile = build.okay.d\n"
          "end\n"
          "target app exe\n"
          "  sources = main.cpp\n"
          "  flags = -DVAL=${v}\n"
          "end\n"
          "EOF\n");
    write("build.okay",
          "buildfile\n"
          "  cmd = sh gen.sh\n"
          "  inputs = flag.txt\n"
          "  depfile = build.okay.d\n"
          "end\n"
          "target app exe\n"
          "  sources = main.cpp\n"
          "  flags = -DVAL=3\n"
          "end\n");
    int rc; string o = sh("-j2", &rc);
    check(rc == 0 && progPrint(gRoot / "build/app") == 3, "first build runs the program with VAL 3", o);
    check(countLines(gRoot / "regen.log") == 1, "generator ran once", o);
    o = sh("", &rc);
    check(rc == 0 && ran(o) == 0 && countLines(gRoot / "regen.log") == 1, "unchanged inputs do not regenerate or rebuild", o);
    write("flag.txt", "9\n");
    o = sh("--explain", &rc);
    check(rc == 0 && progPrint(gRoot / "build/app") == 9, "changed flag regenerates and the program prints 9", o);
    check(countLines(gRoot / "regen.log") == 2, "generator ran because flag.txt changed");
    write("extra.txt", "b\n");
    o = sh("", &rc);
    check(rc == 0 && ran(o) == 0 && countLines(gRoot / "regen.log") == 3, "depfile input change regenerates without a rebuild", o);
}

static string capture(const string& cmd, int* rc = nullptr) {
    string out; char b[4096]; FILE* p = popen(cmd.c_str(), "r"); if (!p) { if (rc) *rc = 127; return "popen failed"; }
    size_t n; while ((n = fread(b, 1, sizeof b, p)) > 0) out.append(b, n);
    int st = pclose(p); if (rc) *rc = WEXITSTATUS(st); return out;
}
// Why the Windows checks cannot run here: "" when wine starts cmd.exe and prints what it was told to. Asked once. A wine that is
// installed but broken (this machine: wine64 without wine32 aborts with "free(): invalid pointer") is a reason, not a failure of
// okay-build.
static string wineProblem() {
    static int asked = 0; static string why;
    if (asked++) return why;
    if (system("command -v wine >/dev/null 2>&1") != 0) return why = "wine is not installed";
    int rc = 0; string o = capture("WINEPREFIX=$HOME/.wine-okay WINEDEBUG=-all timeout 120 wine cmd.exe /c echo okay-wine-probe 2>&1", &rc);
    if (o.find("okay-wine-probe") != string::npos) return why = "";
    string first = o.substr(0, o.find('\n'));
    return why = "wine is installed but cannot start cmd.exe (exit " + std::to_string(rc) + ": " + (first.empty() ? "no output" : first) + ")";
}
// Why a link with these libraries cannot work here: "" when g++ links an empty program with them.
static string linkProblem(const string& libs) {
    int rc = 0; string o = capture("printf 'int main(){return 0;}\\n' | g++ -x c++ - -o /dev/null " + libs + " 2>&1", &rc);
    if (rc == 0) return "";
    string first = o.substr(0, o.find('\n'));
    return "these libraries cannot be linked on this machine (" + libs + "): " + first;
}
// Cross-compiling okay-build itself used to fail at sys/wait.h. The Windows host must compile with the
// win32 MinGW g++ and, under Wine, run cmd.exe commands (echo, a dependency edge, a failing step).
static void testConfigsAndToolchains() {
    printf("test: named configs, typed options, config.okay, toolchain probe\n");
    fresh("cfg");
    write("main.cpp",
          "#include <cstdio>\nint main(){\n"
          "#if defined(REL)\nputs(\"release\");\n#elif defined(DBG)\nputs(\"debug\");\n#else\nputs(\"none\");\n#endif\n"
          "#ifdef WITH_TESTS\nputs(\"tests\");\n#endif\nreturn 0;}\n");
    write("build.okay",
          "option tests bool = off\n"
          "config debug\n optimize = 0\n debug = on\n define = DBG\nend\n"
          "config release\n optimize = 2\n debug = off\n define = REL\nend\n"
          "config asan\n flags = -DOKAY_ASAN=1\nend\n"
          "if tests\n define = WITH_TESTS\nend\n"
          "target app exe\n sources = main.cpp\nend\n");
    int rc; string o = sh("--config release", &rc);
    check(rc == 0, "release config builds", o);
    o = readFile(gRoot / "build/app"); // not the program output
    int prc = 0; string prog = capture("'" + (gRoot / "build/app").string() + "'", &prc);
    check(prc == 0 && prog.find("release") != string::npos && prog.find("debug") == string::npos, "release config selects REL", prog);
    o = sh("--config debug --opt tests=on", &rc);
    check(rc == 0, "debug config with option builds", o);
    prog = capture("'" + (gRoot / "build/app").string() + "'", &prc);
    check(prog.find("debug") != string::npos && prog.find("tests") != string::npos, "debug config and bool option both apply", prog);
    write("config.okay", "config = release\noption tests = on\n");
    o = sh("", &rc);
    check(rc == 0, "config.okay builds", o);
    prog = capture("'" + (gRoot / "build/app").string() + "'", &prc);
    check(prog.find("release") != string::npos && prog.find("tests") != string::npos, "config.okay picks the config and the option", prog);
    o = sh("--config no-such", &rc);
    check(rc == 2 && o.find("no-such") != string::npos, "unknown config is an error", o);
    write("badopt.okay", "option level int = no\ntarget app exe\n sources = main.cpp\nend\n");
    o = sh("-f badopt.okay", &rc);
    check(rc == 2 && o.find("level") != string::npos, "int option rejects a non-number", o);
    fs::path bin = gRoot / "fakebin"; fs::create_directories(bin);
    for (const char* n : {"gcc", "g++", "clang", "clang++", "x86_64-w64-mingw32-g++-win32"}) {
        write(("fakebin/" + string(n)).c_str(), ""); fs::permissions(gRoot / "fakebin" / n, fs::perms::owner_all);
    }
    fs::create_directories(gRoot / "fakevs/VC/Tools/MSVC/14.40/bin/Hostx64/x64");
    write("fakevs/VC/Tools/MSVC/14.40/bin/Hostx64/x64/cl.exe", "");
    write("fakevs/VC/Tools/MSVC/14.40/bin/Hostx64/x64/link.exe", "");
    fs::permissions(gRoot / "fakevs/VC/Tools/MSVC/14.40/bin/Hostx64/x64/cl.exe", fs::perms::owner_all);
    fs::permissions(gRoot / "fakevs/VC/Tools/MSVC/14.40/bin/Hostx64/x64/link.exe", fs::perms::owner_all);
    o = sh("toolchains --search '" + bin.string() + "' --msvc-root '" + (gRoot / "fakevs").string() + "'", &rc);
    check(rc == 0, "toolchains exits 0", o);
    check(o.find("gcc\tfound") != string::npos && o.find((bin / "gcc").string()) != string::npos, "gcc found in the probe dir", o);
    check(o.find("clang\tfound") != string::npos && o.find((bin / "clang++").string()) != string::npos, "clang found in the probe dir", o);
    check(o.find("mingw\tfound") != string::npos && o.find("x86_64-w64-mingw32-g++-win32") != string::npos, "mingw found in the probe dir", o);
    check(o.find("msvc\tfound") != string::npos && o.find("cl.exe") != string::npos && o.find("link.exe") != string::npos, "msvc cl.exe and link.exe found under the root", o);
    check(o.find("host=posix") != string::npos, "this machine reports a posix host", o);
    check(o.find((gRoot / "fakevs/VC/Tools/MSVC/14.40/bin/Hostx64/x64/cl.exe").string()) != string::npos, "msvc compiler path is under the given root", o);
    fs::path exe = fs::temp_directory_path() / "okay-build-win-host.exe";
    if (fs::exists(exe) && !wineProblem().empty()) skip(1, "cross-compiled probe under wine: " + wineProblem());
    else if (fs::exists(exe)) {
        string wo = capture("WINEPREFIX=$HOME/.wine-okay WINEDEBUG=-all wine '" + exe.string() + "' toolchains 2>&1", &rc);
        check(rc == 0 && wo.find("host=windows") != string::npos && wo.find("msvc\t") != string::npos, "cross-compiled probe runs under wine and names the windows host", wo);
    }
}

static pid_t launchBuild() {
    pid_t pid = fork();
    if (pid == 0) {
        setpgid(0, 0);
        if (chdir(gRoot.c_str()) != 0) _exit(127);
        int fd = open("cancel.log", O_CREAT | O_WRONLY | O_TRUNC, 0644);
        if (fd >= 0) { dup2(fd, 1); dup2(fd, 2); }
        string bin = gTool;
        if (bin.size() >= 2 && bin.front() == '\'' && bin.back() == '\'') bin = bin.substr(1, bin.size() - 2);
        execl(bin.c_str(), bin.c_str(), "-j2", (char*)nullptr);
        _exit(127);
    }
    setpgid(pid, pid);
    return pid;
}
static void testCancelAndRecover() {
    printf("test: Ctrl+C stops a build, and a killed build resumes finished steps\n");
    fresh("kill9");
    write("build.okay",
          "action\n  cmd = echo x > fast\n  output = fast\nend\n"
          "action\n  cmd = sleep 30 && echo x > slow\n  output = slow\nend\n");
    pid_t pid = launchBuild();
    check(pid > 0, "started a build to kill");
    bool saw = false;
    for (int i = 0; i < 50; ++i) {
        if (fs::exists(gRoot / ".okaybuild/state.journal")) { std::ifstream j(gRoot / ".okaybuild/state.journal"); string s((std::istreambuf_iterator<char>(j)), {}); if (s.find("fast") != string::npos) { saw = true; break; } }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    kill(-pid, SIGKILL); int st = 0; waitpid(pid, &st, 0);
    check(saw, "the finished step was journaled before the kill");
    int rc; string o = sh("--dry-run -v", &rc);
    check(rc == 0 && o.find("[up to date]") != string::npos && o.find("fast") != string::npos && ran(o) == 1, "after kill -9 the finished step is kept and the other would run", o);
    fresh("sigint");
    write("build.okay", "action\n  cmd = sleep 30 && echo x > slow\n  output = slow\nend\n");
    pid = launchBuild();
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    auto t0 = std::chrono::steady_clock::now();
    kill(-pid, SIGINT);
    bool reaped = false;
    for (int i = 0; i < 30; ++i) { if (waitpid(pid, &st, WNOHANG) == pid) { reaped = true; break; } std::this_thread::sleep_for(std::chrono::milliseconds(100)); }
    if (!reaped) { kill(-pid, SIGKILL); waitpid(pid, &st, 0); }
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    check(WIFEXITED(st) && WEXITSTATUS(st) == 130 && ms < 3000, "Ctrl+C stops the sleep and exits 130", "status=" + std::to_string(WIFEXITED(st) ? WEXITSTATUS(st) : -1) + " ms=" + std::to_string(ms) + "\n" + readFile(gRoot / "cancel.log"));
    check(!fs::exists(gRoot / "slow"), "the cancelled step did not produce its output");
}

static void testMemoryLimit() {
    printf("test: a memory limit keeps heavy steps from overlapping\n");
    auto three = [&](const string& name) {
        fresh(name);
        string man;
        for (int i = 0; i < 3; ++i)
            man += "action\n  cmd = sleep 0.3 && echo x > o" + std::to_string(i) + "\n  output = o" + std::to_string(i) + "\n  memory = 60\nend\n";
        write("build.okay", man);
    };
    three("memlim");
    auto t0 = std::chrono::steady_clock::now();
    int rc; string o = sh("--memory 100 -j4", &rc);
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    check(rc == 0 && ms >= 700, "three steps of 60 stay serial under a limit of 100", o + "\nms=" + std::to_string(ms));
    three("memfree");
    t0 = std::chrono::steady_clock::now();
    o = sh("-j4", &rc);
    ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    check(rc == 0 && ms < 550, "without a limit the same steps overlap", o + "\nms=" + std::to_string(ms));
    fresh("memtoobig");
    write("build.okay", "action\n  cmd = echo x > big\n  output = big\n  memory = 500\nend\n");
    o = sh("--memory 100", &rc);
    check(rc == 2 && o.find("500") != string::npos && o.find("100") != string::npos, "a step bigger than the limit is refused", o);
}

static void testOwnTests() {
    printf("test: okay-build test discovers executables and runs them in parallel\n");
    fresh("trun");
    write("ok.cpp", "int main(){return 0;}\n");
    write("bad.cpp", "int main(){return 3;}\n");
    write("app.cpp", "int main(){return 0;}\n");
    write("s1.cpp", "#include <time.h>\nint main(){struct timespec t{0,300000000}; nanosleep(&t,0); return 0;}\n");
    write("s2.cpp", "#include <time.h>\nint main(){struct timespec t{0,300000000}; nanosleep(&t,0); return 0;}\n");
    write("build.okay",
          "target test_ok exe\n sources = ok.cpp\n test = on\nend\n"
          "target test_bad exe\n sources = bad.cpp\n test = on\nend\n"
          "target test_s1 exe\n sources = s1.cpp\n test = on\nend\n"
          "target test_s2 exe\n sources = s2.cpp\n test = on\nend\n"
          "target app exe\n sources = app.cpp\nend\n");
    int rc; string o = sh("test -j2", &rc);
    check(rc == 1, "a failing test makes the command exit 1", o);
    check(o.find("PASS") != string::npos && o.find("test_ok") != string::npos, "a passing test is named", o);
    check(o.find("FAIL") != string::npos && o.find("test_bad") != string::npos && o.find("exit 3") != string::npos, "a failing test reports exit 3", o);
    check(o.find("4 tests, 1 failed") != string::npos, "the summary counts four tests and one failure", o);
    check(o.find("CC app.cpp") == string::npos && o.find("PASS app") == string::npos, "the ordinary exe is not a test", o);
    auto t0 = std::chrono::steady_clock::now();
    o = sh("test -j2", &rc);
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    check(rc == 1 && ms < 550, "the two 300 ms tests overlap", o + "\nms=" + std::to_string(ms));
}

static void testReport() {
    printf("test: okay-build report times steps, cache rate, and slowest steps\n");
    fresh("rep");
    write("a.cpp", "int a(){return 1;}\n");
    write("b.cpp", "int a(); int main(){return a()==1?0:1;}\n");
    write("build.okay", "target a lib\n sources = a.cpp\nend\ntarget b exe\n sources = b.cpp\n deps = a\nend\n");
    int rc; string o = sh("-j1", &rc);
    check(rc == 0, "build before the report", o);
    o = sh("report", &rc);
    check(rc == 0 && o.find("slowest") != string::npos && o.find("a.cpp") != string::npos, "report lists a step and the slowest steps", o);
    check(o.find("cache") != string::npos && o.find("miss") != string::npos && o.find(" ms") != string::npos, "report has cache misses and milliseconds", o);
    fs::remove(gRoot / ".okaybuild/obj/b/b.cpp.o");
    fs::remove(gRoot / ".okaybuild/obj/b/b.cpp.o.d");
    o = sh("-j1", &rc);
    check(rc == 0 && o.find("cache hit") != string::npos, "second build restores b.cpp from the cache", o);
    o = sh("report", &rc);
    check(rc == 0 && o.find("hit") != string::npos && o.find("%") != string::npos, "report shows the cache hit rate", o);
}

static void testCompilerCache() {
    printf("test: compiler cache hits, misses, and invalidation\n");
    fresh("cache");
    write("cxxwrap", "#!/bin/sh\necho \"$0 $*\" >> runs.log\nexec g++ \"$@\"\n");
    fs::permissions(gRoot / "cxxwrap", fs::perms::owner_all);
    write("main.cpp", "int main(){return 0;}\n");
    write("build.okay", "toolchain\n cxx = ./cxxwrap\n cc = ./cxxwrap\nend\ntarget app exe\n sources = main.cpp\nend\n");
    int rc; string o = sh("-j1", &rc);
    check(rc == 0 && o.find("cache miss") != string::npos, "first compile is a cache miss", o);
    int lines = countLines(gRoot / "runs.log");
    check(lines == 3, "miss runs preprocess, compile, and link", o + "\nlines=" + std::to_string(lines));
    fs::remove(gRoot / ".okaybuild/obj/app/main.cpp.o");
    fs::remove(gRoot / ".okaybuild/obj/app/main.cpp.o.d");
    o = sh("-j1", &rc);
    check(rc == 0 && o.find("cache hit") != string::npos, "deleted object is restored from the cache", o);
    check(countLines(gRoot / "runs.log") == lines + 1, "a hit preprocesses and does not compile", "lines=" + std::to_string(countLines(gRoot / "runs.log")));
    check(system(("'" + (gRoot / "build/app").string() + "'").c_str()) == 0, "restored program runs");
    write("main.cpp", "int main(){return 1;}\n");
    o = sh("-j1", &rc);
    check(rc == 0 && o.find("cache miss") != string::npos, "a changed source is a cache miss", o);
    write("cxxwrap", "#!/bin/sh\n# identity changed\necho \"$0 $*\" >> runs.log\nexec g++ \"$@\"\n");
    fs::permissions(gRoot / "cxxwrap", fs::perms::owner_all);
    fs::remove(gRoot / ".okaybuild/obj/app/main.cpp.o");
    fs::remove(gRoot / ".okaybuild/obj/app/main.cpp.o.d");
    int before = countLines(gRoot / "runs.log");
    o = sh("-j1", &rc);
    check(rc == 0 && o.find("cache miss") != string::npos, "a changed compiler identity misses", o);
    check(countLines(gRoot / "runs.log") >= before + 2, "identity miss compiles again", "lines=" + std::to_string(countLines(gRoot / "runs.log")));
}

static void testAuditHelp() {
    printf("test: --help names the audit note and the commands that exist\n");
    fresh("audit"); write("a.cpp", "int main(){return 0;}\n");
    write("build.okay", "target a exe\n sources = a.cpp\nend\n");
    string o = sh("--help");
    check(o.find("audit: docs/platform/own_build_plan.md") != string::npos, "help points at the audit", o);
    check(o.find("modules") != string::npos && o.find("compdb") != string::npos && o.find("import") != string::npos, "help lists the commands the audit calls present", o);
}

static void testModules() {
    printf("test: module files generate a manifest that builds\n");
    fresh("mods");
    write("util.cpp", "int util(){return 4;}\n");
    write("main.cpp", "int util(); int main(){return util()==4?0:1;}\n");
    write("mods/util.okaymodule", "name = util\nkind = lib\nsources = util.cpp\n");
    write("mods/app.okaymodule", "name = app\nkind = exe\nsources = main.cpp\ndeps = util\n");
    int rc; string o = sh("modules mods -o build.okay", &rc);
    check(rc == 0 && o.find("2 module") != string::npos, "two modules written", o);
    string man = readFile(gRoot / "build.okay");
    check(man.find("target util lib") != string::npos && man.find("deps = util") != string::npos, "manifest has the lib and the dependency", man);
    o = sh("-j2", &rc);
    check(rc == 0 && ran(o) == 4, "generated manifest builds", o);
    check(system(("'" + (gRoot / "build/app").string() + "'").c_str()) == 0, "program from modules runs");
    write("mods/app.okaymodule", "name = app\nkind = exe\nsources = main.cpp\ndeps = missing\n");
    o = sh("modules mods -o build.okay", &rc);
    check(rc == 2 && o.find("missing") != string::npos, "unknown module dependency is an error", o);
}

static void testSharedInput() {
    printf("test: one changed input rebuilds every action that lists it\n");
    fresh("share");
    write("h.h", "#define V 1\n");
    string man;
    for (int i = 0; i < 6; ++i) {
        write("o" + std::to_string(i) + ".in", "x\n");
        man += "action\n  cmd = cp h.h o" + std::to_string(i) + ".out\n  output = o" + std::to_string(i) + ".out\n  inputs = h.h\nend\n";
    }
    write("build.okay", man);
    int rc; string o = sh("-j2", &rc); check(rc == 0 && ran(o) == 6, "six copies", o);
    check(ran(sh()) == 0, "shared input no-op");
    write("h.h", "#define V 2\n");
    o = sh("--explain"); check(ran(o) == 6, "editing the shared input rebuilds all six", o);
}

static void testImportedCompdb() {
    printf("test: compdb lists imported compile commands, not the link\n");
    fresh("icdb");
    write("src/a.cpp", "int a(){return 1;}\n");
    string src = (gRoot / "src/a.cpp").string();
    string dir = gRoot.string();
    write("build.okay",
          "action\n  dir = \"" + dir + "\"\n  cmd = g++ -Wall -c " + src + " -o a.o\n  output = a.o\n  inputs = " + src + "\nend\n"
          "action\n  dir = \"" + dir + "\"\n  cmd = g++ a.o -o prog\n  output = prog\n  inputs = a.o\nend\n");
    int rc; string o = sh("compdb", &rc);
    string j = readFile(gRoot / "compile_commands.json");
    check(rc == 0 && j.find("a.cpp") != string::npos && j.find("-Wall") != string::npos, "imported compile is in compile_commands.json", o + j);
    check(j.find("prog") == string::npos, "the link step is not a compile command", j);
}

static void testWindowsHost() {
    printf("test: okay-build compiles as a Windows program and runs under wine\n");
    fs::path cpp = fs::path(__FILE__).parent_path() / "okay-build.cpp";
    if (!fs::exists(cpp)) { printf("  skipped (okay-build.cpp not beside the test)\n"); return; }
    if (system("x86_64-w64-mingw32-g++-win32 -v >/dev/null 2>&1") != 0) { printf("  skipped (no mingw)\n"); return; }
    fs::path exe = fs::temp_directory_path() / "okay-build-win-host.exe";
    string compile = "x86_64-w64-mingw32-g++-win32 -std=c++17 -O2 -static-libgcc -static-libstdc++ \"" + cpp.string() + "\" -o \"" + exe.string() + "\" 2>&1";
    int rc; string o = capture(compile, &rc);
    check(rc == 0 && fs::exists(exe), "win32 MinGW cross-compile of okay-build", o);
    if (rc != 0) return;
    FILE* ff = popen(("file '" + exe.string() + "'").c_str(), "r");
    char fb[256] = {}; if (ff) { size_t n = fread(fb, 1, sizeof fb - 1, ff); pclose(ff); fb[n] = 0; }
    check(std::string(fb).find("PE32+") != std::string::npos, "Windows okay-build is PE32+", fb);
    { string bytes = readFile(exe); // round 17: `okay-build script` has its own CreateProcessW pipe runner on Windows
      check(bytes.find("script: not done on Windows yet") == string::npos && bytes.find("Process terminated due to timeout") != string::npos, "the Windows okay-build has script mode (execute_process through CreateProcessW pipes)"); }
    { string bytes = readFile(exe); // round 19: `okay-build ctest` on Windows, each test in a Job Object so a time-out ends what it started
      check(bytes.find("ctest: not done on Windows yet") == string::npos, "the Windows okay-build has ctest");
      check(bytes.find("CreateJobObjectW") != string::npos && bytes.find("AssignProcessToJobObject") != string::npos && bytes.find("TerminateJobObject") != string::npos,
            "the Windows ctest puts each test in a Job Object (CreateJobObjectW, AssignProcessToJobObject, TerminateJobObject are imported)");
      check(bytes.find("access violation") != string::npos, "the Windows ctest names a test that ended with an exception code (access violation)"); }
    if (!wineProblem().empty()) { skip(4, "okay-build.exe under wine: " + wineProblem()); return; }
    fresh("winhost");
    write("build.okay",
          "pool link\n  depth = 1\nend\n"
          "action\n  cmd = echo hi> hello.txt\n  output = hello.txt\nend\n"
          "action\n  cmd = echo side> side.txt\n  output = side.txt\n  inputs = hello.txt\nend\n");
    string run = "cd '" + gRoot.string() + "' && WINEDEBUG=-all WINEPREFIX=$HOME/.wine-okay wine '" + exe.string() + "' -j2 2>&1";
    o = capture(run, &rc);
    check(rc == 0 && ran(o) == 2, "wine ran both cmd steps", o);
    check(readFile(gRoot / "hello.txt").find("hi") != string::npos, "cmd.exe wrote hello.txt", readFile(gRoot / "hello.txt") + o);
    check(readFile(gRoot / "side.txt").find("side") != string::npos, "dependent step ran after its input", readFile(gRoot / "side.txt"));
    write("build.okay",
          "action\n  cmd = echo ok> good.txt\n  output = good.txt\nend\n"
          "action\n  cmd = exit /b 1\n  output = bad.txt\nend\n"
          "action\n  cmd = echo dep> dep.txt\n  output = dep.txt\n  inputs = bad.txt\nend\n");
    fs::remove(gRoot / "good.txt");
    o = capture("cd '" + gRoot.string() + "' && WINEDEBUG=-all WINEPREFIX=$HOME/.wine-okay wine '" + exe.string() + "' -j1 -k 2>&1", &rc);
    check(rc != 0 && fs::exists(gRoot / "good.txt") && !fs::exists(gRoot / "dep.txt"), "wine -k runs the independent step and skips the dependent", o);
}

static void testFifoJobserver() {
    printf("test: a GNU make fifo jobserver limits this build\n");
    fresh("fifo");
    write("slot.sh",
          "#!/bin/sh\ndir=\"$1\"\nout=\"$2\"\nmkdir -p \"$dir\"\nexec 9>>\"$dir/lock\"\nflock 9\n"
          "cur=$(cat \"$dir/count\" 2>/dev/null || echo 0)\ncur=$((cur+1))\necho \"$cur\" > \"$dir/count\"\n"
          "max=$(cat \"$dir/max\" 2>/dev/null || echo 0)\n"
          "if [ \"$cur\" -gt \"$max\" ]; then echo \"$cur\" > \"$dir/max\"; fi\nflock -u 9\nsleep 0.25\n"
          "exec 9>>\"$dir/lock\"\nflock 9\ncur=$(cat \"$dir/count\")\necho $((cur-1)) > \"$dir/count\"\nflock -u 9\n"
          "echo ok > \"$out\"\n");
    fs::permissions(gRoot / "slot.sh", fs::perms::owner_all);
    string man;
    for (int i = 0; i < 4; ++i) man += "action\n  cmd = ./slot.sh '" + (gRoot / "slots").string() + "' o" + std::to_string(i) + "\n  output = o" + std::to_string(i) + "\nend\n";
    write("build.okay", man);
    string fifo = (gRoot / "jobs.fifo").string();
    mkfifo(fifo.c_str(), 0600);
    int fd = open(fifo.c_str(), O_RDWR);
    check(fd >= 0, "fifo opened");
    char tok = '+'; check(write(fd, &tok, 1) == 1, "one token in the fifo");
    string tool = gTool;
    if (tool.size() >= 2 && tool.front() == '\'' && tool.back() == '\'') tool = tool.substr(1, tool.size() - 2);
    string cmd = "cd '" + gRoot.string() + "' && MAKEFLAGS='--jobserver-auth=fifo:" + fifo + "' '" + tool + "' -j8 2>&1";
    int rc = 0; string o = capture(cmd, &rc);
    int mx = 0; { std::ifstream f(gRoot / "slots/max"); f >> mx; }
    close(fd);
    check(rc == 0 && mx >= 1 && mx <= 2, "fifo auth keeps four jobs inside two slots", o + "\nmax=" + std::to_string(mx));
}

static void testReportDiff() {
    printf("test: okay-build report diff names steps that appeared\n");
    fresh("rdiff");
    write("a.cpp", "int main(){return 0;}\n");
    write("build.okay", "target app exe\n sources = a.cpp\nend\n");
    int rc; string o = sh("-j1", &rc);
    check(rc == 0, "first build", o);
    write("b.cpp", "int b(){return 1;}\n");
    write("build.okay", "target app exe\n sources = a.cpp b.cpp\nend\n");
    o = sh("-j1", &rc);
    check(rc == 0, "second build", o);
    o = sh("report diff 1 2", &rc);
    check(rc == 0 && o.find("only 2:") != string::npos && o.find("b.cpp") != string::npos, "diff shows the new source", o);
}

static void testDistLayout() {
    printf("test: package dist matches the Windows distribution layout\n");
    fresh("distl");
    string script = readFile(fs::path(__FILE__).parent_path().parent_path().parent_path() / "scripts/build-windows-dist.sh");
    check(script.find("OkaySpace.exe") != string::npos && script.find("EXAMPLE_DIRS=") != string::npos, "read the dist script (run from the repository root when built from a relative path)");
    if (script.find("EXAMPLE_DIRS=") == string::npos) return;
    string examples = script.substr(script.find("EXAMPLE_DIRS="));
    auto q1 = examples.find('"'); auto q2 = examples.find('"', q1 + 1);
    examples = examples.substr(q1 + 1, q2 - q1 - 1);
    { std::istringstream ws(examples); examples.clear(); ws >> examples; } // the list may be one line or one name per line
    string firstEx = examples;
    write("fake/OkaySpace.exe", "launcher\n");
    write("fake/OkayEngine.exe", "editor\n");
    write("fake/OkaySpacePlayer.exe", "player\n");
    write("fake/README.txt", "hi\n");
    write("fake/textures/grid.png", "png\n");
    write("fake/fonts/DejaVuSans.ttf", "font\n");
    write("fake/examples/" + firstEx + "/scene.okayscene", "scene\n");
    write("build.okay",
          "dist\n launcher = fake/OkaySpace.exe\n"
          " tool = fake/OkayEngine.exe\n tool = fake/OkaySpacePlayer.exe\n"
          " version = 9.9.9\n textures = fake/textures\n fonts = fake/fonts\n"
          " example = fake/examples/" + firstEx + "\n readme = fake/README.txt\nend\n");
    int rc; string o = sh("package", &rc);
    check(rc == 0, "package dist exits 0", o);
    std::vector<string> got;
    for (auto& e : fs::recursive_directory_iterator(gRoot / "dist")) if (e.is_regular_file())
        got.push_back(fs::relative(e.path(), gRoot / "dist").generic_string());
    std::sort(got.begin(), got.end());
    std::vector<string> expect = {"Assets/Fonts/DejaVuSans.ttf", "Assets/Textures/grid.png", "OkaySpace.exe", "README.txt",
                             "Tools/OkayEngine.exe", "Tools/OkaySpacePlayer.exe", "Tools/VERSION.txt", "VERSION.txt",
                             "examples/" + firstEx + "/scene.okayscene"};
    std::sort(expect.begin(), expect.end());
    check(got == expect, "layout matches the script's top exe, Tools, version, assets and example (no DLL since 2026-11-27)", o);
}

static void testImportedCache() {
    printf("test: an imported gcc -c command is restored from the cache\n");
    fresh("icache");
    write("a.cpp", "int a(){return 3;}\n");
    string src = (gRoot / "a.cpp").string();
    string obj = (gRoot / "a.o").string();
    write("build.okay",
          "action\n  cmd = g++ -c " + src + " -o " + obj + "\n  output = " + obj + "\n  inputs = " + src + "\nend\n");
    int rc; string o = sh("-j1", &rc);
    check(rc == 0 && o.find("cache miss") != string::npos, "first imported compile is a miss", o);
    fs::remove(gRoot / "a.o");
    o = sh("-j1", &rc);
    check(rc == 0 && o.find("cache hit") != string::npos && fs::exists(gRoot / "a.o"), "deleted object is restored from the cache", o);
}

static void testNativeManifest() {
    printf("test: okay-build native writes a manifest from the source tree\n");
    fresh("native");
    write("engine/src/Crypto/A.cpp", "int crypto(){return 1;}\n");
    write("engine/src/Platform/Platform.cpp", "int plat(){return 2;}\n");
    write("engine/src/Platform/OwnWin32.cpp", "int win(){return 0;}\n");
    write("engine/src/Platform/WebBackend.cpp", "int web(){return 0;}\n");
    write("engine/src/Platform/Steam/SteamworksService.cpp", "int nope(){return 0;}\n");
    write("engine/src/Core/Core.cpp", "int core(){return 3;}\n");
    write("engine/include/okay/Math/Math.hpp", "#pragma once\n");
    write("shared/Shared.hpp", "#pragma once\n");
    write("tests/test_math.cpp", "int crypto(); int plat(); int core(); int main(){return crypto()+plat()+core()==6?0:1;}\n");
    int rc; string o = sh("native . -o build.okay", &rc);
    check(rc == 0 && o.find("test_math") != string::npos, "native writes a manifest", o);
    string man = readFile(gRoot / "build.okay");
    check(man.find("  include = engine/include shared\n") != string::npos, "the shared/ header directory is an include path", man);
    check(man.find("SDL") == string::npos && man.find("third_party") == string::npos && man.find("ufbx") == string::npos,
          "no SDL2 or engine/third_party (both left the repository on 2026-11-27)", man);
    check(man.find("target okay_engine lib") != string::npos && man.find("target okay_crypto lib") != string::npos, "engine and crypto targets", man);
    check(man.find("SteamworksService") == string::npos && man.find("OwnWin32") == string::npos && man.find("WebBackend") == string::npos,
          "optional files are left out", man);
    check(man.find("tests/test_math.cpp") != string::npos, "test_math is included", man);
    if (string lp = linkProblem("-lsodium"); !lp.empty()) skip(2, "building and running test_math from the native manifest: " + lp);
    else {
        o = sh("-j2 test_math", &rc);
        check(rc == 0, "the generated manifest builds test_math", o);
        check(system(("'" + (gRoot / "build/test_math").string() + "' >/dev/null").c_str()) == 0, "test_math runs");
    }
    { // member order follows engine/CMakeLists.txt when it lists the files
        write("engine/src/Crypto/B.cpp", "int cb(){return 0;}\n");
        write("engine/CMakeLists.txt", "add_library(okay_crypto STATIC\n  src/Crypto/B.cpp\n  src/Crypto/A.cpp\n)\n");
        sh("native . -o b2.okay");
        string m2 = readFile(gRoot / "b2.okay");
        auto pb = m2.find("engine/src/Crypto/B.cpp"), pa = m2.find("engine/src/Crypto/A.cpp");
        check(pb != string::npos && pa != string::npos && pb < pa, "crypto sources follow the order engine/CMakeLists.txt lists them", m2);
        fs::remove(gRoot / "engine/CMakeLists.txt"); sh("native . -o b3.okay"); string m3 = readFile(gRoot / "b3.okay");
        check(m3.find("engine/src/Crypto/A.cpp") < m3.find("engine/src/Crypto/B.cpp"), "without that file the order is by name", m3);
        fs::remove(gRoot / "engine/src/Crypto/B.cpp");
        write("engine/src/Platform/OwnLinux.cpp", "int ownl(){return 0;}\n");
        write("cmake/OkayPlatform.cmake", "list(APPEND _srcs src/Platform/OwnLinux.cpp)\nlist(APPEND _srcs src/Platform/Platform.cpp)\n");
        sh("native . -o b5.okay"); string m5 = readFile(gRoot / "b5.okay");
        check(m5.find("engine/src/Platform/OwnLinux.cpp") < m5.find("engine/src/Platform/Platform.cpp"), "platform sources follow cmake/OkayPlatform.cmake", m5);
        fs::remove(gRoot / "cmake/OkayPlatform.cmake"); fs::remove(gRoot / "engine/src/Platform/OwnLinux.cpp");
        write("CMakeLists.txt", "cmake_minimum_required(VERSION 3.16)\nproject(Fake\n    VERSION 1.2.3\n    LANGUAGES CXX)\n");
        sh("native . -o b4.okay"); string m4 = readFile(gRoot / "b4.okay");
        check(m4.find("\"OKAY_ENGINE_VERSION=\\\"1.2.3\\\"\"") != string::npos && m4.find("-Wno-narrowing") != string::npos, "the engine version from project(... VERSION x) becomes a define", m4);
        fs::remove(gRoot / "CMakeLists.txt");
    }
    check(man.find("path_map = on") != string::npos, "the native manifest turns path_map on", man);
    check(man.find("account_defines = on") != string::npos, "the native manifest asks for the account defines", man);
}

static void testAccountDefines() {
    printf("test: account_defines reads the environment or config/public-account.json and never prints the values\n"); fresh("acct");
    unsetenv("OKAY_DEFAULT_ACCOUNT_URL"); unsetenv("OKAY_DEFAULT_ACCOUNT_KEY");
    write("a.cpp", "#include <cstdio>\n#ifndef OKAY_DEFAULT_ACCOUNT_KEY\n#define OKAY_DEFAULT_ACCOUNT_KEY \"none\"\n#endif\n#ifndef OKAY_DEFAULT_ACCOUNT_URL\n#define OKAY_DEFAULT_ACCOUNT_URL \"none\"\n#endif\nint main(){printf(\"%s %s\\n\", OKAY_DEFAULT_ACCOUNT_URL, OKAY_DEFAULT_ACCOUNT_KEY); return 0;}\n");
    write("build.okay", "account_defines = on\ntarget app exe\n sources = a.cpp\nend\n");
    int rc; string o = sh("-j1", &rc);
    check(rc == 0 && o.find("account defines: url no, key no (from none)") != string::npos, "nothing set: says so and builds", o);
    write("config/public-account.json", "{\n  \"url\": \"https://file.invalid/u\",\n  \"key\": \"filekey_AAAA\"\n}\n");
    o = sh("-j1", &rc);
    check(rc == 0 && o.find("(from config/public-account.json)") != string::npos && o.find("filekey_AAAA") == string::npos && o.find("file.invalid") == string::npos, "the json file is used and its values are not printed", o);
    o = capture("'" + (gRoot / "build/app").string() + "'", &rc);
    check(o == "https://file.invalid/u filekey_AAAA\n", "the program sees the json values", o);
    setenv("OKAY_DEFAULT_ACCOUNT_URL", "https://env.invalid/u", 1); setenv("OKAY_DEFAULT_ACCOUNT_KEY", "envkey_BBBB", 1);
    o = sh("-j1 -v", &rc);
    check(rc == 0 && o.find("(from environment)") != string::npos && o.find("envkey_BBBB") == string::npos && o.find("env.invalid") == string::npos && o.find("<hidden>") != string::npos, "the environment wins; -v shows <hidden>, not the values", o);
    o = capture("'" + (gRoot / "build/app").string() + "'", &rc);
    check(o == "https://env.invalid/u envkey_BBBB\n", "the program sees the environment values", o);
    write("a.cpp", readFile(gRoot / "a.cpp") + "// changed\n");
    o = sh("-n -v --no-cache", &rc);
    check(o.find("envkey_BBBB") == string::npos && o.find("<hidden>") != string::npos, "a dry run hides them too", o);
    sh("compdb");
    string cdb = readFile(gRoot / "compile_commands.json");
    check(cdb.find("envkey_BBBB") == string::npos && cdb.find("env.invalid") == string::npos && cdb.find("<hidden>") != string::npos, "compile_commands.json does not hold the values", cdb);
    write("a.cpp", "#error broken\n");
    o = sh("-j1", &rc);
    check(rc != 0 && o.find("broken") != string::npos && o.find("envkey_BBBB") == string::npos && o.find("env.invalid") == string::npos, "a failing compile does not echo the command with the values", o);
    unsetenv("OKAY_DEFAULT_ACCOUNT_URL"); unsetenv("OKAY_DEFAULT_ACCOUNT_KEY");
}

static void testRestoredObjectsStayTrusted() {
    printf("test: objects restored from the cache do not make every later no-op re-read them\n"); fresh("restore"); basicProject();
    sh("-j2");
    write("inc/util.h", "#pragma once\nint util();\n// a comment: same preprocessed text, so the compiles are cache hits\n");
    int rc; string o = sh("-j2", &rc); check(rc == 0 && o.find("cache hit") != string::npos, "the comment edit is served from the cache", o);
    o = sh("-v", &rc); check(o.find("hashed 0 input file(s)") != string::npos, "the next no-op reads no file again", o);
    o = sh("-v", &rc); check(ran(o) == 0 && o.find("hashed 0 input file(s)") != string::npos, "and neither does the one after", o);
}
static void testBinaryState() {
    printf("test: compact binary state, with the old text format still accepted\n");
    fresh("bstate");
    write("a.cpp", "int main(){return 0;}\n");
    write("build.okay", "target app exe\n sources = a.cpp\nend\n");
    int rc; string o = sh("-j1", &rc);
    check(rc == 0, "build before reading state", o);
    string st = readFile(gRoot / ".okaybuild/state");
    check(st.size() >= 4 && st.compare(0, 4, "OKB1") == 0, "state file is the binary OKB1 format");
    o = sh("-j1", &rc);
    check(rc == 0 && ran(o) == 0, "binary state keeps the next build a no-op", o);
    { std::ofstream f(gRoot / ".okaybuild/state", std::ios::trunc); f << "okaybuild-state 4\n"; }
    o = sh("-j1", &rc);
    check(rc == 0 && ran(o) > 0, "a text state file is still accepted", o);
}

static void testHistoryAndChecks() {
    printf("test: report history keeps builds, and test output yields check counts\n");
    fresh("hist");
    write("a.cpp", "int main(){return 0;}\n");
    write("build.okay", "target app exe\n sources = a.cpp\nend\n");
    int rc; string o = sh("-j1", &rc);
    check(rc == 0, "first build for history", o);
    o = sh("report history", &rc);
    check(rc == 0 && o.find("history: 1") != string::npos, "one build is remembered", o);
    write("a.cpp", "int main(){return 1;}\n");
    o = sh("-j1", &rc);
    check(rc == 0, "second build for history", o);
    o = sh("report history", &rc);
    check(rc == 0 && o.find("history: 2") != string::npos, "two builds are remembered", o);
    fresh("checks");
    write("t.cpp", "#include <cstdio>\nint main(){printf(\"4 checks, 1 failed\\n\"); return 1;}\n");
    write("build.okay", "target test_counts exe\n sources = t.cpp\n test = on\nend\n");
    o = sh("test -j1", &rc);
    check(rc == 1 && o.find("checks 4") != string::npos && o.find("failed 1") != string::npos, "a test's own check line is reported", o);
}

static void testPackage() {
    printf("test: okay-build package lays out an exe, runtime files and assets\n");
    fresh("pack");
    write("main.cpp", "int main(){return 0;}\n");
    write("side.dll", "dll\n");
    write("extras/readme.txt", "hello\n");
    write("extras/nested/a.txt", "a\n");
    write("build.okay",
          "toolchain\n exe_suffix = .exe\nend\n"
          "target app exe\n sources = main.cpp\n runtime = side.dll\n assets = extras\nend\n");
    int rc; string o = sh("package -j1", &rc);
    check(rc == 0 && fs::exists(gRoot / "dist/app/app.exe") && fs::exists(gRoot / "dist/app/side.dll"), "exe and runtime sit side by side", o);
    check(readFile(gRoot / "dist/app/extras/nested/a.txt") == "a\n", "asset folders are copied with their structure");
    string man = readFile(gRoot / "dist/app/PACKAGE.txt");
    check(man.find("okay-package 1") != string::npos && man.find("app.exe") != string::npos && man.find("side.dll") != string::npos && man.find("extras/nested/a.txt") != string::npos, "PACKAGE.txt lists what was copied", man);
}

static void testPackages() {
    printf("test: local packages resolve into okay.lock and conflicts are errors\n");
    fresh("pkg");
    write("a.cpp", "int main(){return 0;}\n");
    write("vendor/foo/README", "foo\n");
    write("vendor/bar/README", "bar\n");
    write("build.okay",
          "package foo\n path = vendor/foo\n version = 1.2\nend\n"
          "package bar\n path = vendor/bar\n version = 2.0\n depend = foo 1.2\nend\n"
          "target app exe\n sources = a.cpp\nend\n");
    int rc; string o = sh("-j1", &rc);
    check(rc == 0, "a build with packages exits 0", o);
    string lock = readFile(gRoot / "okay.lock");
    check(lock.find("okay-lock 1") != string::npos && lock.find("foo\t1.2\tvendor/foo") != string::npos && lock.find("bar\t2.0\tvendor/bar") != string::npos, "okay.lock records name, version and path", lock);
    o = sh("-j1", &rc);
    check(rc == 0 && ran(o) == 0, "the same lock builds again", o);
    write("build.okay",
          "package foo\n path = vendor/foo\n version = 1.3\nend\n"
          "package bar\n path = vendor/bar\n version = 2.0\n depend = foo 1.3\nend\n"
          "target app exe\n sources = a.cpp\nend\n");
    o = sh("-j1", &rc);
    check(rc == 2 && o.find("1.2") != string::npos && o.find("1.3") != string::npos, "a changed version disagrees with the lock", o);
    write("build.okay",
          "package foo\n path = vendor/foo\n version = 1.2\nend\n"
          "package bar\n path = vendor/bar\n version = 2.0\n depend = foo 9\nend\n"
          "target app exe\n sources = a.cpp\nend\n");
    fs::remove(gRoot / "okay.lock");
    o = sh("-j1", &rc);
    check(rc == 2 && o.find("needs foo 9") != string::npos && o.find("foo is 1.2") != string::npos, "a dependency on another version is a conflict", o);
    write("build.okay",
          "package foo\n path = vendor/foo\n version = 1.2\nend\n"
          "package bar\n path = vendor/bar\n version = 2.0\n depend = foo 1.2\nend\n"
          "target app exe\n sources = a.cpp\nend\n");
    fs::remove(gRoot / "okay.lock");
    o = sh("-j1", &rc);
    check(rc == 0 && readFile(gRoot / "okay.lock").find("\t") != string::npos, "lock is rewritten", o);
    write("vendor/foo/README", "foo changed\n");
    o = sh("-j1", &rc);
    check(rc == 2 && o.find("files changed") != string::npos && o.find("foo") != string::npos, "a changed vendored file is refused", o);
}

static void testCacheLimit() {
    printf("test: cache size limit evicts the least recently used entry\n");
    fresh("cmax");
    write("a.cpp", "int a(){return 1;}\n");
    write("b.cpp", "int b(){return 2;}\n");
    write("c.cpp", "int a(); int b(); int main(){return a()+b()==3?0:1;}\n");
    write("build.okay", "target app exe\n sources = a.cpp b.cpp c.cpp\nend\n");
    int rc; string o = sh("-j1 --cache-max 1", &rc);
    check(rc == 0, "build with a tiny cache limit", o);
    int entries = 0;
    if (fs::exists(gRoot / ".okaybuild/cache")) for (auto& e : fs::directory_iterator(gRoot / ".okaybuild/cache")) if (e.is_directory()) ++entries;
    check(entries == 1, "only the newest cache entry is kept", "entries=" + std::to_string(entries));
    o = sh("cache stats", &rc);
    check(rc == 0 && o.find("entries: 1") != string::npos && o.find("limit: 1") != string::npos, "cache stats shows the entry and the limit", o);
    fs::remove(gRoot / ".okaybuild/obj/app/a.cpp.o");
    fs::remove(gRoot / ".okaybuild/obj/app/b.cpp.o");
    fs::remove(gRoot / ".okaybuild/obj/app/c.cpp.o");
    fs::remove(gRoot / ".okaybuild/obj/app/a.cpp.o.d");
    fs::remove(gRoot / ".okaybuild/obj/app/b.cpp.o.d");
    fs::remove(gRoot / ".okaybuild/obj/app/c.cpp.o.d");
    o = sh("-j1", &rc);
    check(rc == 0 && o.find("cache hit") != string::npos && o.find("cache miss") != string::npos, "the kept entry hits and the evicted ones miss", o);
    o = sh("cache clean", &rc);
    check(rc == 0, "cache clean exits 0", o);
    o = sh("cache stats", &rc);
    check(rc == 0 && o.find("entries: 0") != string::npos, "cache stats is empty after clean", o);
    check(!fs::exists(gRoot / ".okaybuild/cache"), "the cache directory is gone");
}

static void testJobserver() {
    printf("test: a jobserver keeps nested okay-build runs inside -j\n");
    auto tree = [&](const string& name) {
        fresh(name);
        write("slot.sh",
              "#!/bin/sh\n"
              "dir=\"$1\"\nout=\"$2\"\nmkdir -p \"$dir\"\n"
              "exec 9>>\"$dir/lock\"\nflock 9\n"
              "cur=$(cat \"$dir/count\" 2>/dev/null || echo 0)\ncur=$((cur+1))\necho \"$cur\" > \"$dir/count\"\n"
              "max=$(cat \"$dir/max\" 2>/dev/null || echo 0)\n"
              "if [ \"$cur\" -gt \"$max\" ]; then echo \"$cur\" > \"$dir/max\"; fi\n"
              "flock -u 9\nsleep 0.3\n"
              "exec 9>>\"$dir/lock\"\nflock 9\n"
              "cur=$(cat \"$dir/count\")\necho $((cur-1)) > \"$dir/count\"\nflock -u 9\n"
              "echo ok > \"$out\"\n");
        fs::permissions(gRoot / "slot.sh", fs::perms::owner_all);
        string slot = (gRoot / "slots").string();
        string child;
        for (int i = 0; i < 4; ++i) {
            string o = "c" + std::to_string(i) + ".out";
            child += "action\n  cmd = ./slot.sh '" + slot + "' " + o + "\n  output = " + o + "\nend\n";
        }
        write("child.okay", child);
        string tool = gTool;
        if (tool.size() >= 2 && tool.front() == '\'' && tool.back() == '\'') tool = tool.substr(1, tool.size() - 2);
        write("parent.okay",
              "action\n  cmd = '" + tool + "' -f child.okay -j8\n  output = one.done\nend\n"
              "action\n  cmd = '" + tool + "' -f child.okay -j8 && echo ok > two.done\n  output = two.done\nend\n"
              "action\n  cmd = echo ok > one.done\n  output = one.done\nend\n");
    };
    // The first child action must produce one.done. Fix: both children echo their own output.
    auto tree2 = [&](const string& name) {
        fresh(name);
        write("slot.sh",
              "#!/bin/sh\n"
              "dir=\"$1\"\nout=\"$2\"\nmkdir -p \"$dir\"\n"
              "exec 9>>\"$dir/lock\"\nflock 9\n"
              "cur=$(cat \"$dir/count\" 2>/dev/null || echo 0)\ncur=$((cur+1))\necho \"$cur\" > \"$dir/count\"\n"
              "max=$(cat \"$dir/max\" 2>/dev/null || echo 0)\n"
              "if [ \"$cur\" -gt \"$max\" ]; then echo \"$cur\" > \"$dir/max\"; fi\n"
              "flock -u 9\nsleep 0.3\n"
              "exec 9>>\"$dir/lock\"\nflock 9\n"
              "cur=$(cat \"$dir/count\")\necho $((cur-1)) > \"$dir/count\"\nflock -u 9\n"
              "echo ok > \"$out\"\n");
        fs::permissions(gRoot / "slot.sh", fs::perms::owner_all);
        string slot = (gRoot / "slots").string();
        string child;
        for (int i = 0; i < 4; ++i) {
            string o = "c" + std::to_string(i) + ".out";
            child += "action\n  cmd = ./slot.sh '" + slot + "' " + o + "\n  output = " + o + "\nend\n";
        }
        write("child.okay", child);
        string tool = gTool;
        if (tool.size() >= 2 && tool.front() == '\'' && tool.back() == '\'') tool = tool.substr(1, tool.size() - 2);
        write("parent.okay",
              "action\n  cmd = mkdir -p one && cp child.okay slot.sh one/ && cd one && '" + tool + "' -f child.okay -j8 && echo ok > ../one.done\n  output = one.done\nend\n"
              "action\n  cmd = mkdir -p two && cp child.okay slot.sh two/ && cd two && '" + tool + "' -f child.okay -j8 && echo ok > ../two.done\n  output = two.done\nend\n");
    };
    tree2("js");
    int rc; string o = sh("-f parent.okay -j2 --jobserver", &rc);
    int mx = 0; { std::ifstream f(gRoot / "slots/max"); f >> mx; }
    check(rc == 0 && mx > 0 && mx <= 2, "nested builds share a pool of 2", o + "\nmax=" + std::to_string(mx));
    tree2("noj");
    o = sh("-f parent.okay -j2", &rc);
    int mx2 = 0; { std::ifstream f(gRoot / "slots/max"); f >> mx2; }
    check(rc == 0 && mx2 >= 4, "without a jobserver the children overlap", o + "\nmax=" + std::to_string(mx2));
    (void)tree;
}

static void testMsvcFlags() {
    printf("test: MSVC flag spelling, /showIncludes deps, response files\n");
    fresh("msvc");
    write("fakecl",
          "#!/bin/sh\n"
          "printf 'ARG %s\\n' \"$@\" >> argv.log\n"
          "for a in \"$@\"; do\n"
          "  case \"$a\" in\n"
          "    @*) python3 -c 'import sys; d=open(sys.argv[1],\"rb\").read();\n"
          "t=d[2:].decode(\"utf-16-le\") if d.startswith(b\"\\xff\\xfe\") else d.decode(\"utf-8\", \"replace\")\n"
          "open(\"argv.log\",\"a\").write(\"\".join(\"RSP \"+ln+\"\\n\" for ln in t.splitlines()))' \"${a#@}\" ;;\n"
          "  esac\n"
          "done\n"
          "out=\n"
          "scan() { case \"$1\" in /Fo*) out=${1#/Fo} ;; /Fe*) out=${1#/Fe} ;; /OUT:*) out=${1#/OUT:} ;; esac; }\n"
          "for a in \"$@\"; do scan \"$a\"; case \"$a\" in @*) python3 -c 'import sys; d=open(sys.argv[1],\"rb\").read(); t=d[2:].decode(\"utf-16-le\") if d.startswith(b\"\\xff\\xfe\") else d.decode(\"utf-8\",\"replace\"); open(\"rsp.decoded\",\"w\").write(t.replace(\"\\r\",\"\"))' \"${a#@}\"; while IFS= read -r line; do scan \"$line\"; done < rsp.decoded ;; esac; done\n"
          "echo 'Note: including file: inc/util.h'\n"
          "echo 'Note: including file:  inc/nested.h'\n"
          "if [ -n \"$out\" ]; then mkdir -p \"$(dirname \"$out\")\"; printf 'obj\\n' > \"$out\"; fi\n"
          "exit 0\n");
    fs::permissions(gRoot / "fakecl", fs::perms::owner_all);
    fs::copy(gRoot / "fakecl", gRoot / "link.exe"); fs::permissions(gRoot / "link.exe", fs::perms::owner_all);
    fs::copy(gRoot / "fakecl", gRoot / "lib.exe"); fs::permissions(gRoot / "lib.exe", fs::perms::owner_all);
    write("inc/util.h", "#define V 1\n");
    write("inc/nested.h", "#define N 1\n");
    write("main.cpp", "int main(){return 0;}\n");
    write("build.okay",
          "toolchain msvc\n cc = ./fakecl\n cxx = ./fakecl\n ld = ./link.exe\n ar = ./lib.exe\n rsp_threshold = 40\nend\n"
          "config debug\n optimize = 0\n debug = on\n define = MODE=debug\nend\n"
          "target app exe\n sources = main.cpp\n include = inc\n define = NAME=app\n libs = user32\n link_flags = -Llibs\nend\n");
    int rc; string o = sh("--config debug -j1 --no-cache", &rc);
    check(rc == 0, "fake cl.exe build exits 0", o);
    string args = readFile(gRoot / "argv.log");
    check(args.find("/showIncludes") != string::npos && args.find("/Od") != string::npos && args.find("/Zi") != string::npos, "compile uses /showIncludes /Od /Zi", args);
    check(args.find("/DMODE=debug") != string::npos && args.find("/DNAME=app") != string::npos && args.find("/Iinc") != string::npos, "defines and includes use /D and /I", args);
    check(args.find("/Fo") != string::npos, "object path uses /Fo", args);
    check(args.find("/OUT:") != string::npos && args.find("/LIBPATH:libs") != string::npos && args.find("user32.lib") != string::npos, "link uses /OUT: /LIBPATH: and name.lib", args);
    check(args.find("RSP ") != string::npos, "a long MSVC command goes through a response file", args);
    bool bom = false;
    if (fs::exists(gRoot / ".okaybuild/rsp")) for (auto& e : fs::directory_iterator(gRoot / ".okaybuild/rsp")) {
        std::ifstream f(e.path(), std::ios::binary); unsigned char b[2] = {}; f.read((char*)b, 2);
        if (b[0] == 0xFF && b[1] == 0xFE) {
            string rest((std::istreambuf_iterator<char>(f)), {});
            string decoded; for (size_t i = 0; i + 1 < rest.size(); i += 2) decoded.push_back(rest[i]);
            bom = decoded.find("/showIncludes") != string::npos || decoded.find("/OUT:") != string::npos || decoded.find("/Fo") != string::npos;
        }
    }
    check(bom, "msvc response file is UTF-16LE with a BOM and decodes to flags");
    write("inc/util.h", "#define V 2\n");
    o = sh("-j1 --no-cache", &rc);
    check(rc == 0 && ran(o) >= 1, "a header named by /showIncludes is a dependency", o);
    write("build.okay",
          "toolchain msvc\n cc = ./fakecl\n cxx = ./fakecl\n ld = ./fakecl\n ar = ./lib.exe\nend\n"
          "target app exe\n sources = main.cpp\nend\n");
    fs::remove(gRoot / "argv.log");
    o = sh("-j1 --no-cache", &rc);
    args = readFile(gRoot / "argv.log");
    check(rc == 0 && args.find("/Fe") != string::npos, "cl.exe as the linker uses /Fe", args + o);
}

// Round 19: MSVC system folders as /external:I with /external:W0 (Microsoft's documented /external options, cl 19.29 and later),
// and `external_includes = off` for an older cl.
static void testMsvcExternalIncludes() {
    printf("test: MSVC system include folders are /external:I with /external:W0\n");
    fresh("msvcext");
    write("fakecl", "#!/bin/sh\nprintf 'ARG %s\\n' \"$@\" >> argv.log\nout=\nfor a in \"$@\"; do case \"$a\" in /Fo*) out=${a#/Fo} ;; /Fe*) out=${a#/Fe} ;; /OUT:*) out=${a#/OUT:} ;; esac; done\n"
                  "echo 'Note: including file: sys/s.h'\nif [ -n \"$out\" ]; then mkdir -p \"$(dirname \"$out\")\"; printf 'obj\\n' > \"$out\"; fi\nexit 0\n");
    fs::permissions(gRoot / "fakecl", fs::perms::owner_all);
    write("sys/s.h", "#define S 1\n"); write("inc/u.h", "#define U 1\n"); write("main.cpp", "int main(){return 0;}\n");
    string tc = "toolchain msvc\n cc = ./fakecl\n cxx = ./fakecl\n ld = ./fakecl\n ar = ./fakecl\n";
    string tg = "target app exe\n sources = main.cpp\n include = inc\n system_include = sys sys2\nend\n";
    write("build.okay", tc + "end\n" + tg);
    int rc; string o = sh("-j1 --no-cache", &rc);
    string args = readFile(gRoot / "argv.log");
    check(rc == 0, "fake cl.exe build with system folders exits 0", o);
    size_t w0 = args.find("ARG /external:W0\n"), e1 = args.find("ARG /external:I\nARG sys\n"), e2 = args.find("ARG /external:I\nARG sys2\n"), pi = args.find("ARG /Iinc\n");
    check(w0 != string::npos && e1 != string::npos && e2 != string::npos, "system folders are /external:I DIR, with /external:W0", args);
    check(pi != string::npos && w0 != string::npos && pi < w0 && w0 < e1 && e1 < e2, "the plain /I folders come first, then /external:W0, then the system folders in order", args);
    check(args.find("ARG /Isys\n") == string::npos, "a system folder is not also a plain /I folder", args);
    write("sys/s.h", "#define S 2\n");
    o = sh("-j1 --no-cache", &rc);
    check(rc == 0 && ran(o) >= 1, "a header in an external folder is still a dependency (/showIncludes lists it)", o);
    fs::remove(gRoot / "argv.log");
    write("build.okay", tc + " external_includes = off\nend\n" + tg);
    o = sh("-j1 --no-cache", &rc); args = readFile(gRoot / "argv.log");
    check(rc == 0 && args.find("ARG /Isys\n") != string::npos && args.find("/external:") == string::npos, "external_includes = off gives plain /I (for cl older than 19.29)", args + o);
    write("build.okay", "target app exe\n sources = main.cpp\n system_include = sys\nend\n");
    o = sh("compdb --toolchain okay-ms", &rc);
    string db = readFile(gRoot / "compile_commands.json");
    check(db.find("external") == string::npos, "our own okay-cl keeps plain /I for system folders", db + o);
}

static void testGraphTargets() {
    printf("test: targets and graph listings, including the link pool\n");
    fresh("graph"); basicProject();
    string o = sh("targets");
    check(o.find("util\tlib") != string::npos && o.find("app\texe") != string::npos, "targets lists the lib and the exe", o);
    o = sh("graph app");
    check(o.find("\tLD\t") != string::npos && o.find("pool=link") != string::npos, "graph shows the link step in the link pool", o);
    check(o.find("src/util.cpp") != string::npos && o.find("deps ") != string::npos, "graph of app includes the library object and edges", o);
    write("build.okay",
          "action\n  cmd = echo hi > note.txt\n  output = note.txt\n  pool = console\nend\n"
          "target app exe\n  sources = missing.cpp\nend\n");
    write("missing.cpp", "int main(){return 0;}\n");
    o = sh("graph");
    check(o.find("pool=console") != string::npos, "console pool is shown", o);
    write("build.okay", "action\n  cmd = echo x > a.txt\n  output = a.txt\n  pool = nope\nend\n");
    int rc; o = sh("", &rc);
    check(rc == 2 && o.find("unknown pool") != string::npos, "unknown pool is an error", o);
}

static void testToolchainAuto() {
    printf("test: toolchain auto and --toolchain pick a detected compiler\n");
    fresh("tcauto");
    write("main.cpp", "int main(){return 0;}\n");
    fs::path bin = gRoot / "probe"; fs::create_directories(bin);
    string gxx = capture("command -v g++", nullptr); while (!gxx.empty() && (gxx.back() == '\n')) gxx.pop_back();
    string gcc = capture("command -v gcc", nullptr); while (!gcc.empty() && (gcc.back() == '\n')) gcc.pop_back();
    fs::create_symlink(gxx, bin / "g++"); fs::create_symlink(gcc, bin / "gcc");
    write("build.okay", "toolchain auto\nend\ntarget app exe\n sources = main.cpp\nend\n");
    int rc; string o = sh("-j1 --search '" + bin.string() + "'", &rc);
    check(rc == 0 && fs::exists(gRoot / "build/app"), "toolchain auto builds with a detected gcc", o);
    o = sh("compdb --search '" + bin.string() + "'", &rc);
    check(readFile(gRoot / "compile_commands.json").find((bin / "g++").string()) != string::npos, "the build uses the detected compiler path", readFile(gRoot / "compile_commands.json"));
    // a hand-set cc is kept
    write("build.okay", "toolchain auto\n cxx = /opt/mine/g++\nend\ntarget app exe\n sources = main.cpp\nend\n");
    o = sh("compdb --search '" + bin.string() + "'", &rc);
    check(readFile(gRoot / "compile_commands.json").find("/opt/mine/g++") != string::npos, "a cxx set by hand wins over detection");
    // --toolchain overrides the manifest, msvc comes from --msvc-root
    write("build.okay", "target app exe\n sources = main.cpp\nend\n");
    fs::create_directories(gRoot / "fakevs/VC/Tools/MSVC/14.40/bin/Hostx64/x64");
    for (const char* n : {"cl.exe", "link.exe", "lib.exe"}) { write(string("fakevs/VC/Tools/MSVC/14.40/bin/Hostx64/x64/") + n, ""); fs::permissions(gRoot / "fakevs/VC/Tools/MSVC/14.40/bin/Hostx64/x64" / n, fs::perms::owner_all); }
    o = sh("compdb --toolchain msvc --msvc-root '" + (gRoot / "fakevs").string() + "'", &rc);
    string db = readFile(gRoot / "compile_commands.json");
    check(rc == 0 && db.find("fakevs/VC/Tools/MSVC/14.40/bin/Hostx64/x64/cl.exe") != string::npos && db.find(".obj") != string::npos, "--toolchain msvc uses the detected cl.exe and .obj", o + db);
    o = sh("compdb --toolchain msvc", &rc);
    check(rc == 2 && o.find("msvc") != string::npos && o.find("not found") != string::npos, "a toolchain that is not installed is an error", o);
    o = sh("compdb --toolchain nosuch", &rc);
    check(rc == 2 && o.find("unknown toolchain") != string::npos, "an unknown toolchain name is an error", o);
    write("build.okay", "toolchain auto\nend\ntarget app exe\n sources = main.cpp\nend\n");
    o = capture("cd '" + gRoot.string() + "' && PATH=/nonexistent " + gTool + " compdb 2>&1", &rc);
    check(rc == 2 && o.find("no compiler found") != string::npos, "toolchain auto with nothing installed says so", o);
}

static void testSharedCache() {
    printf("test: a shared cache dir serves a second build tree, and a damaged entry is a miss\n");
    fresh("sharedcache");
    write("main.cpp", "int main(){return 0;}\n");
    write("build.okay", "target app exe\n sources = main.cpp\nend\n");
    string cd = (gRoot / "shared").string();
    int rc; string o = sh("-j1 --build-dir b1 --cache-dir '" + cd + "'", &rc);
    check(rc == 0 && o.find("cache miss") != string::npos, "first tree misses and fills the shared cache", o);
    check(fs::exists(gRoot / "shared/index") && !fs::exists(gRoot / "b1/.okaybuild/cache"), "entries live in the shared dir, not the build tree");
    o = sh("-j1 --build-dir b2 --cache-dir '" + cd + "'", &rc);
    check(rc == 0 && o.find("cache hit") != string::npos && o.find("cache miss") == string::npos, "a different build tree hits the same entry", o);
    check(system(("'" + (gRoot / "b2/build/app").string() + "'").c_str()) == 0, "program from the second tree runs");
    // environment variable does the same as the option
    o = capture("cd '" + gRoot.string() + "' && OKAY_CACHE_DIR='" + cd + "' " + gTool + " -j1 --build-dir b3 2>&1", &rc);
    check(rc == 0 && o.find("cache hit") != string::npos, "OKAY_CACHE_DIR selects the shared cache", o);
    // damage the stored object: the entry must be refused and rebuilt, not copied
    string key; for (auto& e : fs::directory_iterator(gRoot / "shared")) if (e.is_directory()) key = e.path().filename().string();
    check(!key.empty(), "found a cache entry");
    { std::ofstream f(gRoot / "shared" / key / "obj", std::ios::trunc | std::ios::binary); f << "broken"; }
    o = sh("-j1 --build-dir b4 --cache-dir '" + cd + "'", &rc);
    check(rc == 0 && o.find("cache miss") != string::npos && o.find("cache hit") == string::npos, "a truncated entry is a miss", o);
    o = sh("-j1 --build-dir b5 --cache-dir '" + cd + "'", &rc);
    check(rc == 0 && o.find("cache hit") != string::npos, "the entry was replaced by a good one", o);
    o = sh("cache stats --cache-dir '" + cd + "'", &rc);
    check(rc == 0 && o.find("entries: 1") != string::npos, "cache stats reads the shared dir", o);
}

static void testReportCacheAndJson() {
    printf("test: report shows cache changes in a diff, totals by kind, and a json form\n");
    fresh("rjson");
    write("a.cpp", "int main(){return 0;}\n");
    write("build.okay", "target app exe\n sources = a.cpp\nend\n");
    int rc; string o = sh("-j1", &rc);
    check(rc == 0, "first build", o);
    fs::remove(gRoot / ".okaybuild/obj/app/a.cpp.o"); fs::remove(gRoot / ".okaybuild/obj/app/a.cpp.o.d");
    o = sh("-j1", &rc);
    check(rc == 0 && o.find("cache hit") != string::npos, "second build restores the object from the cache", o);
    o = sh("report diff 1 2", &rc);
    check(rc == 0 && o.find("cache: a.cpp miss -> hit") != string::npos, "diff names a miss that became a hit", o);
    o = sh("report", &rc);
    check(rc == 0 && o.find("by kind:") != string::npos && o.find("CC\t1 step(s)") != string::npos, "report totals time by step kind", o);
    o = sh("report json", &rc);
    check(rc == 0 && o.find("{\"steps\": 1") != string::npos && o.find("\"hits\": 1") != string::npos && o.find("\"kind\": \"CC\"") != string::npos && o.find("\"cache\": \"hit\"") != string::npos, "report json carries steps, hits and per-step cache state", o);
}

static void testTestFilterTimeoutOutput() {
    printf("test: okay-build test can pick programs, shows a failing test's output, and enforces --timeout\n");
    fresh("tfilter");
    write("ok.cpp", "int main(){return 0;}\n");
    write("bad.cpp", "#include <cstdio>\nint main(){puts(\"expected 4 got 5\"); return 3;}\n");
    write("hang.cpp", "#include <unistd.h>\nint main(){sleep(30); return 0;}\n");
    write("app.cpp", "int main(){return 0;}\n");
    write("build.okay",
          "target test_ok exe\n sources = ok.cpp\n test = on\nend\n"
          "target test_bad exe\n sources = bad.cpp\n test = on\nend\n"
          "target test_hang exe\n sources = hang.cpp\n test = on\nend\n"
          "target app exe\n sources = app.cpp\nend\n");
    int rc; string o = sh("test test_ok -j2", &rc);
    check(rc == 0 && o.find("PASS test_ok") != string::npos && o.find("1 tests, 0 failed") != string::npos && o.find("test_bad") == string::npos, "only the named test runs", o);
    o = sh("test app -j2", &rc);
    check(rc == 0 && o.find("PASS app") != string::npos, "any exe can be named", o);
    o = sh("test nosuch", &rc);
    check(rc == 2 && o.find("no test program named 'nosuch'") != string::npos, "an unknown name is an error", o);
    o = sh("test test_bad", &rc);
    check(rc == 1 && o.find("FAIL test_bad exit 3") != string::npos && o.find("| expected 4 got 5") != string::npos, "a failing test shows what it printed", o);
    auto t0 = std::chrono::steady_clock::now();
    o = sh("test test_hang --timeout 1", &rc);
    double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    check(rc == 1 && o.find("FAIL test_hang exit 124") != string::npos && o.find("timed out after 1 s") != string::npos, "a hanging test is killed and reported", o);
    check(secs < 15, "the timeout stopped it long before sleep(30) ended", std::to_string(secs));
}

static void testJunitShardVersions() {
    printf("test: test --junit writes XML, --shard I/N splits the tests, toolchains --versions prints versions\n");
    fresh("tjunit");
    write("ok.cpp", "int main(){return 0;}\n");
    write("bad.cpp", "#include <cstdio>\nint main(){puts(\"x < y & \\\"z\\\"\"); return 3;}\n");
    write("build.okay",
          "target test_a exe\n sources = ok.cpp\n test = on\nend\n"
          "target test_b exe\n sources = bad.cpp\n test = on\nend\n"
          "target test_c exe\n sources = ok.cpp\n test = on\nend\n"
          "target test_d exe\n sources = ok.cpp\n test = on\nend\n");
    int rc; string o = sh("test --junit r.xml -j2", &rc);
    string x = readFile(gRoot / "r.xml");
    check(rc == 1 && x.find("<testsuites tests=\"4\" failures=\"1\">") != string::npos, "junit file counts tests and failures", x);
    check(x.find("<testcase name=\"test_a\" classname=\"okay-build\"/>") != string::npos, "a passing test is an empty testcase", x);
    check(x.find("<failure message=\"exit 3\">x &lt; y &amp; &quot;z&quot;") != string::npos, "a failure carries its escaped output", x);
    o = sh("test --shard 1/2 -j2", &rc);
    check(rc == 0 && o.find("shard 1/2 runs 2 of 4") != string::npos && o.find("PASS test_a") != string::npos && o.find("test_b") == string::npos && o.find("PASS test_c") != string::npos, "shard 1/2 runs the 1st and 3rd sorted tests", o);
    o = sh("test --shard 2/2 -j2", &rc);
    check(rc == 1 && o.find("FAIL test_b") != string::npos && o.find("PASS test_d") != string::npos && o.find("test_a") == string::npos, "shard 2/2 runs the rest", o);
    o = sh("test --shard 3/2", &rc);
    check(rc == 2 && o.find("--shard wants I/N") != string::npos, "a bad shard is an error", o);
    o = sh("test --shard 5/8 -j2", &rc);
    check(rc == 0 && o.find("0 tests, 0 failed") != string::npos, "an empty shard passes", o);
    o = sh("toolchains --versions", &rc);
    check(rc == 0 && (o.find("\tversion=") != string::npos || o.find("found") == string::npos), "found toolchains show a version", o);
}

static void testMsvcVersionChoice() {
    printf("test: several MSVC installs: highest version by number, --msvc-version pins one\n"); fresh("msvcver");
    for (const char* v : {"14.9.1", "14.10.2", "14.2.0"}) {
        string d = string("vs/VC/Tools/MSVC/") + v + "/bin/Hostx64/x64/";
        for (const char* n : {"cl.exe", "link.exe"}) { write(d + n, ""); fs::permissions(gRoot / d / n, fs::perms::owner_all); }
    }
    string root = "--msvc-root '" + (gRoot / "vs").string() + "'";
    int rc; string o = sh("toolchains --versions " + root, &rc);
    check(rc == 0 && o.find("MSVC/14.10.2/") != string::npos && o.find("version=14.10.2") != string::npos, "14.10.2 beats 14.9.1 (numeric, not text, order)", o);
    o = sh("toolchains --versions --msvc-version 14.9 " + root, &rc);
    check(rc == 0 && o.find("version=14.9.1") != string::npos, "a pinned prefix picks that install", o);
    o = sh("toolchains --msvc-version 15 " + root, &rc);
    check(rc == 0 && o.find("msvc\tmissing") != string::npos, "a pin that matches nothing leaves msvc missing", o);
}

static void testToolHelpers() {
    printf("test: okay-build tool copy, hash, pack, unpack, list\n"); fresh("tool");
    write("src/a.txt", "alpha\n"); write("src/sub/b.bin", string("b\0b", 3)); write("src/sub/deep/c.txt", "");
    int rc; string o = sh("tool pack src out/p.okpk", &rc);
    check(rc == 0 && o.find("3 file(s)") != string::npos, "pack reports the files", o);
    string first = readFile(gRoot / "out/p.okpk");
    sh("tool pack src out/p2.okpk");
    check(first == readFile(gRoot / "out/p2.okpk") && first.compare(0, 4, "OKPK") == 0, "packing twice gives identical bytes", "");
    o = sh("tool list out/p.okpk", &rc);
    check(rc == 0 && o.find("\ta.txt") != string::npos && o.find("\tsub/b.bin") != string::npos && o.find("\t3\tsub/b.bin") != string::npos, "list shows size and path", o);
    o = sh("tool unpack out/p.okpk back", &rc);
    check(rc == 0 && readFile(gRoot / "back/a.txt") == "alpha\n" && readFile(gRoot / "back/sub/b.bin") == string("b\0b", 3) && fs::exists(gRoot / "back/sub/deep/c.txt"), "unpack restores the folder", o);
    o = sh("tool pack src src/self.okpk", &rc);
    sh("tool pack src src/self.okpk");
    o = sh("tool list src/self.okpk", &rc);
    check(o.find("self.okpk") == string::npos, "a pack inside its own folder does not contain itself", o);
    { string d = first; d[d.size() - 1] ^= 1; std::ofstream(gRoot / "out/bad.okpk", std::ios::binary) << d; }
    o = sh("tool unpack out/bad.okpk bad", &rc);
    check(rc == 2 && o.find("damaged") != string::npos, "a flipped byte is caught", o);
    { string d = first.substr(0, first.size() - 3); std::ofstream(gRoot / "out/cut.okpk", std::ios::binary) << d; }
    o = sh("tool unpack out/cut.okpk cut", &rc);
    check(rc == 2 && o.find("cut short") != string::npos, "a cut file is caught", o);
    { string d = "OKPK"; d += string("\1\0\0\0\1\0\0\0", 8); d += string("\5\0\0\0../x", 9); d += string("\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0", 16); std::ofstream(gRoot / "out/evil.okpk", std::ios::binary) << d; }
    o = sh("tool unpack out/evil.okpk evil", &rc);
    check(rc == 2 && o.find("unsafe path") != string::npos && !fs::exists(gRoot / "x"), "a path that climbs out is refused", o);
    o = sh("tool copy src/a.txt c/d/a.copy", &rc);
    check(rc == 0 && readFile(gRoot / "c/d/a.copy") == "alpha\n" && !fs::exists(gRoot / "c/d/a.copy.partial"), "copy makes folders and leaves no partial", o);
    o = sh("tool hash src/a.txt src/a.txt", &rc);
    check(rc == 0 && o.substr(0, 16) == o.substr(o.find('\n') + 1, 16) && o.find("  src/a.txt") == 16, "hash prints 16 hex digits and the name", o);
    o = sh("tool copy nosuch x", &rc);
    check(rc == 2 && o.find("cannot read") != string::npos, "copy of a missing file fails", o);
    // from an importer: pack a folder as a tracked step
    string tool = gTool;
    write("build.okay", "importer pk\n pattern = src/a.txt\n output = out/{stem}.k\n cmd = '" + tool + "' tool copy {input} {output}\nend\n");
    o = sh("-j1", &rc);
    check(rc == 0 && readFile(gRoot / "out/a.k") == "alpha\n", "an importer can use tool copy", o);
}

static void testCompressedCache() {
    printf("test: --cache-compress stores smaller entries, hits restore the exact object, damage is a miss\n"); fresh("zcache");
    string body; for (int i = 0; i < 400; ++i) body += "static const int v" + std::to_string(i) + " = " + std::to_string(i * 7) + ";\n";
    write("a.cpp", body + "int main(){return v3 - 21;}\n");
    write("build.okay", "target app exe\n sources = a.cpp\nend\n");
    string cd = (gRoot / "zc").string();
    int rc; string o = sh("-j1 --cache-dir '" + cd + "' --cache-compress", &rc);
    check(rc == 0, "build with compression works", o);
    string exe1 = readFile(gRoot / "build/app");
    uint64_t packedBytes = 0, rawBytes = 0;
    for (auto& e : fs::directory_iterator(cd)) if (e.is_directory()) {
        packedBytes += fs::file_size(e.path() / "obj");
        check(readFile(e.path() / "meta").find("\nlz\n") != string::npos, "meta marks the entry as compressed", "");
    }
    for (auto& e : fs::recursive_directory_iterator(gRoot / ".okaybuild/obj")) if (e.is_regular_file() && e.path().extension() == ".o") rawBytes += fs::file_size(e.path());
    check(packedBytes > 0 && packedBytes * 2 < rawBytes, "the compressed object is less than half the raw one", std::to_string(packedBytes) + " vs " + std::to_string(rawBytes));
    fs::remove_all(gRoot / "build"); fs::remove_all(gRoot / ".okaybuild/obj"); fs::remove(gRoot / ".okaybuild/state");
    o = sh("-j1 --cache-dir '" + cd + "'", &rc);
    check(rc == 0 && o.find("cache hit") != string::npos && readFile(gRoot / "build/app") == exe1, "a hit restores a byte-identical program (no flag needed to read)", o);
    // damage: flip one byte in the stored object. It must be a miss that recompiles, never a bad object.
    for (auto& e : fs::directory_iterator(cd)) if (e.is_directory()) { string d = readFile(e.path() / "obj"); d[d.size() / 2] ^= 0x55; std::ofstream(e.path() / "obj", std::ios::binary | std::ios::trunc) << d; }
    fs::remove_all(gRoot / "build"); fs::remove_all(gRoot / ".okaybuild/obj"); fs::remove(gRoot / ".okaybuild/state");
    o = sh("-j1 --cache-dir '" + cd + "' --cache-compress", &rc);
    check(rc == 0 && o.find("cache hit") == string::npos && readFile(gRoot / "build/app") == exe1, "a damaged entry is a miss and the rebuild is identical", o);
    // empty and incompressible inputs through the importer-less path: round trip via a source with random-ish bytes
    string noise; unsigned x = 12345; for (int i = 0; i < 3000; ++i) { x = x * 1103515245u + 12345u; noise += "0x" + std::to_string(x >> 8) + ","; }
    write("b.cpp", "const unsigned long long t[] = {" + noise + "0};\nint main(){return t[0] != 0 ? 0 : 1;}\n");
    write("build.okay", "target app exe\n sources = b.cpp\nend\n");
    o = sh("-j1 --cache-dir '" + cd + "' --cache-compress", &rc);
    string exe2 = readFile(gRoot / "build/app");
    fs::remove_all(gRoot / "build"); fs::remove_all(gRoot / ".okaybuild/obj"); fs::remove(gRoot / ".okaybuild/state");
    o = sh("-j1 --cache-dir '" + cd + "'", &rc);
    check(rc == 0 && o.find("cache hit") != string::npos && readFile(gRoot / "build/app") == exe2, "noisy data survives a compressed round trip", o);
}

static void testLzFormat() {
    printf("test: OKLZ compression round-trips edge cases and refuses damage\n"); fresh("lz");
    string noise; unsigned x = 7; for (int i = 0; i < 70000; ++i) { x = x * 1103515245u + 12345u; noise += (char)(x >> 16); }
    string mixed; for (int i = 0; i < 300; ++i) mixed += "abcabcabc" + std::to_string(i % 17) + string(i % 40, 'q');
    struct C { const char* name; string data; } cases[] = {{"empty", ""}, {"one", "x"}, {"three", "abc"}, {"four", "aaaa"}, {"zeros", string(1 << 20, '\0')},
        {"noise", noise}, {"mixed", mixed}, {"far", noise.substr(0, 60000) + noise.substr(0, 60000)}};
    for (auto& c : cases) {
        std::ofstream(gRoot / "in", std::ios::binary | std::ios::trunc) << c.data;
        int rc1, rc2; sh(string("tool z in z.bin"), &rc1); sh("tool unz z.bin out", &rc2);
        check(rc1 == 0 && rc2 == 0 && readFile(gRoot / "out") == c.data, string("round trip: ") + c.name, "");
        if (string(c.name) == "zeros") check(fs::file_size(gRoot / "z.bin") < 8000, "a megabyte of zeros packs small", std::to_string(fs::file_size(gRoot / "z.bin")));
    }
    // every truncation and a spread of single-byte flips of a real block must be refused or (only if the flip hits nothing that matters) never crash
    std::ofstream(gRoot / "in", std::ios::binary | std::ios::trunc) << mixed; sh("tool z in z.bin");
    string z = readFile(gRoot / "z.bin"); int refused = 0, tried = 0;
    for (size_t cut = 0; cut < z.size(); cut += z.size() / 40 + 1) { std::ofstream(gRoot / "t.bin", std::ios::binary | std::ios::trunc) << z.substr(0, cut); int rc; sh("tool unz t.bin o2", &rc); ++tried; if (rc == 2) ++refused; }
    check(refused == tried, "every truncated block is refused", std::to_string(refused) + "/" + std::to_string(tried));
    refused = tried = 0;
    for (size_t at = 0; at < z.size(); at += z.size() / 40 + 1) { string d = z; d[at] ^= 0x20; std::ofstream(gRoot / "t.bin", std::ios::binary | std::ios::trunc) << d; int rc; sh("tool unz t.bin o2", &rc); ++tried; if (rc == 2 || (rc == 0 && readFile(gRoot / "o2") == mixed)) ++refused; } // a flipped distance inside a repeated run can legitimately give the same bytes
    check(refused == tried, "a flipped byte is refused or still gives the exact original (never wrong bytes, never a crash)", std::to_string(refused) + "/" + std::to_string(tried));
}

static void testQuotedDefine() {
    printf("test: a define may hold a double quote when written as \\\"\n"); fresh("qdef");
    write("a.cpp", "#include <cstdio>\nint main(){puts(GREETING); return 0;}\n");
    write("build.okay", "target app exe\n sources = a.cpp\n define = \"GREETING=\\\"hello world\\\"\"\nend\n");
    int rc; string o = sh("-j1", &rc);
    check(rc == 0, "a define with escaped quotes compiles", o);
    o = capture("'" + (gRoot / "build/app").string() + "'", &rc);
    check(o == "hello world\n", "the program sees the string", o);
    write("build.okay", "target app exe\n sources = a.cpp\n define = GREETING=\\\"hi\\\"\nend\n");
    o = sh("-j1", &rc);
    check(rc == 0 && ran(o) >= 1, "changing it rebuilds", o);
}

static void testMeasuredMemory() {
    printf("test: --memory-mb uses each step's measured peak from the last run\n"); fresh("memmeas");
    write("hog.cpp", "#include <cstdio>\n#include <cstdlib>\n#include <cstring>\n#include <fcntl.h>\n#include <unistd.h>\n"
        "static void note(const char* s){ int fd = open(\"log.txt\", O_WRONLY|O_APPEND|O_CREAT, 0644); if (write(fd, s, 2) < 0) {} close(fd); }\n"
        "int main(int c, char** v){ size_t mb = (size_t)atoi(v[1]); char* p = (char*)malloc(mb << 20); memset(p, 1, mb << 20); note(\"s\\n\"); usleep(400000); note(\"e\\n\");\n"
        " FILE* f = fopen(v[2], \"w\"); fputs(p[100] == 1 ? \"x\" : \"y\", f); fclose(f); return 0; }\n");
    int rc0 = system(("cd '" + gRoot.string() + "' && g++ -O0 hog.cpp -o hog").c_str()); check(rc0 == 0, "hog compiles");
    string man; for (int i = 0; i < 3; ++i) man += "action\n  cmd = ./hog 150 o" + std::to_string(i) + "\n  output = o" + std::to_string(i) + "\nend\n";
    write("build.okay", man);
    auto maxConc = [&]() { string l = readFile(gRoot / "log.txt"); int cur = 0, mx = 0; for (size_t i = 0; i + 1 < l.size(); i += 2) { cur += l[i] == 's' ? 1 : -1; mx = std::max(mx, cur); } return mx; };
    int rc; string o = sh("--memory-mb 400 -j3", &rc);
    check(rc == 0 && maxConc() == 3, "first run has nothing measured, so all three overlap", o + "\nconc=" + std::to_string(maxConc()));
    string mem = readFile(gRoot / ".okaybuild/memory");
    long kb = 0; { auto at = mem.find("o0\t"); if (at != string::npos) kb = atol(mem.c_str() + at + 3); }
    check(mem.compare(0, 18, "okaybuild-memory 1") == 0 && kb >= 150 * 1024 && kb < 400 * 1024, "the measured peak of o0 is saved and near 150 MiB", mem);
    for (int i = 0; i < 3; ++i) fs::remove(gRoot / ("o" + std::to_string(i)));
    fs::remove(gRoot / "log.txt");
    o = sh("--memory-mb 400 -j3", &rc);
    check(rc == 0 && maxConc() == 2, "second run: 3 x ~150 MiB does not fit in 400, so at most two overlap", o + "\nconc=" + std::to_string(maxConc()));
    for (int i = 0; i < 3; ++i) fs::remove(gRoot / ("o" + std::to_string(i)));
    fs::remove(gRoot / "log.txt");
    o = sh("-j3", &rc);
    check(rc == 0 && maxConc() == 3, "without --memory-mb the measurement is not used", o);
    o = sh("--memory-mb 0", &rc);
    check(rc == 2 && o.find("--memory-mb wants") != string::npos, "a bad value is an error", o);
}

static void testPathMap() {
    printf("test: toolchain path_map = on makes objects independent of where the tree sits\n");
    auto mk = [&](const string& name, bool on) {
        fresh(name);
        write("inc/h.hpp", "#pragma once\ninline const char* hfile(){ return __FILE__; }\n");
        write("a.cpp", "#include \"h.hpp\"\n#include <cstdio>\nint main(){ printf(\"%s %s\\n\", __FILE__, hfile()); return 0; }\n");
        write("build.okay", string("toolchain\n") + (on ? " path_map = on\n" : "") + "end\ntarget app exe\n sources = a.cpp\n include = inc\nend\n");
    };
    mk("pmA", true); fs::path a = gRoot;
    int rc; string o = sh("-j1", &rc); check(rc == 0, "tree A builds", o);
    string objA = readFile(a / ".okaybuild/obj/app/a.cpp.o");
    o = capture("'" + (a / "build/app").string() + "'", &rc);
    check(o == "/okay-src/a.cpp /okay-src/inc/h.hpp\n", "__FILE__ is the mapped absolute spelling in the .cpp and the header", o);
    mk("pmB", true); fs::path b = gRoot; string cd = (a.parent_path() / "okaybuild_test_pmcache").string(); fs::remove_all(cd);
    sh("-j1 --cache-dir '" + cd + "' --no-stat", &rc);
    check(readFile(b / ".okaybuild/obj/app/a.cpp.o") == objA, "the same sources in another folder give a byte-identical object", "");
    gRoot = a; fs::remove_all(a / "build"); fs::remove_all(a / ".okaybuild");
    sh("-j1 --cache-dir '" + cd + "'", &rc); gRoot = b; fs::remove_all(b / ".okaybuild"); fs::remove_all(b / "build");
    o = sh("-j1 --cache-dir '" + cd + "'", &rc);
    check(rc == 0 && o.find("cache hit") != string::npos, "the second folder hits the first folder's cache entry", o);
    fs::remove_all(cd);
    mk("pmOff", false);
    sh("-j1", &rc); o = capture("'" + (gRoot / "build/app").string() + "'", &rc);
    check(o == "a.cpp inc/h.hpp\n", "without path_map the relative spelling stays", o);
}

static int countEntries(const fs::path& d) { int n = 0; std::error_code ec; if (!fs::is_directory(d, ec)) return -1; for (auto& e : fs::directory_iterator(d)) if (e.is_directory() && e.path().filename().string().find(".tmp") == string::npos) ++n; return n; }
static void testRemoteCacheFolder() {
    printf("test: --remote-cache DIR shares cache entries through a folder (same keys), pull and push, read-only, damage\n");
    string base = (fs::temp_directory_path() / "okaybuild_test_remote").string(); fs::remove_all(base);
    string R = base + "/shared", cA = base + "/cacheA", cB = base + "/cacheB", cC = base + "/cacheC";
    auto tree = [&](const string& name, const string& body) { fresh(name); write("a.cpp", body); write("build.okay", "target app exe\n sources = a.cpp\nend\n"); };
    tree("rcA", "int main(){return 3;}\n");
    int rc; string o = sh("-j1 --cache-dir '" + cA + "'", &rc);
    check(rc == 0 && countEntries(R) == -1, "without --remote-cache nothing is written to the shared folder", o);
    fs::remove_all(cA); fs::remove_all(gRoot / ".okaybuild"); fs::remove_all(gRoot / "build");
    o = sh("-j1 --cache-dir '" + cA + "' --remote-cache '" + R + "'", &rc);
    check(rc == 0 && countEntries(R) == 1, "a miss compiles and publishes one entry to the shared folder", o + "\n" + std::to_string(countEntries(R)));
    string exeA = readFile(gRoot / "build/app");
    tree("rcB", "int main(){return 3;}\n");
    o = sh("-j1 --cache-dir '" + cB + "' --remote-cache '" + R + "' -v", &rc);
    check(rc == 0 && o.find("cache hit") != string::npos && o.find("remote") != string::npos, "another tree with an empty local cache gets a remote hit", o);
    check(readFile(gRoot / "build/app") == exeA, "the program from the remote hit is identical", "");
    check(countEntries(cB) == 1, "the entry is pulled into the local cache too", std::to_string(countEntries(cB)));
    tree("rcC", "int main(){return 4;}\n");
    o = sh("-j1 --cache-dir '" + cC + "' --remote-cache '" + R + "' --remote-cache-readonly", &rc);
    check(rc == 0 && countEntries(R) == 1 && countEntries(cC) == 1, "read-only: compiles, keeps a local entry, publishes nothing", o);
    // damage the remote entry: it must be ignored (a miss), the build still works, and a normal push repairs it
    string key; for (auto& e : fs::directory_iterator(R)) if (e.is_directory()) key = e.path().filename().string();
    { std::ofstream(fs::path(R) / key / "obj", std::ios::binary | std::ios::trunc) << "x"; }
    tree("rcD", "int main(){return 3;}\n");
    o = sh("-j1 --cache-dir '" + base + "/cacheD' --remote-cache '" + R + "'", &rc);
    check(rc == 0 && o.find("cache hit") == string::npos && readFile(gRoot / "build/app") == exeA, "a damaged remote entry is a miss and the rebuild is identical", o);
    tree("rcE", "int main(){return 3;}\n");
    o = sh("-j1 --cache-dir '" + base + "/cacheE' --remote-cache '" + R + "' -v", &rc);
    check(rc == 0 && o.find("cache hit") != string::npos, "the damaged entry was replaced by the push", o);
    // environment variable and an unusable folder
    tree("rcF", "int main(){return 3;}\n");
    setenv("OKAY_REMOTE_CACHE", R.c_str(), 1);
    o = sh("-j1 --cache-dir '" + base + "/cacheF' -v", &rc); unsetenv("OKAY_REMOTE_CACHE");
    check(rc == 0 && o.find("remote") != string::npos, "OKAY_REMOTE_CACHE works like the option", o);
    tree("rcG", "int main(){return 3;}\n");
    write("notafolder", "x");
    o = sh("-j1 --cache-dir '" + base + "/cacheG' --remote-cache '" + (gRoot / "notafolder").string() + "'", &rc);
    check(rc == 0 && o.find("remote cache") != string::npos, "an unusable shared folder is a warning, not a failure", o);
    fs::remove_all(base);
}

static void testImporters() {
    printf("test: importer blocks rebuild only changed assets, settings change rebuilds all, failures leave no output\n"); fresh("imp");
    write("tools/conv.sh", "echo \"$1\" >> imports.log\nif grep -q FAIL \"$1\"; then echo half > \"$2\"; exit 1; fi\n{ printf '%s|' \"$3\"; cat \"$1\"; } > \"$2\"\n");
    auto manifest = [&](const string& settings) {
        write("build.okay", "importer text\n pattern = assets/*.txt\n output = out/{stem}.bin\n cmd = sh tools/conv.sh {input} {output} {settings}\n settings = " + settings + "\n inputs = tools/conv.sh\nend\n");
    };
    write("assets/a.txt", "AAA\n"); write("assets/b.txt", "BBB\n"); write("assets/c.txt", "CCC\n"); write("assets/skip.png", "x\n");
    manifest("q1");
    int rc; string o = sh("-j2", &rc);
    check(rc == 0 && ran(o) == 3, "first build imports the 3 .txt files only", o);
    check(readFile(gRoot / "out/b.bin") == "q1|BBB\n", "importer output has settings and content", readFile(gRoot / "out/b.bin"));
    check(!fs::exists(gRoot / "out/skip.bin") && !fs::exists(gRoot / "out/b.partial.bin"), "non-matching file ignored, no partial file left");
    o = sh("--explain", &rc); check(rc == 0 && ran(o) == 0, "no-op imports nothing", o);
    fs::remove(gRoot / "imports.log");
    write("assets/b.txt", "BBB2\n"); o = sh("--explain", &rc);
    check(ran(o) == 1 && o.find("assets/b.txt changed") != string::npos, "only the changed asset is rebuilt", o);
    check(readFile(gRoot / "imports.log") == "assets/b.txt\n", "importer command ran for b only", readFile(gRoot / "imports.log"));
    fs::remove(gRoot / "imports.log"); manifest("q2"); o = sh("--explain");
    check(ran(o) == 3 && o.find("command line changed") != string::npos, "changed importer settings rebuild all", o);
    check(readFile(gRoot / "out/a.bin") == "q2|AAA\n", "new settings applied");
    fs::remove(gRoot / "imports.log"); fs::remove(gRoot / "out/a.bin"); o = sh("--explain");
    check(ran(o) == 1 && o.find("out/a.bin is missing") != string::npos, "a deleted output rebuilds only it", o);
    fs::remove(gRoot / "imports.log"); write("assets/d.txt", "DDD\n"); o = sh();
    check(ran(o) == 1 && fs::exists(gRoot / "out/d.bin"), "a new asset is picked up", o);
    write("tools/conv.sh", "echo \"$1\" >> imports.log\n{ printf '%s|' \"$3\"; cat \"$1\"; } > \"$2\"\n"); o = sh("--explain");
    check(ran(o) == 4 && o.find("tools/conv.sh changed") != string::npos, "a changed importer tool rebuilds everything", o);
    // a failing importer leaves nothing behind, and a later fix works
    write("tools/conv.sh", "if grep -q FAIL \"$1\"; then echo half > \"$2\"; exit 1; fi\n{ printf '%s|' \"$3\"; cat \"$1\"; } > \"$2\"\n");
    write("assets/c.txt", "FAIL\n"); o = sh("-j1", &rc);
    check(rc == 1 && o.find("FAILED") != string::npos, "failing importer fails the build", o);
    check(!fs::exists(gRoot / "out/c.bin") && !fs::exists(gRoot / "out/c.partial.bin"), "no half-written output after a failure");
    write("assets/c.txt", "CCC3\n"); o = sh("", &rc);
    check(rc == 0 && readFile(gRoot / "out/c.bin") == "q2|CCC3\n", "fixing the asset builds it", o);
    // recursive pattern, {dir}, depfile-free; unknown keys and missing fields are errors
    fresh("imp2"); write("tools/conv.sh", "cat \"$1\" > \"$2\"\n");
    write("assets/x/y.dat", "Y\n"); write("assets/z.dat", "Z\n");
    write("build.okay", "importer d\n pattern = assets/**/*.dat\n output = out/{dir}/{name}.o\n cmd = sh tools/conv.sh {input} {output}\nend\n");
    o = sh("-j2", &rc); check(rc == 0 && readFile(gRoot / "out/x/y.dat.o") == "Y\n" && readFile(gRoot / "out/z.dat.o") == "Z\n", "** walks sub directories and {dir} keeps them", o);
    o = sh("targets", &rc); check(o.find("out/x/y.dat.o") != string::npos || rc == 0, "targets lists without crashing", o);
    write("build.okay", "importer d\n pattern = a/*.x\n cmd = true\nend\n");
    o = sh("", &rc); check(rc == 2 && o.find("has no output") != string::npos, "importer without output is an error", o);
    write("build.okay", "importer d\n pattern = a/*.x\n output = same.bin\n cmd = true\nend\n");
    o = sh("", &rc); check(rc == 2 && o.find("every file would write the same output") != string::npos, "one output for every file is an error", o);
}
static int countOf(const string& hay, const string& needle) { int n = 0; for (size_t p = 0; (p = hay.find(needle, p)) != string::npos; p += needle.size()) ++n; return n; }
static void testPerConfigDirsAndTrace() {
    printf("test: outdir with {config} keeps each configuration apart, and --trace writes Chrome trace JSON\n"); fresh("cfgdir"); basicProject();
    write("build.okay", "outdir = build/{config}\nconfig debug\n optimize = 0\nend\nconfig release\n optimize = 2\nend\n"
          "target util lib\n sources = src/util.cpp\n export_include = inc\nend\ntarget app exe\n sources = src/main.cpp\n deps = util\nend\n");
    int rc; string o = sh("-j2 --config debug", &rc);
    check(rc == 0 && ran(o) == 4 && fs::exists(gRoot / "build/debug/app") && !fs::exists(gRoot / "build/release"), "debug builds into build/debug only", o);
    check(fs::exists(gRoot / ".okaybuild/obj/debug/util/src/util.cpp.o"), "objects live under .okaybuild/obj/debug");
    o = sh("-j2 --config release", &rc);
    check(rc == 0 && ran(o) == 4 && fs::exists(gRoot / "build/release/app") && fs::exists(gRoot / "build/debug/app"), "release builds beside it and leaves debug alone", o);
    o = sh("--config debug", &rc); check(ran(o) == 0, "going back to debug rebuilds nothing", o);
    o = sh("", &rc); check(ran(o) == 0, "no --config uses the first configuration (debug), still up to date", o);
    o = sh("clean --config release", &rc); check(!fs::exists(gRoot / "build/release/app") && fs::exists(gRoot / "build/debug/app"), "clean --config release removes only that program folder", o);
    fresh("nocfg"); basicProject();
    write("build.okay", "outdir = out/{config}\ntarget util lib\n sources = src/util.cpp\n export_include = inc\nend\ntarget app exe\n sources = src/main.cpp\n deps = util\nend\n");
    o = sh("", &rc); check(rc == 0 && fs::exists(gRoot / "out/default/app"), "without any config block the folder is named default", o);
    // trace
    fresh("trace"); basicProject();
    o = sh("-j2 --trace out/trace.json", &rc);
    string t = readFile(gRoot / "out/trace.json");
    check(rc == 0 && t.find("\"traceEvents\"") != string::npos && countOf(t, "\"ph\":\"X\"") == 4, "trace has one complete event per step", t);
    check(t.find("\"cat\":\"CC\"") != string::npos && t.find("\"cat\":\"LD\"") != string::npos && t.find("src/util.cpp") != string::npos, "events carry kind and step name", t);
    check(t.find("\"dur\":") != string::npos && t.find("\"ts\":") != string::npos && t.find("\"tid\":1") != string::npos, "events have ts, dur and a worker row", t);
    check(!fs::exists(gRoot / "out/trace.json.tmp") && countOf(t, "{") == countOf(t, "}") && countOf(t, "[") == countOf(t, "]"), "no temp file, braces balance");
    o = sh("--trace out/noop.json", &rc); t = readFile(gRoot / "out/noop.json");
    check(ran(o) == 0 && t.find("\"traceEvents\"") != string::npos && countOf(t, "\"ph\":\"X\"") == 0, "a no-op run writes a trace with no steps", t);
    write("src/main.cpp", "#include \"nope.h\"\nint main(){}\n"); o = sh("-j1 --trace out/fail.json", &rc);
    t = readFile(gRoot / "out/fail.json"); check(rc == 1 && countOf(t, "\"ph\":\"X\"") >= 1, "a failed build still writes its trace", o + t);
    // importer outputs can be waited on with a target's needs
    fresh("impneeds"); write("assets/a.txt", "1\n"); write("tools/c.sh", "cat \"$1\" > \"$2\"\n"); write("src/m.cpp", "int main(){return 0;}\n");
    write("build.okay", "importer t\n pattern = assets/*.txt\n output = out/{stem}.bin\n cmd = sh tools/c.sh {input} {output}\nend\ntarget m exe\n sources = src/m.cpp\n needs = out/a.bin\nend\n");
    o = sh("-j2 m", &rc); check(rc == 0 && fs::exists(gRoot / "out/a.bin") && fs::exists(gRoot / "build/m"), "a target can need an importer output", o);
}

// ---- the CMake reader (`okay-build cmake`) and `okay-build ctest`
static void cmakeProject() {
    write("CMakeLists.txt",
        "cmake_minimum_required(VERSION 3.16)\n"
        "project(Demo VERSION 1.2.3 LANGUAGES CXX)\n"
        "set(CMAKE_CXX_STANDARD 17)\n"
        "option(DEMO_FANCY \"fancy\" OFF)\n"
        "option(DEMO_BREAK \"stop\" OFF)\n"
        "if(DEMO_BREAK)\n  message(FATAL_ERROR \"asked to stop\")\nendif()\n"
        "add_compile_options(-Wall)\n"
        "set(DEMO_VERSION_DEFINE DEMO_VERSION=\"${PROJECT_VERSION}\")   # a quote inside an unquoted word\n"
        "if(DEMO_FANCY)\n  set(_extra src/fancy.cpp)\nelse()\n  set(_extra \"\")\nendif()\n"
        "add_library(core STATIC src/core.cpp src/c_part.c ${_extra})\n"
        "target_include_directories(core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)\n"
        "target_compile_definitions(core PUBLIC CORE_PUBLIC=1 PRIVATE CORE_PRIV=2)\n"
        "add_library(demo::core ALIAS core)\n"
        "add_library(viaiface INTERFACE)\n"
        "target_compile_definitions(viaiface INTERFACE VIA_IFACE=3)\n"
        "set_source_files_properties(src/core.cpp PROPERTIES COMPILE_DEFINITIONS \"${DEMO_VERSION_DEFINE}\")\n"
        "list(APPEND _l a b c)\nlist(LENGTH _l _n)\nstring(REGEX REPLACE \"^D(.*)$\" \"\\\\1\" _x \"Demo\")\n"
        "set(_good 0)\nif(\"${_x}\" STREQUAL \"emo\" AND _n EQUAL 3 AND NOT DEFINED NOPE AND (DEMO_FANCY OR NOT DEMO_FANCY) AND \"x${_n}\" MATCHES \"^x[0-9]$\")\n  set(_good 1)\nendif()\n"
        "add_executable(app src/main.cpp)\n"
        "target_link_libraries(app PRIVATE demo::core viaiface)\nset_target_properties(app PROPERTIES OUTPUT_NAME renamed_app)\n"
        "target_compile_definitions(app PRIVATE CHECK_GOOD=${_good})\n"
        "add_library(extra INTERFACE)\ntarget_include_directories(extra INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/incx)\n"
        "find_path(_sysinc stdio.h)\ntarget_include_directories(app PRIVATE ${_sysinc} \"$<TARGET_PROPERTY:extra,INTERFACE_INCLUDE_DIRECTORIES>\")\n"
        "target_compile_definitions(app PRIVATE OUT_DIR=\"${CMAKE_CURRENT_BINARY_DIR}/x\")\n"
        "add_executable(ghost src/ghost.cpp)\n"
        "enable_testing()\n"
        "add_subdirectory(tests)\n");
    write("include/core.h", "#pragma once\nconst char* core_version();\nint core_pub();\n");
    write("src/core.cpp", "#include \"core.h\"\n#ifndef CORE_PRIV\n#error private define missing\n#endif\nextern \"C\" int c_part();\nconst char* core_version(){return DEMO_VERSION;}\nint core_pub(){return CORE_PRIV + c_part() - 1;}\n");
    write("incx/extra.h", "#pragma once\n#define FROM_EXTRA 4\n");
    write("src/c_part.c", "int c_part(void){return 1;}\n");
    write("src/fancy.cpp", "int fancy(){return 9;}\n");
    write("src/main.cpp", "#include \"core.h\"\n#include <extra.h>\n#include <cstring>\n#if FROM_EXTRA != 4\n#error include folder from TARGET_PROPERTY missing\n#endif\n#if CHECK_GOOD != 1\n#error the if() conditions were evaluated wrongly\n#endif\n#if VIA_IFACE != 3 || CORE_PUBLIC != 1\n#error interface or public definitions did not arrive\n#endif\nint main(){return std::strcmp(core_version(), \"1.2.3\") == 0 && core_pub() == 2 && std::strstr(OUT_DIR, \"/ctest/x\") != nullptr ? 0 : 1;}\n");
    write("tests/CMakeLists.txt",
        "function(demo_test name)\n  add_executable(test_${name} test_${name}.cpp)\n  target_link_libraries(test_${name} PRIVATE demo::core)\n  add_test(NAME ${name} COMMAND test_${name} ${ARGN})\nendfunction()\n"
        "demo_test(ok)\ndemo_test(args one two)\ndemo_test(cwd)\ndemo_test(fail)\nset_tests_properties(fail PROPERTIES WILL_FAIL TRUE)\n"
        "demo_test(skip)\nset_tests_properties(skip PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 30)\n"
        "add_test(NAME shell COMMAND sh -c \"exit 0\")\n"
        "foreach(_n a b)\n  add_test(NAME loop_${_n} COMMAND sh -c \"test ${_n} = ${_n}\")\nendforeach()\n"
        "add_test(NAME really_fails COMMAND sh -c \"echo boom; exit 3\")\n"
        "add_test(NAME by_path COMMAND $<TARGET_FILE:test_ok>)\nadd_test(NAME app_runs COMMAND app)\n"
        "add_test(NAME env_ok COMMAND sh -c \"test \\\"$DEMO_VAR\\\" = hello\")\nset_tests_properties(env_ok PROPERTIES ENVIRONMENT \"DEMO_VAR=hello\" LABELS \"fast;env\")\n"
        "add_test(NAME first_step COMMAND sh -c \"echo one > order.txt\")\nadd_test(NAME second_step COMMAND sh -c \"grep -q one order.txt && echo two >> order.txt\")\n"
        "set_tests_properties(second_step PROPERTIES DEPENDS first_step LABELS slowish)\n"
        "add_test(NAME slow COMMAND sh -c \"sleep 5\")\nset_tests_properties(slow PROPERTIES TIMEOUT 1)\n");
    write("tests/test_ok.cpp", "#include \"core.h\"\n#include <cstring>\nint main(){return std::strcmp(core_version(), \"1.2.3\") == 0 ? 0 : 1;}\n");
    write("tests/test_args.cpp", "#include <cstring>\nint main(int c, char** v){return c == 3 && !std::strcmp(v[1], \"one\") && !std::strcmp(v[2], \"two\") ? 0 : 1;}\n");
    write("tests/test_cwd.cpp", "#include <cstdio>\nint main(){FILE* f = std::fopen(\"cwd_marker\", \"w\"); if (!f) return 1; std::fclose(f); return 0;}\n");
    write("tests/test_fail.cpp", "int main(){return 1;}\n");
    write("tests/test_skip.cpp", "int main(){return 77;}\n");
}
static void testCmakeReader() {
    printf("test: okay-build cmake reads CMakeLists.txt itself; ctest runs the add_test lines\n");
    fresh("cmakeread"); cmakeProject();
    int rc; string o = sh("cmake . -o build.okay --audit", &rc);
    check(rc == 0 && o.find("written") != string::npos, "cmake writes a manifest", o);
    string man = readFile(gRoot / "build.okay");
    check(man.find("target core lib") != string::npos && man.find("target app exe") != string::npos && man.find("target test_args exe") != string::npos, "libraries and programs (also from a function in a subfolder)", man);
    check(man.find("target demo::core") == string::npos && man.find("target viaiface") == string::npos, "an ALIAS and an INTERFACE library are not targets of their own", man);
    check(man.find("file_define = src/core.cpp \"DEMO_VERSION=\\\"1.2.3\\\"\"") != string::npos, "a per-file definition with quotes is written", man);
    check(man.find("-Wall") != string::npos && man.find("-std=gnu++17") != string::npos, "directory options and the language standard", man);
    check(man.find(" /usr/include ") == string::npos && man.find(" /usr/include\n") == string::npos, "the compiler's own include folder is not passed as -I", man);
    check(man.find("{bin}/x") != string::npos, "CMAKE_CURRENT_BINARY_DIR reads {bin}", man);
    check(man.find("fancy.cpp") == string::npos, "an option that is off leaves its source out", man);
    check(o.find("skipped target   ghost: missing source src/ghost.cpp") != string::npos, "audit names the target it could not write", o);
    check(man.find("target ghost") == string::npos, "a target with a missing source is not written", man);
    check(o.find("tests declared") != string::npos && o.find("options           2 declared") != string::npos, "audit counts tests and options", o);
    o = sh("cmake . -o fancy.okay --opt DEMO_FANCY=ON", &rc); string fm = readFile(gRoot / "fancy.okay");
    check(rc == 0 && fm.find("src/fancy.cpp") != string::npos, "--opt NAME=VALUE changes an option the way -D does", fm);
    o = sh("cmake . -o stop.okay --opt DEMO_BREAK=ON", &rc);
    check(rc == 2 && o.find("asked to stop") != string::npos, "message(FATAL_ERROR) stops the read with its text", o);
    o = sh("cmake . -o rel.okay --build-type Release", &rc); string rm = readFile(gRoot / "rel.okay");
    check(rm.find("-O3") != string::npos && rm.find("NDEBUG") != string::npos, "--build-type Release adds -O3 and NDEBUG", rm);
    sh("-f build.okay compdb");
    { string cdb = readFile(gRoot / "compile_commands.json");
      auto at = cdb.find("\"file\": \"src/c_part.c\""); auto e = at == string::npos ? at : cdb.find('}', at);
      string row = at == string::npos ? "" : cdb.substr(at, e - at);
      check(at != string::npos && row.find("-std=") == string::npos && row.find("-Wall") != string::npos, "a C file does not get the C++ standard flag but keeps the other flags", row); }
    // build and run the tests
    o = sh("-f build.okay -j2 app", &rc); check(rc == 0, "the generated manifest builds the program (checks defines and if() at compile time)", o);
    check(system(("'" + (gRoot / "build/renamed_app").string() + "'").c_str()) == 0, "the program runs under its OUTPUT_NAME");
    o = sh("-f build.okay ctest -j2 '^(ok|args|cwd|fail|skip|shell|loop_.|by_path|app_runs)$'", &rc);
    check(rc == 0, "ctest passes the passing tests", o);
    check(o.find("PASS ok") != string::npos && o.find("PASS args") != string::npos && o.find("PASS loop_a") != string::npos && o.find("PASS by_path") != string::npos, "PASS lines", o);
    check(o.find("PASS app_runs") != string::npos, "a test that names a program by its target runs the renamed file", o);
    check(o.find("PASS fail") != string::npos, "WILL_FAIL: a failing command is a pass", o);
    check(o.find("SKIP skip") != string::npos && o.find("1 skipped") != string::npos, "SKIP_RETURN_CODE gives a skip", o);
    check(fs::exists(gRoot / "build/ctest/tests/cwd_marker"), "the default working folder is <build>/ctest/<folder>", o);
    o = sh("-f build.okay ctest -R 'env_ok|step' -j4 --junit out/j.xml", &rc);
    check(rc == 0 && o.find("PASS env_ok") != string::npos && o.find("PASS second_step") != string::npos, "ENVIRONMENT reaches the test and DEPENDS orders two tests even with -j4", o);
    { string x = readFile(gRoot / "out/j.xml"); check(x.find("<testsuite name=\"ctest\" tests=\"3\" failures=\"0\"") != string::npos && x.find("name=\"first_step\"") != string::npos && x.find("time=\"") != string::npos, "--junit writes one testcase per ctest with its time", x); }
    o = sh("-f build.okay ctest -R step -E second", &rc); check(rc == 0 && o.find("1 tests") != string::npos && o.find("first_step") != string::npos && o.find("second_step") == string::npos, "-E drops what matches", o);
    o = sh("-f build.okay ctest -L slowish", &rc); check(rc == 0 && o.find("1 tests") != string::npos && o.find("second_step") != string::npos, "-L picks tests by label", o);
    o = sh("-f build.okay ctest -L fast -L slowish", &rc); check(rc == 0 && o.find("2 tests") != string::npos, "-L may be given twice (either label)", o);
    write("loop.okay", "ctest a\n cmd = true\n depends = b\nend\nctest b\n cmd = true\n depends = a\nend\n"); o = sh("-f loop.okay ctest", &rc);
    check(rc == 2 && o.find("depend on each other") != string::npos, "a DEPENDS loop is an error, not a hang", o);
    write("fail.okay", "ctest f\n cmd = sh -c \"echo bad; exit 2\"\nend\nctest s\n cmd = sh -c \"exit 77\"\n skip_code = 77\nend\n"); sh("-f fail.okay ctest --junit out/k.xml");
    { string x = readFile(gRoot / "out/k.xml"); check(x.find("<failure message=\"exit 2\">") != string::npos && x.find("bad") != string::npos && x.find("<skipped") != string::npos, "junit has failure text and skipped", x); }
    o = sh("-f build.okay ctest really_fails", &rc);
    check(rc == 1 && o.find("FAIL really_fails exit 3") != string::npos && o.find("| boom") != string::npos, "a failing test shows exit code and output", o);
    o = sh("-f build.okay ctest slow", &rc);
    check(rc == 1 && o.find("timed out after 1 s") != string::npos, "TIMEOUT kills a test that runs too long", o);
    o = sh("-f build.okay ctest nomatchhere", &rc);
    check(rc == 2 && o.find("no ctest matches") != string::npos, "a filter that matches nothing is an error", o);
    // ctest block errors
    write("bad.okay", "ctest t\n  cmd = true\n  bogus = 1\nend\n"); o = sh("-f bad.okay ctest", &rc);
    check(rc == 2 && o.find("unknown ctest key") != string::npos, "unknown ctest key is an error", o);
    write("bad2.okay", "target a exe\n sources = src/main.cpp\n file_flag = src/main.cpp\nend\n"); o = sh("-f bad2.okay graph", &rc);
    check(rc == 2 && o.find("file_flag takes a source path") != string::npos, "file_flag needs words", o);
    // a manifest with file_flag / file_define / file_include by hand: only that file gets them
    write("h/x.h", "#pragma once\n#define FROM_H 5\n");
    write("one.cpp", "#include <x.h>\n#ifndef ONLY_ONE\n#error per-file define missing\n#endif\nint one(){return FROM_H;}\n");
    write("two.cpp", "#ifdef ONLY_ONE\n#error per-file define leaked\n#endif\nint two(){return 2;}\n");
    write("m.cpp", "int one(); int two(); int main(){return one()+two()==7?0:1;}\n");
    write("pf.okay", "target m exe\n sources = one.cpp two.cpp m.cpp\n file_define = one.cpp ONLY_ONE=1\n file_include = one.cpp h\n file_flag = two.cpp -Wall -Wextra\nend\n");
    o = sh("-f pf.okay -j2", &rc); check(rc == 0, "per-file define and include apply to that file only", o);
}

static void testCmakeSyntax() {
    printf("test: okay-build cmake: comments, bracket arguments, macros, functions, lists, conditions\n");
    fresh("cmakesyntax");
    write("CMakeLists.txt",
        "# a line comment\n#[[ a block\ncomment (with parens) ]]\nproject(S VERSION 4.5)\n"
        "set(RAW [=[raw \"text\" ${NOT_EXPANDED} ; stays]=])\n"
        "macro(m1 x)\n  set(OUT_${x} yes)\nendmacro()\nm1(foo)\n"
        "function(f1 v)\n  set(INNER local)\n  set(${v} made PARENT_SCOPE)\nendfunction()\nf1(RES)\n"
        "foreach(i RANGE 3)\n  list(APPEND R ${i})\nendforeach()\nlist(LENGTH R n)\nlist(GET R -1 last)\n"
        "string(TOUPPER \"abc\" up)\nstring(REPLACE \"-\" \"_\" under \"a-b-c\")\nstring(SUBSTRING \"abcdef\" 1 3 sub)\n"
        "set(parts \"x;y;z\")\nforeach(p IN LISTS parts)\n  if(p STREQUAL \"y\")\n    break()\n  endif()\n  set(before_y ${p})\nendforeach()\n"
        "if(NOT DEFINED INNER AND NOT DEFINED NOPE AND \"${R}\" STREQUAL \"0;1;2;3\" AND (1 LESS 2) AND 3 VERSION_GREATER 2.9 AND \"x\" IN_LIST parts)\n  set(ALLGOOD ok)\nelse()\n  set(ALLGOOD bad)\nendif()\n"
        "if(0)\n  set(WRONG_BRANCH 1)\nelseif(ON)\n  set(ELSEIF_OK 1)\nelse()\n  set(WRONG_BRANCH 1)\nendif()\n"
        "add_executable(t m.cpp)\n"
        "target_compile_definitions(t PRIVATE N=${n} LAST=${last} MACRO=${OUT_foo} FUNC=${RES} UP=${up} UNDER=${under} SUB=${sub} BEFORE=${before_y} ALL=${ALLGOOD} ELIF=${ELSEIF_OK} \"RAWTXT=${RAW}\" VER=${PROJECT_VERSION})\n");
    write("m.cpp", "int main(){}\n");
    int rc; string o = sh("cmake . -o b.okay --audit", &rc); string man = readFile(gRoot / "b.okay");
    check(rc == 0, "reads", o);
    for (const char* want : {"N=4", "LAST=3", "MACRO=yes", "FUNC=made", "UP=ABC", "UNDER=a_b_c", "SUB=bcd", "BEFORE=x", "ALL=ok", "ELIF=1", "VER=4.5"})
        check(man.find(string(" ") + want) != string::npos, string("define ") + want, man);
    check(man.find("WRONG_BRANCH") == string::npos, "no wrong branch ran");
    check(man.find("raw \\\"text\\\" ${NOT_EXPANDED} ; stays") != string::npos || man.find("raw \\\"text\\\" ${NOT_EXPANDED}") != string::npos, "a [[bracket]] argument is not expanded", man);
    write("CMakeLists.txt", "add_executable(t m.cpp\n"); o = sh("cmake . -o c.okay", &rc);
    check(rc == 2 && o.find("missing ')'") != string::npos, "a missing parenthesis is an error with the line", o);
    write("CMakeLists.txt", "if(ON)\nadd_executable(t m.cpp)\n"); o = sh("cmake . -o c.okay", &rc);
    check(rc == 2 && o.find("no endif") != string::npos, "an if without endif is an error", o);
}

static void testSharedObjectLibs() {
    printf("test: shared and object libraries (manifest and from CMake)\n");
    fresh("sharedobj");
    write("sh.cpp", "int shared_value(){return 40;}\n");
    write("ob.cpp", "int object_value(){return 2;}\nstruct Reg{Reg(){}} reg_unused;\n");
    write("st.cpp", "int static_value(){return 1;}\n");
    write("m.cpp", "int shared_value(); int object_value(); int static_value(); int main(){return shared_value()+object_value()+static_value()==43?0:1;}\n");
    write("build.okay", "target sh shared\n sources = sh.cpp\nend\ntarget ob object\n sources = ob.cpp\nend\ntarget st lib\n sources = st.cpp\nend\ntarget m exe\n sources = m.cpp\n deps = sh ob st\nend\n");
    int rc; string o = sh("-j2", &rc);
    check(rc == 0 && fs::exists(gRoot / "build/libsh.so") && fs::exists(gRoot / "build/libob.a"), "a shared library makes a .so and an object library an archive", o);
    check(system(("cd / && env -u LD_LIBRARY_PATH '" + (gRoot / "build/m").string() + "' >/dev/null").c_str()) == 0, "the program finds the .so through its rpath with no LD_LIBRARY_PATH");
    string cdb; sh("compdb"); cdb = readFile(gRoot / "compile_commands.json");
    check(cdb.find("-fPIC") != string::npos, "shared library sources get -fPIC", cdb);
    write("bad.okay", "target x weird\nend\n"); o = sh("-f bad.okay graph", &rc); check(rc == 2 && o.find("exe|lib|shared|object") != string::npos, "unknown kind is an error", o);
    // from CMake
    write("CMakeLists.txt", "project(P)\nadd_library(sh SHARED sh.cpp)\nadd_library(ob OBJECT ob.cpp)\nadd_library(st STATIC st.cpp)\nadd_executable(m m.cpp)\ntarget_link_libraries(m PRIVATE sh ob st)\n");
    o = sh("cmake . -o c.okay", &rc); string man = readFile(gRoot / "c.okay");
    check(rc == 0 && man.find("target sh shared") != string::npos && man.find("target ob object") != string::npos && man.find("target st lib") != string::npos, "cmake writes shared and object libraries", man);
    fs::remove_all(gRoot / "build"); fs::remove_all(gRoot / ".okaybuild");
    o = sh("-f c.okay -j2", &rc); check(rc == 0 && system(("cd / && env -u LD_LIBRARY_PATH '" + (gRoot / "build/m").string() + "'").c_str()) == 0, "the CMake-derived manifest builds and runs", o);
}

static void testFetchAndSha256() {
    printf("test: SHA-256, pinned fetch (git commit and tarball), FetchContent from CMake\n");
    fresh("fetch");
    write("abc.txt", "abc"); write("empty.txt", ""); { std::ofstream f(gRoot / "million.txt", std::ios::binary); string chunk(1000, 'a'); for (int i = 0; i < 1000; ++i) f << chunk; }
    string o = sh("tool sha256 abc.txt empty.txt million.txt");
    check(o.find("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad  abc.txt") != string::npos, "SHA-256 of abc matches the published value", o);
    check(o.find("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855  empty.txt") != string::npos, "SHA-256 of nothing matches", o);
    check(o.find("cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0  million.txt") != string::npos, "SHA-256 of a million a's matches (many blocks)", o);
    // a tarball with a pin
    write("src/pkg-1.0/lib.cpp", "int from_pkg(){return 6;}\n"); write("src/pkg-1.0/pkg.h", "#pragma once\n");
    int rc; sh("tool pack src out/not_used.okpk"); // (just proves tool still works beside sha256)
    string tarcmd = "cd '" + gRoot.string() + "/src' && tar -czf ../pkg.tar.gz pkg-1.0"; check(system(tarcmd.c_str()) == 0, "tar available for the test");
    string pin = sh("tool sha256 pkg.tar.gz"); pin = pin.substr(0, 64);
    write("t.okay", "fetch pkg\n url = file://" + gRoot.string() + "/pkg.tar.gz\n sha256 = " + pin + "\n dir = deps/pkg\nend\ntarget a lib\n sources = deps/pkg/lib.cpp\nend\n");
    o = sh("-f t.okay build", &rc); check(rc != 0 && o.find("run okay-build fetch pkg") != string::npos, "a build never downloads and says how to", o);
    o = sh("-f t.okay fetch", &rc); check(rc == 0 && fs::exists(gRoot / "deps/pkg/lib.cpp") && o.find("sha256 checked") != string::npos, "fetch downloads, checks and unpacks (strip 1)", o);
    o = sh("-f t.okay fetch", &rc); check(rc == 0 && o.find("already in") != string::npos, "a second fetch does nothing", o);
    o = sh("-f t.okay build", &rc); check(rc == 0, "the build then works", o);
    string bad = pin; bad[0] = bad[0] == '0' ? '1' : '0';
    write("t2.okay", "fetch pkg2\n url = file://" + gRoot.string() + "/pkg.tar.gz\n sha256 = " + bad + "\n dir = deps/pkg2\nend\n");
    o = sh("-f t2.okay fetch", &rc); check(rc == 2 && o.find("nothing was unpacked") != string::npos && !fs::exists(gRoot / "deps/pkg2"), "a wrong pin refuses and leaves no folder", o);
    write("t3.okay", "fetch p3\n url = file://" + gRoot.string() + "/pkg.tar.gz\nend\n"); o = sh("-f t3.okay graph", &rc); check(rc == 2 && (o.find("needs either git") != string::npos || o.find("sha256") != string::npos), "url without sha256 is refused at load", o);
    // git: a local repository, pinned by commit
    string g = "cd '" + gRoot.string() + "' && rm -rf repo && mkdir repo && cd repo && git init -q && git config user.email a@b && git config user.name n && echo 'int g(){return 1;}' > g.cpp && git add g.cpp && git commit -q -m one && git config uploadpack.allowAnySHA1InWant true";
    if (system(g.c_str()) == 0) {
        string commit = sh("tool sha256 abc.txt"); (void)commit; FILE* p = popen(("cd '" + gRoot.string() + "/repo' && git rev-parse HEAD").c_str(), "r"); char b[64] = {}; size_t n = fread(b, 1, 40, p); pclose(p); string c(b, n);
        write("g.okay", "fetch gitpkg\n git = file://" + gRoot.string() + "/repo\n commit = " + c + "\n dir = deps/gitpkg\nend\n");
        o = sh("-f g.okay fetch", &rc); check(rc == 0 && fs::exists(gRoot / "deps/gitpkg/g.cpp") && !fs::exists(gRoot / "deps/gitpkg/.git") && o.find("git commit checked") != string::npos, "git fetch by commit, checked, history dropped", o);
        write("g2.okay", "fetch gitbad\n git = file://" + gRoot.string() + "/repo\n commit = main\n dir = deps/gitbad\nend\n");
        o = sh("-f g2.okay fetch", &rc); check(rc == 2 && o.find("40 hex digits") != string::npos, "a branch name is not a pin", o);
    }
    // FetchContent in CMake files becomes a fetch block
    write("CMakeLists.txt", "project(F)\ninclude(FetchContent)\nFetchContent_Declare(pkg URL file://" + gRoot.string() + "/pkg.tar.gz URL_HASH SHA256=" + pin + ")\nFetchContent_MakeAvailable(pkg)\nadd_library(l STATIC ${pkg_SOURCE_DIR}/lib.cpp)\ntarget_include_directories(l PUBLIC ${pkg_SOURCE_DIR})\n");
    fs::remove_all(gRoot / "_deps");
    o = sh("cmake . -o c.okay --audit", &rc); string man = readFile(gRoot / "c.okay");
    check(rc == 0 && man.find("fetch pkg") != string::npos && man.find("sha256 = " + pin) != string::npos && man.find("dir = _deps/pkg-src") != string::npos && man.find("target l lib") != string::npos && man.find("sources = _deps/pkg-src/lib.cpp") != string::npos, "FetchContent_Declare gives a fetch block and the target is written", man + o);
    o = sh("-f c.okay fetch", &rc); check(rc == 0 && fs::exists(gRoot / "_deps/pkg-src/lib.cpp"), "and fetch then works from it", o);
    o = sh("-f c.okay -j2", &rc); check(rc == 0, "and it builds", o);
}

static void testOnlyAffectedTestsRebuild() {
    printf("test: touching one header rebuilds only the programs that include it, then ctest runs without building\n");
    fresh("affected");
    write("a.h", "#pragma once\ninline int av(){return 1;}\n"); write("b.h", "#pragma once\ninline int bv(){return 2;}\n");
    write("ta.cpp", "#include \"a.h\"\nint main(){return av()==1?0:1;}\n"); write("tb.cpp", "#include \"b.h\"\nint main(){return bv()==2?0:1;}\n");
    write("build.okay", "target ta exe\n sources = ta.cpp\nend\ntarget tb exe\n sources = tb.cpp\nend\nctest ta\n cmd = {target:ta}\nend\nctest tb\n cmd = {target:tb}\nend\n");
    int rc; string o = sh("-j2 ctest", &rc); check(rc == 0 && ran(o) == 4, "first ctest builds both programs (2 compiles, 2 links) and runs them", o);
    o = sh("-j2 ctest", &rc); check(rc == 0 && ran(o) == 0, "second ctest builds nothing", o);
    sleepMs(); write("a.h", "#pragma once\ninline int av(){return 1;} // edited\n");
    o = sh("-j2 --explain ctest", &rc); check(rc == 0 && ran(o) == 1 && o.find("CC ta.cpp") != string::npos && o.find("CC tb.cpp") == string::npos && o.find("LD") == string::npos, "only the compile of the program that includes the edited header runs (a comment-only edit is a cache hit with the same object, so no relink)", o);
    write("a.h", "#pragma once\ninline int av(){return 99;}\n");
    o = sh("-j2 --explain ctest", &rc); check(ran(o) == 2 && o.find("CC tb.cpp") == string::npos && o.find("LD tb") == string::npos, "a real edit recompiles and relinks only ta", o);
    o = sh("-j2 ctest", &rc); check(rc == 1 && o.find("FAIL ta") != string::npos && o.find("PASS tb") != string::npos, "the rebuilt program's result is what ctest reports", o);
}

// The engine writes ui_library_data.cpp while CMake configures (file(READ) of assets/ui/*.okaydata, string(APPEND), file(WRITE) of a
// .new file, then `cmake -E copy_if_different`). The reader must do the same itself, never run cmake, and the manifest must carry the file.
static void testConfigureTimeFiles() {
    printf("test: files written while the CMake files are read (file(WRITE), cmake -E copy_if_different) become sources\n");
    fresh("cfggen");
    write("CMakeLists.txt", R"CM(cmake_minimum_required(VERSION 3.16)
project(gen CXX)
set(NAMES alpha beta)
set(_out "${CMAKE_CURRENT_BINARY_DIR}/data.cpp")
set(_t "// generated\n#include <cstring>\nconst char* Data(const char* n) {\n")
foreach(_n ${NAMES})
    set(_f "${PROJECT_SOURCE_DIR}/data/${_n}.txt")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_f}")
    file(READ "${_f}" _c)
    string(APPEND _t "    if (!std::strcmp(n, \"${_n}\")) return R\"D(${_c})D\";\n")
endforeach()
string(APPEND _t "    return \"\";\n}\n")
file(WRITE "${_out}.new" "${_t}")
execute_process(COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_out}.new" "${_out}" RESULT_VARIABLE _rc)
if(NOT _rc EQUAL 0)
    message(FATAL_ERROR "copy_if_different failed")
endif()
file(READ "${_out}" _back)
if(NOT _back STREQUAL _t)
    message(FATAL_ERROR "reading the generated file back gave other text")
endif()
add_executable(app main.cpp)
target_sources(app PRIVATE "${_out}")
)CM");
    write("data/alpha.txt", "say \"hi\" # not a comment; a \\ backslash\n\ttab");
    write("data/beta.txt", "one");
    write("main.cpp", "#include <cstdio>\n#include <cstring>\nconst char* Data(const char*);\n"
                      "int main(){ if (std::strcmp(Data(\"alpha\"), \"say \\\"hi\\\" # not a comment; a \\\\ backslash\\n\\ttab\")) return 3; std::puts(Data(\"beta\")); return 0; }\n");
    // a cmake on PATH that leaves a mark: the reader must not run it
    write("fakebin/cmake", "#!/bin/sh\ntouch '" + (gRoot / "cmake-was-run").string() + "'\nexit 1\n");
    fs::permissions(gRoot / "fakebin/cmake", fs::perms::owner_all);
    int rc; string pathPre = "PATH='" + (gRoot / "fakebin").string() + "':\"$PATH\" ";
    string o = capture("cd '" + gRoot.string() + "' && " + pathPre + gTool + " cmake . -o build.okay --audit 2>&1", &rc);
    string man = readFile(gRoot / "build.okay");
    check(rc == 0 && o.find("skipped target   app") == string::npos && man.find("target app exe") != string::npos, "a target with a source written while reading is written", o + man);
    check(!fs::exists(gRoot / "cmake-was-run"), "the reader does cmake -E copy_if_different itself and never runs cmake", o);
    check(man.find("generate {bin}/data.cpp") != string::npos && man.find("{bin}/data.cpp") != string::npos, "the manifest carries the generated file", man);
    check(o.find("generated files   2") != string::npos, "audit counts the generated files (data.cpp and data.cpp.new)", o);
    check(man.find("buildfile") != string::npos && man.find("data/beta.txt") != string::npos && man.find("CMakeLists.txt") != string::npos, "the manifest reruns the reader when a CMake file or a configure input changes", man);
    o = sh("-f build.okay -j2 app", &rc);
    check(rc == 0, "the program builds with the generated source", o);
    check(readFile(gRoot / "build/ctest/data.cpp").find("R\"D(one)D\"") != string::npos, "the generated file is written under the build folder ({bin})", readFile(gRoot / "build/ctest/data.cpp"));
    string run = capture("'" + (gRoot / "build/app").string() + "'", &rc);
    check(rc == 0 && run == "one\n", "quotes, '#', ';', a backslash and a tab survive the manifest (the program checks them)", run + " rc=" + std::to_string(rc));
    long long before = mtimeNs(gRoot / "build/ctest/data.cpp");
    o = sh("-f build.okay -j2 app", &rc);
    check(rc == 0 && ran(o) == 0 && mtimeNs(gRoot / "build/ctest/data.cpp") == before, "a second build does nothing and leaves the generated file alone", o);
    sleepMs(); write("data/beta.txt", "two");
    o = sh("-f build.okay -j2 --explain app", &rc);
    check(rc == 0 && o.find("regenerating") != string::npos && ran(o) == 2 && o.find("CC main.cpp") == string::npos, "editing a configure input rereads the CMake files and recompiles only the generated file, then relinks", o);
    run = capture("'" + (gRoot / "build/app").string() + "'", &rc);
    check(rc == 0 && run == "two\n", "the program has the new text", run);
    o = sh("cmake . -o plain.okay --no-regen", &rc);
    check(rc == 0 && readFile(gRoot / "plain.okay").find("buildfile") == string::npos, "--no-regen writes no buildfile block", readFile(gRoot / "plain.okay"));
    write("bad.okay", "generate {bin}/x.cpp\n  text = \"\\q\"\nend\n");
    o = sh("-f bad.okay targets", &rc);
    check(rc == 2 && o.find("unknown escape") != string::npos, "a bad escape in generated text is an error with its line", o);
}
// The commands cmake/OkayModules.cmake needs (it writes modules_enabled.cpp and groups the engine sources). Each expect() stops the read
// with FATAL_ERROR when the reader gives another value, so rc 0 means every value was right.
static void testCmakeModuleCommands() {
    printf("test: okay-build cmake: properties, parse_arguments, while, list(TRANSFORM), separate_arguments, folder globs, DEFER\n");
    fresh("cmakemods");
    write("mods/a/m.txt", "a"); write("mods/b/m.txt", "b"); write("mods/c/other.txt", "c");
    write("libs/libfakelib.a", "!<arch>\n");
    write("main.cpp", "int main(){\n#if defined(LATE_DEF) && defined(SRC_DEF) && SRC_DEF == 2\nreturn 0;\n#else\nreturn 1;\n#endif\n}\n");
    write("CMakeLists.txt", R"CM(cmake_minimum_required(VERSION 3.16)
project(mods CXX)
function(expect name want)
    if(NOT "${${name}}" STREQUAL "${want}")
        message(FATAL_ERROR "${name} is '${${name}}', want '${want}'")
    endif()
endfunction()
file(GLOB found "${CMAKE_SOURCE_DIR}/mods/*/m.txt")
list(LENGTH found n)
expect(n 2)
file(GLOB rel RELATIVE "${CMAKE_SOURCE_DIR}" "${CMAKE_SOURCE_DIR}/mods/*/m.txt")
expect(rel "mods/a/m.txt;mods/b/m.txt")
file(RELATIVE_PATH rp "${CMAKE_SOURCE_DIR}/mods" "${CMAKE_SOURCE_DIR}/mods/a/m.txt")
expect(rp "a/m.txt")
function(declare name)
    cmake_parse_arguments(D "CORE" "KIND" "REQUIRES;SOURCES" ${ARGN})
    set_property(GLOBAL APPEND PROPERTY ALL_NAMES "${name}")
    set_property(GLOBAL PROPERTY REQ_${name} "${D_REQUIRES}")
    set(core_${name} "${D_CORE}" PARENT_SCOPE)
    set(kind_${name} "${D_KIND}" PARENT_SCOPE)
    if(DEFINED D_SOURCES)
        set(had_sources_${name} yes PARENT_SCOPE)
    endif()
    set(unparsed_${name} "${D_UNPARSED_ARGUMENTS}" PARENT_SCOPE)
endfunction()
declare(one CORE KIND lib REQUIRES x y extra_ignored)
declare(two REQUIRES one stray)
get_property(names GLOBAL PROPERTY ALL_NAMES)
expect(names "one;two")
get_property(req GLOBAL PROPERTY REQ_two)
expect(req "one;stray")
get_property(isset GLOBAL PROPERTY NOT_THERE SET)
expect(isset 0)
expect(core_one TRUE)
expect(core_two FALSE)
expect(kind_one lib)
expect(had_sources_one "")
expect(unparsed_one "")
set(i 0)
set(seen "")
while(i LESS 10)
    list(APPEND seen ${i})
    math(EXPR i "${i} + 1")
    if(i EQUAL 3)
        break()
    endif()
endwhile()
expect(seen "0;1;2")
set(l " a " "b " " c")
list(TRANSFORM l STRIP)
expect(l "a;b;c")
list(TRANSFORM l APPEND ".x" OUTPUT_VARIABLE l2)
expect(l2 "a.x;b.x;c.x")
list(TRANSFORM l2 REPLACE "^(.)\\.x$" "\\1y")
expect(l2 "ay;by;cy")
list(TRANSFORM l TOUPPER REGEX "^[ab]$")
expect(l "A;B;c")
separate_arguments(words UNIX_COMMAND "src/a.cpp  'with space.cpp' \"q d\" b\\ c")
expect(words "src/a.cpp;with space.cpp;q d;b c")
add_executable(app main.cpp)
get_target_property(srcs app SOURCES)
expect(srcs "${CMAKE_SOURCE_DIR}/main.cpp")
get_target_property(sd app SOURCE_DIR)
expect(sd "${CMAKE_SOURCE_DIR}")
get_target_property(none app NO_SUCH_PROPERTY)
expect(none "none-NOTFOUND")
set_property(SOURCE main.cpp APPEND PROPERTY COMPILE_DEFINITIONS SRC_DEF=2)
add_compile_definitions(LATE_DEF)
find_library(FAKE_LIB fakelib PATHS "${CMAKE_SOURCE_DIR}/libs")
expect(FAKE_LIB "${CMAKE_SOURCE_DIR}/libs/libfakelib.a")
find_library(NO_LIB surely_not_a_library_name_okb)
expect(NO_LIB "NO_LIB-NOTFOUND")
function(at_end)
    set_property(GLOBAL PROPERTY DEFERRED_RAN "${done_before_end}")
endfunction()
cmake_language(DEFER CALL at_end)
set(done_before_end yes)
cmake_language(CALL expect done_before_end yes)
if(NOT CMAKE_VERSION VERSION_LESS 3.19)
    set(new_enough yes)
endif()
expect(new_enough yes)
math(EXPR m "(7 + 3) * 2 - 10 / 3 % 2 + (1 << 4) - -1")
expect(m 36)
math(EXPR h "255" OUTPUT_FORMAT HEXADECIMAL)
expect(h 0xff)
)CM");
    int rc; string o = sh("cmake . -o build.okay --audit", &rc);
    check(rc == 0, "every expect() in the CMake file got its value", o);
    check(o.find("not understood    0") != string::npos, "nothing in the file is left not understood", o);
    string man = readFile(gRoot / "build.okay");
    check(man.find("LATE_DEF") != string::npos, "add_compile_definitions after a target still applies to it (CMake reads it at generate time)", man);
    check(man.find("file_define = main.cpp SRC_DEF=2") != string::npos, "set_property(SOURCE ... APPEND PROPERTY COMPILE_DEFINITIONS) is a per-file definition", man);
    o = sh("-f build.okay app", &rc);
    check(rc == 0 && system(("'" + (gRoot / "build/app").string() + "'").c_str()) == 0, "the program sees both definitions", o);
    write("loop/CMakeLists.txt", "cmake_minimum_required(VERSION 3.16)\nproject(l CXX)\nset(go TRUE)\nwhile(go)\nendwhile()\n");
    o = capture("cd '" + (gRoot / "loop").string() + "' && " + gTool + " cmake . -o b.okay 2>&1", &rc);
    check(rc == 2 && o.find("while() ran 100000 times") != string::npos, "an endless while() stops with its line", o);
}
// Review of the configure-time files (PR #1194): a generated file stays inside the build folder, read-only commands write nothing,
// and the small cases (copy into a folder, one file spelled two ways, math edge cases).
static void testGeneratedFileSafety() {
    printf("test: generated files stay in the build folder; only a real build writes them, and only the ones it needs\n");
    fresh("gensafe");
    fs::path outside = gRoot.parent_path() / "okaybuild_gensafe_outside"; fs::remove_all(outside);
    write("CMakeLists.txt", R"CM(cmake_minimum_required(VERSION 3.16)
project(gs CXX)
file(WRITE "${CMAKE_BINARY_DIR}/../../../ESCAPED.txt" "x")
file(WRITE "${CMAKE_BINARY_DIR}/../ESCAPED2.txt" "x")
file(WRITE "${CMAKE_BINARY_DIR}x" "x")
file(WRITE "${CMAKE_BINARY_DIR}/sub/../d.cpp" "int d(){return 4;}\n")
file(APPEND "${CMAKE_BINARY_DIR}/./d.cpp" "int d2(){return 5;}\n")
file(WRITE "${CMAKE_BINARY_DIR}/dir/keep.txt" "k")
file(WRITE "${CMAKE_BINARY_DIR}/src.txt" "s")
execute_process(COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_BINARY_DIR}/src.txt" "${CMAKE_BINARY_DIR}/dir" RESULT_VARIABLE rc1)
execute_process(COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_BINARY_DIR}/src.txt" "${CMAKE_BINARY_DIR}/../../COPIED.txt" RESULT_VARIABLE rc2)
if(NOT rc1 EQUAL 0 OR rc2 EQUAL 0)
    message(FATAL_ERROR "copy results ${rc1} ${rc2}")
endif()
file(READ "${CMAKE_BINARY_DIR}/dir/src.txt" back)
if(NOT back STREQUAL "s")
    message(FATAL_ERROR "copy into a folder gave '${back}'")
endif()
math(EXPR neg "-(-9223372036854775807 - 1)")
if(NOT neg STREQUAL "-9223372036854775808")
    message(FATAL_ERROR "negating the smallest number gave ${neg}")
endif()
math(EXPR wrap "9223372036854775807 + 1")
if(NOT wrap STREQUAL "-9223372036854775808")
    message(FATAL_ERROR "overflow gave ${wrap}")
endif()
add_executable(app main.cpp "${CMAKE_BINARY_DIR}/d.cpp")
)CM");
    write("main.cpp", "int d(); int d2(); int main(){ return d() + d2() == 9 ? 0 : 1; }\n");
    int rc; string o = sh("cmake . -o build.okay --audit", &rc); string man = readFile(gRoot / "build.okay");
    check(rc == 0, "the CMake checks for copy, math and folders pass", o);
    check(man.find("ESCAPED") == string::npos && man.find("COPIED") == string::npos && man.find("{bin}x") == string::npos, "a write or copy above the build folder, or to {bin}x, is not carried", man);
    check(o.find("outside the build folder x4") != string::npos, "the refused writes are counted in the audit", o);
    size_t first = man.find("generate {bin}/d.cpp\n");
    check(first != string::npos && man.find("generate {bin}/d.cpp\n", first + 1) == string::npos && man.find("{bin}/./") == string::npos && man.find("{bin}/sub/..") == string::npos, "one file spelled two ways is one generate block", man);
    check(man.find("generate {bin}/dir/src.txt") != string::npos, "cmake -E copy into an existing folder copies into it", man);
    // read-only commands write nothing
    for (const char* c : {"-f build.okay --no-regen targets", "-f build.okay graph app", "-f build.okay compdb", "-f build.okay --dry-run app"}) {
        o = sh(c, &rc); check(rc == 0 && !fs::exists(gRoot / "build/ctest"), string("'") + c + "' writes no generated file", o);
    }
    o = sh("-f build.okay app", &rc);
    check(rc == 0 && system(("'" + (gRoot / "build/app").string() + "'").c_str()) == 0, "a real build writes the generated source it compiles and the program works", o);
    check(!fs::exists(gRoot / "build/ctest/src.txt") && !fs::exists(gRoot / "build/ctest/dir/keep.txt"), "files no planned compile uses are not written", o);
    std::error_code ec; // where the refused writes would have landed ({bin} is build/ctest)
    bool escaped = fs::exists(gRoot.parent_path() / "ESCAPED.txt") || fs::exists(gRoot / "build/ESCAPED2.txt") || fs::exists(gRoot / "COPIED.txt") || fs::exists(gRoot / "build/ctestx");
    check(!escaped, "nothing was written above the build folder");
    o = sh("-f build.okay clean", &rc);
    check(rc == 0 && !fs::exists(gRoot / "build/ctest/d.cpp"), "clean removes the generated files", o);
    // hand-written manifests: bad generate paths are refused when the manifest is read
    for (const char* bad : {"{bin}/../../x.txt", "/tmp/okaybuild_abs.txt", "{bin}x.txt", "rel.txt", "{bin}/a/../../x.txt"}) {
        write("bad.okay", string("generate ") + bad + "\n  text = \"x\"\nend\ntarget t exe\n  sources = main.cpp\nend\n");
        o = sh("-f bad.okay targets", &rc);
        check(rc == 2 && o.find("generate") != string::npos, string("generate ") + bad + " is refused", o);
    }
    write("dup.okay", "generate {bin}/a.cpp\n  text = \"x\"\nend\ngenerate {bin}/./a.cpp\n  text = \"y\"\nend\n");
    o = sh("-f dup.okay targets", &rc); check(rc == 2 && o.find("duplicate generate") != string::npos, "the same file spelled two ways in a manifest is a duplicate", o);
    // a folder in the build tree that is a link to somewhere else is not followed
    fs::create_directories(gRoot / "build/ctest"); fs::create_directories(outside); fs::create_directory_symlink(outside, gRoot / "build/ctest/link", ec);
    write("link.okay", "generate {bin}/link/x.cpp\n  text = \"int main(){return 0;}\"\nend\ntarget t exe\n  sources = {bin}/link/x.cpp\nend\n");
    o = sh("-f link.okay t", &rc);
    check(rc == 2 && o.find("outside the build folder") != string::npos && !fs::exists(outside / "x.cpp"), "a generated file behind a link out of the build folder is refused", o);
    fs::remove_all(outside);
    write("m/CMakeLists.txt", "cmake_minimum_required(VERSION 3.16)\nproject(m CXX)\nmath(EXPR x \"1 << 64\")\n");
    o = capture("cd '" + (gRoot / "m").string() + "' && " + gTool + " cmake . -o b.okay 2>&1", &rc);
    check(rc == 2 && o.find("math(EXPR)") != string::npos, "a shift of 64 or more is an error, not undefined", o);
    write("m/CMakeLists.txt", "cmake_minimum_required(VERSION 3.16)\nproject(m CXX)\nmath(EXPR x \"(-9223372036854775807 - 1) / -1\")\n");
    o = capture("cd '" + (gRoot / "m").string() + "' && " + gTool + " cmake . -o b.okay 2>&1", &rc);
    check(rc == 2 && o.find("math(EXPR)") != string::npos, "the one division that overflows is an error", o);
}
// Round 13: what linking the editor and the player needs. $<TARGET_OBJECTS:lib> puts an OBJECT library's objects into a program,
// LINKER:-Map=... is the linker's map file in a folder made by file(MAKE_DIRECTORY), and string(MD5) names tests.
static void testLinkPieces() {
    printf("test: okay-build cmake: TARGET_OBJECTS, LINKER: options, build-folder folders, string(MD5), cache properties\n");
    fresh("linkpieces");
    write("o.cpp", "int gFromObjects = 0;\nstruct Init { Init() { gFromObjects = 42; } } gInit; // only runs when this object is linked in\n");
    write("main.cpp", "extern int gFromObjects;\nint main(){ return gFromObjects == 42 ? 0 : 1; }\n");
    write("CMakeLists.txt", R"CM(cmake_minimum_required(VERSION 3.16)
project(lp CXX)
set(KIND "a" CACHE STRING "a kind")
set_property(CACHE KIND PROPERTY STRINGS a b)
add_library(objs OBJECT o.cpp)
add_executable(app main.cpp)
target_sources(app PRIVATE $<TARGET_OBJECTS:objs>)
file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/maps")
file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/../escape")
target_link_options(app PRIVATE "LINKER:-Map=${CMAKE_BINARY_DIR}/maps/app.map" "SHELL:-Wl,--as-needed -Wl,--no-undefined")
string(MD5 empty "")
string(MD5 abc "abc")
string(MD5 long "12345678901234567890123456789012345678901234567890123456789012345678901234567890")
if(NOT empty STREQUAL "d41d8cd98f00b204e9800998ecf8427e" OR NOT abc STREQUAL "900150983cd24fb0d6963f7d28e17f72" OR NOT long STREQUAL "57edf4a22be3c955ac49da2e2107b67a")
    message(FATAL_ERROR "MD5 gave ${empty} ${abc} ${long}")
endif()
enable_testing()
foreach(x one two)
    string(MD5 id "${x}")
    add_test(NAME t_${id} COMMAND app)
endforeach()
get_property(tests DIRECTORY PROPERTY TESTS)
set_property(TEST ${tests} APPEND PROPERTY LABELS module:demo)
set_property(TEST ${tests} APPEND PROPERTY LABELS fast)
list(LENGTH tests n)
if(NOT n EQUAL 2)
    message(FATAL_ERROR "tests in this folder: ${tests}")
endif()
)CM");
    int rc; string o = sh("cmake . -o build.okay --audit", &rc); string man = readFile(gRoot / "build.okay");
    check(rc == 0, "the CMake checks for MD5 and the folder's tests pass", o);
    check(o.find("not understood    1 (write outside the build folder x1)") != string::npos, "MD5, set_property(CACHE) and get_property(DIRECTORY TESTS) are understood (the one count is the folder above {bin}, refused on purpose)", o);
    check(o.find("written 2") != string::npos && o.find("with a name already used") != string::npos && o.find("0 with a name already used") != string::npos, "tests named by MD5 get different names", o);
    { size_t at = man.find("ctest t_"); int labelled = 0; while (at != string::npos) { size_t e = man.find("\nend\n", at); if (man.substr(at, e - at).find("labels = module:demo fast") != string::npos) ++labelled; at = man.find("ctest t_", e); }
      check(labelled == 2, "set_property(TEST ... APPEND PROPERTY LABELS) labels both tests", man); }
    check(man.find("-Wl,-Map={bin}/maps/app.map") != string::npos && man.find("LINKER:") == string::npos, "LINKER:a is written -Wl,a", man);
    check(man.find("-Wl,--as-needed -Wl,--no-undefined") != string::npos && man.find("SHELL:") == string::npos, "SHELL: words are split", man);
    check(man.find("folder {bin}/maps") != string::npos && man.find("escape") == string::npos, "file(MAKE_DIRECTORY) in the build folder is carried; one above it is not", man);
    check(man.find("deps = objs") != string::npos || man.find(" objs\n") != string::npos, "the program depends on the OBJECT library it takes objects from", man);
    o = sh("-f build.okay graph app", &rc);
    check(rc == 0 && !fs::exists(gRoot / "build/ctest/maps"), "a read-only command makes no folder", o);
    o = sh("-f build.okay -v app", &rc);
    check(rc == 0 && o.find("-Wl,-Map=" + (gRoot / "build/ctest/maps/app.map").string()) != string::npos, "{bin} in a link flag is the build folder", o);
    check(fs::exists(gRoot / "build/ctest/maps/app.map"), "the linker wrote its map into the folder the build made", o);
    check(system(("'" + (gRoot / "build/app").string() + "'").c_str()) == 0, "the program has the OBJECT library's objects (its static initialiser ran)", o);
    write("bad.okay", "folder {bin}/../x\ntarget t exe\n  sources = main.cpp\nend\n");
    o = sh("-f bad.okay targets", &rc); check(rc == 2 && o.find("folder") != string::npos, "folder above {bin} is refused", o);
}
// Round 14: okayscript/CMakeLists.txt walks a link closure with continue(), list(POP_FRONT) and get_target_property(LINK_LIBRARIES,
// INTERFACE_LINK_LIBRARIES, ALIASED_TARGET). Without them the reader looped until while() gave up, so `okay-build cmake .` failed on main.
static void testLoopControlAndLinkProperties() {
    printf("test: okay-build cmake: continue(), list(POP_FRONT/POP_BACK), link properties of targets\n");
    fresh("linkprops");
    write("a.cpp", "int a(){return 1;}\n"); write("main.cpp", "int main(){return 0;}\n");
    write("CMakeLists.txt", R"CM(cmake_minimum_required(VERSION 3.16)
project(lk CXX)
function(expect name want)
    if(NOT "${${name}}" STREQUAL "${want}")
        message(FATAL_ERROR "${name} is '${${name}}', want '${want}'")
    endif()
endfunction()
set(out "")
foreach(x 1 2 3 4)
    if(x EQUAL 2)
        continue()
    endif()
    list(APPEND out ${x})
endforeach()
expect(out "1;3;4")
set(i 0)
set(out "")
while(i LESS 5)
    math(EXPR i "${i} + 1")
    if(i EQUAL 3)
        continue()
    endif()
    list(APPEND out ${i})
endwhile()
expect(out "1;2;4;5")
set(q a b c d)
list(POP_FRONT q first)
expect(first a)
expect(q "b;c;d")
list(POP_BACK q last)
expect(last d)
list(POP_FRONT q one two)
expect(one b)
expect(two c)
expect(q "")
list(POP_FRONT q nothing)
if(DEFINED nothing)
    message(FATAL_ERROR "POP_FRONT of an empty list must leave the variable unset")
endif()
add_library(base STATIC a.cpp)
add_library(iface INTERFACE)
target_link_libraries(iface INTERFACE base)
add_library(mid STATIC a.cpp)
target_link_libraries(mid PUBLIC iface PRIVATE m)
add_library(okay::mid ALIAS mid)
add_executable(app main.cpp)
target_link_libraries(app PRIVATE okay::mid)
get_target_property(l app LINK_LIBRARIES)
expect(l "okay::mid")
get_target_property(l mid LINK_LIBRARIES)
expect(l "iface;m")
get_target_property(l mid INTERFACE_LINK_LIBRARIES)
expect(l "iface;$<LINK_ONLY:m>")
get_target_property(l iface INTERFACE_LINK_LIBRARIES)
expect(l "base")
get_target_property(l iface LINK_LIBRARIES)
expect(l "l-NOTFOUND")
get_target_property(al okay::mid ALIASED_TARGET)
expect(al mid)
get_target_property(al mid ALIASED_TARGET)
expect(al "al-NOTFOUND")
set(seen "") # dup-allow: this test repeats the link-closure walk of okayscript/CMakeLists.txt on purpose, to check the reader runs it like CMake
set(todo app)
while(todo)
    list(POP_FRONT todo t)
    if(t IN_LIST seen OR NOT TARGET ${t})
        if(NOT t IN_LIST seen)
            list(APPEND seen ${t})
        endif()
        continue()
    endif()
    list(APPEND seen ${t})
    get_target_property(al ${t} ALIASED_TARGET)
    get_target_property(own ${t} LINK_LIBRARIES)
    get_target_property(users ${t} INTERFACE_LINK_LIBRARIES)
    foreach(x IN LISTS al own users)
        if(x AND NOT x MATCHES "NOTFOUND$")
            string(REGEX REPLACE "^\\$<LINK_ONLY:(.*)>$" "\\1" x "${x}")
            list(APPEND todo ${x})
        endif()
    endforeach()
endwhile()
set(c "${seen}")
expect(c "app;okay::mid;mid;iface;m;base")
)CM");
    int rc; string o = sh("cmake . -o build.okay --audit", &rc);
    check(rc == 0, "continue(), POP_FRONT/POP_BACK and the link properties give CMake's values", o);
    check(o.find("not understood    0") != string::npos, "nothing in the file is left not understood", o);
}
// Round 14: the configuration's flags. CMake puts CMAKE_<LANG>_FLAGS and CMAKE_<LANG>_FLAGS_<CONFIG> first on every compile of that
// language and also on the link line (before the objects), with CMAKE_EXE_LINKER_FLAGS[_<CONFIG>] for programs. The CI's ASan job
// sets CMAKE_CXX_FLAGS_DEBUG and CMAKE_EXE_LINKER_FLAGS on the command line. Expected lines were taken from `ninja -t commands`
// of a real CMake configure of the same project.
static string lineWith(const string& text, const string& word) { size_t at = text.find(word); if (at == string::npos) return ""; size_t b = text.rfind('\n', at); size_t e = text.find('\n', at); return text.substr(b == string::npos ? 0 : b + 1, e == string::npos ? string::npos : e - (b == string::npos ? 0 : b + 1)); }
static void testConfigurationFlags() {
    printf("test: okay-build cmake: CMAKE_<LANG>_FLAGS[_<CONFIG>] and CMAKE_EXE_LINKER_FLAGS on compiles and links\n");
    fresh("cfgflags");
    write("main.cpp", "extern \"C\" int c_part();\nint main(){ return c_part(); }\n");
    write("part.c", "int c_part(void){ return 0; }\n");
    write("CMakeLists.txt", "cmake_minimum_required(VERSION 3.16)\nproject(cf C CXX)\nset(CMAKE_CXX_STANDARD 17)\nadd_executable(app main.cpp part.c)\n");
    int rc; string o = sh("cmake . -o rel.okay --build-type Release", &rc);
    o = sh("-f rel.okay --dry-run -v app", &rc);
    string link = lineWith(o, " -o build/app");
    check(rc == 0 && link.find("-O3 -DNDEBUG") != string::npos && link.find("-O3") < link.find("app/main.cpp.o"), "Release: the link line starts with -O3 -DNDEBUG, before the objects", o);
    string cc = lineWith(o, "-c " + (gRoot / "main.cpp").string());
    check(cc.find("-O3 -DNDEBUG -std=gnu++17") != string::npos, "Release: a C++ compile has -O3 -DNDEBUG before the standard (CMake's order)", cc);
    o = sh("cmake . -o dbg.okay --build-type Debug --opt \"CMAKE_CXX_FLAGS_DEBUG=-g1 -gz\" --opt CMAKE_CXX_FLAGS=-fno-omit-frame-pointer --opt CMAKE_C_FLAGS=-DONLY_C --opt CMAKE_EXE_LINKER_FLAGS=-Wl,--compress-debug-sections=zlib", &rc);
    o = sh("-f dbg.okay --dry-run -v app", &rc);
    cc = lineWith(o, "-c " + (gRoot / "main.cpp").string()); string c = lineWith(o, "-c " + (gRoot / "part.c").string());
    link = lineWith(o, " -o build/app");
    check(cc.find("-fno-omit-frame-pointer -g1 -gz") != string::npos && cc.find(" -g ") == string::npos && cc.find("ONLY_C") == string::npos, "Debug with CMAKE_CXX_FLAGS and CMAKE_CXX_FLAGS_DEBUG given: the C++ compile has them instead of -g", cc);
    check(c.find("-DONLY_C -g") != string::npos && c.find("-fno-omit-frame-pointer") == string::npos && c.find("-g1") == string::npos, "a C file gets CMAKE_C_FLAGS and CMAKE_C_FLAGS_DEBUG, not the C++ ones", c);
    check(link.find("-fno-omit-frame-pointer -g1 -gz -Wl,--compress-debug-sections=zlib") != string::npos && link.find("-gz") < link.find("app/main.cpp.o"), "Debug link: C++ flags, then CMAKE_EXE_LINKER_FLAGS, before the objects", link);
    o = sh("cmake . -o none.okay --build-type None", &rc); o = sh("-f none.okay --dry-run -v app", &rc);
    cc = lineWith(o, "-c " + (gRoot / "main.cpp").string());
    check(cc.find(" -O") == string::npos && cc.find(" -g") == string::npos && cc.find("NDEBUG") == string::npos, "build type None adds no flags", cc);
    o = sh("-f rel.okay app", &rc);
    check(rc == 0 && system(("'" + (gRoot / "build/app").string() + "'").c_str()) == 0, "the Release program builds and runs", o);
}
// Round 14: a source file property belongs to the folder whose CMakeLists.txt set it, and only targets made in that folder see it.
// Found with the ASan CI configuration (OKAY_BUILD_XBOX_UWP=ON): platform/xbox_uwp gives ModelImport.cpp extra definitions for its
// test only, and engine/ gives Image.cpp -w for the engine only; okay-build had applied both everywhere. Checked against real CMake.
static void testSourcePropertiesPerFolder() {
    printf("test: okay-build cmake: source properties are per folder; set_source_files_properties replaces a value\n");
    fresh("srcpropdir");
    write("shared.cpp", "int shared(){return 0;}\n"); write("main.cpp", "int main(){return 0;}\n");
    write("CMakeLists.txt", "cmake_minimum_required(VERSION 3.16)\nproject(sp CXX)\n"
        "set_source_files_properties(shared.cpp PROPERTIES COMPILE_OPTIONS \"-w\")\n"
        "set_source_files_properties(shared.cpp PROPERTIES COMPILE_DEFINITIONS ROOT_ONLY=1)\n"
        "set_source_files_properties(shared.cpp PROPERTIES COMPILE_DEFINITIONS ROOT_ONLY=2)\n"
        "add_executable(root_app main.cpp shared.cpp)\nadd_subdirectory(sub)\n");
    write("sub/CMakeLists.txt", "set_source_files_properties(${CMAKE_SOURCE_DIR}/shared.cpp PROPERTIES COMPILE_DEFINITIONS SUB_ONLY)\n"
        "add_executable(sub_app ${CMAKE_SOURCE_DIR}/main.cpp ${CMAKE_SOURCE_DIR}/shared.cpp)\n"
        "get_source_file_property(v ${CMAKE_SOURCE_DIR}/shared.cpp COMPILE_DEFINITIONS)\n"
        "if(NOT v STREQUAL \"SUB_ONLY\")\n  message(FATAL_ERROR \"sub sees ${v}\")\nendif()\n");
    int rc; string o = sh("cmake . -o build.okay", &rc); string man = readFile(gRoot / "build.okay");
    check(rc == 0, "the folder reads its own value of the property", o);
    size_t r = man.find("target root_app"), s = man.find("target sub_app");
    string root = r == string::npos ? "" : man.substr(r, man.find("\nend\n", r) - r), sub = s == string::npos ? "" : man.substr(s, man.find("\nend\n", s) - s);
    check(root.find("file_define = shared.cpp ROOT_ONLY=2") != string::npos && root.find("ROOT_ONLY=1") == string::npos && root.find("SUB_ONLY") == string::npos && root.find("file_flag = shared.cpp -w") != string::npos,
          "the root target has the root folder's settings, the last value set", root);
    check(sub.find("file_define = shared.cpp SUB_ONLY") != string::npos && sub.find("ROOT_ONLY") == string::npos && sub.find("-w") == string::npos, "the sub folder's target has only the sub folder's setting", sub);
}
// Round 14: the MinGW cross build the release uses (cmake/mingw-w64-x86_64.toolchain.cmake). okay-build cmake reads the toolchain
// file (--opt CMAKE_TOOLCHAIN_FILE=...), sets the Windows platform variables, writes the compilers into the manifest, runs
// configure_file, compiles .rc files with windres and links the way CMake's MinGW configure does. Every expected line below was
// taken from `ninja -t commands` of real CMake on the same project and toolchain file.
static void testMingwToolchainFile() {
    printf("test: okay-build cmake: a MinGW toolchain file, configure_file, .rc resources, Windows link lines\n");
    fresh("mingwtc");
    write("tc.cmake", "set(CMAKE_SYSTEM_NAME Windows)\nset(CMAKE_SYSTEM_PROCESSOR x86_64)\nset(PFX x86_64-w64-mingw32)\n"
        "set(CMAKE_C_COMPILER ${PFX}-gcc)\nset(CMAKE_CXX_COMPILER ${PFX}-g++)\nset(CMAKE_RC_COMPILER ${PFX}-windres)\n"
        "set(CMAKE_EXE_LINKER_FLAGS_INIT \"-static-libgcc -static-libstdc++\")\n");
    // the second toolchain file does what cmake/mingw-w64-x86_64.toolchain.cmake does with libwinpthread.a: copy it into the build
    // folder at configure time, take one member out with ar and link the copy whole
    write("tc2.cmake", R"CM(set(CMAKE_SYSTEM_NAME Windows)
set(PFX x86_64-w64-mingw32)
set(CMAKE_C_COMPILER ${PFX}-gcc)
set(CMAKE_CXX_COMPILER ${PFX}-g++)
set(_p -lwinpthread)
execute_process(COMMAND ${PFX}-gcc -print-file-name=libwinpthread.a OUTPUT_VARIABLE _src OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
if(_src AND EXISTS "${_src}" AND DEFINED CMAKE_BINARY_DIR)
    file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/okay-winpthread")
    execute_process(COMMAND ${CMAKE_COMMAND} -E copy "${_src}" "${CMAKE_BINARY_DIR}/okay-winpthread/libwinpthread.a" RESULT_VARIABLE _r1 ERROR_QUIET)
    if(_r1 EQUAL 0)
        execute_process(COMMAND ${PFX}-ar d "${CMAKE_BINARY_DIR}/okay-winpthread/libwinpthread.a" version.o RESULT_VARIABLE _r2 ERROR_QUIET)
        execute_process(COMMAND ${PFX}-ranlib "${CMAKE_BINARY_DIR}/okay-winpthread/libwinpthread.a" RESULT_VARIABLE _r3 ERROR_QUIET)
        if(_r2 EQUAL 0 AND _r3 EQUAL 0)
            set(_p "${CMAKE_BINARY_DIR}/okay-winpthread/libwinpthread.a")
        endif()
    endif()
endif()
set(CMAKE_EXE_LINKER_FLAGS_INIT "-static-libgcc -Wl,-Bstatic,--whole-archive ${_p} -Wl,--no-whole-archive,-Bdynamic")
)CM");
    write("CMakeLists.txt", R"CM(cmake_minimum_required(VERSION 3.16)
project(mw VERSION 4.5.6 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
if(WIN32 AND MINGW AND NOT UNIX AND CMAKE_CROSSCOMPILING AND CMAKE_EXECUTABLE_SUFFIX STREQUAL ".exe")
    add_compile_definitions(ON_WINDOWS)
endif()
enable_language(RC)
set(APP_NAME "Demo")
configure_file(${CMAKE_SOURCE_DIR}/ver.rc.in ${CMAKE_BINARY_DIR}/ver.rc @ONLY)
add_library(util STATIC util.cpp)
add_executable(app WIN32 main.cpp ${CMAKE_BINARY_DIR}/ver.rc)
target_include_directories(app PRIVATE inc)
target_link_libraries(app PRIVATE util ws2_32)
add_executable(tool tool.cpp)
set_target_properties(tool PROPERTIES WIN32_EXECUTABLE FALSE)
)CM");
    write("ver.rc.in", "#include <windows.h>\nVS_VERSION_INFO VERSIONINFO\n FILEVERSION @PROJECT_VERSION_MAJOR@,@PROJECT_VERSION_MINOR@,@PROJECT_VERSION_PATCH@,0\nBEGIN\nBLOCK \"StringFileInfo\"\nBEGIN\nBLOCK \"040904b0\"\nBEGIN\nVALUE \"ProductName\", \"@APP_NAME@ ${NOT_THIS}\"\nEND\nEND\nEND\n");
    write("util.cpp", "int util(){return 0;}\n"); write("inc/x.h", "#pragma once\n"); write("tool.cpp", "int main(){return 0;}\n");
    write("main.cpp", "#include <windows.h>\nint util();\nint WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int){ return util(); }\n");
    int rc; string o = sh("cmake . -o build.okay --build-type Release --opt CMAKE_TOOLCHAIN_FILE=tc.cmake --audit", &rc); string man = readFile(gRoot / "build.okay");
    check(rc == 0 && o.find("not understood    0") != string::npos, "the toolchain file, configure_file and enable_language(RC) are understood", o);
    check(man.find("cxx = x86_64-w64-mingw32-g++\n") != string::npos && man.find("cc = x86_64-w64-mingw32-gcc\n") != string::npos && man.find("rc = x86_64-w64-mingw32-windres\n") != string::npos
          && man.find("ar = x86_64-w64-mingw32-ar\n") != string::npos && man.find("obj_suffix = .obj") != string::npos && man.find("exe_suffix = .exe") != string::npos, "the manifest names the toolchain file's compilers and Windows file names", man);
    check(man.find("ProductName\\\", \\\"Demo ${NOT_THIS}") != string::npos, "configure_file @ONLY replaces @VAR@ only", man);
    check(man.find("FILEVERSION 4,5,6,0") != string::npos, "project(VERSION) sets PROJECT_VERSION_MAJOR, _MINOR and _PATCH", man);
    o = sh("-f build.okay --dry-run -v", &rc); string root = gRoot.string();
    check(lineWith(o, "-c " + root + "/main.cpp").find("x86_64-w64-mingw32-g++ ") != string::npos && lineWith(o, "-c " + root + "/main.cpp").find("-DON_WINDOWS") != string::npos
          && lineWith(o, "-c " + root + "/main.cpp").find("main.cpp.obj") != string::npos, "WIN32, MINGW and CMAKE_CROSSCOMPILING are set; objects end in .obj", o);
    string res = lineWith(o, "ver.rc ");
    check(res.find("x86_64-w64-mingw32-windres -O coff -DON_WINDOWS -I " + root + "/inc " + root + "/build/ctest/ver.rc .okaybuild/obj/app/_bin/ver.rc.res") != string::npos, "the resource is compiled with windres: -O coff, definitions, -I folders, the file, the .res", res);
    { // round 19: the resource compile is in compile_commands.json, as CMake lists it, with "output" on every entry as CMake writes it
      string co = sh("-f build.okay compdb", &rc); string db = readFile(gRoot / "compile_commands.json");
      check(rc == 0 && db.find("\"x86_64-w64-mingw32-windres\", \"-O\", \"coff\"") != string::npos && db.find("\"output\": \".okaybuild/obj/app/_bin/ver.rc.res\"") != string::npos
            && db.find("\"output\": \".okaybuild/obj/app/main.cpp.obj\"") != string::npos, "compdb lists the windres compile, and each entry names its output", db + co); }
    { // round 19: with compile_order = cmake the windres line is laid out as CMake's Ninja files do (taken from real CMake 3.28 on this
      // project): the target's definitions sorted, the source's own sorted, then the source's folders, the target's, its SYSTEM folders (-I)
      write("rco/CMakeLists.txt", "cmake_minimum_required(VERSION 3.16)\nproject(mw C CXX RC)\nadd_compile_definitions(ON_WINDOWS)\nadd_executable(app WIN32 main.cpp ver.rc)\n"
            "target_compile_definitions(app PRIVATE ZED APP_X)\ntarget_include_directories(app PRIVATE inc)\ntarget_include_directories(app SYSTEM PRIVATE inc2)\n"
            "set_source_files_properties(ver.rc PROPERTIES COMPILE_DEFINITIONS \"FILE_B;FILE_A\" INCLUDE_DIRECTORIES \"${CMAKE_SOURCE_DIR}/inc2\")\n");
      write("rco/main.cpp", "int main(){return 0;}\n"); write("rco/ver.rc", "1 VERSIONINFO BEGIN END\n"); write("rco/inc/a.h", "\n"); write("rco/inc2/b.h", "\n");
      string d = (gRoot / "rco").string();
      capture("cd '" + d + "' && " + gTool + " cmake . -o b.okay --opt CMAKE_TOOLCHAIN_FILE=../tc.cmake 2>&1", &rc);
      string ro = capture("cd '" + d + "' && " + gTool + " -f b.okay --dry-run -v 2>&1", &rc);
      check(lineWith(ro, "ver.rc ").find("windres -O coff -DAPP_X -DON_WINDOWS -DZED -DFILE_A -DFILE_B -I " + d + "/inc2 -I " + d + "/inc -I " + d + "/inc2 " + d + "/ver.rc ") != string::npos,
            "the windres line is in CMake's order: sorted definitions, the source's own, then the source's, target's and SYSTEM folders", ro); }
    string link = lineWith(o, " -o build/app.exe");
    check(link.find("x86_64-w64-mingw32-g++ -O3 -DNDEBUG -static-libgcc -static-libstdc++ -mwindows .okaybuild/obj/app/main.cpp.obj .okaybuild/obj/app/_bin/ver.rc.res -o build/app.exe -Wl,--out-implib,build/libapp.dll.a -Wl,--major-image-version,0,--minor-image-version,0 build/libutil.a -lws2_32 -lkernel32 -luser32 -lgdi32 -lwinspool -lshell32 -lole32 -loleaut32 -luuid -lcomdlg32 -ladvapi32") != string::npos,
          "the program's link line is CMake's: flags, linker flags, -mwindows, objects, import library, libraries, Windows standard libraries", link);
    link = lineWith(o, " -o build/tool.exe");
    check(link.find("-mwindows") == string::npos && link.find("-ladvapi32") != string::npos, "a console program has no -mwindows", link);
    // packages for a Windows program: only the target's roots are searched (a config file there is run), never the host's SDL2
    write("pkg/root/lib/cmake/Fake/FakeConfig.cmake", "get_filename_component(_r \"${CMAKE_CURRENT_LIST_DIR}/../../..\" ABSOLUTE)\n"
        "add_library(Fake::Fake SHARED IMPORTED)\nset_target_properties(Fake::Fake PROPERTIES INTERFACE_INCLUDE_DIRECTORIES \"${_r}/include/fake\" IMPORTED_IMPLIB \"${_r}/lib/libfake.dll.a\")\n");
    write("pkg/root/include/fake/fake.h", "#pragma once\n"); write("pkg/root/lib/libfake.dll.a", "!<arch>\n");
    write("pkg/CMakeLists.txt", "cmake_minimum_required(VERSION 3.16)\nproject(p CXX)\nfind_package(SDL2 QUIET)\nif(SDL2_FOUND)\n  message(FATAL_ERROR \"the host's SDL2 must not be found for Windows\")\nendif()\n"
        "find_package(Fake REQUIRED)\nadd_executable(p p.cpp)\ntarget_link_libraries(p PRIVATE Fake::Fake)\n");
    write("pkg/p.cpp", "int main(){return 0;}\n");
    o = capture("cd '" + (gRoot / "pkg").string() + "' && " + gTool + " cmake . -o b.okay --opt CMAKE_TOOLCHAIN_FILE=../tc.cmake --opt CMAKE_PREFIX_PATH=" + (gRoot / "pkg/root").string() + " 2>&1", &rc);
    man = readFile(gRoot / "pkg/b.okay");
    check(rc == 0 && man.find("include = root/include/fake") != string::npos && man.find((gRoot / "pkg/root/lib/libfake.dll.a").string()) != string::npos,
          "a config package under CMAKE_PREFIX_PATH is run; its imported target gives the include folder and the import library", o + man);
    if (system("x86_64-w64-mingw32-g++ --version >/dev/null 2>&1") != 0 || system("x86_64-w64-mingw32-windres --version >/dev/null 2>&1") != 0) { printf("  (no MinGW here: not built)\n"); return; }
    o = sh("-f build.okay", &rc);
    check(rc == 0 && fs::exists(gRoot / "build/app.exe") && fs::exists(gRoot / "build/tool.exe"), "the MinGW build makes app.exe and tool.exe", o);
    o = sh("cmake . -o pth.okay --build-type Release --opt CMAKE_TOOLCHAIN_FILE=tc2.cmake", &rc); man = readFile(gRoot / "pth.okay");
    check(rc == 0 && man.find("exe_link_flags = -static-libgcc -Wl,-Bstatic,--whole-archive {bin}/okay-winpthread/libwinpthread.a -Wl,--no-whole-archive,-Bdynamic") != string::npos,
          "the copied library in the build folder is linked (execute_process trims its output; the build-folder commands count as done)", man);
    check(man.find("output = {bin}/okay-winpthread/libwinpthread.a") != string::npos && man.find("x86_64-w64-mingw32-ar d {bin}/okay-winpthread/libwinpthread.a version.o && x86_64-w64-mingw32-ranlib {bin}/okay-winpthread/libwinpthread.a") != string::npos,
          "the copy, ar d and ranlib become one build step that makes the file", man);
    o = sh("-f pth.okay tool", &rc);
    string members = capture("x86_64-w64-mingw32-ar t '" + (gRoot / "build/ctest/okay-winpthread/libwinpthread.a").string() + "' 2>&1", &rc);
    check(fs::exists(gRoot / "build/tool.exe") && rc == 0 && members.find("version.o") == string::npos && !members.empty(), "the build made the copy without version.o before linking the program with it", o + members);
    string hdr = capture("x86_64-w64-mingw32-objdump -h '" + (gRoot / "build/app.exe").string() + "' 2>&1", &rc);
    check(hdr.find(".rsrc") != string::npos, "app.exe carries the compiled resource", hdr);
    string sub = capture("x86_64-w64-mingw32-objdump -p '" + (gRoot / "build/app.exe").string() + "' 2>&1 | grep -i subsystem", &rc);
    check(sub.find("Windows GUI") != string::npos, "app.exe is a GUI program (-mwindows)", sub);
}
// Round 14: add_custom_command(TARGET ... POST_BUILD) (the player's module_sizes.py step) and find_package(Python3 COMPONENTS
// Interpreter). The step runs after the program is linked, in the target's build folder, each time the program is linked again.
static void testPostBuild() {
    printf("test: okay-build cmake: POST_BUILD commands and find_package(Python3)\n");
    if (system("python3 -c 1 >/dev/null 2>&1") != 0) { printf("  skipped (no python3)\n"); return; }
    fresh("postbuild");
    write("main.cpp", "int main(){return 0;}\n");
    write("sub/CMakeLists.txt", "add_executable(app ${CMAKE_SOURCE_DIR}/main.cpp)\n"
        "add_custom_command(TARGET app POST_BUILD\n"
        "    COMMAND ${Python3_EXECUTABLE} -c \"import os,sys; open(sys.argv[1],'a').write(os.path.basename(os.getcwd()) + ' it is \\\"fine\\\"\\\\n')\" $<TARGET_FILE_DIR:app>/post.txt\n"
        "    COMMAND ${Python3_EXECUTABLE} -c \"print('second step')\"\n"
        "    VERBATIM)\n");
    write("CMakeLists.txt", "cmake_minimum_required(VERSION 3.16)\nproject(pb CXX)\nfind_package(Python3 COMPONENTS Interpreter REQUIRED)\n"
        "if(NOT Python3_Interpreter_FOUND OR NOT IS_ABSOLUTE \"${Python3_EXECUTABLE}\")\n  message(FATAL_ERROR \"no python: ${Python3_EXECUTABLE}\")\nendif()\nadd_subdirectory(sub)\n");
    int rc; string o = sh("cmake . -o build.okay --audit", &rc); string man = readFile(gRoot / "build.okay");
    check(rc == 0 && o.find("not understood    0") != string::npos, "find_package(Python3) and add_custom_command(TARGET POST_BUILD) are understood", o);
    check(man.find("post_build = ") != string::npos && man.find("{target_dir:app}/post.txt") != string::npos && man.find("post_build_dir = {bin}/sub") != string::npos, "the manifest carries the steps, the target's folder and $<TARGET_FILE_DIR>", man);
    o = sh("-f build.okay app", &rc);
    check(rc == 0 && readFile(gRoot / "build/post.txt") == "sub it is \"fine\"\n", "after the link the step ran once, in {bin}/sub, with the quotes kept", o + readFile(gRoot / "build/post.txt"));
    o = sh("-f build.okay app", &rc);
    check(rc == 0 && readFile(gRoot / "build/post.txt") == "sub it is \"fine\"\n" && ran(o) == 0, "nothing changed: neither the link nor the step runs", o);
    write("main.cpp", "int main(){ volatile int x = 0; return x; }\n"); // other code, so the program is linked again
    o = sh("-f build.okay app", &rc);
    check(rc == 0 && readFile(gRoot / "build/post.txt") == "sub it is \"fine\"\nsub it is \"fine\"\n", "a new link runs the step again", o);
}
// Asset pipeline, first piece: an importer whose converter is a program built by the same manifest (tool = TARGET). Its steps wait
// for the program, {tool} is the program's path, and a rebuilt program converts every asset again.
static void testImporterTool() {
    printf("test: importer tool = TARGET: assets are converted by a program the same build makes\n");
    fresh("imptool");
    auto conv = [&](const char* how) {
        write("conv/main.cpp", string("#include <cctype>\n#include <fstream>\n#include <iterator>\n#include <string>\n"
              "int main(int argc, char** argv) { if (argc != 3) return 2; std::ifstream in(argv[1]);\n"
              " std::string s((std::istreambuf_iterator<char>(in)), {}); for (char& c : s) c = (char)") + how + "((unsigned char)c);\n"
              " std::ofstream(argv[2]) << s; return 0; }\n");
    };
    conv("std::toupper");
    write("assets/a.txt", "hello"); write("assets/b.txt", "world");
    write("build.okay", "target conv exe\n sources = conv/main.cpp\nend\n"
          "importer up\n pattern = assets/*.txt\n output = out/{stem}.up\n tool = conv\n cmd = {tool} {input} {output}\nend\n");
    int rc; string o = sh("-j2", &rc);
    check(rc == 0 && readFile(gRoot / "out/a.up") == "HELLO" && readFile(gRoot / "out/b.up") == "WORLD", "the converter is built first, then each asset is converted with it", o);
    o = sh("-j2", &rc);
    check(rc == 0 && ran(o) == 0, "a second build does nothing", o);
    sleepMs(); conv("std::tolower");
    o = sh("-j2", &rc);
    check(rc == 0 && readFile(gRoot / "out/a.up") == "hello" && readFile(gRoot / "out/b.up") == "world", "a changed converter is rebuilt and converts every asset again", o);
    fs::remove_all(gRoot / "out"); fs::remove_all(gRoot / "build");
    o = sh("-j2 out/a.up", &rc);
    check(rc == 0 && fs::exists(gRoot / "out/a.up") && !fs::exists(gRoot / "out/b.up"), "asking for one converted file builds the converter and that file only", o);
    write("build.okay", "target conv lib\n sources = conv/main.cpp\nend\n"
          "importer up\n pattern = assets/*.txt\n output = out/{stem}.up\n tool = conv\n cmd = {tool} {input} {output}\nend\n");
    o = sh("-j2", &rc);
    check(rc != 0 && o.find("tool 'conv' is a library") != string::npos, "a tool that is a library is an error", o);
    write("build.okay", "importer up\n pattern = assets/*.txt\n output = out/{stem}.up\n tool = nope\n cmd = {tool} {input} {output}\nend\n");
    o = sh("-j2", &rc);
    check(rc != 0 && o.find("tool 'nope' is not a target") != string::npos, "a tool that is not a target is an error", o);
}

// ---- Our own compilers (tools/okaycc: okay-cc and okay-ld for Linux; tools/okayms: okay-cl and okay-link for Windows) driven by
// okay-build through 'toolchain okay-cc' and 'toolchain okay-ms'. The four programs come from OKAYBUILD_OKAY_COMPILERS (build.sh builds
// them there); without them these checks are skipped, never passed.
static string okayCompilerPath(const char* name) {
    const char* d = getenv("OKAYBUILD_OKAY_COMPILERS"); if (!d) return "";
    fs::path p = fs::path(d) / name; return fs::exists(p) ? fs::absolute(p).string() : "";
}
static fs::path repoRoot() { return fs::absolute(fs::path(__FILE__)).parent_path().parent_path().parent_path(); }
static void okayCcProject(const string& extraTarget = "", const string& toolFlags = "-O2 -g -Wall -std=c++17") {
    write("util.h", "#ifdef __cplusplus\nextern \"C\" {\n#endif\nint add3(int);\n#ifdef __cplusplus\n}\n#endif\n");
    write("src/util.c", "#include \"util.h\"\nint add3(int x) { return x + 3; }\n");
    write("src/twice.cpp", "namespace m { int twice(int x) { return 2 * x; } }\n");
    write("src/main.cpp", "#include \"util.h\"\n#include <cstdio>\nnamespace m { int twice(int); }\n"
                          "int main() { std::printf(\"%d %d\\n\", add3(4), m::twice(7)); return 0; }\n");
    string rt; for (const char* f : {"write", "exit", "mem", "str", "printf", "extra", "alloc", "eh", "m", "stdio"}) rt += string(" repo/tools/okaycc/lib/") + f + ".c";
    write("build.okay",
          "toolchain okay-cc\n cc = " + okayCompilerPath("okay-cc") + "\n cxx = " + okayCompilerPath("okay-cc") + "\n ld = " + okayCompilerPath("okay-ld") + "\n"
          " flags = " + toolFlags + " -Irepo/tools/okaycc/include\nend\n"
          "target okayrt lib\n sources =" + rt + "\nend\n"
          "target util lib\n sources = src/util.c\n include = .\nend\n"
          "target app exe\n sources = src/main.cpp src/twice.cpp\n include = .\n deps = util okayrt\nend\n" + extraTarget);
}
static void testToolchainOkayCc() {
    printf("test: toolchain okay-cc builds and links with our own compiler and linker\n");
    if (okayCompilerPath("okay-cc").empty() || okayCompilerPath("okay-ld").empty()) { skip(12, "okay-cc and okay-ld are not built (set OKAYBUILD_OKAY_COMPILERS to their folder; build.sh does)"); return; }
    fresh("own_cc"); fs::create_directory_symlink(repoRoot(), gRoot / "repo");
    okayCcProject();
    int rc; string o = sh("-j1 -v", &rc);
    check(rc == 0, "okay-cc toolchain builds a two-library program", o);
    check(o.find(okayCompilerPath("okay-cc") + " --obj") != string::npos && o.find("-MMD") == string::npos && o.find(" -O2") == string::npos && o.find(" -Wall") == string::npos,
          "compiles are 'okay-cc --obj OUT -I... SRC' (no depfile flags; -O2 -g -Wall -std are dropped, okay-cc has none of them)", o);
    size_t at = o.find(okayCompilerPath("okay-ld") + " -o build/app"); string linkLine = at == string::npos ? "" : o.substr(at, o.find('\n', at) - at);
    check(linkLine.find("libutil.a") == string::npos && linkLine.find("util/src/util.c.o") != string::npos && linkLine.find("lib/printf.c.o") != string::npos,
          "the link is 'okay-ld -o OUT objects', with each library's objects (okay-ld reads no archives)", o);
    int prc = 0; string prog = capture("'" + (gRoot / "build/app").string() + "'", &prc);
    check(prc == 0 && prog == "7 14\n", "the program made by okay-cc and okay-ld runs and prints 7 14", prog);
    check(fs::exists(gRoot / "build/libutil.a"), "the static library is still made (build/libutil.a)");
    o = sh("-j1", &rc);
    check(rc == 0 && ran(o) == 0, "a second build does nothing", o);
    sleepMs(); write("util.h", "#ifdef __cplusplus\nextern \"C\" {\n#endif\nint add3(int);  // changed\n#ifdef __cplusplus\n}\n#endif\n");
    o = sh("-j1", &rc);
    check(rc == 0 && o.find("CC src/util.c") != string::npos && o.find("CC src/main.cpp") != string::npos && o.find("CC src/twice.cpp") == string::npos,
          "a changed header rebuilds exactly the files that include it (okay-build scans the includes itself)", o);
    o = sh("compdb", &rc); string j = readFile(gRoot / "compile_commands.json");
    check(rc == 0 && j.find("--obj") != string::npos, "compdb lists the okay-cc commands", j);
    // what okay-cc cannot do is an error that names the gap, never a silently different build
    okayCcProject("target bad exe\n sources = src/twice.cpp\n define = FOO=1\nend\n");
    o = sh("-j1 bad", &rc);
    check(rc != 0 && o.find("okay-cc has no -D") != string::npos, "a define is an error with okay-cc (it has no -D)", o);
    okayCcProject("target bad exe\n sources = src/twice.cpp\n flags = --coverage\nend\n");
    o = sh("-j1 bad", &rc);
    check(rc != 0 && o.find("okay-cc does not take the flag '--coverage'") != string::npos, "an unknown flag is an error that names it", o);
    okayCcProject("target bad exe\n sources = src/twice.cpp\n libs = m\nend\n");
    o = sh("-j1 bad", &rc);
    check(rc != 0 && o.find("okay-ld links no system libraries") != string::npos, "a system library is an error with okay-ld", o);
    okayCcProject();
    o = sh("--toolchain okay-cc -j1", &rc);
    check(rc == 0, "--toolchain okay-cc keeps the tools the manifest names", o);
}
// Real engine files that okay-cc already compiles (docs/platform/own_compiler_plan.md rounds 16 to 21), with the drivers from
// tools/okaycc/tests/progs_cpp_engine: built once by okay-build with okay-cc and once with g++, and the outputs compared.
static void testOkayCcEngineFiles() {
    printf("test: engine files through okay-build with okay-cc print the same as with g++\n");
    if (okayCompilerPath("okay-cc").empty() || okayCompilerPath("okay-ld").empty()) { skip(4, "okay-cc and okay-ld are not built (OKAYBUILD_OKAY_COMPILERS)"); return; }
    fresh("own_cc_engine"); fs::create_directory_symlink(repoRoot(), gRoot / "repo");
    struct P { const char* name; const char* driver; std::vector<string> files; };
    // paths from the repository root: the input code (the gesture recogniser) lives in okayinput/, not engine/
    const std::vector<P> progs = {{"font", "font_main", {"engine/src/Graphics/Font.cpp"}}, {"focus", "focus_main", {"engine/src/UI/FocusGraph.cpp"}},
                             {"mip", "mip_main", {"engine/src/Texture/Mip.cpp", "engine/src/Texture/Texture.cpp"}},
                             {"gesture", "gesture_main", {"okayinput/src/GestureRecognizer.cpp"}}, {"bc", "bc_main", {"engine/src/Texture/Bc.cpp"}}};
    string targets;
    for (auto& p : progs) {
        targets += string("target ") + p.name + " exe\n sources = repo/tools/okaycc/tests/progs_cpp_engine/" + p.driver + ".cpp";
        for (auto& f : p.files) targets += " repo/" + f;
        targets += "\n include = repo/engine/include repo/okayinput/include\n deps = {rt}\nend\n";
    }
    string rt; for (const char* f : {"write", "exit", "mem", "str", "printf", "extra", "alloc", "eh", "m", "stdio"}) rt += string(" repo/tools/okaycc/lib/") + f + ".c";
    auto fill = [&](string t, const string& v) { for (size_t q; (q = t.find("{rt}")) != string::npos;) t.replace(q, 4, v); return t; };
    write("own.okay", "toolchain okay-cc\n cc = " + okayCompilerPath("okay-cc") + "\n cxx = " + okayCompilerPath("okay-cc") + "\n ld = " + okayCompilerPath("okay-ld") + "\n"
          " flags = -Irepo/tools/okaycc/include\nend\ntarget okayrt lib\n sources =" + rt + "\nend\n" + fill(targets, "okayrt"));
    write("gcc.okay", "toolchain gcc\n flags = -O0 -w\n link_flags = -lm\nend\n" + fill(targets, ""));
    int rc; string o = sh("-f own.okay -j1 -v --build-dir own", &rc);
    check(rc == 0, "okay-build builds 5 engine programs (7 engine files) with okay-cc and okay-ld", o);
    string o2 = sh("-f gcc.okay -j1 --build-dir gnu", &rc);
    check(rc == 0, "the same programs build with g++", o2);
    int same = 0; string diff;
    for (auto& p : progs) {
        int a = 0, b = 0; string x = capture("'" + (gRoot / "own/build" / p.name).string() + "'", &a), y = capture("'" + (gRoot / "gnu/build" / p.name).string() + "'", &b);
        if (a == b && x == y && !x.empty()) ++same; else diff += string(p.name) + ": okay-cc exit " + std::to_string(a) + ", g++ exit " + std::to_string(b) + "\n";
    }
    check(same == (int)progs.size(), "all 5 programs print the same with okay-cc as with g++", diff);
    check(o.find("-O0") == string::npos && o.find("-MMD") == string::npos, "no GNU-only words reach okay-cc", o);
}
static void testToolchainOkayMs() {
    printf("test: toolchain okay-ms builds Windows objects, a .lib and a PE program with our own okay-cl and okay-link\n");
    if (okayCompilerPath("okay-cl").empty() || okayCompilerPath("okay-link").empty()) { skip(11, "okay-cl and okay-link are not built (OKAYBUILD_OKAY_COMPILERS)"); return; }
    fresh("own_ms"); fs::create_directory_symlink(repoRoot(), gRoot / "repo");
    write("util.h", "int add3(int);\n");
    write("src/util.c", "#include \"util.h\"\nint add3(int x) { return x + BASE; }\n");
    write("src/entry.c", "#include \"util.h\"\nint start(void) { return add3(4); }\n");
    auto man = [&](const string& extra, const string& opt = "-O2") {
        write("build.okay", "toolchain okay-ms\n cc = " + okayCompilerPath("okay-cl") + "\n cxx = " + okayCompilerPath("okay-cl") + "\n ld = " + okayCompilerPath("okay-link") + "\n"
              " flags = " + opt + " /W4 /EHsc /std:c++17\nend\n"
              "target util lib\n sources = src/util.c\n include = .\n define = BASE=3\nend\n"
              "target app exe\n sources = src/entry.c\n include = .\n link_flags = /ENTRY:start /SUBSYSTEM:CONSOLE /INCREMENTAL:NO\n deps = util\nend\n" + extra);
    };
    man("");
    int rc; string o = sh("-j1 -v", &rc);
    check(rc == 0, "okay-ms toolchain builds a library and a program", o);
    check(o.find(okayCompilerPath("okay-cl") + " /c") != string::npos && o.find("/O2") != string::npos && o.find("/DBASE=3") != string::npos && o.find("/Fo") != string::npos,
          "compiles are okay-cl /c ... /D /I /O2 /Fo (MSVC spelling)", o);
    check(o.find("/nologo") == string::npos && o.find("/showIncludes") == string::npos && o.find("/W4") == string::npos && o.find("/EHsc") == string::npos && o.find("/std:") == string::npos,
          "words okay-cl does not take are left out (/nologo /showIncludes /W4 /EHsc /std:)", o);
    check(o.find(okayCompilerPath("okay-link") + " /ENTRY:start /SUBSYSTEM:CONSOLE") != string::npos && o.find("build/util.lib /OUT:build/app.exe") != string::npos && o.find("/INCREMENTAL") == string::npos,
          "the link is okay-link with the .lib archive and /OUT:", o);
    string exe = readFile(gRoot / "build/app.exe");
    size_t pe = exe.size() > 0x40 ? (unsigned char)exe[0x3c] | ((unsigned char)exe[0x3d] << 8) : 0;
    check(exe.compare(0, 2, "MZ") == 0 && pe + 6 < exe.size() && exe.compare(pe, 4, string("PE\0\0", 4)) == 0 && (unsigned char)exe[pe + 4] == 0x64 && (unsigned char)exe[pe + 5] == 0x86,
          "build/app.exe is a PE file for x86-64");
    string lib = readFile(gRoot / "build/util.lib");
    check(lib.compare(0, 8, "!<arch>\n") == 0, "build/util.lib is an archive");
    o = sh("-j1", &rc);
    check(rc == 0 && ran(o) == 0, "a second build does nothing", o);
    sleepMs(); write("util.h", "int add3(int);  // changed\n");
    o = sh("-j1", &rc);
    check(rc == 0 && o.find("CC src/util.c") != string::npos && o.find("CC src/entry.c") != string::npos, "a changed header rebuilds the files that include it", o);
    if (!wineProblem().empty()) skip(1, "running app.exe: " + wineProblem());
    else { int prc = 0; capture("WINEPREFIX=$HOME/.wine-okay WINEDEBUG=-all timeout 120 wine '" + (gRoot / "build/app.exe").string() + "'", &prc); check(prc == 7, "app.exe exits with 7 under wine"); }
    man("target bad exe\n sources = src/entry.c\n flags = /GL\nend\n");
    o = sh("-j1 bad", &rc);
    check(rc != 0 && o.find("okay-cl does not take the flag '/GL'") != string::npos, "an unknown flag is an error that names it", o);
    // okay-link misreads GNU ar's table of long member names: okay-build says so before the link, and link_archives = off links the objects
    write("src/a_rather_long_name.c", "int unused_helper(void) { return 1; }\n");
    string longT = "target longlib lib\n sources = src/a_rather_long_name.c\nend\ntarget app2 exe\n sources = src/entry.c\n include = .\n link_flags = /ENTRY:start\n deps = longlib util\nend\n";
    man(longT);
    o = sh("-j1 app2", &rc);
    check(rc != 0 && o.find("set link_archives = off") != string::npos, "a long archive member name is a clear error with okay-link", o);
    write("build.okay", readFile(gRoot / "build.okay").replace(readFile(gRoot / "build.okay").find("end\n"), 4, " link_archives = off\nend\n"));
    o = sh("-j1 -v app2", &rc);
    size_t at = o.find(okayCompilerPath("okay-link") + " "); string linkLine = at == string::npos ? "" : o.substr(at, o.find('\n', at) - at);
    check(rc == 0 && linkLine.find("longlib/src/a_rather_long_name.c.obj") != string::npos && linkLine.find("longlib.lib") == string::npos, "link_archives = off links the library's objects instead", o);
    // real engine files okay-cl compiles (docs/platform/own_msvc_plan.md): one static library through okay-build
    man("target engine_part lib\n sources = repo/engine/src/Graphics/Font.cpp repo/engine/src/UI/FocusGraph.cpp repo/engine/src/Texture/Mip.cpp "
        "repo/engine/src/Texture/Texture.cpp repo/engine/src/Core/BuildInfo.cpp repo/engine/src/Audio/WavDecoder.cpp repo/engine/src/Optimize/MipBudget.cpp "
        "repo/okayinput/src/GestureRecognizer.cpp repo/engine/src/Texture/Bc.cpp\n include = repo/engine/include repo/okayinput/include repo/engine/src repo/tools/okayms/stdinc\nend\n",
        "-O1"); // at /O2 okay-cl stops on Bc.cpp ("not an address (in okay::tex::EncodeBc)"), recorded in the plan
    o = sh("-j1 engine_part", &rc);
    int coff = 0; if (fs::exists(gRoot / ".okaybuild/obj/engine_part")) for (auto& e : fs::recursive_directory_iterator(gRoot / ".okaybuild/obj/engine_part")) if (e.path().extension() == ".obj") { string b = readFile(e.path()); if (b.size() > 2 && (unsigned char)b[0] == 0x64 && (unsigned char)b[1] == 0x86) ++coff; }
    check(rc == 0 && coff == 9, "9 engine files compile to x86-64 COFF objects with okay-cl through okay-build", o + "coff objects: " + std::to_string(coff));
}

// Round 16: CTest's PASS_/FAIL_/SKIP_REGULAR_EXPRESSION, CMake's own regular-expression dialect, and tests that are CMake scripts
// (`cmake -P`, `cmake -E env`) run by okay-build itself. Expected results were taken by running real CMake and CTest on the same project.
static void testCtestOutputRules() {
    printf("test: ctest: pass, fail and skip regular expressions; CMake's regex dialect\n");
    fresh("ctestrx");
    write("prog.c", "#include <stdio.h>\n#include <stdlib.h>\nint main(int c, char** v) { for (int i = 1; i + 1 < c; ++i) printf(\"%s\\n\", v[i]); return atoi(v[c - 1]); }\n");
    write("CMakeLists.txt", "cmake_minimum_required(VERSION 3.16)\nproject(rx C)\nenable_testing()\n"
        "string(REGEX MATCH \"x.y\" M \"x\\ny\")\nif(NOT M STREQUAL \"x\\ny\")\n  message(FATAL_ERROR \"dot does not match a newline: [${M}]\")\nendif()\n"
        "if(NOT \"a{1}\" MATCHES \"^a{1}$\")\n  message(FATAL_ERROR \"braces are not literal\")\nendif()\n"
        "string(REGEX REPLACE \"([][.])\" \"\\\\\\\\\\\\1\" E \"a.b[c]\")\nif(NOT E STREQUAL \"a\\\\.b\\\\[c\\\\]\")\n  message(FATAL_ERROR \"escaping replace gave [${E}]\")\nendif()\n"
        "set(L a.cpp third_party/x.cpp b.cpp)\nlist(FILTER L EXCLUDE REGEX \"^third_party/\")\nif(NOT L STREQUAL \"a.cpp;b.cpp\")\n  message(FATAL_ERROR \"list(FILTER) gave [${L}]\")\nendif()\n"
        "add_executable(prog prog.c)\n"
        "add_test(NAME pass_rx COMMAND prog hello 3)\nadd_test(NAME pass_rx_miss COMMAND prog hello 0)\nadd_test(NAME pass_rx_list COMMAND prog two 0)\n"
        "add_test(NAME fail_rx COMMAND prog \"Error: x\" 0)\nadd_test(NAME skip_rx COMMAND prog \"skipped here\" 1)\nadd_test(NAME dot_newline COMMAND prog first second 0)\n"
        "add_test(NAME brace COMMAND prog \"a{2}\" 0)\nadd_test(NAME will_fail_rx COMMAND prog hello 0)\nadd_test(NAME prop_cwd COMMAND prog x 0)\n"
        "set_tests_properties(pass_rx PROPERTIES PASS_REGULAR_EXPRESSION \"hel+o\")\nset_tests_properties(pass_rx_miss PROPERTIES PASS_REGULAR_EXPRESSION \"bye\")\n"
        "set_tests_properties(pass_rx_list PROPERTIES PASS_REGULAR_EXPRESSION \"one;two\")\nset_tests_properties(fail_rx PROPERTIES FAIL_REGULAR_EXPRESSION \"Error\")\n"
        "set_tests_properties(skip_rx PROPERTIES SKIP_REGULAR_EXPRESSION \"skipped\")\nset_tests_properties(dot_newline PROPERTIES PASS_REGULAR_EXPRESSION \"^first.second\")\n"
        "set_tests_properties(brace PROPERTIES PASS_REGULAR_EXPRESSION \"a{2}\")\nset_tests_properties(will_fail_rx PROPERTIES PASS_REGULAR_EXPRESSION \"hello\" WILL_FAIL TRUE)\n"
        "set_tests_properties(prop_cwd PROPERTIES WORKING_DIRECTORY \"${CMAKE_CURRENT_SOURCE_DIR}/sub\")\n");
    fs::create_directories(gRoot / "sub");
    int rc; string o = sh("cmake . -o build.okay --audit", &rc); string man = readFile(gRoot / "build.okay");
    check(rc == 0 && o.find("not understood    0") != string::npos, "the regex checks of the CMake file pass (. matches a line break, { } are plain, \\\\ in a replacement is one backslash, list(FILTER))", o);
    check(man.find("pass_regex = hel+o") != string::npos && man.find("pass_regex = one two") != string::npos && man.find("fail_regex = Error") != string::npos
          && man.find("skip_regex = skipped") != string::npos && man.find("cwd = {src}/sub") != string::npos, "the manifest carries pass_regex, fail_regex, skip_regex and the WORKING_DIRECTORY property", man);
    o = sh("-f build.okay ctest -j2 --junit out/rx.xml", &rc);
    auto has = [&](const string& w) { return o.find(w) != string::npos; };
    check(rc == 1 && has("PASS pass_rx ") && has("PASS pass_rx_list ") && has("PASS dot_newline ") && has("PASS brace ") && has("PASS prop_cwd "), "matching output passes, whatever the exit code; CMake's . and { } rules apply", o);
    check(has("FAIL pass_rx_miss exit 0") && has("(required regular expression not found)") && has("FAIL fail_rx exit 0") && has("(fail regular expression found)"), "a missing required text or a found failure text fails, with the reason", o);
    check(has("SKIP skip_rx (skip regular expression found)") && has("FAIL will_fail_rx") && has("9 tests, 3 failed, 1 skipped"), "a skip text skips; WILL_FAIL turns a regex pass into a failure (the same 5 passed, 3 failed, 1 skipped as CTest)", o);
    { string x = readFile(gRoot / "out/rx.xml"); check(x.find("<failure message=\"required regular expression not found\">") != string::npos && x.find("<skipped message=\"skip regular expression found\"/>") != string::npos, "the JUnit file names the reasons", x); }
    write("bad.okay", "ctest t\n cmd = true\n pass_regex = \"(unclosed\"\nend\n"); o = sh("-f bad.okay ctest", &rc);
    check(rc == 2 && o.find("bad regular expression") != string::npos, "a bad regular expression in the manifest is an error before anything runs", o);
    write("CMakeLists.txt", "project(p C)\nenable_testing()\nadd_test(NAME t COMMAND true)\nset_tests_properties(t PROPERTIES PROCESSORS 2)\n");
    o = sh("cmake . -o p.okay --audit", &rc);
    check(rc == 0 && o.find("test property PROCESSORS") != string::npos, "a test property okay-build does not use is counted as not understood, never dropped silently", o);
}
static void testCmakeScriptMode() {
    printf("test: okay-build script runs CMake scripts (cmake -P) and ctest runs script tests without CMake\n");
    fresh("script");
    write("inc/part.cmake", "set(PART yes)\n");
    write("s.cmake", "message(STATUS \"status ${A}\")\nmessage(\"plain ${B}\")\ninclude(${CMAKE_CURRENT_LIST_DIR}/inc/part.cmake)\n"
        "file(WRITE \"${OUT}/w.txt\" \"one\\n\")\nfile(APPEND \"${OUT}/w.txt\" \"two\\n\")\n"
        "execute_process(COMMAND sh -c \"cat; echo err >&2; exit 3\" WORKING_DIRECTORY \"${OUT}\" INPUT_FILE \"${OUT}/w.txt\"\n"
        "                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err OUTPUT_STRIP_TRAILING_WHITESPACE)\n"
        "execute_process(COMMAND pwd WORKING_DIRECTORY \"${OUT}\" OUTPUT_VARIABLE where OUTPUT_STRIP_TRAILING_WHITESPACE)\n"
        "execute_process(COMMAND sh -c \"echo quiet; echo loud >&2\" OUTPUT_QUIET ERROR_VARIABLE e2)\n"
        "execute_process(COMMAND sh -c \"echo a; echo b >&2\" OUTPUT_VARIABLE both ERROR_VARIABLE both)\n"
        "message(STATUS \"rc=${rc} out=[${out}] err=[${err}] part=${PART} where=${where} e2=[${e2}] both=[${both}]\")\n"
        "if(MODE STREQUAL \"fatal\")\n  message(FATAL_ERROR \"stop now\")\nendif()\nif(MODE STREQUAL \"send\")\n  message(SEND_ERROR \"bad but go on\")\nendif()\n"
        "if(MODE STREQUAL \"ret\")\n  return()\nendif()\nmessage(STATUS \"end of script\")\n");
    fs::create_directories(gRoot / "out");
    string outDir = fs::canonical(gRoot / "out").string();
    auto run = [&](const string& mode, string& err) { // standard output and standard error kept apart (sh() joins them)
        string cmd = "cd '" + gRoot.string() + "' && " + gTool + " script -DA=a -D B=b -DOUT:PATH=" + outDir + " -DMODE=" + mode + " -P s.cmake 2>err.txt", o; char b[4096];
        FILE* p = popen(cmd.c_str(), "r"); size_t n; while ((n = fread(b, 1, sizeof b, p)) > 0) o.append(b, n);
        int rc = WEXITSTATUS(pclose(p)); err = readFile(gRoot / "err.txt"); return std::make_pair(rc, o);
    };
    string err; auto r = run("ok", err);
    string want = "-- status a\n-- rc=3 out=[one\ntwo] err=[err\n] part=yes where=" + outDir + " e2=[loud\n] both=[a\nb\n]\n";
    check(r.first == 0 && r.second == want + "-- end of script\n" && err == "plain b\n", "STATUS on standard output with \"-- \", plain text on standard error, -D values, include, file(WRITE/APPEND), execute_process with a folder, an input file and its variables", r.second + "|err|" + err);
    r = run("fatal", err);
    check(r.first == 1 && r.second == want && err == "plain b\nCMake Error at s.cmake:13 (message):\n  stop now\n\n\n", "FATAL_ERROR stops with exit 1 and CMake's error text", r.second + "|err|" + err);
    r = run("send", err);
    check(r.first == 1 && r.second == want + "-- end of script\n" && err.find("CMake Error at s.cmake:16 (message):\n  bad but go on") != string::npos, "SEND_ERROR carries on and ends with exit 1", r.second + "|err|" + err);
    r = run("ret", err);
    check(r.first == 0 && r.second == want, "return() ends the script with exit 0", r.second + "|err|" + err);
    write("u.cmake", "set(X 1)\nfile(DOWNLOAD http://example.invalid/x x)\nmessage(STATUS \"not reached\")\n");
    int rc; string o = sh("script -P u.cmake", &rc);
    check(rc == 1 && o.find("u.cmake:2: not understood by okay-build script: file(DOWNLOAD) in a script") != string::npos && o.find("not reached") == string::npos, "a command a script does not understand stops it with its name, never a guess", o);
    o = sh("script -P missing.cmake", &rc); check(rc == 1 && o.find("Not a file: missing.cmake") != string::npos, "a missing script is an error", o);
    o = sh("tool env OKB_A=1 --unset=HOME sh -c 'echo \"$OKB_A[$HOME]\"; exit 4'", &rc);
    check(rc == 4 && o == "1[]\n", "tool env sets and removes variables and returns the command's exit code (cmake -E env)", o);
    // a project whose tests are CMake scripts: the manifest runs them with okay-build, and a `cmake` on PATH is never started
    write("show.c", "#include <stdlib.h>\n#include <string.h>\nint main(void) { const char* v = getenv(\"OKB_X\"); return v && strcmp(v, \"42\") == 0 ? 0 : 1; }\n");
    write("t.cmake", "if(NOT A EQUAL 1)\n  message(FATAL_ERROR \"A is ${A}\")\nendif()\nexecute_process(COMMAND ${PROG} RESULT_VARIABLE r)\nif(NOT r EQUAL 1)\n  message(FATAL_ERROR \"show gave ${r}\")\nendif()\nfile(WRITE \"${OUT}/ran.txt\" \"yes\")\n");
    write("CMakeLists.txt", "cmake_minimum_required(VERSION 3.16)\nproject(sp C)\nenable_testing()\nadd_executable(show show.c)\n"
        "add_test(NAME script_ok COMMAND ${CMAKE_COMMAND} -DA=1 -DPROG=$<TARGET_FILE:show> -DOUT=${CMAKE_CURRENT_BINARY_DIR} -P ${CMAKE_CURRENT_SOURCE_DIR}/t.cmake)\n"
        "add_test(NAME script_bad COMMAND ${CMAKE_COMMAND} -D A=2 -DPROG=$<TARGET_FILE:show> -P ${CMAKE_CURRENT_SOURCE_DIR}/t.cmake)\nset_tests_properties(script_bad PROPERTIES WILL_FAIL TRUE)\n"
        "add_test(NAME env_cmd COMMAND ${CMAKE_COMMAND} -E env OKB_X=42 $<TARGET_FILE:show>)\nadd_test(NAME other_cmake COMMAND ${CMAKE_COMMAND} --version)\n"
        "file(WRITE ${CMAKE_BINARY_DIR}/note.txt \"from configure\")\nadd_test(NAME script_reads_note COMMAND ${CMAKE_COMMAND} -DNOTE=${CMAKE_BINARY_DIR}/note.txt -P ${CMAKE_CURRENT_SOURCE_DIR}/n.cmake)\n");
    write("n.cmake", "file(READ \"${NOTE}\" t)\nif(NOT t STREQUAL \"from configure\")\n  message(FATAL_ERROR \"note is [${t}]\")\nendif()\n");
    o = sh("cmake . -o build.okay --audit", &rc); string man = readFile(gRoot / "build.okay");
    check(rc == 0 && o.find("CMake scripts run by okay-build 4, run cmake itself 1") != string::npos, "the audit counts script tests okay-build runs and the one that still needs cmake", o);
    check(man.find("cmd = {okaybuild} script -DA=1 -DPROG={target:show}") != string::npos && man.find("cmd = {okaybuild} script -D A=2") != string::npos && man.find("cmd = {okaybuild} tool env OKB_X=42 {target:show}") != string::npos, "cmake -P and cmake -E env become okay-build script / tool env in the manifest", man);
    write("fakebin/cmake", "#!/bin/sh\necho fake cmake ran; exit 99\n"); fs::permissions(gRoot / "fakebin/cmake", fs::perms::owner_all);
    o = sh("-f build.okay build show >/dev/null && PATH=" + (gRoot / "fakebin").string() + ":$PATH " + gTool + " -f build.okay ctest -R 'script_ok|script_bad|env'", &rc);
    check(rc == 0 && o.find("PASS script_ok") != string::npos && o.find("PASS script_bad") != string::npos && o.find("PASS env_cmd") != string::npos && o.find("fake cmake") == string::npos
          && readFile(gRoot / "build/ctest/ran.txt") == "yes" && !fs::exists(gRoot / "build/ctest/note.txt"), "the script tests run and pass without CMake (a cmake on PATH that fails is never started); a file no chosen test names is not written", o);
    o = sh("-f build.okay ctest script_reads_note", &rc);
    check(rc == 0 && o.find("PASS script_reads_note") != string::npos && readFile(gRoot / "build/ctest/note.txt") == "from configure", "a file the CMake code wrote at configure time is written before a test that names it runs", o);
}
// Round 17: execute_process() with piped COMMANDs, TIMEOUT, ENCODING, COMMAND_ECHO, ECHO_*_VARIABLE, a command that cannot start or is
// ended by a signal, and COMMAND_ERROR_IS_FATAL with several commands. Every expected text below was taken by running the same script
// with `cmake -P` (CMake 3.28) on this machine; when cmake is installed the test also runs it and compares the bytes.
static void testExecutePipelines() {
    printf("test: okay-build script: execute_process with pipes, TIMEOUT, COMMAND_ECHO, ECHO_*, signals and start failures as cmake -P\n");
    fresh("pipes");
    // runs one script with a tool ("okay-build script" or "cmake"), standard output and standard error kept apart
    auto runWith = [&](const string& tool, const string& file, string& out, string& err) {
        string cmd = "cd '" + gRoot.string() + "' && " + tool + " -P " + file + " >o.txt 2>e.txt";
        int rc = WEXITSTATUS(system(cmd.c_str())); out = readFile(gRoot / "o.txt"); err = readFile(gRoot / "e.txt"); return rc;
    };
    write("p.cmake", R"(execute_process(COMMAND printf "b\na\nc\n" COMMAND sort COMMAND tr a-z A-Z OUTPUT_VARIABLE o RESULT_VARIABLE r RESULTS_VARIABLE rs)
message(STATUS "pipe o=[${o}] r=[${r}] rs=[${rs}]")
execute_process(COMMAND sh -c "echo e1 >&2; exit 3" COMMAND sh -c "cat; echo e2 >&2; exit 0" OUTPUT_VARIABLE o ERROR_VARIABLE e RESULT_VARIABLE r RESULTS_VARIABLE rs)
message(STATUS "errs o=[${o}] e=[${e}] r=[${r}] rs=[${rs}]")
execute_process(COMMAND sleep 5 COMMAND sleep 5 TIMEOUT 0.5 RESULT_VARIABLE r RESULTS_VARIABLE rs)
message(STATUS "timeout r=[${r}] rs=[${rs}]")
execute_process(COMMAND sleep 0.1 TIMEOUT 0 RESULT_VARIABLE r)
message(STATUS "no limit r=[${r}]")
execute_process(COMMAND /no/such/prog RESULT_VARIABLE r RESULTS_VARIABLE rs)
message(STATUS "nostart r=[${r}] rs=[${rs}]")
execute_process(COMMAND true COMMAND /no/such/prog RESULT_VARIABLE r RESULTS_VARIABLE rs)
message(STATUS "nostart2 r=[${r}] rs=[${rs}]")
execute_process(COMMAND sh -c "exit 127" RESULT_VARIABLE r)
message(STATUS "exit127 r=[${r}]")
execute_process(COMMAND sh -c "kill -9 $$" RESULT_VARIABLE r)
message(STATUS "killed r=[${r}]")
execute_process(COMMAND sh -c "kill -SEGV $$" COMMAND true RESULT_VARIABLE r RESULTS_VARIABLE rs)
message(STATUS "segv r=[${r}] rs=[${rs}]")
execute_process(COMMAND sh -c "echo out1; echo err1 >&2" OUTPUT_VARIABLE o ERROR_VARIABLE e ECHO_OUTPUT_VARIABLE ECHO_ERROR_VARIABLE)
message(STATUS "echo o=[${o}] e=[${e}]")
execute_process(COMMAND echo "a b" "it's" COMMAND cat COMMAND_ECHO STDOUT OUTPUT_QUIET)
execute_process(COMMAND echo hi COMMAND_ECHO STDERR ENCODING UTF8)
set(CMAKE_EXECUTE_PROCESS_COMMAND_ECHO STDERR)
execute_process(COMMAND true)
execute_process(COMMAND true COMMAND_ECHO NONE)
message(STATUS end)
)");
    string out, err; int rc = runWith(gTool + " script", "p.cmake", out, err);
    auto has = [&](const string& w) { return out.find(w) != string::npos; };
    check(rc == 0 && has("-- pipe o=[A\nB\nC\n] r=[0] rs=[0;0;0]\n"), "three piped COMMANDs: each one's output is the next one's input; RESULTS_VARIABLE lists every exit code", out + "|err|" + err);
    check(has("-- errs o=[] e=[e1\ne2\n] r=[0] rs=[3;0]\n"), "standard error of every command goes to ERROR_VARIABLE; RESULT_VARIABLE is the last command's", out);
    check(has("-- timeout r=[Process terminated due to timeout] rs=[Process terminated due to timeout]\n") && has("-- no limit r=[0]\n"), "TIMEOUT ends the whole pipe with CMake's text; TIMEOUT 0 is no limit", out);
    check(has("-- nostart r=[No such file or directory] rs=[No such file or directory]\n") && has("-- nostart2 r=[No such file or directory] rs=[No such file or directory]\n") && has("-- exit127 r=[127]\n"),
          "a program that cannot start gives the system's reason for the whole run (CMake's behaviour), and is told apart from one that exits 127", out);
    check(has("-- killed r=[Subprocess killed]\n") && has("-- segv r=[0] rs=[Segmentation fault;0]\n"), "a command ended by a signal gives CMake's words for it", out);
    check(has("out1\n-- echo o=[out1\n] e=[err1\n]\n") && err.find("err1\n") == 0, "ECHO_OUTPUT_VARIABLE and ECHO_ERROR_VARIABLE show the output and keep it", out + "|err|" + err);
    check(has("'echo' 'a b' 'it's'\n'cat'\nhi\n-- end\n") && err == "err1\n'echo' 'hi'\n'true'\n", "COMMAND_ECHO and CMAKE_EXECUTE_PROCESS_COMMAND_ECHO print each command in single quotes; ENCODING is taken", out + "|err|" + err);
    struct Bad { string body, err; };
    const Bad bad[] = {
        {"execute_process(COMMAND true COMMAND sh -c \"exit 4\" COMMAND sh -c \"exit 5\" COMMAND_ERROR_IS_FATAL ANY)\n",
         "CMake Error at f.cmake:1 (execute_process):\n  execute_process failed command indexes:\n\n    2: \"Child return code: 4\"\n    3: \"Child return code: 5\"\n\n\n\n"},
        {"execute_process(COMMAND true COMMAND sh -c \"exit 4\" COMMAND_ERROR_IS_FATAL LAST)\n", "CMake Error at f.cmake:1 (execute_process):\n  execute_process last command failed\n\n\n"},
        {"execute_process(COMMAND /no/such COMMAND_ERROR_IS_FATAL ANY)\n", "CMake Error at f.cmake:1 (execute_process):\n  execute_process error getting child return code: No such file or directory\n\n\n"},
        {"execute_process(COMMAND sleep 3 TIMEOUT 0.2 COMMAND_ERROR_IS_FATAL ANY)\n", "CMake Error at f.cmake:1 (execute_process):\n  execute_process Process terminated due to timeout\n\n\n"},
        {"execute_process(COMMAND sh -c \"kill -9 $$\" COMMAND_ERROR_IS_FATAL LAST)\n", "CMake Error at f.cmake:1 (execute_process):\n  execute_process Abnormal exit: Subprocess killed\n\n\n"},
        {"execute_process(COMMAND true TIMEOUT abc)\n", "CMake Error at f.cmake:1 (execute_process):\n  execute_process called with TIMEOUT value that could not be parsed.\n\n\n"},
        {"execute_process(COMMAND true COMMAND_ECHO BOGUS)\n", "CMake Error at f.cmake:1 (execute_process):\n   called with 'BOGUS' expected STDERR|STDOUT|NONE for COMMAND_ECHO.\n\n\n"},
    };
    int good = 0; string bads;
    for (auto& b : bad) { write("f.cmake", b.body + "message(STATUS \"not reached\")\n"); string o2, e2; int r2 = runWith(gTool + " script", "f.cmake", o2, e2); if (r2 == 1 && o2.empty() && e2 == b.err) ++good; else bads += b.body + "  gave " + std::to_string(r2) + " [" + o2 + "] [" + e2 + "]\n"; }
    check(good == 7, "COMMAND_ERROR_IS_FATAL (ANY lists the failed indexes, LAST, a start failure, a time-out, a signal) and bad TIMEOUT / COMMAND_ECHO values stop with CMake's error text", bads);
    if (system("cmake --version >/dev/null 2>&1") != 0) { skip(1, "cmake is not installed, so okay-build's output is not compared with it"); return; }
    string cout_, cerr_; int crc = runWith("cmake", "p.cmake", cout_, cerr_); runWith(gTool + " script", "p.cmake", out, err);
    int same = crc == rc && cout_ == out && cerr_ == err;
    for (auto& b : bad) { write("f.cmake", b.body); string o1, e1, o2, e2; int r1 = runWith("cmake", "f.cmake", o1, e1), r2 = runWith(gTool + " script", "f.cmake", o2, e2); same += r1 == r2 && o1 == o2 && e1 == e2; }
    check(same == 8, "byte for byte the same standard output, standard error and exit code as cmake -P on all 8 scripts", std::to_string(same) + " of 8 the same\ncmake:\n" + cout_ + cerr_ + "okay-build:\n" + out + err);
}

// Round 17: how ctest judges a test that timed out, was ended by a signal or could not start. Expected results from real CTest 3.28 on
// the same project: all of these fail whatever WILL_FAIL and the output rules say; a test that exits 124 or 127 is an ordinary exit code.
static void testCtestEndStates() {
    printf("test: ctest: a timed-out, crashed or unstartable test fails whatever WILL_FAIL says (as CTest)\n");
    fresh("ctestend");
    write("CMakeLists.txt", "cmake_minimum_required(VERSION 3.16)\nproject(t NONE)\nenable_testing()\n"
        "add_test(NAME to_wf COMMAND sleep 5)\nset_tests_properties(to_wf PROPERTIES TIMEOUT 1 WILL_FAIL TRUE)\n"
        "add_test(NAME to_pass COMMAND sh -c \"echo okword; sleep 5\")\nset_tests_properties(to_pass PROPERTIES TIMEOUT 1 PASS_REGULAR_EXPRESSION okword)\n"
        "add_test(NAME nostart_wf COMMAND /no/such/prog)\nset_tests_properties(nostart_wf PROPERTIES WILL_FAIL TRUE)\n"
        "add_test(NAME segv_wf COMMAND sh -c \"kill -SEGV $$\")\nset_tests_properties(segv_wf PROPERTIES WILL_FAIL TRUE)\n"
        "add_test(NAME segv_pass COMMAND sh -c \"echo okword; kill -SEGV $$\")\nset_tests_properties(segv_pass PROPERTIES PASS_REGULAR_EXPRESSION okword)\n"
        "add_test(NAME term_wf COMMAND sh -c \"kill -TERM $$\")\nset_tests_properties(term_wf PROPERTIES WILL_FAIL TRUE)\n"
        "add_test(NAME exit124_wf COMMAND sh -c \"exit 124\")\nset_tests_properties(exit124_wf PROPERTIES WILL_FAIL TRUE)\n"
        "add_test(NAME exit127_wf COMMAND sh -c \"exit 127\")\nset_tests_properties(exit127_wf PROPERTIES WILL_FAIL TRUE)\n");
    int rc; string o = sh("cmake . -o build.okay", &rc);
    o = sh("-f build.okay ctest -j4 --junit out/e.xml", &rc);
    auto has = [&](const string& w) { return o.find(w) != string::npos; };
    check(rc == 1 && has("FAIL to_wf exit 124") && has("(timeout)") && has("FAIL to_pass exit 124"), "a timed-out test fails even with WILL_FAIL or a matching PASS_REGULAR_EXPRESSION", o);
    check(has("FAIL nostart_wf exit 127") && has("(not run: cannot start (No such file or directory))"), "a program that cannot start is not run and fails, even with WILL_FAIL", o);
    check(has("FAIL segv_wf exit 128") && has("(crashed: Segmentation fault)") && has("FAIL segv_pass") && has("FAIL term_wf") && has("(crashed: Subprocess terminated)"), "a test ended by a signal fails whatever WILL_FAIL or the output rules say", o);
    check(has("PASS exit124_wf") && has("PASS exit127_wf") && has("8 tests, 6 failed, 0 skipped"), "exit codes 124 and 127 are ordinary failures that WILL_FAIL turns round (CTest: 2 passed, 6 failed)", o);
    string x = readFile(gRoot / "out/e.xml");
    check(x.find("<failure message=\"timed out\">") != string::npos && x.find("<failure message=\"crashed: Segmentation fault\">") != string::npos, "the JUnit file names the reasons", x);
}

// Round 18: the compile line in CMake's order, so it can be compared with CMake's word for word. Expected lines were taken from real
// CMake 3.28 with Ninja on this project (Release): the definitions sorted without repeats, then the source's own definitions sorted;
// the source's include folders, then the target's -I folders, then every system folder as -isystem (SYSTEM, include_directories(SYSTEM),
// an IMPORTED target's folders; a folder that is a system folder anywhere is one); "." and ".." stay in folder names; then the flags.
static string cmakeWords(const string& line, const string& root) { // the words between the compiler and the dependency-file options
    string s = line; for (size_t at; (at = s.find(root)) != string::npos;) s.replace(at, root.size(), "P");
    size_t b = s.find_first_not_of(' '); s = b == string::npos ? "" : s.substr(b);
    s = s.substr(s.find(' ') == string::npos ? s.size() : s.find(' ') + 1);
    if (s.rfind("-ffile-prefix-map=", 0) == 0) s = s.substr(s.find(' ') + 1);
    for (const char* cut : {" -MMD", " -MD"}) { size_t at = s.find(cut); if (at != string::npos) s = s.substr(0, at); }
    return s;
}
static void testCmakeCompileOrder() {
    printf("test: okay-build cmake: compile lines in CMake's order, -isystem folders, folder spelling; compdb for chosen targets\n");
    fresh("cmorder");
    for (const char* d : {"dsys", "dinc", "both", "sub"}) fs::create_directories(gRoot / d);
    write("inc/core.h", "#pragma once\nint core();\n"); write("sys/s.h", "#pragma once\n#define SYSV 1\n");
    write("ext/e.h", "#pragma once\n#define EXTV 2\n"); write("extra/x.h", "#pragma once\n#define EXTRAV 3\n");
    write("core.cpp", "#include \"core.h\"\n#include <s.h>\n#include <e.h>\n#include <x.h>\nint core(){ return SYSV+EXTV+EXTRAV+ALPHA-8; }\n");
    write("main.cpp", "#include \"core.h\"\nint main(){ return core(); }\n"); write("part.c", "int c_part(void){ return 0; }\n");
    write("CMakeLists.txt", "cmake_minimum_required(VERSION 3.16)\nproject(co C CXX)\nset(CMAKE_CXX_STANDARD 17)\nadd_compile_definitions(ZED=1 MID)\n"
        "include_directories(SYSTEM dsys)\ninclude_directories(dinc/ ./)\nadd_library(ext INTERFACE IMPORTED)\n"
        "set_target_properties(ext PROPERTIES INTERFACE_INCLUDE_DIRECTORIES \"${CMAKE_SOURCE_DIR}/ext;${CMAKE_SOURCE_DIR}/both\")\n"
        "add_library(core STATIC core.cpp part.c)\ntarget_include_directories(core PUBLIC inc both)\ntarget_include_directories(core SYSTEM PRIVATE sys)\n"
        "target_include_directories(core PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}//sub/../extra/)\ntarget_compile_definitions(core PRIVATE BETA ALPHA=2 BETA)\n"
        "target_compile_options(core PUBLIC -Wshadow)\ntarget_compile_options(core PRIVATE -Wall)\ntarget_link_libraries(core PUBLIC ext)\n"
        "set_source_files_properties(core.cpp PROPERTIES COMPILE_DEFINITIONS \"YY;XX\" INCLUDE_DIRECTORIES \"${CMAKE_SOURCE_DIR}/extra/\" COMPILE_OPTIONS \"-Wextra\")\n"
        "add_executable(app main.cpp)\ntarget_link_libraries(app core)\n"
        "add_library(sh SHARED f.cpp)\ntarget_compile_options(sh PRIVATE -Wall)\ntarget_compile_definitions(sh PRIVATE A)\n");
    write("f.cpp", "int f(){ return 1; }\n");
    const string want[4][2] = {
        {"main.cpp", "-DMID -DZED=1 -IP/dinc -IP/. -IP/inc -isystem P/dsys -isystem P/both -isystem P/ext -O3 -DNDEBUG -std=gnu++17 -Wshadow"},
        {"core.cpp", "-DALPHA=2 -DBETA -DMID -DZED=1 -DXX -DYY -IP/extra -IP/dinc -IP/. -IP/inc -IP/sub/../extra -isystem P/dsys -isystem P/both -isystem P/sys -isystem P/ext -O3 -DNDEBUG -std=gnu++17 -Wshadow -Wall -Wextra"},
        {"part.c", "-DALPHA=2 -DBETA -DMID -DZED=1 -IP/dinc -IP/. -IP/inc -IP/sub/../extra -isystem P/dsys -isystem P/both -isystem P/sys -isystem P/ext -O3 -DNDEBUG -Wshadow -Wall"},
        {"f.cpp", "-DA -DMID -DZED=1 -Dsh_EXPORTS -IP/dinc -IP/. -isystem P/dsys -O3 -DNDEBUG -std=gnu++17 -fPIC -Wall"}}; // a shared library: <target>_EXPORTS, -fPIC after the standard
    int rc; string o = sh("cmake . -o build.okay --build-type Release", &rc);
    string man = readFile(gRoot / "build.okay");
    check(rc == 0 && man.find("  compile_order = cmake\n") != string::npos && man.find("  system_include = dsys both sys ext\n") != string::npos,
          "the manifest asks for CMake's order and lists the system folders of core (SYSTEM, the folder's SYSTEM, the imported target's)", man);
    o = sh("-f build.okay --dry-run -v app sh", &rc);
    const string root = gRoot.string();
    int same = 0; string got;
    for (auto& w : want) { string l = cmakeWords(lineWith(o, "-c " + root + "/" + w[0]), root); got += w[0] + ": " + l + "\n"; same += l == w[1]; }
    check(same == 4, "all 4 compile lines are word for word CMake's (taken from CMake 3.28 with Ninja)", got);
    o = sh("-f build.okay app", &rc);
    check(rc == 0 && system(("'" + (gRoot / "build/app").string() + "'").c_str()) == 0, "the program builds with -isystem folders and runs", o);
    if (system("cmake --version >/dev/null 2>&1 && ninja --version >/dev/null 2>&1") != 0) skip(1, "cmake or ninja is not installed, so the lines are not compared with a live CMake");
    else {
        string cmd = "cd '" + root + "' && cmake -S . -B nb -G Ninja -DCMAKE_BUILD_TYPE=Release >/dev/null 2>&1 && ninja -C nb -t commands app sh 2>&1";
        string c; char b[4096]; FILE* p = popen(cmd.c_str(), "r"); size_t n; while ((n = fread(b, 1, sizeof b, p)) > 0) c.append(b, n); pclose(p);
        int live = 0; string both;
        for (auto& w : want) { string l = cmakeWords(lineWith(c, "-c " + root + "/" + w[0]), root); both += w[0] + ": " + l + "\n"; live += l == w[1]; }
        check(live == 4, "the CMake on this machine writes the same 4 lines", both + c);
    }
    // the default order (a hand-written manifest) is unchanged; system_include adds -isystem after the -I folders; a bad order is an error
    write("h/build.okay", "target lib1 lib\n sources = ../core.cpp\n include = ../inc ../extra\n system_include = ../sys ../ext\n define = ALPHA=2\nend\n");
    o = sh("-f h/build.okay --dry-run -v lib1", &rc);
    string l = lineWith(o, "core.cpp -o");
    check(rc == 0 && l.find("-I../inc -I../extra -isystem ../sys -isystem ../ext -DALPHA=2 -MMD") != string::npos, "okay-build's own order: -I, then -isystem, then -D", l);
    write("h/build.okay", "toolchain\n compile_order = make\nend\ntarget lib1 lib\n sources = ../core.cpp\nend\n");
    o = sh("-f h/build.okay --dry-run lib1", &rc);
    check(rc == 2 && o.find("compile_order wants cmake or okay") != string::npos, "an unknown compile_order is an error", o);
    // compdb TARGET...: only the compiles a build of those targets runs; another target's missing fetched source does not stop it
    write("h/build.okay", "fetch imgui\n git = https://example.invalid/imgui.git\n commit = 0123456789012345678901234567890123456789\n dir = _deps/imgui\nend\n"
          "target ui lib\n sources = _deps/imgui/imgui.cpp\nend\ntarget app exe\n sources = ../main.cpp\n include = ../inc\nend\n");
    o = sh("-f h/build.okay compdb app", &rc);
    string j = readFile(gRoot / "h/compile_commands.json");
    check(rc == 0 && j.find("main.cpp") != string::npos && j.find("imgui") == string::npos, "compdb app lists app's compile only", o + j);
    o = sh("-f h/build.okay compdb", &rc);
    check(rc == 2 && o.find("does not exist") != string::npos, "compdb with no target still lists everything (and stops on the missing source)", o);
}

// Round 18: round 17's rebuild check, now in the repository (examples/compare_rebuilds.py), run on a small CMake project against Ninja.
static void testCompareRebuildsScript() {
    printf("test: examples/compare_rebuilds.py: okay-build rebuilds the same objects as Ninja after each change\n");
    fs::path script = fs::path(__FILE__).parent_path() / "examples/compare_rebuilds.py";
    check(fs::exists(script), "the rebuild check is in the repository", script.string());
    if (!fs::exists(script)) return;
    if (system("cmake --version >/dev/null 2>&1 && ninja --version >/dev/null 2>&1 && python3 --version >/dev/null 2>&1") != 0) { skip(4, "cmake, ninja or python3 is not installed"); return; }
    fresh("rebuilds");
    write("inc/a.h", "#pragma once\nint a();\n"); write("inc/b.h", "#pragma once\n#include \"a.h\"\nint b();\n");
    write("src/a.cpp", "#include \"a.h\"\nint a(){ return 1; }\n"); write("src/b.cpp", "#include \"b.h\"\nint b(){ return a() + 1; }\n");
    write("src/c.cpp", "int c(){ return 3; }\n"); write("src/main.cpp", "#include \"b.h\"\nint c();\nint main(){ return b() + c() == 5 ? 0 : 1; }\n");
    write("CMakeLists.txt", "cmake_minimum_required(VERSION 3.16)\nproject(rb CXX)\nadd_library(lib STATIC src/a.cpp src/b.cpp src/c.cpp)\n"
          "target_include_directories(lib PUBLIC inc)\nadd_executable(app src/main.cpp)\ntarget_link_libraries(app lib)\n");
    int rc; string o = sh("cmake . -o build.okay", &rc);
    string cfg = "cd '" + gRoot.string() + "' && cmake -S . -B nb -G Ninja -DCMAKE_EXPORT_COMPILE_COMMANDS=ON >/dev/null 2>&1";
    check(rc == 0 && system(cfg.c_str()) == 0, "okay-build cmake and a CMake+Ninja configure of the project", o);
    string cmd = "cd '" + gRoot.string() + "' && python3 '" + script.string() + "' --ninja-dir nb --okay-build " + gTool +
                 " --manifest build.okay --build-dir okb --target app noop edit:inc/a.h edit:src/c.cpp touch:inc/b.h 2>&1";
    string out; char b[4096]; FILE* p = popen(cmd.c_str(), "r"); size_t n; while ((n = fread(b, 1, sizeof b, p)) > 0) out.append(b, n);
    int st = pclose(p);
    auto has = [&](const string& w) { return out.find(w) != string::npos; };
    check(WEXITSTATUS(st) == 0 && has("noop: ninja rebuilt 0 objects") && has("okay-build rebuilt 0") , "no change: both rebuild nothing", out);
    check(has("edit:inc/a.h: ninja rebuilt 3 objects") && has("undo edit:inc/a.h: ninja rebuilt 3 objects") && has("edit:src/c.cpp: ninja rebuilt 1 objects"),
          "a header edit rebuilds the 3 files that include it in both tools, and so does putting it back; a source edit rebuilds 1", out);
    check(has("touch:inc/b.h: ninja rebuilt 2 objects") && has("okay-build rebuilt 0") && has("planned difference") && readFile(gRoot / "inc/a.h") == "#pragma once\nint a();\n",
          "a touch rebuilds only in Ninja (a planned difference), and the edited files have their bytes back", out);
}

// Round 18: a script that runs CMake itself (`${CMAKE_COMMAND} -P`, `-E env`) runs okay-build instead; CMAKE_ARGV1.. are the words after
// the program, as in cmake -P; a TIMEOUT also ends the programs a command started. Expected texts from CMake 3.28 on this machine
// (which also leaves the grandchild dead after the time-out).
static void testScriptRunsItself() {
    printf("test: okay-build script: ${CMAKE_COMMAND} -P and -E env run okay-build; CMAKE_ARGV as cmake -P; a time-out ends grandchildren\n");
    fresh("selfrun");
    write("child.cmake", "if(X STREQUAL \"fail\")\n  message(FATAL_ERROR \"child stops\")\nendif()\nmath(EXPR last \"${CMAKE_ARGC} - 1\")\nset(words \"\")\n"
          "foreach(i RANGE 1 ${last})\n  string(APPEND words \"${CMAKE_ARGV${i}} \")\nendforeach()\nmessage(STATUS \"x=${X} words=${words}\")\nmessage(\"to stderr\")\n");
    write("p.cmake", "execute_process(COMMAND ${CMAKE_COMMAND} -DX=5 -P child.cmake a b OUTPUT_VARIABLE o ERROR_VARIABLE e RESULT_VARIABLE r)\n"
          "message(STATUS \"run o=[${o}] e=[${e}] r=[${r}]\")\n"
          "execute_process(COMMAND ${CMAKE_COMMAND} -D X=fail -P child.cmake OUTPUT_VARIABLE o ERROR_VARIABLE e RESULT_VARIABLE r)\n"
          "message(STATUS \"fail o=[${o}] e=[${e}] r=[${r}]\")\n"
          "execute_process(COMMAND ${CMAKE_COMMAND} -E env OKB_T=hi sh -c \"echo $OKB_T\" OUTPUT_VARIABLE o RESULT_VARIABLE r)\n"
          "message(STATUS \"env o=[${o}] r=[${r}]\")\n"
          "execute_process(COMMAND ${CMAKE_COMMAND} -DX=7 -P child.cmake COMMAND tr a-z A-Z OUTPUT_VARIABLE o ERROR_QUIET RESULTS_VARIABLE r)\n"
          "message(STATUS \"piped o=[${o}] r=[${r}]\")\n");
    const string want = "-- run o=[-- x=5 words=-DX=5 -P child.cmake a b \n] e=[to stderr\n] r=[0]\n"
                        "-- fail o=[] e=[CMake Error at child.cmake:2 (message):\n  child stops\n\n\n] r=[1]\n"
                        "-- env o=[hi\n] r=[0]\n-- piped o=[-- X=7 WORDS=-DX=7 -P CHILD.CMAKE \n] r=[0;0]\n";
    string cmd = "cd '" + gRoot.string() + "' && " + gTool + " script -P p.cmake >o.txt 2>e.txt";
    int rc = WEXITSTATUS(system(cmd.c_str())); string out = readFile(gRoot / "o.txt"), err = readFile(gRoot / "e.txt");
    check(rc == 0 && out == want && err.empty(), "${CMAKE_COMMAND} -D.. -P and -E env run okay-build: the output, errors and results cmake -P gives", out + "|err|" + err);
    write("q.cmake", "execute_process(COMMAND ${CMAKE_COMMAND} -E copy a b RESULT_VARIABLE r)\n");
    cmd = "cd '" + gRoot.string() + "' && " + gTool + " script -P q.cmake 2>&1"; string o2; { char b[4096]; FILE* p = popen(cmd.c_str(), "r"); size_t n; while ((n = fread(b, 1, sizeof b, p)) > 0) o2.append(b, n); rc = WEXITSTATUS(pclose(p)); }
    check(rc == 1 && o2.find("not understood") != string::npos && o2.find("execute_process(cmake -E)") != string::npos, "another cmake command in a script still stops it as not understood", o2);
    // the time-out: sh starts a sleep and waits; both must be gone afterwards (a dead process may stay a zombie: state Z)
    write("t.cmake", "execute_process(COMMAND sh -c \"sleep 30 & echo $! > gc.pid; wait\" TIMEOUT 0.5 RESULT_VARIABLE r)\nmessage(STATUS \"r=[${r}]\")\n");
    cmd = "cd '" + gRoot.string() + "' && " + gTool + " script -P t.cmake >o.txt 2>&1";
    rc = WEXITSTATUS(system(cmd.c_str())); out = readFile(gRoot / "o.txt");
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    int pid = atoi(readFile(gRoot / "gc.pid").c_str()); string stat = pid > 0 ? readFile("/proc/" + std::to_string(pid) + "/stat") : string();
    bool gone = pid > 0 && (stat.empty() || stat.find(") Z ") != string::npos);
    check(rc == 0 && out == "-- r=[Process terminated due to timeout]\n" && gone, "a TIMEOUT also ends the program the command started (as CMake: its grandchild is dead)", out + " pid " + std::to_string(pid) + " stat " + stat);
    if (pid > 0 && !gone) kill(pid, SIGKILL);
    if (system("cmake --version >/dev/null 2>&1") != 0) { skip(1, "cmake is not installed, so okay-build's output is not compared with it"); return; }
    cmd = "cd '" + gRoot.string() + "' && cmake -P p.cmake >o.txt 2>e.txt";
    rc = WEXITSTATUS(system(cmd.c_str()));
    check(rc == 0 && readFile(gRoot / "o.txt") == want && readFile(gRoot / "e.txt").empty(), "cmake -P on this machine gives the same bytes", readFile(gRoot / "o.txt"));
}

int main(int argc, char** argv) {
    if (argc < 2) { puts("usage: test_okaybuild PATH_TO_okay-build"); return 2; }
    gTool = "'" + fs::absolute(argv[1]).string() + "'";
    if (const char* only = getenv("OKB_ONLY")) { // OKB_ONLY=cmake runs just the CMake reader, ctest and library tests (quick while working on them)
        if (string(only) == "r19") { testMsvcExternalIncludes(); testMingwToolchainFile(); testWindowsHost(); printf("okaybuild tests (round 19 only): %d checks passed, %d failed, %d skipped\n", gPass, gFail, gSkip); return gFail ? 1 : 0; }
        if (string(only) == "r18") { testCmakeCompileOrder(); testCompareRebuildsScript(); testScriptRunsItself(); printf("okaybuild tests (round 18 only): %d checks passed, %d failed, %d skipped\n", gPass, gFail, gSkip); return gFail ? 1 : 0; }
        if (string(only) == "r17") { testMissingHeader(); testExecutePipelines(); testCtestEndStates(); testWindowsHost(); printf("okaybuild tests (round 17 only): %d checks passed, %d failed, %d skipped\n", gPass, gFail, gSkip); return gFail ? 1 : 0; }
        if (string(only) == "asset") { testImporterTool(); printf("okaybuild tests (asset only): %d checks passed, %d failed, %d skipped\n", gPass, gFail, gSkip); return gFail ? 1 : 0; }
        if (string(only) == "compilers") { testToolchainOkayCc(); testOkayCcEngineFiles(); testToolchainOkayMs(); printf("okaybuild tests (okay compilers only): %d checks passed, %d failed, %d skipped\n", gPass, gFail, gSkip); return gFail ? 1 : 0; }
        if (string(only) == "cmake") { testCmakeReader(); testCmakeSyntax(); testSharedObjectLibs(); testFetchAndSha256(); testOnlyAffectedTestsRebuild(); testConfigureTimeFiles(); testCmakeModuleCommands(); testGeneratedFileSafety(); testLinkPieces(); testLoopControlAndLinkProperties(); testConfigurationFlags(); testSourcePropertiesPerFolder(); testMingwToolchainFile(); testPostBuild(); testCtestOutputRules(); testCmakeScriptMode(); testExecutePipelines(); testCtestEndStates(); testCmakeCompileOrder(); testScriptRunsItself(); printf("okaybuild tests (cmake only): %d checks passed, %d failed\n", gPass, gFail); return gFail ? 1 : 0; }
    }
    testBasicAndNoop(); testHeaderTouch(); testDefine(); testMissingHeader(); testCycle(); testLinkOrder();
    testParallelDeterministic(); testCompdbCleanDry(); testManifestErrors(); testMingwCompdb(); testMingwSlice(); testStatShortcut(); testFreshNoopTrust(); testSpacesBuildDirRsp(); testRawActions(); testHashInCommandAndPath(); testImportGenerated();
    testPools(); testGeneratorRestat(); testKeepGoing(); testRegenManifest(); testSharedInput(); testImportedCompdb(); testWindowsHost(); testModules(); testAuditHelp(); testConfigsAndToolchains(); testCompilerCache(); testReport(); testOwnTests(); testMemoryLimit(); testCancelAndRecover(); testMsvcFlags(); testMsvcExternalIncludes(); testJobserver(); testCacheLimit(); testPackages(); testPackage(); testHistoryAndChecks(); testBinaryState(); testFifoJobserver(); testReportDiff(); testDistLayout(); testNativeManifest(); testImportedCache(); testGraphTargets(); testToolchainAuto(); testSharedCache(); testReportCacheAndJson(); testTestFilterTimeoutOutput();
    testRestoredObjectsStayTrusted();
    testImporters();
    testPerConfigDirsAndTrace();
    testJunitShardVersions();
    testMsvcVersionChoice();
    testToolHelpers();
    testCompressedCache();
    testLzFormat();
    testQuotedDefine();
    testAccountDefines();
    testMeasuredMemory();
    testPathMap();
    testRemoteCacheFolder();
    testCmakeReader();
    testCmakeSyntax();
    testSharedObjectLibs();
    testFetchAndSha256();
    testOnlyAffectedTestsRebuild();
    testConfigureTimeFiles();
    testCmakeModuleCommands();
    testGeneratedFileSafety();
    testLinkPieces();
    testLoopControlAndLinkProperties();
    testConfigurationFlags();
    testSourcePropertiesPerFolder();
    testMingwToolchainFile();
    testPostBuild();
    testCtestOutputRules();
    testCmakeScriptMode();
    testExecutePipelines();
    testCtestEndStates();
    testCmakeCompileOrder();
    testCompareRebuildsScript();
    testScriptRunsItself();
    testImporterTool();
    testToolchainOkayCc();
    testOkayCcEngineFiles();
    testToolchainOkayMs();
    printf("okaybuild tests: %d checks passed, %d failed, %d skipped\n", gPass, gFail, gSkip); return gFail ? 1 : 0;
}
