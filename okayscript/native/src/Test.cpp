// `okayscript test` and `okayscript bench` (Test.hpp, design note 114, docs/design/okayscript_workflow.md). Our own
// code, written from our own design and the POSIX and
// Microsoft C runtime documentation of fork/execv/waitpid/dup2 and _dup/_dup2/_spawnv.
#include "Test.hpp"

#include "DeclText.hpp"
#include "Diag.hpp"
#include "Format.hpp"
#include "Frontend.hpp"
#include "ModuleParser.hpp"

#include <algorithm>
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

// What the command looks for: tests (okay.test, `@test`) or benchmarks (okay.bench, `@bench`).
struct Mode {
    bool bench = false;
    const char* module() const { return bench ? "okay.bench" : "okay.test"; }
    const char* word() const { return bench ? "bench" : "test"; }
};

// The name the file imports the mode's module by ("" when it does not import it).
std::string ModuleAlias(const ModuleFile& m, const Mode& mode) {
    for (const ImportDecl& im : m.imports)
        if (im.path == mode.module()) return im.alias.empty() ? std::string(mode.word()) : im.alias;
    return std::string();
}

bool IsMarked(const Attributes& attrs, const std::string& alias, const Mode& mode) {
    for (const auto& a : attrs)
        if (a->name == mode.word() || a->name == alias + "." + mode.word()) return true;
    return false;
}

// The added `main`: one `if` per test, after the file's last line, so every line and column of the file stays its own.
// A benchmark's `if` calls it the number of times the second argument says, between okay.bench's Start and Stop.
std::string MainText(const std::string& alias, const std::vector<TestFunc>& tests, const Mode& mode) {
    std::string s = "\nfunction main() {\n";
    for (const TestFunc& t : tests) {
        s += "    if (" + alias + ".RunnerPicked(\"" + t.name + "\")) {\n";
        if (mode.bench)
            s += "        long okayBenchCalls = " + alias + ".Count()\n        long okayBenchStart = " + alias +
                 ".Start()\n        long okayBenchDone = 0\n        while (okayBenchDone < okayBenchCalls) {\n            " +
                 t.name + "()\n            okayBenchDone += 1\n        }\n        " + alias +
                 ".Stop(okayBenchStart, okayBenchCalls)\n";
        else if (!t.error.empty())  // an error that leaves the test fails it, named (design note 211)
            s += "        try {\n            try " + t.name + "()\n        } catch (" + t.error + " e) {\n            " + alias +
                 ".EndedWithError($\"" + t.error + ".{e.Name()}\")\n        }\n";
        else
            s += "        " + t.name + "()\n";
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
int RunCaptured(const std::string& exe, const std::vector<std::string>& argList, const std::string& out,
                const std::string& err) {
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
    std::vector<const char*> args{quotedExe.c_str()};
    for (const std::string& a : argList) args.push_back(a.c_str());  // names and numbers: no spaces to quote
    args.push_back(nullptr);
    intptr_t rc = _spawnv(_P_WAIT, exe.c_str(), args.data());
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

int RunCaptured(const std::string& exe, const std::vector<std::string>& argList, const std::string& out,
                const std::string& err) {
    std::cout.flush();
    std::cerr.flush();
    std::vector<std::string> copies{exe};
    for (const std::string& a : argList) copies.push_back(a);
    std::vector<char*> args;
    for (std::string& a : copies) args.push_back(&a[0]);
    args.push_back(nullptr);
    pid_t pid = fork();
    if (pid == 0) {
        int o = open(out.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
        int e = open(err.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
        if (o < 0 || e < 0 || dup2(o, 1) < 0 || dup2(e, 2) < 0) _exit(127);
        close(o);
        close(e);
        execv(exe.c_str(), args.data());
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


// The time one benchmark run reports on its standard output ("bench-ns <elapsed> <calls>"), or -1 when it has none.
long long BenchElapsed(const std::string& out) {
    std::istringstream lines(out);
    std::string line;
    long long got = -1;
    while (std::getline(lines, line))
        if (line.compare(0, 9, "bench-ns ") == 0) got = std::atoll(line.c_str() + 9);
    return got;
}

// A time in nanoseconds as people read it: "812 ns", "3.41 us", "12.0 ms", "1.25 s" (three significant digits).
std::string ShowTime(double ns) {
    const char* unit = "ns";
    double v = ns;
    if (v >= 1e9) {
        v /= 1e9;
        unit = "s";
    } else if (v >= 1e6) {
        v /= 1e6;
        unit = "ms";
    } else if (v >= 1e3) {
        v /= 1e3;
        unit = "us";
    }
    char buf[64];
    std::snprintf(buf, sizeof buf, v >= 100 ? "%.0f %s" : v >= 10 ? "%.1f %s" : "%.2f %s", v, unit);
    return buf;
}
}  // namespace

int TestCommand(int argc, char** argv, const TestBuild& build) {
    Mode mode;
    mode.bench = std::string(argv[1]) == "bench";
    std::vector<std::string> inputs;
    std::string filter;
    bool release = mode.bench;  // a benchmark measures the release build unless --debug says otherwise
    long long timeNs = 200000000LL;
    int runs = 5;
    for (int i = 2; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--filter" || (mode.bench && (a == "--time" || a == "--runs"))) {
            if (i + 1 >= argc) {
                std::cerr << "okayscript: " << a << " needs a value (okayscript " << mode.word() << " --help)\n";
                return 64;
            }
            const std::string v = argv[++i];
            if (a == "--filter") {
                filter = v;
                continue;
            }
            const long long n = std::atoll(v.c_str());
            if (n < 1 || v.find_first_not_of("0123456789") != std::string::npos || (a == "--runs" && n > 1000)) {
                std::cerr << "okayscript: " << a << " needs a whole number above 0" << (a == "--runs" ? " (at most 1000)" : "")
                          << "\n";
                return 64;
            }
            if (a == "--time") timeNs = n * 1000000LL;
            else runs = static_cast<int>(n);
        } else if (a == "--release" && !mode.bench) {
            release = true;
        } else if (a == "--debug" && mode.bench) {
            release = false;
        } else if (a == "--help" || a == "-h") {
            if (mode.bench)
                std::cout << "usage: okayscript bench [file.okay | folder]... [--filter text] [--time ms] [--runs n] [--debug]\n"
                             "  runs the @bench functions of module files that import okay.bench (no file: the current\n"
                             "  folder; in a project, its src and bench folders)\n"
                             "  --filter text   only the benchmarks whose name contains the text\n"
                             "  --time ms       how long each run lasts (default 200)\n"
                             "  --runs n        runs per benchmark; the median is reported (default 5)\n"
                             "  --debug         measure the debug build (default: the release build)\n"
                             "  exit code: 0 every benchmark ran, 1 one failed, 2 a file has a mistake\n";
            else
                std::cout << "usage: okayscript test [file.okay | folder]... [--filter text] [--release]\n"
                             "  runs the @test functions of module files that import okay.test (no file: the current folder;\n"
                             "  in a project, its src and tests folders)\n"
                             "  --filter text   only the tests whose name contains the text\n"
                             "  --release       build the tests as `okayscript build --release` does\n"
                             "  exit code: 0 every test passed, 1 a test failed, 2 a test file has a mistake\n";
            return 0;
        } else if (!a.empty() && a[0] == '-') {
            std::cerr << "okayscript: unknown option " << a << " (okayscript " << mode.word() << " --help)\n";
            return 64;
        } else {
            inputs.push_back(a);
        }
    }
    if (inputs.empty()) inputs.push_back(".");
    const std::string what = mode.bench ? "benchmark" : "test";
    int passed = 0, failed = 0, broken = 0, rc = 0;
    for (const std::string& path : OkayFilesOf(inputs)) {
        std::string source;
        if (!ReadFileFromDisk(path, source)) {
            std::cerr << "okayscript: can't read " << path << "\n";
            rc = 66;
            continue;
        }
        if (source.find(mode.module()) == std::string::npos) continue;  // no import of the module: nothing to run
        ModuleFile m;
        try {
            m = ParseModule(source, path, BuildConstants(), FileRole::Program);
        } catch (const CompileError& e) {
            std::cerr << path << ":" << e.line << ":" << e.col << ": error " << e.code << ": " << e.what() << "\n";
            ++broken;
            continue;
        }
        const std::string alias = ModuleAlias(m, mode);
        if (alias.empty()) continue;
        std::vector<TestFunc> tests;
        bool bad = false;
        for (const FuncDecl& f : m.funcs) {
            if (!IsMarked(f.attrs, alias, mode)) continue;
            // a test may say `throws E` (design note 211); a benchmark may not
            if (!f.params.empty() || f.result || (f.errorType && mode.bench) || !f.typeParams.empty() || f.isAsync) {
                std::cerr << path << ":" << f.line << ":" << f.col << ": a " << what << " function takes no parameters and "
                          << "gives no result: `@" << mode.word() << " function " << f.name << "()`"
                          << (mode.bench ? "" : " (it may say `throws E`)") << "\n";
                bad = true;
                continue;
            }
            if (filter.empty() || f.name.find(filter) != std::string::npos)
                tests.push_back({f.name, f.line, f.col, f.errorType ? TypeRefText(f.errorType.get()) : std::string()});
        }
        for (const FuncDecl& f : m.funcs)
            if (f.name == "main" && !f.generated) {
                std::cerr << path << ":" << f.line << ":" << f.col << ": a " << what << " file has no `main` of its own "
                          << "(`okayscript " << mode.word() << "` adds the one that runs the " << what << "s)\n";
                bad = true;
            }
        if (m.isProgram && !bad) {
            std::cerr << path << ": " << what << "s go in a module file (one that starts with a `module` line)\n";
            bad = true;
        }
        if (bad) {
            ++broken;
            continue;
        }
        if (tests.empty()) continue;
        std::string text = source;
        if (!text.empty() && text.back() != '\n') text += "\n";
        text += MainText(alias, tests, mode);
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
            // One run: its exit code, and for a benchmark its time for `calls` calls in `ns`.
            long long ns = -1;
            auto runOnce = [&](long long calls) {
                std::vector<std::string> args{t.name};
                if (mode.bench) args.push_back(std::to_string(calls));
                const int code = RunCaptured(exePath, args, outPath, errPath);
                if (code == 0 && mode.bench) {
                    ns = BenchElapsed(ReadText(outPath));
                    if (ns < 0) return 1;  // no report: Stop was never reached
                }
                return code;
            };
            int code = runOnce(1);
            std::vector<double> perCall;
            long long calls = 1;
            if (code == 0 && mode.bench) {
                // Grow the count until a run takes a tenth of the time asked for, then scale it to the whole time.
                const long long tenth = std::max<long long>(timeNs / 10, 1);
                while (code == 0 && ns < tenth && calls < 1000000000LL) {
                    const long long grow = ns <= 0 ? 100 : std::min<long long>(100, std::max<long long>(2, tenth / ns + 1));
                    calls = std::min<long long>(calls * grow, 1000000000LL);
                    code = runOnce(calls);
                }
                if (code == 0 && ns > 0)
                    calls = std::max<long long>(1, std::min<long long>(1000000000LL,
                                                                        static_cast<long long>(static_cast<double>(calls) *
                                                                                               static_cast<double>(timeNs) /
                                                                                               static_cast<double>(ns))));
                for (int r = 0; code == 0 && r < runs; ++r) {
                    code = runOnce(calls);
                    if (code == 0) perCall.push_back(static_cast<double>(ns) / static_cast<double>(calls));
                }
            }
            if (code == 0) {
                ++passed;
                if (!mode.bench) {
                    std::cout << "  pass  " << t.name << "\n";
                    continue;
                }
                std::sort(perCall.begin(), perCall.end());
                const std::size_t n = perCall.size();
                const double median = n % 2 ? perCall[n / 2] : (perCall[n / 2 - 1] + perCall[n / 2]) / 2.0;
                std::cout << "  bench  " << t.name << "  " << ShowTime(median) << " per call  (median of " << n
                          << (n == 1 ? " run" : " runs") << " of " << calls << (calls == 1 ? " call" : " calls")
                          << "; fastest " << ShowTime(perCall.front()) << ")\n";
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
    if (total == 0 && broken == 0) std::cout << "no " << what << "s found" << (filter.empty() ? "" : " (with that filter)") << "\n";
    else if (mode.bench)
        std::cout << total << (total == 1 ? " benchmark: " : " benchmarks: ") << passed << " ran, " << failed << " failed"
                  << (broken ? ", " + std::to_string(broken) + (broken == 1 ? " file" : " files") + " with a mistake" : "")
                  << "\n";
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
