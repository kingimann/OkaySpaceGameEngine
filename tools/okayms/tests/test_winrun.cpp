// okay-winrun (tools/okaywinrun): our own runner for okay-ms's Windows programs, checked without Wine. Each program is
// built here with okay-ms (compile_c, link_executable) and run with build/okay-winrun, which build.sh makes before the
// tests. It covers the seven kernel32 functions okay-winrun has, the exit code, the relocated load, exceptions through
// okay-ms's own runtime, the refusal of a missing import, and damaged files.
#include "program_check.hpp"

#include <fstream>
#include <iterator>
#include <sstream>

using namespace okayms_test;

namespace {

const char* kRunner = "build/okay-winrun";
const std::string kDir = "/tmp/okayms-winrun";

std::string slurp(const std::string& path) {
    std::ifstream in(path.c_str(), std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

okayms::ImportedSymbol k32(const char* name) {
    okayms::ImportedSymbol imp;
    imp.dll = "kernel32.dll";
    imp.name = name;
    return imp;
}

// Builds `source` (with or without okay-ms's exception runtime) into kDir/name.exe; false when it does not build.
bool build(Tally& tally, const std::string& name, const std::string& source, const std::vector<const char*>& imports, bool eh) {
    okayms::CompileInput in;
    in.source = source;
    in.include_paths.push_back("stdinc");
    const auto compiled = okayms::compile_c(in);
    CHECK(tally, compiled.ok());
    if (!compiled.ok()) { std::fprintf(stderr, "  %s: %s\n", name.c_str(), compiled.error.c_str()); return false; }
    std::vector<okayms::ObjectFile> objects{compiled.value.object};
    okayms::LinkOptions options;
    for (const char* fn : imports) options.imports.push_back(k32(fn));
    if (eh) {
        for (const char* file : {"eh.c", "mem.c", "string.c"}) {
            okayms::ObjectFile obj;
            CHECK(tally, compile_runtime_file(file, &obj));
            objects.push_back(obj);
        }
        for (const char* fn : {"GetProcessHeap", "HeapAlloc", "HeapFree", "GetStdHandle", "WriteFile", "ExitProcess"})
            options.imports.push_back(k32(fn));
    }
    const auto linked = okayms::link_executable(objects, options);
    CHECK(tally, linked.ok());
    if (!linked.ok()) { std::fprintf(stderr, "  %s: %s\n", name.c_str(), linked.error.c_str()); return false; }
    CHECK(tally, write_bytes(kDir + "/" + name + ".exe", linked.value));
    return true;
}

int run(const std::string& name, const std::string& env = "") {
    return run_shell(env + " " + kRunner + " " + kDir + "/" + name + ".exe >" + kDir + "/" + name + ".out 2>" + kDir + "/" + name + ".err");
}

// The seven functions, called directly by their Windows declarations; 42 when every check holds.
const char* kCalls = R"(
__declspec(dllimport) void* GetStdHandle(unsigned int which);
__declspec(dllimport) int WriteFile(void* h, const void* data, unsigned int n, unsigned int* written, void* overlapped);
__declspec(dllimport) void* GetProcessHeap(void);
__declspec(dllimport) void* HeapAlloc(void* heap, unsigned int flags, unsigned long long bytes);
__declspec(dllimport) int HeapFree(void* heap, unsigned int flags, void* block);
__declspec(dllimport) unsigned int GetEnvironmentVariableA(const char* name, char* buffer, unsigned int size);
__declspec(dllimport) void ExitProcess(unsigned int code);
static int g_counter = 3;                        // a global the image's relocations must keep pointing at
static int* g_pointer = &g_counter;              // an absolute address: needs a DIR64 relocation when moved
int entry() {
    unsigned int n = 0;
    const char msg[] = "hello from okay-winrun\n";
    if (!WriteFile(GetStdHandle(0xFFFFFFF5u), msg, sizeof(msg) - 1, &n, 0) || n != sizeof(msg) - 1) return 2;
    const char err[] = "to stderr\n";
    if (!WriteFile(GetStdHandle(0xFFFFFFF4u), err, sizeof(err) - 1, &n, 0)) return 3;
    int* p = (int*)HeapAlloc(GetProcessHeap(), 8, 400);           // HEAP_ZERO_MEMORY
    if (!p) return 4;
    for (int i = 0; i < 100; ++i) if (p[i] != 0) return 5;
    p[99] = 5;
    if (!HeapFree(GetProcessHeap(), 0, p)) return 6;
    char buf[64];
    if (GetEnvironmentVariableA("OKAY_WINRUN_TEST", buf, 64) != 5 || buf[0] != 'g' || buf[4] != 'n' || buf[5] != 0) return 7;
    if (GetEnvironmentVariableA("OKAY_WINRUN_TEST", buf, 3) != 6) return 8;      // too small: the size needed, with the zero
    if (GetEnvironmentVariableA("OKAY_WINRUN_NOT_SET_HERE", buf, 64) != 0) return 9;
    if (*g_pointer != 3) return 10;
    *g_pointer += 1;
    if (g_counter != 4) return 11;
    ExitProcess(42);
    return 12;
}
)";

const char* kThrow = R"(
struct Boom { int v; };
static int f(int x) { if (x > 2) throw Boom{x * 10}; return x; }
int entry() {
    int sum = 0;
    for (int i = 0; i < 5; ++i) {
        try { sum += f(i); } catch (const Boom& b) { sum += b.v; }
    }
    return sum;   // 0 + 1 + 2 + 30 + 40
}
)";

const char* kMissing = R"(
__declspec(dllimport) void OkayWinrunNoSuchFunction(unsigned int ms);
int entry() { OkayWinrunNoSuchFunction(1); return 0; }
)";

}  // namespace

int main() {
    Tally tally;
    std::printf("okay-winrun: okay-ms programs run without Wine\n");
    run_shell("mkdir -p " + kDir);
    CHECK(tally, run_shell(std::string("test -x ") + kRunner) == 0);

    if (build(tally, "calls", std::string(kCalls), {"GetStdHandle", "WriteFile", "GetProcessHeap", "HeapAlloc", "HeapFree", "GetEnvironmentVariableA", "ExitProcess"}, false)) {
        const int code = run("calls", "OKAY_WINRUN_TEST=green");
        CHECK(tally, code == 42);
        if (code != 42) std::fprintf(stderr, "  calls: exit %d, stderr [%s]\n", code, slurp(kDir + "/calls.err").c_str());
        CHECK(tally, slurp(kDir + "/calls.out") == "hello from okay-winrun\n");
        CHECK(tally, slurp(kDir + "/calls.err") == "to stderr\n");
        // Loaded away from its preferred address: the base relocations move g_pointer with it.
        const int moved = run("calls", "OKAY_WINRUN_TEST=green OKAY_WINRUN_RELOCATE=1");
        CHECK(tally, moved == 42);
        if (moved != 42) std::fprintf(stderr, "  calls relocated: exit %d [%s]\n", moved, slurp(kDir + "/calls.err").c_str());
        // --info lists the seven imports, none missing.
        const int info = run_shell(std::string(kRunner) + " --info " + kDir + "/calls.exe >" + kDir + "/info.txt 2>&1");
        CHECK(tally, info == 0);
        CHECK(tally, slurp(kDir + "/info.txt").find("7 imports, 0 missing") != std::string::npos);
    }

    if (build(tally, "throw", std::string(kThrow), {}, true)) {
        const int code = run("throw");
        CHECK(tally, code == 73);
        if (code != 73) std::fprintf(stderr, "  throw: exit %d [%s]\n", code, slurp(kDir + "/throw.err").c_str());
        CHECK(tally, run("throw", "OKAY_WINRUN_RELOCATE=1") == 73);
    }

    // A function okay-winrun does not have: refused before the program starts, and named.
    if (build(tally, "missing", std::string(kMissing), {"OkayWinrunNoSuchFunction"}, false)) {
        CHECK(tally, run("missing") == 127);
        CHECK(tally, slurp(kDir + "/missing.err").find("kernel32.dll!OkayWinrunNoSuchFunction") != std::string::npos);
    }

    // Damaged files: refused with 127 and a reason, never a crash.
    {
        std::ofstream(kDir + "/junk.exe") << "this is not a program";
        CHECK(tally, run("junk") == 127);
        CHECK(tally, slurp(kDir + "/junk.err").find("not a Windows program") != std::string::npos);
        const std::string whole = slurp(kDir + "/calls.exe");
        int refused = 0, tried = 0;
        for (size_t cut : {size_t{64}, size_t{200}, size_t{400}, size_t{1024}, whole.size() / 2}) {
            if (cut >= whole.size()) continue;
            std::ofstream(kDir + "/cut.exe", std::ios::binary) << whole.substr(0, cut);
            ++tried;
            if (run("cut") == 127) ++refused;
        }
        CHECK(tally, tried > 0 && refused == tried);
        if (refused != tried) std::fprintf(stderr, "  cut files: %d of %d refused\n", refused, tried);
    }
    return tally.finish(4);
}
