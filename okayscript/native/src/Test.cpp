// `okayscript test` (Test.hpp, design note 114). Our own code, written from our own design and the POSIX and
// Microsoft C runtime documentation of fork/execv/waitpid/dup2 and _dup/_dup2/_spawnv.
#include "Test.hpp"

#include "DeclText.hpp"
#include "Diag.hpp"
#include "Format.hpp"
#include "Frontend.hpp"
#include "ModuleParser.hpp"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <process.h>
#include <sys/stat.h>
#else
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace okayscript {
namespace native {
namespace {

struct TestFunc {
    std::string name;
    int line = 0;
    int col = 0;
    std::string error;  // `throws E` (design note 211): the error type; "" for a test that cannot fail with an error
};

// The name the file imports okay.test by ("" when it does not import it).
std::string TestAlias(const ModuleFile& m) {
    for (const ImportDecl& im : m.imports)
        if (im.path == "okay.test") return im.alias.empty() ? std::string("test") : im.alias;
    return std::string();
}

bool IsTestAttr(const Attributes& attrs, const std::string& alias) {
    for (const auto& a : attrs)
        if (a->name == "test" || a->name == alias + ".test") return true;
    return false;
}

// The added `main`: one `if` per test, after the file's last line, so every line and column of the file stays its own.
std::string MainText(const std::string& alias, const std::vector<TestFunc>& tests) {
    std::string s = "\nfunction main() {\n";
    for (const TestFunc& t : tests) {
        s += "    if (" + alias + ".RunnerPicked(\"" + t.name + "\")) {\n";
        if (t.error.empty()) {
            s += "        " + t.name + "()\n";
        } else {  // an error that leaves the test fails it, named (design note 211)
            s += "        try {\n            try " + t.name + "()\n        } catch (" + t.error + " e) {\n            " + alias +
                 ".EndedWithError($\"" + t.error + ".{e.Name()}\")\n        }\n";
        }
        s += "    }\n";
    }
    return s + "}\n";
}

std::string ReadText(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

#ifdef _WIN32
std::string TempPath(const char* what, const char* ext) {
    static int counter = 0;
    std::string dir = ".";
    if (const char* temp = std::getenv("TEMP"))
        if (*temp) dir = temp;
    return dir + "\\okayscript-test-" + std::to_string(_getpid()) + "-" + std::to_string(counter++) + what + ext;
}

// Runs `exe` with one argument, its standard output and error going to the files `out` and `err`: the C runtime's
// descriptors 1 and 2 are pointed at them while _spawnv starts the program (it gives the child its standard handles
// from them), then put back.
int RunCaptured(const std::string& exe, const std::string& arg, const std::string& out, const std::string& err) {
    std::cout.flush();
    std::cerr.flush();
    std::fflush(stdout);
    std::fflush(stderr);
    int o = _open(out.c_str(), _O_WRONLY | _O_CREAT | _O_TRUNC | _O_BINARY, _S_IREAD | _S_IWRITE);
    int e = _open(err.c_str(), _O_WRONLY | _O_CREAT | _O_TRUNC | _O_BINARY, _S_IREAD | _S_IWRITE);
    if (o < 0 || e < 0) {
        if (o >= 0) _close(o);
        if (e >= 0) _close(e);
        return -1;
    }
    int saved1 = _dup(1), saved2 = _dup(2);
    _dup2(o, 1);
    _dup2(e, 2);
    std::string quotedExe = "\"" + exe + "\"";
    const char* args[] = {quotedExe.c_str(), arg.c_str(), nullptr};
    intptr_t rc = _spawnv(_P_WAIT, exe.c_str(), args);
    _dup2(saved1, 1);
    _dup2(saved2, 2);
    _close(saved1);
    _close(saved2);
    _close(o);
    _close(e);
    return rc == -1 ? -1 : static_cast<int>(rc);
}
#else
std::string TempPath(const char* what, const char* ext) {
    std::string pattern = std::string("/tmp/okayscript-test-XXXXXX");
    int fd = mkstemp(&pattern[0]);
    if (fd >= 0) close(fd);
    (void)what;
    (void)ext;
    return fd >= 0 ? pattern : std::string();
}

int RunCaptured(const std::string& exe, const std::string& arg, const std::string& out, const std::string& err) {
    std::cout.flush();
    std::cerr.flush();
    pid_t pid = fork();
    if (pid == 0) {
        int o = open(out.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
        int e = open(err.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
        if (o < 0 || e < 0 || dup2(o, 1) < 0 || dup2(e, 2) < 0) _exit(127);
        close(o);
        close(e);
        std::string a0 = exe, a1 = arg;
        char* args[] = {&a0[0], &a1[0], nullptr};
        execv(exe.c_str(), args);
        _exit(127);
    }
    if (pid < 0) return -1;
    int status = 0;
    if (waitpid(pid, &status, 0) < 0) return -1;
    if (WIFEXITED(status)) return WEXITSTATUS(status);
    if (WIFSIGNALED(status)) return 128 + WTERMSIG(status);
    return -1;
}
#endif

// What a failed test's standard error says: okay.test's "check failed: ..." line or the panic's message, and the place
// in the test file from the stack trace ("  at Name (file:line:col)", innermost first: the first frame in the file).
struct Outcome {
    std::string message;
    std::string place;
};

Outcome ReadFailure(const std::string& err, const std::string& path, int code) {
    Outcome r;
    std::string panic;
    std::istringstream lines(err);
    std::string line;
    while (std::getline(lines, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.compare(0, 14, "check failed: ") == 0 && r.message.empty()) r.message = line.substr(14);
        else if (line.compare(0, 5, "panic") == 0 && panic.empty()) panic = line;
        else if (line.compare(0, 5, "  at ") == 0 && r.place.empty()) {
            const std::size_t open = line.rfind(" (");
            if (open == std::string::npos || line.back() != ')') continue;
            std::string where = line.substr(open + 2, line.size() - open - 3);  // file:line:col
            const std::size_t c2 = where.rfind(':');
            const std::size_t c1 = c2 == std::string::npos || c2 == 0 ? std::string::npos : where.rfind(':', c2 - 1);
            if (c1 != std::string::npos && where.compare(0, c1, path) == 0 && c1 == path.size()) r.place = where;
        }
    }
    if (r.message.empty()) r.message = !panic.empty() ? panic : "ended with exit code " + std::to_string(code);
    return r;
}

void ShowOutput(const std::string& text) {
    if (text.empty()) return;
    std::istringstream lines(text);
    std::string line;
    while (std::getline(lines, line)) std::cout << "        | " << line << "\n";
}

}  // namespace

int TestCommand(int argc, char** argv, const TestBuild& build) {
    std::vector<std::string> inputs;
    std::string filter;
    bool release = false;
    for (int i = 2; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--filter") {
            if (i + 1 >= argc) {
                std::cerr << "okayscript: --filter needs a text (okayscript test --help)\n";
                return 64;
            }
            filter = argv[++i];
        } else if (a == "--release") {
            release = true;
        } else if (a == "--help" || a == "-h") {
            std::cout << "usage: okayscript test [file.okay | folder]... [--filter text] [--release]\n"
                         "  runs the @test functions of module files that import okay.test (no file: the current folder)\n"
                         "  --filter text   only the tests whose name contains the text\n"
                         "  --release       build the tests as `okayscript build --release` does\n"
                         "  exit code: 0 every test passed, 1 a test failed, 2 a test file has a mistake\n";
            return 0;
        } else if (!a.empty() && a[0] == '-') {
            std::cerr << "okayscript: unknown option " << a << " (okayscript test --help)\n";
            return 64;
        } else {
            inputs.push_back(a);
        }
    }
    if (inputs.empty()) inputs.push_back(".");
    int passed = 0, failed = 0, broken = 0, rc = 0;
    for (const std::string& path : OkayFilesOf(inputs)) {
        std::string source;
        if (!ReadFileFromDisk(path, source)) {
            std::cerr << "okayscript: can't read " << path << "\n";
            rc = 66;
            continue;
        }
        if (source.find("okay.test") == std::string::npos) continue;  // no import of okay.test: no tests
        ModuleFile m;
        try {
            m = ParseModule(source, path, BuildConstants(), FileRole::Program);
        } catch (const CompileError& e) {
            std::cerr << path << ":" << e.line << ":" << e.col << ": error " << e.code << ": " << e.what() << "\n";
            ++broken;
            continue;
        }
        const std::string alias = TestAlias(m);
        if (alias.empty()) continue;
        std::vector<TestFunc> tests;
        bool bad = false;
        for (const FuncDecl& f : m.funcs) {
            if (!IsTestAttr(f.attrs, alias)) continue;
            if (!f.params.empty() || f.result || !f.typeParams.empty() || f.isAsync) {
                std::cerr << path << ":" << f.line << ":" << f.col << ": a test function takes no parameters and gives no "
                          << "result: `@test function " << f.name << "()` (it may say `throws E`)\n";
                bad = true;
                continue;
            }
            if (filter.empty() || f.name.find(filter) != std::string::npos)
                tests.push_back({f.name, f.line, f.col, f.errorType ? TypeRefText(f.errorType.get()) : std::string()});
        }
        for (const FuncDecl& f : m.funcs)
            if (f.name == "main" && !f.generated) {
                std::cerr << path << ":" << f.line << ":" << f.col << ": a test file has no `main` of its own (`okayscript "
                          << "test` adds the one that runs the tests)\n";
                bad = true;
            }
        if (m.isProgram && !bad) {
            std::cerr << path << ": tests go in a module file (one that starts with a `module` line)\n";
            bad = true;
        }
        if (bad) {
            ++broken;
            continue;
        }
        if (tests.empty()) continue;
        std::string text = source;
        if (!text.empty() && text.back() != '\n') text += "\n";
        text += MainText(alias, tests);
        std::vector<unsigned char> exe;
        if (build.compile(path, text, release, exe) != 0) {
            ++broken;
            continue;
        }
        const std::string exePath = TempPath("", ".exe"), outPath = TempPath("-out", ".txt"),
                          errPath = TempPath("-err", ".txt");
        if (exePath.empty() || outPath.empty() || errPath.empty() || !build.write(exePath, exe)) {
            std::cerr << "okayscript: can't write a temporary executable\n";
            std::remove(exePath.c_str());
            std::remove(outPath.c_str());
            std::remove(errPath.c_str());
            return 73;
        }
        std::cout << path << "\n";
        for (const TestFunc& t : tests) {
            const int code = RunCaptured(exePath, t.name, outPath, errPath);
            if (code == 0) {
                ++passed;
                std::cout << "  pass  " << t.name << "\n";
                continue;
            }
            ++failed;
            Outcome o = code < 0 ? Outcome{"could not be started", ""} : ReadFailure(ReadText(errPath), path, code);
            if (o.place.empty()) o.place = path + ":" + std::to_string(t.line) + ":" + std::to_string(t.col);
            std::cout << "  FAIL  " << t.name << "  " << o.place << ": " << o.message << "\n";
            ShowOutput(ReadText(outPath));
        }
        std::remove(exePath.c_str());
        std::remove(outPath.c_str());
        std::remove(errPath.c_str());
    }
    const int total = passed + failed;
    if (total == 0 && broken == 0) std::cout << "no tests found" << (filter.empty() ? "" : " (with that filter)") << "\n";
    else
        std::cout << total << (total == 1 ? " test: " : " tests: ") << passed << " passed, " << failed << " failed"
                  << (broken ? ", " + std::to_string(broken) + (broken == 1 ? " file" : " files") + " with a mistake" : "")
                  << "\n";
    if (rc != 0) return rc;
    if (broken > 0) return 2;
    return failed > 0 ? 1 : 0;
}

}  // namespace native
}  // namespace okayscript
